#include "fk_transform.h"
#include "fk_boolean.h"
#include "fk_check_reuse.h"
#include "fk_boolean_boundary.h"
#include "fk_solid_trim.h"
#include "fk_history.h"

#include "fk_cancel.h"
#include "fk_curve_surface.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <cmath>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <tuple>

#include "fk_body_check.h"
#include "fk_bspline_surface.h"
#include "fk_classify.h"
#include "fk_classify_uv.h"
#include "fk_cycle_point_index.h"
#include "fk_curve_ops.h"
#include "fk_curve_algo.h"
#include "fk_intersect.h"
#include "fk_marching.h"
#include "fk_parallel.h"
#include "fk_box_batch.h"
#include "fk_pcurve.h"
#include "fk_pcurve_checks.h"
#include "fk_surface_algo.h"
#include "fk_surface_distance.h"
#include "fk_unify.h"

namespace ForgeCad::Kernel {
namespace {

// Tratto di un arco d'intersezione che sta in entrambe le facce (o sul loro bordo).
struct BoundaryAnchor {
    int body = -1;
    FaceId face;
    FinId fin;
    EdgeId edge;
    double edgeParameter = 0, arcParameter = 0;
};
struct BoundarySource {
    int body = -1;
    FaceId face;
    FinId fin;
    EdgeId edge;
    Interval range;
    bool forward = true;
    CurvePtr<3> intersection = {};
    Interval intersectionRange = {};
};

struct Arc {
    CurvePtr<3> curve;
    Interval range;
    FaceId face[2];
    std::vector<BoundaryAnchor> anchors;
    bool cut[2] = {false, false};  // divide l'interno della faccia del body 0 / 1
    bool coplanar = false;         // viene da due facce sulla stessa superficie (complanari, cilindri coassiali, ...)
    bool tangent = false;          // contatto senza attraversamento, solo per sezioni con provenienza
    // Estremo dove la curva attraversa un edge tollerante (file importati):
    // il punto sull'edge, che fa da vertice, e lo scarto dalla curva. 0: nessuno.
    Vec3 loPoint, hiPoint;
    double loTolerance = 0.0, hiTolerance = 0.0;
    // Scarto della curva dalla faccia (curve impresse approssimate, imprintCurves).
    double tolerance = 0.0;
    int imprintSource = -1;
};

// Punto di divisione di una curva d'intersezione preso su un edge tollerante:
// il vertice nuovo sta sull'edge (parameter = il punto della curva piu' vicino).
struct Snap {
    double parameter;
    Vec3 point;
    double tolerance;
};

// Tratto di curva percorso in un verso: pezzo di bordo o taglio.
struct Piece {
    BoundarySource boundarySource; // foreign witness, never a local source/pcurve

    FinId sourceFin;  // distingue i due usi di una cucitura nella stessa faccia
    CurvePtr<2> sourcePCurve;  // parametro originale: i due lati possono avere UV diversi
    EdgeId source;  // bordo originale, noto durante la suddivisione (invalido per i tagli nuovi)
    CurvePtr<3> curve;
    Interval range;
    bool forward = true;
    double tolerance = 0.0;
    bool cut = false;
    FaceId partner;  // per i tagli: la faccia dell'altro body che taglia
    std::vector<FaceId> coincidentPartners;
    int imprintSource = -1;
    bool partnerCrosses = false;  // il taglio sta dentro la faccia che taglia (non sul suo bordo)
    bool coplanar = false;
    // Estremi in un vertice tollerante del body (file importati: le curve che
    // vi arrivano si fermano entro la tolleranza del vertice, non nello stesso
    // punto): il nodo e' il vertice, e vi si uniscono i punti entro loTolerance
    // (inizio della curva, range.lo) o hiTolerance (fine). 0: il punto della curva.
    Vec3 loVertex, hiVertex;
    double loTolerance = 0.0, hiTolerance = 0.0;

    double middleParameter() const { return 0.5 * (range.lo + range.hi); }
    Vec3 start() const { return curve->point(forward ? range.lo : range.hi); }
    Vec3 end() const { return curve->point(forward ? range.hi : range.lo); }
    Vec3 middle() const { return curve->point(middleParameter()); }
    Vec3 tangentAt(double t) const {
        const Vec3 d = curve->derivative(t);
        return forward ? d : -d;
    }
    Vec3 upperTangent(bool useInteriorTangents) const {
        if (!useInteriorTangents) return curve->derivative(range.hi);
        Vec3 jet[2];
        curve->evaluateLeft(range.hi, 1, jet);
        return jet[1];
    }
    Vec3 startTangent(bool useInteriorTangents) const { return forward ? curve->derivative(range.lo) : -upperTangent(useInteriorTangents); }
    Vec3 endTangent(bool useInteriorTangents) const { return forward ? upperTangent(useInteriorTangents) : -curve->derivative(range.lo); }
    // Punto a una frazione del tratto dall'inizio, nel verso di percorrenza.
    Vec3 pointAt(double fraction) const {
        return curve->point(forward ? range.lo + fraction * range.length() : range.hi - fraction * range.length());
    }
    // Nodo di un estremo nel verso di percorrenza: punto e tolleranza per unirlo.
    Vec3 startNode() const {
        if (forward ? loTolerance > 0.0 : hiTolerance > 0.0) return forward ? loVertex : hiVertex;
        return start();
    }
    Vec3 endNode() const {
        if (forward ? hiTolerance > 0.0 : loTolerance > 0.0) return forward ? hiVertex : loVertex;
        return end();
    }
    double startTolerance() const { return forward ? loTolerance : hiTolerance; }
    double endTolerance() const { return forward ? hiTolerance : loTolerance; }
    Piece reversed() const {
        Piece p = *this;
        p.forward = !forward;
        return p;
    }
};

struct UndefinedBoundaryDirection {};

enum class Location { In, Out, OnSame, OnOpposite };

struct Cycle {
    std::vector<Piece> pieces;
    std::vector<Vec2> polygon;  // nello spazio (u, v), srotolato
    Vec2 lower{1e300, 1e300}, upper{-1e300, -1e300};
    int wrap = 0;               // giri in u (superfici periodiche in u)
    int wrapV = 0;              // giri in v (superfici periodiche in v, il toro)
    double area = 0.0, meanV = 0.0, meanU = 0.0;  // quota media dei cicli avvolti in u (v) e in v (u)
};

struct SubFace {
    int body = 0;
    FaceId face;
    std::vector<Cycle> cycles;
    // Senza contorno esterno: tutta la superficie chiusa (sfera, toro) meno
    // gli eventuali fori; nessun ciclo: la superficie intera.
    bool whole = false;
    bool unchanged = false;
    std::vector<FaceId> coincidentFaces; // sorgenti dell'altro operando riconosciute dalla classificazione
};

bool isPlane(const Surface &s) { return s.type() == SurfaceType::Plane; }
// Il filtro scarta solo curve racchiuse da un box conservativo.
bool boundedCurve(const Curve<3> &curve,const Interval &range) {
    switch(curve.type()) {
    case CurveType::Line:case CurveType::Circle:case CurveType::Ellipse:return true;
    case CurveType::BSpline:return range.lo>=curve.domain().lo&&range.hi<=curve.domain().hi;
    case CurveType::Trimmed:return boundedCurve(*static_cast<const TrimmedCurve<3> &>(curve).basis(),range);
    case CurveType::Transformed:return boundedCurve(*static_cast<const TransformedCurve &>(curve).basis(),range);
    default:return false;
    }
}


// Normale uscente della faccia in x. Nei poli (sfera, vertice del cono) la
// normale dell'anello attorno, dalla parte di `toward` (un punto della
// faccia vicino): nel vertice del cono le due falde hanno normali opposte.
Vec3 faceNormal(const Surface &surface, bool sense, const Vec3 &x, double tolerance = 1e-6, const Vec3 *toward = nullptr) {
    const SurfaceProjection projection = projectPoint(surface, x);
    const std::vector<SurfacePole> poles = surfacePoles(surface);
    const int pole = poleIndex(poles, x, tolerance);
    Vec3 n;
    if (pole >= 0) {
        int side = 0;
        if (toward) side = projectPoint(surface, *toward).v > poles[pole].v ? 1 : -1;
        n = normalAt(surface, projection.u, poles[pole].v, side);
    } else {
        n = normalAt(surface, projection.u, projection.v);
    }
    return sense ? n : -n;
}

// Indice immutabile dei box. Le query restituiscono gli id
// nell'ordine storico: il culling non cambia l'ordine di tagli e classificazione.
class BoxIndex {
public:
    void build(const std::map<int, Box> &boxes) {
        entries_.clear(); nodes_.clear();
        for (const auto &[id, box] : boxes) entries_.push_back({id, box});
        buildNodes();
    }
    void buildPoints(const std::vector<Vec3> &points) {
        entries_.clear(); nodes_.clear();
        entries_.reserve(points.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            cancellationPoint();
            if (isFinite(points[i]))
                entries_.push_back({int(i), Box{points[i], points[i]}});
        }
        buildNodes();
    }
    std::vector<int> query(const Box &box) const {
        std::vector<int> result;
        if (!nodes_.empty() && !box.isEmpty()) queryNode(0, box, result);
        std::sort(result.begin(), result.end());
        return result;
    }
private:
    struct Entry { int id; Box box; };
    struct Node { Box box; std::size_t begin = 0, end = 0; int left = -1, right = -1; };
    void buildNodes() {
        nodes_.reserve(2 * entries_.size());
        if (!entries_.empty()) buildNode(0, entries_.size());
    }
    int buildNode(std::size_t begin, std::size_t end) {
        const int index = int(nodes_.size());
        nodes_.push_back({});
        for (std::size_t i = begin; i < end; ++i) nodes_[index].box.add(entries_[i].box);
        if (end - begin <= 8) {
            nodes_[index].begin = begin; nodes_[index].end = end;
        } else {
            const Vec3 span = nodes_[index].box.hi - nodes_[index].box.lo;
            int axis = 0;
            for (int c = 1; c < 3; ++c) if (span[c] > span[axis]) axis = c;
            const std::size_t middle = begin + (end - begin) / 2;
            std::nth_element(entries_.begin() + std::ptrdiff_t(begin), entries_.begin() + std::ptrdiff_t(middle),
                             entries_.begin() + std::ptrdiff_t(end), [axis](const Entry &a, const Entry &b) {
                const double ca = a.box.lo[axis] + a.box.hi[axis], cb = b.box.lo[axis] + b.box.hi[axis];
                return ca == cb ? a.id < b.id : ca < cb;
            });
            const int left = buildNode(begin, middle), right = buildNode(middle, end);
            nodes_[index].left = left; nodes_[index].right = right;
        }
        return index;
    }
    void queryNode(int index, const Box &box, std::vector<int> &result) const {
        const Node &node = nodes_[index];
        if (!node.box.overlaps(box)) return;
        if (node.left >= 0) {
            queryNode(node.left, box, result); queryNode(node.right, box, result);
        } else {
            for (std::size_t i = node.begin; i < node.end; ++i)
                if (entries_[i].box.overlaps(box)) result.push_back(entries_[i].id);
        }
    }
    std::vector<Entry> entries_;
    std::vector<Node> nodes_;
};

// Il confronto fra tratti con gli stessi estremi ammette fino a dieci
// volte la tolleranza di connessione. Per separare i contatti anche
// quel confronto deve restare entro la risoluzione lineare.
static double contactResolution() { return linearResolution() / 10.; }

enum class BooleanPass { Standard, BoundarySubstitution, PreserveCoincidentEnds, GeometricSplits, SeparateContacts };

class BooleanBuilder {
public:
    BooleanBuilder(const Body &a, const Body &b, BooleanOperation operation, const BooleanOptions &options,
                   BooleanPass pass = BooleanPass::Standard)
        : pass_(pass), operation_(operation), tolerance_(options.tolerance), unify_(options.unifySameDomain),
          threads_(options.threads), refineToolFaceBounds_(options.refineToolFaceBounds && operation == BooleanOperation::Subtract) {
        bodies_[0] = a;
        bodies_[1] = b;
        Box all;
        for (int k = 0; k < 2; ++k) {
            cancellationPoint();
            // Senza SP-curve una fin non si puo' tagliare ne' classificare: errore
            // invece di dereferenziare un puntatore nullo nei passi successivi.
            if (computePCurves(bodies_[k]) > 0)
                for (FaceId f : bodies_[k].faces())
                    for (LoopId l : bodies_[k].face(f).loops)
                        for (FinId fin : bodies_[k].loopFins(l))
                            if (!bodies_[k].fin(fin).pcurve)
                                throw std::domain_error("booleanOperation: SP-curve non calcolabile sull'edge E"
                                                        + std::to_string(bodies_[k].fin(fin).edge.index) + " della faccia F"
                                                        + std::to_string(f.index) + " del corpo " + (k == 0 ? "A" : "B"));
            for (FaceId f : bodies_[k].faces()) {
                if (!bodies_[k].face(f).surface) throw std::invalid_argument("booleanOperation: faccia senza superficie");
                boxes_[k][f.index] = faceBox(bodies_[k], f).padded(tolerance_);
                all.add(boxes_[k][f.index]);
                bounds_[k].add(boxes_[k][f.index]);
                planarOnly_ = planarOnly_ && isPlane(*bodies_[k].face(f).surface);
            }
            for (VertexId v : bodies_[k].vertices()) vertexTolerance_ = std::max(vertexTolerance_, bodies_[k].vertex(v).tolerance);
            const std::vector<EdgeId> edges = bodies_[k].edges();
            edgeCount_ += edges.size();
            for (EdgeId e : edges) vertexTolerance_ = std::max(vertexTolerance_, bodies_[k].edge(e).tolerance);
            faceIndex_[k].build(boxes_[k]);
        }
        preciseInputs_ = vertexTolerance_ <= linearResolution();
        scale_ = std::max(all.diagonal(), 1.0);
    }

    Body run(BodyHistory *history);
    bool usedBoundarySubstitution() const { return usedBoundary_; }
    bool failedNearSplit() const { return failedNearSplit_.load(); }
    bool hasCloseContacts() const { return closeContacts_.load() || mergedSpan_.load(); }
    bool mergedShortCut() const { return preciseInputs_ && mergedSpan_.load(); }
    bool failedCoincidentAssembly() const { return failedCoincidentAssembly_; }
    Body clipFace(bool positive, BodyHistory *history);
    Body adjacentRun(BodyHistory *history) { adjacentOnly_ = true; return run(history); }
    std::vector<BodySectionCurve> section(bool preserveFacePairs = false);
    // Divisione della lamina (body 0) lungo le curve in cui la attraversa il body 1: un body per regione connessa.
    std::vector<Body> split(std::vector<BodyHistory> *histories);
    Body partition(BodyHistory *history);
    // Divisione delle facce del body 0 lungo curve date (il body 1 e' vuoto)
    // e scelta dei pezzi da togliere.
    Body imprint(const std::vector<ImprintCurve> &curves, const std::function<bool(FaceId, const Vec3 &)> &remove,
                 int *removed, BodyHistory *history, std::vector<std::pair<EdgeId, int>> *edgeSources);

private:
    // Solo per operandi i cui interni sono gia' dimostrati disgiunti dal
    // chiamante (es. resto di una differenza con lo stesso utensile).
    // I contatti di area sono su carrier coincidenti: nessun attraversamento
    // trasversale va ricercato sui supporti estesi fuori dalle facce.
    bool adjacentOnly_ = false;
    detail::CheckReuse *reuse_ = detail::CheckReuse::active;
    BooleanPass pass_;
    bool usedBoundary_ = false;
    bool preciseInputs_ = false;
    mutable std::atomic<bool> mergedSpan_{false};
    mutable std::atomic<bool> closeContacts_{false};
    bool failedCoincidentAssembly_ = false;
    mutable std::atomic<bool> failedNearSplit_{false};
    double splitEndpointTolerance() const {
        return pass_ == BooleanPass::PreserveCoincidentEnds ? tolerance_ : 2.0 * tolerance_;
    }
    unsigned workers(std::size_t count) const {
        // I piccoli lavori fra piani non ammortizzano il lancio dei thread.
        // Le richieste esplicite e le superfici curve conservano il parallelismo.
        if (threads_ <= 0 && planarOnly_ && edgeCount_ <= 128 && count < 32) return 1;
        return threadCount(threads_);
    }
    // SP-curve delle curve d'intersezione approssimate, per curva e superficie.
    struct PCurves {
        const Surface *surface[2];
        CurvePtr<2> pcurve[2];
        double deviation;
    };
    // Risultato del passo 1 per una coppia di facce. Le coppie si calcolano
    // in parallelo, ognuna nel suo PairResult; poi si uniscono nell'ordine
    // delle coppie, come se fossero state calcolate una dopo l'altra.
    struct PairResult {
        // La coppia è immutabile durante il taglio. Prepara i contorni
        // solo per le facce effettivamente interrogate, nel task della coppia.
        std::unique_ptr<FaceClassifier> classifiers[2];
        PointLocation locate(int k, const Body &body, FaceId face, const Vec3 &point, double tolerance) {
            auto &classifier = classifiers[k];
            if (!classifier) classifier = std::make_unique<FaceClassifier>(body, face, tolerance);
            return classifier->classify(point);
        }
        std::vector<Arc> arcs;
        std::multimap<const Curve<3> *, PCurves> pcurves;
        // Superfici che coincidono solo in parte e i tagli della loro zona comune.
        std::set<std::pair<const Surface *, const Surface *>> partial;
        std::vector<IntersectionCurve> partialCuts;
        // Tagli delle zone comuni delle coppie precedenti (a cui si agganciano
        // gli estremi dei tratti comuni degli edge sulle B-spline) e se sono serviti.
        const std::vector<IntersectionCurve> *earlierCuts = nullptr;
        bool usedEarlierCuts = false;
        std::exception_ptr error;
    };
    // Tagli di ogni faccia (pezzi degli archi d'intersezione) dopo il passo 1.
    void refineFacePairs(std::vector<std::pair<FaceId, FaceId>> &pairs);
    std::map<int, PointLocation> classifySeparatedToolFaces(const SolidClassifier &target) const;
    void computeCuts(std::map<int, std::vector<Piece>> (&cuts)[2]);
    // Dagli archi di arcs_ ai tagli di ogni faccia (seconda parte di computeCuts).
    void collectCuts(std::map<int, std::vector<Piece>> (&cuts)[2]);
    bool boundaryChain(const Arc &, const Interval &, int, std::vector<Piece> &) const;
    // Un punto interno del pezzo di faccia accettato da `accept`, vicino ai
    // tratti piu' lunghi del bordo; falso se nessuno va bene.
    bool interiorPoint(const SubFace &subFace, const std::function<bool(const Vec3 &)> &accept) const;
    // Estremi quasi coincidenti degli archi resi un vertice tollerante.
    void snapNearEnds();
    // Passo 5: cucitura dei pezzi tenuti ("da girare" se il secondo e' vero).
    std::vector<SubFace> sheetPieces();
    Body assemble(const std::vector<std::pair<SubFace, bool>> &kept, bool sheetResult, BodyHistory *history = nullptr,
                  int operands = 2, bool declareCutEdges = false,
                  std::vector<std::pair<EdgeId, int>> *edgeSources = nullptr);
    void pairArcs(FaceId fa, FaceId fb, PairResult &out, bool includeTangents = false) const;
    bool coincident(const Surface &a, const Surface &b) const;
    void coincidentArcs(FaceId fa, FaceId fb, PairResult &out, bool partial = false) const;
    std::vector<Interval> coincidentRanges(const Curve<3> &curve, const Interval &range, const Surface &surface, PairResult &out) const;
    void surfaceArcs(FaceId fa, FaceId fb, PairResult &out) const;
    Box commonBounds(FaceId fa, FaceId fb) const;
    bool touchesBoth(FaceId fa, FaceId fb, const Vec3 &x, PairResult &out) const;
    void addArcs(const CurvePtr<3> &curve, const Interval &range, const std::vector<double> &parameters, FaceId fa, FaceId fb,
                 PairResult &out, const IntersectionCurve *source = nullptr, const std::vector<Snap> &snaps = {}) const;
    std::vector<Interval> splitRange(const Curve<3> &curve, const Interval &range, std::vector<double> parameters) const;
    std::vector<Interval> splitAtPoints(const Curve<3> &curve, const Interval &range, bool *near = nullptr) const;
    std::vector<SubFace> buildSubFaces(int k, FaceId f, const std::vector<Piece> &cuts) const;
    std::vector<SubFace> buildSubFacesOnce(int k, FaceId f, const std::vector<Piece> &cuts, int polygonSamples, bool useInteriorTangents = false) const;
    void finishCycle(const SurfacePtr &support, bool sense, Cycle &cycle, int polygonSamples) const;
    bool insideSubFace(const SubFace &subFace, const Vec2 &uv) const;
    Location classify(const SubFace &subFace, const SolidClassifier &other, std::vector<FaceId> *coincidentFaces = nullptr) const;
    bool keep(int k, Location location) const;
    void pairRadially(const std::vector<Vec3> &vertices, std::vector<Body::BuildEdge> &edges, std::vector<Vec3> &middles,
                      std::vector<Body::BuildFace> &faces) const;
    static void splitVertices(std::vector<Vec3> &vertices, std::vector<Body::BuildEdge> &edges, const std::vector<Body::BuildFace> &faces);

    Body bodies_[2];
    BooleanOperation operation_;
    double tolerance_, scale_ = 1.0;
    double vertexTolerance_ = 0.0;  // la piu' grande tolleranza dei vertici dei due body (file importati)
    bool unify_ = true;
    bool recordHistory_ = false;
    bool recordCoincidentCutOrigins_ = false;
    int threads_ = 0;
    bool refineToolFaceBounds_ = false;
    std::set<int> possibleToolFaces_;
    std::map<int, Box> boxes_[2];
    Box bounds_[2];
    BoxIndex faceIndex_[2], contactIndex_;
    bool planarOnly_ = true;
    std::size_t edgeCount_ = 0;
    std::vector<Arc> arcs_;
    std::vector<Vec3> vertexPoints_;
    std::multimap<const Curve<3> *, PCurves> pcurves_;
    mutable std::map<std::pair<const Surface *, const Surface *>, bool> coincident_;  // sameSurface gia' calcolati
    mutable std::mutex coincidentMutex_;
    // Superfici che coincidono solo in parte (fianchi estrusi in direzioni
    // parallele con sezioni sovrapposte in un tratto), nei due ordini.
    std::set<std::pair<const Surface *, const Surface *>> partial_;
    std::vector<IntersectionCurve> partialCuts_;
};

// --- 1. archi d'intersezione ----------------------------------------------------

std::vector<Interval> BooleanBuilder::splitRange(const Curve<3> &curve, const Interval &range, std::vector<double> parameters) const {
    const bool closed = curve.isPeriodic() && range.length() >= curve.period() - 1e-12;
    std::sort(parameters.begin(), parameters.end());
    std::vector<Interval> result;
    if (closed) {
        const double period = curve.period();
        for (double &t : parameters) t = range.lo + std::fmod(std::fmod(t - range.lo, period) + period, period);
        std::sort(parameters.begin(), parameters.end());
        std::vector<double> unique;
        for (double t : parameters)
            if (unique.empty() || distance(curve.point(t), curve.point(unique.back())) > tolerance_) unique.push_back(t);
        if (unique.size() > 1 && distance(curve.point(unique.front()), curve.point(unique.back())) <= tolerance_) unique.pop_back();
        if (unique.empty()) return {range};
        for (std::size_t i = 0; i < unique.size(); ++i)
            result.push_back({unique[i], i + 1 < unique.size() ? unique[i + 1] : unique.front() + period});
        return result;
    }
    // Punti interni distinti; un estremo del tratto vicino a uno di questi
    // viene sostituito dal punto (niente tratti lunghi quanto la tolleranza).
    for (double &t : parameters) t = range.clamp(t);
    std::sort(parameters.begin(), parameters.end());
    // Stesso punto se anche la curva tra i due parametri resta li' (una curva
    // che torna nello stesso punto dopo un giro va divisa in entrambi).
    const double endpointTolerance = splitEndpointTolerance();
    auto samePoint = [&](double s, double t) {
        const Vec3 origin = curve.point(s);
        const double gap = distance(origin, curve.point(t));
        const bool same = gap <= endpointTolerance
            && distance(origin, curve.point(0.5 * (s + t))) <= endpointTolerance;
        if (same && gap > contactResolution()) mergedSpan_ = true;
        return same;
    };
    std::vector<double> unique;
    for (double t : parameters)
        if (unique.empty() || !samePoint(unique.back(), t)) unique.push_back(t);
    if (unique.empty() || !samePoint(range.lo, unique.front())) unique.insert(unique.begin(), range.lo);
    if (!samePoint(unique.back(), range.hi) || unique.size() == 1) unique.push_back(range.hi);
    for (std::size_t i = 0; i + 1 < unique.size(); ++i) result.push_back({unique[i], unique[i + 1]});
    return result;
}

bool BooleanBuilder::coincident(const Surface &a, const Surface &b) const {
    const auto key = std::make_pair(&a, &b);
    {
        const std::lock_guard<std::mutex> lock(coincidentMutex_);
        const auto found = coincident_.find(key);
        if (found != coincident_.end()) return found->second;
    }
    bool same = sameSurface(a, b, tolerance_);
    // Piani quasi paralleli che dentro i corpi si scostano meno della
    // tolleranza (normali giuste solo all'ultimo bit, come i piani equivalenti
    // delle B-spline): lo stesso piano, come per intersectPlaneSurface.
    if (!same && isPlane(a) && isPlane(b)) {
        const Frame3 &fa = static_cast<const Plane &>(a).frame(), &fb = static_cast<const Plane &>(b).frame();
        same = norm(cross(fa.zDir(), fb.zDir())) * scale_ <= tolerance_ && std::fabs(dot(fa.zDir(), fb.origin() - fa.origin())) <= tolerance_;
    }
    const std::lock_guard<std::mutex> lock(coincidentMutex_);
    return coincident_[key] = same;
}

void BooleanBuilder::pairArcs(FaceId fa, FaceId fb, PairResult &out, bool includeTangents) const {
    const Surface &sa = *bodies_[0].face(fa).surface, &sb = *bodies_[1].face(fb).surface;
    if (coincident(sa, sb)) {
        coincidentArcs(fa, fb, out);
        return;
    }
    int k;
    if (isPlane(sa)) k = 0;
    else if (isPlane(sb)) k = 1;
    else {
        surfaceArcs(fa, fb, out);
        return;
    }
    // Per le superfici curve si privilegiano le intersezioni analitiche;
    // i casi generici restano tracciati dalla suddivisione.
    const FaceId fp = k == 0 ? fa : fb, fq = k == 0 ? fb : fa;
    const Body &bp = bodies_[k], &bq = bodies_[1 - k];
    const Plane &plane = static_cast<const Plane &>(*bp.face(fp).surface);
    const Vec3 n = plane.frame().zDir();
    const double offset = dot(n, plane.frame().origin());
    const Surface &curved = *bq.face(fq).surface;
    const SurfaceType other = curved.type();
    bool exact = other == SurfaceType::Plane || other == SurfaceType::Cylinder || other == SurfaceType::Sphere || other == SurfaceType::Extrusion;
    if (other == SurfaceType::Cone) {
        // Piano per il vertice (generatrici) o perpendicolare all'asse (cerchio): curve esatte.
        const auto &cone = static_cast<const ConicalSurface &>(curved);
        exact = std::fabs(dot(n, cone.apex()) - offset) <= tolerance_ || std::fabs(dot(n, cone.frame().zDir())) >= 1.0 - 1e-15;
    }
    if (other == SurfaceType::Torus) {
        // Il piano per l'asse taglia il raccordo in due meridiani circolari esatti.
        const auto &torus = static_cast<const ToroidalSurface &>(curved);
        exact = std::fabs(dot(n, torus.frame().zDir())) <= 1e-14
             && std::fabs(dot(n, torus.frame().origin() - plane.frame().origin())) <= 1e-12 * std::max({1.0, torus.majorRadius(), torus.minorRadius()});
    }
    if (other == SurfaceType::Revolution) {
        double angle = 0.0;
        exact = revolutionMeridianAngle(plane, static_cast<const RevolutionSurface &>(curved), tolerance_, angle);
    }
    if (!exact) {
        surfaceArcs(fa, fb, out);
        return;
    }
    PlaneSurfaceIntersection intersection = intersectPlaneSurface(plane, curved, commonBounds(fa, fb), tolerance_);
    if (intersection.coincident) throw std::domain_error("booleanOperation: superficie non piana che contiene parte di un piano");
    // Le rette di tangenza (il piano tocca la superficie senza attraversarla)
    // non dividono le facce: ogni pezzo resta tutto da una parte dell'altro solido.
    const std::size_t crossingCount = intersection.curves.size();
    if (includeTangents) {
        intersection.curves.insert(intersection.curves.end(), intersection.tangentCurves.begin(), intersection.tangentCurves.end());
        intersection.ranges.insert(intersection.ranges.end(), intersection.tangentRanges.begin(), intersection.tangentRanges.end());
    }

    for (std::size_t i = 0; i < intersection.curves.size(); ++i) {
        cancellationPoint();
        const CurvePtr<3> &curve = intersection.curves[i];
        const Interval &range = intersection.ranges[i];
        std::vector<double> parameters;
        std::vector<Snap> snaps;
        std::multimap<double, BoundaryAnchor> boundaryAnchors;
        bool anchorBudget = true;
        // Attraversamenti del bordo della faccia piana (nel piano).
        const CurvePtr<2> planar = exactPCurve(plane, curve, range, std::max(tolerance_, 1e-9 * scale_));
        if (!planar) throw std::logic_error("booleanOperation: curva d'intersezione fuori dal piano");
        for (LoopId l : bp.face(fp).loops)
            for (FinId f : bp.loopFins(l)) {
                const Edge &edge = bp.edge(bp.fin(f).edge);
                for (const CurveCurvePoint &p :
                     intersectCurves(*planar, range, *bp.fin(f).pcurve, edge.range, tolerance_).points) {
                    parameters.push_back(p.s);
                    if (pass_ == BooleanPass::BoundarySubstitution && anchorBudget && curve->type() == CurveType::Line &&
                        edge.curve->type() == CurveType::Ellipse) {
                        if (boundaryAnchors.size() == 4096) {
                            boundaryAnchors.clear();
                            anchorBudget = false;
                        } else
                            boundaryAnchors.emplace(p.s, BoundaryAnchor{k, fp, f, bp.fin(f).edge, p.t, p.s});
                    }
                }
            }
        // Attraversamenti del bordo dell'altra faccia: i suoi edge sul piano.
        for (LoopId l : bq.face(fq).loops)
            for (FinId f : bq.loopFins(l)) {
                const Edge &edge = bq.edge(bq.fin(f).edge);
                const PlaneRoots<3> roots = planeRoots<3>(*edge.curve, edge.range, n, offset, tolerance_);
                std::vector<Vec3> points;
                for (double t : roots.parameters) points.push_back(edge.curve->point(t));
                for (const Interval &piece : roots.coincident) {
                    points.push_back(edge.curve->point(piece.lo));
                    points.push_back(edge.curve->point(piece.hi));
                }
                for (const Vec3 &x : points) {
                    const CurveProjection<3> projection = projectPoint(*curve, x, range);
                    if (projection.distance > 10.0 * tolerance_ + 2.0 * edge.tolerance) continue;
                    parameters.push_back(projection.parameter);
                    // Punto sull'edge da cui la curva passa solo vicino (edge tolleranti dei file).
                    if (projection.distance > 0.1 * tolerance_)
                        snaps.push_back({projection.parameter, x, std::max(tolerance_, 1.01 * projection.distance)});
                }
            }
        const std::size_t previous = out.arcs.size();
        addArcs(curve, range, parameters, fa, fb, out, nullptr, snaps);
        for (std::size_t j = previous; j < out.arcs.size(); ++j)
            for (double endpoint : {out.arcs[j].range.lo, out.arcs[j].range.hi}) {
                const auto events = boundaryAnchors.equal_range(endpoint);
                for (auto event = events.first; event != events.second; ++event)
                    out.arcs[j].anchors.push_back(event->second);
            }
        if (i >= crossingCount) for (std::size_t j = previous; j < out.arcs.size(); ++j) out.arcs[j].tangent = true;
    }
}

// Box comune alle due facce, allargato ben oltre la tolleranza: le curve
// vengono limitate a questo box e un estremo artificiale vicino a un vertice
// vero si confonderebbe con lui.
Box BooleanBuilder::commonBounds(FaceId fa, FaceId fb) const {
    const Box &boxA = boxes_[0].at(fa.index), &boxB = boxes_[1].at(fb.index);
    Box bounds;
    for (int i = 0; i < 3; ++i) {
        cancellationPoint();
        bounds.lo[i] = std::max(boxA.lo[i], boxB.lo[i]);
        bounds.hi[i] = std::min(boxA.hi[i], boxB.hi[i]);
    }
    return bounds.padded(1e-3 * scale_ + 100.0 * tolerance_);
}

bool BooleanBuilder::touchesBoth(FaceId fa, FaceId fb, const Vec3 &x, PairResult &out) const {
    return out.locate(0, bodies_[0], fa, x, tolerance_) != PointLocation::Outside
        && out.locate(1, bodies_[1], fb, x, tolerance_) != PointLocation::Outside;
}

// Tratti della curva (divisa nei parametri dati) che stanno in entrambe le facce.
void BooleanBuilder::addArcs(const CurvePtr<3> &curve, const Interval &range, const std::vector<double> &parameters, FaceId fa,
                             FaceId fb, PairResult &out, const IntersectionCurve *source, const std::vector<Snap> &snapsIn) const {
    // Punti presi su edge tolleranti: le altre divisioni entro la loro
    // tolleranza (per esempio l'estremo della curva tracciata dallo stesso
    // punto, raffinato altrove) sono lo stesso punto; i tratti che restano tra
    // il punto e un estremo della curva cosi' vicino si scartano (sotto).
    std::vector<double> splits = parameters;
    const std::vector<Snap> &snaps = snapsIn;
    for (const Snap &snap : snaps) {
        cancellationPoint();
        const Vec3 at = curve->point(snap.parameter);
        const double reach = 2.0 * snap.tolerance + tolerance_;
        splits.erase(std::remove_if(splits.begin(), splits.end(), [&](double t) { return distance(curve->point(t), at) <= reach; }),
                     splits.end());
        splits.push_back(snap.parameter);
    }
    const auto snapAt = [&](double t) -> const Snap * {
        const Snap *best = nullptr;
        double bestGap = tolerance_;
        for (const Snap &snap : snaps) {
            cancellationPoint();
            const double gap = distance(curve->point(t), curve->point(snap.parameter));
            if (gap <= bestGap) {
                bestGap = gap;
                best = &snap;
            }
        }
        return best;
    };
    bool added = false;
    // Le curve che passano per un polo di una delle due superfici (sfera,
    // vertice del cono) vi hanno un vertice: nello spazio (u, v) il polo e'
    // una linea e l'SP-curve li' salta.
    for (const Surface *surface : {bodies_[0].face(fa).surface.get(), bodies_[1].face(fb).surface.get()})
        for (const SurfacePole &pole : surfacePoles(*surface)) {
            cancellationPoint();
            const CurveProjection<3> projection = projectPoint(*curve, pole.point, range);
            if (projection.distance <= 10.0 * tolerance_) splits.push_back(projection.parameter);
        }
    for (const Interval &piece : splitRange(*curve, range, splits)) {
        cancellationPoint();
        const Vec3 middle = curve->point(0.5 * (piece.lo + piece.hi));
        // Tratto degenere (una curva chiusa intera ha il punto medio lontano dagli estremi).
        if (distance(curve->point(piece.lo), curve->point(piece.hi)) <= tolerance_ && distance(middle, curve->point(piece.lo)) <= tolerance_)
            continue;
        // Tratti fuori dal dominio di una superficie (le curve tracciate sulle
        // B-spline possono proseguire dove la superficie e' solo estrapolata):
        // la proiezione cadrebbe sul bordo della faccia e sembrerebbero dentro.
        // Le curve d'intersezione stanno sulle due superfici entro 1e-9 (fk_marching).
        const double onSurface = 10.0 * tolerance_;
        if (!surfaceWithinTolerance(*bodies_[0].face(fa).surface, middle, onSurface)
            || !surfaceWithinTolerance(*bodies_[1].face(fb).surface, middle, onSurface))
            continue;
        const Snap *loSnap = snaps.empty() ? nullptr : snapAt(piece.lo), *hiSnap = snaps.empty() ? nullptr : snapAt(piece.hi);
        if (loSnap || hiSnap) {
            const double reach = 2.0 * std::max(loSnap ? loSnap->tolerance : 0.0, hiSnap ? hiSnap->tolerance : 0.0) + tolerance_;
            if (distance(curve->point(piece.lo), curve->point(piece.hi)) <= reach && distance(middle, curve->point(piece.lo)) <= reach) continue;
            // Tratto tra il punto sull'edge tollerante e l'estremo della curva sul
            // bordo della superficie (dove il piano taglia l'edge di striscio si
            // allungano): sta lungo il bordo della faccia, entro la tolleranza degli edge.
            bool alongBoundary = false;
            for (int k = 0; k < 2 && !alongBoundary; ++k) {
                const Body &body = bodies_[k];
                const FaceId face = k == 0 ? fa : fb;
                double edgeTolerance = 0.0;
                for (LoopId l : body.face(face).loops)
                    for (FinId f : body.loopFins(l)) edgeTolerance = std::max(edgeTolerance, body.edge(body.fin(f).edge).tolerance);
                if (edgeTolerance > tolerance_) {
                    const double reachBoundary = 2.0 * edgeTolerance;
                    alongBoundary = distanceToFaceBoundary(body, face, middle) <= reachBoundary
                                 && distanceToFaceBoundary(body, face, curve->point(piece.lo)) <= reachBoundary
                                 && distanceToFaceBoundary(body, face, curve->point(piece.hi)) <= reachBoundary;
                }
            }
            if (alongBoundary) continue;
        }
        const PointLocation in0 = out.locate(0, bodies_[0], fa, middle, tolerance_);
        if (in0 == PointLocation::Outside) continue;
        const PointLocation in1 = out.locate(1, bodies_[1], fb, middle, tolerance_);
        if (in1 == PointLocation::Outside) continue;
        Arc arc;
        arc.curve = curve;
        arc.range = piece;
        arc.face[0] = fa;
        arc.face[1] = fb;
        arc.cut[0] = in0 == PointLocation::Inside;
        arc.cut[1] = in1 == PointLocation::Inside;
        if (loSnap) {
            arc.loPoint = loSnap->point;
            arc.loTolerance = loSnap->tolerance;
        }
        if (hiSnap) {
            arc.hiPoint = hiSnap->point;
            arc.hiTolerance = hiSnap->tolerance;
        }
        out.arcs.push_back(arc);
        added = true;
    }
    if (added && source && source->pcurves[0]) {
        PCurves entry;
        entry.surface[0] = bodies_[0].face(fa).surface.get();
        entry.surface[1] = bodies_[1].face(fb).surface.get();
        entry.pcurve[0] = source->pcurves[0];
        entry.pcurve[1] = source->pcurves[1];
        entry.deviation = source->deviation;
        out.pcurves.emplace(curve.get(), std::move(entry));
    }
}

// Due cilindri di uguale raggio con assi incidenti. Sottraendo le
// equazioni implicite si ottengono i due piani bisettori degli assi.
static bool cylinderSections(const Surface &a, const Surface &b, double tolerance, SurfaceIntersection &out) {
    if (a.type() != SurfaceType::Cylinder || b.type() != SurfaceType::Cylinder) return false;
    const auto &ca = static_cast<const CylindricalSurface &>(a), &cb = static_cast<const CylindricalSurface &>(b);
    const Vec3 u = ca.frame().zDir(), v = cb.frame().zDir(), w = cross(u, v);
    const Vec3 delta = cb.frame().origin() - ca.frame().origin();
    const double r = ca.radius(), sine = norm(w);
    const double eps = std::min(tolerance, kMachineEpsilon * (64.0 * std::max({1., norm(delta), r})
                                 + norm(ca.frame().origin()) + norm(cb.frame().origin())));
    // Su assi quasi paralleli la divisione per il seno amplifica
    // il residuo. Mantenere in quel caso il tracciamento generale.
    if (sine < 0.1 || std::abs(r - cb.radius()) > eps || std::abs(dot(delta, w)) > eps * sine) return false;
    const Vec3 center = ca.frame().origin() + u * (dot(cross(delta, v), w) / dot(w, w));
    const Vec3 normal = w / sine;
    for (double sign : {-1., 1.}) {
        const Vec3 axis = normalized(u + sign*v);
        IntersectionCurve section;
        section.curve = std::make_shared<Ellipse<3>>(center, axis, normal, r / norm(cross(u, axis)), r);
        section.range = {0., kTwoPi};
        section.closed = true;
        out.curves.push_back(std::move(section));
        out.singularPoints.push_back(center + sign * r * normal);
    }
    return true;
}

// Due superfici non piane: curve d'intersezione tracciate (fk_marching) a
// partire dai punti in cui gli edge di una faccia attraversano la superficie
// dell'altra dentro di essa.
void BooleanBuilder::surfaceArcs(FaceId fa, FaceId fb, PairResult &out) const {
    std::vector<Vec3> crossings;
    std::vector<double> crossingTolerances;  // tolleranza dell'edge da cui viene il punto (-1: non viene da un edge)
    auto collect = [&](int k, FaceId self, FaceId otherFace) {
        const Body &body = bodies_[k], &other = bodies_[1 - k];
        const Surface &otherSurface = *other.face(otherFace).surface;
        for (LoopId l : body.face(self).loops)
            for (FinId f : body.loopFins(l)) {
                const Edge &edge = body.edge(body.fin(f).edge);
                const double edgeTolerance = edge.tolerance;
                if(boundedCurve(*edge.curve,edge.range)&&
                    !curveBox(*edge.curve,edge.range).padded(tolerance_+vertexTolerance_+edgeTolerance).overlaps(boxes_[1-k].at(otherFace.index)))continue;
                const auto cross = [&](const Vec3 &x) {
                    if (out.locate(1 - k, other, otherFace, x, tolerance_) == PointLocation::Outside) return;
                    crossings.push_back(x);
                    crossingTolerances.push_back(edgeTolerance);
                };
                const CurveSurfaceIntersection hits = intersectCurveSurface(*edge.curve, edge.range, otherSurface, tolerance_);
                // Un edge che giace sull'altra superficie (per esempio una
                // generatrice comune a due fianchi estrusi nella stessa
                // direzione) e' anche un tratto della curva d'intersezione:
                // i suoi estremi dividono le curve come i punti di attraversamento.
                for (const Interval &piece : hits.coincident)
                    for (double t : {piece.lo, piece.hi}) cross(edge.curve->point(t));
                for (double t : hits.parameters) cross(edge.curve->point(t));
            }
    };
    collect(0, fa, fb);
    collect(1, fb, fa);

    SurfaceIntersectionOptions options;
    options.tolerance = tolerance_;
    const Surface &surfaceA = *bodies_[0].face(fa).surface, &surfaceB = *bodies_[1].face(fb).surface;
    SurfaceIntersection intersection;
    if (!cylinderSections(surfaceA, surfaceB, tolerance_, intersection))
        intersection = intersectSurfaces(surfaceA, surfaceB, commonBounds(fa, fb), crossings, options);
    if (intersection.coincident) {
        // Solo i fianchi estrusi in direzioni parallele (le rette agli estremi
        // della striscia comune sono gia' tra le curve).
        GeneralizedCylinder ga, gb;
        const Surface &sa = *bodies_[0].face(fa).surface, &sb = *bodies_[1].face(fb).surface;
        const bool parallel = generalizedCylinder(sa, ga) && generalizedCylinder(sb, gb) && norm(cross(ga.direction, gb.direction)) <= 1e-12;
        const bool spline = sa.type() == SurfaceType::BSpline || sb.type() == SurfaceType::BSpline;
        if (!parallel && !spline && !coaxialRotational(sa, sb, tolerance_))
            throw std::domain_error("booleanOperation: superfici non piane coincidenti in parte non gestite");
        // Tagli della zona comune (linee di nodo): gli estremi dei tratti
        // comuni degli edge vi si agganciano (dove una B-spline si separa
        // dall'altra con continuita' alta lo scarto cresce lentamente).
        for (const IntersectionCurve &cut : intersection.curves) out.partialCuts.push_back(cut);
        out.partial.insert({&sa, &sb});
        out.partial.insert({&sb, &sa});
        coincidentArcs(fa, fb, out, true);
    }
    // Contatti di ordine superiore (le seconde forme non bastano a decidere):
    // su un anello attorno al punto, sulla superficie A, la distanza con segno
    // da B non cambia segno se le superfici si toccano soltanto (contatto
    // isolato: non divide le facce). Se cambia ne partono rami: vanno bene
    // solo se una curva tracciata passa per il punto (lo divide come un
    // incrocio); un tracciamento fermato vicino al punto lascerebbe il taglio aperto.
    for (const Vec3 &x : intersection.tangentPoints) {
        cancellationPoint();
        const PointLocation onFaceA = out.locate(0, bodies_[0], fa, x, tolerance_);
        const PointLocation onFaceB = out.locate(1, bodies_[1], fb, x, tolerance_);
        if (onFaceA == PointLocation::Outside || onFaceB == PointLocation::Outside) continue;
        const Vec3 n = faceNormal(surfaceA, true, x, tolerance_);
        const Vec3 e1 = normalized(std::fabs(n.x()) < 0.9 ? cross(n, Vec3(1, 0, 0)) : cross(n, Vec3(0, 1, 0))), e2 = cross(n, e1);
        bool positive = false, negative = false;
        for (double radius : {1e-4 * scale_, 1e-3 * scale_, 1e-2 * scale_})
            for (int k = 0; k < 32; ++k) {
                const double angle = kTwoPi * k / 32.0;
                const Vec3 onA = projectPoint(surfaceA, x + radius * (std::cos(angle) * e1 + std::sin(angle) * e2)).point;
                const SurfaceProjection onB = projectPoint(surfaceB, onA);
                const double d = dot(onA - onB.point, normalAt(surfaceB, onB.u, onB.v));
                positive = positive || d > tolerance_;
                negative = negative || d < -tolerance_;
            }
        if (!positive || !negative) continue;
        bool through = false;
        for (const IntersectionCurve &curve : intersection.curves) {
            cancellationPoint();
            const CurveProjection<3> projection = projectPoint(*curve.curve, x, curve.range);
            const double margin = 1e-6 * curve.range.length();
            through = through || (projection.distance <= 10.0 * tolerance_ && (curve.closed || (projection.parameter > curve.range.lo + margin
                                                                                               && projection.parameter < curve.range.hi - margin)));
        }
        // Rami che arrivano nel punto (completati dal tracciamento): almeno due estremi.
        int ends = 0;
        for (const IntersectionCurve &curve : intersection.curves)
            if (!curve.closed)
                for (double t : {curve.range.lo, curve.range.hi}) ends += distance(curve.curve->point(t), x) <= 10.0 * tolerance_;
        through = through || ends >= 2;
        // L'anello appartiene alle superfici illimitate e puo' vedere rami che
        // non diventano un taglio nelle facce finite. Gli edge hanno gia'
        // fornito i semi e le divisioni necessarie: se il tracciamento non ha
        // prodotto ne' un ramo passante ne' due estremi, resta un contatto e
        // non deve far fallire tutta l'operazione (caso tipico della testa di
        // una sweep appoggiata al bordo del solido bersaglio).
        if (!through) continue;
        crossings.push_back(x);
    }
    // Contatti isolati e rette di tangenza non dividono le facce; nei punti
    // in cui due rami si incrociano le curve vanno spezzate.
    for (const Vec3 &x : intersection.singularPoints)
        if (touchesBoth(fa, fb, x, out)) crossings.push_back(x);

    // Curve che si incrociano tra loro (punti di tangenza delle superfici
    // non segnalati dal tracciamento, per esempio i cerchi di Villarceau di un
    // piano bitangente a un toro, tracciati come curve chiuse): i punti
    // comuni, dalle SP-curve su una superficie non periodica se c'e'.
    const Surface *surfaces[2] = {bodies_[0].face(fa).surface.get(), bodies_[1].face(fb).surface.get()};
    const int flat = !surfaces[0]->isUPeriodic() && !surfaces[0]->isVPeriodic() ? 0 : 1;
    for (std::size_t i = 0; i < intersection.curves.size(); ++i)
        for (std::size_t j = i + 1; j < intersection.curves.size(); ++j) {
            cancellationPoint();
            const IntersectionCurve &ci = intersection.curves[i], &cj = intersection.curves[j];
            if (!ci.pcurves[flat] || !cj.pcurves[flat]) continue;
            const Surface &surface = *surfaces[flat];
            std::vector<CurvePtr<2>> images{cj.pcurves[flat]};
            for (int d = 0; d < 2; ++d) {
                const bool periodic = d == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
                if (!periodic) continue;
                const double period = d == 0 ? surface.uPeriod() : surface.vPeriod();
                const std::size_t n = images.size();
                for (std::size_t m = 0; m < n; ++m)
                    for (double shift : {-period, period}) {
                        Vec2 offset;
                        offset[d] = shift;
                        images.push_back(translatedCurve<2>(images[m], offset));
                    }
            }
            for (const CurvePtr<2> &image : images)
                for (const CurveCurvePoint &p : intersectCurves(*ci.pcurves[flat], ci.range, *image, cj.range, tolerance_).points) {
                    const Vec3 x = ci.curve->point(p.s);
                    // Gli estremi comuni (due curve che finiscono nello stesso punto) sono gia' vertici.
                    bool atEnd = false;
                    for (const IntersectionCurve *c : {&ci, &cj})
                        for (double t : {c->range.lo, c->range.hi}) atEnd = atEnd || distance(x, c->curve->point(t)) <= 100.0 * tolerance_;
                    if (!atEnd && distance(x, cj.curve->point(p.t)) <= 10.0 * tolerance_ && touchesBoth(fa, fb, x, out)) crossings.push_back(x);
                }
        }

    crossingTolerances.resize(crossings.size(), -1.0);
    for (const IntersectionCurve &curve : intersection.curves) {
        cancellationPoint();
        std::vector<double> parameters = curve.splitParameters;
        std::vector<Snap> snaps;
        for (std::size_t i = 0; i < crossings.size(); ++i) {
            cancellationPoint();
            const Vec3 &x = crossings[i];
            const CurveProjection<3> projection = projectPoint(*curve.curve, x, curve.range);
            const double edgeTolerance = crossingTolerances[i];
            if (projection.distance > 10.0 * tolerance_ + 2.0 * std::max(edgeTolerance, 0.0)) continue;
            parameters.push_back(projection.parameter);
            // Punto su un edge da cui la curva passa solo vicino (edge tolleranti dei
            // file, o curve che si fermano entro la tolleranza): il vertice e' il
            // punto sull'edge, lo stesso per le curve delle facce vicine.
            if (edgeTolerance >= 0.0 && projection.distance > 0.1 * tolerance_)
                snaps.push_back({projection.parameter, x, std::max(tolerance_, 1.01 * projection.distance)});
        }
        addArcs(curve.curve, curve.range, parameters, fa, fb, out, &curve, snaps);
    }
}

// Facce sulla stessa superficie (complanari, cilindri coassiali dello stesso
// raggio, fianchi estrusi dalla stessa curva): il bordo di ciascuna, dove
// passa dentro l'altra, la taglia. Gli attraversamenti tra i due bordi si
// cercano nello spazio (u, v) della faccia tagliata, con le SP-curve degli
// edge dell'altra portate su quella superficie (sulle superfici periodiche
// anche spostate di un periodo).
// Tratti della curva che stanno sulla superficie. Un cerchio coassiale con
// una superficie di rivoluzione ci sta tutto o per niente.
std::vector<Interval> BooleanBuilder::coincidentRanges(const Curve<3> &curve, const Interval &range, const Surface &surface, PairResult &out) const {
    if (curve.type() == CurveType::Circle) {
        const auto &circle = static_cast<const Circle<3> &>(curve);
        const Vec3 normal = cross(circle.xAxis(), circle.yAxis());
        if (coaxialRotational(CylindricalSurface(Frame3(circle.center(), normal, circle.xAxis()), circle.radius()), surface, tolerance_)) {
            for (double f : {0.0, 0.37, 0.71})
                if (!surfaceWithinTolerance(surface, curve.point(range.lo + f * range.length()), tolerance_)) return {};
            return {range};
        }
    }
    if (surface.type() != SurfaceType::BSpline) return intersectCurveSurface(curve, range, surface, tolerance_).coincident;
    // B-spline: gli estremi si agganciano anche ai tagli della zona comune.
    std::vector<std::pair<CurvePtr<3>, Interval>> snap;
    if (out.earlierCuts)
        for (const IntersectionCurve &cut : *out.earlierCuts) snap.emplace_back(cut.curve, cut.range);
    for (const IntersectionCurve &cut : out.partialCuts) snap.emplace_back(cut.curve, cut.range);
    const auto ranges = curveOnSurface(curve, range, surface, tolerance_, snap);
    // I tagli precedenti servono solo ad agganciare una transizione
    // sopra/fuori. Su un edge interamente sopra o fuori nessun aggancio
    // viene consultato: ripetere la coppia in sequenza era inutile.
    if (!ranges.empty() && !(ranges.size() == 1 && ranges[0].lo == range.lo && ranges[0].hi == range.hi))
        out.usedEarlierCuts = true;
    return ranges;
}

void BooleanBuilder::coincidentArcs(FaceId fa, FaceId fb, PairResult &out, bool partial) const {
    const bool identicalParameters=sameSurfaceParameterization(*bodies_[0].face(fa).surface,*bodies_[1].face(fb).surface);
    for (int k = 0; k < 2; ++k) {
        cancellationPoint();
        const FaceId fx = k == 0 ? fa : fb, fy = k == 0 ? fb : fa;
        const Body &bx = bodies_[k], &by = bodies_[1 - k];
        const Surface &surface = *bx.face(fx).surface;
        std::unique_ptr<FaceParameterClassifier> knownUV;
        if(identicalParameters)knownUV=std::make_unique<FaceParameterClassifier>(bx,fx,tolerance_);
        const double accept = std::max(tolerance_, 1e-9 * scale_);
        for (LoopId l : by.face(fy).loops)
            for (FinId f : by.loopFins(l)) {
                const Edge &fullEdge = by.edge(by.fin(f).edge);
                if(boundedCurve(*fullEdge.curve,fullEdge.range)&&
                    !curveBox(*fullEdge.curve,fullEdge.range).padded(accept+vertexTolerance_+fullEdge.tolerance).overlaps(boxes_[k].at(fx.index)))continue;
                // Superfici coincidenti in parte: solo i tratti dell'edge che stanno sull'altra.
                std::vector<Interval> ranges{fullEdge.range};
                if (partial) ranges = coincidentRanges(*fullEdge.curve, fullEdge.range, surface, out);
                for (const Interval &range : ranges) {
                Edge edge = fullEdge;
                edge.range = range;
                // Tratto degenere; un edge chiuso (il cerchio intero di una
                // rivoluzione) ha gli estremi uguali ma il punto medio lontano.
                if (!(range.length() > 0.0)
                    || (distance(edge.curve->point(range.lo), edge.curve->point(range.hi)) <= tolerance_
                        && distance(edge.curve->point(range.lo), edge.curve->point(0.5 * (range.lo + range.hi))) <= tolerance_))
                    continue;
                CurvePtr<2> pcurve;
                if (identicalParameters) pcurve = by.fin(f).pcurve;
                if (!pcurve) pcurve = exactPCurve(surface, edge.curve, edge.range, accept);
                if (!pcurve && !isPlane(surface)) pcurve = fitPCurve(surface, edge.curve, edge.range, std::min(accept, pCurveTolerance()));
                bool clippingOnly = false;
                if (!pcurve && partial) {
                    // Il tratto comune del carrier puo' iniziare fuori dal
                    // ritaglio della faccia, nella fascia della connessione.
                    // Per trovare il taglio basta un'immagine temporanea
                    // entro quel budget; ogni arco conservato viene poi
                    // ricontrollato con il normale budget SP-curve.
                    pcurve = fitPCurve(surface, edge.curve, edge.range, accept);
                    clippingOnly = bool(pcurve);
                }
                if (!pcurve) throw std::logic_error("booleanOperation: edge fuori dalla superficie coincidente (E" +
                    std::to_string(by.fin(f).edge.index) + " operando " + std::to_string(1-k) + ", F" +
                    std::to_string(fx.index) + " operando " + std::to_string(k) + ", intervallo " +
                    std::to_string(range.lo) + ".." + std::to_string(range.hi) + (partial ? ", parziale)" : ")"));
                if (identicalParameters && by.fin(f).pcurve) {
                    PCurves entry;
                    entry.surface[0]=&surface;entry.surface[1]=by.face(fy).surface.get();
                    entry.pcurve[0]=pcurve;entry.pcurve[1]=pcurve;
                    entry.deviation=by.fin(f).pcurveTolerance;
                    out.pcurves.emplace(edge.curve.get(),std::move(entry));
                }
                std::vector<CurvePtr<2>> images{pcurve};
                for (int d = 0; d < 2; ++d) {
                    const bool periodic = d == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
                    if (!periodic) continue;
                    const double period = d == 0 ? surface.uPeriod() : surface.vPeriod();
                    const std::size_t count = images.size();
                    for (std::size_t i = 0; i < count; ++i)
                        for (double shift : {-period, period}) {
                            Vec2 offset;
                            offset[d] = shift;
                            images.push_back(translatedCurve<2>(images[i], offset));
                        }
                }
                std::vector<double> parameters;
                for (LoopId lx : bx.face(fx).loops)
                    for (FinId fxFin : bx.loopFins(lx)) {
                        const Edge &other = bx.edge(bx.fin(fxFin).edge);
                        for (const CurvePtr<2> &image : images)
                            for (const CurveCurvePoint &p : intersectCurves(*image, edge.range, *bx.fin(fxFin).pcurve, other.range, tolerance_).points)
                                parameters.push_back(p.s);
                        // Un vertice del bordo sull'edge: l'edge vi esce o vi entra
                        // nella faccia anche se le intersezioni con i due edge del
                        // vertice cadono appena fuori dai loro tratti.
                        const Vertex &vertex = bx.vertex(bx.finStart(fxFin));
                        const CurveProjection<3> onEdge = projectPoint(*edge.curve, vertex.point, edge.range);
                        if (onEdge.distance <= std::max(tolerance_, vertex.tolerance)) parameters.push_back(onEdge.parameter);
                    }
                for (const Interval &piece : splitRange(*edge.curve, edge.range, parameters)) {
                    const Vec3 middle = edge.curve->point(0.5 * (piece.lo + piece.hi));
                    const PointLocation location = knownUV?knownUV->classify(pcurve->point(.5*piece.lo+.5*piece.hi))
                        :classifyPointOnFace(bx,fx,middle,tolerance_);
                    if (location == PointLocation::Outside) continue;
                    if (clippingOnly && !fitPCurve(surface, edge.curve, piece, std::min(accept, pCurveTolerance())))
                        throw std::logic_error("booleanOperation: arco conservato fuori dalla superficie coincidente");
                    Arc arc;
                    arc.curve = edge.curve;
                    arc.range = piece;
                    arc.face[k] = fx;
                    arc.face[1 - k] = fy;
                    arc.cut[k] = location == PointLocation::Inside;
                    arc.coplanar = true;
                    arc.tolerance = fullEdge.tolerance;
                    out.arcs.push_back(arc);
                }
                }
            }
    }
}

// --- 2. divisione di edge e archi ---------------------------------------------------

std::vector<Interval> BooleanBuilder::splitAtPoints(const Curve<3> &curve, const Interval &range, bool *near) const {
    const Box box = curveBox(curve, range).padded(tolerance_);
    const Vec3 a = curve.point(range.lo), b = curve.point(range.hi);
    const double endpointTolerance = splitEndpointTolerance();
    std::vector<double> parameters;
    for (int candidate : contactIndex_.query(box)) {
        cancellationPoint();
        const Vec3 &x = vertexPoints_[candidate];
        if (distance(x, a) <= endpointTolerance || distance(x, b) <= endpointTolerance) continue;
        // Per dividere basta sapere se esiste una proiezione entro tolleranza.
        // Scartare prima i tratti lontani evita di cercarne inutilmente il
        // minimo globale. Per i candidati vicini resta la proiezione originale,
        // compresa la sua scelta fra minimi equidistanti.
        if (curve.type() != CurveType::Line && curve.type() != CurveType::Circle
            && projectPointCandidatesWithin(curve, x, range, tolerance_).empty()) continue;
        const CurveProjection<3> projection = projectPoint(curve, x, range);
        if (projection.distance > tolerance_) continue;
        // Vicino a una tangenza un estremo può proiettarsi su due rami
        // distinti entro il budget di cucitura, creando un falso nodo.
        // Se la divisione fallisce, riprova con la precisione geometrica
        // per i tagli interni. La cucitura degli estremi resta invariata.
        if (projection.distance > linearResolution()) {
            if (pass_ == BooleanPass::GeometricSplits) continue;
            if (near) *near = true;
        }
        parameters.push_back(projection.parameter);
    }
    std::sort(parameters.begin(), parameters.end());
    std::vector<Interval> result;
    double start = range.lo;
    for (double t : parameters) {
        cancellationPoint();
        const Vec3 point = curve.point(t);
        if (distance(point, curve.point(start)) <= endpointTolerance || distance(point, b) <= endpointTolerance) continue;
        result.push_back({start, t});
        start = t;
    }
    result.push_back({start, range.hi});
    return result;
}

// --- 3. divisione delle facce -----------------------------------------------------

void BooleanBuilder::finishCycle(const SurfacePtr &support, bool sense, Cycle &cycle, int samples) const {
    const Surface &surface = *support;
    const double period = surface.isUPeriodic() ? surface.uPeriod() : 0.0;
    const double periodV = surface.isVPeriodic() ? surface.vPeriod() : 0.0;
    std::vector<Vec2> &polygon = cycle.polygon;
    if (isPlane(surface)) {
        const Frame3 &frame = static_cast<const Plane &>(surface).frame();
        for (const Piece &piece : cycle.pieces)
            for (int j = 0; j < samples; ++j) {
                const Vec3 local = frame.toLocal(piece.pointAt(double(j) / samples));
                polygon.push_back(Vec2(local.x(), local.y()));
            }
        polygon.push_back(polygon.front());
    } else {
        // Ogni tratto dal suo punto medio (proiezione) verso gli estremi, poi
        // spostato di periodi interi per attaccarsi al precedente. In un polo
        // u non e' definito: vale il limite lungo il tratto, e tra un tratto
        // che arriva nel polo e il successivo che ne riparte il contorno
        // cammina lungo la linea del polo, nel verso che lascia il dominio a sinistra.
        const std::vector<SurfacePole> poles = surfacePoles(surface);
        const double acceptOnSurface = 10.0 * tolerance_ + 1e-9 * scale_;
        Vec2 start, end;
        double startNear = 0.0, endNear = 0.0;  // u dei campioni vicini agli estremi
        int startPole = -1, endPole = -1;
        bool endTop = false;
        auto walk = [&](const Vec2 &from, double to, double v) {
            for (int i = 0; i < 8; ++i) polygon.push_back(Vec2(from[0] + (to - from[0]) * i / 8.0, v));
        };
        for (std::size_t p = 0; p < cycle.pieces.size(); ++p) {
            cancellationPoint();
            const Piece &piece = cycle.pieces[p];
            // Edge tolleranti dei file; gli estremi presi su un edge tollerante
            // possono cadere appena oltre il bordo della superficie.
            const double accept = std::max({acceptOnSurface, 1.01 * piece.tolerance, 10.0 * std::max(piece.loTolerance, piece.hiTolerance)});
            std::vector<Vec2> uvs(samples + 1);
            const int middle = samples / 2;
            // Le inversioni sul bordo non dipendono dagli altri tratti.
            // Riusa solo coordinate grezze, prima dei raccordi ai poli e
            // degli avvolgimenti periodici specifici di questo ciclo.
            const bool cache = reuse_ && reuse_->accuracy == linearResolution() && piece.sourcePCurve
                && surface.type() == SurfaceType::BSpline && samples <= 256;
            bool found = false;
            if (cache) {
                std::lock_guard<std::mutex> lock(reuse_->mutex);
                const auto it = reuse_->traces.find(piece.sourcePCurve.get());
                if (it != reuse_->traces.end()) {
                    const auto &v = it->second;
                    if (v.surface == support && v.curve == piece.curve && v.forward == piece.forward
                        && v.range.lo == piece.range.lo && v.range.hi == piece.range.hi
                        && v.scale == scale_ && v.accept == accept && v.uv.size() == uvs.size()) {
                        uvs = v.uv;
                        found = true;
                    }
                }
            }
            if (!found) {
                // Una cucitura NURBS ha due immagini UV dello stesso punto 3D.
                // La fin sorgente individua il lato corretto; la proiezione globale
                // da sola sceglierebbe sempre lo stesso lato per entrambi gli usi.
                if (piece.sourcePCurve) {
                    uvs[middle] = piece.sourcePCurve->point(piece.middleParameter());
                } else {
                    const SurfaceProjection projection = projectPoint(surface, piece.pointAt(0.5));
                    uvs[middle] = Vec2(projection.u, projection.v);
                }
                for (int j = middle + 1; j <= samples; ++j) {
                    uvs[j] = uvs[j - 1];
                    if (!invertPoint(surface, piece.pointAt(double(j) / samples), uvs[j], accept, scale_))
                        throw std::domain_error("booleanOperation: bordo di una faccia fuori dalla superficie");
                }
                for (int j = middle; j-- > 0;) {
                    uvs[j] = uvs[j + 1];
                    if (!invertPoint(surface, piece.pointAt(double(j) / samples), uvs[j], accept, scale_))
                        throw std::domain_error("booleanOperation: bordo di una faccia fuori dalla superficie");
                }
                if (cache) {
                    std::lock_guard<std::mutex> lock(reuse_->mutex);
                    if (reuse_->traces.size() < 1024)
                        reuse_->traces[piece.sourcePCurve.get()] = {support, piece.curve, piece.sourcePCurve,
                            piece.range, piece.forward, scale_, accept, uvs};
                }
            }
            const int poleStart = poleIndex(poles, piece.start(), tolerance_), poleEnd = poleIndex(poles, piece.end(), tolerance_);
            if (poleStart >= 0) uvs[0] = Vec2(2.0 * uvs[1][0] - uvs[2][0], poles[poleStart].v);
            if (poleEnd >= 0) uvs[samples] = Vec2(2.0 * uvs[samples - 1][0] - uvs[samples - 2][0], poles[poleEnd].v);
            Vec2 shift;
            if (p == 0) {
                start = uvs[0];
                startNear = uvs[1][0];
                startPole = poleStart;
            } else {
                for (int d = 0; d < 2; ++d) {
                    const double periodD = d == 0 ? period : periodV;
                    if (periodD > 0.0) shift[d] = periodD * std::round((end[d] - uvs[0][d]) / periodD);
                }
                if (endPole >= 0 && endPole == poleStart && period > 0.0) {
                    const double target = poleWalk(end[0], uvs[0][0], period, endTop, sense, endNear, uvs[1][0]);
                    shift[0] = target - uvs[0][0];
                    walk(end, target, poles[endPole].v);
                }
            }
            for (int j = 0; j < samples; ++j) polygon.push_back(uvs[j] + shift);
            end = uvs[samples] + shift;
            endNear = uvs[samples - 1][0] + shift[0];
            endPole = poleEnd;
            endTop = poleEnd >= 0 && uvs[samples - 1][1] < poles[poleEnd].v;
        }
        // Chiusura (anche questa puo' passare per un polo).
        Vec2 closing = end;
        if (endPole >= 0 && endPole == startPole && period > 0.0) {
            closing[0] = poleWalk(end[0], start[0], period, endTop, sense, endNear, startNear);
            walk(end, closing[0], poles[endPole].v);
        }
        polygon.push_back(closing);
    }
    const double du = polygon.back()[0] - polygon.front()[0], dv = polygon.back()[1] - polygon.front()[1];
    polygon.pop_back();
    cycle.wrap = period > 0.0 ? int(std::lround(du / period)) : 0;
    cycle.wrapV = periodV > 0.0 ? int(std::lround(dv / periodV)) : 0;
    double area = 0.0, vdu = 0.0, udv = 0.0;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        cancellationPoint();
        Vec2 a = polygon[i], b = polygon[(i + 1) % polygon.size()];
        if (i + 1 == polygon.size()) b += Vec2(cycle.wrap * period, cycle.wrapV * periodV);  // chiusura di un ciclo avvolto
        for (int d = 0; d < 2; ++d) {
            cycle.lower[d] = std::min(cycle.lower[d], a[d]);
            cycle.upper[d] = std::max(cycle.upper[d], a[d]);
        }
        area += cross(a, b);
        vdu += 0.5 * (a[1] + b[1]) * (b[0] - a[0]);
        udv += 0.5 * (a[0] + b[0]) * (b[1] - a[1]);
    }
    cycle.area = 0.5 * area * (sense ? 1.0 : -1.0);  // positiva per i contorni esterni
    cycle.meanV = cycle.wrap != 0 ? vdu / (cycle.wrap * period) : 0.0;
    cycle.meanU = cycle.wrapV != 0 ? udv / (cycle.wrapV * periodV) : 0.0;
}

// Semiretta nello spazio (u, v) contro i poligoni dei cicli (verticale, o
// orizzontale se la verticale non ne incontra: i cicli avvolti in v del toro
// sono linee verticali): il primo attraversamento sopra (o sotto) dice da
// che parte sta il dominio. Nelle direzioni periodiche la semiretta fa il
// giro. Nessun attraversamento: dentro solo se il dominio non ha contorno esterno.
bool rayInside(const std::vector<const Cycle *> &cycles, const Vec2 &uv, const double periods[2], double sign, bool whole) {
    // La semiretta orizzontale serve solo ai cicli avvolti in v (verticali).
    bool vertical = false;
    for (const Cycle *cycle : cycles) vertical = vertical || cycle->wrapV != 0;
    for (int along : {1, 0}) {  // along: coordinata che varia lungo la semiretta
        if (along == 0 && !vertical) break;
        const int across = 1 - along;
        const double period = periods[across], periodAlong = periods[along];
        double above = 1e300, below = -1e300;
        int aboveOrientation = 0, belowOrientation = 0;
        for (const Cycle *cycle : cycles) {
            cancellationPoint();
            // Fuori dalla proiezione trasversale non può esserci alcun
            // attraversamento. Mantieni la stessa convenzione aperta a sinistra.
            if (period == 0. && (uv[across] <= cycle->lower[across] || uv[across] > cycle->upper[across]))
                continue;
            const std::vector<Vec2> &polygon = cycle->polygon;
            for (std::size_t i = 0; i < polygon.size(); ++i) {
                Vec2 a = polygon[i], b = polygon[(i + 1) % polygon.size()];
                if (i + 1 == polygon.size()) b += Vec2(cycle->wrap * periods[0], cycle->wrapV * periods[1]);
                if (a[across] == b[across]) continue;
                const double lo = std::min(a[across], b[across]), hi = std::max(a[across], b[across]);
                int kLo = 0, kHi = 0;
                if (period > 0.0) {
                    kLo = int(std::floor((lo - uv[across]) / period)) - 1;
                    kHi = int(std::ceil((hi - uv[across]) / period)) + 1;
                }
                for (int k = kLo; k <= kHi; ++k) {
                    const double c = uv[across] + k * period;
                    if (!(c > lo && c <= hi)) continue;
                    double value = a[along] + (b[along] - a[along]) * (c - a[across]) / (b[across] - a[across]);
                    // Verso del dominio: con la semiretta verticale, un tratto che
                    // avanza in u ha il dominio sopra; con quella orizzontale, un
                    // tratto che avanza in v ha il dominio a sinistra (u minori).
                    const int orientation = (b[across] > a[across] ? 1 : -1) * int(sign) * (along == 1 ? 1 : -1);
                    // Direzione periodica lungo la semiretta: il valore piu' vicino sopra e sotto.
                    if (periodAlong > 0.0) {
                        double up = value + periodAlong * std::ceil((uv[along] - value) / periodAlong);
                        if (up <= uv[along]) up += periodAlong;
                        const double down = up - periodAlong;
                        if (up < above) {
                            above = up;
                            aboveOrientation = orientation;
                        }
                        if (down > below) {
                            below = down;
                            belowOrientation = orientation;
                        }
                        continue;
                    }
                    if (value > uv[along] && value < above) {
                        above = value;
                        aboveOrientation = orientation;
                    } else if (value <= uv[along] && value > below) {
                        below = value;
                        belowOrientation = orientation;
                    }
                }
            }
        }
        if (aboveOrientation != 0) return aboveOrientation < 0;
        if (belowOrientation != 0) return belowOrientation > 0;
    }
    return whole;
}

bool BooleanBuilder::insideSubFace(const SubFace &subFace, const Vec2 &uv) const {
    const Face &face = bodies_[subFace.body].face(subFace.face);
    std::vector<const Cycle *> cycles;
    for (const Cycle &cycle : subFace.cycles) cycles.push_back(&cycle);
    const double periods[2] = {face.surface->isUPeriodic() ? face.surface->uPeriod() : 0.0,
                               face.surface->isVPeriodic() ? face.surface->vPeriod() : 0.0};
    return rayInside(cycles, uv, periods, face.sense ? 1.0 : -1.0, subFace.whole);
}

// La superficie degenera in un punto (polo della sfera, vertice del cono,
// estremo del meridiano sull'asse) alla quota v?
bool poleAt(const Surface &surface, double v) {
    try {
        for (double u : {0.3, 2.1, 4.4}) {
            cancellationPoint();
            Vec3 d[4];
            surface.evaluate(u, v, 1, d);
            if (norm(d[Surface::derivativeIndex(1, 0, 1)]) > 1e-9 * (1.0 + norm(d[0]))) return false;
        }
        return true;
    } catch (const std::exception &) {
        return false;
    }
}

// I cicli si confrontano nello spazio (u, v) come poligoni: se sono troppo
// grossolani rispetto alla distanza tra due cicli (una corona sottile attorno
// a un cerchio grande: la freccia delle corde supera la larghezza) la
// divisione non riesce, e si ripete con poligoni via via piu' fitti.
std::vector<SubFace> BooleanBuilder::buildSubFaces(int k, FaceId f, const std::vector<Piece> &cuts) const {
    for (int samples : {24, 96, 384, 1536}) {
        cancellationPoint();
        try {
            auto result = [&] {
                try {
                    return buildSubFacesOnce(k, f, cuts, samples);
                } catch (const UndefinedBoundaryDirection &) {
                    // Al limite superiore di un trim il jet usuale può
                    // appartenere alla campata successiva ed essere nullo.
                    return buildSubFacesOnce(k, f, cuts, samples, true);
                }
            }();
            if (recordHistory_ && result.size() == 1) {
                // Il bordo resta esattamente quello originale: identita' degli
                // edge, verso e intervalli noti durante il taglio, senza
                // riconoscere geometricamente il corpo gia' costruito.
                using Boundary = std::tuple<int, bool, double, double>;
                std::multiset<Boundary> before, after;
                for (LoopId loop : bodies_[k].face(f).loops)
                    for (FinId id : bodies_[k].loopFins(loop)) {
                        const Fin &fin = bodies_[k].fin(id);
                        const auto &range = bodies_[k].edge(fin.edge).range;
                        before.emplace(fin.edge.index, fin.sense, range.lo, range.hi);
                    }
                for (const Cycle &cycle : result.front().cycles)
                    for (const Piece &piece : cycle.pieces)
                        after.emplace(piece.source.index, piece.forward, piece.range.lo, piece.range.hi);
                result.front().unchanged = before == after;
            }
            return result;
        } catch (const std::domain_error &error) {
            if (samples == 1536) throw std::domain_error(std::string(error.what()) + " (F" +
                std::to_string(f.index) + " operando " + std::to_string(k) + ")");
        }
    }
    return {};
}

std::vector<SubFace> BooleanBuilder::buildSubFacesOnce(int k, FaceId f, const std::vector<Piece> &cuts, int polygonSamples, bool useInteriorTangents) const {
    const Body &body = bodies_[k];
    const Face &face = body.face(f);
    const Surface &surface = *face.surface;

    // Semilati: pezzi di bordo nel verso della fin, tagli nei due versi.
    bool nearSplit = false;
    std::vector<Piece> halfEdges;
    for (LoopId l : face.loops)
        for (FinId finId : body.loopFins(l)) {
            cancellationPoint();
            const Fin &fin = body.fin(finId);
            const Edge &edge = body.edge(fin.edge);
            // Tolleranza degli estremi: del vertice, dell'edge (checkBody accetta
            // lo scarto curva-vertice entro la piu' grande) e lo scarto effettivo.
            const Vertex &startVertex = body.vertex(body.edgeStart(fin.edge)), &endVertex = body.vertex(body.edgeEnd(fin.edge));
            const double startTolerance = std::max({startVertex.tolerance, edge.tolerance, 1.01 * distance(startVertex.point, edge.curve->point(edge.range.lo))});
            const double endTolerance = std::max({endVertex.tolerance, edge.tolerance, 1.01 * distance(endVertex.point, edge.curve->point(edge.range.hi))});
            for (const Interval &range : splitAtPoints(*edge.curve, edge.range, &nearSplit)) {
                Piece piece;
                piece.source = fin.edge;
                piece.sourceFin = finId;
                piece.sourcePCurve = fin.pcurve;
                piece.curve = edge.curve;
                piece.range = range;
                piece.forward = fin.sense;
                piece.tolerance = edge.tolerance;
                if (range.lo == edge.range.lo && startTolerance > tolerance_) {
                    piece.loVertex = startVertex.point;
                    piece.loTolerance = startTolerance;
                }
                if (range.hi == edge.range.hi && endTolerance > tolerance_) {
                    piece.hiVertex = endVertex.point;
                    piece.hiTolerance = endTolerance;
                }
                halfEdges.push_back(piece);
            }
        }
    bool hasSeam = false;
    for (LoopId loop : face.loops)
        for (FinId id : body.loopFins(loop)) {
            const Edge &edge = body.edge(body.fin(id).edge);
            hasSeam = hasSeam || (edge.forward.valid() && edge.backward.valid()
                && body.finFace(edge.forward) == f && body.finFace(edge.backward) == f);
        }
    if (cuts.empty() && hasSeam) {
        // Nessun taglio attraversa la faccia: conserva i suoi loop ordinati.
        // Ricostruirli dal solo grafo 3D confonde i due lati della cucitura
        // e crea un falso ciclo avanti/indietro di area nulla. I bordi restano
        // suddivisi nei punti condivisi con le altre facce della booleana.
        SubFace kept;
        kept.body = k;
        kept.face = f;
        std::size_t offset = 0;
        for (LoopId loop : face.loops) {
            Cycle cycle;
            for (FinId finId : body.loopFins(loop))
                while (offset < halfEdges.size() && halfEdges[offset].sourceFin == finId)
                    cycle.pieces.push_back(halfEdges[offset++]);
            finishCycle(face.surface, face.sense, cycle, polygonSamples);
            kept.cycles.push_back(std::move(cycle));
        }
        return {std::move(kept)};
    }
    for (const Piece &cut : cuts) {
        cancellationPoint();
        halfEdges.push_back(cut);
        halfEdges.push_back(cut.reversed());
    }

    std::vector<Vec3> nodes;
    std::vector<double> nodeTolerances;
    auto nodeOf = [&](const Vec3 &p, double tolerance) {
        for (std::size_t i = 0; i < nodes.size(); ++i)
            if (distance(nodes[i], p) <= std::max({tolerance_, tolerance, nodeTolerances[i]})) {
                if (tolerance > nodeTolerances[i]) {  // un vertice tollerante fa da nodo
                    nodes[i] = p;
                    nodeTolerances[i] = tolerance;
                }
                return int(i);
            }
        nodes.push_back(p);
        nodeTolerances.push_back(tolerance);
        return int(nodes.size()) - 1;
    };
    std::vector<int> from, to;
    {
        // Tagli che finiscono nel nodo da cui partono e sono lunghi al piu'
        // quanto la sua tolleranza (tra un punto su un edge tollerante e il
        // punto della curva accanto): non tagliano nulla.
        // Prima i nodi tolleranti, dal piu' tollerante: un punto entro la
        // tolleranza di un vertice vi si unisce anche se viene prima nell'elenco.
        std::vector<std::pair<double, Vec3>> tolerant;
        for (const Piece &piece : halfEdges) {
            cancellationPoint();
            if (piece.startTolerance() > tolerance_) tolerant.emplace_back(piece.startTolerance(), piece.startNode());
            if (piece.endTolerance() > tolerance_) tolerant.emplace_back(piece.endTolerance(), piece.endNode());
        }
        std::stable_sort(tolerant.begin(), tolerant.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        for (const auto &[tolerance, point] : tolerant) nodeOf(point, tolerance);
        // Anche i pezzi di bordo cosi' corti (un edge che il piano taglia
        // entro la tolleranza del vertice) spariscono nel nodo.
        std::vector<Piece> kept;
        for (const Piece &piece : halfEdges) {
            cancellationPoint();
            const int a = nodeOf(piece.startNode(), piece.startTolerance()), b = nodeOf(piece.endNode(), piece.endTolerance());
            // Un lato dell'operando può avere estremi distinti riuniti
            // da nodeOf anche senza tagli in splitRange. Se la costruzione
            // fallisce, riprova dagli operandi con i contatti separati.
            if (a == b && piece.source.valid() && distance(piece.start(), piece.end()) > contactResolution())
                closeContacts_ = true;
            if (a == b && nodeTolerances[std::size_t(a)] > tolerance_
                && distance(piece.start(), piece.middle()) <= 2.0 * std::max({tolerance_, nodeTolerances[std::size_t(a)]}))
                continue;
            kept.push_back(piece);
            from.push_back(a);
            to.push_back(b);
        }
        halfEdges = std::move(kept);
    }
    const std::size_t count = halfEdges.size();
    std::vector<std::vector<int>> outgoing(nodes.size());
    for (std::size_t h = 0; h < count; ++h) outgoing[from[h]].push_back(int(h));

    // Angoli attorno alla normale della faccia in ogni nodo.
    std::vector<Vec3> normals(nodes.size()), references(nodes.size());
    std::vector<double> startAngle(count);
    auto project = [](const Vec3 &d, const Vec3 &n) { return d - dot(d, n) * n; };
    auto angleOf = [&](int node, const Vec3 &direction) {
        const Vec3 d = project(direction, normals[node]);
        return std::atan2(dot(cross(references[node], d), normals[node]), dot(references[node], d));
    };
    std::vector<bool> useChords(nodes.size(), false);
    for (std::size_t v = 0; v < nodes.size(); ++v) {
        cancellationPoint();
        if (outgoing[v].empty()) continue;
        const Piece &first = halfEdges[outgoing[v].front()];
        const Vec3 toward = first.pointAt(0.01);
        normals[v] = faceNormal(surface, face.sense, nodes[v], tolerance_, &toward);
        const Vec3 tangent = first.startTangent(useInteriorTangents);
        Vec3 reference = project(tangent, normals[v]);
        if (squaredNorm(reference) == 0.0) {
            if (!useInteriorTangents) throw UndefinedBoundaryDirection{};
            // A singular node can project to another incident span with
            // a normal parallel to this edge. Use the same face on the
            // interior side of the outgoing piece for its tangent plane.
            if (squaredNorm(tangent) > 0.0 && squaredNorm(toward - first.start()) > 0.0) {
                normals[v] = faceNormal(surface, face.sense, toward, tolerance_);
                reference = project(tangent, normals[v]);
            }
        }
        references[v] = normalized(reference);
        // Direzioni uscenti e (girate) entranti dal bordo: se due coincidono (tratti
        // tangenti nel nodo) l'ordine si decide con le corde.
        std::vector<double> angles;
        for (int h : outgoing[v]) angles.push_back(angleOf(int(v), halfEdges[h].startTangent(useInteriorTangents)));
        for (std::size_t h = 0; h < count; ++h)  // i tagli entranti hanno il gemello tra gli uscenti
            if (to[h] == int(v) && !halfEdges[h].cut) angles.push_back(angleOf(int(v), -halfEdges[h].endTangent(useInteriorTangents)));
        for (std::size_t i = 0; i < angles.size(); ++i)
            for (std::size_t j = i + 1; j < angles.size(); ++j) {
                const double gap = std::fabs(std::remainder(angles[i] - angles[j], kTwoPi));
                if (gap < 1e-6) useChords[v] = true;  // anche le tangenze approssimate delle curve tracciate
            }
    }
    // Direzione di partenza: la tangente, oppure (tangenze) la corda verso un
    // punto del tratto a una distanza fissa dal nodo, la stessa per tutti i
    // tratti del nodo (a una frazione fissa della lunghezza due cerchi
    // tangenti di raggio diverso darebbero la stessa corda).
    std::vector<double> lengths(count), reach(nodes.size(), 1e300), shortestAt(nodes.size(), 1e300);
    for (std::size_t h = 0; h < count; ++h) {
        cancellationPoint();
        const Piece &piece = halfEdges[h];
        lengths[h] = distance(piece.start(), piece.pointAt(0.25)) + distance(piece.pointAt(0.25), piece.middle())
                   + distance(piece.middle(), piece.pointAt(0.75)) + distance(piece.pointAt(0.75), piece.end());
        reach[from[h]] = std::min(reach[from[h]], 1e-3 * lengths[h]);
        reach[to[h]] = std::min(reach[to[h]], 1e-3 * lengths[h]);
        shortestAt[from[h]] = std::min(shortestAt[from[h]], lengths[h]);
        shortestAt[to[h]] = std::min(shortestAt[to[h]], lengths[h]);
    }
    // Nodi tolleranti (vertici dei file, punti presi su edge tolleranti): vicino
    // al nodo le curve possono passare dall'altra parte del bordo entro la
    // tolleranza e le tangenti ingannano; l'ordine si decide con le corde verso
    // punti ben oltre la tolleranza.
    for (std::size_t v = 0; v < nodes.size(); ++v)
        if (nodeTolerances[v] > tolerance_ && shortestAt[v] < 1e300) {
            useChords[v] = true;
            reach[v] = std::min(0.25 * shortestAt[v], std::max(reach[v], 20.0 * nodeTolerances[v]));
        }
    auto startDirection = [&](int h) {
        const Piece &piece = halfEdges[h];
        if (!useChords[from[h]]) return piece.startTangent(useInteriorTangents);
        return piece.pointAt(reach[from[h]] / lengths[h]) - piece.start();
    };
    auto endDirection = [&](int h) {
        const Piece &piece = halfEdges[h];
        if (!useChords[to[h]]) return -piece.endTangent(useInteriorTangents);
        return piece.pointAt(1.0 - reach[to[h]] / lengths[h]) - piece.end();
    };
    for (std::size_t h = 0; h < count; ++h) startAngle[h] = angleOf(from[h], startDirection(int(h)));

    auto isTwin = [&](int a, int b) {
        const Piece &p = halfEdges[a], &q = halfEdges[b];
        return p.curve == q.curve && p.range.lo == q.range.lo && p.range.hi == q.range.hi
            && p.forward != q.forward;
    };
    auto next = [&](int h) {
        const int v = to[h];
        const double reverse = angleOf(v, endDirection(h));
        int best = -1;
        double bestRotation = 1e300;
        for (int o : outgoing[v]) {
            cancellationPoint();
            double rotation = std::fmod(reverse - startAngle[o], kTwoPi);
            if (rotation < 0.0) rotation += kTwoPi;
            // Tornare indietro (lo stesso tratto nell'altro verso): solo se non
            // c'e' altro. Con le corde i due angoli possono differire di un arrotondamento.
            if (rotation <= 1e-12 || rotation >= kTwoPi - 1e-12 || isTwin(o, h)) rotation = kTwoPi;
            if (rotation < bestRotation) {
                bestRotation = rotation;
                best = o;
            }
        }
        return best;
    };

    // Ai contatti di ordine superiore due corde molto corte possono essere
    // separate meno dell'errore della curva tracciata. L'ordine angolare puo'
    // allora mandare due archi entranti sullo stesso uscente, pur avendo un
    // grafo bilanciato. Allontana il campione SOLO nei nodi tangenti con una
    // successione non biunivoca; non cambiare l'ordine dei nodi gia' regolari.
    std::vector<int> successors(count), predecessors(count);
    for (int pass = 0;; ++pass) {
        cancellationPoint();
        std::fill(predecessors.begin(), predecessors.end(), 0);
        for (std::size_t h = 0; h < count; ++h) {
            cancellationPoint();
            const int n = next(int(h));
            successors[h] = n;
            if (n >= 0) ++predecessors[std::size_t(n)];
        }
        if (pass == 5) break;
        bool changed = false;
        for (std::size_t v = 0; v < nodes.size(); ++v) {
            cancellationPoint();
            if (!useChords[v]) continue;
            bool ambiguous = false;
            for (int h : outgoing[v]) ambiguous = ambiguous || predecessors[std::size_t(h)] != 1;
            const double larger = std::min(0.1 * shortestAt[v], 4.0 * reach[v]);
            if (ambiguous && larger > reach[v]) {
                reach[v] = larger;
                changed = true;
            }
        }
        if (!changed) break;
        for (std::size_t h = 0; h < count; ++h) startAngle[h] = angleOf(from[h], startDirection(int(h)));
    }

    // Un solo taglio interno che arriva nel mezzo di una fin divide il
    // bordo in due tratti. I due cicli devono passare da quel bordo al
    // taglio e viceversa. La tangente di un'intersezione approssimata
    // vicino all'estremo può invece puntare sul lato esterno del trim.
    for (std::size_t v = 0; v < nodes.size(); ++v) {
        cancellationPoint();
        const auto &out = outgoing[v];
        if (out.size() != 2 || (predecessors[out[0]] == 1 && predecessors[out[1]] == 1)
            || halfEdges[out[0]].cut == halfEdges[out[1]].cut) continue;
        const int cutOut = halfEdges[out[0]].cut ? out[0] : out[1];
        const int rimOut = halfEdges[out[0]].cut ? out[1] : out[0];
        int rimIn = -1, cutIn = -1, incomingCount = 0;
        for (std::size_t h = 0; h < count; ++h) {
            if (to[h] != int(v)) continue;
            ++incomingCount;
            (halfEdges[h].cut ? cutIn : rimIn) = int(h);
        }
        if (incomingCount != 2 || rimIn < 0 || cutIn < 0 || !isTwin(cutIn, cutOut)
            || halfEdges[rimIn].sourceFin != halfEdges[rimOut].sourceFin) continue;
        successors[rimIn] = cutOut;
        successors[cutIn] = rimOut;
    }

    std::vector<Cycle> cycles;
    std::vector<bool> used(count, false);
    // Un ciclo che passa due volte per lo stesso nodo (due fori o due pezzi
    // che si toccano in un punto) si divide in due cicli.
    // Sul toro pero' un contorno che si tocca in un nodo e si scompone in
    // due cicli avvolti nelle due direzioni (i cerchi di Villarceau di un
    // piano bitangente) delimita un disco "pizzicato": resta un ciclo solo.
    const bool doublyPeriodic = surface.isUPeriodic() && surface.isVPeriodic();
    auto measureCycle = [&](const std::vector<int> &sequence) {
        Cycle probe;
        for (int h : sequence) probe.pieces.push_back(halfEdges[h]);
        finishCycle(face.surface, face.sense, probe, polygonSamples);
        return probe;
    };
    auto windsBothWays = [&](const std::vector<int> &sequence) {
        const auto probe = measureCycle(sequence);
        return probe.wrap != 0 && probe.wrapV != 0;
    };
    // Se il bordo esterno di una faccia piana tocca un foro in un
    // solo nodo tangente, il contorno passa due volte per quel nodo.
    // Scinderlo in due cicli duplicherebbe il vertice comune.
    auto tangentHole = [&](const std::vector<int> &inner, const std::vector<int> &outer) {
        const int node = from[inner.front()];
        if (!isPlane(surface) || !useChords[node]) return false;
        const Vec3 point = halfEdges[inner.front()].start();
        auto singleVisit = [&](const std::vector<int> &part) {
            int visits = 0;
            for (int h : part) {
                if (from[h] == node) {
                    ++visits;
                    if (visits > 1 || distance(halfEdges[h].start(), point) > linearResolution()) return false;
                }
                if (to[h] == node && distance(halfEdges[h].end(), point) > linearResolution()) return false;
            }
            return visits == 1;
        };
        if (!singleVisit(inner) || !singleVisit(outer)) return false;
        std::set<int> seen;
        for (int h : inner) seen.insert(from[h]);
        for (int h : outer) if (from[h] != node && seen.count(from[h])) return false;
        const double a = measureCycle(inner).area, b = measureCycle(outer).area;
        return a * b < 0 && a + b > 0;
    };
    // All'autointersezione trasversale di un taglio chiuso, il giro
    // esterno segue entrambi i lobi. Spezzarlo in due cicli cancellerebbe
    // i due angoli tra lobi diversi, separando il vertice in assemblaggio.
    // Escludi i ritorni sul gemello, le tangenze e i nodi del bordo.
    auto crossesItself = [&](int h, int k) {
        const int v = from[h];
        const Piece &p = halfEdges[h], &q = halfEdges[k];
        return outgoing[v].size() == 4 && !useChords[v] && p.cut && q.cut
            && p.curve == q.curve && (p.range.hi == q.range.lo || q.range.hi == p.range.lo)
            && distance(p.start(), p.end()) <= linearResolution()
            && distance(q.start(), q.end()) <= linearResolution()
            && distance(p.start(), q.start()) <= linearResolution();
    };
    // Nei poli un contorno che ci ripassa (i rami di un contatto di ordine
    // superiore nel polo, tangenti tra loro) non si divide: nello spazio
    // (u, v) i suoi passaggi sono tratti distinti della linea del polo.
    const std::vector<SurfacePole> facePoles = surfacePoles(surface);
    std::function<void(const std::vector<int> &)> addCycle = [&](const std::vector<int> &sequence) {
        for (std::size_t i = 0; i < sequence.size(); ++i)
            for (std::size_t j = i + 1; j < sequence.size(); ++j)
                if (from[sequence[i]] == from[sequence[j]] && poleIndex(facePoles, nodes[from[sequence[i]]], tolerance_) < 0) {
                    std::vector<int> inner(sequence.begin() + i, sequence.begin() + j), outer(sequence.begin(), sequence.begin() + i);
                    outer.insert(outer.end(), sequence.begin() + j, sequence.end());
                    if (doublyPeriodic && (windsBothWays(inner) || windsBothWays(outer))) continue;
                    if (tangentHole(inner, outer)) continue;
                    if (sequence.size() == 2 && crossesItself(sequence[i], sequence[j])) continue;
                    addCycle(inner);
                    addCycle(outer);
                    return;
                }
        // Taglio isolato dentro la faccia (percorso avanti e indietro, per
        // esempio dove l'altro solido la tocca lungo una retta): non divide nulla.
        bool slit = true;
        for (int h : sequence) {
            cancellationPoint();
            bool twin = false;
            for (int g : sequence)
                twin = twin || (g != h && halfEdges[h].cut && halfEdges[g].cut && distance(halfEdges[h].start(), halfEdges[g].end()) <= tolerance_
                                && distance(halfEdges[h].end(), halfEdges[g].start()) <= tolerance_
                                && distance(halfEdges[h].middle(), halfEdges[g].middle()) <= 10.0 * tolerance_);
            // Basta un tratto privo di gemello per escludere un taglio
            // ripercorso. Evita le valutazioni quadratiche dei tratti restanti.
            if (!twin) {
                slit = false;
                break;
            }
        }
        if (slit) return;
        Cycle cycle;
        for (int h : sequence) cycle.pieces.push_back(halfEdges[h]);
        finishCycle(face.surface, face.sense, cycle, polygonSamples);
        cycles.push_back(std::move(cycle));
    };
    for (std::size_t start = 0; start < count; ++start) {
        cancellationPoint();
        if (used[start]) continue;
        std::vector<int> sequence;
        int h = int(start);
        for (std::size_t guard = 0;; ++guard) {
            cancellationPoint();
            if (guard > count || h < 0 || used[h]) {
                if (nearSplit) failedNearSplit_.store(true);
                throw std::domain_error("booleanOperation: divisione di una faccia non riuscita");
            }
            used[h] = true;
            sequence.push_back(h);
            h = successors[h];
            if (h == int(start)) break;
        }
        addCycle(sequence);
    }

    // Raggruppamento: contorni esterni con i loro fori; sulle superfici
    // periodiche anche fasce tra due cicli avvolti (o tra un ciclo e un polo,
    // o attraverso il taglio di una direzione periodica); sulle superfici
    // chiuse anche "tutto meno i fori".
    const double periods[2] = {surface.isUPeriodic() ? surface.uPeriod() : 0.0, surface.isVPeriodic() ? surface.vPeriod() : 0.0};
    const double sign = face.sense ? 1.0 : -1.0;
    std::vector<int> outers, holes, wrapU, wrapV;
    for (std::size_t i = 0; i < cycles.size(); ++i) {
        cancellationPoint();
        const Cycle &cycle = cycles[i];
        if (std::abs(cycle.wrap) > 1 || std::abs(cycle.wrapV) > 1) throw std::domain_error("booleanOperation: ciclo avvolto piu' volte");
        if (cycle.wrap != 0 && cycle.wrapV != 0) throw std::domain_error("booleanOperation: ciclo avvolto nelle due direzioni del toro non gestito");
        if (cycle.wrap != 0) wrapU.push_back(int(i));
        else if (cycle.wrapV != 0) wrapV.push_back(int(i));
        else (cycle.area > 0.0 ? outers : holes).push_back(int(i));
    }
    std::vector<SubFace> result;
    std::vector<std::vector<int>> members;
    std::vector<bool> wholeMember;
    for (int o : outers) {
        cancellationPoint();
        members.push_back({o});
        wholeMember.push_back(false);
    }
    const std::size_t bandStart = members.size();
    // Superficie chiusa: dove non ci sono contorni resta tutta la superficie.
    const Interval vDomain = surface.vDomain();
    const bool poleLow = vDomain.isFinite() && poleAt(surface, vDomain.lo), poleHigh = vDomain.isFinite() && poleAt(surface, vDomain.hi);
    const bool closedSurface = periods[0] > 0.0 && (periods[1] > 0.0 || (poleLow && poleHigh));
    // Fasce: `list` ordinata lungo la direzione trasversale; `side` +1 se il
    // dominio sta verso le quote maggiori, -1 verso le minori.
    auto bands = [&](std::vector<int> list, const std::function<double(int)> &level, const std::function<int(int)> &side, bool cyclic,
                     bool closedBelow, bool closedAbove) {
        std::sort(list.begin(), list.end(), [&](int a, int b) {
            const double gap = level(a) - level(b);
            if (std::fabs(gap) > 1e-9 * (1.0 + std::fabs(level(a)))) return gap < 0.0;
            return side(a) < side(b);  // a pari quota prima chi chiude la fascia inferiore
        });
        std::size_t start = 0, end = list.size();
        if (!list.empty() && side(list.front()) < 0) {
            // Dominio sotto il primo ciclo: fino al polo, o (direzione periodica) oltre il taglio fino all'ultimo.
            if (cyclic && side(list.back()) > 0) {
                members.push_back({list.back(), list.front()});
                wholeMember.push_back(false);
                --end;
            } else if (closedBelow) {
                members.push_back({list.front()});
                wholeMember.push_back(false);
            } else {
                throw std::domain_error("booleanOperation: fascia non chiusa su una superficie periodica");
            }
            ++start;
        }
        if (end > start && side(list[end - 1]) > 0) {
            if (!closedAbove) throw std::domain_error("booleanOperation: fascia non chiusa su una superficie periodica");
            members.push_back({list[end - 1]});
            wholeMember.push_back(false);
            --end;
        }
        if ((end - start) % 2) throw std::domain_error("booleanOperation: cicli avvolti spaiati");
        for (std::size_t i = start; i < end; i += 2) {
            cancellationPoint();
            if (side(list[i]) != 1 || side(list[i + 1]) != -1) throw std::domain_error("booleanOperation: fascia non chiusa su una superficie periodica");
            members.push_back({list[i], list[i + 1]});
            wholeMember.push_back(false);
        }
    };
    if (!wrapU.empty()) {
        // Poli: vertice del cono sopra o sotto i cicli, estremi del dominio in v.
        bool below = poleLow, above = poleHigh;
        if (surface.type() == SurfaceType::Cone) {
            const auto &cone = static_cast<const ConicalSurface &>(surface);
            const double apex = -cone.referenceRadius() / std::sin(cone.semiAngle());
            double lowest = 1e300, highest = -1e300;
            for (int c : wrapU) {
                lowest = std::min(lowest, cycles[c].meanV);
                highest = std::max(highest, cycles[c].meanV);
            }
            below = apex < lowest;
            above = apex > highest;
        }
        bands(wrapU, [&](int c) { return cycles[c].meanV; }, [&](int c) { return int(sign) * cycles[c].wrap; }, periods[1] > 0.0, below, above);
    }
    if (!wrapV.empty())
        bands(wrapV, [&](int c) { return cycles[c].meanU; }, [&](int c) { return -int(sign) * cycles[c].wrapV; }, periods[0] > 0.0, false, false);
    int implicitWhole = -1;
    auto wholeOne = [&]() {
        if (implicitWhole < 0) {
            if (!closedSurface) throw std::domain_error("booleanOperation: foro fuori da ogni contorno");
            members.push_back({});
            wholeMember.push_back(true);
            implicitWhole = int(members.size()) - 1;
        }
        return implicitWhole;
    };
    std::vector<detail::CyclePointIndex::Point> cyclePoints;
    if (!holes.empty()) for (std::size_t c=0;c<cycles.size();++c)
        for (const Vec2 &point:cycles[c].polygon) cyclePoints.push_back({point,int(c)});
    const detail::CyclePointIndex cyclePointIndex(std::move(cyclePoints));
    for (int h : holes) {
        cancellationPoint();
        // Punto appena dentro il dominio del foro (a sinistra del ciclo
        // nell'orientamento della faccia): un punto sul foro stesso starebbe
        // anche sul bordo di un eventuale disco con lo stesso contorno.
        // Il lato scelto e' il piu' lontano dagli altri cicli (dove il foro
        // tocca un altro ciclo i poligoni sono troppo grossolani).
        const std::vector<Vec2> &polygon = cycles[h].polygon;
        std::size_t longest = 0;
        double bestClearance = -1.0;
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            cancellationPoint();
            const Vec2 a = polygon[i], b = polygon[(i + 1) % polygon.size()];
            if (!(distance(a, b) > 0.0)) continue;
            const Vec2 middle = 0.5 * (a + b);
            double clearance = 1e300;
            // Il minimo può solo diminuire con le copie periodiche.
            for (int su : {0, -1, 1})
                for (int sv : {0, -1, 1})
                    if (clearance > bestClearance && (su == 0 || periods[0] > 0.0) && (sv == 0 || periods[1] > 0.0))
                        clearance=std::min(clearance,cyclePointIndex.nearest(middle,h,Vec2(su*periods[0],sv*periods[1])));
            if (clearance > bestClearance) {
                bestClearance = clearance;
                longest = i;
            }
        }
        const Vec2 a = polygon[longest], b = polygon[(longest + 1) % polygon.size()];
        const Vec2 probe = 0.5 * (a + b) + (1e-3 * sign) * perpendicular(b - a);
        int best = -1;
        double bestArea = 1e300;
        for (std::size_t m = 0; m < members.size(); ++m) {
            cancellationPoint();
            if (wholeMember[m]) continue;
            std::vector<const Cycle *> boundary;
            for (int c : members[m]) boundary.push_back(&cycles[c]);
            // Il punto del foro deve stare nella regione delimitata dal solo contorno.
            if (!rayInside(boundary, probe, periods, sign, false)) continue;
            const double size = m < bandStart ? cycles[members[m][0]].area : 1e299;
            if (size < bestArea) {
                bestArea = size;
                best = int(m);
            }
        }
        if (best < 0) best = wholeOne();
        members[best].push_back(h);
    }
    // Nessun ciclo (faccia senza bordo e senza tagli): la superficie intera.
    if (cycles.empty()) {
        if (!closedSurface) throw std::domain_error("booleanOperation: faccia senza bordo su una superficie aperta");
        wholeOne();
    }
    for (std::size_t m = 0; m < members.size(); ++m) {
        cancellationPoint();
        SubFace subFace;
        subFace.body = k;
        subFace.face = f;
        subFace.whole = wholeMember[m];
        for (int c : members[m]) subFace.cycles.push_back(cycles[c]);
        result.push_back(std::move(subFace));
    }
    return result;
}

// --- 4. classificazione --------------------------------------------------------------

bool BooleanBuilder::interiorPoint(const SubFace &subFace, const std::function<bool(const Vec3 &)> &accept) const {
    const Face &face = bodies_[subFace.body].face(subFace.face);
    const Surface &surface = *face.surface;
    // Punti interni vicino ai tratti del bordo, dai piu' lunghi, a varie
    // frazioni del tratto: se uno cade su un contatto con l'altro solido (una
    // retta di tangenza, un bordo complanare) si prova il successivo.
    std::vector<std::pair<double, const Piece *>> pieces;
    for (const Cycle &cycle : subFace.cycles)
        for (const Piece &piece : cycle.pieces)
            pieces.emplace_back(distance(piece.start(), piece.middle()) + distance(piece.middle(), piece.end()), &piece);
    std::sort(pieces.begin(), pieces.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    if (pieces.size() > 4) pieces.resize(4);
    if (pieces.empty()) {
        // Superficie intera senza bordo: punti qualsiasi della superficie.
        const Interval u = surface.uDomain(), v = surface.vDomain();
        for (double a : {0.13, 0.51, 0.77, 0.29})
            for (double b : {0.37, 0.61, 0.19}) {
                const Vec3 x = surface.point(u.lo + a * u.length(), v.lo + b * v.length());
                if (accept(x)) return true;
            }
        return false;
    }
    for (const auto &[length, piece] : pieces)
        for (double fraction : {0.5, 0.31, 0.69, 0.17, 0.83}) {
            cancellationPoint();
            const double t = piece->forward ? piece->range.lo + fraction * piece->range.length() : piece->range.hi - fraction * piece->range.length();
            const Vec3 x = piece->curve->point(t);
            const Vec3 w = normalized(cross(faceNormal(surface, face.sense, x), normalized(piece->tangentAt(t))));
            for (double epsilon = std::min(0.05 * length, 1e-2 * scale_); epsilon > 2.0 * tolerance_; epsilon *= 0.25) {
                const SurfaceProjection projection = projectPoint(surface, x + epsilon * w);
                Vec2 uv(projection.u, projection.v);
                if (isPlane(surface)) {
                    const Vec3 local = static_cast<const Plane &>(surface).frame().toLocal(projection.point);
                    uv = Vec2(local.x(), local.y());
                }
                if (insideSubFace(subFace, uv) && accept(projection.point)) return true;
            }
        }
    return false;
}

Location BooleanBuilder::classify(const SubFace &subFace, const SolidClassifier &other, std::vector<FaceId> *coincidentFaces) const {
    if (coincidentFaces) coincidentFaces->clear();
    const Body &body = bodies_[subFace.body], &otherBody = bodies_[1 - subFace.body];
    const Face &face = body.face(subFace.face);
    const Surface &surface = *face.surface;
    auto inward = [&](const Piece &piece, Vec3 &x) {
        const double t = piece.middleParameter();
        x = piece.curve->point(t);
        const Vec3 n = faceNormal(surface, face.sense, x);
        return normalized(cross(n, normalized(piece.tangentAt(t))));
    };

    // Facce dell'altro body sulla stessa superficie: prima di tutto si guarda
    // se il pezzo ci sta sopra (le regole locali darebbero dentro/fuori a caso).
    std::vector<FaceId> coplanar;
    for (int candidate : faceIndex_[1 - subFace.body].query(boxes_[subFace.body].at(subFace.face.index).padded(vertexTolerance_))) {
        const FaceId g(candidate);
        if (coincident(surface, *otherBody.face(g).surface) || partial_.count({&surface, otherBody.face(g).surface.get()}))
            coplanar.push_back(g);
    }

    auto interiorPoints = [&](const std::function<bool(const Vec3 &)> &accept) { return interiorPoint(subFace, accept); };

    if (!coplanar.empty()) {
        Location on = Location::Out;
        bool found = false;
        const bool ok = interiorPoints([&](const Vec3 &z) {
            std::vector<FaceId> origins;
            for (FaceId g : coplanar) {
                // Coincidenza in parte: il punto deve stare anche sull'altra superficie.
                if (partial_.count({&surface, otherBody.face(g).surface.get()}) && !surfaceWithinTolerance(*otherBody.face(g).surface, z, tolerance_))
                    continue;
                const PointLocation location = classifyPointOnFace(otherBody, g, z, tolerance_);
                if (location == PointLocation::Boundary) return false;
                if (location == PointLocation::Inside) {
                    const Face &gface = otherBody.face(g);
                    const double d = dot(faceNormal(*gface.surface, gface.sense, z), faceNormal(surface, face.sense, z));
                    on = d > 0.0 ? Location::OnSame : Location::OnOpposite;
                    found = true;
                    if (coincidentFaces) origins.push_back(g);
                }
            }
            if (coincidentFaces) *coincidentFaces = std::move(origins);
            return true;
        });
        if (!ok) {
            // Una lente più stretta del passo minimo di interiorPoint
            // può non contenere alcun punto classificabile a questa scala.
            closeContacts_ = true;
            throw std::domain_error("booleanOperation: classificazione di un pezzo complanare non riuscita");
        }
        if (found) return on;
    }

    // Regola locale: verso della faccia dell'altro body che produce il taglio.
    for (const Cycle &cycle : subFace.cycles)
        for (const Piece &piece : cycle.pieces) {
            cancellationPoint();
            // Solo dove la faccia che taglia passa davvero (non se il taglio e'
            // sul suo bordo: li' puo' finire, o proseguire in una faccia tangente).
            if (!piece.cut || piece.coplanar || !piece.partnerCrosses) continue;
            Vec3 at;
            const Vec3 into = inward(piece, at);
            const Face &partner = otherBody.face(piece.partner);
            const double d = dot(into, faceNormal(*partner.surface, partner.sense, at));
            if (std::fabs(d) > 1e-6) return d < 0.0 ? Location::In : Location::Out;
        }

    // Altrimenti un raggio da un punto interno.
    Location result = Location::Out;
    const bool ok = interiorPoints([&](const Vec3 &z) {
        const PointLocation location = other.classify(z);
        if (location == PointLocation::Boundary) return false;
        result = location == PointLocation::Inside ? Location::In : Location::Out;
        return true;
    });
    if (!ok) {
        if (isPlane(surface)) closeContacts_ = true;
        throw std::domain_error("booleanOperation: classificazione di un pezzo di faccia non riuscita");
    }
    return result;
}

bool BooleanBuilder::keep(int k, Location location) const {
    if (bodies_[k].isSheet()) {
        // Lamina contro solido: la parte dentro (intersezione, bordo compreso) o fuori (differenza).
        if (operation_ == BooleanOperation::Intersect) return location != Location::Out;
        return location == Location::Out;
    }
    switch (operation_) {
    case BooleanOperation::Unite:
        return location == Location::Out || (k == 0 && location == Location::OnSame);
    case BooleanOperation::Intersect:
        return location == Location::In || (k == 0 && location == Location::OnSame);
    case BooleanOperation::Subtract:
        return k == 0 ? (location == Location::Out || location == Location::OnOpposite) : location == Location::In;
    }
    return false;
}

// --- 5. assemblaggio --------------------------------------------------------------------

// Un vertice in cui si toccano pezzi altrimenti separati (due solidi o due
// fori che si toccano in un punto) ha piu' "ombrelli" di facce attorno: ogni
// angolo di faccia (fin che arriva, fin che parte) si collega agli angoli
// delle facce vicine attraverso gli edge. Ogni ombrello oltre al primo prende
// un vertice suo, nello stesso punto: la topologia resta una varieta'.
void BooleanBuilder::splitVertices(std::vector<Vec3> &vertices, std::vector<Body::BuildEdge> &edges,
                                   const std::vector<Body::BuildFace> &faces) {
    auto endOf = [&](const Body::BuildFin &fin) { return fin.sense ? edges[fin.edge].end : edges[fin.edge].start; };
    // Su un edge chiuso i due estremi geometricamente coincidenti
    // possono appartenere a ventagli diversi. Ogni estremo collega
    // solo i due angoli che lo usano sui lati opposti dello spigolo.
    using End = std::pair<int, bool>;  // indice dell'edge, estremo finale
    struct Corner {
        int vertex;
        End in, out;
    };
    std::vector<Corner> corners;
    for (const Body::BuildFace &face : faces)
        for (const std::vector<Body::BuildFin> &loop : face.loops)
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Body::BuildFin &in = loop[i], &out = loop[(i + 1) % loop.size()];
                corners.push_back({endOf(in), {in.edge, in.sense}, {out.edge, !out.sense}});
            }
    std::vector<int> parent(corners.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = int(i);
    std::function<int(int)> find = [&](int i) { return parent[i] == i ? i : parent[i] = find(parent[i]); };
    std::vector<std::array<int, 2>> byEnd(edges.size(), {-1, -1});
    for (std::size_t i = 0; i < corners.size(); ++i)
        for (const End &end : {corners[i].in, corners[i].out}) {
            cancellationPoint();
            int &other = byEnd[end.first][end.second];
            if (other < 0) other = int(i);
            else parent[find(int(i))] = find(other);
        }
    std::map<int, std::vector<int>> umbrellas;  // vertice -> radici degli ombrelli
    for (std::size_t i = 0; i < corners.size(); ++i) {
        cancellationPoint();
        std::vector<int> &roots = umbrellas[corners[i].vertex];
        const int root = find(int(i));
        if (std::find(roots.begin(), roots.end(), root) == roots.end()) roots.push_back(root);
    }
    for (const auto &[vertex, roots] : umbrellas)
        for (std::size_t u = 1; u < roots.size(); ++u) {
            cancellationPoint();
            const int copy = int(vertices.size());
            vertices.push_back(vertices[vertex]);
            for (std::size_t i = 0; i < corners.size(); ++i) {
                if (corners[i].vertex != vertex || find(int(i)) != roots[u]) continue;
                // L'edge che arriva finisce qui, quello che parte comincia qui.
                for (const auto &[e, last] : {corners[i].in, corners[i].out})
                    (last ? edges[e].end : edges[e].start) = copy;
            }
        }
}

// Un edge usato da piu' di due fin (due solidi che si toccano lungo uno
// spigolo, senza attraversarsi) si divide in edge distinti: attorno
// all'edge le facce si ordinano per angolo e si accoppiano quelle che
// delimitano lo stesso settore di materiale. Il risultato resta una varieta'
// (due shell che si toccano), come se i solidi fossero appena staccati.
void BooleanBuilder::pairRadially(const std::vector<Vec3> &, std::vector<Body::BuildEdge> &edges, std::vector<Vec3> &middles,
                                  std::vector<Body::BuildFace> &faces) const {
    struct Use {
        std::size_t face, loop, fin;
    };
    std::vector<std::vector<Use>> uses(edges.size());
    for (std::size_t f = 0; f < faces.size(); ++f)
        for (std::size_t l = 0; l < faces[f].loops.size(); ++l)
            for (std::size_t i = 0; i < faces[f].loops[l].size(); ++i) uses[faces[f].loops[l][i].edge].push_back({f, l, i});
    const std::size_t original = edges.size();
    for (std::size_t e = 0; e < original; ++e) {
        cancellationPoint();
        if (uses[e].size() <= 2) continue;
        const Body::BuildEdge edge = edges[e];
        const double tm = 0.5 * (edge.range.lo + edge.range.hi);
        const Vec3 m = edge.curve->point(tm), axis = normalized(edge.curve->derivative(tm));
        struct Radial {
            Use use;
            double angle;
            Vec3 normal, inward;
        };
        std::vector<Radial> radial;
        Vec3 reference;
        for (const Use &use : uses[e]) {
            cancellationPoint();
            const Body::BuildFace &face = faces[use.face];
            const bool sense = face.loops[use.loop][use.fin].sense;
            const Vec3 n = faceNormal(*face.surface, face.sense, m);
            // La faccia sta a sinistra della fin: verso l'interno = n x tangente della fin.
            Vec3 inward = cross(n, sense ? axis : -axis);
            inward = normalized(inward - dot(inward, axis) * axis);
            if (radial.empty()) reference = inward;
            radial.push_back({use, std::atan2(dot(cross(reference, inward), axis), dot(reference, inward)), n, inward});
        }
        std::sort(radial.begin(), radial.end(), [](const Radial &a, const Radial &b) { return a.angle < b.angle; });
        std::vector<std::pair<std::size_t, std::size_t>> pairs;
        for (std::size_t i = 0; i < radial.size(); ++i) {
            cancellationPoint();
            const std::size_t j = (i + 1) % radial.size();
            // Settore tra le due facce: e' materiale se la normale (uscente) della prima non vi punta.
            double sweep = radial[j].angle - radial[i].angle;
            if (sweep <= 0.0) sweep += kTwoPi;
            const double middleAngle = radial[i].angle + 0.5 * sweep;
            const Vec3 bisector = std::cos(middleAngle) * reference + std::sin(middleAngle) * cross(axis, reference);
            if (dot(radial[i].normal, bisector) < 0.0 && dot(radial[j].normal, bisector) < 0.0) pairs.emplace_back(i, j);
        }
        if (2 * pairs.size() != radial.size())
            throw std::domain_error("booleanOperation: spigolo condiviso da piu' facce non risolto");
        for (std::size_t p = 0; p < pairs.size(); ++p) {
            cancellationPoint();
            std::size_t index = e;
            if (p > 0) {
                index = edges.size();
                edges.push_back(edge);
                middles.push_back(middles[e]);
            }
            for (std::size_t k : {pairs[p].first, pairs[p].second}) {
                const Use &use = radial[k].use;
                faces[use.face].loops[use.loop][use.fin].edge = int(index);
            }
        }
    }
}

// Una lastra fra due quote racchiude il supporto piano o i poli
// della spline. Si scartano soltanto coppie con inviluppi disgiunti.
struct FaceSlab {
    Vec3 normal;
    Interval range;
};

FaceSlab planeSlab(const Plane &plane) {
    const auto normal = plane.frame().zDir();
    const double level = dot(normal, plane.frame().origin());
    return {normal, {level, level}};
}

bool overlapsSlab(const Box &box, const FaceSlab &slab, double margin) {
    if (box.isEmpty()) return false;
    const Vec3 center = .5 * (box.lo + box.hi), half = .5 * (box.hi - box.lo);
    const auto &n = slab.normal;
    const double projection = dot(center, n);
    const double radius = std::abs(n.x()) * half.x() + std::abs(n.y()) * half.y() + std::abs(n.z()) * half.z();
    const double guard = margin + 128 * kMachineEpsilon
        * std::max({1., norm(center), norm(half), std::abs(slab.range.lo), std::abs(slab.range.hi)});
    return projection - radius <= slab.range.hi + guard && projection + radius >= slab.range.lo - guard;
}

void BooleanBuilder::refineFacePairs(std::vector<std::pair<FaceId, FaceId>> &pairs) {
    const auto &tool = bodies_[1];
    std::map<int, FaceSlab> slabs;
    for (const FaceId id : tool.faces()) {
        cancellationPoint();
        const auto &face = tool.face(id);
        if (const auto *plane = dynamic_cast<const Plane *>(face.surface.get())) {
            slabs.emplace(id.index, planeSlab(*plane));
            continue;
        }
        const auto *spline = dynamic_cast<const BSplineSurface *>(face.surface.get());
        if (!spline || face.loops.size() != 1 || spline->uPoleCount() != 4 || spline->vPoleCount() != 4) continue;
        const auto fins = tool.loopFins(face.loops.front());
        if (fins.size() != 3) continue;
        const auto point = [&](int i) { return tool.vertex(tool.finStart(fins[i])).point; };
        const Vec3 area = cross(point(1) - point(0), point(2) - point(0));
        if (norm(area) <= linearResolution() * linearResolution()) continue;
        const Vec3 normal = normalized(area);
        Interval range{std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
        for (int i = 0; i < spline->uPoleCount(); ++i)
            for (int j = 0; j < spline->vPoleCount(); ++j) {
                const double level = dot(normal, spline->pole(i, j));
                range.lo = std::min(range.lo, level);
                range.hi = std::max(range.hi, level);
            }
        slabs.emplace(id.index, FaceSlab{normal, range});
    }
    const double margin = tolerance_ + vertexTolerance_;
    pairs.erase(std::remove_if(pairs.begin(), pairs.end(), [&](const auto &pair) {
        cancellationPoint();
        const auto [a, b] = pair;
        const auto &target = *bodies_[0].face(a).surface;
        const auto &toolBox = boxes_[1].at(b.index);
        if (const auto *plane = dynamic_cast<const Plane *>(&target))
            if (!overlapsSlab(toolBox, planeSlab(*plane), margin)) return true;
        const auto slab = slabs.find(b.index);
        if (slab == slabs.end()) return false;
        if (!overlapsSlab(boxes_[0].at(a.index), slab->second, margin)) return true;
        const auto *spline = dynamic_cast<const BSplineSurface *>(&target);
        if (!spline) return false;
        const auto tree = spline->cachedPatchTree();
        if (tree->nodes.empty()) return false;
        const auto overlaps = [&](auto &&descend, int index) -> bool {
            const auto &node = tree->nodes[index];
            const Box box{node.lo, node.hi};
            if (!box.padded(margin).overlaps(toolBox) || !overlapsSlab(box, slab->second, margin)) return false;
            return node.leaf >= 0 || descend(descend, node.first) || descend(descend, node.second);
        };
        return !overlaps(overlaps, 0);
    }), pairs.end());
    possibleToolFaces_.clear();
    for (const auto &pair : pairs) possibleToolFaces_.insert(pair.second.index);
}

std::map<int, PointLocation> BooleanBuilder::classifySeparatedToolFaces(const SolidClassifier &target) const {
    const auto &tool = bodies_[1];
    std::set<int> separated;
    for (const FaceId id : tool.faces())
        if (!possibleToolFaces_.count(id.index)) separated.insert(id.index);
    std::map<int, PointLocation> locations;
    while (!separated.empty()) {
        cancellationPoint();
        const FaceId seed(*separated.begin());
        separated.erase(separated.begin());
        std::vector<FaceId> component{seed};
        for (std::size_t i = 0; i < component.size(); ++i) {
            cancellationPoint();
            for (const LoopId loop : tool.face(component[i]).loops)
                for (const FinId fin : tool.loopFins(loop)) {
                    const auto &edge = tool.edge(tool.fin(fin).edge);
                    const FinId opposite = edge.forward == fin ? edge.backward : edge.forward;
                    if (!opposite.valid()) continue;
                    const auto adjacent = tool.finFace(opposite);
                    if (separated.erase(adjacent.index)) component.push_back(adjacent);
                }
        }
        const auto &face = tool.face(seed);
        if (face.loops.empty()) continue;
        const auto fins = tool.loopFins(face.loops.front());
        if (fins.empty()) continue;
        // Nessun supporto della componente incontra una faccia bersaglio.
        // La posizione rispetto al solido è quindi costante per continuità.
        const auto location = target.classify(tool.vertex(tool.finStart(fins.front())).point);
        if (location == PointLocation::Boundary) continue;
        for (const FaceId id : component) locations.emplace(id.index, location);
    }
    return locations;
}

void BooleanBuilder::computeCuts(std::map<int, std::vector<Piece>> (&cuts)[2]) {
    // Coppie di facce i cui box si toccano, in parallelo (il tracciamento tra
    // B-spline puo' prendere secondi per coppia).
    std::vector<std::pair<FaceId, FaceId>> pairs;
    bool accelerated=false;
    const auto accelerator=getBoxBatchEvaluator();
    const auto first=bodies_[0].faces(),second=bodies_[1].faces();
    constexpr std::size_t budget=16*1024*1024;
    if(accelerator && !second.empty() && first.size()<=budget/second.size()
        && first.size()*second.size()>=65536) {
        std::vector<Box> a,b;for(auto f:first)a.push_back(boxes_[0].at(f.index));
        for(auto f:second)b.push_back(boxes_[1].at(f.index));
        std::vector<unsigned char> mask;
        try { accelerated=accelerator->overlaps(a,b,mask) && mask.size()==a.size()*b.size(); }
        catch(const OperationCancelled &) { throw; }
        catch(const std::exception &) { accelerated=false; }
        if(accelerated)for(std::size_t i=0;i<a.size();++i)for(std::size_t j=0;j<b.size();++j)
            if(mask[i*b.size()+j] && a[i].overlaps(b[j])) pairs.emplace_back(first[i],second[j]);
    }
    if(!accelerated)for (FaceId fa : first)
        for (int fb : faceIndex_[1].query(boxes_[0].at(fa.index))) pairs.emplace_back(fa, FaceId(fb));
    if (refineToolFaceBounds_) refineFacePairs(pairs);
    std::vector<PairResult> results(pairs.size());
    const auto compute = [&](std::size_t i) {
        try {
            const auto &a = *bodies_[0].face(pairs[i].first).surface;
            const auto &b = *bodies_[1].face(pairs[i].second).surface;
            if (adjacentOnly_ && !coincident(a, b)) return;
            if (a.type() == SurfaceType::Plane && b.type() == SurfaceType::Torus &&
                detail::tangentTorusPlane(static_cast<const Plane &>(a), static_cast<const ToroidalSurface &>(b))) return;
            if (b.type() == SurfaceType::Plane && a.type() == SurfaceType::Torus &&
                detail::tangentTorusPlane(static_cast<const Plane &>(b), static_cast<const ToroidalSurface &>(a))) return;
            pairArcs(pairs[i].first, pairs[i].second, results[i]);
        } catch (const OperationCancelled &) { throw; } catch (...) {
            results[i].error = std::current_exception();
        }
        // I contorni preparati servono solo durante il taglio della coppia.
        for (auto &classifier : results[i].classifiers) classifier.reset();
    };
    parallelFor(pairs.size(), workers(pairs.size()), compute, detail::RebuildScope::reserved());
    // Unione nell'ordine delle coppie. Una coppia che ha usato i tagli delle
    // zone comuni delle precedenti (B-spline coincidenti in parte) senza
    // vederli, perche' calcolata in parallelo, si rifa' con quelli: il
    // risultato e' lo stesso del calcolo in sequenza.
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        cancellationPoint();
        PairResult &result = results[i];
        if (result.usedEarlierCuts && !partialCuts_.empty()) {
            result = PairResult();
            result.earlierCuts = &partialCuts_;
            compute(i);
        }
        if (result.error) {
            const std::string context = " (F" + std::to_string(pairs[i].first.index) + " operando 0, F" +
                                        std::to_string(pairs[i].second.index) + " operando 1)";
            try { std::rethrow_exception(result.error); }
            catch (const std::domain_error &error) { throw std::domain_error(std::string(error.what()) + context); }
            catch (const std::logic_error &error) { throw std::logic_error(std::string(error.what()) + context); }
        }
        arcs_.insert(arcs_.end(), std::make_move_iterator(result.arcs.begin()), std::make_move_iterator(result.arcs.end()));
        pcurves_.merge(result.pcurves);
        partial_.merge(result.partial);
        partialCuts_.insert(partialCuts_.end(), std::make_move_iterator(result.partialCuts.begin()), std::make_move_iterator(result.partialCuts.end()));
        result = PairResult();
    }
    collectCuts(cuts);
}

bool BooleanBuilder::boundaryChain(const Arc &arc, const Interval &range, int boundary,
                                   std::vector<Piece> &result) const {
    if (!arc.curve || arc.curve->type() != CurveType::Line || arc.loTolerance != 0 || arc.hiTolerance != 0 ||
        range.lo != arc.range.lo || range.hi != arc.range.hi)
        return false;
    if (boundary < 0 || boundary > 1)
        return false;
    for (int k = 0; k < 2; ++k)
        if (!bodies_[k].contains(arc.face[k]) || !bodies_[k].face(arc.face[k]).surface)
            return false;
    const auto &body = bodies_[boundary];
    const auto faceId = arc.face[boundary];
    if (body.face(faceId).surface->type() != SurfaceType::Plane)
        return false;
    const auto &line = static_cast<const Line<3> &>(*arc.curve);
    const double budget = std::min(tolerance_, linearResolution());
    std::vector<std::vector<Piece>> candidates;
    std::size_t work = 0;
    for (const auto &first : arc.anchors)
        for (const auto &last : arc.anchors) {
            cancellationPoint();
            if (++work > 4096)
                return false;
            if (first.body != boundary || last.body != boundary || first.face != faceId || last.face != faceId ||
                first.arcParameter != range.lo || last.arcParameter != range.hi)
                continue;
            if (!body.contains(first.fin) || !body.contains(last.fin) || body.fin(first.fin).edge != first.edge ||
                body.fin(last.fin).edge != last.edge || body.fin(first.fin).loop != body.fin(last.fin).loop)
                continue;
            for (bool reverse : {false, true}) {
                cancellationPoint();
                std::vector<Piece> chain;
                FinId current = first.fin;
                double parameter = first.edgeParameter;
                bool complete = false;
                bool wrapped = false;
                for (std::size_t steps = 0; steps < 4096; ++steps) {
                    cancellationPoint();
                    if (++work > 16384)
                        return false;
                    const auto &fin = body.fin(current);
                    const auto &edge = body.edge(fin.edge);
                    if (!edge.curve || edge.curve->type() != CurveType::Ellipse || !edge.range.contains(parameter))
                        break;
                    const bool forward = fin.sense != reverse;
                    const double end = forward ? edge.range.hi : edge.range.lo;
                    bool reaches = current == last.fin && edge.range.contains(last.edgeParameter) &&
                                   (forward ? last.edgeParameter >= parameter : last.edgeParameter <= parameter);
                    const double stop = reaches ? last.edgeParameter : end;
                    if (stop != parameter) {
                        if (!(forward ? stop > parameter : stop < parameter))
                            break;
                        Piece piece;
                        piece.curve = edge.curve;
                        piece.range = {std::min(parameter, stop), std::max(parameter, stop)};
                        piece.forward = forward;
                        piece.cut = true;
                        piece.partner = faceId;
                        piece.partnerCrosses = false;
                        piece.tolerance = edge.tolerance;
                        piece.boundarySource = {boundary, faceId, current, fin.edge, piece.range, forward};
                        chain.push_back(std::move(piece));
                    }
                    if (reaches) {
                        complete = true;
                        break;
                    }
                    const FinId next = reverse ? fin.previous : fin.next;
                    if (!next.valid())
                        break;
                    if (next == first.fin) {
                        if (wrapped)
                            break;
                        wrapped = true;
                    }
                    // Both paths use original loop incidence, never a nearest edge.
                    const VertexId at = reverse ? body.finStart(current) : body.finEnd(current);
                    const VertexId other = reverse ? body.finEnd(next) : body.finStart(next);
                    if (at != other)
                        break;
                    current = next;
                    const auto &nextFin = body.fin(current);
                    const auto &nextEdge = body.edge(nextFin.edge);
                    parameter = (nextFin.sense != reverse) ? nextEdge.range.lo : nextEdge.range.hi;
                }
                if (!complete || chain.empty())
                    continue;
                double ta = range.lo;
                bool certified = true;
                for (std::size_t n = 0; n < chain.size(); ++n) {
                    const auto &piece = chain[n];
                    double tb = range.hi;
                    if (n + 1 < chain.size()) {
                        // The topological shared vertex supplies the intermediate
                        // line parameter; the interval proof covers its rounding.
                        const auto &w = piece.boundarySource;
                        const auto &fin = body.fin(w.fin);
                        const auto vertex = piece.forward ? body.edgeEnd(fin.edge) : body.edgeStart(fin.edge);
                        tb = projectPoint(line, body.vertex(vertex).point, range).parameter;
                    }
                    if (!(ta < tb && tb <= range.hi) ||
                        !detail::certifyEllipseBoundarySegment(
                            static_cast<const Ellipse<3> &>(*piece.curve), piece.range, piece.forward, line, ta, tb,
                            *bodies_[0].face(arc.face[0]).surface, *bodies_[1].face(arc.face[1]).surface, budget)) {
                        certified = false;
                        break;
                    }
                    chain[n].boundarySource.intersection = arc.curve;
                    chain[n].boundarySource.intersectionRange = {ta, tb};
                    ta = tb;
                }
                if (certified)
                    candidates.push_back(std::move(chain));
            }
        }
    if (candidates.size() != 1)
        return false;
    result = std::move(candidates.front());
    return true;
}

void BooleanBuilder::collectCuts(std::map<int, std::vector<Piece>> (&cuts)[2]) {
    // Gli estremi sono immutabili finche' un doppione viene sostituito.
    // Ricalcolarli per ogni confronto rivalutava milioni di volte le
    // stesse NURBS; la cache conserva i medesimi punti, senza quantizzarli.
    using Ends = std::pair<Vec3,Vec3>;
    std::map<int,std::vector<Ends>> endPoints[2];
    std::map<int,std::unique_ptr<FaceClassifier>> trimClassifiers[2];
    std::map<int,std::unique_ptr<FaceParameterClassifier>> parameterClassifiers[2];
    const auto insideTrim = [&](int k,FaceId face,const CurvePtr<3> &curve,double parameter,const Vec3 &point) {
        const auto &surface=*bodies_[k].face(face).surface;
        const auto images=pcurves_.equal_range(curve.get());
        for(auto image=images.first;image!=images.second;++image)for(int side=0;side<2;++side) {
            const auto &pc=image->second.pcurve[side];
            if(image->second.surface[side]!=&surface||!pc||!pc->domain().contains(parameter))continue;
            const auto uv=pc->point(parameter);
            if(distance(surface.point(uv.x(),uv.y()),point)>pCurveTolerance())continue;
            auto &classifier=parameterClassifiers[k][face.index];
            if(!classifier)classifier=std::make_unique<FaceParameterClassifier>(bodies_[k],face,tolerance_);
            return classifier->classify(uv);
        }
        auto &classifier=trimClassifiers[k][face.index];
        if(!classifier)classifier=std::make_unique<FaceClassifier>(bodies_[k],face,tolerance_);
        return classifier->classify(point);
    };
    double magnitude=1.;
    for(const auto &box:bounds_)if(!box.isEmpty())magnitude=std::max({magnitude,norm(box.lo),norm(box.hi)});
    const double roundoff=512*std::numeric_limits<double>::epsilon()*magnitude;
    if (pass_ != BooleanPass::SeparateContacts) snapNearEnds();

    // La fusione degli estremi può lasciare il parametro dell'ellisse
    // sul vecchio punto. Se il vertice comune appartiene alla sezione
    // piano-cilindro, usa il suo parametro sullo stesso ramo periodico
    // prima di dividere le facce. Non toccare i bordi condivisi certificati.
    for (Arc &arc : arcs_) {
        if ((arc.loTolerance <= 0. && arc.hiTolerance <= 0.) ||
            arc.curve->type() != CurveType::Ellipse || arc.coplanar || !arc.anchors.empty() ||
            arc.imprintSource >= 0 || !bodies_[0].contains(arc.face[0]) || !bodies_[1].contains(arc.face[1])) continue;
        const auto first = bodies_[0].face(arc.face[0]).surface->type();
        const auto second = bodies_[1].face(arc.face[1]).surface->type();
        if (!((first == SurfaceType::Plane && second == SurfaceType::Cylinder) ||
              (second == SurfaceType::Plane && first == SurfaceType::Cylinder))) continue;
        const auto &ellipse = static_cast<const Ellipse<3> &>(*arc.curve);
        const auto align = [&](double t, const Vec3 &point, double budget) {
            if (!(budget > 0.)) return t;
            const double gap = distance(ellipse.point(t), point);
            if (!(gap > linearResolution() && gap <= budget)) return t;
            const Vec3 offset = point - ellipse.center();
            const double u = std::atan2(dot(offset, ellipse.yAxis()) / ellipse.yRadius(),
                                        dot(offset, ellipse.xAxis()) / ellipse.xRadius());
            const double candidate = u + kTwoPi * std::round((t - u) / kTwoPi);
            if (std::abs(candidate - t) >= 0.25 * arc.range.length() ||
                distance(ellipse.point(candidate), point) > linearResolution()) return t;
            return candidate;
        };
        const double lo = align(arc.range.lo, arc.loPoint, arc.loTolerance);
        const double hi = align(arc.range.hi, arc.hiPoint, arc.hiTolerance);
        if (hi > lo && hi - lo <= kTwoPi) arc.range = {lo, hi};
    }

    for (const Arc &arc : arcs_) {
        cancellationPoint();
        vertexPoints_.push_back(arc.loTolerance > 0.0 ? arc.loPoint : arc.curve->point(arc.range.lo));
        vertexPoints_.push_back(arc.hiTolerance > 0.0 ? arc.hiPoint : arc.curve->point(arc.range.hi));
        vertexTolerance_ = std::max({vertexTolerance_, arc.loTolerance, arc.hiTolerance});
    }

    contactIndex_.buildPoints(vertexPoints_);

    // Dopo la suddivisione globale ogni nuovo tratto va classificato
    // nuovamente: un pezzo sul bordo non e' un taglio interno e un pezzo
    // esterno non appartiene al grafo. La vecchia etichetta del punto
    // medio dell'arco non e' valida per tutti i sottointervalli.
    for (const Arc &arc : arcs_) {
        for (const Interval &range : splitAtPoints(*arc.curve, arc.range)) {
            cancellationPoint();
            const double parameter=0.5*(range.lo+range.hi);
            const Vec3 middle=arc.curve->point(parameter);
            const auto in1=arc.face[1].valid()&&bodies_[1].contains(arc.face[1])
                ?insideTrim(1,arc.face[1],arc.curve,parameter,middle):PointLocation::Boundary;
            if(in1==PointLocation::Outside)continue;
            const auto in0=insideTrim(0,arc.face[0],arc.curve,parameter,middle);
            if(in0==PointLocation::Outside)continue;
            const PointLocation locations[2]={in0,in1};
            bool substituted = false;
            for (int boundary = 0; boundary < 2; ++boundary)
                if (pass_ == BooleanPass::BoundarySubstitution && locations[boundary] == PointLocation::Boundary &&
                    locations[1 - boundary] == PointLocation::Inside) {
                    std::vector<Piece> chain;
                    if (boundaryChain(arc, range, boundary, chain)) {
                        auto &list = cuts[1 - boundary][arc.face[1 - boundary].index];
                        auto &ends = endPoints[1 - boundary][arc.face[1 - boundary].index];
                        for (auto &piece : chain) {
                            ends.emplace_back(piece.startNode(), piece.endNode());
                            list.push_back(std::move(piece));
                        }
                        substituted = true;
                        usedBoundary_ = true;
                    }
                }
            if (substituted)
                continue;
            for (int k = 0; k < 2; ++k) {
                if(locations[k]!=PointLocation::Inside)continue;
                // Pezzi di un arco che esce appena dalla superficie (seme su un edge
                // tollerante, fuori dal dominio della B-spline): fuori dalla faccia.
                if (vertexTolerance_ > tolerance_ && (range.lo != arc.range.lo || range.hi != arc.range.hi)
                    && !surfaceWithinTolerance(*bodies_[k].face(arc.face[k]).surface, arc.curve->point(0.5 * (range.lo + range.hi)), 10.0 * tolerance_))
                    continue;
                Piece piece;
                piece.curve = arc.curve;
                piece.range = range;
                piece.tolerance = arc.tolerance;
                piece.cut = true;
                piece.partner = arc.face[1 - k];
                piece.imprintSource = arc.imprintSource;
                piece.partnerCrosses = locations[1-k]==PointLocation::Inside;
                piece.coplanar = arc.coplanar;
                if (range.lo == arc.range.lo && arc.loTolerance > 0.0) {
                    piece.loVertex = arc.loPoint;
                    piece.loTolerance = arc.loTolerance;
                }
                if (range.hi == arc.range.hi && arc.hiTolerance > 0.0) {
                    piece.hiVertex = arc.hiPoint;
                    piece.hiTolerance = arc.hiTolerance;
                }
                std::vector<Piece> &list = cuts[k][arc.face[k].index];
                auto &ends=endPoints[k][arc.face[k].index];
                const Vec3 start=piece.startNode(),end=piece.endNode();
                bool duplicate = false;
                // Estremi uguali: entro la tolleranza, o quella dei punti presi su edge tolleranti.
                const auto near = [&](const Vec3 &a, double ta, const Vec3 &b, double tb) { return distance(a, b) <= std::max({tolerance_, ta, tb}); };
                for (std::size_t i=0;i<list.size();++i) {
                    Piece &existing=list[i];
                    const double reach=std::max({tolerance_,existing.startTolerance(),existing.endTolerance(),piece.startTolerance(),piece.endTolerance()});
                    if(std::fabs(ends[i].first.x()-start.x())>reach+roundoff &&
                       std::fabs(ends[i].second.x()-start.x())>reach+roundoff)continue;
                    const bool sameEnds = (near(ends[i].first, existing.startTolerance(), start, piece.startTolerance())
                                           && near(ends[i].second, existing.endTolerance(), end, piece.endTolerance()))
                        || (near(ends[i].first, existing.startTolerance(), end, piece.endTolerance())
                            && near(ends[i].second, existing.endTolerance(), start, piece.startTolerance()));
                    // Stessa geometria anche con parametri diversi (un'isoparametrica
                    // esatta e la stessa linea tracciata): il punto medio dell'uno sull'altro.
                    if (sameEnds && (distance(existing.middle(), piece.middle()) <= 10.0 * tolerance_
                                     || projectPoint(*existing.curve, piece.middle(), existing.range).distance <= 10.0 * tolerance_)) {
                        duplicate = true;
                        const int commonSource = existing.imprintSource == piece.imprintSource ? existing.imprintSource : -1;
                        if (recordCoincidentCutOrigins_ && existing.partner != piece.partner) {
                            auto &partners = existing.coincidentPartners;
                            const FaceId other = existing.coplanar && !piece.coplanar ? existing.partner : piece.partner;
                            if (other.valid() && std::find(partners.begin(), partners.end(), other) == partners.end())
                                partners.push_back(other);
                        }
                        if (existing.coplanar && !piece.coplanar) {
                            piece.coincidentPartners = std::move(existing.coincidentPartners);
                            existing = std::move(piece);  // meglio un taglio trasversale
                            ends[i] = {start, end};
                        }
                        existing.imprintSource = commonSource;
                        break;
                    }
                }
                if (!duplicate) { list.push_back(piece); ends.emplace_back(start,end); }
            }
        }
    }
}

// Dove tre superfici sono tangenti nello stesso punto (due raccordi che si
// incrociano sulla faccia che entrambi toccano, e la faccia stessa) le curve
// d'intersezione che vi arrivano si fermano con la sola precisione del
// secondo ordine: gli estremi distano qualche tolleranza invece di
// coincidere, e la vicinanza di superfici tangenti lascia archi cortissimi.
// Gli estremi di archi diversi entro kEndSnap volte la tolleranza diventano
// un vertice tollerante (il punto piu' centrale del gruppo, preferendo gli
// estremi delle curve esatte); gli archi piu' corti del raggio con i due
// estremi nello stesso gruppo spariscono.
void BooleanBuilder::snapNearEnds() {
    constexpr double kEndSnap = 20.0;
    const double radius = kEndSnap * tolerance_;
    const std::size_t n = arcs_.size();
    if (n < 2) return;
    struct End {
        std::size_t arc;
        bool hi;
        Vec3 point;
    };
    std::vector<End> ends;
    for (std::size_t i = 0; i < n; ++i) {
        cancellationPoint();
        const Arc &arc = arcs_[i];
        // I bordi di appoggi coincidenti possono contenere suddivisioni reali
        // fra vertici separati di poco piu' della tolleranza di unione.
        if (pass_ == BooleanPass::PreserveCoincidentEnds && arc.coplanar) continue;
        ends.push_back({i, false, arc.loTolerance > 0.0 ? arc.loPoint : arc.curve->point(arc.range.lo)});
        ends.push_back({i, true, arc.hiTolerance > 0.0 ? arc.hiPoint : arc.curve->point(arc.range.hi)});
    }
    std::vector<std::size_t> parent(ends.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = i;
    const std::function<std::size_t(std::size_t)> root = [&](std::size_t i) { return parent[i] == i ? i : parent[i] = root(parent[i]); };
    std::vector<Vec3> points;
    points.reserve(ends.size());
    for (const auto &end : ends) points.push_back(end.point);
    BoxIndex index;
    index.buildPoints(points);
    bool spread = false;
    for (std::size_t i = 0; i < ends.size(); ++i) {
        cancellationPoint();
        // Il box serve solo a selezionare i candidati. Allarga gli estremi
        // per coprire l'arrotondamento; la distanza decide col raggio originale.
        const auto &p = points[i];
        const double magnitude = std::max({1., radius, std::abs(p.x()), std::abs(p.y()), std::abs(p.z())});
        const double margin = 8. * std::numeric_limits<double>::epsilon() * magnitude;
        const Box box = Box{p, p}.padded(radius + margin);
        for (int candidate : index.query(box)) {
            cancellationPoint();
            const auto j = std::size_t(candidate);
            if (j <= i || ends[i].arc == ends[j].arc) continue;
            const double d = distance(ends[i].point, ends[j].point);
            if (d > radius) continue;
            parent[root(i)] = root(j);
            if (d > tolerance_) spread = true;
        }
    }
    if (!spread) return;  // gia' tutti entro la tolleranza: niente da fare
    closeContacts_ = true;
    std::map<std::size_t, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < ends.size(); ++i) groups[root(i)].push_back(i);
    std::vector<bool> removed(n, false);
    for (const auto &[key, members] : groups) {
        cancellationPoint();
        if (members.size() < 2) continue;
        double width = 0.0;
        for (std::size_t a : members)
            for (std::size_t b : members) width = std::max(width, distance(ends[a].point, ends[b].point));
        if (width <= tolerance_) continue;
        // Archi cortissimi chiusi nel gruppo (contatti tra superfici tangenti).
        for (std::size_t a : members)
            for (std::size_t b : members)
                if (a < b && ends[a].arc == ends[b].arc) removed[ends[a].arc] = true;
        // Il punto del gruppo: tra gli estremi delle curve esatte, se ce ne sono, il piu' centrale.
        std::size_t best = members.front();
        double bestScore = std::numeric_limits<double>::infinity();
        for (std::size_t a : members) {
            cancellationPoint();
            if (removed[ends[a].arc]) continue;
            const CurveType type = arcs_[ends[a].arc].curve->type();
            const bool exact = type == CurveType::Line || type == CurveType::Circle || type == CurveType::Ellipse;
            double score = exact ? 0.0 : 1e3 * radius;
            for (std::size_t b : members) score += distance(ends[a].point, ends[b].point);
            if (score < bestScore) bestScore = score, best = a;
        }
        const Vec3 point = ends[best].point;
        for (std::size_t a : members) {
            cancellationPoint();
            const double gap = distance(point, ends[a].point);
            Arc &arc = arcs_[ends[a].arc];
            Vec3 &target = ends[a].hi ? arc.hiPoint : arc.loPoint;
            double &tolerance = ends[a].hi ? arc.hiTolerance : arc.loTolerance;
            target = point;
            tolerance = std::max({tolerance, 1.01 * gap, tolerance_}) + (gap > 0.0 ? tolerance_ : 0.0);
        }
    }
    std::vector<Arc> kept;
    for (std::size_t i = 0; i < n; ++i)
        if (!removed[i]) kept.push_back(arcs_[i]);
    arcs_ = std::move(kept);
}

std::vector<BodySectionCurve> BooleanBuilder::section(bool preserveFacePairs) {
    std::vector<BodySectionCurve> result;
    for (FaceId a : bodies_[0].faces()) {
        cancellationPoint();
        for (int candidate : faceIndex_[1].query(boxes_[0].at(a.index))) {
            const FaceId b(candidate);
            cancellationPoint();
            PairResult pair;
            // Un bordo gia' nel piano e' una sezione esatta. Inserirlo prima
            // del marching evita frammenti sovrapposti e lacune ai nodi spline.
            // Rifilarlo alla faccia piana conserva anche strumenti finiti.
            const Surface &sa = *bodies_[0].face(a).surface;
            const Surface &sb = *bodies_[1].face(b).surface;
            if (!coincident(sa, sb) && (isPlane(sa) || isPlane(sb))) {
                const int k = isPlane(sa) ? 0 : 1;
                const Body &planarBody = bodies_[k], &otherBody = bodies_[1 - k];
                const FaceId planarFace = k == 0 ? a : b, otherFace = k == 0 ? b : a;
                const Plane &plane = static_cast<const Plane &>(*planarBody.face(planarFace).surface);
                const Vec3 normal = plane.frame().zDir();
                const double offset = dot(normal, plane.frame().origin());
                for (LoopId loop : otherBody.face(otherFace).loops)
                    for (FinId fin : otherBody.loopFins(loop)) {
                        const Edge &edge = otherBody.edge(otherBody.fin(fin).edge);
                        const auto roots = planeRoots<3>(*edge.curve, edge.range, normal, offset, tolerance_);
                        std::vector<Interval> ranges;
                        for (const Interval &piece : roots.coincident) {
                            if (!ranges.empty() && ranges.back().hi == piece.lo)
                                ranges.back().hi = piece.hi;
                            else ranges.push_back(piece);
                        }
                        for (const Interval &range : ranges) {
                            const auto planar = exactPCurve(plane, edge.curve, range, tolerance_);
                            if (!planar) continue;
                            std::vector<double> splits;
                            for (LoopId pl : planarBody.face(planarFace).loops)
                                for (FinId pf : planarBody.loopFins(pl)) {
                                    const Edge &pe = planarBody.edge(planarBody.fin(pf).edge);
                                    for (const auto &hit : intersectCurves(*planar, range, *planarBody.fin(pf).pcurve,
                                                                         pe.range, tolerance_).points)
                                        splits.push_back(hit.s);
                                }
                            addArcs(edge.curve, range, splits, a, b, pair);
                        }
                    }
            }
            pairArcs(a, b, pair, preserveFacePairs);
            for (const Arc &arc : pair.arcs) {
                // Il bordo comune di due facce complanari e' interno alla
                // superficie: non fa parte del contorno della sezione.
                bool internal = false;
                if (arc.coplanar) for (EdgeId id : bodies_[1].edges()) {
                    const Edge &edge = bodies_[1].edge(id);
                    if (edge.curve != arc.curve || bodies_[1].isLaminar(id)) continue;
                    const Surface &front = *bodies_[1].face(bodies_[1].finFace(edge.forward)).surface;
                    const Surface &back = *bodies_[1].face(bodies_[1].finFace(edge.backward)).surface;
                    if (coincident(*bodies_[0].face(a).surface, front)
                        && coincident(*bodies_[0].face(a).surface, back)) { internal = true; break; }
                }
                if (internal) continue;
                bool duplicate = false;
                for (const auto &existing : result) {
                    if (preserveFacePairs && (existing.firstFace != a || existing.secondFace != b)) continue;
                    bool same = true;
                    for (double fraction : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                        const Vec3 point = arc.curve->point(arc.range.lo + fraction * arc.range.length());
                        if (projectPoint(*existing.curve, point, existing.range).distance > tolerance_) { same = false; break; }
                    }
                    if (same) { duplicate = true; break; }
                }
                if (!duplicate) result.push_back({arc.curve, arc.range, a, b, arc.coplanar, arc.tangent});
            }
        }
    }
    return result;
}

Body BooleanBuilder::run(BodyHistory *history) {
    recordHistory_ = history != nullptr;
    // Lamine: solo con un solido, e il risultato e' la parte della lamina
    // dentro (intersezione) o fuori (differenza, lamina meno solido) del solido.
    const bool sheet[2] = {bodies_[0].isSheet(), bodies_[1].isSheet()};
    if (sheet[0] && sheet[1]) throw std::domain_error("booleanOperation: operazione tra due lamine non gestita");
    if ((sheet[0] || sheet[1]) && operation_ == BooleanOperation::Unite)
        throw std::domain_error("booleanOperation: l'unione di una lamina e di un solido non e' una varieta'");
    if (sheet[1] && operation_ == BooleanOperation::Subtract)
        throw std::domain_error("booleanOperation: sottrarre una lamina da un solido non ne cambia il volume");
    const bool sheetResult = sheet[0] || sheet[1];
    if (!sheetResult && !bounds_[0].overlaps(bounds_[1])) {
        if (operation_ == BooleanOperation::Intersect) {
            Body empty;
            if (history) *history = makeHistory({&bodies_[0], &bodies_[1]}, empty);
            return empty;
        }
        if (operation_ == BooleanOperation::Subtract) {
            BodyHistory unified;
            Body result = unify_ ? unifySameDomain(bodies_[0], tolerance_, history ? &unified : nullptr) : bodies_[0];
            const std::vector<CheckIssue> issues = checkBody(result);
            if (!issues.empty())
                throw std::domain_error("booleanOperation: risultato non valido (" + describe(issues.front().code) + ": " + issues.front().message + ")");
            if (history) {
                BodyHistory declared = makeHistory({&bodies_[0], &bodies_[1]}, result);
                for (FaceId f : result.faces()) {
                    if (unify_) declared.declareOrigins(EntityKind::Face, f.index, unified.origins(EntityKind::Face, f.index));
                    else declared.declareOrigins(EntityKind::Face, f.index, {{0, EntityKind::Face, f.index, HistoryRelation::Same}});
                }
                *history = std::move(declared);
            }
            return result;
        }
    }
    std::map<int, std::vector<Piece>> cuts[2];
    computeCuts(cuts);
    // Divisione e classificazione di ogni faccia sono indipendenti. Ogni
    // worker conserva i pezzi localmente; il merge successivo mantiene
    // l'ordine storico body/faccia e quindi una B-rep deterministica.
    struct FaceResult {
        int body = 0;
        FaceId face;
        std::vector<std::pair<SubFace, bool>> kept;  // pezzo e "da girare"
        std::exception_ptr error;
    };
    std::vector<FaceResult> faceResults;
    for (int k = 0; k < 2; ++k) {
        cancellationPoint();
        if (sheetResult && !sheet[k]) continue;  // del solido non resta nulla
        for (FaceId f : bodies_[k].faces()) faceResults.push_back({k, f, {}, {}});
    }
    std::unique_ptr<SolidClassifier> classifiers[2];
    for (const FaceResult &job : faceResults)
        if (!classifiers[job.body])
            classifiers[job.body] = std::make_unique<SolidClassifier>(bodies_[1 - job.body], tolerance_, refineToolFaceBounds_);
    const auto separated = refineToolFaceBounds_ && classifiers[1] && !sheetResult
        ? classifySeparatedToolFaces(*classifiers[1]) : std::map<int, PointLocation>{};
    parallelFor(faceResults.size(), workers(faceResults.size()), [&](std::size_t i) {
        FaceResult &job = faceResults[i];
        try {
            if (refineToolFaceBounds_ && job.body == 1 && !boxes_[1].at(job.face.index).overlaps(bounds_[0])) return;
            const auto known = job.body == 1 ? separated.find(job.face.index) : separated.end();
            if (known != separated.end() && known->second == PointLocation::Outside) return;
            const auto found = cuts[job.body].find(job.face.index);
            const std::vector<Piece> none;
            for (SubFace &subFace : buildSubFaces(job.body, job.face, found != cuts[job.body].end() ? found->second : none)) {
                const Location location = known != separated.end() ? Location::In
                    : classify(subFace, *classifiers[job.body], history ? &subFace.coincidentFaces : nullptr);
                if (adjacentOnly_ && (location == Location::In || location == Location::OnSame)) throw std::domain_error("uniteDisjointBodies: interni non disgiunti");
                if (keep(job.body, location))
                    job.kept.emplace_back(std::move(subFace), operation_ == BooleanOperation::Subtract && job.body == 1);
            }
        } catch (const OperationCancelled &) { throw; } catch (...) {
            job.error = std::current_exception();
        }
    });
    std::vector<std::pair<SubFace, bool>> kept;
    for (FaceResult &job : faceResults) {
        cancellationPoint();
        if (job.error) std::rethrow_exception(job.error);
        kept.insert(kept.end(), std::make_move_iterator(job.kept.begin()), std::make_move_iterator(job.kept.end()));
    }
    if (kept.empty()) {
        Body empty;
        if (history) *history = makeHistory({&bodies_[0], &bodies_[1]}, empty);
        return empty;
    }
    return assemble(kept, sheetResult, history);
}

Body BooleanBuilder::clipFace(bool positive, BodyHistory *history) {
    recordHistory_ = history != nullptr;
    if (bodies_[0].isSheet() || bodies_[0].faces().empty() || !bodies_[1].isSheet() || bodies_[1].faces().size()!=1)
        throw std::domain_error("Taglio solido: servono un solido e una singola faccia aperta.");
    const auto toolFace=bodies_[1].faces().front();
    const auto &tool=bodies_[1].face(toolFace);
    std::map<int,std::vector<Piece>> cuts[2];
    computeCuts(cuts);
    SolidClassifier original(bodies_[0],tolerance_);
    std::vector<std::pair<SubFace,bool>> kept;
    for(int k=0;k<2;++k)for(auto face:bodies_[k].faces()) {
        cancellationPoint();
        const auto found=cuts[k].find(face.index);
        const std::vector<Piece> none;
        for(auto &part:buildSubFaces(k,face,found==cuts[k].end()?none:found->second)) {
            if(k==1) {
                if(classify(part,original)==Location::In)kept.emplace_back(std::move(part),positive);
                continue;
            }
            const auto &source=bodies_[0].face(face);
            bool retain=false;
            const bool same=coincident(*source.surface,*tool.surface);
            const bool classified=interiorPoint(part,[&](const Vec3 &point) {
                const auto projection=projectPoint(*tool.surface,point);
                const auto normal=faceNormal(*tool.surface,tool.sense,projection.point);
                const double side=dot(point-projection.point,normal);
                if(std::fabs(side)<=tolerance_) {
                    if(!same)return false;
                    retain=dot(faceNormal(*source.surface,source.sense,point),normal)*(positive?-1.:1.)>0;
                } else retain=positive?side>0:side<0;
                return true;
            });
            if(!classified)throw std::domain_error("Taglio solido: impossibile determinare il lato di F"+std::to_string(face.index));
            if(retain)kept.emplace_back(std::move(part),false);
        }
    }
    if(kept.empty()) {
        Body empty;
        if(history)*history=makeHistory({&bodies_[0],&bodies_[1]},empty);
        return empty;
    }
    return assemble(kept,false,history);
}

std::vector<SubFace> BooleanBuilder::sheetPieces() {
    std::map<int, std::vector<Piece>> cuts[2];
    computeCuts(cuts);
    struct FaceResult {
        FaceId face;
        std::vector<SubFace> pieces;
        std::exception_ptr error;
    };
    std::vector<FaceResult> faceResults;
    for (FaceId f : bodies_[0].faces()) faceResults.push_back({f, {}, {}});
    parallelFor(faceResults.size(), workers(faceResults.size()), [&](std::size_t i) {
        FaceResult &job = faceResults[i];
        try {
            const auto found = cuts[0].find(job.face.index);
            const std::vector<Piece> none;
            job.pieces = buildSubFaces(0, job.face, found != cuts[0].end() ? found->second : none);
        } catch (const OperationCancelled &) { throw; } catch (...) {
            job.error = std::current_exception();
        }
    }, detail::RebuildScope::reserved());
    std::vector<SubFace> pieces;
    for (FaceResult &job : faceResults) {
        cancellationPoint();
        if (job.error) std::rethrow_exception(job.error);
        pieces.insert(pieces.end(), std::make_move_iterator(job.pieces.begin()), std::make_move_iterator(job.pieces.end()));
    }
    return pieces;
}

std::vector<Body> BooleanBuilder::split(std::vector<BodyHistory> *histories) {
    recordHistory_ = histories != nullptr;
    if (!bodies_[0].isSheet()) throw std::domain_error("splitSheet: si dividono solo le lamine");
    const auto pieces = sheetPieces();
    // Regioni: pezzi che si toccano lungo un tratto di bordo che non e' un taglio.
    std::vector<int> group(pieces.size());
    for (std::size_t i = 0; i < group.size(); ++i) group[i] = int(i);
    std::function<int(int)> root = [&](int i) { return group[std::size_t(i)] == i ? i : group[std::size_t(i)] = root(group[std::size_t(i)]); };
    auto same = [&](const Piece &a, const Piece &b) {
        const bool ends = (distance(a.start(), b.start()) <= tolerance_ && distance(a.end(), b.end()) <= tolerance_)
                       || (distance(a.start(), b.end()) <= tolerance_ && distance(a.end(), b.start()) <= tolerance_);
        return ends && (distance(a.middle(), b.middle()) <= 10.0 * tolerance_ || projectPoint(*a.curve, b.middle(), a.range).distance <= 10.0 * tolerance_);
    };
    for (std::size_t i = 0; i < pieces.size(); ++i)
        for (std::size_t j = i + 1; j < pieces.size(); ++j) {
            cancellationPoint();
            if (root(int(i)) == root(int(j))) continue;
            bool touching = false;
            for (const Cycle &ci : pieces[i].cycles)
                for (const Piece &a : ci.pieces) {
                    if (a.cut || touching) continue;
                    for (const Cycle &cj : pieces[j].cycles)
                        for (const Piece &b : cj.pieces)
                            if (!b.cut && same(a, b)) touching = true;
                }
            if (touching) group[std::size_t(root(int(i)))] = root(int(j));
        }
    std::map<int, std::vector<std::pair<SubFace, bool>>> regions;
    for (std::size_t i = 0; i < pieces.size(); ++i) regions[root(int(i))].emplace_back(pieces[i], false);
    std::vector<Body> result;
    std::vector<BodyHistory> emitted;
    for (const auto &[index, kept] : regions) {
        BodyHistory h;result.push_back(assemble(kept, true, histories?&h:nullptr));
        if(histories)emitted.push_back(std::move(h));
    }
    if(histories)*histories=std::move(emitted);
    return result;
}

Body BooleanBuilder::partition(BodyHistory *history) {
    recordHistory_ = history != nullptr;
    recordCoincidentCutOrigins_ = recordHistory_;
    if (!bodies_[0].isSheet()) throw std::domain_error("Dividi superficie: il bersaglio deve essere una lamina");
    auto pieces = sheetPieces();
    if (pieces.size() <= bodies_[0].faces().size())
        throw std::domain_error("Dividi superficie: il tagliente non divide alcuna faccia della lamina");

    std::vector<std::pair<SubFace, bool>> kept;
    kept.reserve(pieces.size());
    for (SubFace &piece : pieces) kept.emplace_back(std::move(piece), false);
    // Le facce risultanti condividono il taglio anche sullo stesso supporto.
    unify_ = false;
    return assemble(kept, true, history, 2, true);
}

Body BooleanBuilder::imprint(const std::vector<ImprintCurve> &curves, const std::function<bool(FaceId, const Vec3 &)> &remove, int *removed,
                            BodyHistory *history, std::vector<std::pair<EdgeId, int>> *edgeSources) {
    recordHistory_ = history != nullptr;
    for (const ImprintCurve &curve : curves) {
        cancellationPoint();
        if (!curve.curve || !bodies_[0].contains(curve.face)) throw std::invalid_argument("imprintCurves: curva o faccia non valida");
        Arc arc;
        arc.curve = curve.curve;
        arc.range = curve.range;
        arc.face[0] = curve.face;
        arc.cut[0] = true;
        arc.tolerance = curve.tolerance;
        arc.imprintSource = curve.source;
        // Estremo su un edge: il punto dell'edge fa da vertice (tollerante se la curva vi arriva solo vicino).
        const auto attach = [&](bool onEdge, const Vec3 &point, double t, Vec3 &target, double &tolerance) {
            if (!onEdge) return;
            const double gap = distance(point, curve.curve->point(t));
            if (gap <= 0.1 * tolerance_) return;
            target = point;
            tolerance = std::max(1.01 * gap, tolerance_) + tolerance_;
        };
        attach(curve.loOnEdge, curve.loPoint, curve.range.lo, arc.loPoint, arc.loTolerance);
        attach(curve.hiOnEdge, curve.hiPoint, curve.range.hi, arc.hiPoint, arc.hiTolerance);
        arcs_.push_back(arc);
    }
    std::map<int, std::vector<Piece>> cuts[2];
    collectCuts(cuts);
    struct FaceResult {
        FaceId face;
        std::vector<std::pair<SubFace, bool>> kept;
        int removed = 0;
        std::exception_ptr error;
    };
    std::vector<FaceResult> faceResults;
    for (FaceId f : bodies_[0].faces()) faceResults.push_back({f, {}, 0, {}});
    parallelFor(faceResults.size(), workers(faceResults.size()), [&](std::size_t i) {
        FaceResult &job = faceResults[i];
        try {
            const auto found = cuts[0].find(job.face.index);
            const std::vector<Piece> none;
            for (SubFace &subFace : buildSubFaces(0, job.face, found != cuts[0].end() ? found->second : none)) {
                bool drop = false;
                if (remove) {
                    // Il punto interno non deve stare a ridosso del bordo del pezzo.
                    if (!interiorPoint(subFace, [&](const Vec3 &z) {
                            drop = remove(job.face, z);
                            return true;
                        }))
                        throw std::domain_error("imprintCurves: punto interno di un pezzo di faccia non trovato");
                }
                if (drop) ++job.removed;
                else job.kept.emplace_back(std::move(subFace), false);
            }
        } catch (const OperationCancelled &) { throw; } catch (...) {
            job.error = std::current_exception();
        }
    });
    std::vector<std::pair<SubFace, bool>> kept;
    int count = 0;
    for (FaceResult &job : faceResults) {
        cancellationPoint();
        if (job.error) std::rethrow_exception(job.error);
        count += job.removed;
        kept.insert(kept.end(), std::make_move_iterator(job.kept.begin()), std::make_move_iterator(job.kept.end()));
    }
    if (removed) *removed = count;
    if (kept.empty()) throw std::domain_error("imprintCurves: non resta nessuna faccia");
    return assemble(kept, bodies_[0].isSheet() || count > 0, history, 1, false, unify_ ? nullptr : edgeSources);
}

Body BooleanBuilder::assemble(const std::vector<std::pair<SubFace, bool>> &kept, bool sheetResult,
                              BodyHistory *history, int operandCount, bool declareCutEdges,
                              std::vector<std::pair<EdgeId, int>> *edgeSources) {
    std::vector<Vec3> vertices;
    std::vector<double> vertexTolerances;
    auto vertexOf = [&](const Vec3 &p, double tolerance) {
        for (std::size_t i = 0; i < vertices.size(); ++i)
            if (distance(vertices[i], p) <= std::max({tolerance_, tolerance, vertexTolerances[i]})) {
                if (tolerance > vertexTolerances[i]) {
                    vertices[i] = p;
                    vertexTolerances[i] = tolerance;
                }
                return int(i);
            }
        vertices.push_back(p);
        vertexTolerances.push_back(tolerance);
        return int(vertices.size()) - 1;
    };
    {
        // Prima i vertici tolleranti, dal piu' tollerante (come i nodi delle facce).
        std::vector<std::pair<double, Vec3>> tolerant;
        for (const auto &[subFace, flip] : kept)
            for (const Cycle &cycle : subFace.cycles)
                for (const Piece &piece : cycle.pieces) {
                    if (piece.startTolerance() > tolerance_) tolerant.emplace_back(piece.startTolerance(), piece.startNode());
                    if (piece.endTolerance() > tolerance_) tolerant.emplace_back(piece.endTolerance(), piece.endNode());
                }
        std::stable_sort(tolerant.begin(), tolerant.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
        for (const auto &[tolerance, point] : tolerant) vertexOf(point, tolerance);
    }
    struct AssemblyOrigin {
        std::size_t face, loop, fin;
        HistoryLink origin;
        bool declared = false;
    };
    struct BoundaryUse {
        std::size_t face, loop, fin;
        BoundarySource source;
        CurvePtr<3> curve;
    };
    struct BoundaryOutput {
        int edge;
        SurfacePtr surface;
        CurvePtr<3> original;
        BoundarySource source;
    };
    std::vector<AssemblyOrigin> assemblyOrigins;
    struct ImprintUse {
        std::size_t face, loop, fin;
        int source;
    };
    std::vector<ImprintUse> imprintUses;
    std::vector<BoundaryUse> boundaryUses;
    std::vector<BoundaryOutput> boundaryOutputs;
    std::vector<Body::BuildEdge> edges;
    std::vector<Vec3> edgeMiddles;
    std::map<std::pair<int, int>, std::vector<int>> edgesByEnds;
    std::vector<std::vector<const Surface *>> edgeSurfaces;
    const auto fitsSurface = [&](const CurvePtr<3> &curve,const Interval &range,const Surface &surface,double budget) {
        Vec2 hint(NAN,NAN);const auto images=pcurves_.equal_range(curve.get());
        for(int i=0;i<=8;++i) {
            const double t=range.lo+range.length()*i/8.;const auto point=curve->point(t);bool known=false;
            for(auto image=images.first;image!=images.second&&!known;++image)for(int side=0;side<2;++side) {
                const auto &pc=image->second.pcurve[side];
                if(image->second.surface[side]!=&surface||!pc||!pc->domain().contains(t))continue;
                const auto uv=pc->point(t);
                known=distance(surface.point(uv.x(),uv.y()),point)<=budget;
            }
            if(!known&&!surfaceWithinTolerance(surface,point,budget,&hint))return false;
        }
        return true;
    };
    std::vector<Body::BuildFace> faces;
    for (const auto &[subFace, flip] : kept) {
        cancellationPoint();
        const Face &face = bodies_[subFace.body].face(subFace.face);
        Body::BuildFace built;
        built.surface = face.surface;
        built.sense = flip ? !face.sense : face.sense;
        for (const Cycle &cycle : subFace.cycles) {
            cancellationPoint();
            std::vector<Piece> pieces = cycle.pieces;
            if (flip) {
                std::reverse(pieces.begin(), pieces.end());
                for (Piece &piece : pieces) piece = piece.reversed();
            }
            // Speroni: un taglio che entra nella faccia e finisce dentro (per
            // esempio dove l'altro solido la tocca soltanto) e' percorso
            // avanti e indietro di seguito e non divide nulla.
            auto sameReversed = [&](const Piece &a, const Piece &b) {
                return distance(a.start(), b.end()) <= tolerance_ && distance(a.end(), b.start()) <= tolerance_
                    && (distance(a.middle(), b.middle()) <= 10.0 * tolerance_ || projectPoint(*a.curve, b.middle(), a.range).distance <= 10.0 * tolerance_);
            };
            for (bool removed = true; removed && pieces.size() >= 2;) {
                removed = false;
                for (std::size_t i = 0; i < pieces.size() && pieces.size() >= 2; ++i) {
                    const std::size_t j = (i + 1) % pieces.size();
                    if (!sameReversed(pieces[i], pieces[j])) continue;
                    pieces.erase(pieces.begin() + std::max(i, j));
                    pieces.erase(pieces.begin() + std::min(i, j));
                    removed = true;
                    break;
                }
            }
            if (pieces.empty()) continue;
            std::vector<Body::BuildFin> loop;
            for (const Piece &piece : pieces) {
                const int vs = vertexOf(piece.startNode(), piece.startTolerance()), ve = vertexOf(piece.endNode(), piece.endTolerance());
                const Vec3 middle = piece.middle();
                // Tratto piu' corto della tolleranza del vertice in cui comincia e finisce: sparisce.
                if (vs == ve && vertexTolerances[std::size_t(vs)] > tolerance_
                    && distance(piece.start(), middle) <= 2.0 * vertexTolerances[std::size_t(vs)])
                    continue;
                int index = -1;
                auto &matching = edgesByEnds[std::minmax(vs, ve)];
                for (int e : matching) {
                    if (distance(edgeMiddles[e], middle) <= 10.0 * tolerance_
                        || projectPoint(*edges[e].curve, middle, edges[e].range).distance <= 10.0 * tolerance_) {
                        index = e;
                        break;
                    }
                }
                if (index < 0) {
                    Body::BuildEdge edge;
                    edge.curve = piece.curve;
                    edge.range = piece.range;
                    edge.start = piece.forward ? vs : ve;
                    edge.end = piece.forward ? ve : vs;
                    edge.tolerance = piece.tolerance;
                    edges.push_back(edge);
                    edgeMiddles.push_back(middle);
                    edgeSurfaces.push_back({face.surface.get()});
                    index = int(edges.size()) - 1;
                    matching.push_back(index);
                } else {
                    auto &existing=edges[std::size_t(index)];
                    const double budget=std::max({linearResolution(),existing.tolerance,piece.tolerance});
                    if(existing.curve!=piece.curve&&!fitsSurface(existing.curve,existing.range,*face.surface,budget)) {
                        bool compatible=fitsSurface(piece.curve,piece.range,*face.surface,budget);
                        for(const Surface *owner:edgeSurfaces[std::size_t(index)])
                            if(compatible&&!fitsSurface(piece.curve,piece.range,*owner,budget))compatible=false;
                        // Se nessuna delle due curve abbinate rispetta entrambi
                        // gli appoggi, un eventuale fallimento ammette una seconda
                        // costruzione con i bordi distinti. Non variare il budget.
                        if (!compatible) closeContacts_ = true;
                        if(compatible) {
                            // Due rappresentazioni dello stesso bordo sono
                            // gia' state abbinate. Il primo candidato puo'
                            // non appartenere all'altra faccia: conserva la
                            // curva sorgente che rispetta tutti gli appoggi,
                            // senza adattarla o aumentare il budget.
                            const auto oldPoint=existing.curve->point(0.5*(existing.range.lo+existing.range.hi));
                            const auto parameter=projectPoint(*piece.curve,oldPoint,piece.range).parameter;
                            const bool reverse=dot(existing.curve->derivative(0.5*(existing.range.lo+existing.range.hi)),piece.curve->derivative(parameter))<0;
                            const auto resetFin=[&](Body::BuildFin &fin) {
                                if(fin.edge!=index)return;
                                if(reverse)fin.sense=!fin.sense;
                                fin.pcurve.reset();fin.pcurveTolerance=0;
                            };
                            for(auto &previous:faces)for(auto &cycle:previous.loops)for(auto &fin:cycle)resetFin(fin);
                            for(auto &cycle:built.loops)for(auto &fin:cycle)resetFin(fin);
                            for(auto &fin:loop)resetFin(fin);
                            existing.curve=piece.curve;existing.range=piece.range;
                            existing.start=piece.forward?vs:ve;existing.end=piece.forward?ve:vs;
                            edgeMiddles[std::size_t(index)]=middle;
                        }
                    }
                    auto &owners=edgeSurfaces[std::size_t(index)];
                    if(std::find(owners.begin(),owners.end(),face.surface.get())==owners.end())owners.push_back(face.surface.get());
                }
                // Il bordo condiviso eredita il budget di entrambi gli usi,
                // anche quando la prima faccia lo aveva creato esatto.
                edges[index].tolerance = std::max(edges[index].tolerance, piece.tolerance);
                // Estremi presi su un edge tollerante: la curva puo' finire appena
                // oltre il bordo della superficie, l'edge diventa tollerante.
                for (const auto &[t, snapped] : {std::pair<double, double>{piece.range.lo, piece.loTolerance}, {piece.range.hi, piece.hiTolerance}})
                    if (snapped > 0.0) {
                        const double gap = projectPoint(*face.surface, piece.curve->point(t)).distance;
                        if (gap > tolerance_) edges[index].tolerance = std::max(edges[index].tolerance, 1.5 * gap);
                    }
                // Verso della fin: tangente di percorrenza contro quella dell'edge nel punto medio.
                const Body::BuildEdge &edge = edges[index];
                const Vec3 edgeTangent = edge.curve->derivative(0.5 * (edge.range.lo + edge.range.hi));
                const CurveProjection<3> onPiece = projectPoint(*piece.curve, edgeMiddles[index], piece.range);
                Body::BuildFin fin;
                fin.edge = index;
                fin.sense = dot(piece.tangentAt(onPiece.parameter), edgeTangent) > 0.0;
                // Conserva la SP-curve del tratto sorgente quando la curva
                // 3D mantiene lo stesso parametro. Prima l'uso originale della
                // cucitura, poi gli altri usi compatibili. Riproiettarla puo' scegliere
                // un altro ramo di una superficie estrusa o di un loft.
                if (piece.source.valid()) {
                    const Body &source = bodies_[subFace.body];
                    const Edge &original = source.edge(piece.source);
                    if (original.curve == edge.curve && edge.range.lo >= original.range.lo && edge.range.hi <= original.range.hi) {
                        for (FinId id : {piece.sourceFin, original.forward, original.backward}) {
                            if (!id.valid() || source.finFace(id) != subFace.face) continue;
                            fin.pcurve = source.fin(id).pcurve;
                            fin.pcurveTolerance = source.fin(id).pcurveTolerance;
                            break;
                        }
                    }
                }
                if (history && piece.source.valid())
                    assemblyOrigins.push_back(
                        {faces.size(),
                         built.loops.size(),
                         loop.size(),
                         {subFace.body, EntityKind::Edge, piece.source.index, HistoryRelation::Modified},
                         false});
                if (history && declareCutEdges && piece.cut && !piece.source.valid() && piece.partner.valid()) {
                    assemblyOrigins.push_back({faces.size(), built.loops.size(), loop.size(),
                                               {subFace.body, EntityKind::Face, subFace.face.index, HistoryRelation::Generated}, true});
                    assemblyOrigins.push_back({faces.size(), built.loops.size(), loop.size(),
                                               {1 - subFace.body, EntityKind::Face, piece.partner.index, HistoryRelation::Generated}, true});
                    for (const FaceId partner : piece.coincidentPartners)
                        assemblyOrigins.push_back({faces.size(), built.loops.size(), loop.size(),
                                                   {1 - subFace.body, EntityKind::Face, partner.index, HistoryRelation::Generated}, true});
                }
                if (piece.boundarySource.body >= 0) {
                    boundaryUses.push_back(
                        {faces.size(), built.loops.size(), loop.size(), piece.boundarySource, piece.curve});
                    if (history)
                        assemblyOrigins.push_back({faces.size(),
                                                   built.loops.size(),
                                                   loop.size(),
                                                   {piece.boundarySource.body, EntityKind::Edge,
                                                    piece.boundarySource.edge.index, HistoryRelation::Modified},
                                                   true});
                }
                if (edgeSources)
                    imprintUses.push_back({faces.size(), built.loops.size(), loop.size(), piece.imprintSource});
                loop.push_back(fin);
            }
            if (!loop.empty()) built.loops.push_back(std::move(loop));
        }
        faces.push_back(std::move(built));
    }
    pairRadially(vertices, edges, edgeMiddles, faces);
    splitVertices(vertices, edges, faces);
    Body result;
    try {
        result = sheetResult ? Body::buildSheet(vertices, edges, faces) : Body::build(vertices, edges, faces);
    } catch (const std::invalid_argument &error) {
        failedCoincidentAssembly_ = !sheetResult && operation_ == BooleanOperation::Unite
            && std::any_of(arcs_.begin(), arcs_.end(), [](const Arc &arc) { return arc.coplanar; });
        throw std::domain_error(std::string("booleanOperation: risultato non chiuso (") + error.what() + ")");
    }
    // Il mapping nasce dalla fin realmente montata. Body::build conserva
    // l'indice BuildEdge; pairRadially puo' cambiarlo e viene quindi letto
    // soltanto dopo pairing/splitVertices, senza cercare curve vicine.
    for (const auto &use : boundaryUses) {
        const int edge = faces.at(use.face).loops.at(use.loop).at(use.fin).edge;
        const auto &built = edges.at(std::size_t(edge));
        if (built.curve.get() != use.curve.get())
            throw std::domain_error(
                "booleanOperation: geometria originale del bordo condiviso modificata durante l'assemblaggio");
        boundaryOutputs.push_back({edge, faces.at(use.face).surface, use.curve, use.source});
    }
    const auto installBoundaryPCurves = [&](Body &body) {
        for (const auto &output : boundaryOutputs) {
            cancellationPoint();
            const EdgeId edgeId(output.edge);
            if (!body.contains(edgeId))
                throw std::domain_error("booleanOperation: bordo condiviso non conservato");
            const auto &edge = body.edge(edgeId);
            if (edge.curve.get() != output.original.get() || edge.curve->type() != CurveType::Ellipse)
                throw std::domain_error("booleanOperation: curva originale del bordo condiviso non conservata");
            const auto &source = output.source;
            const auto &originalEdge = bodies_[source.body].edge(source.edge);
            const auto &ellipse = static_cast<const Ellipse<3> &>(*edge.curve);
            if (!originalEdge.range.contains(edge.range.lo) || !originalEdge.range.contains(edge.range.hi) ||
                !source.intersection || source.intersection->type() != CurveType::Line ||
                !detail::certifyEllipseBoundarySegment(
                    ellipse, edge.range, source.forward, static_cast<const Line<3> &>(*source.intersection),
                    source.intersectionRange.lo, source.intersectionRange.hi, *output.surface,
                    *bodies_[source.body].face(source.face).surface, std::min(tolerance_, linearResolution())))
                throw std::domain_error("booleanOperation: intervallo finale del bordo condiviso non certificabile");
            bool found = false;
            for (FinId finId : {edge.forward, edge.backward}) {
                if (!finId.valid() || body.face(body.finFace(finId)).surface.get() != output.surface.get())
                    continue;
                const auto first = projectPoint(*output.surface, edge.curve->point(edge.range.lo));
                const auto last = projectPoint(*output.surface, edge.curve->point(edge.range.hi));
                Vec2 a(first.u, first.v), b(last.u, last.v);
                if (output.surface->isUPeriodic()) {
                    const double period = output.surface->uPeriod();
                    b[0] += std::nearbyint((a[0] - b[0]) / period) * period;
                }
                auto pcurve = std::make_shared<BSplineCurve<2>>(
                    1, std::vector<double>{edge.range.lo, edge.range.lo, edge.range.hi, edge.range.hi},
                    std::vector<Vec2>{a, b});
                const double bound = detail::ellipseAffinePCurveError(ellipse, edge.range, *output.surface, *pcurve);
                if (!std::isfinite(bound) || bound < 0 || bound > std::min(tolerance_, linearResolution()))
                    throw std::domain_error("booleanOperation: immagine UV del bordo condiviso non certificabile");
                auto &fin = body.fin(finId);
                fin.pcurve = std::move(pcurve);
                fin.pcurveTolerance = std::max(bound, std::numeric_limits<double>::min());
                found = true;
            }
            if (!found)
                throw std::domain_error("booleanOperation: faccia del bordo condiviso non conservata");
        }
    };
    BodyHistory declared;
    if (history) {
        std::vector<const Body *> operands{&bodies_[0]};
        if (operandCount == 2) operands.push_back(&bodies_[1]);
        declared = makeHistory(operands, result);
        std::map<int, std::vector<HistoryLink>> mounted;
        std::set<int> declaredEdges;
        for (const auto &use : assemblyOrigins) {
            const int edge = faces.at(use.face).loops.at(use.loop).at(use.fin).edge;
            auto &origins = mounted[edge];
            if (std::none_of(origins.begin(), origins.end(), [&](const auto &link) {
                    return link.operand == use.origin.operand && link.kind == use.origin.kind &&
                           link.index == use.origin.index;
                }))
                origins.push_back(use.origin);
            if (use.declared)
                declaredEdges.insert(edge);
        }
        for (int edge : declaredEdges)
            declared.declareOrigins(EntityKind::Edge, edge, mounted.at(edge));
        const auto built = result.faces();
        if (built.size() != kept.size()) throw std::logic_error("booleanOperation: mappa delle facce incoerente");
        for (std::size_t i = 0; i < built.size(); ++i) {
            const auto &source = kept[i].first;
            const auto relation = source.unchanged && !kept[i].second ? HistoryRelation::Same : HistoryRelation::Modified;
            std::vector<HistoryLink> origins{{source.body, EntityKind::Face, source.face.index, relation}};
            for (FaceId other : source.coincidentFaces)
                origins.push_back({1 - source.body, EntityKind::Face, other.index, HistoryRelation::Modified});
            declared.declareOrigins(EntityKind::Face, built[i].index, std::move(origins));
        }
    }
    // SP-curve approssimate delle curve tracciate (le altre le calcola computePCurves).
    for (FinId f : result.fins()) {
        cancellationPoint();
        Fin &fin = result.fin(f);
        if (fin.pcurve) continue;
        const auto found = pcurves_.equal_range(result.edge(fin.edge).curve.get());
        const Surface *surface = result.face(result.finFace(f)).surface.get();
        for(auto it=found.first;it!=found.second;++it)for(int k=0;k<2;++k)
            if(it->second.surface[k]==surface && it->second.pcurve[k]){
                fin.pcurve=it->second.pcurve[k];
                fin.pcurveTolerance=std::max(it->second.deviation,std::numeric_limits<double>::min());
            }
    }
    // Estremi che toccano il vertice solo entro la tolleranza della booleana
    // (punti uniti da curve diverse: un'isoparametrica esatta e una curva
    // tracciata) o dei vertici tolleranti dei body: l'edge diventa tollerante.
    auto tolerantEnds = [&](Body &body) {
        for (EdgeId e : body.edges()) {
            cancellationPoint();
            Edge &edge = body.edge(e);
            if (!edge.curve) continue;
            const Vec3 a = edge.curve->point(edge.range.lo), b = edge.curve->point(edge.range.hi);
            const double gap = std::max(distance(a, body.vertex(body.edgeStart(e)).point), distance(b, body.vertex(body.edgeEnd(e)).point));
            if (gap > edge.tolerance && gap <= std::max(tolerance_, vertexTolerance_)) edge.tolerance = 1.01 * gap;
        }
        // Vertici tolleranti (le curve che vi arrivano si fermano entro la loro
        // tolleranza): la tolleranza resta sul vertice per le operazioni successive.
        for (EdgeId e : body.edges()) {
            cancellationPoint();
            const Edge &edge = body.edge(e);
            if (!edge.curve) continue;
            for (const auto &[v, t] : {std::pair<VertexId, double>{body.edgeStart(e), edge.range.lo}, {body.edgeEnd(e), edge.range.hi}}) {
                const double gap = distance(body.vertex(v).point, edge.curve->point(t));
                if (gap > 1e-7) body.vertex(v).tolerance = std::max(body.vertex(v).tolerance, 1.01 * gap);
            }
        }
    };
    tolerantEnds(result);
    installBoundaryPCurves(result);
    computePCurves(result);
    if (unify_) {
        BodyHistory unified;
        result = unifySameDomain(result, tolerance_, (history || !boundaryOutputs.empty()) ? &unified : nullptr);
        std::vector<BoundaryOutput> nextBoundaryOutputs;
        for (const auto &output : boundaryOutputs) {
            const auto descendants = unified.descendants(EntityKind::Edge, 0, output.edge);
            if (descendants.empty())
                throw std::domain_error("booleanOperation: genealogia finale del bordo condiviso mancante");
            for (int descendant : descendants) {
                auto next = output;
                next.edge = descendant;
                nextBoundaryOutputs.push_back(std::move(next));
            }
        }
        boundaryOutputs = std::move(nextBoundaryOutputs);
        if (history) declared = BodyHistory::compose(declared, unified, 0);
    }
    installBoundaryPCurves(result);
    tolerantEnds(result);
    const bool fullCheck = pass_ == BooleanPass::GeometricSplits || pass_ == BooleanPass::SeparateContacts;
    const auto issues = checkBody(result, {true, pass_ == BooleanPass::PreserveCoincidentEnds || fullCheck, fullCheck});
    if (!issues.empty())
        throw std::domain_error("booleanOperation: risultato non valido (" + describe(issues.front().code) + ": " + issues.front().message + ")");
    if (edgeSources) {
        std::map<int, int> mounted;
        for (const auto &use : imprintUses) {
            const int edge = faces.at(use.face).loops.at(use.loop).at(use.fin).edge;
            auto [entry, inserted] = mounted.emplace(edge, use.source);
            if (!inserted && entry->second != use.source) entry->second = -1;
        }
        for (const auto &[edge, source] : mounted)
            if (source >= 0) edgeSources->emplace_back(EdgeId(edge), source);
    }
    if (history) *history = std::move(declared);
    return result;
}

}

std::vector<BodySectionCurve> bodySectionCurves(const Body &a, const Body &b, const BooleanOptions &options) {
    return BooleanBuilder(a, b, BooleanOperation::Intersect, options).section();
}

std::vector<BodySectionCurve> bodySectionCurvesWithOrigins(const Body &a, const Body &b, const BooleanOptions &options) {
    return BooleanBuilder(a, b, BooleanOperation::Intersect, options).section(true);
}

Body booleanOperation(const Body &a, const Body &b, BooleanOperation operation, const BooleanOptions &options, BodyHistory *history) {
    if (const auto *model = detail::RigidModel::of(a)) {
        const auto *tool = detail::RigidModel::of(b);
        if (tool && model->samePose(*tool)) {
            if (history) *history = {};
            BodyHistory raw;
            auto result = booleanOperation(*model->local, *tool->local, operation, options, history ? &raw : nullptr);
            return model->place(a, result, history, raw, &b);
        }
    }
    // Su un utensile poliedrico lo spigolo corto fra i piani della
    // cava è reale. Per un utensile curvo può essere la traccia numerica
    // di un contatto tangente (es. un raccordo toroidale). In quel caso
    // non sostituire una costruzione già valida.
    const auto planarTool = [](const Body &tool) {
        for (FaceId f : tool.faces()) if (!isPlane(*tool.face(f).surface)) return false;
        return true;
    };
    const auto tolerantVertex = [](const Body &body) {
        for (VertexId v : body.vertices())
            if (body.vertex(v).tolerance > linearResolution()) return true;
        return false;
    };
    BooleanOptions precise = options;
    precise.tolerance = std::min(options.tolerance, contactResolution());
    BooleanPass pass = BooleanPass::BoundarySubstitution;
    bool separateContacts = false;
    for (;;) {
        if (history) *history = BodyHistory();
        const auto &settings = pass == BooleanPass::SeparateContacts ? precise : options;
        BooleanBuilder builder(a, b, operation, settings, pass);
        try {
            auto result = builder.run(history);
            // Un taglio può chiudersi anche perdendo un lato corto. Se la
            // soppressione di un intervallo ha introdotto un nuovo vertice
            // tollerante su operandi precisi, preferire una costruzione
            // verificata che conservi anche la precisione degli operandi.
            if (operation == BooleanOperation::Subtract && pass != BooleanPass::SeparateContacts
                && !a.isSheet() && !b.isSheet() && builder.mergedShortCut() && tolerantVertex(result)
                && planarTool(b)) {
                BodyHistory exactHistory;
                try {
                    auto exact = BooleanBuilder(a, b, operation, precise, BooleanPass::SeparateContacts)
                        .run(history ? &exactHistory : nullptr);
                    const auto edges = exact.edges();
                    if (exact.shells().size() == result.shells().size() && !tolerantVertex(exact)
                        && std::none_of(edges.begin(), edges.end(), [&](EdgeId e) {
                            return exact.edge(e).tolerance > linearResolution();
                        })) {
                        if (history) *history = std::move(exactHistory);
                        return exact;
                    }
                } catch (const OperationCancelled &) {
                    throw;
                } catch (const std::domain_error &) {
                    // Resta il taglio già verificato.
                }
            }
            return result;
        } catch (const OperationCancelled &) {
            throw;
        } catch (const std::domain_error &) {
            // Ogni prova ricostruisce l'output e la genealogia dagli operandi originali.
            separateContacts = separateContacts || builder.hasCloseContacts();
            if (pass == BooleanPass::SeparateContacts) throw;
            if (pass == BooleanPass::BoundarySubstitution && builder.usedBoundarySubstitution())
                pass = BooleanPass::Standard;
            else if (pass != BooleanPass::GeometricSplits && pass != BooleanPass::PreserveCoincidentEnds && builder.failedCoincidentAssembly())
                pass = BooleanPass::PreserveCoincidentEnds;
            else if (pass != BooleanPass::GeometricSplits && builder.failedNearSplit())
                pass = BooleanPass::GeometricSplits;
            else if (separateContacts && !a.isSheet() && !b.isSheet())
                pass = BooleanPass::SeparateContacts;
            else
                throw;
        }
    }
}

Body clipSolidByFace(const Body &solid,const Body &face,bool positive,const BooleanOptions &options,BodyHistory *history) {
    if(history)*history={};
    return BooleanBuilder(solid,face,BooleanOperation::Intersect,options).clipFace(positive,history);
}

Body uniteDisjointBodies(const Body &a, const Body &b, const BooleanOptions &options, BodyHistory *history) {
    if (history) *history = BodyHistory();
    return BooleanBuilder(a, b, BooleanOperation::Unite, options).adjacentRun(history);
}

std::vector<Body> splitSheet(const Body &sheet, const Body &tool, const BooleanOptions &options, std::vector<BodyHistory> *histories) {
    if(histories)histories->clear();
    return BooleanBuilder(sheet, tool, BooleanOperation::Intersect, options).split(histories);
}

Body partitionSheet(const Body &sheet, const Body &tool, const BooleanOptions &options, BodyHistory *history) {
    if (history) *history = BodyHistory();
    return BooleanBuilder(sheet, tool, BooleanOperation::Intersect, options).partition(history);
}

Body imprintCurves(const Body &body, const std::vector<ImprintCurve> &curves, const std::function<bool(FaceId, const Vec3 &)> &remove,
                   const BooleanOptions &options, int *removed, BodyHistory *history,
                   std::vector<std::pair<EdgeId, int>> *edgeSources) {
    if (history) *history = BodyHistory();
    if (edgeSources) edgeSources->clear();
    return BooleanBuilder(body, Body(), BooleanOperation::Intersect, options).imprint(curves, remove, removed, history, edgeSources);
}

}

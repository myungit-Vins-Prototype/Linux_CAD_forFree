#include "fk_mass.h"
#include "fk_sew_volume.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>

#include "fk_bernstein.h"
#include "fk_bspline.h"
#include "fk_bspline_isoline.h"
#include "fk_cap_offset.h"
#include "fk_intersect.h"
#include "fk_precision.h"
#include "fk_pcurve.h"
#include "fk_pcurve_checks.h"
#include "fk_parallel_ranges.h"
#include "fk_quadrature.h"
#include "fk_surface_algo.h"
#include "fk_surface_curve_bounds.h"

namespace ForgeCad::Kernel {
namespace {

using detail::Values;

// Integrandi di una faccia: |N| (area), x.N / 3 (volume), x_i (x.N) / 4,
// x_i x_j (x.N) / 5 con ij = xx, yy, zz, xy, xz, yz. N = Su x Sv, x relativo
// al punto di riferimento (vicino al body, per non perdere cifre).
constexpr std::size_t kFaceValues = 11;
using FaceValues = Values<kFaceValues>;

// Arrotondamento ammesso, relativo alle grandezze: sulla quadratura interna
// quello dei double; lungo i loop anche il rumore dell'inversione (u, v).
constexpr double kInnerRoundoff = 50.0 * 2.220446049250313e-16;
constexpr double kLoopRoundoff = 1000.0 * 2.220446049250313e-16;
// SP-curve approssimate usate come bordo del dominio (u, v) al posto
// dell'inversione: lo scarto e' sotto quello che conta nelle proprieta' di massa.
constexpr double kMassPCurveTolerance = 1e-8;

struct Sample {
    double t;
    Vec2 uv;
};

// Superficie con i parametri scambiati: S'(u, v) = S(v, u). Serve ai loop
// avvolti nella direzione v del toro, che diventano avvolti in u (il caso
// gestito dalle fasce). Scambiare i parametri inverte la normale Su x Sv.
class SwappedSurface final : public Surface {
public:
    explicit SwappedSurface(SurfacePtr base) : base_(std::move(base)) {}
    SurfaceType type() const override { return base_->type(); }
    Interval uDomain() const override { return base_->vDomain(); }
    Interval vDomain() const override { return base_->uDomain(); }
    bool isUPeriodic() const override { return base_->isVPeriodic(); }
    bool isVPeriodic() const override { return base_->isUPeriodic(); }
    double uPeriod() const override { return base_->vPeriod(); }
    double vPeriod() const override { return base_->uPeriod(); }
    void evaluate(double u, double v, int order, Vec3 *out) const override {
        std::vector<Vec3> swapped(std::size_t((order + 1) * (order + 1)));
        base_->evaluate(v, u, order, swapped.data());
        for (int k = 0; k <= order; ++k)
            for (int l = 0; l <= order; ++l) out[derivativeIndex(k, l, order)] = swapped[std::size_t(derivativeIndex(l, k, order))];
    }
    std::vector<double> uBreakpoints(const Interval &range) const override { return base_->vBreakpoints(range); }
    std::vector<double> vBreakpoints(const Interval &range) const override { return base_->uBreakpoints(range); }

private:
    SurfacePtr base_;
};

// SP-curve con le coordinate scambiate (per SwappedSurface).
class SwappedCurve final : public Curve<2> {
public:
    explicit SwappedCurve(CurvePtr<2> base) : base_(std::move(base)) {}
    const Curve<2> *basis() const { return base_.get(); }
    CurveType type() const override { return base_->type(); }
    Interval domain() const override { return base_->domain(); }
    bool isPeriodic() const override { return base_->isPeriodic(); }
    double period() const override { return base_->period(); }
    void evaluate(double t, int order, Vec2 *out) const override {
        base_->evaluate(t, order, out);
        for (int k = 0; k <= order; ++k) out[k] = Vec2(out[k][1], out[k][0]);
    }
    void evaluateLeft(double t, int order, Vec2 *out) const override {
        base_->evaluateLeft(t, order, out);
        for (int k = 0; k <= order; ++k) out[k] = Vec2(out[k][1], out[k][0]);
    }
    std::vector<double> breakpoints(const Interval &range) const override { return base_->breakpoints(range); }

private:
    CurvePtr<2> base_;
};

// I loop della faccia avanzano di un periodo in v ma non in u (su una
// superficie periodica in entrambe le direzioni)?
bool wrapsOnlyInV(const Body &body, const Face &face) {
    const Surface &surface = *face.surface;
    if (!surface.isVPeriodic()) return false;
    bool inV = false;
    for (LoopId l : face.loops) {
        Vec2 travelled;
        for (FinId f : body.loopFins(l)) {
            const Fin &fin = body.fin(f);
            if (!fin.pcurve) return false;
            const Edge &edge = body.edge(fin.edge);
            const Vec2 a = fin.pcurve->point(fin.sense ? edge.range.lo : edge.range.hi);
            const Vec2 b = fin.pcurve->point(fin.sense ? edge.range.hi : edge.range.lo);
            travelled += b - a;
        }
        if (surface.isUPeriodic() && std::fabs(travelled[0]) > 0.5 * surface.uPeriod()) return false;
        inV = inV || std::fabs(travelled[1]) > 0.5 * surface.vPeriod();
    }
    return inV;
}

// Una fin con la sua immagine nello spazio (u, v), con i parametri periodici
// "srotolati" in modo continuo lungo il loop: l'SP-curve esatta della fin
// traslata di `shift` (periodi interi) o, se manca, campioni ottenuti
// invertendo la superficie.
struct FinTrack {
    CurvePtr<3> curve;  // assente solo sul tratto UV interno a un vertice tollerante
    Interval range;
    bool sense = true;
    CurvePtr<2> pcurve;
    Vec2 shift;
    double acceptance = 0.0;      // distanza ammessa tra edge e superficie
    std::vector<Sample> samples;  // t crescente
    std::optional<Interval> inverseSpan;  // campata U nella carta trasposta
};

// Ogni worker usa una sola tabella di basi V durante la riduzione del
// guscio. Le superfici appartengono al corpo vivo fino al join. Il campione
// verifica anche l'identita' del supporto prima di riusare i coefficienti.
using PanelCache = std::vector<std::array<detail::BSplineUIsoline::BasisSample, 15>>;
struct IntegrationWork {
    detail::RangeTeam *team;
    std::size_t owner;
    PanelCache *caches;
};

// Il verso di una shell dipende solo dal flusso. Condividiamo dominio,
// avvolgimenti e controllo dell'errore senza integrare area e momenti
// (ne' far dipendere la suddivisione dalla loro convergenza).
template<bool VolumeOnly>
class FaceIntegrator {
    static constexpr std::size_t count = VolumeOnly ? 1 : kFaceValues;
    // Lungo i loop, oltre a -G du: du, v du e dv (avvolgimenti e quota media).
    static constexpr std::size_t kLoopValues = count + 3;
    using FaceValues = Values<count>;
    using LoopValues = Values<kLoopValues>;
    using FaceEvaluation = detail::Evaluation<count>;
    using LoopEvaluation = detail::Evaluation<kLoopValues>;

public:
    FaceIntegrator(const Body &body, FaceId face, const Vec3 &reference, double scale, double tolerance, double trimBudget = 0.0,
                   bool cavity = false, SurfacePtr transposed = {}, detail::AssemblyGaps *gaps = nullptr,
                   bool terminalOnly = false);

    // Integrali nello spazio dei parametri, sul dominio della faccia con
    // l'orientamento di (u, v): flusso oppure tutte le proprieta'.
    FaceValues domainIntegrals(IntegrationWork work = {});


private:
    FaceEvaluation integrand(double u, double v) const;
    FaceEvaluation integrand(const Vec3 *jet) const;
    FaceEvaluation inner(double u, double v, PanelCache &panels) const;  // G(u, v)
    FaceEvaluation inner(double u, double v) const { return inner(u, v, work_.caches[work_.owner]); }
    FaceValues band(double vEnd) const;          // \int_{periodo} G(u, vEnd) du
    FaceValues integrateLoops(IntegrationWork work);
    bool partitioned_ = false;
    LoopValues finIntegral(const FinTrack &track) const;

    Vec2 invert(const Vec3 &p, const Vec2 &guess, double acceptance) const;
    Vec2 invertAt(const FinTrack &track, double t, const Vec3 &p) const;
    void unwrap(Vec2 &uv, const Vec2 &guess) const;
    bool bigJump(const Vec2 &a, const Vec2 &b) const;
    void refine(const FinTrack &track, const Sample &a, const Sample &b, int depth, std::vector<Sample> &out) const;
    bool degenerateAt(double v) const;

    const Surface *surface_;
    SurfacePtr swapped_;  // superficie con i parametri scambiati, se serve
    const Surface *base_ = nullptr;  // la superficie vera (per proiezione e inversione)
    bool sense_;
    Vec3 reference_;
    double scale_, tolerance_;
    bool cavity_;
    double v0_ = 0.0;
    double u0_ = 0.0;  // origine della primitiva nella carta originale
    std::vector<std::pair<Vec2, Vec2>> ends_;  // fine della fin e inizio della successiva
    IntegrationWork work_{};
    std::vector<std::vector<FinTrack>> loops_;
    // Cammini lungo la linea di un polo tra due fin del loop (u da `from` a `to`).
    struct Walk {
        double v, from, to;
    };
    std::vector<std::vector<Walk>> walks_;
};

// Il certificato continuo segue le geometrie immutabili, non l'identità
// della fin. Una cucitura può conservare lo stesso bordo su un altro corpo.
bool certifiedBoundary(const Edge &edge, const SurfacePtr &surface, const CurvePtr<2> &trim,
                       double budget, detail::AssemblyGaps *gaps) {
    cancellationPoint();
    const bool reusable = gaps && budget > 0. && std::isfinite(budget) &&
        dynamic_cast<const BSplineSurface *>(surface.get()) &&
        dynamic_cast<const BSplineCurve<3> *>(edge.curve.get()) &&
        dynamic_cast<const BSplineCurve<2> *>(trim.get());
    if (reusable) {
        std::lock_guard<std::mutex> guard(gaps->mutex);
        const auto it = gaps->trimBounds.find(trim.get());
        if (it != gaps->trimBounds.end()) {
            const auto &v = it->second;
            if (v.trim.lock() == trim && v.edge.lock() == edge.curve && v.surface.lock() == surface &&
                edge.range.lo == v.range.lo && edge.range.hi == v.range.hi && v.gap <= budget) return true;
        }
    }
    const auto proof = detail::surfaceCurveResidualBound(edge.curve, surface, trim, edge.range, budget);
    if (proof.status != detail::SurfaceCurveBoundStatus::Certified) return false;
    if (reusable && std::isfinite(proof.upperBound)) {
        std::lock_guard<std::mutex> guard(gaps->mutex);
        if (gaps->trimBounds.size() < 4096)
            gaps->trimBounds[trim.get()] = {surface, edge.curve, trim, edge.range, proof.upperBound};
    }
    return true;
}

// L'inversione resta sulla superficie originale. Se la traccia guida
// è contenuta in una sola cella terminale non introduce nodi interni.
// Controlliamo anche tutti i punti invertiti (inclusi quelli adattivi).
Interval terminalSpan(const BSplineSurface &s, const CurvePtr<2> &guide) {
    const auto *curve = dynamic_cast<const BSplineCurve<2> *>(guide.get());
    if (curve && s.vPoleCount() == s.vDegree() + 1) {
        const auto &knots = s.uKnots();
        const double left = knots[s.uDegree() + 1], right = knots[s.uPoleCount() - 1];
        bool first = true, last = true;
        for (const Vec2 &pole : curve->poles()) {
            cancellationPoint();
            first = first && pole.y() < left;
            last = last && pole.y() > right;
        }
        constexpr double inf = std::numeric_limits<double>::infinity();
        if (first) return {-inf, left};
        if (last) return {right, inf};
    }
    throw std::domain_error("shellSignedVolume: bordo invertito su più campate");
}

template<bool VolumeOnly>
FaceIntegrator<VolumeOnly>::FaceIntegrator(const Body &body, FaceId faceId, const Vec3 &reference, double scale, double tolerance,
                               double trimBudget, bool cavity, SurfacePtr transposed, detail::AssemblyGaps *gaps, bool terminalOnly)
    : swapped_(std::move(transposed)), reference_(reference), scale_(scale), tolerance_(tolerance), cavity_(cavity) {
    const Face &face = body.face(faceId);
    if (!face.surface) throw std::invalid_argument("massProperties: faccia senza superficie");
    surface_ = face.surface.get();
    base_ = surface_;
    sense_ = face.sense;
    const bool swap = swapped_ || wrapsOnlyInV(body, face);
    if (swap) {
        // Nel piano (u', v') scambiato i loop girano al contrario: il verso
        // del dominio si inverte; la normale fisica resta quella di S (vedi integrand).
        if (!swapped_) swapped_ = std::make_shared<SwappedSurface>(face.surface);
        surface_ = swapped_.get();
        sense_ = !sense_;
    }

    bool first = true;
    Vec2 previous;  // ultimo campione: i loop successivi si srotolano vicino a questo
    // Poli: u non e' definito e il loop che vi passa cammina lungo la linea del
    // polo (nel verso che lascia il dominio a sinistra) fino alla fin successiva.
    const std::vector<SurfacePole> poles = swap ? std::vector<SurfacePole>() : surfacePoles(*base_);
    const double uPeriod = surface_->isUPeriodic() ? surface_->uPeriod() : 0.0;
    for (LoopId l : face.loops) {
        const std::vector<FinId> fins = body.loopFins(l);
        if (fins.empty()) continue;  // vertice isolato
        std::vector<FinTrack> tracks;
        std::vector<Walk> walks;
        const auto joinEnds = [&](const Vec2 &from, const Vec2 &to, double budget, VertexId common) {
            // Le due fin consecutive condividono già il vertice. Sul
            // supporto non periodico integrare anche il segmento UV fra
            // i due piedi nello stesso vertice esplicitamente tollerante.
            // Non spostare i bordi né modificare la topologia.
            const auto &vertex = body.vertex(common);
            if (vertex.tolerance > linearResolution() && !surface_->isUPeriodic() && !surface_->isVPeriodic() &&
                (surface_->type() == SurfaceType::BSpline || surface_->type() == SurfaceType::CapOffset)) {
                const auto inside = [&](const Vec2 &p) {
                    return distance(surface_->point(p.x(), p.y()), vertex.point) <= vertex.tolerance;
                };
                if (inside(from) && inside(to) && inside(.5 * (from + to))) {
                    if (from.x() == to.x()) return;
                    FinTrack segment;
                    segment.range = {0., 1.};
                    segment.pcurve = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0., 0., 1., 1.},
                                                                        std::vector<Vec2>{from, to});
                    tracks.push_back(std::move(segment));
                    return;
                }
            }
            if (swapped_ && dynamic_cast<const BSplineSurface *>(surface_)) {
                if (from[0] != to[0] || from[1] != to[1]) ends_.emplace_back(from, to);
                return;
            }
            // Le inversioni dei due bordi tolleranti possono finire su UV
            // leggermente diverse allo stesso vertice. Chiudere il cammino
            // di Green sul periodo più vicino, entro il budget dei bordi.
            const auto type = surface_->type();
            if (type == SurfaceType::Plane || type == SurfaceType::Cylinder || type == SurfaceType::Cone) {
                Vec2 end = to;
                unwrap(end, from);
                if (std::abs(from.x() - end.x()) <= 64 * kMachineEpsilon * std::max({1., std::abs(from.x()), std::abs(end.x())})) return;
                if (distance(surface_->point(from.x(), from.y()), surface_->point(end.x(), end.y())) <= budget)
                    walks.push_back({0.5 * (from.y() + end.y()), from.x(), end.x()});
                return;
            }
            if(surface_->type()!=SurfaceType::BSpline || from.x()==to.x() || from.y()!=to.y())return;
            const auto iso=surface_->vIso(from.y());
            const auto *curve=dynamic_cast<const BSplineCurve<3> *>(iso.get());
            if(!curve || curve->poles().empty())return;
            const Vec3 point=curve->poles().front();
            for(const auto &pole:curve->poles())if(distance(pole,point)>linearResolution())return;
            // Un lato NURBS collassato non ha edge 3D, ma completa il
            // contorno UV nell'integrale di Green (come un polo periodico).
            walks.push_back({from.y(),from.x(),to.x()});
        };
        int previousPole = -1, loopStartPole = -1;
        bool previousTop = false;
        Vec2 loopStart;
        double previousNear = 0.0, loopStartNear = 0.0;  // u dei punti delle fin vicini agli estremi
        for (FinId f : fins) {
            const Fin &fin = body.fin(f);
            const Edge &edge = body.edge(fin.edge);
            if (!edge.curve) throw std::invalid_argument("massProperties: edge senza curva");
            FinTrack track;
            track.curve = edge.curve;
            track.range = edge.range;
            track.sense = fin.sense;
            track.acceptance = 10.0 * std::max(edge.tolerance, linearResolution()) + 1e-9 * scale_;

            CurvePtr<2> trim = fin.pcurve;
            bool useMassPCurve = trim && fin.pcurveTolerance <= kMassPCurveTolerance;
            const bool certifiedTrim = trim && !useMassPCurve && fin.pcurveTolerance <= trimBudget &&
                certifiedBoundary(edge, face.surface, trim, trimBudget, gaps);
            // Al polo di una pezza triangolare l'inversione puntuale
            // perde una coordinata UV. Raffinare la traccia sul supporto
            // originale prima di scambiare gli assi, solo per l'integrale.
            if constexpr (!VolumeOnly) {
                if (trim && !useMassPCurve && !certifiedTrim && detail::touchesDegenerateSide(*base_, edge)) {
                    const double target = 0.1 * kMassPCurveTolerance;
                    double gap = std::numeric_limits<double>::infinity();
                    auto refined = fitPCurve(*base_, edge.curve, edge.range, target, &gap);
                    if (refined && gap <= target) {
                        trim = std::move(refined);
                        useMassPCurve = true;
                    }
                }
            }
            const CurvePtr<2> pcurve = trim && swap ? std::make_shared<SwappedCurve>(trim) : trim;
            if (useMassPCurve || certifiedTrim) {
                // SP-curve esatta, o approssimata molto da vicino (curve
                // d'intersezione tracciate): niente inversione, solo lo
                // srotolamento. Un edge che sta sulla superficie solo entro la
                // sua approssimazione darebbe all'inversione un rumore di quel
                // livello, e la quadratura non convergerebbe.
                const double tStart = fin.sense ? edge.range.lo : edge.range.hi;
                const double tEnd = fin.sense ? edge.range.hi : edge.range.lo;
                const Vec2 startUV = pcurve->point(tStart);
                const double startNear = pcurve->point(tStart + (tEnd - tStart) * 0.02)[0];
                const int startPole = poleIndex(poles, edge.curve->point(tStart), track.acceptance);
                track.pcurve = pcurve;
                if (first) {
                    u0_ = startUV[0];
                    v0_ = startUV[1];
                    first = false;
                } else {
                    Vec2 shifted = startUV;
                    unwrap(shifted, previous);
                    if (tracks.size() > 0 && startPole >= 0 && startPole == previousPole && uPeriod > 0.0) {
                        shifted[0] = poleWalk(previous[0], startUV[0], uPeriod, previousTop, sense_, previousNear, startNear);
                        walks.push_back({poles[startPole].v, previous[0], shifted[0]});
                    } else if(!tracks.empty()) joinEnds(previous, shifted, tracks.back().acceptance + track.acceptance, fin.vertex);
                    track.shift = shifted - startUV;
                }
                if (tracks.empty()) {
                    loopStart = startUV + track.shift;
                    loopStartNear = startNear + track.shift[0];
                    loopStartPole = startPole;
                }
                previous = pcurve->point(tEnd) + track.shift;
                previousNear = pcurve->point(tEnd + (tStart - tEnd) * 0.02)[0] + track.shift[0];
                previousPole = poleIndex(poles, edge.curve->point(tEnd), track.acceptance);
                if (previousPole >= 0) previousTop = pcurve->point(tEnd + (tStart - tEnd) * 1e-3)[1] < poles[previousPole].v;
                tracks.push_back(std::move(track));
                continue;
            }

            if (terminalOnly && swapped_) {
                // Il solo orientamento usa la carta corta in una campata
                // terminale. Le masse isolano anche i nodi attraversati.
                if (const auto *s = dynamic_cast<const BSplineSurface *>(surface_))
                    track.inverseSpan = terminalSpan(*s, fin.pcurve);
            }

            // Campioni nel verso della fin: nodi della curva, 4 per tratto.
            std::vector<double> ts;
            const std::vector<double> breaks = edge.curve->breakpoints(edge.range);
            for (std::size_t i = 0; i + 1 < breaks.size(); ++i)
                for (int j = 0; j < 4; ++j) ts.push_back(breaks[i] + (breaks[i + 1] - breaks[i]) * j / 4.0);
            ts.push_back(breaks.back());
            if (!fin.sense) std::reverse(ts.begin(), ts.end());

            std::vector<Sample> samples;
            // Fine della fin precedente: `previous` segue i campioni di questa,
            // ma il cammino lungo il polo parte da li'.
            const Vec2 previousEnd = previous;
            for (double t : ts) {
                const Vec3 p = edge.curve->point(t);
                Sample sample{t, Vec2()};
                if (first) {
                    if (pcurve) {
                        // Una SP-curve approssimata conserva comunque il ramo
                        // della fin su una cucitura; rifinire da quel parametro.
                        sample.uv = invert(p, pcurve->point(t), track.acceptance);
                    } else {
                        const SurfaceProjection projection = projectPoint(*base_, p);
                        sample.uv = swapped_ ? Vec2(projection.v, projection.u) : Vec2(projection.u, projection.v);
                    }
                    u0_ = sample.uv[0];
                    v0_ = sample.uv[1];
                    first = false;
                } else {
                    Vec2 guess = pcurve ? pcurve->point(t) : previous;
                    unwrap(guess, previous);
                    sample.uv = invert(p, guess, track.acceptance);
                }
                if (track.inverseSpan && !track.inverseSpan->contains(sample.uv.x()))
                    throw std::domain_error("shellSignedVolume: inversione fuori campata");
                if (!samples.empty()) refine(track, samples.back(), sample, 0, samples);
                samples.push_back(sample);
                previous = sample.uv;
            }
            // Estremi nei poli: u e' il limite lungo la fin; tra la fin
            // precedente e questa il loop cammina lungo il polo.
            const int startPole = poleIndex(poles, edge.curve->point(ts.front()), track.acceptance);
            const int endPole = poleIndex(poles, edge.curve->point(ts.back()), track.acceptance);
            if (samples.size() >= 3) {
                if (startPole >= 0) samples.front().uv = Vec2(2.0 * samples[1].uv[0] - samples[2].uv[0], poles[startPole].v);
                const std::size_t n = samples.size();
                if (endPole >= 0) samples.back().uv = Vec2(2.0 * samples[n - 2].uv[0] - samples[n - 3].uv[0], poles[endPole].v);
            }
            const double startNear = samples.size() >= 2 ? samples[1].uv[0] : samples.front().uv[0];
            if (!tracks.empty()) {
                double target = samples.front().uv[0];
                if (startPole >= 0 && startPole == previousPole && uPeriod > 0.0) {
                    target = poleWalk(previousEnd[0], target, uPeriod, previousTop, sense_, previousNear, startNear);
                    walks.push_back({poles[startPole].v, previousEnd[0], target});
                } else joinEnds(previousEnd, samples.front().uv, tracks.back().acceptance + track.acceptance, fin.vertex);
                const double delta = target - samples.front().uv[0];
                if (delta != 0.0)
                    for (Sample &sample : samples) sample.uv[0] += delta;
            }
            if (tracks.empty()) {
                loopStart = samples.front().uv;
                loopStartNear = samples.size() >= 2 ? samples[1].uv[0] : loopStart[0];
                loopStartPole = startPole;
            }
            previous = samples.back().uv;
            previousNear = samples.size() >= 2 ? samples[samples.size() - 2].uv[0] : previous[0];
            previousPole = endPole;
            if (endPole >= 0 && samples.size() >= 2) previousTop = samples[samples.size() - 2].uv[1] < poles[endPole].v;
            if (!fin.sense) std::reverse(samples.begin(), samples.end());
            track.samples = std::move(samples);
            tracks.push_back(std::move(track));
        }
        // Chiusura del loop in un polo.
        if (loopStartPole >= 0 && loopStartPole == previousPole && uPeriod > 0.0)
            walks.push_back({poles[loopStartPole].v, previous[0], poleWalk(previous[0], loopStart[0], uPeriod, previousTop, sense_, previousNear, loopStartNear)});
        else joinEnds(previous, loopStart, tracks.back().acceptance + tracks.front().acceptance, body.finStart(fins.front()));
        loops_.push_back(std::move(tracks));
        walks_.push_back(std::move(walks));
    }
    if (first) {
        const Interval v = surface_->vDomain();
        v0_ = v.isFinite() ? v.lo : 0.0;
    }
}

template<bool VolumeOnly>
auto FaceIntegrator<VolumeOnly>::integrand(double u, double v) const -> FaceEvaluation {
    Vec3 d[4];
    surface_->evaluate(u, v, 1, d);
    return integrand(d);
}

template<bool VolumeOnly>
auto FaceIntegrator<VolumeOnly>::integrand(const Vec3 *d) const -> FaceEvaluation {
    const Vec3 &su = d[Surface::derivativeIndex(1, 0, 1)], &sv = d[Surface::derivativeIndex(0, 1, 1)];
    // Con i parametri scambiati Su' x Sv' = -N: si usa la normale di S.
    const Vec3 n = swapped_ ? cross(sv, su) : cross(su, sv);
    const Vec3 x = d[0] - reference_;
    const double w = dot(x, n);
    // Grandezza di N: anche l'arrotondamento delle derivate (dell'ordine delle
    // coordinate): vicino a un polo Su nasce da una cancellazione (il raggio del
    // cono vicino al vertice) e N ha un rumore ben piu' grande di |N|.
    const double area = norm(n), r = norm(x);
    const double size = area + (norm(d[0]) + scale_) * std::max(norm(su), norm(sv));
    const double m1 = r * size;
    if constexpr (VolumeOnly) {
        return {{w / 3.0}, {m1}};
    } else {
        const double m2 = r * m1, m3 = r * m2;
        return {{area, w / 3.0,
                 x[0] * w / 4.0, x[1] * w / 4.0, x[2] * w / 4.0,
                 x[0] * x[0] * w / 5.0, x[1] * x[1] * w / 5.0, x[2] * x[2] * w / 5.0,
                 x[0] * x[1] * w / 5.0, x[0] * x[2] * w / 5.0, x[1] * x[2] * w / 5.0},
                {size, m1, m2, m2, m2, m3, m3, m3, m3, m3, m3}};
    }
}

static bool hasIndivisibleSpan(const std::vector<double> &breaks) {
    return std::adjacent_find(breaks.begin(), breaks.end(), [](double lo, double hi) {
        return detail::quadratureAdjacent(lo, hi, detail::quadratureMiddle(lo, hi));
    }) != breaks.end();
}

// Su una campata polinomiale di grado q in V il flusso
// (S-R).(Su x Sv)/3 ha grado al piu' 3q-1. Gauss a cinque punti
// integra fino al grado 9. Limitato ai controlli preliminari di volume:
// per intervalli mal condizionati o cancellazioni torna a Gauss-Kronrod.
template<class Evaluate>
bool cubicFlux(const Evaluate &at, double a, double b, detail::Evaluation<1> &piece) {
    constexpr double nodes[] = {0.53846931010568309104, 0.90617984593866399280};
    constexpr double weights[] = {0.47862867049936646804, 0.23692688505618908751};
    constexpr double centerWeight = 0.56888888888888888889;
    const double mid = 0.5 * (a + b), half = 0.5 * (b - a);
    if (!(half > 1e-6 * std::max(std::abs(a), std::abs(b))) || !std::isfinite(mid)
        || !std::isnormal(half)) return false;
    cancellationPoint();
    const auto center = at(mid);
    double sum = centerWeight * center.value[0], magnitude = centerWeight * center.magnitude[0];
    for (int j = 0; j < 2; ++j) {
        const double dx = half * nodes[j];
        const auto left = at(mid - dx), right = at(mid + dx);
        sum += weights[j] * (left.value[0] + right.value[0]);
        magnitude += weights[j] * (left.magnitude[0] + right.magnitude[0]);
    }
    piece.value[0] = half * sum;
    piece.magnitude[0] = half * magnitude;
    return std::isnormal(piece.value[0]) && std::isnormal(piece.magnitude[0])
        && std::abs(sum) > 1e-7 * magnitude;
}

template<bool VolumeOnly>
auto FaceIntegrator<VolumeOnly>::inner(double u, double v, PanelCache &panels) const -> FaceEvaluation {
    FaceEvaluation total;
    if (v == v0_) return total;
    const Interval range{std::min(v0_, v), std::max(v0_, v)};
    const std::vector<double> breaks = surface_->vBreakpoints(range);
    // La quadratura tiene u fisso lungo molte campate V. Riutilizzare la
    // contrazione U evita migliaia di rivalutazioni del prodotto tensoriale.
    // Su poche campate il percorso diretto evita il costo di preparazione.
    std::optional<detail::BSplineUIsoline> isoline;
    const auto *spline = dynamic_cast<const BSplineSurface *>(surface_);
    // Sui loft di grado alto il costo di ricostruire il jet completo
    // a ogni ascissa di Gauss domina anche su una sola campata.
    // Nella ripresa si contraggono prima le colonne U relative al
    // loro polo iniziale. Sulle campate strette la derivata del
    // prodotto tensoriale diretto perde cifre per cancellazione.
    // Nella carta trasposta si contrae la direzione lunga anche se
    // il pannello interno attraversa una sola campata.
    if ((VolumeOnly || !swapped_) && !partitioned_ && breaks.size() <= 4 && !(VolumeOnly && tolerance_ == 1e-5 && spline &&
        !spline->isUPeriodic() && !spline->isVPeriodic() && spline->isRational() &&
        (spline->uDegree() >= 8 || spline->vDegree() >= 8))) spline = nullptr;
    if (spline) isoline.emplace(*spline, u, range);
    using Panel = PanelCache::value_type;
    Panel *panel = nullptr;
    std::size_t node = 0;
    const auto at = [&](double v) {
        if (!isoline) return integrand(u, v);
        Vec3 jet[4];
        if (panel && node < panel->size()) isoline->evaluate(v, jet, (*panel)[node++]);
        else isoline->evaluate(v, jet);
        return integrand(jet);
    };
    if (partitioned_ || hasIndivisibleSpan(breaks)) {
        total = detail::integrateVectorPartition<count>(at, breaks, tolerance_, kInnerRoundoff);
    } else {
        const bool reuse = spline && spline->vDegree() <= 5;
        constexpr std::size_t limit = (3 * 1024 * 1024) / sizeof(Panel);
        const std::size_t spans = breaks.size() - 1;
        if (reuse && panels.size() < std::min(spans, limit)) {
            const auto target = std::min(limit, std::max(spans, 2 * panels.size()));
            panels.reserve(target);
            panels.resize(target);
        }
        for (std::size_t i = 0; i < spans; ++i) {
            // Numero a partire da v0 fisso anche quando si integra a ritroso.
            const std::size_t index = v < v0_ ? spans - 1 - i : i;
            panel = reuse && index < panels.size() ? &panels[index] : nullptr;
            node = 0;
            FaceEvaluation piece;
            bool exact = false;
            if constexpr (VolumeOnly) {
                if (spline && tolerance_ >= 1e-7 && spline->vDegree() <= 3 && !spline->isRational()
                    && !spline->isVPeriodic() && range.lo >= spline->vDomain().lo && range.hi <= spline->vDomain().hi)
                    exact = cubicFlux(at, breaks[i], breaks[i + 1], piece);
            }
            if (!exact) {
                node = 0;
                piece = detail::integrateVector<count>(at, breaks[i], breaks[i + 1], tolerance_, kInnerRoundoff);
            }
            for (std::size_t k = 0; k < count; ++k) {
                total.value[k] += piece.value[k];
                total.magnitude[k] += piece.magnitude[k];
            }
        }
    }
    if (v < v0_)
        for (double &value : total.value) value = -value;
    return total;
}

template<bool VolumeOnly>
auto FaceIntegrator<VolumeOnly>::band(double vEnd) const -> FaceValues {
    const double u0 = surface_->uDomain().lo;
    const std::vector<double> breaks = surface_->uBreakpoints({u0, u0 + surface_->uPeriod()});
    FaceValues total{};
    for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
        const FaceEvaluation piece = detail::integrateVector<count>(
            [&](double u) { return inner(u, vEnd); }, breaks[i], breaks[i + 1], tolerance_, kInnerRoundoff);
        for (std::size_t k = 0; k < count; ++k) total[k] += piece.value[k];
    }
    return total;
}

template<bool VolumeOnly>
void FaceIntegrator<VolumeOnly>::unwrap(Vec2 &uv, const Vec2 &guess) const {
    if (surface_->isUPeriodic()) {
        const double period = surface_->uPeriod();
        uv[0] += period * std::round((guess[0] - uv[0]) / period);
    }
    if (surface_->isVPeriodic()) {
        const double period = surface_->vPeriod();
        uv[1] += period * std::round((guess[1] - uv[1]) / period);
    }
}

// Su un bordo parametrico il passo libero puo' puntare fuori a ogni
// iterazione. Risolvi la condizione stazionaria lungo il bordo e verifica
// che il residuo punti all'esterno. Solo per il volume preliminare.
static bool boundaryFoot(const Surface &surface, const Vec3 &p, const Vec2 &guess,
                         double scale, double budget, Vec2 &result) {
    const Interval domain[] = {surface.uDomain(), surface.vDomain()};
    for (int fixed = 0; fixed < 2; ++fixed) {
        const auto &span = domain[fixed];
        const bool low = guess[fixed] < span.lo + 0.5 * span.length();
        const double end = low ? span.lo : span.hi;
        if (std::abs(guess[fixed] - end) > 1e-6 * span.length()) continue;
        const int freeAxis = 1 - fixed;
        Vec2 uv = guess;
        uv[fixed] = end;
        for (int iteration = 0; iteration < 8; ++iteration) {
            if (!domain[freeAxis].contains(uv[freeAxis])) break;
            Vec3 jet[4];
            surface.evaluate(uv.x(), uv.y(), 1, jet);
            const Vec3 r = p - jet[0];
            const Vec3 &t = jet[fixed ? 2 : 1], &side = jet[fixed ? 1 : 2];
            const double tt = dot(t, t), ss = dot(side, side), st = dot(side, t);
            if (!(tt * ss - st * st > 1e-12 * tt * ss) || !(norm(r) <= 10. * budget)) break;
            const double step = dot(t, r) / tt;
            if (norm(step * t) <= 1e-15 * (scale + norm(p))) {
                if (!(norm(r) <= budget && (low ? -1. : 1.) * dot(side, r) > 0.)) break;
                result = uv;
                return true;
            }
            uv[freeAxis] += step;
        }
    }
    return false;
}

template<bool VolumeOnly>
Vec2 FaceIntegrator<VolumeOnly>::invert(const Vec3 &p, const Vec2 &guess, double acceptance) const {
    // Proiezione e inversione sulla superficie vera (i parametri scambiati si rigirano).
    Vec2 uv = swapped_ ? Vec2(guess[1], guess[0]) : guess;
    if constexpr (VolumeOnly) {
        Vec2 foot;
        if (cavity_ && !swapped_ && base_->type() == SurfaceType::BSpline
            && !base_->isUPeriodic() && !base_->isVPeriodic()
            && boundaryFoot(*base_, p, uv, scale_, std::min(linearResolution(), acceptance), foot)) return foot;
    }
    if (!invertPoint(*base_, p, uv, std::max(acceptance, 1e-4 * scale_), scale_))
        throw std::domain_error("massProperties: un edge non sta sulla superficie della sua faccia");
    if (swapped_) uv = Vec2(uv[1], uv[0]);
    unwrap(uv, guess);
    return uv;
}

template<bool VolumeOnly>
Vec2 FaceIntegrator<VolumeOnly>::invertAt(const FinTrack &track, double t, const Vec3 &p) const {
    const std::vector<Sample> &s = track.samples;
    auto after = std::upper_bound(s.begin(), s.end(), t, [](double value, const Sample &sample) { return value < sample.t; });
    std::size_t j = std::size_t(after - s.begin());
    j = std::clamp<std::size_t>(j, 1, s.size() - 1);
    const Sample &a = s[j - 1], &b = s[j];
    const double w = b.t > a.t ? (t - a.t) / (b.t - a.t) : 0.0;
    return invert(p, a.uv + (b.uv - a.uv) * w, track.acceptance);
}

template<bool VolumeOnly>
bool FaceIntegrator<VolumeOnly>::bigJump(const Vec2 &a, const Vec2 &b) const {
    return (surface_->isUPeriodic() && std::fabs(a[0] - b[0]) > 0.1 * surface_->uPeriod())
        || (surface_->isVPeriodic() && std::fabs(a[1] - b[1]) > 0.1 * surface_->vPeriod());
}

// Infittisce i campioni finche' i parametri periodici avanzano poco tra uno e
// l'altro: cosi' lo srotolamento non salta di un periodo.
template<bool VolumeOnly>
void FaceIntegrator<VolumeOnly>::refine(const FinTrack &track, const Sample &a, const Sample &b, int depth, std::vector<Sample> &out) const {
    if (depth >= 12 || !bigJump(a.uv, b.uv)) return;
    Sample middle{0.5 * (a.t + b.t), Vec2()};
    middle.uv = invert(track.curve->point(middle.t), a.uv + (b.uv - a.uv) * 0.5, track.acceptance);
    refine(track, a, middle, depth + 1, out);
    out.push_back(middle);
    refine(track, middle, b, depth + 1, out);
}

// Conservare il budget di ogni componente sull'intera fin. Il costo
// degli intervalli molto brevi non è proporzionale al loro contributo.
template <std::size_t N, class F>
Values<N> projectedIntegral(const F &f, const std::vector<double> &breaks, double rel, std::size_t count) {
    using detail::Panel;
    std::vector<Panel<N>> panels;
    panels.reserve(breaks.size());
    Values<N> budget{};
    for (std::size_t i = 1; i < breaks.size(); ++i) {
        Panel<N> p;
        p.a = breaks[i - 1];
        p.b = breaks[i];
        if (p.a == p.b)
            continue;
        Values<N> absolute;
        detail::gaussKronrod<N>(f, p.a, p.b, p.integral, p.error, absolute);
        for (std::size_t k = 0; k < count; ++k)
            budget[k] += rel * absolute[k];
        panels.push_back(p);
    }
    // Gli errori, in valore assoluto, si sommano separatamente
    // per ogni momento. Non compensare un eccesso con il suo segno.
    Values<N> sum{}, spent{};
    for (int depth = 0; !panels.empty(); ++depth) {
        cancellationPoint();
        Values<N> total = spent;
        for (auto &p : panels) {
            cancellationPoint();
            for (std::size_t k = 0; k < N; ++k) {
                if (!std::isfinite(p.error[k]) || !std::isfinite(p.integral.value[k]) ||
                    !std::isfinite(p.integral.magnitude[k]) || p.integral.magnitude[k] < 0. ||
                    !std::isfinite(budget[k]))
                    throw std::domain_error("quadratura: pannello non finito");
                if (p.error[k] <= kLoopRoundoff * p.integral.magnitude[k])
                    p.error[k] = 0.;
                total[k] += p.error[k];
            }
        }
        bool done = true;
        for (std::size_t k = 0; k < count; ++k)
            if (total[k] > budget[k])
                done = false;
        if (!done && depth >= detail::kVectorQuadratureMaxDepth)
            throw detail::QuadratureResolutionError("quadratura: profondita massima prima della convergenza");
        std::vector<Panel<N>> children;
        for (const auto &p : panels) {
            cancellationPoint();
            bool split = false;
            for (std::size_t k = 0; k < count; ++k)
                if (p.error[k] > (budget[k] - spent[k]) / panels.size())
                    split = true;
            const double mid = detail::quadratureMiddle(p.a, p.b);
            if (!done && split && p.a < mid && mid < p.b) {
                children.push_back(detail::panel<N>(f, p.a, mid));
                children.push_back(detail::panel<N>(f, mid, p.b));
                if (children.size() > 65536)
                    throw std::domain_error("quadratura: troppi intervalli");
            } else {
                for (std::size_t k = 0; k < N; ++k) {
                    sum[k] += p.integral.value[k];
                    spent[k] += p.error[k];
                    // Gli errori dei pannelli già accettati o indivisibili
                    // sono assoluti. Se da soli superano il budget, nessuna
                    // bisezione degli altri pannelli può farlo rientrare.
                    // Un residuo negativo farebbe dividere anche i tratti
                    // con errore nullo, impedendo il cambio di asse.
                    if (!done && k < count && spent[k] > budget[k])
                        throw detail::QuadratureResolutionError("quadratura: errore residuo su intervalli indivisibili");
                }
            }
        }
        if (!done && children.empty())
            throw detail::QuadratureResolutionError("quadratura: suddivisione non rappresentabile");
        panels = std::move(children);
    }
    for (double value : sum)
        if (!std::isfinite(value))
            throw std::domain_error("quadratura: somma non rappresentabile");
    return sum;
}

template<bool VolumeOnly>
auto FaceIntegrator<VolumeOnly>::finIntegral(const FinTrack &track) const -> LoopValues {
    // Fin a u costante (SP-curve rettilinea verticale): du = 0, il termine -G du e'
    // nullo; resta solo l'avanzamento in v per contare gli avvolgimenti. Senza
    // questa scorciatoia G si calcolerebbe in ogni nodo della quadratura lungo
    // l'edge, per niente (costo quadratico sulle superfici con molti nodi in v).
    if (track.pcurve) {
        // Il tipo si controlla sulla classe vera: le SP-curve con i parametri
        // scambiati (SwappedCurve) riportano il tipo della curva di base.
        bool vertical = false;
        if (const auto *line = dynamic_cast<const Line<2> *>(track.pcurve.get())) {
            vertical = line->direction().x() == 0.0;
        } else if (const auto *spline = dynamic_cast<const BSplineCurve<2> *>(track.pcurve.get())) {
            // U e' identicamente costante quando lo sono tutti i poli,
            // anche per spline di grado superiore o razionali.
            vertical = true;
            for (const Vec2 &pole : spline->poles()) vertical = vertical && pole.x() == spline->poles().front().x();
        }
        if (vertical) {
            LoopValues total{};
            total[count + 2] = track.pcurve->point(track.range.hi).y() - track.pcurve->point(track.range.lo).y();
            if (!track.sense)
                for (double &value : total) value = -value;
            return total;
        }
    }
    const auto *cone = track.pcurve ? nullptr : dynamic_cast<const ConicalSurface *>(surface_);
    const auto *cylinder = track.pcurve ? nullptr : dynamic_cast<const CylindricalSurface *>(surface_);
    const auto *frame = cone ? &cone->frame() : cylinder ? &cylinder->frame() : nullptr;
    const auto *parallel = dynamic_cast<const CapOffsetSurface *>(surface_);
    const auto type = surface_->type();
    const bool splineFoot = type == SurfaceType::BSpline ||
                            (parallel && parallel->kind() == CapOffsetSurface::Kind::Freeform);
    // Per cilindro e cono si deriva direttamente l'azimut. Sugli altri
    // supporti curvi anche i bordi tolleranti richiedono il differenziale
    // della proiezione, indipendentemente da come è rappresentata la superficie.
    const bool curvedFoot = splineFoot || type == SurfaceType::Sphere || type == SurfaceType::Torus ||
                            type == SurfaceType::Revolution || type == SurfaceType::Extrusion;
    const auto active = [&](int axis, const Vec2 &uv, const Vec3 &point, double gradient, double squared) {
        if (axis == 0 ? surface_->isUPeriodic() : surface_->isVPeriodic()) return false;
        const Interval domain = axis == 0 ? surface_->uDomain() : surface_->vDomain();
        const double noise = kInnerRoundoff * (scale_ + norm(point)) * std::sqrt(squared);
        return (uv[axis] == domain.lo && gradient < -noise) ||
               (uv[axis] == domain.hi && gradient > noise);
    };
    const auto sample = [&](double t, double spanWidth, PanelCache &cache) {
        Vec3 c[2];
        if (!track.pcurve) track.curve->evaluate(t, 1, c);
        Vec2 uv;
        Vec2 p[2];
        if (track.pcurve) {
            track.pcurve->evaluate(t, 1, p);
            uv = p[0] + track.shift;
        } else {
            uv = invertAt(track, t, c[0]);
            if (track.inverseSpan && !track.inverseSpan->contains(uv.x()))
                throw std::domain_error("shellSignedVolume: quadratura fuori campata");
        }
        Vec3 d[4];
        surface_->evaluate(uv[0], uv[1], 1, d);
        const Vec3 &su = d[Surface::derivativeIndex(1, 0, 1)], &sv = d[Surface::derivativeIndex(0, 1, 1)];
        // C' = Su u' + Sv v' (minimi quadrati se l'edge e' solo vicino alla superficie).
        const double a = dot(su, su), b = dot(su, sv), cc = dot(sv, sv), det = a * cc - b * b;
        double du = 0.0, dv = 0.0, duMagnitude = 0.0;
        if (track.pcurve) {
            du = p[1][0];
            dv = p[1][1];
            // La derivata di una B-spline su un tratto corto ha l'arrotondamento
            // dei poli diviso per la lunghezza del tratto.
            duMagnitude = std::fabs(du) + norm(p[1]) + 0.03 * (norm(uv) + 1.0) / spanWidth;
        } else if (det > 1e-24 * a * cc && a > 0.0) {
            const double ru = dot(su, c[1]), rv = dot(sv, c[1]);
            du = (cc * ru - b * rv) / det;
            dv = (a * rv - b * ru) / det;
            // Per il piede proiettato su cono o cilindro u = atan2(y,x)
            // (eventualmente + pi). La pseudoinversa usa il raggio del
            // piede, mentre la derivata dell'azimut usa quello del punto 3D.
            if (frame) {
                const Vec3 local = frame->toLocal(c[0]);
                const double x = local.x(), y = local.y(), rho2 = x * x + y * y;
                if (rho2 > 0.0)
                    du = (x * dot(c[1], frame->yDir()) - y * dot(c[1], frame->xDir())) / rho2;
            }
            // u' vale ~ |C'| / |Su| anche quando si annulla (edge lungo v).
            duMagnitude = std::fabs(du) + norm(c[1]) / std::sqrt(a);
            if (curvedFoot) {
                // L'inversione perturba u e v di alcuni ulp. Su una campata
                // stretta il Jacobiano varia anche per uno spostamento così
                // piccolo: stima l'effetto su u' con le derivate del carrier.
                Vec3 second[9];
                surface_->evaluate(uv[0], uv[1], 2, second);
                const Vec3 &suu = second[Surface::derivativeIndex(2, 0, 2)];
                const Vec3 &suv = second[Surface::derivativeIndex(1, 1, 2)];
                const Vec3 &svv = second[Surface::derivativeIndex(0, 2, 2)];
                // La traccia è ottenuta per proiezione ortogonale.
                // Derivare (C-S)·Si = 0 corregge la prima forma fondamentale
                // con la distanza orientata moltiplicata per la seconda forma.
                const Vec3 residual = c[0] - d[0];
                const double huu = a - dot(residual, suu);
                const double huv = b - dot(residual, suv);
                const double hvv = cc - dot(residual, svv);
                const double jac = huu * hvv - huv * huv;
                if (huu > 0. && hvv > 0. && jac > 1e-24 * huu * hvv) {
                    // Su un estremo attivo la proiezione si muove
                    // lungo una sola isoparametrica. Il residuo deve
                    // puntare fuori, oltre il rumore delle coordinate.
                    const bool fixedU = active(0, uv, c[0], dot(residual, su), a);
                    const bool fixedV = active(1, uv, c[0], dot(residual, sv), cc);
                    du = fixedU ? 0. : fixedV ? ru / huu : (hvv * ru - huv * rv) / jac;
                    dv = fixedV ? 0. : fixedU ? rv / hvv : (huu * rv - huv * ru) / jac;
                    duMagnitude = std::fabs(du) + norm(c[1]) / std::sqrt(a);
                }
                if (splineFoot) {
                    const Vec3 inverseU = (cc * su - b * sv) / det;
                    const Vec3 inverseV = (a * sv - b * su) / det;
                    const double positionMagnitude = norm(c[0]) + scale_;
                    const double uMagnitude = std::fabs(uv[0]) + positionMagnitude * norm(inverseU);
                    const double vMagnitude = std::fabs(uv[1]) + positionMagnitude * norm(inverseV);
                    duMagnitude += std::fabs(dot(inverseU, du * suu + dv * suv)) * uMagnitude
                                 + std::fabs(dot(inverseU, du * suv + dv * svv)) * vMagnitude;
                }
            }
        }
        const FaceEvaluation g = inner(uv[0], uv[1], cache);
        // v e' noto a meno dell'arrotondamento delle coordinate: G ha quindi
        // un'incertezza f(u, v) dv, con dv ~ (|P| + dimensione) eps / |Sv|.
        const FaceEvaluation local = integrand(d);
        // Su un polo con Sv nullo, invertire la metrica non fornisce
        // alcuna stima di dv. Con una SP-curve il parametro e' dato
        // direttamente nel dominio della carta. Usa la scala del dominio
        // per il suo arrotondamento, anche su pannelli larghi un solo ulp.
        const auto vExtent = [&] {
            if (track.pcurve && cc == 0.) {
                const auto domain = surface_->vDomain();
                if (domain.isFinite())
                    return std::max({std::abs(uv[1]),std::abs(domain.lo),std::abs(domain.hi),domain.length()});
            }
            return (norm(c[0]) + scale_) / std::max(std::sqrt(cc), 1e-300);
        }();
        LoopEvaluation out;
        for (std::size_t k = 0; k < count; ++k) {
            out.value[k] = -g.value[k] * du;
            out.magnitude[k] = (g.magnitude[k] + local.magnitude[k] * vExtent) * duMagnitude;
        }
        // Servono solo a contare gli avvolgimenti: non guidano la quadratura.
        // La grandezza resta zero; il chiamante limita le componenti controllate.
        out.value[count] = du;
        out.value[count + 1] = uv[1] * du;
        out.value[count + 2] = dv;
        return out;
    };
    LoopValues total{};
    auto breaks = track.curve ? track.curve->breakpoints(track.range) : std::vector<double>{};
    if (track.pcurve) {
        const auto knots = track.pcurve->breakpoints(track.range);
        breaks.insert(breaks.end(), knots.begin(), knots.end());
        // Lo scambio degli assi conserva le campate affini. Riconosci
        // il tipo originale, ma ricava le intersezioni dai valori scambiati.
        const auto *swapped = dynamic_cast<const SwappedCurve *>(track.pcurve.get());
        const auto *source = swapped ? swapped->basis() : track.pcurve.get();
        const auto *spline = dynamic_cast<const BSplineCurve<2> *>(source);
        const bool affineSpans = dynamic_cast<const Line<2> *>(source)
            || (spline && spline->degree() == 1 && spline->weights().empty());
        const auto type = surface_->type();
        const bool hasGrid = type == SurfaceType::BSpline || type == SurfaceType::CapOffset;
        if (affineSpans && hasGrid) {
            // La primitiva di Green dipende dai jet del supporto. Per le
            // campate affini si calcolano anche i passaggi sui nodi U e V.
            for (std::size_t i = 0; i + 1 < knots.size(); ++i) {
                cancellationPoint();
                const double t0 = knots[i], t1 = knots[i + 1];
                if (!(t1 > t0)) continue;
                const Vec2 from = track.pcurve->point(t0) + track.shift;
                Vec2 end[1];
                track.pcurve->evaluateLeft(t1, 0, end);
                const Vec2 to = end[0] + track.shift;
                for (int axis = 0; axis < 2; ++axis) {
                    const Interval range{std::min(from[axis], to[axis]), std::max(from[axis], to[axis])};
                    if (!(range.hi > range.lo)) continue;
                    const auto cuts = axis == 0 ? surface_->uBreakpoints(range) : surface_->vBreakpoints(range);
                    for (double coordinate : cuts) {
                        if (!(coordinate > range.lo && coordinate < range.hi)) continue;
                        const double fraction = (coordinate - from[axis]) / (to[axis] - from[axis]);
                        const double t = t0 + fraction * (t1 - t0);
                        if (t > t0 && t < t1) breaks.push_back(t);
                    }
                }
            }
        } else if (spline && hasGrid) {
            // Una stessa campata può entrare e uscire da più intervalli
            // del supporto anche quando gli estremi sono dalla stessa parte.
            // Su una pezza razionale a pesi positivi, u(t)=k equivale a
            // sommare N_i(t) w_i (u_i-k) = 0. Stesso criterio in v.
            const auto spans = spline->cachedBezierSegments();
            for (const auto &piece : *spans) {
                const auto d = piece.domain();
                if (d.hi <= track.range.lo || d.lo >= track.range.hi) continue;
                cancellationPoint();
                for (int axis = 0; axis < 2; ++axis) {
                    const int coord = swapped ? 1 - axis : axis;
                    const auto limits = std::minmax_element(piece.poles().begin(), piece.poles().end(),
                        [coord](const Vec2 &a, const Vec2 &b) { return a[coord] < b[coord]; });
                    const double shift = track.shift[axis];
                    const Interval r{(*limits.first)[coord] + shift, (*limits.second)[coord] + shift};
                    if (!(r.lo < r.hi)) continue;
                    const auto cuts = axis ? surface_->vBreakpoints(r) : surface_->uBreakpoints(r);
                    for (double knot : cuts) {
                        if (!(knot > r.lo && knot < r.hi)) continue;
                        std::vector<double> coeff;
                        coeff.reserve(piece.poleCount());
                        for (int j = 0; j < piece.poleCount(); ++j)
                            coeff.push_back(piece.weight(j) * (piece.poles()[j][coord] - (knot - shift)));
                        for (double x : BernsteinPolynomial(std::move(coeff)).roots()) {
                            const double t = d.lo + x * d.length();
                            if (t > track.range.lo && t < track.range.hi && t > d.lo && t < d.hi)
                                breaks.push_back(t);
                        }
                    }
                }
            }
        }
        std::sort(breaks.begin(), breaks.end());
        breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
    }
    if (cone) {
        // Vicino all'apice un picco di du puo' cadere prima di tutti i
        // nodi delle due regole di Gauss. Limita la variazione radiale
        // per pannello, preservando i nodi della curva e il polo esatto.
        const auto radius = [&](double t) {
            const Vec3 p = frame->toLocal(track.curve->point(t));
            return std::hypot(p.x(), p.y());
        };
        std::vector<double> cuts;
        const auto refineRadius = [&](auto &self, double a, double b, double x, double y, int depth) -> void {
            const double mid = a + .5 * (b - a);
            // All'apice l'azimut non è definito. Suddividere ancora una
            // generatrice che vi termina amplifica il rumore della posa.
            if (depth == 0 || !(a < mid && mid < b) || std::min(x, y) <= linearResolution()
                || std::max(x, y) <= 2 * std::min(x, y)) return;
            const double z = radius(mid);
            self(self, a, mid, x, z, depth - 1);
            cuts.push_back(mid);
            self(self, mid, b, z, y, depth - 1);
        };
        for (std::size_t i = 1; i < breaks.size(); ++i) {
            const double a = breaks[i - 1], b = breaks[i];
            refineRadius(refineRadius, a, b, radius(a), radius(b), 24);
        }
        breaks.insert(breaks.end(), cuts.begin(), cuts.end());
        std::sort(breaks.begin(), breaks.end());
    }
    // In ripresa anche un profilo estruso o ruotato può contenere
    // discontinuità di campata o tratti di contatto con un estremo.
    if (!track.pcurve && (type == SurfaceType::BSpline || type == SurfaceType::CapOffset || partitioned_)) {
        // Un bordo 3D anche rettilineo può scavalcare intere campate
        // del supporto fra due nodi di entrambe le regole di Gauss.
        // Inserire i passaggi già alla prima quadratura, compresi quelli
        // che cadono esattamente su un campione di inversione.
        // Tra due campioni un'inversione di verso può nascondere due
        // attraversamenti. La tangente serve solo a proporre un estremo.
        // Verifica il parametro sulla proiezione prima di dividere il tratto.
        const auto direction = [&](const Sample &p, bool left = false) {
            Vec3 jet[9], curve[2];
            if (left) track.curve->evaluateLeft(p.t, 1, curve);
            else track.curve->evaluate(p.t, 1, curve);
            surface_->evaluate(p.uv.x(), p.uv.y(), 2, jet);
            const Vec3 &su = jet[Surface::derivativeIndex(1, 0, 2)], &sv = jet[Surface::derivativeIndex(0, 1, 2)];
            const Vec3 residual = curve[0] - jet[0];
            const double a = dot(su, su) - dot(residual, jet[Surface::derivativeIndex(2, 0, 2)]);
            const double b = dot(su, sv) - dot(residual, jet[Surface::derivativeIndex(1, 1, 2)]);
            const double c = dot(sv, sv) - dot(residual, jet[Surface::derivativeIndex(0, 2, 2)]);
            if (!(a > 0. && c > 0. && a * c > b * b)) return Vec2();
            const double ru = dot(su, curve[1]), rv = dot(sv, curve[1]);
            return Vec2(c * ru - b * rv, a * rv - b * ru);
        };
        // Anche una superficie senza nodi interni può avere un estremo
        // oltre il limite della carta, con due transizioni sullo stesso lato.
        const auto extrema = [&](const std::vector<Sample> &input, std::vector<Sample> &out) {
            for (std::size_t i = 1; i < input.size(); ++i) {
                const Sample &a = input[i - 1], &b = input[i];
                if (!(a.t < b.t)) continue;
                cancellationPoint();
                const Vec2 prev = direction(a), curr = direction(b, true);
                for (int axis = 0; axis < 2; ++axis) {
                    const bool minimum = prev[axis] < 0. && curr[axis] > 0.;
                    if (!minimum && !(prev[axis] > 0. && curr[axis] < 0.)) continue;
                    // Una coordinata sul limite chiuso ha già raggiunto
                    // l'estremo possibile. Proseguire la bisezione sulla
                    // parte piatta non può migliorare il marcatore.
                    const bool periodic = axis ? surface_->isVPeriodic() : surface_->isUPeriodic();
                    const auto domain = axis ? surface_->vDomain() : surface_->uDomain();
                    const double bound = minimum ? domain.lo : domain.hi;
                    if (!periodic && (a.uv[axis] == bound || b.uv[axis] == bound)) continue;
                    double lo = a.t, hi = b.t;
                    Sample best = a;
                    for (int k = 0; k < 64; ++k) {
                        cancellationPoint();
                        const double m = lo + (hi - lo) * .5;
                        if (!(lo < m && m < hi)) break;
                        Sample trial{m, invertAt(track, m, track.curve->point(m))};
                        if (!periodic && trial.uv[axis] == bound) {
                            best = trial;
                            break;
                        }
                        const double dir = direction(trial)[axis];
                        if (minimum ? trial.uv[axis] < best.uv[axis] : trial.uv[axis] > best.uv[axis]) best = trial;
                        if (dir == 0.) break;
                        if ((dir < 0.) == minimum) lo = m;
                        else hi = m;
                    }
                    if (best.t != a.t && (minimum ? best.uv[axis] < b.uv[axis] : best.uv[axis] > b.uv[axis]))
                        out.push_back(best);
                }
            }
        };
        std::vector<Sample> markers;
        extrema(track.samples, markers);
        if (!markers.empty()) {
            markers.insert(markers.end(), track.samples.begin(), track.samples.end());
            std::sort(markers.begin(), markers.end(), [](const Sample &a, const Sample &b) { return a.t < b.t; });
        }
        const auto &samples = markers.empty() ? track.samples : markers;
        const auto curveCuts = breaks.size();
        for (int axis = 0; axis < 2; ++axis) {
            const auto limits = std::minmax_element(samples.begin(), samples.end(),
                [axis](const Sample &a, const Sample &b) { return a.uv[axis] < b.uv[axis]; });
            const Interval span{limits.first->uv[axis], limits.second->uv[axis]};
            if (!(span.lo < span.hi)) continue;
            const auto cuts = axis ? surface_->vBreakpoints(span) : surface_->uBreakpoints(span);
            if (cuts.size() <= 2) continue;
            for (std::size_t i = 1; i < samples.size(); ++i) {
                cancellationPoint();
                const Sample &a = samples[i - 1], &b = samples[i];
                const double x = a.uv[axis], y = b.uv[axis];
                if (!(a.t < b.t) || x == y) continue;
                auto it = std::lower_bound(cuts.begin() + 1, cuts.end() - 1, std::min(x, y));
                for (; it != cuts.end() - 1 && *it <= std::max(x, y); ++it) {
                    const double knot = *it;
                    if (x == knot || y == knot) {
                        breaks.push_back(x == knot ? a.t : b.t);
                        continue;
                    }
                    double lo = a.t, hi = b.t;
                    for (int iteration = 0; iteration < 64; ++iteration) {
                        const double m = lo + (hi - lo) * .5;
                        if (!(m > lo && m < hi)) break;
                        const double at = invertAt(track, m, track.curve->point(m))[axis];
                        if (at == knot) { hi = m; break; }
                        if ((at < knot) == (x < y)) lo = m;
                        else hi = m;
                    }
                    breaks.push_back(hi);
                }
            }
        }
        std::sort(breaks.begin(),breaks.end());
        breaks.erase(std::unique(breaks.begin(),breaks.end()),breaks.end());
        // Le transizioni del vincolo dipendono anche dalle campate del
        // supporto. Usare l'intersezione della partizione della curva con
        // quella della superficie prima di cercare i tratti di contatto.
        const auto onSide = [&](const Vec2 &p) {
            for (int axis = 0; axis < 2; ++axis) {
                if (axis == 0 ? surface_->isUPeriodic() : surface_->isVPeriodic()) continue;
                const Interval d = axis == 0 ? surface_->uDomain() : surface_->vDomain();
                if (p[axis] == d.lo || p[axis] == d.hi) return true;
            }
            return false;
        };
        const bool subdivided = breaks.size() > curveCuts;
        if (curvedFoot && (subdivided || std::any_of(samples.begin(), samples.end(),
                [&](const Sample &s) { return onSide(s.uv); }))) {
            std::vector<Sample> nodes(samples);
            const auto propose = [&](double t) {
                const auto it = std::lower_bound(samples.begin(),samples.end(),t,
                    [](const Sample &p, double x) { return p.t < x; });
                if (it == samples.end() || it->t != t)
                    nodes.push_back({t, invertAt(track,t,track.curve->point(t))});
            };
            for (std::size_t i = 1; i < breaks.size(); ++i) {
                cancellationPoint();
                const double a = breaks[i - 1], b = breaks[i];
                // La traccia può alternare tratto libero e vincolato più
                // volte su uno stesso lato. I limiti dei pannelli, da
                // soli, non distinguono un'entrata seguita da un'uscita.
                propose(a);
                for (double h : {0x1p-12, 0x1p-6, .25, .5, .75, 1.-0x1p-6, 1.-0x1p-12}) {
                    const double t = a + h*(b-a);
                    if (a < t && t < b) propose(t);
                }
            }
            std::sort(nodes.begin(),nodes.end(),[](const Sample &a,const Sample &b) { return a.t < b.t; });
            // Due inversioni tra i campioni originari possono cadere
            // in campate distinte. Cercarle anche sulla partizione comune.
            if (subdivided) {
                std::vector<Sample> extra;
                extrema(nodes, extra);
                if (!extra.empty()) {
                    nodes.insert(nodes.end(), extra.begin(), extra.end());
                    std::sort(nodes.begin(), nodes.end(), [](const Sample &a, const Sample &b) { return a.t < b.t; });
                }
            }
            const auto constraint = [&](const Sample &p) {
                if (!onSide(p.uv)) return 0;
                Vec3 jet[4];
                surface_->evaluate(p.uv.x(),p.uv.y(),1,jet);
                const Vec3 point = track.curve->point(p.t);
                int mask = 0;
                for (int axis = 0; axis < 2; ++axis) {
                    const Vec3 &t = jet[axis ? 1 : 2];
                    if (active(axis,p.uv,point,dot(point - jet[0],t),dot(t,t)))
                        mask |= 1 << (2*axis + (p.uv[axis] == (axis ? surface_->vDomain() : surface_->uDomain()).hi));
                }
                return mask;
            };
            Sample last = nodes.front();
            int previous = constraint(last);
            for (const auto &p : nodes) {
                if (!(last.t < p.t)) continue;
                const int next = constraint(p);
                for (int bit = 1; bit <= 8; bit <<= 1) if ((previous ^ next) & bit) {
                    double lo = last.t, hi = p.t;
                    for (int k = 0; k < 64; ++k) {
                        const double m = lo + .5 * (hi - lo);
                        if (!(lo < m && m < hi)) break;
                        cancellationPoint();
                        const int side = constraint({m,invertAt(track,m,track.curve->point(m))});
                        if ((previous ^ side) & bit) hi = m;
                        else lo = m;
                    }
                    if (track.range.lo < hi && hi < track.range.hi) breaks.push_back(hi);
                }
                last = p;
                previous = next;
            }
            std::sort(breaks.begin(),breaks.end());
            breaks.erase(std::unique(breaks.begin(),breaks.end()),breaks.end());
        }
    }

    double spanWidth = 1.0;
    const auto f = [&](double t) { return sample(t, spanWidth, work_.caches[work_.owner]); };
    if (partitioned_ && !track.pcurve) {
        total=projectedIntegral<kLoopValues>(f,breaks,tolerance_,count);
    } else if (hasIndivisibleSpan(breaks)) {
        // A cut parameter rounded next to a knot can leave a one-ULP
        // panel. Its error must fit the budget of the complete fin, not
        // a relative tolerance based on this panel's vanishing integral.
        total = detail::integrateVectorPartition<kLoopValues>(f, breaks, tolerance_, kLoopRoundoff, count,
            [&](double lo, double hi) { spanWidth = hi - lo; }).value;
    } else if (work_.team && breaks.size() > 128 &&
               (dynamic_cast<const BSplineSurface *>(surface_) || surface_->type() == SurfaceType::CapOffset)) {
        // Solo campate con budget indipendente. I blocchi possono terminare
        // in qualsiasi ordine, le somme e gli errori seguono sempre il bordo.
        constexpr std::size_t batch = 8192;
        const auto spans = breaks.size() - 1;
        std::vector<LoopValues> pieces(std::min(batch, spans));
        std::vector<std::exception_ptr> errors(pieces.size());
        for (std::size_t start = 0; start < spans; start += batch) {
            const auto size = std::min(batch, spans - start);
            work_.team->share(work_.owner, size, 8, [&](std::size_t index, std::size_t worker) {
                const auto i = start + index;
                const double lo = breaks[i], hi = breaks[i + 1];
                const auto at = [&](double t) { return sample(t, hi - lo, work_.caches[worker]); };
                try {
                    pieces[index] = detail::integrateVector<kLoopValues>(
                        at, lo, hi, tolerance_, kLoopRoundoff, count).value;
                } catch (const OperationCancelled &) { throw; }
                catch (...) { errors[index] = std::current_exception(); }
            });
            for (std::size_t i = 0; i < size; ++i) {
                if (errors[i]) std::rethrow_exception(errors[i]);
                for (std::size_t k = 0; k < kLoopValues; ++k) total[k] += pieces[i][k];
            }
        }
    } else {
        for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
            spanWidth = breaks[i + 1] - breaks[i];
            const LoopEvaluation piece = detail::integrateVector<kLoopValues>(
                f, breaks[i], breaks[i + 1], tolerance_, kLoopRoundoff, count);
            for (std::size_t k = 0; k < kLoopValues; ++k) total[k] += piece.value[k];
        }
    }
    if (!track.sense)
        for (double &value : total) value = -value;
    return total;
}

template<bool VolumeOnly>
bool FaceIntegrator<VolumeOnly>::degenerateAt(double v) const {
    const double period = surface_->uPeriod(), u0 = surface_->uDomain().lo;
    const Vec3 a = surface_->point(u0, v), b = surface_->point(u0 + period / 3.0, v), c = surface_->point(u0 + 2.0 * period / 3.0, v);
    const double limit = 1e-9 * scale_;
    return distance(a, b) <= limit && distance(a, c) <= limit;
}

template<bool VolumeOnly>
auto FaceIntegrator<VolumeOnly>::domainIntegrals(IntegrationWork work) -> FaceValues {
    try {
        return integrateLoops(work);
    } catch (const detail::QuadratureResolutionError &) {
        // Un nodo del supporto e un nodo del bordo possono distare
        // pochi ulp. Anche nel calcolo di orientamento si riparte sulla
        // stessa partizione, con lo stesso budget per componente sulla
        // fin, senza imporre a ogni intervallo una precisione irrealizzabile.
        const auto type = surface_->type();
        if (!dynamic_cast<const BSplineSurface *>(surface_) && type != SurfaceType::CapOffset &&
            type != SurfaceType::Extrusion && type != SurfaceType::Revolution &&
            type != SurfaceType::Sphere && type != SurfaceType::Torus) throw;
        partitioned_ = true;
        return integrateLoops(work);
    }
}

template<bool VolumeOnly>
auto FaceIntegrator<VolumeOnly>::integrateLoops(IntegrationWork work) -> FaceValues {
    PanelCache local;
    if (!work.caches) work.caches = &local;
    work_ = work;
    const double s = sense_ ? 1.0 : -1.0;
    std::vector<LoopValues> loopValues;
    FaceValues result{};
    for (std::size_t l = 0; l < loops_.size(); ++l) {
        LoopValues sum{};
        for (const FinTrack &track : loops_[l]) {
            const LoopValues piece = finIntegral(track);
            for (std::size_t k = 0; k < kLoopValues; ++k) sum[k] += piece[k];
        }
        for (const Walk &walk : walks_[l]) {
            // -\int G(u, v_polo) du lungo la linea del polo.
            if (walk.to == walk.from) continue;
            const double lo = std::min(walk.from, walk.to), hi = std::max(walk.from, walk.to);
            const std::vector<double> breaks = surface_->uBreakpoints({lo, hi});
            for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
                const FaceEvaluation piece = detail::integrateVector<count>(
                    [&](double u) { return inner(u, walk.v); }, breaks[i], breaks[i + 1], tolerance_, kInnerRoundoff);
                for (std::size_t k = 0; k < count; ++k) sum[k] -= (walk.to > walk.from ? 1.0 : -1.0) * piece.value[k];
            }
            sum[count] += walk.to - walk.from;
            sum[count + 1] += walk.v * (walk.to - walk.from);
        }
        for (std::size_t k = 0; k < count; ++k) result[k] += s * sum[k];
        loopValues.push_back(sum);
    }
    if (!surface_->isUPeriodic()) {
        // U e V qui sono già scambiati. Posto P = integrale di f sul
        // rettangolo (u0,v0)..(u,v), le due primitive di Green differiscono
        // di dP, tenuto conto del verso. Su un loop esattamente chiuso i
        // termini telescopici si cancellano. Sulle fin tolleranti conservare
        // la convenzione originale con P(fine) - P(inizio successivo).
        // Integrare le due strisce evita di sottrarre rettangoli quasi uguali.
        for (const auto &[a, b] : ends_) {
            auto rect = [&](double x1, double x2, double y1, double y2) {
                if (x1 == x2 || y1 == y2) return;
                const auto xs = surface_->uBreakpoints({std::min(x1, x2), std::max(x1, x2)});
                const auto ys = surface_->vBreakpoints({std::min(y1, y2), std::max(y1, y2)});
                const auto r = detail::integrateVectorPartition<count>([&](double u) {
                    return detail::integrateVectorPartition<count>([&](double v) { return integrand(u, v); },
                        ys, tolerance_, kInnerRoundoff);
                }, xs, tolerance_, kInnerRoundoff);
                for (std::size_t k = 0; k < count; ++k)
                    result[k] += ((x1 < x2) == (y1 < y2) ? s : -s) * r.value[k];
            };
            rect(b.x(), a.x(), v0_, a.y());
            rect(u0_, b.x(), b.y(), a.y());
        }
        if (loops_.empty()) throw std::domain_error("massProperties: faccia senza bordo su una superficie aperta");
        return result;
    }

    // Superficie periodica in u: avvolgimenti dei loop e fasce mancanti.
    // Nell'orientamento del dominio (s = verso della faccia) un loop che
    // avanza in u ha il dominio sopra di se' (v maggiori), uno che arretra sotto.
    const double uPeriod = surface_->uPeriod();
    struct Wrapping {
        int direction;  // +1: dominio sopra, -1: dominio sotto
        double meanV;
    };
    std::vector<Wrapping> wrapping;
    bool enclosing = false;  // un loop non avvolto che racchiude il dominio
    for (const LoopValues &values : loopValues) {
        if (surface_->isVPeriodic() && std::lround(values[count + 2] / surface_->vPeriod()) != 0)
            throw std::domain_error("massProperties: loop avvolto nella direzione v (non gestito)");
        const long turns = std::lround(values[count] / uPeriod);
        if (turns == 0) {
            enclosing = enclosing || s * -values[count + 1] > 0.0;  // area con segno in (u, v)
        } else {
            if (std::labs(turns) > 1) throw std::domain_error("massProperties: loop avvolto piu' volte");
            wrapping.push_back({int(s * double(turns)), values[count + 1] / values[count]});
        }
    }
    auto add = [&](const FaceValues &values, double factor) {
        for (std::size_t k = 0; k < count; ++k) result[k] += factor * values[k];
    };

    if (surface_->isVPeriodic()) {
        // Toro: il dominio vive sul rivestimento [u] x [v0, v0 + periodo].
        const double vPeriod = surface_->vPeriod();
        if (wrapping.empty()) {
            if (!enclosing) add(band(v0_ + vPeriod), 1.0);  // tutto il toro meno i fori
        } else if (wrapping.size() == 2 && wrapping[0].direction != wrapping[1].direction) {
            // Fascia: il loop "superiore" va portato sopra quello inferiore,
            // entro un periodo; spostarlo di k periodi aggiunge k tori interi.
            const Wrapping &lower = wrapping[0].direction > 0 ? wrapping[0] : wrapping[1];
            const Wrapping &upper = wrapping[0].direction > 0 ? wrapping[1] : wrapping[0];
            const double k = std::ceil((lower.meanV - upper.meanV) / vPeriod);
            if (k != 0.0) add(band(v0_ + vPeriod), k);
        } else {
            throw std::domain_error("massProperties: loop avvolti in modo non gestito su una superficie doppiamente periodica");
        }
        return result;
    }

    bool topIn, bottomIn;
    if (wrapping.empty()) {
        topIn = bottomIn = !enclosing;
    } else {
        std::sort(wrapping.begin(), wrapping.end(), [](const Wrapping &a, const Wrapping &b) { return a.meanV < b.meanV; });
        topIn = wrapping.back().direction > 0;
        bottomIn = wrapping.front().direction < 0;
    }
    if (!topIn && !bottomIn) return result;

    // Estremi in v: poli della sfera, vertice del cono, estremi del meridiano.
    double top = surface_->vDomain().hi, bottom = surface_->vDomain().lo;
    if (surface_->type() == SurfaceType::Cone) {
        const auto *cone = static_cast<const ConicalSurface *>(surface_);
        const double apex = -cone->referenceRadius() / std::sin(cone->semiAngle());
        if (v0_ > apex) bottom = apex;
        else top = apex;
    }
    auto checkPole = [&](double v) {
        if (!std::isfinite(v) || !degenerateAt(v)) throw std::domain_error("massProperties: faccia aperta o illimitata");
    };
    if (topIn) {
        checkPole(top);
        add(band(top), 1.0);
    }
    if (bottomIn) {
        checkPole(bottom);
        add(band(bottom), -1.0);
    }
    return result;
}

// I punti medi danno una scala locale anche ai bordi chiusi con vertici coincidenti.
void addEdgeMidpoint(Box &box, const Edge &edge) {
    if (edge.curve && edge.range.isFinite())
        box.add(edge.curve->point(0.5 * (edge.range.lo + edge.range.hi)));
}

void referenceFrame(const Body &body, Vec3 &reference, double &scale) {
    Box box;
    // Su un guscio tollerante il flusso delle normali può non annullarsi
    // esattamente. Il centro del box cambia rispetto al pezzo quando si
    // ruotano gli assi. La media degli stessi campioni segue invece la
    // rototraslazione anche dopo rilettura. Sommare scarti per grandi traslazioni.
    Vec3 anchor{};
    std::size_t count = 0;
    long double sum[3] = {};
    auto add = [&](const Vec3 &p) {
        box.add(p);
        if (count == 0) anchor = p;
        ++count;
        for (int i = 0; i < 3; ++i) sum[i] += p[i] - anchor[i];
    };
    for (VertexId v : body.vertices()) add(body.vertex(v).point);
    for (EdgeId e : body.edgeIds()) {
        const auto &edge = body.edge(e);
        if (edge.curve && edge.range.isFinite())
            add(edge.curve->point(0.5 * (edge.range.lo + edge.range.hi)));
    }
    reference = anchor;
    if (count)
        for (int i = 0; i < 3; ++i) reference[i] += double(sum[i] / count);
    scale = box.isEmpty() ? 1.0 : std::max(box.diagonal(), 1e-3);
}

// Quadrature indipendenti; riduzione e primo errore nell'ordine topologico.
template<class Integrate, class Accumulate>
void orderedFaceIntegrals(const std::vector<FaceId> &faces, const Integrate &integrateFace,
                          const Accumulate &accumulate) {
    if (faces.size() >= 8 && parallelDepth == 0 && threadCount(0) > 1) {
        std::vector<decltype(integrateFace(faces.front(), IntegrationWork{}))> values(faces.size());
        std::vector<std::exception_ptr> failures(faces.size());
        const unsigned threads = std::min(threadCount(0), detail::RangeTeam::maxWorkers);
        std::vector<PanelCache> caches(threads);
        detail::RangeTeam::run(faces.size(), threads, threads,
                               [&](std::size_t i, detail::RangeTeam *team, std::size_t worker) {
            try { values[i] = integrateFace(faces[i], {team, worker, caches.data()}); }
            catch (const OperationCancelled &) { throw; }
            catch (...) { failures[i] = std::current_exception(); }
        });
        for (std::size_t i = 0; i < faces.size(); ++i) {
            // Anche in caso di piu' facce invalide si conserva il primo errore
            // secondo l'ordine originale, dopo aver raggiunto tutti i worker.
            cancellationPoint();
            if (failures[i]) std::rethrow_exception(failures[i]);
            accumulate(faces[i], values[i]);
        }
    } else {
        for (FaceId f : faces) {
            cancellationPoint();
            accumulate(f, integrateFace(f, {}));
        }
    }

}

// Per orientamento e proprietà di massa la formula di Green
// consente di integrare lungo l'asse con meno campate. La trasposizione
// mantiene i pesi e la trasformazione della rete, senza ricampionarla.
SurfacePtr transposedGrid(const Surface &surface) {
    const auto *b = dynamic_cast<const BSplineSurface *>(&surface);
    if (!b || b->isUPeriodic() || b->isVPeriodic() ||
        std::size_t(b->uPoleCount()) * b->vPoleCount() > 300000)
        return {};
    const auto &s = b->basis() ? *b->basis() : *b;
    const auto size = std::size_t(s.uPoleCount()) * s.vPoleCount();
    std::vector<Vec3> poles;
    std::vector<double> weights;
    poles.reserve(size);
    if (s.isRational()) weights.reserve(size);
    for (int j = 0; j < s.vPoleCount(); ++j) {
        cancellationPoint();
        for (int i = 0; i < s.uPoleCount(); ++i) {
            poles.push_back(s.pole(i, j));
            if (s.isRational()) weights.push_back(s.weight(i, j));
        }
    }
    auto t = std::make_shared<BSplineSurface>(s.vDegree(), s.uDegree(), s.vKnots(), s.uKnots(),
        s.vPoleCount(), s.uPoleCount(), std::move(poles), std::move(weights));
    return b->basis() ? std::make_shared<BSplineSurface>(t, b->placement()) : t;
}

template<bool VolumeOnly>
auto integrateFaceGrid(const Body &body, FaceId id, const Vec3 &reference, double scale, double tol,
                       IntegrationWork work = {}, double trimBudget = 0., bool cavity = false,
                       detail::AssemblyGaps *gaps = nullptr) {
    using Integrator = FaceIntegrator<VolumeOnly>;
    const auto *grid = dynamic_cast<const BSplineSurface *>(body.face(id).surface.get());
    const auto transposed = [&](SurfacePtr t, bool terminalOnly) {
        // Le basi dei pannelli contengono puntatori al supporto, quindi
        // la loro cache non può sopravvivere alla rete temporanea.
        std::array<PanelCache, detail::RangeTeam::maxWorkers> local;
        return Integrator(body, id, reference, scale, tol, trimBudget, cavity, std::move(t), gaps, terminalOnly)
            .domainIntegrals({work.team, work.owner, local.data()});
    };
    // Le undici componenti ammortizzano la trasposizione anche sulle
    // reti più piccole. Il solo orientamento mantiene la soglia originaria.
    const bool preferShort = grid && (!VolumeOnly || tol == 1e-5) &&
        grid->vPoleCount() > (VolumeOnly ? 256 : 24) && grid->uPoleCount() <= grid->vPoleCount() / 8;
    if (preferShort) {
        if (auto t = transposedGrid(*grid)) {
            try {
                const auto result = transposed(std::move(t), VolumeOnly);
                if (std::all_of(result.begin(), result.end(), [](double v) { return std::isfinite(v); })) return result;
            } catch (const std::domain_error &) {
                // Riprovare nella carta originale con la stessa tolleranza.
            }
        }
    }
    try {
        return Integrator(body, id, reference, scale, tol, trimBudget, cavity, {}, gaps).domainIntegrals(work);
    } catch (const detail::QuadratureResolutionError &) {
        // Se la primitiva interna stessa richiede di dividere un
        // intervallo non rappresentabile, cambiare asse di integrazione.
        // Conservare tutti i tagli e i termini agli estremi della carta.
        if (grid && (!preferShort || VolumeOnly)) {
            if (auto t = transposedGrid(*grid)) return transposed(std::move(t), false);
        }
        throw;
    }
}

FaceValues bodyIntegrals(const Body &body, double relativeTolerance, Vec3 &reference) {
    if (body.isSheet()) throw std::domain_error("massProperties: una lamina non ha volume (usare faceArea)");
    double scale;
    referenceFrame(body, reference, scale);
    FaceValues flux{};
    const auto faces = body.faces();
    const auto integrateFace = [&](FaceId f, IntegrationWork work) {
        return integrateFaceGrid<false>(body, f, reference, scale, relativeTolerance, work);
    };
    const auto accumulate = [&](FaceId f, const FaceValues &values) {
        const double s = body.face(f).sense ? 1.0 : -1.0;
        flux[0] += values[0];
        if (!body.region(body.shell(body.face(f).shell).region).solid) return;
        for (std::size_t k = 1; k < kFaceValues; ++k) flux[k] += s * values[k];
    };
    orderedFaceIntegrals(faces, integrateFace, accumulate);

    return flux;
}

}

static double solidFlux(const Body &body, long double *magnitude) {
    if (body.isSheet()) throw std::domain_error("preliminaryVolume: una lamina non ha volume");
    constexpr double relativeTolerance = 1e-7;
    Vec3 reference;
    double scale;
    referenceFrame(body, reference, scale);
    double volume = 0.0;
    orderedFaceIntegrals(body.faces(), [&](FaceId id, IntegrationWork work) {
        return integrateFaceGrid<true>(body, id, reference, scale, relativeTolerance, work, 0., magnitude != nullptr);
    }, [&](FaceId id, const Values<1> &values) {
        if (body.region(body.shell(body.face(id).shell).region).solid) {
            volume += body.face(id).sense ? values[0] : -values[0];
            if (magnitude) *magnitude += std::abs(values[0]);
        }
    });
    return volume;
}

double detail::preliminaryVolume(const Body &body) {
    return solidFlux(body, nullptr);
}

static double signedVolume(const Body &body, ShellId shell, double sewingTolerance, double *cavity) {
    const auto &faces = body.shell(shell).faces;
    Box box;
    for (FaceId id : faces) {
        const Face &face = body.face(id);
        for (LoopId loop : face.loops) {
            const VertexId vertex = body.loop(loop).isolatedVertex;
            if (vertex.valid()) box.add(body.vertex(vertex).point);
            for (FinId fin : body.loopFins(loop)) {
                const Fin &data = body.fin(fin);
                box.add(body.vertex(data.vertex).point);
                const Edge &edge = body.edge(data.edge);
                if (sewingTolerance > 0.0 && edge.curve && edge.range.isFinite()) {
                    const Box bounds = curveBox(*edge.curve, edge.range);
                    box.add(bounds.lo);
                    box.add(bounds.hi);
                } else {
                    addEdgeMidpoint(box, edge);
                }
            }
        }
        if (face.loops.empty() && face.surface) {
            const Interval u = face.surface->uDomain(), v = face.surface->vDomain();
            if (u.isFinite() && v.isFinite()) {
                box.add(face.surface->point(u.lo, 0.5 * (v.lo + v.hi)));
                box.add(face.surface->point(0.5 * (u.lo + u.hi), 0.5 * (v.lo + v.hi)));
            }
        }
    }
    if (box.isEmpty()) throw std::domain_error("shellSignedVolume: shell senza riferimento geometrico");
    const Vec3 reference = 0.5 * (box.lo + box.hi);
    const double scale = std::max(box.diagonal(), 1e-3);
    auto *gaps = detail::RebuildScope::gaps();
    const auto integrate = [&](double tolerance, double trimBudget) {
        long double volume = 0.0L, magnitude = 0.0L;
        orderedFaceIntegrals(faces, [&](FaceId id, IntegrationWork work) {
            return integrateFaceGrid<true>(body, id, reference, scale, tolerance, work, trimBudget, false, gaps);
        }, [&](FaceId id, const Values<1> &values) {
            const double flux = values[0];
            volume += body.face(id).sense ? flux : -flux;
            magnitude += std::abs(flux);
        });
        return std::isfinite(volume) && std::abs(volume) > tolerance * magnitude ? double(volume) : 0.0;
    };
    const double trimBudget = sewingTolerance > 0.0 ? std::min(sewingTolerance, 1e-5 * box.diagonal()) : 0.0;
    // La cavita' richiede anche il confronto fra i due volumi. Calcola
    // direttamente il flusso a 1e-7 senza il budget preliminare dei trim.
    // In caso di cancellazione o segno incerto conserva il percorso usuale.
    if (cavity) {
        try {
            long double magnitude = 0.;
            const double strict = solidFlux(body, &magnitude);
            if (std::isfinite(strict) && strict > 1e-5L * magnitude && strict > 1e-3L * scale * scale * scale) {
                *cavity = strict;
                return strict;
            }
        } catch (const std::domain_error &) {
            // Una curva tollerante puo' richiedere la prova sul trim.
        }
    }
    double volume = integrate(1e-5, trimBudget);
    // Un volume sottile rispetto al guscio puo' risentire di cancellazioni
    // anche dentro la quadratura di una singola faccia.
    const double fallbackScale = sewingTolerance > 0.0 ? box.diagonal() : scale;
    if (!std::isfinite(volume) || !std::isfinite(fallbackScale)
        || std::abs(volume) <= 1e-3L * fallbackScale * fallbackScale * fallbackScale)
        volume = integrate(1e-12, 0.0);
    if (!std::isfinite(volume) || volume == 0.0)
        throw std::domain_error("shellSignedVolume: orientamento della shell indeterminato");
    return volume;
}

double detail::shellSignedVolume(const Body &body, ShellId shell, double sewingTolerance) {
    return signedVolume(body, shell, sewingTolerance, nullptr);
}

double detail::cavityOrientation(const Body &body, ShellId shell, double tolerance, double &volume) {
    volume = 0.;
    return signedVolume(body, shell, tolerance, &volume);
}

MassProperties massProperties(const Body &body, double relativeTolerance) {
    if (!std::isfinite(relativeTolerance) || relativeTolerance < 0.)
        throw std::domain_error("massProperties: tolleranza relativa non valida");
    Vec3 reference;
    const FaceValues flux = bodyIntegrals(body, relativeTolerance, reference);
    MassProperties result;
    result.volume = flux[1];
    result.area = flux[0];
    if (!(std::fabs(result.volume) > 0.0)) return result;
    const Vec3 d(flux[2] / result.volume, flux[3] / result.volume, flux[4] / result.volume);
    result.centroid = reference + d;
    // Momenti secondi rispetto al baricentro: M = S2 - V d d^T.
    const double m[3][3] = {{flux[5], flux[8], flux[9]}, {flux[8], flux[6], flux[10]}, {flux[9], flux[10], flux[7]}};
    double c[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) c[i][j] = m[i][j] - result.volume * d[i] * d[j];
    const double trace = c[0][0] + c[1][1] + c[2][2];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) result.inertia[i][j] = (i == j ? trace : 0.0) - c[i][j];
    return result;
}

double faceArea(const Body &body, FaceId face, double relativeTolerance) {
    if (!std::isfinite(relativeTolerance) || relativeTolerance < 0.)
        throw std::domain_error("faceArea: tolleranza relativa non valida");
    Vec3 reference;
    double scale;
    referenceFrame(body, reference, scale);
    return integrateFaceGrid<false>(body, face, reference, scale, relativeTolerance)[0];
}

}

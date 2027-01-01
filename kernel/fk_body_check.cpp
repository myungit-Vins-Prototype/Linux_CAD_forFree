#include "fk_body_check.h"
#include "fk_check_reuse.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <optional>
#include <set>
#include <sstream>

#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_classify_uv.h"
#include "fk_classify.h"
#include "fk_parallel.h"
#include "fk_parallel_ranges.h"
#include "fk_pcurve.h"
#include "fk_pcurve_checks.h"
#include "fk_precision.h"
#include "fk_surface_algo.h"
#include "fk_surface_bound_math.h"
#include "fk_curve_ops.h"
#include "fk_curve_algo.h"
#include "fk_curve_surface.h"
#include "fk_intersect.h"

namespace ForgeCad::Kernel {
namespace {

class Report {
public:
    explicit Report(std::vector<CheckIssue> &issues) : issues_(issues) {}

    template <class... Parts>
    void add(CheckCode code, const Parts &...parts) {
        std::ostringstream stream;
        stream.precision(12);
        (stream << ... << parts);
        issues_.push_back({code, stream.str()});
    }

private:
    std::vector<CheckIssue> &issues_;
};

void checkTopology(const Body &body, Report &report) {
    const std::vector<FinId> fins = body.fins();
    std::set<int> finsInLoops;

    for (LoopId l : body.loops()) {
        const Loop &lp = body.loop(l);
        if (!body.contains(lp.face)) {
            report.add(CheckCode::BadReference, "loop ", l.index, ": faccia inesistente");
            continue;
        }
        const auto &owner = body.face(lp.face).loops;
        if (std::find(owner.begin(), owner.end(), l) == owner.end())
            report.add(CheckCode::BadOwnership, "loop ", l.index, " non registrato nella faccia ", lp.face.index);
        if (!lp.first.valid()) {
            if (!body.contains(lp.isolatedVertex))
                report.add(CheckCode::BrokenLoop, "loop ", l.index, " senza fin e senza vertice isolato");
            continue;
        }
        if (lp.isolatedVertex.valid())
            report.add(CheckCode::BrokenLoop, "loop ", l.index, " con fin e vertice isolato insieme");
        // Percorso del ciclo: deve richiudersi senza passare due volte dalla stessa fin.
        FinId f = lp.first;
        std::set<int> seen;
        while (true) {
            if (!body.contains(f)) {
                report.add(CheckCode::BadReference, "loop ", l.index, ": fin inesistente nel ciclo");
                break;
            }
            if (!seen.insert(f.index).second) {
                report.add(CheckCode::BrokenLoop, "loop ", l.index, ": il ciclo non torna alla prima fin");
                break;
            }
            finsInLoops.insert(f.index);
            if (body.fin(f).loop != l)
                report.add(CheckCode::BrokenLoop, "fin ", f.index, " nel ciclo del loop ", l.index, " ma assegnata al loop ",
                           body.fin(f).loop.index);
            f = body.fin(f).next;
            if (f == lp.first) break;
        }
    }

    for (FinId f : fins) {
        const Fin &fn = body.fin(f);
        if (!body.contains(fn.loop) || !body.contains(fn.edge) || !body.contains(fn.next) || !body.contains(fn.previous)
            || !body.contains(fn.vertex)) {
            report.add(CheckCode::BadReference, "fin ", f.index, ": riferimento inesistente");
            continue;
        }
        if (body.fin(fn.next).previous != f || body.fin(fn.previous).next != f)
            report.add(CheckCode::BrokenLoop, "fin ", f.index, ": next/previous non reciproci");
        if (!finsInLoops.count(f.index)) report.add(CheckCode::BrokenLoop, "fin ", f.index, " fuori dal ciclo del suo loop");
        const Edge &e = body.edge(fn.edge);
        if ((fn.sense && e.forward != f) || (!fn.sense && e.backward != f))
            report.add(CheckCode::BadEdge, "fin ", f.index, ": verso incoerente con l'edge ", fn.edge.index);
    }

    for (EdgeId e : body.edges()) {
        const Edge &ed = body.edge(e);
        // Edge di bordo di una lamina: una sola fin, in una shell non solida.
        if (ed.forward.valid() != ed.backward.valid()) {
            const FinId only = ed.forward.valid() ? ed.forward : ed.backward;
            if (!body.contains(only) || body.fin(only).edge != e || body.fin(only).sense != ed.forward.valid()) {
                report.add(CheckCode::BadEdge, "edge ", e.index, ": fin di bordo non collegata correttamente");
                continue;
            }
            const Fin &fn = body.fin(only);
            if (body.contains(fn.loop) && body.contains(body.loop(fn.loop).face)) {
                const Face &face = body.face(body.loop(fn.loop).face);
                if (body.contains(face.shell) && body.contains(body.shell(face.shell).region) && body.region(body.shell(face.shell).region).solid)
                    report.add(CheckCode::BadEdge, "edge ", e.index, ": una sola fin in un solido");
            }
            continue;
        }
        if (!body.contains(ed.forward) || !body.contains(ed.backward) || ed.forward == ed.backward) {
            report.add(CheckCode::BadEdge, "edge ", e.index, ": servono due fin distinte");
            continue;
        }
        const Fin &a = body.fin(ed.forward), &b = body.fin(ed.backward);
        if (a.edge != e || b.edge != e || !a.sense || b.sense) {
            report.add(CheckCode::BadEdge, "edge ", e.index, ": fin non collegate correttamente");
            continue;
        }
        if (!body.contains(a.next) || !body.contains(b.next)) continue;  // gia' segnalato
        // La fin forward finisce dove parte la backward e viceversa.
        if (body.fin(a.next).vertex != b.vertex || body.fin(b.next).vertex != a.vertex)
            report.add(CheckCode::BadEdge, "edge ", e.index, ": le due fin non hanno gli stessi estremi");
        if (body.contains(a.loop) && body.contains(b.loop) && body.contains(body.loop(a.loop).face)
            && body.contains(body.loop(b.loop).face)
            && body.face(body.loop(a.loop).face).shell != body.face(body.loop(b.loop).face).shell)
            report.add(CheckCode::BadEdge, "edge ", e.index, ": facce adiacenti in shell diverse");
    }

    for (FaceId f : body.faces()) {
        const Face &fc = body.face(f);
        if (!body.contains(fc.shell)) {
            report.add(CheckCode::BadReference, "faccia ", f.index, ": shell inesistente");
            continue;
        }
        const std::vector<FaceId> &owner = body.shell(fc.shell).faces;
        if (std::find(owner.begin(), owner.end(), f) == owner.end())
            report.add(CheckCode::BadOwnership, "faccia ", f.index, " non registrata nella shell ", fc.shell.index);
        if (fc.loops.empty()) report.add(CheckCode::BadOwnership, "faccia ", f.index, " senza loop");
        for (LoopId l : fc.loops)
            if (!body.contains(l) || body.loop(l).face != f)
                report.add(CheckCode::BadOwnership, "faccia ", f.index, ": loop ", l.index, " non suo");
    }

    for (ShellId s : body.shells()) {
        const Shell &sh = body.shell(s);
        if (!body.contains(sh.region)) {
            report.add(CheckCode::BadReference, "shell ", s.index, ": region inesistente");
            continue;
        }
        const std::vector<ShellId> &owner = body.region(sh.region).shells;
        if (std::find(owner.begin(), owner.end(), s) == owner.end())
            report.add(CheckCode::BadOwnership, "shell ", s.index, " non registrata nella region ", sh.region.index);
        if (sh.faces.empty()) report.add(CheckCode::BadOwnership, "shell ", s.index, " senza facce");
        for (FaceId f : sh.faces)
            if (!body.contains(f) || body.face(f).shell != s)
                report.add(CheckCode::BadOwnership, "shell ", s.index, ": faccia ", f.index, " non sua");
    }

    std::set<int> usedVertices;
    for (FinId f : fins) usedVertices.insert(body.fin(f).vertex.index);
    for (LoopId l : body.loops())
        if (body.loop(l).isolatedVertex.valid()) usedVertices.insert(body.loop(l).isolatedVertex.index);
    for (VertexId v : body.vertices())
        if (!usedVertices.count(v.index)) report.add(CheckCode::DanglingVertex, "vertice ", v.index, " non usato");
}

// Metadati sempre validi, anche quando si richiede la sola topologia.
void checkTolerances(const Body &body, Report &report) {
    const auto valid = [](double value) { return std::isfinite(value) && value >= 0.0; };
    for (VertexId v : body.vertices())
        if (!valid(body.vertex(v).tolerance))
            report.add(CheckCode::InvalidTolerance, "vertice ", v.index, ": tolleranza non valida ", body.vertex(v).tolerance);
    for (EdgeId e : body.edges())
        if (!valid(body.edge(e).tolerance))
            report.add(CheckCode::InvalidTolerance, "edge ", e.index, ": tolleranza non valida ", body.edge(e).tolerance);
    for (FinId f : body.fins())
        if (!valid(body.fin(f).pcurveTolerance))
            report.add(CheckCode::InvalidTolerance, "fin ", f.index, ": tolleranza SP-curve non valida ", body.fin(f).pcurveTolerance);
}

void checkEuler(const Body &body, Report &report) {
    for (ShellId s : body.shells())
        if (body.region(body.shell(s).region).solid && shellGenus(body, s) < 0)
            report.add(CheckCode::EulerViolation, "shell ", s.index, ": la formula di Eulero-Poincare' non torna");
}

double vertexTolerance(const Body &body, VertexId v, double edgeTolerance) {
    return std::max({linearResolution(), body.vertex(v).tolerance, edgeTolerance});
}

// Poligono campionato del loop (ogni fin nel suo verso, senza ripetere i vertici).
std::vector<Vec3> sampleLoop(const Body &body, LoopId l, int samplesPerFin = 16) {
    std::vector<Vec3> points;
    for (FinId f : body.loopFins(l))
        for (int i = 0; i < samplesPerFin; ++i) points.push_back(body.finPoint(f, double(i) / samplesPerFin));
    return points;
}

void checkEdge(const Body &body, EdgeId e, Report &report, const detail::PCurveChecks *checks,
               const detail::CheckReuse::Table *previous, detail::CheckReuse::Entry *measured, detail::AssemblyGaps *gaps,
               detail::RangeTeam *team, std::size_t owner) {
    const Edge &ed = body.edge(e);
    if (!ed.curve) {
        report.add(CheckCode::MissingGeometry, "edge ", e.index, " senza curva");
        return;
    }
    if (!ed.range.isFinite() || !(ed.range.lo < ed.range.hi)) {
        report.add(CheckCode::BadRange, "edge ", e.index, ": range non valido");
        return;
    }
    const VertexId start = body.edgeStart(e), end = body.edgeEnd(e);
    const double startGap = distance(ed.curve->point(ed.range.lo), body.vertex(start).point);
    const double endGap = distance(ed.curve->point(ed.range.hi), body.vertex(end).point);
    if (startGap > vertexTolerance(body, start, ed.tolerance))
        report.add(CheckCode::VertexOffEdge, "edge ", e.index, ": inizio a ", startGap, " dal vertice ", start.index);
    if (endGap > vertexTolerance(body, end, ed.tolerance))
        report.add(CheckCode::VertexOffEdge, "edge ", e.index, ": fine a ", endGap, " dal vertice ", end.index);

    // La curva deve giacere sulle superfici delle due facce adiacenti.
    const double tolerance = std::max(linearResolution(), ed.tolerance);
    for (FinId f : {ed.forward, ed.backward}) {
        if (!f.valid()) continue;  // bordo di una lamina
        const FaceId faceId = body.finFace(f);
        const Face &fc = body.face(faceId);
        if (!fc.surface) continue;  // segnalato sotto
        // SP-curve: S(p(t)) deve coincidere con C(t) entro la tolleranza
        // dell'edge piu' lo scarto dichiarato dell'approssimazione.
        const Fin &fn = body.fin(f);
        double gap = -1.0;
        if (fn.pcurve) {
            // Gli stessi intervalli del fit, ai soli indici pari. Se il
            // massimo su tutti i 16 sottointervalli era gia' nel budget
            // dell'edge, anche gli 8 del controllo lo sono.
            if (checks && checks->covers(body, f)) continue;
            // Anche la griglia a 64 di assembleBody contiene gli otto
            // sottointervalli del controllo. Usa il massimo solo come
            // limite sufficiente: non memorizzarlo come misura a otto.
            static_assert(detail::PCurveChecks::checkSamples == 8);
            if (gaps && fn.pcurveTolerance >= 0. && fc.surface->type() == SurfaceType::BSpline) {
                const auto limit = gaps->measured64(fc.surface, ed, fn.pcurve);
                if (limit && *limit <= tolerance) continue;
            }
            const bool reuse = previous && (fc.surface->type() == SurfaceType::BSpline
                || ed.curve->type() == CurveType::BSpline || fn.pcurve->type() == CurveType::BSpline);
            if (reuse) {
                const auto it = previous->find(fn.pcurve.get());
                if (it != previous->end()) {
                    const auto &v = it->second;
                    if (v.surface == fc.surface && v.curve == ed.curve && v.range.lo == ed.range.lo && v.range.hi == ed.range.hi)
                        gap = v.gap;
                }
            }
            if (gap < 0.) {
                // In una sequenza di raccordi restano spesso invariati i
                // lunghi rifili sugli altri lati. Riusa la sola distanza,
                // confrontandola sempre con i due budget della fin attuale.
                const auto *trim = dynamic_cast<const BSplineCurve<2> *>(fn.pcurve.get());
                const bool remember = gaps && trim && trim->poleCount() >= 128 &&
                    dynamic_cast<const BSplineCurve<3> *>(ed.curve.get()) &&
                    (dynamic_cast<const BSplineSurface *>(fc.surface.get()) ||
                     dynamic_cast<const Plane *>(fc.surface.get()) ||
                     dynamic_cast<const CylindricalSurface *>(fc.surface.get()) ||
                     dynamic_cast<const ConicalSurface *>(fc.surface.get()));
                if (remember) gap = gaps->measured8(fc.surface, ed, fn.pcurve).value_or(-1.);
                if (gap < 0.) {
                    gap = detail::measurePCurve(*fc.surface, *ed.curve, *fn.pcurve, ed.range,
                                                detail::PCurveChecks::checkSamples, team, owner);
                    if (remember && std::isfinite(gap)) {
                        std::lock_guard<std::mutex> lock(gaps->mutex);
                        if (gaps->checks.size() < 4096)
                            gaps->checks[fn.pcurve.get()] = {fc.surface, ed.curve, fn.pcurve, ed.range, gap};
                    }
                }
            }
            if (reuse) measured[f == ed.forward ? 0 : 1] = {fc.surface, ed.curve, fn.pcurve, ed.range, gap};
            if (!(gap <= tolerance + fn.pcurveTolerance))
                report.add(CheckCode::PCurveOffEdge, "fin ", f.index, " (edge ", e.index, "): SP-curve fino a ", gap,
                           " dalla curva");
        }
        // La distanza dalla superficie non supera |C(t) - S(p(t))|: se l'SP-curve
        // sta gia' entro la tolleranza le proiezioni (lente sulle B-spline con
        // migliaia di pezze) non servono.
        if (gap >= 0.0 && gap <= tolerance) continue;
        double worst = 0.0;
        for (int i = 0; i <= 8; ++i) {
            const Vec3 p = ed.curve->point(ed.range.lo + ed.range.length() * i / 8.0);
            worst = std::max(worst, projectPoint(*fc.surface, p).distance);
        }
        if (worst > tolerance)
            report.add(CheckCode::EdgeOffFace, "edge ", e.index, ": fino a ", worst, " dalla superficie della faccia ",
                       faceId.index);
    }
}

void checkGeometry(const Body &body, Report &report, const detail::PCurveChecks *checks) {
    // Gli edge si controllano in parallelo (proiezioni sulle superfici: e' la
    // parte lunga sui corpi importati); i messaggi restano nell'ordine degli edge.
    const auto edges = body.edges();
    unsigned workers = 1;
    if (edges.size() >= 256) {
        workers = threadCount(0);
    } else if (edges.size() >= 32) {
        // Sui raccordi le spline richiedono controlli su ogni intervallo
        // di nodo. Pochi spigoli analitici restano invece sul chiamante.
        unsigned splines = 0;
        for (EdgeId id : edges) {
            const auto &curve = body.edge(id).curve;
            if (curve && curve->type() == CurveType::BSpline && ++splines == 8) {
                workers = std::min(threadCount(0), 8u);
                break;
            }
        }
    }
    auto *gaps = detail::RebuildScope::gaps();
    auto *reuse = detail::CheckReuse::active;
    if (reuse && reuse->accuracy != linearResolution()) reuse = nullptr;
    std::vector<detail::CheckReuse::Entry> measured(reuse ? 2 * edges.size() : 0);
    std::vector<std::vector<CheckIssue>> found(edges.size());
    std::vector<std::exception_ptr> failures(edges.size());
    detail::RangeTeam::run(edges.size(), workers, workers, [&](std::size_t k, detail::RangeTeam *team, std::size_t owner) {
        try {
            Report local(found[k]);
            checkEdge(body, edges[k], local, checks, reuse ? &reuse->previous : nullptr, reuse ? &measured[2 * k] : nullptr, gaps, team, owner);
        } catch (...) {
            failures[k] = std::current_exception();  // si rilancia dopo, come in sequenza
        }
    }, detail::RebuildScope::reserved());
    for (const std::exception_ptr &failure : failures)
        if (failure) std::rethrow_exception(failure);
    if (reuse) {
        reuse->previous.clear();
        for (auto &v : measured)
            if (v.pcurve) {
                const auto *key = v.pcurve.get();
                reuse->previous.emplace(key, std::move(v));
            }
    }
    for (const std::vector<CheckIssue> &issues : found)
        for (const CheckIssue &issue : issues) report.add(issue.code, issue.message);

    for (FaceId f : body.faces()) {
        const Face &fc = body.face(f);
        if (!fc.surface) {
            report.add(CheckCode::MissingGeometry, "faccia ", f.index, " senza superficie");
            continue;
        }
        if (fc.surface->type() != SurfaceType::Plane) continue;
        // Faccia piana: area con segno di ogni loop rispetto alla normale della
        // faccia. Il loop esterno deve essere l'unico positivo e il piu' grande.
        const Frame3 &frame = static_cast<const Plane &>(*fc.surface).frame();
        const double sign = fc.sense ? 1.0 : -1.0;
        std::vector<double> areas;
        for (LoopId l : fc.loops) {
            if (!body.loop(l).first.valid()) continue;
            const std::vector<Vec3> points = sampleLoop(body, l);
            double area = 0.0;
            for (std::size_t i = 0; i < points.size(); ++i) {
                const Vec3 a = frame.toLocal(points[i]), b = frame.toLocal(points[(i + 1) % points.size()]);
                area += a.x() * b.y() - b.x() * a.y();
            }
            areas.push_back(0.5 * sign * area);
        }
        if (areas.empty()) continue;
        const auto largest = std::max_element(areas.begin(), areas.end(),
                                              [](double a, double b) { return std::fabs(a) < std::fabs(b); });
        const int positive = int(std::count_if(areas.begin(), areas.end(), [](double a) { return a > 0.0; }));
        if (*largest <= 0.0 || positive != 1)
            report.add(CheckCode::LoopOrientation, "faccia ", f.index, ": loop orientati male (esterno antiorario, fori orari)");
    }
}

}

int shellGenus(const Body &body, ShellId s) {
    std::set<int> vertices, edges;
    int faces = 0, loops = 0;
    for (FaceId f : body.shell(s).faces) {
        ++faces;
        for (LoopId l : body.face(f).loops) {
            ++loops;
            const Loop &lp = body.loop(l);
            if (lp.isolatedVertex.valid()) vertices.insert(lp.isolatedVertex.index);
            for (FinId fin : body.loopFins(l)) {
                vertices.insert(body.fin(fin).vertex.index);
                edges.insert(body.fin(fin).edge.index);
            }
        }
    }
    const int chi = int(vertices.size()) - int(edges.size()) + faces - (loops - faces);
    if (chi > 2 || (2 - chi) % 2 != 0) return -1;
    return (2 - chi) / 2;
}

namespace {

using detail::surface_bounds::I;

struct PeriodicShifts {
    long long first = 0;
    long long last = 0;
    double period = 0.0;

    long long count() const { return last < first ? 0 : last - first + 1; }
};

std::optional<PeriodicShifts> loopShifts(const Box &reference, const Box &other, int axis,
                                       double period, double tolerance) {
    if (period == 0.0) return PeriodicShifts{};
    if (!(period > 0.0) || !std::isfinite(period)) return std::nullopt;
    // Le proiezioni dei due inviluppi si sovrappongono solo se
    // reference.lo - other.hi <= k * period <= reference.hi - other.lo.
    const I delta = I(reference.lo[axis], reference.hi[axis]) - I(other.lo[axis], other.hi[axis]);
    const I turns = (delta + I(-tolerance, tolerance)) / I(period);
    constexpr double limit = 0x1p52;
    if (!finite(turns) || turns.lo <= -limit || turns.hi >= limit)
        return std::nullopt;
    return PeriodicShifts{static_cast<long long>(std::ceil(turns.lo)),
                          static_cast<long long>(std::floor(turns.hi)), period};
}

double translationScale(const Curve<2> &curve) {
    const auto magnitude = [](const Vec2 &value) { return std::max(std::fabs(value.x()), std::fabs(value.y())); };
    switch (curve.type()) {
    case CurveType::Line:
        return magnitude(static_cast<const Line<2> &>(curve).origin());
    case CurveType::Circle: {
        const auto &circle = static_cast<const Circle<2> &>(curve);
        return std::max(magnitude(circle.center()), circle.radius());
    }
    case CurveType::Ellipse: {
        const auto &ellipse = static_cast<const Ellipse<2> &>(curve);
        return std::max({magnitude(ellipse.center()), ellipse.xRadius(), ellipse.yRadius()});
    }
    case CurveType::BSpline: {
        double scale = 0.0;
        for (const Vec2 &pole : static_cast<const BSplineCurve<2> &>(curve).poles())
            scale = std::max(scale, magnitude(pole));
        return scale;
    }
    case CurveType::Trimmed:
        return translationScale(*static_cast<const TrimmedCurve<2> &>(curve).basis());
    default:
        return detail::surface_bounds::infinity;
    }
}

bool isLinearPCurve(const Curve<2> &curve) {
    if (curve.type() == CurveType::Trimmed)
        return isLinearPCurve(*static_cast<const TrimmedCurve<2> &>(curve).basis());
    return curve.type() == CurveType::Line;
}

// Tratti dello stesso contorno e di contorni distinti di una faccia.
// Confronto delle SP-curve in (u,v), anche su rami periodici distanti.
void checkLoopCrossings(const Body &body, Report &report) {
    for (FaceId f : body.faces()) {
        const Face &face = body.face(f);
        if (face.loops.empty() || !face.surface) continue;
        struct Piece {
            CurvePtr<2> curve;
            Interval range;
            std::optional<Box> bounds;
            double translationScale;
            EdgeId edge;
            std::array<VertexId, 2> ends;
        };
        // Una traccia UV può partire sfalsata rispetto
        // alla curva spaziale. Se il tratto fino al punto
        // di incontro è ancora nel vertice comune, manca
        // un secondo punto topologicamente distinto.
        const auto withinSharedVertex = [&](const Piece &piece, double t, const Piece &other, const Vec3 &point) {
            const Edge &edge = body.edge(piece.edge);
            if (!edge.curve) return false;
            for (int i = 0; i < 2; ++i) {
                const VertexId v = piece.ends[i];
                if (v != other.ends[0] && v != other.ends[1]) continue;
                const Vec3 origin = body.vertex(v).point;
                const double budget = vertexTolerance(body, v, edge.tolerance);
                if (distance(point, origin) > budget) continue;
                const Interval arc = i == 0 ? Interval{piece.range.lo, t} : Interval{t, piece.range.hi};
                const Vec3 end = edge.curve->point(i == 0 ? piece.range.lo : piece.range.hi);
                if (arc.length() < 0.) continue;
                const double length = arcLength(*edge.curve, arc);
                // Limite dalla disuguaglianza triangolare applicata dai due
                // estremi. La somma dei cammini fino a un punto è la lunghezza.
                if (length <= budget && length + distance(edge.curve->point(t), origin) +
                    distance(end, origin) <= 2. * budget) return true;
            }
            return false;
        };
        // Contatto di ordine elevato sul piano. Se il risolutore
        // esaurisce le suddivisioni, verifica l'intero inviluppo
        // delle due curve rispetto alla tangente al vertice.
        const auto separateAtJoint = [&](const Piece &p, const Piece &q) {
            for (int i = 0; i < 2; ++i) {
                if (q.ends[0] != p.ends[i] && q.ends[1] != p.ends[i]) continue;
                const double t = i ? p.range.hi : p.range.lo;
                const Vec2 tangent = p.curve->derivative(t);
                if (norm(tangent) == 0.) continue;
                const Vec2 x = normalized(tangent), origin = p.curve->point(t);
                struct Side {
                    double intrusion = 0.;
                    double leastReach = std::numeric_limits<double>::infinity();
                    double reach = 0.;
                };
                const auto oneSide = [&](const Piece &piece, double sign, Side &side) {
                    const auto *curve = dynamic_cast<const BSplineCurve<2> *>(piece.curve.get());
                    if (!curve) return false;
                    auto segments = curve->cachedBezierSegments();
                    bool covered = false;
                    for (const auto &span : *segments) {
                        if (span.domain().hi <= piece.range.lo || span.domain().lo >= piece.range.hi) continue;
                        covered = true;
                        const double start = std::max(span.domain().lo, piece.range.lo);
                        const double end = std::min(span.domain().hi, piece.range.hi);
                        // Una campata tagliata a cavallo di un nodo può
                        // contribuire soltanto un tratto interno al vertice.
                        const Vec2 a = span.point(start), b = span.point(end);
                        if (distance(a, origin) <= linearResolution() && distance(b, origin) <= linearResolution()
                            && arcLength(span, {start, end}) + distance(a,origin) + distance(b,origin) <= 2.*linearResolution())
                            continue;
                        const double extent = std::max(sign * cross(x, a - origin), sign * cross(x, b - origin));
                        side.leastReach = std::min(side.leastReach, extent);
                        side.reach = std::max(side.reach, extent);
                        const auto inside = [&](const auto &self, const BSplineCurve<2> &part, int depth) -> bool {
                            double lo = std::numeric_limits<double>::infinity(), hi = -lo;
                            for (const Vec2 &pole : part.poles()) {
                                const double d = sign * cross(x, pole - origin);
                                lo = std::min(lo, d);
                                hi = std::max(hi, d);
                            }
                            if (lo >= -linearResolution()) {
                                side.intrusion = std::max(side.intrusion, -lo);
                                return true;
                            }
                            if (depth == 0 || hi < -linearResolution()) return false;
                            const auto split = part.insertKnot(part.domain().lo + .5 * part.domain().length(), part.degree()).bezierSegments();
                            return split.size() == 2 && self(self, split.front(), depth - 1) && self(self, split.back(), depth - 1);
                        };
                        if (!inside(inside, span, 16)) return false;
                    }
                    return covered && std::isfinite(side.leastReach);
                };
                // Nei colli di ordine elevato la distanza dalla tangente
                // può crescere molto lentamente. In ogni campata almeno
                // una curva deve raggiungere un punto oltre tutto l'inviluppo
                // dell'altra. L'escursione globale deve essere risolvibile.
                const double noise = 64.*kMachineEpsilon*std::max(1., norm(origin));
                for (double sign : {-1., 1.}) {
                    Side a, b;
                    if (oneSide(p, sign, a) && oneSide(q, -sign, b)
                        && ((a.reach > linearResolution() && a.leastReach > b.intrusion + noise)
                            || (b.reach > linearResolution() && b.leastReach > a.intrusion + noise)))
                        return true;
                }
            }
            return false;
        };
        std::vector<std::vector<Piece>> loops;
        double size = 0.0;
        bool missingPCurve = false;
        const double uPeriod = face.surface->isUPeriodic() ? face.surface->uPeriod() : 0.0;
        const double vPeriod = face.surface->isVPeriodic() ? face.surface->vPeriod() : 0.0;
        const bool periodic = face.surface->isUPeriodic() || face.surface->isVPeriodic();
        for (LoopId l : face.loops) {
            if (!body.loop(l).first.valid()) continue;
            std::vector<Piece> pieces;
            for (FinId fin : body.loopFins(l)) {
                const Fin &data = body.fin(fin);
                const Edge &edge = body.edge(data.edge);
                // I vecchi corpi possono avere curve 3D senza traccia UV.
                // Ricava la traccia solo per questo controllo, senza mutare il corpo.
                auto curve = data.pcurve;
                if (!curve && face.loops.size()==1 && edge.curve) {
                    curve = exactPCurve(*face.surface,edge.curve,edge.range);
                    if (!curve) curve = fitPCurve(*face.surface,edge.curve,edge.range);
                }
                if (!curve) {
                    missingPCurve = true;
                    continue;
                }
                if (!(edge.range.length() > 0.0)) continue;
                Piece piece{curve, edge.range, conservativePCurveBox(curve, edge.range),
                            periodic ? translationScale(*curve) : 0.0,
                            data.edge, {body.edgeStart(data.edge), body.edgeEnd(data.edge)}};
                // I campioni conservano la scala di tolleranza del confronto.
                Box sampled;
                for (int k = 0; k <= 16; ++k) {
                    const Vec2 q = curve->point(edge.range.lo + edge.range.length() * k / 16.0);
                    sampled.add(Vec3(q.x(), q.y(), 0.0));
                }
                size = std::max(size, sampled.diagonal());
                if (piece.bounds) {
                    const double magnitude = std::max(norm(piece.bounds->lo), norm(piece.bounds->hi));
                    piece.translationScale = std::max(piece.translationScale, magnitude);
                    piece.bounds = piece.bounds->padded(64.0 * kMachineEpsilon * magnitude);
                }
                pieces.push_back(std::move(piece));
            }
            loops.push_back(std::move(pieces));
        }
        if (loops.empty()) continue;
        const double tolerance = 1e-10 * std::max(1.0, size);
        const double padding = 2.0 * tolerance;
        bool found = false;
        // Due Bézier complete con pesi positivi restano negli inviluppi
        // dei poli. Se i due inviluppi stanno in semipiani aperti opposti
        // salvo il polo comune, il solo incontro è il vertice. Il margine
        // angolare serve solo a rinunciare al certificato nei casi incerti.
        const auto meetOnlyAtVertex = [&](const Piece &p, const Piece &q) {
            const auto fullSpan = [](const Piece &piece) -> const BSplineCurve<2> * {
                const auto *curve = dynamic_cast<const BSplineCurve<2> *>(piece.curve.get());
                if (!curve || curve->poleCount() != curve->degree()+1 || !curve->isClamped() ||
                    piece.range.lo != curve->domain().lo || piece.range.hi != curve->domain().hi) return nullptr;
                for (double w : curve->weights()) if (!(w > 0.)) return nullptr;
                return curve;
            };
            const auto *s = fullSpan(p), *t = fullSpan(q);
            if (!s || !t) return false;
            for (int h : {0,1}) for (int k : {0,1}) {
                if (p.ends[h] != q.ends[k]) continue;
                const Vec2 x = s->poles()[h*s->degree()], y = t->poles()[k*t->degree()];
                if (x.x() != y.x() || x.y() != y.y()) continue;
                const Vec2 a = s->poles()[(1-h)*s->degree()]-x, b = t->poles()[(1-k)*t->degree()]-x;
                if (!(norm(a) > tolerance && norm(b) > tolerance)) continue;
                const Vec2 axis = a/norm(a) - b/norm(b);
                const auto separate = [&](const BSplineCurve<2> &curve, int end, Vec2 dir) {
                    for (int j = 0; j <= curve.degree(); ++j) {
                        if (j == end * curve.degree()) continue;
                        const Vec2 r = curve.poles()[j]-x;
                        if (!(dot(r,dir) > std::max(padding, 0.25*norm(r)))) return false;
                    }
                    return true;
                };
                if (!separate(*s,h,axis) || !separate(*t,k,-axis)) continue;
                const auto &vertex = body.vertex(p.ends[h]);
                if (distance(face.surface->point(x.x(),x.y()),vertex.point) <=
                    std::max(vertex.tolerance,linearResolution())) return true;
            }
            return false;
        };
        bool unresolvedPhase = false;
        bool unresolvedIntersection = false;
        for (std::size_t a = 0; a < loops.size() && !found; ++a)
            for (std::size_t b = a; b < loops.size() && !found; ++b)
                for (const Piece &p : loops[a])
                    for (const Piece &q : loops[b]) {
                        if (found) break;
                        if (a == b && (&p >= &q || p.edge == q.edge)) continue;
                        cancellationPoint();
                        if (periodic && (!p.bounds || !q.bounds ||
                                         (face.surface->isUPeriodic() && !(uPeriod > 0.0)) ||
                                         (face.surface->isVPeriodic() && !(vPeriod > 0.0)))) {
                            unresolvedPhase = true;
                            continue;
                        }
                        if (p.bounds && q.bounds &&
                            ((uPeriod == 0.0 && (p.bounds->lo.x() > q.bounds->hi.x() + padding ||
                                                q.bounds->lo.x() > p.bounds->hi.x() + padding)) ||
                             (vPeriod == 0.0 && (p.bounds->lo.y() > q.bounds->hi.y() + padding ||
                                                q.bounds->lo.y() > p.bounds->hi.y() + padding))))
                            continue;
                        const auto uShifts = uPeriod == 0.0 ? PeriodicShifts{} :
                            loopShifts(*p.bounds, *q.bounds, 0, uPeriod, padding);
                        const auto vShifts = vPeriod == 0.0 ? PeriodicShifts{} :
                            loopShifts(*p.bounds, *q.bounds, 1, vPeriod, padding);
                        if ((uShifts && uShifts->count() == 0) || (vShifts && vShifts->count() == 0)) continue;
                        // Un input con un numero estremo di avvolgimenti non
                        // deve consumare risorse senza limite ne' passare il controllo.
                        constexpr long long maxImagesPerPair = 4096;
                        if (!uShifts || !vShifts || uShifts->count() > maxImagesPerPair / vShifts->count()) {
                            unresolvedPhase = true;
                            continue;
                        }
                        for (long long i = uShifts->first; i <= uShifts->last && !found; ++i) {
                            for (long long j = vShifts->first; j <= vShifts->last && !found; ++j) {
                                cancellationPoint();
                                const double u = i * uShifts->period, v = j * vShifts->period;
                                double overlapTolerance = tolerance;
                                if (periodic) {
                                    // La traslazione ricostruisce i coefficienti, anche quelli
                                    // fuori dal ritaglio. Su fasi enormi l'arrotondamento
                                    // puo' superare la tolleranza dell'intersezione.
                                    const I scale = I(p.translationScale) + I(q.translationScale)
                                        + I(std::max(std::fabs(u), std::fabs(v)));
                                    const I rounding = scale * I(64.0 * kMachineEpsilon);
                                    if (!finite(rounding) || rounding.hi >= tolerance) {
                                        unresolvedPhase = true;
                                        continue;
                                    }
                                    if (u != 0.0 || v != 0.0) overlapTolerance = (I(tolerance) - rounding).lo;
                                }
                                const Vec2 shift(u, v);
                                if (a == b && u == 0. && v == 0. && meetOnlyAtVertex(p,q)) continue;
                                LoopCurveIntersection intersection;
                                try {
                                    const CurvePtr<2> other = u == 0.0 && v == 0.0 ? q.curve : translatedCurve(q.curve, shift);
                                    intersection = intersectCurvesForLoopCheck(*p.curve, p.range, *other, q.range,
                                                                               tolerance, overlapTolerance);
                                } catch (const std::logic_error &) {
                                    if (a == b && face.surface->type() == SurfaceType::Plane &&
                                        separateAtJoint(p, q)) continue;
                                    unresolvedIntersection = true;
                                    continue;
                                }
                                // La tangenza al vertice di due tratti consecutivi
                                // non implica un tratto sovrapposto. Contano le
                                // sovrapposizioni provate e gli altri incontri.
                                const bool incident = a == b && (p.ends[0] == q.ends[0] || p.ends[0] == q.ends[1] ||
                                                                 p.ends[1] == q.ends[0] || p.ends[1] == q.ends[1]);
                                if (!incident)
                                    unresolvedIntersection = unresolvedIntersection || intersection.unresolvedOverlap;
                                const CurveCurveIntersection &hits = intersection.hits;
                                // Due estremi distinti di rette coincidenti delimitano un
                                // tratto comune, anche se entrambi sono vertici condivisi.
                                if (!intersection.overlapPoint && hits.overlap && hits.points.size() > 1 &&
                                    isLinearPCurve(*p.curve) && isLinearPCurve(*q.curve))
                                    intersection.overlapPoint = p.curve->point(hits.points[0].s +
                                        0.5 * (hits.points[1].s - hits.points[0].s));
                                // Sullo stesso contorno anche il test di
                                // sovrapposizione può restituire il vertice
                                // condiviso. Applica lo stesso criterio 3D.
                                const auto sharedVertex = [&](const Vec3 &point) {
                                    for (VertexId v : p.ends)
                                        if (std::find(q.ends.begin(), q.ends.end(), v) != q.ends.end()
                                            && distance(body.vertex(v).point, point) <= std::max(body.vertex(v).tolerance, linearResolution()) * 10.0)
                                            return true;
                                    return false;
                                };
                                if (incident && intersection.overlapPoint) {
                                    const auto &mid = *intersection.overlapPoint;
                                    const Vec3 point = face.surface->point(mid.x(),mid.y());
                                    const auto tp = projectPoint(*p.curve,mid,p.range).parameter;
                                    const auto tq = projectPoint(*q.curve,mid-shift,q.range).parameter;
                                    if (sharedVertex(point) || withinSharedVertex(p,tp,q,point) || withinSharedVertex(q,tq,p,point))
                                        intersection.overlapPoint.reset();
                                }
                                if (intersection.overlapPoint) {
                                    const Vec2 middle = *intersection.overlapPoint;
                                    const Vec3 point = face.surface->point(middle.x(), middle.y());
                                    report.add(CheckCode::LoopsCross, "faccia ", f.index, ": i loop ", a, " e ", b,
                                               " si sovrappongono presso (", point.x(), ", ", point.y(), ", ", point.z(), ")");
                                    found = true;
                                    break;
                                }
                                for (const CurveCurvePoint &hit : hits.points) {
                                    const Vec3 point = face.surface->point(hit.point.x(), hit.point.y());
                                    // Un vertice comune ai due loop (loop che si toccano in un vertice) non conta.
                                    if (sharedVertex(point)) continue;
                                    if (a == b) {
                                        if (withinSharedVertex(p, hit.s, q, point) || withinSharedVertex(q, hit.t, p, point)) continue;
                                        // In prossimità di un vertice tangente il solutore
                                        // restituisce anche punti a distanza UV entro il
                                        // residuo. Un secondo incrocio deve cambiare lato.
                                        const auto crosses = [&](const Piece &first, double t, const Piece &second, Vec2 offset) {
                                            const double span = std::min(t-first.range.lo,first.range.hi-t);
                                            const auto side = [&](double u) {
                                                const Vec2 p = first.curve->point(u)-offset;
                                                const auto q = projectPoint(*second.curve,p,second.range);
                                                if (q.parameter <= second.range.lo || q.parameter >= second.range.hi) return 0.;
                                                const Vec2 tangent = second.curve->derivative(q.parameter);
                                                if (q.distance <= tolerance || norm(tangent) == 0.) return 0.;
                                                const auto &f = body.edge(first.edge), &g = body.edge(second.edge);
                                                const double accuracy = std::max({linearResolution(), f.tolerance, g.tolerance});
                                                if (!f.curve || !g.curve) return 0.;
                                                const Vec3 delta = f.curve->point(u) - g.curve->point(q.parameter);
                                                const Vec3 dir = g.curve->derivative(q.parameter);
                                                if (norm(cross(dir, delta)) <= accuracy * norm(dir)) return 0.;
                                                const double d = cross(normalized(tangent),p-q.point);
                                                return std::abs(d) > tolerance ? d : 0.;
                                            };
                                            for (double h = .5*span; h > 0. && t+h>t && t-h<t; h *= .25) {
                                                const double left = side(t-h), right = side(t+h);
                                                if (left*right < 0.) return true;
                                            }
                                            return false;
                                        };
                                        if (!crosses(p,hit.s,q,shift) && !crosses(q,hit.t,p,-shift)) continue;
                                    }
                                    report.add(CheckCode::LoopsCross, "il bordo ", p.edge.index, " attraversa la faccia ",
                                               f.index, " al bordo ", q.edge.index, " in (", point.x(), ", ", point.y(),
                                               ", ", point.z(), ")");
                                    found = true;
                                    break;
                                }
                            }
                        }
                    }
        if (!found && (missingPCurve || unresolvedPhase || unresolvedIntersection))
            report.add(CheckCode::LoopCrossingUnresolved, "faccia ", f.index,
                       missingPCurve ? ": SP-curva mancante nel controllo dei contorni" :
                       unresolvedPhase ? ": fasi periodiche dei contorni non verificabili" :
                                         ": intersezione UV dei contorni non risolta");
    }
}

}

// Una radice isolata è un attraversamento solo se la curva cambia lato
// oltre il budget geometrico e cade dentro il rifilo, lontano dai bordi.
// I punti medi tra radici consecutive escludono tangenze e coincidenze.
template<class Side, class Inside>
static bool transverseHit(const Curve<3> &curve, Interval span, const std::vector<double> &roots,
                          double tol, Side side, Inside inside) {
    for (std::size_t i = 0; i < roots.size(); ++i) {
        const double t = roots[i];
        const double lo = i ? roots[i - 1] : span.lo;
        const double hi = i + 1 < roots.size() ? roots[i + 1] : span.hi;
        if (!(lo < t && t < hi && std::abs(side(t)) <= tol)) continue;
        const double a = side((lo+t)*.5), b = side((t+hi)*.5);
        if (!((a < -tol && b > tol) || (a > tol && b < -tol))) continue;
        const auto p = curve.point(t);
        if (inside(p)) return true;
    }
    return false;
}

// Le semirette UV passanti per un vertice possono rendere il verdetto
// sensibile alla posa. Conferma l'interno del piano anche ai due lati,
// restando nel disco libero dal contorno misurato sulle curve esatte.
static bool insideTrim(const Body &body, FaceId face, const Vec3 &p, double tol) {
    if (classifyPointOnFace(body,face,p,tol) != PointLocation::Inside) return false;
    const auto gap = distanceToFaceBoundary(body,face,p);
    if (!(gap > tol)) return false;
    const auto &s = *body.face(face).surface;
    if (s.type() != SurfaceType::Plane) return true;
    const auto delta = static_cast<const Plane &>(s).frame().xDir() * (.25*gap);
    return classifyPointOnFace(body,face,p+delta,tol) == PointLocation::Inside
        && classifyPointOnFace(body,face,p-delta,tol) == PointLocation::Inside;
}

static bool onIncidentVertex(const Body &body, FaceId face, VertexId v, const Vec3 &p, const Vec3 &q) {
    if (!v.valid()) return false;
    const auto &vertex=body.vertex(v);
    if (distance(p,vertex.point)>vertex.tolerance || distance(q,vertex.point)>vertex.tolerance) return false;
    for (auto loop : body.face(face).loops)
        for (auto fin : body.finCycle(loop))
            if (body.finStart(fin)==v) return true;
    return false;
}

// I supporti di due facce cucite possono attraversarsi nel tubo di
// tolleranza del loro spigolo. Non attribuire la tolleranza a tutto il
// contorno, né a spigoli vicini privi di una relazione topologica.
static bool onSharedBoundary(const Body &body, FaceId first, FaceId second,
                             const Vec3 &p, const Vec3 &q) {
    for (auto loop : body.face(first).loops)
        for (auto fin : body.finCycle(loop)) {
            const auto id=body.fin(fin).edge;
            const auto &edge=body.edge(id);
            const auto other=edge.forward==fin ? edge.backward : edge.forward;
            if (other.valid() && body.finFace(other)==second &&
                curveWithin(*edge.curve,p,edge.range,edge.tolerance) &&
                curveWithin(*edge.curve,q,edge.range,edge.tolerance)) return true;
            if (onIncidentVertex(body,second,body.finStart(fin),p,q)) return true;
        }
    return false;
}

static bool crossesTrim(const Body &body, EdgeId id, FaceId face) {
    const auto &edge=body.edge(id);
    const auto &surface = *body.face(face).surface;
    const double tol = std::max(linearResolution(), edge.tolerance);
    const auto hits = intersectCurveSurface(*edge.curve, edge.range, surface, tol);
    if (!hits.coincident.empty()) return false;
    const auto side = [&](double t) {
        const auto p = edge.curve->point(t);
        if (surface.type() == SurfaceType::Plane) {
            const auto &f = static_cast<const Plane &>(surface).frame();
            return dot(p - f.origin(), f.zDir());
        }
        if (surface.type() == SurfaceType::Cone) {
            const auto &c = static_cast<const ConicalSurface &>(surface);
            const auto v = p - c.frame().origin();
            const auto axis = c.frame().zDir();
            return (norm(cross(v,axis)) - c.referenceRadius()) * std::cos(c.semiAngle())
                   - dot(v,axis) * std::sin(c.semiAngle());
        }
        const auto &c = static_cast<const CylindricalSurface &>(surface);
        return norm(cross(p - c.frame().origin(), c.frame().zDir())) - c.radius();
    };
    return transverseHit(*edge.curve, edge.range, hits.parameters, tol, side, [&](const Vec3 &p) {
        return insideTrim(body,face,p,tol)
            && !onIncidentVertex(body,face,body.edgeStart(id),p,p)
            && !onIncidentVertex(body,face,body.edgeEnd(id),p,p);
    });
}

// L'inviluppo dei poli razionali a pesi positivi esclude pezze che non
// superano il piano. Sulle altre si provano sezioni esatte anche lontano
// dal centro del dominio. Il limite contiene il costo dei contatti estesi.
template<class Test>
static bool planePatchCrossing(const BSplineSurface &s, const Frame3 &plane, const Box &bounds, Test test) {
    const auto patches = s.cachedBezierPatches();
    // La sezione è sul dominio intero. Pezze sorelle e campate
    // allineate possono quindi riutilizzare lo stesso esito.
    std::set<double> checkedU{(s.uDomain().lo+s.uDomain().hi)*.5};
    std::set<double> checkedV{(s.vDomain().lo+s.vDomain().hi)*.5};
    int budget = 128;
    const auto visit = [&](const auto &self, const BSplineSurface &p, int depth) -> bool {
        cancellationPoint();
        if (budget <= 0 || !patchBox(p).overlaps(bounds)) return false;
        double lo = 0., hi = 0.;
        for (int i=0; i<p.uPoleCount(); ++i)
            for (int j=0; j<p.vPoleCount(); ++j) {
                const double h=dot(p.pole(i,j)-plane.origin(),plane.zDir());
                lo=std::min(lo,h);
                hi=std::max(hi,h);
            }
        if (lo >= -linearResolution() || hi <= linearResolution()) return false;
        --budget;
        const auto u=p.uDomain(), v=p.vDomain();
        // La radice può trovarsi sul confine di due sottodomini.
        const double um=(u.lo+u.hi)*.5, vm=(v.lo+v.hi)*.5;
        if ((checkedU.insert(um).second && test(s.uIso(um),s.vDomain())) ||
            (checkedV.insert(vm).second && test(s.vIso(vm),s.uDomain()))) return true;
        if (depth>=12 || budget<=0) return false;
        const auto halves=splitPatch(p,depth%2==0);
        return self(self,halves.first,depth+1) || self(self,halves.second,depth+1);
    };
    if (patches)
        for (const auto &p:*patches) {
            if (visit(visit,p,0)) return true;
            if (budget<=0) break;
        }
    return false;
}

// Per una coppia di pezze cerchiamo un cambio di lato su una linea UV
// della prima. Si accetta solo un punto comune interno ai due rifili.
// Un salto di ramo della proiezione non basta a dimostrare un incrocio.
static bool splinePatchCrossing(const Body &body, FaceId first, FaceId second,
                                const BSplineSurface &a, const BSplineSurface &b) {
    const double tol=linearResolution();
    const double fit=marchingFitTolerance();
    // Invertiamo le due coordinate sul piano tangente, senza cercare
    // il minimo globale a ogni passo. Una stima fuori dominio o singolare
    // non può diventare una prova. La conferma usa il supporto esatto.
    const auto bu=b.uDomain(), bv=b.vDomain();
    const double uc=(bu.lo+bu.hi)*.5, vc=(bv.lo+bv.hi)*.5;
    Vec3 center[4]{};
    b.evaluate(uc,vc,1,center);
    const auto axis=cross(center[2],center[1]);
    if (!(norm(axis)>0.)) return false;
    const auto n=axis/norm(axis);
    struct Sample { Vec3 p; double h; bool valid; };
    const auto sample=[&](const Vec2 &uv) {
        const auto p=a.point(uv.x(),uv.y());
        double u=uc,v=vc;
        Vec3 d[4]{};
        for (int step=0;step<10;++step) {
            if (step==0) std::copy_n(center,3,d);
            else b.evaluate(u,v,1,d);
            const auto r=p-d[0];
            const double det=dot(cross(d[2],d[1]),n);
            if (!(det>angularResolution()*norm(d[2])*norm(d[1]))) break;
            if (norm(cross(n,r))<=fit) return Sample{p,dot(n,r),true};
            const double un=bu.clamp(u+dot(cross(r,d[1]),n)/det);
            const double vn=bv.clamp(v+dot(cross(d[2],r),n)/det);
            if (un==u && vn==v) break;
            u=un;
            v=vn;
        }
        return Sample{};
    };
    const auto test=[&](Vec2 x, Vec2 y, Sample l, Sample r) {
        if (!l.valid || !r.valid ||
            !((l.h < -tol && r.h > tol) || (r.h < -tol && l.h > tol))) return false;
        for (int i=0;i<52;++i) {
            const auto m=(x+y)*.5;
            const auto t=sample(m);
            if (!t.valid) return false;
            // Uno scarto normale piccolo può ancora spostare la radice
            // oltre il rifilo se le pareti sono quasi tangenti. Restringi
            // anche la corda 3D fra i due campioni di segno opposto.
            if (norm(l.p-r.p)<=fit && std::abs(t.h)<=fit) {
                SurfaceProjection q;
                if (!projectPointWithin(b,t.p,tol,q)) return false;
                // Il punto su una pezza può risultare interno al dominio
                // dell'altra solo per effetto del residuo di proiezione.
                // Ciascun rifilo va interrogato sul proprio supporto.
                return insideTrim(body,first,t.p,tol) && insideTrim(body,second,q.point,tol)
                    && !onSharedBoundary(body,first,second,t.p,q.point);
            }
            if ((l.h<0.)==(t.h<0.)) { x=m; l=t; }
            else { y=m; r=t; }
        }
        return false;
    };
    // Valuta ogni nodo una volta per entrambe le direzioni. I quattro
    // angoli non appartengono ad alcuna sezione interna.
    constexpr int maxDegree=8;
    const auto u=a.uDomain(), v=a.vDomain();
    const int nu=std::clamp(a.uDegree(),2,maxDegree), nv=std::clamp(a.vDegree(),2,maxDegree);
    const auto uvAt=[&](int i,int j) {
        return Vec2(u.lo+u.length()*i/nu, v.lo+v.length()*j/nv);
    };
    Sample grid[maxDegree+1][maxDegree+1]{};
    for (int i=0;i<=nu;++i) {
        cancellationPoint();
        for (int j=0;j<=nv;++j)
            if ((i>0 && i<nu) || (j>0 && j<nv)) grid[i][j]=sample(uvAt(i,j));
    }
    for (int axis=0;axis<2;++axis) {
        const int ni=axis?nv:nu, nj=axis?nu:nv;
        for (int i=1;i<ni;++i) {
            Sample prev{};
            Vec2 last;
            for (int j=0;j<=nj;++j) {
                const auto uv=uvAt(axis?j:i,axis?i:j);
                const auto &curr=grid[axis?j:i][axis?i:j];
                if (curr.valid && std::abs(curr.h)<=tol) continue;
                if (prev.valid && test(last,uv,prev,curr)) return true;
                last=uv;
                prev=curr;
            }
        }
    }

    // Più poli mossi insieme spostano l'estremo fra i nodi. Raffina
    // il minimo interno più vicino allo zero, conservando il campione
    // di partenza per dimostrare un eventuale cambio di lato.
    Sample start{};
    Vec2 origin;
    for (int i=1;i<nu;++i)
        for (int j=1;j<nv;++j) {
            const auto &s=grid[i][j];
            if (!s.valid || std::abs(s.h)<=tol || (start.valid && std::abs(s.h)>=std::abs(start.h))) continue;
            const auto farther=[&](const Sample &t) {
                return !t.valid || (s.h>0. ? t.h>s.h+tol : t.h<s.h-tol);
            };
            if ((grid[i-1][j].valid || grid[i+1][j].valid) &&
                (grid[i][j-1].valid || grid[i][j+1].valid) &&
                farther(grid[i-1][j]) && farther(grid[i+1][j]) &&
                farther(grid[i][j-1]) && farther(grid[i][j+1])) {
                start=s;
                origin=uvAt(i,j);
            }
        }
    if (!start.valid) return false;
    auto best=start;
    auto at=origin;
    for (int step=0;step<12;++step) {
        cancellationPoint();
        const double scale=std::ldexp(1.,-step-1);
        for (const Vec2 delta : {Vec2(u.length()*scale/nu,0.),Vec2(0.,v.length()*scale/nv)}) {
            const auto base=at;
            for (const auto uv : {base-delta,base+delta}) {
                const auto t=sample(uv);
                if (!t.valid || !(start.h>0. ? t.h<best.h : t.h>best.h)) continue;
                if (start.h>0. ? t.h < -tol : t.h > tol) return test(origin,uv,start,t);
                best=t;
                at=uv;
            }
        }
    }
    return false;
}

// Gerarchie dei box delle pezze già in cache. Il costo della ricerca è
// limitato anche per offset con decine di migliaia di campate.
static bool splineCrossing(const Body &body, FaceId first, FaceId second) {
    if (first.index>second.index) std::swap(first,second);
    const auto &a=static_cast<const BSplineSurface &>(*body.face(first).surface);
    const auto &b=static_cast<const BSplineSurface &>(*body.face(second).surface);
    if (&a==&b) return false;
    const auto ta=a.cachedPatchTree(), tb=b.cachedPatchTree();
    const auto pa=a.cachedBezierPatches(), pb=b.cachedBezierPatches();
    if (!ta || !tb || ta->nodes.empty() || tb->nodes.empty() || !pa || !pb) return false;
    int budget=24;
    const auto visit=[&](const auto &self, int i,int j) -> bool {
        if (!budget) return false;
        cancellationPoint();
        const auto &x=ta->nodes[i], &y=tb->nodes[j];
        const Box bx{x.lo,x.hi}, by{y.lo,y.hi};
        if (!bx.overlaps(by)) return false;
        if (x.leaf<0 && (y.leaf>=0 || bx.diagonal()>=by.diagonal()))
            return self(self,x.first,j) || self(self,x.second,j);
        if (y.leaf<0) return self(self,i,y.first) || self(self,i,y.second);
        --budget;
        const auto &p=(*pa)[x.leaf], &q=(*pb)[y.leaf];
        return splinePatchCrossing(body,first,second,p,q) || splinePatchCrossing(body,second,first,q,p);
    };
    return visit(visit,0,0);
}

// Alcune interferenze cominciano e terminano su un bordo comune o
// rimangono interne alla pezza. Cerca un testimone su sezioni esatte.
// Una sezione non basta a escludere tutte le intersezioni.
static bool sectionCrossing(const Body &body, FaceId source, FaceId target, const Box &bounds) {
    const auto &s = *body.face(source).surface;
    const auto &plane = static_cast<const Plane &>(*body.face(target).surface);
    const auto n = plane.frame().zDir();
    const double tol = linearResolution();
    const auto test = [&](const CurvePtr<3> &curve, Interval span) {
        if (!curve || !(span.hi > span.lo)) return false;
        const auto roots = planeRoots<3>(*curve,span,n,dot(n,plane.frame().origin()),tol);
        const auto side = [&](double t) { return dot(n,curve->point(t)-plane.frame().origin()); };
        return transverseHit(*curve, span, roots.parameters, tol, side, [&](const Vec3 &p) {
            return insideTrim(body,target,p,tol) && insideTrim(body,source,p,tol)
                && !onSharedBoundary(body,source,target,p,p);
        });
    };
    if (s.type()==SurfaceType::Cone) {
        // Per una sezione circolare, il massimo scostamento dal piano
        // è sul meridiano della normale proiettata.
        const auto &c=static_cast<const ConicalSurface &>(s);
        const auto &f=c.frame();
        const auto u=std::atan2(dot(n,f.yDir()),dot(n,f.xDir()));
        Interval v{1e300,-1e300};
        for (auto l:body.face(source).loops)
            for (auto fi:body.finCycle(l)) {
                const auto &fin=body.fin(fi);
                const auto &e=body.edge(fin.edge);
                for (auto t : {e.range.lo,e.range.hi}) {
                    const auto h=fin.pcurve->point(t).y();
                    v.lo=std::min(v.lo,h);
                    v.hi=std::max(v.hi,h);
                }
            }
        return test(s.uIso(u),v) || test(s.uIso(u+kPi),v);
    }
    const auto u=s.uDomain(), v=s.vDomain();
    return test(s.uIso((u.lo+u.hi)*.5),v) || test(s.vIso((v.lo+v.hi)*.5),u)
        || planePatchCrossing(static_cast<const BSplineSurface &>(s),plane.frame(),bounds,test);
}

// Il box generale di una conica comprende l'intera sfera del semiasse
// maggiore. Per il controllo delle interferenze servono solo gli estremi
// del tratto e i massimi e minimi di x cos(t) + y sin(t) lungo i tre assi.
static Box crossingEdgeBox(const Edge &edge) {
    const auto &curve = *edge.curve;
    const auto range = edge.range;
    Vec3 center, x, y;
    if (curve.type() == CurveType::Circle) {
        const auto &c = static_cast<const Circle<3> &>(curve);
        center = c.center();
        x = c.radius() * c.xAxis();
        y = c.radius() * c.yAxis();
    } else if (curve.type() == CurveType::Ellipse) {
        const auto &e = static_cast<const Ellipse<3> &>(curve);
        center = e.center();
        x = e.xRadius() * e.xAxis();
        y = e.yRadius() * e.yAxis();
    } else {
        return curveBox(curve, range);
    }
    if (!range.isFinite() || range.hi < range.lo) return curveBox(curve, range);
    Box result;
    result.add(curve.point(range.lo));
    result.add(curve.point(range.hi));
    const auto contains = [&](double angle) {
        // Per parametri grandi evita una riduzione di periodo imprecisa.
        if (range.length() >= kTwoPi || std::abs(range.lo) > 16 * kTwoPi) return true;
        constexpr double guard = 1024 * kMachineEpsilon;
        const double n = std::ceil((range.lo - angle - guard) / kTwoPi);
        return angle + n * kTwoPi <= range.hi + guard;
    };
    for (int i = 0; i < 3; ++i) {
        const double t = std::atan2(y[i], x[i]), radius = std::hypot(x[i], y[i]);
        if (contains(t)) result.hi[i] = std::max(result.hi[i], center[i] + radius);
        if (contains(t + kPi)) result.lo[i] = std::min(result.lo[i], center[i] - radius);
    }
    return result.padded(512 * kMachineEpsilon * std::max({1., norm(center), norm(x), norm(y)}));
}

// Sul piano e sul cilindro una coordinata raggiunge il suo estremo
// anche al bordo (sul cilindro si segue la generatrice). Sulle altre
// superfici serve il box del supporto rifilato.
static Box crossingFaceBox(const Body &body, FaceId id) {
    const auto &face = body.face(id);
    Box box;
    double gap = 0.;
    for (auto loop : face.loops) {
        const auto v = body.loop(loop).isolatedVertex;
        if (v.valid()) box.add(body.vertex(v).point);
        for (auto fin : body.finCycle(loop)) {
            const auto &f = body.fin(fin);
            const auto &edge = body.edge(f.edge);
            box.add(crossingEdgeBox(edge));
            gap = std::max({gap, edge.tolerance, f.pcurveTolerance});
        }
    }
    return box.padded(gap);
}

std::vector<CheckIssue> checkFaceCrossings(const Body &body) {
    // Scansione dei box ordinati lungo X. Una coppia viene esaminata
    // solo all'ingresso del secondo elemento nella fascia attiva.
    // Mantieni box e ordine originali per la scansione e le sezioni.
    // Il secondo box serve solo a escludere coppie certamente disgiunte.
    struct Item { Box box; FaceId face; EdgeId edge; Box tight; };
    std::vector<Item> items;
    for (auto f : body.faces()) {
        const auto &sf = body.face(f).surface;
        if (!sf || (sf->type() != SurfaceType::Plane && sf->type() != SurfaceType::Cylinder &&
                    sf->type() != SurfaceType::Cone && sf->type() != SurfaceType::BSpline)) continue;
        bool ready = true;
        for (auto l : body.face(f).loops)
            for (auto fin : body.finCycle(l))
                if (!body.fin(fin).pcurve || !body.edge(body.fin(fin).edge).curve) ready = false;
        if (ready) {
            const Box box = faceBox(body,f);
            const auto type = sf->type();
            const auto tight = type == SurfaceType::Plane || type == SurfaceType::Cylinder ? crossingFaceBox(body,f) : box;
            items.push_back({box, f, {}, tight});
        }
    }
    for (auto e : body.edges()) {
        const auto &edge = body.edge(e);
        if (!edge.curve) continue;
        const auto kind = edge.curve->type();
        if (kind == CurveType::Line || kind == CurveType::Circle || kind == CurveType::Ellipse || kind == CurveType::BSpline) {
            const auto box = curveBox(*edge.curve,edge.range);
            const auto tight = kind == CurveType::Circle || kind == CurveType::Ellipse ? crossingEdgeBox(edge) : box;
            items.push_back({box, {}, e, tight});
        }
    }
    std::stable_sort(items.begin(),items.end(),[](const Item &a,const Item &b) {
        return a.box.lo.x() < b.box.lo.x();
    });
    const auto check = [&](const Item *at, const Item &item) -> std::optional<CheckIssue> {
        if (at->face.valid() && item.face.valid()) {
            auto source=item.face, target=at->face;
            if (body.face(source).surface->type()==SurfaceType::Plane) std::swap(source,target);
            const auto kind=body.face(source).surface->type();
            const auto other=body.face(target).surface->type();
            if ((other==SurfaceType::Plane && (kind==SurfaceType::Cone || kind==SurfaceType::BSpline)
                 && sectionCrossing(body,source,target,target==at->face ? at->box : item.box)) ||
                (other==SurfaceType::BSpline && kind==SurfaceType::BSpline && splineCrossing(body,source,target)))
                return {{CheckCode::FaceCrossing, "interferenza fra le facce " + std::to_string(source.index)
                         + " e " + std::to_string(target.index)}};
            return {};
        }
        const auto e = item.edge.valid() ? item.edge : at->edge;
        const auto f = item.face.valid() ? item.face : at->face;
        if (crossesTrim(body, e, f))
            return {{CheckCode::FaceCrossing, "lo spigolo " + std::to_string(e.index)
                     + " attraversa la faccia " + std::to_string(f.index)}};
        return {};
    };
    // La scansione conserva l'ordine delle coppie. Distribuire solo i
    // controlli geometrici, limitando la memoria anche per box sovrapposti.
    constexpr std::size_t batch = 1024;
    struct Pair { const Item *at, *item; };
    std::vector<Pair> pairs;
    const auto flush = [&]() -> std::optional<CheckIssue> {
        std::vector<std::optional<CheckIssue>> issues(pairs.size());
        std::vector<std::exception_ptr> errors(pairs.size());
        parallelFor(pairs.size(), pairs.size() < 32 ? 1u : threadCount(0), [&](std::size_t i) {
            try { issues[i] = check(pairs[i].at, *pairs[i].item); }
            catch (const OperationCancelled &) { throw; }
            catch (...) { errors[i] = std::current_exception(); }
        }, detail::RebuildScope::reserved());
        pairs.clear();
        for (std::size_t i = 0; i < issues.size(); ++i) {
            if (errors[i]) std::rethrow_exception(errors[i]);
            if (issues[i]) return issues[i];
        }
        return {};
    };
    std::vector<const Item *> active;
    for (const auto &item : items) {
        cancellationPoint();
        active.erase(std::remove_if(active.begin(),active.end(),[&](const Item *at) {
            return at->box.hi.x() < item.box.lo.x();
        }),active.end());
        for (const auto *at : active) {
            if (!at->face.valid() && !item.face.valid()) continue;
            if (!item.box.overlaps(at->box) || !item.tight.overlaps(at->tight)) continue;
            if (at->face.valid() != item.face.valid()) {
                const auto f = item.face.valid() ? item.face : at->face;
                if (body.face(f).surface->type() == SurfaceType::BSpline) continue;
                const auto &edge = body.edge(item.edge.valid() ? item.edge : at->edge);
                if ((edge.forward.valid() && body.finFace(edge.forward) == f)
                    || (edge.backward.valid() && body.finFace(edge.backward) == f)) continue;
            }
            pairs.push_back({at, &item});
            if (pairs.size() == batch)
                if (auto issue = flush()) return {*issue};
        }
        active.push_back(&item);
    }
    if (auto issue = flush()) return {*issue};
    return {};
}

static std::vector<CheckIssue> checkBodyImpl(const Body &body, const CheckOptions &options,
                                             const detail::PCurveChecks *checks) {
    std::vector<CheckIssue> issues;
    Report report(issues);
    checkTopology(body, report);
    if (!issues.empty()) return issues;  // i controlli successivi presuppongono una topologia sana
    checkTolerances(body, report);
    if (!issues.empty()) return issues;  // non usare budget numericamente invalidi
    checkEuler(body, report);
    if (options.geometry) checkGeometry(body, report, checks);
    if (options.geometry && options.loopCrossings && issues.empty()) checkLoopCrossings(body, report);
    if (options.geometry && options.faceCrossings && issues.empty()) return checkFaceCrossings(body);
    return issues;
}

std::vector<CheckIssue> checkBody(const Body &body, const CheckOptions &options) {
    return checkBodyImpl(body, options, nullptr);
}

std::vector<CheckIssue> detail::PCurveChecks::check(const Body &body, const CheckOptions &options) const {
    return checkBodyImpl(body, options, fits_.empty() ? nullptr : this);
}

std::string describe(CheckCode code) {
    switch (code) {
    case CheckCode::BadReference: return "riferimento non valido";
    case CheckCode::BrokenLoop: return "loop rotto";
    case CheckCode::BadEdge: return "edge incoerente";
    case CheckCode::BadOwnership: return "appartenenza incoerente";
    case CheckCode::DanglingVertex: return "vertice non usato";
    case CheckCode::EulerViolation: return "formula di Eulero violata";
    case CheckCode::MissingGeometry: return "geometria mancante";
    case CheckCode::BadRange: return "range dell'edge non valido";
    case CheckCode::VertexOffEdge: return "vertice lontano dalla curva";
    case CheckCode::EdgeOffFace: return "edge lontano dalla superficie";
    case CheckCode::LoopOrientation: return "orientamento dei loop";
    case CheckCode::PCurveOffEdge: return "SP-curve lontana dall'edge";
    case CheckCode::InvalidTolerance: return "tolleranza locale non valida";
    case CheckCode::FaceCrossing: return "attraversamento tra facce";
    case CheckCode::LoopsCross: return "loop della faccia che si incrociano";
    case CheckCode::LoopCrossingUnresolved: return "contatti fra loop non verificabili";
    }
    return "?";
}

}

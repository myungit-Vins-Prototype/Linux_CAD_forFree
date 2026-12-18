#include "fk_blend_crossing.h"
#include "fk_blend_surface.h"
#include "fk_boolean.h"
#include "fk_classify.h"
#include "fk_history_tools.h"
#include "fk_sew.h"
#include "fk_surface_algo.h"
#include <set>
#include "fk_stored_surface.h"
#include "fk_nurbs_join.h"

#include "fk_bspline.h"
#include "fk_cancel.h"
#include "fk_curve_projection.h"
#include "fk_curve_algo.h"
#include "fk_extrude.h"
#include "fk_intersect.h"
#include <algorithm>

namespace ForgeCad::Kernel {
namespace {
using Section = BSplineCurve<2>;

// Inserimento esatto del nodo prima di separare i due domini. Lasciare
// l'intera base sul supporto renderebbe ambigua la proiezione al taglio.
std::pair<Section, Section> splitSection(const Section &s, double t) {
    const int d = s.degree();
    const auto c = s.multiplicity(t) == d ? s : s.insertKnot(t, d - s.multiplicity(t));
    const auto &k = c.knots();
    int n = c.findSpan(t) - d;
    auto first = std::vector<double>(k.begin(), k.begin() + n + d + 1);
    first.push_back(t);
    std::vector<double> last{t};
    last.insert(last.end(), k.begin() + n + 1, k.end());
    const auto &w = c.weights();
    const auto &p = c.poles();
    return {Section(d, first, {p.begin(), p.begin() + n + 1}, w.empty() ? w : std::vector<double>(w.begin(), w.begin() + n + 1)),
            Section(d, last, {p.begin() + n, p.end()}, w.empty() ? w : std::vector<double>(w.begin() + n, w.end()))};
}

// Ogni tratto è iniettivo se i poli avanzano lungo la corda.
// Suddividere anche all'interno di una singola campata cubica.
void monotoneParts(const Section &c, std::vector<Section> &parts, int depth = 0) {
    cancellationPoint();
    if (depth > 18 || parts.size() >= 256) throw std::domain_error("Tra facce: profilo troppo complesso o singolare.");
    const auto &p = c.poles();
    const auto axis = p.back() - p.front();
    bool ordered = norm(axis) > linearResolution();
    for (size_t i = 1; i < p.size(); ++i) ordered &= dot(p[i] - p[i - 1], axis) >= 0.;
    if (ordered) {
        parts.push_back(c);
        return;
    }
    auto halves = splitSection(c, .5 * (c.domain().lo + c.domain().hi));
    monotoneParts(halves.first, parts, depth + 1);
    monotoneParts(halves.second, parts, depth + 1);
}

std::vector<Interval> profileCrossings(const Section &curve) {
    std::vector<Section> parts;
    for (const auto &span : curve.bezierSegments()) monotoneParts(span, parts);
    const double tol = linearResolution();
    std::vector<Interval> cuts;
    for (size_t j = 1; j < parts.size(); ++j)
        for (size_t i = 0; i < j; ++i) {
            cancellationPoint();
            const auto &l = parts[i], &r = parts[j];
            const auto hits = intersectCurves(l, l.domain(), r, r.domain(), tol, true);
            if (hits.overlap) throw std::domain_error("Tra facce: rami coincidenti senza un angolo di raccordo.");
            for (const auto &hit : hits.points) {
                if (j == i + 1 && distance(hit.point, l.point(l.domain().hi)) <= tol) continue;
                if (norm(curve.derivative(hit.s)) <= 0. || norm(curve.derivative(hit.t)) <= 0.)
                    throw std::domain_error("Tra facce: profilo singolare al taglio.");
                if (std::any_of(cuts.begin(), cuts.end(), [&](Interval cut) {
                        return std::abs(hit.s - cut.lo) * norm(curve.derivative(hit.s)) <= tol &&
                               std::abs(hit.t - cut.hi) * norm(curve.derivative(hit.t)) <= tol;
                    }))
                    continue;
                if (!(hit.s > curve.domain().lo && hit.t < curve.domain().hi && hit.s < hit.t) ||
                    distance(curve.point(hit.s), curve.point(hit.t)) > tol ||
                    std::abs(cross(normalized(curve.derivative(hit.s)), normalized(curve.derivative(hit.t)))) < 1.e-8)
                    throw std::domain_error("Tra facce: servono autoincroci trasversali interni.");
                cuts.push_back({hit.s, hit.t});
            }
        }
    if (cuts.empty()) throw std::domain_error("Tra facce: nessun autoincrocio sul profilo selezionato.");
    std::sort(cuts.begin(), cuts.end(), [](Interval a, Interval b) { return a.lo < b.lo; });
    for (size_t i = 1; i < cuts.size(); ++i)
        if (cuts[i - 1].hi >= cuts[i].lo || distance(curve.point(cuts[i - 1].hi), curve.point(cuts[i].lo)) <= tol)
            throw std::domain_error("Tra facce: cappi intrecciati o annidati, separare prima i rami.");
    return cuts;
}

Body blendSelfCrossing(const Body &body, FaceId id, const Vec3 &a, const Vec3 &b, double radius, BodyHistory *history) {
    const auto &face = body.face(id);
    const auto *ext = dynamic_cast<const ExtrusionSurface *>(face.surface.get());
    const auto unsupported = []() {
        throw std::domain_error("Tra facce: seleziona i due rami esterni di una lamina estrusa da una spline piana aperta.");
    };
    if (!ext || body.faces().size() != 1 || face.loops.size() != 1 || ext->isUPeriodic()) unsupported();
    const auto fins = body.loopFins(face.loops.front());
    if (fins.size() != 4) unsupported();
    double lo = 1e300, hi = -1e300;
    const auto u = ext->uDomain();
    int along = 0;
    for (auto f : fins) {
        const auto &fin = body.fin(f);
        const auto range = body.edge(fin.edge).range;
        if (!fin.pcurve || fin.pcurve->type() != CurveType::Line) unsupported();
        auto x = fin.pcurve->point(range.lo), y = fin.pcurve->point(range.hi);
        if (x.y() == y.y()) {
            if (std::min(x.x(), y.x()) != u.lo || std::max(x.x(), y.x()) != u.hi) unsupported();
            lo = std::min(lo, x.y());
            hi = std::max(hi, x.y());
            ++along;
        } else if (x.x() != y.x())
            unsupported();
    }
    if (along != 2 || hi - lo <= linearResolution()) unsupported();
    const auto origin = ext->point(u.lo, lo);
    const Frame3 frame(origin, ext->direction(), ext->point(u.hi, lo) - origin);
    const auto base = ext->vIso(lo);
    const auto roots = planeRoots(*base, u, frame.zDir(), dot(frame.zDir(), origin), linearResolution());
    if (roots.coincident.empty()) unsupported();
    double covered = u.lo;
    for (auto span : roots.coincident) {
        if (span.lo > covered) unsupported();
        covered = std::max(covered, span.hi);
    }
    if (covered < u.hi) unsupported();
    const auto projected = projectCurveAffine(base, u, frame);
    auto c = dynamic_cast<const Section *>(projected.get());
    if (!c || !c->isClamped() || c->domain().lo != u.lo || c->domain().hi != u.hi) unsupported();
    const auto cuts = profileCrossings(*c);
    auto outside = [&](const Vec3 &p) {
        auto v = frame.toLocal(p);
        auto q = projectPoint(*c, Vec2(v.x(), v.y()), u);
        if (q.distance > std::max(linearResolution(), 1.e-3 * arcLength(*c, u)) || v.z() <= linearResolution() ||
            v.z() >= hi - lo - linearResolution() || !(q.parameter > u.lo && q.parameter < u.hi) ||
            (q.parameter >= cuts.front().lo && q.parameter <= cuts.back().hi))
            unsupported();
        for (const auto &cut : cuts)
            if (distance(q.point, c->point(cut.lo)) <= linearResolution()) unsupported();
        return q.parameter < cuts.front().lo;
    };
    if (outside(a) == outside(b)) unsupported();
    // I due clic estremi individuano tutti i cappi separati. Raccorda
    // insieme le giunzioni, anche quando due raggi competono sullo stesso tratto.
    ProfileLoop chain;
    Section tail = *c;
    for (const auto &cut : cuts) {
        cancellationPoint();
        auto split = splitSection(tail, cut.lo);
        chain.segments.push_back({std::make_shared<Section>(split.first), split.first.domain()});
        tail = splitSection(split.second, cut.hi).second;
    }
    chain.segments.push_back({std::make_shared<Section>(tail), tail.domain()});
    auto joined = makeSheetExtrusion(frame, {chain}, hi - lo);
    std::vector<EdgeId> seam;
    for (auto e : joined.edges())
        if (!joined.isLaminar(e)) seam.push_back(e);
    if (seam.size() != cuts.size()) unsupported();
    BodyHistory fillet;
    auto result = blendSurfaceChains(joined, seam, radius, false, nullptr, &fillet, nullptr, false);
    if (result.faces().size() != 2 * cuts.size() + 1 || result.shells().size() != 1)
        throw std::domain_error("Tra facce: raccordo incompleto sul profilo.");
    if (history) {
        auto source = makeHistory({&body}, joined);
        for (auto f : joined.faces())
            source.declareOrigins(EntityKind::Face, f.index, {{0, EntityKind::Face, id.index, HistoryRelation::Modified}});
        for (auto edge : seam)
            source.declareOrigins(EntityKind::Edge, edge.index, {{0, EntityKind::Face, id.index, HistoryRelation::Generated}});
        *history = detail::transportHistory(fillet, {&source});
    }
    return result;
}
struct SelectedSheet {
    Body body;
    BodyHistory history;
    bool cut = false;
};

struct Strip {
    SurfacePtr carrier;
    Frame3 frame;
    Interval x, y;
    std::vector<FaceId> faces;
    bool overlap = false;
};

// Una fascia rettangolare può avere i lati frazionati dalla cucitura.
// Escludi fori, contorni a gradino e supporti solo approssimativamente piani.
bool stripBounds(const Body &body, FaceId f, const Frame3 &frame, Interval &x, Interval &y) {
    const auto &face = body.face(f);
    if (face.loops.size() != 1 || face.surface->type() != SurfaceType::Plane) return false;
    const double tol = linearResolution();
    const auto fins = body.loopFins(face.loops.front());
    x = y = {1.e300, -1.e300};
    for (auto fin : fins) {
        if (body.edge(body.fin(fin).edge).curve->type() != CurveType::Line) return false;
        auto p = frame.toLocal(body.finPoint(fin, 0.));
        if (std::abs(p.z()) > tol) return false;
        x.lo = std::min(x.lo, p.x());
        x.hi = std::max(x.hi, p.x());
        y.lo = std::min(y.lo, p.y());
        y.hi = std::max(y.hi, p.y());
    }
    if (x.length() <= tol || y.length() <= tol) return false;
    double perimeter = 0;
    for (auto fin : fins) {
        auto a = frame.toLocal(body.finPoint(fin, 0.)), b = frame.toLocal(body.finPoint(fin, 1.));
        auto onSide = [&](double u, double v, Interval bounds) {
            return (std::abs(u - bounds.lo) <= tol && std::abs(v - bounds.lo) <= tol) ||
                   (std::abs(u - bounds.hi) <= tol && std::abs(v - bounds.hi) <= tol);
        };
        if (!onSide(a.x(), b.x(), x) && !onSide(a.y(), b.y(), y)) return false;
        perimeter += distance(a, b);
    }
    return std::abs(perimeter - 2. * (x.length() + y.length())) <= tol;
}

Strip alignedStrip(const Body &body, FaceId f, const Vec3 &axis) {
    Strip strip;
    const auto &plane = static_cast<const Plane &>(*body.face(f).surface).frame();
    strip.frame = Frame3(plane.origin(), plane.zDir(), cross(axis, plane.zDir()));
    if (!stripBounds(body, f, strip.frame, strip.x, strip.y)) return strip;
    strip.faces.push_back(f);
    const double tol = linearResolution();
    const auto &shell = body.shell(body.face(f).shell);
    std::set<int> included{f.index};
    for (size_t i = 0; i < strip.faces.size(); ++i) {
        cancellationPoint();
        for (auto other : shell.faces) {
            if (included.count(other.index)) continue;
            Interval x, y;
            if (!stripBounds(body, other, strip.frame, x, y)) continue;
            const double common = std::min(x.hi, strip.x.hi) - std::max(x.lo, strip.x.lo);
            if (common < -tol) continue;
            if (std::abs(y.lo - strip.y.lo) > tol || std::abs(y.hi - strip.y.hi) > tol) {
                if (common > tol && std::min(y.hi, strip.y.hi) - std::max(y.lo, strip.y.lo) > tol)
                    throw std::domain_error("Tra facce: sovrapposizione parziale con estremi sfalsati.");
                continue;
            }
            strip.overlap |= common > tol;
            included.insert(other.index);
            strip.faces.push_back(other);
            strip.x.lo = std::min(strip.x.lo, x.lo);
            strip.x.hi = std::max(strip.x.hi, x.hi);
        }
    }
    return strip;
}

// Bordo in coordinate parametriche del supporto. La divisione di un
// lato in più edge (cucitura) non modifica il rettangolo coperto.
bool parameterBox(const Body &body, FaceId f, Interval &u, Interval &v) {
    const auto &face = body.face(f);
    if (face.loops.size() != 1 || face.surface->isUPeriodic() || face.surface->isVPeriodic()) return false;
    const auto fins = body.loopFins(face.loops.front());
    std::vector<std::pair<Vec2, Vec2>> sides;
    u = v = {1.e300, -1.e300};
    for (auto id : fins) {
        const auto &fin = body.fin(id);
        const auto &edge = body.edge(fin.edge);
        if (!fin.pcurve) return false;
        Vec2 p = fin.pcurve->point(edge.range.lo), q = fin.pcurve->point(edge.range.hi);
        if (fin.pcurve->type() != CurveType::Line) {
            const auto *curve = dynamic_cast<const Section *>(fin.pcurve.get());
            if (!curve || curve->degree() != 1 || curve->poleCount() != 2) return false;
        }
        for (const auto &pt : {p, q}) {
            u.lo = std::min(u.lo, pt.x());
            u.hi = std::max(u.hi, pt.x());
            v.lo = std::min(v.lo, pt.y());
            v.hi = std::max(v.hi, pt.y());
        }
        sides.emplace_back(p, q);
    }
    const auto tol = 128 * kMachineEpsilon * std::max({1., std::abs(u.lo), std::abs(u.hi), std::abs(v.lo), std::abs(v.hi)});
    if (u.length() <= tol || v.length() <= tol) return false;
    double lengths[4] = {};
    for (auto [p, q] : sides) {
        auto at = [&](int dim, double value) { return std::abs(p[dim] - value) <= tol && std::abs(q[dim] - value) <= tol; };
        if (at(0, u.lo))
            lengths[0] += std::abs(p.y() - q.y());
        else if (at(0, u.hi))
            lengths[1] += std::abs(p.y() - q.y());
        else if (at(1, v.lo))
            lengths[2] += std::abs(p.x() - q.x());
        else if (at(1, v.hi))
            lengths[3] += std::abs(p.x() - q.x());
        else
            return false;
    }
    for (int i = 0; i < 4; i++)
        if (std::abs(lengths[i] - (i < 2 ? v : u).length()) > tol) return false;
    return true;
}

Strip curvedStrip(const Body &body, FaceId f) {
    Strip strip;
    const auto &face = body.face(f);
    const auto *base = dynamic_cast<const BSplineSurface *>(face.surface.get());
    if (!base || !parameterBox(body, f, strip.x, strip.y)) return strip;
    strip.carrier = face.surface;
    strip.faces.push_back(f);
    std::set<int> seen{f.index};
    for (size_t i = 0; i < strip.faces.size(); ++i) {
        cancellationPoint();
        for (auto g : body.shell(face.shell).faces) {
            if (seen.count(g.index)) continue;
            const auto *patch = dynamic_cast<const BSplineSurface *>(body.face(g).surface.get());
            if (!patch || (base != patch && !sameStoredSpline(*base, *patch))) continue;
            Interval x, y;
            if (!parameterBox(body, g, x, y)) continue;
            const auto common = [](Interval a, Interval b) { return std::min(a.hi, b.hi) - std::max(a.lo, b.lo); };
            double dx = common(strip.x, x), dy = common(strip.y, y);
            if (dx < 0 || dy < 0 || (dx == 0 && dy == 0)) continue;
            const auto covers = [](Interval a, Interval b) { return a.lo <= b.lo && a.hi >= b.hi; };
            // L'unione deve essere esattamente rettangolare: niente riempimento di lacune.
            if (!((covers(strip.x, x) && covers(strip.y, y)) || (covers(x, strip.x) && covers(y, strip.y)) ||
                  (x.lo == strip.x.lo && x.hi == strip.x.hi) || (y.lo == strip.y.lo && y.hi == strip.y.hi))) {
                if (dx > 0 && dy > 0) throw std::domain_error("Tra facce: sovrapposizione curva con contorno a gradino.");
                continue;
            }
            strip.overlap |= dx > 0 && dy > 0;
            strip.x = {std::min(strip.x.lo, x.lo), std::max(strip.x.hi, x.hi)};
            strip.y = {std::min(strip.y.lo, y.lo), std::max(strip.y.hi, y.hi)};
            strip.faces.push_back(g);
            seen.insert(g.index);
        }
    }
    if (strip.faces.size() != 1) return strip;
    auto full = [](const BSplineSurface &s, Interval u, Interval v) {
        return u.lo == s.uDomain().lo && u.hi == s.uDomain().hi && v.lo == s.vDomain().lo && v.hi == s.vDomain().hi;
    };
    if (!full(*base, strip.x, strip.y)) return strip;
    // Le due carte devono condividere proprio il bordo certificato G1.
    Strip candidate = strip;
    for (auto id : body.loopFins(face.loops.front())) {
        auto e = body.fin(id).edge;
        if (body.isLaminar(e)) continue;
        const auto &edge = body.edge(e);
        auto opposite = edge.forward == id ? edge.backward : edge.forward;
        auto g = body.finFace(opposite);
        if (g == f) continue;
        const auto &other = body.face(g);
        const auto *patch = dynamic_cast<const BSplineSurface *>(other.surface.get());
        Interval u, v;
        if (!patch || !parameterBox(body, g, u, v) || !full(*patch, u, v)) continue;
        auto joined = detail::joinTangentNurbs(*base, *patch);
        if (!joined || (face.sense != joined->reverseNormalA) != (other.sense != joined->reverseNormalB)) continue;
        auto boundary = [&](FinId fin, int axis, double value) {
            const auto &curve = body.fin(fin).pcurve;
            const double tol = 128 * kMachineEpsilon * std::max(1., std::abs(value));
            return std::abs(curve->point(edge.range.lo)[axis] - value) <= tol &&
                   std::abs(curve->point(edge.range.hi)[axis] - value) <= tol;
        };
        if (!boundary(id, joined->boundaryAxisA, joined->boundaryA) ||
            !boundary(opposite, joined->boundaryAxisB, joined->boundaryB))
            continue;
        if (candidate.faces.size() > 1) return strip;
        candidate.faces.push_back(g);
        candidate.carrier = joined->surface;
        candidate.x = joined->surface->uDomain();
        candidate.y = joined->surface->vDomain();
    }
    return candidate;
}
Body splineRectangle(const SurfacePtr &surface, Interval u, Interval v) {
    std::vector<Vec3> vertices{surface->point(u.lo, v.lo), surface->point(u.hi, v.lo), surface->point(u.hi, v.hi),
                               surface->point(u.lo, v.hi)};
    std::vector<Body::BuildEdge> edges{{0, 1, surface->vIso(v.lo), u},
                                       {1, 2, surface->uIso(u.hi), v},
                                       {3, 2, surface->vIso(v.hi), u},
                                       {0, 3, surface->uIso(u.lo), v}};
    auto horizontal = [](double t) { return std::make_shared<Line<2>>(Vec2(0, t), Vec2(1, 0)); };
    auto vertical = [](double t) { return std::make_shared<Line<2>>(Vec2(t, 0), Vec2(0, 1)); };
    return Body::buildSheet(
        vertices, edges,
        {{surface,
          true,
          {{{0, true, horizontal(v.lo)}, {1, true, vertical(u.hi)}, {2, false, horizontal(v.hi)}, {3, false, vertical(u.lo)}}}}});
}

SelectedSheet rebuildStrip(const Body &body, const Strip &strip) {
    SelectedSheet result;
    if (strip.carrier)
        result.body = splineRectangle(strip.carrier, strip.x, strip.y);
    else {
        Frame3 frame(strip.frame.toGlobal({strip.x.lo, strip.y.lo, 0}), strip.frame.yDir(), strip.frame.xDir());
        ProfileLoop chain;
        chain.segments = {{std::make_shared<Line<2>>(Vec2(0, 0), Vec2(1, 0)), {0, strip.x.length()}}};

        result.body = makeSheetExtrusion(frame, {chain}, strip.y.length());
    }
    std::vector<HistoryLink> origins;
    for (auto f : strip.faces) origins.push_back({0, EntityKind::Face, f.index, HistoryRelation::Modified});
    result.history = detail::generatedFaces(body, result.body, origins);
    return result;
}

SelectedSheet keepRegion(const SelectedSheet &target, const SelectedSheet &tool, FaceId face, const Vec3 &point) {
    BooleanOptions options;
    options.unifySameDomain = false;
    std::vector<BodyHistory> histories;
    auto pieces = splitSheet(target.body, tool.body, options, &histories);
    // Giunzione a T: un lembo termina già sul supporto dell'altro.
    // Conserva l'originale, verificando il bordo comune dopo la cucitura.
    if (pieces.size() == 1) {
        for (int f : target.history.descendants(EntityKind::Face, 0, face.index))
            if (classifyPointOnFace(target.body, FaceId(f), point, options.tolerance) == PointLocation::Inside) return target;
        throw std::domain_error("Tra facce: scegli un punto interno al lembo da tenere.");
    }
    SelectedSheet selected;
    bool found = false;
    for (size_t i = 0; i < pieces.size(); ++i) {
        auto h = detail::transportHistory(histories.at(i), {&target.history, &tool.history});
        for (int f : h.descendants(EntityKind::Face, 0, face.index)) {
            const auto where = classifyPointOnFace(pieces[i], FaceId(f), point, options.tolerance);
            if (where == PointLocation::Outside) continue;
            if (found || where == PointLocation::Boundary)
                throw std::domain_error("Tra facce: clicca lontano dal bordo e dall'incrocio.");
            found = true;
            selected = {std::move(pieces[i]), std::move(h), true};
            break;
        }
    }
    if (!found) throw std::domain_error("Tra facce: seleziona un punto interno alla porzione da conservare.");
    return selected;
}
Body blendDistinctSheets(const Body &body, FaceId a, const Vec3 &keepA, FaceId b, const Vec3 &keepB, double radius,
                         BodyHistory *history) {
    if (history) *history = {};
    const bool folded = body.face(a).shell == body.face(b).shell;
    SelectedSheet first, second, bridge;
    const auto &firstFaces = body.shell(body.face(a).shell).faces;
    if (folded) {
        // Isola i due lembi senza tagliare le facce che li collegano.
        std::vector<FaceId> middle;
        for (auto f : firstFaces)
            if (f != a && f != b) middle.push_back(f);
        if (middle.empty()) throw std::domain_error("Tra facce: scegli due lembi non adiacenti.");
        first.body = facesAsSheet(body, {a}, &first.history);
        second.body = facesAsSheet(body, {b}, &second.history);
        bridge.body = facesAsSheet(body, middle, &bridge.history);
    } else {
        first.body = facesAsSheet(body, firstFaces, &first.history);
        second.body = facesAsSheet(body, body.shell(body.face(b).shell).faces, &second.history);
    }
    // Proietta il clic sul supporto originale prima di classificare nei domini rifilati.
    auto left = keepRegion(first, second, a, projectPoint(*body.face(a).surface, keepA).point);
    auto right = keepRegion(second, first, b, projectPoint(*body.face(b).surface, keepB).point);
    if (!left.cut && !right.cut) throw std::domain_error("Tra facce: l'incrocio non separa nessuna delle due facce.");
    if (!folded)
        for (auto f : body.faces()) {
            if (f == a || f == b) continue;
            const auto shell = body.face(f).shell;
            if ((shell == body.face(a).shell && left.history.deleted(EntityKind::Face, 0, f.index)) ||
                (shell == body.face(b).shell && right.history.deleted(EntityKind::Face, 0, f.index)))
                throw std::domain_error("Tra facce: il rifilo eliminerebbe una faccia non selezionata.");
        }
    BodyHistory sewing;
    std::vector<const Body *> parts{&left.body, &right.body};
    std::vector<const BodyHistory *> histories{&left.history, &right.history};
    // Confronta le adiacenze per facce di origine, inclusi i bordi multipli fra la stessa coppia.
    std::multiset<std::pair<int, int>> links;
    if (folded) {
        parts.push_back(&bridge.body);
        histories.push_back(&bridge.history);
        for (auto e : body.edges()) {
            if (body.isLaminar(e)) continue;
            const auto &edge = body.edge(e);
            auto x = body.finFace(edge.forward), y = body.finFace(edge.backward);
            if (body.face(x).shell != body.face(a).shell) continue;
            if ((x == a && y == b) || (x == b && y == a)) throw std::domain_error("Tra facce: usa il bordo condiviso.");
            links.insert(std::minmax(x.index, y.index));
        }
    }
    auto joined = sewSheets(parts, linearResolution(), false, &sewing).body;
    auto source = detail::transportHistory(sewing, histories);
    std::vector<EdgeId> seam;
    for (auto e : joined.edges()) {
        if (joined.isLaminar(e)) continue;
        const auto &edge = joined.edge(e);
        auto x = joined.finFace(edge.forward), y = joined.finFace(edge.backward);
        const auto &ox = sewing.origins(EntityKind::Face, x.index), &oy = sewing.origins(EntityKind::Face, y.index);
        if (ox.size() != 1 || oy.size() != 1) throw std::domain_error("Tra facce: origine delle facce ambigua.");
        if (folded && (ox.front().operand == 2 || oy.front().operand == 2)) {
            const auto &u = source.origins(EntityKind::Face, x.index), &v = source.origins(EntityKind::Face, y.index);
            if (u.size() != 1 || v.size() != 1) throw std::domain_error("Tra facce: origine del collegamento ambigua.");
            const auto it = links.find(std::minmax(u.front().index, v.front().index));
            if (it == links.end()) throw std::domain_error("Tra facce: il rifilo altera i collegamenti originali.");
            links.erase(it);
            continue;
        }
        if (ox.front().operand == oy.front().operand) continue;
        if (ox.front().operand == 1) std::swap(x, y);
        const auto &sx = source.origins(EntityKind::Face, x.index), &sy = source.origins(EntityKind::Face, y.index);
        if (sx.size() != 1 || sy.size() != 1 || sx.front().index != a.index || sy.front().index != b.index)
            throw std::domain_error("Tra facce: il taglio coinvolge facce non selezionate.");
        for (double t : {.25, .5, .75}) {
            const auto p = edge.curve->point(edge.range.lo + t * edge.range.length());
            const auto location = [&](FaceId face, bool cut) {
                return classifyPointOnFace(body, face, p, linearResolution()) ==
                       (cut ? PointLocation::Inside : PointLocation::Boundary);
            };
            if (!location(a, left.cut) || !location(b, right.cut))
                throw std::domain_error("Tra facce: il bordo cucito non corrisponde al taglio.");
        }
        source.declareOrigins(EntityKind::Edge, e.index,
                              {{0, EntityKind::Face, a.index, HistoryRelation::Generated},
                               {0, EntityKind::Face, b.index, HistoryRelation::Generated}});
        seam.push_back(e);
    }
    if (folded && (!links.empty() || joined.shells().size() != 1))
        throw std::domain_error("Tra facce: seleziona i lati collegati al resto della lamina.");
    if (seam.empty()) throw std::domain_error("Tra facce: le porzioni selezionate non hanno un taglio comune.");
    BodyHistory fillet;
    // Chirurgia locale su lamine aperte, senza sottrazione di volumi.
    auto result = blendSurfaceChains(joined, seam, radius, false, nullptr, &fillet, nullptr, false);
    if (result.faces().size() <= joined.faces().size() || result.shells().size() != joined.shells().size())
        throw std::domain_error("Tra facce: raccordo incompleto sul taglio.");
    auto combined = detail::transportHistory(fillet, {&source});
    std::vector<FaceId> untouched;
    for (auto f : body.faces())
        if (body.face(f).shell != body.face(a).shell && body.face(f).shell != body.face(b).shell) untouched.push_back(f);
    if (!untouched.empty()) {
        BodyHistory restHistory, collection;
        auto rest = facesAsSheet(body, untouched, &restHistory);
        result = Body::collect({&result, &rest}, &collection);
        combined = detail::transportHistory(collection, {&combined, &restHistory});
    }
    if (history) *history = std::move(combined);
    return result;
}
} // namespace
Body blendCrossingSheets(const Body &body, FaceId a, const Vec3 &keepA, FaceId b, const Vec3 &keepB, double radius,
                         BodyHistory *history) {
    if (history) *history = {};
    if (!isFinite(keepA) || !isFinite(keepB) || !std::isfinite(radius) || radius <= linearResolution())
        throw std::domain_error("Tra facce: punti o raggio non validi.");
    if (!body.isSheet() || !body.contains(a) || !body.contains(b))
        throw std::domain_error("Tra facce: seleziona due facce distinte dello stesso corpo.");
    if (a == b) return blendSelfCrossing(body, a, keepA, keepB, radius, history);

    const auto direct = [&] { return blendDistinctSheets(body, a, keepA, b, keepB, radius, history); };
    const auto *pa = dynamic_cast<const Plane *>(body.face(a).surface.get()),
               *pb = dynamic_cast<const Plane *>(body.face(b).surface.get());
    Strip left, right;
    if (pa && pb) {
        auto axis = cross(pa->frame().zDir(), pb->frame().zDir());
        if (norm(axis) < 1.e-10) return direct();
        axis = normalized(axis);
        left = alignedStrip(body, a, axis);
        right = alignedStrip(body, b, axis);
    } else {
        left = curvedStrip(body, a);
        right = curvedStrip(body, b);
    }
    if (left.faces.size() < 2 && right.faces.size() < 2) return direct();
    if (!left.overlap && !right.overlap) {
        // Conserva la suddivisione originale quando non interferisce col raggio.
        try {
            return direct();
        } catch (const std::domain_error &) {
        }
    }
    for (auto f : left.faces)
        if (std::find(right.faces.begin(), right.faces.end(), f) != right.faces.end())
            throw std::domain_error("Tra facce: le selezioni appartengono alla stessa fascia.");
    std::vector<SelectedSheet> parts;
    std::set<int> replaced;
    for (const auto *strip : {&left, &right})
        if (strip->faces.size() > 1) {
            parts.push_back(rebuildStrip(body, *strip));
            for (auto f : strip->faces) replaced.insert(f.index);
        }
    std::vector<FaceId> remaining, other;
    for (auto f : body.faces())
        if (!replaced.count(f.index)) {
            const auto shell = body.face(f).shell;
            (shell == body.face(a).shell || shell == body.face(b).shell ? remaining : other).push_back(f);
        }
    if (!remaining.empty()) {
        parts.emplace_back();
        auto &rest = parts.back();
        rest.body = facesAsSheet(body, remaining, &rest.history);
    }
    std::vector<const Body *> sheets;
    std::vector<const BodyHistory *> histories;
    for (const auto &part : parts) {
        sheets.push_back(&part.body);
        histories.push_back(&part.history);
    }
    BodyHistory stitch;
    auto rebuilt = sewSheets(sheets, linearResolution(), false, &stitch).body;
    auto origin = detail::transportHistory(stitch, histories);
    auto mapped = [&](FaceId f) {
        auto ids = origin.descendants(EntityKind::Face, 0, f.index);
        if (ids.size() != 1) throw std::domain_error("Tra facce: ricostruzione ambigua della fascia.");
        return FaceId(ids.front());
    };
    if (rebuilt.shells().size() != (body.face(a).shell == body.face(b).shell ? 1u : 2u))
        throw std::domain_error("Tra facce: la ricostruzione separa o unisce gusci distinti.");
    // La fusione può eliminare solo bordi interni alle fasce ricostruite.
    std::multiset<std::pair<int, int>> expected;
    for (auto e : body.edges()) {
        if (body.isLaminar(e)) continue;
        const auto &edge = body.edge(e);
        const auto x = body.finFace(edge.forward), y = body.finFace(edge.backward);
        const auto shell = body.face(x).shell;
        if (shell != body.face(a).shell && shell != body.face(b).shell) continue;
        int i = mapped(x).index, j = mapped(y).index;
        if (i != j) expected.insert(std::minmax(i, j));
    }
    for (auto e : rebuilt.edges()) {
        if (rebuilt.isLaminar(e)) continue;
        const auto &edge = rebuilt.edge(e);
        int i = rebuilt.finFace(edge.forward).index, j = rebuilt.finFace(edge.backward).index;
        auto found = expected.find(std::minmax(i, j));
        if (found == expected.end()) throw std::domain_error("Tra facce: contatto aggiuntivo dopo la ricostruzione.");
        expected.erase(found);
    }
    if (!expected.empty()) throw std::domain_error("Tra facce: collegamento perso nella ricostruzione.");
    BodyHistory stage;
    auto result = blendDistinctSheets(rebuilt, mapped(a), keepA, mapped(b), keepB, radius, &stage);
    auto combined = detail::transportHistory(stage, {&origin});
    if (!other.empty()) {
        BodyHistory restHistory, collection;
        auto rest = facesAsSheet(body, other, &restHistory);
        result = Body::collect({&result, &rest}, &collection);
        combined = detail::transportHistory(collection, {&combined, &restHistory});
    }
    if (history) *history = std::move(combined);
    return result;
}
} // namespace ForgeCad::Kernel

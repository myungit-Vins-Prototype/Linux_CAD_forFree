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
#include "fk_bspline_basis.h"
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

std::vector<Interval> profileCrossings(const Section &curve, std::vector<std::pair<Interval, Interval>> &overlaps) {
    std::vector<Section> parts;
    for (const auto &span : curve.bezierSegments()) monotoneParts(span, parts);
    const double tol = linearResolution();
    std::vector<Interval> cuts;
    for (size_t j = 1; j < parts.size(); ++j)
        for (size_t i = 0; i < j; ++i) {
            cancellationPoint();
            const auto &l = parts[i], &r = parts[j];
            const auto hits = intersectCurves(l, l.domain(), r, r.domain(), tol, true);
            if (hits.overlap) {
                overlaps.emplace_back(l.domain(), r.domain());
                continue;
            }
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
                    distance(curve.point(hit.s), curve.point(hit.t)) > tol)
                    throw std::domain_error("Tra facce: servono autoincroci interni.");
                cuts.push_back({hit.s, hit.t});
            }
        }
    if (cuts.empty()) throw std::domain_error("Tra facce: nessun autoincrocio sul profilo selezionato.");
    // Ogni visita allo stesso punto può comparire in più coppie.
    // Richiedi tutti i contatti fra le visite, anche se
    // un taglio precedente ne scarterà solo una parte.
    struct Node {
        Vec2 point;
        std::vector<double> visits;
        std::set<std::pair<size_t, size_t>> pairs;
    };
    std::vector<Node> nodes;
    for (auto &cut : cuts) {
        cancellationPoint();
        auto p = curve.point(cut.lo);
        auto node = std::find_if(nodes.begin(), nodes.end(), [&](const Node &n) { return distance(n.point, p) <= tol; });
        if (node == nodes.end()) {
            nodes.push_back({p, {}, {}});
            node = nodes.end() - 1;
        }
        auto visit = [&](double &t) {
            if (distance(node->point, curve.point(t)) > tol) throw std::domain_error("Tra facce: nodo multiplo non risolto.");
            for (size_t i = 0; i < node->visits.size(); i++) {
                double v = node->visits[i];
                if (std::abs(t - v) * std::max(norm(curve.derivative(t)), norm(curve.derivative(v))) <= tol) {
                    t = v;
                    return i;
                }
            }
            node->visits.push_back(t);
            return node->visits.size() - 1;
        };
        auto i = visit(cut.lo), j = visit(cut.hi);
        if (i == j || !node->pairs.insert(std::minmax(i, j)).second)
            throw std::domain_error("Tra facce: visite indistinguibili al nodo.");
    }
    // Per due passaggi sovrapposti l'intersezione non restituisce
    // un punto isolato. Entrambe le visite devono appartenere alla
    // stessa coppia di campate, poi il rifilo deve eliminarne una.

    for (const auto &n : nodes) {
        if (n.pairs.size() == n.visits.size() * (n.visits.size() - 1) / 2) continue;
        for (size_t j = 1; j < n.visits.size(); j++)
            for (size_t i = 0; i < j; i++) {
                if (n.pairs.count({i, j})) continue;
                cancellationPoint();

                auto [a, b] = std::minmax(n.visits[i], n.visits[j]);
                // Il ciclo sulle campate produce coppie ordinate per il secondo intervallo.
                auto start = std::lower_bound(overlaps.begin(), overlaps.end(), b,
                                              [](const auto &pair, double t) { return pair.second.hi < t; });
                auto end =
                    std::upper_bound(start, overlaps.end(), b, [](double t, const auto &pair) { return t < pair.second.lo; });
                if (std::none_of(start, end, [&](const auto &spans) { return spans.first.contains(a); }))
                    throw std::domain_error("Tra facce: nodo multiplo incompleto.");
            }
    }
    // A parità di ingresso salta fino all'ultima uscita.
    std::sort(cuts.begin(), cuts.end(), [](Interval a, Interval b) { return a.lo == b.lo ? a.hi > b.hi : a.lo < b.lo; });
    return cuts;
}

Body blendSelfCrossing(const Body &body, FaceId id, const Vec3 &a, const Vec3 &b, double radius, BodyHistory *history, bool chamfer) {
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
    std::vector<std::pair<Interval, Interval>> overlaps;
    auto crossings = profileCrossings(*c, overlaps);
    const double first = crossings.front().lo;
    const double last =
        std::max_element(crossings.begin(), crossings.end(), [](Interval x, Interval y) { return x.hi < y.hi; })->hi;
    auto outside = [&](const Vec3 &p) {
        auto v = frame.toLocal(p);
        auto q = projectPoint(*c, Vec2(v.x(), v.y()), u);
        if (q.distance > std::max(linearResolution(), 1.e-3 * arcLength(*c, u)) || v.z() <= linearResolution() ||
            v.z() >= hi - lo - linearResolution() || !(q.parameter > u.lo && q.parameter < u.hi) ||
            (q.parameter >= first && q.parameter <= last))
            unsupported();
        for (const auto &cut : crossings)
            if (distance(q.point, c->point(cut.lo)) <= linearResolution()) unsupported();
        // Un clic sull'arco ripetuto ha più preimmagini, anche se
        // il proiettore ha restituito quella sul ramo esterno.
        for (const auto &[l, r] : overlaps) {
            cancellationPoint();
            if (!l.contains(q.parameter) && !r.contains(q.parameter)) continue;
            auto other = projectPoint(*c, q.point, l.contains(q.parameter) ? r : l);
            if (other.distance <= linearResolution() && other.parameter != q.parameter) unsupported();
        }
        return q.parameter < first;
    };
    const bool forward = outside(a);
    if (forward == outside(b)) unsupported();
    // Segui la spline dal primo clic. Al primo incrocio passa alla
    // seconda visita dello stesso punto. I tagli iniziati sul tratto
    // eliminato non sono più incroci, anche se terminano oltre il taglio.
    if (!forward)
        std::sort(crossings.begin(), crossings.end(),
                  [](Interval x, Interval y) { return x.hi == y.hi ? x.lo < y.lo : x.hi > y.hi; });
    std::vector<Interval> cuts;
    // Un contatto tangente non può essere l'uscita di un raccordo.
    // Verifica dopo il taglio che non sopravvivano entrambe le visite.
    std::vector<Interval> tangent;
    for (auto cut : crossings) {
        Vec2 jet[2];
        c->evaluateLeft(cut.lo, 1, jet);
        const auto out = c->derivative(cut.hi);
        if (!(norm(jet[1]) > 0 && norm(out) > 0)) throw std::domain_error("Tra facce: ramo singolare.");
        if (std::abs(cross(normalized(jet[1]), normalized(out))) < 1.e-8) {
            tangent.push_back(cut);
            continue;
        }
        if (cuts.empty() || (forward ? cut.lo > cuts.back().hi : cut.hi < cuts.back().lo)) cuts.push_back(cut);
    }
    if (!forward) std::reverse(cuts.begin(), cuts.end());
    for (auto t : tangent) {
        if (std::none_of(cuts.begin(), cuts.end(),
                         [&](Interval r) { return (r.lo < t.lo && t.lo < r.hi) || (r.lo < t.hi && t.hi < r.hi); }))
            throw std::domain_error("Tra facce: contatto tangente sui rami conservati.");
    }
    // Una coincidenza è innocua solo se sparisce almeno un'intera campata
    // della coppia. Non scegliere un punto arbitrario sul tratto comune.
    for (const auto &[aSpan, bSpan] : overlaps) {
        auto removed = [&](Interval span) {
            return std::any_of(cuts.begin(), cuts.end(), [&](Interval cut) { return cut.lo <= span.lo && span.hi <= cut.hi; });
        };
        if (!removed(aSpan) && !removed(bSpan)) throw std::domain_error("Tra facce: coincidenza sui rami conservati.");
    }
    // I due clic estremi individuano tutti i cappi esterni. Raccorda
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
    auto result = blendSurfaceChains(joined, seam, radius, chamfer, nullptr, &fillet, nullptr, false);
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
    std::optional<double> corner;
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
            if (!curve) return false;
            // La cucitura può riparametrizzare un lato rettilineo con una
            // spline. Certifica sul poligono di controllo che non torni indietro.
            int fixed = std::abs(p.x() - q.x()) < std::abs(p.y() - q.y()) ? 0 : 1;
            double eps = 128 * kMachineEpsilon * std::max(1., std::abs(p[fixed]));
            for (int i = 0; i < curve->poleCount(); ++i) {
                auto pole = curve->poles()[i];
                if (std::abs(pole[fixed] - p[fixed]) > eps) return false;
                if (i && (pole[1 - fixed] - curve->poles()[i - 1][1 - fixed]) * (q[1 - fixed] - p[1 - fixed]) < 0) return false;
            }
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
    // Dopo STEP un estremo di pcurve può differire dal bordo del dominio
    // per arrotondamento. Limita lo spostamento su tutta la superficie:
    // derivando la base razionale, la somma dei moduli delle derivate
    // delle basi polinomiali è al più 2*grado/minSpan.
    const auto *s = dynamic_cast<const BSplineSurface *>(face.surface.get());
    if (!s) return true;
    auto snap = [&](Interval range, Interval domain) {
        if (std::abs(range.lo - domain.lo) <= tol) range.lo = domain.lo;
        if (std::abs(range.hi - domain.hi) <= tol) range.hi = domain.hi;
        return range;
    };
    auto x = snap(u, s->uDomain()), y = snap(v, s->vDomain());
    auto bound = [](Interval a, Interval b, const std::vector<double> &k, int degree) {
        double delta = std::max(std::abs(a.lo - b.lo), std::abs(a.hi - b.hi));
        if (delta == 0) return 0.;
        double span = k.back() - k.front();
        for (size_t i = 1; i < k.size(); i++)
            if (k[i] > k[i - 1]) span = std::min(span, k[i] - k[i - 1]);
        return 2. * degree * delta / span;
    };
    double factor = bound(x, u, s->uKnots(), s->uDegree()) + bound(y, v, s->vKnots(), s->vDegree());
    if (factor > 0) {
        double extent = 0, low = s->weight(0, 0), high = low;
        for (int i = 0; i < s->uPoleCount(); ++i) {
            cancellationPoint();
            for (int j = 0; j < s->vPoleCount(); ++j) {
                extent = std::max(extent, distance(s->pole(i, j), s->pole(0, 0)));
                low = std::min(low, s->weight(i, j));
                high = std::max(high, s->weight(i, j));
            }
        }
        if (!(low > 0 && factor * (high / low) * 2 * extent <= linearResolution())) return false;
        u = x;
        v = y;
    }
    return true;
}

// Polinomio di Bernstein tensoriale. I confronti sono sui coefficienti
// dell'intero dominio, mai sui punti campionati della superficie.
struct Net {
    int m, n;
    std::vector<double> c;
    Net(int u, int v) : m(u), n(v), c((u + 1) * (v + 1)) {}
    explicit Net(double value) : m(0), n(0), c{value} {}
    double &at(int i, int j) { return c[i * (n + 1) + j]; }
    double at(int i, int j) const { return c[i * (n + 1) + j]; }
    Net derivative(bool u) const {
        Net d(m - u, n - !u);
        for (int i = 0; i <= d.m; ++i)
            for (int j = 0; j <= d.n; ++j) d.at(i, j) = (u ? m : n) * (at(i + u, j + !u) - at(i, j));
        return d;
    }
    Net operator-(const Net &b) const {
        if (m != b.m || n != b.n) throw std::logic_error("Gradi Bernstein incompatibili");
        Net r = *this;
        for (size_t k = 0; k < c.size(); k++) r.c[k] -= b.c[k];
        return r;
    }
    Net operator*(const Net &b) const {
        cancellationPoint();
        Net r(m + b.m, n + b.n);
        auto factors = [](int a, int b) {
            std::vector<double> k;
            for (int i = 0; i <= a; i++)
                for (int j = 0; j <= b; j++)
                    k.push_back(detail::binomial(a, i) * detail::binomial(b, j) / detail::binomial(a + b, i + j));
            return k;
        };
        auto u = factors(m, b.m), v = factors(n, b.n);
        for (int i = 0; i <= m; i++)
            for (int j = 0; j <= n; j++)
                for (int k = 0; k <= b.m; k++)
                    for (int l = 0; l <= b.n; l++)
                        r.at(i + k, j + l) += at(i, j) * b.at(k, l) * u[i * (b.m + 1) + k] * v[j * (b.n + 1) + l];
        return r;
    }
};

// Se il poligono di controllo non basta, dimezza il dominio con
// de Casteljau. Tutte le celle devono provare lo stesso orientamento.
bool regularMap(const Net &jac, double sign, double eps, int depth, int &budget) {
    cancellationPoint();
    if (--budget < 0) return false;
    bool positive = true;
    for (double t : jac.c) {
        if (!std::isfinite(t)) return false;
        positive &= sign * t > eps;
    }
    if (positive) return true;
    if (depth >= 18) return false;
    for (int i : {0, jac.m})
        for (int j : {0, jac.n})
            if (sign * jac.at(i, j) <= eps) return false;
    Net a(jac.m, jac.n), b(jac.m, jac.n);
    bool u = depth % 2 == 0;
    int d = u ? jac.m : jac.n;
    std::vector<double> line(d + 1);
    for (int j = 0; j <= (u ? jac.n : jac.m); ++j) {
        for (int i = 0; i <= d; i++) line[i] = u ? jac.at(i, j) : jac.at(j, i);
        for (int k = 0; k <= d; k++) {
            a.at(u ? k : j, u ? j : k) = line[0];
            b.at(u ? d - k : j, u ? j : d - k) = line[d - k];
            for (int i = 0; i < d - k; i++) line[i] = .5 * (line[i] + line[i + 1]);
        }
    }
    return regularMap(a, sign, eps, depth + 1, budget) && regularMap(b, sign, eps, depth + 1, budget);
}

// Se A è un grafico polinomiale in una base affine, le prime due
// coordinate di B danno direttamente il cambio razionale U(s,t),V(s,t).
// Bordo rettangolare e jacobiano di segno stretto certificano la copertura.
bool graphBox(const BSplineSurface &a, const BSplineSurface &b, Interval &x, Interval &y) {
    const int p = a.uDegree(), q = a.vDegree(), m = b.uDegree(), n = b.vDegree();
    auto bezier = [](const BSplineSurface &s) {
        return s.uPoleCount() == s.uDegree() + 1 && s.vPoleCount() == s.vDegree() + 1 && s.uKnots().front() == s.uDomain().lo &&
               s.uKnots().back() == s.uDomain().hi && s.vKnots().front() == s.vDomain().lo && s.vKnots().back() == s.vDomain().hi;
    };
    auto continuous = [](const std::vector<double> &k, int d, Interval domain) {
        if (k.front() != domain.lo || k.back() != domain.hi) return false;
        for (size_t i = d + 1; i + d < k.size() - 1; ++i)
            if (k[i] == k[i - d]) return false;
        return true;
    };
    if (!bezier(a) || !continuous(b.uKnots(), m, b.uDomain()) || !continuous(b.vKnots(), n, b.vDomain()) ||
        (p + q) * std::max(m, n) > 48 || x.lo != b.uDomain().lo || x.hi != b.uDomain().hi || y.lo != b.vDomain().lo ||
        y.hi != b.vDomain().hi)
        return false;
    const auto origin = a.pole(0, 0), du = a.pole(p, 0) - origin, dv = a.pole(0, q) - origin;
    Vec3 dh{0, 0, 0};
    for (int i = 0; i <= p; i++)
        for (int j = 0; j <= q; j++) {
            if (a.weight(i, j) != a.weight(0, 0)) return false;
            auto d = a.pole(i, j) - origin - (double(i) / p) * du - (double(j) / q) * dv;
            if (norm(d) > norm(dh)) dh = d;
        }
    double det = dot(du, cross(dv, dh));
    if (!(std::abs(det) > 1.e-6 * norm(du) * norm(dv) * norm(dh))) return false;
    const auto eu = cross(dv, dh) / det, ev = cross(dh, du) / det, eh = cross(du, dv) / det;
    const double eps = 128 * kMachineEpsilon;
    if (eps * (norm(du) + norm(dv) + norm(dh)) > linearResolution()) return false;
    auto bounds = [&](const Vec3 &z, bool along, Interval domain, Interval &out) {
        auto coord = [&](int i, int j) { return dot(z, (along ? b.pole(i, j) : b.pole(j, i)) - origin); };
        int a = (along ? b.uPoleCount() : b.vPoleCount()) - 1, last = (along ? b.vPoleCount() : b.uPoleCount()) - 1;
        double low = coord(0, 0), high = coord(a, 0);
        for (int j = 0; j <= last; j++)
            if (std::abs(coord(0, j) - low) > eps || std::abs(coord(a, j) - high) > eps) return false;
        if (low > high) std::swap(low, high);
        if (!(high - low > eps && low >= -eps && high <= 1 + eps)) return false;
        out = {low <= eps ? domain.lo : domain.lo + low * domain.length(),
               high >= 1 - eps ? domain.hi : domain.lo + high * domain.length()};
        return true;
    };
    Interval rx, ry;
    if (!(bounds(eu, true, a.uDomain(), rx) && bounds(ev, false, a.vDomain(), ry)) &&
        !(bounds(eu, false, a.uDomain(), rx) && bounds(ev, true, a.vDomain(), ry)))
        return false;
    // I bordi interni fra campate possono essere curvi nello spazio UV.
    // Una sola orientazione su tutte le celle e nessuna discontinuità.
    int budget = 1024;
    double sign = 0;
    auto verify = [&](const BSplineSurface &cell) {
        Net u(m, n), v(m, n), w(m, n), h(m, n);
        for (int i = 0; i <= m; i++)
            for (int j = 0; j <= n; j++) {
                auto d = cell.pole(i, j) - origin;
                double k = cell.weight(i, j) / cell.weight(0, 0);
                if (!std::isfinite(k) || k <= 0) return false;
                u.at(i, j) = k * dot(eu, d);
                v.at(i, j) = k * dot(ev, d);
                w.at(i, j) = k;
                h.at(i, j) = k * dot(eh, d);
            }
        auto jet = [&](const Net &z, bool axis) { return z.derivative(axis) * w - z * w.derivative(axis); };
        auto jac = jet(u, true) * jet(v, false) - jet(u, false) * jet(v, true);
        if (sign == 0) sign = jac.c.front() > 0 ? 1. : -1.;
        if (!regularMap(jac, sign, eps, 0, budget)) return false;
        // de Casteljau omogeneo per la quota di A(U,V) con denominatore W^(p+q).
        auto compose = [&](std::vector<Net> c, const Net &t) {
            while (c.size() > 1) {
                for (size_t i = 0; i + 1 < c.size(); i++) c[i] = c[i] * w - (c[i] - c[i + 1]) * t;
                c.pop_back();
            }
            return c.front();
        };
        std::vector<Net> rows;
        for (int i = 0; i <= p; i++) {
            std::vector<Net> row;
            for (int j = 0; j <= q; j++) {
                auto d = a.pole(i, j) - origin;
                if (std::abs(dot(eu, d) - double(i) / p) > eps || std::abs(dot(ev, d) - double(j) / q) > eps) return false;
                row.emplace_back(dot(eh, d));
            }
            rows.push_back(compose(std::move(row), v));
        }
        auto height = compose(std::move(rows), u);
        Net denominator = w;
        for (int i = 1; i < p + q; i++) {
            h = h * w;
            denominator = denominator * w;
        }
        for (size_t i = 0; i < h.c.size(); ++i)
            if (!std::isfinite(denominator.c[i]) || !(denominator.c[i] > 0) ||
                !(std::abs(h.c[i] - height.c[i]) <= eps * denominator.c[i]))
                return false;
        return true;
    };
    if (bezier(b)) {
        if (!verify(b)) return false;
    } else {
        auto nu = b.uBreakpoints(b.uDomain()).size() - 1, nv = b.vBreakpoints(b.vDomain()).size() - 1;
        if (!nu || !nv || nu > 256 / nv) return false;
        auto cells = b.cachedBezierPatches();
        if (cells->size() != nu * nv) return false;
        for (const auto &cell : *cells)
            if (!verify(cell)) return false;
    }
    x = rx;
    y = ry;
    return true;
}

// Riporta il trim di b in a. Su una pezza di Bézier i fattori geometrici
// dei pesi realizzano t -> k*t/(1-t+k*t). Verifica tutti i coefficienti,
// anche per scambi degli assi e intervalli UV con origine diversa.
bool mapSplineBox(const BSplineSurface &a, const BSplineSurface &b, Interval &x, Interval &y) {
    if (&a == &b || sameStoredSpline(a, b)) return true;
    const auto nu = a.uPoleCount(), nv = a.vPoleCount();
    const double eps = 128 * kMachineEpsilon;
    for (bool swap : {false, true})
        for (bool ru : {false, true})
            for (bool rv : {false, true}) {
                if (nu != (swap ? b.vPoleCount() : b.uPoleCount()) || nv != (swap ? b.uPoleCount() : b.vPoleCount()) ||
                    a.uDegree() != (swap ? b.vDegree() : b.uDegree()) || a.vDegree() != (swap ? b.uDegree() : b.vDegree()))
                    continue;
                auto index = [&](int i, int j) {
                    if (ru) i = nu - 1 - i;
                    if (rv) j = nv - 1 - j;
                    if (swap) std::swap(i, j);
                    return std::pair<int, int>(i, j);
                };
                auto ratio = [&](int i, int j) {
                    auto [u, v] = index(i, j);
                    return b.weight(u, v) / a.weight(i, j);
                };
                const double scale = ratio(0, 0), ku = ratio(1, 0) / scale, kv = ratio(0, 1) / scale;
                if (!(ku > 0 && kv > 0 && scale > 0)) continue;
                bool ok = true;
                for (int i = 0; i < nu && ok; i++) {
                    cancellationPoint();
                    for (int j = 0; j < nv; j++) {
                        auto [u, v] = index(i, j);
                        double expected = scale * std::pow(ku, i) * std::pow(kv, j);
                        if (!std::isfinite(expected) || !(expected > 0) || std::abs(ratio(i, j) - expected) > eps * expected ||
                            distance(a.pole(i, j), b.pole(u, v)) != 0) {
                            ok = false;
                            break;
                        }
                    }
                }
                if (!ok) continue;
                auto axis = [&](bool first, bool reverse, double k, Interval &trim) {
                    const bool bu = first != swap;
                    auto src = bu ? b.uDomain() : b.vDomain(), dst = first ? a.uDomain() : a.vDomain();
                    const auto &p = first ? a.uKnots() : a.vKnots(), &q = bu ? b.uKnots() : b.vKnots();
                    if (!src.contains(trim.lo) || !src.contains(trim.hi) || p.size() != q.size()) return false;
                    int degree = first ? a.uDegree() : a.vDegree();
                    if (k != 1. && p.size() != size_t(2 * (degree + 1))) return false;
                    auto fraction = [&](double t) { return (reverse ? src.hi - t : t - src.lo) / src.length(); };
                    for (size_t i = 0; i < p.size(); i++) {
                        auto s = (p[i] - dst.lo) / dst.length();
                        if (std::abs(fraction(q[reverse ? q.size() - 1 - i : i]) - s) > eps || (k != 1. && s != 0 && s != 1))
                            return false;
                    }
                    auto convert = [&](double t) {
                        double f = fraction(t);
                        if (f == 0) return dst.lo;
                        if (f == 1) return dst.hi;
                        return dst.lo + dst.length() * (k * f / (1 - f + k * f));
                    };
                    trim = {convert(reverse ? trim.hi : trim.lo), convert(reverse ? trim.lo : trim.hi)};
                    return trim.isFinite() && trim.length() > 0;
                };
                Interval u = swap ? y : x, v = swap ? x : y;
                if (axis(true, ru, ku, u) && axis(false, rv, kv, v)) {
                    x = u;
                    y = v;
                    return true;
                }
            }
    return false;
}

// Una cucitura C0 scompare solo se l'intero contorno residuo cade
// sulla seconda patch. I poli delle pcurve a pesi positivi ne limitano
// l'estensione anche fra i due estremi della curva di contatto.
bool consumedCorner(const Body &out, const Strip &strip) {
    if (!strip.corner) return true;
    bool found = false;
    for (auto id : out.faces()) {
        const auto &face = out.face(id);
        if (face.surface != strip.carrier) continue;
        found = true;
        for (auto loop : face.loops)
            for (auto fin : out.loopFins(loop)) {
                auto p = out.fin(fin).pcurve;
                if (!p) return false;
                auto beyond = [&](Vec2 q) { return q.x() > *strip.corner; };
                if (p->type() == CurveType::Line) {
                    auto r = out.edge(out.fin(fin).edge).range;
                    if (!beyond(p->point(r.lo)) || !beyond(p->point(r.hi))) return false;
                } else {
                    auto curve = dynamic_cast<const Section *>(p.get());
                    if (!curve || !std::all_of(curve->poles().begin(), curve->poles().end(), beyond)) return false;
                }
            }
    }
    return found;
}

// Inserisce una fascia C1 fra due campate di Bézier. La rimozione
// della riga comune e di un nodo conserva i jet esterni. Se la piega
// è forte, restringi la fascia in base al salto delle derivate.
bool transitionStrip(Strip &strip, double radius, const Plane *plane) {
    if (!strip.corner || !plane) return false;
    const auto &s = static_cast<const BSplineSurface &>(*strip.carrier);
    const int p = s.uDegree(), seam = 2 * p, nv = s.vPoleCount();
    const auto mid = *strip.corner;
    if (p < 2 || s.uPoleCount() != 2 * p + 1 || s.uKnots()[p + 1] != mid || s.uKnots()[2 * p] != mid) return false;
    const double left = mid - strip.x.lo, right = strip.x.hi - mid;
    if (!(left > 0 && right > 0)) return false;
    const auto normal = plane->frame().zDir();
    const double sign = dot(normal, s.pole(p, 0) - s.pole(p - 1, 0)) > 0 ? 1. : -1.;
    double speed = 0, jump = 0, extent = 0, clearance = radius;
    for (int j = 0; j < nv; ++j) {
        clearance = std::min(clearance, sign * plane->frame().toLocal(s.pole(p, j)).z());
        extent = std::max(extent, norm(s.pole(0, j) - s.pole(0, 0)));
        Vec3 before;
        for (int i = 1; i <= 2 * p; ++i) {
            // Pesi separabili: la combinazione in V conserva la monotonia in U.
            auto ratio = s.weight(i, j) / s.weight(0, j);
            if (!(ratio > 0 && std::abs(ratio - s.weight(i, 0) / s.weight(0, 0)) <= 128 * kMachineEpsilon * ratio)) return false;
            extent = std::max(extent, norm(s.pole(i, j) - s.pole(0, 0)));
            Vec3 delta = s.pole(i, j) - s.pole(i - 1, j);
            if (sign * dot(normal, delta) <= linearResolution()) return false;
            Vec3 velocity = delta * (p / (i <= p ? left : right));
            speed = std::max(speed, norm(velocity));
            if (i == p) before = velocity * (s.weight(i - 1, j) / s.weight(i, j));
            if (i == p + 1) jump = std::max(jump, norm(velocity * (s.weight(i, j) / s.weight(i - 1, j)) - before));
        }
    }
    if (!(speed > 0)) return false;
    double d = std::min({.25 * left, .25 * right, .2 * radius / speed, .5 * clearance / speed});
    // Per ripristinare il nodo rimosso si inserirebbe la media dei
    // due poli adiacenti. Lo scarto è d * |D+ - D-| / (2p).
    if (jump > 0) d = std::min(d, .039 * p * radius / jump);
    for (int retry = 0; retry < 24; ++retry, d *= .5) {
        if (d * speed <= linearResolution() || !(mid - d < mid && mid + d > mid)) return false;
        bool fits = true;
        std::vector<Vec3> rows(4 * p * nv);
        std::vector<double> w(rows.size()), knots;
        for (int j = 0; j < nv; ++j) {
            cancellationPoint();
            std::vector<Vec3> column;
            std::vector<double> weights;
            for (int i = 0; i <= 2 * p; ++i) {
                column.push_back(s.pole(i, j));
                weights.push_back(s.weight(i, j));
            }
            auto c = BSplineCurve<3>(p, s.uKnots(), column, weights).insertKnot(mid - d, p).insertKnot(mid + d, p);
            // Reinserendo il nodo cambia solo la riga centrale in coordinate
            // omogenee. Lo scarto dei pesi moltiplica al massimo il diametro
            // dell'inviluppo convesso dei poli, anche fra due colonne.
            double l = c.weight(seam - 1), r = c.weight(seam + 1);
            double alpha = (mid - (mid - d)) / ((mid + d) - (mid - d));
            double wNew = (1 - alpha) * l + alpha * r;
            auto center = ((1 - alpha) * l * c.poles()[seam - 1] + alpha * r * c.poles()[seam + 1]) / wNew;
            double bound = distance(center, c.poles()[seam]) + 2 * extent * std::abs(wNew / c.weight(seam) - 1.);
            if (!(sign * plane->frame().toLocal(c.poles()[p]).z() > linearResolution() && bound <= .02 * radius)) {
                fits = false;
                break;
            }
            if (!j) {
                knots = c.knots();
                knots.erase(knots.begin() + seam + 1);
            }
            for (int i = 0; i < 4 * p; i++) {
                rows[i * nv + j] = c.poles()[i + (i >= seam)];
                w[i * nv + j] = c.weight(i + (i >= seam));
            }
        }
        if (!fits) continue;
        strip.carrier = std::make_shared<BSplineSurface>(p, s.vDegree(), knots, s.vKnots(), 4 * p, nv, rows, w);
        strip.corner = mid - d;
        return true;
    }
    return false;
}

// Prima di confrontare una carta proiettiva con una carta accoppiata,
// verifica tutti i rapporti dei pesi e trasferisci anche il ritaglio.
std::shared_ptr<BSplineSurface> polynomialChart(const BSplineSurface &s, Interval &x, Interval &y) {
    if (!s.isRational() || s.uPoleCount() != s.uDegree() + 1 || s.vPoleCount() != s.vDegree() + 1) return {};
    std::vector<Vec3> poles;
    for (int i = 0; i < s.uPoleCount(); ++i)
        for (int j = 0; j < s.vPoleCount(); ++j) poles.push_back(s.pole(i, j));
    auto poly =
        std::make_shared<BSplineSurface>(s.uDegree(), s.vDegree(), s.uKnots(), s.vKnots(), s.uPoleCount(), s.vPoleCount(), poles);
    if (mapSplineBox(*poly, s, x, y)) return poly;
    // Cerca un fattore comune di Bernstein lineare in U, in V o
    // bilineare. I quattro pesi d'angolo fissano il fattore. Ricava
    // ricorsivamente i poli e verifica il prodotto anche sul bordo.
    const int p = s.uDegree(), q = s.vDegree();
    if (s.uKnots().front() != s.uDomain().lo || s.uKnots().back() != s.uDomain().hi || s.vKnots().front() != s.vDomain().lo ||
        s.vKnots().back() != s.vDomain().hi)
        return {};
    for (auto [du, dv] : {std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}}) {
        int nu = p + 1 - du, nv = q + 1 - dv;
        if (nu < 2 || nv < 2 || (du && p > 16) || (dv && q > 16) || (p + q - du - dv) * std::max(p, q) > 48) continue;
        std::vector<Vec3> reduced(nu * nv);
        bool ok = true;
        for (int i = 0; i <= p && ok; ++i) {
            cancellationPoint();
            for (int j = 0; j <= q && ok; ++j) {
                const auto pole = s.pole(i, j);
                Vec3 residual{0, 0, 0};
                double total = 0, diagonal = 0;
                for (int a = 0; a <= du; ++a)
                    for (int b = 0; b <= dv; ++b) {
                        double u = du ? double(a ? i : p - i) / p : 1., v = dv ? double(b ? j : q - j) / q : 1.;
                        if (u == 0 || v == 0) continue;
                        double w = u * v * (s.weight(a * p, b * q) / s.weight(0, 0));
                        total += w;
                        if (!a && !b)
                            diagonal = w;
                        else
                            residual += w * (pole - reduced[(i - a) * nv + j - b]);
                    }
                const double eps = 128 * kMachineEpsilon;
                if (!(total > 0 && std::abs(total - s.weight(i, j) / s.weight(0, 0)) <= eps * total)) {
                    ok = false;
                    break;
                }
                if (i < nu && j < nv) {
                    auto value = pole + residual / diagonal;
                    if (!isFinite(value)) {
                        ok = false;
                        break;
                    }
                    reduced[i * nv + j] = value;
                } else
                    ok = norm(residual) <= eps * total * std::max(1., norm(pole));
            }
        }
        if (!ok) continue;
        std::vector<double> ku(s.uKnots().begin() + du, s.uKnots().end() - du), kv(s.vKnots().begin() + dv, s.vKnots().end() - dv);
        auto candidate = std::make_shared<BSplineSurface>(p - du, q - dv, ku, kv, nu, nv, reduced);
        auto u = s.uDomain(), v = s.vDomain();
        if (graphBox(*candidate, s, u, v)) return candidate;
    }
    return {};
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
            if (!patch) continue;
            Interval x, y;
            if (!parameterBox(body, g, x, y)) continue;
            Interval sx = strip.x, sy = strip.y;
            bool reverse = false;
            std::shared_ptr<BSplineSurface> poly;
            if (!mapSplineBox(*base, *patch, x, y) && !graphBox(*base, *patch, x, y)) {
                auto u = sx, v = sy;
                poly = polynomialChart(*base, u, v);
                if (poly && graphBox(*poly, *patch, x, y)) {
                    sx = u;
                    sy = v;
                } else {
                    poly.reset();
                    if (strip.faces.size() != 1) continue;
                    if (!graphBox(*patch, *base, sx, sy)) {
                        poly = polynomialChart(*patch, x, y);
                        if (!poly || !graphBox(*poly, *base, sx, sy)) continue;
                    }
                    reverse = true;
                }
            }
            const auto common = [](Interval a, Interval b) { return std::min(a.hi, b.hi) - std::max(a.lo, b.lo); };
            double dx = common(sx, x), dy = common(sy, y);
            if (dx < 0 || dy < 0 || (dx == 0 && dy == 0) || (reverse && (dx == 0 || dy == 0))) continue;
            const auto covers = [](Interval a, Interval b) { return a.lo <= b.lo && a.hi >= b.hi; };
            // L'unione deve essere esattamente rettangolare: niente riempimento di lacune.
            if (!((covers(sx, x) && covers(sy, y)) || (covers(x, sx) && covers(y, sy)) || (x.lo == sx.lo && x.hi == sx.hi) ||
                  (y.lo == sy.lo && y.hi == sy.hi))) {
                if (dx > 0 && dy > 0) throw std::domain_error("Tra facce: sovrapposizione curva con contorno a gradino.");
                continue;
            }
            strip.overlap |= dx > 0 && dy > 0;
            sx = {std::min(sx.lo, x.lo), std::max(sx.hi, x.hi)};
            sy = {std::min(sy.lo, y.lo), std::max(sy.hi, y.hi)};
            strip.x = sx;
            strip.y = sy;
            if (poly) {
                strip.carrier = poly;
                base = poly.get();
            } else if (reverse) {
                base = patch;
                strip.carrier = body.face(g).surface;
            }
            strip.faces.push_back(g);
            seen.insert(g.index);
        }
    }
    if (strip.faces.size() != 1) return strip;
    auto full = [](const BSplineSurface &s, Interval u, Interval v) {
        return u.lo == s.uDomain().lo && u.hi == s.uDomain().hi && v.lo == s.vDomain().lo && v.hi == s.vDomain().hi;
    };
    if (!full(*base, strip.x, strip.y)) return strip;
    // Le due carte devono condividere proprio il bordo certificato.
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
        const bool corner = !joined;
        if (!joined) joined = detail::joinTangentNurbs(*base, *patch, detail::JoinContinuity::Position);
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
        if (corner)
            candidate.corner = joined->surface->uDomain().lo + (joined->boundaryAxisA ? base->vDomain() : base->uDomain()).length();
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
                         BodyHistory *history, bool chamfer, bool corner = false) {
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
    auto result = [&] {
        try {
            return blendSurfaceChains(joined, seam, radius, chamfer, nullptr, &fillet, nullptr, false);
        } catch (const std::domain_error &) {
            if (!corner || chamfer) throw; // Il recupero a sfera non produce uno smusso.
            return detail::blendAcrossCorner(joined, seam, radius, &fillet);
        }
    }();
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
// Se il piano contiene la cucitura C0, la faccia scelta termina già
// sul taglio. Il clic distingue i due semispazi senza spostare la piega.
bool planeAtFold(const Body &body, FaceId tool, const Strip &strip, const Plane *plane) {
    if (!plane || !strip.corner || strip.faces.size() != 2) return false;
    const auto &s = static_cast<const BSplineSurface &>(*strip.carrier);
    int p = s.uDegree();
    if (s.uPoleCount() != 2 * p + 1 || s.uKnots()[p + 1] != *strip.corner || s.uKnots()[2 * p] != *strip.corner) return false;
    Interval x, y;
    if (!stripBounds(body, tool, plane->frame(), x, y)) return false;
    auto z = [&](int i, int j) { return plane->frame().toLocal(s.pole(i, j)).z(); };
    double sign = z(0, 0) > 0 ? 1. : -1.;
    for (int j = 0; j < s.vPoleCount(); ++j) {
        auto point = plane->frame().toLocal(s.pole(p, j));
        if (!(std::abs(point.z()) <= linearResolution() && x.contains(point.x()) && y.contains(point.y()))) return false;
        for (int i = 0; i < p; i++)
            if (!(sign * z(i, j) > linearResolution() && sign * z(p + 1 + i, j) < -linearResolution())) return false;
    }
    return true;
}
// La cucitura è una isoparametrica interna della seconda carta. Una
// coordinata comune strettamente monotona in V identifica la sezione.
// In ogni sezione i due coni di direzioni disgiunti escludono altri tagli.
std::optional<Body> curvedFold(const Body &body, const Strip &fold, const Strip &tool, const Vec3 &keep, const Vec3 &pick,
                               double radius, BodyHistory *history, bool chamfer) {
    if (!fold.corner || fold.faces.size() != 2 || tool.faces.size() != 1 || !tool.carrier || body.faces().size() != 3 ||
        body.shells().size() != 2)
        return {};
    const auto &s = static_cast<const BSplineSurface &>(*fold.carrier);
    const auto &t = static_cast<const BSplineSurface &>(*tool.carrier);
    int p = s.uDegree(), m = t.uDegree(), n = s.vDegree();
    auto full = [](Interval a, Interval b) { return a.lo == b.lo && a.hi == b.hi; };
    if (!full(tool.x, t.uDomain()) || !full(tool.y, t.vDomain()) || s.uPoleCount() != 2 * p + 1 ||
        s.uKnots()[p + 1] != *fold.corner || s.uKnots()[2 * p] != *fold.corner || t.uPoleCount() != m + 1 ||
        s.vPoleCount() != n + 1 || t.vPoleCount() != n + 1 || t.vDegree() != n)
        return {};
    auto clamped = [](const BSplineSurface &b) {
        return b.uKnots().front() == b.uDomain().lo && b.uKnots().back() == b.uDomain().hi &&
               b.vKnots().front() == b.vDomain().lo && b.vKnots().back() == b.vDomain().hi;
    };
    if (!clamped(s) || !clamped(t)) return {};
    const double tol = linearResolution();
    auto a = s.pole(2 * p, 0) - s.pole(0, 0), b = t.pole(m, 0) - t.pole(0, 0);
    if (!(norm(cross(a, b)) > tol * (norm(a) + norm(b)))) return {};
    auto z = normalized(cross(a, b)), x = normalized(a), y = cross(z, x);
    if (dot(z, s.pole(p, n) - s.pole(p, 0)) < 0) z = -z;
    auto iso = t.vIso(t.vDomain().lo);
    auto u = projectPoint(*iso, s.pole(p, 0), tool.x).parameter;
    if (!(u > tool.x.lo && u < tool.x.hi)) return {};
    auto seam = std::dynamic_pointer_cast<const BSplineCurve<3>>(t.uIso(u));
    if (!seam || seam->poleCount() != n + 1) return {};
    for (int j = 0; j <= n; j++) {
        cancellationPoint();
        auto center = s.pole(p, j);
        if (distance(center, seam->poles()[j]) > tol) return {};
        if (j && dot(z, center - s.pole(p, j - 1)) <= tol) return {};
        for (auto surface : {&s, &t}) {
            for (int i = 0; i < surface->uPoleCount(); i++) {
                auto d = surface->pole(i, j) - center;
                if (surface->weight(i, j) != surface->weight(0, 0) ||
                    std::abs(dot(z, d)) > 128 * kMachineEpsilon * std::max(1., norm(d)))
                    return {};
                if (!i) continue;
                auto v = surface->pole(i, j) - surface->pole(i - 1, j);
                if (surface == &s ? dot(x, v) <= std::abs(dot(y, v)) + tol : dot(y, v) <= std::abs(dot(x, v)) + tol) return {};
            }
        }
    }
    auto f = fold.faces.front();
    auto q = projectPoint(t, pick);
    if (classifyPointOnFace(body, f, projectPoint(*body.face(f).surface, keep).point, tol) != PointLocation::Inside ||
        classifyPointOnFace(body, tool.faces.front(), q.point, tol) != PointLocation::Inside ||
        distance(q.point, t.point(u, q.v)) <= tol)
        throw std::domain_error("Tra facce: scegli i lembi lontano dalla cucitura curva.");
    auto selected = tool;
    if (q.u < u)
        selected.x.hi = u;
    else
        selected.x.lo = u;
    auto part = rebuildStrip(body, selected);
    BodyHistory trim, sew, fillet;
    auto retained = facesAsSheet(body, {f}, &trim);
    auto joined = sewSheets({&retained, &part.body}, tol, false, &sew).body;
    std::vector<EdgeId> edges;
    for (auto e : joined.edges())
        if (!joined.isLaminar(e)) edges.push_back(e);
    if (edges.size() != 1 || joined.shells().size() != 1) return {};
    auto source = detail::transportHistory(sew, {&trim, &part.history});
    source.declareOrigins(EntityKind::Edge, edges.front().index,
                          {{0, EntityKind::Face, f.index, HistoryRelation::Generated},
                           {0, EntityKind::Face, tool.faces.front().index, HistoryRelation::Generated}});
    auto result = blendSurfaceChains(joined, edges, radius, chamfer, nullptr, &fillet, nullptr, false);
    if (result.shells().size() != 1 || result.faces().size() < 3)
        throw std::domain_error("Tra facce: raccordo incompleto sulla cucitura curva.");
    if (history) *history = detail::transportHistory(fillet, {&source});
    return result;
}
} // namespace
Body blendCrossingSheets(const Body &body, FaceId a, const Vec3 &keepA, FaceId b, const Vec3 &keepB, double radius,
                         BodyHistory *history, bool chamfer) {
    if (history) *history = {};
    if (!isFinite(keepA) || !isFinite(keepB) || !std::isfinite(radius) || radius <= linearResolution())
        throw std::domain_error("Tra facce: punti o raggio non validi.");
    if (!body.isSheet() || !body.contains(a) || !body.contains(b))
        throw std::domain_error("Tra facce: seleziona due facce distinte dello stesso corpo.");
    if (a == b) return blendSelfCrossing(body, a, keepA, keepB, radius, history, chamfer);

    const auto direct = [&] { return blendDistinctSheets(body, a, keepA, b, keepB, radius, history, chamfer); };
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
    if (body.face(a).shell != body.face(b).shell && (planeAtFold(body, b, left, pb) || planeAtFold(body, a, right, pa))) {
        const auto &fold = left.corner ? left : right;
        if (body.shell(body.face(fold.faces.front()).shell).faces.size() == 2) {
            std::vector<FaceId> keep;
            for (auto f : body.faces())
                if (f != fold.faces.back()) keep.push_back(f);
            BodyHistory trim, blend;
            auto reduced = facesAsSheet(body, keep, &trim);
            auto mapped = [&](FaceId f) {
                auto ids = trim.descendants(EntityKind::Face, 0, f.index);
                if (ids.size() != 1) throw std::domain_error("Tra facce: origine ambigua sulla piega.");
                return FaceId(ids.front());
            };
            auto result = blendDistinctSheets(reduced, mapped(a), keepA, mapped(b), keepB, radius, &blend, chamfer);
            if (history) *history = detail::transportHistory(blend, {&trim});
            return result;
        }
    }
    if (!pa && !pb) {
        if (auto r = curvedFold(body, left, right, keepA, keepB, radius, history, chamfer)) return std::move(*r);
        if (auto r = curvedFold(body, right, left, keepB, keepA, radius, history, chamfer)) return std::move(*r);
    }
    if (!left.overlap && !right.overlap) {
        // Conserva la suddivisione originale quando non interferisce col raggio.
        try {
            // In prossimità della piega inizializza il calcolo dal piano
            // in entrambi gli ordini di selezione. Il contatto limite non
            // deve produrre una lamina residua di larghezza numerica.
            if (left.corner && pb) return blendDistinctSheets(body, b, keepB, a, keepA, radius, history, chamfer);
            return direct();
        } catch (const std::domain_error &) {
        }
    }
    for (auto f : left.faces)
        if (std::find(right.faces.begin(), right.faces.end(), f) != right.faces.end())
            throw std::domain_error("Tra facce: le selezioni appartengono alla stessa fascia.");
    auto attempt = [&]() -> Body {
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
        auto result = blendDistinctSheets(rebuilt, mapped(a), keepA, mapped(b), keepB, radius, &stage, chamfer, left.corner || right.corner);
        if (!consumedCorner(result, left) || !consumedCorner(result, right))
            throw std::domain_error("Tra facce: la piega angolare non è interamente assorbita dal raccordo.");
        auto combined = detail::transportHistory(stage, {&origin});
        if (!other.empty()) {
            BodyHistory restHistory, collection;
            auto rest = facesAsSheet(body, other, &restHistory);
            result = Body::collect({&result, &rest}, &collection);
            combined = detail::transportHistory(collection, {&combined, &restHistory});
        }
        if (history) *history = std::move(combined);
        return result;
    };
    try {
        return attempt();
    } catch (const std::domain_error &) {
        if (bool(left.corner) == bool(right.corner)) throw;
        if (!transitionStrip(left.corner ? left : right, radius, left.corner ? pb : pa)) throw;
        return attempt();
    }
}
} // namespace ForgeCad::Kernel

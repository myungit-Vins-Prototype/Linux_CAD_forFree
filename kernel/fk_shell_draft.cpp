#include "fk_cap_sector.h"
#include "fk_transform.h"
#include "fk_pcurve.h"
#include "fk_curve_algo.h"
#include "fk_draft_triangle.h"
#include "fk_sheet.h"
#include "fk_cap_offset.h"
#include "fk_shell_draft.h"
#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_boolean.h"
#include "fk_bspline_surface.h"
#include "fk_draft.h"
#include "fk_exchange.h"
#include "fk_extrude.h"
#include "fk_history_tools.h"
#include "fk_offset.h"
#include "fk_precision.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
using Supports = std::pair<int, int>;
Supports pairOf(int a, int b) { return std::minmax(a, b); }
struct Unsupported {};
void requireSupport(bool condition) {
    if (!condition) throw Unsupported{};
}

Vec3 outward(const Face &face) { return face.surface->normal(0, 0) * (face.sense ? 1. : -1.); }

std::vector<FaceId> neighbours(const Body &b, FaceId f) {
    std::vector<FaceId> ids;
    requireSupport(b.face(f).loops.size() == 1);
    for (auto fin : b.loopFins(b.face(f).loops.front())) ids.push_back(b.finFace(b.otherFin(fin)));
    return ids;
}

// Sezione estrema di un cono ritagliato da un cilindro sulla base larga.
// Anche oltre l'apice apparente può restare una lente fra due arresti
// sulla stessa generatrice. La sua presenza dipende dal massimo di
// X - m rho, non dal solo raggio al contatto cilindro-fianco.
struct Lens {
    FaceId cone, cylinder, back;
    Vec3 center, x, y, z;
    double angle, radius, rho, dx, first, last;
};

void insertLens(RawModel &model, const Lens &lens, int cylinder, int back) {
    const Vec3 o = lens.center, x = lens.x, y = lens.y, z = lens.z;
    const double a = lens.angle, r = lens.radius, R = lens.rho, dx = lens.dx, lo = lens.first, hi = lens.last;
    const auto at = [&](double u) {
        const double h = -r * std::sin(u), d = dx + r * std::cos(u), rho = R - h * std::tan(a);
        requireSupport(rho > linearResolution() && rho + d > 0.);
        return o + d * x + h * z + std::sin(.5 * (u + a)) * std::sqrt(2. * r * (rho + d) / std::cos(a)) * y;
    };
    auto &wall = model.faces.at(back).loops.front(), &arc = model.faces.at(cylinder).loops.front();
    int edge = -1;
    for (auto &i : wall)
        for (auto &j : arc)
            if (i.edge == j.edge) {
                requireSupport(edge < 0);
                edge = i.edge;
            }
    requireSupport(edge >= 0);
    const auto original = model.edges.at(edge);
    requireSupport(original.curve->type() == CurveType::Ellipse || original.curve->type() == CurveType::Circle);
    auto curve = original.curve;
    auto bound = [&](double t) { return dot(curve->point(t) - o, z); };
    auto domain = original.range;
    const bool increasing = bound(domain.hi) > bound(domain.lo);
    auto parameter = [&](const Vec3 &p) {
        double u = domain.lo, v = domain.hi;
        for (int i = 0; i < 60; ++i) {
            double q = .5 * (u + v);
            if ((bound(q) < dot(p - o, z)) == increasing)
                u = q;
            else
                v = q;
        }
        requireSupport(distance(curve->point(v), p) <= linearResolution());
        return v;
    };
    const auto p = at(increasing ? hi : lo), q = at(increasing ? lo : hi);
    double u = parameter(p), v = parameter(q);
    requireSupport(domain.lo < u && u < v && v < domain.hi && distance(p, q) > linearResolution());
    auto seam = fitCurve([&](double t) { return at(increasing ? hi - t * (hi - lo) : lo + t * (hi - lo)); }, {0., 1.}, {},
                         marchingFitTolerance());
    const int first = int(model.points.size()), last = first + 1;
    model.points.push_back(p);
    model.points.push_back(q);
    const int tail = int(model.edges.size()), rail = tail + 1, trim = tail + 2;
    model.edges[edge] = {original.start, first, curve, true, {domain.lo, u}};
    model.edges.push_back({last, original.end, curve, true, {v, domain.hi}});
    model.edges.push_back({first, last, std::make_shared<Line<3>>(p, q - p), true, {0., distance(p, q)}});
    model.edges.push_back({first, last, seam, true, {0., 1.}});
    auto split = [&](std::vector<RawFin> &loop, int middle) {
        auto it = std::find_if(loop.begin(), loop.end(), [&](const RawFin &fin) { return fin.edge == edge; });
        requireSupport(it != loop.end());
        const bool forward = it->sense;
        loop.insert(loop.erase(it), {{forward ? edge : tail, forward}, {middle, forward}, {forward ? tail : edge, forward}});
        return forward;
    };
    const bool forward = split(wall, rail);
    requireSupport(split(arc, trim) != forward);
    auto support = std::make_shared<ConicalSurface>(Frame3(o, z, x), -a, R);
    model.faces.push_back({support, true, {{{trim, forward}, {rail, !forward}}}});
}

// Arresto all'unica radice semplice di q-t. Se resta la parte
// adiacente al cono, sostituire la cucitura cono-cilindro con il
// settore circolare e le due isoparametriche fino al polo comune.
struct Pinch {
    int patch, cone, cylinder, plane;
    bool reverse;
    std::shared_ptr<const BSplineSurface> surface;
};

void insertPinch(RawModel &model, const Pinch &item, const std::map<int, int> &faces) {
    auto loop = [&](int origin) -> std::vector<RawFin> & {
        requireSupport(faces.count(origin));
        return model.faces.at(faces.at(origin)).loops.front();
    };
    auto common = [&](int a, int b) {
        int found = -1;
        for (auto &u : loop(a))
            for (auto &v : loop(b))
                if (u.edge == v.edge) {
                    requireSupport(found < 0);
                    found = u.edge;
                }
        requireSupport(found >= 0);
        return found;
    };
    const int seam = common(item.cone, item.cylinder), side = common(item.cone, item.plane);
    const int trim = common(item.cylinder, item.plane);
    const auto &s = *item.surface;
    const double x = item.reverse ? 1. : 0., y = 1. - x;
    const auto old = model.edges[seam];
    auto &rail = model.edges[side], &tail = model.edges[trim];
    auto has = [](const RawEdge &e, int v) { return e.start == v || e.end == v; };
    const int b = has(rail, old.start) ? old.start : old.end, a = b == old.start ? old.end : old.start;
    requireSupport(has(rail, b) && has(tail, b) && distance(model.points[a], s.point(y, 0.)) <= linearResolution());
    model.points[b] = s.point(x, 0.);
    const int pole = int(model.points.size());
    const auto tip = s.point(x, 1.);
    model.points.push_back(tip);
    const auto first = model.points[rail.start], last = model.points[rail.end];
    requireSupport(rail.curve->type() == CurveType::Line && norm(last - first) > linearResolution());
    rail.curve = std::make_shared<Line<3>>(first, last - first);
    rail.range = {0., norm(last - first)};
    const auto foot = projectPoint(*tail.curve, tip, tail.range);
    requireSupport(foot.distance <= linearResolution());
    if (tail.start == b) {
        tail.start = pole;
        tail.range.lo = foot.parameter;
    } else {
        tail.end = pole;
        tail.range.hi = foot.parameter;
    }
    requireSupport(tail.range.length() > 0.);
    const int planeArc = int(model.edges.size()), bigArc = planeArc + 1;
    model.edges[seam] = {x == 0. ? b : a, x == 0. ? a : b, s.vIso(0.), true, {0., 1.}};
    model.edges.push_back({b, pole, s.uIso(x), true, {0., 1.}});
    model.edges.push_back({a, pole, s.uIso(y), true, {0., 1.}});
    for (auto &u : loop(item.cone)) {
        if (u.edge == seam) u = RawFin(seam, false);
        if (u.edge == side) u = RawFin(side, u.sense);
    }
    for (auto &u : loop(item.cylinder))
        if (u.edge == seam) u = RawFin(bigArc, y == 0.);
    auto &wall = loop(item.plane);
    auto pos = std::find_if(wall.begin(), wall.end(), [&](const RawFin &f) { return f.edge == side; });
    requireSupport(pos != wall.end());
    const bool arriving = (pos->sense ? model.edges[side].end : model.edges[side].start) == b;
    *pos = RawFin(side, pos->sense);
    wall.insert(arriving ? pos + 1 : pos, RawFin(planeArc, arriving));
    const auto line = [](Vec2 a, Vec2 d) { return std::make_shared<Line<2>>(a, d); };
    model.faces.push_back({item.surface,
                           true,
                           {{{seam, true, line({0, 0}, {1, 0})},
                             {x == 1. ? planeArc : bigArc, true, line({1, 0}, {0, 1})},
                             {x == 0. ? planeArc : bigArc, false, line({0, 0}, {0, 1})}}}});
}

// Nel caso opposto sopravvive la parte sul cilindro minore.
// I suoi estremi possono essere due arresti, oppure un arresto
// e il taglio su un altro fianco (eventualmente raccordato).
struct Tail {
    Pinch corner;
    int base, small;
    ChannelFrame frame;
    SurfacePtr support;
};

void insertTail(RawModel &model, const std::vector<Tail> &ends, const std::map<int, int> &faces,
                std::vector<int> &origins) {
    const auto &item = ends.front();
    const auto &g = item.frame;
    requireSupport(faces.count(item.corner.plane) && faces.count(item.base));
    for (const auto &t : ends)
        requireSupport(faces.count(t.corner.cylinder));
    const auto flat = faces.at(item.corner.plane), cap = faces.at(item.base);
    auto loop = [&](int f) -> std::vector<RawFin> & {
        requireSupport(model.faces.at(f).loops.size() == 1);
        return model.faces[f].loops.front();
    };
    auto common = [&](int a, int b) {
        int found = -1;
        for (auto &u : loop(a))
            for (auto &v : loop(b))
                if (u.edge == v.edge) {
                    requireSupport(found < 0);
                    found = u.edge;
                }
        requireSupport(found >= 0);
        return found;
    };
    auto use = [&](int face, int edge) -> RawFin & {
        auto &l = loop(face);
        auto it = std::find_if(l.begin(), l.end(), [&](const RawFin &f) { return f.edge == edge; });
        requireSupport(it != l.end());
        return *it;
    };
    auto across = [&](int face, int edge) {
        for (int i = 0; i < int(model.faces.size()); ++i)
            if (i != face)
                for (auto &f : loop(i))
                    if (f.edge == edge) return i;
        throw Unsupported{};
    };
    auto vertex = [&](Vec3 p) {
        model.points.push_back(p);
        return int(model.points.size()) - 1;
    };
    const auto has = [](const RawEdge &e, int v) { return e.start == v || e.end == v; };
    auto other = [&](int e, int v) {
        auto &edge = model.edges[e];
        requireSupport(has(edge, v));
        return edge.start == v ? edge.end : edge.start;
    };
    auto outgoing = [&](int f, int old, int v) {
        for (auto u : loop(f))
            if (u.edge != old && has(model.edges[u.edge], v)) return u.edge;
        throw Unsupported{};
    };
    auto straight = [&](int id, int old, int v) {
        auto &e = model.edges[id];
        requireSupport(e.curve->type() == CurveType::Line && has(e, old));
        (e.start == old ? e.start : e.end) = v;
        auto p = model.points[e.start], d = model.points[e.end] - p;
        requireSupport(norm(d) > linearResolution() && dot(d, e.curve->derivative(e.range.lo)) > 0.);
        e.curve = std::make_shared<Line<3>>(p, d);
        e.range = {0., norm(d)};
        for (auto &face : model.faces)
            for (auto &f : face.loops.front())
                if (f.edge == id) f = RawFin(id, f.sense);
    };
    auto add = [&](int i, int j, CurvePtr<3> c) {
        model.edges.push_back({i, j, c, true, {0., 1.}});
        return int(model.edges.size()) - 1;
    };
    // Inserire soltanto tra estremi noti nel ciclo orientato.
    const auto link = [&](int f, int edge) {
        auto &l = loop(f);
        const auto &e = model.edges[edge];
        for (size_t i = 0; i < l.size(); ++i) {
            const auto &u = l[i], &v = l[(i + 1) % l.size()];
            const auto &a = model.edges[u.edge], &b = model.edges[v.edge];
            const int p = u.sense ? a.end : a.start, q = v.sense ? b.start : b.end;
            if (p == q || !has(e, p) || !has(e, q)) continue;
            l.emplace(l.begin() + i + 1, edge, e.start == p);
            return;
        }
        throw Unsupported{};
    };
    const int rail = common(flat, cap);
    const auto original = model.edges[rail];
    const int top = int(model.edges.size());
    model.edges.push_back(original);
    const bool capSense = use(cap, rail).sense;
    use(cap, rail) = RawFin(top, capSense);
    const int small = int(model.faces.size());
    model.faces.push_back({item.support, true, {{{rail, capSense}, {top, !capSense}}}});
    origins.push_back(item.small);
    int seen = 0;
    for (auto v : {original.start, original.end}) {
        const int e = outgoing(flat, rail, v), k = across(flat, e), c = outgoing(cap, top, v);
        requireSupport(across(cap, c) == k);
        const auto it =
            std::find_if(ends.begin(), ends.end(), [&](const Tail &t) { return faces.at(t.corner.cylinder) == k; });
        if (it != ends.end()) {
            ++seen;
            const auto &patch = it->corner;
            const auto &s = *patch.surface;
            const double x = patch.reverse ? 1. : 0., y = 1. - x;
            const int tip = vertex(s.point(x, 0.)), b = vertex(s.point(y, 1.));
            model.points[v] = s.point(x, 1.);
            auto &tail = model.edges[e];
            const auto foot = projectPoint(*tail.curve, model.points[tip], tail.range);
            requireSupport(foot.distance <= linearResolution());
            if (tail.start == v) {
                tail.start = tip;
                tail.range.lo = foot.parameter;
            } else {
                tail.end = tip;
                tail.range.hi = foot.parameter;
            }
            requireSupport(tail.range.length() > 0.);
            straight(c, v, b);
            straight(top, v, b);
            const int a1 = add(tip, v, s.uIso(x)), a2 = add(tip, b, s.uIso(y));
            const int end = add(x == 0. ? v : b, x == 0. ? b : v, s.vIso(1.));
            link(flat, a1);
            link(k, a2);
            link(small, end);
            // Sul cilindro residuo uno scarto lineare e si traduce in
            // una rotazione e/r. Controllare anche la parametrizzazione
            // angolare quando lo spessore è quasi pari al raggio.
            auto &contact = use(small, end);
            const auto &cyl = static_cast<const CylindricalSurface &>(*item.support);
            const auto &edge = model.edges[end];
            const double budget = std::min(pCurveTolerance(), .1 * linearResolution() * cyl.radius());
            contact.pcurve = fitPCurve(cyl, edge.curve, edge.range, budget, &contact.pcurveTolerance);
            requireSupport(contact.pcurve && contact.pcurveTolerance <= budget);
            const auto line = [](Vec2 a, Vec2 d) { return std::make_shared<Line<2>>(a, d); };
            model.faces.push_back({patch.surface,
                                   true,
                                   {{{end, false, line({0, 1}, {1, 0})},
                                     {x == 0. ? a1 : a2, false, line({0, 0}, {0, 1})},
                                     {x == 1. ? a1 : a2, true, line({1, 0}, {0, 1})}}}});
            origins.push_back(patch.patch);
        } else {
            const auto &s = static_cast<const CylindricalSurface &>(*item.support);
            const auto radius = s.radius(), a = g.angle;
            auto at = [&](double u, double w = 1.) {
                return s.frame().origin() + (radius / w) * (std::cos(u) * g.x + std::sin(u) * g.z);
            };
            int stop = k, edge = c, start = v;
            double lo = a;
            if (const auto *cone = dynamic_cast<const ConicalSurface *>(model.faces[k].surface.get())) {
                // Il cilindro parte dalla generatrice sul primo fianco,
                // incontra il secondo poi prosegue fino al piano di testa.
                start = other(c, v);
                edge = outgoing(cap, c, start);
                stop = across(cap, edge);
                const auto second = common(k, stop);
                requireSupport(has(model.edges[second], start));
                const auto &f = cone->frame();
                requireSupport(norm(cross(f.zDir(), g.z)) <= angularResolution());
                const auto y = -1. * g.y;
                const auto d = s.frame().origin() - f.origin();
                const auto origin = f.origin() + dot(d, g.z) * g.z;
                const double r = cone->referenceRadius() + dot(d, f.zDir()) * std::tan(cone->semiAngle());
                const double dx = dot(d, g.x);
                requireSupport(dx < 0. && dx > -radius &&
                               std::abs(dx + radius / std::cos(a) - r) <= linearResolution());
                lo = std::acos(-dx / radius);
                requireSupport(lo > a && lo < kHalfPi);
                const auto point = [&](double u) {
                    const double theta = a + (lo - a) * u;
                    const double h = radius * std::sin(theta), x = dx + radius * std::cos(theta);
                    const double rho = r - h * std::tan(a);
                    requireSupport(rho > linearResolution() && rho + x > 0.);
                    return origin + h * g.z + x * g.x +
                           std::sin(.5 * (theta - a)) * std::sqrt(2. * radius * (rho + x) / std::cos(a)) * y;
                };
                model.points[v] = point(0.);
                model.points[start] = point(1.);
                straight(e, v, v);
                straight(second, start, start);
                const bool forward = model.edges[c].start == v;
                auto seam = fitCurve(point, {0., 1.}, {}, marchingFitTolerance());
                model.edges[c] = {v, start, seam, true, {0., 1.}};
                use(k, c) = RawFin(c, use(k, c).sense == forward);
                auto &rim = loop(cap);
                rim.erase(std::find_if(rim.begin(), rim.end(), [&](const RawFin &u) { return u.edge == c; }));
                straight(top, v, start);
                link(small, c);
            }
            const auto *back = dynamic_cast<const Plane *>(model.faces[stop].surface.get());
            requireSupport(back);
            const auto n = back->normal(0, 0);
            const auto project = [&](Vec3 p) {
                requireSupport(std::abs(dot(n, g.y)) > angularResolution());
                return p + g.y * (dot(back->frame().origin() - p, n) / dot(n, g.y));
            };
            const double w = std::cos(.5 * (kHalfPi - lo));
            const auto p = project(at(lo)), q = project(at(kHalfPi)), m = project(at(.5 * (kHalfPi + lo), w));
            const int b = vertex(q);
            if (v == start) {
                model.points[v] = p;
                straight(e, v, v);
            } else
                requireSupport(distance(model.points[start], p) <= linearResolution());
            straight(edge, start, b);
            straight(top, start, b);
            const auto arc = std::make_shared<BSplineCurve<3>>(
                2, std::vector<double>{0, 0, 0, 1, 1, 1}, std::vector<Vec3>{p, m, q}, std::vector<double>{1., w, 1.});
            const int end = add(start, b, arc);
            link(stop, end);
            link(small, end);
        }
    }
    requireSupport(seen == int(ends.size()));
    straight(rail, original.start, original.start);
}

// I due cilindri si incontrano su un'ellisse. Se il raccordo si
// esaurisce a metà strada resta il triangolo fra cono e polo, oppure
// una lente tra il nuovo polo e il vecchio se il cono è già esaurito.
struct TriangleStop {
    int patch, cone, cylinder[2], base;
    bool lens;
    bool sense;
    std::shared_ptr<const BSplineSurface> surface;
};

void insertTriangleStop(RawModel &model, const TriangleStop &item, const std::map<int,int> &faces) {
    auto loop = [&](int origin) -> std::vector<RawFin> & {
        requireSupport(faces.count(origin));
        auto &loops = model.faces.at(faces.at(origin)).loops;
        requireSupport(loops.size() == 1);
        return loops.front();
    };
    auto common = [&](int a, int b) {
        int found = -1;
        for (const auto &u : loop(a))
            for (const auto &v : loop(b))
                if (u.edge == v.edge) {
                    requireSupport(found < 0);
                    found = u.edge;
                }
        requireSupport(found >= 0);
        return found;
    };
    // La mitra e il suo estremo sono univoci per incidenza. Il contatto
    // con il cono individua il piede, quello con la base la vecchia punta.
    const int trim = common(item.cylinder[0],item.cylinder[1]);
    const int support = item.lens ? item.base : item.cone;
    int seam[2] = {common(support,item.cylinder[0]),common(support,item.cylinder[1])};
    const auto touches = [&](int vertex) {
        for (int id : seam) {
            const auto &arc = model.edges[id];
            if (arc.start != vertex && arc.end != vertex) return false;
        }
        return true;
    };
    auto &tail = model.edges[trim];
    const bool atStart = touches(tail.start);
    requireSupport(atStart != touches(tail.end));
    const int tip = atStart ? tail.start : tail.end;
    const auto &s = *item.surface;
    const double v = item.lens ? 0. : 1.;
    const Vec3 pole = s.point(0.,v);
    requireSupport(distance(pole,s.point(1.,v)) <= linearResolution());
    const auto projected = projectPoint(*tail.curve,pole,tail.range);
    requireSupport(projected.distance <= linearResolution());
    (atStart ? tail.range.lo : tail.range.hi) = projected.parameter;
    requireSupport(tail.range.length() > 0.);
    const auto line = [](Vec2 a,Vec2 d) { return std::make_shared<Line<2>>(a,d); };
    std::vector<RawFin> contour;
    if (item.lens) {
        // La lente conserva la punta sulla base. Inserire un vertice
        // distinto per il nuovo polo lungo la mitra fra i cilindri.
        const int fresh = int(model.points.size());
        model.points.push_back(pole);
        (atStart ? tail.start : tail.end) = fresh;
        for (int k : {0,1}) {
            requireSupport(distance(model.points[tip],s.point(k,1.)) <= linearResolution());
            auto &rim = loop(item.cylinder[k]);
            auto it = std::find_if(rim.begin(),rim.end(),[&](const auto &fin) { return fin.edge == trim; });
            requireSupport(it != rim.end());
            const bool sense = item.sense != (k == 1);
            requireSupport(sense == (it->sense != atStart));
            *it = RawFin(trim,it->sense);
            seam[k] = int(model.edges.size());
            model.edges.push_back({fresh,tip,s.uIso(k),true,{0.,1.}});
            rim.insert(it+int(sense),RawFin(seam[k],sense));
        }
    } else {
        // Sostituire le due cuciture col cono con il piede e le due
        // isocurve di contatto, riutilizzando il vertice della mitra.
        model.points[tip] = pole;
        int foot[2];
        for (int k : {0,1}) {
            auto &arc = model.edges[seam[k]];
            foot[k] = arc.start == tip ? arc.end : arc.start;
            requireSupport(distance(model.points[foot[k]],s.point(k,0.)) <= linearResolution());
            arc = {foot[k],tip,s.uIso(k),true,{0.,1.}};
            for (auto &fin : loop(item.cylinder[k])) {
                if (fin.edge == seam[k]) fin = RawFin(seam[k],item.sense != (k == 1));
                if (fin.edge == trim) fin = RawFin(trim,fin.sense);
            }
        }
        const int bottom = int(model.edges.size());
        model.edges.push_back({foot[0],foot[1],s.vIso(0.),true,{0.,1.}});
        auto &cone = loop(item.cone);
        for (auto &fin : cone)
            if (fin.edge == seam[0]) fin = RawFin(bottom,!item.sense);
        cone.erase(std::remove_if(cone.begin(),cone.end(),[&](const RawFin &fin){return fin.edge==seam[1];}),cone.end());
        contour.emplace_back(bottom,item.sense,line({0,0},{1,0}));
    }
    const int right = item.sense ? 1 : 0, left = 1-right;
    contour.emplace_back(seam[right],true,line({double(right),0},{0,1}));
    contour.emplace_back(seam[left],false,line({double(left),0},{0,1}));
    model.faces.push_back({item.surface,item.sense,{std::move(contour)}});
}

Body restoreTrims(const Body &b, const std::vector<Lens> &lenses, const std::vector<Pinch> &pinches,
                  const std::map<int, std::vector<Tail>> &tails, std::map<int, int> &parents, const std::vector<TriangleStop> &stops) {
    RawModel model;
    std::map<int, int> points, edges, faces;
    std::vector<int> origins;
    for (auto id : b.vertices()) {
        points.emplace(id.index, int(model.points.size()));
        model.points.push_back(b.vertex(id).point);
    }
    for (auto id : b.edges()) {
        const auto &e = b.edge(id);
        edges.emplace(id.index, int(model.edges.size()));
        model.edges.push_back({points.at(b.edgeStart(id).index), points.at(b.edgeEnd(id).index), e.curve, true, e.range});
    }
    for (auto id : b.faces()) {
        const auto &f = b.face(id);
        int parent = parents.at(id.index);
        faces.emplace(parent, int(model.faces.size()));
        origins.push_back(parent);
        RawFace face{f.surface, f.sense, {}};
        for (auto loop : f.loops) {
            face.loops.emplace_back();
            for (auto use : b.loopFins(loop)) {
                const auto &fin = b.fin(use);
                face.loops.back().emplace_back(edges.at(fin.edge.index), fin.sense, fin.pcurve, fin.pcurveTolerance);
            }
        }
        model.faces.push_back(std::move(face));
    }
    for (const auto &lens : lenses) {
        insertLens(model, lens, faces.at(lens.cylinder.index), faces.at(lens.back.index));
        origins.push_back(lens.cone.index);
    }
    for (const auto &pinch:pinches) {
        insertPinch(model,pinch,faces);
        origins.push_back(pinch.patch);
    }
    for (const auto &item:stops){
        insertTriangleStop(model,item,faces);
        origins.push_back(item.patch);
    }
    for (const auto &[id,ends]:tails) insertTail(model,ends,faces,origins);
    AssemblyMap map;
    auto result = assembleBody(model, !b.isSheet(), nullptr, &map);
    parents.clear();
    for (std::size_t i = 0; i < origins.size(); ++i) {
        requireSupport(map.faces.at(i).valid());
        parents.emplace(map.faces[i].index, origins[i]);
    }
    return result;
}

struct ActiveCap {};
struct ChannelPinch {};
struct FoldedCap {};

bool wholeCap(const Body &body, const Face &face) {
    if (face.loops.size() != 1 || body.loopFins(face.loops.front()).size() != 3)
        return false;
    const auto ang = angularResolution();
    int mask = 0;
    for (auto fin : body.loopFins(face.loops.front())) {
        const auto &use = body.fin(fin);
        const auto &edge = body.edge(use.edge);
        if (!use.pcurve || use.pcurve->type() != CurveType::Line)
            return false;
        const auto a = use.pcurve->point(edge.range.lo), b = use.pcurve->point(edge.range.hi);
        const auto side = [&](int dim, double value) {
            return std::abs(a[dim] - value) <= ang && std::abs(b[dim] - value) <= ang &&
                   std::abs(std::min(a[1 - dim], b[1 - dim])) <= ang &&
                   std::abs(std::max(a[1 - dim], b[1 - dim]) - 1.) <= ang;
        };
        if (side(0, 0.))
            mask |= 1;
        if (side(0, 1.))
            mask |= 2;
        if (side(1, 0.))
            mask |= 4;
    }
    return mask == 7;
}

// Per la parallela interna S-tN il Jacobiano relativo è negativo
// quando det(I+t II) < 0, con I, II forme fondamentali e normale
// uscente. Un solo punto interno basta a dimostrare il ripiegamento.
// L'assenza di un testimone non certifica la regolarità: resta il
// controllo sull'intero dominio in CapOffsetSurface.
bool foldedInside(const Body &body, const Face &face, double t) {
    if (!wholeCap(body, face))
        return false;
    const auto &s = *face.surface;
    // Le direzioni principali possono variare rapidamente vicino al
    // polo. Avvicinarsi dall'interno senza valutare la singolarità.
    for (double dv : {.5, .25, .125, .0625, .03125, .015625, .00390625, .0009765625})
        for (double u : {.5, .25, .125, .0625, .015625, .00390625, .0009765625}) {
            Vec3 jet[9];
            s.evaluate(u, 1. - dv, 2, jet);
            auto d = [&](int i, int j) { return jet[Surface::derivativeIndex(i, j, 2)]; };
            const auto x = d(1, 0), y = d(0, 1), normal = cross(x, y);
            double area = norm(normal);
            if (!(area > angularResolution() * norm(x) * norm(y)))
                continue;
            const auto n = (face.sense ? 1. : -1.) * normal / area;
            const auto a = dot(x, x) + t * dot(n, d(2, 0)), b = dot(x, y) + t * dot(n, d(1, 1)),
                       c = dot(y, y) + t * dot(n, d(0, 2));
            if (a * c - b * b < -angularResolution() * (area * area + std::abs(a * c) + b * b))
                return true;
        }
    return false;
}

// La sola adiacenza a due cilindri non certifica la forma di una pezza
// libera. Per contrarla riconoscere la rete omogenea di draftedCap,
// compreso il polo comune. Un toro deve avere lo stesso asse del cono.
void checkCorner(const Body &b, FaceId patch, const ConicalSurface &cone, FaceId base, Vec3 x, Vec3 y, double r) {
    const auto &face = b.face(patch);
    const auto &frame = cone.frame();
    const auto z = outward(b.face(base));
    const auto o = frame.origin() + z * (dot(b.face(base).surface->point(0, 0) - frame.origin(), z) - r);
    const double a = dot(z, frame.zDir()) > 0. ? -cone.semiAngle() : cone.semiAngle();
    const double rho = cone.referenceRadius() - (dot(o - frame.origin(), z) + r * std::sin(a)) * std::tan(a);
    const double delta = rho - r * std::cos(a);
    const double eps = linearResolution();
    requireSupport(face.sense && rho > eps);
    if (face.surface->type() == SurfaceType::Torus) {
        const auto &t = static_cast<const ToroidalSurface &>(*face.surface);
        requireSupport(distance(t.frame().origin(), o) <= eps && norm(cross(t.frame().zDir(), z)) <= angularResolution() &&
                       std::abs(delta - t.majorRadius()) <= eps && std::abs(r - t.minorRadius()) <= eps);
        return;
    }
    const auto &s = static_cast<const BSplineSurface &>(*face.surface);
    requireSupport(!s.isUPeriodic() && !s.isVPeriodic() && s.uBreakpoints(s.uDomain()).size() == 2 &&
                   s.vBreakpoints(s.vDomain()).size() == 2);
    requireSupport(s.uDegree() == 2 && s.vDegree() == 2 && s.uPoleCount() == 3 && s.vPoleCount() == 3);
    const CapSector sector(x,y);
    if (dot(cross(x, y), z) < 0.) std::swap(x, y);
    const double mid = delta + r * (1. - std::sin(a)) / std::cos(a);
    const double w = std::cos(.5 * (kHalfPi - a));
    requireSupport(mid > std::max(0., sector.length * delta) + eps);
    for (int i = 0; i < 3; ++i) {
        Vec3 u = i == 0 ? x : i == 1 ? sector.b : y;
        requireSupport(distance(s.pole(i, 0), o + z * r * std::sin(a) + rho * u) <= eps &&
                       distance(s.pole(i, 1), o + r * z + mid * u) <= eps &&
                       distance(s.pole(i, 2), o + delta * sector.b + r * z) <= eps);
        for (int j = 0; j < 3; ++j)
            requireSupport(std::abs(s.weight(i, j) - (i == 1 ? sector.weight : 1.) * (j == 1 ? w : 1.)) <=
                           angularResolution());
    }
}

// I piani seguono la storia dell'estrusione. La coppia di appoggi tangenti
// identifica il raccordo. Le quattro adiacenze identificano il toro.
std::map<int, int> identifyFaces(const Body &b, const Body &inner, const BodyHistory &stage,
                                 const std::map<int, int> &parents, const std::map<Supports, FaceId> &cones,
                                 const std::map<Supports, FaceId> &transverse, const std::vector<FaceId> &patches,
                                 const Vec3 &z, double sine) {
    const double eps = linearResolution(), ang = angularResolution();
    std::map<int, int> sources;
    for (auto id : inner.faces())
        if (inner.face(id).surface->type() == SurfaceType::Plane) {
            for (auto link : stage.origins(EntityKind::Face, id.index))
                if (link.kind == EntityKind::Face && parents.count(link.index))
                    requireSupport(sources.emplace(id.index, parents.at(link.index)).second);
        }
    requireSupport(sources.size() == parents.size());
    for (auto id : inner.faces()) {
        const auto &f = inner.face(id);
        auto type = f.surface->type();
        if (type != SurfaceType::Cylinder && type != SurfaceType::Cone) continue;
        std::set<int> rails;
        for (auto fin : inner.loopFins(f.loops.front())) {
            auto adj = inner.finFace(inner.otherFin(fin));
            if (inner.face(adj).surface->type() != SurfaceType::Plane) continue;
            const auto n = outward(inner.face(adj));
            if (type == SurfaceType::Cylinder) {
                auto &c = static_cast<const CylindricalSurface &>(*f.surface);
                if (std::abs(dot(n, c.frame().zDir())) > ang ||
                    std::abs(dot(n, inner.face(adj).surface->point(0, 0) - c.frame().origin()) - c.radius()) > eps)
                    continue;
            } else if (std::abs(dot(n, z) - sine) > ang)
                continue;
            rails.insert(sources.at(adj.index));
        }
        requireSupport(rails.size() == 2);
        auto k = pairOf(*rails.begin(), *rails.rbegin());
        const auto &rounds = type == SurfaceType::Cylinder ? transverse : cones;
        requireSupport(rounds.count(k));
        sources[id.index] = rounds.at(k).index;
    }
    for (auto id : inner.faces())
        if (!sources.count(id.index)) {
            requireSupport(inner.face(id).surface->type() == SurfaceType::Torus ||
                           inner.face(id).surface->type() == SurfaceType::Sphere ||
                           inner.face(id).surface->type() == SurfaceType::BSpline);
            std::set<int> ids;
            for (auto f : neighbours(inner, id)) ids.insert(sources.at(f.index));
            for (auto patch : patches) {
                std::set<int> orig;
                for (auto f : neighbours(b, patch)) orig.insert(f.index);
                if (ids == orig) requireSupport(sources.emplace(id.index, patch.index).second);
            }
            requireSupport(sources.count(id.index));
        }
    return sources;
}

void verifySupports(const Body &b, const Body &inner, const std::map<int, int> &sources,
                    const std::map<Supports, FaceId> &cones, const std::map<Supports, FaceId> &transverse,
                    const std::map<Supports, double> &vertical, const std::map<Supports, double> &horizontal, const Vec3 &z,
                    double angle, double t, const std::function<Vec3(FaceId)> &point, const std::set<int> &stopped, const std::vector<TriangleStop> &stops) {
    const double eps = linearResolution(), ang = angularResolution(), cosine = std::cos(angle);
    // Ogni supporto deve coincidere con il parallelo della propria origine.
    // Esclude anche propagazioni del Raggio su fianchi non richiesti.
    std::set<int> used;
    for (auto f : inner.faces()) {
        const auto &face = inner.face(f);
        const auto parent = FaceId(sources.at(f.index));
        const auto &source = b.face(parent);
        requireSupport(used.insert(parent.index).second && face.surface->type() == source.surface->type());
        const auto &s = *face.surface;
        switch (s.type()) {
        case SurfaceType::Plane: {
            auto n = outward(face);
            requireSupport(distance(n, outward(source)) <= ang && std::abs(dot(n, point(parent) - s.point(0, 0))) <= eps);
            for (auto v : inner.vertices()) requireSupport(dot(n, inner.vertex(v).point - point(parent)) <= eps);
            break;
        }
        case SurfaceType::Cone: {
            const auto &a = static_cast<const ConicalSurface &>(s),
                       &c = static_cast<const ConicalSurface &>(*source.surface);
            auto d = a.frame().origin() - c.frame().origin();
            requireSupport(face.sense && norm(cross(a.frame().zDir(), z)) <= ang && norm(cross(d, z)) <= eps &&
                           std::abs(a.semiAngle() * dot(a.frame().zDir(), z) + angle) <= ang &&
                           std::abs(a.referenceRadius() - c.referenceRadius() + dot(d, z) * std::tan(angle) + t / cosine) <=
                               eps);
            break;
        }
        case SurfaceType::Cylinder: {
            const auto &a = static_cast<const CylindricalSurface &>(s),
                       &c = static_cast<const CylindricalSurface &>(*source.surface);
            auto axis = c.frame().zDir();
            requireSupport(face.sense && norm(cross(a.frame().zDir(), axis)) <= ang &&
                           norm(cross(a.frame().origin() - c.frame().origin(), axis)) <= eps &&
                           std::abs(a.radius() - c.radius() + t) <= eps);
            break;
        }
        case SurfaceType::Sphere: {
            const auto &a = static_cast<const SphericalSurface &>(s);
            const auto &c = static_cast<const SphericalSurface &>(*source.surface);
            requireSupport(face.sense && source.sense && distance(a.frame().origin(),c.frame().origin())<=eps &&
                           std::abs(a.radius()-c.radius()+t)<=eps);
            break;
        }
        case SurfaceType::Torus: {
            const auto &a = static_cast<const ToroidalSurface &>(s),
                       &c = static_cast<const ToroidalSurface &>(*source.surface);
            requireSupport(face.sense && distance(a.frame().origin(), c.frame().origin()) <= eps &&
                           norm(cross(a.frame().zDir(), z)) <= ang && std::abs(a.majorRadius() - c.majorRadius()) <= eps &&
                           std::abs(a.minorRadius() - c.minorRadius() + t) <= eps);
            break;
        }
        case SurfaceType::BSpline: {
            // La rete del canale o il contorno della calotta sono
            // già stati verificati prima di controllare gli appoggi.
            const bool lens=std::any_of(stops.begin(),stops.end(),[&](const auto &v){
                return v.lens&&v.patch==parent.index;
            });
            const auto expected=lens?2:stopped.count(parent.index)?3:neighbours(b,parent).size();
            requireSupport((face.sense || static_cast<const BSplineSurface &>(s).vDegree()==triangleChannelDegree) &&
                           neighbours(inner,f).size()==expected);
            break;
        }
        default:
            requireSupport(false);
        }
    }
    for (auto e : inner.edges()) requireSupport(inner.edge(e).tolerance <= eps);
    for (auto id : stopped) requireSupport(used.count(id));
    for (auto &entry : vertical) requireSupport(used.count(cones.at(entry.first).index));
    for (auto &entry : horizontal) requireSupport(used.count(transverse.at(entry.first).index));
}

void checkNet(const BSplineSurface &source, const BSplineSurface &basis) {
    // L'offset cucito prolunga il supporto fino alla finestra delle
    // pcurve. Confrontare sulla stessa finestra, in coordinate omogenee
    // normalizzate per il massimo peso (il fattore comune è arbitrario).
    for (auto d : {source.uDomain(),source.vDomain()})
        requireSupport(std::abs(d.lo)<=angularResolution() && std::abs(d.hi-1.)<=angularResolution());
    const auto expected=extendBSplineSurface(basis,source.uDomain(),source.vDomain());
    requireSupport(source.uDegree()==expected.uDegree() && source.vDegree()==expected.vDegree() &&
                   source.uKnots()==expected.uKnots() && source.vKnots()==expected.vKnots() &&
                   source.uPoleCount()==expected.uPoleCount() && source.vPoleCount()==expected.vPoleCount());
    auto scale=[](const BSplineSurface &s) {
        double w=0.;
        for (int i=0;i<s.uPoleCount();++i)
            for (int j=0;j<s.vPoleCount();++j) w=std::max(w,s.weight(i,j));
        return w;
    };
    const double w=scale(source), e=scale(expected);
    for (int i=0;i<source.uPoleCount();++i)
        for (int j=0;j<source.vPoleCount();++j) {
            requireSupport(distance(source.pole(i,j),expected.pole(i,j))<=linearResolution());
            requireSupport(std::abs(source.weight(i,j)/w-expected.weight(i,j)/e)<=angularResolution());
        }
}

void checkChannel(const BSplineSurface &source, const ChannelFrame &frame, double t, ChannelState &state) {
    checkNet(source,*channelSurface(frame,t,&state));
}

Body innerDraft(const Body &b, const std::vector<FaceId> &removed, double t, BodyHistory *history) {
    requireSupport(t > linearResolution() && b.shells().size() == 1 && removed.size() <= 1 && !b.isSheet());
    const double eps = linearResolution(), ang = angularResolution();
    Vec3 z;
    double angle = 0.;
    std::vector<FaceId> planes, patches;
    std::map<Supports, FaceId> cones, transverse;
    for (auto id : b.faces()) {
        const auto &face = b.face(id);
        requireSupport(bool(face.surface));
        const auto &surface = *face.surface;
        requireSupport(face.loops.size() == 1);
        auto type = surface.type();
        if (type == SurfaceType::Plane) {
            planes.push_back(id);
            continue;
        }
        if (type == SurfaceType::Torus || type == SurfaceType::BSpline || type == SurfaceType::Sphere) {
            patches.push_back(id);
            continue;
        }
        requireSupport(face.sense && (type == SurfaceType::Cone || type == SurfaceType::Cylinder));
        if (type == SurfaceType::Cone) {
            const auto &c = static_cast<const ConicalSurface &>(surface);
            const auto axis = c.frame().zDir() * (c.semiAngle() > 0. ? -1. : 1.);
            if (!angle) {
                angle = std::abs(c.semiAngle());
                z = axis;
            }
            requireSupport(angle > ang && norm(axis - z) <= ang && std::abs(angle - std::abs(c.semiAngle())) <= ang);
        }
        std::vector<int> supports;
        for (auto other : neighbours(b, id)) {
            const auto &p = b.face(other);
            requireSupport(bool(p.surface));
            if (p.surface->type() != SurfaceType::Plane) continue;
            const auto n = outward(p);
            if (type == SurfaceType::Cone) {
                if (std::abs(dot(n, z) - std::sin(angle)) > ang) continue;
                auto &c = static_cast<const ConicalSurface &>(surface);
                requireSupport(std::abs(dot(n, p.surface->point(0, 0) - c.frame().origin()) -
                                        c.referenceRadius() * std::cos(angle)) <= eps);
            } else {
                auto &c = static_cast<const CylindricalSurface &>(surface);
                if (std::abs(dot(n, c.frame().zDir())) > ang ||
                    std::abs(dot(n, p.surface->point(0, 0) - c.frame().origin()) - c.radius()) > eps)
                    continue;
            }
            supports.push_back(other.index);
        }
        // Una lente ha un solo bordo rettilineo. Il secondo fianco
        // appartiene al cilindro di arresto ed è tangente anche al
        // prolungamento del cono, fuori dalla porzione rimasta.
        if (type==SurfaceType::Cone && supports.size()==1 && b.loopFins(face.loops.front()).size()==2) {
            const auto &c=static_cast<const ConicalSurface&>(surface);
            for (auto adj:neighbours(b,id)) {
                const auto *cy=dynamic_cast<const CylindricalSurface*>(b.face(adj).surface.get());
                if (!cy || !b.face(adj).sense) continue;
                for (auto side:neighbours(b,adj)) {
                    const auto &p=b.face(side);
                    if (side.index==supports.front() || p.surface->type()!=SurfaceType::Plane) continue;
                    const auto n=outward(p), q=p.surface->point(0,0);
                    if (std::abs(dot(n,z)-std::sin(angle))<=ang &&
                        std::abs(dot(n,cy->frame().zDir()))<=ang &&
                        std::abs(dot(n,q-cy->frame().origin())-cy->radius())<=eps &&
                        std::abs(dot(n,q-c.frame().origin())-c.referenceRadius()*std::cos(angle))<=eps)
                        supports.push_back(side.index);
                }
            }
        }
        requireSupport(supports.size() == 2);
        auto &rounds = type == SurfaceType::Cone ? cones : transverse;
        requireSupport(rounds.emplace(pairOf(supports[0], supports[1]), id).second);
    }
    requireSupport(!transverse.empty());
    // Senza raccordi assiali è il piano rimosso a determinare l'asse.
    // Il primo fianco ne fissa il verso dalla base larga alla stretta.
    // Le verifiche successive richiedono la stessa pendenza su tutti i lati.
    if (cones.empty()) {
        requireSupport(removed.size() == 1 &&
                       b.face(removed.front()).surface->type() == SurfaceType::Plane);
        z = outward(b.face(removed.front()));
        for (auto f : planes) {
            const auto n = outward(b.face(f));
            if (norm(cross(n, z)) <= ang) continue;
            const double rate = dot(n, z);
            if (std::abs(rate)<=ang) break;
            requireSupport(std::abs(rate)<1.);
            if (rate < 0.) z = -z;
            angle = std::asin(std::abs(rate));
            break;
        }
        // Nel prisma retto anche i raccordi assiali sono cilindri.
        // La coppia dei piani tangenti identifica ciascun bordo.
        for (auto id : patches)
            requireSupport(angle==0. && b.face(id).surface->type()==SurfaceType::Sphere);
    }
    const double sine = std::sin(angle), cosine = std::cos(angle);
    FaceId start, end;
    std::vector<FaceId> sides;
    for (auto f : planes) {
        for (auto v : b.vertices())
            requireSupport(dot(b.vertex(v).point - b.face(f).surface->point(0, 0), outward(b.face(f))) <= eps);
        const auto n = outward(b.face(f));
        if (norm(n + z) <= ang) {
            requireSupport(!start.valid());
            start = f;
        } else if (norm(n - z) <= ang) {
            requireSupport(!end.valid());
            end = f;
        } else {
            requireSupport(std::abs(dot(n, z) - sine) <= ang);
            sides.push_back(f);
        }
    }
    requireSupport(start.valid() && end.valid() && sides.size() >= 3);
    const auto open = [&](FaceId f) { return !removed.empty() && f == removed.front(); };
    requireSupport(removed.empty() || open(start) || open(end));
    // L'utensile attraversa l'apertura: nessuna faccia coplanare
    // artificiale nel taglio del bordo esterno eventualmente raccordato.
    const auto point = [&](FaceId f) { return b.face(f).surface->point(0, 0) - outward(b.face(f)) * (open(f) ? -t : t); };
    const auto origin = point(start);
    const double height = dot(point(end) - origin, z);
    requireSupport(height > eps && (removed.empty() || height > t + eps));
    const Frame3 frame(origin, z, static_cast<const Plane &>(*b.face(start).surface).frame().xDir());
    auto az = [&](FaceId id) {
        auto n = outward(b.face(id));
        return std::atan2(dot(n, frame.yDir()), dot(n, frame.xDir()));
    };
    std::sort(sides.begin(), sides.end(), [&](FaceId l, FaceId r) { return az(l) < az(r); });
    int count = int(sides.size());
    std::vector<Vec3> corners;
    std::map<Supports, double> vertical, horizontal;
    bool toroidal = false;
    std::map<int,TriangleFrame> triangles;
    double sectionRadius=0.;
    std::set<int> activeCaps;
    std::vector<Pinch> pinches;
    std::vector<TriangleStop> triangleStops;
    std::set<int> stopped;
    std::map<int,std::vector<Tail>> tails;
    std::set<Supports> generated;
    std::map<int, ChannelFrame> channels;
    for (auto &[key, id] : transverse) {
        requireSupport(angle==0. || key.first == start.index || key.first == end.index || key.second == start.index ||
                       key.second == end.index);
        if (!removed.empty() && (key.first == removed[0].index || key.second == removed[0].index)) continue;
        double r = static_cast<const CylindricalSurface &>(*b.face(id).surface).radius() - t;
        if (r > eps) horizontal.emplace(key, r);
    }
    for (auto patch : patches) {
        if (b.face(patch).surface->type()==SurfaceType::Sphere) {
            requireSupport(angle==0. && b.face(patch).sense);
            const auto &sphere=static_cast<const SphericalSurface &>(*b.face(patch).surface);
            const auto adjacent=neighbours(b,patch);
            requireSupport(adjacent.size()==3);
            for (auto f:adjacent) {
                const auto *c=dynamic_cast<const CylindricalSurface *>(b.face(f).surface.get());
                requireSupport(c && std::abs(c->radius()-sphere.radius())<=eps &&
                               norm(cross(sphere.frame().origin()-c->frame().origin(),c->frame().zDir()))<=eps);
            }
            continue;
        }
        FaceId base, cone, flat;
        std::vector<FaceId> walls;
        double radius = 0.;
        bool active = false;
        for (auto f : neighbours(b, patch)) {
            const auto &s = *b.face(f).surface;
            if (s.type() == SurfaceType::Cone) {
                requireSupport(!cone.valid());
                cone = f;
                continue;
            }
            if (s.type() == SurfaceType::Plane) {
                requireSupport(!flat.valid());
                flat = f;
                continue;
            }
            requireSupport(s.type() == SurfaceType::Cylinder);
            double r = static_cast<const CylindricalSurface &>(s).radius();
            radius = r;
            for (auto &[key, id] : transverse)
                if (f == id) {
                    FaceId p(key.first), q(key.second);
                    if (p != start && p != end) std::swap(p, q);
                    requireSupport(!base.valid() || p == base);
                    base = p;
                    walls.push_back(q);
                    active |= horizontal.count(key) != 0;
                }
        }
        requireSupport(cone.valid() && walls.size() == 2 && base.valid());
        auto key = pairOf(walls[0].index, walls[1].index);
        requireSupport(cones.count(key) && cones.at(key) == cone);
        // Il canale tocca un fianco, il cono e due cilindri. La
        // circonferenza di contatto perde t, il centro non cambia.
        if (flat.valid() && b.face(patch).surface->type()==SurfaceType::BSpline) {
            requireSupport(b.face(patch).sense && (walls[0]==flat || walls[1]==flat));
            if (walls[1]==flat) std::swap(walls[0],walls[1]);
            auto smallKey=pairOf(base.index,flat.index);
            const auto &small=static_cast<const CylindricalSurface &>(*b.face(transverse.at(smallKey)).surface);
            const auto &big=static_cast<const CylindricalSurface &>(*b.face(transverse.at(pairOf(base.index,walls[1].index))).surface);
            const auto &c=static_cast<const ConicalSurface &>(*b.face(cone).surface);
            const auto axis=base==end ? z : -1.*z;
            const auto x=normalized(outward(b.face(flat))-sine*z);
            const auto y=normalized(outward(b.face(walls[1]))-sine*z);
            const auto delta=big.frame().origin()-c.frame().origin();
            requireSupport(std::abs(dot(x,y))<=ang && small.radius()<big.radius());
            ChannelFrame frame{c.frame().origin(),x,y,axis,base==end ? angle : -angle,
                               c.referenceRadius()*cosine,big.radius(),small.radius(),dot(delta,y),dot(delta,axis)};
            ChannelState state;
            checkChannel(static_cast<const BSplineSurface &>(*b.face(patch).surface),frame,t,state);
            // Sull'apertura il taglio agisce direttamente sull'esterno.
            // Se tutte le sfere sono esaurite restano solo gli appoggi.
            if (open(base) || state==ChannelState::Exhausted) continue;
            if (state!=ChannelState::Regular) {
                stopped.insert(patch.index);
                Pinch stop{patch.index,cone.index,transverse.at(pairOf(base.index,walls[1].index)).index,
                    flat.index,dot(cross(x,y),axis)<0.,{}};
                try {
                    stop.surface=channelSurface(frame,t,nullptr,true);
                } catch (const std::domain_error &) { throw ChannelPinch{}; }
                if (frame.r>t) {
                    const int id=transverse.at(smallKey).index;
                    tails[id].push_back({stop,base.index,id,frame,std::make_shared<CylindricalSurface>(small.frame(),frame.r-t)});
                } else pinches.push_back(stop);
                continue;
            }
            requireSupport(horizontal.count(smallKey));
            generated.insert(smallKey);
            frame.R-=t;
            frame.r-=t;
            frame.L-=t;
            channels.emplace(patch.index,frame);
            continue;
        }
        for (auto wall : walls)
            requireSupport(std::abs(static_cast<const CylindricalSurface &>(
                *b.face(transverse.at(pairOf(base.index,wall.index))).surface).radius()-radius)<=eps);
        requireSupport(b.face(patch).surface->type() == SurfaceType::Torus ? flat == base : !flat.valid());
        if (const auto *tri=dynamic_cast<const BSplineSurface *>(b.face(patch).surface.get());
            tri && tri->vDegree()==triangleChannelDegree) {
            const auto &c=static_cast<const ConicalSurface &>(*b.face(cone).surface);
            const auto &cy=static_cast<const CylindricalSurface &>(
                *b.face(transverse.at(pairOf(base.index,walls[0].index))).surface);
            const auto axis=base==end ? z : -z;
            const auto h=dot(cy.frame().origin()-c.frame().origin(),z);
            const double delta=c.referenceRadius()-h*std::tan(angle)-radius/cosine;
            auto x=normalized(outward(b.face(walls[0]))-sine*z);
            auto y=normalized(outward(b.face(walls[1]))-sine*z);
            if ((dot(cross(x,y),axis)>0.)!=b.face(patch).sense) {std::swap(x,y);std::swap(walls[0],walls[1]);}
            requireSupport(std::abs(dot(x,y))<=ang);
            TriangleFrame frame{c.frame().origin()+h*z,x,y,axis,base==end?angle:-angle,radius,delta};
            ChannelState state;
            checkNet(*tri,*triangleSurface(frame,t,&state));
            if (open(base) || state==ChannelState::Exhausted) continue;
            if (state==ChannelState::Partial) {
                requireSupport(active);
                try {
                    const int u=transverse.at(pairOf(base.index,walls[0].index)).index;
                    const int v=transverse.at(pairOf(base.index,walls[1].index)).index;
                    triangleStops.push_back({patch.index,cone.index,{u,v},base.index,frame.angle<0.,b.face(patch).sense,stoppedTriangle(frame,t)});
                } catch (const std::domain_error &) { throw ChannelPinch{}; }
                stopped.insert(patch.index);
                continue;
            }
            requireSupport(active);
            // Fra zero e R-t la sezione del prisma ausiliario
            // genera la stessa topologia. Scegliere il punto medio
            // per non costruire archi quasi nulli vicino alla soglia.
            // La rete finale viene poi verificata contro P+(q-t)N.
            sectionRadius=.5*(radius-t);
            triangles.emplace(patch.index,frame);
            continue;
        }
        checkCorner(b, patch, static_cast<const ConicalSurface &>(*b.face(cone).surface), base,
                    normalized(outward(b.face(walls[0])) - sine * z), normalized(outward(b.face(walls[1])) - sine * z),
                    radius);
        if (active) {
            if (b.face(patch).surface->type() == SurfaceType::BSpline) {
                if (foldedInside(b,b.face(patch),t)) throw FoldedCap{};
                activeCaps.insert(patch.index);
            }
            else
                toroidal = true;
        }
    }
    auto expectedRounds=horizontal;
    for(auto &[key,id]:transverse) if(tails.count(id.index))horizontal.erase(key);
    std::vector<Lens> lenses;
    // In sezione il raggio residuo è affine in z. Per le intersezioni
    // miste scegliamo il piano in cui vale proprio il raggio trasversale
    // residuo. Un unico raccordo sul prisma produce così la mitra corretta,
    // senza propagare il secondo raggio lungo le tangenze del primo.
    // Sul toro, invece, la propagazione è richiesta e si parte dalla
    // base più larga. In entrambi i casi ricontrolliamo i supporti finali.
    // Due cilindri che si tagliano sulla bisettrice non hanno una
    // calotta fra loro e il cono. Conservare la mitra anche nel prisma
    // ausiliario: applicare prima il raggio minore. L'ordine inverso
    // propagherebbe il secondo raccordo sui bordi tangenti del primo.
    bool mitre = false;
    if (triangles.empty() && channels.empty() && activeCaps.empty() && !toroidal)
        for (const auto &[key, id] : cones)
            for (auto cap : {start, end})
                if (horizontal.count(pairOf(key.first, cap.index)) && horizontal.count(pairOf(key.second, cap.index)))
                    mitre = true;
    double shift = 0.;
    if (!cones.empty() && !horizontal.empty() && !toroidal) {
        const auto &c = static_cast<const ConicalSurface &>(*b.face(cones.begin()->second).surface);
        const double target=sectionRadius>0. ? sectionRadius :
            channels.empty() ? horizontal.begin()->second : channels.begin()->second.r;
        shift = (c.referenceRadius() - dot(origin - c.frame().origin(), z) * std::tan(angle) - t / cosine - target) /
                std::tan(angle);
        if (mitre) {
            // Evitare la sezione di uguaglianza, dove il raccordo
            // simultaneo costruirebbe una sfera. Nel prisma ausiliario
            // fissare il doppio raggio: il centro della generatrice di
            // testa dista così un raggio dall'asse del raccordo assiale.
            // La traslazione del neutro conserva l'intero cono di arrivo.
            shift -= horizontal.begin()->second/std::tan(angle);
        }
    }
    int seen = 0;
    for (int i = 0; i < count; ++i) {
        auto l = sides[(i + count - 1) % count], r = sides[i];
        const auto a = outward(b.face(l)), d = outward(b.face(r));
        const double det = dot(cross(a, d), z);
        requireSupport(det > ang);
        auto p = origin + (cross(d, z) * dot(point(l) - origin - shift * z, a) +
                           cross(z, a) * dot(point(r) - origin - shift * z, d)) /
                              det;
        corners.push_back(p);
        auto key = pairOf(l.index, r.index);
        if (angle==0. && transverse.count(key)) continue;
        if (!cones.count(key)) {
            auto adj = neighbours(b, l);
            requireSupport(std::find(adj.begin(), adj.end(), r) != adj.end());
            continue;
        }
        ++seen;
        const auto &c = static_cast<const ConicalSurface &>(*b.face(cones.at(key)).surface);
        double radius = c.referenceRadius() - dot(origin - c.frame().origin(), z) * std::tan(angle) - t / cosine;
        double stop = 0.;
        for (auto f : {l, r}) {
            auto k = pairOf(start.index, f.index);
            if (horizontal.count(k)) stop = horizontal.at(k) * (1. + sine);
        }
        if (radius - stop * std::tan(angle) > eps)
            vertical.emplace(key, radius - shift * std::tan(angle));
        else if (radius > eps && stop > 0.) {
            const bool left = horizontal.count(pairOf(start.index, l.index)) != 0;
            const auto back = left ? r : l;
            const auto k = pairOf(start.index, left ? l.index : r.index);
            if (std::any_of(triangleStops.begin(),triangleStops.end(),[&](const auto &v){
                return v.lens&&v.cone==cones.at(key).index;}))continue;
            requireSupport(!horizontal.count(pairOf(start.index, back.index)));
            const double rr = horizontal.at(k), R = radius - rr * std::tan(angle), dx = R - rr / cosine;
            const auto x = normalized((left ? a : d) - sine * z), radial = normalized((left ? d : a) - sine * z);
            const double m = dot(x, radial);
            const auto y = normalized(radial - m * x);
            const double phase = -std::atan(m * std::tan(angle));
            const double limit = (m * R - dx) * std::cos(phase) / rr;
            if (limit < 1.) {
                requireSupport(limit > -1.);
                double span = std::acos(limit);
                requireSupport(phase - span > -angle && phase + span < kHalfPi && R > eps);
                auto center = c.frame().origin();
                center += z * (rr + dot(origin - center, z));
                lenses.push_back(
                    {cones.at(key), transverse.at(k), back, center, x, y, z, angle, rr, R, dx, phase - span, phase + span});
            }
        }
    }
    requireSupport(seen == int(cones.size()));
    ProfileRegion profile;
    for (int i = 0; i < count; ++i) {
        auto p = frame.toLocal(corners[i]), q = frame.toLocal(corners[(i + 1) % count]);
        requireSupport(dot(q - p, frame.toLocal(origin + cross(z, outward(b.face(sides[i]))))) > eps);
        Vec2 a(p.x(), p.y()), d(q.x() - p.x(), q.y() - p.y());
        profile.outer.segments.push_back({std::make_shared<Line<2>>(a, d), {0., norm(d)}, sides[i].index});
    }
    ExtrusionProvenance provenance;
    // Le sfere della giunzione raggiungono un polo comune. Costruire
    // il prisma ausiliario nel piano della base per evitare la perdita
    // di precisione sulle due guide tangenti in coordinate globali.
    // Su canali molto asimmetrici la longitudine sul cilindro è
    // sensibile agli arrotondamenti. Costruire il prisma nello stesso
    // sistema locale usato dalle calotte e ricontrollare nel mondo.
    const bool local=!triangles.empty() || std::any_of(channels.begin(),channels.end(),[&](const auto &entry) {
        const auto &patch=static_cast<const BSplineSurface &>(*b.face(FaceId(entry.first)).surface);
        return patch.vDegree()==polarChannelDegree;
    });
    auto blank = makeExtrusion(local ? Frame3() : frame, profile, height, &provenance);
    std::map<int, int> parents;
    for (auto &f : provenance.faces)
        parents[f.face.index] = f.role == ExtrusionFaceRole::Start ? start.index
                                : f.role == ExtrusionFaceRole::End ? end.index
                                                                   : f.source;
    auto roll = [&](const std::map<Supports, double> &rounds) {
        if (rounds.empty()) return;
        std::vector<EdgeId> edges;
        const double size = rounds.begin()->second;
        for (auto e : blank.edges()) {
            auto &edge = blank.edge(e);
            int i = blank.finFace(edge.forward).index, j = blank.finFace(edge.backward).index;
            if (!parents.count(i) || !parents.count(j)) continue;
            auto key = pairOf(parents.at(i), parents.at(j));
            if (!rounds.count(key)) continue;
            requireSupport(std::abs(rounds.at(key) - size) <= eps);
            edges.push_back(e);
        }
        requireSupport(edges.size() == rounds.size());
        BodyHistory stage;
        blank = blendEdges(blank, edges, size, false, &stage);
        std::map<int, int> next;
        for (auto id : blank.faces())
            if (blank.face(id).surface->type() == SurfaceType::Plane)
                for (auto link : stage.origins(EntityKind::Face, id.index))
                    if (link.kind == EntityKind::Face && parents.count(link.index))
                        requireSupport(next.emplace(id.index, parents.at(link.index)).second);
        requireSupport(next.size() == parents.size());
        parents = next;
    };
    if (!triangles.empty() || !channels.empty()) {
        // La propagazione del verticale crea già il cilindro minore.
        // Inserirlo due volte cambierebbe la topologia agli estremi.
        auto major=horizontal;
        for (auto key : generated) major.erase(key);
        roll(major);
        roll(vertical);
    } else if (mitre && !vertical.empty() && vertical.begin()->second > horizontal.begin()->second) {
        roll(horizontal);
        roll(vertical);
    } else if (toroidal || mitre) {
        roll(vertical);
        roll(horizontal);
    } else {
        auto all = horizontal;
        all.insert(vertical.begin(), vertical.end());
        roll(all);
    }
    BodyHistory stage;
    if (angle==0.) stage=sameIndexHistory(blank,blank);
    const Vec3 pull=local?Vec3(0,0,1):z;
    const auto draftBlank=[&] {
        return draftParallel(blank, draftSideFaces(blank, pull), (local?Vec3{}:origin) + shift * pull,
                             pull, angle, &stage, t);
    };
    const auto draftInner=[&] {
        try { return draftBlank(); }
        catch (const std::domain_error &) {
            // Vicino al piede della pezza la mitra ausiliaria può
            // terminare su una sezione del cono più piccola della
            // risoluzione. Raffinare solo il prisma provvisorio,
            // prima di sostituire le due cuciture col contatto esatto.
            if (triangleStops.empty() || linearResolution()<=kMinimumCalculationAccuracy) throw;
            stage = {};
            PrecisionScope refine(std::max(kMinimumCalculationAccuracy,.1*linearResolution()));
            return draftBlank();
        }
    };
    auto inner = angle==0. ? std::move(blank) : draftInner();
    if (local) inner=workingBody(inner,Transform3::fromFrame(frame));
    auto sources = identifyFaces(b, inner, stage, parents, cones, transverse, patches, z, sine);
    for (const auto &lens : lenses) {
        for (auto parent : {lens.cylinder, lens.back})
            requireSupport(std::count_if(sources.begin(), sources.end(),
                                         [&](const auto &item) { return item.second == parent.index; }) == 1);
    }

    // La pezza di raggio ridotto ha gli stessi tre bordi della parallela:
    // delta e lo spostamento del centro sono invarianti, le meridiane
    // sui cilindri perdono t e il cerchio sul cono perde t*cos(a).
    // È solo una chiusura temporanea per la sottrazione. La parallela
    // regolare con lo stesso bordo tangente resta sul lato interno del
    // solido convesso. Non sostituire pezze intercettate dall'apertura.
    std::map<int, SurfacePtr> exact;
    for (auto id : inner.faces()) {
        const auto &face = inner.face(id);
        if (face.surface->type()!=SurfaceType::BSpline) continue;
        const auto &source = b.face(FaceId(sources.at(id.index)));
        if (auto it=triangles.find(sources.at(id.index)); it!=triangles.end()) {
            auto frame=it->second;
            if (face.sense!=source.sense) std::swap(frame.x,frame.y);
            checkNet(static_cast<const BSplineSurface &>(*face.surface),*triangleSurface(frame,t));
            triangles.erase(it);
            continue;
        }
        requireSupport(source.surface->type()==SurfaceType::BSpline && source.sense && face.sense);
        if (auto it=channels.find(sources.at(id.index)); it!=channels.end()) {
            ChannelState state;
            checkNet(static_cast<const BSplineSurface &>(*face.surface),*channelSurface(it->second,0.,&state,false,t));
            requireSupport(state==ChannelState::Regular);
            channels.erase(it);
            continue;
        }
        requireSupport(activeCaps.erase(sources.at(id.index))==1);
        const auto basis = std::static_pointer_cast<const BSplineSurface>(source.surface);
        const auto &reduced = static_cast<const BSplineSurface &>(*face.surface);
        requireSupport(reduced.uPoleCount()==3 && reduced.vPoleCount()==3 &&
                       reduced.uDegree()==2 && reduced.vDegree()==2);
        // Verifica omogenea delle tre curve di bordo, inclusi i poli
        // intermedi e il verso dei parametri prima del cambio di supporto.
        const auto center=CapSector::center(*basis);
        const auto x=normalized(basis->pole(0,0)-center);
        const auto y=normalized(basis->pole(2,0)-center);
        const CapSector sector(x,y);
        const auto normal=normalized(cross(x,y));
        const double w=basis->weight(0,1), s=2.*w*w-1., c=2.*w*std::sqrt(1.-w*w);
        for (int i=0;i<3;++i) {
            const auto u=i==0 ? x : i==1 ? sector.b : y;
            const Vec3 direction[]={c*u+s*normal,(1.-s)/c*u+normal,normal};
            for (int j=0;j<3;++j) {
                requireSupport(distance(basis->pole(i,j)-t*direction[j],reduced.pole(i,j))<=eps);
                requireSupport(std::abs(basis->weight(i,j)-reduced.weight(i,j))<=ang);
            }
        }
        try {
            exact.emplace(id.index,std::make_shared<CapOffsetSurface>(basis, -t));
        } catch (const std::domain_error &) {
            throw ActiveCap{};
        }
    }
    if (!lenses.empty() || !pinches.empty() || !tails.empty() || !triangleStops.empty()) inner = restoreTrims(inner, lenses, pinches, tails, sources, triangleStops);
    requireSupport(channels.empty());
    if (!activeCaps.empty()) throw ActiveCap{};
    requireSupport(inner.shells().size() == 1 && checkBody(inner, {true, true, true}).empty());
    requireSupport(triangles.empty());
    verifySupports(b, inner, sources, cones, transverse, vertical, expectedRounds, z, angle, t, point, stopped, triangleStops);
    BodyHistory cut;
    BooleanOptions options;
    // Alla scomparsa della lente i suoi due bordi possono essere più
    // vicini del budget di cucitura pur rimanendo distinti. Preservare
    // la risoluzione lineare usata nella costruzione della cavità.
    if (std::any_of(triangleStops.begin(),triangleStops.end(),[](const auto &v){return v.lens;}))
        options.tolerance=linearResolution();
    auto result = booleanOperation(b, inner, BooleanOperation::Subtract, options, history || !exact.empty() ? &cut : nullptr);
    requireSupport(!result.isSheet() && result.shells().size() == (removed.empty() ? 2u : 1u));
    if (!exact.empty()) {
        std::set<int> restored;
        for (auto f : result.faces()) {
            const auto &origins = cut.origins(EntityKind::Face,f.index);
            for (const auto &o : origins) {
                if (o.operand!=1 || o.kind!=EntityKind::Face || !exact.count(o.index)) continue;
                auto &face = result.face(f);
                requireSupport(origins.size()==1 && restored.insert(o.index).second && !face.sense &&
                               face.loops.size()==1 && result.loopFins(face.loops.front()).size()==3);
                // Una porzione della pezza richiederebbe una nuova curva di
                // intersezione. Verificare le tre intere isoparametriche.
                requireSupport(wholeCap(result, face));
                face.surface=exact.at(o.index);
            }
        }
        requireSupport(restored.size()==exact.size());
    }
    if (history) {
        auto links = makeHistory({&b}, inner);
        for (auto [id, parent] : sources)
            links.declareOrigins(EntityKind::Face, id, {{0, EntityKind::Face, parent, HistoryRelation::Modified}});
        auto outer = indexHistory(b, b, HistoryRelation::Same);
        *history = transportHistory(cut, {&outer, &links});
    }
    return result;
}
// Se il cono termina prima della generatrice di contatto, né il
// mantenimento delle due estremità né la loro fusione all'apice sono
// sempre corretti. Verificare il settore rimasto dalla parte larga.
// z punta verso l'apice, x è la radiale di contatto della parete
// raccordata, m il coseno fra le due radiali di contatto.
bool trimWideEnd(const Body &b, const FaceOffset &spec, const std::map<int, SurfacePtr> &moved,
                 std::vector<Lens> &lenses) {
    const auto &face = b.face(spec.face);
    if (face.surface->type() != SurfaceType::Cylinder || !face.sense || face.loops.size() != 1)
        return false;
    const auto &cone = static_cast<const ConicalSurface &>(*spec.replacement);
    const double a = std::abs(cone.semiAngle()), s = std::sin(a), c = std::cos(a), slope = std::tan(a);
    const double eps = linearResolution(), ang = angularResolution();
    if (s <= ang || c <= ang)
        return false;
    const auto z = (cone.semiAngle() > 0. ? -1. : 1.) * cone.frame().zDir(), o = cone.frame().origin();
    std::vector<FaceId> sides, rounds;
    for (auto id : neighbours(b, spec.face)) {
        auto it = moved.find(id.index);
        if (it == moved.end()) {
            if (b.face(id).surface->type() != SurfaceType::Plane || norm(cross(z, outward(b.face(id)))) > ang)
                return false;
        } else if (it->second->type() == SurfaceType::Plane) {
            const auto n = (b.face(id).sense ? 1. : -1.) * it->second->normal(0, 0);
            if (std::abs(dot(n, z) - s) > ang ||
                std::abs(dot(it->second->point(0, 0) - o, n) - cone.referenceRadius() * c) > eps)
                return false;
            sides.push_back(id);
        } else if (it->second->type() == SurfaceType::Cylinder && b.face(id).sense)
            rounds.push_back(id);
        else
            return false;
    }
    if (sides.size() != 2 || rounds.empty())
        return false;
    auto radial = [&](FaceId id) {
        return normalized((b.face(id).sense ? 1. : -1.) * moved.at(id.index)->normal(0, 0) - s * z);
    };
    const double m = dot(radial(sides[0]), radial(sides[1]));
    if (std::abs(m) >= 1. - ang)
        return false;
    std::optional<Lens> lens;
    int stops = 0;
    for (auto id : rounds) {
        const auto &cy = static_cast<const CylindricalSurface &>(*moved.at(id.index));
        const auto p = cy.frame().origin(), axis = cy.frame().zDir();
        const double r = cy.radius();
        if (norm(cross(z, axis)) <= ang || std::abs(dot(z, axis)) > ang)
            return false;
        bool wide = false;
        for (auto adj : neighbours(b, id)) {
            const auto &base = b.face(adj);
            if (moved.count(adj.index) || base.surface->type() != SurfaceType::Plane)
                continue;
            if (norm(outward(base) + z) <= ang && std::abs(dot(p - base.surface->point(0, 0), z) - r) <= eps)
                wide = true;
        }
        if (!wide)
            continue;
        ++stops;
        auto front = sides[0], back = sides[1];
        if (std::abs(dot(radial(front), axis)) > ang)
            std::swap(front, back);
        const auto x = radial(front);
        if (std::abs(dot(x, axis)) > ang ||
            std::abs(dot(p - moved.at(front.index)->point(0, 0), c * x + s * z) + r) > eps)
            return false;
        const auto dz = dot(p - o, z);
        const double R = cone.referenceRadius() - dz * slope, dx = R - r / c;
        if (R - r * s * slope >= -eps)
            continue;
        // Alla quota -r sin(u) la corda del cilindro lascia un arco
        // se dx+r cos(u) > m (R+r sin(u) tan(a)). Il massimo su tutto
        // il periodo è già un limite superiore sul settore attivo.
        const double h = std::hypot(1., m * slope), peak = dx - m * R + r * h;
        if (peak < -eps)
            return true;
        if (peak <= eps || R <= eps)
            return false;
        const double phase = -std::atan(m * slope), limit = (m * R - dx) / (r * h);
        if (std::abs(limit) >= 1.)
            return false;
        const double span = std::acos(limit);
        if (phase - span <= -a || phase + span >= kHalfPi)
            return false;
        lens = Lens{spec.face, id, back, o + dz * z,   x,           normalized(radial(back) - m * x), z, a,
                    r,         R,  dx,   phase - span, phase + span};
    }
    if (!lens || stops != 1)
        return false;
    lenses.push_back(*lens);
    return true;
}

// Gli estremi e il verso di percorrenza scelgono il ramo dell'intersezione
// piano-cilindro. Una spline di partenza può non essere più invertibile
// per proiezione quando il raggio della sezione diventa molto piccolo.
bool axialSections(Body &b, const std::map<int, SurfacePtr> &moved) {
    bool changed = false;
    for (auto id : b.edges()) {
        auto &e = b.edge(id);
        if (e.curve->type() != CurveType::BSpline)
            continue;
        auto f = b.finFace(e.forward), g = b.finFace(e.backward);
        if (b.face(f).surface->type() != SurfaceType::Cylinder)
            std::swap(f, g);
        if (b.face(f).surface->type() != SurfaceType::Cylinder || b.face(g).surface->type() != SurfaceType::Plane ||
            !moved.count(f.index) || moved.at(f.index)->type() != SurfaceType::Cone || moved.count(g.index))
            continue;
        const auto &c = static_cast<const CylindricalSurface &>(*b.face(f).surface);
        const auto z = c.frame().zDir();
        if (norm(cross(z, outward(b.face(g)))) > angularResolution())
            continue;
        const auto p = b.vertex(b.edgeStart(id)).point, q = b.vertex(b.edgeEnd(id)).point;
        const auto o = c.frame().origin() + dot(p - c.frame().origin(), z) * z;
        const auto u = p - o, v = q - o, axis = cross(u, v);
        if (norm(axis) <= angularResolution() * squaredNorm(u) ||
            dot(cross(axis, u), e.curve->derivative(e.range.lo)) <= 0. ||
            dot(cross(axis, v), e.curve->derivative(e.range.hi)) <= 0.)
            continue;
        e.range = {0., std::atan2(norm(axis), dot(u, v))};
        e.curve = std::make_shared<Circle<3>>(o, u, cross(axis, u), c.radius());
        for (auto use : {e.forward, e.backward}) {
            auto &fin = b.fin(use);
            fin.pcurve = exactPCurve(*b.face(b.finFace(use)).surface, e.curve, e.range);
            requireSupport(bool(fin.pcurve));
            fin.pcurveTolerance = 0.;
        }
        changed = true;
    }
    return changed;
}

} // namespace

std::optional<OffsetResult> retryDraftTrims(const Body &input, std::vector<FaceOffset> specs) {
    try {
        if (input.isSheet())
            return {};
        std::map<int, SurfacePtr> moved;
        for (const auto &spec : specs) {
            if (spec.distance != 0. || spec.collapse)
                return {};
            if (spec.replacement)
                moved.emplace(spec.face.index, spec.replacement);
        }
        Body b = input;
        bool changed = axialSections(b, moved);
        if (changed)
            requireSupport(checkBody(b, {true, true, true}).empty());
        std::vector<Lens> lenses;
        for (auto &spec : specs)
            if (spec.replacement && spec.replacement->type() == SurfaceType::Cone &&
                trimWideEnd(b, spec, moved, lenses)) {
                spec.replacement.reset();
                spec.collapse = true;
                changed = true;
            }
        if (!changed)
            return {};
        auto out = offsetJoinedFaces(b, specs, linearResolution());
        if (lenses.empty())
            return out;
        std::map<int, int> parents;
        std::set<int> present;
        for (auto id : out.body.faces()) {
            const auto origins = out.history.origins(EntityKind::Face, id.index);
            requireSupport(origins.size() == 1 && origins.front().kind == EntityKind::Face);
            const int parent = origins.front().index;
            requireSupport(present.insert(parent).second);
            parents.emplace(id.index, parent);
        }
        for (const auto &item : lenses)
            requireSupport(present.count(item.cylinder.index) && present.count(item.back.index));
        out.body = restoreTrims(out.body, lenses, {}, {}, parents, {});
        out.history = makeHistory({&input}, out.body);
        for (auto [id, parent] : parents)
            out.history.declareOrigins(EntityKind::Face, id,
                                       {{0, EntityKind::Face, parent, HistoryRelation::Modified}});
        out.shells = int(out.body.shells().size());
        return out;
    } catch (const Unsupported &) {
        return {};
    } catch (const std::domain_error &) {
        return {};
    }
}

std::optional<Body> draftedShell(const Body &solid, const std::vector<FaceId> &removed, double thickness,
                                 BodyHistory *history) {
    try {
        return innerDraft(solid, removed, thickness, history);
    } catch (const ChannelPinch &) {
        throw std::domain_error("guscio: il raccordo a raggio variabile si chiude lungo il percorso. "
                                "Impossibile garantire una parete regolare con questo spessore");
    } catch (const FoldedCap &) {
        throw std::domain_error("guscio: la calotta interna si ripiega con lo spessore richiesto. Ridurre lo spessore o modificare il raccordo");
    } catch (const ActiveCap &) {
        throw std::domain_error(
            "guscio: impossibile garantire una calotta regolare con lo spessore richiesto");
    } catch (const Unsupported &) {
        return {};
    } catch (const std::domain_error &) {
        return {};
    }
}
} // namespace ForgeCad::Kernel::detail

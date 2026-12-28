#include "fk_bernstein.h"
#include "fk_blend_section.h"
#include "fk_body_check.h"
#include "fk_draft_band.h"
#include "fk_pcurve.h"
#include <algorithm>
#include <map>

namespace ForgeCad::Kernel::detail {
// Per gli anelli servono rettangoli interi. Su una catena con
// giunzioni triangolari le sponde possono fermarsi alla mitra.
// Le generatrici di contatto identificano gli appoggi, senza ricerca spaziale.
static bool bandBoundary(const Body &b, const BSplineSurface &s, FinId fin, bool section, bool trimmed = false) {
    const auto &use = b.fin(fin);
    if (!use.pcurve || use.pcurve->type() != CurveType::Line)
        return false;
    auto range = b.edge(use.edge).range;
    auto a = use.pcurve->point(range.lo), d = use.pcurve->point(range.hi);
    auto fixed = section ? s.uDomain() : s.vDomain(), free = section ? s.vDomain() : s.uDomain();
    int k = section ? 0 : 1;
    const auto eps = angularResolution();
    const double lo = std::min(a[1 - k], d[1 - k]), hi = std::max(a[1 - k], d[1 - k]);
    if (std::abs(a[k] - d[k]) > eps || std::min(std::abs(a[k] - fixed.lo), std::abs(a[k] - fixed.hi)) > eps)
        return false;
    if (trimmed)
        return lo >= free.lo - eps && hi <= free.hi + eps && hi > lo;
    return std::abs(lo - free.lo) <= eps && std::abs(hi - free.hi) <= eps;
}

// Le tre righe omogenee sono le due sponde e l'intersezione dei
// piani tangenti della sezione circolare. Controllare le identità sui
// coefficienti di ogni tratto, comprese le variazioni fra due nodi.
// p è sul piano di appoggio arretrato di r, con normale uscente n.
static bool certifiedBand(const BSplineSurface &s, Vec3 p, Vec3 n, const Face &other, double r) {
    const auto *cy = dynamic_cast<const CylindricalSurface *>(other.surface.get());
    const double eps = linearResolution();
    Vec3 m = cy ? Vec3{} : other.surface->normal(0, 0) * (other.sense ? 1. : -1.);
    const double h = dot(n, m);
    if (!(1. + h > angularResolution()))
        return false;
    const double R = cy ? cy->radius() : 0;
    const int start = std::abs(dot(s.pole(0, 0) - p, n) - r) < eps ? 0 : 2;
    Vec3 o{}, axis{};
    if (cy) {
        o = cy->frame().origin();
        o += dot(p - o, n) * n;
    } else
        axis = normalized(cross(n, m));
    double direction = 0.;
    const auto first = s.pole(0, 2 - start) - o, last = s.pole(s.uPoleCount() - 1, 2 - start) - o;
    if (cy)
        direction = dot(cross(first, last), n);
    else
        direction = dot(last - first, axis);
    if (!std::isfinite(direction) || direction == 0.)
        return false;
    for (const auto &b : s.bezierPatches()) {
        std::vector<double> x, y, z;
        Vec3 previous;
        for (int i = 0; i < b.uPoleCount(); ++i) {
            if (std::abs(b.weight(i, 0) - 1.) > angularResolution() ||
                std::abs(b.weight(i, 2) - 1.) > angularResolution() ||
                std::abs(b.weight(i, 1) - std::sqrt(.5 * (1 + h))) > angularResolution())
                return false;
            const auto a = b.pole(i, start), c = b.pole(i, 2 - start), tip = b.pole(i, 1);
            if (cy) {
                const auto v = c - o;
                x.push_back(v.x());
                y.push_back(v.y());
                z.push_back(v.z());
                if (std::abs(dot(n, v)) > eps || norm(tip - c - r * n) > eps || norm(a - tip + (r / R) * v) > eps)
                    return false;
                // I poli della guida avanzano nello stesso settore minore,
                // anche quando il cerchio attraversa la cucitura del toro.
                if (dot(cross(first, v), n) * direction < 0. || dot(cross(v, last), n) * direction < 0. ||
                    (i && dot(cross(previous, v), n) * direction <= 0.))
                    return false;
                previous = v;
            } else {
                const auto center = a - r * n;
                if (std::abs(dot(center - p, n)) > eps ||
                    std::abs(dot(center - other.surface->point(0, 0), m) + r) > eps || norm(c - center - r * m) > eps ||
                    norm(tip - center - r / (1 + h) * (n + m)) > eps ||
                    (i && dot(c - previous, axis) * direction <= 0.))
                    return false;
                previous = c;
            }
        }
        if (cy) {
            // Per convessità dei coefficienti di Bernstein, l'intera sponda
            // sul cilindro rimane entro la risoluzione lineare dal cerchio.
            BernsteinPolynomial X(x), Y(y), Z(z);
            const auto rad2 = X * X + Y * Y + Z * Z;
            for (auto v : rad2.coefficients())
                if (!(v >= (R - eps) * (R - eps) && v <= (R + eps) * (R + eps)))
                    return false;
        }
    }
    return true;
}
std::optional<Body> analyticBands(const Body &b, const std::set<int> &chosen) {
    std::set<int> touched, edges;
    std::map<int, SurfacePtr> replacements;
    const double eps = linearResolution();
    auto normal = [](const Face &f) { return (f.sense ? 1. : -1.) * f.surface->normal(0, 0); };
    std::set<int> triangles, terminations;
    for (int idx : chosen) {
        const auto &f = b.face(FaceId(idx));
        const auto *patch = dynamic_cast<const BSplineSurface *>(f.surface.get());
        if (patch && patch->uDegree() == 3 && patch->vDegree() == 2 && f.loops.size() == 1 &&
            b.loopFins(f.loops.front()).size() == 3)
            triangles.insert(idx);
    }
    for (int idx : chosen) {
        FaceId id(idx);
        auto &f = b.face(id);
        const auto *s = dynamic_cast<const BSplineSurface *>(f.surface.get());
        if (!s || s->uDegree() != 3 || f.loops.size() != 1 || b.loopFins(f.loops.front()).size() != 4)
            continue;
        std::vector<FaceId> supports;
        int stops = 0;
        for (auto fin : b.loopFins(f.loops.front())) {
            auto other = b.otherFin(fin);
            if (!other.valid())
                return {};
            auto adj = b.finFace(other);
            const auto type = b.face(adj).surface->type();
            const auto eid = b.fin(fin).edge.index;
            const bool section = bandBoundary(b, *s, fin, true);
            if (type == SurfaceType::BSpline) {
                if (!chosen.count(adj.index))
                    return {};
                if (!triangles.count(adj.index))
                    touched.insert(adj.index);
                // Fra due cilindri la mitra obliqua attraversa la fascia.
                if (!section && (triangles.empty() || triangles.count(adj.index)))
                    return {};
                if (!section || triangles.count(adj.index))
                    terminations.insert(eid);
                ++stops;
            } else if (!triangles.empty() && section && (type == SurfaceType::Plane || type == SurfaceType::Sphere)) {
                terminations.insert(eid);
                ++stops;
            } else {
                if (!bandBoundary(b, *s, fin, false, !triangles.empty()))
                    return {};
                supports.push_back(adj);
            }
            edges.insert(b.fin(fin).edge.index);
        }
        if (stops != 2 || supports.size() != 2)
            return {};
        const double r = detail::circularBlendRadius(b, f, kSizeBox);
        if (!(r > eps))
            return {};
        if (b.face(supports[0]).surface->type() != SurfaceType::Plane)
            std::swap(supports[0], supports[1]);
        auto &flat = b.face(supports[0]), &adj = b.face(supports[1]);
        if (flat.surface->type() != SurfaceType::Plane)
            return {};
        auto n = normal(flat);
        auto p = flat.surface->point(0, 0) - r * n;
        if (adj.surface->type() == SurfaceType::Plane) {
            auto m = normal(adj), axis = cross(n, m);
            if (norm(axis) < angularResolution())
                return {};
            auto q = adj.surface->point(0, 0) - r * m;
            auto origin = p + dot(q - p, m) * cross(axis, n) / squaredNorm(axis);
            replacements[idx] = std::make_shared<CylindricalSurface>(Frame3(origin, axis, n), r);
        } else if (auto cy = dynamic_cast<const CylindricalSurface *>(adj.surface.get())) {
            if (!adj.sense || cy->radius() <= r + eps || norm(cross(n, cy->frame().zDir())) > angularResolution())
                return {};
            auto o = cy->frame().origin();
            auto center = o + dot(p - o, n) * n;
            replacements[idx] =
                std::make_shared<ToroidalSurface>(Frame3(center, n, cy->frame().xDir()), cy->radius() - r, r);
        } else
            return {};
        if (!certifiedBand(*s, p, n, adj, r))
            return {};
    }
    if (replacements.empty() || (triangles.empty() && touched.size() != replacements.size()))
        return {};
    for (int id : touched)
        if (!replacements.count(id))
            return {};
    // I vertici sono quelli degli spigoli originali. La coppia di appoggi
    // determina il centro di ogni arco. Non cambiare gli accoppiamenti.
    Body out = b;
    for (auto &[idx, s] : replacements) {
        auto &face = out.face(FaceId(idx));
        face.surface = s;
        face.sense = true;
    }
    for (int eid : edges) {
        EdgeId id(eid);
        auto &e = out.edge(id);
        auto a = out.finFace(e.forward), d = out.finFace(e.backward);
        if (out.face(d).surface->type() == SurfaceType::Torus || out.face(a).surface->type() == SurfaceType::Plane)
            std::swap(a, d);
        auto &fa = out.face(a), &fb = out.face(d);
        auto x = b.vertex(b.edgeStart(id)).point, y = b.vertex(b.edgeEnd(id)).point;
        if (terminations.count(eid)) {
            // Conservare la curva 3D del rifilo. Cambiano solo le
            // coordinate parametriche sul cilindro appena certificato.
            for (auto use : {e.forward, e.backward}) {
                const auto index = out.finFace(use).index;
                if (!replacements.count(index))
                    continue;
                auto &fin = out.fin(use);
                const auto &support = *replacements.at(index);
                if (support.type() != SurfaceType::Cylinder)
                    return {};
                fin.pcurve = fitPCurve(support, e.curve, e.range, eps, &fin.pcurveTolerance);
                if (!fin.pcurve)
                    return {};
            }
            continue;
        }
        if (auto tor = dynamic_cast<const ToroidalSurface *>(fa.surface.get())) {
            auto center = tor->frame().origin();
            if (fb.surface->type() == SurfaceType::Plane)
                center += tor->minorRadius() * normal(fb);
            else if (auto cy = dynamic_cast<const CylindricalSurface *>(fb.surface.get())) {
                if (replacements.count(d.index)) {
                    auto o = cy->frame().origin(), axis = cy->frame().zDir();
                    center = o + dot(center - o, axis) * axis;
                }
            } else
                return {};
            auto u = x - center, v = y - center;
            auto axis = cross(u, v);
            if (norm(axis) <= eps * eps || std::abs(norm(u) - norm(v)) > eps)
                return {};
            e.range = {0., std::atan2(norm(axis), dot(u, v))};
            e.curve = std::make_shared<Circle<3>>(center, u, cross(axis, u), norm(u));
        } else if (fa.surface->type() == SurfaceType::Cylinder && fb.surface->type() == SurfaceType::Plane) {
            e.curve = std::make_shared<Line<3>>(x, y - x);
            e.range = {0., distance(x, y)};
        } else
            return {};
        for (auto use : {e.forward, e.backward}) {
            auto &fin = out.fin(use);
            fin.pcurve = exactPCurve(*out.face(out.finFace(use)).surface, e.curve, e.range);
            if (!fin.pcurve)
                return {};
            fin.pcurveTolerance = 0.;
        }
    }
    if (!checkBody(out, {true, true, true}).empty())
        return {};
    return out;
}
} // namespace ForgeCad::Kernel::detail

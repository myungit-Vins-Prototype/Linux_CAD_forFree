#include "cad_shape_analysis.h"
#include "fk_cancel.h"
#include "fk_tessellate.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <QSet>

namespace ForgeCad {
namespace {
using namespace Kernel;

// Integra in coordinate UV normalizzate. I triangoli delimitano soltanto
// la zona disegnabile, la direzione viene dalla seconda forma fondamentale.
struct Domain {
    Vec2 origin, extent;
    std::vector<std::pair<Vec2, Vec2>> boundary;
    std::vector<Vec2> seeds;

    Vec2 uv(Vec2 q) const { return origin + Vec2(q.x()*extent.x(), q.y()*extent.y()); }

    explicit Domain(const FaceMesh &mesh, int n) {
        if (mesh.triangles.empty() || mesh.parameters.empty()) return;
        Vec2 high = origin = mesh.parameters.front();
        for (auto v : mesh.parameters) {
            if (!isFinite(v)) return;
            for (int i = 0; i < 2; ++i) {
                origin[i] = std::min(origin[i], v[i]);
                high[i] = std::max(high[i], v[i]);
            }
        }
        extent = high - origin;
        if (!(extent.x() > 0 && extent.y() > 0)) return;
        const auto unit = [&](int id) {
            const Vec2 p = mesh.parameters.at(id) - origin;
            return Vec2(p.x()/extent.x(), p.y()/extent.y());
        };
        // Il bordo di una mesh di faccia include fori e tagli periodici.
        std::set<std::pair<int,int>> open;
        std::vector<bool> inside(n*n);
        Vec2 fallback;
        double largest = 0;
        for (auto tri : mesh.triangles) {
            cancellationPoint();
            for (int k = 0; k < 3; ++k) {
                const auto edge = std::minmax(tri[k], tri[(k+1)%3]);
                if (!open.erase(edge)) open.insert(edge);
            }
            const auto a = unit(tri[0]), b = unit(tri[1]), c = unit(tri[2]);
            const double area = cross(b-a, c-a);
            if (area == 0) continue;
            if (std::abs(area) > largest) {
                largest = std::abs(area);
                fallback = (a+b+c)/3.;
            }
            const auto first = [&](int i) { return std::max(0, int(std::ceil(n*std::min({a[i],b[i],c[i]})-.5))); };
            const auto last = [&](int i) { return std::min(n-1, int(std::floor(n*std::max({a[i],b[i],c[i]})-.5))); };
            for (int i = first(0); i <= last(0); ++i) for (int j = first(1); j <= last(1); ++j) {
                Vec2 q((i+.5)/n, (j+.5)/n);
                if (cross(b-a,q-a)*area >= 0 && cross(c-b,q-b)*area >= 0 && cross(a-c,q-c)*area >= 0)
                    inside[i*n+j] = true;
            }
        }
        for (auto [a,b] : open) boundary.emplace_back(unit(a), unit(b));
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j)
            if (inside[i*n+j]) seeds.emplace_back((i+.5)/n, (j+.5)/n);
        if (seeds.empty() && largest > 0) seeds.push_back(fallback);
    }

    // Ferma il singolo passo alla prima intersezione, anche se il
    // foro è più stretto del passo e l'estremo ricadrebbe all'interno.
    double clip(Vec2 q, Vec2 delta) const {
        double end = 1.;
        for (auto [a,b] : boundary) {
            const auto edge = b-a;
            const double det = cross(delta, edge);
            if (det == 0) continue;
            const double t = cross(a-q, edge)/det;
            // Un seme può trovarsi esattamente sul contorno di un foro.
            if (t < 0 || t >= end) continue;
            const double s = cross(a-q, delta)/det;
            if (s >= 0 && s <= 1) end = t;
        }
        for (int i = 0; i < 2; ++i) if (delta[i] != 0)
            end = std::min(end, ((delta[i] > 0 ? 1. : 0.)-q[i])/delta[i]);
        return end;
    }
};

struct Field {
    const Surface &surface;
    const Domain &domain;
    double sense;

    bool direction(Vec2 q, int family, Vec2 &unit) const {
        Vec3 d[9];
        const Vec2 uv = domain.uv(q);
        surface.evaluate(uv.x(), uv.y(), 2, d);
        const auto a = d[3], b = d[1], n = cross(a,b);
        const double E = squaredNorm(a), G = squaredNorm(b), det = squaredNorm(n);
        if (!(det > 1e-24*E*G) || !(E > 0)) return false;
        const auto normal = n*(sense/std::sqrt(det));
        // Base tangente ortonormale (a, b-proj_a b). Diagonalizzare
        // direttamente in UV sarebbe errato per griglie oblique o scalate.
        const double r = dot(a,b)/E;
        const double e = dot(normal,d[6]), f = dot(normal,d[4]), g = dot(normal,d[2]);
        const double xx = e/E, xy = (f-r*e)/std::sqrt(det), yy = (g-r*(2*f-r*e))*E/det;
        const double spread = std::hypot(xx-yy, 2*xy);
        if (!(spread > 1e-8*std::max({std::abs(xx), std::abs(yy), 1e-7}))) return false;
        const double theta = .5*std::atan2(2*xy, xx-yy) + family*kHalfPi;
        const double v = std::sin(theta)*std::sqrt(E/det);
        const double u = std::cos(theta)/std::sqrt(E)-r*v;
        unit = Vec2(u/domain.extent.x(), v/domain.extent.y());
        const double length = norm(unit);
        if (!(length > 0 && std::isfinite(length))) return false;
        unit = unit/length;
        return true;
    }

    Vec3 point(Vec2 q) const {
        auto uv = domain.uv(q);
        return surface.point(uv.x(), uv.y());
    }
};

void trace(const Field &field, int family, int n, ShapeAnalysis &out) {
    const QVector4D color = family ? QVector4D(1,.30f,.78f,1) : QVector4D(.05f,.95f,1,1);
    const auto vertex = [&](Vec3 p) { return OverlayVertex{QVector3D(p.x(),p.y(),p.z()),color}; };
    const int size = 4*n;
    std::vector<bool> visited(size*size);
    const auto cell = [&](Vec2 q) {
        return std::clamp(int(q.x()*size),0,size-1)*size + std::clamp(int(q.y()*size),0,size-1);
    };
    const int steps = std::max(64, n*10);
    for (auto seed : field.domain.seeds) {
        cancellationPoint();
        if (visited[cell(seed)]) continue;
        Vec2 start;
        if (!field.direction(seed,family,start)) continue;
        visited[cell(seed)] = true;
        for (double sign : {-1., 1.}) {
            Vec2 q = seed, last = start*sign;
            Vec3 p = field.point(q);
            // Campo di rette: mantieni il verso al cambio di segno
            // dell'autovettore. Passo del punto medio nei due sensi.
            for (int i = 0; i < 3*steps; ++i) {
                if (i%16 == 0) cancellationPoint();
                Vec2 a,b;
                if (!field.direction(q,family,a) || std::abs(dot(a,last)) < .7) break;
                if (dot(a,last) < 0) a = -a;
                const Vec2 predictor = a/double(steps);
                const auto mid = q + predictor*(.5*field.domain.clip(q,predictor));
                if (!field.direction(mid,family,b) || std::abs(dot(a,b)) < .7) break;
                if (dot(a,b) < 0) b = -b;
                const Vec2 delta = b/double(steps);
                const double span = field.domain.clip(q,delta);
                if (!(span > 1e-9)) break;
                const Vec2 next = q+delta*span;
                if (cell(next) != cell(q) && visited[cell(next)]) break;
                const auto end = field.point(next);
                if (!isFinite(p) || !isFinite(end)) break;
                out.lines.append(vertex(p));
                out.lines.append(vertex(end));
                visited[cell(next)] = true;
                if (span < 1.) break;
                p = end;
                q = next;
                last = b;
            }
        }
    }
}
} // namespace

ShapeAnalysis analyzePrincipalLines(const ExtrusionObject &body, int density, const QVector<int> &visibleFaces) {
    ShapeAnalysis result;
    if (!body.forgeBody) return result;
    const int n = std::clamp(density, 1, 16);
    TessellationOptions options;
    options.threads = 1;
    const QSet<int> visible(visibleFaces.begin(), visibleFaces.end());
    for (auto id : body.forgeBody->faces()) {
        if (!visible.isEmpty() && !visible.contains(id.index)) continue;
        const auto &face = body.forgeBody->face(id);
        if (face.surface && face.surface->type() != SurfaceType::Plane && face.surface->type() != SurfaceType::Sphere)
            options.faces.push_back(id);
    }
    int skipped = 0;
    if (!options.faces.empty()) {
        const auto mesh = tessellate(*body.forgeBody, options);
        skipped = mesh.failedFaces;
        for (const auto &fm : mesh.faces) {
            cancellationPoint();
            try {
                const auto &face = body.forgeBody->face(fm.face);
                const Domain domain(fm,n);
                const Field field{*face.surface, domain, face.sense ? 1. : -1.};
                for (int family : {0,1}) trace(field,family,n,result);
            } catch (const std::domain_error &) {
                ++skipped;
            }
        }
    }
    result.report << (result.lines.isEmpty()
        ? QStringLiteral("Nessuna direzione principale distinta valutabile.")
        : QStringLiteral("Le linee si fermano ai rifili e dove le direzioni non sono distinguibili."));
    if (skipped) result.report << QStringLiteral("Facce incomplete: %1.").arg(skipped);
    return result;
}
} // namespace ForgeCad

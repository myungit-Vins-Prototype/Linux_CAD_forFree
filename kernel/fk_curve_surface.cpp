#include "fk_cap_offset.h"
#include "fk_curve_surface.h"

#include <algorithm>
#include <map>
#include <limits>
#include <cmath>
#include <stdexcept>

#include "fk_bernstein.h"
#include "fk_cancel.h"
#include "fk_curve_algo.h"
#include "fk_nurbs.h"
#include "fk_surface_algo.h"
#include "fk_surface_distance.h"

namespace ForgeCad::Kernel {
namespace {

bool conservativeCurveBox(const Curve<3> &curve, const Interval &range) {
    if (!range.isFinite()) return false;
    switch (curve.type()) {
    case CurveType::Line: case CurveType::Circle: case CurveType::Ellipse: return true;
    case CurveType::BSpline: return range.lo >= curve.domain().lo && range.hi <= curve.domain().hi;
    case CurveType::Trimmed: return conservativeCurveBox(*static_cast<const TrimmedCurve<3> &>(curve).basis(), range);
    case CurveType::Transformed: return conservativeCurveBox(*static_cast<const TransformedCurve &>(curve).basis(), range);
    default: return false;
    }
}

std::vector<double> rootsAndTouchings(const BernsteinPolynomial &p, double valueTolerance, bool &touching) {
    std::vector<double> result = p.roots();
    if (p.degree() >= 2)
        for (double s : p.derivative().roots())
            if (std::fabs(p.evaluate(s)) <= valueTolerance) {
                result.push_back(s);
                touching = true;
            }
    return result;
}

// Parametro della curva originale per un punto trovato su un tratto di
// Bezier: le B-spline conservano il parametro, le altre curve no.
double curveParameter(const Curve<3> &curve, const Interval &range, const BSplineCurve<3> &piece, double s) {
    if (curve.type() == CurveType::BSpline) return range.clamp(s);
    return projectPoint(curve, piece.point(s), range).parameter;
}

void sortAndMerge(CurveSurfaceIntersection &out, const Curve<3> &curve, double tolerance) {
    std::sort(out.parameters.begin(), out.parameters.end());
    std::vector<double> unique;
    for (double t : out.parameters)
        if (unique.empty() || distance(curve.point(t), curve.point(unique.back())) > tolerance) unique.push_back(t);
    out.parameters = std::move(unique);
    std::sort(out.coincident.begin(), out.coincident.end(), [](const Interval &a, const Interval &b) { return a.lo < b.lo; });
    std::vector<Interval> merged;
    for (const Interval &piece : out.coincident) {
        if (!merged.empty() && piece.lo <= merged.back().hi + 1e-12 * (1.0 + std::fabs(piece.lo))) merged.back().hi = std::max(merged.back().hi, piece.hi);
        else merged.push_back(piece);
    }
    out.coincident = std::move(merged);
    out.parameters.erase(std::remove_if(out.parameters.begin(), out.parameters.end(), [&](double t) {
        for (const Interval &piece : out.coincident)
            if (t > piece.lo && t < piece.hi) return true;
        return false;
    }), out.parameters.end());
}

}

bool hasImplicitEquation(const Surface &surface) {
    const SurfaceType type = surface.type();
    return type == SurfaceType::Sphere || type == SurfaceType::Cone || type == SurfaceType::Torus;
}

CurveSurfaceIntersection implicitCurveSurface(const Curve<3> &curve, const Interval &range, const Surface &surface, double tolerance,
                                              bool *touching) {
    CurveSurfaceIntersection out;
    bool anyTouching = false;
    // Sistema locale: origine nel centro (sfera, toro) o nel vertice (cono), z sull'asse.
    Frame3 frame;
    if (surface.type() == SurfaceType::Sphere) frame = static_cast<const SphericalSurface &>(surface).frame();
    else if (surface.type() == SurfaceType::Torus) frame = static_cast<const ToroidalSurface &>(surface).frame();
    else if (surface.type() == SurfaceType::Cone) {
        const auto &cone = static_cast<const ConicalSurface &>(surface);
        frame = Frame3(cone.apex(), cone.frame().zDir(), cone.frame().xDir());
    } else {
        throw std::domain_error("implicitCurveSurface: superficie senza equazione implicita");
    }
    for (const BSplineCurve<3> &piece : rationalBezierPieces(curve, range)) {
        const int count = piece.poleCount();
        std::vector<double> xs(count), ys(count), zs(count), ws(count);
        double largestWeight = 0.0, largestRho = 0.0;
        for (int i = 0; i < count; ++i) {
            const double w = piece.weight(i);
            const Vec3 local = frame.toLocal(piece.poles()[i]);
            xs[i] = w * local.x();
            ys[i] = w * local.y();
            zs[i] = w * local.z();
            ws[i] = w;
            largestWeight = std::max(largestWeight, w);
            largestRho = std::max(largestRho, std::hypot(local.x(), local.y()));
        }
        const BernsteinPolynomial x(xs), y(ys), z(zs), w(ws);
        BernsteinPolynomial f;
        double gradient = 1.0;  // |grad F| sulla superficie, per la tolleranza sui valori
        int degree = 2;
        switch (surface.type()) {
        case SurfaceType::Sphere: {
            const double r = static_cast<const SphericalSurface &>(surface).radius();
            f = x * x + y * y + z * z - w * w * (r * r);
            gradient = 2.0 * r;
            break;
        }
        case SurfaceType::Cone: {
            const double k = std::tan(static_cast<const ConicalSurface &>(surface).semiAngle());
            f = x * x + y * y - z * z * (k * k);
            gradient = 2.0 * std::max(largestRho, tolerance);
            break;
        }
        default: {
            const auto &torus = static_cast<const ToroidalSurface &>(surface);
            const double big = torus.majorRadius(), small = torus.minorRadius();
            const BernsteinPolynomial q = x * x + y * y + z * z + w * w * (big * big - small * small);
            f = q * q - w * w * (x * x + y * y) * (4.0 * big * big);
            gradient = 8.0 * big * small * std::max(largestRho, tolerance);
            degree = 4;
            break;
        }
        }
        const double valueTolerance = 0.2 * tolerance * gradient * std::pow(largestWeight, degree);
        const Interval dom = piece.domain();
        double largestCoefficient = 0.0;
        for (double c : f.coefficients()) largestCoefficient = std::max(largestCoefficient, std::fabs(c));
        if (largestCoefficient <= valueTolerance) {
            // Tratto sulla superficie (un polinomio nullo su un intervallo e' nullo ovunque).
            const double a = curveParameter(curve, range, piece, dom.lo), b = curveParameter(curve, range, piece, dom.hi);
            out.coincident.push_back({std::min(a, b), std::max(a, b)});
            continue;
        }
        for (double s : rootsAndTouchings(f, valueTolerance, anyTouching)) {
            const double t = dom.lo + s * dom.length();
            out.parameters.push_back(curveParameter(curve, range, piece, t));
        }
    }
    // Rifinitura con Newton su F(C(t)) nel parametro della curva: le radici
    // di Bernstein su un tratto lungo hanno solo la precisione relativa del tratto.
    auto implicitValue = [&](const Vec3 &p, Vec3 &gradient) {
        const Vec3 x = frame.toLocal(p);
        switch (surface.type()) {
        case SurfaceType::Sphere: {
            const double r = static_cast<const SphericalSurface &>(surface).radius();
            gradient = frame.directionToGlobal(2.0 * x);
            return squaredNorm(x) - r * r;
        }
        case SurfaceType::Cone: {
            const double k = std::tan(static_cast<const ConicalSurface &>(surface).semiAngle());
            gradient = frame.directionToGlobal(Vec3(2.0 * x.x(), 2.0 * x.y(), -2.0 * k * k * x.z()));
            return x.x() * x.x() + x.y() * x.y() - k * k * x.z() * x.z();
        }
        default: {
            const auto &torus = static_cast<const ToroidalSurface &>(surface);
            const double big = torus.majorRadius(), small = torus.minorRadius();
            const double q = squaredNorm(x) + big * big - small * small;
            gradient = frame.directionToGlobal(4.0 * q * x - 8.0 * big * big * Vec3(x.x(), x.y(), 0.0));
            return q * q - 4.0 * big * big * (x.x() * x.x() + x.y() * x.y());
        }
        }
    };
    for (double &t : out.parameters) {
        for (int iteration = 0; iteration < 8; ++iteration) {
            Vec3 c[2], gradient;
            curve.evaluate(t, 1, c);
            const double value = implicitValue(c[0], gradient), slope = dot(gradient, c[1]);
            if (!(std::fabs(slope) > 1e-300)) break;
            const double next = range.clamp(t - value / slope);
            Vec3 g2;
            if (std::fabs(implicitValue(curve.point(next), g2)) >= std::fabs(value)) break;
            t = next;
        }
    }
    sortAndMerge(out, curve, tolerance);
    if (touching) *touching = anyTouching;
    return out;
}

Box patchBox(const BSplineSurface &patch) {
    Box box;
    for (int i = 0; i < patch.uPoleCount(); ++i)
        for (int j = 0; j < patch.vPoleCount(); ++j) box.add(patch.pole(i, j));
    return box;
}

std::pair<BSplineSurface, BSplineSurface> splitPatch(const BSplineSurface &patch, bool alongU) {
    const int nu = patch.uPoleCount(), nv = patch.vPoleCount();
    const int lines = alongU ? nv : nu, length = alongU ? nu : nv, degree = alongU ? patch.uDegree() : patch.vDegree();
    const std::vector<double> &knots = alongU ? patch.uKnots() : patch.vKnots();
    const Interval dom = alongU ? patch.uDomain() : patch.vDomain();
    const double middle = 0.5 * (dom.lo + dom.hi);
    // Una singola pezza clamped usa direttamente l'inserimento del nodo
    // in coordinate omogenee. Stesso ordine aritmetico di insertKnot:
    // evita curve temporanee, estrazione dei tratti e validazioni ripetute.
    const bool bezier = length == degree + 1
        && std::all_of(knots.begin(), knots.begin() + degree + 1, [&](double t) { return t == dom.lo; })
        && std::all_of(knots.end() - degree - 1, knots.end(), [&](double t) { return t == dom.hi; });
    if (bezier && middle > dom.lo && middle < dom.hi) {
        std::vector<Vec3> left(std::size_t(nu * nv)), right(left.size());
        std::vector<double> leftWeights, rightWeights;
        if (patch.isRational()) { leftWeights.resize(left.size()); rightWeights.resize(left.size()); }
        std::vector<Vec3> work(length);
        std::vector<double> weights(length);
        const double alpha = (middle - dom.lo) / (dom.hi - dom.lo);
        for (int line = 0; line < lines; ++line) {
            cancellationPoint();
            auto index = [&](int k) { return std::size_t(alongU ? k * nv + line : line * nv + k); };
            for (int k = 0; k < length; ++k) {
                const int i = alongU ? k : line, j = alongU ? line : k;
                weights[k] = patch.weight(i, j);
                work[k] = patch.pole(i, j) * weights[k];
            }
            auto store = [&](int k, int w, bool first) {
                (first ? left : right)[index(k)] = work[w] / weights[w];
                if (patch.isRational()) (first ? leftWeights : rightWeights)[index(k)] = weights[w];
            };
            store(0, 0, true);
            store(degree, degree, false);
            for (int level = 1; level <= degree; ++level) {
                for (int k = 0; k <= degree - level; ++k) {
                    work[k] = alpha * work[k + 1] + (1.0 - alpha) * work[k];
                    weights[k] = alpha * weights[k + 1] + (1.0 - alpha) * weights[k];
                }
                store(level, 0, true);
                store(degree - level, degree - level, false);
            }
        }
        auto assemble = [&](bool first) {
            std::vector<double> splitKnots(std::size_t(2 * (degree + 1)), middle);
            if (first) std::fill(splitKnots.begin(), splitKnots.begin() + degree + 1, dom.lo);
            else std::fill(splitKnots.end() - degree - 1, splitKnots.end(), dom.hi);
            return BSplineSurface(patch.uDegree(), patch.vDegree(), alongU ? splitKnots : patch.uKnots(),
                                  alongU ? patch.vKnots() : splitKnots, nu, nv,
                                  std::move(first ? left : right), std::move(first ? leftWeights : rightWeights));
        };
        return {assemble(true), assemble(false)};
    }
    std::vector<BSplineCurve<3>> first, second;
    for (int line = 0; line < lines; ++line) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int k = 0; k < length; ++k) {
            const int i = alongU ? k : line, j = alongU ? line : k;
            poles.push_back(patch.pole(i, j));
            if (patch.isRational()) weights.push_back(patch.weight(i, j));
        }
        const std::vector<BSplineCurve<3>> halves = BSplineCurve<3>(degree, knots, std::move(poles), std::move(weights)).insertKnot(middle, degree).bezierSegments();
        first.push_back(halves.front());
        second.push_back(halves.back());
    }
    auto assemble = [&](const std::vector<BSplineCurve<3>> &curves) {
        const int count = curves.front().poleCount();
        const int newU = alongU ? count : nu, newV = alongU ? nv : count;
        std::vector<Vec3> poles(std::size_t(newU * newV));
        std::vector<double> weights;
        if (patch.isRational()) weights.resize(poles.size());
        for (int line = 0; line < lines; ++line)
            for (int k = 0; k < count; ++k) {
                const int i = alongU ? k : line, j = alongU ? line : k;
                poles[std::size_t(i * newV + j)] = curves[std::size_t(line)].poles()[k];
                if (patch.isRational()) weights[std::size_t(i * newV + j)] = curves[std::size_t(line)].weight(k);
            }
        return BSplineSurface(patch.uDegree(), patch.vDegree(), alongU ? curves.front().knots() : patch.uKnots(),
                              alongU ? patch.vKnots() : curves.front().knots(), newU, newV, std::move(poles), std::move(weights));
    };
    return {assemble(first), assemble(second)};
}

namespace {

struct NumericSearch {
    const Curve<3> &curve;
    Interval range;
    const Surface &surface;
    double tolerance, scale;
    CurveSurfaceIntersection &out;
    bool touching = false;
    int leaves = 0;
    // Box dei poli delle pezze (contengono la superficie): un punto lontano da
    // tutti non sta sulla superficie, senza proiettarlo (la proiezione su una
    // B-spline con molti nodi costa millisecondi).
    std::vector<Box> boxes;
    // Per le B-spline la gerarchia dei box delle pezze sostituisce `boxes`.
    std::shared_ptr<const BSplineSurface::PatchTree> tree;

    Box bounds(const BSplineSurface &patch) const {
        return surface.type() == SurfaceType::CapOffset
            ? static_cast<const CapOffsetSurface &>(surface).patchBounds(patch) : patchBox(patch);
    }

    bool overlapsLine(const Box &box) const {
        if(curve.type()!=CurveType::Line)return true;
        const auto &line=static_cast<const Line<3>&>(curve);Interval hit;
        return clipLineToBox(line.origin(),line.direction(),box.padded(tolerance),hit)&&
               hit.hi>=range.lo&&hit.lo<=range.hi;
    }
    bool maybeOnSurface(const Vec3 &x) const {
        if (tree && !tree->nodes.empty()) {
            std::vector<int> stack{0};
            while (!stack.empty()) {
                const auto &node = tree->nodes[std::size_t(stack.back())];
                stack.pop_back();
                bool inside = true;
                for (int k = 0; k < 3 && inside; ++k) inside = x[k] >= node.lo[k] - tolerance && x[k] <= node.hi[k] + tolerance;
                if (!inside) continue;
                if (node.leaf >= 0) return true;
                stack.push_back(node.first);
                stack.push_back(node.second);
            }
            return false;
        }
        if (boxes.empty()) return true;
        for (const Box &box : boxes) {
            bool inside = true;
            for (int k = 0; k < 3 && inside; ++k) inside = x[k] >= box.lo[k] - tolerance && x[k] <= box.hi[k] + tolerance;
            if (inside) return true;
        }
        return false;
    }
    // Risposte gia' date per i tratti (dal loro intervallo): lo stesso tratto
    // si confronta con molte pezze, e la risposta non dipende dalla pezza.
    std::map<std::pair<double, double>, bool> onCache;
    // Il tratto giace sulla superficie (9 campioni; prima i box, poi le proiezioni).
    bool onSurface(const BSplineCurve<3> &piece) {
        const Interval dom = piece.domain();
        const auto key = std::make_pair(dom.lo, dom.hi);
        if (const auto found = onCache.find(key); found != onCache.end()) return found->second;
        const bool on = onSurfaceUncached(piece);
        onCache.emplace(key, on);
        return on;
    }
    bool onSurfaceUncached(const BSplineCurve<3> &piece) const {
        const Interval dom = piece.domain();
        for (int i = 0; i <= 8; ++i)
            if (!maybeOnSurface(piece.point(dom.lo + dom.length() * i / 8.0))) return false;
        Vec2 hint(NAN, NAN);
        for (int i = 0; i <= 8; ++i)
            if (!surfaceWithinTolerance(surface, piece.point(dom.lo + dom.length() * i / 8.0), tolerance, &hint)) return false;
        return true;
    }

    bool newton(const BSplineCurve<3> &piece, const BSplineSurface &patch, double &s, double &u, double &v) const {
        const Interval ds = piece.domain(), du = patch.uDomain(), dv = patch.vDomain();
        // Per una parallela si suddivide la base solo per i limiti UV.
        // Tutte le valutazioni, comprese le derivate, usano S + d N.
        const Surface &target = surface.type() == SurfaceType::CapOffset ? surface : patch;
        for (int iteration = 0; iteration < 30; ++iteration) {
            Vec3 c[2], p[4];
            piece.evaluate(s, 1, c);
            target.evaluate(u, v, 1, p);
            const Vec3 f = c[0] - p[0];
            if (norm(f) <= 1e-3 * tolerance) return true;
            const Vec3 &cs = c[1], &pu = p[Surface::derivativeIndex(1, 0, 1)], &pv = p[Surface::derivativeIndex(0, 1, 1)];
            // [C' -Pu -Pv] (ds, du, dv) = -f: Cramer.
            const Vec3 a = cs, b = -pu, e = -pv;
            const double det = dot(a, cross(b, e));
            if (!(std::fabs(det) > 1e-300)) return false;
            const double x = dot(-f, cross(b, e)) / det, y = dot(a, cross(-f, e)) / det, z = dot(a, cross(b, -f)) / det;
            s = ds.clamp(s + x);
            u = du.clamp(u + y);
            v = dv.clamp(v + z);
        }
        Vec3 c[1], p[1];
        piece.evaluate(s, 0, c);
        target.evaluate(u, v, 0, p);
        return distance(c[0], p[0]) <= tolerance;
    }

    void leaf(const BSplineCurve<3> &piece, const BSplineSurface &patch) {
        if (++leaves > 200000) throw std::domain_error("numericCurveSurface: troppe suddivisioni");
        const Interval ds = piece.domain(), du = patch.uDomain(), dv = patch.vDomain();
        double s = 0.5 * (ds.lo + ds.hi), u = 0.5 * (du.lo + du.hi), v = 0.5 * (dv.lo + dv.hi);
        const bool converged = newton(piece, patch, s, u, v);
        const Vec3 x = piece.point(converged ? s : 0.5 * (ds.lo + ds.hi));
        // Con Newton convergente il punto sta sulla pezza, che e' una parte
        // esatta della superficie: non serve proiettarlo.
        if (!converged) {
            // Newton non converge nelle tangenze: basta la distanza dalla superficie.
            if (!maybeOnSurface(x) || !surfaceWithinTolerance(surface, x, tolerance)) return;
            touching = true;
        }
        out.parameters.push_back(curveParameter(curve, range, piece, converged ? s : 0.5 * (ds.lo + ds.hi)));
    }

    // Una retta su una pezza polinomiale regolare non richiede decine di
    // bisezioni. La norma di I-AJ, limitata dai poli delle derivate Bezier,
    // certifica l'iniettivita' della proiezione sull'intera pezza convessa.
    // Newton trova una radice; il limite prova che non ne omettiamo altre.
    // Se il limite non riesce (razionale, piega, tangenza o Newton fuori
    // pezza) si mantiene la ricerca completa precedente.
    bool uniqueLineHit(const BSplineCurve<3> &piece,const BSplineSurface &patch) {
        if(curve.type()!=CurveType::Line||patch.isRational())return false;
        const auto u=patch.uDomain(),v=patch.vDomain();const auto c=piece.domain();
        Vec3 data[4],line[2];patch.evaluate(.5*u.lo+.5*u.hi,.5*v.lo+.5*v.hi,1,data);
        piece.evaluate(.5*c.lo+.5*c.hi,1,line);
        const auto direction=normalized(line[1]);
        const auto a=u.length()*(data[2]-dot(data[2],direction)*direction);
        const auto b=v.length()*(data[1]-dot(data[1],direction)*direction);
        const double aa=dot(a,a),bb=dot(b,b),ab=dot(a,b),det=aa*bb-ab*ab;
        if(!(det>1e-12*aa*bb))return false;
        const auto rowU=(bb*a-ab*b)/det,rowV=(aa*b-ab*a)/det;
        double error[2][2]={{0,0},{0,0}};
        for(int axis=0;axis<2;++axis) {
            const int nu=patch.uPoleCount()-(axis==0),nv=patch.vPoleCount()-(axis==1);
            const double degree=axis==0?patch.uDegree():patch.vDegree();
            for(int i=0;i<nu;++i)for(int j=0;j<nv;++j) {
                const auto d=degree*(patch.pole(i+(axis==0),j+(axis==1))-patch.pole(i,j));
                error[0][axis]=std::max(error[0][axis],std::fabs(dot(rowU,d)-(axis==0?1.:0.)));
                error[1][axis]=std::max(error[1][axis],std::fabs(dot(rowV,d)-(axis==1?1.:0.)));
            }
        }
        if(std::max(error[0][0]+error[0][1],error[1][0]+error[1][1])>=.5)return false;
        // Operatore di Newton precondizionato T(q)=q-A F(q). Una radice
        // dovrebbe appartenere sia al rettangolo [0,1]^2 sia a T(rect).
        // Limiti disgiunti certificano l'assenza, senza bisezioni su pezze
        // vicine al raggio che il solo box 3D non riesce a escludere.
        const Vec3 rows[2]={rowU,rowV};
        for(int i=0;i<2;++i) {
            const double center=.5-dot(rows[i],data[0]-line[0]);
            const double radius=.5*(error[i][0]+error[i][1])+tolerance*norm(rows[i])+1e-12*(1+std::fabs(center));
            if(center+radius<0||center-radius>1)return true;
        }
        double t=.5*c.lo+.5*c.hi,x=.5*u.lo+.5*u.hi,y=.5*v.lo+.5*v.hi;
        if(!newton(piece,patch,t,x,y))return false;
        out.parameters.push_back(curveParameter(curve,range,piece,t));return true;
    }

    void search(const BSplineCurve<3> &piece, const BSplineSurface &patch, int depth) {
        Box curveBox;
        for (const Vec3 &p : piece.poles()) curveBox.add(p);
        const Box surfaceBox = bounds(patch);
        if (!curveBox.padded(tolerance).overlaps(surfaceBox)) return;
        if (!overlapsLine(surfaceBox)) return;
        if (surface.type() != SurfaceType::CapOffset && uniqueLineHit(piece, patch)) return;
        const double dc = curveBox.diagonal(), dsurf = surfaceBox.diagonal();
        // Tratto (gia' diviso) che giace sulla superficie: un pezzo comune,
        // non una radice (la suddivisione non finirebbe mai).
        if (depth >= 4 && dc >= dsurf) {
            const Interval dom = piece.domain();
            if (onSurface(piece)) {
                const double a = curveParameter(curve, range, piece, dom.lo), b = curveParameter(curve, range, piece, dom.hi);
                out.coincident.push_back({std::min(a, b), std::max(a, b)});
                return;
            }
        }
        if ((dc <= 1e-4 * scale && dsurf <= 1e-4 * scale) || depth > 60) {
            leaf(piece, patch);
            return;
        }
        if (dc >= dsurf) {
            const Interval dom = piece.domain();
            const std::vector<BSplineCurve<3>> halves = piece.insertKnot(0.5 * (dom.lo + dom.hi), piece.degree()).bezierSegments();
            search(halves.front(), patch, depth + 1);
            search(halves.back(), patch, depth + 1);
        } else {
            // Si divide nella direzione in cui la pezza e' piu' lunga.
            const double uLength = distance(patch.pole(patch.uPoleCount() - 1, 0), patch.pole(0, 0))
                                 + distance(patch.pole(patch.uPoleCount() - 1, patch.vPoleCount() - 1), patch.pole(0, patch.vPoleCount() - 1));
            const double vLength = distance(patch.pole(0, patch.vPoleCount() - 1), patch.pole(0, 0))
                                 + distance(patch.pole(patch.uPoleCount() - 1, patch.vPoleCount() - 1), patch.pole(patch.uPoleCount() - 1, 0));
            const bool alongU = uLength >= vLength;
            const auto [a, b] = splitPatch(patch, alongU);
            search(piece, a, depth + 1);
            search(piece, b, depth + 1);
        }
    }
};

}

std::vector<Interval> curveOnSurface(const Curve<3> &curve, const Interval &range, const Surface &surface, double tolerance,
                                     const std::vector<std::pair<CurvePtr<3>, Interval>> &snap) {
    // Sopra la superficie con i parametri dentro il dominio (oltre il bordo
    // la superficie finisce anche se il polinomio prosegue).
    const Interval ud = surface.uDomain(), vd = surface.vDomain();
    Vec2 hint(NAN, NAN);
    auto on = [&](double t) {
        const Vec3 x = curve.point(t);
        if (surface.type() == SurfaceType::BSpline) {
            if (!surfaceMayBeWithinTolerance(surface, x, tolerance) ||
                !surfaceWithinTolerance(surface, x, tolerance, &hint)) return false;
            return distance(surface.point(ud.clamp(hint.x()), vd.clamp(hint.y())), x) <= tolerance;
        }
        const SurfaceProjection q = projectPoint(surface, x);
        return distance(surface.point(ud.clamp(q.u), vd.clamp(q.v)), x) <= tolerance;
    };
    const int count = 64;
    std::vector<bool> flags(count + 1);
    for (int k = 0; k <= count; ++k) flags[std::size_t(k)] = on(range.lo + range.length() * k / count);
    // Linee a cui agganciarsi: bordi del dominio e, sulle B-spline, linee di
    // nodo (dove un'altra superficie che coincideva puo' separarsi).
    std::vector<std::pair<CurvePtr<3>, Interval>> lines = snap;
    if (ud.isFinite() && vd.isFinite()) {
        std::vector<double> us{ud.lo, ud.hi}, vs{vd.lo, vd.hi};
        if (surface.type() == SurfaceType::BSpline) {
            us = surface.uBreakpoints(ud);
            vs = surface.vBreakpoints(vd);
        }
        for (double u : us)
            if (CurvePtr<3> iso = surface.uIso(u)) lines.emplace_back(iso, vd);
        for (double v : vs)
            if (CurvePtr<3> iso = surface.vIso(v)) lines.emplace_back(iso, ud);
    }
    // ... e i nodi della curva stessa (un'isoparametrica della superficie che si separa).
    const std::vector<double> knots = curve.breakpoints(range);
    Box box = curveBox(curve, range);
    const double reach = 1e-2 * std::max(box.diagonal(), 1.0);
    // Passaggio sopra/fuori: bisezione, poi il punto comune alla curva e alla
    // linea piu' vicina (proiezioni alterne).
    auto transition = [&](double lo, double hi, bool loOn) {
        for (int i = 0; i < 60; ++i) {
            const double middle = 0.5 * (lo + hi);
            (on(middle) == loOn ? lo : hi) = middle;
        }
        const double guess = 0.5 * (lo + hi);
        // La media dei due estremi puo' ricadere appena fuori dalla
        // superficie, anche dopo la bisezione. Conserva l'estremo che
        // il predicato ha gia' riconosciuto appartenente al carrier.
        const double inside = loOn ? lo : hi;
        double t = inside, best = reach;
        for (double knot : knots) {
            const double gap = distance(curve.point(knot), curve.point(guess));
            if (gap < best && std::fabs(knot - guess) <= 1e-3 * range.length()) {
                best = gap;
                t = knot;
            }
        }
        const Vec3 guessPoint = curve.point(guess);
        for (const auto &[line, lineRange] : lines) {
            // Un aggancio accettabile dista meno di reach dal punto di
            // transizione e meno di 0.1*tolerance dall'isocurva. Per la
            // disuguaglianza triangolare, un suo box oltre tale somma
            // non puo' dare un candidato; nessuna proiezione e' necessaria.
            if (conservativeCurveBox(*line, lineRange)) {
                const auto candidateBox = curveBox(*line, lineRange);
                const double magnitude = std::max({1.0, norm(guessPoint), norm(candidateBox.lo), norm(candidateBox.hi)});
                const double margin = reach + 0.1 * tolerance + 512.0 * std::numeric_limits<double>::epsilon() * magnitude;
                bool outside = false;
                for (int axis = 0; axis < 3; ++axis)
                    outside = outside || guessPoint[axis] < candidateBox.lo[axis] - margin || guessPoint[axis] > candidateBox.hi[axis] + margin;
                if (outside) continue;
            }
            double s = guess;
            Vec3 onLine;
            for (int iteration = 0; iteration < 50; ++iteration) {
                onLine = projectPoint(*line, curve.point(s), lineRange).point;
                const double next = projectPoint(curve, onLine, range).parameter;
                const bool done = std::fabs(next - s) <= 1e-15 * (1.0 + std::fabs(s));
                s = next;
                if (done) break;
            }
            const double gap = distance(curve.point(s), curve.point(guess));
            if (distance(curve.point(s), onLine) <= 0.1 * tolerance && gap < best) {
                best = gap;
                t = s;
            }
        }
        // Anche gli agganci a nodi/isocurve vanno verificati: i tagli
        // precedenti possono provenire da un'altra coppia di carrier.
        return on(t) ? t : inside;
    };
    std::vector<Interval> result;
    double start = range.lo;
    for (int k = 1; k <= count; ++k) {
        if (flags[std::size_t(k)] == flags[std::size_t(k - 1)]) continue;
        const double t0 = range.lo + range.length() * (k - 1) / count, t1 = range.lo + range.length() * k / count;
        const double t = transition(t0, t1, flags[std::size_t(k - 1)]);
        if (flags[std::size_t(k - 1)]) result.push_back({start, t});
        else start = t;
    }
    if (flags[std::size_t(count)]) result.push_back({start, range.hi});
    return result;
}

CurveSurfaceIntersection numericCurveSurface(const Curve<3> &curve, const Interval &range, const Surface &surface, double tolerance,
                                             bool *touching) {
    CurveSurfaceIntersection out;
    const Interval u = surface.uDomain(), v = surface.vDomain();
    if (!u.isFinite() || !v.isFinite()) throw std::domain_error("numericCurveSurface: superficie illimitata");
    const std::vector<BSplineCurve<3>> pieces = rationalBezierPieces(curve, range);
    // Le pezze di una B-spline (sull'intero dominio) e la gerarchia dei loro
    // box sono in cache nella superficie: la selezione a video ripete
    // l'intersezione a ogni clic, e le superfici a distanza hanno decine di
    // migliaia di pezze (copiarle e guardarle tutte costava centinaia di ms).
    std::shared_ptr<const std::vector<BSplineSurface>> patches;
    std::shared_ptr<const BSplineSurface::PatchTree> tree;
    Box onSurface;
    if (surface.type() == SurfaceType::BSpline) {
        const auto &spline = static_cast<const BSplineSurface &>(surface);
        patches = spline.cachedBezierPatches();
        tree = spline.cachedPatchTree();
        if (tree->nodes.empty()) tree = nullptr;
    }
    if (surface.type() == SurfaceType::CapOffset) {
        const auto &cap = static_cast<const CapOffsetSurface &>(surface);
        patches = cap.basis()->cachedBezierPatches();
        onSurface = cap.patchBounds(*cap.basis());
    } else if (tree) {
        onSurface.add(tree->nodes.front().lo);
        onSurface.add(tree->nodes.front().hi);
    } else {
        const BSplineSurface nurbs = toBSplineSurface(surface, u, v);
        for (int i = 0; i < nurbs.uPoleCount(); ++i)
            for (int j = 0; j < nurbs.vPoleCount(); ++j) onSurface.add(nurbs.pole(i, j));
        if (!patches) patches = std::make_shared<const std::vector<BSplineSurface>>(nurbs.bezierPatches());
    }
    Box all = onSurface;
    for (const BSplineCurve<3> &piece : pieces)
        for (const Vec3 &p : piece.poles()) all.add(p);
    NumericSearch search{curve, range, surface, tolerance, std::max(all.diagonal(), 1e-9), out, false, 0, {}, tree, {}};
    if (!tree)
        for (const BSplineSurface &patch : *patches) search.boxes.push_back(search.bounds(patch));
    for (const BSplineCurve<3> &piece : pieces) {
        // Tratto che giace sulla superficie: la suddivisione non finirebbe mai.
        const Interval dom = piece.domain();
        if (search.onSurface(piece)) {
            const double a = curveParameter(curve, range, piece, dom.lo), b = curveParameter(curve, range, piece, dom.hi);
            out.coincident.push_back({std::min(a, b), std::max(a, b)});
            continue;
        }
        if (!tree) {
            for (const BSplineSurface &patch : *patches) search.search(piece, patch, 0);
            continue;
        }
        // Solo le pezze il cui box tocca quello del tratto (search lo
        // scarterebbe comunque al primo controllo), nell'ordine delle pezze.
        Box pieceBox;
        for (const Vec3 &p : piece.poles()) pieceBox.add(p);
        const Box padded = pieceBox.padded(tolerance);
        std::vector<int> leaves, stack{0};
        while (!stack.empty()) {
            const auto &node = tree->nodes[std::size_t(stack.back())];
            stack.pop_back();
            Box box;
            box.add(node.lo);
            box.add(node.hi);
            if (!padded.overlaps(box)) continue;
            if (!search.overlapsLine(box)) continue;
            if (node.leaf >= 0) {
                leaves.push_back(node.leaf);
                continue;
            }
            stack.push_back(node.first);
            stack.push_back(node.second);
        }
        std::sort(leaves.begin(), leaves.end());
        for (int leaf : leaves) search.search(piece, (*patches)[std::size_t(leaf)], 0);
    }
    // Tratti sulla superficie trovati: estremi esatti (i tratti della
    // suddivisione finiscono in punti qualsiasi), e le radici che vi cadono
    // dentro non sono attraversamenti.
    if (!out.coincident.empty()) {
        out.coincident = curveOnSurface(curve, range, surface, tolerance);
        std::vector<double> kept;
        for (double t : out.parameters) {
            bool inside = false;
            for (const Interval &piece : out.coincident) inside = inside || (t > piece.lo && t < piece.hi);
            if (!inside) kept.push_back(t);
        }
        out.parameters = std::move(kept);
    }
    sortAndMerge(out, curve, tolerance);
    if (touching) *touching = search.touching;
    return out;
}

}

#include "fk_draft_triangle.h"
#include "fk_bernstein.h"
#include "fk_precision.h"
#include <algorithm>

namespace ForgeCad::Kernel::detail {
using P = BernsteinPolynomial;

// Con R raggio dei cilindri, r raggio del raccordo minore, le due
// sponde A e B selezionano una stessa direzione (c,s) nel piano normale
// al rispettivo asse. La sfera ha centro ((R-r)c,(R-r)c,(R-r)s).
// La sezione è l'arco minore con peso w²=(1+s²)/2. Verificare su
// ciascun tratto anche la riga intermedia in coordinate omogenee.
static bool rollingSource(const BSplineSurface &source, const TriangleFrame &f, double r) {
    if (!source.isRational() || source.uDegree() != 3 || source.vDegree() != 2 || source.vPoleCount() != 3)
        return false;
    const auto &[o, x, y, z, a, R, delta] = f;
    const auto center = o + delta * (x + y);
    const double g = R - r, eps = linearResolution();
    // La guida può essere prolungata oltre il polo. Il verso è
    // determinato dalla sezione al piede, dove le sponde sono distinte.
    const auto chord = [&](int row) { return source.pole(row, 0) - source.pole(row, 2); };
    const int first = dot(chord(0) + chord(source.uPoleCount() - 1), x) > 0. ? 0 : 2;
    const P one({1.});
    auto small = [&](const P &p) {
        for (auto h : p.coefficients())
            if (!(std::abs(h) <= eps))
                return false;
        return true;
    };
    for (const auto &patch : source.bezierPatches()) {
        auto coord = [&](int row, Vec3 dir) {
            std::vector<double> coeff;
            for (int i = 0; i < patch.uPoleCount(); ++i)
                coeff.push_back(dot(patch.pole(i, row) - center, dir) * patch.weight(i, row));
            return P(coeff);
        };
        std::vector<double> weights;
        for (int i = 0; i < patch.uPoleCount(); ++i) {
            if (std::abs(patch.weight(i, 0) - 1.) > angularResolution() ||
                std::abs(patch.weight(i, 2) - 1.) > angularResolution())
                return false;
            weights.push_back(patch.weight(i, 1));
        }
        const P w(weights), c = coord(first, x) * (1. / R), s = coord(first, z) * (1. / R), den = one + s * s;
        if (!small((c * c + s * s - one) * R) || !small(coord(first, y) - c * g) ||
            !small(coord(2 - first, x) - c * g) || !small(coord(2 - first, y) - c * R) ||
            !small(coord(2 - first, z) - s * R) || !small((w * w * 2. - den) * r))
            return false;
        for (auto dir : {x, y})
            if (!small((coord(1, dir) - w * c * g) * den - w * c * r))
                return false;
        if (!small((coord(1, z) - w * s * g) * den - w * s * (2. * r)))
            return false;
    }
    return true;
}

SurfacePtr draftTriangle(const Body &b, FaceId id, FinId foot, const ConicalSurface &cone,
                         const std::map<int, SurfacePtr> &targets, double depth) {
    const auto &face = b.face(id);
    const auto pt = [&](FinId f) { return b.vertex(b.finStart(f)).point; };
    const auto left = b.fin(foot).previous, right = b.fin(foot).next;
    const auto across = [&](FinId f) { return b.finFace(b.otherFin(f)); };
    const auto &root = b.face(across(foot));
    const auto *small = dynamic_cast<const CylindricalSurface *>(root.surface.get());
    if (!small || !root.sense)
        return {};
    const auto &cy = static_cast<const CylindricalSurface &>(*targets.at(across(left).index));
    const auto axis = cone.frame().zDir(), origin = cone.frame().origin();
    const auto o = origin + dot(cy.frame().origin() - origin, axis) * axis;
    const auto z = (dot(pt(left) - o, axis) > 0. ? 1. : -1.) * axis;
    const double r = small->radius(), R = cy.radius(), eps = linearResolution(), ang = angularResolution();
    if (!(r > eps && R > r + eps))
        return {};
    const auto x = (pt(face.sense ? foot : right) - o) / r, y = (pt(face.sense ? right : foot) - o) / r;
    if (std::abs(norm(x) - 1.) > ang || std::abs(norm(y) - 1.) > ang || std::abs(dot(x, y)) > ang ||
        norm(cross(x, y) - (face.sense ? z : -z)) > ang || norm(cross(small->frame().zDir(), axis)) > ang ||
        norm(cross(o - small->frame().origin(), axis)) > eps || distance(pt(left), o + (r - R) * (x + y) + R * z) > eps)
        return {};
    for (auto fin : {foot, left, right}) {
        const auto &use = b.fin(fin);
        if (!use.pcurve)
            return {};
        // L'inversione sul supporto esteso può dare ascisse diverse
        // anche per una pcurve rettilinea. Al piede si può certificare
        // direttamente il piano dell'intera curva 3D sul cilindro minore.
        const auto planarFoot = [&] {
            const auto *curve = dynamic_cast<const BSplineCurve<3> *>(b.edge(use.edge).curve.get());
            if (fin != foot || !curve)
                return false;
            for (const auto &p : curve->poles())
                if (!(std::abs(dot(p - o, z)) <= eps))
                    return false;
            return true;
        };
        if (use.pcurve->type() != CurveType::Line) {
            if (!planarFoot())
                return {};
            continue;
        }
        const auto range = b.edge(use.edge).range;
        const auto start = use.pcurve->point(range.lo), end = use.pcurve->point(range.hi);
        const int fixed = fin == foot ? 0 : 1;
        if (std::abs(start[fixed] - end[fixed]) > ang && !planarFoot())
            return {};
        if (fixed == 1 && std::min(std::abs(start.y()), std::abs(start.y() - 1.)) > ang)
            return {};
        if (!fixed &&
            (std::abs(std::min(start.y(), end.y())) > ang || std::abs(std::max(start.y(), end.y()) - 1.) > ang))
            return {};
    }
    const auto a = -dot(z, axis) * cone.semiAngle();
    const double delta = cone.referenceRadius() + dot(o - origin, axis) * std::tan(cone.semiAngle()) - R / std::cos(a);
    for (auto f : {left, right}) {
        auto adj = across(f);
        const auto *old = dynamic_cast<const CylindricalSurface *>(b.face(adj).surface.get());
        const auto &next = static_cast<const CylindricalSurface &>(*targets.at(adj.index));
        const auto dir = (f == left) == face.sense ? y : x;
        if (!old)
            return {};
        for (const auto *c : {old, &next})
            if (std::abs(c->radius() - R) > eps || norm(cross(dir, c->frame().zDir())) > ang ||
                norm(cross(o + (c == old ? r - R : delta) * (x + y) - c->frame().origin(), dir)) > eps)
                return {};
    }
    if (!rollingSource(static_cast<const BSplineSurface &>(*face.surface), {o, x, y, z, 0., R, r - R}, r))
        return {};
    // Su un prisma interno R è già ridotto. La distanza delta fra gli
    // assi resta invariata, ma la legge dei centri usa il raggio esterno
    // (beta = D/q se D > 0). Si riducono soltanto le sfere dell'inviluppo.
    return triangleSurface({o, x, y, z, a, R + depth, delta}, depth);
}

static bool positive(const P &p, int depth = 12) {
    const auto &v = p.coefficients();
    if (*std::min_element(v.begin(), v.end()) > 0.)
        return true;
    if (!depth || !(v.front() > 0.) || !(v.back() > 0.))
        return false;
    P l, h;
    p.split(.5, l, h);
    return positive(l, depth - 1) && positive(h, depth - 1);
}
static std::shared_ptr<const BSplineSurface> buildTriangle(const TriangleFrame &frame, double thickness,
                                                      ChannelState *state, bool truncate) {
    const auto &[o, x, y, z, a, R, delta] = frame;
    const double s = std::sin(a), c = std::cos(a), g = -delta / c, q = R - g, k = std::tan(.5 * (kHalfPi - a)),
                 D = 2 * k * g * s / c;
    const auto eps = linearResolution();
    if (!(q > eps && g > eps))
        throw std::domain_error("sformo: il raccordo termina prima del contatto fra cono e cilindri");
    // α=a+2 atan(kv), g(v)=G/B. Il centro P ha coordinate
    // (δ+g cos α,δ+g cos α,g sin α). g'(0)=D mantiene P' assiale.
    // La frazione lineare limita la variazione prima di g=0 o g=R.
    const double beta = D > 0. ? D / q : -D / g;
    const P one({1.}), v({0., 1.}), W = one + v * v * (k * k), C = (one - v * v * (k * k)) * c - v * (2 * k * s),
                                    S = (one - v * v * (k * k)) * s + v * (2 * k * c);
    const P B = one + v * beta, G = B * g + v * D, Q = B * (state ? R : R - thickness) - G;
    if (state) {
        const auto residual = Q - B * thickness;
        *state = positive(residual - B * eps) ? ChannelState::Regular
                 : positive(residual * (-1.)) ? ChannelState::Exhausted
                                              : ChannelState::Partial;
    }
    // B è positivo. Il numeratore di q(v)-t è affine: esiste
    // al più una radice interna. De Casteljau in coordinate omogenee
    // conserva esattamente il tratto positivo e i suoi contatti.
    double end = 1.;
    if (truncate) {
        const double first = q - thickness, last = first * (1. + beta) - D;
        if (!(first > eps && last < 0.) && !(first < 0. && last > eps * (1. + beta)))
            throw std::domain_error("guscio: arresto triangolare non regolare");
        end = first / (first - last);
    }
    const auto segment = [&](const P &p) {
        if (!truncate) return p;
        P left, right;
        p.split(end, left, right);
        return D > 0. ? left : right;
    };
    if (!positive(G - B * eps) || (!truncate && !positive(Q - B * eps)))
        throw std::domain_error("sformo: sezione triangolare esaurita");
    // P'=(h,h,j)/H. Le normali dell'inviluppo soddisfano P'·N=g'.
    // Parametrizzazione razionale della circonferenza per riflessione
    // della prima normale lungo le corde fra (hS,L,-hC) e (-L,L,0).
    const P K = G * B * (2 * k), L = K * W * W, h = C * W * D - K * S, j = S * W * D + K * C, H = B * B * W * W;
    const P speed = h * h * 2. + j * j - W * W * W * W * (D * D);
    if (!positive(speed))
        throw std::domain_error("sformo: sezione triangolare singolare");
    const auto acceleration = [&](const P &p) { return p.derivative() * H - p * H.derivative(); };
    const auto ax = acceleration(h), az = acceleration(j);
    const auto advance = B * speed - Q * B * W * W * W * W * (2 * beta * D);
    const P den[3] = {h * h * W * W + L * L, L * (L - h * S), L * L * 2.};
    const P center = L * L * C, zmid = L * (L * S - h * W * W);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    constexpr int degree = triangleChannelDegree;
    for (int row = 0; row < 3; ++row) {
        const P d = den[row];
        const P nx = row == 1 ? center : C * d * (row == 0 ? 1. : 0.);
        const P ny = row == 1 ? center : C * d * (row == 2 ? 1. : 0.);
        const P nz = row == 1 ? zmid : S * d;
        // J=|P'|²-g'²+q(g''-P''·N) positivo su tutte le sezioni.
        if (!positive(segment(advance * d * W - Q * (ax * (nx + ny) + az * nz))))
            throw std::domain_error("sformo: regolarità della giunzione triangolare non garantita");
        const auto t = (G * C + W * B * delta) * d;
        auto X = segment((t + Q * nx).elevated(degree)), Y = segment((t + Q * ny).elevated(degree)),
             Z = segment((G * S * d + Q * nz).elevated(degree));
        auto weight = segment((d * B * W).elevated(degree));
        for (int i = 0; i <= degree; ++i) {
            double w = weight.coefficients()[i];
            if (!(w > 0.))
                throw std::domain_error("sformo: peso non positivo nella giunzione triangolare");
            poles.push_back(o + (X.coefficients()[i] * x + Y.coefficients()[i] * y + Z.coefficients()[i] * z) / w);
            weights.push_back(w);
        }
    }
    if (truncate) {
        // Q si annulla identicamente sulla sezione terminale. Calcolare
        // P una sola volta evita tre arrotondamenti diversi del polo.
        const int tip = D > 0. ? degree : 0;
        for (int row : {1,2}) {
            auto &p = poles[row*(degree+1)+tip];
            if (distance(p,poles[tip]) > eps)
                throw std::domain_error("guscio: polo della parallela non risolto");
            p = poles[tip];
        }
    }
    std::vector<double> knots(degree + 1, 0.);
    knots.resize(2 * degree + 2, 1.);
    return std::make_shared<BSplineSurface>(2, degree, std::vector<double>{0, 0, 0, 1, 1, 1}, knots, 3, degree + 1,
                                            poles, weights);
}

std::shared_ptr<const BSplineSurface> triangleSurface(const TriangleFrame &frame, double thickness,
                                                      ChannelState *state) {
    return buildTriangle(frame, thickness, state, false);
}
std::shared_ptr<const BSplineSurface> stoppedTriangle(const TriangleFrame &frame, double thickness) {
    return buildTriangle(frame, thickness, nullptr, true);
}
} // namespace ForgeCad::Kernel::detail

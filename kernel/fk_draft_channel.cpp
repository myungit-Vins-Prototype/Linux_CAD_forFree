#include "fk_draft_channel.h"
#include "fk_bernstein.h"
#include "fk_precision.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
using P = BernsteinPolynomial;
using V = std::array<P, 3>;
using Patch = std::shared_ptr<const BSplineSurface>;

static bool positive(const P &p, int depth = 12) {
    const auto &coeff = p.coefficients();
    if (*std::min_element(coeff.begin(), coeff.end()) > 0.)
        return true;
    if (!depth || !(coeff.front() > 0.) || !(coeff.back() > 0.))
        return false;
    P lo, hi;
    p.split(.5, lo, hi);
    return positive(lo, depth - 1) && positive(hi, depth - 1);
}

auto clip(const P &offset, const P &scale, bool truncate) {
    // Per un solo attraversamento semplice tagliare numeratori,
    // denominatore e certificato di regolarità sullo stesso intervallo.
    // La sezione di raggio zero diventa il polo della pezza triangolare.
    double end = 1.;
    if (truncate) {
        const auto roots = offset.roots();
        if (roots.size() != 1 ||
            std::abs(offset.derivative().evaluate(roots.front())) <=
                linearResolution() * scale.evaluate(roots.front()) ||
            offset.evaluate(0.) * offset.evaluate(1.) >= 0. ||
            std::abs(offset.evaluate(0.)) <= linearResolution() * scale.evaluate(0.) ||
            std::abs(offset.evaluate(1.)) <= linearResolution() * scale.evaluate(1.))
            throw std::domain_error("guscio: arresto del canale non isolato");
        end = roots.front();
    }
    return [=](const P &p) {
        if (!truncate)
            return p;
        P left, right;
        p.split(end, left, right);
        return offset.evaluate(0.) > 0. ? left : right;
    };
}

static Patch hermiteChannel(const ChannelFrame &frame, double thickness, ChannelState *state, bool truncate) {
    const auto &[base, x, y, z, a, L, R, r, dy, dz] = frame;
    const double s = std::sin(a), c = std::cos(a), g0 = -dy / c, g1 = R - r;
    if (g0 <= linearResolution() || g1 <= linearResolution() || R - g0 <= linearResolution())
        throw std::domain_error("sformo: il canale fra cono e cilindro si esaurisce al contatto");

    // Legge cubica di Hermite per g=R-q nel parametro razionale.
    // Il rapporto degli intervalli radiali distribuisce la rotazione.
    // In espansione lo smorziamo per limitare la pendenza iniziale.
    const double m = std::min(g1 / g0, std::pow(g1 / g0, .75));
    const double k = m * std::tan(.5 * (kHalfPi - a));
    const P one({1.}), v({0., k}), u({1., m}), W = u * u + v * v;
    const P Y = (u * u - v * v) * c - u * v * (2. * s), Z = (u * u - v * v) * s + u * v * (2. * c);
    const P g({g0, g0 * (1. + 2. * k * s / (3. * c)), g1, g1}), q = one * R - g;
    const P level = W * dz + g * Z;
    const V center{((one * L - q) * W - level * s) * (1. / c), W * dy + g * Y, level};
    const auto derivative = [&](const P &f) { return f.derivative() * W - f * W.derivative(); };
    const V T{derivative(center[0]), derivative(center[1]), derivative(center[2])};
    const P scale = W * (k * (g0 + g1));
    // Parametrizzazione razionale del cerchio. D interpola la tangente
    // iniziale P' x A e la corda N-A. La seconda intersezione della
    // retta A+lambda D con la sfera unitaria è A-2(A.D)D/(D.D).
    const V D[2] = {{T[1] * s, T[2] * c - T[0] * s, T[1] * (-c)}, {W * scale * (-c), Y * scale, (Z - W * s) * scale}};
    const auto scalar = [](const V &p, const V &d) { return p[0] * d[0] + p[1] * d[1] + p[2] * d[2]; };
    const double A[3] = {c, 0., s};
    std::vector<Vec3> poles;
    std::vector<double> weights;
    const bool reverse = dot(cross(x, y), z) < 0.;
    constexpr int degree = hermiteChannelDegree;
    P jac[3];
    // |P'|²-q'²-q(q''+P''.N) è la componente del moto della
    // sezione lungo P'. Il suo segno esclude la regressione
    // dell'inviluppo. Portiamo tutto al denominatore W^4 (D.D).
    const auto acceleration = [&](const P &f) { return f.derivative() * W - f * W.derivative() * 2.; };
    const V B{acceleration(T[0]), acceleration(T[1]), acceleration(T[2])};
    const auto offset = truncate ? q - one * thickness : q;
    const P speed =
        scalar(T, T) - W * W * W * W * (q.derivative() * q.derivative() + offset * q.derivative().derivative());
    if (state) {
        const auto residual = q - one * thickness;
        *state = positive(residual - one * linearResolution(), 12) ? ChannelState::Regular
                 : positive(residual * (-1.), 12)                  ? ChannelState::Exhausted
                                                                   : ChannelState::Partial;
    }
    if (!positive(g, 12) || !positive(q, 12) ||
        !positive(scalar(T, T) - W * W * W * W * q.derivative() * q.derivative(), 12))
        throw std::domain_error("sformo: sezione del canale degenere");
    const auto segment = clip(offset, one, truncate);
    for (int col = 0; col <= 2; ++col) {
        const int row = reverse ? 2 - col : col;
        const auto &d = D[row == 2], &e = D[row != 0];
        const P den = scalar(d, e), ad = d[0] * c + d[2] * s, ae = e[0] * c + e[2] * s;
        V normal, point;
        for (int i = 0; i < 3; ++i) {
            normal[i] = den * A[i] - ad * e[i] - ae * d[i];
            point[i] = segment((center[i] * den + offset * W * normal[i]).elevated(degree));
        }
        jac[col] = segment(speed * den - offset * W * scalar(B, normal));
        const auto wt = segment((W * den).elevated(degree));
        for (int i = 0; i <= degree; ++i) {
            const double w = wt.coefficients()[i];
            if (!(w > 0.))
                throw std::domain_error("sformo: settore del canale non regolare");
            poles.push_back(
                base +
                (point[0].coefficients()[i] * x + point[1].coefficients()[i] * y + point[2].coefficients()[i] * z) / w);
            weights.push_back(w);
        }
    }
    const auto regular = [&](auto &&self, const P &l, const P &m, const P &h, int depth) -> bool {
        if (positive(m, 12))
            return true;
        if (!depth)
            return false;
        const auto a = (l + m) * .5, b = (m + h) * .5, center = (a + b) * .5;
        return positive(center, 12) && self(self, l, a, center, depth - 1) && self(self, center, b, h, depth - 1);
    };
    if (!positive(jac[0], 12) || !positive(jac[2], 12) || !regular(regular, jac[0], jac[1], jac[2], 12))
        return {};
    std::vector<double> knots(degree + 1, 0.);
    knots.resize(2 * degree + 2, 1.);
    return std::make_shared<BSplineSurface>(2, degree, std::vector<double>{0, 0, 0, 1, 1, 1}, knots, 3, degree + 1,
                                            poles, weights);
}

// La proiezione dei centri sul fianco piano ha coordinate polari
// (rho, beta) e g=R-q=rho*(1+s*sin(beta))/c. L'inverso h=1/rho
// è la funzione di supporto della polare. Per X=sin(beta) o cos(beta)
// prendiamo h*min(p,b)=d+(1-d²)*X²/(d+X), d=min(p,b)/max(p,b).
// h' si annulla agli estremi. Per f=X²/(d+X), f+f'' >= -d,
// dunque (h+h'')*min(p,b) >= d³ > 0. La traccia è convessa.
// La legge dipende solo dalle differenze radiali e dall'angolo:
// sottraendo t a L,R,r la traiettoria non cambia.
static Patch polarChannel(const ChannelFrame &frame, double thickness, ChannelState *state, bool truncate) {

    const auto &[base, x, y, z, a, L, R, r, dy, dz] = frame;
    const double s = std::sin(a), c = std::cos(a), p = -dy, b = (R - r) * c / (1. + s);
    const double small = std::min(p, b), d = small / std::max(p, b), e = 1. - d * d;
    // Il rapporto dei semiassi distribuisce il parametro angolare
    // verso il tratto in cui h varia più rapidamente.
    const double m = b / p;
    const P u({1., 0.}), v({0., m}), mid = u * v * std::sqrt(2.);
    const P W = u * u + mid + v * v, C = u * u + mid, S = v * v + mid;
    const P &X = p > b ? S : C;
    const P K = W * d + X, H = W * K * d + X * X * e, G = K * (W + S * s) * (small / c);
    const P Q = H * R - G, residual = Q - H * thickness;
    if (!positive(Q - H * linearResolution(), 12))
        throw std::domain_error("sformo: il raggio della sezione si annulla nel canale");
    if (state)
        *state = positive(residual - H * linearResolution(), 12) ? ChannelState::Regular
                 : positive(residual * (-1.), 12)                ? ChannelState::Exhausted
                                                                 : ChannelState::Partial;
    const V center{H * ((L - R - dz * s) / c) + K * W * small, H * dy + K * C * small,
                   H * dz + K * (S + W * s) * (small / c)};
    // Nella base A=(c,0,s), Y, Z'=(-s,0,c), le corde al cerchio
    // delle normali vanno dalla tangente (0,n) a (-c,C,S+s).
    // n = E+(h'/h)E', E=(cos beta,sin beta). B e D eliminano
    // i denominatori senza dividere per una derivata al vertice.
    // In proiezione stereografica U=(E+s e2+lambda n)/c.
    // Con beta come parametro e lambda>=0,
    // g'' - P''·N = 2 rho [1+lambda (h+h'')/h] / (c (1+|U|²)).
    // Sommando il quadrato della velocità proiettata il Jacobiano
    // resta positivo anche per la parallela dove q-t è positivo.
    const P B = (W * W + X * X) * (d * d * d) + W * X * (2. * d * d), D = X * (W * (2. * d) + X) * W * e;
    const P zero({0.});
    // A X=0 il numeratore della tangente vale d³, all'altro
    // estremo è dell'ordine di uno. Bilanciare i due vettori prima
    // della riflessione evita di comprimere l'arco in un intervallo
    // di ampiezza d vicino al bordo. Cambia solo il parametro u.
    const P chordScale = K * (W * (d * d) + X);
    const V chord[2] = {{zero, B * C + (p > b ? zero : D), B * S + (p > b ? D : zero)},
                        {chordScale * W * (-c), chordScale * C, chordScale * (S + W * s)}};
    const P offset = truncate ? residual : Q;
    const auto segment = clip(offset, H, truncate);
    constexpr int degree = polarChannelDegree;
    std::vector<Vec3> poles;
    std::vector<double> weights;
    const bool reverse = dot(cross(x, y), z) < 0.;
    for (int col = 0; col <= 2; ++col) {
        const int row = reverse ? 2 - col : col;
        const auto &l = chord[row == 2], &h = chord[row != 0];
        const P den = l[0] * h[0] + l[1] * h[1] + l[2] * h[2];
        const P A = den - l[0] * h[0] * 2., Y = (l[0] * h[1] + l[1] * h[0]) * (-1.),
                Z = (l[0] * h[2] + l[2] * h[0]) * (-1.);
        const V normal{A * c - Z * s, Y, A * s + Z * c};
        V point;
        for (int i = 0; i < 3; ++i)
            point[i] = segment(center[i] * den + offset * normal[i]);
        const P wt = segment(H * den);
        for (int i = 0; i <= degree; ++i) {
            const double w = wt.coefficients()[i];
            if (!(w > 0.))
                throw std::domain_error("sformo: settore del canale non regolare");
            poles.push_back(
                base +
                (point[0].coefficients()[i] * x + point[1].coefficients()[i] * y + point[2].coefficients()[i] * z) / w);
            weights.push_back(w);
        }
    }
    std::vector<double> knots(degree + 1, 0.);
    knots.resize(2 * degree + 2, 1.);
    return std::make_shared<BSplineSurface>(2, degree, std::vector<double>{0, 0, 0, 1, 1, 1}, knots, 3, degree + 1,
                                            poles, weights);
}

} // namespace

std::shared_ptr<const BSplineSurface> channelSurface(const ChannelFrame &frame, double thickness, ChannelState *state,
                                                     bool truncate, double outerDepth) {
    // Conservare la legge originaria anche se la parallela, presa
    // da sola, ammetterebbe già la cubica. Vale anche per un arresto
    // parziale, dove il certificato interessa solo un sottointervallo.
    if (outerDepth > 0. || truncate) {
        auto outer = frame;
        outer.L += outerDepth;
        outer.R += outerDepth;
        outer.r += outerDepth;
        if (!hermiteChannel(outer, 0., nullptr, false))
            return polarChannel(frame, thickness, state, truncate);
    }
    if (auto result = hermiteChannel(frame, thickness, state, truncate))
        return result;
    if (outerDepth > 0. || truncate)
        throw std::domain_error("guscio: regolarità della parallela del canale non garantita");
    return polarChannel(frame, thickness, state, truncate);
}
} // namespace ForgeCad::Kernel::detail

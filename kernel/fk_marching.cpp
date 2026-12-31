#include "fk_cap_offset.h"
#include "fk_marching.h"

#include "fk_cancel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

#include "fk_bernstein.h"
#include "fk_bspline.h"
#include "fk_curve_algo.h"
#include "fk_surface_algo.h"
#include "fk_surface_distance.h"
#include "fk_curve_surface.h"
#include "fk_nurbs.h"
#include <functional>
#include <map>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include "fk_timing.h"

namespace ForgeCad::Kernel {
namespace {

constexpr int kU = Surface::derivativeIndex(1, 0, 1), kV = Surface::derivativeIndex(0, 1, 1);
// Seno dell'angolo tra le normali sotto il quale le superfici sono tangenti.
constexpr double kTangentSine = 1e-6;

using Params = std::array<double, 4>;  // (u, v) su A, (s, t) su B

struct Node {
    Params x{};
    Vec3 p, t;    // punto e tangente unitaria (verso di avanzamento)
    Vec2 da, db;  // derivate delle SP-curve rispetto all'ascissa
    // Tangente e derivate in arrivo: diverse da quelle in partenza solo sugli
    // spigoli vivi delle superfici (nodi C0, per esempio la chiusura di una
    // spline chiusa con un angolo), dove la curva d'intersezione fa un angolo.
    Vec3 tIn;
    Vec2 daIn, dbIn;
    double sine = 0.0;
    bool singular = false;  // nodo in un punto di tangenza (vertice)

    void setIncoming() {
        tIn = t;
        daIn = da;
        dbIn = db;
    }
    Node reversed() const {
        Node n = *this;
        n.t = -tIn;
        n.da = -daIn;
        n.db = -dbIn;
        n.tIn = -t;
        n.daIn = -da;
        n.dbIn = -db;
        return n;
    }
};

// Vincolo che completa le tre equazioni S_A = S_B: un piano per il punto
// (avanzamento) oppure un parametro fissato (nodi e bordi dei domini).
struct Constraint {
    bool plane = true;
    Vec3 normal, origin;
    int index = 0;
    double value = 0.0;
};

bool solve4(double m[4][5], double x[4]) {
    for (int c = 0; c < 4; ++c) {
        cancellationPoint();
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(m[r][c]) > std::fabs(m[pivot][c])) pivot = r;
        if (!(std::fabs(m[pivot][c]) > 1e-300)) return false;
        if (pivot != c)
            for (int k = 0; k < 5; ++k) std::swap(m[c][k], m[pivot][k]);
        for (int r = c + 1; r < 4; ++r) {
            cancellationPoint();
            const double f = m[r][c] / m[c][c];
            for (int k = c; k < 5; ++k) m[r][k] -= f * m[c][k];
        }
    }
    for (int r = 3; r >= 0; --r) {
        cancellationPoint();
        double sum = m[r][4];
        for (int k = r + 1; k < 4; ++k) sum -= m[r][k] * x[k];
        x[r] = sum / m[r][r];
        if (!std::isfinite(x[r])) return false;
    }
    return true;
}

// (du, dv) con Su du + Sv dv = t (t tangente alla superficie).
Vec2 tangentParameters(const Vec3 &su, const Vec3 &sv, const Vec3 &t) {
    const double a = dot(su, su), b = dot(su, sv), c = dot(sv, sv), p = dot(su, t), q = dot(sv, t);
    const double det = a * c - b * b;
    return Vec2((c * p - b * q) / det, (a * q - b * p) / det);
}

// Cubica di Hermite sul tratto di lunghezza h, in s in [0, 1].
template <int N>
Vec<N> hermite(const Vec<N> &p0, const Vec<N> &m0, const Vec<N> &p1, const Vec<N> &m1, double h, double s,
               Vec<N> *derivative = nullptr) {
    const double s2 = s * s, s3 = s2 * s;
    if (derivative)
        *derivative = ((6 * s2 - 6 * s) * p0 + (3 * s2 - 4 * s + 1) * h * m0 + (6 * s - 6 * s2) * p1 + (3 * s2 - 2 * s) * h * m1) / h;
    return (2 * s3 - 3 * s2 + 1) * p0 + (s3 - 2 * s2 + s) * h * m0 + (3 * s2 - 2 * s3) * p1 + (s3 - s2) * h * m1;
}

bool inside(const Box &box, const Vec3 &p) {
    for (int i = 0; i < 3; ++i)
        if (p[i] < box.lo[i] || p[i] > box.hi[i]) return false;
    return true;
}

enum class Stop { Box, Limit, Closed, Tangent, Singular };

// Nodi della superficie che contano per il tracciamento (curvatura
// discontinua): i quadranti delle superfici analitiche servono solo alla
// proiezione, la superficie li' e' liscia.
std::vector<double> surfaceBreaks(const Surface &surface, bool isU, const Interval &range) {
    switch (surface.type()) {
    case SurfaceType::Plane:
    case SurfaceType::Cylinder:
    case SurfaceType::Cone:
    case SurfaceType::Sphere:
    case SurfaceType::Torus:
        return {range.lo, range.hi};
    case SurfaceType::Revolution:
        if (isU) return {range.lo, range.hi};  // la rotazione e' liscia; i nodi del meridiano no
        break;
    case SurfaceType::BSpline: {
        // I nodi C1 non cambiano la tangente dell'intersezione. Fissarli
        // come vincoli aggiuntivi poteva scegliere una radice vicina
        // arretrata quando la curva sfiorava la linea del nodo.
        // Gli spigoli reali e i limiti del dominio restano obbligatori;
        // sui nodi lisci la validazione Hermite conserva il budget del fit.
        const auto lines = static_cast<const BSplineSurface &>(surface).cachedSharpKnotLines();
        const auto &sharp = isU ? lines->u : lines->v;
        std::vector<double> result{range.lo, range.hi};
        const auto domain = isU ? surface.uDomain() : surface.vDomain();
        for (double value : {domain.lo, domain.hi}) if (range.contains(value)) result.push_back(value);
        for (double value : sharp) if (range.contains(value)) result.push_back(value);
        return result;
    }
    default:
        break;
    }
    return isU ? surface.uBreakpoints(range) : surface.vBreakpoints(range);
}


// Le superfici restano immutabili durante l'intersezione. Riusa soltanto
// query identiche bit per bit: nessuna quantizzazione o stima del risultato.
// La cache appartiene alla singola coppia e al suo worker; il limite è in
// voci, non in byte. Oltre il limite le nuove query seguono il percorso
// originale. Piani e cilindri hanno proiezioni dirette già economiche.
class ProjectionWorkspace {
    using Key = std::array<std::uint64_t, 3>;
    static constexpr std::size_t maximumEntries = 4096;
    const Surface &surface_;
    std::map<Key, SurfaceProjection> entries_;
    std::size_t calls_ = 0, hits_ = 0, limited_ = 0;

public:
    explicit ProjectionWorkspace(const Surface &surface) : surface_(surface) {}
    ProjectionWorkspace(const ProjectionWorkspace &) = delete;
    ProjectionWorkspace &operator=(const ProjectionWorkspace &) = delete;

    SurfaceProjection project(const Vec3 &point) {
        cancellationPoint();
        if (surface_.type() == SurfaceType::Plane || surface_.type() == SurfaceType::Cylinder)
            return projectPoint(surface_, point);
        ++calls_;
        Key key;
        static_assert(sizeof(double) == sizeof(std::uint64_t));
        std::memcpy(key.data(), point.c, 3 * sizeof(double));
        const auto found = entries_.find(key);
        if (found != entries_.end()) {
            ++hits_;
            return found->second;
        }
        const auto value = projectPoint(surface_, point);
        if (entries_.size() < maximumEntries) entries_.emplace(key, value);
        else ++limited_;
        return value;
    }

    ~ProjectionWorkspace() {
        if (detail::timingEnabled())
            std::fprintf(stderr, "[intersezioni] proiezioni: %zu richieste, %zu riusi, %zu oltre limite, %zu voci\n",
                         calls_, hits_, limited_, entries_.size());
    }
};

// Per una pezza polinomiale Su e Sv sono combinazioni convesse
// (a meno di un fattore positivo) delle differenze dei poli. Se tutti
// i loro prodotti vettoriali hanno una componente concorde sul piano
// tangente analitico, la pezza non puo' contenere un contatto tangente.
bool transversePatch(const BSplineSurface &patch, const Vec3 &normal, double noise) {
    const int p = patch.uDegree(), q = patch.vDegree();
    if (p < 1 || q < 1 || p > 5 || q > 5) return false;
    const Vec3 origin = patch.pole(0, 0);
    const Vec3 axis = cross(patch.pole(1, 0) - origin, patch.pole(0, 1) - origin);
    const Vec3 tangent = axis - dot(axis, normal) * normal;
    const double length = norm(tangent);
    if (!(length > 0.)) return false;
    const Vec3 direction = tangent / length;
    Vec3 du[30], dv[30];
    int nu = 0, nv = 0;
    for (int i = 0; i <= p; ++i) {
        for (int j = 0; j <= q; ++j) {
            if (patch.weight(i, j) != patch.weight(0, 0)) return false;
            const Vec3 point = patch.pole(i, j);
            if (i) du[nu++] = point - patch.pole(i - 1, j);
            if (j) dv[nv++] = point - patch.pole(i, j - 1);
        }
    }
    for (int j = 0; j < nv; ++j) {
        const double size = norm(dv[j]);
        if (!(size > noise)) return false;
        dv[j] = dv[j] / size;
    }
    for (int i = 0; i < nu; ++i) {
        const double size = norm(du[i]);
        if (!(size > noise)) return false;
        const Vec3 test = cross(direction, du[i] / size);
        for (int j = 0; j < nv; ++j)
            if (!(dot(test, dv[j]) > 0.01)) return false;
    }
    return true;
}

// Su una pezza polinomiale Su x Sv è una combinazione a coefficienti
// non negativi dei prodotti delle differenze di controllo. Se le loro
// direzioni sono in una calotta più piccola di un emisfero, anche la
// normale unitaria è nella calotta. Il raggio è una corda, non un angolo.
struct NormalCap {
    Vec3 axis;
    double radius = 2.;
};

// Per una spline razionale S = H/W, le direzioni di Su sono quelle
// di W Hu - H Wu. Raggruppando i prodotti delle basi di Bernstein
// per i+k e j+l si ottengono pesi non negativi per ogni coefficiente.
// Per i > k il contributo è (i-k) wij wkl (Pij - Pkl) moltiplicato
// per i quattro binomiali. Il fattore comune 1/(u(1-u)) si semplifica
// con le potenze del prodotto, anche agli estremi. Analogo in V.
int rationalDirections(const BSplineSurface &s, bool alongU, Vec3 *out, Vec3 &sum, double noise) {
    const int p = alongU ? s.uDegree() : s.vDegree(), q = alongU ? s.vDegree() : s.uDegree();
    const auto pole = [&](int i, int j) { return alongU ? s.pole(i,j) : s.pole(j,i); };
    const auto weight = [&](int i, int j) { return alongU ? s.weight(i,j) : s.weight(j,i); };
    // Al massimo (2*5-1)*(2*5+1) coefficienti per direzione.
    double a[6]{1.}, b[6]{1.}, factors[99]{};
    for (int i = 1; i <= p; ++i) a[i] = a[i-1] * (p-i+1) / i;
    for (int j = 1; j <= q; ++j) b[j] = b[j-1] * (q-j+1) / j;
    for (int i = 1; i <= p; ++i)
        for (int k = 0; k < i; ++k)
            for (int j = 0; j <= q; ++j)
                for (int l = 0; l <= q; ++l) {
                    const int index = (i+k-1)*(2*q+1)+j+l;
                    const double f = (i-k)*a[i]*a[k]*b[j]*b[l]*weight(i,j)*weight(k,l);
                    if (!(f >= 1e-100 && f <= 1e100)) return 0;
                    out[index] += f * (pole(i,j) - pole(k,l));
                    factors[index] += f;
                }
    const int count = (2*p-1)*(2*q+1);
    for (int i = 0; i < count; ++i) {
        out[i] = out[i] / factors[i];
        if (!(norm(out[i]) > noise)) return 0;
        sum += out[i];
    }
    return count;
}

NormalCap patchNormals(const BSplineSurface &patch, double noise) {
    const int p = patch.uDegree(), q = patch.vDegree();
    if (p < 1 || q < 1 || p > 5 || q > 5) return {};
    Vec3 du[99], dv[99], u, v;
    int nu = 0, nv = 0;
    if (patch.isRational()) {
        nu = rationalDirections(patch, true, du, u, noise);
        nv = rationalDirections(patch, false, dv, v, noise);
        if (!nu || !nv) return {};
    } else {
        for (int i = 0; i <= p; ++i)
            for (int j = 0; j <= q; ++j) {
                const Vec3 point = patch.pole(i, j);
                if (i) u += (du[nu++] = point - patch.pole(i - 1, j));
                if (j) v += (dv[nv++] = point - patch.pole(i, j - 1));
            }
    }
    const Vec3 axis = cross(u, v);
    const double axisLength = norm(axis);
    if (!(axisLength > noise * noise) || !std::isfinite(axisLength)) return {};
    const Vec3 unit = axis / axisLength;
    double limit = 0.;
    for (int j = 0; j < nv; ++j) {
        const double size = norm(dv[j]);
        if (!(size > noise)) return {};
        dv[j] = dv[j] / size;
    }
    for (int i = 0; i < nu; ++i) {
        const double size = norm(du[i]);
        if (!(size > noise)) return {};
        const Vec3 a = du[i] / size;
        for (int j = 0; j < nv; ++j) {
            const Vec3 n = cross(a, dv[j]);
            const double length = norm(n);
            if (!(length > .01)) return {};
            const double d = squaredNorm(n / length - unit);
            if (!(d < 1.)) return {};
            limit = std::max(limit, d);
        }
    }
    return {unit, std::sqrt(limit)};
}

// Cache limitata alla coppia di superfici. Un seme può essere vicino
// a più rami: per escludere la tangenza vanno verificate tutte le coppie.
class PatchNormals {
    struct Entry {
        NormalCap cap;
        std::vector<std::pair<Box, NormalCap>> parts;
    };
    std::map<int, Entry> caps_;

    // Se l'intera pezza ammette normali quasi parallele, restringi
    // il certificato alle sottoparti vicine al seme. Non vengono
    // introdotti nodi sulla superficie usata per l'intersezione.
    static void refine(const BSplineSurface &patch, double noise, int depth, Entry &entry) {
        const auto span = depth % 2 ? patch.uDomain() : patch.vDomain();
        const double mid = .5 * (span.lo + span.hi);
        if (!depth || !(span.lo < mid && mid < span.hi)) {
            entry.parts.emplace_back(patchBox(patch), patchNormals(patch, noise));
            return;
        }
        auto parts = splitPatch(patch, depth % 2 != 0);
        refine(parts.first, noise, depth - 1, entry);
        refine(parts.second, noise, depth - 1, entry);
    }
public:
    template<class Test>
    bool allNear(const BSplineSurface &surface, const Vec3 &seed, double radius, const Test &test) {
        const auto tree = surface.cachedPatchTree();
        if (tree->nodes.empty()) return false;
        const double scale = std::max({1., norm(tree->nodes[0].lo), norm(tree->nodes[0].hi)});
        const double reach = radius + 1e-10 * scale;
        bool found = false;
        const auto visit = [&](const auto &self, int index) -> bool {
            cancellationPoint();
            const auto &node = tree->nodes[std::size_t(index)];
            for (int d = 0; d < 3; ++d)
                if (seed[d] < node.lo[d] - reach || seed[d] > node.hi[d] + reach) return true;
            if (node.leaf < 0) return self(self, node.first) && self(self, node.second);
            found = true;
            if (caps_.size() >= 512) caps_.clear();
            auto [it, fresh] = caps_.try_emplace(node.leaf);
            Entry &entry = it->second;
            const auto patches = surface.cachedBezierPatches();
            const auto &patch = (*patches)[std::size_t(node.leaf)];
            if (fresh) entry.cap = patchNormals(patch, 1e-9 * scale);
            if (entry.cap.radius < 1. && test(entry.cap)) return true;
            if (patch.uDegree() > 5 || patch.vDegree() > 5 || entry.cap.radius < .01) return false;
            if (entry.parts.empty()) refine(patch, 1e-9 * scale, patch.isRational() ? 2 : 4, entry);
            for (const auto &[box, cap] : entry.parts) {
                bool near = true;
                for (int d = 0; d < 3; ++d)
                    if (seed[d] < box.lo[d] - reach || seed[d] > box.hi[d] + reach) near = false;
                if (near && !(cap.radius < 1. && test(cap))) return false;
            }
            return true;
        };
        return visit(visit, 0) && found;
    }
};

// Verifica tutte le pezze che potrebbero ricevere la proiezione, anche
// se piu' rami della superficie passano per lo stesso punto.
bool transverseSeed(const Surface &analytic, const Surface &freeform, const Vec3 &seed, double radius, PatchNormals &caps) {
    if (freeform.type() != SurfaceType::BSpline) return false;
    Vec3 normal;
    if (analytic.type() == SurfaceType::Plane) {
        normal = static_cast<const Plane &>(analytic).frame().zDir();
    } else if (analytic.type() == SurfaceType::Cylinder) {
        const auto &cylinder = static_cast<const CylindricalSurface &>(analytic);
        const Vec3 axis = cylinder.frame().zDir(), delta = seed - cylinder.frame().origin();
        const Vec3 radial = delta - dot(delta, axis) * axis;
        const double r = norm(radial);
        if (!(r > radius && std::abs(r - cylinder.radius()) <= radius && r > 1e-10 * norm(delta))) return false;
        normal = radial / r;
    } else if (analytic.type() == SurfaceType::Cone || analytic.type() == SurfaceType::Torus ||
               analytic.type() == SurfaceType::Sphere) {
        // Usa la stessa proiezione analitica e lo stesso jet di makeNode.
        // Su poli e vertici rimane attiva la ricerca completa.
        const auto q = projectPoint(analytic, seed);
        if (q.distance > radius) return true;
        Vec3 jet[4];
        analytic.evaluate(q.u, q.v, 1, jet);
        const Vec3 n = cross(jet[kU], jet[kV]);
        const double length = norm(n);
        if (!(length > 1e-12 * (squaredNorm(jet[kU]) + squaredNorm(jet[kV])))) return false;
        normal = n / length;
    } else return false;
    const auto &spline = static_cast<const BSplineSurface &>(freeform);
    const auto tree = spline.cachedPatchTree();
    if (tree->nodes.empty()) return false;
    const auto patches = spline.cachedBezierPatches();
    const double scale = std::max({1., norm(seed), tree->largestPatchDiagonal});
    const double reach = radius + 1e-10 * scale;
    bool found = false;
    const auto visit = [&](const auto &self, int index) -> bool {
        cancellationPoint();
        const auto &node = tree->nodes[std::size_t(index)];
        for (int d = 0; d < 3; ++d)
            if (seed[d] < node.lo[d] - reach || seed[d] > node.hi[d] + reach) return true;
        if (node.leaf < 0) return self(self, node.first) && self(self, node.second);
        found = true;
        return transversePatch((*patches)[std::size_t(node.leaf)], normal, 1e-9 * scale);
    };
    if (visit(visit, 0) && found) return true;
    return caps.allNear(spline, seed, radius, [&](const NormalCap &cap) {
        return norm(cross(normal, cap.axis)) > cap.radius + .01;
    });
}

class Marcher {
public:
    Marcher(const Surface &a, const Surface &b, const Box &bounds, const SurfaceIntersectionOptions &options)
        : a_(a), b_(b), projectionA_(a), projectionB_(b), bounds_(bounds),
          tolerance_(options.tolerance), fitTolerance_(options.fitTolerance) {
        scale_ = std::max(bounds.diagonal(), 1.0);
        h0_ = 0.01 * scale_;
        hMax_ = 0.05 * scale_;
        hMin_ = 1e-9 * scale_;
    }

    // singularOnly: solo se il seme e' un punto di tangenza (primo passaggio:
    // cosi' i tracciamenti successivi li conoscono gia' e vi si fermano).
    void traceFrom(const Vec3 &seed, SurfaceIntersection &out, bool singularOnly = false);

private:
    void evaluate(const Params &x, Vec3 *ea, Vec3 *eb) const {
        a_.evaluate(x[0], x[1], 1, ea);
        b_.evaluate(x[2], x[3], 1, eb);
    }
    bool correct(Params &x, const Constraint &constraint) const;
    // Falso nei punti singolari (normali parallele).
    bool makeNode(const Params &x, const Vec3 &reference, Node &node) const;
    // Nodo su un nodo della superficie, raggiunto muovendo i parametri lungo
    // `direction`: tangenti in arrivo e in partenza dai due lati.
    bool makeBreakNode(const Params &x, const Vec3 &reference, const Params &direction, int index, Node &node) const;
    bool validate(const Node &a, const Node &b, double &curveDeviation, double &pcurveDeviation) const;
    bool firstCrossing(const Params &from, const Params &to, double &fraction, int &index, double &value, bool &limit) const;
    Stop trace(Node &seed, std::vector<Node> &out, Vec3 &tangentPoint);
    // Tracciamento fermato vicino a un contatto di ordine superiore (le
    // superfici quasi tangenti): il ramo si completa fino al punto con punti
    // su piani normali alla sua direzione limite, a distanze decrescenti.
    // Vero se riesce: `contact` e' il punto, ultimo nodo (singolare) di `nodes`.
    bool cutContact(const Node &last, const SurfaceIntersection &out, Params &x) const;
    bool completeToContact(const Node &seed, std::vector<Node> &nodes, Vec3 &contact, const Params *cut = nullptr);
    // Curva per il seme (tracciata nei due versi) aggiunta a out.
    void traceCurve(const Node &seed, SurfaceIntersection &out);
    // Punto di tangenza vicino a x (Gauss-Newton su S_A = S_B e normali
    // parallele), facoltativamente su un piano (per le curve di tangenza).
    bool refineSingular(Params &x, const Vec3 *planeOrigin = nullptr, const Vec3 *planeNormal = nullptr) const;
    // Curva lungo la quale le superfici si toccano (tangenti in ogni punto,
    // una sola direzione in cui le curvature coincidono): per esempio una
    // sfera in un cilindro dello stesso raggio. Va in out.tangentCurves.
    bool traceTangentCurve(const Params &x, const Vec3 &direction, SurfaceIntersection &out);
    bool tangentNode(const Params &x, const Vec3 &reference, Node &node) const;
    // Direzioni dei rami in un punto di tangenza: 2 (si incrociano), 0
    // (contatto isolato), -2 (una sola direzione in cui le curvature
    // coincidono, in directions[0]: forse una curva di tangenza), -1 (contatto
    // di ordine superiore).
    int singularBranches(const Params &x, Vec3 directions[2]) const;
    void singularSeed(const Params &x, SurfaceIntersection &out);  // registra il punto
public:
    void traceSingularBranches(SurfaceIntersection &out);  // dopo aver registrato tutti i punti
private:
    struct Singular {
        Params x;
        Vec3 p;
        Vec3 directions[2];
        // Vertice di un cono (superficie `coneSide`) sull'altra superficie: ogni
        // ramo parte lungo una generatrice, con il suo u (`branch`).
        bool apex = false;
        int coneSide = 0;
        Params branch[2];
    };
    // Parametri e derivate delle SP-curve di un nodo nel punto singolare lungo w.
    void singularFrame(const Singular &singular, const Vec3 &w, Node &node) const;
public:
    // Vertici dei coni che stanno sull'altra superficie: punti singolari da
    // cui partono i rami lungo le generatrici nel piano tangente dell'altra.
    void registerApexes(SurfaceIntersection &out);
private:
    // Nodo finale nel punto di tangenza, arrivando da `current`.
    Node singularNode(const Singular &singular, const Node &current) const;
    std::vector<Singular> singular_;
public:
    // Contatti di ordine superiore raggiunti dai rami completati.
    std::vector<Vec3> resolved_;
private:
    std::vector<Params> resolvedParams_;
    bool knownPoint(const Vec3 &p, const SurfaceIntersection &out) const;
    IntersectionCurve assemble(const std::vector<Node> &nodes, bool closed) const;

    const Surface &a_, &b_;
    ProjectionWorkspace projectionA_, projectionB_;
    PatchNormals normalsA_, normalsB_;
    Box bounds_;
    double tolerance_, fitTolerance_, scale_, h0_, hMax_, hMin_;
    double curveDeviation_ = 0.0, pcurveDeviation_ = 0.0;
};

bool Marcher::correct(Params &x, const Constraint &constraint) const {
    const double threshold = 1e-13 * scale_;
    for (int iteration = 0; iteration < 30; ++iteration) {
        cancellationPoint();
        Vec3 ea[4], eb[4];
        evaluate(x, ea, eb);
        const Vec3 gap = ea[0] - eb[0];
        double m[4][5];
        for (int i = 0; i < 3; ++i) {
            cancellationPoint();
            m[i][0] = ea[kU][i];
            m[i][1] = ea[kV][i];
            m[i][2] = -eb[kU][i];
            m[i][3] = -eb[kV][i];
            m[i][4] = -gap[i];
        }
        double constraintError;
        if (constraint.plane) {
            const double f = dot(constraint.normal, ea[0] - constraint.origin);
            m[3][0] = dot(constraint.normal, ea[kU]);
            m[3][1] = dot(constraint.normal, ea[kV]);
            m[3][2] = m[3][3] = 0.0;
            m[3][4] = -f;
            constraintError = std::fabs(f);
        } else {
            for (int k = 0; k < 4; ++k) m[3][k] = k == constraint.index ? 1.0 : 0.0;
            m[3][4] = constraint.value - x[constraint.index];
            constraintError = std::fabs(m[3][4]) * scale_;
        }
        if (norm(gap) <= threshold && constraintError <= threshold) return true;
        double dx[4];
        if (!solve4(m, dx)) return false;
        double largest = 0.0;
        for (int k = 0; k < 4; ++k) {
            cancellationPoint();
            x[k] += dx[k];
            largest = std::max(largest, std::fabs(dx[k]) / (1.0 + std::fabs(x[k])));
        }
        if (!constraint.plane) x[constraint.index] = constraint.value;
        if (largest <= 1e-15) break;
    }
    Vec3 ea[4], eb[4];
    evaluate(x, ea, eb);
    return distance(ea[0], eb[0]) <= 1e-10 * scale_;
}

bool Marcher::makeNode(const Params &x, const Vec3 &reference, Node &node) const {
    Vec3 ea[4], eb[4];
    evaluate(x, ea, eb);
    const Vec3 na = cross(ea[kU], ea[kV]), nb = cross(eb[kU], eb[kV]);
    const double la = norm(na), lb = norm(nb);
    if (!(la > 0.0) || !(lb > 0.0)) return false;
    const Vec3 c = cross(na / la, nb / lb);
    node.sine = norm(c);
    if (node.sine < kTangentSine) return false;
    node.t = c / node.sine;
    if (dot(node.t, reference) < 0.0) node.t = -node.t;
    node.x = x;
    node.p = 0.5 * (ea[0] + eb[0]);
    node.da = tangentParameters(ea[kU], ea[kV], node.t);
    node.db = tangentParameters(eb[kU], eb[kV], node.t);
    node.setIncoming();
    return true;
}

bool Marcher::makeBreakNode(const Params &x, const Vec3 &reference, const Params &direction, int index, Node &node) const {
    double largest = 0.0;
    for (int i = 0; i < 4; ++i) largest = std::max(largest, std::fabs(direction[i]) / (1.0 + std::fabs(x[i])));
    if (!(largest > 0.0)) return false;
    Params before = x, after = x;
    for (int i = 0; i < 4; ++i) {
        cancellationPoint();
        const double delta = 1e-9 * direction[i] / largest;
        before[i] -= delta;
        after[i] += delta;
    }
    Node in, out;
    if (!makeNode(before, reference, in) || !makeNode(after, in.t, out) || !makeNode(x, reference, node)) return false;
    // Su uno spigolo vivo la curva fa un angolo: si riparte oltre il nodo
    // (nel verso di `direction` lungo il suo parametro), anche se l'angolo
    // supera 90 gradi. Dove la superficie e' liscia vale la continuita' della
    // tangente (la curva puo' anche solo toccare la linea del nodo e tornare indietro).
    const double component = index < 2 ? out.da[index] : out.db[index - 2];
    if (dot(in.t, out.t) < 1.0 - 1e-6 && component * direction[index] < 0.0) out = out.reversed();
    node.t = out.t;
    node.da = out.da;
    node.db = out.db;
    node.tIn = in.t;
    node.daIn = in.da;
    node.dbIn = in.db;
    return true;
}

// Scarto della cubica di Hermite tra due nodi (curva 3D e SP-curve) in tre
// punti interni, misurato contro l'intersezione vera.
bool Marcher::validate(const Node &a, const Node &b, double &curveDeviation, double &pcurveDeviation) const {
    const double h = distance(a.p, b.p);
    curveDeviation = pcurveDeviation = 0.0;
    for (double s : {0.25, 0.5, 0.75}) {
        cancellationPoint();
        Vec3 derivative;
        const Vec3 point = hermite(a.p, a.t, b.p, b.tIn, h, s, &derivative);
        const Vec2 pa = hermite(Vec2(a.x[0], a.x[1]), a.da, Vec2(b.x[0], b.x[1]), b.daIn, h, s);
        const Vec2 pb = hermite(Vec2(a.x[2], a.x[3]), a.db, Vec2(b.x[2], b.x[3]), b.dbIn, h, s);
        Params x{pa[0], pa[1], pb[0], pb[1]};
        Constraint plane;
        plane.normal = normalized(derivative);
        plane.origin = point;
        if (!correct(x, plane)) return false;
        const Vec3 exact = a_.point(x[0], x[1]);
        curveDeviation = std::max(curveDeviation, distance(point, exact));
        pcurveDeviation = std::max({pcurveDeviation, distance(a_.point(pa[0], pa[1]), point), distance(b_.point(pb[0], pb[1]), point)});
    }
    return true;
}

// Primo nodo delle superfici o bordo di dominio non periodico attraversato
// andando da `from` a `to` (frazione del passo, indice del parametro, valore).
bool Marcher::firstCrossing(const Params &from, const Params &to, double &fraction, int &index, double &value, bool &limit) const {
    fraction = 2.0;
    for (int i = 0; i < 4; ++i) {
        cancellationPoint();
        const double p0 = from[i], p1 = to[i];
        if (p0 == p1) continue;
        const Surface &surface = i < 2 ? a_ : b_;
        const bool isU = i % 2 == 0;
        const double lo = std::min(p0, p1), hi = std::max(p0, p1);
        const bool periodic = isU ? surface.isUPeriodic() : surface.isVPeriodic();
        const Interval domain = isU ? surface.uDomain() : surface.vDomain();
        auto consider = [&](double c, bool isLimit) {
            const double f = (c - p0) / (p1 - p0);
            if (f >= 0.0 && f < fraction) {
                fraction = f;
                index = i;
                value = c;
                limit = isLimit;
            }
        };
        // Il passo predetto può iniziare e finire oltre un limite
        // rifilato. Richiedere i nodi solo nell'interno del dominio,
        // lasciando al controllo seguente gli arresti agli estremi.
        const Interval span = periodic ? Interval{lo, hi}
                                       : Interval{std::max(lo, domain.lo), std::min(hi, domain.hi)};
        const auto breaks = span.lo < span.hi ? surfaceBreaks(surface, isU, span) : std::vector<double>{};
        for (double c : breaks) {
            cancellationPoint();
            // I limiti si trattano sotto con il flag di arresto. Se il
            // nodo li registrava prima, a parita' di frazione il flag
            // restava false e il tracciamento continuava oltre il dominio.
            if (!periodic && (c == domain.lo || c == domain.hi)) continue;
            const double margin = 1e-12 * (1.0 + std::fabs(c));
            if (c > lo + margin && c < hi - margin) consider(c, false);
        }
        if (!periodic) {
            if (std::isfinite(domain.hi) && p1 > domain.hi && p0 <= domain.hi) consider(domain.hi, true);
            if (std::isfinite(domain.lo) && p1 < domain.lo && p0 >= domain.lo) consider(domain.lo, true);
            // Gia' appena fuori dal dominio (un seme preso su un edge tollerante,
            // corretto sulla superficie estrapolata) e si allontana: ci si ferma subito.
            const double outside = 1e-7 * (domain.isFinite() ? domain.length() : 1.0);
            if ((std::isfinite(domain.hi) && p0 > domain.hi + outside && p1 > p0) || (std::isfinite(domain.lo) && p0 < domain.lo - outside && p1 < p0)) {
                fraction = 0.0;
                index = i;
                value = p0 > domain.hi ? domain.hi : domain.lo;
                limit = true;
            }
        }
    }
    return fraction <= 1.0;
}

// Tracciamento dal seme nel verso della sua tangente, fino al bordo del box,
// al bordo di un dominio, a un punto di tangenza o al ritorno sul seme.
// `out` riceve i nodi dopo il seme.
Stop Marcher::trace(Node &seed, std::vector<Node> &out, Vec3 &tangentPoint) {
    Node current = seed;
    double h = h0_, travelled = 0.0;
    // Un nodo a una distanza minima dall'ultimo prende il suo posto (se la
    // cubica dal penultimo resta nella tolleranza): tratti cortissimi
    // renderebbero rumorose le derivate delle SP-curve.
    auto replaceLast = [&](const Node &node) {
        if (out.empty()) return false;
        const Node &before = out.size() >= 2 ? out[out.size() - 2] : seed;
        double curveDeviation, pcurveDeviation;
        if (!validate(before, node, curveDeviation, pcurveDeviation) || curveDeviation > fitTolerance_ || pcurveDeviation > fitTolerance_)
            return false;
        curveDeviation_ = std::max(curveDeviation_, curveDeviation);
        pcurveDeviation_ = std::max(pcurveDeviation_, pcurveDeviation);
        out.back() = node;
        return true;
    };
    const double shortest = 1e-5 * scale_;
    for (int guard = 0; guard < 200000; ++guard) {
        cancellationPoint();
        if (h < hMin_) {
            if (current.sine < 1e-3) {
                tangentPoint = current.p;
                return Stop::Tangent;
            }
            // Fuori dal dominio di una superficie non periodica (seme preso su un
            // edge tollerante, dove la superficie e' solo estrapolata): la curva
            // finisce qui, i tratti fuori dalle facce si scartano dopo.
            for (int i = 0; i < 4; ++i) {
                const Surface &surface = i < 2 ? a_ : b_;
                const bool isU = i % 2 == 0;
                if (isU ? surface.isUPeriodic() : surface.isVPeriodic()) continue;
                const Interval domain = isU ? surface.uDomain() : surface.vDomain();
                const double margin = 1e-9 * (domain.isFinite() ? domain.length() : 1.0);
                if (current.x[i] > domain.hi + margin || current.x[i] < domain.lo - margin) return Stop::Limit;
            }
            throw std::domain_error("intersectSurfaces: tracciamento dell'intersezione non riuscito");
        }
        // Un punto di tangenza poco avanti: la curva finisce li' (i rami che
        // vi si incrociano sono curve distinte, il punto e' un vertice).
        bool nearSingular = false;
        for (const Singular &singular : singular_) {
            cancellationPoint();
            const Vec3 d = singular.p - current.p;
            const double along = dot(d, current.t);
            if (along <= 1e-6 * scale_ || along > 1.5 * h || norm(d - along * current.t) > 0.2 * along + 10.0 * tolerance_) continue;
            const Node node = singularNode(singular, current);
            double curveDeviation, pcurveDeviation;
            if (validate(current, node, curveDeviation, pcurveDeviation) && curveDeviation <= fitTolerance_ && pcurveDeviation <= fitTolerance_) {
                curveDeviation_ = std::max(curveDeviation_, curveDeviation);
                pcurveDeviation_ = std::max(pcurveDeviation_, pcurveDeviation);
                out.push_back(node);
                return Stop::Singular;
            }
            h = 0.5 * along;
            nearSingular = true;
            break;
        }
        if (nearSingular) continue;
        Params x = current.x;
        for (int i = 0; i < 2; ++i) {
            cancellationPoint();
            x[i] += h * current.da[i];
            x[i + 2] += h * current.db[i];
        }
        // Nodi delle superfici e bordi dei domini: il passo si ferma li'.
        // Di norma si guarda il punto corretto (una curva che tocca soltanto la
        // linea di un nodo non la attraversa); se Newton non converge si
        // guarda la previsione, che magari scavalca uno spigolo vivo (Newton
        // attraverso lo spigolo non converge) e si va direttamente sul nodo.
        Node next;
        double fraction;
        int index = 0;
        double value = 0.0;
        bool limit = false;
        bool onBreak = false;
        Constraint plane;
        plane.normal = current.t;
        plane.origin = current.p + h * current.t;
        const Params predicted = x;
        if (correct(x, plane)) {
            if (!makeNode(x, current.t, next)) {
                if (h > 1e-6 * scale_) {
                    h *= 0.5;
                    continue;
                }
                tangentPoint = 0.5 * (a_.point(x[0], x[1]) + b_.point(x[2], x[3]));
                return Stop::Tangent;
            }
            onBreak = firstCrossing(current.x, x, fraction, index, value, limit);
        } else {
            x = predicted;
            onBreak = firstCrossing(current.x, x, fraction, index, value, limit);
            if (!onBreak) {
                h *= 0.5;
                continue;
            }
        }
        if (onBreak) {
            Params y, direction;
            for (int i = 0; i < 4; ++i) {
                y[i] = current.x[i] + fraction * (x[i] - current.x[i]);
                direction[i] = x[i] - current.x[i];
            }
            y[index] = value;
            Constraint fixed;
            fixed.plane = false;
            fixed.index = index;
            fixed.value = value;
            if (!correct(y, fixed) || !makeBreakNode(y, current.t, direction, index, next)) {
                h *= 0.5;
                continue;
            }
            // La correzione su una linea di nodo puo' convergere a
            // un'altra radice, appena dietro il punto corrente. La
            // tangente puo' avere lo stesso verso anche su quella radice:
            // accettarla alternava indefinitamente due punti vicini.
            // Un passo lungo un ramo regolare deve avanzare nella
            // direzione prevista; riduciamo il passo e riproviamo.
            if (!(limit && fraction == 0.0) && dot(next.p - current.p, current.t) < -1e-9 * scale_) {
                h *= 0.5;
                continue;
            }
            if (distance(next.p, current.p) <= 1e-9 * scale_) {
                if (limit) return Stop::Limit;
                // Gia' sul nodo (a meno dell'arrotondamento): il nodo corrente
                // diventa quello esatto sul nodo della superficie.
                next.tIn = current.tIn;
                next.daIn = current.daIn;
                next.dbIn = current.dbIn;
                next.singular = current.singular;
                if (out.empty()) seed = next;
                else out.back() = next;
                current = next;
                continue;
            }
            if (distance(next.p, current.p) <= shortest && replaceLast(next)) {
                current = next;
                if (limit) return Stop::Limit;
                if (!inside(bounds_, current.p)) return Stop::Box;
                continue;
            }
        } else {
            limit = false;
        }
        // Un salto lontano o una svolta brusca: forse un altro ramo.
        if (distance(next.p, current.p) > 1.5 * h || dot(next.tIn, current.t) < std::cos(0.3)) {
            h *= 0.5;
            continue;
        }
        // Ritorno sul seme: la curva e' chiusa.
        if (!out.empty() && travelled > 0.0) {
            const Vec3 chord = next.p - current.p;
            const double length2 = squaredNorm(chord);
            const double lambda = dot(seed.p - current.p, chord) / length2;
            if (lambda > 0.0 && lambda <= 1.0 + 1e-9 && dot(seed.tIn, current.t) > 0.8
                && distance(seed.p, current.p + lambda * chord) <= 0.05 * std::sqrt(length2) + 10.0 * tolerance_) {
                Node closing = seed;
                bool consistent = true;
                for (int i = 0; i < 4; ++i) {
                    const Surface &surface = i < 2 ? a_ : b_;
                    const bool periodic = i % 2 == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
                    const double expected = current.x[i] + lambda * (next.x[i] - current.x[i]);
                    if (periodic) {
                        const double period = i % 2 == 0 ? surface.uPeriod() : surface.vPeriod();
                        closing.x[i] = seed.x[i] + period * std::round((expected - seed.x[i]) / period);
                    }
                    consistent = consistent && std::fabs(closing.x[i] - expected) <= 0.1 * (1.0 + std::fabs(next.x[i] - current.x[i]));
                }
                if (consistent && lambda * std::sqrt(length2) <= shortest && replaceLast(closing)) return Stop::Closed;
                if (consistent) {
                    double curveDeviation, pcurveDeviation;
                    if (validate(current, closing, curveDeviation, pcurveDeviation) && curveDeviation <= fitTolerance_
                        && pcurveDeviation <= fitTolerance_) {
                        curveDeviation_ = std::max(curveDeviation_, curveDeviation);
                        pcurveDeviation_ = std::max(pcurveDeviation_, pcurveDeviation);
                        out.push_back(closing);
                        return Stop::Closed;
                    }
                    h = std::max(0.5 * lambda * std::sqrt(length2), 0.5 * hMin_);
                    continue;
                }
            }
        }
        double curveDeviation, pcurveDeviation;
        if (!validate(current, next, curveDeviation, pcurveDeviation)) {
            h *= 0.5;
            continue;
        }
        const double deviation = std::max(curveDeviation, pcurveDeviation);
        if (deviation > fitTolerance_) {
            h *= std::clamp(0.8 * std::pow(fitTolerance_ / deviation, 0.25), 0.1, 0.5);
            continue;
        }
        curveDeviation_ = std::max(curveDeviation_, curveDeviation);
        pcurveDeviation_ = std::max(pcurveDeviation_, pcurveDeviation);
        travelled += distance(current.p, next.p);
        out.push_back(next);
        current = next;
        if (limit) return Stop::Limit;
        if (!inside(bounds_, current.p)) return Stop::Box;
        h = std::min(hMax_, h * std::clamp(0.8 * std::pow(fitTolerance_ / std::max(deviation, 1e-3 * fitTolerance_), 0.25), 0.5, 2.0));
    }
    throw std::domain_error("intersectSurfaces: curva d'intersezione troppo lunga");
}

// B-spline cubiche C1 (Hermite a tratti, nodi interni tripli) per la curva e
// le due SP-curve, parametrizzate con la lunghezza delle corde.
IntersectionCurve Marcher::assemble(const std::vector<Node> &nodes, bool closed) const {
    std::vector<double> knots(4, 0.0);
    std::vector<Vec3> poles{nodes.front().p};
    std::vector<Vec2> polesA{Vec2(nodes.front().x[0], nodes.front().x[1])}, polesB{Vec2(nodes.front().x[2], nodes.front().x[3])};
    double t = 0.0;
    IntersectionCurve curve;
    if (nodes.front().singular) curve.splitParameters.push_back(0.0);
    for (std::size_t i = 0; i + 1 < nodes.size(); ++i) {
        cancellationPoint();
        const Node &a = nodes[i], &b = nodes[i + 1];
        const double h = distance(a.p, b.p);
        if (!(h > 1e-12 * scale_)) throw std::logic_error("intersectSurfaces: due punti coincidenti sulla curva");
        const Vec2 a0(a.x[0], a.x[1]), a1(b.x[0], b.x[1]), b0(a.x[2], a.x[3]), b1(b.x[2], b.x[3]);
        poles.push_back(a.p + (h / 3.0) * a.t);
        poles.push_back(b.p - (h / 3.0) * b.tIn);
        poles.push_back(b.p);
        polesA.push_back(a0 + (h / 3.0) * a.da);
        polesA.push_back(a1 - (h / 3.0) * b.daIn);
        polesA.push_back(a1);
        polesB.push_back(b0 + (h / 3.0) * a.db);
        polesB.push_back(b1 - (h / 3.0) * b.dbIn);
        polesB.push_back(b1);
        t += h;
        knots.insert(knots.end(), i + 2 == nodes.size() ? 4 : 3, t);
        if (b.singular) curve.splitParameters.push_back(t);
    }
    curve.curve = std::make_shared<BSplineCurve<3>>(3, knots, std::move(poles));
    curve.pcurves[0] = std::make_shared<BSplineCurve<2>>(3, knots, std::move(polesA));
    curve.pcurves[1] = std::make_shared<BSplineCurve<2>>(3, knots, std::move(polesB));
    curve.range = {0.0, t};
    curve.deviation = std::max(curveDeviation_, pcurveDeviation_);
    curve.closed = closed;
    return curve;
}

// Al limite di una zona comune le normali sono parallele su un intero
// aperto. Il solo annullamento del loro prodotto vettoriale non determina
// il punto terminale del ramo. Le linee di nodo forniscono invece estremi
// esatti. Richiedi un solo candidato davanti al ramo, su entrambi i supporti.
bool Marcher::cutContact(const Node &last, const SurfaceIntersection &out, Params &x) const {
    bool found = false;
    Vec3 point;
    for (const auto &cut : out.curves) {
        cancellationPoint();
        if (cut.pcurves[0] || cut.pcurves[1]) continue;  // ramo gia' tracciato
        for (double t : {cut.range.lo, cut.range.hi}) {
            const Vec3 p = cut.curve->point(t), delta = p - last.p;
            if (norm(delta) > 0.02 * scale_ || dot(delta, last.tIn) <= 0. ||
                norm(cross(delta, last.tIn)) > 0.1 * tolerance_) continue;
            const auto pa = projectPoint(a_, p), pb = projectPoint(b_, p);
            if (!(pa.distance <= 0.01 * tolerance_ && pb.distance <= 0.01 * tolerance_)) continue;
            if (!(norm(cross(normalAt(a_, pa.u, pa.v), normalAt(b_, pb.u, pb.v))) < kTangentSine)) continue;
            if (found && distance(p, point) > 0.01 * tolerance_) return false;
            point = p;
            x = {pa.u, pa.v, pb.u, pb.v};
            found = true;
        }
    }
    return found;
}

bool Marcher::completeToContact(const Node &seed, std::vector<Node> &nodes, Vec3 &contact, const Params *cut) {
    const Node last = nodes.empty() ? seed : nodes.back();
    if (last.singular) return false;
    Params xp = cut ? *cut : last.x;
    if (!cut && !refineSingular(xp)) return false;
    Vec3 ea[4], eb[4];
    evaluate(xp, ea, eb);
    Vec3 P = 0.5 * (ea[0] + eb[0]);
    // In un contatto piatto (le superfici coincidono al secondo ordine) il
    // punto e' mal determinato lungo le direzioni piatte (l'angolo tra le
    // normali cresce col quadrato della distanza). Se c'e' un polo di una
    // delle due superfici vicino, e sta sull'altra, il contatto e' li'.
    for (int side = 0; side < 2; ++side) {
        cancellationPoint();
        const Surface &surface = side == 0 ? a_ : b_, &other = side == 0 ? b_ : a_;
        for (const SurfacePole &pole : surfacePoles(surface)) {
            cancellationPoint();
            if (distance(pole.point, P) > 1e-3 * scale_) continue;
            const SurfaceProjection onOther = projectPoint(other, pole.point);
            if (onOther.distance > 0.1 * tolerance_) continue;
            P = pole.point;
            xp[2 * side + 1] = pole.v;
            xp[2 * (1 - side)] = onOther.u;
            xp[2 * (1 - side) + 1] = onOther.v;
        }
    }
    // Un contatto gia' raggiunto da un altro ramo: lo stesso punto (vertice
    // comune; lungo le direzioni piatte la stima puo' variare di poco).
    for (std::size_t k = 0; k < resolved_.size(); ++k)
        if (distance(resolved_[k], P) <= 1e-3 * scale_) {
            P = resolved_[k];
            xp = resolvedParams_[k];
            break;
        }
    Vec3 n;
    try {
        n = normalAt(a_, xp[0], xp[1]);
    } catch (const std::exception &) {
        return false;
    }
    const Vec3 offset = last.p - P;
    if (norm(offset) > 0.02 * scale_ || norm(offset) <= 10.0 * tolerance_) return false;
    // Il punto deve essere davanti (il ramo vi arriva).
    if (dot(last.tIn, P - last.p) <= 0.5 * norm(P - last.p)) return false;
    const Vec3 d = normalized(offset - dot(offset, n) * n);
    // Parametri del punto: periodi come l'ultimo nodo; in un polo u e' il
    // limite lungo il ramo (quello dell'ultimo nodo).
    for (int i = 0; i < 4; ++i) {
        cancellationPoint();
        const Surface &surface = i < 2 ? a_ : b_;
        const bool periodic = i % 2 == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
        if (!periodic) continue;
        const double period = i % 2 == 0 ? surface.uPeriod() : surface.vPeriod();
        xp[i] += period * std::round((last.x[i] - xp[i]) / period);
    }
    for (int side = 0; side < 2; ++side)
        if (poleIndex(surfacePoles(side == 0 ? a_ : b_), P, 10.0 * tolerance_) >= 0) xp[2 * side] = last.x[2 * side];

    struct Sample {
        Params x;
        Vec3 p;
    };
    const double limit = 0.01 * tolerance_;
    bool poleSide[2];
    for (int side = 0; side < 2; ++side) poleSide[side] = poleIndex(surfacePoles(side == 0 ? a_ : b_), P, 10.0 * tolerance_) >= 0;

    // 1. La corda dall'ultimo nodo al punto. Vicino al contatto le superfici
    // si scostano dal piano tangente comune solo al secondo ordine, e la
    // posizione laterale dei rami (di una cuspide, tangenti tra loro) e' mal
    // condizionata: la corda, se sta su entrambe entro il limite, e' il
    // tratto migliore. Nel polo di una superficie la corda vi arriva lungo un
    // meridiano: u costante, niente rumore.
    auto chordPoint = [&](double fraction, const Params &guess, Sample &sample) {
        sample.p = P + fraction * (last.p - P);
        for (int side = 0; side < 2; ++side) {
            cancellationPoint();
            const Surface &surface = side == 0 ? a_ : b_;
            Vec2 uv(guess[2 * side], guess[2 * side + 1]);
            if (!invertPoint(surface, sample.p, uv, limit, scale_)) return false;
            if (poleSide[side]) uv[0] = last.x[2 * side];
            sample.x[2 * side] = uv[0];
            sample.x[2 * side + 1] = uv[1];
        }
        return true;
    };
    // Parametri dentro i domini non periodici (la previsione puo' uscirne di poco).
    auto clampDomains = [&](Params &x) {
        for (int i = 0; i < 4; ++i) {
            cancellationPoint();
            const Surface &surface = i < 2 ? a_ : b_;
            const bool periodic = i % 2 == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
            if (!periodic) x[i] = (i % 2 == 0 ? surface.uDomain() : surface.vDomain()).clamp(x[i]);
        }
    };
    auto onPlane = [&](Params &x, double s) {
        Constraint plane;
        plane.normal = d;
        plane.origin = P + s * d;
        clampDomains(x);
        try {
            const Params start = x;
            if (correct(x, plane)) return true;
            // Newton non converge (sistema mal condizionato vicino al
            // contatto): Levenberg-Marquardt, che resta vicino alla partenza
            // lungo la direzione quasi libera.
            x = start;
            for (int iteration = 0; iteration < 60; ++iteration) {
                Vec3 ea[4], eb[4];
                evaluate(x, ea, eb);
                const Vec3 gap = ea[0] - eb[0];
                double jac[4][4], r[4];
                for (int i = 0; i < 3; ++i) {
                    jac[i][0] = ea[kU][i];
                    jac[i][1] = ea[kV][i];
                    jac[i][2] = -eb[kU][i];
                    jac[i][3] = -eb[kV][i];
                    r[i] = gap[i];
                }
                jac[3][0] = dot(d, ea[kU]);
                jac[3][1] = dot(d, ea[kV]);
                jac[3][2] = jac[3][3] = 0.0;
                r[3] = dot(d, ea[0] - plane.origin);
                if (norm(gap) <= 1e-11 * scale_ && std::fabs(r[3]) <= 1e-11 * scale_) return true;
                double m[4][5], trace = 0.0;
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        m[i][j] = 0.0;
                        for (int k = 0; k < 4; ++k) m[i][j] += jac[k][i] * jac[k][j];
                    }
                    m[i][4] = 0.0;
                    for (int k = 0; k < 4; ++k) m[i][4] -= jac[k][i] * r[k];
                    trace += m[i][i];
                }
                for (int i = 0; i < 4; ++i) m[i][i] += 1e-10 * trace;
                double dx[4];
                if (!solve4(m, dx)) return false;
                for (int k = 0; k < 4; ++k) x[k] += dx[k];
                clampDomains(x);
            }
            Vec3 ea[4], eb[4];
            evaluate(x, ea, eb);
            return distance(ea[0], eb[0]) <= 1e-10 * scale_ && std::fabs(dot(d, ea[0] - plane.origin)) <= 1e-9 * scale_;
        } catch (const std::exception &) {
            return false;
        }
    };
    auto finishExtension = [&](std::vector<Sample> &samples, bool chordMode) {
        // Nodi con derivate dalle differenze (parabola per tre punti, rispetto
        // alla lunghezza delle corde); nel punto la differenza da un lato.
        for (int refinement = 0; refinement < 300; ++refinement) {
            cancellationPoint();
            const std::size_t m = samples.size();
            std::vector<double> length(m, 0.0);
            for (std::size_t k = 1; k < m; ++k) length[k] = length[k - 1] + distance(samples[k - 1].p, samples[k].p);
            auto derivative = [&](std::size_t k, auto value) {
                const std::size_t i0 = k == 0 ? 0 : (k + 1 == m ? m - 3 : k - 1);
                const double t0 = length[i0], t1 = length[i0 + 1], t2 = length[i0 + 2], t = length[k];
                const auto v0 = value(samples[i0]), v1 = value(samples[i0 + 1]), v2 = value(samples[i0 + 2]);
                return ((2 * t - t1 - t2) / ((t0 - t1) * (t0 - t2))) * v0 + ((2 * t - t0 - t2) / ((t1 - t0) * (t1 - t2))) * v1
                     + ((2 * t - t0 - t1) / ((t2 - t0) * (t2 - t1))) * v2;
            };
            std::vector<Node> extension;
            for (std::size_t k = 1; k < m; ++k) {
                Node node;
                node.x = samples[k].x;
                node.p = samples[k].p;
                const Vec3 t3 = derivative(k, [](const Sample &q) { return q.p; });
                const double speed = norm(t3);
                node.t = t3 / speed;
                node.da = derivative(k, [](const Sample &q) { return Vec2(q.x[0], q.x[1]); }) / speed;
                node.db = derivative(k, [](const Sample &q) { return Vec2(q.x[2], q.x[3]); }) / speed;
                node.singular = k + 1 == m;
                if (node.singular) {
                    // Nel punto la tangente e' quella del limite: la corda
                    // dall'ultimo campione (i campioni vicini sono rumorosi, le
                    // superfici quasi tangenti; i rami tangenti tra loro si
                    // distinguono dal lato della corda).
                    const Sample &before = samples[k - 1];
                    const double chord = distance(before.p, node.p);
                    node.t = (node.p - before.p) / chord;
                    node.da = (Vec2(node.x[0], node.x[1]) - Vec2(before.x[0], before.x[1])) / chord;
                    node.db = (Vec2(node.x[2], node.x[3]) - Vec2(before.x[2], before.x[3])) / chord;
                }
                node.setIncoming();
                extension.push_back(node);
            }
            // Scarto a meta' di ogni tratto; dove supera il limite si aggiunge il punto.
            bool refined = false;
            double worst = 0.0, worstPCurve = 0.0;
            for (std::size_t k = 0; k + 1 < m && !refined; ++k) {
                const Node &a = k == 0 ? last : extension[k - 1], &b = extension[k];
                const double h = distance(a.p, b.p);
                const Vec3 point = hermite(a.p, a.t, b.p, b.tIn, h, 0.5);
                const Vec2 pa = hermite(Vec2(a.x[0], a.x[1]), a.da, Vec2(b.x[0], b.x[1]), b.daIn, h, 0.5);
                const Vec2 pb = hermite(Vec2(a.x[2], a.x[3]), a.db, Vec2(b.x[2], b.x[3]), b.dbIn, h, 0.5);
                // Vicino al contatto le superfici sono quasi tangenti e il punto
                // dell'intersezione e' mal condizionato di lato: conta che la
                // curva stia su entrambe (le SP-curve danno i punti vicini).
                const double deviation = std::max(distance(a_.point(pa[0], pa[1]), point), distance(b_.point(pb[0], pb[1]), point));
                const double pcurveDeviation = deviation;
                worst = std::max(worst, deviation);
                worstPCurve = std::max(worstPCurve, pcurveDeviation);
                if (deviation > limit) {
                    if (h <= 1e-9 * scale_) return false;
                    Params x;
                    for (int i = 0; i < 4; ++i) x[i] = 0.5 * (a.x[i] + b.x[i]);
                    Sample inserted;
                    if (chordMode) {
                        const Vec3 middle = 0.5 * (a.p + b.p);
                        if (!chordPoint(dot(middle - P, last.p - P) / squaredNorm(last.p - P), x, inserted)) return false;
                    } else {
                        if (!onPlane(x, dot(point - P, d))) return false;
                        inserted = Sample{x, a_.point(x[0], x[1])};
                    }
                    samples.insert(samples.begin() + std::ptrdiff_t(k + 1), inserted);
                    refined = true;
                }
            }
            if (refined) continue;
            curveDeviation_ = std::max(curveDeviation_, worst);
            pcurveDeviation_ = std::max(pcurveDeviation_, worstPCurve);
            nodes.insert(nodes.end(), extension.begin(), extension.end());
            contact = P;
            bool known = false;
            for (const Vec3 &q : resolved_) known = known || distance(q, P) == 0.0;
            if (!known) {
                resolved_.push_back(P);
                resolvedParams_.push_back(xp);
            }
            return true;
        }
        return false;
    };
    std::vector<Sample> samples{{last.x, last.p}};
    bool chord = true;
    for (double fraction : {2.0 / 3.0, 1.0 / 3.0}) {
        cancellationPoint();
        Sample sample;
        Params guess;
        for (int i = 0; i < 4; ++i) guess[i] = xp[i] + fraction * (last.x[i] - xp[i]);
        if (!chordPoint(fraction, guess, sample)) {
            chord = false;
            break;
        }
        samples.push_back(sample);
    }
    if (chord) {
        samples.push_back({xp, P});
        if (finishExtension(samples, true)) return true;
    }

    // 2. Altrimenti punti del ramo sui piani (X - P).d = s, s decrescente.
    samples.assign(1, Sample{last.x, last.p});
    double ratio = 0.5;
    const double sFirst = dot(last.p - P, d), sStop = std::max(20.0 * tolerance_, 1e-4 * sFirst);
    for (int guard = 0; guard < 400; ++guard) {
        cancellationPoint();
        const Sample &previous = samples.back();
        const double sPrevious = dot(previous.p - P, d);
        // Abbastanza vicino (i tratti si verificano poi uno per uno).
        if (samples.size() >= 2 && sPrevious <= sStop) break;
        const double s = ratio * sPrevious;
        // Previsione: parabola in sqrt(s) per il punto e gli ultimi due campioni
        // (i rami di una cuspide vanno come potenze di s: y ~ s^(3/2)).
        const double sigma = std::sqrt(s), sigma1 = std::sqrt(sPrevious);
        Params x;
        if (samples.size() >= 2) {
            const Sample &older = samples[samples.size() - 2];
            const double sigma0 = std::sqrt(std::max(dot(older.p - P, d), 0.0));
            for (int i = 0; i < 4; ++i) {
                // Lagrange sui nodi 0 (il punto), sigma1, sigma0.
                const double l1 = sigma * (sigma - sigma0) / (sigma1 * (sigma1 - sigma0));
                const double l0 = sigma * (sigma - sigma1) / (sigma0 * (sigma0 - sigma1));
                const double lp = (sigma - sigma1) * (sigma - sigma0) / (sigma1 * sigma0);
                x[i] = lp * xp[i] + l1 * previous.x[i] + l0 * older.x[i];
            }
        } else {
            for (int i = 0; i < 4; ++i) x[i] = xp[i] + (previous.x[i] - xp[i]) * (sigma / sigma1);
        }
        bool accepted = onPlane(x, s);
        Vec3 point;
        if (accepted) {
            point = a_.point(x[0], x[1]);
            accepted = distance(point, P) < distance(previous.p, P);
        }
        if (!accepted) {
            // Vicino al punto Newton perde precisione (superfici tangenti):
            // basta la corda fino al punto, verificata con gli altri tratti.
            if (samples.size() >= 2 && sPrevious <= 20.0 * tolerance_) break;
            ratio = 0.5 * (ratio + 1.0);
            if (ratio > 0.97) return false;
            continue;
        }
        samples.push_back({x, point});
        ratio = std::max(0.5, ratio * 0.9);
    }
    // In un polo u e' il limite lungo il ramo: estrapolato dagli ultimi due
    // campioni, lineare in sqrt(s) come la previsione.
    for (int side = 0; side < 2; ++side) {
        cancellationPoint();
        if (poleIndex(surfacePoles(side == 0 ? a_ : b_), P, 10.0 * tolerance_) < 0 || samples.size() < 2) continue;
        const Sample &near = samples.back(), &far = samples[samples.size() - 2];
        const double s1 = std::sqrt(std::max(dot(near.p - P, d), 0.0)), s2 = std::sqrt(std::max(dot(far.p - P, d), 0.0));
        if (s2 > s1) xp[2 * side] = near.x[2 * side] - (far.x[2 * side] - near.x[2 * side]) * s1 / (s2 - s1);
    }
    samples.push_back({xp, P});

    return finishExtension(samples, false);
}

void Marcher::traceFrom(const Vec3 &seedPoint, SurfaceIntersection &out, bool singularOnly) {
    // Un seme già coperto non richiede due proiezioni globali. Tra
    // questo controllo e la correzione regolare out non viene modificato.
    if (knownPoint(seedPoint, out)) return;
    // Solo la ricerca preliminare di tangenze. Il tracciamento conserva
    // le due proiezioni globali e tutti i controlli di correzione e fit.
    if (singularOnly && (transverseSeed(a_, b_, seedPoint, 100. * tolerance_, normalsB_)
                      || transverseSeed(b_, a_, seedPoint, 100. * tolerance_, normalsA_))) return;
    if (singularOnly && a_.type() == SurfaceType::BSpline && b_.type() == SurfaceType::BSpline) {
        const auto &a = static_cast<const BSplineSurface &>(a_), &b = static_cast<const BSplineSurface &>(b_);
        const double reach = 100. * tolerance_;
        // Il seno può diminuire al massimo della somma delle due corde.
        // Margine come in transversePatch, dieci volte la soglia del seme.
        if (normalsA_.allNear(a, seedPoint, reach, [&](const NormalCap &na) {
            return normalsB_.allNear(b, seedPoint, reach, [&](const NormalCap &nb) {
                return norm(cross(na.axis, nb.axis)) > na.radius + nb.radius + .01;
            });
        })) return;
    }
    const SurfaceProjection pa = projectionA_.project(seedPoint), pb = projectionB_.project(seedPoint);
    if (pa.distance > 100.0 * tolerance_ || pb.distance > 100.0 * tolerance_) return;
    Params x{pa.u, pa.v, pb.u, pb.v};
    Node seed;
    // Vicino a un punto di tangenza: lo si cerca e se ne tracciano i rami.
    const bool regular = makeNode(x, Vec3(), seed);
    if (!regular || seed.sine < 1e-3) {
        Params y = x;
        // Un punto di tangenza lontano dal seme (le superfici quasi tangenti
        // attorno a un contatto di ordine superiore) non ferma un seme regolare.
        if (refineSingular(y) && (!regular || distance(a_.point(y[0], y[1]), seedPoint) <= 1e-3 * scale_)) {
            singularSeed(y, out);
            return;
        }
        if (!makeNode(x, Vec3(), seed)) {
            if (!singularOnly) out.tangentPoints.push_back(seedPoint);
            return;
        }
    }
    if (singularOnly) return;
    Constraint plane;
    plane.normal = seed.t;
    plane.origin = seedPoint;
    if (!correct(x, plane)) throw std::domain_error("intersectSurfaces: punto iniziale non convergente");
    if (!makeNode(x, seed.t, seed)) {
        out.tangentPoints.push_back(seedPoint);
        return;
    }
    // Seme su nodi delle superfici (magari spigoli vivi, anche due insieme):
    // le tangenti ai due lati sono diverse. Si riparte da un punto vicino
    // della stessa curva, fuori dai nodi, cercato in ciascun quadrante dei
    // parametri interessati; il tracciamento poi attraversa i nodi come al solito.
    std::vector<int> onBreak;
    for (int i = 0; i < 4; ++i) {
        cancellationPoint();
        const Surface &surface = i < 2 ? a_ : b_;
        const double margin = 1e-10 * (1.0 + std::fabs(x[i]));
        const Interval around{x[i] - margin, x[i] + margin};
        const std::vector<double> breaks = surfaceBreaks(surface, i % 2 == 0, around);
        for (double c : breaks)
            if (c > around.lo && c < around.hi) {
                x[i] = c;
                onBreak.push_back(i);
                break;
            }
    }
    if (!onBreak.empty()) {
        const double step = 1e-4 * scale_;
        bool moved = false;
        for (int sides = 0; sides < (1 << onBreak.size()) && !moved; ++sides) {
            cancellationPoint();
            Params y = x;
            std::vector<double> sign(onBreak.size());
            for (std::size_t k = 0; k < onBreak.size(); ++k) {
                sign[k] = sides & (1 << k) ? -1.0 : 1.0;
                y[onBreak[k]] += sign[k] * 1e-9 * (1.0 + std::fabs(x[onBreak[k]]));
            }
            // Non oltre il bordo di un dominio non periodico (il polinomio
            // dell'ultimo tratto prosegue, la superficie no).
            bool outside = false;
            for (int i : onBreak) {
                const Surface &surface = i < 2 ? a_ : b_;
                const bool periodic = i % 2 == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
                const Interval domain = i % 2 == 0 ? surface.uDomain() : surface.vDomain();
                outside = outside || (!periodic && !domain.contains(y[i]));
            }
            if (outside) continue;
            Node side;
            if (!makeNode(y, Vec3(), side)) continue;
            for (double orientation : {1.0, -1.0}) {
                const Node n = orientation > 0.0 ? side : side.reversed();
                bool agrees = true;
                std::vector<bool> tangentToBreak(onBreak.size());
                for (std::size_t k = 0; k < onBreak.size(); ++k) {
                    const int i = onBreak[k];
                    const double rate = i < 2 ? n.da[i] : n.db[i - 2];
                    // Il ramo puo' correre lungo una linea di nodo: in quella
                    // coordinata non deve scegliere uno dei due lati. Prima
                    // veniva rifiutato in tutti i quadranti e la booleana si
                    // fermava proprio sul bordo della superficie.
                    tangentToBreak[k] = std::fabs(step * rate) <= 1e-9 * (1.0 + std::fabs(x[i]));
                    agrees = agrees && (tangentToBreak[k] || rate * sign[k] > 0.0);
                }
                if (!agrees) continue;
                Params z = y;
                for (int i = 0; i < 2; ++i) {
                    z[i] += step * n.da[i];
                    z[i + 2] += step * n.db[i];
                }
                Constraint plane;
                plane.normal = n.t;
                plane.origin = seed.p + step * n.t;
                if (!correct(z, plane)) continue;
                bool sameSides = true;
                for (std::size_t k = 0; k < onBreak.size(); ++k)
                    sameSides = sameSides && (tangentToBreak[k] || (z[onBreak[k]] - x[onBreak[k]]) * sign[k] > 0.0);
                if (sameSides && makeNode(z, n.t, seed)) {
                    x = z;
                    moved = true;
                    break;
                }
            }
        }
        // Se nessun quadrante permette il piccolo avanzamento, conserva il
        // nodo esatto sullo spigolo. traceCurve() puo' tracciarlo oppure
        // registrarlo come contatto, che il chiamante valuta sulle facce
        // finite; scartare qui l'intera coppia rendeva impossibili, tra
        // l'altro, le unioni in cui una sweep termina sul bordo del bersaglio.
    }
    traceCurve(seed, out);
}

void Marcher::traceCurve(const Node &seed, SurfaceIntersection &out) {
    curveDeviation_ = pcurveDeviation_ = 0.0;
    std::vector<Node> forward, backward;
    Vec3 tangentPoint;
    Node start = seed;  // il tracciamento puo' spostarlo esattamente su un nodo vicino
    // Un tracciamento fermato da una tangenza: forse un ramo che arriva in un
    // contatto di ordine superiore, da completare fino al punto (vertice).
    auto finish = [&](const Node &from, std::vector<Node> &nodes) {
        Vec3 contact;
        bool completed = false;
        // La stessa verifica della corda e di entrambe le SP-curve vale
        // anche per il nodo. Se non riesce resta il contatto differenziale.
        if (out.coincident) {
            try {
                Params x;
                if (cutContact(nodes.empty() ? from : nodes.back(), out, x))
                    completed = completeToContact(from, nodes, contact, &x);
            } catch (const std::domain_error &) {
                // Il supporto puo' essere singolare proprio sul nodo.
            }
        }
        try {
            if (!completed) completed = completeToContact(from, nodes, contact);
        } catch (const std::exception &) {
        }
        if (completed) {
            bool known = false;
            for (const Vec3 &q : out.singularPoints) known = known || distance(q, contact) <= 10.0 * tolerance_;
            if (!known) out.singularPoints.push_back(contact);
        } else {
            out.tangentPoints.push_back(tangentPoint);
        }
    };
    const Stop stop = trace(start, forward, tangentPoint);
    if (stop == Stop::Tangent) finish(start, forward);
    if (stop != Stop::Closed) {
        Node reversed = start.reversed();
        if (trace(reversed, backward, tangentPoint) == Stop::Tangent) finish(reversed, backward);
        start = reversed.reversed();
    }
    std::vector<Node> nodes;
    for (auto it = backward.rbegin(); it != backward.rend(); ++it) nodes.push_back(it->reversed());
    nodes.push_back(start);
    nodes.insert(nodes.end(), forward.begin(), forward.end());
    if (nodes.size() < 2) return;
    out.curves.push_back(assemble(nodes, stop == Stop::Closed));
}

bool Marcher::knownPoint(const Vec3 &p, const SurfaceIntersection &out) const {
    for (const std::vector<IntersectionCurve> *curves : {&out.curves, &out.tangentCurves})
        for (const IntersectionCurve &curve : *curves) {
            const auto candidates = projectPointCandidatesWithin(*curve.curve, p, curve.range, 10.0 * tolerance_);
            for (const auto &q : candidates)
                if (q.distance <= 10.0 * tolerance_) return true;
        }
    for (const std::vector<Vec3> *points : {&out.tangentPoints, &out.isolatedPoints, &out.singularPoints})
        for (const Vec3 &q : *points)
            if (distance(p, q) <= 10.0 * tolerance_) return true;
    return false;
}

bool Marcher::refineSingular(Params &x, const Vec3 *planeOrigin, const Vec3 *planeNormal) const {
    // Residui: S_A - S_B, le componenti di n_B nel piano tangente di A e, se
    // c'e', la distanza dal piano.
    const int count = planeOrigin ? 6 : 5;
    auto residual = [&](const Params &y, double r[6]) {
        Vec3 ea[4], eb[4];
        evaluate(y, ea, eb);
        // Nei poli (Su = 0) la normale e' il limite dall'anello attorno.
        const Vec3 ca = cross(ea[kU], ea[kV]), cb = cross(eb[kU], eb[kV]);
        const Vec3 na = norm(ca) > 1e-14 * (squaredNorm(ea[kU]) + squaredNorm(ea[kV])) ? normalized(ca) : normalAt(a_, y[0], y[1]);
        const Vec3 nb = norm(cb) > 1e-14 * (squaredNorm(eb[kU]) + squaredNorm(eb[kV])) ? normalized(cb) : normalAt(b_, y[2], y[3]);
        Vec3 e1 = ea[kU];
        if (!(norm(e1) > 1e-7 * norm(ea[kV]))) e1 = cross(ea[kV], na);
        e1 = normalized(e1);
        const Vec3 e2 = cross(na, e1);
        const Vec3 gap = ea[0] - eb[0];
        for (int i = 0; i < 3; ++i) r[i] = gap[i];
        // Le componenti angolari pesate con la dimensione del modello.
        r[3] = scale_ * dot(nb, e1);
        r[4] = scale_ * dot(nb, e2);
        if (planeOrigin) r[5] = dot(*planeNormal, ea[0] - *planeOrigin);
    };
    const Params start = x;
    for (int iteration = 0; iteration < 40; ++iteration) {
        cancellationPoint();
        double r[6], jac[6][4];
        residual(x, r);
        double size = 0.0;
        for (int i = 0; i < count; ++i) size = std::max(size, std::fabs(r[i]));
        if (size <= 1e-12 * scale_) break;
        for (int k = 0; k < 4; ++k) {
            cancellationPoint();
            Params y = x;
            const double step = 1e-7 * (1.0 + std::fabs(x[k]));
            y[k] += step;
            double ry[6];
            residual(y, ry);
            for (int i = 0; i < count; ++i) jac[i][k] = (ry[i] - r[i]) / step;
        }
        // Equazioni normali (sistema coerente: Gauss-Newton converge al punto),
        // con uno smorzamento minimo: lungo una curva di tangenza il sistema
        // senza piano ha una direzione libera (si va al punto piu' vicino).
        double m[4][5];
        for (int i = 0; i < 4; ++i) {
            cancellationPoint();
            for (int j = 0; j < 4; ++j) {
                m[i][j] = 0.0;
                for (int k = 0; k < count; ++k) m[i][j] += jac[k][i] * jac[k][j];
            }
            m[i][4] = 0.0;
            for (int k = 0; k < count; ++k) m[i][4] -= jac[k][i] * r[k];
        }
        double trace = 0.0;
        for (int i = 0; i < 4; ++i) trace += m[i][i];
        for (int i = 0; i < 4; ++i) m[i][i] += 1e-12 * trace;
        double dx[4];
        if (!solve4(m, dx)) return false;
        double largest = 0.0;
        for (int k = 0; k < 4; ++k) {
            cancellationPoint();
            x[k] += dx[k];
            largest = std::max(largest, std::fabs(dx[k]) / (1.0 + std::fabs(x[k])));
        }
        if (largest <= 1e-14) break;
    }
    double r[6];
    residual(x, r);
    Vec3 ea[4], eb[4];
    evaluate(x, ea, eb);
    const Vec3 moved = ea[0] - a_.point(start[0], start[1]);
    return norm(Vec3(r[0], r[1], r[2])) <= 1e-10 * scale_ && std::fabs(r[3]) + std::fabs(r[4]) <= 1e-8 * scale_
        && (!planeOrigin || std::fabs(r[5]) <= 1e-10 * scale_) && norm(moved) <= 1e-3 * scale_ * (planeOrigin ? 100.0 : 1.0);
}

int Marcher::singularBranches(const Params &x, Vec3 directions[2]) const {
    constexpr int kUU = Surface::derivativeIndex(2, 0, 2), kUV = Surface::derivativeIndex(1, 1, 2),
                  kVV = Surface::derivativeIndex(0, 2, 2), kU2 = Surface::derivativeIndex(1, 0, 2),
                  kV2 = Surface::derivativeIndex(0, 1, 2);
    Vec3 ea[9], eb[9];
    a_.evaluate(x[0], x[1], 2, ea);
    b_.evaluate(x[2], x[3], 2, eb);
    const Vec3 n = normalized(cross(ea[kU2], ea[kV2]));
    // Quota di ciascuna superficie sul piano tangente comune: 1/2 II(x).
    auto height = [&](const Vec3 *e, const Vec3 &direction) {
        const Vec2 ab = tangentParameters(e[kU2], e[kV2], direction);
        return 0.5 * (dot(e[kUU], n) * ab[0] * ab[0] + 2.0 * dot(e[kUV], n) * ab[0] * ab[1] + dot(e[kVV], n) * ab[1] * ab[1]);
    };
    const Vec3 e1 = normalized(ea[kU2]), e2 = cross(n, e1);
    auto q = [&](const Vec3 &direction) { return height(ea, direction) - height(eb, direction); };
    const double d11 = q(e1), d22 = q(e2), d12 = 0.5 * (q(e1 + e2) - d11 - d22);
    const double size = std::max({std::fabs(d11), std::fabs(d22), std::fabs(d12)});
    if (!(size > 1e-9 / scale_)) return -1;  // le superfici coincidono al secondo ordine
    const double disc = d12 * d12 - d11 * d22;
    if (disc < -1e-9 * size * size) return 0;
    if (disc <= 1e-9 * size * size) {
        // q semidefinita: la sua direzione nulla (le curvature coincidono).
        if (std::fabs(d11) >= std::fabs(d22)) directions[0] = normalized((-d12 / d11) * e1 + e2);
        else directions[0] = normalized(e1 + (-d12 / d22) * e2);
        return -2;
    }
    const double root = std::sqrt(disc);
    // Radici omogenee stabili: con solo il termine misto (d11=d22=0)
    // i rami sono e1/e2. Dividere per una diagonale produceva 0/0 o inf.
    // Il numeratore sceglie la somma senza cancellazione; nessuna tolleranza cambia.
    const double rootNumerator = -d12 - std::copysign(root, d12);
    const double scale1 = std::max(std::fabs(rootNumerator), std::fabs(d11));
    const double scale2 = std::max(std::fabs(d22), std::fabs(rootNumerator));
    cancellationPoint();
    directions[0] = normalized((rootNumerator / scale1) * e1 + (d11 / scale1) * e2);
    cancellationPoint();
    directions[1] = normalized((d22 / scale2) * e1 + (rootNumerator / scale2) * e2);
    return 2;
}

void Marcher::singularSeed(const Params &x, SurfaceIntersection &out) {
    const Vec3 p = a_.point(x[0], x[1]);
    if (knownPoint(p, out)) return;
    for (const std::vector<Vec3> *points : {&out.tangentPoints, &out.isolatedPoints, &out.singularPoints})
        for (const Vec3 &q : *points)
            if (distance(p, q) <= 10.0 * tolerance_) return;
    Vec3 directions[2];
    const int branches = singularBranches(x, directions);
    if (branches == -2 && traceTangentCurve(x, directions[0], out)) return;
    if (branches < 0) {
        out.tangentPoints.push_back(p);
        return;
    }
    if (branches == 0) {
        out.isolatedPoints.push_back(p);
        return;
    }
    out.singularPoints.push_back(p);
    Singular singular;
    singular.x = x;
    singular.p = p;
    singular.directions[0] = directions[0];
    singular.directions[1] = directions[1];
    singular_.push_back(singular);
}

void Marcher::traceSingularBranches(SurfaceIntersection &out) {
    const std::vector<Singular> points = singular_;
    for (const Singular &singular : points) {
        cancellationPoint();
        Vec3 ea[4], eb[4];
        evaluate(singular.x, ea, eb);
        // Quattro semirami: ogni curva tracciata da qui ne copre due (avanti e indietro).
        for (const Vec3 &w : singular.directions)
            for (double sign : {1.0, -1.0}) {
                const Vec3 h = sign * w;
                // Gia' coperto: una curva che nel punto (un suo nodo singolare)
                // parte lungo h o arriva lungo -h.
                bool known = false;
                for (const IntersectionCurve &curve : out.curves)
                    for (double t : curve.splitParameters) {
                        if (distance(curve.curve->point(t), singular.p) > 10.0 * tolerance_) continue;
                        Vec3 left[2], right[2];
                        curve.curve->evaluateLeft(t, 1, left);
                        curve.curve->evaluate(t, 1, right);
                        if (t < curve.range.hi && dot(normalized(right[1]), h) > 0.99) known = true;
                        if (t > curve.range.lo && dot(normalized(left[1]), -h) > 0.99) known = true;
                    }
                if (known) continue;
                Node node;
                node.x = singular.x;
                node.p = singular.p;
                singularFrame(singular, h, node);
                node.singular = true;
                traceCurve(node, out);
            }
    }
}

bool Marcher::tangentNode(const Params &x, const Vec3 &reference, Node &node) const {
    Vec3 directions[2];
    if (singularBranches(x, directions) != -2) return false;
    Vec3 ea[4], eb[4];
    evaluate(x, ea, eb);
    node = Node();
    node.x = x;
    node.p = 0.5 * (ea[0] + eb[0]);
    node.t = dot(directions[0], reference) < 0.0 ? -directions[0] : directions[0];
    node.da = tangentParameters(ea[kU], ea[kV], node.t);
    node.db = tangentParameters(eb[kU], eb[kV], node.t);
    node.setIncoming();
    return true;
}

bool Marcher::traceTangentCurve(const Params &x, const Vec3 &direction, SurfaceIntersection &out) {
    Node start;
    if (!tangentNode(x, direction, start)) return false;
    const double tolerance = 100.0 * fitTolerance_;
    const double shortest = 1e-5 * scale_;
    // Cubica di Hermite tra due nodi contro la curva di tangenza vera.
    auto fits = [&](const Node &a, const Node &b) {
        const double h = distance(a.p, b.p);
        for (double s : {0.25, 0.5, 0.75}) {
            cancellationPoint();
            Vec3 derivative;
            const Vec3 point = hermite(a.p, a.t, b.p, b.tIn, h, s, &derivative);
            const Vec2 pa = hermite(Vec2(a.x[0], a.x[1]), a.da, Vec2(b.x[0], b.x[1]), b.daIn, h, s);
            const Vec2 pb = hermite(Vec2(a.x[2], a.x[3]), a.db, Vec2(b.x[2], b.x[3]), b.dbIn, h, s);
            Params y{pa[0], pa[1], pb[0], pb[1]};
            const Vec3 normal = normalized(derivative);
            if (!refineSingular(y, &point, &normal)) return false;
            if (distance(a_.point(y[0], y[1]), point) > tolerance || distance(a_.point(pa[0], pa[1]), point) > tolerance
                || distance(b_.point(pb[0], pb[1]), point) > tolerance)
                return false;
        }
        return true;
    };
    std::vector<Node> halves[2];
    bool closed = false;
    for (int side = 0; side < 2 && !closed; ++side) {
        cancellationPoint();
        Node current = side == 0 ? start : start.reversed();
        double h = h0_, travelled = 0.0;
        for (int guard = 0; guard < 20000; ++guard) {
            cancellationPoint();
            if (h < 1e-6 * scale_) break;  // il contatto finisce (o non si riesce a seguirlo)
            Params y = current.x;
            for (int i = 0; i < 2; ++i) {
                y[i] += h * current.da[i];
                y[i + 2] += h * current.db[i];
            }
            const Vec3 origin = current.p + h * current.t;
            Node next;
            if (!refineSingular(y, &origin, &current.t) || !tangentNode(y, current.t, next)) {
                h *= 0.5;
                continue;
            }
            // Ritorno all'inizio: curva chiusa.
            if (travelled > 2.0 * h && distance(next.p, start.p) <= 1.5 * h && dot(start.t, current.t) > 0.5 * (side == 0 ? 1.0 : -1.0)) {
                Node closing = side == 0 ? start : start.reversed();
                for (int i = 0; i < 4; ++i) {
                    const Surface &surface = i < 2 ? a_ : b_;
                    const bool periodic = i % 2 == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
                    if (!periodic) continue;
                    const double period = i % 2 == 0 ? surface.uPeriod() : surface.vPeriod();
                    closing.x[i] += period * std::round((current.x[i] - closing.x[i]) / period);
                }
                if (distance(closing.p, current.p) > shortest && fits(current, closing)) {
                    halves[side].push_back(closing);
                    closed = side == 0;
                    break;
                }
                if (distance(closing.p, current.p) <= shortest && !halves[side].empty()) {
                    halves[side].back() = closing;
                    closed = side == 0;
                    break;
                }
            }
            if (distance(next.p, current.p) > 1.5 * h || !fits(current, next)) {
                h *= 0.5;
                continue;
            }
            travelled += distance(next.p, current.p);
            halves[side].push_back(next);
            current = next;
            if (!inside(bounds_, current.p)) break;
            h = std::min(hMax_, 1.5 * h);
        }
    }
    std::vector<Node> nodes;
    for (auto it = halves[1].rbegin(); it != halves[1].rend(); ++it) nodes.push_back(it->reversed());
    nodes.push_back(start);
    nodes.insert(nodes.end(), halves[0].begin(), halves[0].end());
    if (nodes.size() < 2) return false;
    double length = 0.0;
    for (std::size_t i = 0; i + 1 < nodes.size(); ++i) length += distance(nodes[i].p, nodes[i + 1].p);
    if (length < 10.0 * shortest) return false;
    out.tangentCurves.push_back(assemble(nodes, closed));
    return true;
}

Node Marcher::singularNode(const Singular &singular, const Node &current) const {
    Node node;
    node.x = singular.x;
    for (int i = 0; i < 4; ++i) {  // periodi come il nodo di arrivo
        const Surface &surface = i < 2 ? a_ : b_;
        const bool periodic = i % 2 == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
        if (!periodic) continue;
        const double period = i % 2 == 0 ? surface.uPeriod() : surface.vPeriod();
        node.x[i] += period * std::round((current.x[i] - node.x[i]) / period);
    }
    node.p = singular.p;
    const Vec3 chord = normalized(singular.p - current.p);
    Vec3 w = std::fabs(dot(singular.directions[0], chord)) >= std::fabs(dot(singular.directions[1], chord)) ? singular.directions[0]
                                                                                                                : singular.directions[1];
    if (dot(w, chord) < 0.0) w = -w;
    singularFrame(singular, w, node);
    if (singular.apex)  // u del cono come il nodo di arrivo (a meno di periodi)
        for (int i = 0; i < 4; ++i) {
            cancellationPoint();
            const Surface &surface = i < 2 ? a_ : b_;
            const bool periodic = i % 2 == 0 ? surface.isUPeriodic() : surface.isVPeriodic();
            if (periodic) {
                const double period = i % 2 == 0 ? surface.uPeriod() : surface.vPeriod();
                node.x[i] += period * std::round((current.x[i] - node.x[i]) / period);
            }
        }
    node.singular = true;
    return node;
}

void Marcher::singularFrame(const Singular &singular, const Vec3 &w, Node &node) const {
    node.t = w;
    if (!singular.apex) {
        Vec3 ea[4], eb[4];
        evaluate(node.x, ea, eb);
        node.da = tangentParameters(ea[kU], ea[kV], w);
        node.db = tangentParameters(eb[kU], eb[kV], w);
        node.setIncoming();
        return;
    }
    // La generatrice piu' vicina a w: sul cono u fisso e v = distanza lungo
    // la generatrice (dv/ds = +-1); l'altra superficie e' regolare nel vertice.
    const int k = std::fabs(dot(singular.directions[0], w)) >= std::fabs(dot(singular.directions[1], w)) ? 0 : 1;
    node.x = singular.branch[k];
    const double along = dot(singular.directions[k], w) >= 0.0 ? 1.0 : -1.0;
    const Surface &cone = singular.coneSide == 0 ? a_ : b_, &other = singular.coneSide == 0 ? b_ : a_;
    const int o = singular.coneSide == 0 ? 2 : 0;
    Vec3 d[4];
    cone.evaluate(node.x[2 - o], node.x[3 - o], 1, d);
    const Vec2 onCone(0.0, along * (dot(d[Surface::derivativeIndex(0, 1, 1)], singular.directions[k]) >= 0.0 ? 1.0 : -1.0));
    Vec3 e[4];
    other.evaluate(node.x[o], node.x[o + 1], 1, e);
    const Vec2 onOther = tangentParameters(e[kU], e[kV], w);
    node.da = singular.coneSide == 0 ? onCone : onOther;
    node.db = singular.coneSide == 0 ? onOther : onCone;
    node.setIncoming();
}

void Marcher::registerApexes(SurfaceIntersection &out) {
    for (int side = 0; side < 2; ++side) {
        cancellationPoint();
        const Surface &surface = side == 0 ? a_ : b_, &other = side == 0 ? b_ : a_;
        if (surface.type() != SurfaceType::Cone) continue;
        const auto &cone = static_cast<const ConicalSurface &>(surface);
        const Vec3 apex = cone.apex();
        if (!inside(bounds_, apex) || !surfaceMayBeWithinTolerance(other, apex, tolerance_)) continue;
        const SurfaceProjection onOther = projectPoint(other, apex);
        if (onOther.distance > tolerance_) continue;
        Vec3 n;
        try {
            n = other.normal(onOther.u, onOther.v);
        } catch (const std::exception &) {
            continue;  // anche l'altra e' singolare li'
        }
        const Frame3 &f = cone.frame();
        const double sa = std::sin(cone.semiAngle()), ca = std::cos(cone.semiAngle());
        const double A = sa * dot(n, f.xDir()), B = sa * dot(n, f.yDir()), C = ca * dot(n, f.zDir());
        const double R = std::hypot(A, B);
        if (R <= std::fabs(C) * (1.0 + 1e-9)) {
            out.isolatedPoints.push_back(apex);  // l'altra superficie tocca il cono solo nel vertice
            continue;
        }
        const double phi = std::atan2(B, A), half = std::acos(std::max(-1.0, std::min(1.0, -C / R)));
        const double vApex = -cone.referenceRadius() / sa;
        Singular singular;
        singular.apex = true;
        singular.coneSide = side;
        singular.p = apex;
        for (int k = 0; k < 2; ++k) {
            cancellationPoint();
            const double u = phi + (k == 0 ? half : -half);
            singular.directions[k] = sa * (std::cos(u) * f.xDir() + std::sin(u) * f.yDir()) + ca * f.zDir();
            Params x;
            x[side == 0 ? 0 : 2] = u - kTwoPi * std::floor(u / kTwoPi);
            x[side == 0 ? 1 : 3] = vApex;
            x[side == 0 ? 2 : 0] = onOther.u;
            x[side == 0 ? 3 : 1] = onOther.v;
            singular.branch[k] = x;
        }
        singular.x = singular.branch[0];
        out.singularPoints.push_back(apex);
        singular_.push_back(singular);
    }
}

// Parametri in cui n.C(u) e' stazionaria.
void criticalParameters(const Curve<3> &curve, const Interval &range, const Vec3 &n, std::vector<double> &out) {
    switch (curve.type()) {
    case CurveType::Line:
        return;
    case CurveType::Circle:
    case CurveType::Ellipse: {
        Vec3 x, y;
        double rx, ry;
        if (curve.type() == CurveType::Circle) {
            const auto &c = static_cast<const Circle<3> &>(curve);
            x = c.xAxis(), y = c.yAxis(), rx = ry = c.radius();
        } else {
            const auto &e = static_cast<const Ellipse<3> &>(curve);
            x = e.xAxis(), y = e.yAxis(), rx = e.xRadius(), ry = e.yRadius();
        }
        // -rx sin t (n.x) + ry cos t (n.y) = 0
        const double base = std::atan2(ry * dot(n, y), rx * dot(n, x));
        for (double t = base + kPi * std::ceil((range.lo - base) / kPi - 1e-12); t <= range.hi + 1e-12; t += kPi)
            out.push_back(range.clamp(t));
        return;
    }
    case CurveType::BSpline: {
        const auto &spline = static_cast<const BSplineCurve<3> &>(curve);
        const auto segments = spline.cachedBezierSegments();
        for (const BSplineCurve<3> &segment : *segments) {
            cancellationPoint();
            const Interval dom = segment.domain();
            if (dom.hi < range.lo || dom.lo > range.hi) continue;
            std::vector<double> numerator, weights;
            double size = 0.0;
            for (int j = 0; j < segment.poleCount(); ++j) {
                numerator.push_back(segment.weight(j) * dot(n, segment.poles()[j]));
                weights.push_back(segment.weight(j));
                size = std::max(size, std::fabs(numerator.back()));
            }
            const BernsteinPolynomial a(numerator), w(weights);
            // (a / w)' = (a' w - a w') / w^2
            const BernsteinPolynomial derivative = spline.isRational() ? a.derivative() * w - a * w.derivative() : a.derivative();
            // Gli estremi dei tratti: nei nodi C0 (angoli della curva) n.C puo'
            // avere un estremo senza che la derivata si annulli; se n.C e'
            // costante sul tratto bastano loro.
            out.push_back(range.clamp(dom.lo));
            out.push_back(range.clamp(dom.hi));
            bool flat = true;
            for (double c : derivative.coefficients()) flat = flat && std::fabs(c) <= 1e-13 * std::max(size, 1.0);
            if (flat) continue;
            for (double s : derivative.roots()) {
                const double t = dom.lo + s * dom.length();
                if (range.contains(t)) out.push_back(t);
            }
        }
        return;
    }
    case CurveType::Trimmed:
        criticalParameters(*static_cast<const TrimmedCurve<3> &>(curve).basis(), range, n, out);
        return;
    default:
        throw std::domain_error("intersectSurfaces: curva base non gestita");
    }
}

// Punti in cui le generatrici critiche di `g` (e quelle agli estremi di un
// dominio non periodico) incontrano l'altra superficie.
void criticalSeeds(const GeneralizedCylinder &g, const Surface &other, const Vec3 &n, const Box &bounds, double tolerance,
                   std::vector<Vec3> &seeds) {
    std::vector<double> us;
    criticalParameters(*g.profile, g.domain, n, us);
    if (!g.periodic) {
        us.push_back(g.domain.lo);
        us.push_back(g.domain.hi);
    }
    for (double u : us) {
        cancellationPoint();
        const Vec3 origin = g.profile->point(u);
        bool grazing = false;
        for (double t : intersectLineSurface(origin, g.direction, other, grazing, tolerance)) {
            cancellationPoint();
            const Vec3 p = origin + t * g.direction;
            if (inside(bounds, p)) seeds.push_back(p);
        }
        if (grazing && other.type() == SurfaceType::Cylinder) {
            // Generatrice tangente al cilindro: il punto di contatto (tangenza
            // tra le superfici) va comunque segnalato.
            const auto &cylinder = static_cast<const CylindricalSurface &>(other);
            const Vec3 axis = cylinder.frame().zDir(), w = origin - cylinder.frame().origin();
            const Vec3 wp = w - dot(w, axis) * axis, dp = g.direction - dot(g.direction, axis) * axis;
            if (squaredNorm(dp) > 1e-18) {
                const Vec3 p = origin - (dot(wp, dp) / squaredNorm(dp)) * g.direction;
                if (inside(bounds, p)) seeds.push_back(p);
            }
        }
    }
}

// Direzioni parallele: rette per i punti comuni delle due sezioni.
SurfaceIntersection parallelCase(const GeneralizedCylinder &ga, const GeneralizedCylinder &gb, const Box &bounds, double tolerance) {
    SurfaceIntersection out;
    const Frame3 frame = normalFrame(ga.direction, ga.profile->point(ga.domain.lo));
    const PlanarImage ia = planarImage(*ga.profile, ga.domain, frame), ib = planarImage(*gb.profile, gb.domain, frame);
    if (!ia.curve || !ib.curve) throw std::domain_error("intersectSurfaces: sezione degenere");
    const CurveCurveIntersection hits = intersectCurves(*ia.curve, ia.range, *ib.curve, ib.range, tolerance);
    // Sezioni sovrapposte in parte: le superfici hanno una striscia in comune;
    // le rette agli estremi dei tratti comuni (dove le superfici si separano)
    // sono tagli, anche se li' le sezioni sono tangenti.
    out.coincident = hits.overlap;
    auto onB = [&](double s) { return ia.range.contains(s) && projectPoint(*ib.curve, ia.curve->point(s), ib.range).distance <= tolerance; };
    // Lato della curva B da cui sta il punto (distanza con segno).
    auto side = [&](const Vec2 &q) {
        const CurveProjection<2> projection = projectPoint(*ib.curve, q, ib.range);
        return cross(ib.curve->derivative(projection.parameter), q - projection.point);
    };
    for (const CurveCurvePoint &p : hits.points) {
        cancellationPoint();
        const Vec2 ta = ia.curve->derivative(p.s), tb = ib.curve->derivative(p.t);
        bool tangent = std::fabs(cross(normalized(ta), normalized(tb))) <= 1e-9;
        if (hits.overlap) {
            // A meta' strada (al piu') verso il punto vicino: una separazione
            // tangente e' ancora entro la tolleranza troppo vicino al punto.
            double delta = 1e-2 * ia.range.length();
            for (const CurveCurvePoint &q : hits.points)
                if (q.s != p.s) delta = std::min(delta, 0.5 * std::fabs(q.s - p.s));
            const bool before = onB(p.s - delta), after = onB(p.s + delta);
            if (before && after) continue;  // dentro il tratto comune
            if (before || after) tangent = false;
        }
        if (tangent) {
            // Tangenti ma attraversandosi (flesso): e' una retta di taglio.
            const double delta = 1e-5 * ia.range.length();
            if (p.s - delta >= ia.range.lo && p.s + delta <= ia.range.hi
                && side(ia.curve->point(p.s - delta)) * side(ia.curve->point(p.s + delta)) < 0.0)
                tangent = false;
        }
        IntersectionCurve line;
        line.curve = std::make_shared<Line<3>>(frame.toGlobal(Vec3(p.point.x(), p.point.y(), 0.0)), ga.direction);
        if (!clipLineToBox(frame.toGlobal(Vec3(p.point.x(), p.point.y(), 0.0)), ga.direction, bounds, line.range)) continue;
        (tangent ? out.tangentCurves : out.curves).push_back(line);
    }
    return out;
}

}

namespace {

// Finestra dei parametri della superficie che copre il box: un periodo nelle
// direzioni periodiche, il dominio in quelle limitate, altrimenti i valori
// dei parametri negli angoli del box (piano: coordinate; cono e cilindri
// generalizzati: v lineare lungo l'asse).
void parameterWindow(const Surface &surface, const Box &bounds, Interval &u, Interval &v) {
    u = surface.uDomain();
    v = surface.vDomain();
    if (surface.isUPeriodic()) u = {u.lo, u.lo + surface.uPeriod()};
    if (surface.isVPeriodic()) v = {v.lo, v.lo + surface.vPeriod()};
    if (u.isFinite() && v.isFinite()) return;
    std::vector<Vec3> corners;
    for (int i = 0; i < 8; ++i)
        corners.push_back(Vec3(i & 1 ? bounds.hi.x() : bounds.lo.x(), i & 2 ? bounds.hi.y() : bounds.lo.y(), i & 4 ? bounds.hi.z() : bounds.lo.z()));
    Interval pu{1e300, -1e300}, pv{1e300, -1e300};
    auto add = [](Interval &range, double value) {
        range.lo = std::min(range.lo, value);
        range.hi = std::max(range.hi, value);
    };
    for (const Vec3 &c : corners) {
        cancellationPoint();
        if (surface.type() == SurfaceType::Plane) {
            const Vec3 local = static_cast<const Plane &>(surface).frame().toLocal(c);
            add(pu, local.x());
            add(pv, local.y());
        } else if (surface.type() == SurfaceType::Cone) {
            const auto &cone = static_cast<const ConicalSurface &>(surface);
            add(pv, dot(c - cone.frame().origin(), cone.frame().zDir()) / std::cos(cone.semiAngle()));
        } else {
            GeneralizedCylinder g;
            if (!generalizedCylinder(surface, g)) throw std::domain_error("intersectSurfaces: superficie illimitata non gestita");
            add(pv, dot(c - g.profile->point(g.domain.lo), g.direction));
        }
    }
    const double margin = 1e-3 * std::max(1.0, bounds.diagonal());
    if (!u.isFinite()) u = {pu.lo - margin, pu.hi + margin};
    if (!v.isFinite()) v = {pv.lo - margin, pv.hi + margin};
}

// Semi per qualsiasi coppia di superfici: le pezze di Bezier delle forme
// NURBS esatte si dividono finche' i box dei poli si toccano e sono piccoli;
// da ogni coppia rimasta Newton (a norma minima, 3 equazioni e 4 incognite)
// sulle superfici vere cerca un punto comune. Ogni componente
// dell'intersezione nel box passa per coppie di pezze i cui box si toccano,
// quindi riceve un seme, tranne anse piu' piccole delle pezze finali.
void subdivisionSeeds(const Surface &a, const Surface &b, const Box &bounds, double tolerance, std::vector<Vec3> &seeds) {
    Interval ua, va, ub, vb;
    parameterWindow(a, bounds, ua, va);
    parameterWindow(b, bounds, ub, vb);
    // Le B-spline portano gia' una cache immutabile delle pezze esatte:
    // ricostruire l'intera griglia per ogni coppia di piccoli ritagli
    // ripeteva estrazioni e allocazioni del carrier del manico.
    // Per le parallele la base fornisce solo le celle UV. I limiti
    // includono lo spostamento normale e Newton valuta la parallela.
    const auto enclosure = [](const Surface &surface, const BSplineSurface &patch) {
        return surface.type() == SurfaceType::CapOffset
            ? static_cast<const CapOffsetSurface &>(surface).patchBounds(patch) : patchBox(patch);
    };
    const auto pieces = [](const Surface &surface, const Interval &u, const Interval &v) {
        if (surface.type() == SurfaceType::BSpline)
            return static_cast<const BSplineSurface &>(surface).cachedBezierPatches();
        if (surface.type() == SurfaceType::CapOffset)
            return static_cast<const CapOffsetSurface &>(surface).basis()->cachedBezierPatches();
        return toBSplineSurface(surface, u, v).cachedBezierPatches();
    };
    const auto ownerA = pieces(a, ua, va), ownerB = pieces(b, ub, vb);
    const auto &patchesA = *ownerA, &patchesB = *ownerB;
    const double scale = std::max(bounds.diagonal(), 1e-9);
    const double leafSize = 0.02 * scale;
    const Box area = bounds.padded(10.0 * tolerance);
    std::size_t visits = 0;
    ProjectionWorkspace projectionA(a), projectionB(b);
    auto newton = [&](const BSplineSurface &pa, const BSplineSurface &pb) {
        const Interval pua = pa.uDomain(), pva = pa.vDomain(), pub = pb.uDomain(), pvb = pb.vDomain();
        double x[4] = {0.5 * (pua.lo + pua.hi), 0.5 * (pva.lo + pva.hi),
                       0.5 * (pub.lo + pub.hi), 0.5 * (pvb.lo + pvb.hi)};
        // Sulle pezze NURBS i parametri sono quelli del carrier originale:
        // il centro e' gia' noto, non occorre invertirlo globalmente.
        if (a.type() != SurfaceType::BSpline && a.type() != SurfaceType::CapOffset) {
            const auto q = projectionA.project(pa.point(x[0], x[1])); x[0] = q.u; x[1] = q.v;
        }
        if (b.type() != SurfaceType::BSpline && b.type() != SurfaceType::CapOffset) {
            const auto q = projectionB.project(pb.point(x[2], x[3])); x[2] = q.u; x[3] = q.v;
        }
        for (int iteration = 0; iteration < 40; ++iteration) {
            cancellationPoint();
            Vec3 ea[4], eb[4];
            a.evaluate(x[0], x[1], 1, ea);
            b.evaluate(x[2], x[3], 1, eb);
            const Vec3 f = ea[0] - eb[0];
            if (norm(f) <= 1e-12 * scale) break;
            const Vec3 columns[4] = {ea[kU], ea[kV], -eb[kU], -eb[kV]};
            // Passo a norma minima: dx = -J^T (J J^T)^-1 f.
            double m[3][3] = {};
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j)
                    for (int k = 0; k < 4; ++k) m[i][j] += columns[k][i] * columns[k][j];
            const Vec3 r0(m[0][0], m[0][1], m[0][2]), r1(m[1][0], m[1][1], m[1][2]), r2(m[2][0], m[2][1], m[2][2]);
            const double det = dot(r0, cross(r1, r2));
            if (!(std::fabs(det) > 1e-300)) return;
            const Vec3 rhs = -f;
            const Vec3 y(dot(rhs, cross(r1, r2)) / det, dot(r0, cross(rhs, r2)) / det, dot(r0, cross(r1, rhs)) / det);
            for (int k = 0; k < 4; ++k) x[k] += dot(columns[k], y);
            // Parametri limitati ai domini non periodici.
            const Interval domains[4] = {a.uDomain(), a.vDomain(), b.uDomain(), b.vDomain()};
            const bool periodic[4] = {a.isUPeriodic(), a.isVPeriodic(), b.isUPeriodic(), b.isVPeriodic()};
            for (int k = 0; k < 4; ++k)
                if (!periodic[k]) x[k] = domains[k].clamp(x[k]);
        }
        const Vec3 p = a.point(x[0], x[1]), q = b.point(x[2], x[3]);
        if (distance(p, q) > 1e-9 * scale || !inside(area, p)) return;
        for (const Vec3 &known : seeds)
            if (distance(known, p) <= 1e-3 * leafSize) return;
        seeds.push_back(p);
    };
    // Il cilindro non puo' tagliare una pezza interamente interna al
    // cilindro o separata da un suo piano tangente. Il margine include
    // anche la soglia d'accettazione di Newton e il rumore di coordinate.
    const auto clearOfCylinder = [&](const Surface &analytic, const BSplineSurface &patch) {
        if (analytic.type() != SurfaceType::Cylinder) return false;
        const auto &c = static_cast<const CylindricalSurface &>(analytic);
        const auto &frame = c.frame();
        const Vec3 axis = frame.zDir();
        const auto radial = [&](const Vec3 &point) {
            const Vec3 delta = point - frame.origin();
            return delta - dot(delta, axis) * axis;
        };
        Vec3 direction = radial(patch.pole(0, 0));
        const double length = norm(direction);
        if (!(length > 0.)) return false;
        direction = direction / length;
        bool inside = true, outside = true;
        for (int i = 0; i < patch.uPoleCount(); ++i)
            for (int j = 0; j < patch.vPoleCount(); ++j) {
                const Vec3 point = patch.pole(i, j), r = radial(point);
                const double pad = 100. * tolerance + 1e-9 * scale
                    + 1e-12 * (norm(point) + norm(frame.origin()) + c.radius());
                inside = inside && norm(r) < c.radius() - pad;
                outside = outside && dot(direction, r) > c.radius() + pad;
                if (!inside && !outside) return false;
            }
        return true;
    };
    // Visita in profondità nello stesso ordine della versione ricorsiva.
    // Ogni sequenza di rami produceva una traccia di allocazione diversa
    // per ASan. Il registro delle tracce sopravvive alle pezze. Ora i
    // figli vivono fino al ritorno al loro livello, con stack costante.
    constexpr int maxDepth = 40;
    struct Pair { const BSplineSurface *first, *second; int depth; };
    std::vector<Pair> pending;
    std::vector<std::pair<BSplineSurface,BSplineSurface>> children;
    const auto search = [&](const BSplineSurface &rootA, const BSplineSurface &rootB) {
        // Un solo split per livello 0..maxDepth. I puntatori in pending
        // restano validi perché children non rialloca durante la visita.
        children.reserve(maxDepth+1);
        pending.push_back({&rootA,&rootB,0});
        while (!pending.empty()) {
            const auto [left,right,depth] = pending.back();
            pending.pop_back();
            while (children.size()>std::size_t(depth)) children.pop_back();
            const auto &pa=*left, &pb=*right;
            cancellationPoint();
            const Box boxA = enclosure(a,pa), boxB = enclosure(b,pb);
            if (!boxA.padded(tolerance).overlaps(boxB) || !boxA.overlaps(area) || !boxB.overlaps(area)) continue;
            if ((b.type() == SurfaceType::BSpline && clearOfCylinder(a, pb))
                || (a.type() == SurfaceType::BSpline && clearOfCylinder(b, pa))) continue;
            // Conta i nodi candidati anche ai livelli interni: i figli
            // disgiunti non richiedono alcuna ricerca o suddivisione.
            if (++visits > 400000) throw std::domain_error("intersectSurfaces: suddivisione per i semi troppo profonda");
            const double da = boxA.diagonal(), db = boxB.diagonal();
            if ((da <= leafSize && db <= leafSize) || depth > maxDepth) {
                newton(pa, pb);
                continue;
            }
            const bool splitA = da >= db;
            const BSplineSurface &patch = splitA ? pa : pb;
            const double uLength = distance(patch.pole(patch.uPoleCount() - 1, 0), patch.pole(0, 0))
                                 + distance(patch.pole(patch.uPoleCount() - 1, patch.vPoleCount() - 1), patch.pole(0, patch.vPoleCount() - 1));
            const double vLength = distance(patch.pole(0, patch.vPoleCount() - 1), patch.pole(0, 0))
                                 + distance(patch.pole(patch.uPoleCount() - 1, patch.vPoleCount() - 1), patch.pole(patch.uPoleCount() - 1, 0));
            children.push_back(splitPatch(patch,uLength>=vLength));
            const auto &[first,second] = children.back();
            if (splitA) {
                pending.push_back({&second,&pb,depth+1});
                pending.push_back({&first,&pb,depth+1});
            } else {
                pending.push_back({&pa,&second,depth+1});
                pending.push_back({&pa,&first,depth+1});
            }
        }
        children.clear();
    };
    // Il budget ricorsivo riguarda coppie candidate, non il prodotto
    // cartesiano delle griglie NURBS. I box dei poli sono conservativi:
    // scartare qui le coppie gia' disgiunte non elimina intersezioni.
    // Il budget dei candidati e il limite di profondita' restano invariati.
    std::vector<Box> boxesB;
    for (const BSplineSurface &pb : patchesB) boxesB.push_back(enclosure(b,pb));
    for (const BSplineSurface &pa : patchesA) {
        cancellationPoint();
        const Box boxA = enclosure(a,pa);
        if (!boxA.overlaps(area)) continue;
        const Box paddedA = boxA.padded(tolerance);
        for (std::size_t j = 0; j < patchesB.size(); ++j) {
            cancellationPoint();
            if (boxesB[j].overlaps(area) && paddedA.overlaps(boxesB[j]))
                search(pa, patchesB[j]);
        }
    }
}

}

namespace {

// --- Superfici di rivoluzione coassiali --------------------------------------
// Cilindri, coni, sfere, tori e rivoluzioni con il meridiano in un piano per
// l'asse, attorno allo stesso asse: l'intersezione sono i cerchi dei punti
// comuni dei due profili nel semipiano (rho, z), esatti; i tratti di profilo
// in comune sono strisce comuni alle due superfici.

struct RotationalAxis {
    Vec3 point, direction;
    bool free = false;  // sfera: ogni retta per il centro
};

bool rotationalAxis(const Surface &surface, RotationalAxis &axis) {
    switch (surface.type()) {
    case SurfaceType::Cylinder: {
        const Frame3 &f = static_cast<const CylindricalSurface &>(surface).frame();
        axis = {f.origin(), f.zDir(), false};
        return true;
    }
    case SurfaceType::Cone: {
        const Frame3 &f = static_cast<const ConicalSurface &>(surface).frame();
        axis = {f.origin(), f.zDir(), false};
        return true;
    }
    case SurfaceType::Torus: {
        const Frame3 &f = static_cast<const ToroidalSurface &>(surface).frame();
        axis = {f.origin(), f.zDir(), false};
        return true;
    }
    case SurfaceType::Sphere: {
        const Frame3 &f = static_cast<const SphericalSurface &>(surface).frame();
        axis = {f.origin(), f.zDir(), true};
        return true;
    }
    case SurfaceType::Revolution: {
        const auto &r = static_cast<const RevolutionSurface &>(surface);
        axis = {r.axisPoint(), r.axisDirection(), false};
        return true;
    }
    default:
        return false;
    }
}

struct Profile2 {
    CurvePtr<2> curve;
    Interval range;
};

// Profili della superficie nel semipiano (rho >= 0, z) dell'asse (O, d), limitati al box.
bool rotationalProfiles(const Surface &surface, const Vec3 &origin, const Vec3 &d, const Box &bounds, double tolerance,
                        std::vector<Profile2> &out) {
    double zLo = 1e300, zHi = -1e300;
    for (int i = 0; i < 8; ++i) {
        cancellationPoint();
        const Vec3 c(i & 1 ? bounds.hi.x() : bounds.lo.x(), i & 2 ? bounds.hi.y() : bounds.lo.y(), i & 4 ? bounds.hi.z() : bounds.lo.z());
        zLo = std::min(zLo, dot(c - origin, d));
        zHi = std::max(zHi, dot(c - origin, d));
    }
    switch (surface.type()) {
    case SurfaceType::Cylinder: {
        const auto &c = static_cast<const CylindricalSurface &>(surface);
        const double s = dot(c.frame().zDir(), d) > 0.0 ? 1.0 : -1.0, z0 = dot(c.frame().origin() - origin, d);
        // v -> z = z0 + s v
        const double v0 = (zLo - z0) * s, v1 = (zHi - z0) * s;
        out.push_back({std::make_shared<Line<2>>(Vec2(c.radius(), z0), Vec2(0.0, s)), {std::min(v0, v1), std::max(v0, v1)}});
        return true;
    }
    case SurfaceType::Cone: {
        const auto &c = static_cast<const ConicalSurface &>(surface);
        const double s = dot(c.frame().zDir(), d) > 0.0 ? 1.0 : -1.0, z0 = dot(c.frame().origin() - origin, d);
        const double sa = std::sin(c.semiAngle()), ca = std::cos(c.semiAngle()), r = c.referenceRadius();
        const double vApex = -r / sa;
        const double v0 = (zLo - z0) * s / ca, v1 = (zHi - z0) * s / ca;
        const Interval all{std::min(v0, v1), std::max(v0, v1)};
        // Due falde: la retta del profilo e la sua immagine riflessa (rho < 0 -> -rho).
        for (double mirror : {1.0, -1.0}) {
            cancellationPoint();
            auto line = std::make_shared<Line<2>>(Vec2(mirror * r, z0), Vec2(mirror * sa, s * ca));
            // rho = mirror (r + v sa) >= 0
            Interval range = all;
            if (mirror * sa > 0.0) range.lo = std::max(range.lo, vApex);
            else range.hi = std::min(range.hi, vApex);
            if (range.hi > range.lo) out.push_back({line, range});
        }
        return true;
    }
    case SurfaceType::Sphere: {
        const auto &c = static_cast<const SphericalSurface &>(surface);
        const double zc = dot(c.frame().origin() - origin, d);
        out.push_back({std::make_shared<Circle<2>>(Vec2(0.0, zc), Vec2(1.0, 0.0), Vec2(0.0, 1.0), c.radius()), {-kHalfPi, kHalfPi}});
        return true;
    }
    case SurfaceType::Torus: {
        const auto &c = static_cast<const ToroidalSurface &>(surface);
        const double zc = dot(c.frame().origin() - origin, d);
        out.push_back({std::make_shared<Circle<2>>(Vec2(c.majorRadius(), zc), Vec2(1.0, 0.0), Vec2(0.0, 1.0), c.minorRadius()), {0.0, kTwoPi}});
        return true;
    }
    case SurfaceType::Revolution: {
        const auto &r = static_cast<const RevolutionSurface &>(surface);
        const Curve<3> &meridian = *r.meridian();
        const Interval domain = r.vDomain();
        if (!domain.isFinite()) return false;
        // Piano del meridiano: deve contenere l'asse.
        Vec3 radial;
        for (double f : {0.5, 0.3, 0.7, 0.1, 0.9}) {
            cancellationPoint();
            const Vec3 w = meridian.point(domain.lo + f * domain.length()) - origin;
            radial = w - dot(w, d) * d;
            if (norm(radial) > 1e-9) break;
        }
        if (!(norm(radial) > 1e-9)) return false;
        radial = normalized(radial);
        const Vec3 normal = cross(radial, d);
        for (int k = 0; k <= 16; ++k) {
            cancellationPoint();
            const Vec3 w = meridian.point(domain.lo + domain.length() * k / 16.0) - origin;
            if (std::fabs(dot(w, normal)) > tolerance || dot(w, radial) < -tolerance) return false;
        }
        const PlanarImage image = planarImage(meridian, domain, Frame3(origin, normal, radial));
        if (!image.curve) return false;
        out.push_back({image.curve, image.range});
        return true;
    }
    default:
        return false;
    }
}

bool coaxialPair(const Surface &a, const Surface &b, double tolerance, Vec3 &origin, Vec3 &direction) {
    RotationalAxis aa, ab;
    if (!rotationalAxis(a, aa) || !rotationalAxis(b, ab)) return false;
    if (aa.free && ab.free) {
        // Due sfere: la retta dei centri (centri coincidenti: nessuna curva da qui).
        if (distance(aa.point, ab.point) <= tolerance) return false;
        origin = aa.point;
        direction = normalized(ab.point - aa.point);
        return true;
    }
    const RotationalAxis &fixed = aa.free ? ab : aa, &other = aa.free ? aa : ab;
    auto offAxis = [&](const Vec3 &p) {
        const Vec3 w = p - fixed.point;
        return norm(w - dot(w, fixed.direction) * fixed.direction);
    };
    if (offAxis(other.point) > tolerance) return false;
    if (!other.free && norm(cross(fixed.direction, other.direction)) > 1e-12) return false;
    origin = fixed.point;
    direction = fixed.direction;
    return true;
}

SurfaceIntersection rotationalCase(const Surface &a, const Surface &b, const Vec3 &origin, const Vec3 &d, const Box &bounds,
                                   double tolerance, bool &handled) {
    SurfaceIntersection out;
    std::vector<Profile2> pa, pb;
    handled = rotationalProfiles(a, origin, d, bounds, tolerance, pa) && rotationalProfiles(b, origin, d, bounds, tolerance, pb);
    if (!handled) return out;
    const Frame3 frame = normalFrame(d, origin);
    std::vector<Vec2> done;
    for (const Profile2 &ca : pa)
        for (const Profile2 &cb : pb) {
            cancellationPoint();
            const CurveCurveIntersection hits = intersectCurves(*ca.curve, ca.range, *cb.curve, cb.range, tolerance);
            if (hits.overlap) out.coincident = true;
            auto onB = [&](double s) { return ca.range.contains(s) && projectPoint(*cb.curve, ca.curve->point(s), cb.range).distance <= tolerance; };
            auto side = [&](const Vec2 &q) {
                const CurveProjection<2> projection = projectPoint(*cb.curve, q, cb.range);
                return cross(cb.curve->derivative(projection.parameter), q - projection.point);
            };
            for (const CurveCurvePoint &p : hits.points) {
                const double rho = p.point.x(), z = p.point.y();
                if (rho <= tolerance) continue;  // sull'asse: un punto (polo, vertice), non un cerchio
                bool duplicate = false;
                for (const Vec2 &q : done) duplicate = duplicate || distance(q, p.point) <= tolerance;
                if (duplicate) continue;
                const Vec2 ta = ca.curve->derivative(p.s), tb = cb.curve->derivative(p.t);
                bool tangent = std::fabs(cross(normalized(ta), normalized(tb))) <= 1e-9;
                double delta = 1e-2 * ca.range.length();
                for (const CurveCurvePoint &q : hits.points)
                    if (q.s != p.s) delta = std::min(delta, 0.5 * std::fabs(q.s - p.s));
                if (hits.overlap) {
                    const bool before = onB(p.s - delta), after = onB(p.s + delta);
                    if (before && after) continue;
                    if (before || after) tangent = false;  // estremo di una striscia comune: taglio
                }
                if (tangent && p.s - delta >= ca.range.lo && p.s + delta <= ca.range.hi
                    && side(ca.curve->point(p.s - delta)) * side(ca.curve->point(p.s + delta)) < 0.0)
                    tangent = false;  // tangenti ma attraversandosi (flesso)
                done.push_back(p.point);
                IntersectionCurve circle;
                circle.curve = std::make_shared<Circle<3>>(origin + z * d, frame.xDir(), frame.yDir(), rho);
                circle.range = {0.0, kTwoPi};
                circle.closed = true;
                (tangent ? out.tangentCurves : out.curves).push_back(circle);
            }
        }
    return out;
}

}

// Ogni pezza razionale a pesi positivi sta nell'inviluppo convesso dei
// propri poli. Un asse qualsiasi che separa i due inviluppi prova quindi
// la disgiunzione: le normali delle corde scelgono solo gli assi da provare.
static bool separatedBezierHulls(const BSplineSurface &a, const BSplineSurface &b, double tolerance) {
    const auto separates = [&](Vec3 axis) {
        const double length = norm(axis);
        if (!(length > 0.0) || !std::isfinite(length)) return false;
        axis /= length;
        const Vec3 origin = a.pole(0, 0);
        double minA = 1e300, maxA = -1e300, minB = 1e300, maxB = -1e300, magnitude = 1.0;
        const auto project = [&](const BSplineSurface &patch, double &lo, double &hi) {
            for (int i = 0; i < patch.uPoleCount(); ++i)
                for (int j = 0; j < patch.vPoleCount(); ++j) {
                    const Vec3 p = patch.pole(i, j);
                    const double value = dot(p - origin, axis);
                    lo = std::min(lo, value);
                    hi = std::max(hi, value);
                    magnitude = std::max(magnitude, norm(p));
                }
        };
        project(a, minA, maxA);
        project(b, minB, maxB);
        // I casi entro il margine di arrotondamento restano candidati.
        const double margin = tolerance + 512.0 * kMachineEpsilon * magnitude;
        return minB - maxA > margin || minA - maxB > margin;
    };
    const auto normal = [](const BSplineSurface &patch) {
        return cross(patch.pole(patch.uPoleCount() - 1, 0) - patch.pole(0, 0),
                     patch.pole(0, patch.vPoleCount() - 1) - patch.pole(0, 0));
    };
    return separates(normal(a)) || separates(normal(b));
}

// Filtro conservativo prima di coincidenza/semi: confronta le gerarchie
// esatte, suddividendo anche una foglia grande prima di visitare tutte le
// foglie piccole dell'altro operando. Una coppia incerta o un budget finito
// restituisce false e lascia intatto il percorso ordinario di intersezione.
static bool disjointSplineCarriers(const Surface &a, const Surface &b, const Box &bounds, double tolerance) {
    if (a.type() != SurfaceType::BSpline || b.type() != SurfaceType::BSpline) return false;
    const auto &splineA = static_cast<const BSplineSurface &>(a), &splineB = static_cast<const BSplineSurface &>(b);
    const auto patchesA = splineA.cachedBezierPatches(), patchesB = splineB.cachedBezierPatches();
    const auto treeA = splineA.cachedPatchTree(), treeB = splineB.cachedPatchTree();
    if (treeA->nodes.empty() || treeB->nodes.empty()) return false;
    const Box area = bounds.padded(10.0 * tolerance);
    struct Node {
        const BSplineSurface *patch = nullptr;
        int index = 0, depth = 0;
    };
    std::size_t visits = 0;
    std::function<bool(Node, Node)> search = [&](Node n, Node m) {
        cancellationPoint();
        const auto &treeNodeA = treeA->nodes[std::size_t(n.index)], &treeNodeB = treeB->nodes[std::size_t(m.index)];
        if (!n.patch && treeNodeA.leaf >= 0) n.patch = &(*patchesA)[std::size_t(treeNodeA.leaf)];
        if (!m.patch && treeNodeB.leaf >= 0) m.patch = &(*patchesB)[std::size_t(treeNodeB.leaf)];
        const Box boxA = n.patch ? patchBox(*n.patch) : Box{treeNodeA.lo, treeNodeA.hi};
        const Box boxB = m.patch ? patchBox(*m.patch) : Box{treeNodeB.lo, treeNodeB.hi};
        if (!boxA.padded(tolerance).overlaps(boxB) || !boxA.overlaps(area) || !boxB.overlaps(area)) return true;
        if (n.patch && m.patch && separatedBezierHulls(*n.patch, *m.patch, tolerance)) return true;
        if (++visits > 400000) return false;
        const bool canSplitA = !n.patch || n.depth < 12, canSplitB = !m.patch || m.depth < 12;
        if (!canSplitA && !canSplitB) return false;
        const bool splitA = canSplitA && (!canSplitB || boxA.diagonal() >= boxB.diagonal());
        const Node self = splitA ? n : m;
        if (!self.patch) {
            const auto &tree = splitA ? *treeA : *treeB;
            const auto &node = tree.nodes[std::size_t(self.index)];
            const Node first{nullptr, node.first, 0}, second{nullptr, node.second, 0};
            return splitA ? search(first, m) && search(second, m) : search(n, first) && search(n, second);
        }
        const BSplineSurface &patch = *self.patch;
        const double uLength = distance(patch.pole(patch.uPoleCount() - 1, 0), patch.pole(0, 0))
                             + distance(patch.pole(patch.uPoleCount() - 1, patch.vPoleCount() - 1), patch.pole(0, patch.vPoleCount() - 1));
        const double vLength = distance(patch.pole(0, patch.vPoleCount() - 1), patch.pole(0, 0))
                             + distance(patch.pole(patch.uPoleCount() - 1, patch.vPoleCount() - 1), patch.pole(patch.uPoleCount() - 1, 0));
        const auto children = splitPatch(patch, uLength >= vLength);
        const Node first{&children.first, self.index, self.depth + 1}, second{&children.second, self.index, self.depth + 1};
        return splitA ? search(first, m) && search(second, m) : search(n, first) && search(n, second);
    };
    return search({}, {});
}

// Superfici B-spline che coincidono in parte con l'altra superficie (la
// stessa geometria su una zona comune: una pezza ricavata dall'altra, con un
// altro dominio o un'altra parametrizzazione, o due B-spline con alcune
// pezze in comune). Due tratti polinomiali che coincidono su un aperto
// coincidono su tutta la pezza: la zona comune e' fatta di pezze intere di
// una delle due superfici, delimitate da linee di nodo (dove l'una cambia
// polinomio e si separa dall'altra) o dai bordi dei domini (li' ci sono gli
// edge delle facce). Si classificano le pezze di ciascuna B-spline (sopra
// l'altra superficie in tutti i campioni, in nessuno, in parte) e le linee di
// nodo tra una pezza sopra e una fuori sono i tagli (isoparametriche esatte).
// Vero se una parte coincide.
static bool splineCoincidence(const Surface &a, const Surface &b, const Box &bounds, double tolerance, SurfaceIntersection &out) {
    // La coincidenza richiede almeno un blocco 2 x 2 nella griglia
    // 5 x 5 di una pezza vicina. Ogni blocco contiene uno dei quattro
    // campioni con entrambi gli indici dispari. Prima delle proiezioni
    // escludi solo per distanza o trasversalità su tutti i rami.
    if (a.type() == SurfaceType::BSpline && b.type() == SurfaceType::BSpline) {
        const auto possible = [&](const BSplineSurface &self, const BSplineSurface &other) {
            const auto tree = self.cachedPatchTree();
            const auto patches = self.cachedBezierPatches();
            if (tree->nodes.empty()) return true;
            PatchNormals normals;
            const double factor = 512 * kMachineEpsilon * (self.uDegree()+1) * (self.vDegree()+1);
            const auto visit = [&](const auto &recurse, int index) -> bool {
                cancellationPoint();
                const auto &node = tree->nodes[std::size_t(index)];
                const double margin = factor * std::max({1., norm(node.lo), norm(node.hi)});
                if (!Box{node.lo, node.hi}.padded(tolerance + margin).overlaps(bounds)) return false;
                if (node.leaf < 0) return recurse(recurse, node.first) || recurse(recurse, node.second);
                const auto &patch = (*patches)[std::size_t(node.leaf)];
                const Interval us = patch.uDomain(), vs = patch.vDomain();
                for (int i : {1, 3}) for (int j : {1, 3}) {
                    const double u = us.lo + (.1 + .2 * i) * us.length();
                    const double v = vs.lo + (.1 + .2 * j) * vs.length();
                    const Vec3 point = self.point(u, v);
                    if (!surfaceMayBeWithinTolerance(other, point, tolerance)) continue;
                    Vec3 direction;
                    try { direction = self.normal(u, v); }
                    catch (const std::exception &) { return true; }
                    if (!normals.allNear(other, point, tolerance, [&](const NormalCap &cap) {
                        return norm(cross(direction, cap.axis)) > cap.radius + .01;
                    })) return true;
                }
                return false;
            };
            return visit(visit, 0);
        };
        const auto &x = static_cast<const BSplineSurface &>(a), &y = static_cast<const BSplineSurface &>(b);
        if (!possible(x,y) && !possible(y,x)) return false;
    }
    enum class Cover { On, Off, Mixed };
    // Sopra l'altra e con la stessa normale (una curva di tangenza non basta:
    // serve un blocco 2 x 2 di campioni, che nessuna curva contiene).
    auto coincidentAt = [&](const Surface &self, const Surface &other, double u, double v, const Vec3 &p, Vec2 *hint) {
        // Un box Bezier separato e' un certificato negativo; un punto
        // verificato sul carrier e' un certificato positivo di distanza.
        if(!surfaceMayBeWithinTolerance(other,p,tolerance))return false;
        Vec2 uv=hint?*hint:Vec2(NAN,NAN);
        if(!surfaceWithinTolerance(other,p,tolerance,&uv))return false;
        if(hint)*hint=uv;
        try {
            if(norm(cross(self.normal(u,v),normalAt(other,uv.x(),uv.y())))<=1e-6)return true;
            // Un testimone su un ramo diverso non esclude quello piu'
            // vicino: nei casi ambigui resta il proiettore originale.
            const auto q=projectPoint(other,p);
            return q.distance<=tolerance&&norm(cross(self.normal(u,v),normalAt(other,q.u,q.v)))<=1e-6;
        } catch (const std::exception &) {return false;}
    };
    bool any = false;
    std::vector<IntersectionCurve> cuts;
    std::vector<std::function<void()>> buildCuts;
    for (int side = 0; side < 2; ++side) {
        cancellationPoint();
        const Surface &self = side == 0 ? a : b, &other = side == 0 ? b : a;
        if (self.type() != SurfaceType::BSpline) continue;
        const std::vector<double> us = self.uBreakpoints(self.uDomain()), vs = self.vBreakpoints(self.vDomain());
        const std::size_t nu = us.size() - 1, nv = vs.size() - 1;
        std::vector<Cover> cover(nu * nv, Cover::Off);
        std::vector<bool> near(nu * nv, false);
        // Campioni 5 x 5 di ogni pezza (valutazioni: costano poco rispetto alle
        // proiezioni sull'altra superficie) e pezze vicine al box della ricerca.
        const auto sampleAt = [&](std::size_t i, std::size_t j, int iu, int iv, double &u, double &v) {
            u = us[i] + (0.1 + 0.2 * iu) * (us[i + 1] - us[i]);
            v = vs[j] + (0.1 + 0.2 * iv) * (vs[j + 1] - vs[j]);
            return self.point(u, v);
        };
        std::vector<Box> boxes(nu * nv);
        const auto &spline=static_cast<const BSplineSurface &>(self);
        const auto tree=spline.cachedPatchTree();
        const auto patches=spline.cachedBezierPatches();
        if(patches->size()!=nu*nv)throw std::logic_error("splineCoincidence: griglia Bezier incoerente");
        // Visita soltanto i rami che possono incontrare il box richiesto.
        // I box dei poli racchiudono l'intera pezza, anche fra i campioni.
        std::vector<int> pending;if(!tree->nodes.empty())pending.push_back(0);
        const double factor=512*kMachineEpsilon*(spline.uDegree()+1)*(spline.vDegree()+1);
        while(!pending.empty()) {
            cancellationPoint();const auto &node=tree->nodes[std::size_t(pending.back())];pending.pop_back();
            const Box box{node.lo,node.hi};double magnitude=1.;
            for(int axis=0;axis<3;++axis)magnitude=std::max({magnitude,std::fabs(node.lo[axis]),std::fabs(node.hi[axis])});
            if(!box.padded(tolerance+factor*magnitude).overlaps(bounds))continue;
            if(node.leaf>=0){near[std::size_t(node.leaf)]=true;boxes[std::size_t(node.leaf)]=box;}
            else {pending.push_back(node.first);pending.push_back(node.second);}
        }
        // Si classificano solo le pezze vicine e le loro adiacenti: le altre
        // non entrano ne' in `any` ne' nei tagli (che stanno tra pezze vicine).
        const auto relevant = [&](std::size_t i, std::size_t j) {
            if (near[i * nv + j]) return true;
            return (i > 0 && near[(i - 1) * nv + j]) || (i + 1 < nu && near[(i + 1) * nv + j]) || (j > 0 && near[i * nv + j - 1])
                || (j + 1 < nv && near[i * nv + j + 1]);
        };
        for (std::size_t i = 0; i < nu; ++i)
            for (std::size_t j = 0; j < nv; ++j) {
                if (!relevant(i, j)) continue;
                if(boxes[i*nv+j].isEmpty())boxes[i*nv+j]=patchBox((*patches)[i*nv+j]);
                const Box &box = boxes[i * nv + j];
                Vec2 hint(NAN,NAN);
                // Scarto con una proiezione: se il centro della pezza dista
                // dall'altra superficie piu' della tolleranza e della diagonale,
                // nessun campione vi sta sopra.
                {
                    double u, v;
                    const Vec3 center = sampleAt(i, j, 2, 2, u, v);
                    if (!surfaceMayBeWithinTolerance(other,center,tolerance+box.diagonal()) ||
                        !surfaceWithinTolerance(other,center,tolerance+box.diagonal(),&hint)) continue;  // Cover::Off
                }
                int on = 0, total = 0;
                bool grid[5][5];
                for (int iu = 0; iu < 5; ++iu)
                    for (int iv = 0; iv < 5; ++iv) {
                        double u, v;
                        const Vec3 p = sampleAt(i, j, iu, iv, u, v);
                        grid[iu][iv] = coincidentAt(self, other, u, v, p, &hint);
                        on += grid[iu][iv];
                        ++total;
                    }
                bool block = false;
                for (int iu = 0; iu < 4; ++iu)
                    for (int iv = 0; iv < 4; ++iv) block = block || (grid[iu][iv] && grid[iu + 1][iv] && grid[iu][iv + 1] && grid[iu + 1][iv + 1]);
                cover[i * nv + j] = on == total ? Cover::On : (on == 0 ? Cover::Off : Cover::Mixed);
                any = any || (near[i * nv + j] && block);
            }
        // I tagli servono soltanto se almeno un lato ha dimostrato una
        // zona comune di area. Nei soli contatti tangenti erano calcolati
        // con molte proiezioni globali e poi scartati integralmente.
        buildCuts.emplace_back([&,selfPointer=&self,otherPointer=&other,us,vs,cover=std::move(cover),near=std::move(near),nu,nv] {
            const Surface &self=*selfPointer,&other=*otherPointer;
            // Linee di nodo tra due pezze: i tratti che stanno sull'altra
            // superficie (estremi esatti) e dove da una parte le superfici
            // coincidono e dall'altra no sono tagli.
            auto addCuts = [&](bool isU, double value, double lo, double hi, double before, double after) {
                const CurvePtr<3> line = isU ? self.uIso(value) : self.vIso(value);
                if (!line) return;
                Vec2 hint(NAN,NAN);
                for (const Interval &piece : curveOnSurface(*line, {lo, hi}, other, tolerance)) {
                    if (!(piece.length() > 1e-9 * (hi - lo))) continue;
                    const double t = 0.5 * (piece.lo + piece.hi);
                    auto sideOn = [&](double across) {
                        const double u = isU ? across : t, v = isU ? t : across;
                        return coincidentAt(self, other, u, v, self.point(u, v), &hint);
                    };
                    if (sideOn(before) == sideOn(after)) continue;
                    IntersectionCurve cut;
                    cut.curve = line;
                    cut.range = piece;
                    cuts.push_back(cut);
                }
            };
            for (std::size_t i = 0; i < nu; ++i)
                for (std::size_t j = 0; j < nv; ++j) {
                    const std::size_t c = i * nv + j;
                    auto candidate = [&](std::size_t d) {
                        return (near[c] || near[d]) && cover[c] != cover[d] ? true : (near[c] || near[d]) && cover[c] == Cover::Mixed;
                    };
                    if (i + 1 < nu && candidate((i + 1) * nv + j))
                        addCuts(true, us[i + 1], vs[j], vs[j + 1], us[i + 1] - 0.05 * (us[i + 1] - us[i]), us[i + 1] + 0.05 * (us[i + 2] - us[i + 1]));
                    if (j + 1 < nv && candidate(i * nv + j + 1))
                        addCuts(false, vs[j + 1], us[i], us[i + 1], vs[j + 1] - 0.05 * (vs[j + 1] - vs[j]), vs[j + 1] + 0.05 * (vs[j + 2] - vs[j + 1]));
                }
        });
    }
    if (!any) return false;
    for(const auto &build:buildCuts)build();
    out.coincident = true;
    // Tagli uguali visti dalle due superfici (la stessa linea di nodo): uno solo.
    for (const IntersectionCurve &cut : cuts) {
        cancellationPoint();
        bool duplicate = false;
        for (const IntersectionCurve &kept : out.curves)
            duplicate = duplicate || (projectPoint(*kept.curve, cut.curve->point(cut.range.lo + 0.5 * cut.range.length()), kept.range).distance <= tolerance
                                      && projectPoint(*kept.curve, cut.curve->point(cut.range.lo), kept.range).distance <= tolerance
                                      && projectPoint(*kept.curve, cut.curve->point(cut.range.hi), kept.range).distance <= tolerance);
        if (!duplicate) out.curves.push_back(cut);
    }
    return true;
}

// Seme sulla zona in cui le superfici coincidono (o sul suo bordo): le
// normali vi sono parallele, mentre una curva trasversale le ha distinte.
static bool inCoincidentZone(const Surface &a, const Surface &b, const Vec3 &p) {
    const SurfaceProjection pa = projectPoint(a, p), pb = projectPoint(b, p);
    try {
        return norm(cross(normalAt(a, pa.u, pa.v), normalAt(b, pb.u, pb.v))) <= 1e-6;
    } catch (const std::exception &) {
        return true;
    }
}

// I punti di tangenza raggiunti dai rami completati non sono piu' irrisolti:
// sono vertici delle curve (singularPoints).
static void dropResolved(SurfaceIntersection &out, const std::vector<Vec3> &resolved, double tolerance) {
    auto near = [&](const Vec3 &p) {
        for (const Vec3 &q : resolved)
            if (distance(p, q) <= 100.0 * tolerance) return true;
        return false;
    };
    out.tangentPoints.erase(std::remove_if(out.tangentPoints.begin(), out.tangentPoints.end(), near), out.tangentPoints.end());
}

SurfaceIntersection intersectSurfaces(const Surface &a, const Surface &b, const Box &bounds, const std::vector<Vec3> &seeds,
                                      const SurfaceIntersectionOptions &options) {
    if (disjointSplineCarriers(a, b, bounds, options.tolerance)) return {};
    Vec3 axisPoint, axisDirection;
    if (coaxialPair(a, b, options.tolerance, axisPoint, axisDirection)) {
        bool handled = false;
        SurfaceIntersection out = rotationalCase(a, b, axisPoint, axisDirection, bounds, options.tolerance, handled);
        if (handled) return out;
    }
    if (a.type() == SurfaceType::BSpline || b.type() == SurfaceType::BSpline) {
        SurfaceIntersection out;
        if (splineCoincidence(a, b, bounds, options.tolerance, out)) {
            // Zona comune: la suddivisione non finirebbe; restano le curve
            // trasversali fuori dalla zona che partono dagli edge.
            Marcher marcher(a, b, bounds, options);
            for (const Vec3 &p : seeds)
                if (inside(bounds, p) && !inCoincidentZone(a, b, p)) {
                    bool onCut = false;
                    for (const IntersectionCurve &cut : out.curves)
                        onCut = onCut || projectPoint(*cut.curve, p, cut.range).distance <= 10.0 * options.tolerance;
                    if (!onCut) marcher.traceFrom(p, out);
                }
            return out;
        }
    }
    GeneralizedCylinder ga, gb;
    if (!generalizedCylinder(a, ga) || !generalizedCylinder(b, gb)) {
        // Coppia qualsiasi: semi dalla suddivisione delle forme NURBS.
        std::vector<Vec3> all;
        for (const Vec3 &p : seeds)
            if (inside(bounds, p)) all.push_back(p);
        subdivisionSeeds(a, b, bounds, options.tolerance, all);
        SurfaceIntersection out;
        Marcher marcher(a, b, bounds, options);
        marcher.registerApexes(out);
        for (const Vec3 &seed : all) marcher.traceFrom(seed, out, true);
        marcher.traceSingularBranches(out);
        for (const Vec3 &seed : all) marcher.traceFrom(seed, out);
        dropResolved(out, marcher.resolved_, options.tolerance);
        return out;
    }
    const Vec3 normal = cross(ga.direction, gb.direction);
    if (norm(normal) <= 1e-12) return parallelCase(ga, gb, bounds, options.tolerance);
    const Vec3 n = normalized(normal);

    std::vector<Vec3> all;
    for (const Vec3 &p : seeds)
        if (inside(bounds, p)) all.push_back(p);
    criticalSeeds(ga, b, n, bounds, options.tolerance, all);
    criticalSeeds(gb, a, n, bounds, options.tolerance, all);

    SurfaceIntersection out;
    Marcher marcher(a, b, bounds, options);
    for (const Vec3 &seed : all) marcher.traceFrom(seed, out, true);
    marcher.traceSingularBranches(out);
    for (const Vec3 &seed : all) marcher.traceFrom(seed, out);
    dropResolved(out, marcher.resolved_, options.tolerance);
    return out;
}

bool coaxialRotational(const Surface &a, const Surface &b, double tolerance) {
    Vec3 origin, direction;
    return coaxialPair(a, b, tolerance, origin, direction);
}

}

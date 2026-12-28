#include "fk_fill.h"
#include "fk_blend_triangle.h"
#include "fk_boundary.h"

#include "fk_cancel.h"
#include "fk_parallel.h"
#include "fk_pcurve_checks.h"

#include <atomic>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <optional>
#include <stdexcept>
#include <tuple>

#include "fk_bspline_basis.h"
#include "fk_bspline_surface.h"
#include "fk_curve_algo.h"
#include "fk_curve_projection.h"
#include "fk_exchange.h"
#include "fk_offset.h"
#include "fk_pcurve.h"
#include "fk_surface_algo.h"

namespace ForgeCad::Kernel {
namespace {

constexpr int kDegree = 3;
// Peso dell'energia di flessione rispetto ai dati (tracce normalizzate):
// regola solo le zone senza campioni.
constexpr double kSmoothing = 1e-6;
// Raccordo proiettabile: flessione + variazione della curvatura, con
// aggiornamenti dei moltiplicatori dei vincoli di posizione/G1. Il peso di
// forma resta separato dalle derivate che definiscono il piano tangente.
constexpr double kFairSmoothing = 1e-2;
constexpr double kCurvatureBias = 0.03;
constexpr int kConstraintSteps = 80;
// Nel raccordo proiettabile il contorno ha priorita' sulle derivate quando
// griglia finita o getti incompatibili impediscono di soddisfare entrambi.
// La traccia dell'energia e' senza pesi: il campo di forma non si rafforza.
// Rapporto limitato, per evitare penalita' quasi infinite mal condizionate.
constexpr double kBoundaryWeight = 100.0;
constexpr double kTangentWeight = 1.0;
// Vicino ai tratti in tangenza le guide pesano meno (fino a zero sul bordo),
// in una fascia larga questa frazione del contorno: la superficie passa dalla
// tangenza della faccia adiacente alla guida.
constexpr double kGuideBlend = 0.15;

// Un tratto del contorno nel verso del contorno: s in [0, 1] dall'inizio alla fine.
struct Piece {
    CurvePtr<3> curve;
    Interval range;
    bool forward = true;
    double length = 0.0;
    std::size_t source = 0;

    double parameter(double s) const { return forward ? range.lo + s * range.length() : range.hi - s * range.length(); }
    Vec3 at(double s) const { return curve->point(parameter(s)); }
    Vec3 start() const { return at(0.0); }
    Vec3 end() const { return at(1.0); }
    // Tangente nel verso del contorno (derivata rispetto al parametro della curva).
    Vec3 tangent(double s) const {
        Vec3 d[2];
        curve->evaluate(parameter(s), 1, d);
        return forward ? d[1] : -d[1];
    }
};

// Campionare ogni campata secondo la sua lunghezza fisica: i parametri
// uniformi diradano troppo i tratti lunghi nelle curve estratte da piu' bordi.
std::vector<double> pieceSamples(const Piece &piece, double h, bool midpoints = false) {
    auto breaks=piece.curve->breakpoints(piece.range);
    breaks.push_back(piece.range.lo);breaks.push_back(piece.range.hi);
    std::sort(breaks.begin(),breaks.end());
    breaks.erase(std::unique(breaks.begin(),breaks.end()),breaks.end());
    std::vector<double> result;
    for(std::size_t k=1;k<breaks.size();++k) {
        const Interval range{breaks[k-1],breaks[k]};
        if(range.lo<piece.range.lo || range.hi>piece.range.hi || !(range.length()>0))continue;
        const double length=arcLength(*piece.curve,range);
        const int count=std::max(2,int(std::ceil(std::max(4.0*length/h,8.0*length/piece.length))))*(midpoints?2:1);
        for(int i=0;i<(midpoints?count:count+1);++i) {
            if(!midpoints && k>1 && i==0)continue;
            const double t=range.lo+range.length()*(i+(midpoints?0.5:0.0))/count;
            const double s=(t-piece.range.lo)/piece.range.length();
            result.push_back(piece.forward?s:1-s);
        }
    }
    std::sort(result.begin(),result.end());
    return result;
}

std::vector<Piece> chainLoop(const std::vector<PathSegment> &input, double tolerance) {
    std::vector<Piece> pieces;
    for (const PathSegment &segment : input) {
        cancellationPoint();
        if (!segment.curve || !(segment.range.length() > 0.0)) throw std::domain_error("riempimento: tratto del contorno non valido");
        Piece piece{segment.curve, segment.range, true, arcLength(*segment.curve, segment.range)};
        if (!(piece.length > tolerance)) throw std::domain_error("riempimento: tratto del contorno di lunghezza nulla");
        piece.source = pieces.size();
        pieces.push_back(piece);
    }
    if (pieces.empty()) throw std::domain_error("riempimento: nessuna curva del contorno");
    std::vector<bool> used(pieces.size(), false);
    std::vector<Piece> loop{pieces.front()};
    used[0] = true;
    while (loop.size() < pieces.size()) {
        cancellationPoint();
        const Vec3 end = loop.back().end();
        int found = -1;
        bool forward = true;
        for (std::size_t j = 0; j < pieces.size(); ++j) {
            cancellationPoint();
            if (used[j]) continue;
            const bool head = distance(pieces[j].start(), end) <= tolerance, tail = distance(pieces[j].end(), end) <= tolerance;
            if (!head && !tail) continue;
            if (found >= 0) throw std::domain_error("riempimento: piu' di due curve del contorno in un estremo");
            found = int(j);
            forward = head;
        }
        if (found < 0) throw std::domain_error("riempimento: le curve del contorno non formano un contorno chiuso");
        Piece next = pieces[std::size_t(found)];
        next.forward = forward;
        used[std::size_t(found)] = true;
        loop.push_back(next);
    }
    if (distance(loop.back().end(), loop.front().start()) > tolerance)
        throw std::domain_error("riempimento: le curve del contorno non formano un contorno chiuso");
    return loop;
}

// Faccia adiacente in un punto del suo bordo.
struct ContactPoint {
    bool valid = false;
    Vec3 normal;        // normale uscente della faccia
    Vec3 continuation;  // nel piano tangente, normale al bordo, verso l'esterno della faccia
    Vec3 finTangent;    // verso della fin della faccia
    Vec3 su, sv, suu, suv, svv;

    // Seconda forma fondamentale nella direzione 3D data, inclusa la velocita'.
    double normalSecond(const Vec3 &direction) const {
        const double g11 = dot(su, su), g12 = dot(su, sv), g22 = dot(sv, sv);
        const double r1 = dot(su, direction), r2 = dot(sv, direction);
        const double det = g11 * g22 - g12 * g12;
        const double a = (r1 * g22 - r2 * g12) / det, b = (g11 * r2 - g12 * r1) / det;
        return dot(normal, a * a * suu + 2.0 * a * b * suv + b * b * svv);
    }
};

class ContactFace {
public:
    explicit ContactFace(Vec3 transverse) : transverse_(transverse) {}
    bool freeProfile() const { return !body_; }
    ContactFace(std::shared_ptr<const Body> body, FaceId face) : body_(std::move(body)), face_(face) {
        for (LoopId loop : body_->face(face_).loops)
            for (FinId fin : body_->loopFins(loop)) fins_.push_back(fin);
    }

    // Distanza dal bordo e parametro dell'edge. Nei vertici, due edge sono
    // equidistanti: preferisce quello parallelo al tratto del contorno, per
    // non prendere la continuazione del lato sbagliato della faccia.
    double nearest(const Vec3 &p, FinId &fin, double &t, const Vec3 &tangent = Vec3(), double tie = 0.0) const {
        double bestAlignment = -1.0;
        double best = std::numeric_limits<double>::infinity();
        for (FinId f : fins_) {
            cancellationPoint();
            const Edge &edge = body_->edge(body_->fin(f).edge);
            const CurveProjection<3> projection = projectPoint(*edge.curve, p, edge.range);
            double alignment = 0.0;
            if (norm(tangent) > 0.0) {
                Vec3 d[2];
                edge.curve->evaluate(projection.parameter, 1, d);
                if (norm(d[1]) > 0.0) alignment = std::fabs(dot(normalized(tangent), normalized(d[1])));
            }
            if (projection.distance < best - tie || (std::fabs(projection.distance - best) <= tie && alignment > bestAlignment)) {
                best = projection.distance, fin = f, t = projection.parameter;
                bestAlignment = alignment;
            }
        }
        return best;
    }

    ContactPoint at(const Vec3 &p, double scale, const Vec3 &boundaryTangent = Vec3()) const {
        ContactPoint result;
        if (freeProfile()) {
            const Vec3 n = cross(boundaryTangent, transverse_);
            if (!(norm(n) > angularResolution() * norm(boundaryTangent)))
                throw std::domain_error("Direzione G1 parallela alla curva. Scegli un altro asse.");
            result.normal = normalized(n);
            result.su = normalized(boundaryTangent);
            result.finTangent = -result.su;
            result.continuation = result.sv = normalized(cross(result.normal, result.su));
            result.valid = true;
            return result;
        }
        FinId finId;
        double t = 0.0;
        if (!std::isfinite(nearest(p, finId, t, boundaryTangent, 1e-9 * scale))) return result;
        const Fin &fin = body_->fin(finId);
        const Edge &edge = body_->edge(fin.edge);
        const Face &face = body_->face(face_);
        const Surface &surface = *face.surface;
        Vec2 uv;
        bool located = false;
        if (fin.pcurve) {
            uv = fin.pcurve->point(t);
            located = true;
        } else {
            const SurfaceProjection guess = projectPoint(surface, edge.curve->point(t));
            uv = Vec2(guess.u, guess.v);
            located = invertPoint(surface, edge.curve->point(t), uv, 1e-6 * scale, scale);
        }
        if (!located) return result;
        Vec3 d[9];
        surface.evaluate(uv.x(), uv.y(), 2, d);
        const Vec3 su = d[Surface::derivativeIndex(1, 0, 2)], sv = d[Surface::derivativeIndex(0, 1, 2)];
        const Vec3 suu = d[Surface::derivativeIndex(2, 0, 2)], suv = d[Surface::derivativeIndex(1, 1, 2)], svv = d[Surface::derivativeIndex(0, 2, 2)];
        const Vec3 n = cross(su, sv);
        Vec3 c[2];
        edge.curve->evaluate(t, 1, c);
        if (!(norm(n) > 1e-12 * squaredNorm(su) + 1e-300) || !(norm(c[1]) > 0.0)) return result;
        result.normal = normalized(n) * (face.sense ? 1.0 : -1.0);
        result.finTangent = normalized(fin.sense ? c[1] : -c[1]);
        // La faccia sta a sinistra della fin: dentro = n x t, la continuazione e' l'opposto.
        result.continuation = normalized(cross(result.finTangent, result.normal));
        const double det = squaredNorm(su) * squaredNorm(sv) - dot(su, sv) * dot(su, sv);
        if (!(det > 0.0)) return result;
        result.su = su, result.sv = sv;
        result.suu = suu, result.suv = suv, result.svv = svv;
        result.valid = true;
        return result;
    }

private:
    std::shared_ptr<const Body> body_;
    Vec3 transverse_;
    FaceId face_;
    std::vector<FinId> fins_;
};

// Matrice simmetrica definita positiva a banda (solo la parte bassa).
class BandMatrix {
public:
    BandMatrix(int n, int band) : n_(n), b_(band), a_(std::size_t(n) * std::size_t(band + 1), 0.0) {}
    double &at(int i, int j) { return a_[std::size_t(j) * std::size_t(b_ + 1) + std::size_t(i - j)]; }  // i >= j, i - j <= b
    int size() const { return n_; }
    // y = A x (A simmetrica, prima della fattorizzazione).
    std::vector<double> multiply(const std::vector<double> &x) const {
        std::vector<double> y(std::size_t(n_), 0.0);
        // Ogni y riceve i contributi da sinistra, la diagonale e infine
        // quelli da destra, nello stesso ordine della scansione per righe.
        for (int j = 0; j < n_; ++j) {
            const double *column = &a_[std::size_t(j) * (b_ + 1)];
            double sum = y[j] + column[0] * x[j];
            const int last = std::min(n_ - 1 - j, b_);
            for (int i = 1; i <= last; ++i) {
                y[j + i] += column[i] * x[j];
                sum += column[i] * x[j + i];
            }
            y[j] = sum;
        }
        return y;
    }

    // Gli intervalli sono distinti. Esporre blocchi indipendenti permette
    // il SIMD senza riassociare prodotti di pivot diversi.
    static void subtract(double *dst, const double *src, double weight, int n) {
        int i = 0;
        for (; i + 4 <= n; i += 4) {
            const double x0 = dst[i] - src[i] * weight;
            const double x1 = dst[i + 1] - src[i + 1] * weight;
            const double x2 = dst[i + 2] - src[i + 2] * weight;
            const double x3 = dst[i + 3] - src[i + 3] * weight;
            dst[i] = x0;
            dst[i + 1] = x1;
            dst[i + 2] = x2;
            dst[i + 3] = x3;
        }
        for (; i < n; ++i) dst[i] -= src[i] * weight;
    }
    // Cholesky in place; falso se la matrice non e' definita positiva.
    bool factor() {
        // Colonne contigue. Aggiornando la banda dal pivot verso destra
        // ogni elemento riceve gli stessi prodotti in ordine crescente di k.
        for (int k = 0; k < n_; ++k) {
            cancellationPoint();
            double *column = &at(k, k);
            if (!(column[0] > 0.0)) return false;
            column[0] = std::sqrt(column[0]);
            const int last = std::min(n_ - 1 - k, b_);
            for (int i = 1; i <= last; ++i) column[i] /= column[0];
            for (int j = 1; j <= last; ++j) {
                double *target = &at(k + j, k + j);
                const double factor = column[j];
                subtract(target, column + j, factor, last - j + 1);
            }
        }
        return true;
    }
    void solve(std::vector<double> &x) const {
        for (int k = 0; k < n_; ++k) {
            cancellationPoint();
            const double *column = &a_[std::size_t(k) * (b_ + 1)];
            x[k] /= column[0];
            const double value = x[k];
            const int last = std::min(n_ - 1 - k, b_);
            subtract(x.data() + k + 1, column + 1, value, last);
        }
        for (int i = n_ - 1; i >= 0; --i) {
            cancellationPoint();
            const double *column = &a_[std::size_t(i) * (b_ + 1)];
            const int last = std::min(n_ - 1 - i, b_);
            double sum = x[i];
            int j = 1;
            for (; j + 3 <= last; j += 4) {
                sum -= column[j] * x[i + j];
                sum -= column[j + 1] * x[i + j + 1];
                sum -= column[j + 2] * x[i + j + 2];
                sum -= column[j + 3] * x[i + j + 3];
            }
            for (; j <= last; ++j) sum -= column[j] * x[i + j];
            x[i] = sum / column[0];
        }
    }

private:
    int n_, b_;
    std::vector<double> a_;
};

// Griglia uniforme di una B-spline bicubica sul rettangolo dei parametri.
struct Grid {
    std::vector<double> uKnots, vKnots;
    int nu = 0, nv = 0;  // poli
    double h = 0.0;      // lato della cella piu' piccola

    Grid(double u0, double u1, int uSpans, double v0, double v1, int vSpans) {
        const auto knots = [](double lo, double hi, int spans) {
            std::vector<double> k(std::size_t(kDegree), lo);
            for (int i = 0; i <= spans; ++i) k.push_back(i == spans ? hi : lo + (hi - lo) * i / spans);
            for (int i = 0; i < kDegree; ++i) k.push_back(hi);
            return k;
        };
        uKnots = knots(u0, u1, uSpans);
        vKnots = knots(v0, v1, vSpans);
        nu = uSpans + kDegree;
        nv = vSpans + kDegree;
        h = std::min((u1 - u0) / uSpans, (v1 - v0) / vSpans);
    }
};

// Riga di vincolo: combinazione lineare dei poli.
struct Row {
    int index[(kDegree + 1) * (kDegree + 1)];
    double value[(kDegree + 1) * (kDegree + 1)];
};

// Derivate delle funzioni di base fino all'ordine 3 (energia di variazione della curvatura).
struct Basis {
    int span = 0;
    double d[4][kDegree + 1];
};

Basis basisAt(const std::vector<double> &knots, int poles, double t) {
    Basis result;
    t = std::clamp(t, knots.front(), knots.back());
    result.span = detail::findSpan(knots, kDegree, poles, t);
    double ders[4 * (kDegree + 1)];
    detail::basisFunctionDerivatives(knots, result.span, t, kDegree, 3, ders);
    for (int k = 0; k < 4; ++k)
        for (int a = 0; a <= kDegree; ++a) result.d[k][a] = ders[k * (kDegree + 1) + a];
    return result;
}

// Riga della derivata sum_c coefficients[c] d^(ku_c + kv_c) S / du^ku_c dv^kv_c.
Row rowAt(const Grid &grid, double u, double v, std::initializer_list<std::tuple<int, int, double>> terms) {
    const Basis bu = basisAt(grid.uKnots, grid.nu, u), bv = basisAt(grid.vKnots, grid.nv, v);
    Row row;
    for (int a = 0; a <= kDegree; ++a)
        for (int b = 0; b <= kDegree; ++b) {
            cancellationPoint();
            const int k = a * (kDegree + 1) + b;
            row.index[k] = (bu.span - kDegree + a) * grid.nv + (bv.span - kDegree + b);
            double sum = 0.0;
            for (const auto &[ku, kv, c] : terms) sum += c * bu.d[ku][a] * bv.d[kv][b];
            row.value[k] = sum;
        }
    return row;
}

// Sistema normale: matrice a banda e tre termini noti.
struct NormalSystem {
    BandMatrix matrix;
    std::vector<double> rhs[3];

    explicit NormalSystem(const Grid &grid) : matrix(grid.nu * grid.nv, kDegree * grid.nv + kDegree) {
        for (auto &r : rhs) r.assign(std::size_t(grid.nu * grid.nv), 0.0);
    }
    double positionTrace = 0.0;  // traccia delle righe di posizione con peso 1: scala dell'energia

    void add(const Row &row, const Vec3 &target, double weight, bool position = false) {
        constexpr int m = (kDegree + 1) * (kDegree + 1);
        if (position)
            for (int p = 0; p < m; ++p) positionTrace += row.value[p] * row.value[p];
        for (int p = 0; p < m; ++p) {
            cancellationPoint();
            const int i = row.index[p];
            const double wi = weight * row.value[p];
            for (int c = 0; c < 3; ++c) rhs[c][std::size_t(i)] += wi * target[c];
            for (int q = 0; q < m; ++q) {
                const int j = row.index[q];
                if (j <= i) matrix.at(i, j) += wi * row.value[q];
            }
        }
    }
};

// Matrici di Gram 1D delle derivate k-esime: g[k][i][j - i + p], |i - j| <= p.
std::vector<double> gram(const std::vector<double> &knots, int poles, int k) {
    std::vector<double> g(std::size_t(poles) * std::size_t(2 * kDegree + 1), 0.0);
    static const double x[4] = {-0.8611363115940526, -0.3399810435848563, 0.3399810435848563, 0.8611363115940526};
    static const double w[4] = {0.3478548451374538, 0.6521451548625461, 0.6521451548625461, 0.3478548451374538};
    for (std::size_t s = std::size_t(kDegree); s + 1 + std::size_t(kDegree) < knots.size(); ++s) {
        cancellationPoint();
        const double a = knots[s], b = knots[s + 1];
        if (!(b > a)) continue;
        for (int q = 0; q < 4; ++q) {
            cancellationPoint();
            const double t = 0.5 * (a + b) + 0.5 * (b - a) * x[q], weight = 0.5 * (b - a) * w[q];
            const Basis basis = basisAt(knots, poles, t);
            for (int i = 0; i <= kDegree; ++i)
                for (int j = 0; j <= kDegree; ++j) {
                    const int gi = basis.span - kDegree + i, gj = basis.span - kDegree + j;
                    g[std::size_t(gi) * std::size_t(2 * kDegree + 1) + std::size_t(gj - gi + kDegree)] += weight * basis.d[k][i] * basis.d[k][j];
                }
        }
    }
    return g;
}

// Energia quadratica originale: ||D2 h||^2 + L^2 ||D3 h||^2.
// I coefficienti 1,2,1 e 1,3,3,1 sono quelli delle norme tensoriali:
// la regolarizzazione non privilegia una direzione del piano dei parametri.
// L controlla la scala spaziale della variazione di curvatura (proxy di
// curvatura nel piano medio, non energia intrinseca della superficie).
std::pair<double, double> addEnergy(const Grid &grid, NormalSystem &system, double smoothing, double variation, double fairing) {
    std::vector<double> u[4], v[4];
    for (int k = 0; k <= (variation > 0.0 ? 3 : 2); ++k) u[k] = gram(grid.uKnots, grid.nu, k), v[k] = gram(grid.vKnots, grid.nv, k);
    constexpr int width = 2 * kDegree + 1;
    const auto g = [](const std::vector<double> &m, int a, int b) {
        return m[std::size_t(a) * width + std::size_t(b - a + kDegree)];
    };
    const auto bending = [&](int i, int j, int k, int l) {
        return g(u[2], i, k) * g(v[0], j, l) + 2.0 * g(u[1], i, k) * g(v[1], j, l) + g(u[0], i, k) * g(v[2], j, l);
    };
    // Per normalizzare basta la diagonale della flessione pura. Riusa le
    // stesse matrici di Gram senza allocare una seconda matrice a banda.
    double trace = 0.0;
    for (int i = 0; i < grid.nu; ++i)
        for (int j = 0; j < grid.nv; ++j) trace += bending(i, j, i, j);
    const double alpha = smoothing * system.positionTrace / trace;
    const double weight = (1.0 - 0.5 * fairing) * alpha;
    variation *= 1.0 - 0.5 * fairing;
    for (int i = 0; i < grid.nu; ++i)
        for (int j = 0; j < grid.nv; ++j) {
            cancellationPoint();
            const int row = i * grid.nv + j;
            for (int di = -kDegree; di <= 0; ++di) {
                const int k = i + di;
                if (k < 0) continue;
                for (int dj = -kDegree; dj <= kDegree; ++dj) {
                    const int l = j + dj;
                    if (l < 0 || l >= grid.nv) continue;
                    const int col = k * grid.nv + l;
                    if (col > row) continue;
                    const double value = bending(i, j, k, l)
                        + (variation > 0.0 ? variation * (g(u[3], i, k) * g(v[0], j, l) + 3 * g(u[2], i, k) * g(v[1], j, l)
                        + 3 * g(u[1], i, k) * g(v[2], j, l) + g(u[0], i, k) * g(v[3], j, l)) : 0.0);
                    system.matrix.at(row, col) += weight * value;
                }
            }
        }
    return {trace, alpha};
}

// Campione di una curva vincolata.
struct Sample {
    Vec3 point;
    Vec2 uv;
    Vec2 inward;          // contorno: normale interna nel piano dei parametri (nulla se non definita)
    double influence = 1.0;
    double cornerFade = 1.0; // attenua solo il controllo di forma G1 ai vertici
    int continuity = 0;
    int piece = -1;       // contorno: tratto
    ContactPoint contact;
    Vec3 transverse;     // derivata trasversale coerente con il piano dei parametri
    double weight = 1.0;  // guide: peso del campione
};

bool segmentsCross(const Vec2 &a, const Vec2 &b, const Vec2 &c, const Vec2 &d) {
    const auto side = [](const Vec2 &p, const Vec2 &q, const Vec2 &r) { return cross(q - p, r - p); };
    const double d1 = side(c, d, a), d2 = side(c, d, b), d3 = side(a, b, c), d4 = side(a, b, d);
    return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}

// Il contorno UV rimane fisso per tutte le griglie e le iterazioni.
// Raggruppa segmenti consecutivi: solo i blocchi che tagliano la riga
// possono contribuire al winding. Per la distanza includi anche a+(b-a):
// può differire da b per arrotondamento, ed è il limite della formula
// effettivamente valutata per la proiezione con 0 <= t <= 1.
class FillBoundary {
    struct Block {
        std::size_t first, end;
        Vec2 lo, hi;
    };
    const std::vector<Vec2> &polygon_;
    std::vector<Block> blocks_;
public:
    explicit FillBoundary(const std::vector<Vec2> &polygon) : polygon_(polygon) {
        for (std::size_t i = 0; i < polygon.size(); i += 16) {
            Block block{i, std::min(i + 16, polygon.size()), polygon[i], polygon[i]};
            for (auto k = i; k < block.end; ++k) {
                const auto &a = polygon[k], &b = polygon[(k + 1) % polygon.size()];
                const Vec2 end = a + (b - a);
                for (int c = 0; c < 2; ++c) {
                    block.lo[c] = std::min({block.lo[c], b[c], end[c]});
                    block.hi[c] = std::max({block.hi[c], b[c], end[c]});
                }
            }
            blocks_.push_back(block);
        }
    }

    int winding(const Vec2 &p) const {
        int count = 0;
        for (const auto &block : blocks_) {
            cancellationPoint();
            if (p.y() < block.lo.y() || p.y() >= block.hi.y()) continue;
            for (auto k = block.first; k < block.end; ++k) {
                const auto &a = polygon_[k], &b = polygon_[(k + 1) % polygon_.size()];
                if (a.y() <= p.y()) {
                    if (b.y() > p.y() && cross(b - a, p - a) > 0) ++count;
                } else if (b.y() <= p.y() && cross(b - a, p - a) < 0) --count;
            }
        }
        return count;
    }

    double nearest(const Vec2 &p) const {
        double best = std::numeric_limits<double>::infinity();
        for (const auto &block : blocks_) {
            cancellationPoint();
            Vec2 delta;
            for (int c = 0; c < 2; ++c) delta[c] = std::max({0., block.lo[c] - p[c], p[c] - block.hi[c]});
            if (norm(delta) >= best) continue;
            for (auto k = block.first; k < block.end; ++k) {
                const Vec2 &a = polygon_[k], ab = polygon_[(k + 1) % polygon_.size()] - a;
                const double t = std::clamp(dot(p - a, ab) / std::max(squaredNorm(ab), 1e-300), 0.0, 1.0);
                best = std::min(best, norm(p - (a + t * ab)));
            }
        }
        return best;
    }
};

// Ai raccordi ripidi la norma del solo Hessiano della quota penalizza
// troppo le zone inclinate. Congela la metrica della patch corrente e
// integra la norma della seconda forma fondamentale nell'area rifilata.
// Il peso cresce nei picchi per distribuirne la curvatura sui tratti vicini.
void addGraphCurvatureEnergy(const Grid &grid, NormalSystem &system, const Surface &reference,
                             const Vec3 &normal, double width, double alpha, const FillBoundary &trimUV) {
    constexpr double gauss[] = {0.2113248654051871, 0.7886751345948129};
    for (int i = kDegree; i < grid.nu; ++i)
        for (int j = kDegree; j < grid.nv; ++j) {
            const double du = grid.uKnots[i + 1] - grid.uKnots[i];
            const double dv = grid.vKnots[j + 1] - grid.vKnots[j];
            for (double fu : gauss)
                for (double fv : gauss) {
                    const double u = grid.uKnots[i] + fu * du;
                    const double v = grid.vKnots[j] + fv * dv;
                    if (trimUV.winding(Vec2(u, v)) == 0) continue;
                    Vec3 d[9];
                    reference.evaluate(u, v, 2, d);
                    const Vec2 gradient(dot(d[3], normal), dot(d[1], normal));
                    const double stretch = std::sqrt(1.0 + squaredNorm(gradient));
                    const Vec2 along = norm(gradient) > 1e-8 ? normalized(gradient) : Vec2(1, 0);
                    const Vec2 a = (1.0 / stretch) * along;
                    const Vec2 b(-along.y(), along.x());
                    // I vettori a e b diventano ortonormali sulla superficie.
                    // La normale proiettata sulla direzione della quota vale 1/stretch.
                    const auto hessian = [&](const Vec2 &x, const Vec2 &y) {
                        return dot(normal, x.x() * y.x() * d[6] + (x.x() * y.y() + x.y() * y.x()) * d[4] + x.y() * y.y() * d[2]);
                    };
                    const double aa = hessian(a, a), ab = hessian(a, b), bb = hessian(b, b);
                    const double curvatureSquared = (aa * aa + 2.0 * ab * ab + bb * bb) / (stretch * stretch);
                    const double length = 0.2 * width;
                    const double peakWeight = 1.0 + std::min(16.0, length * length * curvatureSquared);
                    const double weight = alpha * 0.25 * du * dv * peakWeight / stretch;
                    const auto add = [&](const Vec2 &x, const Vec2 &y, double w) {
                        system.add(rowAt(grid, u, v, {{2, 0, x.x() * y.x()}, {1, 1, x.x() * y.y() + x.y() * y.x()},
                                                    {0, 2, x.y() * y.y()}}), Vec3(), w);
                    };
                    add(a, a, weight);
                    add(a, b, 2.0 * weight);
                    add(b, b, weight);
                }
        }
}

// Distanza da segmenti dati a coppie.
double polylineDistance(const std::vector<Vec2> &segments, const Vec2 &p) {
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k + 1 < segments.size(); k += 2) {
        cancellationPoint();
        const Vec2 &a = segments[k], ab = segments[k + 1] - segments[k];
        const double t = std::clamp(dot(p - a, ab) / std::max(squaredNorm(ab), 1e-300), 0.0, 1.0);
        best = std::min(best, norm(p - (a + t * ab)));
    }
    return best;
}

std::string degrees(double radians) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f", radians * 180.0 / kPi);
    return text;
}

}

namespace {
// L'indice sorgente precede l'ordinamento e le inversioni del loop.
// Clona il solo contatto locale per non alterare gli altri tratti della faccia.
std::vector<int> matchFillContacts(const std::vector<Piece> &loop, std::vector<ContactFace> &faces,
                                   std::vector<int> &orders, double match, const std::vector<BoundaryProfile> &profiles,
                                   std::vector<double> *influences = nullptr) {
    if (!profiles.empty() && profiles.size() != loop.size())
        throw std::domain_error("Numero di profili diverso dai tratti del contorno.");
    const auto supportCount = faces.size();
    std::vector<int> pieceContact(loop.size(), -1);
    Vec3 center;
    if (!profiles.empty())
        for (const auto &piece : loop) center += (1. / loop.size()) * piece.at(.5);
    for (std::size_t k = 0; k < loop.size(); ++k) {
        const auto &piece = loop[k];
        const BoundaryProfile p = profiles.empty() ? BoundaryProfile{} : profiles[piece.source];
        if (p.continuity == 0) continue;
        if (p.continuity < -1 || p.continuity > 1 || !(p.influence > 0.) || !std::isfinite(p.influence))
            throw std::domain_error("Continuità o influenza profilo non valida.");
        if (p.continuity < 0 || !p.direction) {
            for (std::size_t f = 0; f < supportCount; ++f) {
                cancellationPoint();
                if (orders[f] == 0 && p.continuity < 0) continue;
                bool all = true;
                for (double s : {0.2, 0.5, 0.8}) {
                    FinId fin;
                    double t;
                    if (faces[f].nearest(piece.at(s), fin, t) > match) {
                        all = false;
                        break;
                    }
                }
                if (all) { pieceContact[k] = int(f); break; }
            }
        }
        if (p.continuity == 1) {
            const int f = pieceContact[k];
            pieceContact[k] = int(faces.size());
            if (f >= 0) faces.push_back(faces[f]);
            else faces.emplace_back(boundaryProfileDirection({piece.curve, piece.range}, p.direction, center));
            orders.push_back(1);
            if (influences) influences->push_back(p.influence);
        }
    }
    return pieceContact;
}
}

SurfaceTangencies fillTangencies(const std::vector<PathSegment> &boundary,
                                 const std::vector<FillContact> &contacts, int continuity, const std::vector<BoundaryProfile> &profiles) {
    std::vector<ContactFace> faces;
    std::vector<int> orders;
    for (const auto &contact : contacts) {
        const int order = contact.continuity < 0 ? continuity : contact.continuity;
        if ((!order && profiles.empty()) || !contact.body || !contact.face.valid()) continue;
        faces.emplace_back(contact.body, contact.face);
        orders.push_back(order);
    }
    if ((faces.empty() && profiles.empty()) || boundary.empty()) return {};
    double scale = 1.0;
    for (const auto &segment : boundary)
        if (segment.curve) scale = std::max({scale, norm(segment.curve->point(segment.range.lo)), norm(segment.curve->point(segment.range.hi))});
    const auto loop = chainLoop(boundary, 1e-6 * scale);
    const auto matches = matchFillContacts(loop, faces, orders, 10.0 * (1e-6 * scale), profiles);
    SurfaceTangencies result;
    for (std::size_t i = 0; i < loop.size() && result.size() < 96; ++i) {
        const int face = matches[i];
        if (face < 0) continue;
        const int count = loop.size() == 1 ? 4 : 1;
        for (int j = 0; j < count; ++j) {
            const double t = (j + 0.5) / count;
            const Vec3 point = loop[i].at(t);
            const auto contact = faces[face].at(point, scale, loop[i].tangent(t));
            if (contact.valid) result.push_back({point, contact.continuation, orders[face]});
        }
    }
    return result;
}

Body fillSurface(const std::vector<PathSegment> &boundary, const std::vector<PathSegment> &guides,
                 const std::vector<FillContact> &contacts, const FillOptions &options, FillReport *report, FaceAliases *labels) {
    if(labels)labels->clear();
    if (options.continuity < 0 || options.continuity > 2 || !std::isfinite(options.influence) || options.influence <= 0.0
        || !std::isfinite(options.guideWeight) || options.guideWeight < 0.0 || !std::isfinite(options.tolerance)
        || options.tolerance <= 0.0 || options.maxSpans < 4 || options.shapeContact < -1
        || options.shapeContact >= int(contacts.size()) || !std::isfinite(options.shapeWeight) || options.shapeWeight < 0.0)
        throw std::domain_error("riempimento: parametri di continuita', influenza, guide o tolleranza non validi");
    FillReport local;
    FillReport &out = report ? *report : local;
    out = FillReport();
    auto natural = [&](const FillContact &c) {
        return c.body && c.body->contains(c.face) && (c.continuity == -1 ? options.continuity : c.continuity) == 1 &&
               (c.influence == -1. || c.influence == 1.);
    };
    const bool naturalTriangle = guides.empty() && contacts.size() == 3 && options.shapeContact < 0 && options.influence == 1. &&
                                 std::all_of(contacts.begin(), contacts.end(), natural);
    auto finish = [&](Body result, double sine) {
        out.tangentAngle = std::asin(sine);
        out.contactPieces = 3;
        const auto &s = *result.face(result.faces().front()).surface;
        out.spans = int(std::max(s.uBreakpoints(s.uDomain()).size(), s.vBreakpoints(s.vDomain()).size())) - 1;
        out.notes.push_back("Raccordo G1 verificato lungo tutti e tre i bordi.");
        if (labels)
            *labels = {{"patch"}};
        return result;
    };
    if (boundary.empty() && contacts.size() == 3) {
        if (!naturalTriangle || !options.profiles.empty() || contacts[1].body != contacts[0].body ||
            contacts[2].body != contacts[0].body)
            throw std::domain_error(
                "riempimento: per il contorno automatico scegliere tre facce dello stesso corpo in G1 naturale senza guide");
        double sine = 0.;
        auto result = detail::automaticTriangle(*contacts[0].body, {contacts[0].face, contacts[1].face, contacts[2].face},
                                                std::min(options.tolerance, linearResolution()), out.boundaryDeviation, sine);
        out.notes.push_back("Tre linee di contatto ricavate dalle facce selezionate.");
        return finish(std::move(result), sine);
    }
    double scale = 1.0;
    for (const PathSegment &segment : boundary)
        if (segment.curve)
            scale = std::max({scale, norm(segment.curve->point(segment.range.lo)), norm(segment.curve->point(segment.range.hi))});
    const bool hasShapeGuides = options.guideWeight > 0.0 && !guides.empty();
    const double join = 1e-6 * scale;
    const std::vector<Piece> loop = chainLoop(boundary, join);
    const int pieceCount = int(loop.size());
    const double tolerance = std::max(options.tolerance, 1e-9 * scale);

    // Su tre linee di contatto esplicite risolvere la G1 continua.
    // La selezione deve fornire le stesse curve e gli stessi intervalli
    // delle fin. Nessun recupero di un riferimento per distanza.
    if (pieceCount == 3 && naturalTriangle &&
        (options.profiles.empty() ||
         (options.profiles.size() == 3 && std::all_of(options.profiles.begin(), options.profiles.end(), [](const auto &p) {
              return p.continuity == -1 && p.influence == 1. && p.direction == 0;
          })))) {
        std::array<detail::TriangleContact, 3> triangle{};
        std::array<int, 3> uses{};
        bool applicable = true;
        for (const auto &c : contacts) {
            int matched = 0;
            for (auto ring : c.body->face(c.face).loops)
                for (auto fin : c.body->loopFins(ring)) {
                    const auto &edge = c.body->edge(c.body->fin(fin).edge);
                    for (int i = 0; i < 3; ++i) {
                        const auto &p = loop[i];
                        if (edge.curve == p.curve && edge.range.lo == p.range.lo && edge.range.hi == p.range.hi) {
                            ++uses[i];
                            ++matched;
                            triangle[i] = {c.body.get(), fin, p.forward};
                        }
                    }
                }
            applicable &= matched == 1;
        }
        if (applicable && uses == std::array<int, 3>{1, 1, 1}) {
            double sine = 0.;
            auto result =
                detail::contactTriangle(triangle, std::min(options.tolerance, linearResolution()), out.boundaryDeviation, sine);
            return finish(std::move(result),sine);
        }
    }

    // Piano dei parametri: normale di Newell del contorno (il contorno vi gira in senso antiorario).
    std::vector<Vec3> polygon3;
    const int perPiece = std::max(16, 480 / pieceCount);
    for (const Piece &piece : loop)
        for (int k = 0; k < perPiece; ++k) polygon3.push_back(piece.at(double(k) / perPiece));
    Vec3 center, newell;
    for (const Vec3 &p : polygon3) center = center + p / double(polygon3.size());
    for (std::size_t k = 0; k < polygon3.size(); ++k) newell = newell + cross(polygon3[k] - center, polygon3[(k + 1) % polygon3.size()] - center);
    double size = 0.0;
    for (const Vec3 &p : polygon3) size = std::max(size, norm(p - center));
    if (!(norm(newell) > 1e-9 * size * size)) throw std::domain_error("riempimento: il contorno non racchiude un'area (visto da ogni direzione)");
    Vec3 normal = normalized(newell);
    Frame3 frame(center, normal, std::fabs(normal.x()) < 0.9 ? Vec3(1, 0, 0) : Vec3(0, 1, 0));
    const auto project = [&](const Vec3 &p) {
        const Vec3 q = frame.toLocal(p);
        return Vec2(q.x(), q.y());
    };
    std::vector<Vec2> polygon;
    for (const Vec3 &p : polygon3) polygon.push_back(project(p));
    const auto overlaps = [&] {
        for (std::size_t a = 0; a < polygon.size(); ++a)
            for (std::size_t b = a + 2; b < polygon.size(); ++b) {
                cancellationPoint();
                if (a == 0 && b + 1 == polygon.size()) continue;
                if (segmentsCross(polygon[a], polygon[a + 1], polygon[b], polygon[(b + 1) % polygon.size()])) return true;
            }
        return false;
    };
    const bool lifted = overlaps();
    std::vector<bool> arch(loop.size(), false);
    auto uvAt = [&](int k, double s) {
        const Piece &p = loop[k];
        if (arch[k]) return project((1 - s) * p.start() + s * p.end());
        return project(p.at(s));
    };
    // Archi in piani ortogonali al piano dei vertici: la proiezione media
    // può incrociare i fianchi. Usa la corda solo come dominio UV monotono.
    // Il vincolo spaziale rimane la curva originale, anche per la SP-curve.
    if (lifted) {
        const auto failure = []() {
            throw std::domain_error("riempimento: il contorno, visto dalla sua normale media, si sovrappone a se stesso");
        };
        if (!guides.empty() || loop.size() < 4 || options.shapeContact >= 0) failure();
        Vec3 area;
        for (auto &p : loop) area = area + cross(p.start() - loop[0].start(), p.end() - loop[0].start());
        if (!(norm(area) > 1.e-9 * size * size)) failure();
        normal = normalized(area);
        frame = Frame3(loop[0].start(), normal, std::fabs(normal.x()) < .9 ? Vec3(1, 0, 0) : Vec3(0, 1, 0));
        polygon.clear();
        for (int k = 0; k < pieceCount; ++k) {
            const auto &p = loop[k];
            if (std::abs(frame.toLocal(p.start()).z()) > tolerance) failure();
            const Vec3 chord = p.end() - p.start();
            if (norm(chord) <= join) failure();
            for (int i = 1; i < perPiece; ++i)
                if (std::abs(frame.toLocal(p.at(double(i) / perPiece)).z()) > tolerance) arch[k] = true;
            if (arch[k]) {
                // Controlla anche le campate corte delle spline importate.
                const Vec2 axis = project(p.end()) - project(p.start());
                for (double s : pieceSamples(p, p.length / perPiece)) {
                    const Vec3 velocity = p.tangent(s);
                    if (!(norm(velocity) > 0.) ||
                        std::abs(cross(project(p.at(s)) - project(p.start()), axis)) > tolerance * norm(chord) ||
                        dot(velocity, chord) < -1.e-7 * norm(chord) * norm(velocity))
                        failure();
                }
            }
            for (int i = 0; i < perPiece; ++i) {
                const double s = double(i) / perPiece;
                polygon.push_back(uvAt(k, s));
            }
        }
        if (std::none_of(arch.begin(), arch.end(), [](bool v) { return v; }) || overlaps()) failure();
        out.notes.push_back("Archi verticali parametrizzati sulle corde. Verificare gli scarti misurati sui bordi 3D.");
    }
    double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
    for (const Vec2 &q : polygon) u0 = std::min(u0, q.x()), u1 = std::max(u1, q.x()), v0 = std::min(v0, q.y()), v1 = std::max(v1, q.y());
    const double width = std::max(u1 - u0, v1 - v0);
    u0 -= 0.03 * width, u1 += 0.03 * width, v0 -= 0.03 * width, v1 += 0.03 * width;

    const FillBoundary trimUV(polygon);
    // Guide: dentro il contorno.
    for (std::size_t g = 0; g < guides.size(); ++g) {
        cancellationPoint();
        const PathSegment &guide = guides[g];
        if (!guide.curve || !(guide.range.length() > 0.0)) throw std::domain_error("riempimento: curva guida non valida");
        for (int k = 0; k <= 32; ++k) {
            cancellationPoint();
            const Vec2 q = project(guide.curve->point(guide.range.lo + guide.range.length() * k / 32.0));
            if (trimUV.nearest(q) > 1e-3 * width && trimUV.winding(q) == 0)
                throw std::domain_error("riempimento: la curva guida " + std::to_string(g + 1) + " esce dal contorno");
        }
    }

    // Facce adiacenti: per ogni tratto la faccia che ha il tratto sul bordo.
    std::vector<ContactFace> faces;
    std::vector<double> faceInfluences;
    std::vector<int> faceContinuities;
    int maximumContinuity=options.continuity;
    int shapeFace = -1;
    for (std::size_t contactIndex = 0; contactIndex < contacts.size(); ++contactIndex) {
        cancellationPoint();
        const FillContact &contact = contacts[contactIndex];
        const double influence = contact.influence == -1.0 ? options.influence : contact.influence;
        const int continuity=contact.continuity<0?options.continuity:contact.continuity;
        if(contact.continuity < -1 || continuity>2)throw std::domain_error("riempimento: continuita della faccia non valida");
        maximumContinuity=std::max(maximumContinuity,continuity);
        if (!std::isfinite(influence) || influence <= 0.0) throw std::domain_error("riempimento: influenza di una faccia non valida");
        if (contact.body && contact.face.valid()) {
            if (int(contactIndex) == options.shapeContact) shapeFace = int(faces.size());
            faces.emplace_back(contact.body, contact.face);
            faceInfluences.push_back(influence);
            faceContinuities.push_back(continuity);
        }
    }
    const double match = 10.0 * join;
    const auto pieceContact = matchFillContacts(loop, faces, faceContinuities, match, options.profiles, &faceInfluences);
    for (int c : pieceContact) {
        if (c < 0) continue;
        maximumContinuity = std::max(maximumContinuity, faceContinuities[c]);
        ++out.contactPieces;
        if (faceContinuities[std::size_t(c)] >= 2) ++out.curvaturePieces;
    }
    // Tratti in tangenza proiettati: coppie di punti (segmenti).
    std::vector<Vec2> contactPolygon;
    for (int k = 0; k < pieceCount; ++k)
        if (pieceContact[std::size_t(k)] >= 0)
            for (int i = 0; i < 64; ++i) {
                contactPolygon.push_back(uvAt(k,i/64.));
                contactPolygon.push_back(uvAt(k,(i+1)/64.));
            }

    // Peso delle guide vicino ai tratti in tangenza: nullo nel primo terzo
    // della fascia, poi sale con continuita' C1 fino a 1.
    const auto guideFade = [&](const Vec2 &uv) {
        if (contactPolygon.empty()) return 1.0;
        const double f = std::clamp((polylineDistance(contactPolygon, uv) / (kGuideBlend * width) - 1.0 / 3.0) * 1.5, 0.0, 1.0);
        return f * f * (3.0 - 2.0 * f);
    };

    std::atomic<bool> foldsBack{false};  // una faccia adiacente prosegue verso l'esterno del contorno proiettato

    const auto uvVelocity=[&](int k,double s){
        const auto &p=loop[k];
        if(arch[k])return project(p.end())-project(p.start());
        const Vec3 v=p.range.length()*p.tangent(s);
        return Vec2(dot(v,frame.xDir()),dot(v,frame.yDir()));
    };
    // Campioni di un tratto del contorno.
    const auto boundarySample = [&](int k, double s) {
        const Piece &piece = loop[std::size_t(k)];
        Sample sample;
        sample.piece = k;
        // Ai vertici le curvature trasversali di due supporti possono essere
        // incompatibili. Si attenua il suggerimento di forma, mai la G1.
        const Piece &previous = loop[std::size_t((k + pieceCount - 1) % pieceCount)];
        const Piece &next = loop[std::size_t((k + 1) % pieceCount)];
        double fade = 1.0;
        if (dot(normalized(previous.tangent(1.0)), normalized(piece.tangent(0.0))) < 0.9999) fade = std::min(fade, s / 0.1);
        if (dot(normalized(piece.tangent(1.0)), normalized(next.tangent(0.0))) < 0.9999) fade = std::min(fade, (1.0 - s) / 0.1);
        fade = std::clamp(fade, 0.0, 1.0);
        sample.cornerFade = fade * fade * (3.0 - 2.0 * fade);
        sample.point = piece.at(s);
        sample.uv = uvAt(k,s);
        const Vec3 t = piece.tangent(s);
        const Vec2 q=arch[k]?project(piece.end())-project(piece.start()):Vec2(dot(t, frame.xDir()), dot(t, frame.yDir()));
        if (norm(q) > 1e-6 * norm(t)) sample.inward = normalized(Vec2(-q.y(), q.x()));
        const int c = pieceContact[std::size_t(k)];
        if (c >= 0 && norm(sample.inward) > 0.0) {
            sample.influence = faceInfluences[std::size_t(c)];
            sample.continuity=faceContinuities[std::size_t(c)];
            sample.contact = faces[std::size_t(c)].at(sample.point, scale, t);
            if (sample.contact.valid) {
                const Vec3 d3 = sample.inward.x() * frame.xDir() + sample.inward.y() * frame.yDir();
                if (faces[c].freeProfile() && dot(sample.contact.continuation, d3) < 0.)
                    sample.contact.continuation = -sample.contact.continuation;
                if (!lifted && dot(sample.contact.continuation, d3) < 0.0) foldsBack = true;
                // G1 fissa il piano tangente. La derivata nel verso `inward`
                // deve conservare anche la proiezione d3; normalizzarla in 3D
                // imponeva una velocita' artificiale e faceva ripiegare l'interno.
                const double nz = dot(sample.contact.normal, normal);
                if (!lifted && std::fabs(nz) > 1e-6 && dot(sample.contact.continuation, d3) > 0.0) {
                    sample.transverse = d3 - dot(d3, sample.contact.normal) / nz * normal;
                } else {
                    // Contatto verticale: nessuna derivata finita di un grafico.
                    // Mantiene la continuazione parametrica (es. tappo cilindrico).
                    sample.transverse = sample.influence * sample.contact.continuation;
                    if (lifted) {
                        // Il differenziale ai vertici è fissato dalle due tangenti
                        // del contorno. Trasporta velocità e componente tangenziale
                        // nel piano del supporto, sfumando verso il centro del tratto.
                        for (int end : {0, 1}) {
                            const int j = (k + (end ? 1 : pieceCount - 1)) % pieceCount;
                            const Vec2 a = uvVelocity(k, end), b = uvVelocity(j, 1 - end);
                            const Vec2 inward = normalized(Vec2(-a.y(), a.x()));
                            const double det = cross(a, b);
                            if (std::abs(det) <= 1.e-6 * norm(a) * norm(b))
                                throw std::domain_error("riempimento: angolo parametrico degenere");
                            const Vec3 ta = piece.tangent(end);
                            const Vec3 wanted = (cross(inward, b) * piece.range.length() * ta +
                                                 cross(a, inward) * loop[j].range.length() * loop[j].tangent(1 - end)) /
                                                det;
                            const Vec3 axis = normalized(ta);
                            const double t = std::min(1.0, std::abs(s - end) * 3.);
                            const double weight = (1 - t) * (1 - t) * (1 + 2 * t);
                            sample.transverse = sample.transverse + weight * ((norm(cross(axis, wanted)) - sample.influence) *
                                                                                  sample.contact.continuation +
                                                                              dot(axis, wanted) * normalized(piece.tangent(s)));
                        }
                    }
                }
            }
        }
        return sample;
    };

    // Ogni proiezione cerca il minimo globale sul medesimo supporto.
    // Distribuisci soltanto le letture: vincoli e massimi si applicano in
    // ordine di parametro, indipendentemente dal numero di worker.
    const auto samplePiece = [&](int k, const std::vector<double> &params, unsigned reserved) {
        std::vector<Sample> samples(params.size());
        const unsigned workers = pieceContact[k] >= 0 && params.size() >= 64 ? std::min(8u, threadCount(0)) : 1;
        parallelFor(params.size(), workers, [&](std::size_t i) {
            samples[i] = boundarySample(k, params[i]);
        }, reserved);
        return samples;
    };

    // Una patch regolare G1 ha un solo piano tangente al vertice. Anche la
    // tangente dell'altro bordo deve giacervi, pur senza un proprio supporto.
    // Diagnosticare la geometria originale prima dell'approssimazione.
    if(maximumContinuity>0) for(int k=0;k<pieceCount;++k) {
        const int next=(k+1)%pieceCount;
        const Sample a=boundarySample(k,1), b=boundarySample(next,0);
        double worst=0;
        if(a.contact.valid && norm(loop[std::size_t(next)].tangent(0))>0)
            worst=std::max(worst,std::asin(std::clamp(std::fabs(dot(a.contact.normal,normalized(loop[std::size_t(next)].tangent(0)))),0.0,1.0)));
        if(b.contact.valid && norm(loop[std::size_t(k)].tangent(1))>0)
            worst=std::max(worst,std::asin(std::clamp(std::fabs(dot(b.contact.normal,normalized(loop[std::size_t(k)].tangent(1)))),0.0,1.0)));
        if(a.contact.valid && b.contact.valid)
            worst=std::max(worst,std::acos(std::clamp(std::fabs(dot(a.contact.normal,b.contact.normal)),0.0,1.0)));
        if(worst>0.5*kPi/180)
            out.notes.push_back("al vertice fra i tratti "+std::to_string(k+1)+" e "+std::to_string(next+1)
                +" bordo e piani tangenti non sono compatibili ("+degrees(worst)+" gradi): posizione e G1 esatte richiedono una modifica della geometria");
        else if (a.contact.valid && b.contact.valid && a.continuity >= 2 && b.continuity >= 2) {
            // Le due seconde forme devono coincidere in un riferimento comune.
            const Vec3 n = a.contact.normal;
            const Vec3 t = normalized(a.contact.finTangent - dot(a.contact.finTangent, n) * n);
            const Vec3 j = cross(n, t);
            const double orientation = dot(n, b.contact.normal) < 0.0 ? -1.0 : 1.0;
            const auto jump = [&](const Vec3 &direction) {
                return a.contact.normalSecond(direction) - orientation * b.contact.normalSecond(direction);
            };
            const double tt = jump(t), jj = jump(j);
            const double tj = 0.5 * (jump(t + j) - tt - jj);
            const double deviation = std::fabs(0.5 * (tt + jj)) + std::hypot(0.5 * (tt - jj), tj);
            if (deviation * width > 0.01)
                out.notes.push_back("al vertice fra i tratti " + std::to_string(k + 1) + " e " + std::to_string(next + 1)
                    + " le curvature dei supporti differiscono di " + std::to_string(deviation) + " 1/mm: continuita' G2 approssimata");
        }
    }

    // Rete direzionale originale dal bordo della faccia scelta al primo
    // bordo opposto. Trasporta la seconda forma fondamentale lungo il flusso
    // del supporto, senza extrapolarne la superficie o cambiare i bordi/G1.
    // E' un obiettivo di forma globale, distinto dai contatti obbligatori.
    struct ShapeSection { Sample start; double length; };
    std::vector<ShapeSection> shapeSections;
    if (options.shapeContact >= 0 && options.shapeWeight > 0.0) {
        if (shapeFace < 0 || faceContinuities[std::size_t(shapeFace)] == 0)
            throw std::domain_error("riempimento: la faccia guida della forma richiede un contatto G1/G2 valido");
        for (int k = 0; k < pieceCount; ++k) {
            cancellationPoint();
            if (pieceContact[std::size_t(k)] != shapeFace) continue;
            for (int i = 1; i < 96; ++i) {
                const Sample start = boundarySample(k, i / 96.0);
                if (!start.contact.valid || norm(start.inward) == 0.0) continue;
                const Sample middle = boundarySample(k, 0.5);
                const Vec3 tangent = normalized(loop[std::size_t(k)].tangent(0.5));
                Vec3 flow = std::fabs(dot(normalized(middle.contact.su), tangent)) < std::fabs(dot(normalized(middle.contact.sv), tangent)) ? middle.contact.su : middle.contact.sv;
                Vec2 direction(dot(flow, frame.xDir()), dot(flow, frame.yDir()));
                if (norm(direction) < 1e-8) continue;
                direction = normalized(direction);
                if (dot(direction, middle.inward) < 0) direction = -direction;
                if (dot(direction, start.inward) <= 1e-4) continue;
                double best = std::numeric_limits<double>::infinity();
                Sample end;
                for (int j = 0; j < pieceCount; ++j) {
                    if (j == k) continue;
                    const Piece &edge = loop[std::size_t(j)];
                    const auto side = [&](double t) { const Vec2 p = project(edge.at(t)) - start.uv; return direction.x() * p.y() - direction.y() * p.x(); };
                    for (int n = 0; n < 96; ++n) {
                        double a = n / 96.0, b = (n + 1) / 96.0, fa = side(a), fb = side(b);
                        if (fa * fb > 0.0) continue;
                        if (std::fabs(fa) + std::fabs(fb) < 1e-12 * width) continue;
                        for (int step = 0; step < 40; ++step) {
                            const double m = (a + b) * 0.5, fm = side(m);
                            if (fa * fm <= 0.0) b = m; else { a = m; fa = fm; }
                        }
                        const Sample hit = boundarySample(j, (a + b) * 0.5);
                        const double distance = dot(hit.uv - start.uv, direction);
                        if (distance > 1e-5 * width && distance < best) { best = distance; end = hit; }
                    }
                }
                if (!std::isfinite(best)) continue;
                Sample oriented = start; oriented.inward = direction;
                shapeSections.push_back({oriented, best});
            }
        }
        if (shapeSections.empty()) throw std::domain_error("riempimento: nessuna sezione interna valida dalla faccia guida della forma");
        out.notes.push_back("forma interna guidata dalla faccia di riferimento; gli altri contatti conservano i vincoli richiesti");
    }

    // Verso della faccia: la normale come quella delle facce adiacenti (le
    // loro fin percorrono il bordo comune al contrario).
    int agree = 0, disagree = 0;
    for (int k = 0; k < pieceCount; ++k) {
        cancellationPoint();
        if (pieceContact[k] < 0 || faces[pieceContact[k]].freeProfile()) continue;
        const Sample sample = boundarySample(k, 0.5);
        if (!sample.contact.valid) continue;
        (dot(sample.contact.finTangent, loop[std::size_t(k)].tangent(0.5)) < 0.0 ? agree : disagree) += 1;
    }
    const bool flip = disagree > agree;
    const double sign = flip ? -1.0 : 1.0;

    // Conflitti tra le guide e la tangenza nei punti in cui arrivano sul bordo.
    if (maximumContinuity > 0)
        for (std::size_t g = 0; g < guides.size(); ++g) {
            cancellationPoint();
            double worst = 0.0;
            for (int end = 0; end < 2; ++end) {
                const PathSegment &guide = guides[g];
                const double t = end == 0 ? guide.range.lo : guide.range.hi;
                Vec3 d[2];
                guide.curve->evaluate(t, 1, d);
                for (int k = 0; k < pieceCount; ++k) {
                    const int c = pieceContact[std::size_t(k)];
                    if (c < 0) continue;
                    const Piece &piece = loop[std::size_t(k)];
                    const auto projection = projectPoint(*piece.curve, d[0], piece.range);
                    if (projection.distance > match) continue;
                    const ContactPoint contact = faces[std::size_t(c)].at(d[0], scale, faces[c].freeProfile()
                        ? piece.curve->derivative(projection.parameter) : Vec3());
                    if (!contact.valid || !(norm(d[1]) > 0.0)) continue;
                    worst = std::max(worst, std::asin(std::min(1.0, std::fabs(dot(normalized(d[1]), contact.normal)))));
                    break;
                }
            }
            if (worst > 0.5 * kPi / 180.0)
                out.notes.push_back("la curva guida " + std::to_string(g + 1) + " arriva sul bordo a " + degrees(worst)
                                    + " gradi dal piano tangente della faccia adiacente: guida e tangenza non sono compatibili");
        }

    // Se tutti i piani tangenti ammettono una pendenza finita, si risolve
    // soltanto h(u,v): S = O + u X + v Y + h N. La proiezione e' identita'
    // anche fra i campioni. I contatti quasi verticali mantengono il percorso
    // parametrico 3D, necessario per esempio per i tappi cilindrici.
    bool graph = !lifted;
    const unsigned quota = detail::RebuildScope::reserved();
    std::vector<double> probes;
    for (int i = 0; i <= 64; ++i) probes.push_back(i / 64.0);
    for (int k = 0; k < pieceCount; ++k)
        for (const Sample &s : samplePiece(k, probes, quota)) {
            if (s.contact.valid && (std::fabs(dot(s.contact.normal, normal)) < 0.05
                || dot(s.contact.continuation, s.inward.x() * frame.xDir() + s.inward.y() * frame.yDir()) <= 0.0)) graph = false;
        }
    const auto measureContinuity = [&](const Surface &candidate, double h, FillReport &report, unsigned reserved) {
        for (int k = 0; k < pieceCount; ++k) {
            cancellationPoint();
            if (pieceContact[std::size_t(k)] < 0) continue;
            auto samples=pieceSamples(loop[std::size_t(k)],h/2);
            for(int i=0;i<=64;++i)samples.push_back(i/64.0);
            std::sort(samples.begin(),samples.end());
            samples.erase(std::unique(samples.begin(),samples.end()),samples.end());
            for (const Sample &s : samplePiece(k, samples, reserved)) {
                if (!s.contact.valid) continue;
                Vec3 d[9];
                candidate.evaluate(s.uv.x(), s.uv.y(), 2, d);
                const Vec3 su = d[Surface::derivativeIndex(1, 0, 2)], sv = d[Surface::derivativeIndex(0, 1, 2)];
                const Vec3 n = cross(su, sv);
                if (!(norm(n) > 0.0)) continue;
                const Vec3 nf = sign * normalized(n);
                report.tangentAngle = std::max(report.tangentAngle, std::acos(std::clamp(std::fabs(dot(nf, s.contact.normal)), 0.0, 1.0)));
                if (s.continuity >= 2) {
                    const double du = s.inward.x(), dv = s.inward.y();
                    const Vec3 first = du * su + dv * sv;
                    const Vec3 second = du * du * d[Surface::derivativeIndex(2, 0, 2)] + 2.0 * du * dv * d[Surface::derivativeIndex(1, 1, 2)]
                                      + dv * dv * d[Surface::derivativeIndex(0, 2, 2)];
                    if (squaredNorm(first) > 0.0)
                        report.curvatureDeviation = std::max(report.curvatureDeviation, std::fabs((dot(second, s.contact.normal) - s.contact.normalSecond(first)) / squaredNorm(first)));
                }
            }
        }
    };

    // Soluzione su griglie sempre piu' fitte.
    const auto fit = [&](int spans, bool &graph, FillReport &out, unsigned reserved) -> std::shared_ptr<BSplineSurface> {
        cancellationPoint();
        const int uSpans = std::max(4, int(std::lround(spans * (u1 - u0) / width))), vSpans = std::max(4, int(std::lround(spans * (v1 - v0) / width)));
        const Grid grid(u0, u1, uSpans, v0, v1, vSpans);
        const double h = grid.h;
        std::vector<Sample> edgeSamples, guideSamples;
        for (int k = 0; k < pieceCount; ++k) {
            cancellationPoint();
            const auto part = samplePiece(k, pieceSamples(loop[std::size_t(k)], h), reserved);
            edgeSamples.insert(edgeSamples.end(), part.begin(), part.end());
        }
        // Ricontrolla anche i campioni della griglia raffinata: un contatto
        // ripido molto localizzato puo' sfuggire alla preselezione a 64 punti.
        for (const Sample &s : edgeSamples)
            if (s.contact.valid && (std::fabs(dot(s.contact.normal, normal)) < 0.05
                || dot(s.contact.continuation, s.inward.x() * frame.xDir() + s.inward.y() * frame.yDir()) <= 0.0)) graph = false;
        if (!graph && !shapeSections.empty()) throw std::domain_error("riempimento: il controllo direzionale richiede un contorno e contatti proiettabili");
        // Nel dominio a corde il fit è vettoriale. Limita la variazione di
        // curvatura fra i bordi verticali senza imporre un grafico piano.
        const double variation = lifted  ? .001 * width * width
                                 : graph ? std::pow(0.15 * width * (out.contactPieces ? 1.0 : options.influence), 2)
                                         : 0.0;
        if (options.guideWeight > 0.0)
            for (const PathSegment &guide : guides) {
                const int count = std::max(8, int(std::ceil(4.0 * arcLength(*guide.curve, guide.range) / h)));
                for (int i = 0; i <= count; ++i) {
                    Sample sample;
                    sample.point = guide.curve->point(guide.range.lo + guide.range.length() * i / count);
                    sample.uv = project(sample.point);
                    sample.weight = options.guideWeight * guideFade(sample.uv);
                    guideSamples.push_back(sample);
                }
            }

        // Sul percorso 3D i quattro aggiornamenti G2 cambiano solo i termini
        // noti. La griglia, i pesi e le righe delle derivate restano invariati.
        std::optional<BandMatrix> g2Factor;
        // Dati: contorno (peso 1), guide, derivate trasversali.
        const auto assemble = [&](const std::vector<Vec3> *second, const Surface *metric = nullptr, double fairing = 0.0) {
            NormalSystem system(grid);
            struct Constraint { Row row; Vec3 target; double weight; };
            const auto target = [&](const Vec3 &value, bool position = false) {
                return graph ? Vec3(0, 0, dot(value - (position ? center : Vec3()), normal)) : value;
            };
            std::vector<Constraint> hard;
            const auto addHard = [&](const Row &r, const Vec3 &t, double w, bool p = false) {
                const Vec3 local = target(t, p);
                system.add(r, local, w, p);
                hard.push_back({r, local, w});
            };
            const double boundaryWeight = lifted ? kBoundaryWeight * kBoundaryWeight : graph ? kBoundaryWeight : 1.0;
            for (const Sample &s : edgeSamples) addHard(rowAt(grid, s.uv.x(), s.uv.y(), {{0, 0, 1.0}}), s.point, boundaryWeight, true);
            for (const Sample &s : guideSamples) {
                const Row row = rowAt(grid, s.uv.x(), s.uv.y(), {{0, 0, 1.0}});
                if (s.weight >= 1.0) addHard(row, s.point, s.weight, true);
                else system.add(row, target(s.point, true), s.weight, true);
            }
            for (std::size_t i = 0; i < edgeSamples.size(); ++i) {
                const Sample &s = edgeSamples[i];
                if (!s.contact.valid) continue;
                const double du = s.inward.x(), dv = s.inward.y();
                addHard(rowAt(grid, s.uv.x(), s.uv.y(), {{1, 0, du}, {0, 1, dv}}), s.transverse, kTangentWeight * h * h);
                if (graph && !second) {
                    // In G1 la curvatura del supporto suggerisce la forma; e'
                    // un obiettivo morbido, distinto dal vincolo G2 richiesto.
                    // La proiezione di S_dd e' nulla: n.S_dd = (n.N) h_dd.
                    const Vec3 curvature = s.contact.normalSecond(s.transverse) / dot(s.contact.normal, normal) * normal;
                    if (pieceContact[std::size_t(s.piece)] == shapeFace && options.shapeWeight > 0.0 && s.cornerFade > 0.999)
                        addHard(rowAt(grid,s.uv.x(),s.uv.y(),{{2,0,du*du},{1,1,2*du*dv},{0,2,dv*dv}}),curvature,kTangentWeight*h*h*h*h);
                    else
                    system.add(rowAt(grid, s.uv.x(), s.uv.y(), {{2, 0, du * du}, {1, 1, 2.0 * du * dv}, {0, 2, dv * dv}}), target(curvature), kCurvatureBias * s.influence * s.cornerFade * h * h * h * h);
                }
                if (second && s.continuity>=2)
                    system.add(rowAt(grid, s.uv.x(), s.uv.y(), {{2, 0, du * du}, {1, 1, 2.0 * du * dv}, {0, 2, dv * dv}}), target((*second)[i]), kTangentWeight * h * h * h * h);
                if (graph && s.cornerFade > 0.0) {
                    // L'influenza e' locale al supporto: ampiezza della fascia
                    // in cui si continua gradualmente il suo getto G1/G2.
                    // Obiettivi morbidi nell'interno; bordo e piano tangente
                    // restano prioritari, senza scalare la parametrizzazione.
                    const double nz = dot(s.contact.normal, normal);
                    const Vec2 gradient(-dot(s.contact.normal, frame.xDir()) / nz, -dot(s.contact.normal, frame.yDir()) / nz);
                    const Vec3 firstU = frame.xDir() + gradient.x() * normal, firstV = frame.yDir() + gradient.y() * normal;
                    const double huu = s.contact.normalSecond(firstU) / nz, hvv = s.contact.normalSecond(firstV) / nz;
                    const double huv = 0.5 * (s.contact.normalSecond(firstU + firstV) / nz - huu - hvv);
                    const Vec2 gradientChange(huu * du + huv * dv, huv * du + hvv * dv);
                    const double secondNormal = s.contact.normalSecond(s.transverse);
                    // Quando ci sono guide che descrivono la forma, il getto
                    // quadratico resta un suggerimento locale (rotazione
                    // normale circa 0.05 rad), non sostituisce quelle curve.
                    // Senza guide l'ampiezza e' il controllo di forma richiesto
                    // dall'utente; il campo resta morbido e limitato al trim.
                    const double metric = 1.0 + squaredNorm(gradient);
                    const double normalRate = std::sqrt(std::max(0.0, squaredNorm(gradientChange) / metric
                        - std::pow(dot(gradient, gradientChange), 2) / (metric * metric)));
                    const double jetLimit = 0.05 / std::max(normalRate, 1e-12 / width);
                    const double naturalBand = std::min(0.10 * width, jetLimit);
                    const double shapeBand = pieceContact[std::size_t(s.piece)] == shapeFace && options.shapeWeight > 0.0 ? 1.0+2.0*std::min(options.shapeWeight,10.0) : 1.0;
                    const double requestedBand = std::min(naturalBand * s.influence * shapeBand, 0.4 * width);
                    const double band = !hasShapeGuides ? requestedBand : std::min(requestedBand, jetLimit);
                    const int count = std::clamp(int(std::ceil(band / h)), 2, 16);
                    const double curvature = secondNormal / dot(s.contact.normal, normal);
                    const double slope = dot(s.transverse, normal);
                    for (int j = 0; j < count; ++j) {
                        const double fraction = (j + 0.5) / count;
                        const double offset = fraction * band;
                        const Vec2 uv = s.uv + offset * s.inward;
                        if (trimUV.winding(uv) == 0) continue;
                        // Attenua in C1 verso gli altri bordi; una soglia netta
                        // nella fascia creava un cambio brusco nell'interno.
                        double clearance = std::clamp((trimUV.nearest(uv) / offset - 0.25) / 0.75, 0.0, 1.0);
                        clearance = clearance * clearance * (3.0 - 2.0 * clearance);
                        const double fade = (1.0 - fraction) * (1.0 - fraction) * clearance;
                        // Dove esistono guide di forma, la continuazione locale
                        // rimane secondaria: il getto quadratico non descrive
                        // necessariamente la curvatura variabile delle guide.
                        const double profileField = pieceContact[std::size_t(s.piece)] == shapeFace ? 1.0+4.0*std::min(options.shapeWeight,10.0) : 1.0;
                        const double weight = 0.02 * profileField * (hasShapeGuides ? 0.02 : 1.0) * s.cornerFade * fade / count;
                        // Posizione e pendenza derivano dallo stesso getto:
                        // una fascia di sole derivate lasciava deriva di quota
                        // tra campi concorrenti, con creste nell'interno.
                        const Vec3 planar = du * frame.xDir() + dv * frame.yDir();
                        const Vec3 position = s.point + offset * planar + (offset * slope + 0.5 * offset * offset * curvature) * normal;
                        system.add(rowAt(grid, uv.x(), uv.y(), {{0, 0, 1.0}}), target(position, true), 0.1 * weight);
                        // Trasporta il piano tangente completo, inclusa la
                        // curvatura mista: il solo verso trasversale lasciava
                        // libera la componente lungo il bordo, creando creste.
                        const Vec2 wanted = gradient + offset * gradientChange;
                        system.add(rowAt(grid, uv.x(), uv.y(), {{1, 0, 1.0}}), target(wanted.x() * normal), weight * h * h);
                        system.add(rowAt(grid, uv.x(), uv.y(), {{0, 1, 1.0}}), target(wanted.y() * normal), weight * h * h);
                    }
                }
            }
            if (graph && !shapeSections.empty()) {
                for (const ShapeSection &section : shapeSections) {
                    const ContactPoint &contact = section.start.contact;
                    const double nz = dot(contact.normal, normal);
                    const Vec2 gradient(-dot(contact.normal, frame.xDir()) / nz, -dot(contact.normal, frame.yDir()) / nz);
                    const Vec3 tangent3 = contact.finTangent;
                    const Vec2 profile = normalized(Vec2(dot(tangent3, frame.xDir()), dot(tangent3, frame.yDir())));
                    const Vec2 flow = section.start.inward;
                    const Vec3 T = profile.x()*frame.xDir()+profile.y()*frame.yDir()+dot(profile,gradient)*normal;
                    const Vec3 D = flow.x()*frame.xDir()+flow.y()*frame.yDir()+dot(flow,gradient)*normal;
                    const double tt = contact.normalSecond(T)/nz, dd = contact.normalSecond(D)/nz;
                    const double td = 0.5*(contact.normalSecond(T+D)-contact.normalSecond(T)-contact.normalSecond(D))/nz;
                    const int count = std::clamp(int(std::ceil(section.length / h)), 8, 48);
                    for (int i = 1; i < count; ++i) {
                        const double t = double(i)/count;
                        const Vec2 uv = section.start.uv+(t*section.length)*flow;
                        if (trimUV.winding(uv)==0) continue;
                        const double fade = (1-t)*(1-t)*(1+2*t);
                        const double weight = 0.5*options.shapeWeight*section.start.cornerFade*fade/count*(hasShapeGuides?0.02:1.0)*h*h*h*h;
                        system.add(rowAt(grid,uv.x(),uv.y(),{{2,0,profile.x()*profile.x()},{1,1,2*profile.x()*profile.y()},{0,2,profile.y()*profile.y()}}),Vec3(0,0,tt),weight);
                        system.add(rowAt(grid,uv.x(),uv.y(),{{2,0,flow.x()*flow.x()},{1,1,2*flow.x()*flow.y()},{0,2,flow.y()*flow.y()}}),Vec3(0,0,dd),weight);
                        system.add(rowAt(grid,uv.x(),uv.y(),{{2,0,profile.x()*flow.x()},{1,1,profile.x()*flow.y()+profile.y()*flow.x()},{0,2,profile.y()*flow.y()}}),Vec3(0,0,td),0.25*weight);
                    }
                }
            }
            const double smoothing = lifted ? .003 : graph ? kFairSmoothing : kSmoothing;
            const auto [energyTrace, alpha] = addEnergy(grid, system, smoothing, variation, fairing);
            if (metric) addGraphCurvatureEnergy(grid, system, *metric, normal, width, 25.0 * fairing * alpha, trimUV);
            for (int i = 0; i < system.matrix.size(); ++i) system.matrix.at(i, i) += 1e-12 * alpha * energyTrace / system.matrix.size();
            const BandMatrix &original = system.matrix;
            const bool reuse = second && !graph && !metric && fairing == 0.0;
            std::optional<BandMatrix> localFactor;
            auto &factor = reuse ? g2Factor : localFactor;
            if (!factor) {
                factor.emplace(original);
                if (!factor->factor()) throw std::domain_error("riempimento: sistema dei vincoli non risolvibile");
            }
            std::vector<Vec3> poles(std::size_t(grid.nu * grid.nv));
            // Tre termini noti indipendenti condividono la stessa fattorizzazione.
            const bool parallelAxes = system.matrix.size() >= (lifted ? 80 : 512);
            parallelFor(graph ? 1 : 3, parallelAxes ? threadCount(0) : 1, [&](std::size_t axis) {
                const int c = graph ? 2 : int(axis);
                // Pesi molto diversi (contorno ed energia): due passi di raffinamento iterativo.
                std::vector<double> x = system.rhs[c];
                factor->solve(x);
                if (graph || lifted) {
                    // Aggiornamenti del termine duale, con la stessa matrice
                    // fattorizzata. Aumentano la priorita' di bordo e G1 senza
                    // annullare l'energia di forma. Numero limitato di passi;
                    // gli scarti reali sono comunque verificati e riportati.
                    std::vector<double> dual = system.rhs[c];
                    for (int iteration = 0; iteration < kConstraintSteps; ++iteration) {
                        for (const Constraint &constraint : hard) {
                            double value = 0;
                            for (int a = 0; a < (kDegree + 1) * (kDegree + 1); ++a) value += constraint.row.value[a] * x[constraint.row.index[a]];
                            for (int a = 0; a < (kDegree + 1) * (kDegree + 1); ++a) dual[constraint.row.index[a]] += constraint.weight * constraint.row.value[a] * (constraint.target[c] - value);
                        }
                        x = dual;
                        factor->solve(x);
                    }
                    system.rhs[c] = dual;
                }
                for (int step = 0; step < 2; ++step) {
                    std::vector<double> r = original.multiply(x);
                    for (std::size_t i = 0; i < r.size(); ++i) r[i] = system.rhs[c][i] - r[i];
                    factor->solve(r);
                    for (std::size_t i = 0; i < r.size(); ++i) x[i] += r[i];
                }
                for (std::size_t i = 0; i < poles.size(); ++i) poles[i][c] = x[i];
            }, reserved);
            if (graph) {
                for (int i = 0; i < grid.nu; ++i)
                    for (int j = 0; j < grid.nv; ++j) {
                        // Ascisse di Greville: rappresentano esattamente u e v.
                        double u = 0.0, v = 0.0;
                        for (int k = 1; k <= kDegree; ++k) {
                            u += grid.uKnots[std::size_t(i + k)] / kDegree;
                            v += grid.vKnots[std::size_t(j + k)] / kDegree;
                        }
                        Vec3 &p = poles[std::size_t(i * grid.nv + j)];
                        p = frame.toGlobal(Vec3(u, v, p.z()));
                    }
            }
            return std::make_shared<BSplineSurface>(kDegree, kDegree, grid.uKnots, grid.vKnots, grid.nu, grid.nv, std::move(poles));
        };
        auto surface = assemble(nullptr);
        std::vector<Vec3> second;
        if (out.curvaturePieces > 0) {
            // G2: sul grafico S_dd ha solo la componente N, quindi il target
            // e' diretto. Nel percorso 3D la parte tangente segue la soluzione
            // corrente, mentre quella normale e' fissata dal supporto.
            second.resize(edgeSamples.size());
            for (int iteration = 0; iteration < (graph ? 1 : 4); ++iteration) {
                for (std::size_t i = 0; i < edgeSamples.size(); ++i) {
                    const Sample &s = edgeSamples[i];
                    if (!s.contact.valid || s.continuity<2) continue;
                    Vec3 d[9];
                    surface->evaluate(s.uv.x(), s.uv.y(), 2, d);
                    const double du = s.inward.x(), dv = s.inward.y();
                    const Vec3 current = du * du * d[Surface::derivativeIndex(2, 0, 2)] + 2.0 * du * dv * d[Surface::derivativeIndex(1, 1, 2)]
                                       + dv * dv * d[Surface::derivativeIndex(0, 2, 2)];
                    const Vec3 n = s.contact.normal;
                    second[i] = graph ? s.contact.normalSecond(s.transverse) / dot(n, normal) * normal
                                      : current - dot(current, n) * n + s.contact.normalSecond(s.transverse) * n;
                }
                surface = assemble(&second);
            }
        }

        // Scarti sui punti di mezzo dei campioni.
        const auto measureBoundary = [&](const Surface &candidate) {
            double boundaryError = 0.0;
            for (int k = 0; k < pieceCount; ++k) {
                cancellationPoint();
                for(double s : pieceSamples(loop[std::size_t(k)],h,true)) {
                    const Vec3 p = loop[std::size_t(k)].at(s);
                    const Vec2 q = uvAt(k,s);
                    boundaryError = std::max(boundaryError, distance(candidate.point(q.x(), q.y()), p));
                }
            }
            return boundaryError;
        };
        const double boundaryError = measureBoundary(*surface);
        const auto measureGuides = [&](const Surface &candidate) {
            double guideError = 0.0, blendError = 0.0;
            for (const PathSegment &guide : guides) {
                cancellationPoint();
                const int count = 2 * std::max(8, int(std::ceil(4.0 * arcLength(*guide.curve, guide.range) / h)));
                for (int i = 0; i < count; ++i) {
                    const Vec3 p = guide.curve->point(guide.range.lo + guide.range.length() * (i + 0.5) / count);
                    const Vec2 q = project(p);
                    // Distanza dalla superficie: il punto con gli stessi parametri e' solo un limite superiore.
                    const SurfaceProjection near = projectPoint(candidate, p);
                    const double gap = std::min(near.distance, distance(candidate.point(q.x(), q.y()), p));
                    if (guideFade(q) >= 1.0) guideError = std::max(guideError, gap);
                    else blendError = std::max(blendError, gap);
                }
            }
            return std::pair{guideError, blendError};
        };
        out.boundaryDeviation = boundaryError;
        std::tie(out.guideDeviation, out.guideBlendDeviation) = measureGuides(*surface);
        out.spans = spans;
        const bool guidesOk = options.guideWeight <= 0.0 || guides.empty() || out.guideDeviation <= tolerance;
        if ((boundaryError <= tolerance && guidesOk) || spans >= options.maxSpans) {
            measureContinuity(*surface, h, out, reserved);
            if (graph && !hasShapeGuides && shapeSections.empty()) {
                double steepness = 0.0;
                for (const Sample &s : edgeSamples)
                    if (s.contact.valid)
                        steepness = std::max(steepness, std::clamp((0.5 - std::fabs(dot(s.contact.normal, normal))) / 0.25, 0.0, 1.0));
                if (steepness > 0.0) {
                    auto candidate = surface;
                    const auto *curvature = second.empty() ? nullptr : &second;
                    for (int i = 0; i < 3; ++i)
                        candidate = assemble(curvature, candidate.get(), steepness);
                    FillReport fair;
                    fair.boundaryDeviation = measureBoundary(*candidate);
                    measureContinuity(*candidate, h, fair, reserved);
                    // La forma interna e' secondaria rispetto ai contatti misurati.
                    // Per G2 la soglia assoluta scala con il raggio caratteristico.
                    const double curvatureAllowance = std::max(0.012 / width, 1.03 * out.curvatureDeviation);
                    if (fair.boundaryDeviation <= std::max(tolerance, 1.02 * out.boundaryDeviation)
                        && fair.tangentAngle <= std::max(0.01 * kPi / 180.0, 1.02 * out.tangentAngle)
                        && fair.curvatureDeviation <= curvatureAllowance) {
                        surface = std::move(candidate);
                        out.boundaryDeviation = fair.boundaryDeviation;
                        out.tangentAngle = fair.tangentAngle;
                        out.curvatureDeviation = fair.curvatureDeviation;
                        std::tie(out.guideDeviation, out.guideBlendDeviation) = measureGuides(*surface);
                    }
                }
            }
            return surface;
        }
        return {};
    };

    std::shared_ptr<BSplineSurface> surface;
    for (int spans = std::min(8, options.maxSpans); !surface; spans = std::min(options.maxSpans, 2 * spans)) {
        // Sulle corde il fit è sempre 3D e ogni livello riparte dai dati
        // originali. Se lo scarto è ancora grande, anticipa l'ultima
        // griglia mentre si controlla la penultima, con tre assi per fit.
        // Limita il picco di memoria al caso standard (96 campate). La
        // griglia meno fitta ha sempre priorità, anche in caso di errore.
        if (lifted && spans >= 32 && spans < options.maxSpans
            && 2 * spans >= options.maxSpans && options.maxSpans <= 96
            && out.boundaryDeviation > 8 * tolerance && !parallelDepth && threadCount(0) >= 6) {
            FillReport fine = out;
            std::shared_ptr<BSplineSurface> candidate;
            std::exception_ptr failure;
            parallelFor(2, 2, [&](std::size_t level) {
                if (!level) {
                    surface = fit(spans, graph, out, 3);
                } else {
                    bool fineGraph = false;
                    try {
                        candidate = fit(options.maxSpans, fineGraph, fine, 3);
                    } catch (...) {
                        failure = std::current_exception();
                    }
                }
            });
            cancellationPoint();
            if (!surface) {
                if (failure) std::rethrow_exception(failure);
                surface = std::move(candidate);
                out = std::move(fine);
            }
        } else {
            surface = fit(spans, graph, out, quota);
        }
    }

    // Il B-rep puo' essere valido lungo gli edge e avere comunque una punta
    // o una piega interna. Controllo separato, sul dominio rifilato, con nove
    // campioni interni per ogni cella della griglia finale; non sulla mesh.
    const auto uBreaks = surface->uBreakpoints(surface->uDomain());
    const auto vBreaks = surface->vBreakpoints(surface->vDomain());
    // Su ogni riga V solo i lati che attraversano l'ordinata contano
    // per il winding. Stesso intervallo semiaperto e stesso prodotto
    // vettoriale anche sui vertici, senza calcolare ascisse arrotondate.
    const auto workers = uBreaks.size() * vBreaks.size() > 512 ? std::min(16u, threadCount(0)) : 1;
    parallelFor(vBreaks.size() - 1, workers, [&](std::size_t row) {
        const auto j = row + 1;
        std::vector<std::size_t> crossing;
        for (double fv : {0.2, 0.5, 0.8}) {
            const double v = vBreaks[j - 1] + fv * (vBreaks[j] - vBreaks[j - 1]);
            crossing.clear();
            for (std::size_t k = 0; k < polygon.size(); ++k) {
                cancellationPoint();
                const auto &a = polygon[k], &b = polygon[(k + 1) % polygon.size()];
                if ((a.y() <= v) != (b.y() <= v)) crossing.push_back(k);
            }
            for (std::size_t i = 1; i < uBreaks.size(); ++i)
                for (double fu : {0.2, 0.5, 0.8}) {
                    cancellationPoint();
                    const Vec2 uv(uBreaks[i - 1] + fu * (uBreaks[i] - uBreaks[i - 1]), v);
                    int count = 0;
                    for (auto k : crossing) {
                        const auto &a = polygon[k], &b = polygon[(k + 1) % polygon.size()];
                        if (a.y() <= v) {
                            if (cross(b - a, uv - a) > 0) ++count;
                        } else if (cross(b - a, uv - a) < 0) --count;
                    }
                    if (!count) continue;
                    Vec3 d[4];
                    surface->evaluate(uv.x(), uv.y(), 1, d);
                    for (const Vec3 &value : d)
                        for (int c = 0; c < 3; ++c)
                            if (!std::isfinite(value[c])) throw std::domain_error("riempimento: superficie non finita nell'interno");
                    const Vec3 su = d[Surface::derivativeIndex(1, 0, 1)], sv = d[Surface::derivativeIndex(0, 1, 1)];
                    const double jacobian = dot(cross(su, sv), normal);
                    const double threshold = 1e-12 * norm(su) * norm(sv);
                    if (!(jacobian > threshold))
                        throw std::domain_error("riempimento: superficie ripiegata o degenere nell'interno; "
                                                "i vincoli non sono compatibili con la proiezione sul piano medio");
                }
        }
    }, quota);
    if (foldsBack)
        out.notes.push_back("in qualche punto la faccia adiacente prosegue verso l'esterno del contorno (visto dalla sua normale media): "
                            "la tangenza obbliga la superficie a ripiegarsi");
    if(maximumContinuity>0 && out.tangentAngle>0.5*kPi/180)
        out.notes.push_back("la tangenza ottenuta si discosta di "+degrees(out.tangentAngle)
            +" gradi dalle facce adiacenti: risultato approssimato");
    if (out.boundaryDeviation > tolerance)
        out.notes.push_back("il contorno resta a " + std::to_string(out.boundaryDeviation) + " mm dalla superficie (edge tolleranti)");

    // Lamina: gli edge sono le curve del contorno, nell'ordine del contorno.
    detail::RawModel model;
    detail::RawFace face;
    face.surface = surface;
    face.sense = !flip;
    std::vector<detail::RawFin> fins;
    for (int k = 0; k < pieceCount; ++k) model.points.push_back(loop[std::size_t(k)].start());
    for (int k = 0; k < pieceCount; ++k) {
        cancellationPoint();
        const Piece &piece = loop[std::size_t(k)];
        detail::RawEdge edge;
        const int a = k, b = (k + 1) % pieceCount;
        edge.start = piece.forward ? a : b;
        edge.end = piece.forward ? b : a;
        edge.curve = piece.curve;
        edge.hasRange = true;
        edge.range = piece.range;
        // SP-curve: la proiezione della curva sul piano dei parametri, nello
        // stesso parametro (i campioni sono stati presi cosi'). Proiettare i
        // punti sulla superficie potrebbe trovare la parte prolungata oltre il bordo.
        CurvePtr<2> pcurve;
        if (arch[k]) {
            const Vec2 a = uvAt(k, piece.forward ? 0. : 1.), b = uvAt(k, piece.forward ? 1. : 0.);
            pcurve = std::make_shared<BSplineCurve<2>>(
                1, std::vector<double>{piece.range.lo, piece.range.lo, piece.range.hi, piece.range.hi}, std::vector<Vec2>{a, b});
        } else
            pcurve = projectCurveAffine(piece.curve, piece.range, frame);
        if (!pcurve) {
            // Angular conics and unknown procedural curves retain the legacy
            // sampled fit; a conic-to-NURBS conversion changes the parameter.
            std::vector<double> breaks = piece.curve->breakpoints(piece.range);
            breaks.erase(std::remove_if(breaks.begin(), breaks.end(), [&](double t) {
                return t <= piece.range.lo || t >= piece.range.hi;
            }), breaks.end());
            const auto planar = fitCurve([&](double t) {
                const Vec2 q = project(piece.curve->point(t));
                return Vec3(q.x(), q.y(), 0.0);
            }, piece.range, breaks, 1e-10 * scale);
            std::vector<Vec2> poles2;
            for (const Vec3 &pole : planar->poles()) poles2.emplace_back(pole.x(), pole.y());
            pcurve = std::make_shared<BSplineCurve<2>>(planar->degree(), planar->knots(), std::move(poles2));
        }
        const double gap = pcurveDeviation(*surface, *piece.curve, *pcurve, piece.range);
        fins.push_back(detail::RawFin(int(model.edges.size()), piece.forward, pcurve, std::max(gap, 1e-12)));
        model.edges.push_back(edge);
    }
    if (flip) {
        // Normale della faccia opposta a quella della superficie: il loop gira al contrario.
        std::reverse(fins.begin(), fins.end());
        for (detail::RawFin &fin : fins) fin.sense = !fin.sense;
    }
    face.loops.push_back(fins);
    model.faces.push_back(face);
    Body result=detail::assembleBody(model,false,&out.notes);
    if(labels)*labels={{"patch"}};
    return result;
}

}

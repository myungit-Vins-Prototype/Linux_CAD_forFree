#include "fk_boundary.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>

#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_curve_algo.h"
#include "fk_curve_fit_bounds.h"
#include "fk_exchange.h"
#include "fk_nurbs.h"
#include "fk_offset.h"
#include <limits>

namespace ForgeCad::Kernel {
namespace {

// Un tratto del contorno nel verso del contorno: s in [0, 1] dall'inizio alla fine.
struct Piece {
    CurvePtr<3> curve;
    Interval range;
    bool forward = true;
    double length = 0.0;

    double parameter(double s) const {
        return forward ? range.lo + s * range.length() : range.hi - s * range.length();
    }
    Vec3 at(double s) const {
        return curve->point(parameter(s));
    }
    Vec3 start() const {
        return at(0.0);
    }
    Vec3 end() const {
        return at(1.0);
    }
    // Tangente nel verso del contorno.
    Vec3 tangent(double s) const {
        Vec3 d[2];
        curve->evaluate(parameter(s), 1, d);
        return forward ? d[1] : -d[1];
    }
    // Lunghezza da s = 0 a s.
    double lengthTo(double s) const {
        if (s <= 0.0)
            return 0.0;
        if (s >= 1.0)
            return length;
        const double t = parameter(s);
        return arcLength(*curve, forward ? Interval{range.lo, t} : Interval{t, range.hi});
    }
};

// Punto del contorno: tratto e frazione s nel tratto.
struct Mark {
    int piece = 0;
    double s = 0.0;
};

// Pezzo di un lato: il tratto `piece` da s0 a s1 (s0 < s1).
struct SubPiece {
    int piece = 0;
    double s0 = 0.0, s1 = 1.0;
};

std::vector<Piece> chainLoop(const std::vector<PathSegment> &input, double tolerance) {
    std::vector<Piece> pieces;
    for (const PathSegment &segment : input) {
        if (!segment.curve || !(segment.range.length() > 0.0))
            throw std::domain_error("superficie tra curve: tratto non valido");
        Piece piece{segment.curve, segment.range, true, arcLength(*segment.curve, segment.range)};
        if (!(piece.length > tolerance))
            throw std::domain_error("superficie tra curve: tratto di lunghezza nulla");
        pieces.push_back(piece);
    }
    if (pieces.empty())
        throw std::domain_error("superficie tra curve: nessuna curva");
    std::vector<bool> used(pieces.size(), false);
    std::vector<Piece> loop{pieces.front()};
    used[0] = true;
    while (loop.size() < pieces.size()) {
        const Vec3 end = loop.back().end();
        int found = -1;
        bool forward = true;
        for (std::size_t j = 0; j < pieces.size(); ++j) {
            if (used[j])
                continue;
            const bool head = distance(pieces[j].start(), end) <= tolerance,
                       tail = distance(pieces[j].end(), end) <= tolerance;
            if (!head && !tail)
                continue;
            if (found >= 0)
                throw std::domain_error("superficie tra curve: piu' di due curve in un estremo");
            found = int(j);
            forward = head;
        }
        if (found < 0)
            throw std::domain_error("superficie tra curve: le curve non formano un contorno chiuso");
        Piece next = pieces[std::size_t(found)];
        next.forward = forward;
        used[std::size_t(found)] = true;
        loop.push_back(next);
    }
    if (distance(loop.back().end(), loop.front().start()) > tolerance)
        throw std::domain_error("superficie tra curve: le curve non formano un contorno chiuso");
    return loop;
}

// Coppia di curve resa compatibile: stessi nodi (stesso grado, stesso dominio).
void makeCompatible(BSplineCurve<3> &a, BSplineCurve<3> &b) {
    std::vector<double> values;
    for (const BSplineCurve<3> *c : {&a, &b}) {
        const std::vector<double> &k = c->knots();
        for (std::size_t i = std::size_t(c->degree()) + 1; i < std::size_t(c->poleCount()); ++i)
            values.push_back(k[i]);
    }
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    for (double u : values) {
        cancellationPoint();
        const int target = std::max(a.multiplicity(u), b.multiplicity(u));
        if (a.multiplicity(u) < target)
            a = a.insertKnot(u, target - a.multiplicity(u));
        if (b.multiplicity(u) < target)
            b = b.insertKnot(u, target - b.multiplicity(u));
    }
}

std::vector<double> greville(const BSplineCurve<3> &c) {
    const std::vector<double> &k = c.knots();
    const int p = c.degree();
    std::vector<double> result(std::size_t(c.poleCount()));
    for (int i = 0; i < c.poleCount(); ++i) {
        double sum = 0.0;
        for (int j = 1; j <= p; ++j)
            sum += k[std::size_t(i + j)];
        result[std::size_t(i)] = sum / p;
    }
    return result;
}

struct SideFit {
    std::function<Vec3(double)> value;
    CurveFitErrorBound bound;
    std::vector<double> breaks;
    std::vector<detail::CurveFitSourceSpan> maps;
};

// I bordi quartici e quintici della Loft possono richiedere migliaia di
// poli se rifittati a cubiche. Conserva direttamente il parametro affine
// quando ogni lato e' una singola Bezier polinomiale dello stesso grado.
std::vector<BSplineCurve<3>> polynomialRows(const std::vector<SideFit> &sides) {
    std::vector<BSplineCurve<3>> rows;
    for (const auto &side : sides) {
        if (!side.bound || side.maps.size() != 1)
            return {};
        const auto &map = side.maps.front();
        const auto pieces = rationalBezierPieces(*map.source, map.sourceRange);
        if (pieces.size() != 1 || pieces.front().isRational())
            return {};
        const int degree = pieces.front().degree();
        if (degree < 4 || degree > 5 || (!rows.empty() && degree != rows.front().degree()))
            return {};
        auto poles = pieces.front().poles();
        if (map.reversed)
            std::reverse(poles.begin(), poles.end());
        std::vector<double> knots(degree + 1, 0.);
        knots.insert(knots.end(), degree + 1, 1.);
        rows.emplace_back(degree, std::move(knots), std::move(poles));
    }
    return rows;
}

// FitCurve creates cubic Bezier spans with internal multiplicity3; knot
// compatibility only inserts knots to that same multiplicity. Certify the
// actual final carrier coefficients, including all assembly roundoff.
void certifyFinalRow(const BSplineCurve<3> &row, const CurveFitErrorBound &bound, double tolerance) {
    if (!bound)
        return;
    const auto &knots = row.knots();
    const auto &poles = row.poles();
    for (std::size_t i = 4; i + 4 < knots.size(); i += 3)
        if (i + 2 >= knots.size() - 4 || knots[i] != knots[i + 1] || knots[i] != knots[i + 2])
            throw std::domain_error("superficie tra curve: nodi del bordo non certificabili");
    for (int k = 3; k < row.poleCount(); ++k) {
        if (knots[k] >= knots[k + 1])
            continue;
        cancellationPoint();
        const double error = bound({knots[k], knots[k + 1]}, {poles[k - 3], poles[k - 2], poles[k - 1], poles[k]});
        cancellationPoint();
        if (!std::isfinite(error) || error > tolerance)
            throw std::domain_error("superficie tra curve: il bordo finale non rispetta la tolleranza certificata");
    }
}
Vec2 sideUV(int side, double sigma) {
    switch (side) {
    case 0:
        return {sigma, 0};
    case 1:
        return {1, sigma};
    case 2:
        return {sigma, 1};
    default:
        return {0, sigma};
    }
}

} // namespace

namespace {
using Row = std::vector<Vec3>;

// Elevazione di grado e prodotto per 4t(1-t) in base Bernstein.
// Il secondo annulla le derivate trasversali ai due vertici condivisi.
Row elevateRow(Row p, int degree) {
    for (int n = int(p.size()); n <= degree; ++n) {
        p.push_back(p.back());
        for (int i = n - 1; i > 0; --i)
            p[i] += (double(i) / n) * (p[i - 1] - p[i]);
    }
    return p;
}
Row taperRow(const Row &p) {
    const int n = int(p.size()) + 1;
    Row result(n + 1);
    for (int i = 1; i < n; ++i)
        result[i] = (4. * i * (n - i) / (n * (n - 1))) * p[i - 1];
    return result;
}
std::vector<double> unitKnots(int degree) {
    std::vector<double> knots(degree + 1, 0.);
    knots.insert(knots.end(), degree + 1, 1.);
    return knots;
}

// Costruzione comune per due lati Bézier con estremi coincidenti.
// La derivata trasversale si annulla solo ai due vertici collassati.
std::optional<Body> bridgeRows(const PathSegment &edge, const PathSegment &bridge, const Row *rows,
                               int order, double influence, double factor, double tolerance, const BoundaryProfile &other) {
    const Row &a = rows[0];
    const int q = int(a.size()) - 1;
    if (distance(a.front(), a.back()) <= tolerance) return {};
    const auto map = [&](const PathSegment &segment) {
        return detail::CurveFitSourceSpan{segment.curve, segment.range, {0, 1},
            distance(segment.curve->point(segment.range.hi), a.front()) <
            distance(segment.curve->point(segment.range.lo), a.front())};
    };
    const auto first = map(edge), last = map(bridge);
    if (!(detail::bezierPositionErrorBound(first, a) <= tolerance)) return {};
    const auto pieces = rationalBezierPieces(*bridge.curve, bridge.range);
    if (pieces.size() != 1 || pieces.front().isRational() || pieces.front().degree() > 5) return {};
    Row b = pieces.front().poles();
    if (last.reversed) std::reverse(b.begin(), b.end());
    if (distance(b.front(), a.front()) > tolerance || distance(b.back(), a.back()) > tolerance) return {};
    b.front() = a.front();
    b.back() = a.back();

    // La derivata verso l'esterno è un multiplo positivo di A-X.
    // Per G2 basta riprodurre la seconda derivata modulo il piano
    // tangente. Il fattore include pesi omogenei e larghezze dei nodi.
    const int n = order == 1 ? 3 : 5;
    const int m = std::max(q + 2 * order, int(b.size()) - 1);
    Row r(q + 1), e(q + 1);
    double width = 0., speed = 0.;
    const Row base = elevateRow(a, m), end = elevateRow(b, m);
    for (int j = 0; j <= m; ++j) width = std::max(width, distance(end[j], base[j]));
    for (int j = 0; j <= q; ++j) {
        r[j] = a[j] - rows[1][j];
        speed = std::max(speed, norm(r[j]));
        if (order == 2) e[j] = r[j] + (rows[2][j] - rows[1][j]);
    }
    if (!(width > tolerance && speed > linearResolution())) return {};
    const double h = influence * width / (n * speed);
    r = elevateRow(taperRow(r), m);
    if (order == 2) {
        e = elevateRow(taperRow(taperRow(e)), m);
    }
    Vec3 offset;
    if (other.continuity == 1) {
        if (!(other.influence > 0.) || !std::isfinite(other.influence)) return {};
        const Vec3 interior = edge.curve->point(edge.range.lo + .5 * edge.range.length());
        offset = (other.influence * width / n) * boundaryProfileDirection(bridge, other.direction, interior);
    }
    Row poles;
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= m; ++j) {
            Vec3 point = i == n ? end[j] : base[j] + (double(i) / n) * (end[j] - base[j]);
            if (i == 1) point = base[j] + h * r[j];
            if (i == 2 && order == 2) point = base[j] + (2 * h) * r[j] + (factor * h * h) * e[j];
            if (i == n - 1 && other.continuity == 1)
                point = end[j] + (4. * j * (m - j) / (m * (m - 1))) * offset;
            poles.push_back(point);
        }
    if (!(detail::bezierPositionErrorBound(first, base) <= tolerance &&
          detail::bezierPositionErrorBound(last, end) <= tolerance)) return {};
    auto patch = std::make_shared<BSplineSurface>(n, m, unitKnots(n), unitKnots(m), n + 1, m + 1, std::move(poles));
    // Verifica discreta di orientamento. I due lati collassati sono
    // vertici topologici, come per una Loft a punto.
    Vec3 axis;
    std::vector<Vec3> normals;
    for (int i = 0; i <= 24; ++i) {
        cancellationPoint();
        Vec3 prev;
        for (int j = 1; j < 48; ++j) {
            Vec3 d[4];
            patch->evaluate(i / 24., j / 48., 1, d);
            const Vec3 normal = cross(d[2], d[1]);
            if (!(norm(normal) > linearResolution() * linearResolution())) return {};
            if (j > 1 && dot(prev, normal) <= 0.) return {};
            prev = normal;
            normals.push_back(normalized(normal));
            axis += normals.back();
        }
    }
    for (const Vec3 &normal : normals)
        if (!(dot(axis, normal) > 0.)) return {};
    const auto fin = [&](int k, const detail::CurveFitSourceSpan &src) {
        const auto range = src.sourceRange;
        auto uv = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{range.lo, range.lo, range.hi, range.hi},
            std::vector<Vec2>{{double(k), src.reversed ? 1. : 0.}, {double(k), src.reversed ? 0. : 1.}});
        return Body::BuildFin{k, k == 0 ? src.reversed : !src.reversed, uv, tolerance};
    };
    Body::BuildFace face{patch, true, {{fin(0, first), fin(1, last)}}};
    return Body::buildSheet({a.front(), a.back()},
        {{int(first.reversed), int(!first.reversed), edge.curve, edge.range, tolerance},
         {int(last.reversed), int(!last.reversed), bridge.curve, bridge.range, tolerance}}, {face});
}
// Prosegue un bordo isoparametrico intero. I pesi devono essere
// costanti lungo ciascuna riga, anche se cambiano da riga a riga.
std::optional<Body> continueRows(const PathSegment &edge, const PathSegment &bridge, const BSplineSurface &s,
                                 bool alongV, bool high, int order, double influence, double tolerance, const BoundaryProfile &other) {
    const int p = alongV ? s.uDegree() : s.vDegree(), q = alongV ? s.vDegree() : s.uDegree();
    const int count = alongV ? s.uPoleCount() : s.vPoleCount();
    if (p < order || q > 5 || (alongV ? s.vPoleCount() : s.uPoleCount()) != q + 1) return {};
    const auto &knots = alongV ? s.uKnots() : s.vKnots();
    const auto knot = [&](int i) { return high ? -knots[knots.size() - 1 - i] : knots[i]; };
    if (knot(0) != knot(p) || !(knot(p + 1) > knot(p))) return {};
    Row rows[3];
    double weights[3]{};
    for (int i = 0; i <= order; ++i) {
        const int k = high ? count - 1 - i : i;
        for (int j = 0; j <= q; ++j) {
            const int a = alongV ? k : j, b = alongV ? j : k;
            const double w = s.weight(a, b);
            if (j == 0) weights[i] = w;
            if (!(w > 0.) || w != weights[i]) return {};
            rows[i].push_back(s.pole(a, b));
        }
    }
    const auto &along = alongV ? s.vKnots() : s.uKnots();
    if (along.front() != along[q] || along[q+1] != along.back()) return {};
    double factor = 0.;
    if (order == 2) {
        constexpr int n = 5;
        factor = (double(n) / (n - 1)) * (double(p - 1) / p) * weights[0] * weights[2] /
                 (weights[1] * weights[1]) * (knot(p + 1) - knot(p)) / (knot(p + 2) - knot(p));
    }
    return bridgeRows(edge, bridge, rows, order, influence, factor, tolerance, other);
}
} // namespace

Vec3 boundaryProfileDirection(const PathSegment &piece, int direction, const Vec3 &interior) {
    if (direction < 0 || direction > 3 || !piece.curve)
        throw std::domain_error("Direzione G1 del profilo non valida.");
    const auto at = [&](double s) { return piece.curve->point(piece.range.lo + s * piece.range.length()); };
    const Vec3 inside = interior - at(.5);
    Vec3 axis(direction == 1, direction == 2, direction == 3);
    if (!direction) {
        // Piano dei poli di tutte le campate, anche sulle curve chiuse.
        // Per rette e profili sghembi serve una direzione interna.
        const auto spans = rationalBezierPieces(*piece.curve, piece.range);
        const Vec3 origin = at(0.);
        Vec3 chord;
        for (const auto &span : spans)
            for (const auto &pole : span.poles())
                if (norm(pole - origin) > norm(chord)) chord = pole - origin;
        if (norm(chord) > linearResolution()) {
            chord = normalized(chord);
            for (const auto &span : spans)
                for (const auto &pole : span.poles()) {
                    const Vec3 candidate = cross(chord, pole - origin);
                    if (norm(candidate) > norm(axis)) axis = candidate;
                }
        }
        if (norm(axis) > linearResolution()) {
            axis = normalized(axis);
            const auto outside = [&](const Vec3 &p) { return std::abs(dot(axis, p - origin)) > linearResolution(); };
            for (const auto &span : spans)
                if (std::any_of(span.poles().begin(), span.poles().end(), outside)) {
                    axis = inside;
                    break;
                }
        } else axis = inside;
    }
    const Vec3 tangent = piece.curve->derivative(piece.range.lo + .5 * piece.range.length());
    if (!(norm(axis) > linearResolution()) || !(norm(cross(normalized(axis), tangent)) > angularResolution() * norm(tangent)))
        throw std::domain_error("Direzione G1 indeterminata o parallela al profilo. Scegli un altro asse.");
    return normalized(dot(axis, inside) < 0. ? -axis : axis);
}

std::optional<Body> boundaryFreePatch(const std::vector<PathSegment> &input,
                                      const std::vector<BoundaryProfile> &profiles, double tolerance) {
    if (input.size() != 2 || profiles.size() != 2 || !input[0].curve || !input[1].curve ||
        !(tolerance > 0.) || !std::isfinite(tolerance)) return {};
    const int i = profiles[0].continuity == 1 ? 0 : 1;
    const auto &profile = profiles[i];
    if (profile.continuity != 1 || !(profile.influence > 0.) || !std::isfinite(profile.influence)) return {};
    const auto &edge = input[i], &bridge = input[1-i];
    const auto pieces = rationalBezierPieces(*edge.curve, edge.range);
    if (pieces.size() != 1 || pieces.front().isRational() || pieces.front().degree() > 5) return {};
    const Vec3 interior = bridge.curve->point(bridge.range.lo + .5 * bridge.range.length());
    const Vec3 axis = boundaryProfileDirection(edge, profile.direction, interior);
    Row rows[2] = {pieces.front().poles(), {}};
    for (const Vec3 &p : rows[0]) rows[1].push_back(p - axis);
    return bridgeRows(edge, bridge, rows, 1, profile.influence, 0., tolerance, profiles[1-i]);
}

std::optional<Body> boundaryContactPatch(const std::vector<PathSegment> &input, const Body &body,
                                         FaceId face, int order, double influence, double tolerance, const std::vector<BoundaryProfile> &profiles) {
    if (input.size() != 2 || !body.contains(face) || (!profiles.empty() && profiles.size() != 2) ||
        !(influence > 0.) || !std::isfinite(influence) || !(tolerance > 0.) || !std::isfinite(tolerance)) return {};
    const auto *s = dynamic_cast<const BSplineSurface *>(body.face(face).surface.get());
    if (!s || s->isUPeriodic() || s->isVPeriodic()) return {};
    int support = -1;
    for (auto loop : body.face(face).loops)
        for (auto fin : body.loopFins(loop)) {
            const auto &e = body.edge(body.fin(fin).edge);
            for (int i : {0, 1})
                if (e.curve == input[i].curve && e.range.lo == input[i].range.lo && e.range.hi == input[i].range.hi) {
                    if (support >= 0) return {};
                    support = i;
                }
        }
    if (support < 0 || !input[1 - support].curve || !(input[1 - support].range.length() > 0)) return {};
    BoundaryProfile other;
    if (!profiles.empty()) {
        const auto &p = profiles[support];
        other = profiles[1-support];
        if (p.continuity == 0 && other.continuity <= 0) return boundarySheet(input, tolerance);
        if (p.continuity == 0 || (p.continuity == 1 && p.direction != 0) || (p.continuity < 0 && order == 0))
            return boundaryFreePatch(input, profiles, tolerance);
        if (p.continuity == 1) {
            order = 1;
            influence = p.influence;
        }
    }
    if ((order != 1 && order != 2) || !(influence > 0.) || !std::isfinite(influence)) return {};
    for (bool alongV : {true, false})
        for (bool high : {false, true})
            if (auto result = continueRows(input[support], input[1 - support], *s, alongV, high,
                                           order, influence, tolerance, other)) return result;
    return {};
}

Body boundarySheet(const std::vector<PathSegment> &input, double tolerance, FaceAliases *labels) {
    if (labels)
        labels->clear();
    cancellationPoint();
    if (!(tolerance > 0) || !std::isfinite(tolerance))
        throw std::domain_error("superficie tra curve: tolleranza non valida");
    // Scala del contorno per le tolleranze di collegamento.
    double scale = 1.0;
    for (const PathSegment &segment : input)
        if (segment.curve)
            scale = std::max(
                {scale, norm(segment.curve->point(segment.range.lo)), norm(segment.curve->point(segment.range.hi))});
    const double join = 1e-6 * scale;
    const std::vector<Piece> loop = chainLoop(input, join);
    const int n = int(loop.size());
    std::vector<double> cumulative(std::size_t(n) + 1, 0.0);
    for (int k = 0; k < n; ++k)
        cumulative[std::size_t(k) + 1] = cumulative[std::size_t(k)] + loop[std::size_t(k)].length;
    const double total = cumulative.back();
    const auto position = [&](const Mark &m) {
        return cumulative[std::size_t(m.piece)] + loop[std::size_t(m.piece)].lengthTo(m.s);
    };

    // Angoli vivi: dove la tangente non continua.
    std::vector<Mark> marks;
    for (int k = 0; k < n; ++k) {
        const Vec3 a = loop[std::size_t((k + n - 1) % n)].tangent(1.0), b = loop[std::size_t(k)].tangent(0.0);
        const double na = norm(a), nb = norm(b);
        if (!(na > 0.0) || !(nb > 0.0)) {
            marks.push_back({k, 0.0});
            continue;
        }
        const double angle = std::atan2(norm(cross(a, b)), dot(a, b));
        if (angle > 1e-2)
            marks.push_back({k, 0.0});
    }
    if (marks.size() > 4)
        throw std::domain_error("superficie tra curve: il contorno ha " + std::to_string(marks.size()) +
                                " angoli vivi (al massimo 4 lati)");
    if (marks.empty())
        marks.push_back({0, 0.0});
    // Meno di tre angoli: si divide a meta' il lato piu' lungo fino a quattro lati.
    while (marks.size() < 4) {
        std::size_t longest = 0;
        double best = -1.0;
        for (std::size_t i = 0; i < marks.size(); ++i) {
            const double from = position(marks[i]);
            double to = position(marks[(i + 1) % marks.size()]);
            if (to <= from)
                to += total;
            if (to - from > best)
                best = to - from, longest = i;
        }
        double target = position(marks[longest]) + 0.5 * best;
        if (target >= total)
            target -= total;
        int k = 0;
        while (k + 1 < n && cumulative[std::size_t(k) + 1] <= target)
            ++k;
        const Piece &piece = loop[std::size_t(k)];
        const double local = target - cumulative[std::size_t(k)];
        double lo = 0.0, hi = 1.0;
        for (int iteration = 0; iteration < 60; ++iteration) {
            const double mid = 0.5 * (lo + hi);
            (piece.lengthTo(mid) < local ? lo : hi) = mid;
        }
        marks.insert(marks.begin() + std::ptrdiff_t(longest) + 1, Mark{k, 0.5 * (lo + hi)});
        std::sort(marks.begin(), marks.end(),
                  [](const Mark &x, const Mark &y) { return x.piece != y.piece ? x.piece < y.piece : x.s < y.s; });
    }

    // Lati: dal segno i al segno i + 1 lungo il contorno.
    const int sideCount = int(marks.size());
    std::vector<std::vector<SubPiece>> sides(static_cast<std::size_t>(sideCount));
    for (int i = 0; i < sideCount; ++i) {
        const Mark from = marks[std::size_t(i)], to = marks[std::size_t((i + 1) % sideCount)];
        Mark at = from;
        for (int guard = 0; guard <= n + 1; ++guard) {
            const bool last = at.piece == to.piece && to.s > at.s;
            const double end = last ? to.s : 1.0;
            if (end > at.s + 1e-12)
                sides[std::size_t(i)].push_back({at.piece, at.s, end});
            if (last)
                break;
            at = {(at.piece + 1) % n, 0.0};
            if (at.piece == to.piece && to.s <= 0.0)
                break;
        }
        if (sides[std::size_t(i)].empty())
            throw std::domain_error("superficie tra curve: lato di lunghezza nulla");
    }

    // Every callback and oracle uses the same explicit affine map in the
    // final side direction. Source knots join the subpiece boundaries in the
    // fit breaks; the oracle still covers their exact, unrounded locations.
    std::vector<SideFit> sideFits(static_cast<std::size_t>(sideCount));
    const auto sideFunction = [&](const std::vector<SubPiece> &side, bool reversed) {
        SideFit result;
        std::vector<double> bounds{0.0};
        for (const SubPiece &sub : side) {
            const Piece &piece = loop[std::size_t(sub.piece)];
            bounds.push_back(bounds.back() + piece.lengthTo(sub.s1) - piece.lengthTo(sub.s0));
        }
        const double length = bounds.back();
        if (!(length > join) || !std::isfinite(length))
            throw std::domain_error("superficie tra curve: lato di lunghezza nulla");
        for (double &value : bounds)
            value /= length;
        for (std::size_t i = 0; i < side.size(); ++i) {
            const SubPiece &sub = side[i];
            const Piece &piece = loop[std::size_t(sub.piece)];
            const double a = piece.parameter(reversed ? sub.s1 : sub.s0),
                         b = piece.parameter(reversed ? sub.s0 : sub.s1);
            const Interval sourceRange{std::min(a, b), std::max(a, b)};
            const Interval fitRange =
                reversed ? Interval{1 - bounds[i + 1], 1 - bounds[i]} : Interval{bounds[i], bounds[i + 1]};
            if (!(fitRange.lo < fitRange.hi))
                throw std::domain_error("superficie tra curve: tratto parametrico nullo");
            result.maps.push_back({piece.curve, sourceRange, fitRange, a > b});
            result.breaks.push_back(fitRange.lo);
            result.breaks.push_back(fitRange.hi);
            for (double t : piece.curve->breakpoints(sourceRange)) {
                const double sigma = fitRange.lo + (a > b ? sourceRange.hi - t : t - sourceRange.lo) /
                                                       sourceRange.length() * fitRange.length();
                if (sigma > fitRange.lo && sigma < fitRange.hi)
                    result.breaks.push_back(sigma);
            }
        }
        auto ordered = result.maps;
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto &a, const auto &b) { return a.fitRange.lo < b.fitRange.lo; });
        result.value = [ordered](double sigma) {
            std::size_t i = 0;
            while (i + 1 < ordered.size() && sigma > ordered[i].fitRange.hi)
                ++i;
            const auto &map = ordered[i];
            const double f = std::clamp((sigma - map.fitRange.lo) / map.fitRange.length(), 0., 1.);
            const double t = map.reversed ? map.sourceRange.hi - f * map.sourceRange.length()
                                          : map.sourceRange.lo + f * map.sourceRange.length();
            return map.source->point(t);
        };
        result.bound = detail::curvePositionErrorBound(result.maps);
        return result;
    };
    for (int i = 0; i < sideCount; ++i)
        sideFits[i] = sideFunction(sides[i], i >= 2);
    const auto exact = polynomialRows(sideFits);
    const auto fit = [&](int side) {
        if (!exact.empty())
            return exact[side];
        const SideFit &data = sideFits[side];
        return data.bound ? *fitCurveCertified(data.value, {0, 1}, data.breaks, .5 * tolerance, data.bound)
                          : *fitCurve(data.value, {0, 1}, data.breaks, tolerance);
    };
    // C0: lato 0 (v = 0), D1: lato 1 (u = 1), C1: lato 2 al contrario (v = 1),
    // D0: lato 3 al contrario (u = 0) o, con tre lati, il punto d'angolo.
    BSplineCurve<3> c0 = fit(0), d1 = fit(1), c1 = fit(2);
    makeCompatible(c0, c1);
    std::shared_ptr<BSplineCurve<3>> d0;
    if (sideCount == 4) {
        BSplineCurve<3> left = fit(3);
        makeCompatible(left, d1);
        d0 = std::make_shared<BSplineCurve<3>>(left);
    } else {
        d0 = std::make_shared<BSplineCurve<3>>(d1.degree(), d1.knots(),
                                               std::vector<Vec3>(std::size_t(d1.poleCount()), c0.poles().front()));
    }
    const Vec3 p00 = c0.poles().front(), p10 = c0.poles().back(), p01 = c1.poles().front(), p11 = c1.poles().back();
    const std::vector<double> xi = greville(c0), eta = greville(d1);
    const int nu = c0.poleCount(), nv = d1.poleCount();
    cancellationPoint();
    if (nu <= 0 || nv <= 0 || std::size_t(nu) > 1000000 / std::size_t(nv))
        throw std::domain_error("superficie tra curve: budget poli della pezza esaurito");
    std::vector<Vec3> poles(std::size_t(nu) * std::size_t(nv));
    for (int i = 0; i < nu; ++i) {
        cancellationPoint();
        const double u = xi[std::size_t(i)];
        for (int j = 0; j < nv; ++j) {
            const double v = eta[std::size_t(j)];
            const Vec3 bilinear = (1 - u) * (1 - v) * p00 + u * (1 - v) * p10 + (1 - u) * v * p01 + u * v * p11;
            poles[std::size_t(i) * std::size_t(nv) + std::size_t(j)] =
                (1 - v) * c0.poles()[std::size_t(i)] + v * c1.poles()[std::size_t(i)] +
                (1 - u) * d0->poles()[std::size_t(j)] + u * d1.poles()[std::size_t(j)] - bilinear;
        }
    }
    // Read the four actual rows after compatibility and Coons construction.
    // This includes endpoint mismatch and floating-point knot insertion.
    const auto row = [&](int side) {
        std::vector<Vec3> points;
        if (side == 0 || side == 2)
            for (int i = 0; i < nu; ++i)
                points.push_back(poles[std::size_t(i) * nv + (side == 0 ? 0 : nv - 1)]);
        else
            for (int j = 0; j < nv; ++j)
                points.push_back(poles[std::size_t(side == 3 ? 0 : nu - 1) * nv + j]);
        return BSplineCurve<3>(c0.degree(), (side == 0 || side == 2) ? c0.knots() : d1.knots(), std::move(points));
    };
    for (int side = 0; side < sideCount; ++side) {
        const auto &data = sideFits[side];
        if (exact.empty())
            certifyFinalRow(row(side), data.bound, tolerance);
        else if (!(detail::bezierPositionErrorBound(data.maps.front(), row(side).poles()) <= tolerance))
            throw std::domain_error("superficie tra curve: il bordo finale non rispetta la tolleranza certificata");
    }
    const auto surface = std::make_shared<BSplineSurface>(c0.degree(), d1.degree(), c0.knots(), d1.knots(),
                                                          nu, nv, std::move(poles));

    // Lamina: gli edge sono i pezzi delle curve date, nell'ordine del contorno.
    detail::RawModel model;
    detail::RawFace face;
    face.surface = surface;
    face.sense = true;
    std::vector<SubPiece> all;
    std::vector<std::pair<int, int>> origins;
    for (std::size_t side = 0; side < sides.size(); ++side)
        for (std::size_t piece = 0; piece < sides[side].size(); ++piece) {
            all.push_back(sides[side][piece]);
            origins.emplace_back(int(side), int(piece));
        }
    const int m = int(all.size());
    for (const SubPiece &sub : all)
        model.points.push_back(loop[std::size_t(sub.piece)].at(sub.s0));
    std::vector<detail::RawFin> fins;
    for (int k = 0; k < m; ++k) {
        const SubPiece &sub = all[std::size_t(k)];
        const Piece &piece = loop[std::size_t(sub.piece)];
        detail::RawEdge edge;
        const int a = k, b = (k + 1) % m;
        edge.start = piece.forward ? a : b;
        edge.end = piece.forward ? b : a;
        edge.curve = piece.curve;
        edge.hasRange = true;
        const double t0 = piece.parameter(sub.s0), t1 = piece.parameter(sub.s1);
        edge.range = {std::min(t0, t1), std::max(t0, t1)};
        const auto origin = origins[std::size_t(k)];
        const SideFit &data = sideFits[std::size_t(origin.first)];
        if (data.bound) {
            const auto &map = data.maps[std::size_t(origin.second)];
            const Vec2 a = sideUV(origin.first, map.reversed ? map.fitRange.hi : map.fitRange.lo);
            const Vec2 b = sideUV(origin.first, map.reversed ? map.fitRange.lo : map.fitRange.hi);
            auto pcurve = std::make_shared<BSplineCurve<2>>(
                1, std::vector<double>{edge.range.lo, edge.range.lo, edge.range.hi, edge.range.hi},
                std::vector<Vec2>{a, b});
            fins.push_back({int(model.edges.size()), piece.forward, pcurve, tolerance});
        } else
            fins.push_back({int(model.edges.size()), piece.forward});
        model.edges.push_back(edge);
    }
    face.loops.push_back(fins);
    model.faces.push_back(face);
    Body result = detail::assembleBody(model, false);
    if (labels)
        *labels = {{"patch"}};
    return result;
}

} // namespace ForgeCad::Kernel

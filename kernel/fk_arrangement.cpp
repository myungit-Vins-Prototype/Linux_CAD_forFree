#include "fk_arrangement.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <numeric>
#include <stdexcept>
#include <unordered_map>

#include "fk_curve_algo.h"
#include "fk_curve_ops.h"
#include "fk_exchange.h"
#include "fk_intersect.h"
#include "fk_nurbs.h"

namespace ForgeCad::Kernel {
namespace {

using Piece = ProfileArrangement::Edge;
using Side = ProfileArrangement::Side;
using Use = ProfileArrangement::Use;
using Walk = std::vector<Side>;

// Punti distinti entro la tolleranza, cercati in una griglia.
class Nodes {
public:
    Nodes(std::vector<Vec2> &points, double tolerance) : points_(points), tolerance_(tolerance), cell_(4.0 * tolerance) {}
    int at(const Vec2 &p) {
        const std::int64_t x = index(p.x()), y = index(p.y());
        int best = -1;
        double nearest = tolerance_;
        for (std::int64_t i = x - 1; i <= x + 1; ++i)
            for (std::int64_t j = y - 1; j <= y + 1; ++j) {
                const auto found = grid_.find(key(i, j));
                if (found == grid_.end()) continue;
                for (int node : found->second) {
                    const double d = distance(points_[std::size_t(node)], p);
                    if (d <= nearest) nearest = d, best = node;
                }
            }
        if (best >= 0) return best;
        points_.push_back(p);
        grid_[key(x, y)].push_back(int(points_.size()) - 1);
        return int(points_.size()) - 1;
    }

private:
    std::int64_t index(double v) const { return std::int64_t(std::floor(v / cell_)); }
    static std::uint64_t key(std::int64_t x, std::int64_t y) {
        return std::uint64_t(x) * 0x9E3779B97F4A7C15ull ^ std::uint64_t(y);  // le collisioni costano solo un confronto
    }
    std::vector<Vec2> &points_;
    double tolerance_, cell_;
    std::unordered_map<std::uint64_t, std::vector<int>> grid_;
};

bool closedPeriodic(const ProfileSegment &s) {
    return s.curve->isPeriodic() && std::fabs(s.range.length() - s.curve->period()) <= 1e-9 * s.curve->period();
}

Box segmentBox(const ProfileSegment &s) { return curveBox(*embedCurve(s.curve, Frame3()), s.range); }

bool boxContains(const Box &box, const Vec2 &p, double margin) {
    return p.x() >= box.lo.x() - margin && p.x() <= box.hi.x() + margin && p.y() >= box.lo.y() - margin && p.y() <= box.hi.y() + margin;
}

Vec2 middle(const ProfileSegment &s) { return s.curve->point(0.5 * (s.range.lo + s.range.hi)); }

// Due spigoli con gli stessi estremi sono lo stesso luogo. `opposite`: percorsi in versi opposti.
bool coincide(const ProfileSegment &a, const ProfileSegment &b, double tolerance, bool &opposite) {
    double previous = 0.0;
    for (int k = 1; k < 8; ++k) {
        const auto hit = projectPoint(*b.curve, a.curve->point(a.range.lo + a.range.length() * k / 8), b.range);
        if (hit.distance > tolerance) return false;
        if (k == 1) previous = hit.parameter;
        else if (k == 7) opposite = hit.parameter < previous;
    }
    return true;
}

// Un tratto che va fino a un punto di ritorno e torna sui suoi passi: il ramo piu'
// corto coincide con l'altro entro la tolleranza, quindi in mezzo non c'e' area.
bool folded(const ProfileSegment &path, double tolerance) {
    if (path.curve->type() != CurveType::BSpline) return false;
    for (const Vec2 &from : {path.start(), path.end()}) {
        const auto reach = [&](double t) { return distance(path.curve->point(t), from); };
        const double step = path.range.length() / 16;
        double turn = path.range.lo + step;
        for (int k = 2; k < 16; ++k)
            if (reach(path.range.lo + step * k) > reach(turn)) turn = path.range.lo + step * k;
        double lo = turn - step, hi = turn + step;
        for (int k = 0; k < 60; ++k) {
            const double third = (hi - lo) / 3.0;
            if (reach(lo + third) < reach(hi - third)) lo += third;
            else hi -= third;
        }
        turn = 0.5 * (lo + hi);
        ProfileSegment out = path, back = path;
        out.range.hi = back.range.lo = turn;
        const Vec2 tip = path.curve->point(turn);
        if (std::min(distance(out.start(), tip), distance(back.end(), tip)) <= 4.0 * tolerance) continue;
        bool opposite = false;
        if (coincide(out, back, tolerance, opposite) || coincide(back, out, tolerance, opposite)) return true;
    }
    return false;
}

// Tratto di B-spline con i lati dei poligoni di controllo delle sue campate.
struct SplinePart {
    SplinePart(const CurvePtr<3> &curve, const Interval &range) : range(range) {
        for (const auto &bezier : rationalBezierPieces(*curve, range)) {
            const auto &poles = bezier.poles();
            for (std::size_t i = 0; i < poles.size(); ++i) {
                box.add(poles[i]);
                points.push_back(poles[i]);
                if (i > 0 && distance(poles[i], poles[i - 1]) > 0.0) steps.push_back(poles[i] - poles[i - 1]);
            }
        }
    }
    bool monotone() const {
        Vec3 chord;
        for (const Vec3 &step : steps) chord = chord + step;
        return std::all_of(steps.begin(), steps.end(), [&](const Vec3 &step) { return dot(step, chord) > 0.0; });
    }
    Interval range;
    Box box;
    std::vector<Vec3> points, steps;
};

// Distanti piu' della tolleranza lungo gli assi o lungo la normale di una delle
// corde: due rami vicini e paralleli si separano senza dividerli fino in fondo.
bool separated(const SplinePart &a, const SplinePart &b, double tolerance) {
    if (!a.box.padded(tolerance).overlaps(b.box)) return true;
    for (const SplinePart *part : {&a, &b}) {
        const Vec3 chord = part->points.back() - part->points.front();
        const double length = norm(chord);
        if (!(length > 0.0)) continue;
        const Vec3 normal(-chord.y() / length, chord.x() / length, 0.0);
        const Vec3 origin = part->points.front();
        double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
        for (int k = 0; k < 2; ++k)
            for (const Vec3 &p : k == 0 ? a.points : b.points) {
                const double side = dot(p - origin, normal);
                lo[k] = std::min(lo[k], side);
                hi[k] = std::max(hi[k], side);
            }
        if (lo[0] > hi[1] + tolerance || lo[1] > hi[0] + tolerance) return true;
    }
    return false;
}

// Le tangenti di un tratto stanno nel cono dei lati: se ogni lato dell'uno gira
// dalla stessa parte rispetto a ogni lato dell'altro c'e' al piu' un incrocio.
bool transversal(const SplinePart &a, const SplinePart &b) {
    int side = 0;
    for (const Vec3 &x : a.steps)
        for (const Vec3 &y : b.steps) {
            const double sine = (x.x() * y.y() - x.y() * y.x()) / (norm(x) * norm(y));
            const int turn = sine > 0.1 ? 1 : sine < -0.1 ? -1 : 0;
            if (turn == 0 || (side != 0 && turn != side)) return false;
            side = turn;
        }
    return side != 0;
}

// Incontri fra due parti di B-spline, anche quasi parallele a lungo: si divide
// finche' le parti sono separate, trasversali o piccole. `together` riconosce
// e tratta due parti che restano entro la tolleranza.
class SplineMeetings {
public:
    using Together = std::function<bool(const Interval &, const Interval &)>;
    using Found = std::function<void(const CurveCurvePoint &)>;
    SplineMeetings(CurvePtr<2> a, CurvePtr<2> b, double tolerance, Together together, Found found)
        : a_(std::move(a)), b_(std::move(b)), solidA_(embedCurve(a_, Frame3())), solidB_(embedCurve(b_, Frame3())),
          tolerance_(tolerance), together_(std::move(together)), found_(std::move(found)) {}
    void find(const Interval &a, const Interval &b) {
        const SplinePart x(solidA_, a), y(solidB_, b);
        if (separated(x, y, tolerance_)) return;
        const bool small = std::max(x.box.diagonal(), y.box.diagonal()) <= 10.0 * tolerance_;
        if (small || transversal(x, y)) {
            if (small && together_(a, b)) return;
            for (const auto &hit : intersectCurves(*a_, a, *b_, b, tolerance_, true).points) found_(hit);
            return;
        }
        if (together_(a, b)) return;
        if (++splits_ > 20000) throw std::domain_error("aree dello schizzo: tratti sovrapposti non risolti");
        // Si divide la parte piu' grande; insieme se sono simili.
        const double halfA = 0.5 * (a.lo + a.hi), halfB = 0.5 * (b.lo + b.hi);
        const bool splitA = 2.0 * x.box.diagonal() >= y.box.diagonal(), splitB = 2.0 * y.box.diagonal() >= x.box.diagonal();
        const std::vector<Interval> left = splitA ? std::vector<Interval>{{a.lo, halfA}, {halfA, a.hi}} : std::vector<Interval>{a};
        const std::vector<Interval> right = splitB ? std::vector<Interval>{{b.lo, halfB}, {halfB, b.hi}} : std::vector<Interval>{b};
        for (const Interval &p : left)
            for (const Interval &q : right) find(p, q);
    }

private:
    CurvePtr<2> a_, b_;
    CurvePtr<3> solidA_, solidB_;
    double tolerance_;
    Together together_;
    Found found_;
    int splits_ = 0;
};

// Una B-spline puo' incrociare se stessa. Un pezzo i cui lati del poligono di
// controllo avanzano tutti lungo la corda e' monotono e non si incrocia. Gli
// altri si dividono: due meta' consecutive hanno in comune un estremo, che non
// e' un incrocio, quindi si confrontano solo parti separate e si stringe
// intorno all'estremo finche' l'insieme e' monotono.
class SelfIntersections {
public:
    SelfIntersections(const ProfileSegment &segment, double tolerance, std::vector<double> &cuts)
        : segment_(segment), curve_(embedCurve(segment.curve, Frame3())), tolerance_(tolerance),
          smallest_(1e-6 * segment.range.length()), cuts_(cuts),
          separate_(segment.curve, segment.curve, tolerance,
                    [this](const Interval &a, const Interval &b) { return alongside(a.lo, a.hi, b.lo, b.hi); },
                    [this](const CurveCurvePoint &hit) {
                        if (!alongside(hit.s, hit.s, hit.t, hit.t)) hits_.push_back(refined(hit.s, hit.t));
                    }) {}
    void find() {
        const auto breaks = segment_.curve->breakpoints(segment_.range);
        within(breaks, 0, breaks.size() - 1);
        std::stable_sort(hits_.begin(), hits_.end(), [](const Hit &x, const Hit &y) { return x.gap < y.gap; });
        std::vector<Hit> kept;
        for (const Hit &hit : hits_)
            if (std::none_of(kept.begin(), kept.end(), [&](const Hit &other) { return sameContact(hit, other); })) kept.push_back(hit);
        for (const Hit &hit : kept) {
            cuts_.push_back(hit.s);
            cuts_.push_back(hit.t);
        }
    }

private:
    struct Hit { double s, t, gap; };
    bool monotone(const Interval &range) const { return SplinePart(curve_, range).monotone(); }
    // Prima fra le campate, poi dentro ciascuna.
    void within(const std::vector<double> &breaks, std::size_t first, std::size_t last) {
        if (last - first == 1) {
            inside({breaks[first], breaks[last]});
            return;
        }
        if (monotone({breaks[first], breaks[last]})) return;
        const std::size_t half = (first + last) / 2;
        within(breaks, first, half);
        within(breaks, half, last);
        consecutive(breaks[first], breaks[half], breaks[last]);
    }
    void inside(const Interval &range) {
        if (range.length() <= smallest_ || monotone(range)) return;
        const double half = 0.5 * (range.lo + range.hi);
        inside({range.lo, half});
        inside({half, range.hi});
        consecutive(range.lo, half, range.hi);
    }
    void consecutive(double lo, double shared, double hi) {
        if (hi - lo <= smallest_ || monotone({lo, hi})) return;
        const double before = 0.5 * (lo + shared), after = 0.5 * (shared + hi);
        separate_.find({lo, before}, {shared, after});
        separate_.find({lo, before}, {after, hi});
        separate_.find({before, shared}, {after, hi});
        consecutive(before, shared, after);
    }
    // L'estremo di una parte entro la tolleranza dall'altra non e' ancora
    // l'incrocio: Newton lo raggiunge, se resta fra i due passaggi trovati.
    Hit refined(double s, double t) const {
        const auto gap = [&](double x, double y) { return distance(segment_.curve->point(x), segment_.curve->point(y)); };
        Hit best{s, t, gap(s, t)};
        for (int k = 0; k < 20 && best.gap > 0.0; ++k) {
            Vec2 x[2], y[2];
            segment_.curve->evaluate(best.s, 1, x);
            segment_.curve->evaluate(best.t, 1, y);
            const double det = cross(x[1], y[1]);
            if (std::fabs(det) <= 1e-12 * norm(x[1]) * norm(y[1])) break;
            const Vec2 difference = y[0] - x[0];
            const double nextS = segment_.range.clamp(best.s + cross(difference, y[1]) / det);
            const double nextT = segment_.range.clamp(best.t + cross(difference, x[1]) / det);
            const double next = gap(nextS, nextT);
            if (!(next < best.gap) || nextT - nextS < 0.5 * (t - s)) break;
            best = {nextS, nextT, next};
        }
        return best;
    }
    // I due rami partono insieme, da un punto di ritorno fra `s0` e `t1` o dagli
    // estremi di una curva chiusa, e fino a qui restano entro la tolleranza:
    // non c'e' un incrocio distinto da quella partenza.
    bool alongside(double s0, double s1, double t0, double t1) const {
        ProfileSegment before = segment_, after = segment_;
        before.range = {s0, t1};
        if (folded(before, tolerance_)) return true;
        if (distance(segment_.start(), segment_.end()) > tolerance_) return false;
        before.range = {segment_.range.lo, s1};
        after.range = {t0, segment_.range.hi};
        if (std::min(before.range.length(), after.range.length()) <= smallest_) return true;
        bool opposite = false;
        return coincide(before, after, tolerance_, opposite) || coincide(after, before, tolerance_, opposite);
    }
    // Con rami quasi paralleli anche l'estremo di una parte puo' distare dall'altra
    // meno della tolleranza: di ogni contatto vale il punto piu' preciso.
    bool sameContact(const Hit &x, const Hit &y) const {
        ProfileSegment before = segment_, after = segment_;
        before.range = {std::min(x.s, y.s), std::max(x.s, y.s)};
        after.range = {std::min(x.t, y.t), std::max(x.t, y.t)};
        bool opposite = false;
        return coincide(before, after, tolerance_, opposite) && coincide(after, before, tolerance_, opposite);
    }

    const ProfileSegment &segment_;
    std::shared_ptr<const Curve<3>> curve_;
    double tolerance_, smallest_;
    std::vector<double> &cuts_;
    std::vector<Hit> hits_;
    SplineMeetings separate_;
};

// Incontri fra due tratti. Due spline tangenti restano a lungo entro la
// tolleranza: li' un pezzo che coincide con l'altra curva diventa un tratto
// comune, con un incontro a ciascun estremo.
std::vector<CurveCurvePoint> meetings(const ProfileSegment &a, const ProfileSegment &b, double tolerance) {
    std::vector<CurveCurvePoint> out;
    try {
        return intersectCurves(*a.curve, a.range, *b.curve, b.range, tolerance, true).points;
    } catch (const std::domain_error &) {
        if (a.curve->type() != CurveType::BSpline || b.curve->type() != CurveType::BSpline) throw;
    }
    const auto together = [&](const Interval &x, const Interval &y) {
        ProfileSegment first = a, second = b;
        first.range = x;
        second.range = y;
        bool opposite = false;
        if (coincide(first, second, tolerance, opposite)) {
            for (double s : {x.lo, x.hi}) {
                const Vec2 p = a.curve->point(s);
                const auto hit = projectPoint(*b.curve, p, y);
                if (hit.distance <= tolerance) out.push_back({s, hit.parameter, p});
            }
            return true;
        }
        if (!coincide(second, first, tolerance, opposite)) return false;
        for (double t : {y.lo, y.hi}) {
            const Vec2 p = b.curve->point(t);
            const auto hit = projectPoint(*a.curve, p, x);
            if (hit.distance <= tolerance) out.push_back({hit.parameter, t, p});
        }
        return true;
    };
    SplineMeetings(a.curve, b.curve, tolerance, together, [&](const CurveCurvePoint &hit) { out.push_back(hit); }).find(a.range, b.range);
    return out;
}

ProfileSegment sideSegment(const ProfileArrangement &a, const Side &side) {
    const auto &segment = a.edges[std::size_t(side.edge)].segment;
    return side.forward ? segment : reversed(segment);
}

ProfileLoop walkLoop(const ProfileArrangement &a, const Walk &walk) {
    ProfileLoop loop;
    for (const Side &side : walk) loop.segments.push_back(sideSegment(a, side));
    return loop;
}

Side reverseSide(const Side &side) { return {side.edge, !side.forward}; }
Vec2 sideSegmentEnd(const ProfileArrangement &a, const Side &side) {
    const auto &segment = a.edges[std::size_t(side.edge)].segment;
    return side.forward ? segment.end() : segment.start();
}
int sideStart(const ProfileArrangement &a, const Side &s) { return s.forward ? a.edges[std::size_t(s.edge)].start : a.edges[std::size_t(s.edge)].end; }
int sideEnd(const ProfileArrangement &a, const Side &s) { return sideStart(a, {s.edge, !s.forward}); }
std::size_t sideIndex(const Side &s) { return 2 * std::size_t(s.edge) + (s.forward ? 0 : 1); }
int sideCell(const ProfileArrangement &a, const Side &s) { return s.forward ? a.edges[std::size_t(s.edge)].left : a.edges[std::size_t(s.edge)].right; }

// Ordina i lati uscenti da un nodo. Gli spigoli si incontrano solo nei nodi:
// dentro un disco piccolo le prime uscite dal bordo hanno lo stesso ordine
// ciclico delle partenze. Vale anche per curve tangenti nel nodo, dove gli
// angoli delle tangenti coincidono.
void sortAround(const ProfileArrangement &a, const Vec2 &center, std::vector<Side> &sides, double tolerance) {
    double reach = 1e300;
    for (const Side &side : sides) {
        const auto &segment = a.edges[std::size_t(side.edge)].segment;
        double farthest = 0.0;
        for (int k = 0; k <= 4; ++k)
            farthest = std::max(farthest, distance(center, segment.curve->point(segment.range.lo + segment.range.length() * k / 4)));
        reach = std::min(reach, farthest);
    }
    const double radius = 0.5 * reach;
    const auto circle = makeCircle(center, radius);
    std::vector<std::pair<double, Side>> order;
    for (const Side &side : sides) {
        const auto &segment = a.edges[std::size_t(side.edge)].segment;
        const auto hits = intersectCurves(*segment.curve, segment.range, circle, circle.domain(), std::min(tolerance, 1e-3 * radius), true);
        const double from = side.forward ? segment.range.lo : segment.range.hi;
        const CurveCurvePoint *first = nullptr;
        for (const auto &hit : hits.points)
            if (!first || std::fabs(hit.s - from) < std::fabs(first->s - from)) first = &hit;
        if (!first) throw std::domain_error("aree dello schizzo: ordine dei tratti in un nodo non risolto");
        const Vec2 d = segment.curve->point(first->s) - center;
        order.push_back({std::atan2(d.y(), d.x()), side});
    }
    std::stable_sort(order.begin(), order.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
    for (std::size_t i = 0; i < order.size(); ++i) sides[i] = order[i].second;
}

// Percorsi con la parte scelta a sinistra: arrivati in un nodo si prosegue con
// il primo lato attivo in verso orario.
std::vector<Walk> traceWalks(const ProfileArrangement &a, const std::vector<bool> &active) {
    std::vector<int> position(2 * a.edges.size(), -1);
    for (const auto &sides : a.around)
        for (std::size_t i = 0; i < sides.size(); ++i) position[sideIndex(sides[i])] = int(i);
    std::vector<bool> used(active.size(), false);
    std::vector<Walk> walks;
    for (std::size_t seed = 0; seed < active.size(); ++seed) {
        if (!active[seed] || used[seed]) continue;
        Walk walk;
        Side side{int(seed / 2), seed % 2 == 0};
        while (!used[sideIndex(side)]) {
            used[sideIndex(side)] = true;
            walk.push_back(side);
            const auto &sides = a.around[std::size_t(sideEnd(a, side))];
            const int count = int(sides.size()), arrived = position[sideIndex({side.edge, !side.forward})];
            int next = -1;
            for (int k = 1; k <= count && next < 0; ++k) {
                const int candidate = ((arrived - k) % count + count) % count;
                if (active[sideIndex(sides[std::size_t(candidate)])]) next = candidate;
            }
            if (next < 0) throw std::domain_error("aree dello schizzo: contorno interrotto");
            side = sides[std::size_t(next)];
        }
        walks.push_back(std::move(walk));
    }
    return walks;
}

// Un percorso che ripassa da un nodo si divide in cicli semplici.
std::vector<Walk> simpleLoops(const ProfileArrangement &a, const Walk &walk) {
    std::vector<Walk> result;
    Walk open;
    std::map<int, std::size_t> visited;  // nodo -> posizione in `open` del lato che ne parte
    for (const Side &side : walk) {
        visited[sideStart(a, side)] = open.size();
        open.push_back(side);
        const auto found = visited.find(sideEnd(a, side));
        if (found == visited.end()) continue;
        const std::size_t from = found->second;
        result.emplace_back(open.begin() + std::ptrdiff_t(from), open.end());
        open.resize(from);
        for (auto it = visited.begin(); it != visited.end();) it = it->second >= from ? visited.erase(it) : std::next(it);
    }
    if (!open.empty()) throw std::domain_error("aree dello schizzo: contorno non chiuso");
    return result;
}

// Area racchiusa dal percorso. Nei nodi gli estremi coincidono solo entro la
// tolleranza: un segmento li unisce, cosi' il valore non dipende dall'origine.
double walkArea(const ProfileArrangement &a, const std::vector<double> &edgeAreas, const Walk &walk) {
    double area = 0.0;
    for (std::size_t i = 0; i < walk.size(); ++i) {
        const Side &side = walk[i];
        area += side.forward ? edgeAreas[std::size_t(side.edge)] : -edgeAreas[std::size_t(side.edge)];
        const Vec2 from = sideSegmentEnd(a, side), to = sideSegmentEnd(a, reverseSide(walk[(i + 1) % walk.size()]));
        area += 0.5 * cross(from, to - from);
    }
    return area;
}

// Un percorso largo in media meno della tolleranza non delimita un'area.
bool thin(const ProfileArrangement &a, const Walk &walk, double area, double tolerance) {
    double length = 0.0;
    for (const Side &side : walk) {
        const auto &segment = a.edges[std::size_t(side.edge)].segment;
        for (int k = 0; k < 4; ++k)
            length += distance(segment.curve->point(segment.range.lo + segment.range.length() * k / 4),
                               segment.curve->point(segment.range.lo + segment.range.length() * (k + 1) / 4));
    }
    return std::fabs(area) <= 0.5 * tolerance * length;
}

std::vector<double> edgeAreas(const ProfileArrangement &a) {
    std::vector<double> areas(a.edges.size(), 0.0);
    for (std::size_t i = 0; i < areas.size(); ++i)
        if (a.edges[i].bounds) areas[i] = signedArea(ProfileLoop{{a.edges[i].segment}});
    return areas;
}

// La B-spline che ripassa da un nodo: li' un punto ha piu' parametri.
bool passesTwice(const ProfileArrangement &a, int input) {
    const auto &segment = a.inputs[std::size_t(input)];
    if (segment.curve->type() != CurveType::BSpline) return false;
    std::vector<int> nodes;
    int last = -1;
    for (const Piece &edge : a.edges)
        for (const Use &use : edge.uses) {
            if (use.input != input) continue;
            nodes.push_back(use.reversed ? edge.end : edge.start);
            if (use.range.hi == segment.range.hi) last = use.reversed ? edge.start : edge.end;
        }
    if (last >= 0) nodes.push_back(last);
    std::sort(nodes.begin(), nodes.end());
    return std::adjacent_find(nodes.begin(), nodes.end()) != nodes.end();
}

// Contorno con i frammenti consecutivi dello stesso tratto ricomposti.
ProfileLoop joinedLoop(const ProfileArrangement &a, const Walk &walk) {
    struct Run { Use use; bool forward; double lo, hi; };  // forward: nel verso del tratto di ingresso
    const auto usesOf = [&](const Side &side) {
        std::vector<Run> runs;
        for (const Use &use : a.edges[std::size_t(side.edge)].uses)
            runs.push_back({use, side.forward != use.reversed, use.range.lo, use.range.hi});
        return runs;
    };
    const auto extend = [&](const std::vector<Run> &runs, const Side &next) {
        std::vector<Run> result;
        for (const Run &run : runs)
            for (const Run &other : usesOf(next)) {
                if (other.use.input != run.use.input || other.forward != run.forward) continue;
                const auto &input = a.inputs[std::size_t(run.use.input)];
                for (double shift : {0.0, closedPeriodic(input) ? input.curve->period() : 0.0}) {
                    Run grown = run;
                    if (run.forward && other.lo + shift == run.hi) grown.hi = other.hi + shift;
                    else if (!run.forward && other.hi - shift == run.lo) grown.lo = other.lo - shift;
                    else continue;
                    result.push_back(grown);
                    break;
                }
            }
        return result;
    };
    const auto emit = [&](const Run &run) {
        ProfileSegment segment = a.inputs[std::size_t(run.use.input)];
        const bool whole = closedPeriodic(segment) && run.hi - run.lo >= segment.range.length() * (1.0 - 1e-12);
        if (!whole) segment.range = {run.lo, run.hi};
        // Un solido estruso proietta i vertici sulla curva: con due rami nello
        // stesso punto serve la curva del solo tratto.
        if (passesTwice(a, run.use.input) && (run.lo > segment.curve->domain().lo || run.hi < segment.curve->domain().hi))
            segment.curve = std::make_shared<BSplineCurve<2>>(
                detail::boundedExchangeSpline(static_cast<const BSplineCurve<2> &>(*segment.curve), segment.range));
        return run.forward ? segment : reversed(segment);
    };
    // Si parte da un punto in cui il tratto cambia, se c'e'.
    const std::size_t n = walk.size();
    std::size_t start = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (extend(usesOf(walk[(i + n - 1) % n]), walk[i]).empty()) { start = i; break; }
    ProfileLoop loop;
    std::vector<Run> current = usesOf(walk[start]);
    for (std::size_t k = 1; k < n; ++k) {
        const Side &side = walk[(start + k) % n];
        auto grown = extend(current, side);
        if (grown.empty()) {
            loop.segments.push_back(emit(current.front()));
            grown = usesOf(side);
        }
        current = std::move(grown);
    }
    loop.segments.push_back(emit(current.front()));
    return loop;
}

}

ProfileArrangement arrangeProfile(const std::vector<ProfileSegment> &segments, double tolerance) {
    ProfileArrangement a;
    a.inputs = segments;
    const std::size_t count = segments.size();
    Nodes nodes(a.nodes, tolerance);
    std::vector<Box> boxes(count);
    std::vector<std::vector<std::pair<double, int>>> cuts(count);  // parametro, nodo
    for (std::size_t i = 0; i < count; ++i) {
        boxes[i] = segmentBox(segments[i]);
        if (closedPeriodic(segments[i])) continue;
        cuts[i].push_back({segments[i].range.lo, nodes.at(segments[i].start())});
        cuts[i].push_back({segments[i].range.hi, nodes.at(segments[i].end())});
    }
    const auto cut = [&](std::size_t i, double t) { cuts[i].push_back({t, nodes.at(segments[i].curve->point(t))}); };

    for (std::size_t i = 0; i < count; ++i) {
        std::vector<double> own;
        if (segments[i].curve->type() == CurveType::BSpline) SelfIntersections(segments[i], tolerance, own).find();
        for (double t : own) cut(i, t);
    }
    // Un estremo sul corpo di un altro tratto (incontro a T, fine di una sovrapposizione).
    const auto touch = [&](std::size_t i, std::size_t j) {
        if (closedPeriodic(segments[j])) return;
        for (const Vec2 &p : {segments[j].start(), segments[j].end()}) {
            if (!boxContains(boxes[i], p, tolerance)) continue;
            const auto hit = projectPoint(*segments[i].curve, p, segments[i].range);
            if (hit.distance <= tolerance) cuts[i].push_back({hit.parameter, nodes.at(p)});
        }
    };
    for (std::size_t i = 0; i < count; ++i)
        for (std::size_t j = i + 1; j < count; ++j) {
            if (!boxes[i].padded(tolerance).overlaps(boxes[j])) continue;
            touch(i, j);
            touch(j, i);
            for (const auto &hit : meetings(segments[i], segments[j], tolerance)) {
                const int node = nodes.at(hit.point);
                cuts[i].push_back({hit.s, node});
                cuts[j].push_back({hit.t, node});
            }
        }

    for (std::size_t i = 0; i < count; ++i) {
        if (cuts[i].empty()) cuts[i].push_back({segments[i].range.lo, nodes.at(segments[i].start())});
        std::stable_sort(cuts[i].begin(), cuts[i].end(), [](const auto &x, const auto &y) { return x.first < y.first; });
    }
    // Il tratto fra due incontri resta nell'intorno di uno dei due.
    using Cut = std::pair<double, int>;
    const auto negligible = [&](const ProfileSegment &segment, double lo, double hi, int from, int to) {
        const Vec2 ends[2] = {a.nodes[std::size_t(from)], a.nodes[std::size_t(to)]};
        if (distance(ends[0], ends[1]) > 8.0 * tolerance) return false;
        return std::any_of(ends, ends + 2, [&](const Vec2 &node) {
            for (int k = 1; k < 4; ++k)
                if (distance(segment.curve->point(lo + (hi - lo) * k / 4), node) > 4.0 * tolerance) return false;
            return true;
        });
    };
    // Due nodi uniti da un tratto trascurabile sono lo stesso incontro.
    std::vector<int> joined(a.nodes.size());
    std::iota(joined.begin(), joined.end(), 0);
    const auto nodeOf = [&](int node) {
        while (joined[std::size_t(node)] != node) node = joined[std::size_t(node)];
        return node;
    };
    for (std::size_t i = 0; i < count; ++i)
        for (std::size_t k = 0; k < cuts[i].size(); ++k) {
            const bool last = k + 1 == cuts[i].size();
            if (last && !closedPeriodic(segments[i])) break;
            const auto &from = cuts[i][k], &to = cuts[i][last ? 0 : k + 1];
            const double hi = last ? to.first + segments[i].curve->period() : to.first;
            if (from.second == to.second || !negligible(segments[i], from.first, hi, from.second, to.second)) continue;
            const int first = nodeOf(from.second), second = nodeOf(to.second);
            joined[std::size_t(std::max(first, second))] = std::min(first, second);
        }

    // Frammenti fra tagli consecutivi.
    std::map<std::pair<int, int>, std::vector<int>> byNodes;
    for (std::size_t i = 0; i < count; ++i) {
        const ProfileSegment &segment = segments[i];
        const bool periodic = closedPeriodic(segment);
        auto &own = cuts[i];
        const auto same = [&](const Cut &from, const Cut &to, double shift) {
            return nodeOf(from.second) == nodeOf(to.second) && negligible(segment, from.first, to.first + shift, from.second, to.second);
        };
        std::vector<Cut> kept;
        for (const Cut &next : own) {
            if (!kept.empty() && same(kept.back(), next, 0.0)) {
                if (!periodic && next.first == segment.range.hi && kept.size() > 1) kept.back() = next;  // l'estremo resta esatto
                continue;
            }
            kept.push_back(next);
        }
        if (periodic) {
            const double period = segment.curve->period();
            while (kept.size() > 1 && same(kept.back(), kept.front(), period)) kept.pop_back();
            kept.push_back({kept.front().first + period, kept.front().second});
        }
        for (std::size_t k = 0; k + 1 < kept.size(); ++k) {
            ProfileSegment piece = segment;
            piece.range = {kept[k].first, kept[k + 1].first};
            const int start = nodeOf(kept[k].second), end = nodeOf(kept[k + 1].second);
            if (start == end && folded(piece, tolerance)) continue;
            Use use{int(i), int(k), false, piece.range};
            auto &candidates = byNodes[std::minmax(start, end)];
            bool merged = false;
            for (int e : candidates) {
                Piece &edge = a.edges[std::size_t(e)];
                bool opposite = false;
                if (!coincide(piece, edge.segment, tolerance, opposite)) continue;
                use.reversed = opposite;
                edge.uses.push_back(use);
                merged = true;
                break;
            }
            if (merged) continue;
            candidates.push_back(int(a.edges.size()));
            Piece edge;
            edge.segment = piece;
            edge.start = start;
            edge.end = end;
            edge.uses = {use};
            a.edges.push_back(std::move(edge));
        }
    }

    a.around.resize(a.nodes.size());
    for (std::size_t e = 0; e < a.edges.size(); ++e)
        for (bool forward : {true, false}) a.around[std::size_t(sideStart(a, {int(e), forward}))].push_back({int(e), forward});
    for (std::size_t n = 0; n < a.nodes.size(); ++n)
        if (a.around[n].size() > 2) {
            sortAround(a, a.nodes[n], a.around[n], tolerance);
            a.branching = true;
        }
    for (const Piece &edge : a.edges) a.branching = a.branching || edge.uses.size() > 1;

    // Uno spigolo con la stessa faccia ai due lati e' un ponte o un tratto
    // aperto: compare due volte nello stesso percorso e non delimita aree.
    std::vector<bool> active(2 * a.edges.size(), true);
    std::vector<int> walkOf(active.size(), -1);
    const auto first = traceWalks(a, active);
    for (std::size_t w = 0; w < first.size(); ++w)
        for (const Side &side : first[w]) walkOf[sideIndex(side)] = int(w);
    for (std::size_t e = 0; e < a.edges.size(); ++e) {
        a.edges[e].bounds = walkOf[2 * e] != walkOf[2 * e + 1];
        active[2 * e] = active[2 * e + 1] = a.edges[e].bounds;
    }
    const auto areas = edgeAreas(a);
    std::vector<Walk> holes;
    std::vector<ProfileLoop> outers;
    std::vector<Box> outerBoxes;
    for (Walk &walk : traceWalks(a, active)) {
        const double area = walkArea(a, areas, walk);
        if (thin(a, walk, area, tolerance)) continue;
        if (area < 0.0) {
            holes.push_back(std::move(walk));
            continue;
        }
        const int cell = int(a.cells.size());
        Box box;
        for (const Side &side : walk) {
            Piece &edge = a.edges[std::size_t(side.edge)];
            (side.forward ? edge.left : edge.right) = cell;
            box.add(segmentBox(edge.segment));
        }
        outers.push_back(walkLoop(a, walk));
        outerBoxes.push_back(box);
        a.cells.push_back({{std::move(walk)}, area});
    }

    // Il contorno esterno di un gruppo isolato di tratti e' un foro della cella
    // piu' piccola che lo contiene. Le celle dello stesso gruppo si escludono
    // per la componente connessa.
    std::vector<int> component(a.nodes.size());
    std::iota(component.begin(), component.end(), 0);
    const auto root = [&](int node) {
        while (component[std::size_t(node)] != node) node = component[std::size_t(node)] = component[std::size_t(component[std::size_t(node)])];
        return node;
    };
    for (const Piece &edge : a.edges)
        if (edge.bounds) component[std::size_t(root(edge.start))] = root(edge.end);
    const auto componentOf = [&](const Walk &walk) { return root(sideStart(a, walk.front())); };
    std::vector<std::pair<int, Walk>> assigned;
    for (Walk &hole : holes) {
        const Vec2 probe = middle(a.edges[std::size_t(hole.front().edge)].segment);
        int owner = -1;
        for (std::size_t c = 0; c < a.cells.size(); ++c) {
            if (owner >= 0 && a.cells[c].area >= a.cells[std::size_t(owner)].area) continue;
            if (!boxContains(outerBoxes[c], probe, 0.0) || componentOf(a.cells[c].loops.front()) == componentOf(hole)) continue;
            if (windingNumber(outers[c], probe) != 0) owner = int(c);
        }
        if (owner >= 0) assigned.push_back({owner, std::move(hole)});
    }
    for (auto &[owner, hole] : assigned) {
        for (const Side &side : hole) {
            Piece &edge = a.edges[std::size_t(side.edge)];
            (side.forward ? edge.left : edge.right) = owner;
        }
        a.cells[std::size_t(owner)].area += walkArea(a, areas, hole);
        a.cells[std::size_t(owner)].loops.push_back(std::move(hole));
    }
    return a;
}

std::vector<ProfileRegion> cellRegions(const ProfileArrangement &a, const std::vector<int> &cells, double tolerance) {
    std::vector<bool> chosen(a.cells.size(), false);
    for (int cell : cells) {
        if (cell < 0 || std::size_t(cell) >= a.cells.size()) throw std::domain_error("aree dello schizzo: cella non valida");
        chosen[std::size_t(cell)] = true;
    }
    const auto inside = [&](const Side &side) {
        const int cell = sideCell(a, side);
        return cell >= 0 && chosen[std::size_t(cell)];
    };
    std::vector<bool> active(2 * a.edges.size(), false);
    for (std::size_t e = 0; e < a.edges.size(); ++e)
        for (bool forward : {true, false}) {
            const Side side{int(e), forward};
            active[sideIndex(side)] = a.edges[e].bounds && inside(side) && !inside({int(e), !forward});
        }
    const auto areas = edgeAreas(a);
    std::vector<ProfileRegion> regions;
    std::vector<double> sizes;
    std::vector<Walk> holes;
    for (const Walk &walk : traceWalks(a, active))
        for (Walk &loop : simpleLoops(a, walk)) {
            const double area = walkArea(a, areas, loop);
            if (thin(a, loop, area, tolerance)) continue;
            if (area < 0.0) {
                holes.push_back(std::move(loop));
                continue;
            }
            regions.push_back({joinedLoop(a, loop), {}});
            sizes.push_back(area);
        }
    for (const Walk &hole : holes) {
        const Vec2 probe = middle(a.edges[std::size_t(hole.front().edge)].segment);
        int owner = -1;
        for (std::size_t r = 0; r < regions.size(); ++r)
            if ((owner < 0 || sizes[r] < sizes[std::size_t(owner)]) && windingNumber(regions[r].outer, probe) != 0) owner = int(r);
        if (owner < 0) throw std::domain_error("aree dello schizzo: foro senza contorno esterno");
        regions[std::size_t(owner)].holes.push_back(joinedLoop(a, hole));
    }
    return regions;
}

Vec2 cellInteriorPoint(const ProfileArrangement &a, int cell, double tolerance) {
    const auto &loops = a.cells.at(std::size_t(cell)).loops;
    Box box;
    for (const auto &loop : loops)
        for (const Side &side : loop) box.add(segmentBox(a.edges[std::size_t(side.edge)].segment));
    const double length = 2.0 * box.diagonal();
    // Dal punto medio di un lato, lungo la normale interna, fino al primo
    // contorno incontrato: il punto a meta' strada e' interno.
    Vec2 best;
    double widest = 0.0;
    std::size_t tried = 0;
    for (const auto &loop : loops)
        for (const Side &side : loop) {
            if (widest > 100.0 * tolerance && tried >= 4) return best;
            ++tried;
            const auto segment = sideSegment(a, side);
            Vec2 d[2];
            segment.curve->evaluate(0.5 * (segment.range.lo + segment.range.hi), 1, d);
            if (!(norm(d[1]) > 0.0)) continue;
            const Line<2> ray(d[0], Vec2(-d[1].y(), d[1].x()));
            double nearest = length;
            bool found = false;
            for (const auto &other : loops)
                for (const Side &o : other) {
                    const auto &target = a.edges[std::size_t(o.edge)].segment;
                    for (const auto &hit : intersectCurves(ray, {0.0, length}, *target.curve, target.range, 1e-3 * tolerance, true).points)
                        if (hit.s > 0.01 * tolerance && hit.s < nearest) nearest = hit.s, found = true;
                }
            if (found && nearest > widest) widest = nearest, best = ray.point(0.5 * nearest);
        }
    if (!(widest > 0.0)) throw std::domain_error("aree dello schizzo: cella senza punti interni");
    return best;
}

bool regionContains(const ProfileRegion &region, const Vec2 &point) {
    if (windingNumber(region.outer, point) == 0) return false;
    return std::none_of(region.holes.begin(), region.holes.end(), [&](const ProfileLoop &hole) { return windingNumber(hole, point) != 0; });
}

}

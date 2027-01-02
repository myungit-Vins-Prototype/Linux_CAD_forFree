#include "fk_tessellate.h"

#include "fk_bspline.h"
#include "fk_cancel.h"
#include "fk_mass.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <stdexcept>
#include <cstdint>

#include "fk_parallel.h"
#include "fk_refinement_scratch.h"
#include "fk_pcurve.h"
#include "fk_predicates.h"
#include "fk_surface_batch.h"
#include "fk_surface_algo.h"
#include "fk_surface_jet.h"

namespace ForgeCad::Kernel {

// --- Triangolazione a orecchie (algoritmo di earcut, Mapbox) ---------------------

namespace {

struct EarNode {
    int index;
    double x, y;
    EarNode *prev = nullptr, *next = nullptr;
    bool steiner = false;
};

class EarCut {
public:
    explicit EarCut(bool checkDiagonal = false) : checkDiagonal_(checkDiagonal) {}
    std::vector<std::array<int, 3>> triangles;

    void run(const std::vector<Vec2> &outer, const std::vector<std::vector<Vec2>> &holes) {
        int offset = 0;
        EarNode *outerNode = linkedList(outer, offset, true);
        offset += int(outer.size());
        if (!outerNode || outerNode->next == outerNode->prev) return;
        if (!holes.empty()) {
            std::vector<EarNode *> queue;
            for (const std::vector<Vec2> &hole : holes) {
                EarNode *list = linkedList(hole, offset, false);
                offset += int(hole.size());
                if (!list) continue;
                if (list == list->next) list->steiner = true;
                queue.push_back(leftmost(list));
            }
            std::sort(queue.begin(), queue.end(), [](const EarNode *a, const EarNode *b) {
                return a->x < b->x || (a->x == b->x && a->y < b->y);
            });
            for (EarNode *hole : queue) outerNode = eliminateHole(hole, outerNode);
        }
        earcutLinked(outerNode, 0);
    }

private:
    bool checkDiagonal_;
    std::deque<EarNode> nodes_;

    // Area con segno del triangolo: positiva se p, q, r girano in senso antiorario.
    static double orient(const EarNode *p, const EarNode *q, const EarNode *r) {
        return (q->x - p->x) * (r->y - q->y) - (q->y - p->y) * (r->x - q->x);
    }
    static bool equals(const EarNode *a, const EarNode *b) { return a->x == b->x && a->y == b->y; }
    static bool pointInTriangle(double ax, double ay, double bx, double by, double cx, double cy, double px, double py) {
        return (cx - px) * (ay - py) >= (ax - px) * (cy - py) && (ax - px) * (by - py) >= (bx - px) * (ay - py)
            && (bx - px) * (cy - py) >= (cx - px) * (by - py);
    }

    EarNode *insert(int index, double x, double y, EarNode *last) {
        nodes_.push_back(EarNode{index, x, y});
        EarNode *p = &nodes_.back();
        if (!last) {
            p->prev = p->next = p;
        } else {
            p->next = last->next;
            p->prev = last;
            last->next->prev = p;
            last->next = p;
        }
        return p;
    }
    static void remove(EarNode *p) {
        p->next->prev = p->prev;
        p->prev->next = p->next;
    }

    EarNode *linkedList(const std::vector<Vec2> &ring, int offset, bool counterClockwise) {
        if (ring.empty()) return nullptr;
        double area = 0.0;
        for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) area += cross(ring[j], ring[i]);
        EarNode *last = nullptr;
        if ((area > 0.0) == counterClockwise) {
            for (std::size_t i = 0; i < ring.size(); ++i) last = insert(offset + int(i), ring[i].x(), ring[i].y(), last);
        } else {
            for (std::size_t i = ring.size(); i-- > 0;) last = insert(offset + int(i), ring[i].x(), ring[i].y(), last);
        }
        if (last && equals(last, last->next)) {
            EarNode *next = last->next;
            remove(last);
            last = next;
        }
        return last;
    }

    // Toglie i punti doppi. A differenza di earcut i punti allineati restano:
    // sono campioni di un bordo che in 3D non e' rettilineo.
    EarNode *filterPoints(EarNode *start, EarNode *end = nullptr) {
        if (!start) return start;
        if (!end) end = start;
        EarNode *p = start;
        bool again;
        do {
            again = false;
            if (!p->steiner && equals(p, p->next)) {
                remove(p);
                p = end = p->prev;
                if (p == p->next) break;
                again = true;
            } else {
                p = p->next;
            }
        } while (again || p != end);
        return end;
    }

    void earcutLinked(EarNode *ear, int pass) {
        if (!ear) return;
        EarNode *stop = ear;
        while (ear->prev != ear->next) {
            cancellationPoint();
            EarNode *prev = ear->prev, *next = ear->next;
            if (isEar(ear)) {
                triangles.push_back({prev->index, ear->index, next->index});
                remove(ear);
                // Saltare il vertice successivo da' meno triangoli sottili.
                ear = next->next;
                stop = next->next;
                continue;
            }
            ear = next;
            if (ear == stop) {
                if (pass == 0) {
                    earcutLinked(filterPoints(ear), 1);
                } else if (pass == 1) {
                    ear = cureLocalIntersections(filterPoints(ear));
                    earcutLinked(ear, 2);
                } else {
                    splitEarcut(ear);
                }
                break;
            }
        }
    }

    bool isEar(const EarNode *ear) const {
        const EarNode *a = ear->prev, *b = ear, *c = ear->next;
        // Riflesso o piatto: i campioni di un bordo isoparametrico sono allineati
        // nel piano (u, v) a meno dell'arrotondamento, ma in 3D non lo sono.
        const double ab = std::hypot(b->x - a->x, b->y - a->y), bc = std::hypot(c->x - b->x, c->y - b->y);
        if (orient(a, b, c) <= 1e-10 * ab * bc) return false;
        for (const EarNode *p = c->next; p != a; p = p->next) {
            cancellationPoint();
            if (equals(p, a) || equals(p, b) || equals(p, c)) continue;
            if (checkDiagonal_) {
                // Il segno della svolta in p è instabile sui paralleli.
                // Anche un vertice convesso entro la soglia di piattezza
                // dell'orecchio deve impedire di scavalcare il contorno.
                const double flat = 1e-10 * ab * bc;
                if (orient(a,b,p) >= -flat && orient(b,c,p) >= -flat && orient(c,a,p) >= -flat) return false;
            } else if (pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, p->x, p->y) && orient(p->prev, p, p->next) <= 0.0)
                return false;
        }
        return true;
    }

    static bool onSegment(const EarNode *p, const EarNode *q, const EarNode *r) {
        return q->x <= std::max(p->x, r->x) && q->x >= std::min(p->x, r->x) && q->y <= std::max(p->y, r->y)
            && q->y >= std::min(p->y, r->y);
    }
    static int sign(double value) { return (value > 0.0) - (value < 0.0); }
    static bool intersects(const EarNode *p1, const EarNode *q1, const EarNode *p2, const EarNode *q2) {
        const int o1 = sign(orient(p1, q1, p2)), o2 = sign(orient(p1, q1, q2));
        const int o3 = sign(orient(p2, q2, p1)), o4 = sign(orient(p2, q2, q1));
        if (o1 != o2 && o3 != o4) return true;
        if (o1 == 0 && onSegment(p1, p2, q1)) return true;
        if (o2 == 0 && onSegment(p1, q2, q1)) return true;
        if (o3 == 0 && onSegment(p2, p1, q2)) return true;
        if (o4 == 0 && onSegment(p2, q1, q2)) return true;
        return false;
    }
    static bool intersectsPolygon(const EarNode *a, const EarNode *b) {
        const EarNode *p = a;
        do {
            if (p->index != a->index && p->next->index != a->index && p->index != b->index && p->next->index != b->index
                && intersects(p, p->next, a, b))
                return true;
            p = p->next;
        } while (p != a);
        return false;
    }
    // La diagonale a-b parte da a verso l'interno del poligono.
    static bool locallyInside(const EarNode *a, const EarNode *b) {
        return orient(a->prev, a, a->next) > 0.0 ? orient(a, b, a->next) <= 0.0 && orient(a, a->prev, b) <= 0.0
                                                 : orient(a, b, a->prev) > 0.0 || orient(a, a->next, b) > 0.0;
    }
    static bool middleInside(const EarNode *a, const EarNode *b) {
        const EarNode *p = a;
        bool inside = false;
        const double px = 0.5 * (a->x + b->x), py = 0.5 * (a->y + b->y);
        do {
            if (((p->y > py) != (p->next->y > py)) && p->next->y != p->y
                && px < (p->next->x - p->x) * (py - p->y) / (p->next->y - p->y) + p->x)
                inside = !inside;
            p = p->next;
        } while (p != a);
        return inside;
    }
    static bool isValidDiagonal(const EarNode *a, const EarNode *b) {
        return a->next->index != b->index && a->prev->index != b->index && !intersectsPolygon(a, b)
            && ((locallyInside(a, b) && locallyInside(b, a) && middleInside(a, b)
                 && (orient(a->prev, a, b->prev) != 0.0 || orient(a, b->prev, b) != 0.0))
                || (equals(a, b) && orient(a->prev, a, a->next) < 0.0 && orient(b->prev, b, b->next) < 0.0));
    }

    EarNode *cureLocalIntersections(EarNode *start) {
        EarNode *p = start;
        do {
            EarNode *a = p->prev, *b = p->next->next;
            if (!equals(a, b) && orient(a, p, b) > 1e-10 * std::hypot(p->x - a->x, p->y - a->y) * std::hypot(b->x - p->x, b->y - p->y)
                && intersects(a, p, p->next, b) && locallyInside(a, b) && locallyInside(b, a)) {
                triangles.push_back({a->index, p->index, b->index});
                remove(p);
                remove(p->next);
                p = start = b;
            }
            p = p->next;
        } while (p != start);
        return filterPoints(p);
    }

    void splitEarcut(EarNode *start) {
        EarNode *a = start;
        do {
            EarNode *b = a->next->next;
            while (b != a->prev) {
                if (a->index != b->index && isValidDiagonal(a, b)) {
                    EarNode *c = splitPolygon(a, b);
                    a = filterPoints(a, a->next);
                    c = filterPoints(c, c->next);
                    earcutLinked(a, 0);
                    earcutLinked(c, 0);
                    return;
                }
                b = b->next;
            }
            a = a->next;
        } while (a != start);
    }

    // Collega a e b con una diagonale: due poligoni (a..b e b..a).
    EarNode *splitPolygon(EarNode *a, EarNode *b) {
        nodes_.push_back(EarNode{a->index, a->x, a->y});
        EarNode *a2 = &nodes_.back();
        nodes_.push_back(EarNode{b->index, b->x, b->y});
        EarNode *b2 = &nodes_.back();
        EarNode *an = a->next, *bp = b->prev;
        a->next = b;
        b->prev = a;
        a2->next = an;
        an->prev = a2;
        b2->next = a2;
        a2->prev = b2;
        bp->next = b2;
        b2->prev = bp;
        return b2;
    }

    static EarNode *leftmost(EarNode *start) {
        EarNode *p = start, *best = start;
        do {
            if (p->x < best->x || (p->x == best->x && p->y < best->y)) best = p;
            p = p->next;
        } while (p != start);
        return best;
    }

    static bool sectorContainsSector(const EarNode *m, const EarNode *p) {
        return orient(m->prev, m, p->prev) > 0.0 && orient(p->next, m, m->next) > 0.0;
    }

    // Vertice del contorno esterno visibile dal punto piu' a sinistra del
    // foro (algoritmo di Eberly).
    static EarNode *findHoleBridge(const EarNode *hole, EarNode *outerNode) {
        EarNode *p = outerNode, *m = nullptr;
        const double hx = hole->x, hy = hole->y;
        double qx = -std::numeric_limits<double>::infinity();
        do {
            if (hy <= p->y && hy >= p->next->y && p->next->y != p->y) {
                const double x = p->x + (hy - p->y) * (p->next->x - p->x) / (p->next->y - p->y);
                if (x <= hx && x > qx) {
                    qx = x;
                    m = p->x < p->next->x ? p : p->next;
                    if (x == hx) return m;
                }
            }
            p = p->next;
        } while (p != outerNode);
        if (!m) return nullptr;
        const EarNode *stop = m;
        const double mx = m->x, my = m->y;
        double tanMin = std::numeric_limits<double>::infinity();
        p = m;
        do {
            if (hx >= p->x && p->x >= mx && hx != p->x
                && pointInTriangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, p->x, p->y)) {
                const double tan = std::fabs(hy - p->y) / (hx - p->x);
                if (locallyInside(p, hole)
                    && (tan < tanMin || (tan == tanMin && (p->x > m->x || (p->x == m->x && sectorContainsSector(m, p)))))) {
                    m = p;
                    tanMin = tan;
                }
            }
            p = p->next;
        } while (p != stop);
        return m;
    }

    EarNode *eliminateHole(EarNode *hole, EarNode *outerNode) {
        EarNode *bridge = findHoleBridge(hole, outerNode);
        if (!bridge) return outerNode;
        EarNode *bridgeReverse = splitPolygon(bridge, hole);
        filterPoints(bridgeReverse, bridgeReverse->next);
        return filterPoints(bridge, bridge->next);
    }
};

}

std::vector<std::array<int, 3>> triangulatePolygon(const std::vector<Vec2> &outer, const std::vector<std::vector<Vec2>> &holes) {
    EarCut earcut;
    earcut.run(outer, holes);
    return std::move(earcut.triangles);
}

// --- Campionamento delle curve --------------------------------------------------

namespace {

double distanceToSegment(const Vec3 &p, const Vec3 &a, const Vec3 &b) {
    const Vec3 ab = b - a;
    const double length2 = squaredNorm(ab);
    if (length2 <= 0.0) return distance(p, a);
    const double s = std::clamp(dot(p - a, ab) / length2, 0.0, 1.0);
    return distance(p, a + s * ab);
}

double angleBetween(const Vec3 &a, const Vec3 &b) {
    const double na = norm(a), nb = norm(b);
    if (na <= 0.0 || nb <= 0.0) return 0.0;
    return std::atan2(norm(cross(a, b)), dot(a, b));
}

// Campioni oltre i quali la tolleranza chiesta e' fuori scala per il bordo:
// anche una filettatura di migliaia di giri resta sotto. Un raggio o un polo
// corrotto ne produrrebbe 2^20 per tratto, e i passi successivi sono piu' che
// lineari.
constexpr std::size_t kMaximumCurveSamples = std::size_t(1) << 18;

// `knots`: nodi della curva dentro l'intervallo. Un intervallo con molti nodi
// (le curve d'intersezione tracciate ne hanno centinaia) si divide comunque:
// il controllo su tre punti vale per un tratto quasi polinomiale.
void subdivideCurve(const Curve<3> &curve, double a, double b, const Vec3 &pa, const Vec3 &pb, const TessellationOptions &options,
                    const std::vector<double> &knots, int depth, int maximumDepth, std::vector<double> &out) {
    if (out.size() > kMaximumCurveSamples) return;
    const auto inside = std::upper_bound(knots.begin(), knots.end(), b) - std::lower_bound(knots.begin(), knots.end(), a);
    const double chordLength = distance(pa, pb);
    // Una curva chiusa richiede almeno due tratti. Il lato di un triangolo
    // piano è già esatto e si suddivide solo se lo chiede il lato massimo.
    bool split = (depth < 1 && chordLength <= options.deflection && curve.type() != CurveType::Line)
        || inside > 10;
    split = split || (options.maxEdgeLength > 0.0 && chordLength > options.maxEdgeLength);
    if (!split && depth < maximumDepth) {
        for (double s : {0.25, 0.5, 0.75})
            if (distanceToSegment(curve.point(a + s * (b - a)), pa, pb) > options.deflection) {
                split = true;
                break;
            }
        if (!split) {
            const double h = 1e-9 * (b - a);
            Vec3 da[2], db[2];
            curve.evaluate(a + h, 1, da);
            curve.evaluate(b - h, 1, db);
            split = angleBetween(da[1], db[1]) > options.angle;
            // Su una sequenza di cappi i quarti possono cadere tutti sui
            // nodi allineati, con tangenti estreme identiche. Verifica
            // anche il centro delle singole campate attraversate.
            if (!split && inside > 0) {
                auto it = std::upper_bound(knots.begin(), knots.end(), a);
                if (it != knots.end() && *it < b) {
                    double start = a;
                    while (start < b) {
                        const double end = it == knots.end() ? b : std::min(b, *it++);
                        if (distanceToSegment(curve.point(0.5 * (start + end)), pa, pb) > options.deflection) {
                            split = true;
                            break;
                        }
                        start = end;
                    }
                }
            }
        }
    }
    if (split && depth < maximumDepth) {
        const double m = 0.5 * (a + b);
        const Vec3 pm = curve.point(m);
        subdivideCurve(curve, a, m, pa, pm, options, knots, depth + 1, maximumDepth, out);
        subdivideCurve(curve, m, b, pm, pb, options, knots, depth + 1, maximumDepth, out);
        return;
    }
    out.push_back(b);
}

// Vuoto se i campioni superano kMaximumCurveSamples.
std::vector<double> sampleToDepth(const Curve<3> &curve, const Interval &range, const TessellationOptions &options, int maximumDepth) {
    std::vector<double> breaks = curve.breakpoints(range);
    if (breaks.size() < 2) breaks = {range.lo, range.hi};
    // Si parte solo dai nodi in cui la tangente gira (spigoli della curva).
    std::vector<double> hard{breaks.front()};
    for (std::size_t i = 1; i + 1 < breaks.size(); ++i) {
        cancellationPoint();
        Vec3 left[2], right[2];
        curve.evaluateLeft(breaks[i], 1, left);
        curve.evaluate(breaks[i], 1, right);
        if (angleBetween(left[1], right[1]) > 1e-3) hard.push_back(breaks[i]);
    }
    hard.push_back(breaks.back());
    std::vector<double> ts{hard.front()};
    for (std::size_t i = 0; i + 1 < hard.size(); ++i) {
        cancellationPoint();
        if (hard[i + 1] <= hard[i]) continue;
        subdivideCurve(curve, hard[i], hard[i + 1], curve.point(hard[i]), curve.point(hard[i + 1]), options, breaks, 0, maximumDepth, ts);
    }
    if (ts.size() > kMaximumCurveSamples) ts.clear();
    return ts;
}

// Il rasterizzatore interpola le normali sulla corda in spazio fisico.
// Il punto a metà parametro può essere lontano dal centro della corda.
bool interpolatedNormalMisses(const Vec3 &a, const Vec3 &b, const Vec3 &mid,
                              const Vec3 &na, const Vec3 &nb, const Vec3 &nm, double angle) {
    const Vec3 chord = b - a;
    if (!(squaredNorm(chord) > 0.)) return false;
    const double s = std::clamp(dot(mid - a, chord) / squaredNorm(chord), 0., 1.);
    return angleBetween(na + s * (nb - na), nm) > angle;
}

// Le due facce devono ricevere gli stessi punti anche in anteprima parziale.
// Suddividi prima dei trim, con il parametro della curva originale.
void refineEdgeNormals(const Body &body, const Edge &edge, const TessellationOptions &options,
                       std::vector<double> &samples) {
    for (FinId id : {edge.forward, edge.backward}) {
        if (!id.valid()) continue;
        const auto &fin = body.fin(id);
        if (!fin.loop.valid() || !fin.pcurve) continue;
        const auto &surface = *body.face(body.loop(fin.loop).face).surface;
        if (surface.type() != SurfaceType::BSpline) continue;
        const auto normal = [&](double t) {
            const auto q = fin.pcurve->point(t);
            try { return surface.normal(q[0], q[1]); }
            catch (const std::domain_error &) { return Vec3(); }
        };
        std::vector<double> refined;
        refined.reserve(samples.size());
        std::size_t budget = kMaximumCurveSamples - samples.size();
        const auto split = [&](auto &&self, double a, double b, int depth) -> void {
            cancellationPoint();
            const Vec3 start = edge.curve->point(a), end = edge.curve->point(b);
            const double mid = a + .5 * (b - a);
            if (budget && depth < 8 && a < mid && mid < b && distance(start, end) > .5 * options.deflection) {
                // Valori unilateri presso i nodi e gli estremi singolari.
                const Vec3 na = normal(a + (b - a) * 1e-9), nb = normal(b - (b - a) * 1e-9);
                if (angleBetween(na, nb) > options.angle ||
                    interpolatedNormalMisses(start, end, edge.curve->point(mid), na, nb, normal(mid), options.normalInterpolationAngle)) {
                    --budget;
                    self(self, a, mid, depth + 1);
                    self(self, mid, b, depth + 1);
                    return;
                }
            }
            refined.push_back(a);
        };
        for (std::size_t i = 1; i < samples.size(); ++i) split(split, samples[i - 1], samples[i], 0);
        refined.push_back(samples.back());
        samples.swap(refined);
    }
}

// Per la sola mesh: un bordo fuori scala si campiona con meno corde per tratto
// (2^12, poi 2^6), cosi' il resto del corpo resta visibile.
std::vector<double> sampleEdge(const Curve<3> &curve, const Interval &range, const TessellationOptions &options) {
    for (int maximumDepth : {20, 12, 6}) {
        std::vector<double> ts = sampleToDepth(curve, range, options, maximumDepth);
        if (!ts.empty()) return ts;
    }
    throw std::domain_error("tessellate: bordo fuori scala per la tolleranza");
}

}

std::vector<double> sampleCurve(const Curve<3> &curve, const Interval &range, const TessellationOptions &options) {
    std::vector<double> ts = sampleToDepth(curve, range, options, 20);
    if (ts.empty()) throw std::domain_error("sampleCurve: bordo fuori scala per la tolleranza");
    return ts;
}

// --- Triangolazione delle facce -------------------------------------------------

namespace {

// Punto del bordo di un poligono nello spazio (u, v) della finestra.
struct BoundaryPoint {
    Vec2 uv;
    Vec3 p;
};

// Campione di un loop: il tratto verso il campione successivo appartiene alla
// fin `fin` (SP-curve traslata di `shift`) tra i parametri t e tNext.
struct LoopSample {
    Vec2 uv;
    Vec3 p;
    int fin;
    double t, tNext;
    Vec2 shift;
    bool straight = false;  // tratto rettilineo in (u, v) lungo la linea di un polo
};

struct LoopRing {
    std::vector<LoopSample> samples;
    Vec2 wrap;  // uv alla chiusura meno uv del primo campione (periodi interi)
};

enum Side { Bottom, Right, Top, Left, Inner };

// Pezzo di loop dentro una cella della finestra, con gli estremi sul bordo della cella.
struct Chain {
    std::vector<BoundaryPoint> points;
    Side start = Inner, end = Inner;
    int cell = 0;
};

// Loop tutto dentro una cella.
struct ClosedRing {
    std::vector<BoundaryPoint> points;
    int cell = 0;
};

// Tabella dei lati (coppie di indici di vertici non negativi) a indirizzamento
// aperto: il raffinamento la interroga milioni di volte e con std::map o
// std::unordered_map (modulo per un primo a ogni accesso) era la parte piu'
// lenta della tassellazione.
template <class V>
class EdgeTable {
public:
    using Key = std::pair<int, int>;

    V *find(const Key &key) {
        const std::size_t slot = locate(pack(key));
        return slot == kNone ? nullptr : &values_[slot];
    }
    const V *find(const Key &key) const { return const_cast<EdgeTable *>(this)->find(key); }
    bool count(const Key &key) const { return find(key) != nullptr; }

    // Le posizioni valgono solo fino alla prossima modifica della tabella.
    std::size_t slotsCount() const { return values_.size(); }
    std::size_t position(const V *value) const { return std::size_t(value - values_.data()); }
    V &tryEmplace(const Key &key, const V &value) {
        const std::uint64_t packed = pack(key);
        // Conserva il primo posto libero, continuando la ricerca oltre
        // le cancellazioni per non inserire due volte la stessa chiave.
        std::size_t slot = kNone;
        if (!keys_.empty()) {
            for (std::size_t i = start(packed);; i = (i + 1) & mask_) {
                cancellationPoint();
                if (keys_[i] == packed) return values_[i];
                if (keys_[i] == kDeleted && slot == kNone) slot = i;
                if (keys_[i] == kEmpty) {
                    if (slot == kNone) slot = i;
                    break;
                }
            }
        }
        if (keys_.empty() || 4 * (used_ + 1) > 3 * keys_.size()) {
            grow();
            slot = start(packed);
            while (keys_[slot] != kEmpty) slot = (slot + 1) & mask_;
        }
        if (keys_[slot] == kEmpty) ++used_;
        keys_[slot] = packed;
        values_[slot] = value;
        ++size_;
        return values_[slot];
    }
    void insert(const Key &key) { tryEmplace(key, V()); }
    // Come position(), solo per un elemento trovato prima di altre modifiche.
    void eraseAt(const V *value) {
        keys_[position(value)] = kDeleted;
        --size_;
    }
    void clear() {
        keys_.clear();
        values_.clear();
        size_ = used_ = 0;
        mask_ = 0;
    }
    template <class F>
    void forEachKey(const F &f) const {
        for (std::uint64_t k : keys_)
            if (k != kEmpty && k != kDeleted) f(Key(int(k >> 32), int(k & 0xffffffffu)));
    }

private:
    static constexpr std::uint64_t kEmpty = ~std::uint64_t(0), kDeleted = ~std::uint64_t(0) - 1;
    static constexpr std::size_t kNone = ~std::size_t(0);
    static std::uint64_t pack(const Key &key) { return std::uint64_t(std::uint32_t(key.first)) << 32 | std::uint32_t(key.second); }
    std::size_t start(std::uint64_t packed) const {
        std::uint64_t h = packed * 0x9E3779B97F4A7C15ull;
        h ^= h >> 29;
        return std::size_t(h) & mask_;
    }
    std::size_t locate(std::uint64_t packed) const {
        if (keys_.empty()) return kNone;
        for (std::size_t slot = start(packed);; slot = (slot + 1) & mask_) {
            cancellationPoint();
            if (keys_[slot] == packed) return slot;
            if (keys_[slot] == kEmpty) return kNone;
        }
    }
    void grow() {
        std::size_t capacity = 16;
        while (capacity < 2 * (size_ + 1)) capacity *= 2;
        std::vector<std::uint64_t> keys(capacity, kEmpty);
        std::vector<V> values(capacity);
        keys.swap(keys_);
        values.swap(values_);
        mask_ = capacity - 1;
        used_ = size_;
        for (std::size_t i = 0; i < keys.size(); ++i) {
            cancellationPoint();
            if (keys[i] == kEmpty || keys[i] == kDeleted) continue;
            std::size_t slot = start(keys[i]);
            while (keys_[slot] != kEmpty) slot = (slot + 1) & mask_;
            keys_[slot] = keys[i];
            values_[slot] = values[i];
        }
    }

    std::vector<std::uint64_t> keys_;
    std::vector<V> values_;
    std::size_t size_ = 0, used_ = 0, mask_ = 0;
};

struct Cell {
    Vec2 lo, hi;
    Vec2 center() const { return 0.5 * (lo + hi); }
};

using detail::RefinementScratch;

class FaceTessellator {
public:
    FaceTessellator(const Body &body, FaceId face, const std::vector<std::vector<double>> &edgeSamples,
                    const TessellationOptions &options, RefinementScratch &scratch)
        : body_(body), faceId_(face), face_(body.face(face)), surface_(*face_.surface), edgeSamples_(edgeSamples),
          options_(options), scratch_(scratch) {
        periodic_[0] = surface_.isUPeriodic();
        periodic_[1] = surface_.isVPeriodic();
        period_[0] = surface_.uPeriod();
        period_[1] = surface_.vPeriod();
    }

    FaceMesh run(bool keepParameters);

private:
    const Body &body_;
    FaceId faceId_;
    const Face &face_;
    const Surface &surface_;
    const std::vector<std::vector<double>> &edgeSamples_;
    const TessellationOptions &options_;
    bool periodic_[2];
    double period_[2];
    double lo_[2] = {0.0, 0.0}, hi_[2] = {0.0, 0.0};  // finestra
    // Bordi delle celle in cui si divide la finestra: i suoi estremi e gli
    // spigoli vivi della superficie (nodi in cui la normale salta), che cosi'
    // diventano lati dei triangoli.
    std::vector<double> cuts_[2];
    double scale_[2] = {1.0, 1.0};  // |Su|, |Sv| tipici

    std::vector<const Fin *> fins_;
    std::vector<LoopRing> rings_;
    std::vector<Chain> chains_;
    std::vector<ClosedRing> closed_;

    // Mesh della faccia.
    std::vector<Vec2> uv_;
    std::vector<Vec3> points_, normals_;
    std::vector<std::array<int, 3>> triangles_;
    // Gli indici del raffinamento sono accodati dopo tutti i punti del bordo.
    // Una coppia ordinata che ne contiene uno non puo' essere un lato fisso.
    std::size_t initialVertices_ = 0;
    bool fixedEdge(const std::pair<int, int> &edge) const {
        return std::size_t(edge.second) < initialVertices_ && fixed_.count(edge);
    }
    EdgeTable<char> fixed_;  // lati del bordo (non si dividono ne' si scambiano)
    EdgeTable<std::array<int, 2>> adjacency_;  // triangoli ai due lati di ogni lato
    RefinementScratch &scratch_;

    int strips(int d) const { return int(cuts_[d].size()) - 1; }
    int cellCount() const { return strips(0) * strips(1); }
    Cell cell(int index) const {
        const int i = index / strips(1), j = index % strips(1);
        return {Vec2(cuts_[0][std::size_t(i)], cuts_[1][std::size_t(j)]), Vec2(cuts_[0][std::size_t(i) + 1], cuts_[1][std::size_t(j) + 1])};
    }
    void buildRings();
    void chooseWindow();
    std::vector<double> creases(int dimension) const;
    void cutRing(const LoopRing &ring);
    double crossingParameter(const LoopSample &sample, int dimension, double line) const;
    std::vector<std::vector<BoundaryPoint>> walkChains(const std::vector<std::size_t> &chains, const Cell &box);
    void appendPath(std::vector<BoundaryPoint> &polygon, const Vec2 &from, const Vec2 &to, const Vec2 &center);
    void subdividePath(const Vec2 &a, const Vec2 &b, const Vec3 &pa, const Vec3 &pb, const Vec2 &center, int depth,
                       std::vector<BoundaryPoint> &out);
    std::vector<BoundaryPoint> rectangle(const Cell &box);
    void triangulate(const std::vector<std::vector<BoundaryPoint>> &polygons, const Vec2 &center);
    int addVertex(const Vec2 &uv, const Vec3 &p, const Vec2 &center);
    int addRefined(const Vec2 &uv, const Vec3 &p, const Vec3 &normal);
    Vec3 surfaceNormal(const Vec2 &uv, const Vec2 &center) const;
    void evaluateBatch(const std::vector<Vec2> &uv, std::vector<Vec3> &points, std::vector<Vec3> &normals) const;
    static std::pair<int, int> key(int a, int b) { return {std::min(a, b), std::max(a, b)}; }
    void link(int t);
    void unlink(int t);
    void legalize(std::vector<std::pair<int, int>> &pending);
    void refine();
};

// Normale in un punto della cella: calcolata appena dentro la cella (sugli
// spigoli vivi vale quella del lato giusto) e, nei punti singolari (poli,
// vertice del cono), un po' piu' dentro.
Vec3 FaceTessellator::surfaceNormal(const Vec2 &uv, const Vec2 &center) const {
    for (double step : {1e-9, 1e-7, 1e-5, 1e-3, 1e-2}) {
        cancellationPoint();
        try {
            const Vec2 q = uv + (center - uv) * step;
            return surface_.normal(q[0], q[1]);
        } catch (const std::exception &) {
        }
    }
    return Vec3(0, 0, 1);
}

// Un arco coassiale sul cono è un parallelo esatto. La SP-curve può
// oscillare entro la sua tolleranza. Il taglio delle orecchie in UV
// scambierebbe allora un intero arco per un triangolo quasi piatto.
// Conserva i punti 3D condivisi e usa la quota analitica in UV fino
// al vertice della fin successiva, solo se tutti i campioni concordano.
static void conicalParallel(const ConicalSurface &cone,const Edge &edge,
                            std::vector<LoopSample> &samples,std::size_t begin,std::size_t end) {
    const auto *arc=dynamic_cast<const Circle<3> *>(edge.curve.get());
    if (!arc || end-begin<2) return;
    const auto &axis=cone.frame().zDir();
    const auto center=arc->center()-cone.frame().origin();
    const double h=dot(center,axis), v=h/std::cos(cone.semiAngle());
    const double radius=cone.referenceRadius()+h*std::tan(cone.semiAngle());
    const auto sine=norm(cross(cross(arc->xAxis(),arc->yAxis()),axis));
    if (sine>angularResolution() || norm(cross(center,axis))+arc->radius()*sine+
        std::abs(std::abs(radius)-arc->radius())>linearResolution()) return;
    for (auto k=begin;k<=end;++k) {
        const auto &p=samples[k%samples.size()];
        if (std::abs(p.uv.y()-v)>linearResolution() ||
            distance(cone.point(p.uv.x(),v),p.p)>linearResolution()) return;
    }
    for (auto k=begin;k<=end;++k) samples[k%samples.size()].uv[1]=v;
}

// Su una NURBS rifilata due SP-curve approssimate possono discordare al
// vertice comune. Una minima piega UV alla fine di un'isoparametrica basta
// per tagliare come orecchio un arco intero. Per la sola mesh allinea anche
// il vertice della fin seguente, conservando tutti i punti 3D condivisi.
static void splineIsoline(const Surface &surface, const Fin &fin, std::vector<LoopSample> &samples,
                          std::size_t begin, std::size_t end) {
    if (end - begin < 2) return;
    const auto *curve = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
    if (!curve) return;
    const auto &first = samples[begin];
    const Vec2 origin = curve->poles().front();
    const Vec2 extent(surface.uDomain().length(), surface.vDomain().length());
    const Vec2 limit = std::sqrt(std::numeric_limits<double>::epsilon()) * extent;
    // Il filtro sui poli considera l'intera SP-curve anche con pochi campioni.
    // Escludi curve puntiformi e ritagli obliqui. La verifica decisiva è in 3D.
    bool constantU = true, constantV = true;
    for (const Vec2 &p : curve->poles()) {
        if (std::abs(p.x() - origin.x()) > limit.x()) constantU = false;
        if (std::abs(p.y() - origin.y()) > limit.y()) constantV = false;
        if (!constantU && !constantV) return;
    }
    if (constantU == constantV) return;
    const int d = constantU ? 0 : 1;
    const double value = first.uv[d];
    for (auto k = begin; k <= end; ++k) {
        const auto &sample = samples[k % samples.size()];
        Vec2 uv = sample.uv;
        if (uv[d] == value) continue;
        if (std::abs(uv[d] - value) > limit[d]) return;
        uv[d] = value;
        if (!(distance(surface.point(uv.x(), uv.y()), sample.p) <= linearResolution())) return;
    }
    for (auto k = begin; k <= end; ++k) samples[k % samples.size()].uv[d] = value;
}

void FaceTessellator::buildRings() {
    // Poli: il loop che vi arriva cammina lungo la linea del polo (tratti
    // rettilinei in (u, v), infittiti con l'angolo) fino alla fin successiva.
    const std::vector<SurfacePole> poles = periodic_[0] ? surfacePoles(surface_) : std::vector<SurfacePole>();
    for (LoopId l : face_.loops) {
        cancellationPoint();
        const std::vector<FinId> fins = body_.loopFins(l);
        if (fins.empty()) continue;
        LoopRing ring;
        Vec2 previous;
        bool first = true;
        Vec2 firstUV;
        int previousPole = -1, firstPole = -1;
        bool previousTop = false;
        double previousNear = 0.0, firstNear = 0.0;  // u dei punti delle fin vicini agli estremi
        Vec3 previousPoint;
        auto walk = [&](const Vec2 &from, double to, int pole) {
            const double length = std::fabs(to - from[0]);
            const int steps = std::max(1, int(std::ceil(length / std::max(0.5 * options_.angle, 1e-3))));
            for (int k = 0; k < steps; ++k) {
                LoopSample sample;
                sample.uv = Vec2(from[0] + (to - from[0]) * k / steps, poles[std::size_t(pole)].v);
                sample.p = previousPoint;
                sample.fin = -1;
                sample.t = sample.tNext = 0.0;
                sample.straight = true;
                ring.samples.push_back(sample);
            }
        };
        // Una pezza triangolare rappresentata su un dominio rettangolare ha
        // un lato parametrico collassato in un solo vertice 3D. Non esiste un
        // edge topologico lungo quel lato: completa esplicitamente il giro in
        // (u,v) quando il segmento e' davvero singolare sulla superficie.
        const auto walkCollapsed = [&](const Vec2 &from, const Vec2 &to, const Vec3 &point, double tolerance) {
            if (distance(from, to) <= 1e-12) return true;
            try {
                // Gli estremi di SP-curve consecutive differiscono spesso di
                // 1e-12..1e-10 per arrotondamento: e' un vertice, non un lato
                // collassato. Un campione in piu' quasi coincidente con quello
                // della fin successiva rovina la triangolazione (un poligono
                // degenere percorso due volte, una "membrana" piatta a video).
                // Il salto si misura con la derivata maggiore, che resta
                // finita anche lungo un vero lato collassato.
                Vec3 d[4];
                surface_.evaluate(from[0], from[1], 1, d);
                const double speed = std::max(norm(d[Surface::derivativeIndex(1, 0, 1)]), norm(d[Surface::derivativeIndex(0, 1, 1)]));
                // Soglia: la tolleranza del giunto (gli scarti di arrotondamento
                // crescono con le coordinate); i lati collassati veri valgono
                // decine di unita'.
                if (distance(from, to) * speed <= tolerance) return true;
                // Verifica anche la derivata nella direzione del salto. I
                // soli campioni geometrici qui sotto possono aliasare un
                // salto di piu' periodi (per esempio 4 giri su un cilindro:
                // a 1/4, 1/2 e 3/4 si torna sempre allo stesso punto) e farlo
                // passare per un lato collassato, aggiungendo poi punti UV
                // lontani associati tutti allo stesso vertice 3D.
                const Vec2 delta = to - from;
                for (double f : {0.211324865405187, 0.5, 0.788675134594813}) {
                    const Vec2 q = from + f * delta;
                    surface_.evaluate(q[0], q[1], 1, d);
                    const Vec3 along = delta[0] * d[Surface::derivativeIndex(1, 0, 1)]
                                     + delta[1] * d[Surface::derivativeIndex(0, 1, 1)];
                    if (norm(along) > tolerance) return false;
                }
                for (double f : {0.25, 0.5, 0.75})
                    if (distance(surface_.point((1.0 - f) * from[0] + f * to[0],
                                                (1.0 - f) * from[1] + f * to[1]), point) > tolerance) return false;
            } catch (const std::exception &) {
                return false;
            }
            const double count = std::ceil(distance(from, to) / std::max(0.5 * options_.angle, 1e-3));
            if (!(count <= 1e6)) throw std::domain_error("tessellate: lato collassato fuori dal dominio");
            const int steps = std::max(1, int(count));
            for (int k = 0; k < steps; ++k) {
                LoopSample sample;
                sample.uv = from + (to - from) * (double(k) / steps);
                sample.p = point;
                sample.fin = -1;
                sample.t = sample.tNext = 0.0;
                sample.straight = true;
                ring.samples.push_back(sample);
            }
            return true;
        };
        for (FinId f : fins) {
            cancellationPoint();
            const Fin &fin = body_.fin(f);
            const Edge &edge = body_.edge(fin.edge);
            if (!fin.pcurve) throw std::logic_error("tessellate: fin senza SP-curve");
            const int finIndex = int(fins_.size());
            fins_.push_back(&fin);
            std::vector<double> ts = edgeSamples_.at(std::size_t(fin.edge.index));
            if (!fin.sense) std::reverse(ts.begin(), ts.end());
            const double tolerance = std::max(1e-6, 10.0 * edge.tolerance);
            const int startPole = poles.empty() ? -1 : poleIndex(poles, edge.curve->point(ts.front()), tolerance);
            Vec2 shift;
            const Vec2 start = fin.pcurve->point(ts.front());
            const double startNear = fin.pcurve->point(ts.front() + (ts.back() - ts.front()) * 0.02)[0];
            if (first) {
                firstUV = start;
                firstNear = startNear;
                firstPole = startPole;
                first = false;
            } else {
                for (int d = 0; d < 2; ++d)
                    if (periodic_[d]) shift[d] = period_[d] * std::round((previous[d] - start[d]) / period_[d]);
                if (startPole >= 0 && startPole == previousPole) {
                    const double target = poleWalk(previous[0], start[0], period_[0], previousTop, face_.sense, previousNear, startNear);
                    walk(previous, target, startPole);
                    shift[0] = target - start[0];
                } else if (distance(previousPoint, edge.curve->point(ts.front())) <= tolerance) {
                    walkCollapsed(previous, start, previousPoint, tolerance);
                }
            }
            for (std::size_t j = 0; j + 1 < ts.size(); ++j) {
                LoopSample sample;
                sample.uv = fin.pcurve->point(ts[j]) + shift;
                sample.p = edge.curve->point(ts[j]);
                sample.fin = finIndex;
                sample.t = ts[j];
                sample.tNext = ts[j + 1];
                sample.shift = shift;
                ring.samples.push_back(sample);
            }
            previous = fin.pcurve->point(ts.back()) + shift;
            previousNear = fin.pcurve->point(ts.back() + (ts.front() - ts.back()) * 0.02)[0] + shift[0];
            previousPoint = edge.curve->point(ts.back());
            previousPole = poles.empty() ? -1 : poleIndex(poles, previousPoint, tolerance);
            if (previousPole >= 0) previousTop = fin.pcurve->point(ts[ts.size() - 2])[1] < poles[std::size_t(previousPole)].v;
        }
        if (ring.samples.empty()) continue;
        if (firstPole >= 0 && firstPole == previousPole) {
            const double target = poleWalk(previous[0], firstUV[0], period_[0], previousTop, face_.sense, previousNear, firstNear);
            walk(previous, target, firstPole);
            previous[0] = target;
        } else if (distance(previousPoint, ring.samples.front().p) <= 1e-6) {
            walkCollapsed(previous, firstUV, previousPoint, 1e-6);
        }
        if (surface_.type() == SurfaceType::Cone || surface_.type() == SurfaceType::BSpline) {
            for (std::size_t begin = 0; begin < ring.samples.size();) {
                const auto index = ring.samples[begin].fin;
                std::size_t end = begin + 1;
                while (end < ring.samples.size() && ring.samples[end].fin == index) ++end;
                if (index >= 0) {
                    const Fin &fin = *fins_[index];
                    if (surface_.type() == SurfaceType::Cone)
                        conicalParallel(static_cast<const ConicalSurface &>(surface_), body_.edge(fin.edge),
                                        ring.samples, begin, end);
                    else
                        splineIsoline(surface_, fin, ring.samples, begin, end);
                }
                begin = end;
            }
        }
        ring.wrap = previous - firstUV;
        for (int d = 0; d < 2; ++d) ring.wrap[d] = periodic_[d] ? period_[d] * std::round(ring.wrap[d] / period_[d]) : 0.0;
        rings_.push_back(std::move(ring));
    }
}

// Nodi della superficie nella finestra in cui la normale e' discontinua.
std::vector<double> FaceTessellator::creases(int d) const {
    const int o = 1 - d;
    std::vector<double> result;
    const double width = hi_[d] - lo_[d];
    std::vector<double> breaks;
    if (periodic_[d]) {
        const Interval domain = d == 0 ? surface_.uDomain() : surface_.vDomain();
        const Interval base{domain.lo, domain.lo + period_[d]};
        breaks = d == 0 ? surface_.uBreakpoints(base) : surface_.vBreakpoints(base);
        for (double &b : breaks) b -= period_[d] * std::floor((b - lo_[d]) / period_[d]);
    } else {
        const Interval range{lo_[d], hi_[d]};
        breaks = d == 0 ? surface_.uBreakpoints(range) : surface_.vBreakpoints(range);
    }
    const double h = 1e-7 * width;
    for (double b : breaks) {
        cancellationPoint();
        if (b <= lo_[d] + 1e-9 * width || b >= hi_[d] - 1e-9 * width) continue;
        bool crease = false;
        for (double s : {0.2, 0.5, 0.8}) {
            cancellationPoint();
            const double other = lo_[o] + s * (hi_[o] - lo_[o]);
            try {
                Vec2 left, right;
                left[d] = b - h;
                right[d] = b + h;
                left[o] = right[o] = other;
                const Vec3 nl = surface_.normal(left[0], left[1]), nr = surface_.normal(right[0], right[1]);
                crease = crease || angleBetween(nl, nr) > 1e-3;
            } catch (const std::exception &) {
            }
        }
        if (crease) result.push_back(b);
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

// Finestra di un periodo nelle direzioni periodiche, con il taglio nel
// piu' grande intervallo libero dai campioni (il taglio non passa per un campione).
void FaceTessellator::chooseWindow() {
    for (int d = 0; d < 2; ++d) {
        cancellationPoint();
        const Interval domain = d == 0 ? surface_.uDomain() : surface_.vDomain();
        std::vector<double> values;
        for (const LoopRing &ring : rings_)
            for (const LoopSample &sample : ring.samples) values.push_back(sample.uv[d]);
        if (periodic_[d]) {
            const double p = period_[d];
            if (values.empty()) {
                lo_[d] = domain.lo;
            } else {
                for (double &value : values) value -= p * std::floor(value / p);
                std::sort(values.begin(), values.end());
                double bestGap = values.front() + p - values.back(), cut = values.back() + 0.5 * bestGap;
                for (std::size_t i = 0; i + 1 < values.size(); ++i)
                    if (values[i + 1] - values[i] > bestGap) {
                        bestGap = values[i + 1] - values[i];
                        cut = 0.5 * (values[i] + values[i + 1]);
                    }
                lo_[d] = cut - p * std::floor(cut / p);
            }
            hi_[d] = lo_[d] + p;
        } else if (domain.isFinite()) {
            lo_[d] = domain.lo;
            hi_[d] = domain.hi;
        } else if (!values.empty()) {
            // Il vertice del cono puo' essere dentro la faccia: la finestra lo comprende.
            if (d == 1 && surface_.type() == SurfaceType::Cone) {
                const auto &cone = static_cast<const ConicalSurface &>(surface_);
                values.push_back(-cone.referenceRadius() / std::sin(cone.semiAngle()));
            }
            lo_[d] = *std::min_element(values.begin(), values.end());
            hi_[d] = *std::max_element(values.begin(), values.end());
        } else {
            throw std::domain_error("tessellate: faccia illimitata");
        }
    }
    for (int d = 0; d < 2; ++d) {
        cancellationPoint();
        cuts_[d] = {lo_[d]};
        for (double c : creases(d)) cuts_[d].push_back(c);
        cuts_[d].push_back(hi_[d]);
    }
    // Scala tipica di u e v per triangolare in un piano quasi isometrico.
    Vec3 d[4];
    surface_.evaluate(0.5 * (lo_[0] + hi_[0]), 0.5 * (lo_[1] + hi_[1]), 1, d);
    const double su = norm(d[Surface::derivativeIndex(1, 0, 1)]), sv = norm(d[Surface::derivativeIndex(0, 1, 1)]);
    scale_[0] = su > 1e-12 ? su : 1.0;
    scale_[1] = sv > 1e-12 ? sv : 1.0;
}

double FaceTessellator::crossingParameter(const LoopSample &sample, int dimension, double line) const {
    const Curve<2> &pcurve = *fins_[std::size_t(sample.fin)]->pcurve;
    double a = sample.t, b = sample.tNext;
    double fa = pcurve.point(a)[dimension] + sample.shift[dimension] - line;
    for (int i = 0; i < 60; ++i) {
        cancellationPoint();
        const double m = 0.5 * (a + b);
        const double fm = pcurve.point(m)[dimension] + sample.shift[dimension] - line;
        if ((fm < 0.0) == (fa < 0.0)) {
            a = m;
            fa = fm;
        } else {
            b = m;
        }
    }
    return 0.5 * (a + b);
}

// Spezza il loop dove attraversa i bordi delle celle: catene con gli estremi
// sul bordo di una cella, o un poligono chiuso se resta in una cella.
void FaceTessellator::cutRing(const LoopRing &ring) {
    const std::size_t n = ring.samples.size();
    int strip[2];
    double period[2];  // periodi interi tra le coordinate srotolate e quelle della finestra
    for (int d = 0; d < 2; ++d) {
        cancellationPoint();
        const double x = ring.samples[0].uv[d];
        period[d] = periodic_[d] ? std::floor((x - lo_[d]) / period_[d]) : 0.0;
        const double r = x - period[d] * period_[d];
        strip[d] = int(std::upper_bound(cuts_[d].begin(), cuts_[d].end(), r) - cuts_[d].begin()) - 1;
        strip[d] = std::clamp(strip[d], 0, strips(d) - 1);
    }
    auto local = [&](const Vec2 &uv) { return Vec2(uv[0] - period[0] * period_[0], uv[1] - period[1] * period_[1]); };
    auto cellIndex = [&] { return strip[0] * strips(1) + strip[1]; };

    std::vector<Chain> pieces;
    Chain current;
    for (std::size_t i = 0; i < n; ++i) {
        cancellationPoint();
        const LoopSample &sample = ring.samples[i];
        if (current.points.empty() || distance(current.points.back().p, sample.p) != 0.0 || distance(current.points.back().uv, local(sample.uv)) > 1e-12)
            current.points.push_back({local(sample.uv), sample.p});
        const Vec2 a = sample.uv, b = i + 1 < n ? ring.samples[i + 1].uv : ring.samples[0].uv + ring.wrap;
        // Attraversamenti del tratto, in ordine lungo il tratto.
        struct Crossing {
            double fraction;
            int dimension;
            double line;
            bool positive;
        };
        std::vector<Crossing> crossings;
        for (int d = 0; d < 2; ++d) {
            cancellationPoint();
            const double lower = std::min(a[d], b[d]), upper = std::max(a[d], b[d]);
            if (upper <= lower) continue;
            // Un campione sul bordo di una cella (i nodi della superficie sono
            // anche nodi delle curve) appartiene alla cella sopra: intervalli
            // semiaperti, come nell'assegnazione delle celle.
            const bool positive = b[d] > a[d];
            auto consider = [&](double line) {
                if (positive ? (line > a[d] && line <= b[d]) : (line > b[d] && line <= a[d]))
                    crossings.push_back({(line - a[d]) / (b[d] - a[d]), d, line, positive});
            };
            if (periodic_[d]) {
                // SP-curve corrotte: attraversamenti senza limite oppure un
                // indice di periodo che non puo' piu' avanzare di uno.
                if (!(upper - lower <= 64.0 * period_[d]) || std::max(std::fabs(lower), std::fabs(upper)) > 1e9 * period_[d])
                    throw std::domain_error("tessellate: loop fuori dai periodi della superficie");
                for (int c = 0; c < strips(d); ++c) {
                    const double base = cuts_[d][std::size_t(c)];
                    for (double k = std::ceil((lower - base) / period_[d]); base + k * period_[d] <= upper; k += 1.0)
                        consider(base + k * period_[d]);
                }
            } else {
                for (int c = 1; c < strips(d); ++c) consider(cuts_[d][std::size_t(c)]);
            }
        }
        std::sort(crossings.begin(), crossings.end(), [](const Crossing &x, const Crossing &y) { return x.fraction < y.fraction; });
        for (const Crossing &crossing : crossings) {
            cancellationPoint();
            const int d = crossing.dimension;
            Vec2 uv;
            Vec3 p;
            if (sample.straight) {
                uv = a + crossing.fraction * (b - a);
                p = sample.p;
            } else {
                const double t = crossing.fraction <= 0.0   ? sample.t
                               : crossing.fraction >= 1.0 ? sample.tNext
                                                          : crossingParameter(sample, d, crossing.line);
                uv = fins_[std::size_t(sample.fin)]->pcurve->point(t) + sample.shift;
                p = body_.edge(fins_[std::size_t(sample.fin)]->edge).curve->point(t);
            }
            // Fine della catena sul bordo della cella corrente.
            Vec2 end = local(uv);
            end[d] = cuts_[d][std::size_t(strip[d] + (crossing.positive ? 1 : 0))];
            if (!current.points.empty() && distance(current.points.back().p, p) == 0.0 && distance(current.points.back().uv, end) <= 1e-12)
                current.points.pop_back();
            current.points.push_back({end, p});
            current.end = d == 0 ? (crossing.positive ? Right : Left) : (crossing.positive ? Top : Bottom);
            current.cell = cellIndex();
            pieces.push_back(std::move(current));
            current = Chain();
            if (crossing.positive) {
                if (++strip[d] == strips(d)) {
                    strip[d] = 0;
                    period[d] += 1.0;
                }
            } else if (--strip[d] < 0) {
                strip[d] = strips(d) - 1;
                period[d] -= 1.0;
            }
            Vec2 start = local(uv);
            start[d] = cuts_[d][std::size_t(strip[d] + (crossing.positive ? 0 : 1))];
            current.points.push_back({start, p});
            current.start = d == 0 ? (crossing.positive ? Left : Right) : (crossing.positive ? Bottom : Top);
        }
    }
    if (pieces.empty()) {
        closed_.push_back({std::move(current.points), cellIndex()});
        return;
    }
    // Il tratto prima del primo attraversamento chiude l'ultima catena.
    Chain &head = pieces.front();
    std::size_t skip = !current.points.empty() && distance(current.points.back().p, head.points.front().p) == 0.0
                               && distance(current.points.back().uv, head.points.front().uv) <= 1e-12
                           ? 1
                           : 0;
    current.points.insert(current.points.end(), head.points.begin() + std::ptrdiff_t(skip), head.points.end());
    current.end = head.end;
    current.cell = head.cell;
    head = std::move(current);
    for (Chain &chain : pieces) chains_.push_back(std::move(chain));
}

void FaceTessellator::subdividePath(const Vec2 &a, const Vec2 &b, const Vec3 &pa, const Vec3 &pb, const Vec2 &center, int depth,
                                    std::vector<BoundaryPoint> &out) {
    const Vec2 m = 0.5 * (a + b);
    const Vec3 pm = surface_.point(m[0], m[1]);
    // Anche i lati degeneri (poli, vertice del cono) si dividono se la normale
    // cambia lungo il lato: i triangoli che vi arrivano hanno cosi' ciascuno
    // il suo vertice, con il suo u.
    bool split = depth < 14 && ((options_.maxEdgeLength > 0.0 && distance(pa, pb) > options_.maxEdgeLength)
                                || distanceToSegment(pm, pa, pb) > options_.deflection
                                || angleBetween(surfaceNormal(a, center), surfaceNormal(m, center)) > 0.5 * options_.angle
                                || angleBetween(surfaceNormal(m, center), surfaceNormal(b, center)) > 0.5 * options_.angle);
    if (!split && depth < 14 && options_.normalInterpolationAngle > 0. && surface_.type() == SurfaceType::BSpline &&
        distance(pa, pb) > .5 * options_.deflection)
        split = interpolatedNormalMisses(pa, pb, pm, surfaceNormal(a, center), surfaceNormal(b, center),
                                         surfaceNormal(m, center), options_.normalInterpolationAngle);
    if (!split && depth < 14) {
        for (double s : {0.25, 0.75}) {
            cancellationPoint();
            const Vec2 q = a + s * (b - a);
            if (distanceToSegment(surface_.point(q[0], q[1]), pa, pb) > options_.deflection) split = true;
        }
    }
    if (!split) return;
    subdividePath(a, m, pa, pm, center, depth + 1, out);
    out.push_back({m, pm});
    subdividePath(m, b, pm, pb, center, depth + 1, out);
}

// Tratto rettilineo nello spazio (u, v) lungo il bordo di una cella (esclusi
// gli estremi), infittito come gli edge. Lo stesso lato visto da due celle
// (o dai due lati di un taglio periodico) si campiona nello stesso modo
// ordinando gli estremi.
void FaceTessellator::appendPath(std::vector<BoundaryPoint> &polygon, const Vec2 &from, const Vec2 &to, const Vec2 &center) {
    const bool swap = from[0] > to[0] || (from[0] == to[0] && from[1] > to[1]);
    const Vec2 a = swap ? to : from, b = swap ? from : to;
    std::vector<BoundaryPoint> points;
    subdividePath(a, b, surface_.point(a[0], a[1]), surface_.point(b[0], b[1]), center, 0, points);
    if (swap) std::reverse(points.begin(), points.end());
    polygon.insert(polygon.end(), points.begin(), points.end());
}

// Ricompone i poligoni di una cella: dalla fine di ogni catena si prosegue
// lungo il bordo della cella in senso antiorario fino al prossimo inizio.
std::vector<std::vector<BoundaryPoint>> FaceTessellator::walkChains(const std::vector<std::size_t> &chains, const Cell &box) {
    std::vector<std::vector<BoundaryPoint>> polygons;
    const double w = box.hi[0] - box.lo[0], h = box.hi[1] - box.lo[1], total = 2.0 * (w + h);
    const Vec2 corners[4] = {Vec2(box.hi[0], box.lo[1]), box.hi, Vec2(box.lo[0], box.hi[1]), box.lo};
    const double cornerPositions[4] = {w, w + h, 2.0 * w + h, total};
    auto perimeter = [&](const Vec2 &uv, Side side) {
        switch (side) {
        case Bottom: return uv[0] - box.lo[0];
        case Right: return w + uv[1] - box.lo[1];
        case Top: return w + h + box.hi[0] - uv[0];
        case Left: return 2.0 * w + h + box.hi[1] - uv[1];
        default: return 0.0;
        }
    };
    std::vector<bool> used(chains.size(), false);
    for (std::size_t first = 0; first < chains.size(); ++first) {
        cancellationPoint();
        if (used[first]) continue;
        std::vector<BoundaryPoint> polygon;
        std::size_t current = first;
        used[first] = true;
        for (std::size_t guard = 0; guard <= chains.size(); ++guard) {
            cancellationPoint();
            const Chain &chain = chains_[chains[current]];
            polygon.insert(polygon.end(), chain.points.begin(), chain.points.end());
            const double sEnd = perimeter(chain.points.back().uv, chain.end);
            // Prossimo inizio di catena lungo il bordo in senso antiorario.
            std::size_t next = chains.size();
            double best = 1e300;
            for (std::size_t k = 0; k < chains.size(); ++k) {
                if (used[k] && k != first) continue;
                const Chain &candidate = chains_[chains[k]];
                double gap = perimeter(candidate.points.front().uv, candidate.start) - sEnd;
                // Due catene possono finire e cominciare nello stesso punto
                // della cucitura. Quella distanza e' zero, non un giro intero
                // del rettangolo: trasformarla in `total` ricomponeva anche la
                // regione complementare e sovrapponeva piu' copie della faccia
                // dopo sottrazioni elicoidali e filettature interne.
                const double perimeterTolerance = 1e-12 * total;
                if (gap < -perimeterTolerance) gap += total;
                else if (std::fabs(gap) <= perimeterTolerance) gap = 0.0;
                // Piu' catene possono coincidere sul bordo (per esempio le
                // circonferenze sovrapposte alle estremita' di uno sweep
                // elicoidale). Vanno accoppiate come parentesi, dall'ultima
                // alla prima; se si sta tornando alla catena iniziale si
                // chiude invece subito il poligono corrente. Scegliere sempre
                // la prima fondeva regioni annidate e creava triangoli che
                // attraversavano il vuoto della sottrazione.
                const bool sameGap = std::fabs(gap - best) <= perimeterTolerance;
                if (gap < best - perimeterTolerance || (sameGap && (k == first || next != first))) {
                    best = gap;
                    next = k;
                }
            }
            if (next == chains.size()) throw std::domain_error("tessellate: bordo della cella non ricomposto");
            // Angoli della cella tra la fine e il prossimo inizio.
            Vec2 from = chain.points.back().uv;
            for (int turn = 0; turn < 8; ++turn) {
                const int c = turn % 4;
                // Un angolo che coincide (a meno dell'arrotondamento) con un estremo non si aggiunge.
                const double gap = cornerPositions[c] - sEnd + (turn >= 4 ? total : 0.0);
                if (gap <= 1e-9 * total || gap >= best - 1e-9 * total) continue;
                appendPath(polygon, from, corners[c], box.center());
                polygon.push_back({corners[c], surface_.point(corners[c][0], corners[c][1])});
                from = corners[c];
            }
            appendPath(polygon, from, chains_[chains[next]].points.front().uv, box.center());
            if (next == first) break;
            used[next] = true;
            current = next;
        }
        polygons.push_back(std::move(polygon));
    }
    return polygons;
}

std::vector<BoundaryPoint> FaceTessellator::rectangle(const Cell &box) {
    const Vec2 corners[4] = {box.lo, Vec2(box.hi[0], box.lo[1]), box.hi, Vec2(box.lo[0], box.hi[1])};
    std::vector<BoundaryPoint> polygon;
    for (int c = 0; c < 4; ++c) {
        cancellationPoint();
        polygon.push_back({corners[c], surface_.point(corners[c][0], corners[c][1])});
        appendPath(polygon, corners[c], corners[(c + 1) % 4], box.center());
    }
    return polygon;
}

double signedArea(const std::vector<BoundaryPoint> &polygon) {
    double area = 0.0;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) area += cross(polygon[j].uv, polygon[i].uv);
    return 0.5 * area;
}

bool insidePolygon(const std::vector<BoundaryPoint> &polygon, const Vec2 &q) {
    bool inside = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        cancellationPoint();
        const Vec2 &a = polygon[i].uv, &b = polygon[j].uv;
        if ((a[1] > q[1]) != (b[1] > q[1]) && q[0] < (b[0] - a[0]) * (q[1] - a[1]) / (b[1] - a[1]) + a[0]) inside = !inside;
    }
    return inside;
}

int FaceTessellator::addVertex(const Vec2 &uv, const Vec3 &p, const Vec2 &center) {
    uv_.push_back(uv);
    points_.push_back(p);
    normals_.push_back(surfaceNormal(uv, center));
    return int(uv_.size()) - 1;
}

// Poligoni di una cella: esterni antiorari, fori orari (assegnati
// all'esterno piu' piccolo che li contiene).
// Su un cilindro o tronco di cono le due sezioni possono essere quasi orizzontali
// in UV. Le minime oscillazioni del fit non devono creare diagonali fra
// punti lontani dello stesso anello. Unire le due catene in ordine di u.
// Sono ammessi solo due lati verticali di cucitura e triangoli positivi.
static bool periodicStrip(const std::vector<Vec2> &ring, std::vector<std::array<int, 3>> &strip) {
    const int n = int(ring.size());
    if (n < 4) return false;
    int lower = -1, upper = -1;
    for (int i = 0; i < n; ++i) {
        const auto &a = ring[i], &b = ring[(i + 1) % n];
        if (a.x() != b.x()) continue;
        int &start = a.y() > b.y() ? lower : upper;
        if (start >= 0) return false;
        start = (i + 1) % n;
    }
    if (lower < 0 || upper < 0) return false;
    int a = lower, b = (lower + n - 1) % n;
    const int end = (upper + n - 1) % n;
    while (a != end || b != upper) {
        const int nextA = (a + 1) % n, nextB = (b + n - 1) % n;
        if ((a != end && ring[nextA].x() <= ring[a].x()) || (b != upper && ring[nextB].x() <= ring[b].x())) return false;
        const bool advance = b == upper || (a != end && ring[nextA].x() <= ring[nextB].x());
        const int c = advance ? nextA : nextB;
        const Vec2 u = ring[c] - ring[a], v = ring[b] - ring[a];
        if (!(u.x() * v.y() > u.y() * v.x())) return false;
        strip.push_back({a, c, b});
        if (advance) a = c;
        else b = c;
    }
    return int(strip.size()) == n - 2;
}

// Sul toro la cucitura segue un meridiano curvo. Conservare tutti i
// campioni dei due lati verticali suddividendo il triangolo incidente.
static bool torusStrip(const std::vector<Vec2> &ring, std::vector<std::array<int,3>> &strip) {
    const int n=int(ring.size());
    std::vector<int> ids;
    std::vector<Vec2> corners;
    for (int i=0;i<n;++i) {
        const auto &p=ring[(i+n-1)%n], &q=ring[i], &r=ring[(i+1)%n];
        if (p.x()==q.x() && r.x()==q.x()) {
            if ((q.y()-p.y())*(r.y()-q.y())<=0.) return false;
            continue;
        }
        ids.push_back(i);
        corners.push_back(q);
    }
    std::vector<std::array<int,3>> base;
    if (!periodicStrip(corners,base)) return false;
    for (auto t:base) {
        for (auto &id:t) id=ids[id];
        bool split=false;
        for (int j=0;j<3;++j) {
            const int a=t[j], b=t[(j+1)%3], c=t[(j+2)%3];
            if (ring[a].x()!=ring[b].x() || (a+1)%n==b) continue;
            for (int i=a;i!=b;i=(i+1)%n) {
                if (ring[i].x()!=ring[a].x()) return false;
                strip.push_back({i,(i+1)%n,c});
            }
            split=true;
            break;
        }
        if (!split) strip.push_back(t);
    }
    return int(strip.size())==n-2;
}

void FaceTessellator::triangulate(const std::vector<std::vector<BoundaryPoint>> &input, const Vec2 &center) {
    // Un poligono che ripassa per lo stesso punto (loop "pizzicato", per
    // esempio sul toro tagliato da un piano bitangente) si divide li' in
    // poligoni semplici: earcut non gestisce i poligoni che si toccano.
    std::vector<std::vector<BoundaryPoint>> polygons;
    const double gap = 1e-7 * (std::fabs(center[0]) + std::fabs(center[1]) + 1.0);
    const auto touching = [&](const BoundaryPoint &a, const BoundaryPoint &b) {
        return !(distance(a.uv, b.uv) > gap) && !(distance(a.p, b.p) > 1e-9 * (1.0 + norm(a.p)));
    };
    // Quasi tutti i contorni non si toccano: lo si verifica ordinando i punti
    // lungo una direzione obliqua ai lati della finestra, senza le coppie.
    std::vector<std::pair<double, std::size_t>> order;
    const auto pinched = [&](const std::vector<BoundaryPoint> &polygon) {
        const std::size_t n = polygon.size();
        if (n < 64) return true;
        order.clear();
        for (std::size_t i = 0; i < n; ++i) {
            const double along = 0.8 * polygon[i].uv[0] + 0.6 * polygon[i].uv[1];
            if (!std::isfinite(along)) return true;
            order.push_back({along, i});
        }
        std::sort(order.begin(), order.end());
        for (std::size_t a = 0; a < n; ++a) {
            cancellationPoint();
            for (std::size_t b = a + 1; b < n && order[b].first - order[a].first <= 2.0 * gap; ++b) {
                const auto [i, j] = std::minmax(order[a].second, order[b].second);
                if (j - i >= 2 && !(i == 0 && j + 1 == n) && touching(polygon[i], polygon[j])) return true;
            }
        }
        return false;
    };
    // Pila esplicita: un contorno corrotto puo' toccarsi migliaia di volte.
    // Il secondo campo e' il primo punto non ancora confrontato: quelli prima
    // non toccano nessun altro punto del poligono.
    std::vector<std::pair<std::vector<BoundaryPoint>, std::size_t>> pending;
    for (const std::vector<BoundaryPoint> &source : input) {
        if (!pinched(source)) {
            polygons.push_back(source);
            continue;
        }
        pending.push_back({source, 0});
        while (!pending.empty()) {
            auto [polygon, i] = std::move(pending.back());
            pending.pop_back();
            std::size_t j = 0;
            for (; i < polygon.size(); ++i) {
                cancellationPoint();
                for (j = i + 2; j < polygon.size(); ++j)
                    if (!(i == 0 && j + 1 == polygon.size()) && touching(polygon[i], polygon[j])) break;
                if (j < polygon.size()) break;
            }
            if (i >= polygon.size()) {
                polygons.push_back(std::move(polygon));
                continue;
            }
            const auto from = polygon.begin() + std::ptrdiff_t(i), to = polygon.begin() + std::ptrdiff_t(j);
            std::vector<BoundaryPoint> inner(from, to);
            polygon.erase(from, to);
            pending.push_back({std::move(polygon), i});
            pending.push_back({std::move(inner), 1});
        }
    }
    std::vector<std::size_t> outers, holes;
    std::vector<double> areas;
    for (std::size_t i = 0; i < polygons.size(); ++i) {
        cancellationPoint();
        areas.push_back(polygons[i].size() >= 3 ? signedArea(polygons[i]) : 0.0);
        if (areas[i] > 0.0) outers.push_back(i);
        else if (areas[i] < 0.0) holes.push_back(i);
    }
    std::vector<std::vector<std::size_t>> holesOf(polygons.size());
    for (std::size_t hole : holes) {
        cancellationPoint();
        std::size_t owner = polygons.size();
        for (std::size_t outer : outers)
            if (insidePolygon(polygons[outer], polygons[hole].front().uv) && (owner == polygons.size() || areas[outer] < areas[owner]))
                owner = outer;
        if (owner == polygons.size() && !outers.empty())
            owner = *std::max_element(outers.begin(), outers.end(), [&](std::size_t a, std::size_t b) { return areas[a] < areas[b]; });
        if (owner != polygons.size()) holesOf[owner].push_back(hole);
    }
    auto scaled = [&](const Vec2 &uv) { return Vec2(uv[0] * scale_[0], uv[1] * scale_[1]); };
    for (std::size_t outer : outers) {
        cancellationPoint();
        std::vector<int> ids;
        std::vector<Vec2> outerRing;
        std::vector<std::vector<Vec2>> holeRings;
        auto addRing = [&](const std::vector<BoundaryPoint> &polygon, std::vector<Vec2> &ring) {
            const int first = int(uv_.size());
            for (std::size_t i = 0; i < polygon.size(); ++i) {
                const int id = addVertex(polygon[i].uv, polygon[i].p, center);
                ids.push_back(id);
                ring.push_back(scaled(polygon[i].uv));
                const int next = i + 1 < polygon.size() ? id + 1 : first;
                fixed_.insert(key(id, next));
            }
        };
        addRing(polygons[outer], outerRing);
        for (std::size_t hole : holesOf[outer]) {
            cancellationPoint();
            holeRings.emplace_back();
            addRing(polygons[hole], holeRings.back());
        }
        std::vector<std::array<int, 3>> initial;
        const bool torus=surface_.type()==SurfaceType::Torus;
        if ((!torus && surface_.type() != SurfaceType::Cone && surface_.type() != SurfaceType::Cylinder) ||
            !holeRings.empty() || rings_.size() != 2 ||
            rings_[0].wrap.x() == 0. || rings_[0].wrap.x() != -rings_[1].wrap.x() ||
            !(torus ? torusStrip(outerRing,initial) : periodicStrip(outerRing,initial)))
            initial = triangulatePolygon(outerRing, holeRings);
        if (torus) {
            // Una triangolazione parziale lascia diagonali senza vicino.
            // refine() non può dividere quelle corde, neppure se lunghissime.
            const auto complete = [&] {
                if (initial.size() + 2 != ids.size() + 2 * holeRings.size()) return false;
                for (const auto &t : initial) {
                    const Vec2 a = scaled(uv_[ids[t[0]]]), b = scaled(uv_[ids[t[1]]]), c = scaled(uv_[ids[t[2]]]);
                    if (!(cross(b-a,c-a) > 1e-10 * norm(b-a) * norm(c-b))) return false;
                }
                return true;
            };
            if (!complete()) {
                EarCut retry(true);
                retry.run(outerRing, holeRings);
                initial = std::move(retry.triangles);
                if (!complete()) throw std::domain_error("tessellate: contorno toroidale incompleto");
            }
        }
        for (const auto &t : initial)
            triangles_.push_back({ids[std::size_t(t[0])], ids[std::size_t(t[1])], ids[std::size_t(t[2])]});
    }
}

int FaceTessellator::addRefined(const Vec2 &uv, const Vec3 &p, const Vec3 &normal) {
    uv_.push_back(uv);
    points_.push_back(p);
    normals_.push_back(squaredNorm(normal) == 0.0 ? surfaceNormal(uv, uv) : normal);
    return int(uv_.size()) - 1;
}

// Punti dei parametri dati e, se l'acceleratore li da', le normali: con
// l'acceleratore se il lotto e' abbastanza grande e la superficie e' sua,
// altrimenti sulla CPU. Le normali mancanti (vettore nullo) si calcolano
// sulla CPU quando il punto diventa un vertice (addRefined): la maggior parte
// dei punti serve solo a decidere se dividere.
void FaceTessellator::evaluateBatch(const std::vector<Vec2> &uv, std::vector<Vec3> &points, std::vector<Vec3> &normals) const {
    points.resize(uv.size());
    // Senza controllo di interpolazione la CPU valuta solo le normali dei vertici confermati.
    normals.clear();
    if (options_.accelerator && uv.size() >= options_.acceleratorMinimumBatch) {
        normals.resize(uv.size());
        if (options_.accelerator->evaluate(surface_, uv.data(), uv.size(), points.data(), normals.data())) return;
        normals.clear();
    }
    if (options_.normalInterpolationAngle > 0. && surface_.type() == SurfaceType::BSpline) {
        // Sul percorso CPU riusa la stessa valutazione per punto e normale.
        normals.resize(uv.size());
        for (std::size_t i = 0; i < uv.size(); ++i) {
            Vec3 d[4];
            surface_.evaluate(uv[i][0], uv[i][1], 1, d);
            points[i] = d[0];
            try { normals[i] = detail::normalFromFirstJet(d); }
            catch (const std::domain_error &) { normals[i] = Vec3(); }
        }
        return;
    }
    for (std::size_t i = 0; i < uv.size(); ++i) points[i] = surface_.point(uv[i][0], uv[i][1]);
}

void FaceTessellator::link(int t) {
    for (int k = 0; k < 3; ++k) {
        cancellationPoint();
        const int a = triangles_[std::size_t(t)][std::size_t(k)], b = triangles_[std::size_t(t)][std::size_t((k + 1) % 3)];
        std::array<int, 2> &sides = adjacency_.tryEmplace(key(a, b), std::array<int, 2>{-1, -1});
        (sides[0] < 0 ? sides[0] : sides[1]) = t;
        scratch_.fresh.push_back(key(a, b));
    }
}

void FaceTessellator::unlink(int t) {
    for (int k = 0; k < 3; ++k) {
        cancellationPoint();
        const int a = triangles_[std::size_t(t)][std::size_t(k)], b = triangles_[std::size_t(t)][std::size_t((k + 1) % 3)];
        std::array<int, 2> *found = adjacency_.find(key(a, b));
        if (!found) continue;
        std::array<int, 2> &sides = *found;
        if (sides[0] == t) sides[0] = sides[1];
        else if (sides[1] != t) continue;
        sides[1] = -1;
        if (sides[0] < 0) adjacency_.eraseAt(found);
    }
}

// Scambi di diagonale verso la triangolazione di Delaunay (nel piano (u, v)
// scalato), a partire dai lati in `pending`, senza toccare i lati del bordo.
void FaceTessellator::legalize(std::vector<std::pair<int, int>> &pending) {
    auto at = [&](int i) { return Vec2(uv_[std::size_t(i)][0] * scale_[0], uv_[std::size_t(i)][1] * scale_[1]); };
    auto orient = [](const Vec2 &a, const Vec2 &b, const Vec2 &c) { return cross(b - a, c - a); };
    auto inCircle = [](const Vec2 &a, const Vec2 &b, const Vec2 &c, const Vec2 &d) {
        const Vec2 ad = a - d, bd = b - d, cd = c - d;
        return squaredNorm(ad) * cross(bd, cd) + squaredNorm(bd) * cross(cd, ad) + squaredNorm(cd) * cross(ad, bd);
    };
    const bool conicalTip = surface_.type() == SurfaceType::Cone && rings_.size() == 1 && rings_.front().wrap.x() != 0.;
    std::size_t budget = 50 * (triangles_.size() + 16);
    while (!pending.empty() && budget-- > 0) {
        cancellationPoint();
        const std::pair<int, int> edge = pending.back();
        pending.pop_back();
        if (fixedEdge(edge)) continue;
        const std::array<int, 2> *found = adjacency_.find(edge);
        if (!found || (*found)[1] < 0) continue;
        const int t1 = (*found)[0], t2 = (*found)[1];
        auto corner = [&](int t, int &p, int &q, int &c) {
            const std::array<int, 3> &tri = triangles_[std::size_t(t)];
            for (int k = 0; k < 3; ++k)
                if (key(tri[std::size_t(k)], tri[std::size_t((k + 1) % 3)]) == edge) {
                    p = tri[std::size_t(k)];
                    q = tri[std::size_t((k + 1) % 3)];
                    c = tri[std::size_t((k + 2) % 3)];
                }
        };
        int p = -1, q = -1, c = -1, q2 = -1, p2 = -1, d = -1;
        corner(t1, p, q, c);
        corner(t2, q2, p2, d);
        if (c < 0 || d < 0 || c == d || p != p2 || q != q2) continue;
        const Vec2 P = at(p), Q = at(q), C = at(c), D = at(d);
        const double size = squaredNorm(Q - P) + squaredNorm(C - D);
        bool improve = inCircle(P, Q, C, D) > 1e-12 * size * size;
        if (surface_.type() == SurfaceType::Sphere || conicalTip) {
            // Ai poli sferici e sulle punte coniche Delaunay in UV può invertire triangoli 3D:
            // dai precedenza alla riduzione di queste inversioni. Non usare
            // questo criterio sulle altre superfici: le normali medie dei
            // quadrilateri iniziali molto grandi non ne descrivono il verso.
            auto flipped = [&](int a, int b, int c) {
                const Vec3 n = cross(points_[b] - points_[a], points_[c] - points_[a]);
                return dot(n, normals_[a] + normals_[b] + normals_[c]) < 0.0;
            };
            const int before = int(flipped(p, q, c)) + int(flipped(q, p, d));
            const int after = int(flipped(p, d, c)) + int(flipped(d, q, c));
            improve = after < before || (after == before && improve);
        }
        if (!improve) continue;
        // Nuovi triangoli (p, d, c) e (d, q, c): devono restare antiorari.
        if (orient(P, D, C) <= 1e-12 * size || orient(D, Q, C) <= 1e-12 * size) continue;
        if (adjacency_.count(key(c, d))) continue;
        // Se i quattro lati esterni sono regolari rimangono nella
        // tabella. Riprodurre l'ordine di unlink/link: prima il vicino
        // invariato, poi il triangolo reinserito. Per incidenze anomale
        // mantenere il percorso generale senza aggiornamenti parziali.
        auto *pd = adjacency_.find(key(p, d));
        auto *cp = adjacency_.find(key(c, p));
        auto *dq = adjacency_.find(key(d, q));
        auto *qc = adjacency_.find(key(q, c));
        const auto has = [](const std::array<int, 2> *sides, int t) {
            return sides && ((*sides)[0] == t || (*sides)[1] == t);
        };
        if (has(pd, t2) && has(cp, t1) && has(dq, t2) && has(qc, t1)) {
            const auto replace = [](std::array<int, 2> &sides, int oldId, int newId) {
                const int other = sides[sides[0] == oldId ? 1 : 0];
                sides = other < 0 ? std::array<int, 2>{newId, -1} : std::array<int, 2>{other, newId};
            };
            replace(*pd, t2, t1);
            replace(*cp, t1, t1);
            replace(*dq, t2, t2);
            replace(*qc, t1, t2);
            adjacency_.eraseAt(found);
            adjacency_.tryEmplace(key(c, d), {t1, t2});
            triangles_[std::size_t(t1)] = {p, d, c};
            triangles_[std::size_t(t2)] = {d, q, c};
            // La seconda occorrenza della nuova diagonale sarebbe duplicata.
            for (const auto &side : {key(p, d), key(d, c), key(c, p), key(d, q), key(q, c)})
                scratch_.fresh.push_back(side);
        } else {
            unlink(t1);
            unlink(t2);
            triangles_[std::size_t(t1)] = {p, d, c};
            triangles_[std::size_t(t2)] = {d, q, c};
            link(t1);
            link(t2);
        }
        for (const std::pair<int, int> &outer : {key(p, d), key(d, q), key(q, c), key(c, p)}) pending.push_back(outer);
    }
}

// Divide i lati interni troppo lontani dalla superficie o con normali troppo
// diverse agli estremi (prima i piu' lunghi); i triangoli con i tre lati sul
// bordo si dividono nel baricentro. Dopo ogni giro, scambi di Delaunay.
void FaceTessellator::refine() {
    constexpr std::size_t kMaxVertices = 200000;
    initialVertices_ = uv_.size();
    adjacency_.clear();
    for (std::size_t t = 0; t < triangles_.size(); ++t) link(int(t));
    auto &pending = scratch_.pending;
    adjacency_.forEachKey([&](const std::pair<int, int> &edge) { pending.push_back(edge); });
    std::sort(pending.begin(), pending.end());  // ordine che non dipende dalla tabella
    legalize(pending);
    // A ogni giro i punti medi dei lati e i baricentri da provare si valutano
    // in un lotto solo (anche sulla GPU), poi si decide e si divide: il punto
    // valutato diventa il vertice nuovo.
    // La decisione su un lato dipende solo dai suoi estremi, che non si
    // muovono: si prende una volta (i lati che restano dopo gli scambi non si
    // rivalutano a ogni giro). Per quelli da dividere si tiene il punto medio.
    struct Split {
        Vec2 uv;
        Vec3 point, normal;
    };
    EdgeTable<char> accepted;
    EdgeTable<Split> splits;
    // Un byte per posizione di adiacenza. Il giro cambia prima che si
    // rileggano le posizioni, anche se legalize ha riordinato la tabella.
    constexpr int maxRounds = 60;
    static_assert(maxRounds <= std::numeric_limits<std::uint8_t>::max());
    constexpr auto deferred = std::numeric_limits<std::size_t>::max();
    using Candidate = RefinementScratch::Candidate;
    auto &visited = scratch_.visited;
    auto &candidates = scratch_.candidates;
    auto &samples = scratch_.samples;
    auto &evaluated = scratch_.evaluated;
    auto &evaluatedNormals = scratch_.evaluatedNormals;
    for (int round = 0; round < maxRounds && uv_.size() < kMaxVertices; ++round) {
        cancellationPoint();
        std::vector<std::pair<int, std::size_t>> faces;
        candidates.clear();
        samples.clear();
        // Solo i lati nati o cambiati dall'ultimo giro (e quelli da dividere
        // rimandati): gli altri hanno gia' la loro decisione.
        // L'ordine non conta: i candidati si ordinano per lunghezza e per lato.
        const auto mark = static_cast<std::uint8_t>(round + 1);
        visited.resize(adjacency_.slotsCount());
        // Nessun link/unlink durante questa visita. Si conserva l'ordine
        // della prima occorrenza per ogni lato, anche nei lotti GPU.
        for (const std::pair<int, int> &edge : scratch_.fresh) {
            cancellationPoint();
            const std::array<int, 2> *found = adjacency_.find(edge);
            if (!found || (*found)[1] < 0) continue;
            auto &seen = visited[adjacency_.position(found)];
            if (seen == mark) continue;
            seen = mark;
            if (fixedEdge(edge) || accepted.count(edge)) continue;
            const int a = edge.first, b = edge.second;
            const double length = distance(points_[std::size_t(a)], points_[std::size_t(b)]);
            if (splits.count(edge)) {
                candidates.push_back({length, edge, deferred});
                continue;
            }
            // Un raccordo toroidale può essere più piccolo della freccia
            // globale. Una corda corta può ancora coprire un quarto di giro.
            if (length <= 0.5 * options_.deflection
                && (options_.maxEdgeLength <= 0.0 || length <= options_.maxEdgeLength)
                && (surface_.type() != SurfaceType::Torus || angleBetween(normals_[a],normals_[b]) <= options_.angle)) {
                accepted.insert(edge);
                continue;
            }
            candidates.push_back({length, edge, samples.size()});
            samples.push_back(0.5 * (uv_[std::size_t(a)] + uv_[std::size_t(b)]));
        }
        scratch_.fresh.clear();
        // I triangoli di soli lati del bordo vengono dalla triangolazione
        // iniziale (i lati nuovi sono interni): si provano al primo giro.
        for (std::size_t t = 0; round == 0 && t < triangles_.size(); ++t) {
            cancellationPoint();
            const std::array<int, 3> &tri = triangles_[t];
            if (!fixed_.count(key(tri[0], tri[1])) || !fixed_.count(key(tri[1], tri[2])) || !fixed_.count(key(tri[2], tri[0]))) continue;
            faces.push_back({int(t), samples.size()});
            samples.push_back((uv_[std::size_t(tri[0])] + uv_[std::size_t(tri[1])] + uv_[std::size_t(tri[2])]) / 3.0);
        }
        if (samples.empty() && candidates.empty() && surface_.type() != SurfaceType::Torus) break;
        evaluateBatch(samples, evaluated, evaluatedNormals);
        const auto evaluatedNormal = [&](std::size_t i) {
            return evaluatedNormals.empty() ? Vec3() : evaluatedNormals[i];
        };

        // Prima di ordinare i lati da valutare e quelli rinviati condividono
        // un solo vettore. L'indice di scrittura non supera mai quello letto.
        // Limita il raffinamento di sola illuminazione vicino a poli e
        // cordoni molto sottili. Freccia e angolo restano sempre attivi.
        const auto missesNormal = [&](int a, int b, const Candidate &edge) {
            if (!(options_.normalInterpolationAngle > 0.) || surface_.type() != SurfaceType::BSpline ||
                edge.length <= 1.5 * options_.deflection) return false;
            const auto i = edge.sample;
            Vec3 exact = evaluatedNormal(i);
            if (squaredNorm(exact) == 0.) exact = surfaceNormal(samples[i], samples[i]);
            return interpolatedNormalMisses(points_[a], points_[b], evaluated[i], normals_[a], normals_[b],
                                             exact, options_.normalInterpolationAngle);
        };
        std::size_t retained = 0;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            cancellationPoint();
            const auto &edge = candidates[i];
            const int a = edge.edge.first, b = edge.edge.second;
            if (edge.sample == deferred || (options_.maxEdgeLength > 0.0 && edge.length > options_.maxEdgeLength) ||
                distanceToSegment(evaluated[edge.sample], points_[std::size_t(a)], points_[std::size_t(b)]) > options_.deflection ||
                angleBetween(normals_[std::size_t(a)], normals_[std::size_t(b)]) > options_.angle || missesNormal(a, b, edge)) {
                if (retained != i) candidates[retained] = edge;
                ++retained;
            } else {
                accepted.insert(edge.edge);
            }
        }
        candidates.resize(retained);
        std::vector<std::pair<int, std::size_t>> centroids;
        for (const std::pair<int, std::size_t> &face : faces) {
            cancellationPoint();
            // Distanza dal piano del triangolo.
            const std::array<int, 3> &tri = triangles_[std::size_t(face.first)];
            const Vec3 &a = points_[std::size_t(tri[0])], &b = points_[std::size_t(tri[1])], &d = points_[std::size_t(tri[2])];
            const Vec3 n = cross(b - a, d - a);
            const double length = norm(n);
            if (length > 0.0 && std::fabs(dot(evaluated[face.second] - a, n)) / length > options_.deflection) centroids.push_back(face);
        }
        // Anche quando tutte le corde rispettano la freccia, la doppia
        // curvatura del toro può dare uno scarto maggiore dentro la faccia.
        // Verifica il baricentro 3D alla convergenza, prima di uscire.
        if (candidates.empty() && centroids.empty() && surface_.type() == SurfaceType::Torus) {
            samples.clear();
            for (std::size_t t = 0; t < triangles_.size(); ++t) {
                const auto &tri = triangles_[t];
                if (t % 1024 == 0) cancellationPoint();
                const Vec3 center = (points_[tri[0]] + points_[tri[1]] + points_[tri[2]]) / 3.;
                SurfaceProjection projection;
                if (projectPointWithin(surface_,center,options_.deflection,projection)) continue;
                centroids.push_back({int(t),samples.size()});
                samples.push_back((uv_[tri[0]] + uv_[tri[1]] + uv_[tri[2]]) / 3.);
            }
            if (!samples.empty()) evaluateBatch(samples,evaluated,evaluatedNormals);
        }
        if (candidates.empty() && centroids.empty()) break;
        std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) {
            return a.length != b.length ? a.length > b.length : a.edge < b.edge;
        });
        std::vector<bool> touched(triangles_.size(), false);
        for (const std::pair<int, std::size_t> &centroid : centroids) {
            cancellationPoint();
            const int t = centroid.first;
            const std::array<int, 3> tri = triangles_[std::size_t(t)];
            const int m = addRefined(samples[centroid.second], evaluated[centroid.second], evaluatedNormal(centroid.second));
            unlink(t);
            triangles_[std::size_t(t)] = {tri[0], tri[1], m};
            triangles_.push_back({tri[1], tri[2], m});
            triangles_.push_back({tri[2], tri[0], m});
            link(t);
            link(int(triangles_.size()) - 2);
            link(int(triangles_.size()) - 1);
            touched[std::size_t(t)] = true;
            for (int k = 0; k < 3; ++k) pending.push_back(key(tri[std::size_t(k)], tri[std::size_t((k + 1) % 3)]));
        }
        for (const Candidate &candidate : candidates) {
            cancellationPoint();
            // Il campione del giro corrente e' gia' nel lotto. Conservare
            // una copia soltanto se la divisione deve attendere un altro giro.
            const auto sample = [&] {
                const auto i = candidate.sample;
                return Split{samples[i], evaluated[i], evaluatedNormal(i)};
            };
            const auto defer = [&] {
                if (candidate.sample != deferred) splits.tryEmplace(candidate.edge, sample());
            };
            const std::array<int, 2> *found = adjacency_.find(candidate.edge);
            if (!found || (*found)[1] < 0) {
                defer();
                continue;
            }
            const int t1 = (*found)[0], t2 = (*found)[1];
            if (touched.size() < triangles_.size()) touched.resize(triangles_.size(), true);  // nuovi in questo giro
            if (touched[std::size_t(t1)] || touched[std::size_t(t2)]) {
                defer();
                scratch_.fresh.push_back(candidate.edge);  // al prossimo giro
                continue;
            }
            touched[std::size_t(t1)] = touched[std::size_t(t2)] = true;
            const Split split = [&] {
                if (candidate.sample != deferred) return sample();
                const auto *saved = splits.find(candidate.edge);
                const Split value = *saved;
                splits.eraseAt(saved);
                return value;
            }();
            const int m = addRefined(split.uv, split.point, split.normal);
            for (int t : {t1, t2}) {
                const std::array<int, 3> tri = triangles_[std::size_t(t)];
                int k = 0;
                while (key(tri[std::size_t(k)], tri[std::size_t((k + 1) % 3)]) != candidate.edge) ++k;
                const int p = tri[std::size_t(k)], q = tri[std::size_t((k + 1) % 3)], r = tri[std::size_t((k + 2) % 3)];
                unlink(t);
                triangles_[std::size_t(t)] = {p, m, r};
                triangles_.push_back({m, q, r});
                link(t);
                link(int(triangles_.size()) - 1);
                pending.push_back(key(q, r));
                pending.push_back(key(r, p));
                pending.push_back(key(m, r));
            }
        }
        legalize(pending);
    }
}

FaceMesh FaceTessellator::run(bool keepParameters) {
    // Una faccia esattamente triangolare con lati già campionati non richiede
    // earcut. Il filtraggio dei quasi-collineari può perdere la faccia sottile
    // pur lasciando intatti i tre bordi che la collegano alle altre facce.
    if (surface_.type() == SurfaceType::Plane && face_.loops.size() == 1) {
        const auto fins = body_.loopFins(face_.loops.front());
        if (fins.size() == 3) {
            const auto &frame = static_cast<const Plane &>(surface_).frame();
            const Vec3 normal = face_.sense ? frame.zDir() : -frame.zDir();
            std::array<Vec3, 3> points;
            std::array<Vec2, 3> parameters;
            bool straight = true;
            for (int i = 0; i < 3; ++i) {
                const Fin &fin = body_.fin(fins[i]);
                const Edge &edge = body_.edge(fin.edge);
                const auto &samples = edgeSamples_.at(std::size_t(fin.edge.index));
                if (samples.size() != 2 || !edge.curve || edge.curve->type() != CurveType::Line
                    || !fin.pcurve || fin.pcurve->type() != CurveType::Line || edge.tolerance != 0.0) {
                    straight = false;
                    break;
                }
                points[i] = body_.vertex(body_.finStart(fins[i])).point;
                const double start = fin.sense ? samples.front() : samples.back();
                parameters[i] = fin.pcurve->point(start);
            }
            if (straight && dot(cross(points[1] - points[0], points[2] - points[0]), normal) > 0.0) {
                FaceMesh mesh;
                mesh.face = faceId_;
                mesh.points.assign(points.begin(), points.end());
                if (keepParameters) mesh.parameters.assign(parameters.begin(), parameters.end());
                mesh.normals.assign(3, normal);
                mesh.triangles.push_back({0, 1, 2});
                return mesh;
            }
        }
    }

    buildRings();
    chooseWindow();
    for (const LoopRing &ring : rings_) cutRing(ring);
    // La faccia deve stare a sinistra nel piano (u, v): se la sua normale e'
    // opposta a Su x Sv i loop si girano.
    if (!face_.sense) {
        for (Chain &chain : chains_) {
            cancellationPoint();
            std::reverse(chain.points.begin(), chain.points.end());
            std::swap(chain.start, chain.end);
        }
        for (ClosedRing &ring : closed_) std::reverse(ring.points.begin(), ring.points.end());
    }
    // Faccia chiusa (sfera, toro) o con soli fori: le celle senza bordo sono dentro.
    bool hasOuter = !chains_.empty();
    for (const ClosedRing &ring : closed_) hasOuter = hasOuter || signedArea(ring.points) > 0.0;
    if (!hasOuter) {
        const bool closedU = periodic_[0] && (periodic_[1] || surface_.vDomain().isFinite());
        const bool closedV = periodic_[1] && (periodic_[0] || surface_.uDomain().isFinite());
        if (!closedU && !closedV) throw std::domain_error("tessellate: faccia senza contorno esterno");
    }
    for (int c = 0; c < cellCount(); ++c) {
        cancellationPoint();
        const Cell box = cell(c);
        std::vector<std::size_t> chains;
        for (std::size_t k = 0; k < chains_.size(); ++k)
            if (chains_[k].cell == c) chains.push_back(k);
        std::vector<std::vector<BoundaryPoint>> polygons = walkChains(chains, box);
        for (ClosedRing &ring : closed_)
            if (ring.cell == c) polygons.push_back(std::move(ring.points));
        if (!hasOuter) polygons.push_back(rectangle(box));
        triangulate(polygons, box.center());
    }
    refine();
    if (surface_.type() == SurfaceType::Torus) {
        double area = 0.;
        for (const auto &t : triangles_)
            area += .5 * norm(cross(points_[t[1]]-points_[t[0]], points_[t[2]]-points_[t[0]]));
        const double exact = faceArea(body_, faceId_, 1e-8);
        if (!(exact > 0. && std::abs(area - exact) <= .05 * exact))
            throw std::domain_error("tessellate: area toroidale incoerente");
    }

    FaceMesh mesh;
    mesh.face = faceId_;
    mesh.points = std::move(points_);
    mesh.normals = std::move(normals_);
    if (keepParameters) mesh.parameters = std::move(uv_);
    if (!face_.sense)
        for (Vec3 &normal : mesh.normals) normal = -normal;
    mesh.triangles = std::move(triangles_);
    if (!face_.sense)
        for (std::array<int, 3> &t : mesh.triangles) std::swap(t[1], t[2]);
    return mesh;
}

// --- Corde che si incrociano nello spazio (u, v) ---------------------------------
//
// La deflessione decide i campioni degli edge in 3D. In una faccia piu' sottile
// della deflessione (la striscia tra il bordo di una tasca e lo spigolo esterno,
// che finisce a punta) le corde di un bordo attraversano l'altro: il poligono
// in (u, v) si ripiega e i triangoli escono dalla faccia, coprendo le facce
// vicine come una faccia non limitata. I tratti che si incrociano si dividono
// a meta' sulla curva esatta finche' il contorno torna semplice, o finche' le
// corde sono sotto meta' della deflessione (una piega piu' piccola non si vede;
// cosi' il raffinamento finisce anche dove le curve si incrociano davvero, come
// negli edge tolleranti dei file importati). I campioni sono quelli degli edge,
// comuni a tutte le loro facce e alle polilinee: niente crepe tra le facce.

struct UVChord {
    Vec2 a, b, m;           // estremi e punto della SP-curve a meta' del tratto
    int edge;               // indice dell'edge
    std::size_t interval;   // tratto [samples[interval], samples[interval + 1]] dell'edge
};

// Incrocio proprio di due segmenti: con un estremo in comune (tratti
// consecutivi) non si incrociano. Non conta neppure un incrocio a ridosso
// degli estremi di entrambi: ai vertici tolleranti le SP-curve di due fin
// consecutive non finiscono nello stesso punto e si toccano li'.
bool segmentsCross(const Vec2 &a, const Vec2 &b, const Vec2 &c, const Vec2 &d) {
    if (orient2d(a, b, c) * orient2d(a, b, d) >= 0 || orient2d(c, d, a) * orient2d(c, d, b) >= 0) return false;
    const auto cross2 = [](const Vec2 &p, const Vec2 &q) { return p[0] * q[1] - p[1] * q[0]; };
    const double denominator = cross2(b - a, d - c);
    if (denominator == 0.0) return false;
    const double s = cross2(c - a, d - c) / denominator, t = cross2(c - a, b - a) / denominator;
    constexpr double kEnd = 1e-3;
    const auto nearEnd = [](double x) { return x <= kEnd || x >= 1.0 - kEnd; };
    return !(nearEnd(s) && nearEnd(t));
}

// La corda di p incrocia la corda di q o la spezzata per il suo punto medio:
// anche senza incroci tra le corde, la corda di un bordo puo' passare oltre la
// curva dell'altro (verso la punta della striscia).
bool chordsCross(const UVChord &p, const UVChord &q) {
    // I tre segmenti di ogni tratto giacciono nel box di a, m e b.
    // Confronto dopo la traslazione periodica. In caso di contatto,
    // conserva i predicati robusti e le tolleranze originali.
    for (int d = 0; d < 2; ++d) {
        if (std::max({p.a[d], p.b[d], p.m[d]}) < std::min({q.a[d], q.b[d], q.m[d]}) ||
            std::max({q.a[d], q.b[d], q.m[d]}) < std::min({p.a[d], p.b[d], p.m[d]}))
            return false;
    }
    const auto against = [](const UVChord &x, const UVChord &y) {
        return segmentsCross(x.a, x.b, y.a, y.b) || segmentsCross(x.a, x.b, y.a, y.m) || segmentsCross(x.a, x.b, y.m, y.b);
    };
    return against(p, q) || against(q, p);
}

// Tratti dei campioni (edge, intervallo) che si incrociano nello spazio
// (u, v) della faccia.
void crossingChords(const Body &body, FaceId f, const std::vector<std::vector<double>> &samples,
                    std::vector<std::pair<int, std::size_t>> &marks) {
    const Face &face = body.face(f);
    const Surface &surface = *face.surface;
    const bool periodic[2] = {surface.isUPeriodic(), surface.isVPeriodic()};
    const double period[2] = {periodic[0] ? surface.uPeriod() : 0.0, periodic[1] ? surface.vPeriod() : 0.0};
    std::vector<UVChord> chords;
    for (LoopId l : face.loops) {
        cancellationPoint();
        Vec2 previous;
        bool start = true;
        for (FinId fi : body.loopFins(l)) {
            cancellationPoint();
            const Fin &fin = body.fin(fi);
            if (!fin.pcurve) return;
            const std::vector<double> &ts = samples.at(std::size_t(fin.edge.index));
            const std::size_t n = ts.size();
            if (n < 2) continue;
            const auto parameter = [&](std::size_t k) { return fin.sense ? ts[k] : ts[n - 1 - k]; };
            Vec2 a = fin.pcurve->point(parameter(0)), shift;
            if (!start)
                for (int d = 0; d < 2; ++d)
                    if (periodic[d]) shift[d] = period[d] * std::round((previous[d] - a[d]) / period[d]);
            start = false;
            a = a + shift;
            for (std::size_t k = 0; k + 1 < n; ++k) {
                const Vec2 b = fin.pcurve->point(parameter(k + 1)) + shift;
                const Vec2 m = fin.pcurve->point(0.5 * (parameter(k) + parameter(k + 1))) + shift;
                if (!std::isfinite(a[0] + a[1] + b[0] + b[1] + m[0] + m[1])) return;
                chords.push_back({a, b, m, fin.edge.index, fin.sense ? k : n - 2 - k});
                a = b;
            }
            previous = a;
        }
    }
    if (chords.size() < 2) return;

    // Finestra della griglia. Nelle direzioni periodiche i loop possono stare
    // in periodi diversi (ognuno segue le sue SP-curve): ogni corda si porta
    // in un periodo che comincia dopo il vuoto piu' grande tra le coordinate
    // dei campioni; se il vuoto e' piccolo (la faccia fa il giro) la griglia
    // e' ciclica in quella direzione. Le coppie si confrontano spostando
    // l'una vicino all'altra di periodi interi.
    Vec2 lo, hi;
    bool cyclic[2] = {false, false};
    for (int d = 0; d < 2; ++d) {
        cancellationPoint();
        if (!periodic[d]) continue;
        const double P = period[d];
        std::vector<double> values;
        double extent = 0.0;  // ampiezza massima di una corda in questa direzione
        for (const UVChord &c : chords) {
            cancellationPoint();
            for (const Vec2 &p : {c.a, c.b, c.m}) values.push_back(p[d] - P * std::floor(p[d] / P));
            extent = std::max(extent, std::max({c.a[d], c.b[d], c.m[d]}) - std::min({c.a[d], c.b[d], c.m[d]}));
        }
        // Una corda di molti giri viene da SP-curve corrotte: visiterebbe un
        // numero illimitato di celle, con indici fuori dagli interi.
        if (!(extent <= 64.0 * P)) return;
        std::sort(values.begin(), values.end());
        double gap = values.front() + P - values.back(), begin = values.front();
        for (std::size_t k = 0; k + 1 < values.size(); ++k)
            if (values[k + 1] - values[k] > gap) gap = values[k + 1] - values[k], begin = values[k + 1];
        if (gap <= 2.0 * extent) {
            cyclic[d] = true;
            begin = values.front();
        }
        for (UVChord &c : chords) {
            cancellationPoint();
            const double k = std::floor((c.a[d] - begin) / P) * P;
            c.a[d] -= k, c.b[d] -= k, c.m[d] -= k;
        }
    }
    lo = hi = chords.front().a;
    for (const UVChord &c : chords)
        for (const Vec2 &p : {c.a, c.b, c.m})
            for (int d = 0; d < 2; ++d) lo[d] = std::min(lo[d], p[d]), hi[d] = std::max(hi[d], p[d]);
    // Faccia degenere in (u, v) (tutti i bordi su una linea, come le schegge
    // dei loft tolleranti): non c'e' contorno da sciogliere.
    for (int d = 0; d < 2; ++d)
        if (hi[d] - lo[d] <= 1e-9 * (1.0 + std::fabs(lo[d]) + std::fabs(hi[d]))) return;
    const int cells =std::clamp(int(std::sqrt(double(chords.size()))), 1, 512);
    Vec2 size;
    for (int d = 0; d < 2; ++d) {
        cancellationPoint();
        if (cyclic[d]) lo[d] = std::min(lo[d], hi[d] - period[d]), hi[d] = lo[d] + period[d];
        size[d] = std::max(hi[d] - lo[d], 1e-300) / cells;
    }
    const auto index = [&](long long i, int d) {
        if (cyclic[d]) return int(((i % cells) + cells) % cells);
        return int(std::clamp<long long>(i, 0, cells - 1));
    };
    // Celle attraversate dai due tratti della spezzata a-m-b (passi di
    // Amanatides-Woo): una corda lunga non occupa tutte le celle del suo box.
    std::vector<std::vector<int>> grid(std::size_t(cells) * std::size_t(cells));
    std::vector<std::vector<int>> chordCells(chords.size());
    const auto traverse = [&](const Vec2 &p, const Vec2 &q, std::vector<int> &out) {
        double x0[2], x1[2], tMax[2], tDelta[2];
        long long i[2], e[2];
        int step[2];
        for (int d = 0; d < 2; ++d) {
            cancellationPoint();
            x0[d] = (p[d] - lo[d]) / size[d], x1[d] = (q[d] - lo[d]) / size[d];
            if (!cyclic[d]) x0[d] = std::clamp(x0[d], 0.0, double(cells) - 1e-9), x1[d] = std::clamp(x1[d], 0.0, double(cells) - 1e-9);
            i[d] = (long long)std::floor(x0[d]), e[d] = (long long)std::floor(x1[d]);
            const double delta = x1[d] - x0[d];
            step[d] = delta > 0.0 ? 1 : -1;
            tDelta[d] = delta != 0.0 ? 1.0 / std::fabs(delta) : std::numeric_limits<double>::infinity();
            tMax[d] = delta > 0.0 ? (double(i[d]) + 1.0 - x0[d]) * tDelta[d]
                    : delta < 0.0 ? (x0[d] - double(i[d])) * tDelta[d] : std::numeric_limits<double>::infinity();
        }
        long long guard = std::llabs(e[0] - i[0]) + std::llabs(e[1] - i[1]) + 2;
        for (;;) {
            cancellationPoint();
            out.push_back(index(i[0], 0) * cells + index(i[1], 1));
            if ((i[0] == e[0] && i[1] == e[1]) || guard-- <= 0) break;
            const int d = tMax[0] < tMax[1] ? 0 : 1;
            tMax[d] += tDelta[d];
            i[d] += step[d];
        }
    };
    for (std::size_t c = 0; c < chords.size(); ++c) {
        cancellationPoint();
        std::vector<int> &list = chordCells[c];
        traverse(chords[c].a, chords[c].m, list);
        traverse(chords[c].m, chords[c].b, list);
        std::sort(list.begin(), list.end());
        list.erase(std::unique(list.begin(), list.end()), list.end());
        for (int cell : list) grid[std::size_t(cell)].push_back(int(c));
    }
    // Ogni coppia una volta sola (segno dell'ultima corda confrontata).
    std::vector<int> stamp(chords.size(), -1);
    std::vector<char> marked(chords.size(), 0);
    // Un contorno regolare confronta poche decine di coppie per corda. Se la
    // griglia non separa le corde (contorni corrotti) il confronto sarebbe
    // quadratico a ogni giro: la faccia si tassella senza questo raffinamento.
    std::size_t pairs = 10000000 + 1024 * chords.size();
    for (std::size_t i = 0; i < chords.size(); ++i) {
        cancellationPoint();
        for (int cell : chordCells[i])
            for (int j : grid[std::size_t(cell)]) {
                if (j <= int(i) || stamp[std::size_t(j)] == int(i)) continue;
                stamp[std::size_t(j)] = int(i);
                if (pairs-- == 0) return;
                if (marked[i] && marked[std::size_t(j)]) continue;
                UVChord q = chords[std::size_t(j)];
                for (int d = 0; d < 2; ++d)
                    if (periodic[d]) {
                        const double k = period[d] * std::round((chords[i].m[d] - q.m[d]) / period[d]);
                        q.a[d] += k, q.b[d] += k, q.m[d] += k;
                    }
                if (!chordsCross(chords[i], q)) continue;
                marked[i] = marked[std::size_t(j)] = 1;
            }
    }
    for (std::size_t i = 0; i < chords.size(); ++i)
        if (marked[i]) marks.push_back({chords[i].edge, chords[i].interval});
}

void separateCrossingChords(const Body &body, const std::vector<FaceId> &selectedFaces,
                            std::vector<std::vector<double>> &samples, const TessellationOptions &options) {
    std::vector<FaceId> faces;
    std::vector<std::vector<int>> edgeFaces(samples.size());
    for (FaceId f : selectedFaces) {
        cancellationPoint();
        if (!body.face(f).surface) continue;
        const int index = int(faces.size());
        faces.push_back(f);
        for (LoopId l : body.face(f).loops)
            for (FinId fi : body.loopFins(l)) {
                const std::size_t e = std::size_t(body.fin(fi).edge.index);
                if (e < edgeFaces.size() && (edgeFaces[e].empty() || edgeFaces[e].back() != index)) edgeFaces[e].push_back(index);
            }
    }
    std::vector<char> dirty(faces.size(), 1);
    // Un giro puo' raddoppiare i campioni: su un bordo corrotto che si
    // incrocia ovunque dodici giri li moltiplicherebbero per migliaia. Gli
    // incroci da sciogliere sono pochi rispetto ai campioni di partenza.
    std::size_t budget = 4096;
    for (const std::vector<double> &ts : samples) budget += 2 * ts.size();
    std::size_t added = 0;
    for (int round = 0; round < 12 && added <= budget; ++round) {
        cancellationPoint();
        std::vector<std::pair<int, std::size_t>> marks;
        for (std::size_t k = 0; k < faces.size(); ++k) {
            cancellationPoint();
            if (!dirty[k]) continue;
            try {
                crossingChords(body, faces[k], samples, marks);
            } catch (const std::exception &) {
                // La faccia si tassella comunque (o fallisce) piu' avanti.
            }
        }
        std::fill(dirty.begin(), dirty.end(), 0);
        // Dall'ultimo intervallo al primo: gli indici dei precedenti non cambiano.
        std::sort(marks.begin(), marks.end(), [](const auto &a, const auto &b) {
            return a.first != b.first ? a.first < b.first : a.second > b.second;
        });
        marks.erase(std::unique(marks.begin(), marks.end()), marks.end());
        bool changed = false;
        for (const auto &[e, interval] : marks) {
            cancellationPoint();
            const Edge &edge = body.edge(EdgeId(e));
            std::vector<double> &ts = samples[std::size_t(e)];
            const double a = ts[interval], b = ts[interval + 1];
            // Corde gia' sotto meta' della deflessione (o della tolleranza
            // dell'edge): la piega che resta non si vede.
            const double limit = std::max(0.5 * options.deflection, 10.0 * edge.tolerance);
            if (distance(edge.curve->point(a), edge.curve->point(b)) <= limit) continue;
            ts.insert(ts.begin() + std::ptrdiff_t(interval) + 1, 0.5 * (a + b));
            ++added;
            for (int k : edgeFaces[std::size_t(e)]) dirty[std::size_t(k)] = 1;
            changed = true;
        }
        if (!changed) break;
    }
}

}

static Tessellation tessellateImpl(const Body &input, const TessellationOptions &options, bool keepParameters) {
    // Servono le SP-curve di tutte le fin.
    const Body *bodyPointer = &input;
    Body completed;
    for (FinId f : input.fins())
        if (!input.fin(f).pcurve) {
            completed = input;
            computePCurves(completed);
            bodyPointer = &completed;
            break;
        }
    const Body &body = *bodyPointer;

    Tessellation result;
    const auto faces = options.faces.empty() ? body.faces() : options.faces;
    std::size_t edgeSlots = 0;
    for (EdgeId edge : body.edgeIds())
        if (edge.index >= 0) edgeSlots = std::max(edgeSlots, std::size_t(edge.index) + 1);
    std::vector<char> selectedEdges(edgeSlots, 0);
    for (FaceId f : faces)
        for (LoopId loop : body.face(f).loops)
            for (FinId fin : body.finCycle(loop)) {
                const int edge = body.fin(fin).edge.index;
                if (edge >= 0 && std::size_t(edge) < selectedEdges.size()) selectedEdges[std::size_t(edge)] = 1;
            }
    std::vector<std::vector<double>> edgeSamples(edgeSlots);
    for (EdgeId e : body.edgeIds()) {
        cancellationPoint();
        const Edge &edge = body.edge(e);
        if (!edge.curve || e.index < 0 || std::size_t(e.index) >= selectedEdges.size()
            || !selectedEdges[std::size_t(e.index)]) continue;
        std::vector<double> &samples = edgeSamples[std::size_t(e.index)];
        // Il raffinamento interno non divide i lati fissi. Su un toro
        // sottile la freccia globale può essere grande quanto la striscia.
        // Limitala alla freccia dell'arco meridiano per l'angolo richiesto.
        // Considera anche la faccia esclusa da una selezione parziale.
        double deflection = options.deflection;
        for (auto fin : {edge.forward,edge.backward}) {
            if (!fin.valid() || !body.fin(fin).loop.valid()) continue;
            const auto &s = body.face(body.finFace(fin)).surface;
            if (!s || s->type() != SurfaceType::Torus || !(options.angle > 0.)) continue;
            const double r = static_cast<const ToroidalSurface &>(*s).minorRadius();
            const double sine = std::sin(.25 * std::min(kPi,options.angle));
            deflection = std::min(deflection, 2*r*sine*sine);
        }
        if (deflection < options.deflection) {
            TessellationOptions local;
            local.angle = options.angle;
            local.maxEdgeLength = options.maxEdgeLength;
            local.deflection = deflection;
            samples = sampleEdge(*edge.curve, edge.range, local);
        } else samples = sampleEdge(*edge.curve, edge.range, options);
        // Una curva con freccia sotto la deflessione diventa la sua corda: in
        // un loop di un segmento e di un arco poco curvo (le facce sottili
        // degli STEP) il poligono avrebbe area nulla e la faccia non si
        // triangolerebbe. Il punto medio basta; vale per tutte le facce
        // dell'edge e per la sua polilinea, quindi niente crepe.
        if (samples.size() == 2 && edge.curve->type() != CurveType::Line)
            samples.insert(samples.begin() + 1, 0.5 * (samples[0] + samples[1]));
        if (options.normalInterpolationAngle > 0. && samples.size() < kMaximumCurveSamples)
            refineEdgeNormals(body, edge, options, samples);
    }
    separateCrossingChords(body, faces, edgeSamples, options);
    for (EdgeId e : body.edgeIds()) {
        cancellationPoint();
        const Edge &edge = body.edge(e);
        if (!edge.curve || e.index < 0 || std::size_t(e.index) >= selectedEdges.size()
            || !selectedEdges[std::size_t(e.index)]) continue;
        std::vector<Vec3> polyline;
        polyline.reserve(edgeSamples[std::size_t(e.index)].size());
        for (double t : edgeSamples[std::size_t(e.index)]) polyline.push_back(edge.curve->point(t));
        result.edges.push_back(std::move(polyline));
        result.edgeIds.push_back(e);
    }
    // Facce indipendenti (leggono solo il body e i campioni degli edge): in
    // parallelo, raccolte nell'ordine delle facce.
    auto &meshes = result.faces;
    meshes.resize(faces.size());
    std::vector<char> failed(faces.size(), 0);
    const unsigned threads = faces.size() < 4 ? 1u : threadCount(options.threads);
    // Come parallelFor, il primo livello interno senza riserva resta seriale.
    // Imporre esplicitamente un solo worker prima di riusare i vettori.
    const bool serial = threads == 1 || (parallelDepth != 0 && FaceWorkerScope::reserved() == 1);
    const auto limit = serial ? RefinementBudget::current() : 0;
    RefinementScratch reusable;
    parallelFor(faces.size(), serial ? 1u : threads, [&](std::size_t i) {
        RefinementScratch local;
        auto &scratch = limit ? reusable : local;
        try {
            if (!body.face(faces[i]).surface) throw std::invalid_argument("tessellate: faccia senza superficie");
            meshes[i] = FaceTessellator(body, faces[i], edgeSamples, options, scratch).run(keepParameters);
        } catch (const std::exception &) {
            failed[i] = 1;
        }
        if (limit && i + 1 < faces.size()) scratch.recycle(failed[i] ? 0 : limit);
    }, FaceWorkerScope::reserved());
    for (std::size_t i = 0; i < faces.size(); ++i) {
        cancellationPoint();
        if (failed[i]) ++result.failedFaces;
        else if (result.failedFaces) meshes[i - result.failedFaces] = std::move(meshes[i]);
    }
    meshes.resize(faces.size() - result.failedFaces);
    return result;
}

Tessellation tessellate(const Body &body, const TessellationOptions &options) {
    return tessellateImpl(body, options, true);
}

Tessellation tessellateForDisplay(const Body &body, const TessellationOptions &options) {
    return tessellateImpl(body, options, false);
}

}

// Aree racchiuse dai tratti di uno schizzo, senza OCCT: riferimenti analitici
// (lunule, settori), somme di aree e solidi estrusi controllati.

#include <algorithm>
#include <cmath>
#include <numeric>

#include "fk_arrangement.h"
#include "fk_body_check.h"
#include "fk_curve_ops.h"
#include "fk_extrude.h"
#include "fk_intersect.h"
#include "fk_mass.h"
#include "fk_nurbs.h"
#include "fk_test.h"

using namespace ForgeCad::Kernel;

namespace {

constexpr double kTol = 1e-7;

ProfileSegment line(const Vec2 &a, const Vec2 &b) { return {std::make_shared<Line<2>>(a, b - a), {0.0, distance(a, b)}}; }
ProfileSegment arc(const Vec2 &c, double r, double from, double to) { return {std::make_shared<Circle<2>>(makeCircle(c, r)), {from, to}}; }
ProfileSegment circle(const Vec2 &c, double r) { return arc(c, r, 0.0, kTwoPi); }
ProfileSegment spline(const std::vector<Vec2> &poles) {
    std::vector<double> knots(4, 0.0);
    const int inner = int(poles.size()) - 4;
    for (int i = 1; i <= inner; ++i) knots.push_back(double(i) / (inner + 1));
    knots.insert(knots.end(), 4, 1.0);
    auto curve = std::make_shared<BSplineCurve<2>>(3, knots, poles);
    return {curve, curve->domain()};
}
void add(std::vector<ProfileSegment> &out, const std::vector<ProfileSegment> &more) { out.insert(out.end(), more.begin(), more.end()); }
std::vector<ProfileSegment> rectangle(double x0, double y0, double x1, double y1) {
    return {line({x0, y0}, {x1, y0}), line({x1, y0}, {x1, y1}), line({x1, y1}, {x0, y1}), line({x0, y1}, {x0, y0})};
}
ProfileArrangement arrange(std::vector<ProfileSegment> segments) {
    for (std::size_t i = 0; i < segments.size(); ++i) segments[i].source = int(i);
    return arrangeProfile(segments, kTol);
}
std::vector<double> cellAreas(const ProfileArrangement &a) {
    std::vector<double> areas;
    for (const auto &cell : a.cells) areas.push_back(cell.area);
    std::sort(areas.begin(), areas.end());
    return areas;
}
double regionsArea(const std::vector<ProfileRegion> &regions) {
    double total = 0.0;
    for (const auto &region : regions) total += area(region);
    return total;
}
std::vector<int> all(const ProfileArrangement &a) {
    std::vector<int> cells(a.cells.size());
    std::iota(cells.begin(), cells.end(), 0);
    return cells;
}
int cellAt(const ProfileArrangement &a, const Vec2 &p) {
    for (std::size_t c = 0; c < a.cells.size(); ++c)
        if (regionContains(cellRegions(a, {int(c)}, kTol).front(), p)) return int(c);
    return -1;
}
// Ogni cella e' una regione valida: solido controllato, volume = area * altezza,
// punto interno dentro la cella e fuori da tutte le altre.
// `precision`: con tratti tangenti i nodi, e quindi gli estremi, valgono entro la tolleranza.
void checkCells(const ProfileArrangement &a, double precision = 1e-9) {
    for (std::size_t c = 0; c < a.cells.size(); ++c) {
        const auto regions = cellRegions(a, {int(c)}, kTol);
        FK_CHECK(regions.size() == 1);
        FK_CHECK_NEAR(area(regions.front()), a.cells[c].area, precision * (1.0 + a.cells[c].area));
        const Body body = makeExtrusion(Frame3(), regions.front(), 3.0);
        FK_CHECK(checkBody(body).empty());
        FK_CHECK_NEAR(massProperties(body).volume, 3.0 * a.cells[c].area, std::max(1e-7, 3.0 * precision) * (1.0 + a.cells[c].area));
        const Vec2 inside = cellInteriorPoint(a, int(c), kTol);
        FK_CHECK(cellAt(a, inside) == int(c));
    }
}
double lens(double r, double d) { return 2.0 * r * r * std::acos(d / (2.0 * r)) - 0.5 * d * std::sqrt(4.0 * r * r - d * d); }

}

FK_TEST(Arrangement_CrossingCircles) {
    const auto a = arrange({circle({0, 0}, 5), circle({6, 0}, 5)});
    const double common = lens(5, 6), whole = kPi * 25;
    const auto areas = cellAreas(a);
    FK_CHECK(areas.size() == 3 && a.branching);
    FK_CHECK_NEAR(areas[0], common, 1e-9);
    FK_CHECK_NEAR(areas[1], whole - common, 1e-9);
    FK_CHECK_NEAR(areas[2], whole - common, 1e-9);
    checkCells(a);
    const auto merged = cellRegions(a, all(a), kTol);
    FK_CHECK(merged.size() == 1 && merged.front().holes.empty() && merged.front().outer.segments.size() == 2);
    FK_CHECK_NEAR(regionsArea(merged), 2 * whole - common, 1e-9);
    // Una lunula piu' la lente: torna il cerchio intero, senza cucitura.
    const auto full = cellRegions(a, {cellAt(a, {-3, 0}), cellAt(a, {3, 0})}, kTol);
    FK_CHECK(full.size() == 1 && full.front().outer.segments.size() == 1);
    FK_CHECK_NEAR(regionsArea(full), whole, 1e-9);
    // Le due lunule si toccano solo nei due vertici: due regioni distinte.
    const auto moons = cellRegions(a, {cellAt(a, {-3, 0}), cellAt(a, {9, 0})}, kTol);
    FK_CHECK(moons.size() == 2);
    FK_CHECK_NEAR(regionsArea(moons), 2 * (whole - common), 1e-9);
}

FK_TEST(Arrangement_SplitRectangle) {
    // Divisione a T e una diagonale che attraversa: 4 aree, nessun tratto spezzato nelle unioni.
    auto segments = rectangle(0, 0, 10, 6);
    add(segments, {line({4, 0}, {4, 6}), line({-2, 3}, {12, 3})});
    const auto a = arrange(segments);
    const auto areas = cellAreas(a);
    FK_CHECK(areas.size() == 4);
    FK_CHECK_NEAR(areas[0], 12.0, 1e-10);
    FK_CHECK_NEAR(areas[3], 18.0, 1e-10);
    checkCells(a);
    const auto whole = cellRegions(a, all(a), kTol);
    FK_CHECK(whole.size() == 1 && whole.front().outer.segments.size() == 4 && whole.front().holes.empty());
    // Due celle opposte si toccano nel centro: restano distinte.
    FK_CHECK(cellRegions(a, {cellAt(a, {1, 1}), cellAt(a, {9, 5})}, kTol).size() == 2);
    // Tre celle: una regione a L.
    const auto corner = cellRegions(a, {cellAt(a, {1, 1}), cellAt(a, {9, 5}), cellAt(a, {1, 5})}, kTol);
    FK_CHECK(corner.size() == 1 && corner.front().outer.segments.size() == 6);
}

FK_TEST(Arrangement_CoincidentSides) {
    // Due rettangoli con un lato in parte sovrapposto e un arco ripetuto.
    auto segments = rectangle(0, 0, 4, 4);
    add(segments, rectangle(4, 1, 8, 6));
    const auto a = arrange(segments);
    const auto areas = cellAreas(a);
    FK_CHECK(areas.size() == 2 && a.branching);
    FK_CHECK_NEAR(areas[0], 16.0, 1e-10);
    FK_CHECK_NEAR(areas[1], 20.0, 1e-10);
    const int shared = int(std::count_if(a.edges.begin(), a.edges.end(), [](const auto &e) { return e.uses.size() == 2; }));
    FK_CHECK(shared == 1);
    checkCells(a);
    const auto merged = cellRegions(a, all(a), kTol);
    FK_CHECK(merged.size() == 1 && merged.front().outer.segments.size() == 8);
    const auto twice = arrange({circle({0, 0}, 5), arc({0, 0}, 5, 1.0, 2.0), circle({0, 0}, 5)});
    FK_CHECK(twice.cells.size() == 1);
    FK_CHECK_NEAR(twice.cells.front().area, kPi * 25, 1e-9);
    FK_CHECK(cellRegions(twice, {0}, kTol).front().outer.segments.size() == 1);
}

FK_TEST(Arrangement_NestedHoles) {
    auto segments = rectangle(0, 0, 20, 20);
    add(segments, {circle({10, 10}, 6), circle({8, 10}, 1), circle({12, 10}, 1), circle({30, 10}, 2)});
    const auto a = arrange(segments);
    FK_CHECK(a.cells.size() == 5 && !a.branching);
    checkCells(a);
    const int ring = cellAt(a, {10, 14}), plate = cellAt(a, {1, 1});
    FK_CHECK(a.cells[std::size_t(ring)].loops.size() == 3);
    FK_CHECK_NEAR(a.cells[std::size_t(ring)].area, 34 * kPi, 1e-9);
    FK_CHECK_NEAR(a.cells[std::size_t(plate)].area, 400 - 36 * kPi, 1e-9);
    FK_CHECK(cellAt(a, {25, 1}) == -1);
    const auto drilled = cellRegions(a, {ring, plate}, kTol);
    FK_CHECK(drilled.size() == 1 && drilled.front().holes.size() == 2);
    FK_CHECK_NEAR(regionsArea(drilled), 400 - 2 * kPi, 1e-9);
}

FK_TEST(Arrangement_Tangencies) {
    // Cerchio interno tangente, cerchio esterno tangente e retta tangente.
    const auto a = arrange({circle({0, 0}, 5), circle({2, 0}, 3), circle({8, 0}, 3)});
    FK_CHECK(a.cells.size() == 3);
    const auto areas = cellAreas(a);
    FK_CHECK_NEAR(areas[0], 9 * kPi, 1e-7);
    FK_CHECK_NEAR(areas[1], 9 * kPi, 1e-7);
    FK_CHECK_NEAR(areas[2], 16 * kPi, 1e-7);
    const auto whole = cellRegions(a, {cellAt(a, {-4, 0}), cellAt(a, {2, 0})}, kTol);
    FK_CHECK(whole.size() == 1 && whole.front().holes.empty());
    FK_CHECK_NEAR(regionsArea(whole), 25 * kPi, 1e-7);
    auto segments = rectangle(0, 0, 10, 10);
    add(segments, {circle({5, 5}, 5)});
    const auto inscribed = arrange(segments);
    FK_CHECK(inscribed.cells.size() == 5);
    checkCells(inscribed);
    checkCells(a);
    for (int i = 0; i < 4; ++i) FK_CHECK_NEAR(cellAreas(inscribed)[std::size_t(i)], (100 - 25 * kPi) / 4, 1e-7);
}

FK_TEST(Arrangement_OpenAndBridges) {
    // Tratti aperti dentro e fuori, e un ponte fra un quadrato e il suo foro.
    auto segments = rectangle(0, 0, 10, 10);
    add(segments, rectangle(4, 4, 6, 6));
    add(segments, {line({0, 5}, {4, 5}), line({8, 8}, {9, 9}), line({10, 2}, {15, 2}), line({15, 2}, {15, 7})});
    const auto a = arrange(segments);
    FK_CHECK(a.cells.size() == 2);
    const auto areas = cellAreas(a);
    FK_CHECK_NEAR(areas[0], 4.0, 1e-10);
    FK_CHECK_NEAR(areas[1], 96.0, 1e-10);
    checkCells(a);
    FK_CHECK(arrange({line({0, 0}, {5, 0}), line({5, 0}, {5, 5})}).cells.empty());
    FK_CHECK(arrange({}).cells.empty());
}

FK_TEST(Arrangement_Splines) {
    // Un cappio che si incrocia da solo, una spline chiusa tagliata e una B-spline con una retta.
    const auto loop = spline({{0, 0}, {12, 10}, {-2, 10}, {10, 0}});
    const auto a = arrange({loop});
    FK_CHECK(a.cells.size() == 1 && a.branching);
    checkCells(a);
    const auto closed = arrange({loop, line({0, 0}, {10, 0})});
    FK_CHECK(closed.cells.size() == 2);
    checkCells(closed);
    const auto wave = spline({{-1, 0}, {2, 6}, {4, -6}, {6, 6}, {8, -6}, {11, 0}});
    auto segments = rectangle(0, -4, 10, 4);
    add(segments, {wave, line({-1, 0}, {11, 0})});
    const auto waves = arrange(segments);
    checkCells(waves);
    double total = 0.0;
    for (double value : cellAreas(waves)) total += value;
    FK_CHECK(waves.cells.size() >= 5);
    const auto merged = cellRegions(waves, all(waves), kTol);
    FK_CHECK(merged.size() == 1);
    FK_CHECK_NEAR(regionsArea(merged), total, 1e-8);
}

FK_TEST(Arrangement_ManyLines) {
    // Fascio di rette per un punto e griglia ruotata: la formula di Eulero da' il numero di aree.
    std::vector<ProfileSegment> star{circle({0, 0}, 10)};
    for (int i = 0; i < 12; ++i) {
        const Vec2 d(12 * std::cos(0.1 + i * kPi / 12), 12 * std::sin(0.1 + i * kPi / 12));
        star.push_back(line(Vec2(0, 0) - d, d));
    }
    const auto a = arrange(star);
    FK_CHECK(a.cells.size() == 24);
    for (const auto &cell : a.cells) FK_CHECK_NEAR(cell.area, 100 * kPi / 24, 1e-8);
    FK_CHECK(cellRegions(a, all(a), kTol).front().outer.segments.size() == 1);
    std::vector<ProfileSegment> grid;
    const double c = std::cos(0.37), s = std::sin(0.37);
    const auto turn = [&](double x, double y) { return Vec2(c * x - s * y, s * x + c * y); };
    for (int i = 0; i <= 15; ++i) {
        grid.push_back(line(turn(i, 0), turn(i, 15)));
        grid.push_back(line(turn(0, i), turn(15, i)));
    }
    const auto g = arrange(grid);
    FK_CHECK(g.cells.size() == 225);
    std::vector<int> checker;
    for (std::size_t i = 0; i < g.cells.size(); ++i) {
        const Vec2 p = cellInteriorPoint(g, int(i), kTol);
        const int x = int(std::floor(c * p.x() + s * p.y())), y = int(std::floor(-s * p.x() + c * p.y()));
        if ((x + y) % 2 == 0) checker.push_back(int(i));
    }
    FK_CHECK(cellRegions(g, checker, kTol).size() == 113);
}

FK_TEST(Arrangement_SplineCusps) {
    // Punte strette e cuspidi: vicino al punto di ritorno i due rami restano
    // entro la tolleranza per un tratto lungo rispetto a essa.
    const std::vector<std::vector<Vec2>> open = {
        {{3, 0}, {5, 2}, {6, 3}, {4, 1}, {4, 3}},
        {{1, 3}, {2, 1}, {3, 4}, {4, 3}, {0, 3}},
        {{5, 2}, {3, 0}, {5, 0}, {1, 2}, {4, 5}},
        {{3.049, 0.941}, {0.367, 5.831}, {0.461, 3.572}, {3.01, 5.304}, {1.325, 3.581}},
        {{5.083, 3.326}, {1.379, 0.51}, {3.237, 3.267}, {1.088, 0.054}, {4.122, 1.43}},
    };
    for (const auto &poles : open) {
        const auto curve = spline(poles);
        // Il tratto da solo e chiuso da un segmento: somma delle celle = unione.
        checkCells(arrange({curve}));
        const auto a = arrange({curve, line(poles.back(), poles.front()), line({-1, 2.5}, {7, 2.6})});
        FK_CHECK(!a.cells.empty());
        checkCells(a);
        double total = 0.0;
        for (const auto &cell : a.cells) total += cell.area;
        FK_CHECK_NEAR(regionsArea(cellRegions(a, all(a), kTol)), total, 1e-6);
    }
    // Curva chiusa con la cuspide nella giunzione: una goccia.
    const auto drop = arrange({spline({{1, 0}, {4, 0}, {2, 1}, {5, 0}, {1, 0}})});
    FK_CHECK(!drop.cells.empty());
    checkCells(drop);
}

FK_TEST(Arrangement_TangentSplines) {
    // Due spline chiuse che partono insieme, tangenti fra loro.
    const auto a = arrange({spline({{0, 1}, {4, 5}, {3, 6}, {4, 1}, {0, 1}}), spline({{0, 1}, {3, 4}, {2, 5}, {4, 2}, {0, 1}})});
    FK_CHECK(a.cells.size() >= 2);
    checkCells(a, 10.0 * kTol);
}

FK_TEST(Arrangement_PointNearBoundary) {
    // Punto a 5e-4 da una spline: il numero di avvolgimento resta calcolabile.
    const auto curve = spline({{0, 0}, {3, 0}, {3, 3}, {0, 3}, {0, 0}});
    const ProfileLoop loop{{curve}};
    for (int k = 1; k < 200; ++k) {
        Vec2 d[2];
        curve.curve->evaluate(k / 200.0, 1, d);
        const Vec2 normal = Vec2(-d[1].y(), d[1].x()) / norm(d[1]);
        for (double offset : {5e-4, 1e-6}) {
            FK_CHECK(std::abs(windingNumber(loop, d[0] + offset * normal)) + std::abs(windingNumber(loop, d[0] - offset * normal)) == 1);
        }
    }
}

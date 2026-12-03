#include "fk_perforated_cells.h"

#include "fk_body_check.h"
#include "fk_boolean.h"
#include "fk_cancel.h"
#include "fk_classify.h"
#include "fk_mass.h"
#include "fk_precision.h"
#include "fk_primitives.h"
#include "fk_revolve.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace ForgeCad::Kernel {
namespace {

constexpr int maxCells = 64;
constexpr int poreCount = 4;
constexpr std::array<Vec2, poreCount> poreDirections{
    Vec2{1, 0}, Vec2{0, 1}, Vec2{-1, 0}, Vec2{0, -1}
};

double poreOffset(const PerforatedCells &p) {
    const double inside = (p.poreDiameter + p.ligament) / std::sqrt(2.0);
    const double outside = (p.cellDiameter - p.poreDiameter) / 2.0 - p.ligament;
    return (inside + outside) / 2.0;
}

Vec3 direction(int axis) {
    Vec3 result{};
    result[axis] = 1.0;
    return result;
}

struct Placement {
    Vec3 apex;
    double rimRise;
    double poreEnd;
};

ProfileSegment segment(Vec2 a, Vec2 b) {
    return {std::make_shared<Line<2>>(a, b - a), {0.0, distance(a, b)}};
}

Body cellTool(const Frame3 &frame, double r, double rise, double height) {
    const double sphereRadius = (r * r + rise * rise) / (2 * rise);
    const auto circle = std::make_shared<Circle<2>>(makeCircle(Vec2{0, sphereRadius}, sphereRadius));
    const double angle = std::atan2(rise - sphereRadius, r);
    const ProfileRegion region{{{{circle, {-kHalfPi, angle}},
        segment({r, rise}, {r, height}), segment({r, height}, {0, height}), segment({0, height}, {0, 0})}}, {}};
    return makeRevolution(frame, region);
}

Body batchSubtract(const Body &source, const std::vector<Body> &tools, double tol) {
    std::vector<const Body *> list;
    list.reserve(tools.size());
    for (const auto &tool : tools) list.push_back(&tool);
    return booleanOperation(source, Body::collect(list), BooleanOperation::Subtract, {tol, false});
}

std::vector<double> gridCoordinates(double lo, double hi, double inset, double pitch, bool centered) {
    const double center = lo + (hi - lo) / 2.0;
    const double reach = (hi - lo) / 2.0 - inset;
    const double offset = centered ? 0.0 : 0.5;
    const double available = reach / pitch;
    if (available < offset) return {};
    if (available >= maxCells) throw std::invalid_argument("Celle perforate: aumenta il passo del reticolo.");
    const int count = int(std::floor(available - offset));
    std::vector<double> result;
    for (int i = -count - int(!centered); i <= count; ++i)
        result.push_back(center + (i + offset) * pitch);
    return result;
}

}

void validatePerforatedCells(const PerforatedCells &p) {
    const double tol = booleanConnectionTolerance();
    for (const double value : {p.pitch, p.cellDiameter, p.poreDiameter, p.depth, p.ligament})
        if (!std::isfinite(value) || value <= 8 * tol || value > kSizeBox)
            throw std::invalid_argument("Celle perforate: inserisci dimensioni positive e risolvibili.");
    if (p.cellDiameter + p.ligament > p.pitch)
        throw std::invalid_argument("Celle perforate: il passo deve contenere il diametro della cella e il legamento.");
    if ((p.cellDiameter - p.poreDiameter) / 2.0 - p.ligament
        < (p.poreDiameter + p.ligament) / std::sqrt(2.0))
        throw std::invalid_argument("Celle perforate: riduci il diametro dei pori o aumenta il diametro della cella.");
}

PerforatedCells suggestPerforatedCells(const Box &region, int axis) {
    if (axis < -1 || axis > 2) throw std::invalid_argument("Celle perforate: asse non valido.");
    const int a = axis < 0 ? 2 : axis;
    const Vec3 size = region.hi - region.lo;
    const double width = size[(a + 1) % 3], length = size[(a + 2) % 3];
    const double cellScale = std::min(width, length) / 2.0;
    // Un pezzo lungo usa un passo più largo conservando il diametro
    // compatibile con il lato corto.
    const double pitch = std::max(cellScale, std::max(width, length) / 20.0);
    return {pitch, .70 * cellScale, .11 * cellScale,
            std::min(.24 * cellScale, .42 * size[a]), .08 * cellScale};
}

Body perforatedCellSolid(const Body &source, const PerforatedCells &p, int axis, double from, double to) {
    validatePerforatedCells(p);
    if (axis < -1 || axis > 2 || (axis >= 0 && !(std::isfinite(from) && std::isfinite(to) && from < to)))
        throw std::invalid_argument("Celle perforate: scegli un asse e un intervallo valido.");
    if (source.isSheet() || source.faces().empty())
        throw std::invalid_argument("Celle perforate: serve un solido chiuso.");
    const int a = axis < 0 ? 2 : axis;
    const int u = (a + 1) % 3, v = (a + 2) % 3;
    const Vec3 normal = direction(a), x = direction(u);
    const RayFaceIndex index(source);
    const Box &bounds = index.bounds;
    const double r = p.cellDiameter / 2, small = p.poreDiameter / 2;
    const double tol = booleanConnectionTolerance();
    const double pad = std::max(r / 8.0, 32 * tol);
    const double rayStart = bounds.hi[a] + pad;
    const double cutLow = axis >= 0 && from > bounds.lo[a] ? from : bounds.lo[a] - pad;
    const double cutHigh = axis >= 0 && to < bounds.hi[a] ? to : rayStart;
    if (cutLow >= cutHigh || cutLow >= bounds.hi[a] || cutHigh <= bounds.lo[a])
        throw std::invalid_argument("Celle perforate: l'intervallo deve attraversare il solido.");
    const double rise = std::min(.60 * p.depth, .45 * r);
    const double inset = r + p.ligament;
    const double offset = poreOffset(p);
    const SolidClassifier classifier(source, tol, true);

    const auto place = [&](double s, double t) -> std::optional<Placement> {
        Vec3 point{};
        point[u] = s;
        point[v] = t;
        point[a] = rayStart;
        double lowerSurface = cutHigh;
        for (int i = 0; i <= 8; ++i) {
            Vec3 sample = point;
            if (i < 8) {
                const double angle = i * kPi / 4.0;
                sample[u] += inset * std::cos(angle);
                sample[v] += inset * std::sin(angle);
            }
            double distanceAlongRay = 0.0;
            if (!firstRayHit(source, sample, -normal, tol, distanceAlongRay, nullptr, &index))
                return {};
            const double hit = rayStart - distanceAlongRay;
            if (hit > cutHigh + tol) return {};
            lowerSurface = std::min(lowerSurface, hit);
        }
        point[a] = lowerSurface - p.depth;
        if (!(point[a] > cutLow + 8 * tol)
            || classifier.classify(point - 8 * tol * normal) != PointLocation::Inside)
            return {};

        // I pori devono incontrare il materiale subito sotto il fondo e
        // riaprire nella tasca. Le intersezioni finali sono B-rep.
        const double sphereRadius = (r * r + rise * rise) / (2.0 * rise);
        const double radial = offset + small;
        const double poreRise = radial * radial /
            (sphereRadius + std::sqrt((sphereRadius - radial) * (sphereRadius + radial)));
        for (const auto &d : poreDirections) {
            Vec3 test = point;
            test[u] += d.x() * offset;
            test[v] += d.y() * offset;
            if (classifier.classify(test - 8 * tol * normal) != PointLocation::Inside)
                return {};
        }
        return Placement{point, rise, point[a] + (poreRise + rise) / 2.0};
    };

    // Quattro fasi ugualmente spaziate. In caso di parità resta la prima
    // fase. Le posizioni vengono riprodotte quando cambia la storia.
    std::vector<Placement> placements;
    for (bool centerU : {false, true}) {
        const auto us = gridCoordinates(bounds.lo[u], bounds.hi[u], inset, p.pitch, centerU);
        for (bool centerV : {false, true}) {
            const auto vs = gridCoordinates(bounds.lo[v], bounds.hi[v], inset, p.pitch, centerV);
            if (us.size() * vs.size() > maxCells)
                throw std::invalid_argument("Celle perforate: aumenta il passo, il limite è di 64 celle per calcolo.");
            if (us.size() * vs.size() <= placements.size()) continue;
            std::vector<Placement> phase;
            for (double s : us) {
                for (double t : vs) {
                    cancellationPoint();
                    if (auto cell = place(s, t)) phase.push_back(*cell);
                }
            }
            if (phase.size() > placements.size()) placements = std::move(phase);
        }
    }
    if (placements.empty())
        throw std::domain_error("Celle perforate: nessuna cella entra nel corpo con le quote e l'intervallo attuali.");

    std::vector<Body> cups, pores;
    cups.reserve(placements.size());
    pores.reserve(placements.size() * poreCount);
    for (const auto &cell : placements) {
        cancellationPoint();
        cups.push_back(cellTool(Frame3(cell.apex, normal, x), r, cell.rimRise, cutHigh - cell.apex[a]));
        for (const auto &d : poreDirections) {
            Vec3 origin = cell.apex;
            origin[u] += d.x() * offset;
            origin[v] += d.y() * offset;
            origin[a] = cutLow;
            pores.push_back(makeCylinder(Frame3(origin, normal, x), small, cell.poreEnd - cutLow));
        }
    }

    Body result = batchSubtract(batchSubtract(source, cups, tol), pores, tol);
    if (result.isSheet() || result.faces().empty())
        throw std::domain_error("Celle perforate: la sottrazione non ha prodotto un solido.");
    const auto issues = checkBody(result, {true, true});
    if (!issues.empty())
        throw std::domain_error("Celle perforate: geometria risultante non valida. " + issues.front().message);
    const auto shells = result.shells();
    // Un guscio chiuso verificato è già connesso. Solo più gusci
    // richiedono di distinguere le cavità dai solidi separati.
    if (shells.size() != 1 && std::count_if(shells.begin(), shells.end(), [&](ShellId shell) {
            return detail::shellSignedVolume(result, shell) > 0.0;
        }) != 1)
        throw std::domain_error("Celle perforate: le aperture devono lasciare un solido connesso.");
    return result;
}

}

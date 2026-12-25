#include "cad_sketch_regions.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

#include "cad_forge.h"
#include "cad_kernel.h"
#include "fk_intersect.h"

namespace ForgeCad {
using namespace Kernel;
namespace {

using Alternatives = QVector<SketchRegionSide>;

bool sameSource(const SketchRegionSide &a, const SketchRegionSide &b) { return a.kind == b.kind && a.source == b.source && a.part == b.part; }

// Come confrontare due lati: i frammenti servono solo fra aree gemelle.
struct Match {
    bool direction = true;
    bool fragment = false;
};
bool sameSide(const Alternatives &a, const Alternatives &b, const Match &match) {
    return std::any_of(a.cbegin(), a.cend(), [&](const SketchRegionSide &x) {
        return std::any_of(b.cbegin(), b.cend(), [&](const SketchRegionSide &y) {
            return sameSource(x, y) && (!match.direction || x.reversed == y.reversed) && (!match.fragment || x.fragment == y.fragment);
        });
    });
}
// Ogni lato di `a` e' un lato di `b`.
bool includedSides(const QVector<Alternatives> &a, const QVector<Alternatives> &b, const Match &match) {
    return std::all_of(a.cbegin(), a.cend(), [&](const Alternatives &side) {
        return std::any_of(b.cbegin(), b.cend(), [&](const Alternatives &other) { return sameSide(side, other, match); });
    });
}
bool sameSides(const QVector<Alternatives> &a, const QVector<Alternatives> &b, const Match &match) {
    return includedSides(a, b, match) && includedSides(b, a, match);
}

ProfileArrangement arrangeInputs(const std::vector<ProfileSegment> &segments, const std::vector<int> &inputs) {
    std::vector<ProfileSegment> chosen;
    for (int input : inputs) chosen.push_back(segments.at(std::size_t(input)));
    return arrangeProfile(chosen, sketchConnectionTolerance());
}

// Lati di una cella; `inputs` riporta i tratti dell'arrangiamento a quelli dello schizzo.
QVector<Alternatives> cellSides(const ProfileArrangement &arrangement, int cell, const std::vector<int> &inputs,
                                const std::vector<SketchRegionSide> &sources) {
    QVector<Alternatives> result;
    for (const auto &loop : arrangement.cells.at(std::size_t(cell)).loops)
        for (const auto &side : loop) {
            Alternatives alternatives;
            for (const auto &use : arrangement.edges[std::size_t(side.edge)].uses) {
                SketchRegionSide token = sources.at(std::size_t(inputs.at(std::size_t(use.input))));
                token.reversed = side.forward == use.reversed;
                token.fragment = use.fragment;
                alternatives.append(token);
            }
            result.append(alternatives);
        }
    return result;
}

QVector<int> matchingCells(const ProfileArrangement &arrangement, const std::vector<int> &inputs, const std::vector<SketchRegionSide> &sources,
                           const QVector<Alternatives> &sides, const Match &match, bool partial = false) {
    QVector<int> cells;
    for (int cell = 0; cell < int(arrangement.cells.size()); ++cell) {
        const auto own = cellSides(arrangement, cell, inputs, sources);
        if (partial ? includedSides(sides, own, match) : sameSides(sides, own, match)) cells.append(cell);
    }
    return cells;
}

std::vector<int> allInputs(std::size_t count) {
    std::vector<int> inputs(count);
    for (std::size_t i = 0; i < count; ++i) inputs[i] = int(i);
    return inputs;
}

int cellContaining(const ProfileArrangement &arrangement, const Vec2 &point) {
    for (int cell = 0; cell < int(arrangement.cells.size()); ++cell) {
        const auto &loops = arrangement.cells[std::size_t(cell)].loops;
        bool inside = true;
        for (std::size_t l = 0; l < loops.size() && inside; ++l) {
            ProfileLoop loop;
            for (const auto &side : loops[l]) {
                const auto &segment = arrangement.edges[std::size_t(side.edge)].segment;
                loop.segments.push_back(side.forward ? segment : reversed(segment));
            }
            inside = (windingNumber(loop, point) != 0) == (l == 0);
        }
        if (inside) return cell;
    }
    return -1;
}

std::vector<int> cellsAt(const ProfileArrangement &arrangement, const std::vector<Vec2> &points) {
    std::set<int> cells;
    for (const Vec2 &point : points) {
        const int cell = cellContaining(arrangement, point);
        if (cell < 0) throw std::domain_error("un'area scelta non e' piu' racchiusa");
        cells.insert(cell);
    }
    return {cells.begin(), cells.end()};
}

struct Resolver {
    const std::vector<ProfileSegment> &segments;
    const std::vector<SketchRegionSide> &sources;
    const ProfileArrangement *whole = nullptr;  // tutto lo schizzo, calcolato solo se serve
    ProfileArrangement own;

    // Cella del riferimento nell'arrangiamento dei soli tratti `inputs` (riempito qui).
    int resolve(const SketchRegionRef &reference, ProfileArrangement &arrangement, std::vector<int> &inputs, QString &why) {
        QVector<Alternatives> sides;
        std::set<int> used;
        for (const Alternatives &side : reference.sides) {
            Alternatives present;
            for (const SketchRegionSide &token : side)
                for (std::size_t i = 0; i < sources.size(); ++i)
                    if (sameSource(sources[i], token)) {
                        present.append(token);
                        used.insert(int(i));
                    }
            if (present.isEmpty()) {
                why = QStringLiteral("un lato del suo contorno e' stato eliminato o diviso");
                return -1;
            }
            sides.append(present);
        }
        inputs.assign(used.begin(), used.end());
        arrangement = arrangeInputs(segments, inputs);
        auto cells = matchingCells(arrangement, inputs, sources, sides, {});
        const bool twins = cells.size() > 1 || (reference.siblings > 1 && !cells.isEmpty());
        if (twins) {
            // Gemelle: valgono i frammenti, purche' le aree uguali siano ancora altrettante.
            const bool same = cells.size() == reference.siblings;
            cells = same ? matchingCells(arrangement, inputs, sources, sides, {true, true}) : QVector<int>();
        } else if (cells.isEmpty()) {
            // Contorno percorso al contrario, per esempio dopo un ribaltamento.
            cells = matchingCells(arrangement, inputs, sources, sides, {false, false});
        }
        if (!twins && cells.isEmpty()) {
            // Contorno completato da altri tratti, per esempio dopo un raccordo.
            if (!whole) {
                own = arrangeProfile(segments, sketchConnectionTolerance());
                whole = &own;
            }
            arrangement = *whole;
            inputs = allInputs(segments.size());
            cells = matchingCells(arrangement, inputs, sources, sides, {}, true);
        }
        if (cells.size() == 1) return cells.front();
        why = twins || !cells.isEmpty() ? QStringLiteral("piu' aree hanno gli stessi lati") : QStringLiteral("il suo contorno non e' piu' chiuso");
        return -1;
    }
};

std::vector<SketchRegionSide> segmentSources(const SketchObject &sketch, const std::vector<SketchPathSource> &paths) {
    std::vector<SketchRegionSide> sources;
    for (const SketchPathSource &path : paths) {
        SketchRegionSide side;
        side.kind = path.entity.kind;
        side.source = side.kind == 0 ? sketch.segmentSources.id(path.entity.element) : sketch.curveSources.id(path.entity.element);
        side.part = path.part;
        sources.push_back(side);
    }
    return sources;
}

std::vector<int> cellInputs(const ProfileArrangement &arrangement, int cell) {
    std::set<int> inputs;
    for (const auto &loop : arrangement.cells.at(std::size_t(cell)).loops)
        for (const auto &side : loop)
            for (const auto &use : arrangement.edges[std::size_t(side.edge)].uses) inputs.insert(use.input);
    return {inputs.begin(), inputs.end()};
}

}

SketchAreas sketchAreas(const SketchObject &sketch) {
    SketchAreas areas;
    std::vector<SketchPathSource> paths;
    areas.segments = forgeSketchSegments(sketch, &paths);
    areas.sources = segmentSources(sketch, paths);
    areas.arrangement = arrangeProfile(areas.segments, sketchConnectionTolerance());
    for (int area = 0; area < areas.count(); ++area)
        areas.interior.push_back(cellInteriorPoint(areas.arrangement, area, sketchConnectionTolerance()));
    return areas;
}

int sketchAreaAt(const SketchAreas &areas, const QPointF &point) { return cellContaining(areas.arrangement, Vec2(point.x(), point.y())); }

SketchRegionRef sketchAreaReference(const SketchAreas &areas, int area) {
    const auto inputs = cellInputs(areas.arrangement, area);
    const auto arrangement = arrangeInputs(areas.segments, inputs);
    const int cell = cellContaining(arrangement, areas.interior.at(std::size_t(area)));
    if (cell < 0) throw std::domain_error("area dello schizzo non riconosciuta dai suoi lati");
    SketchRegionRef reference;
    reference.sides = cellSides(arrangement, cell, inputs, areas.sources);
    reference.siblings = int(matchingCells(arrangement, inputs, areas.sources, reference.sides, {}).size());
    return reference;
}

QVector<int> referencedSketchAreas(const SketchAreas &areas, const QVector<SketchRegionRef> &references, QVector<SketchRegionRef> *unresolved) {
    QVector<int> result;
    Resolver resolver{areas.segments, areas.sources, &areas.arrangement, {}};
    for (const SketchRegionRef &reference : references) {
        ProfileArrangement arrangement;
        std::vector<int> inputs;
        QString why;
        const int cell = resolver.resolve(reference, arrangement, inputs, why);
        if (cell < 0) {
            if (unresolved) unresolved->append(reference);
            continue;
        }
        for (int area = 0; area < areas.count(); ++area)
            if (!result.contains(area) && cellContaining(arrangement, areas.interior[std::size_t(area)]) == cell) result.append(area);
    }
    std::sort(result.begin(), result.end());
    return result;
}

void toggleSketchArea(const SketchAreas &areas, int area, QVector<SketchRegionRef> &references) {
    if (area < 0 || area >= areas.count()) return;
    if (!referencedSketchAreas(areas, references).contains(area)) {
        references.append(sketchAreaReference(areas, area));
        return;
    }
    QVector<SketchRegionRef> kept;
    QVector<int> rest;
    for (const SketchRegionRef &reference : std::as_const(references)) {
        const auto covered = referencedSketchAreas(areas, {reference});
        if (!covered.contains(area)) kept.append(reference);
        else for (int other : covered) if (other != area) rest.append(other);
    }
    const auto still = referencedSketchAreas(areas, kept);
    for (int other : rest) if (!still.contains(other)) kept.append(sketchAreaReference(areas, other));
    references = kept;
}

bool selectSketchAreas(const SketchObject &sketch, const QVector<SketchRegionRef> &references, SketchAreaSelection &selection, QString *error) {
    selection = {};
    std::vector<SketchPathSource> paths;
    const auto segments = forgeSketchSegments(sketch, &paths);
    const auto sources = segmentSources(sketch, paths);
    Resolver resolver{segments, sources, nullptr, {}};
    std::vector<std::pair<ProfileArrangement, int>> found;
    std::set<int> used;
    for (int i = 0; i < references.size(); ++i) {
        ProfileArrangement arrangement;
        std::vector<int> inputs;
        QString why;
        const int cell = resolver.resolve(references.at(i), arrangement, inputs, why);
        if (cell < 0) {
            if (error) *error = QStringLiteral("L'area %1 dello schizzo non si ritrova: %2. Modifica la funzione e scegli di nuovo le aree.").arg(i + 1).arg(why);
            return false;
        }
        for (int input : cellInputs(arrangement, cell)) used.insert(inputs.at(std::size_t(input)));
        found.push_back({std::move(arrangement), cell});
    }
    selection.inputs.assign(used.begin(), used.end());
    const auto combined = arrangeInputs(segments, selection.inputs);
    for (int cell = 0; cell < int(combined.cells.size()); ++cell) {
        const Vec2 point = cellInteriorPoint(combined, cell, sketchConnectionTolerance());
        if (std::any_of(found.begin(), found.end(), [&](const auto &area) { return cellContaining(area.first, point) == area.second; }))
            selection.points.push_back(point);
    }
    return true;
}

std::vector<ProfileRegion> selectedRegions(const std::vector<ProfileSegment> &segments, const SketchAreaSelection &selection) {
    const auto arrangement = arrangeInputs(segments, selection.inputs);
    return cellRegions(arrangement, cellsAt(arrangement, selection.points), sketchConnectionTolerance());
}

bool sketchAreaRegions(const SketchObject &sketch, const QVector<SketchRegionRef> &references, std::vector<ProfileRegion> &regions, QString *error) {
    SketchAreaSelection selection;
    if (!selectSketchAreas(sketch, references, selection, error)) return false;
    regions = selectedRegions(forgeSketchSegments(sketch), selection);
    return true;
}

int revolutionAreaSide(const SketchObject &sketch, const QVector<SketchRegionRef> &references, const QPointF &point, const QPointF &direction,
                       QString *error) {
    if (references.isEmpty()) return revolutionProfileSide(sketch, point, direction, error);
    std::vector<ProfileRegion> regions;
    try {
        if (!sketchAreaRegions(sketch, references, regions, error)) return 0;
        // Fra due passaggi per l'asse il lato non cambia: basta un punto per tratto.
        const Vec2 normal(-direction.y(), direction.x());
        const double offset = normal.x() * point.x() + normal.y() * point.y(), tolerance = sketchConnectionTolerance();
        double lowest = 0.0, highest = 0.0;
        const auto consider = [&](const ProfileLoop &loop) {
            for (const ProfileSegment &segment : loop.segments) {
                std::vector<double> cuts = planeRoots<2>(*segment.curve, segment.range, normal, offset, 1e-3 * tolerance).parameters;
                cuts.push_back(segment.range.lo);
                cuts.push_back(segment.range.hi);
                std::sort(cuts.begin(), cuts.end());
                for (std::size_t i = 0; i + 1 < cuts.size(); ++i)
                    for (int k = 0; k <= 8; ++k) {
                        const double side = dot(normal, segment.curve->point(cuts[i] + (cuts[i + 1] - cuts[i]) * k / 8)) - offset;
                        lowest = std::min(lowest, side);
                        highest = std::max(highest, side);
                    }
            }
        };
        for (const ProfileRegion &region : regions) consider(region.outer);
        if (lowest < -tolerance && highest > tolerance) {
            if (error) *error = QStringLiteral("Un'area scelta attraversa l'asse di rivoluzione: deve stare tutta da una parte.");
            return 0;
        }
        return highest > tolerance ? 1 : -1;
    } catch (const std::exception &failure) {
        if (error) *error = QStringLiteral("Aree dello schizzo non riconosciute: %1").arg(QString::fromUtf8(failure.what()));
        return 0;
    }
}

}

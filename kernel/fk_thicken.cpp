#include "fk_thicken.h"
#include "fk_cancel.h"
#include "fk_history_tools.h"

#include <algorithm>
#include <array>
#include <optional>
#include <cmath>
#include <limits>
#include <map>
#include <exception>
#include <stdexcept>
#include <string>

#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_body_check.h"
#include "fk_classify.h"
#include "fk_exchange.h"
#include "fk_offset.h"
#include "fk_open_offset.h"
#include "fk_pcurve.h"
#include "fk_planar_blend_trim.h"
#include "fk_ruled_wall.h"
#include "fk_parallel.h"
#include "fk_sew_volume.h"
#include "fk_surface.h"
#include "fk_surface_algo.h"
#include "fk_transform.h"
#include "fk_timing.h"

namespace ForgeCad::Kernel {
namespace {

// Normale della faccia (con il suo verso) nel punto della superficie piu' vicino a p.
Vec3 faceNormalAt(const Body &body, FaceId f, const Vec3 &p) {
    const Face &face = body.face(f);
    if (face.surface->type() == SurfaceType::Plane) {
        const Vec3 n = static_cast<const Plane &>(*face.surface).frame().zDir();
        return face.sense ? n : -n;
    }
    const SurfaceProjection at = projectPoint(*face.surface, p);
    const Vec3 n = normalAt(*face.surface, at.u, at.v);
    return face.sense ? n : -n;
}

// Bordo libero (edge con una sola fin tra le facce scelte) con la faccia a cui appartiene.
struct FreeEdge {
    EdgeId edge;
    FaceId face;
};

// Tratti dei bordi liberi: un edge chiuso in due meta' (ogni parete ha quattro lati).
std::vector<Interval> edgeRanges(const Edge &edge, double tolerance) {
    if (distance(edge.curve->point(edge.range.lo), edge.curve->point(edge.range.hi)) <= tolerance) {
        const double mid = 0.5 * (edge.range.lo + edge.range.hi);
        return {{edge.range.lo, mid}, {mid, edge.range.hi}};
    }
    return {edge.range};
}

// Parete a quattro lati tra due curve nello stesso parametro (a sotto, b sopra),
// con la superficie data; lati rettilinei agli estremi.
Body wall(const CurvePtr<3> &a, const CurvePtr<3> &b, const Interval &range, const SurfacePtr &surface,
          const std::array<Vec3, 4> *corners = nullptr) {
    detail::RawModel model;
    if (corners) model.points.assign(corners->begin(), corners->end());
    else model.points = {a->point(range.lo), a->point(range.hi), b->point(range.lo), b->point(range.hi)};
    const auto add = [&](int start, int end, CurvePtr<3> curve, const Interval &interval) {
        detail::RawEdge e;
        e.start = start;
        e.end = end;
        e.curve = std::move(curve);
        e.hasRange = true;
        e.range = interval;
        model.edges.push_back(e);
    };
    const auto segment = [&](int i, int j) {
        return std::make_shared<Line<3>>(model.points[std::size_t(i)], model.points[std::size_t(j)] - model.points[std::size_t(i)]);
    };
    add(0, 1, a, range);
    add(1, 3, segment(1, 3), {0.0, distance(model.points[1], model.points[3])});
    add(2, 3, b, range);
    add(0, 2, segment(0, 2), {0.0, distance(model.points[0], model.points[2])});
    detail::RawFace face;
    face.surface = surface;
    face.sense = true;
    face.loops.push_back({{0, true}, {1, true}, {2, false}, {3, false}});
    model.faces.push_back(face);
    return detail::assembleBody(model, false);
}

// Punti di prova dentro le facce: una griglia nel rettangolo (u, v) delle
// SP-curve dei loop, tenuti i punti dentro la faccia, piu' punti dei bordi.
std::vector<std::pair<FaceId, Vec3>> facePoints(const Body &body, const std::vector<FaceId> &faces, int grid) {
    std::vector<std::pair<FaceId, Vec3>> result;
    for (FaceId f : faces) {
        const Face &face = body.face(f);
        double ulo = 1e300, uhi = -1e300, vlo = 1e300, vhi = -1e300;
        for (LoopId l : face.loops)
            for (FinId fin : body.loopFins(l)) {
                const Fin &data = body.fin(fin);
                const Edge &edge = body.edge(data.edge);
                for (int k = 0; k <= 8; ++k) {
                    const Vec3 p = edge.curve->point(edge.range.lo + edge.range.length() * k / 8.0);
                    result.emplace_back(f, p);
                    if (!data.pcurve) continue;
                    const Vec2 uv = data.pcurve->point(edge.range.lo + edge.range.length() * k / 8.0);
                    ulo = std::min(ulo, uv[0]), uhi = std::max(uhi, uv[0]), vlo = std::min(vlo, uv[1]), vhi = std::max(vhi, uv[1]);
                }
            }
        if (!(ulo < uhi && vlo < vhi)) continue;
        for (int i = 1; i < grid; ++i)
            for (int j = 1; j < grid; ++j) {
                const Vec3 p = face.surface->point(ulo + (uhi - ulo) * i / grid, vlo + (vhi - vlo) * j / grid);
                if (classifyPointOnFace(body, f, p, 1e-7) == PointLocation::Inside) result.emplace_back(f, p);
            }
    }
    return result;
}

Body sewSolid(const std::vector<const Body *> &sheets, double tolerance, const char *what,
              const std::vector<const BodyHistory *> &sources, BodyHistory *history, double normalThickness = 0.) {
    const detail::PhaseTimer timer("spessore: cucitura finale");
    BodyHistory stage;
    SewResult sewn = normalThickness > 0.
        ? detail::sewThickening(sheets, tolerance, normalThickness, history ? &stage : nullptr)
        : sewSheets(sheets, tolerance, true, history ? &stage : nullptr);
    if (!sewn.solid)
        throw std::domain_error(std::string("spessore: ") + what + " non si chiude in un solido (" + std::to_string(sewn.freeEdges) + " bordi liberi)");
    if(history)*history=detail::transportHistory(stage,sources);
    return std::move(sewn.body);
}

// Parametri del tratto in cui la normale della faccia salta lungo il bordo
// (il bordo attraversa una piega della superficie fuori dai nodi della sua
// curva): rotture per l'approssimazione delle pareti.
std::vector<double> normalBreaks(const Body &sheet, FaceId face, const Edge &edge, const Interval &range, double *largest = nullptr) {
    // Un piano non ha salti di normale, neppure sui bordi rifilati.
    if (sheet.face(face).surface->type() == SurfaceType::Plane) return {};
    if (sheet.face(face).surface->type() == SurfaceType::BSpline) {
        const auto sharp = static_cast<const BSplineSurface &>(*sheet.face(face).surface).cachedSharpKnotLines();
        if (sharp->u.empty() && sharp->v.empty()) return {};
    }
    constexpr int kSamples = 256;
    std::vector<Vec3> normals(kSamples + 1);
    // Le proiezioni sono indipendenti; conserva l'ordine dei campioni e degli
    // errori anche quando la superficie con pieghe richiede ricerca numerica.
    std::vector<std::exception_ptr> errors(kSamples + 1);
    const unsigned workers = sheet.face(face).surface->type() == SurfaceType::BSpline ? std::min(8u, threadCount(0)) : 1u;
    parallelFor(normals.size(), workers, [&](std::size_t k) {
        try {
            normals[k] = faceNormalAt(sheet, face, edge.curve->point(range.lo + range.length() * k / kSamples));
        } catch (...) {
            errors[k] = std::current_exception();
        }
    });
    for (const auto &error : errors) if (error) std::rethrow_exception(error);
    const auto angle = [](const Vec3 &a, const Vec3 &b) { return std::asin(std::min(1.0, norm(cross(a, b)))); };
    std::vector<double> breaks;
    for (int k = 0; k < kSamples; ++k) {
        const double here = angle(normals[std::size_t(k)], normals[std::size_t(k + 1)]);
        const double before = k > 0 ? angle(normals[std::size_t(k - 1)], normals[std::size_t(k)]) : 0.0;
        const double after = k + 1 < kSamples ? angle(normals[std::size_t(k + 1)], normals[std::size_t(k + 2)]) : 0.0;
        // Un salto: molto piu' della variazione liscia dei tratti vicini.
        if (!(here > 1e-5 && here > 4.0 * std::max(before, after))) continue;
        double a = range.lo + range.length() * k / kSamples, b = range.lo + range.length() * (k + 1) / kSamples;
        Vec3 na = normals[std::size_t(k)], nb = normals[std::size_t(k + 1)];
        for (int i = 0; i < 50 && b - a > 1e-12 * range.length(); ++i) {
            const double m = 0.5 * (a + b);
            const Vec3 nm = faceNormalAt(sheet, face, edge.curve->point(m));
            if (angle(na, nm) > angle(nm, nb)) b = m, nb = nm;
            else a = m, na = nm;
        }
        breaks.push_back(0.5 * (a + b));
        if (largest) *largest = std::max(*largest, angle(na, nb));
    }
    return breaks;
}

struct NormalWalls {
    std::vector<Body> sheets;
    std::vector<BodyHistory> histories;
    double sewTolerance = 0.0;
};

NormalWalls normalWalls(const Body &sheet, const std::vector<FreeEdge> &free, double s0, double s1,
                        double tolerance, double accuracy, double crease, bool recordHistory) {
    NormalWalls result;
    const auto addWall = [&](Body piece, EdgeId edge) {
        if (recordHistory)
            result.histories.push_back(detail::generatedFaces(sheet, piece,
                {{0, EntityKind::Edge, edge.index, HistoryRelation::Generated}}));
        result.sheets.push_back(std::move(piece));
    };
    double wallAccuracy = 0.0;
    const detail::PhaseTimer wallTimer("spessore: pareti");
    for (const FreeEdge &item : free) {
        const Edge &edge = sheet.edge(item.edge);
        // Tratti del bordo tra le pieghe che attraversa: una parete per tratto
        // (la normale vi e' continua; nelle pieghe resta lo scarto spessore x
        // angolo, assorbito dalla cucitura).
        std::vector<Interval> ranges;
        std::vector<double> creaseAt;  // estremi dei tratti su una piega
        for (const Interval &whole : edgeRanges(edge, tolerance)) {
            double start = whole.lo;
            for (double t : normalBreaks(sheet, item.face, edge, whole, &crease)) {
                ranges.push_back({start, t});
                creaseAt.push_back(t);
                start = t;
            }
            ranges.push_back({start, whole.hi});
        }
        for (const Interval &range : ranges) {
            // Agli estremi su una piega la normale si valuta appena dentro il
            // tratto: vale quella della parte giusta.
            const double inset = 1e-7 * range.length();
            const auto onCrease = [&](double t) { return std::find(creaseAt.begin(), creaseAt.end(), t) != creaseAt.end(); };
            const double from = onCrease(range.lo) ? range.lo + inset : range.lo, to = onCrease(range.hi) ? range.hi - inset : range.hi;
            // Bordo di una retta con la normale costante: la parete e' un piano.
            if (edge.curve->type() == CurveType::Line) {
                const Vec3 pa = edge.curve->point(range.lo), pb = edge.curve->point(range.hi);
                const Vec3 na = faceNormalAt(sheet, item.face, pa), nb = faceNormalAt(sheet, item.face, pb);
                if (norm(cross(na, nb)) <= 1e-12) {
                    const auto shifted = [&](double s) -> CurvePtr<3> {
                        if (s == 0.0) return edge.curve;
                        return std::make_shared<Line<3>>(edge.curve->point(0.0) + s * na, edge.curve->derivative(0.0));
                    };
                    const Vec3 direction = normalized(pb - pa);
                    addWall(wall(shifted(s0), shifted(s1), range,
                                         std::make_shared<Plane>(Frame3(pa, normalized(cross(direction, na)), direction))),item.edge);
                    continue;
                }
            }
            bool directPlaneWall = false;
            if (sheet.face(item.face).surface->type() == SurfaceType::Plane) {
                auto wallBasis = edge.curve;
                while (wallBasis->type() == CurveType::Trimmed || wallBasis->type() == CurveType::Transformed) {
                    cancellationPoint();
                    wallBasis = wallBasis->type() == CurveType::Trimmed
                        ? static_cast<const TrimmedCurve<3> &>(*wallBasis).basis()
                        : static_cast<const TransformedCurve &>(*wallBasis).basis();
                }
                // Other remains the explicitly unsupported legacy fit path.
                directPlaneWall = wallBasis->type() != CurveType::Other;
            }
            if (directPlaneWall) {
                // The oriented normal of a Plane is structurally constant.
                // Preserve the ORIGINAL curve, parameter and rational weights;
                // two sampled cubic fits can silently erase source detail.
                // Keep the existing offset caps and their sewing/history path.
                const Vec3 normal = faceNormalAt(sheet, item.face, edge.curve->point(range.lo));
                const auto shifted = [&](double s) -> CurvePtr<3> {
                    return s == 0.0 ? edge.curve
                        : transformCurve(edge.curve, Transform3::translation(s * normal));
                };
                const CurvePtr<3> base = shifted(s0), top = shifted(s1);
                addWall(wall(base, top, range,
                    std::make_shared<ExtrusionSurface>(base, normal)), item.edge);
                continue;
            }
            // I due fit adattivi visitano spesso gli stessi parametri. Conserva
            // le normali per tratto: la proiezione sulla superficie e' il costo
            // dominante e non dipende dal lato o dalla tolleranza del fit.
            std::map<double, Vec3> normalCache;
            const auto cachedNormal = [&](double t) -> const Vec3 & {
                const double parameter = std::clamp(t, from, to);
                auto found = normalCache.find(parameter);
                if (found == normalCache.end())
                    found = normalCache.emplace(parameter, faceNormalAt(sheet, item.face, edge.curve->point(parameter))).first;
                return found->second;
            };
            const auto at = [&](double s) {
                return [&, s](double t) {
                    const Vec3 p = edge.curve->point(t);
                    if (s == 0.0) return p;
                    return p + s * cachedNormal(t);
                };
            };
            std::vector<double> breaks = edge.curve->breakpoints(range);
            breaks.erase(std::remove_if(breaks.begin(), breaks.end(), [&](double t) { return !(t > range.lo && t < range.hi); }), breaks.end());
            // Entro 1e-9; se la normale ha micro-salti ai nodi della superficie
            // (raccordi G1 solo numericamente), entro la tolleranza delle
            // superfici a distanza.
            std::shared_ptr<BSplineCurve<3>> f0, f1;
            for (const double fit : {1e-9, accuracy}) {
                try {
                    f0 = fitCurve(at(s0), range, breaks, fit);
                    f1 = fitCurve(at(s1), range, breaks, fit);
                    wallAccuracy = std::max(wallAccuracy, fit);
                    break;
                } catch (const std::domain_error &failure) {
                    if (fit == accuracy || !(accuracy > 1e-9))
                        throw std::domain_error("spessore: parete lungo il bordo E" + std::to_string(item.edge.index) + " non approssimabile ("
                                                + failure.what() + ")");
                }
            }
            BSplineCurve<3> c0 = *f0, c1 = *f1;
            const auto ruled = detail::cubicRuledWallSurface(c0, c1);
            const CurvePtr<3> a = s0 == 0.0 ? edge.curve : CurvePtr<3>(std::make_shared<BSplineCurve<3>>(c0));
            const CurvePtr<3> b = s1 == 0.0 ? edge.curve : CurvePtr<3>(std::make_shared<BSplineCurve<3>>(c1));
            addWall(wall(a, b, range, ruled),item.edge);
        }
    }
    // Pieghe tra le facce o dentro una faccia (dove un bordo le attraversa):
    // le parti a distanza si scostano al piu' di spessore x angolo.
    result.sewTolerance = 10.0 * tolerance + 1.5 * std::max(std::fabs(s0), std::fabs(s1)) * crease + 2.0 * wallAccuracy;
    return result;
}

// Riusa le rotaie emesse dalle due pelli e i loro vertici topologici:
// un vertice della pelle a distanza puo' mediare più normali. Ricostruire
// le pareti dalla singola faccia produrrebbe altri estremi e altri fit.
std::optional<NormalWalls> wallsFromOffsetLayers(const Body &sheet, const std::vector<FreeEdge> &free,
        const Body &lower, const Body &upper, const BodyHistory &lowHistory, const BodyHistory &highHistory,
        double s0, double s1, double tolerance, bool recordHistory) {
    const auto mapped = [](const Body &layer, const BodyHistory &history, EdgeId source) -> EdgeId {
        const auto ids = history.descendants(EntityKind::Edge, 0, source.index);
        if (ids.size() != 1) return {};
        const EdgeId id{ids.front()};
        return layer.isLaminar(id) && layer.edgeStart(id) != layer.edgeEnd(id) ? id : EdgeId{};
    };
    const auto wallSpline = [](const Edge &edge) -> const BSplineCurve<3> * {
        const auto *curve = dynamic_cast<const BSplineCurve<3> *>(edge.curve.get());
        if (!curve || curve->degree() != 3 || curve->isRational()) return nullptr;
        return curve->domain().lo == edge.range.lo && curve->domain().hi == edge.range.hi
            && curve->multiplicity(edge.range.lo) == 4 && curve->multiplicity(edge.range.hi) == 4 ? curve : nullptr;
    };
    struct Pair { EdgeId low, high; };
    std::vector<Pair> pairs;
    for (const auto &source : free) {
        const EdgeId a = mapped(lower, lowHistory, source.edge), b = mapped(upper, highHistory, source.edge);
        if (!a.valid() || !b.valid()) return std::nullopt;
        const auto &low = lower.edge(a), &high = upper.edge(b);
        if (low.range.lo != high.range.lo || low.range.hi != high.range.hi
            || (s0 != 0.0 && !wallSpline(low)) || (s1 != 0.0 && !wallSpline(high)))
            return std::nullopt;
        pairs.push_back({a, b});
    }
    const auto spline = [&](const Edge &edge) {
        if (const auto *exact = wallSpline(edge)) return *exact;
        return *fitCurve([&](double t) { return edge.curve->point(t); }, edge.range, edge.curve->breakpoints(edge.range), 1e-9);
    };
    NormalWalls result;
    result.sewTolerance = 10.0 * tolerance;
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        cancellationPoint();
        const auto [a, b] = pairs[i];
        const Edge &low = lower.edge(a), &high = upper.edge(b);
        auto first = spline(low), second = spline(high);
        const auto support = detail::cubicRuledWallSurface(first, second);
        const std::array<Vec3, 4> corners{
            lower.vertex(lower.edgeStart(a)).point, lower.vertex(lower.edgeEnd(a)).point,
            upper.vertex(upper.edgeStart(b)).point, upper.vertex(upper.edgeEnd(b)).point};
        result.sheets.push_back(wall(low.curve, high.curve, low.range, support, &corners));
        if (recordHistory)
            result.histories.push_back(detail::generatedFaces(sheet, result.sheets.back(),
                {{0, EntityKind::Edge, free[i].edge.index, HistoryRelation::Generated}}));
    }
    return result;
}

// Lungo la normale: le due superfici a distanza s0 < s1 (0 = la superficie
// stessa) e le pareti rigate lungo la normale ai bordi liberi.
Body thickenAlongNormal(const Body &sheet, const std::vector<FreeEdge> &free, double s0, double s1, double tolerance, double offsetTolerance, BodyHistory *history) {
    std::vector<FaceId> faces = sheet.faces();
    // Facce unite da spigoli tangenti o quasi: lungo una piega le superfici a
    // distanza si staccano o si attraversano di spessore x angolo. Fino a 2
    // gradi (le pieghe di uno sweep lungo una spline solo C1) lo scarto si
    // assorbe nella cucitura; oltre, errore.
    double crease = 0.0;
    std::optional<detail::PhaseTimer> creaseTimer;
    creaseTimer.emplace("spessore: pieghe tra le facce");
    for (EdgeId e : sheet.edges()) {
        if (sheet.isLaminar(e)) continue;
        const Edge &edge = sheet.edge(e);
        const FaceId a = sheet.finFace(edge.forward), b = sheet.finFace(edge.backward);
        double angle = 0.0;
        for (int k = 1; k <= 3; ++k) {
            const Vec3 p = edge.curve->point(edge.range.lo + edge.range.length() * k / 4.0);
            angle = std::max(angle, std::asin(std::min(1.0, norm(cross(faceNormalAt(sheet, a, p), faceNormalAt(sheet, b, p))))));
        }
        if (angle > 2.0 * M_PI / 180.0) {
            if (auto body = detail::tryThickenOpenSheet(sheet, s0, s1, tolerance, history))
                return std::move(*body);
            throw ThickenCreaseError("spessore lungo la normale: le facce formano uno spigolo vivo (E" + std::to_string(e.index)
                                     + "); usa lo spessore lungo una direzione o separa le facce", edge.curve, edge.range);
        }
        crease = std::max(crease, angle);
    }
    creaseTimer.reset();
    bool contracted = false;
    bool trimmed = false;
    std::map<double, detail::PlanarBlendCollapse> collapseCandidates;
    std::map<double, detail::PlanarBlendTrim> trimCandidates;
    const auto side = [&](double s, double accuracy, BodyHistory &emitted) -> Body {
        if (s == 0.0) {emitted=detail::indexHistory(sheet,sheet,HistoryRelation::Same);return sheet;}
        const detail::PhaseTimer timer("spessore: una superficie a distanza");
        constexpr double joinAngle = 2.0 * kPi / 180.0;
        std::optional<OffsetResult> offset;
        try {
            offset = offsetFaces(sheet, faces, s, accuracy, false, joinAngle);
        } catch (const OffsetCurvatureError &) {
            try {
                auto candidate = collapseCandidates.find(s);
                if (candidate == collapseCandidates.end())
                    candidate = collapseCandidates.emplace(s, detail::findPlanarBlendCollapse(sheet, s)).first;
                const auto &layer = candidate->second;
                if (!layer.rails.empty())
                    offset = detail::offsetWithCollapsedRails(sheet, layer.faces, s, accuracy, joinAngle, layer.rails);
                else {
                    auto trim = trimCandidates.find(s);
                    if (trim == trimCandidates.end())
                        trim = trimCandidates.emplace(s, detail::findPlanarBlendTrim(sheet, s)).first;
                    if (trim->second.support.valid()) {
                        offset = detail::offsetWithPlanarBlendTrim(sheet, trim->second, s, accuracy, tolerance, joinAngle);
                        trimmed = true;
                    }
                }
            } catch (const std::domain_error &) {
                // Mantieni la diagnosi di curvatura se gli appoggi non si chiudono.
            }
            if (!offset) throw;
            contracted = true;
        }
        emitted = std::move(offset->history);
        return std::move(offset->body);
    };
    // Il salto dei nodi solo G1 per lo spessore cresce con lo spessore: prima
    // tolleranze proporzionali (5e-5 e 2e-5 per mm), poi via via piu' strette.
    const double scale = std::max(1.0, std::max(std::fabs(s0), std::fabs(s1)));
    const std::vector<double> accuracies = offsetTolerance > 0.0 ? std::vector<double>{offsetTolerance}
                                                                 : std::vector<double>{5e-5 * scale, 2e-5 * scale, 1e-5, 1e-6, 1e-7};
    std::exception_ptr trimSewFailure;
    for (std::size_t k = 0; k < accuracies.size(); ++k) {
        contracted = false;
        trimmed = false;
        Body lower, upper;
        BodyHistory lowerHistory, upperHistory;
        const double accuracy = accuracies[k];
        try {
            lower = side(s0, accuracy, lowerHistory);
            upper = side(s1, accuracy, upperHistory);
        } catch (const std::domain_error &) {
            if (k + 1 != accuracies.size()) continue;
            if (trimSewFailure) std::rethrow_exception(trimSewFailure);
            throw;
        }
        const auto close = [&](const NormalWalls &walls) {
            // La pelle superiore ha gia' la normale uscente.
            std::vector<const Body *> sheets{&upper, &lower};
            for (const Body &wall : walls.sheets) sheets.push_back(&wall);
            std::vector<const BodyHistory *> sources{&upperHistory, &lowerHistory};
            for (const auto &wall : walls.histories) sources.push_back(&wall);
            BodyHistory sewnHistory;
            Body result = sewSolid(sheets, walls.sewTolerance, "la superficie ispessita lungo la normale", sources,
                                   history ? &sewnHistory : nullptr, s1 - s0);
            if (contracted && (result.shells().size() != sheet.shells().size() || !checkBody(result, {true, true}).empty()))
                throw std::domain_error("spessore: la contrazione del raccordo non forma un solido valido");
            if (history) *history = std::move(sewnHistory);
            return result;
        };
        if (!contracted) {
            try {
                if (const auto walls = wallsFromOffsetLayers(sheet, free, lower, upper, lowerHistory, upperHistory,
                                                            s0, s1, tolerance, history != nullptr))
                    return close(*walls);
            } catch (const std::domain_error &) {
                // Il percorso storico resta disponibile per fit e raccordi non supportati.
            }
        }
        const auto walls = normalWalls(sheet, free, s0, s1, tolerance, accuracy, crease, history != nullptr);
        try {
            return close(walls);
        } catch (const std::domain_error &) {
            if (!trimmed || k + 1 == accuracies.size()) throw;
            trimSewFailure = std::current_exception();
        }
    }
    throw std::logic_error("spessore: nessuna precisione disponibile");
}

// Lungo una direzione w: la superficie traslata di s0 w e di s1 w e le pareti
// estruse lungo w dai bordi liberi.
Body thickenAlongDirection(const Body &sheet, const std::vector<FreeEdge> &free, const Vec3 &w, double s0, double s1, double tolerance, BodyHistory *history) {
    // Ogni retta parallela a w incontra la superficie una volta: n . w lontano
    // da zero e sempre dello stesso segno.
    double lo = 1e300, hi = -1e300;
    for (const auto &[face, point] : facePoints(sheet, sheet.faces(), 12)) {
        const double c = dot(faceNormalAt(sheet, face, point), w);
        lo = std::min(lo, c), hi = std::max(hi, c);
    }
    if (lo < 1e-3 && hi > -1e-3)
        throw std::domain_error(lo * hi < 0.0 ? "spessore lungo la direzione: la superficie si ripiega rispetto alla direzione (la normale cambia verso)"
                                              : "spessore lungo la direzione: la superficie e' quasi parallela alla direzione in qualche punto");
    const auto moved = [&](double s) -> Body { return s == 0.0 ? sheet : transformBody(sheet, Transform3::translation(s * w)); };
    const Body lower = moved(s0), upper = moved(s1);
    BodyHistory lowerHistory,upperHistory;
    if(history){lowerHistory=detail::indexHistory(sheet,lower,s0==0?HistoryRelation::Same:HistoryRelation::Modified);upperHistory=detail::indexHistory(sheet,upper,s1==0?HistoryRelation::Same:HistoryRelation::Modified);}
    std::vector<Body> walls;
    std::vector<BodyHistory> wallHistories;
    const auto addWall=[&](Body piece,EdgeId edge) {
        if(history)wallHistories.push_back(detail::generatedFaces(sheet,piece,{{0,EntityKind::Edge,edge.index,HistoryRelation::Generated}}));
        walls.push_back(std::move(piece));
    };
    for (const FreeEdge &item : free) {
        const Edge &edge = sheet.edge(item.edge);
        const auto shifted = [&](double s) -> CurvePtr<3> { return s == 0.0 ? edge.curve : transformCurve(edge.curve, Transform3::translation(s * w)); };
        const CurvePtr<3> base = shifted(s0), top = shifted(s1);
        for (const Interval &range : edgeRanges(edge, tolerance)) {
            SurfacePtr surface;
            if (edge.curve->type() == CurveType::Line) {
                const Vec3 pa = edge.curve->point(range.lo), pb = edge.curve->point(range.hi);
                const Vec3 direction = normalized(pb - pa);
                surface = std::make_shared<Plane>(Frame3(base->point(range.lo), normalized(cross(direction, w)), direction));
            } else {
                surface = std::make_shared<ExtrusionSurface>(base, w);
            }
            addWall(wall(base, top, range, surface),item.edge);
        }
    }
    std::vector<const Body *> sheets{&lower, &upper};
    for (const Body &w2 : walls) sheets.push_back(&w2);
    std::vector<const BodyHistory *> sources{&lowerHistory,&upperHistory};for(const auto &h:wallHistories)sources.push_back(&h);
    return sewSolid(sheets,10.0*tolerance,"la superficie ispessita lungo la direzione",sources,history);
}

}

Body thickenSheet(const Body &body, const std::vector<FaceId> &faces, const ThickenOptions &options, BodyHistory *history) {
    if(history)*history={};
    const detail::PhaseTimer total("spessore: totale");
    if (!(options.thickness > 0.0) || !std::isfinite(options.thickness)) throw std::domain_error("spessore: il valore deve essere positivo");
    std::vector<FaceId> chosen = faces.empty() ? body.faces() : faces;
    if (chosen.empty()) throw std::domain_error("spessore: nessuna faccia");
    // Tutta una lamina: il body com'e' (rimontarne le facce ricalcolerebbe le
    // SP-curve, che sugli edge tolleranti dei file possono non tornare).
    BodyHistory extracted,stage;
    const bool entire=body.isSheet() && chosen.size()==body.faces().size();
    Body sheet=entire?body:facesAsSheet(body,chosen,history?&extracted:nullptr);
    if(history&&entire)extracted=detail::indexHistory(body,sheet,HistoryRelation::Same);
    computePCurves(sheet);
    std::vector<FreeEdge> free;
    for (EdgeId e : sheet.edges())
        if (sheet.isLaminar(e)) {
            const Edge &edge = sheet.edge(e);
            free.push_back({e, sheet.finFace(edge.forward.valid() ? edge.forward : edge.backward)});
        }
    if (free.empty()) throw std::domain_error("spessore: la superficie e' chiusa (nessun bordo libero); usa il guscio o l'offset");
    const double t = options.thickness;
    double s0 = 0.0, s1 = t;
    if (options.side == ThickenSide::Backward) s0 = -t, s1 = 0.0;
    else if (options.side == ThickenSide::Both) s0 = -0.5 * t, s1 = 0.5 * t;
    if (options.useDirection) {
        if (!(norm(options.direction) > 0.0)) throw std::domain_error("spessore: direzione nulla");
        Body result=thickenAlongDirection(sheet,free,normalized(options.direction),s0,s1,options.tolerance,history?&stage:nullptr);
        if(history)*history=BodyHistory::compose(extracted,stage,0);
        return result;
    }
    Body result=thickenAlongNormal(sheet,free,s0,s1,options.tolerance,options.offsetTolerance,history?&stage:nullptr);
    if(history)*history=BodyHistory::compose(extracted,stage,0);
    return result;
}

}

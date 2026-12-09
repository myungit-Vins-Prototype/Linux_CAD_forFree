#include "cad_draft_analysis.h"
#include "cad_draft_palette.h"

#include "fk_classify.h"
#include "fk_precision.h"
#include "fk_surface_algo.h"
#include "fk_tessellate.h"
#include <algorithm>
#include <limits>
#include <optional>
#include <unordered_set>

namespace ForgeCad {
using namespace Kernel;

namespace {

enum DraftCategory { Positive, Negative, Neutral, Insufficient, Undercut, Unknown };
enum class Access { Clear, Blocked, Unknown };

class DraftAccess {
public:
    explicit DraftAccess(const Body &body) : body_(body), tolerance_(linearResolution()), index_(body),
        classifiers_(index_.faces.size()) {}

    const Box &bounds() const { return index_.bounds; }

    Access along(const Vec3 &point, const Vec3 &direction) {
        const double start = 8 * tolerance_;
        bool unresolved = false;
        for (std::size_t i = 0; i < index_.faces.size(); ++i) {
            const auto &[id, box] = index_.faces[i];
            Interval span;
            if (!clipLineToBox(point, direction, box.padded(tolerance_), span) || span.hi <= start) continue;
            try {
                const auto &face = body_.face(id);
                if (!face.surface) {
                    unresolved = true;
                    continue;
                }
                bool grazing = false;
                for (double t : intersectLineSurface(point, direction, *face.surface, grazing, tolerance_)) {
                    if (t <= start || !span.contains(t, tolerance_)) continue;
                    const Vec3 hit = point + t * direction;
                    if (!classifiers_[i]) classifiers_[i].emplace(body_, id, tolerance_);
                    // Un contatto sul contorno (p.es. il bordo di una parete parallela)
                    // non costituisce da solo un attraversamento del materiale.
                    if (classifiers_[i]->classify(hit) != PointLocation::Inside) continue;
                    if (grazing) {
                        const auto uv = projectPoint(*face.surface, hit);
                        if (std::abs(dot(face.surface->normal(uv.u, uv.v), direction)) <= angularResolution()) continue;
                    }
                    return Access::Blocked;
                }
            } catch (const std::domain_error &) {
                unresolved = true;
            } catch (const std::runtime_error &) {
                unresolved = true;
            }
        }
        return unresolved ? Access::Unknown : Access::Clear;
    }

private:
    const Body &body_;
    const double tolerance_;
    const RayFaceIndex index_;
    std::vector<std::optional<FaceClassifier>> classifiers_;
};

Access moldAccess(DraftAccess &access, const Vec3 &point, const Vec3 &direction, double dotNormal) {
    // Con normale inclinata, il verso opposto parte verso l'interno del solido.
    // Una parete esattamente tangente può invece essere accessibile da entrambi.
    if (std::abs(dotNormal) > angularResolution())
        return access.along(point, dotNormal > 0 ? direction : -direction);
    const auto positive = access.along(point, direction);
    if (positive == Access::Clear) return positive;
    const auto negative = access.along(point, -direction);
    if (negative == Access::Clear || positive == Access::Blocked) return negative;
    return Access::Unknown;
}

struct FaceDraft {
    std::array<qsizetype, 6> counts{};
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
};

DraftCategory sampleDraft(const Face &face, const Vec2 &uv, const Vec3 &direction,
                          bool solid, DraftAccess &access, const DraftAnalysisOptions &options, FaceDraft &stats) {
    if (!face.surface) return Unknown;
    Vec3 point, normal;
    try {
        Vec3 derivatives[4];
        face.surface->evaluate(uv.x(), uv.y(), 1, derivatives);
        point = derivatives[0];
        const Vec3 crossNormal = cross(derivatives[2], derivatives[1]);
        normal = normalized(face.sense ? crossNormal : -crossNormal);
    } catch (const std::domain_error &) {
        return Unknown;
    } catch (const std::runtime_error &) {
        return Unknown;
    }
    if (!isFinite(point)) return Unknown;
    const double alignment = std::clamp(dot(normal, direction), -1.0, 1.0);
    const double angle = std::asin(alignment) * (180.0 / kPi);
    stats.minimum = std::min(stats.minimum, angle);
    stats.maximum = std::max(stats.maximum, angle);
    if (solid) {
        const Access visibility = moldAccess(access, point, direction, alignment);
        if (visibility == Access::Blocked) return Undercut;
        if (visibility == Access::Unknown) return Unknown;
    }
    if (std::abs(angle) <= options.neutralTolerance) return Neutral;
    if (std::abs(angle) < options.minimumAngle) return Insufficient;
    return angle > 0 ? Positive : Negative;
}

}

const std::array<DraftLegendEntry, 6> &draftAnalysisLegend() {
    const auto color = [](const std::array<float, 3> &rgb) { return QVector4D(rgb[0], rgb[1], rgb[2], 1); };
    static const std::array<DraftLegendEntry, 6> legend{{
        {QStringLiteral("Sformo positivo"), color(DraftColors::positive)},
        {QStringLiteral("Sformo negativo"), color(DraftColors::negative)},
        {QStringLiteral("Zona neutra"), color(DraftColors::neutral)},
        {QStringLiteral("Sformo insufficiente"), color(DraftColors::insufficient)},
        {QStringLiteral("Possibile sottosquadro"), color(DraftColors::undercut)},
        {QStringLiteral("Non valutato"), color(DraftColors::unknown)},
    }};
    return legend;
}

ShapeAnalysis analyzeDraft(const ExtrusionObject &object, const DraftAnalysisOptions &options) {
    ShapeAnalysis result;
    if (!object.forgeBody) {
        result.report << QStringLiteral("Seleziona un corpo o una superficie.");
        return result;
    }
    if (!std::isfinite(options.minimumAngle) || !std::isfinite(options.neutralTolerance)
        || options.neutralTolerance < 0 || options.minimumAngle < options.neutralTolerance || options.minimumAngle > 90)
        throw std::invalid_argument("Le soglie devono rispettare 0° ≤ neutralità ≤ sformo minimo ≤ 90°.");
    if (!isFinite(options.direction) || !(squaredNorm(options.direction) > 0))
        throw std::invalid_argument("Imposta una direzione di estrazione diversa da zero.");
    const Vec3 direction = normalized(options.direction);
    const Body &body = *object.forgeBody;
    DraftAccess access(body);
    const auto &bounds = access.bounds();
    TessellationOptions sampling;
    sampling.threads = 1;
    if (!bounds.isEmpty()) {
        const double diagonal = bounds.diagonal();
        if (diagonal > 0) {
            sampling.deflection = diagonal * 0.001;
            sampling.maxEdgeLength = diagonal / 20;
        }
    }
    const auto mesh = tessellate(body, sampling);
    const auto &legend = draftAnalysisLegend();
    std::unordered_set<int> plotted;
    FaceDraft total;
    QStringList faces;
    bool hasOpenFaces = false;
    for (const auto &patch : mesh.faces) {
        if (patch.triangles.empty()) continue;
        plotted.insert(patch.face.index);
        const Face &face = body.face(patch.face);
        const bool solid = body.region(body.shell(face.shell).region).solid;
        hasOpenFaces |= !solid;
        FaceDraft stats;
        for (const auto &tri : patch.triangles) {
            const Vec2 uv = (patch.parameters[tri[0]] + patch.parameters[tri[1]] + patch.parameters[tri[2]]) / 3.0;
            const auto category = sampleDraft(face, uv, direction, solid, access, options, stats);
            ++stats.counts[category];
            for (int vertex : tri) {
                const auto &p = patch.points[vertex];
                result.triangles.append({QVector3D(float(p.x()), float(p.y()), float(p.z())), legend[category].color});
            }
        }
        total.minimum = std::min(total.minimum, stats.minimum);
        total.maximum = std::max(total.maximum, stats.maximum);
        for (std::size_t i = 0; i < total.counts.size(); ++i) total.counts[i] += stats.counts[i];
        const QString range = std::isfinite(stats.minimum)
            ? QStringLiteral("da %1° a %2°").arg(stats.minimum, 0, 'f', 2).arg(stats.maximum, 0, 'f', 2)
            : QStringLiteral("nessun angolo valutato");
        QString line = QStringLiteral("F%1   %2").arg(patch.face.index).arg(range);
        if (stats.counts[Undercut]) line += QStringLiteral("   ·   Sottosquadri: %1").arg(stats.counts[Undercut]);
        if (stats.counts[Unknown]) line += QStringLiteral("   ·   Non valutati: %1").arg(stats.counts[Unknown]);
        faces << line;
    }
    // Conserva in grigio le facce presenti nella vista se la tessellazione di analisi le ha omesse.
    const auto &display = object.display;
    for (qsizetype i = 0; i + 2 < display.vertices.size(); i += 3) {
        if (plotted.count(display.triangleFaces.value(i / 3, -1))) continue;
        for (int vertex = 0; vertex < 3; ++vertex)
            result.triangles.append({display.vertices[i + vertex], legend[Unknown].color});
    }
    if (std::isfinite(total.minimum))
        result.report << QStringLiteral("Angoli campionati da %1° a %2°").arg(total.minimum, 0, 'f', 2).arg(total.maximum, 0, 'f', 2);
    else
        result.report << QStringLiteral("Nessun angolo valutabile per questo corpo.");
    result.report << QStringLiteral("Campioni per esito");
    for (std::size_t i = 0; i < legend.size(); ++i)
        result.report << QStringLiteral("%1   %2").arg(legend[i].label).arg(total.counts[i]);
    if (hasOpenFaces) result.report << QStringLiteral("Sulle superfici aperte si valutano gli angoli.");
    const auto missingFaces = body.faces().size() - plotted.size();
    if (missingFaces)
        result.report << QStringLiteral("Facce prive di campioni: %1").arg(missingFaces);
    if (!faces.isEmpty()) result.report << QString() << QStringLiteral("Intervalli per faccia") << faces;
    return result;
}

}

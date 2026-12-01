#include "cad_spatial_sketch.h"
#include "cad_datum.h"
#include "fk_bspline.h"
#include "fk_precision.h"

#include <cmath>

namespace ForgeCad {
using namespace Kernel;

bool spatialBridgeUsesCurve(const SpatialBridgeEnd &end) {
    if (end.localCurve > 0) return end.localNode < 0;
    return end.source.kind == 4 || end.source.kind == 7 || end.source.kind == 9;
}

bool validSpatialBridgeEnd(const SpatialBridgeEnd &end) {
    const int kind = end.source.kind;
    const bool point = kind == 0 || kind == 3 || kind == 6 || kind == 10;
    return end.localCurve >= 0 && end.localNode >= -1
        && (end.localCurve > 0 ? kind == -1 : end.localNode == -1 && (point || spatialBridgeUsesCurve(end)))
        && end.piece >= 0 && end.position >= 0. && end.position <= 1.
        && end.influence >= .005 && end.influence <= 4.
        && (!end.curvature || end.tangent) && (!end.tangent || spatialBridgeUsesCurve(end))
        && isFinite(Vec3(end.source.point.x, end.source.point.y, end.source.point.z));
}

bool spatialBridgePath(const SpatialBridgeEnd &end, int owner, const QVector<SketchObject> &sketches,
                       const QVector<ExtrusionObject> &bodies, const SpatialBridgeSources &local,
                       std::vector<PathSegment> &path, QString *error) {
    if (end.localCurve > 0) {
        const auto source = local.constFind(end.localCurve);
        if (source == local.cend() || !source->curve) {
            if (error) *error = QStringLiteral("La curva locale del ponte non è disponibile.");
            return false;
        }
        path = {{source->curve, source->curve->domain()}};
    } else if (!geometryRefPath(end.source, owner, sketches, bodies, path, error)) {
        return false;
    }
    if (path.size() == 1) {
        const auto piece = path.front();
        const auto *polyline = dynamic_cast<const BSplineCurve<3> *>(piece.curve.get());
        if (polyline && polyline->degree() == 1 && polyline->poleCount() > 2) {
            const auto cuts = polyline->breakpoints(piece.range);
            path.clear();
            for (std::size_t i = 1; i < cuts.size(); ++i)
                path.push_back({piece.curve, {cuts[i - 1], cuts[i]}});
        }
    }
    return !path.empty();
}

bool spatialBridgeJet(const SpatialBridgeEnd &end, int owner, const QVector<SketchObject> &sketches,
                      const QVector<ExtrusionObject> &bodies, const SpatialBridgeSources &local,
                      std::array<Vec3, 3> &jet, QString *error) {
    const auto fail = [&](const QString &reason) {
        if (error) *error = reason;
        return false;
    };
    jet = {};
    if (!validSpatialBridgeEnd(end))
        return fail(QStringLiteral("Riferimento o continuità del ponte non validi."));
    if (owner < 0) owner = bodies.size();
    try {
        if (spatialBridgeUsesCurve(end)) {
            std::vector<PathSegment> path;
            if (!spatialBridgePath(end, owner, sketches, bodies, local, path, error)) return false;
            if (std::size_t(end.piece) >= path.size())
                return fail(QStringLiteral("Il tratto scelto per il ponte non esiste più."));
            const auto &piece = path[end.piece];
            const double t = end.position == 1. ? piece.range.hi :
                std::fma(end.position, piece.range.length(), piece.range.lo);
            const int order = end.curvature ? 2 : end.tangent ? 1 : 0;
            if (t == piece.range.hi) piece.curve->evaluateLeft(t, order, jet.data());
            else piece.curve->evaluate(t, order, jet.data());
        } else if (end.localCurve > 0) {
            const auto source = local.constFind(end.localCurve);
            if (source == local.cend() || end.localNode >= source->nodes.size())
                return fail(QStringLiteral("Il nodo locale del ponte non esiste più."));
            const auto &p = source->nodes[end.localNode];
            jet[0] = Vec3(p.x, p.y, p.z);
        } else {
            ResolvedRef resolved;
            if (!resolveGeometryRef(end.source, owner, sketches, bodies, resolved, error)) return false;
            if (!resolved.hasPoint) return fail(QStringLiteral("Il riferimento del ponte non è un punto."));
            jet[0] = resolved.point;
        }
    } catch (const std::exception &exception) {
        return fail(QString::fromUtf8(exception.what()));
    }
    if (!isFinite(jet[0]) || !isFinite(jet[1]) || !isFinite(jet[2]))
        return fail(QStringLiteral("Il riferimento del ponte produce valori non finiti."));
    if (end.tangent && (!(norm(jet[1]) > 0.) || !std::isfinite(norm(jet[1]))))
        return fail(QStringLiteral("La tangente del riferimento è indefinita nel punto scelto."));
    return true;
}

ForgeCurve buildSpatialBridge(const SpatialBridge &bridge, int owner, const QVector<SketchObject> &sketches,
                              const QVector<ExtrusionObject> &bodies, const SpatialBridgeSources &local,
                              QString *error, std::array<SpatialBridgeHandle, 2> *handles) {
    if (error) error->clear();
    std::array<std::array<Vec3, 3>, 2> jets;
    for (int i = 0; i < 2; ++i) {
        QString reason;
        if (!spatialBridgeJet(bridge[i], owner, sketches, bodies, local, jets[i], &reason)) {
            if (error) *error = QStringLiteral("%1 del ponte · %2").arg(i == 0 ? QStringLiteral("Inizio") : QStringLiteral("Fine"), reason);
            return {};
        }
    }
    const Vec3 chord = jets[1][0] - jets[0][0];
    const double length = norm(chord);
    if (!(length > linearResolution()) || !std::isfinite(length)) {
        if (error) *error = QStringLiteral("Scegli due estremi distinti per il ponte.");
        return {};
    }
    std::vector<Vec3> poles(6);
    for (int i = 0; i < 2; ++i) {
        const auto &end = bridge[i];
        const auto &jet = jets[i];
        const double scale = end.tangent ? (5. * length * end.influence) / norm(jet[1]) : 0.;
        const Vec3 first = end.tangent ? (end.reverse ? -scale : scale) * jet[1]
                                      : (5. * end.influence) * chord;
        // Stessa riparametrizzazione affine per il primo e il secondo jet.
        const Vec3 second = end.curvature ? scale * (scale * jet[2]) : Vec3();
        const int base = i == 0 ? 0 : 5, step = i == 0 ? 1 : -1;
        poles[base] = jet[0];
        poles[base + step] = jet[0] + (step / 5.) * first;
        poles[base + 2 * step] = jet[0] + (2. * step / 5.) * first + second / 20.;
    }
    for (const Vec3 &pole : poles) if (!isFinite(pole)) {
        if (error) *error = QStringLiteral("Le maniglie del ponte producono poli non finiti.");
        return {};
    }
    if (handles) *handles = {{{poles[0], poles[1]}, {poles[5], poles[4]}}};
    return std::make_shared<BSplineCurve<3>>(5, std::vector<double>{0,0,0,0,0,0,1,1,1,1,1,1},
                                             std::move(poles));
}

QVector<ForgeCurve> buildSpatialSketch(const SpatialSketchParameters &sketch, QString *error, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies, SpatialBridgeSources *sources) {
    if (error) error->clear();
    if (sources) sources->clear();
    const auto fail = [&](const QString &message) {
        if (error) *error = message;
        return QVector<ForgeCurve>{};
    };
    if (sketch.entities.isEmpty()) return fail(QStringLiteral("Disegna almeno una curva 3D."));
    QVector<ForgeCurve> curves;
    SpatialBridgeSources local;
    try {
        for (const auto &entity : sketch.entities) {
            if (entity.id <= 0 || entity.id >= sketch.nextId || local.contains(entity.id))
                return fail(QStringLiteral("Identità delle entità 3D non valida."));
            if (entity.bridge) {
                QString reason;
                const auto curve = buildSpatialBridge(*entity.bridge, owner, sketches, bodies, local, &reason);
                if (!curve) return fail(reason);
                QVector<SpatialPoint> nodes;
                for (double t : {0., 1.}) {
                    const Vec3 p = curve->point(t);
                    nodes.append({p.x(), p.y(), p.z()});
                }
                local.insert(entity.id, {curve, nodes});
                curves.append(curve);
                continue;
            }
            if (entity.points.size() < 2 || (entity.closed && entity.points.size() < 3))
                return fail(QStringLiteral("Servono almeno due punti, oppure tre per chiudere una curva."));
            std::vector<Vec3> points;
            for (const auto &p : entity.points) {
                const Vec3 q(p.x, p.y, p.z);
                if (!isFinite(q)) return fail(QStringLiteral("Le coordinate XYZ devono essere finite."));
                if (!points.empty() && distance(points.back(), q) < 1e-9)
                    return fail(QStringLiteral("Due punti consecutivi dello schizzo 3D coincidono."));
                points.push_back(q);
            }
            if (entity.closed) {
                if (distance(points.front(), points.back()) < 1e-9)
                    return fail(QStringLiteral("Per chiudere la curva usa Chiusa, senza ripetere il primo punto."));
                points.push_back(points.front());
            }
            ForgeCurve curve;
            const int count = int(points.size());
            if (count == 2) {
                curve = std::make_shared<TrimmedCurve<3>>(std::make_shared<Line<3>>(points[0], points[1] - points[0]),
                                                          0., distance(points[0], points[1]));
            } else if (!entity.spline) {
                std::vector<double> knots{0.};
                for (int i = 0; i < count; ++i) knots.push_back(i);
                knots.push_back(count - 1);
                curve = std::make_shared<BSplineCurve<3>>(1, std::move(knots), std::move(points));
            } else {
                // Hermite cubica interpolante a tratti, con tangenti condivise.
                std::vector<Vec3> tangents(count);
                for (int i = 0; i < count; ++i) {
                    if (entity.closed && (i == 0 || i == count - 1)) tangents[i] = (points[1] - points[count - 2]) / 2.;
                    else if (i == 0) tangents[i] = points[1] - points[0];
                    else if (i == count - 1) tangents[i] = points[i] - points[i - 1];
                    else tangents[i] = (points[i + 1] - points[i - 1]) / 2.;
                }
                std::vector<double> knots;
                std::vector<Vec3> poles;
                for (int i = 0; i < count; ++i) {
                    if (i > 0) poles.push_back(points[i] - tangents[i] / 3.);
                    poles.push_back(points[i]);
                    if (i < count - 1) poles.push_back(points[i] + tangents[i] / 3.);
                    for (int k = 0; k < (i == 0 || i == count - 1 ? 4 : 3); ++k) knots.push_back(i);
                }
                curve = std::make_shared<BSplineCurve<3>>(3, std::move(knots), std::move(poles));
            }
            local.insert(entity.id, {curve, entity.points});
            curves.append(curve);
        }
    } catch (const std::exception &exception) {
        return fail(QString::fromUtf8(exception.what()));
    }
    if (sources) *sources = std::move(local);
    return curves;
}
}

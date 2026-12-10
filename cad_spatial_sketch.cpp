#include "cad_spatial_sketch.h"
#include "cad_datum.h"
#include "cad_sketch_edit.h"
#include "fk_bspline.h"
#include "fk_precision.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ForgeCad {
using namespace Kernel;

namespace {

double bridgeParameter(Interval range, double fraction) {
    return fraction == 1. ? range.hi : std::fma(fraction, range.length(), range.lo);
}

double bridgeFraction(Interval range, double parameter) {
    if (parameter == range.hi) return 1.;
    return (parameter - range.lo) / range.length();
}

std::vector<double> bridgePolylineCuts(const PathSegment &piece, Interval range) {
    const auto *curve = dynamic_cast<const BSplineCurve<3> *>(piece.curve.get());
    return curve && curve->degree() == 1 && curve->poleCount() > 2 ? curve->breakpoints(range) : std::vector<double>{};
}

void splitBridgePolyline(std::vector<PathSegment> &path) {
    if (path.size() != 1) return;
    const auto piece = path.front();
    const auto cuts = bridgePolylineCuts(piece, piece.range);
    if (cuts.size() < 3) return;
    path.clear();
    for (std::size_t i = 1; i < cuts.size(); ++i)
        path.push_back({piece.curve, {cuts[i - 1], cuts[i]}});
}

// In una catena composta una polilinea è un solo tratto del percorso.
// Per la mappa di Spezza il parametro si esprime invece nella campata nativa.
SpatialBridgeEnd nativeBridgeEnd(const SpatialBridgeEnd &end, const PathSegment &piece, const SketchPathSource &source) {
    auto local = end;
    local.source.element = source.entity;
    local.piece = source.part;
    local.position = source.reversed ? 1. - end.position : end.position;
    const auto cuts = bridgePolylineCuts(piece, source.range);
    if (cuts.size() < 2) return local;

    const double t = bridgeParameter(piece.range, end.position);
    const auto bound = t == piece.range.hi ? std::lower_bound(cuts.begin(), cuts.end(), t)
                                         : std::upper_bound(cuts.begin(), cuts.end(), t);
    const int count = int(cuts.size()) - 1;
    const int cell = std::clamp(int(bound - cuts.begin()) - 1, 0, count - 1);
    local.piece = source.reversed ? count - 1 - cell : cell;
    const double fraction = bridgeFraction({cuts[cell], cuts[cell + 1]}, t);
    local.position = source.reversed ? 1. - fraction : fraction;
    return local;
}

// A un nodo interno la valutazione predefinita è dal lato crescente.
// Quando questo lato cambia, una derivata richiesta può non essere continua.
bool bridgeSideMatters(const PathSegment &piece, double t, bool curvature) {
    const Curve<3> *basis = piece.curve.get();
    while (const auto *trimmed = dynamic_cast<const TrimmedCurve<3> *>(basis))
        basis = trimmed->basis().get();
    const auto *curve = dynamic_cast<const BSplineCurve<3> *>(basis);
    if (!curve) return false;
    const auto knots = std::equal_range(curve->knots().begin(), curve->knots().end(), t);
    return knots.first != knots.second && knots.second - knots.first > curve->degree() - (curvature ? 2 : 1);
}

}

SpatialBridgeSketchPath spatialBridgeSketchPath(const SketchObject &sketch) {
    SpatialBridgeSketchPath path;
    if (sketchPath(sketch, path.pieces, nullptr, &path.sources) && path.pieces.size() == 1) {
        const auto source = path.sources.front();
        splitBridgePolyline(path.pieces);
        path.sources.resize(path.pieces.size(), source);
    }
    return path;
}

void remapWholeSketchBridgeEnd(SpatialBridgeEnd &end, const SpatialBridgeSketchPath &before,
                             const SpatialBridgeSketchPath &after, const QVector<int> &segmentMap,
                             const QVector<int> &curveMap, const SketchPointRemap &points) {
    if (end.piece < 0 || std::size_t(end.piece) >= before.pieces.size()) {
        end.piece = std::numeric_limits<int>::max();
        return;
    }
    const auto &oldSource = before.sources[end.piece];
    const auto &oldPiece = before.pieces[end.piece];
    const double oldParameter = bridgeParameter(oldPiece.range, end.position);
    const bool nativeLeft = (oldParameter == oldPiece.range.hi) != oldSource.reversed;
    auto local = nativeBridgeEnd(end, oldPiece, oldSource);
    auto &entity = local.source.element;
    const bool edited = points.remapBridgeEnd(local, nativeLeft);
    if (!edited) {
        const auto &map = entity.kind == 0 ? segmentMap : curveMap;
        if (!map.isEmpty()) entity.element = map.value(entity.element, -1);
    }
    bool useDirect = false;
    if (entity.element >= 0) {
        for (std::size_t i = 0; i < after.sources.size(); ++i) {
            const auto &source = after.sources[i];
            if (source.entity != entity) continue;
            const auto &piece = after.pieces[i];
            auto range = source.range;
            const auto cuts = bridgePolylineCuts(piece, range);
            if (cuts.size() >= 2) {
                const int count = int(cuts.size()) - 1;
                if (source.part != 0 || local.piece < 0 || local.piece >= count) continue;
                const int cell = source.reversed ? count - 1 - local.piece : local.piece;
                range = {cuts[cell], cuts[cell + 1]};
                if (piece.range.lo > range.lo || piece.range.hi < range.hi) continue;
            } else if (source.part != local.piece) continue;

            const double oriented = source.reversed ? 1. - local.position : local.position;
            const double t = bridgeParameter(range, oriented);
            const bool localLeft = local.position == 1. || (local.position > 0. && nativeLeft);
            const bool newLeft = (t == piece.range.hi) != source.reversed;
            if (end.tangent && newLeft != localLeft && t > source.range.lo && t < source.range.hi &&
                bridgeSideMatters(piece, t, end.curvature)) {
                // Il riferimento diretto può ancora valutarne la campata.
                useDirect |= localLeft == (local.position == 1.);
                continue;
            }
            end.piece = int(i);
            if (edited || oldSource.reversed != source.reversed ||
                oldPiece.range.lo != piece.range.lo || oldPiece.range.hi != piece.range.hi)
                end.position = bridgeFraction(piece.range, t);
            end.reverse = end.reverse != (oldSource.reversed != source.reversed);
            return;
        }
    }
    if (after.pieces.empty() && entity.element >= 0) {
        // Lo schizzo può smettere di essere una catena unica mentre il tratto
        // sopravvive. La mappa identifica ancora la sua campata nativa.
        const bool differentSide = end.tangent && nativeLeft && local.position > 0. && local.position < 1.
            && bridgeSideMatters(oldPiece, oldParameter, end.curvature);
        useDirect = !differentSide;
    }
    if (useDirect) {
        local.reverse = end.reverse != oldSource.reversed;
        end = local;
    } else {
        end.source.element = {entity.kind, -1, -1}; // Tratto rimosso o lato non più rappresentabile.
    }
}

void remapSpatialBridgeCurveEnd(SpatialBridgeEnd &end, const SpatialCurve3D &before,
                                const SpatialCurve3D &after, const QVector<int> &nodeMap) {
    if (before.bridge || after.bridge) return;
    constexpr int missing = std::numeric_limits<int>::max();
    const int oldCount = before.points.size(), count = after.points.size();
    if (end.localNode >= 0) {
        const int node = nodeMap.value(end.localNode, -1);
        end.localNode = node >= 0 && node < count ? node : missing;
        return;
    }

    const int oldSpans = before.closed ? oldCount : oldCount - 1;
    const int spans = after.closed ? count : count - 1;
    if (oldCount < 2 || count < 2 || end.piece < 0 || end.piece >= (before.spline ? 1 : oldSpans)
        || !(end.position >= 0. && end.position <= 1.)) {
        end.piece = missing;
        return;
    }

    // Una spline interpolante usa un solo intervallo con i nodi a parametri interi.
    // Le polilinee memorizzano invece l'indice della campata e la sua frazione.
    int cell = end.piece;
    double fraction = end.position;
    if (before.spline) {
        const double t = bridgeParameter({0., double(oldSpans)}, end.position);
        cell = std::min(int(t), oldSpans - 1);
        fraction = t - cell;
    }
    const int start = nodeMap.value(cell, -1);
    const int next = nodeMap.value((cell + 1) % oldCount, -1);
    if (start < 0 || start >= spans || next != (start + 1) % count) {
        end.piece = missing;
        return;
    }
    if (!after.spline) {
        end.piece = start;
        end.position = fraction;
        return;
    }
    if (fraction == 1. && start + 1 < spans && end.curvature) {
        // Al nodo interno l'intervallo globale valuta da destra. Il lato
        // sinistro può avere una derivata seconda diversa.
        end.piece = missing;
        return;
    }
    if (before.spline && start == cell && spans == oldSpans) return;
    const Interval range{0., double(spans)};
    end.piece = 0;
    end.position = bridgeFraction(range, start + fraction);
    const double t = bridgeParameter(range, end.position);
    // L'arrotondamento del rapporto non deve cambiare il lato del nodo.
    if (fraction < 1. && t >= start + 1.)
        end.position = std::nextafter(end.position, 0.);
    else if (t < start)
        end.position = std::nextafter(end.position, 1.);
    const double mapped = bridgeParameter(range, end.position);
    if (mapped < start || (fraction < 1. && mapped >= start + 1.))
        end.piece = missing;
}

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
    } else if (!geometryRefPath(end.source, owner, sketches, bodies, path, error, GeometryRefTopology::RequireName)) {
        return false;
    }
    splitBridgePolyline(path);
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
            const double t = bridgeParameter(piece.range, end.position);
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
            if (!resolveGeometryRef(end.source, owner, sketches, bodies, resolved, error, GeometryRefTopology::RequireName)) return false;
            if (!resolved.hasPoint) return fail(QStringLiteral("Il riferimento del ponte non è un punto."));
            jet[0] = resolved.point;
        }
    } catch (const std::exception &exception) {
        return fail(QString::fromUtf8(exception.what()));
    }
    if (!isFinite(jet[0]) || !isFinite(jet[1]) || !isFinite(jet[2]))
        return fail(QStringLiteral("Il riferimento del ponte produce valori non finiti."));
    if (end.tangent && jet[1].x() == 0. && jet[1].y() == 0. && jet[1].z() == 0.)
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
    const double length = std::hypot(chord.x(), chord.y(), chord.z());
    if (!(length > linearResolution()) || !std::isfinite(length)) {
        if (error) *error = QStringLiteral("Scegli due estremi distinti per il ponte.");
        return {};
    }
    std::array<Vec3, 2> handleOffsets, curvatureOffsets;
    Vec3 origin;
    for (int i = 0; i < 2; ++i) {
        const auto &end = bridge[i];
        const auto &jet = jets[i];
        Vec3 handle = end.influence * chord;
        Vec3 curvatureOffset;
        if (end.tangent) {
            // Normalizzare la tangente dopo aver separato la scala binaria evita
            // che il quadrato della velocità trabocchi o si arrotondi a zero.
            const Vec3 &velocity = jet[1];
            const double largest = std::max({std::abs(velocity.x()), std::abs(velocity.y()), std::abs(velocity.z())});
            const int speedExponent = std::ilogb(largest);
            Vec3 scaledVelocity;
            for (int axis = 0; axis < 3; ++axis)
                scaledVelocity[axis] = std::scalbn(velocity[axis], -speedExponent);
            const double speed = norm(scaledVelocity);
            const double handleLength = length * end.influence;
            handle = (scaledVelocity / speed) * (end.reverse ? -handleLength : handleLength);
            if (end.curvature) {
                // Il contributo al secondo polo è (5/4) * (maniglia/velocità)^2 * C''.
                // Comporre gli esponenti alla fine conserva anche le derivate subnormali.
                int handleExponent = 0;
                const double ratio = std::frexp(handleLength, &handleExponent) / speed;
                for (int axis = 0; axis < 3; ++axis) {
                    int accelerationExponent = 0;
                    const double component = std::frexp(jet[2][axis], &accelerationExponent);
                    curvatureOffset[axis] = std::scalbn(1.25 * ratio * ratio * component,
                        accelerationExponent + 2 * (handleExponent - speedExponent));
                }
            }
        }
        handleOffsets[i] = i == 0 ? handle : -handle;
        curvatureOffsets[i] = curvatureOffset;
        for (int axis = 0; axis < 3; ++axis) {
            const double a = jets[0][0][axis], b = jets[1][0][axis];
            // Con coordinate dello stesso segno entro un fattore due, b-a
            // è esatto (Sterbenz) e (b-a)+a ripristina b anche all'ultimo ULP.
            if (std::abs(chord[axis]) > std::min(std::abs(a), std::abs(b))) continue;
            const double x = jet[0][axis], h = handleOffsets[i][axis], c = curvatureOffset[axis];
            const double straight = x + 2. * h;
            const double tip = x + h;
            const bool falseAcceleration = end.curvature && c == 0. && straight - tip != tip - x;
            if ((h != 0. && tip == x) || (c != 0. && straight + c == straight) || falseAcceleration)
                origin[axis] = a;
        }
    }
    std::vector<Vec3> poles(6);
    for (int i = 0; i < 2; ++i) {
        const int base = i == 0 ? 0 : 5, step = i == 0 ? 1 : -1;
        poles[base] = jets[i][0] - origin;
        poles[base + step] = poles[base] + handleOffsets[i];
        poles[base + 2 * step] = poles[base] + 2. * handleOffsets[i] + curvatureOffsets[i];
    }
    for (const Vec3 &pole : poles) if (!isFinite(pole) || !isFinite(pole + origin)) {
        if (error) *error = QStringLiteral("Le maniglie del ponte producono poli non finiti.");
        return {};
    }
    if (handles) *handles = {{{jets[0][0], jets[0][0] + handleOffsets[0]}, {jets[1][0], jets[1][0] + handleOffsets[1]}}};
    auto spline = std::make_shared<BSplineCurve<3>>(5, std::vector<double>{0,0,0,0,0,0,1,1,1,1,1,1}, std::move(poles));
    if (origin.x() != 0. || origin.y() != 0. || origin.z() != 0.)
        return std::make_shared<TransformedCurve>(spline, Transform3::translation(origin));
    return spline;
}

static QVector<ForgeCurve> buildSpatialSketchImpl(const SpatialSketchParameters &sketch, QString *error, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies, SpatialBridgeSources *sources,
    bool skipUnresolvedBridges) {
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
                if (!curve) {
                    if (skipUnresolvedBridges) continue;
                    return fail(reason);
                }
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

QVector<ForgeCurve> buildSpatialSketch(const SpatialSketchParameters &sketch, QString *error, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies, SpatialBridgeSources *sources) {
    return buildSpatialSketchImpl(sketch, error, owner, sketches, bodies, sources, false);
}

SpatialBridgeSources spatialSketchSourcesForEdit(const SpatialSketchParameters &preceding, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    SpatialBridgeSources sources;
    // Un ponte orfano resta escluso dal picker. Le curve indipendenti
    // servono ancora per riparare gli agganci dello schizzo aperto.
    buildSpatialSketchImpl(preceding, nullptr, owner, sketches, bodies, &sources, true);
    return sources;
}
}

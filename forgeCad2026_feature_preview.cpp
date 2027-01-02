#include "fk_precision.h"
#include <QCryptographicHash>
#include "forgeCad2026_feature_preview.h"
#include "cad_feature_build.h"
#include "cad_volume_structure.h"
#include "cad_feature_dependencies.h"
#include "cad_forge.h"
#include "fk_cache_budget.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <QStringList>
#include <mutex>

namespace ForgeCad::Gui {
namespace {
using PreparedDisplay = FeaturePreviewBuilder::PreparedDisplay;

using Clock = std::chrono::steady_clock;
struct CachedPreview {
    Kernel::detail::CacheLease lease;
    QVector<std::weak_ptr<const Kernel::Body>> bases;
    std::weak_ptr<const Kernel::Body> result;
    BodyFeature feature;
    int presentation;
    double accuracy;
    PreparedDisplay prepared;
    std::uint64_t lastUse;
    double buildMicros;
    unsigned hits = 0;
};

constexpr qsizetype previewCacheBudget = 16 * 1024 * 1024;
std::mutex previewCacheMutex;
// La cache nasce al primo uso, dopo i gestori di budget e pagine.
// Le sue lease e le ultime copie delle mesh devono morire prima dei mutex
// di quei gestori, anche quando il processo termina con anteprime in cache.
auto &preparedPreviews() {
    static std::map<const Kernel::Body *, CachedPreview> entries;
    return entries;
}
std::uint64_t accessNumber = 0;

// Solo sotto previewCacheMutex. Preferisce le voci costose e riutilizzate
// di recente. Una base scaduta rende il risultato inutilizzabile.
void evictPreview() {
    const auto value = [](const CachedPreview &entry) {
        return entry.buildMicros * (1 + entry.hits) /
            (double(entry.lease.size()) * (1. + (accessNumber - entry.lastUse)));
    };
    const auto victim = std::min_element(preparedPreviews().begin(), preparedPreviews().end(),
        [&](const auto &a, const auto &b) { return value(a.second) < value(b.second); });
    preparedPreviews().erase(victim);
}

void discardExpired() {
    for (auto it = preparedPreviews().begin(); it != preparedPreviews().end();) {
        const auto &entry = it->second;
        if (entry.result.expired() || std::any_of(entry.bases.cbegin(), entry.bases.cend(),
            [](const auto &base) { return base.expired(); }))
            it = preparedPreviews().erase(it);
        else ++it;
    }
}

QVector<ForgeBody> previewBases(const ExtrusionObject &feature, const QVector<ExtrusionObject> &bodies) {
    const auto indices = feature.feature == BodyFeature::Blend ? QVector<int>{feature.firstBody} : feature.mergeBodies;
    QVector<ForgeBody> bases;
    for (int index : indices) {
        if (index < 0 || index >= bodies.size() || !bodies.at(index).forgeBody) return {};
        bases.append(bodies.at(index).forgeBody);
    }
    return bases;
}

int previewPresentation(const ExtrusionObject &feature) {
    return feature.feature == BodyFeature::Blend ? 0 : feature.mergeOperation;
}

} // namespace

void FeaturePreviewBuilder::trimPreparedPreviews() {
    const std::lock_guard lock(previewCacheMutex);
    discardExpired();
    while (!preparedPreviews().empty() && Kernel::cacheUsage().trimPreviews()) evictPreview();
}

qsizetype FeaturePreviewBuilder::previewDisplayCost(const BodyDisplay &display) {
    qsizetype bytes = display.vertexStorageBytes() + display.faceLabelPoints.capacity() * sizeof(QVector3D)
        + (display.triangleFaces.capacity() + display.edgeIds.capacity() + display.faceIds.capacity()) * sizeof(int);
    bytes += (display.edges.capacity() + display.constructionCurves.capacity()) * sizeof(QVector<QVector3D>)
        + display.faceEdges.capacity() * sizeof(QVector<int>);
    for (const auto &line : display.edges) bytes += line.capacity() * sizeof(QVector3D);
    for (const auto &line : display.constructionCurves) bytes += line.capacity() * sizeof(QVector3D);
    for (const auto &face : display.faceEdges) bytes += face.capacity() * sizeof(int);
    bytes += display.instanceTransforms.capacity() * sizeof(QMatrix4x4);
    return bytes;
}

namespace {
void rememberPreparedPreview(const ExtrusionObject &feature, const QVector<ForgeBody> &bases, double accuracy,
                             const BodyDisplay &display, const BodyDisplay &retained, bool sceneResult,
                             Clock::time_point start) try {
    const double micros = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    BodyDisplay cached;
    if (sceneResult) {
        cached.quality = display.quality;
        cached.constructionCurves = display.constructionCurves;
    } else {
        cached = display;
    }
    const qsizetype cost = sizeof(CachedPreview) + bases.size() * sizeof(std::weak_ptr<const Kernel::Body>)
        + FeaturePreviewBuilder::previewDisplayCost(cached) + FeaturePreviewBuilder::previewDisplayCost(retained);
    if (cost > previewCacheBudget) return;
    QVector<std::weak_ptr<const Kernel::Body>> weakBases;
    weakBases.reserve(bases.size());
    for (const auto &base : bases) weakBases.append(base);
    const std::lock_guard lock(previewCacheMutex);
    const auto size = std::size_t(cost);
    if (size > Kernel::cacheUsage().previewLimit()) return;
    preparedPreviews().erase(feature.forgeBody.get());
    discardExpired();
    Kernel::detail::CacheLease lease;
    constexpr auto kind = Kernel::CacheKind::PreparedPreview;
    while (preparedPreviews().size() >= 256 ||
           Kernel::cacheUsage().forKind(kind) > previewCacheBudget - size ||
           !lease.acquire(kind, size)) {
        if (preparedPreviews().empty()) return;
        evictPreview();
    }
    preparedPreviews().emplace(feature.forgeBody.get(), CachedPreview{
        std::move(lease), std::move(weakBases), feature.forgeBody, feature.feature, previewPresentation(feature),
        accuracy, {std::move(cached), retained, sceneResult}, ++accessNumber, std::max(1., micros)});
} catch (const std::bad_alloc &) {
    // Il risultato preparato rimane disponibile al richiedente.
}

void prepareLocalDisplay(const ExtrusionObject &feature, const QVector<ForgeBody> &bases, int quality, int divisions,
                         const BodyDisplay *existing, BodyDisplay &patch, BodyDisplay &retained) {
    if (feature.feature == BodyFeature::Blend) {
        forgeBlendPreviewDisplay(*bases.front(), *feature.forgeBody, quality, patch, divisions, existing);
    } else {
        forgeExtrusionPreviewDisplay(bases, *feature.forgeBody, quality, patch, divisions,
                                     feature.mergeOperation == 2 ? &retained : nullptr, existing);
    }
}
}

bool FeaturePreviewBuilder::localFeaturePreview(const ExtrusionObject &body) {
    return body.operation < 0 && (body.feature == BodyFeature::Blend
        || (localMergePreview(body) && body.mergeOperation != 0 && !body.mergeBodies.isEmpty()
            && body.forgeBody && !body.forgeBody->isSheet()));
}

bool FeaturePreviewBuilder::fullPreviewGrid(const ExtrusionObject &body) {
    return body.forgeBody && body.operation < 0
        && (localMergePreview(body) || body.feature == BodyFeature::Loft
            || body.feature == BodyFeature::FillSurface || body.feature == BodyFeature::Draft);
}

std::optional<PreparedDisplay> FeaturePreviewBuilder::cachedPreparedPreview(const ExtrusionObject &feature,
    const QVector<ExtrusionObject> &bodies, int quality, double accuracy) {
    if (!feature.forgeBody) return std::nullopt;
    const bool local = localFeaturePreview(feature);
    if (!local && !fullPreviewGrid(feature)) return std::nullopt;
    const auto bases = local ? previewBases(feature, bodies) : QVector<ForgeBody>{};
    if (local && bases.isEmpty()) return std::nullopt;
    const std::lock_guard lock(previewCacheMutex);
    const auto found = preparedPreviews().find(feature.forgeBody.get());
    if (found == preparedPreviews().end()) return std::nullopt;
    auto *entry = &found->second;
    if (entry->result.lock() != feature.forgeBody || entry->feature != feature.feature
        || entry->presentation != previewPresentation(feature) || entry->prepared.display.quality != quality
        || entry->accuracy != accuracy || entry->bases.size() != bases.size())
        return std::nullopt;
    for (qsizetype i = 0; i < bases.size(); ++i)
        if (entry->bases.at(i).lock() != bases.at(i)) return std::nullopt;
    entry->lastUse = ++accessNumber;
    entry->hits = std::min(7u, entry->hits + 1);
    return entry->prepared;
}

bool FeaturePreviewBuilder::localMergePreview(const ExtrusionObject &body) {
    return body.operation < 0 && (body.feature == BodyFeature::Extrusion || body.feature == BodyFeature::Revolution
                                  || body.feature == BodyFeature::Sweep);
}

QString FeaturePreviewBuilder::previewKey(const ExtrusionObject &d, int index) {
    const auto n = [](double v) { return QString::number(v, 'g', 17); };
    const auto topologyName = [](const EdgePoint &point) {
        return QString::fromLatin1(point.name.toUtf8().toHex());
    };
    QStringList parts{QString::number(index), QString::number(d.operation), QString::number(int(d.feature)), QString::number(d.sketchIndex),
                      n(d.distance), QString::number(d.revolveAxis), n(d.revolveAngle), QString::number(d.firstBody),
                      QString::number(d.secondBody), QString::number(d.deleteComponent), n(d.blendSize), QString::number(d.blendChamfer), QString::number(d.trimPlane),
                      n(d.trimKeep.x), n(d.trimKeep.y), n(d.trimKeep.z), QString::number(d.trimBoth),
                      n(d.trimToolKeep.x), n(d.trimToolKeep.y), n(d.trimToolKeep.z),
                      QString::number(d.extendLinear), n(d.scaleFactor),
                      QString::number(d.scaleCenterMode), n(d.scaleCenter.x), n(d.scaleCenter.y), n(d.scaleCenter.z),
                      QString::number(d.blendChamfer && d.chamferSpec.mode != 0 ? d.chamferSpec.mode : 0),
                      n(d.blendChamfer && (d.chamferSpec.mode != 0 || d.chamferSpec.fillet.mode == 1) ? d.chamferSpec.second : 0.0),
                      QString::number(d.blendChamfer && d.chamferSpec.mode != 0 && d.chamferSpec.flip)};
    if (d.feature == BodyFeature::VolumetricStructure) {
        const auto &p = d.volumeStructure;
        parts << QString::number(int(p.mode)) << QString::number(p.axis) << n(p.from) << n(p.to) << n(p.samplingPitch)
              << n(p.cellPitch) << n(p.strutWidth) << n(p.filamentWidth) << n(p.amplitude)
              << QString::number(p.automaticSampling);
        if (ForgeCad::isGyroidMode(p.mode)) parts << n(p.wallThickness);
        if (p.mode == VolumeStructureMode::PerforatedCells)
            parts << n(p.cellDiameter) << n(p.poreDiameter) << n(p.pocketDepth) << n(p.ligament);
        if (p.mode == VolumeStructureMode::RevolvedCellular)
            parts << n(p.wallThickness) << n(p.poreDiameter) << n(p.pocketDepth)
                  << QString::number(p.cellularLevels) << n(p.seamDiameter);
    }
    if (!d.blendChamfer || d.chamferSpec.fillet.mode != 0 || d.chamferSpec.fillet.saddleRunout) {
        const auto &f = d.chamferSpec.fillet;
        parts << QString::number(f.mode) << QString::number(f.propagate)
              << QString::number(f.mode == 0 && d.chamferSpec.tangentRunout);
        if (f.mode == 1) parts << QString::number(f.conicType) << QString::number(f.conicControl) << n(f.rho) << n(f.conicRadius);
        if (f.mode == 2) { parts << QString::number(f.smooth) << QString::number(f.reverse); for (double r : f.radii) parts << n(r); }
        if (f.mode == 2) for(const auto &path:f.paths) {
            parts << QStringLiteral("path") << QString::number(path.smooth) << QString::number(path.reverse);
            for(int edge:path.edges)parts << QString::number(edge);
            parts << QStringLiteral("radii"); for(double radius:path.radii)parts << n(radius);
        }
        parts << QString::number(f.saddleRunout) << QStringLiteral("fillet-end");
    } else {
        parts << QString::number(d.chamferSpec.fillet.propagate) << QString::number(d.chamferSpec.tangentRunout);
    }
    const PrimitiveParameters &p = d.primitive;
    parts << QString::number(int(p.kind)) << QString::number(p.plane);
    for (int k = 0; k < 3; ++k) parts << n(p.origin[k]) << n(p.size[k]);
    for (const EdgePoint &e : d.blendEdges)
        parts << n(e.x) << n(e.y) << n(e.z) << QString::number(e.subshape) << QString::number(e.geometry) << QString::number(e.context)
              << QString::number(e.role) << topologyName(e);
    const HelixParameters &h = d.helix;
    parts << QString::number(h.spiral) << QString::number(h.mode) << n(h.pitch) << n(h.turns) << n(h.height) << n(h.taper) << n(h.startAngle)
          << QString::number(h.leftHanded) << QString::number(h.reverse) << QString::number(h.source) << QString::number(h.curve)
          << n(h.reference.x) << n(h.reference.y) << n(h.reference.z) << QString::number(h.reference.subshape)
          << QString::number(h.reference.geometry) << QString::number(h.reference.context) << topologyName(h.reference)
          << QString::number(d.sweepPath) << QString::number(d.pathSketch)
          << QString::number(d.sweepMode) << QString::number(d.loftRuled) << QStringLiteral("|");
    for (int segment : d.pathSegments) parts << QStringLiteral("ps%1").arg(segment);
    for (int curve : d.pathCurves) parts << QStringLiteral("pc%1").arg(curve);
    for (int section : d.loftSketches) parts << QString::number(section);
    parts << QStringLiteral("G");
    for (int guide : d.loftGuides) parts << QString::number(guide);
    for (int index : d.loftGuideOrder) parts << QStringLiteral("GO%1").arg(index);
    for (const SketchPathRef &guide : d.loftGuidePaths) {
        parts << QStringLiteral("gp%1").arg(guide.sketch);
        for (int segment : guide.segments) parts << QStringLiteral("s%1").arg(segment);
        for (int curve : guide.curves) parts << QStringLiteral("c%1").arg(curve);
    }
    for (int value : d.loftGuideContinuities) parts << QStringLiteral("GC%1").arg(value);
    for (double value : d.loftGuideInfluences) parts << QStringLiteral("GI") << n(value);
    parts << QString::number(d.loftStartContinuity) << QString::number(d.loftEndContinuity) << QString::number(d.loftGuideContinuity)
          << n(d.loftGuideInfluence)
          << n(d.loftStartInfluence) << n(d.loftEndInfluence)
          << QString::number(d.loftStartReverse) << QString::number(d.loftEndReverse);
    const auto ref = [&](const GeometryRef &r) {
        parts << QString::number(r.kind) << QString::number(r.index) << QString::number(r.element.kind) << QString::number(r.element.element)
              << QString::number(r.element.point) << n(r.point.x) << n(r.point.y) << n(r.point.z) << QString::number(r.featureId)
              << QString::number(r.point.subshape) << QString::number(r.point.geometry) << QString::number(r.point.context)
              << topologyName(r.point);
    };
    parts << QStringLiteral("D") << QString::number(d.datum.mode) << n(d.datum.distance) << n(d.datum.angle) << QString::number(d.datum.flip)
          << QString::number(d.datum.modeFlag()) << n(d.datum.size);
    for (const GeometryRef &r : d.datum.refs) ref(r);
    const PatternParameters &r = d.pattern;
    parts << QStringLiteral("P") << QString::number(r.kind) << QString::number(r.count) << QString::number(r.count2) << n(r.spacing) << n(r.spacing2)
          << n(r.angle) << QString::number(r.spread) << QString::number(r.flip) << QString::number(r.flip2) << QString::number(r.keepOriginal)
          << QString::number(r.featureOnly) << QString::number(d.patternComponent);
    parts << QStringLiteral("Variations") << QString::number(r.variations.size());
    for (const auto &v : r.variations)
        parts << QString::number(v.sketch) << QString::number(v.ownerId) << QString::number(v.parameterId)
              << v.parameter << n(v.increment);
    auto excluded = r.excluded;
    std::sort(excluded.begin(), excluded.end());
    for (int occurrence : excluded) parts << QStringLiteral("skip%1").arg(occurrence);
    for (const GeometryRef &g : r.refs) ref(g);
    parts << QStringLiteral("E") << QString::number(d.extent) << QString::number(d.mergeOperation) << QString::number(d.mergeAuto)
          << QString::number(d.mergeProbe) << QString::number(d.mergeCutOnOverlap) << QString::number(d.extrudeSides) << n(d.distance2)
          << QString::number(d.extrudeSurface);
    for (const SketchRegionRef &region : d.sketchRegions) {
        parts << QStringLiteral("A%1").arg(region.siblings);
        for (const auto &side : region.sides) {
            parts << QStringLiteral("a");
            for (const SketchRegionSide &s : side)
                parts << QStringLiteral("%1.%2.%3.%4.%5").arg(s.kind).arg(s.source).arg(s.part).arg(int(s.reversed)).arg(s.fragment);
        }
    }
    ref(d.extentRef);
    for (int body : d.mergeBodies) parts << QString::number(body);
    parts << QStringLiteral("T");
    for (int body : d.booleanTools) parts << QString::number(body);
    if (d.trimRemove) parts << QStringLiteral("TrimRemove");
    if (d.trimSharedTool) parts << QStringLiteral("TrimSharedTool");
    if (!d.trimRegions.isEmpty()) {
        parts << QStringLiteral("Rifilo") << QString::number(d.trimRegions.size());
        for (const auto &group : d.trimRegions) {
            parts << QString::number(group.size());
            for (const auto &p : group) parts << n(p.x) << n(p.y) << n(p.z);
        }
    }
    parts << QStringLiteral("M") << n(d.move.translation[0]) << n(d.move.translation[1]) << n(d.move.translation[2]) << n(d.move.angle)
          << QString::number(d.move.copy);
    ref(d.move.axis);
    const auto &mate = d.move.mate;
    parts << QStringLiteral("Assembly") << n(int(mate.kind)) << n(mate.offset) << n(mate.angle) << n(mate.lead) << n(mate.reverse);
    for (const auto &reference : mate.refs) ref(reference);
    if (mate.kind != MateKind::None) {
        parts << n(mate.legacyDirect);
        for (double v : mate.slide) parts << n(v);
        if (mate.kind == MateKind::ClosedChain) {
            parts << n(mate.chainPlane);
            for (double a : mate.chainAngles) parts << n(a);
        }
        for (double v : mate.spin) parts << n(v);
    }
    ref(d.revolveAxisRef);
    ref(d.draftNeutral);
    parts << n(d.draftAngle) << QString::number(d.draftReverse) << QString::number(d.draftConstantRadius);
    parts << QStringLiteral("TK") << QString::number(d.thickenSide);
    ref(d.thickenDirection);
    ref(d.sweepProfileRef); ref(d.sweepPathRef);
    if (d.feature == BodyFeature::SpatialSketch) {
        parts << QStringLiteral("S3D") << QString::number(d.spatialSketch.nextId)
              << QString::number(d.spatialSketch.entities.size());
        for (const auto &entity : d.spatialSketch.entities) {
            parts << QString::number(entity.id) << QString::number(entity.spline) << QString::number(entity.closed)
                  << QString::number(entity.points.size()) << QString::number(entity.bridge.has_value());
            for (const auto &p : entity.points) parts << n(p.x) << n(p.y) << n(p.z);
            if (!entity.bridge) continue;
            for (const auto &end : *entity.bridge) {
                ref(end.source);
                parts << QString::number(end.source.point.role) << QString::number(end.localCurve)
                      << QString::number(end.localNode) << QString::number(end.piece) << n(end.position) << n(end.influence)
                      << QString::number(end.tangent) << QString::number(end.curvature) << QString::number(end.reverse);
            }
        }
    }
    ref(d.curveExtraction.source);
    ref(d.curveExtraction.tool);
    if (!d.curveExtraction.additionalTools.isEmpty()) {
        parts << QStringLiteral("ET") << QString::number(d.curveExtraction.additionalTools.size())
              << n(d.curveExtraction.retainedHint);
        for (const auto &tool : d.curveExtraction.additionalTools) ref(tool);
    }
    parts << QString::number(d.curveExtraction.trimmed) << QString::number(d.curveExtraction.projected)
          << QString::number(d.curveExtraction.keepStart) << n(d.curveExtraction.cutHint);
    for (double v : d.curveExtraction.view.origin) parts << n(v);
    for (double v : d.curveExtraction.view.normal) parts << n(v);
    for (double v : d.curveExtraction.view.xAxis) parts << n(v);
    parts << QStringLiteral("PJ") << QString::number(d.trimProject) << QString::number(d.projectionMode) << QString::number(d.projectionReverse);
    if (d.feature == BodyFeature::SheetTrim && d.trimKeepAll) parts << QStringLiteral("DIVIDE");
    // Offset e cucitura; loft e sweep di superficie, rigata e planare.
    parts << QStringLiteral("O") << QString::number(d.offsetSew);
    for (const EdgePoint &e : d.offsetFaces)
        parts << n(e.x) << n(e.y) << n(e.z) << QString::number(e.subshape) << QString::number(e.geometry) << QString::number(e.context)
              << topologyName(e);
    parts << n(d.sewTolerance) << QString::number(d.sewSolid) << QString::number(d.loftSurface) << QString::number(d.sweepSurface);
    parts << QStringLiteral("FS") << QString::number(d.fillContinuity) << n(d.fillInfluence) << n(d.fillGuideWeight);
    for (const auto &p : d.boundaryProfiles)
        parts << QStringLiteral("BP") << QString::number(p.continuity) << n(p.influence) << QString::number(p.direction);
    for(int value:d.fillFaceContinuities)parts << QStringLiteral("FC") << QString::number(value);
    // Una guida importata può cambiare forma senza cambiare nome o indice.
    // La chiave governa anche la rigenerazione delle funzioni dipendenti.
    if (d.feature==BodyFeature::Imported)
        parts << QStringLiteral("Imported") << QString::fromLatin1(
            QCryptographicHash::hash(d.importData,QCryptographicHash::Sha256).toHex());
    if(d.feature==BodyFeature::SurfaceTools){
        parts << QStringLiteral("ST") << QString::number(d.surfaceTool.mode) << n(d.surfaceTool.maximum) << n(d.surfaceTool.tolerance) << QString::fromLatin1(d.surfaceTool.basis.toHex());
        const auto &mapping=d.surfaceTool;
        if (mapping.regularize) parts << (mapping.sectionFairing ? QStringLiteral("FAIR_SECTION") : QStringLiteral("FAIR"));
        for (const auto &plane:mapping.fairingPlanes)
            parts << QStringLiteral("FAIR_PLANE") << QString::number(plane.axis) << n(plane.coordinate)
                  << n(plane.azimuth) << n(plane.elevation) << QString::number(plane.toNext);
        if (mapping.mode == 6) parts << QStringLiteral("MATCH") << QString::number(mapping.matchOrder)
                                     << QString::number(mapping.matchReverse);
        parts << QStringLiteral("STC") << QString::number(mapping.poleContinuity);
        if(mapping.poleSoft)parts << QStringLiteral("STI") << QString::number(mapping.poleRadiusU) << QString::number(mapping.poleRadiusV);
        if(mapping.refitU||mapping.refitV) parts << QStringLiteral("STR") << QString::number(mapping.refitU)
            << QString::number(mapping.refitV) << n(mapping.refitTolerance);
        parts << QStringLiteral("STM") << n(mapping.mappingU) << n(mapping.mappingV)
              << n(mapping.mappingX) << n(mapping.mappingY) << n(mapping.mappingAngle) << n(mapping.mappingOffset)
              << QString::number(mapping.mappingCopy) << QString::number(mapping.mappingRigid) << QString::number(mapping.mappingQuilt) << QString::number(mapping.trimReverseFirst) << QString::number(mapping.trimReverseSecond);
        for(const auto &source:mapping.sources) { parts << QStringLiteral("STS"); ref(source);parts << source.point.name; }
        for(const auto &target:mapping.targets) { parts << QStringLiteral("STT"); ref(target);parts << target.point.name; }
        for(const auto &face:mapping.poleFaces) {
            GeometryRef selected;selected.kind=5;selected.index=d.firstBody;selected.point=face.face;
            parts << QStringLiteral("STF");ref(selected);parts << face.face.name << QString::fromLatin1(face.basis.toHex());
            for(const auto &edit:face.edits) parts << QString::number(edit.u) << QString::number(edit.v) << n(edit.dx) << n(edit.dy) << n(edit.dz) << n(edit.weightFactor);
        }
        for(const auto &edit:d.surfaceTool.edits)parts << QString::number(edit.u) << QString::number(edit.v) << n(edit.dx) << n(edit.dy) << n(edit.dz) << n(edit.weightFactor);
    }
    for (double value : d.fillFaceInfluences) parts << QStringLiteral("FI") << n(value);
    parts << QStringLiteral("FS") << QString::number(d.fillShapeFace) << n(d.fillShapeWeight);
    for(const auto &source:d.curveExtraction.sources){parts<<QStringLiteral("ES");ref(source);}
    parts << QStringLiteral("LM") << QString::number(d.loftMergeTangentFaces);
    parts << QStringLiteral("LC") << QString::number(d.loftCorrespondences.size());
    for (const auto &row : d.loftCorrespondences) {
        parts << QString::number(row.reverse) << QString::number(row.positions.size());
        for (double value : row.positions) parts << n(value);
    }
    parts << QStringLiteral("LS");
    for (const GeometryRef &g : d.loftSections) {
        ref(g);
        for (const auto &member : g.sketchChain)
            parts << QStringLiteral("LST%1/%2").arg(member.kind).arg(member.element);
    }
    parts << QStringLiteral("LG");
    for (const GeometryRef &g : d.loftEdgeGuides) ref(g);
    parts << QStringLiteral("GCS");
    for (const auto &condition : d.loftGuideCrossConditions) {
        parts << QString::number(condition.mode) << QString::number(condition.reverse) << QString::number(condition.references.size());
        for (const auto &support : condition.references) { ref(support); parts << support.point.name; }
    }
    parts << QStringLiteral("TF1");
    for (const GeometryRef &g : d.loftStartFaces) ref(g);
    parts << QStringLiteral("TF2");
    for (const GeometryRef &g : d.loftEndFaces) ref(g);
    parts << QStringLiteral("R1");
    for (const GeometryRef &g : d.ruledFirst) ref(g);
    parts << QStringLiteral("R2");
    for (const GeometryRef &g : d.ruledSecond) ref(g);
    parts << QStringLiteral("PL");
    for (const GeometryRef &g : d.planarRefs) ref(g);
    const ThreadParameters &thread = d.thread;
    parts << QStringLiteral("TH") << QString::number(thread.standard) << thread.designation << n(thread.pitch) << n(thread.length)
          << QString::number(thread.legacySweep) << n(thread.nominalDiameter)
          << QString::number(thread.pilotClass) << n(thread.manualPilot)
          << n(thread.holeDepth) << n(thread.tipAngle) << QString::number(thread.throughHole)
          << QString::number(thread.leftHanded) << QString::number(thread.reverse)
          << n(thread.face.x) << n(thread.face.y) << n(thread.face.z)
          << QString::number(thread.face.subshape) << QString::number(thread.face.geometry) << QString::number(thread.face.context)
          << topologyName(thread.face);
    ref(thread.drillDirection);
    for (const auto &center : thread.centers) {
        ref(center.source);
        parts << QString::number(center.firstId) << QString::number(center.secondId)
              << QString::number(center.second.kind) << QString::number(center.second.element);
    }
    return parts.join(QLatin1Char(','));
}

bool FeaturePreviewBuilder::computePreview(const PreviewInputs &in, BodyDisplay &display, BodyDisplay &retainedDisplay,
                               BodyDisplay &resultDisplay, ForgeCad::ForgeBody &geometry,
                               QString &error, BuildDiagnostic &diagnostic, std::optional<ResolvedExtrusion> &resolvedExtrusion,
                               ResolvedMerge *merged, QString *notice, QVector<BodyDisplay> *additionalDisplays,
                               bool *sceneResult) {
    if (sceneResult) *sceneResult = in.reuse;
    diagnostic = {};
    ForgeCad::Kernel::PrecisionScope precision(in.calculationAccuracy);
    retainedDisplay = {};
    resultDisplay = {};
    if (additionalDisplays) additionalDisplays->clear();
    resolvedExtrusion.reset();
    ExtrusionObject body = in.definition;
    const int divisions = in.quality <= 0 ? 3 : in.quality == 1 ? 5 : 7;
    if (in.reuse) {
        if (in.existingResults.isEmpty()) return false;
        geometry = in.existingResults.first().forgeBody;
        if (notice) *notice = in.existingResults.first().notice;
        if (merged) *merged = {in.existingResults.first().mergeOperation, in.existingResults.first().mergeBodies};
        const auto &existing = in.existingResults.first();
        auto cached = cachedPreparedPreview(existing, in.bodies, in.quality, in.calculationAccuracy);
        if (cached && !cached->sceneResult) {
            display = std::move(cached->display);
            retainedDisplay = std::move(cached->retained);
            if (sceneResult) *sceneResult = false;
            return true;
        }
        const auto started = Clock::now();
        const bool local = localFeaturePreview(existing);
        const auto bases = local && !cached ? previewBases(existing, in.bodies) : QVector<ForgeBody>{};
        if (!bases.isEmpty()) {
            prepareLocalDisplay(existing, bases, in.quality, divisions,
                existing.display.quality == in.quality ? &existing.display : nullptr, display, retainedDisplay);
            if (!display.vertices.isEmpty()) {
                rememberPreparedPreview(existing, bases, in.calculationAccuracy, display, retainedDisplay, false, started);
                if (sceneResult) *sceneResult = false;
                return true;
            }
            retainedDisplay = {};
        }
        for (int i = 0; i < in.existingResults.size(); ++i) {
            const auto &existing = in.existingResults.at(i);
            if (!ForgeCad::hasGeometry(existing)) return false;
            BodyDisplay ready = existing.display;
            if (ready.quality != in.quality || (ready.vertices.isEmpty() && ready.edges.isEmpty()))
                ForgeCad::tessellateGeometry(existing, in.quality, ready);
            if (i == 0) {
                const bool grid = fullPreviewGrid(existing);
                if (cached) {
                    ready.constructionCurves = std::move(cached->display.constructionCurves);
                } else {
                    if (grid && ready.constructionCurves.isEmpty())
                        forgeSurfaceConstructionCurves(*existing.forgeBody, ready, divisions, existing.feature != BodyFeature::Loft);
                    if (!bases.isEmpty() || (grid && !local))
                        rememberPreparedPreview(existing, bases, in.calculationAccuracy, ready, {}, true, started);
                }
                display = std::move(ready);
            } else if (additionalDisplays) {
                additionalDisplays->append(std::move(ready));
            }
        }
        return true;
    }
    ForgeCad::buildGeometry(body, in.index, in.sketches, in.bodies);
    if (merged && body.mergeProbe) *merged = {body.mergeOperation, body.mergeBodies};
    if (notice) *notice = body.notice;
    if (!ForgeCad::hasGeometry(body)) {
        error = body.error;
        diagnostic = std::move(body.buildDiagnostic);
        return false;
    }
    geometry = body.forgeBody;
    if (geometry && body.operation < 0 && body.feature == BodyFeature::Extrusion
        && body.extent != 0 && !body.suppressed) {
        resolvedExtrusion = ResolvedExtrusion{body.distance, body.plane,
            body.extent == 4 ? std::move(body.booleanTools) : QVector<int>{}, std::move(body.referenceResolutions)};
    }
    const auto started = Clock::now();
    const bool local = body.forgeBody && localFeaturePreview(body);
    const auto bases = local ? previewBases(body, in.bodies) : QVector<ForgeBody>{};
    if (!bases.isEmpty()) {
        prepareLocalDisplay(body, bases, in.quality, divisions, nullptr, display, retainedDisplay);
        if (!display.vertices.isEmpty())
            rememberPreparedPreview(body, bases, in.calculationAccuracy, display, retainedDisplay, false, started);
    } else {
        ForgeCad::tessellateGeometry(body, in.quality, display);
    }
    if (!local && fullPreviewGrid(body)) {
        forgeSurfaceConstructionCurves(*body.forgeBody, display, divisions, body.feature != BodyFeature::Loft);
        rememberPreparedPreview(body, {}, in.calculationAccuracy, display, {}, true, started);
    }
    return true;
}
}

#include "cad_assembly_instance.h"
#include "cad_assembly_display.h"
#include "cad_assembly.h"
#include "cad_volume_structure.h"
#include "fk_classify.h"
#include "fk_curve_algo.h"
#include "cad_kernel.h"
#include "fk_sew.h"
#include "cad_feature_build.h"
#include "cad_model_history.h"
#include "cad_document_io.h"
#include "cad_kernel.h"
#include "cad_surface_tools.h"
#include "cad_element_names.h"
#include "cad_topology_ref.h"
#include "cad_curve_extract.h"
#include "cad_projected_curve.h"
#include "fk_sketch_projection.h"
#include "cad_spatial_sketch.h"
#include "cad_feature_dependencies.h"
#include "cad_constraints.h"
#include "cad_cuda_tessellation.h"
#include "cad_datum.h"
#include "cad_extrude.h"
#include "cad_features.h"
#include "cad_forge.h"
#include "cad_thread.h"
#include "cad_pattern.h"
#include "cad_pattern_variation.h"
#include "cad_sketch_refs.h"
#include "fk_topology.h"
#include "fk_surface.h"
#include "fk_precision.h"

#include <QElapsedTimer>
#include <algorithm>
#include <cstdio>
#include <exception>
#include <limits>

namespace ForgeCad {
QVector<ForgeBody> draftComponents(const ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies) {
    const auto &shape=body.forgeBody;
    if (!shape) return {};
    if (shape->isSheet() || shape->shells().size()==1) return {shape};
    const auto genealogy=declaredHistorySnapshot(body,index,bodies);
    QVector<ForgeBody> parts;
    for (auto shell : shape->shells()) {
        Kernel::BodyHistory extraction;
        auto piece=Kernel::facesAsSheet(*shape,shape->shell(shell).faces,&extraction);
        for (auto r : piece.regions()) if (r!=piece.exteriorRegion()) piece.region(r).solid=true;
        const auto part=Kernel::publishBody(std::move(piece));
        if (genealogy.history) {
            std::vector<ForgeBody> operands;
            for (int i : genealogy.operandIndices) operands.push_back(bodies.at(i).forgeBody);
            registerDeclaredHistory(part,operands,Kernel::BodyHistory::compose(*genealogy.history,extraction,0));
        }
        parts.append(part);
    }
    return parts;
}
namespace {
// Copia legacy del piano nella definizione: lo schizzo resta la sorgente
// geometrica anche dopo una sostituzione dell'appoggio e con cache valide.
void synchronizeSketchPlane(ExtrusionObject &body, const QVector<SketchObject> &sketches) {
    if (body.operation < 0 && (body.feature == BodyFeature::Extrusion || body.feature == BodyFeature::Revolution)
        && body.sketchIndex >= 0 && body.sketchIndex < sketches.size())
        body.plane = sketches.at(body.sketchIndex).plane;
}

// Un ponte e il bordo che chiude il contorno hanno gli stessi due
// vertici. Fra i discendenti omonimi usa solo un'incidenza univoca.
// Aggiorna i punti di riconoscimento su copie locali, senza riscrivere
// i riferimenti memorizzati né usare gli indici precedenti.
void locateBridgeBoundary(QVector<GeometryRef> &contour, QVector<GeometryRef> &supports, int owner,
                          const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    using namespace Kernel;
    if (contour.size() != 2) return;
    const int i = contour[0].kind == 4 ? 0 : 1;
    auto &ref = contour[i];
    const auto &other = contour[1-i];
    if (ref.kind != 4 || ref.point.name.isEmpty() || other.kind != 9) return;
    const int source = referenceBody(ref, owner, bodies);
    if (source < 0 || !bodies[source].forgeBody) return;
    const Body &shape = *bodies[source].forgeBody;
    const auto names = elementNamesOf(shape);
    if (!names) return;
    const auto candidates = names->find(EntityKind::Edge, ref.point.name.toStdString());
    if (candidates.size() < 2) return;
    std::vector<PathSegment> path;
    if (!geometryRefPath(other, owner, sketches, bodies, path, nullptr) || path.size() != 1) return;
    const auto &piece = path.front();
    const auto a = piece.curve->point(piece.range.lo), b = piece.curve->point(piece.range.hi);
    if (distance(a, b) <= linearResolution()) return;
    EdgeId match;
    for (int candidate : candidates) {
        const EdgeId id(candidate);
        if (!shape.contains(id)) continue;
        const auto &edge = shape.edge(id);
        if (int(edge.curve->type()) != ref.point.geometry) continue;
        const auto p = edge.curve->point(edge.range.lo), q = edge.curve->point(edge.range.hi);
        const auto sameEnds = [&](const Vec3 &x, const Vec3 &y) {
            return distance(a, x) <= linearResolution() && distance(b, y) <= linearResolution();
        };
        if (!sameEnds(p, q) && !sameEnds(q, p)) continue;
        if (match.valid()) return;
        match = id;
    }
    if (!match.valid()) return;
    const auto &edge = shape.edge(match);
    const auto mid = edge.curve->point(edge.range.lo + .5 * edge.range.length());
    const auto anchor = [&](EdgePoint &point) { point.x = mid.x(); point.y = mid.y(); point.z = mid.z(); };
    anchor(ref.point);
    if (!shape.isLaminar(match) || supports.size() != 1) return;
    auto &contact = supports.front();
    if (contact.kind != 5 || contact.point.name.isEmpty() || referenceBody(contact, owner, bodies) != source) return;
    const auto face = shape.finFace(edge.forward.valid() ? edge.forward : edge.backward);
    const auto faces = names->find(EntityKind::Face, contact.point.name.toStdString());
    if (std::find(faces.begin(), faces.end(), face.index) != faces.end()) anchor(contact.point);
}

// Nelle vecchie chiusure di tubi estrusi il nome del fianco non
// distingueva i due orli. Solo l'orlo finale segue la distanza variabile.
// Il punto deve individuare esattamente la stessa generatrice sul profilo.
static void identifyEndProfile(GeometryRef &ref, int owner, const QVector<SketchObject> &sketches,
                               const QVector<ExtrusionObject> &bodies) {
    using namespace Kernel;
    auto &p = ref.point;
    if (ref.kind != 4 || !p.name.startsWith(QStringLiteral("E(|")) || !p.name.endsWith(')')) return;
    const int source = referenceBody(ref,owner,bodies);
    if (source < 0) return;
    const auto &f = bodies[source];
    if (!ref.featureId || ref.featureId != f.featureId || f.feature != BodyFeature::Extrusion || !f.extrudeSurface || f.extrudeSides != 0
        || !f.forgeBody || f.sketchIndex < 0 || f.sketchIndex >= sketches.size()) return;
    const auto &body = *f.forgeBody;
    const auto names = elementNamesOf(body);
    if (!names || !body.isSheet()) return;
    const auto ids = names->find(EntityKind::Edge,p.name.toStdString());
    if (ids.size() != 2 || std::find(ids.begin(),ids.end(),p.subshape) == ids.end()) return;
    const auto frame = sketchAxes(sketches[f.sketchIndex]);
    const Vec3 pick(p.x,p.y,p.z), n = frame.zDir();
    const double height = dot(pick-frame.origin(),n);
    Vec3 target{};
    for (int index : ids) {
        const auto &edge = body.edge(EdgeId(index));
        const double z = dot(edge.curve->point(edge.range.lo)-frame.origin(),n);
        if (index == p.subshape) {
            if (!(std::abs(z) > linearResolution() && z*height > 0)) return;
        } else if (std::abs(z) > linearResolution()) return;
        const Vec3 q = pick + (z-height)*n;
        if (!(projectPoint(*edge.curve,q,edge.range).distance <= linearResolution())) return;
        if (index == p.subshape) target = q;
    }
    const auto witness = edgeReference(body,EdgeId(p.subshape),target);
    if (witness.geometry == p.geometry && witness.context == p.context) p = witness;
}

// Tratti dei contorni senza ripetizioni: rigenerando la storia con una
// topologia diversa a monte piu' riferimenti (frammenti di un vecchio
// bordo) possono indicare lo stesso spigolo, che nel loop va una volta.
static void appendDistinctSegments(std::vector<ForgeCad::Kernel::PathSegment> &segments,
                                   const std::vector<ForgeCad::Kernel::PathSegment> &pieces) {
    for (const auto &piece : pieces) {
        const bool repeated = std::any_of(segments.begin(), segments.end(), [&](const ForgeCad::Kernel::PathSegment &segment) {
            return segment.curve == piece.curve && segment.range.lo == piece.range.lo && segment.range.hi == piece.range.hi;
        });
        if (!repeated) segments.push_back(piece);
    }
}
}

void assignCreationFeatureId(ExtrusionObject &body, const QVector<ExtrusionObject> &bodies) {
    if (!body.featureId) body.featureId = allocateFeatureIds(bodies, 1).front();
}

// Geometria e tassellazione di un corpo (anche da un thread: non tocca il viewport).
void buildBody(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                      int quality, bool prepareDisplay) {
    synchronizeSketchPlane(body, sketches);
    QElapsedTimer timer;
    timer.start();
    assignCreationFeatureId(body, bodies);
    reuseSuppressedBody(body, index, bodies, Kernel::linearResolution());
    bool usedSnapshot = body.cachedGeometry && body.forgeBody && !assemblyInstance(body);
    // La madre ricrea anche i risultati condivisi dai corpi derivati.
    if (body.feature == BodyFeature::Pattern && (body.patternComponent == 0
        || (body.patternComponent < 0 && hasDerivedPatternResults(index, bodies)))) usedSnapshot = false;
    for (int sketch : sketchesOf(body)) if (sketch >= 0 && sketch < sketches.size()
        && (!sketches.at(sketch).supportError.isEmpty() || !sketches.at(sketch).referenceError.isEmpty()
            || std::any_of(sketches.at(sketch).linkedReferences.begin(), sketches.at(sketch).linkedReferences.end(),
                [](const auto &link) { return !link || !link->error.isEmpty(); }))) usedSnapshot = false;
    // Le versioni precedenti potevano salvare come raccordo riuscito una
    // booleana no-op, identica alla base. Non perpetuare quel falso
    // risultato dalla cache: rigenerandolo il kernel restituisce l'errore
    // e la storyboard mostra l'ultimo stadio realmente valido. Una feature
    // soppressa e' uguale alla base per definizione: non si controlla.
    if (usedSnapshot && !body.suppressed && body.operation < 0 && body.feature == BodyFeature::Blend
        && body.firstBody >= 0 && body.firstBody < index && body.firstBody < bodies.size()
        && bodies.at(body.firstBody).forgeBody
        && !ForgeCad::forgeBlendHasEffect(bodies.at(body.firstBody).forgeBody, body.forgeBody))
        usedSnapshot = false;
    // Vecchie rivoluzioni complete di una spline chiusa non periodica:
    // la faccia senza cuciture impedisce booleane e proprieta' di massa.
    // Rigenera anche le feature derivate che ne conservano una nella cache.
    if (usedSnapshot) for (const auto id : body.forgeBody->faces()) {
        const auto &face = body.forgeBody->face(id);
        if (face.surface->type() != Kernel::SurfaceType::Revolution) continue;
        const auto &surface = static_cast<const Kernel::RevolutionSurface &>(*face.surface);
        const auto &curve = *surface.meridian();
        const auto range = curve.domain();
        if (!curve.isPeriodic() && range.isFinite()
            && Kernel::distance(curve.point(range.lo), curve.point(range.hi)) <= Kernel::linearResolution()) {
            usedSnapshot = false;
            break;
        }
    }
    if (usedSnapshot) {
        // Appena aperto: B-rep e, nelle cache nuove, mesh salvati nel
        // documento al posto del calcolo.
        body.cachedGeometry = false;
        body.curve.reset();
        body.datumValid = false;
        body.solid = !body.forgeBody->isSheet();
        registerFeatureGenealogy(body, index, sketches, bodies);
    } else {
        body.cachedGeometry = false;
        buildGeometry(body, index, sketches, bodies);
    }
    refreshEdgeWitnesses(body,bodies);
    body.buildNanoseconds = timer.nsecsElapsed();
    const qint64 built = body.buildNanoseconds / 1000000;
    if (!usedSnapshot) body.display = {}; // nessuna mesh della geometria precedente
    if (prepareDisplay) {
        if (reuseInstanceMesh(body,index,sketches,bodies,quality)) return;
        if (body.display.quality != quality) tessellateForScene(body, quality, body.display);
        configurePatternInstances(body, index, sketches, bodies);
    }
    if (qEnvironmentVariableIsSet("FORGECAD_PROFILE"))
        std::fprintf(stderr, "PROFILO corpo %d \"%s\": costruzione %lld ms, tassellazione %lld ms (punti valutati con CUDA dall'avvio: %llu)\n",
                     index, qPrintable(body.name), built, timer.elapsed() - built,
                     (unsigned long long)ForgeCad::cudaTessellationPoints());
}

// Geometria esatta del corpo `index` (kernel ForgeCAD): gli schizzi e gli
// operandi (indici minori, gia' costruiti) vengono da `sketches` e
// `bodies`. In caso d'errore il corpo resta senza geometria con il
// messaggio in `error`. Usata dalla rigenerazione e dalle anteprime (in un
// thread, su copie).
namespace {
void buildGeometryImpl(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies);
}

// Costruzione con la genealogia: il risultato si registra con i suoi
// operandi (nomi topologici calcolati quando servono, cad_element_names) e gli
// avvisi della risoluzione dei riferimenti (ambigui) vanno nell'esito.
void buildGeometry(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    synchronizeSketchPlane(body, sketches);
    body.deferredGeometry = false;
    body.buildDiagnostic = {};
    clearReferenceWarnings();
    body.referenceResolutions.clear();
    beginTopologyResolutionCapture();
    try { buildGeometryImpl(body, index, sketches, bodies); }
    catch (...) { endTopologyResolutionCapture(bodies); throw; }
    body.referenceResolutions = endTopologyResolutionCapture(bodies);
    if (!body.error.isEmpty() && !body.name.isEmpty() &&
        std::any_of(body.referenceResolutions.cbegin(),body.referenceResolutions.cend(),[](const auto &resolution) {
            return resolution.method == TopologyResolutionMethod::Missing ||
                   resolution.method == TopologyResolutionMethod::Ambiguous;
        }))
        body.error = QStringLiteral("Verificare «%1». %2").arg(body.name,body.error);
    if (!body.error.isEmpty() && body.buildDiagnostic.paths.isEmpty()) {
        auto context = featureDiagnosticContext(body, sketches, bodies);
        if (!body.buildDiagnostic.context.isEmpty())
            context.context.prepend(body.buildDiagnostic.context + QLatin1Char('\n'));
        body.buildDiagnostic = std::move(context);
    }
    if (body.forgeBody) registerFeatureGenealogy(body, index, sketches, bodies);
    QStringList warnings = takeReferenceWarnings();
    for (const auto &resolution : body.referenceResolutions)
        if (!resolution.warning.isEmpty() && !warnings.contains(resolution.warning)) warnings.append(resolution.warning);
    if (!warnings.isEmpty())
        body.notice = body.notice.isEmpty() ? warnings.join(QLatin1Char('\n')) : body.notice + QLatin1Char('\n') + warnings.join(QLatin1Char('\n'));
}

namespace {
void buildGeometryImpl(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    body.error.clear();
    body.notice.clear();
    body.forgeBody.reset();
    body.patternResults.clear();
    body.curve.reset();
    body.curves.clear();
    body.curveReferenceKeys.clear();
    body.datumValid = false;
    body.solid = false;
    if (body.suppressed) {
        // La soppressione bypassa anche gli input della feature: un appoggio
        // o un Pierce non piu' valido non deve interrompere la catena.
        const ExtrusionObject *previous = nullptr;
        for (int candidate = index - 1; candidate >= 0; --candidate)
            if (bodies.at(candidate).modelBodyId == body.modelBodyId) { previous = &bodies.at(candidate); break; }
        if (previous) {
            body.forgeBody = previous->forgeBody;
            body.curve = previous->curve;
            body.curves = previous->curves;
            body.curveReferenceKeys = previous->curveReferenceKeys;
            body.solid = previous->solid;
        }
        return;
    }
    for (int sketch : sketchesOf(body)) if (sketch>=0 && sketch<sketches.size())
        for (const auto &c : sketches.at(sketch).geometricConstraints)
            if (c.type==ConstraintType::Pierce && (!c.pierce || !c.pierce->error.isEmpty()
                || ForgeCad::constraintError(sketches.at(sketch),c)>1e-7)) {
                QPointF point;
                if (refPoint(sketches.at(sketch), c.first, point)) {
                    try {
                        body.buildDiagnostic.paths.append(QVector<QVector3D>{sketchToDisplay(point, sketches.at(sketch))});
                        body.buildDiagnostic.context = QStringLiteral("Punto del vincolo Pierce · %1").arg(sketches.at(sketch).name);
                    } catch (const std::logic_error &) {
                        // Un frame degenere non fornisce la posizione mondo del punto.
                    }
                }
                body.error=QStringLiteral("Vincolo Pierce non risolto nello schizzo %1: %2").arg(sketches.at(sketch).name,
                    c.pierce ? (c.pierce->error.isEmpty() ? QStringLiteral("punto fuori dalla superficie") : c.pierce->error) : QStringLiteral("riferimento mancante"));
                return;
            }
    // Gli agganci diretti dei ponti verificano i propri riferimenti durante
    // la risoluzione dei singoli estremi, come in anteprima.
    for (int index : sketchesOf(body)) {
        if (body.feature == BodyFeature::SpatialSketch || index < 0 || index >= sketches.size()) continue;
        const auto &sketch = sketches.at(index);
        QString error = sketch.referenceError;
        for (const auto &link : sketch.linkedReferences)
            if (!link || !link->error.isEmpty()) error = link ? link->error : QStringLiteral("riferimento mancante");
        if (!error.isEmpty()) {
            body.error = QStringLiteral("Riferimento associativo non risolto nello schizzo %1: %2").arg(sketch.name, error);
            return;
        }
    }
    for (int sketch : sketchesOf(body)) if (sketch >= 0 && sketch < sketches.size() && !sketches.at(sketch).supportError.isEmpty()) {
        body.error = QStringLiteral("Appoggio non risolto nello schizzo %1: %2").arg(sketches.at(sketch).name, sketches.at(sketch).supportError);
        return;
    }
    const auto operand = [&](int i) -> const ExtrusionObject * {
        return i >= 0 && i < index && i < bodies.size() ? &bodies.at(i) : nullptr;
    };
    const auto sketch = [&](int i) -> const SketchObject * { return i >= 0 && i < sketches.size() ? &sketches.at(i) : nullptr; };
    try {
        if (body.operation >= 0) {
            const ExtrusionObject *first = operand(body.firstBody), *second = operand(body.secondBody);
            if (!first || !second) {
                body.error = QStringLiteral("Operandi della booleana non validi.");
                return;
            }
            // Per molte copie l'unione sequenziale ricostruirebbe A a ogni
            // strumento. Riusare l'albero bilanciato delle ripetizioni per
            // unire prima gli strumenti, mantenendone la genealogia esatta.
            if (body.operation == int(BooleanOperation::Union) && !body.booleanTools.isEmpty()) {
                std::vector<ForgeBody> tools;
                for (int tool : QVector<int>{body.secondBody} + body.booleanTools) {
                    const auto *other = operand(tool);
                    if (!other || !other->forgeBody || !other->solid) {
                        body.error = QStringLiteral("Strumento della booleana non valido: %1.")
                            .arg(other ? other->name : QString::number(tool));
                        return;
                    }
                    tools.push_back(other->forgeBody);
                }
                const auto combined = forgePatternBodies(tools, &body.error);
                if (combined) body.forgeBody = forgeBoolean(first->forgeBody, combined, BooleanOperation::Union, &body.error);
                if (body.forgeBody) {
                    body.solid = !body.forgeBody->isSheet();
                    return;
                }
                // Un contatto tollerante puo' dipendere dall'ordine: mantenere
                // il percorso storico anche come ripiego e diagnostica per corpo.
                body.error.clear();
            }
            // Intersezione e differenza conservano l'ordine degli strumenti.
            body.forgeBody = ForgeCad::forgeBoolean(first->forgeBody, second->forgeBody, BooleanOperation(body.operation), &body.error);
            if (!body.forgeBody) body.error = QStringLiteral("Con \"%1\": %2").arg(second->name, body.error);
            for (int tool : body.booleanTools) {
                if (!body.forgeBody) break;
                const ExtrusionObject *other = operand(tool);
                if (!other) {
                    body.forgeBody.reset();
                    body.error = QStringLiteral("Uno degli strumenti della booleana non esiste piu'.");
                    break;
                }
                body.forgeBody = ForgeCad::forgeBoolean(body.forgeBody, other->forgeBody, BooleanOperation(body.operation), &body.error);
                if (!body.forgeBody) body.error = QStringLiteral("Con \"%1\": %2").arg(other->name, body.error);
            }
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        switch (body.feature) {
        case BodyFeature::Transform: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base || !isShapeBody(*base)) {
                body.error = QStringLiteral("Il corpo da spostare non esiste piu' o non ha geometria.");
                return;
            }
            if (assemblyInstance(body)) {
                body.forgeBody = base->forgeBody;
                body.solid = base->solid;
                return;
            }
            body.forgeBody = ForgeCad::forgeMoveBody(base->forgeBody, body.move, body.firstBody, index, sketches, bodies, &body.error);
            body.solid = base->solid && hasGeometry(body);
            return;
        }
        case BodyFeature::VolumetricStructure: {
            const auto *base = operand(body.firstBody);
            if (!base || !base->forgeBody || base->forgeBody->isSheet()) {
                body.error = QStringLiteral("La struttura volumetrica richiede un solido di partenza.");
                return;
            }
            const auto prepared = prepareVolumeStructure(Kernel::RayFaceIndex(*base->forgeBody).bounds, body.volumeStructure);
            body.forgeBody = Kernel::publishBody(prepared.build(*base->forgeBody));
            body.solid = true;
            return;
        }
        case BodyFeature::Scale: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base) {
                body.error = QStringLiteral("Il corpo da scalare non esiste piu'.");
                return;
            }
            body.forgeBody = ForgeCad::forgeScale(base->forgeBody, body.scaleFactor, body.scaleCenterMode, body.scaleCenter, &body.error);
            body.solid = base->solid && hasGeometry(body);
            return;
        }
        case BodyFeature::Draft: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base || !isShapeBody(*base)) {
                body.error = QStringLiteral("Il corpo da sformare non esiste piu'.");
                return;
            }
            ForgeCad::ResolvedRef neutral;
            if (!ForgeCad::resolveGeometryRef(body.draftNeutral, index, sketches, bodies, neutral, &body.error)) return;
            if (!neutral.hasPlane) { body.error = QStringLiteral("Scegli un piano neutro o una faccia piana."); return; }
            body.forgeBody = ForgeCad::forgeDraft(base->forgeBody, body.offsetFaces, neutral.point,
                neutral.direction * (body.draftReverse ? -1.0 : 1.0), body.draftAngle, &body.error, body.draftConstantRadius);
            if (body.forgeBody && body.deleteComponent>=0) {
                const auto parts=draftComponents(body,index,bodies);
                body.forgeBody=parts.value(body.deleteComponent);
                if (!body.forgeBody)
                    body.error=QStringLiteral("La componente %1 dello sformo non esiste più.").arg(body.deleteComponent+1);
            }
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        case BodyFeature::Thicken: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base || !isShapeBody(*base)) {
                body.error = QStringLiteral("La superficie da ispessire non esiste piu'.");
                return;
            }
            ForgeCad::Kernel::Vec3 direction;
            const ForgeCad::Kernel::Vec3 *along = nullptr;
            if (body.thickenDirection.kind >= 0) {
                ForgeCad::ResolvedRef resolved;
                if (!ForgeCad::resolveGeometryRef(body.thickenDirection, index, sketches, bodies, resolved, &body.error)) return;
                if (!resolved.hasLine && !resolved.hasPlane) {
                    body.error = QStringLiteral("La direzione dello spessore deve essere una retta, un asse, un piano o una faccia piana.");
                    return;
                }
                direction = resolved.direction;  // retta: la sua direzione; piano: la normale
                along = &direction;
            }
            body.forgeBody = ForgeCad::forgeThicken(base->forgeBody, body.offsetFaces, body.distance, body.thickenSide, along, &body.error, &body.buildDiagnostic);
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        case BodyFeature::SurfaceTools: buildSurfaceTool(body,index,sketches,bodies);return;
        case BodyFeature::SpatialSketch: {
            body.curves=buildSpatialSketch(body.spatialSketch, &body.error, index, sketches, bodies);
            if(!body.curves.isEmpty())body.curve=body.curves.first();
            return;
        }
        case BodyFeature::ExtractedCurve: {
            body.curves = extractCurves3D(body.curveExtraction, index, sketches, bodies, &body.error);
            if (!body.curves.isEmpty()) body.curve = body.curves.first();
            return;
        }
        case BodyFeature::ProjectedCurve: {
            if (body.projectionMode == 1) {
                body.curves = forgeSketchProjectedCurves(body, index, sketches, bodies, &body.error, &body.notice, &body.curveReferenceKeys);
                if (!body.curves.isEmpty()) body.curve = body.curves.first();
                return;
            }
            if (body.projectionMode != 0) {
                body.error = QStringLiteral("Modalita' di curva proiettata non riconosciuta.");
                return;
            }
            const ExtrusionObject *base = operand(body.firstBody);
            const SketchObject *profile = sketch(body.sketchIndex);
            if (!base || !isShapeBody(*base)) {
                body.error = QStringLiteral("Il corpo su cui proiettare non esiste piu'.");
                return;
            }
            if (!profile) {
                body.error = QStringLiteral("Lo schizzo da proiettare non esiste piu'.");
                return;
            }
            body.curves = ForgeCad::forgeProjectedCurves(base->forgeBody, *profile, body.projectionReverse, &body.error, &body.notice);
            if (!body.curves.isEmpty()) body.curve = body.curves.first();
            return;
        }
        case BodyFeature::Shell: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base || !isShapeBody(*base) || !base->solid) {
                body.error = QStringLiteral("Il solido da svuotare non esiste piu' o non e' un solido.");
                return;
            }
            body.forgeBody = ForgeCad::forgeShell(base->forgeBody, body.offsetFaces, body.distance, &body.error);
            body.solid = hasGeometry(body);
            return;
        }
        case BodyFeature::Thread: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base || !isShapeBody(*base) || !base->solid) {
                body.error = QStringLiteral("Il solido da filettare non esiste piu' o non e' un solido.");
                return;
            }
            // Le posizioni derivate non devono sostituire il riferimento
            // all'intero schizzo nella storia, neppure dopo il primo calcolo.
            const bool whole = wholeThreadSketch(body.thread);
            ThreadParameters expanded;
            if (whole) expanded = body.thread;
            auto &parameters = whole ? expanded : body.thread;
            body.error = resolveThreadCenters(parameters, index, sketches, bodies);
            if (!body.error.isEmpty()) return;
            if (whole && parameters.centers.isEmpty()) {
                body.forgeBody = base->forgeBody;
                body.solid = true;
                body.notice = QStringLiteral("Schizzo senza punti. Il gruppo si aggiornerà quando aggiungi un punto.");
                return;
            }
            const auto *source = whole ? &sketches.at(parameters.centers.first().source.index) : nullptr;
            body.forgeBody = ForgeCad::forgeThread(base->forgeBody, parameters, &body.error, source, &body.notice,
                                                    index, sketches, bodies);
            body.solid = hasGeometry(body);
            return;
        }
        case BodyFeature::DeleteFace: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base || !isShapeBody(*base)) {
                body.error = QStringLiteral("Il corpo da cui togliere le facce non esiste piu' o non ha geometria.");
                return;
            }
            body.forgeBody = ForgeCad::forgeDeleteFaces(base->forgeBody, body.offsetFaces, &body.error, body.deleteComponent);
            body.solid = false;
            return;
        }
        case BodyFeature::SurfaceOffset: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base || !isShapeBody(*base)) {
                body.error = QStringLiteral("Il corpo dell'offset non esiste piu' o non ha geometria.");
                return;
            }
            body.forgeBody = ForgeCad::forgeOffsetFaces(base->forgeBody, body.offsetFaces, body.distance, &body.error, nullptr, body.offsetSew, &body.buildDiagnostic);
            body.solid = false;
            return;
        }
        case BodyFeature::Sew: {
            QVector<ForgeCad::ForgeBody> sheets;
            for (int input : QVector<int>{body.firstBody} + body.booleanTools) {
                const ExtrusionObject *sheet = operand(input);
                if (!sheet || !isShapeBody(*sheet)) {
                    body.error = QStringLiteral("Una delle superfici da cucire non esiste piu' o non ha geometria.");
                    return;
                }
                sheets.append(sheet->forgeBody);
            }
            body.forgeBody = ForgeCad::forgeSew(sheets, body.sewTolerance, body.sewSolid, &body.error, nullptr, &body.buildDiagnostic);
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        case BodyFeature::SheetTrim:
        case BodyFeature::SheetExtend: {
            const bool trim = body.feature == BodyFeature::SheetTrim;
            const ExtrusionObject *sheet = operand(body.firstBody);
            const ExtrusionObject *tool = trim && body.secondBody >= 0 ? operand(body.secondBody) : nullptr;
            const bool divide = trim && body.trimKeepAll;
            if (divide && (!sheet || !sheet->forgeBody || !sheet->forgeBody->isSheet())) {
                body.error = QStringLiteral("Scegli una superficie da dividere.");
                return;
            }
            if (divide && (body.trimBoth || !body.trimRegions.isEmpty() || !body.booleanTools.isEmpty()
                || body.firstBody == body.secondBody || (body.secondBody >= 0 && body.sketchIndex >= 0)
                || (body.trimProject && body.sketchIndex < 0))) {
                body.error = QStringLiteral("Scegli un solo strumento valido per dividere la superficie.");
                return;
            }
            if (trim && !validTrimRemoval(body)) {
                body.error = QStringLiteral("Controlla le parti da eliminare.");
                return;
            }
            if (trim && body.trimSharedTool && !validSharedTrim(body)) {
                body.error = QStringLiteral("Controlla lo strumento e le parti selezionate.");
                return;
            }
            if (trim && body.trimSharedTool && body.trimBoth) {
                QVector<ForgeBody> targets;
                for (int i : QVector<int>{body.firstBody} + body.booleanTools) {
                    const auto *target = operand(i);
                    if (!target || !target->forgeBody) {
                        body.error = QStringLiteral("Una superficie da tagliare non è disponibile.");
                        return;
                    }
                    targets.append(target->forgeBody);
                }
                if (!tool || !tool->forgeBody) {
                    body.error = QStringLiteral("Scegli una superficie o un corpo come strumento da rifilare.");
                    return;
                }
                body.forgeBody = forgeTrimSharedBoth(targets, tool->forgeBody, body.trimRegions, body.trimRemove, &body.error);
                body.solid = body.forgeBody && !body.forgeBody->isSheet();
                return;
            }
            if (trim && !body.trimSharedTool && !body.trimRegions.isEmpty()) {
                QVector<ForgeCad::ForgeBody> operands;
                const QVector<int> indices = QVector<int>{body.firstBody, body.secondBody} + body.booleanTools;
                QSet<int> seen;
                for (int index : indices) {
                    const auto *source = operand(index);
                    if (seen.contains(index) || !source || !source->forgeBody) {
                        body.error = QStringLiteral("Una superficie del rifilo è duplicata o non ha geometria valida.");
                        return;
                    }
                    seen.insert(index);
                    operands.append(source->forgeBody);
                }
                body.forgeBody = ForgeCad::forgeTrimSurfaces(operands, body.trimRegions, body.trimBoth, &body.error, body.trimRemove);
                return;
            }
            if (!sheet) body.error = QStringLiteral("La superficie non esiste piu'.");
            else if (trim && body.secondBody >= 0 && !tool) body.error = QStringLiteral("Lo strumento del taglio non esiste piu'.");
            else if (trim) {
                const auto trimOne = [&](const ExtrusionObject *sheet, int group) -> ForgeBody {
                    ForgeBody result;
                    ForgeCad::ForgeBody cutter;
                    if (tool && tool->forgeBody) cutter = tool->forgeBody;
                    else if (tool && tool->feature == BodyFeature::DatumPlane && tool->datumValid) {
                        const SketchFrame &f = tool->datumFrame;
                        const ForgeCad::Kernel::Frame3 frame(
                            ForgeCad::Kernel::Vec3(f.origin[0], f.origin[1], f.origin[2]),
                            ForgeCad::Kernel::Vec3(f.normal[0], f.normal[1], f.normal[2]),
                            ForgeCad::Kernel::Vec3(f.xAxis[0], f.xAxis[1], f.xAxis[2]));
                        cutter = ForgeCad::forgeTrimPlaneTool(sheet->forgeBody, frame, &body.error);
                    }
                    else if (body.sketchIndex >= 0) {
                        const SketchObject *s = sketch(body.sketchIndex);
                        if (!s) body.error = QStringLiteral("Lo schizzo di taglio non esiste piu'.");
                        else if (body.trimProject) {
                            // Proiezione sulla prima faccia incontrata: niente lame, niente parte da scegliere.
                            result = ForgeCad::forgeProjectedCut(sheet->forgeBody, *s, divide ? 2 : body.projectionMode,
                                                                         body.projectionReverse, &body.error, &body.notice);
                            if (divide && result && result->faces().size() <= sheet->forgeBody->faces().size()) {
                                result.reset();
                                body.notice.clear();
                                body.error = QStringLiteral("La proiezione non divide alcuna faccia della superficie.");
                            }
                            return result;
                        }
                        else cutter = ForgeCad::forgeTrimSketchTool(sheet->forgeBody, *s, &body.error);
                    }
                    if (body.error.isEmpty() && ((tool || body.sketchIndex >= 0) && !cutter))
                        body.error = QStringLiteral("Lo strumento del taglio non ha geometria valida.");
                    if (body.error.isEmpty()) {
                        if (body.trimSharedTool) {
                            result = ForgeCad::forgeTrimSelected(sheet->forgeBody, cutter, body.trimPlane,
                                                                 body.trimRegions.at(group), &body.error, body.trimRemove);
                        } else if (body.trimBoth) {
                            if (!tool || !tool->forgeBody)
                                body.error = QStringLiteral("Il taglio reciproco richiede due corpi o superfici.");
                            else if (body.trimRemove) {
                                const auto &a = body.trimKeep, &b = body.trimToolKeep;
                                result = forgeTrimSurfaces({sheet->forgeBody, tool->forgeBody},
                                    {{{a.x, a.y, a.z}}, {{b.x, b.y, b.z}}}, true, &body.error, true);
                            } else result = ForgeCad::forgeTrimBoth(sheet->forgeBody, tool->forgeBody,
                                                                         body.trimKeep, body.trimToolKeep, &body.error);
                        } else if (divide) {
                            result = ForgeCad::forgeDivideSheet(sheet->forgeBody, cutter, body.trimPlane, &body.error);
                        } else {
                            result = ForgeCad::forgeTrimSheet(sheet->forgeBody, cutter, body.trimPlane,
                                                                     body.trimKeep, &body.error);
                        }
                    }
                    return result;
                };
                if (body.trimSharedTool) {
                    const auto targets = QVector<int>{body.firstBody} + body.booleanTools;
                    QVector<ForgeBody> results;
                    for (int i = 0; i < targets.size(); ++i) {
                        const auto *target = operand(targets[i]);
                        if (!target || !target->forgeBody) {
                            body.error = QStringLiteral("Il corpo da tagliare %1 non è disponibile.").arg(i + 1);
                            return;
                        }
                        auto result = trimOne(target, i);
                        if (!result) {
                            body.error = QStringLiteral("%1: %2").arg(target->name, body.error);
                            return;
                        }
                        results.append(std::move(result));
                    }
                    body.forgeBody = forgeCollectTrim(results, &body.error);
                } else body.forgeBody = trimOne(sheet, 0);
                body.solid = body.forgeBody && !body.forgeBody->isSheet();
            }
            else body.forgeBody = ForgeCad::forgeExtendSheet(sheet->forgeBody, body.blendEdges, body.blendSize, body.extendLinear, &body.error);
            return;
        }
        case BodyFeature::Blend: {
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base) {
                body.error = QStringLiteral("Il corpo da raccordare non esiste piu'.");
                return;
            }
            // Gli ID dei riferimenti valgono se gli spigoli sono stati scelti su questa base.
            const bool sameState = body.blendBaseFeature != 0 && body.blendBaseFeature == base->featureId;
            body.forgeBody = ForgeCad::forgeBlend(base->forgeBody, body.blendEdges, body.blendSize, body.blendChamfer, &body.error, body.chamferSpec,
                                                  sameState);
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        case BodyFeature::Primitive:
            body.forgeBody = ForgeCad::forgePrimitive(body.primitive, &body.error);
            body.solid = hasGeometry(body);
            return;
        case BodyFeature::Helix: {
            if (body.helix.source == 0) {
                const SketchObject *s = sketch(body.sketchIndex);
                if (!s) body.error = QStringLiteral("Lo schizzo della base dell'elica non esiste piu'.");
                else {
                    ForgeCad::HelixBase base;
                    if (ForgeCad::helixBaseFromSketch(*s, body.helix.curve, base, &body.error))
                        body.curve = ForgeCad::helixCurve(body.helix, base, &body.error);
                }
            } else {
                const ExtrusionObject *b = operand(body.firstBody);
                if (!b || !isShapeBody(*b)) body.error = QStringLiteral("Il corpo della base dell'elica non esiste piu'.");
                else body.curve = ForgeCad::forgeBodyHelix(*b->forgeBody, body.helix, &body.error);
            }
            return;
        }
        case BodyFeature::Sweep: {
            const SketchObject *profile = sketch(body.sketchIndex);
            if (!profile && body.sweepProfileRef.kind < 0) {
                body.error = QStringLiteral("Lo schizzo del profilo non esiste piu'.");
                return;
            }
            std::vector<ForgeCad::Kernel::PathSegment> path;
            if (body.sweepPathRef.kind >= 0) {
                if (!geometryRefPath(body.sweepPathRef, index, sketches, bodies, path, &body.error)) return;
            } else if (body.sweepPath == 0) {
                const SketchObject *pathSketch = sketch(body.pathSketch);
                if (!pathSketch) {
                    body.error = QStringLiteral("Lo schizzo del percorso non esiste piu'.");
                    return;
                }
                if (body.sweepProfileRef.kind < 0 && body.pathSketch == body.sketchIndex) {
                    body.error = QStringLiteral("Profilo e percorso devono stare in schizzi diversi.");
                    return;
                }
                SketchPathRef selection{body.pathSketch, body.pathSegments, body.pathCurves};
                const SketchObject selected = ForgeCad::sketchPathSubset(*pathSketch, selection);
                if (!ForgeCad::sketchPath(selected, path, &body.error)) return;
            } else {
                const ExtrusionObject *curve = operand(body.firstBody);
                if (!curve || !curve->curve) {
                    body.error = QStringLiteral("La curva del percorso non esiste piu' o non e' valida.");
                    return;
                }
                path = ForgeCad::curvePath(curve->curve);
            }
            if (std::any_of(path.begin(), path.end(), [](const auto &piece) { return piece.curve && Kernel::isImplicitSketchProjection(*piece.curve); })) {
                body.error = QStringLiteral("Lo sweep lungo una curva proiettata implicita richiederebbe un'approssimazione NURBS non autorizzata.");
                return;
            }
            if (body.sweepProfileRef.kind >= 0) {
                std::vector<ForgeCad::Kernel::PathSegment> section;
                if (!geometryRefPath(body.sweepProfileRef, index, sketches, bodies, section, &body.error)) return;
                body.forgeBody = ForgeCad::forgeSweep(section, path, body.sweepMode, &body.error, body.sweepSurface);
            } else {
                path = ForgeCad::alignPath(path, *profile);
                body.forgeBody = ForgeCad::forgeSweep(*profile, path, body.sweepMode, &body.error, body.sweepSurface);
            }
            // Una superficie non si fonde con i solidi.
            if (!body.sweepSurface) body.forgeBody = ForgeCad::forgeMergeFeatureResult(body, body.forgeBody, index, bodies, &body.error);
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        case BodyFeature::Loft: {
            body.forgeBody = ForgeCad::forgeReferencedLoft(body,index,sketches,bodies,&body.error);
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        case BodyFeature::Ruled: {
            // Le due catene dai riferimenti, ognuno usato per intero.
            std::vector<ForgeCad::Kernel::PathSegment> chains[2];
            const QVector<GeometryRef> *refs[2] = {&body.ruledFirst, &body.ruledSecond};
            for (int k = 0; k < 2; ++k) {
                if (refs[k]->isEmpty()) {
                    body.error = k == 0 ? QStringLiteral("Scegli la prima curva.") : QStringLiteral("Scegli la seconda curva.");
                    return;
                }
                for (const GeometryRef &ref : *refs[k]) {
                    std::vector<ForgeCad::Kernel::PathSegment> pieces;
                    QString reason;
                    if (!ForgeCad::geometryRefPath(ref, index, sketches, bodies, pieces, &reason)) {
                        body.error = QStringLiteral("%1: %2.").arg(k == 0 ? QStringLiteral("Prima curva") : QStringLiteral("Seconda curva"), reason);
                        return;
                    }
                    chains[k].insert(chains[k].end(), pieces.begin(), pieces.end());
                }
            }
            QVector<QPair<ForgeCad::ForgeBody, EdgePoint>> startFaces, endFaces;
            const QVector<GeometryRef> *faceRefs[2] = {&body.loftStartFaces, &body.loftEndFaces};
            for (int side = 0; side < 2; ++side)
                for (const GeometryRef &ref : *faceRefs[side]) {
                    if ((side == 0 ? body.loftStartContinuity : body.loftEndContinuity) != 3) continue;
                    if (ref.kind != 5 || ref.index < 0 || ref.index >= index || !bodies.at(ref.index).forgeBody) {
                        body.error = QStringLiteral("Una faccia tangente della superficie non esiste piu'."); return;
                    }
                    (side == 0 ? startFaces : endFaces).append({bodies.at(ref.index).forgeBody, ref.point});
                }
            body.forgeBody = ForgeCad::forgeRuledSurface(chains[0], chains[1], &body.error, body.loftStartContinuity,
                                                       body.loftEndContinuity, body.loftStartInfluence, body.loftEndInfluence,
                                                       startFaces, endFaces, body.loftStartReverse, body.loftEndReverse);
            body.solid = false;
            return;
        }
        case BodyFeature::BoundarySurface:
        case BodyFeature::FillSurface: {
            std::vector<ForgeCad::Kernel::BoundaryProfile> profiles;
            if (!body.boundaryProfiles.isEmpty() && body.boundaryProfiles.size() != body.planarRefs.size()) {
                body.error = QStringLiteral("Numero di profili diverso dalle curve del contorno.");
                return;
            }
            const auto paths = [&](const QVector<GeometryRef> &refs, const QString &what, std::vector<ForgeCad::Kernel::PathSegment> &segments) {
                for (int i = 0; i < refs.size(); ++i) {
                    const auto &ref = refs[i];
                    std::vector<ForgeCad::Kernel::PathSegment> pieces;
                    QString reason;
                    if (!ForgeCad::geometryRefPath(ref, index, sketches, bodies, pieces, &reason)) {
                        body.error = QStringLiteral("%1: %2.").arg(what, reason);
                        return false;
                    }
                    appendDistinctSegments(segments, pieces);
                    if (body.feature == BodyFeature::BoundarySurface && !body.boundaryProfiles.isEmpty())
                        profiles.resize(segments.size(), body.boundaryProfiles[i]);
                }
                return true;
            };
            std::vector<ForgeCad::Kernel::PathSegment> boundary, guides;
            const bool patch = body.feature == BodyFeature::BoundarySurface;
            auto contour = body.planarRefs;
            auto supports = body.ruledSecond;
            if (patch) locateBridgeBoundary(contour, supports, index, sketches, bodies);
            if (!paths(contour, QStringLiteral("Curva del contorno"), boundary)) return;
            if (patch) {
                bool constrained = std::any_of(profiles.begin(), profiles.end(), [](const auto &p) { return p.continuity == 1; });
                const bool inherit = profiles.empty() || std::any_of(profiles.begin(), profiles.end(), [](const auto &p) { return p.continuity < 0; });
                for (int i = 0; inherit && i < body.ruledSecond.size(); ++i) {
                    const int order = body.fillFaceContinuities.value(i, -1);
                    if ((order < 0 ? body.fillContinuity : order) > 0) constrained = true;
                }
                if (!constrained) {
                    body.forgeBody = ForgeCad::forgeBoundarySurface(boundary, &body.error);
                    body.solid = false;
                    return;
                }
            } else if (!paths(body.ruledFirst, QStringLiteral("Curva guida"), guides)) return;
            QVector<QPair<ForgeCad::ForgeBody, EdgePoint>> contacts;
            for (const GeometryRef &ref : std::as_const(supports)) {
                if (ref.kind != 5 || ref.index < 0 || ref.index >= index || ref.index >= bodies.size() || !bodies.at(ref.index).forgeBody) {
                    body.error = QStringLiteral("Una faccia adiacente non esiste piu'.");
                    return;
                }
                contacts.append({bodies.at(ref.index).forgeBody, ref.point});
            }
            body.forgeBody = ForgeCad::forgeFillSurface(boundary, guides, contacts, body.fillContinuity, body.fillInfluence,
                                                        body.fillGuideWeight, &body.error, &body.notice, body.fillFaceInfluences, body.fillShapeFace, body.fillShapeWeight, body.fillFaceContinuities, patch, profiles);
            body.solid = false;
            return;
        }
        case BodyFeature::PlanarSurface: {
            if (body.planarRefs.isEmpty()) {
                const SketchObject *s = sketch(body.sketchIndex);
                if (!s) {
                    body.error = QStringLiteral("Lo schizzo della superficie planare non esiste piu'.");
                    return;
                }
                body.forgeBody = ForgeCad::forgePlanarSketch(*s, &body.error);
            } else {
                std::vector<ForgeCad::Kernel::PathSegment> segments;
                // Una presa storica può essere fuori dal piano attuale.
                // Conservare la nuova quota solo a coperchio riuscito.
                auto refs = body.planarRefs;
                for (auto &ref : refs) {
                    identifyEndProfile(ref, index, sketches, bodies);
                    std::vector<ForgeCad::Kernel::PathSegment> pieces;
                    QString reason;
                    if (!ForgeCad::geometryRefPath(ref, index, sketches, bodies, pieces, &reason)) {
                        body.error = QStringLiteral("Bordo della superficie planare: %1.").arg(reason);
                        return;
                    }
                    appendDistinctSegments(segments, pieces);
                }
                body.forgeBody = ForgeCad::forgePlanarCurves(segments, &body.error);
                if (body.forgeBody && body.error.isEmpty()) body.planarRefs = std::move(refs);
            }
            body.solid = false;
            return;
        }
        case BodyFeature::Imported: {
            if (body.importData.isEmpty()) {
                // Documento del formato 8 (B-rep OpenCASCADE, non piu' letto).
                body.error = QStringLiteral("Il corpo va importato di nuovo da %1 (documento di una versione precedente).").arg(body.importSource);
                return;
            }
            body.forgeBody = ForgeCad::forgeImported(body.importData, &body.error);
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        case BodyFeature::Pattern: {
            if (body.patternComponent > 0) {
                const auto *source = operand(body.firstBody);
                if (!source || source->feature != BodyFeature::Pattern || !source->error.isEmpty()
                    || body.patternComponent - 1 >= source->patternResults.size()
                    || !source->patternResults.at(body.patternComponent - 1)
                    || (source->patternComponent == 0 && source->patternResults.at(body.patternComponent - 1) == source->forgeBody)) {
                    body.error = QStringLiteral("La componente %1 della ripetizione non esiste piu'.").arg(body.patternComponent + 1);
                    return;
                }
                body.forgeBody = source->patternResults.at(body.patternComponent - 1);
                body.solid = !body.forgeBody->isSheet();
                return;
            }
            const ExtrusionObject *base = operand(body.firstBody);
            if (!base || !isShapeBody(*base)) {
                body.error = QStringLiteral("Il corpo da ripetere non esiste piu' o non ha geometria.");
                return;
            }
            std::vector<ForgeCad::Kernel::Transform3> placements;
            if (body.pattern.variations.isEmpty() &&
                !ForgeCad::patternPlacements(body.pattern, index, sketches, bodies, placements, &body.error, body.firstBody)) return;
            if (!body.pattern.variations.isEmpty()) {
                body.forgeBody = forgeVariablePattern(body, index, sketches, bodies, &body.error);
            } else if (body.pattern.featureOnly) {
                if (!ForgeCad::patternFeatureSupported(*base)) {
                    body.error = QStringLiteral("Scegli un'unione, una differenza o un'estrusione, rivoluzione o sweep solido che si unisce o sottrae.");
                    return;
                }
                // Lo strumento della booleana (o l'estrusione che si unisce o
                // sottrae) ripetuto, l'operazione una volta sola.
                ForgeCad::ForgeBody target, tool;
                BooleanOperation operation = BooleanOperation::Union;
                const auto uniteBodies = [&](QVector<int> list) -> ForgeCad::ForgeBody {
                    ForgeCad::ForgeBody united;
                    for (int i : list) {
                        const ExtrusionObject *b = operand(i);
                        if (!b || !b->forgeBody) return nullptr;
                        united = united ? ForgeCad::forgeBoolean(united, b->forgeBody, BooleanOperation::Union, &body.error) : b->forgeBody;
                        if (!united) return nullptr;
                    }
                    return united;
                };
                if (base->operation == 0 || base->operation == 2) {
                    const ExtrusionObject *first = operand(base->firstBody);
                    target = first ? first->forgeBody : nullptr;
                    tool = uniteBodies(QVector<int>{base->secondBody} + base->booleanTools);
                    operation = BooleanOperation(base->operation);
                } else if (mergingFeature(*base) && base->mergeOperation != 0 && !base->mergeBodies.isEmpty()) {
                    ExtrusionObject plain = *base;
                    plain.mergeOperation = 0;
                    plain.mergeProbe = false;
                    buildGeometry(plain, body.firstBody, sketches, bodies);
                    if (!plain.forgeBody) {
                        body.error = plain.error;
                        if (body.error.isEmpty()) body.error = QStringLiteral("Lo strumento della funzione non ha geometria valida.");
                        return;
                    }
                    tool = plain.forgeBody;
                    target = uniteBodies(base->mergeBodies);
                    operation = base->mergeOperation == 2 ? BooleanOperation::Difference : BooleanOperation::Union;
                }
                if (!target || !tool) {
                    if (body.error.isEmpty())
                        body.error = QStringLiteral("Gli operandi della funzione da ripetere non hanno geometria valida.");
                    return;
                }
                bool includeOriginal = body.pattern.kind < 3 && !body.pattern.excluded.contains(0);
                if (body.secondBody >= 0) {
                    const auto *current = operand(body.secondBody);
                    if (!current || !current->forgeBody || current->modelBodyId != base->modelBodyId || body.secondBody <= body.firstBody) {
                        body.error = QStringLiteral("Il corpo di destinazione della funzione non e' valido."); return;
                    }
                    if (!includeOriginal) {
                        body.error = QStringLiteral("L'originale appartiene a una funzione precedente: non si puo' escludere mantenendo le lavorazioni successive."); return;
                    }
                    target = current->forgeBody;
                    includeOriginal = false; // gia' presente nel risultato delle lavorazioni successive
                    if (placements.empty()) { body.forgeBody = target; return; }
                }
                body.forgeBody = ForgeCad::forgePatternFeature(target, tool, operation, placements, &body.error, includeOriginal);
            } else {
                body.forgeBody = ForgeCad::forgePattern(base->forgeBody, placements, body.pattern.kind < 3 && (body.pattern.kind != 2 || body.pattern.keepOriginal) && !body.pattern.excluded.contains(0), &body.error);
            }
            if (body.forgeBody && (body.patternComponent == 0
                || (body.patternComponent < 0 && hasDerivedPatternResults(index, bodies)))) {
                body.patternResults = ForgeCad::forgePatternComponents(body.forgeBody, &body.error);
                // Per copie disgiunte gli slot seguono i numeri originali,
                // inclusi i buchi delle esclusioni: le lavorazioni su un'altra
                // occorrenza non vengono spostate alla copia successiva.
                if (body.pattern.kind < 3 && !body.pattern.featureOnly && !body.patternResults.isEmpty()) {
                    QString splitError;
                    const int perInstance = ForgeCad::forgePatternComponents(base->forgeBody, &splitError).size();
                    const int total = body.pattern.kind == 2 ? 2 : body.pattern.count * (body.pattern.kind == 0 ? body.pattern.count2 : 1);
                    QVector<int> active;
                    for (int i = 0; i < total; ++i)
                        if (!body.pattern.excluded.contains(i)
                            && (i != 0 || body.pattern.kind != 2 || body.pattern.keepOriginal)) active.append(i);
                    if (perInstance > 0 && body.patternResults.size() == perInstance * active.size()) {
                        QVector<ForgeCad::ForgeBody> resultSlots(total * perInstance);
                        int part = 0;
                        for (int occurrence : active)
                            for (int c = 0; c < perInstance; ++c) resultSlots[occurrence * perInstance + c] = body.patternResults.at(part++);
                        body.patternResults = std::move(resultSlots);
                    }
                }
                // I consumatori dei documenti precedenti al codec55 usano
                // l'intero aggregato, inclusi i suoi nomi topologici.
                if (body.patternComponent == 0) {
                    body.forgeBody.reset();
                    for (const auto &part : body.patternResults) if (part) { body.forgeBody = part; break; }
                }
            }
            body.solid = body.forgeBody && !body.forgeBody->isSheet();
            return;
        }
        case BodyFeature::DatumPlane: {
            ForgeCad::DatumHandle handle;
            body.datumValid = ForgeCad::computeDatum(body.datum, index, sketches, bodies, body.datumFrame, &body.error, &handle);
            if (body.datumValid && body.datum.hasOffsetPoint()) body.datum.distance = handle.distance;
            return;
        }
        case BodyFeature::Extrusion:
        case BodyFeature::Revolution: {
            const SketchObject *s = sketch(body.sketchIndex);
            if (!s) {
                body.error = QStringLiteral("Lo schizzo del corpo non esiste piu'.");
            } else if (body.feature == BodyFeature::Revolution) {
                if (body.revolveAxis == kRevolveAxisReference) {
                    // Asse scelto nella vista: una retta nel piano dello schizzo.
                    ForgeCad::ResolvedRef axis;
                    QPointF point, direction;
                    if (!ForgeCad::resolveGeometryRef(body.revolveAxisRef, index, sketches, bodies, axis, &body.error)) return;
                    if (!axis.hasLine) {
                        body.error = QStringLiteral("Il riferimento scelto come asse non e' una retta.");
                        return;
                    }
                    if (!ForgeCad::sketchLineFromWorld(*s, axis.point, axis.direction, point, direction, &body.error)) return;
                    body.forgeBody = ForgeCad::forgeRevolution(*s, point, direction, body.revolveAngle, &body.error, body.sketchRegions);
                } else {
                    body.forgeBody = ForgeCad::forgeRevolution(*s, body.revolveAxis, body.revolveAngle, &body.error, body.sketchRegions);
                }
                if (body.forgeBody && body.forgeBody->isSheet()) {
                    // Gli operandi di fusione non si applicano a un profilo aperto.
                    body.mergeOperation = 0;
                    body.mergeBodies.clear();
                } else if (body.forgeBody) {
                    body.forgeBody = ForgeCad::forgeMergeFeatureResult(body, body.forgeBody, index, bodies, &body.error);
                }
                body.solid = body.forgeBody && !body.forgeBody->isSheet();
            } else {
                body.forgeBody = ForgeCad::forgeExtrusionFeature(body, index, sketches, bodies, &body.error);
                body.solid = body.forgeBody && !body.forgeBody->isSheet();
            }
            return;
        }
        }
    } catch (const std::exception &failure) {
        body.error = QString::fromUtf8(failure.what());
    }
    if (body.error.isEmpty() && !hasGeometry(body)) body.error = QStringLiteral("Costruzione non riuscita.");
}
}  // namespace



void tessellateGeometry(const ExtrusionObject &body, int quality, BodyDisplay &display) {
    if (isDatumBody(body)) {
        display = {};  // disegnato come piano (drawDatumPlanes)
        display.quality = quality;
    } else if (body.curve) {
        ForgeCad::curveDisplay(*body.curve, quality, display);
        // Una polilinea per curva, nell'ordine di body.curves.
        for (int k = 1; k < body.curves.size(); ++k) {
            BodyDisplay more;
            ForgeCad::curveDisplay(*body.curves.at(k), quality, more);
            display.edges += more.edges;
        }
    } else if (body.forgeBody) {
        if (body.feature == BodyFeature::VolumetricStructure
            && isInterpolatedGyroid(body.volumeStructure.mode))
            ForgeCad::forgeTessellateFacetedSolid(*body.forgeBody, quality, display);
        else
            ForgeCad::forgeTessellate(*body.forgeBody, quality, display);
    } else display = {};
}

void tessellateForScene(const ExtrusionObject &body, int quality, BodyDisplay &display) {
    QString failure;
    try {
        tessellateGeometry(body, quality, display);
        return;
    } catch (const Kernel::OperationCancelled &) {
        throw;
    } catch (const std::bad_alloc &) {
        failure = QStringLiteral("memoria insufficiente");
    } catch (const std::exception &error) {
        failure = QString::fromUtf8(error.what());
    } catch (...) {
        failure = QStringLiteral("errore non previsto");
    }
    display = {};
    display.quality = quality; // tentativo concluso: si riprova solo a un'altra qualita'
    display.failure = failure.isEmpty() ? QStringLiteral("errore non previsto") : failure;
}

QString displayIssue(const BodyDisplay &display) {
    if (!display.failure.isEmpty()) return QStringLiteral("mesh non aggiornata (%1)").arg(display.failure);
    if (display.failedFaces == 1) return QStringLiteral("1 faccia non è visualizzata");
    if (display.failedFaces > 1) return QStringLiteral("%1 facce non sono visualizzate").arg(display.failedFaces);
    return {};
}

// Le copie separate di una ripetizione condividono la stessa mesh sulla
// GPU. Se le bounding box si toccano o si sovrappongono, il risultato
// booleano puo' avere facce diverse e resta la tassellazione finale.
// La geometria di misura rimane in coordinate mondo. Le trasformazioni
// rigide del kernel mantengono gli indici di facce e bordi del padre.
bool reuseInstanceMesh(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches,
                       const QVector<ExtrusionObject> &bodies, int quality) {
    if (!body.forgeBody || body.suppressed) return false;
    const int source = instanceSource(body,index,bodies);
    if (source < 0) return false;
    const auto &base = bodies.at(source).display;
    if (base.quality != quality || base.vertices.isEmpty()) return false;
    if (assemblyInstance(body)) {
        body.display = base;
        return true;
    }
    Kernel::Transform3 pose;
    const auto *stage = &body;
    while (!assemblyInstance(*stage)) {
        if (!stage->suppressed) {
            Kernel::Transform3 step;
            QString why;
            if (!instancePose(stage->forgeBody,bodies.at(stage->firstBody).forgeBody,step) &&
                !assemblyPlacement(stage->move.mate,stage->firstBody,index,sketches,bodies,step,&why)) return false;
            pose = pose * step;
        }
        index = stage->firstBody;
        stage = &bodies.at(index);
    }
    auto display = assemblyDisplay(base,pose);
    display.rayIndex = std::make_shared<Kernel::RayFaceIndex>(*body.forgeBody);
    auto shared = std::make_shared<BodyDisplay>(base);
    shared->instancedBase.reset();
    shared->instanceTransforms.clear();
    display.instancedBase = std::move(shared);
    assemblyDisplay(base,pose,&display.instanceTransforms);
    body.display = std::move(display);
    return true;
}

void configurePatternInstances(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches,
                                      const QVector<ExtrusionObject> &bodies) {
    body.display.instancedBase.reset();
    body.display.instanceTransforms.clear();
    if (body.pattern.kind >= 3) return;
    if (body.operation >= 0 || body.feature != BodyFeature::Pattern || body.patternComponent >= 0 || body.pattern.featureOnly
        || !body.pattern.variations.isEmpty()
        || body.firstBody < 0 || body.firstBody >= index || body.firstBody >= bodies.size()) return;
    const BodyDisplay &base = bodies.at(body.firstBody).display;
    if (base.vertices.isEmpty()) return;
    std::vector<ForgeCad::Kernel::Transform3> placements;
    QString error;
    if (!ForgeCad::patternPlacements(body.pattern, index, sketches, bodies, placements, &error)) return;
    const bool keepOriginal = body.pattern.kind < 3 && (body.pattern.kind != 2 || body.pattern.keepOriginal) && !body.pattern.excluded.contains(0);
    QVector<QMatrix4x4> transforms;
    if (keepOriginal) transforms.append(QMatrix4x4());
    for (const ForgeCad::Kernel::Transform3 &t : placements) {
        const ForgeCad::Kernel::Vec3 p = t.translationPart();
        transforms.append(QMatrix4x4(
            float(t.matrix(0, 0)), float(t.matrix(0, 1)), float(t.matrix(0, 2)), float(p.x()),
            float(t.matrix(1, 0)), float(t.matrix(1, 1)), float(t.matrix(1, 2)), float(p.y()),
            float(t.matrix(2, 0)), float(t.matrix(2, 1)), float(t.matrix(2, 2)), float(p.z()),
            0.0f, 0.0f, 0.0f, 1.0f));
    }
    if (transforms.size() < 2) return;
    QVector3D lo = base.vertices.first(), hi = lo;
    for (const QVector3D &point : base.vertices) {
        lo.setX(qMin(lo.x(), point.x())); lo.setY(qMin(lo.y(), point.y())); lo.setZ(qMin(lo.z(), point.z()));
        hi.setX(qMax(hi.x(), point.x())); hi.setY(qMax(hi.y(), point.y())); hi.setZ(qMax(hi.z(), point.z()));
    }
    struct Bounds { QVector3D lo, hi; };
    QVector<Bounds> boxes;
    for (const QMatrix4x4 &matrix : transforms) {
        Bounds box;
        box.lo = QVector3D(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
        box.hi = -box.lo;
        for (int mask = 0; mask < 8; ++mask) {
            const QVector3D corner(mask & 1 ? hi.x() : lo.x(), mask & 2 ? hi.y() : lo.y(), mask & 4 ? hi.z() : lo.z());
            const QVector3D point = matrix.map(corner);
            box.lo.setX(qMin(box.lo.x(), point.x())); box.lo.setY(qMin(box.lo.y(), point.y())); box.lo.setZ(qMin(box.lo.z(), point.z()));
            box.hi.setX(qMax(box.hi.x(), point.x())); box.hi.setY(qMax(box.hi.y(), point.y())); box.hi.setZ(qMax(box.hi.z(), point.z()));
        }
        boxes.append(box);
    }
    const float tolerance = 1e-5f * qMax(1.0f, (hi - lo).length());
    for (int i = 0; i < boxes.size(); ++i)
        for (int j = i + 1; j < boxes.size(); ++j) {
            const bool separated = boxes.at(i).hi.x() < boxes.at(j).lo.x() - tolerance || boxes.at(j).hi.x() < boxes.at(i).lo.x() - tolerance
                || boxes.at(i).hi.y() < boxes.at(j).lo.y() - tolerance || boxes.at(j).hi.y() < boxes.at(i).lo.y() - tolerance
                || boxes.at(i).hi.z() < boxes.at(j).lo.z() - tolerance || boxes.at(j).hi.z() < boxes.at(i).lo.z() - tolerance;
            if (!separated) return;
        }
    auto shared = std::make_shared<BodyDisplay>(base);
    shared->instancedBase.reset();
    shared->instanceTransforms.clear();
    body.display.instancedBase = std::move(shared);
    body.display.instanceTransforms = std::move(transforms);
}


}

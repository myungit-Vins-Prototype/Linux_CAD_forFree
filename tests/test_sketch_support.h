#pragma once

// Incluso nel friend ViewportInteractionTest.
static void sketchSupportRegressions() {
    using namespace ForgeCad;
    using namespace Kernel;
    DocumentState state;
    ExtrusionObject base;
    base.feature = BodyFeature::Primitive; base.featureId = 101; base.modelBodyId = 1;
    base.name = QStringLiteral("Base appoggio");
    base.primitive.size[0] = base.primitive.size[1] = base.primitive.size[2] = 4;
    buildGeometry(base, 0, {}, {});
    require(base.forgeBody && base.error.isEmpty(), "base per appoggio nominato");
    FaceId top;
    for (FaceId face : base.forgeBody->faces())
        if (projectPoint(*base.forgeBody->face(face).surface, Vec3(2,2,4)).distance < 1e-10) top = face;
    require(top.valid(), "faccia superiore della base");
    SketchObject sketch;
    sketch.name = QStringLiteral("Profilo con appoggio"); sketch.plane = kFacePlane;
    sketch.frame.origin[2] = 4;
    sketch.segments = {{{1,1},{2,1}},{{2,1},{2,2}},{{2,2},{1,2}},{{1,2},{1,1}}};
    auto support = std::make_shared<GeometryRef>();
    support->kind = 5; support->index = 0; support->featureId = base.featureId;
    support->point = faceReference(*base.forgeBody, top, Vec3(2,2,4));
    require(!support->point.name.isEmpty(), "appoggio con nome genealogico");
    sketch.support = support; sketch.faceSource = base.name;
    ExtrusionObject consumer;
    consumer.featureId = 102; consumer.modelBodyId = 2; consumer.sketchIndex = 0;
    consumer.plane = kFacePlane; consumer.distance = 1; consumer.name = QStringLiteral("Estrusione del profilo");
    state.sketches = {sketch}; state.extrusions = {base,consumer};
    CadViewport view; view.loadDocument(state);
    auto moved = view.extrusions()[0]; moved.primitive.size[2] = 5;
    require(view.updateBody(0,moved).isEmpty() && view.sketches()[0].supportError.isEmpty()
            && std::abs(view.sketches()[0].frame.origin[2]-5) < 1e-12,
            "la stessa faccia nominata segue la modifica parametrica");
    auto missing = std::make_shared<GeometryRef>(*view.sketches_[0].support);
    missing->point.name = QStringLiteral("faccia.eliminata");
    view.sketches_[0].support = missing;
    moved = view.extrusions()[0]; moved.primitive.size[2] = 7;
    require(view.updateBody(0,moved).isEmpty(), "modifica della base con appoggio perso");
    require(!view.sketches()[0].supportError.isEmpty() && view.sketches()[0].frame.origin[2] == 5
            && !view.extrusions()[1].forgeBody && !view.extrusions()[1].error.isEmpty(),
            "nome perso: piano precedente conservato, nessun riaggancio per indice o geometria");
    GeometryRef xy; xy.kind = 1; xy.index = 0;
    require(view.changeSketchSupport(0,xy).isEmpty() && view.sketches()[0].plane == 0
            && !view.sketches()[0].support && view.extrusions()[1].plane == 0 && view.extrusions()[1].forgeBody,
            "cambio esplicito su XY aggiorna schizzo, definizione e geometria");
    view.undo();
    require(view.sketches()[0].plane == kFacePlane && view.extrusions()[1].plane == kFacePlane,
            "Undo ripristina entrambi i piani");
    view.redo();
    require(view.sketches()[0].plane == 0 && view.extrusions()[1].plane == 0, "Redo ripristina XY");
    QByteArray bytes; DocumentState decoded;
    require(encodeDocument(view.currentDocument(),bytes,false).isEmpty() && decodeDocument(bytes,decoded).isEmpty(),
            "codec dell'appoggio corretto senza cache");
    CadViewport reopened; reopened.loadDocument(decoded);
    require(reopened.rebuildAllFeatures() == 0 && reopened.sketches()[0].plane == 0
            && reopened.extrusions()[1].plane == 0 && reopened.extrusions()[1].forgeBody,
            "riapertura e rebuild conservano il piano scelto");
    auto legacy = *support; legacy.point.name.clear();
    ResolvedRef resolved; QString error;
    require(resolveSketchSupport(legacy,2,view.sketches(),view.extrusions(),resolved,&error) && resolved.hasPlane,
            "appoggi legacy senza nome ancora leggibili");

    // Due isole nate dallo stesso profilo conservano il nome del coperchio.
    // Una variazione di quota sposta il piano, compreso il punto sul bordo.
    {
        ExtrusionObject islands;
        islands.featureId = 191;
        islands.sketchIndex = 0;
        islands.distance = 5;
        SketchObject rectangles;
        rectangles.segments = {{{0,0},{4,0}},{{4,0},{4,4}},{{4,4},{0,4}},{{0,4},{0,0}},
                               {{8,0},{12,0}},{{12,0},{12,4}},{{12,4},{8,4}},{{8,4},{8,0}}};
        buildGeometry(islands,0,{rectangles},{});
        require(bool(islands.forgeBody),"due isole per appoggio traslato");
        const auto names=elementNamesOf(*islands.forgeBody);
        const auto caps=names->find(EntityKind::Face,"f191:cap.end");
        require(caps.size()==2,"due coperchi omonimi");
        GeometryRef ref;ref.kind=5;ref.index=0;ref.featureId=191;
        ref.point=faceReference(*islands.forgeBody,FaceId(caps.front()),Vec3(8,2,4));
        require(resolveSketchSupport(ref,1,{},{islands},resolved,&error) && resolved.hasPlane
                && distance(resolved.point,Vec3(8,2,5))<1e-12,"il bordo proiettato appartiene a un solo coperchio");
        ref.point.x=6;
        require(!resolveSketchSupport(ref,1,{},{islands},resolved,&error),"fra i coperchi nessuna associazione per vicinanza");
    }

    {
        auto old = sketch;
        old.support = std::make_shared<GeometryRef>(*support);
        old.support->point = faceReference(*base.forgeBody,top,Vec3(-10,0,4));
        refreshEdgeWitnesses(old,{base});
        const auto &p = old.support->point;
        require(p.name == support->point.name && p.subshape == top.index &&
                classifyPointOnFace(*base.forgeBody,top,Vec3(p.x,p.y,p.z),1e-9)==PointLocation::Inside &&
                resolveSketchSupport(*old.support,1,{},{base},resolved,&error) && resolved.face == top.index,
                "appoggio storico univoco riportato dentro il rifilo");
        SketchObject profile;
        for (double x : {-8.,4.})
            profile.segments << SketchSegment{{x,2},{x+4,2}} << SketchSegment{{x+4,2},{x+4,6}}
                             << SketchSegment{{x+4,6},{x,6}} << SketchSegment{{x,6},{x,2}};
        ExtrusionObject split;
        split.featureId=192;
        split.sketchIndex=0;
        split.distance=5;
        buildGeometry(split,0,{profile},{});
        require(bool(split.forgeBody),"appoggio diviso lontano dall'origine");
        for (int x : {-6,6}) {
            FaceHit hit;
            require(forgePickFace(*split.forgeBody,{float(x-1),4,7},{1,0,-2},hit) && hit.planar &&
                    distance(Vec3(hit.point[0],hit.point[1],hit.point[2]),Vec3(x,4,5))<1e-12,
                    "punto cliccato con raggio obliquo su ciascun frammento");
            auto &ref = *old.support;
            ref.featureId=192;
            ref.point=faceReference(*split.forgeBody,FaceId(hit.face),Vec3(hit.point[0],hit.point[1],hit.point[2]));
            require(ref.point.edgeIdentity && resolveSketchSupport(ref,1,{},{split},resolved,&error)
                    && resolved.face==hit.face,"il clic distingue le facce omonime");
            ref.point=faceReference(*split.forgeBody,FaceId(hit.face),Vec3(0,0,5));
            refreshEdgeWitnesses(old,{split});
            require(!old.support->point.edgeIdentity && !resolveSketchSupport(*old.support,1,{},{split},resolved,&error),
                    "appoggio storico ambiguo non riassegnato");
        }
    }

    // Due coperchi omonimi contrapposti. Il punto e' molto piu'
    // vicino a quello inferiore, ma lo schizzo era rivolto verso +Z.
    {
        auto box = base;
        box.forgeBody = std::make_shared<const Body>(*base.forgeBody);
        auto history = makeHistory({}, *box.forgeBody);
        FaceAliases labels(std::size_t(history.resultSize(EntityKind::Face)));
        for (FaceId id : box.forgeBody->faces()) {
            history.declareOrigins(EntityKind::Face, id.index, {});
            const auto &plane = static_cast<const Plane &>(*box.forgeBody->face(id).surface);
            if (std::abs(plane.frame().zDir().z()) > .99) labels[id.index] = {"cap.end"};
        }
        registerDeclaredHistory(box.forgeBody, {}, std::move(history), std::move(labels));
        registerFeatureGenealogy(box, 0, {}, {});
        auto ref = *support;
        ref.point = faceReference(*box.forgeBody, top, Vec3(2,2,4));
        ref.point.z = .1;
        SketchFrame saved;
        require(!ref.point.name.isEmpty() && !resolveSketchSupport(ref,1,{},{box},resolved,&error),
                "nessuna scelta fra lati opposti senza verso");
        require(resolveSketchSupport(ref,1,{},{box},resolved,&error,&saved) && resolved.face == top.index
                && distance(resolved.point, Vec3(2,2,4)) < 1e-12, "appoggio scelto per verso e contorno");
        ref.point.x = 6;
        require(!resolveSketchSupport(ref,1,{},{box},resolved,&error,&saved), "nessun appoggio fuori contorno");
    }

    auto legacyState = state;
    legacyState.sketches[0].support = std::make_shared<GeometryRef>(legacy);
    const auto legacyRoundTrip = [](const DocumentState &document, bool cache, bool preview = false, bool migrate = true) {
        QByteArray encoded;
        DocumentState result;
        DocumentReadLimits limits;
        limits.migrateLegacySketchSupports = migrate;
        require(encodeDocument(document, encoded, cache).isEmpty() && decodeDocument(encoded, result, limits, preview).isEmpty(),
                "round trip dell'appoggio legacy anonimo");
        return result;
    };
    auto migrated = legacyRoundTrip(legacyState, true);
    require(migrated.extrusions[0].cachedGeometry && migrated.sketches[0].support->point.name == support->point.name,
            "il B-rep originario prova il nome dell'appoggio prima di qualsiasi modifica");
    require(legacyState.sketches[0].support->point.name.isEmpty(), "la migrazione non muta l'appoggio originale condiviso");
    CadViewport migratedView;
    migratedView.loadDocument(migrated);
    const auto &migratedSupport = *migratedView.sketches()[0].support;
    require(migratedSupport.point.name == support->point.name
            && resolveSketchSupport(migratedSupport, 2, migratedView.sketches(), migratedView.extrusions(), resolved, &error)
            && resolved.hasPlane && distance(resolved.point, Vec3(2, 2, 4)) < 1e-12,
            "lo schizzo entra nella prima modifica sul punto esatto dell'appoggio nominato");
    auto larger = migratedView.extrusions()[0];
    larger.primitive.size[2] = 6;
    require(migratedView.updateBody(0, larger).isEmpty() && migratedView.sketches()[0].supportError.isEmpty()
            && std::abs(migratedView.sketches()[0].frame.origin[2] - 6) < 1e-12,
            "la prima modifica segue la faccia migrata quando il vecchio punto non è più sul piano");

    require(legacyRoundTrip(legacyState, false).sketches[0].support->point.name.isEmpty(),
            "senza B-rep in cache non si migra l'appoggio");
    require(legacyRoundTrip(legacyState, true, true).sketches[0].support->point.name.isEmpty(),
            "l'anteprima del file conserva il riferimento originale");
    require(legacyRoundTrip(legacyState, true, false, false).sketches[0].support->point.name.isEmpty(),
            "la lettura per tavole e revisioni conserva la definizione originale");
    auto onBoundary = legacyState;
    onBoundary.sketches[0].support = std::make_shared<GeometryRef>(legacy);
    onBoundary.sketches[0].support->point.x = 0;
    const auto ambiguous = legacyRoundTrip(onBoundary, true);
    require(ambiguous.extrusions[0].cachedGeometry && ambiguous.sketches[0].support->point.name.isEmpty(),
            "l'ID storico non basta se il punto sta sul bordo tra due facce");
    require(legacyRoundTrip(ambiguous, true).sketches[0].support->point.name.isEmpty(),
            "un nuovo salvataggio non nomina una scelta ambigua");
}

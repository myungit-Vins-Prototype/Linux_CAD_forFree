// Un riferimento nasce sul solido prima della modifica. Il nome del
// figlio è diverso e l'indice salvato punta intenzionalmente all'altro.
static void sketchSupportReferenceRegressions() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    const auto solid = [](const SketchObject &profile) {
        ExtrusionObject body;
        body.feature = BodyFeature::Extrusion;
        body.featureId = 9784;
        body.sketchIndex = 0;
        body.distance = 4.;
        QString error;
        body.forgeBody = forgeExtrusion(profile, body.distance, &error);
        require(body.forgeBody && error.isEmpty(), "estrusione dello schizzo diviso");
        registerFeatureGenealogy(body, 0, {profile}, {body});
        return body.forgeBody;
    };
    for (bool circular : {false, true}) {
        SketchObject s;
        s.storyId = 9783;
        if (circular) {
            CurveObject circle;
            circle.tool = DrawingTool::Circle;
            circle.controlPoints = {{0, 0}, {6, 0}};
            s.curves = {circle};
        } else s.segments = {{{0, 0}, {6, 0}}, {{6, 0}, {6, 5}}, {{6, 5}, {0, 5}}, {{0, 5}, {0, 0}}};
        const auto before = solid(s);
        const auto key = circular ? "f9784:side.C0.0" : "f9784:side.L0";
        const auto faces = elementNamesOf(*before)->find(EntityKind::Face, key);
        require(faces.size() == 1, "fianco unico del profilo di partenza");
        const FaceId face(faces.front());
        const auto p = [=](double t, double z) {
            return circular ? Vec3(6 * std::cos(t), 6 * std::sin(t), z) : Vec3(t, 0, z);
        };
        const auto top = [&](double t) {
            const auto point = p(t, 4.);
            for (auto e : faceBoundaryEdges(*before, face)) {
                const auto &edge = before->edge(e);
                if (projectPoint(*edge.curve, point, edge.range).distance < 1.e-9) return edgeReference(*before, e, point);
            }
            throw std::runtime_error("bordo superiore non trovato sul profilo iniziale");
        };
        const auto split = [&](int index, double t) {
            const auto at = p(t, 0.);
            require(splitSketchEntity(s, {int(circular), index}, {at.x(), at.y()}, 0.).error.isEmpty(),
                    "divisione del tratto del profilo");
        };
        if (circular) split(0, 0.);
        const auto cut = circular ? std::acos(-1.) : 3.;
        split(0, cut);
        const auto after = solid(s);
        const auto verify = [&](const Body &model, double t, bool ambiguous) {
            const auto point = p(t, 2.);
            const auto ref = faceReference(*before, face, point);
            TopologyReferenceResolution info;
            const auto f = resolveFaceReference(model, ref, 100., ReferenceState::Same, &info);
            if (ambiguous)
                require(!f.valid() && info.method == TopologyResolutionMethod::Ambiguous, "fianco al taglio ambiguo");
            else
                require(f.valid() && info.method == TopologyResolutionMethod::Name && info.candidates >= 2
                        && classifyPointOnFace(model, f, point, 1.e-9) == PointLocation::Inside, "fianco del tratto corretto");
            const auto e = resolveEdgeReference(model, top(t), 100., ReferenceState::Same, &info);
            if (ambiguous)
                require(!e.valid() && info.method == TopologyResolutionMethod::Ambiguous, "bordo al taglio ambiguo");
            else
                require(e.valid() && info.method == TopologyResolutionMethod::Name && info.candidates >= 2
                        && projectPoint(*model.edge(e).curve, p(t, 4.), model.edge(e).range).distance < 1.e-9,
                        "bordo composto del tratto corretto");
        };
        verify(*after, 1., false);
        verify(*after, 5., false);
        verify(*after, cut, true);
        const int child = circular ? 1 : 4;
        split(child, 4.);
        require(unlinkSketchSupport(s, {int(circular), child}).error.isEmpty(), "scollegamento dopo due divisioni");
        DocumentState state, loaded;
        state.sketches = {s};
        QByteArray bytes;
        require(encodeDocument(state, bytes, false).isEmpty() && decodeDocument(bytes, loaded).isEmpty(),
                "persistenza degli antenati del tratto");
        const auto finalBody = solid(loaded.sketches.front());
        verify(*finalBody, 5., false);
        verify(*finalBody, 4., true);
    }
    // Il rifilo elimina (2,4). Anche quando resta un solo discendente
    // il nome del padre non basta se il punto non appartiene al tratto.
    SketchObject sheet;
    sheet.storyId = 9783;
    sheet.segments = {{{0, 0}, {6, 0}}, {{2, -1}, {2, 1}}, {{4, -1}, {4, 1}}};
    sheet.constructionSegments = {1, 2};
    const auto full = solid(sheet);
    const auto faceAt = [&](double x) { return faceReference(*full, full->faces().front(), {x, 0, 2}); };
    const auto cut = trimSketchEntity(sheet, {0, 0}, {3, 0});
    require(cut.error.isEmpty() && sheet.segments.size() == 4, "due tratti dopo il rifilo con rette di costruzione");
    const auto trimmed = solid(sheet);
    TopologyReferenceResolution info;
    require(!resolveFaceReference(*trimmed, faceAt(3.), 100., ReferenceState::Same, &info).valid()
            && info.method == TopologyResolutionMethod::Missing, "nessun riaggancio nell'intervallo eliminato");
    removeSketchEntities(sheet, {0}, {});
    const auto one = solid(sheet);
    require(!resolveFaceReference(*one, faceAt(1.), 100., ReferenceState::Same, &info).valid()
            && info.method == TopologyResolutionMethod::Missing, "un solo superstite non basta per il riaggancio");
    require(resolveFaceReference(*one, faceAt(5.), 100., ReferenceState::Same, &info).valid()
            && info.method == TopologyResolutionMethod::Name, "il tratto finale conserva l'ascendenza");
    // Dopo la compattazione il nuovo ID non è l'indice dell'entità.
    require(splitSketchEntity(sheet, {0, 2}, {5, 0}, 0.).error.isEmpty(), "nuova divisione dopo cancellazione");
    const auto again = solid(sheet);
    require(!resolveFaceReference(*again, faceAt(5.), 100., ReferenceState::Same, &info).valid()
            && info.method == TopologyResolutionMethod::Ambiguous, "giunzione dopo compattazione");
    for (double x : {4.5, 5.5}) {
        const auto f = resolveFaceReference(*again, faceAt(x), 100., ReferenceState::Same, &info);
        require(f.valid() && info.method == TopologyResolutionMethod::Name
                && classifyPointOnFace(*again, f, {x, 0, 2}, 1.e-9) == PointLocation::Inside,
                "discendente dopo cancellazione e nuovo taglio");
    }
    const auto revolve = [](const SketchObject &profile) {
        ExtrusionObject body;
        body.feature = BodyFeature::Revolution;
        body.featureId = 9784;
        body.sketchIndex = 0;
        QString error;
        body.forgeBody = forgeRevolution(profile, QPointF(), QPointF(0, 1), 360., &error);
        require(body.forgeBody && error.isEmpty(), "rivoluzione del profilo");
        registerFeatureGenealogy(body, 0, {profile}, {body});
        return body.forgeBody;
    };
    SketchObject ring;
    ring.segments = {{{2, 0}, {8, 0}}, {{8, 0}, {8, 5}}, {{8, 5}, {2, 5}}, {{2, 5}, {2, 0}}};
    const auto annulus = revolve(ring);
    const auto roles = elementNamesOf(*annulus)->find(EntityKind::Face, "f9784:side.L0");
    require(roles.size() == 1, "anello iniziale");
    require(splitSketchEntity(ring, {0, 0}, {5, 0}, 0.).error.isEmpty(), "divisione del tratto radiale");
    const auto divided = revolve(ring);
    const auto radial = [&](double r) {
        return resolveFaceReference(*divided, faceReference(*annulus, FaceId(roles.front()), {0, 0, r}),
                                    100., ReferenceState::Same, &info);
    };
    const auto face = radial(7.);
    require(face.valid() && info.method == TopologyResolutionMethod::Name
            && classifyPointOnFace(*divided, face, {0, 0, 7}, 1.e-9) == PointLocation::Inside, "secondo anello della rivoluzione");
    require(!radial(5.).valid() && info.method == TopologyResolutionMethod::Ambiguous, "giunzione fra i due anelli");
}

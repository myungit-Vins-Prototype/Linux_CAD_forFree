static void bridgeThroughPartition() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;

    DocumentState state;
    state.version.documentId = QUuid::createUuid();
    ExtrusionObject sheet;
    sheet.feature = BodyFeature::Imported;
    sheet.name = QStringLiteral("Lamina");
    sheet.importSource = QStringLiteral("Lamina.step");
    ExchangeBody exchange;
    exchange.name = "Lamina";
    exchange.body = makePlaneSheet(Frame3(), 5.);
    sheet.importData = QByteArray::fromStdString(writeStep({exchange}));
    state.extrusions = {sheet};
    SketchObject cutter;
    cutter.name = QStringLiteral("Proiezione");
    cutter.plane = kFacePlane;
    cutter.frame.origin[2] = 2.;
    cutter.segments = {{{-2., -6.}, {-2., 6.}}, {{2., -6.}, {2., 6.}}};
    cutter.segmentSources.materialize(cutter.segments.size());
    state.sketches = {cutter};
    CadViewport view;
    view.loadDocument(state);

    ExtrusionObject division;
    division.feature = BodyFeature::SheetTrim;
    division.firstBody = 0;
    division.sketchIndex = 0;
    division.trimKeepAll = true;
    division.trimProject = false;
    clientOk(view.createSheetTrim(division, QStringLiteral("Dividi passante")));
    const auto split = view.extrusions().last();
    require(split.forgeBody && split.forgeBody->faces().size() == 3 && checkBody(*split.forgeBody).empty(),
            "divisione passante con tre facce valide");
    const auto sharedEdges = [](const Body &body) {
        QMap<double, EdgePoint> refs;
        for (const EdgeId id : body.edges()) {
            const Edge &edge = body.edge(id);
            if (!edge.forward.valid() || !edge.backward.valid()) continue;
            const auto middle = edge.curve->point(edge.range.lo + .5 * edge.range.length());
            refs.insert(middle.x(), edgeReference(body, id, middle));
        }
        return refs;
    };
    const auto refs = sharedEdges(*split.forgeBody);
    require(refs.size() == 2 && refs.first().name.startsWith(QStringLiteral("BRepEdge("))
            && refs.last().name.startsWith(QStringLiteral("BRepEdge(")) && refs.first().name != refs.last().name,
            "146: i bordi passanti hanno nomi distinti che identificano il tratto sorgente");

    SpatialBridgeEnd start;
    start.source.kind = 4;
    start.source.index = 1;
    start.source.featureId = split.featureId;
    start.source.point = refs.first();
    start.position = .375;
    SpatialBridgeEnd end;
    end.source.kind = 0;
    end.source.point.z = 4.;
    end.tangent = false;
    SpatialCurve3D component;
    component.id = 1;
    component.spline = true;
    component.bridge = SpatialBridge{start, end};
    ExtrusionObject bridge;
    bridge.feature = BodyFeature::SpatialSketch;
    bridge.spatialSketch = {2, {component}};
    clientOk(view.createBody(bridge));
    const auto original = view.currentDocument();
    const auto expectBridge = [&](double x, const char *description) {
        const auto &active = view.extrusions().last();
        require(active.curve && active.error.isEmpty()
                && distance(active.curve->point(0.), Vec3(x, -1.25, 0.)) < 1e-8
                && dot(normalized(active.curve->derivative(0.)), Vec3(0., 1., 0.)) > 1. - 1e-10,
                description);
    };
    expectBridge(-2., "146: il ponte parte a 3/8 del taglio con verso conservato");
    const auto reopen = [&](const DocumentState &document, bool cache) {
        QByteArray bytes;
        clientOk(encodeDocument(document, bytes, cache));
        DocumentState read;
        clientOk(decodeDocument(bytes, read));
        view.loadDocument(read);
    };

    auto moved = original;
    moved.sketches[0].segments[0] = {{-1., -6.}, {-1., 6.}};
    reopen(moved, false);
    expectBridge(-1., "147: il ponte segue il taglio spostato e mantiene frazione e tangente");

    auto reordered = moved;
    reordered.sketches[0].segments.swapItemsAt(0, 1);
    reordered.sketches[0].segmentSources.ids.swapItemsAt(0, 1);
    reopen(reordered, false);
    expectBridge(-1., "148: il ponte segue lo stesso tratto dopo il riordino della definizione");

    auto removed = original;
    removed.sketches[0].segments.removeFirst();
    removed.sketches[0].segmentSources.ids.removeFirst();
    reopen(removed, false);
    const auto &remaining = view.extrusions().at(1);
    require(remaining.forgeBody && remaining.forgeBody->faces().size() == 2
            && sharedEdges(*remaining.forgeBody).first().name == refs.last().name
            && !view.extrusions().last().curve
            && view.extrusions().last().error.contains(QStringLiteral("non è più risolvibile")),
            "149: cancellare il taglio rende il ponte orfano anche se rimane un altro bordo di divisione");

    for (bool cache : {false, true}) {
        reopen(original, cache);
        expectBridge(-2., "150: il PRT con o senza cache recupera il ponte e la tangente");
        const auto &reopened = view.extrusions().at(1);
        require(reopened.forgeBody && sharedEdges(*reopened.forgeBody).first().name == refs.first().name
                && sharedEdges(*reopened.forgeBody).last().name == refs.last().name,
                "150: la riapertura del PRT mantiene entrambi i nomi");
    }

    std::cout << "PASS Spline di ponte 146–150: bordi passanti, modifica, riordino, rimozione e PRT\n";
}

static void ambiguousThroughPartition() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;

    DocumentState state;
    state.version.documentId = QUuid::createUuid();
    ExtrusionObject sheet;
    sheet.feature = BodyFeature::Imported;
    sheet.name = QStringLiteral("Due lamine distinte");
    sheet.importSource = QStringLiteral("Lamine.step");
    const Body first = makePlaneSheet(Frame3(Vec3(0., -7., 0.), Vec3(0., 0., 1.), Vec3(1., 0., 0.)), 3.);
    const Body second = makePlaneSheet(Frame3(Vec3(0., 7., 0.), Vec3(0., 0., 1.), Vec3(1., 0., 0.)), 3.);
    ExchangeBody exchange;
    exchange.name = "Lamine";
    exchange.body = sewSheets({&first, &second}, 1e-6, false).body;
    sheet.importData = QByteArray::fromStdString(writeStep({exchange}));
    state.extrusions = {sheet};
    SketchObject cutter;
    cutter.name = QStringLiteral("Tagliente");
    cutter.plane = kFacePlane;
    cutter.frame.origin[2] = 2.;
    cutter.segments = {{{0., -11.}, {0., 11.}}};
    cutter.segmentSources.materialize(cutter.segments.size());
    state.sketches = {cutter};
    CadViewport view;
    view.loadDocument(state);

    ExtrusionObject division;
    division.feature = BodyFeature::SheetTrim;
    division.firstBody = 0;
    division.sketchIndex = 0;
    division.trimKeepAll = true;
    clientOk(view.createSheetTrim(division, QStringLiteral("Dividi passante frammenti")));
    const auto &result = *view.extrusions().last().forgeBody;
    require(result.faces().size() == 4 && checkBody(result).empty(), "150: quattro facce valide su due lamine");
    const auto sharedEdges = [](const Body &body) {
        QMap<double, EdgePoint> refs;
        for (const EdgeId id : body.edges()) {
            const auto &edge = body.edge(id);
            if (!edge.forward.valid() || !edge.backward.valid()) continue;
            const auto mid = edge.curve->point(edge.range.lo + .5 * edge.range.length());
            refs.insert(mid.y(), edgeReference(body, id, mid));
        }
        return refs;
    };
    const auto refs = sharedEdges(result);
    require(refs.size() == 2 && refs.first().name.contains(QStringLiteral(":throughFace.S"))
            && refs.last().name.contains(QStringLiteral(":throughFace.S")) && refs.first().name != refs.last().name,
            "196: i frammenti dello stesso tratto su facce diverse hanno nomi distinti");

    SpatialBridgeEnd start;
    start.source.kind = 4;
    start.source.index = 1;
    start.source.featureId = view.extrusions().last().featureId;
    start.source.point = refs.first();
    start.position = .375;
    SpatialBridgeEnd end;
    end.source.kind = 0;
    end.source.point.z = 4.;
    end.tangent = false;
    SpatialCurve3D component;
    component.id = 1;
    component.spline = true;
    component.bridge = SpatialBridge{start, end};
    ExtrusionObject bridge;
    bridge.feature = BodyFeature::SpatialSketch;
    bridge.spatialSketch = {2, {component}};
    clientOk(view.createBody(bridge));
    const auto original = view.currentDocument();
    const auto expectBridge = [&](double x, const char *description) {
        const auto &active = view.extrusions().last();
        require(active.curve && active.error.isEmpty()
                && distance(active.curve->point(0.), Vec3(x, -7.75, 0.)) < 1e-8
                && dot(normalized(active.curve->derivative(0.)), Vec3(0., 1., 0.)) > 1. - 1e-10,
                description);
    };
    const auto reopen = [&](const DocumentState &document, bool cache) {
        QByteArray bytes;
        clientOk(encodeDocument(document, bytes, cache));
        DocumentState read;
        clientOk(decodeDocument(bytes, read));
        view.loadDocument(read);
    };
    expectBridge(0., "196: il ponte parte a 3/8 del frammento scelto");

    auto moved = original;
    moved.sketches[0].segments[0] = {{1., -11.}, {1., 11.}};
    reopen(moved, false);
    expectBridge(1., "197: il frammento spostato conserva la frazione e il verso");

    auto shortened = original;
    shortened.sketches[0].segments[0] = {{0., -11.}, {0., -3.}};
    reopen(shortened, false);
    const auto &shortenedSplit = view.extrusions().at(1).forgeBody;
    require(shortenedSplit && shortenedSplit->faces().size() == 3 && sharedEdges(*shortenedSplit).size() == 1,
            "198: rimane il solo frammento della faccia scelta");
    expectBridge(0., "198: il nome del frammento resta risolvibile quando l'altro scompare");

    auto replaced = original;
    auto &sources = replaced.sketches[0].segmentSources;
    sources.ids.clear();
    sources.materialize(1);
    reopen(replaced, false);
    const auto &replacementSplit = view.extrusions().at(1).forgeBody;
    require(replacementSplit && sharedEdges(*replacementSplit).size() == 2 && !view.extrusions().last().curve
            && view.extrusions().last().error.contains(QStringLiteral("non è più risolvibile")),
            "199: un nuovo tagliente coincidente non eredita il ponte");

    for (bool cache : {false, true}) {
        reopen(original, cache);
        expectBridge(0., "200: la riapertura con o senza cache recupera il ponte");
        const auto &restored = view.extrusions().at(1).forgeBody;
        require(restored && sharedEdges(*restored).first().name == refs.first().name
                && sharedEdges(*restored).last().name == refs.last().name,
                "200: la riapertura recupera entrambi i nomi dei frammenti");
    }

    std::cout << "PASS Spline di ponte 196–200: frammenti passanti, modifica, scomparsa, sostituzione e PRT\n";
}

static void coincidentThroughPartition() {
    using namespace ForgeCad::Kernel;
    const Body target = makePlaneSheet(Frame3(), 5.);
    const Frame3 frame(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.));
    const Body a = makePlaneSheet(frame, 7.);
    const Body b = makePlaneSheet(frame, 8.);
    const Body tool = sewSheets({&a, &b}, 1e-6, false).body;
    BodyHistory history;
    const Body partition = partitionSheet(target, tool, {}, &history);
    require(partition.faces().size() == 2 && checkBody(partition).empty(), "150: tagli coincidenti lasciano due facce");
    int shared = 0;
    for (const EdgeId id : partition.edges()) {
        const auto &edge = partition.edge(id);
        if (!edge.forward.valid() || !edge.backward.valid()) continue;
        ++shared;
        int tools = 0;
        for (const HistoryLink &source : history.origins(EntityKind::Edge, id.index))
            if (source.operand == 1 && source.kind == EntityKind::Face && source.relation == HistoryRelation::Generated) ++tools;
        require(tools == 2, "150: il bordo porta entrambe le origini coincidenti");
    }
    require(shared == 1, "150: un solo bordo condiviso per i due tagli coincidenti");
}

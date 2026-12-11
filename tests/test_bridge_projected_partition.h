static void bridgeProjectedPartition() {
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
    division.trimProject = true;
    clientOk(view.createSheetTrim(division, QStringLiteral("Dividi con proiezione")));
    const auto split = view.extrusions().last();
    require(split.forgeBody && split.forgeBody->faces().size() == 3 && checkBody(*split.forgeBody).empty(),
            "divisione proiettata con tre facce valide");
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
            "126: i bordi proiettati hanno nomi distinti che identificano il tratto sorgente");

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
    expectBridge(-2., "126: il ponte parte a 3/8 del taglio con verso conservato");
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
    expectBridge(-1., "127: il ponte segue il taglio spostato e mantiene frazione e tangente");

    auto reordered = moved;
    reordered.sketches[0].segments.swapItemsAt(0, 1);
    reordered.sketches[0].segmentSources.ids.swapItemsAt(0, 1);
    reopen(reordered, false);
    expectBridge(-1., "128: il ponte segue lo stesso tratto dopo il riordino della definizione");

    auto removed = original;
    removed.sketches[0].segments.removeFirst();
    removed.sketches[0].segmentSources.ids.removeFirst();
    reopen(removed, false);
    const auto &remaining = view.extrusions().at(1);
    require(remaining.forgeBody && remaining.forgeBody->faces().size() == 2
            && sharedEdges(*remaining.forgeBody).first().name == refs.last().name
            && !view.extrusions().last().curve
            && view.extrusions().last().error.contains(QStringLiteral("non è più risolvibile")),
            "129: cancellare il taglio rende il ponte orfano anche se rimane un altro bordo di divisione");

    for (bool cache : {false, true}) {
        reopen(original, cache);
        expectBridge(-2., "130: il PRT con o senza cache recupera il ponte e la tangente");
        const auto &reopened = view.extrusions().at(1);
        require(reopened.forgeBody && sharedEdges(*reopened.forgeBody).first().name == refs.first().name
                && sharedEdges(*reopened.forgeBody).last().name == refs.last().name,
                "130: la riapertura del PRT mantiene entrambi i nomi");
    }

    std::cout << "PASS Spline di ponte 126–130: bordi proiettati, modifica, riordino, rimozione e PRT\n";
    fragmentedProjectedPartition();
    seamedProjectedPartition();
    for (bool project : {true, false}) bridgeSinglePartitionFragment(project);
    std::cout << "PASS Spline di ponte 256–260: frammento singolo, estensione, scomparsa e PRT\n";
    std::cout << "PASS Spline di ponte 276–280: riparazione sulla copia, estensione, altra faccia e PRT\n";
}

static void fragmentedProjectedPartition() {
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
    division.trimProject = true;
    clientOk(view.createSheetTrim(division, QStringLiteral("Dividi proiettato frammenti")));
    const auto &result = *view.extrusions().last().forgeBody;
    require(result.faces().size() == 4 && checkBody(result).empty(), "206: quattro facce valide su due lamine");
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
    require(refs.size() == 2 && refs.first().name.contains(QStringLiteral(":projectionFace.S"))
            && refs.last().name.contains(QStringLiteral(":projectionFace.S")) && refs.first().name != refs.last().name,
            "206: i frammenti dello stesso tratto su facce diverse hanno nomi distinti");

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
    expectBridge(0., "206: il ponte parte a 3/8 del frammento scelto");

    auto moved = original;
    moved.sketches[0].segments[0] = {{1., -11.}, {1., 11.}};
    reopen(moved, false);
    expectBridge(1., "207: il frammento spostato conserva la frazione e il verso");

    auto shortened = original;
    shortened.sketches[0].segments[0] = {{0., -11.}, {0., -3.}};
    reopen(shortened, false);
    const auto &shortenedSplit = view.extrusions().at(1).forgeBody;
    require(shortenedSplit && shortenedSplit->faces().size() == 3 && sharedEdges(*shortenedSplit).size() == 1,
            "208: rimane il solo frammento della faccia scelta");
    expectBridge(0., "208: il nome del frammento resta risolvibile quando l'altro scompare");

    auto otherFragment = original;
    otherFragment.sketches[0].segments[0] = {{0., 3.}, {0., 11.}};
    reopen(otherFragment, false);
    const auto &otherSplit = view.extrusions().at(1).forgeBody;
    require(otherSplit && sharedEdges(*otherSplit).size() == 1 && !view.extrusions().last().curve
            && view.extrusions().last().error.contains(QStringLiteral("non è più risolvibile")),
            "208: quando sparisce la faccia scelta il ponte non passa al frammento superstite");

    auto replaced = original;
    auto &sources = replaced.sketches[0].segmentSources;
    sources.ids.clear();
    sources.materialize(1);
    reopen(replaced, false);
    const auto &replacementSplit = view.extrusions().at(1).forgeBody;
    require(replacementSplit && sharedEdges(*replacementSplit).size() == 2 && !view.extrusions().last().curve
            && view.extrusions().last().error.contains(QStringLiteral("non è più risolvibile")),
            "209: un nuovo tagliente coincidente non eredita il ponte");

    for (bool cache : {false, true}) {
        reopen(original, cache);
        expectBridge(0., "210: la riapertura con o senza cache recupera il ponte");
        const auto &restored = view.extrusions().at(1).forgeBody;
        require(restored && sharedEdges(*restored).first().name == refs.first().name
                && sharedEdges(*restored).last().name == refs.last().name,
                "210: la riapertura recupera entrambi i nomi dei frammenti");
    }

    std::cout << "PASS Spline di ponte 206–210: frammenti proiettati, modifica, scomparsa, sostituzione e PRT\n";
}

static void seamedProjectedPartition() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;

    const double diagonal = 3. / std::sqrt(2.);
    const Body left = makePlaneSheet(Frame3(Vec3(-3., 0., 0.), Vec3(0., 0., 1.), Vec3(1., 0., 0.)), 3.);
    const Body right = makePlaneSheet(Frame3(Vec3(diagonal, 0., diagonal), Vec3(-1., 0., 1.), Vec3(1., 0., 1.)), 3.);
    const Body near = makePlaneSheet(Frame3(Vec3(0., 9., 0.), Vec3(0., 0., 1.), Vec3(1., 0., 0.)), 3.);
    const Body far = makePlaneSheet(Frame3(Vec3(0., 18., 0.), Vec3(0., 0., 1.), Vec3(1., 0., 0.)), 3.);
    ExchangeBody exchange;
    exchange.name = "Lamine con giunto";
    exchange.body = sewSheets({&left, &right, &near, &far}, 1e-6, false).body;
    ExtrusionObject sheet;
    sheet.feature = BodyFeature::Imported;
    sheet.name = QStringLiteral("Lamine con giunto");
    sheet.importSource = QStringLiteral("Lamine.step");
    sheet.importData = QByteArray::fromStdString(writeStep({exchange}));
    SketchObject cutter;
    cutter.name = QStringLiteral("Proiezione sul giunto e sulle lamine");
    cutter.plane = kFacePlane;
    cutter.frame.origin[2] = 8.;
    cutter.segments = {{{0., -4.}, {0., 22.}}, {{-1., -4.}, {-1., 4.}}};
    cutter.segmentSources.materialize(cutter.segments.size());
    DocumentState state;
    state.version.documentId = QUuid::createUuid();
    state.extrusions = {sheet};
    state.sketches = {cutter};
    CadViewport view;
    view.loadDocument(state);

    const auto sharedEdges = [](const Body &body) {
        QMap<double, EdgePoint> refs;
        for (const EdgeId id : body.edges()) {
            const auto &edge = body.edge(id);
            if (!edge.forward.valid() || !edge.backward.valid()) continue;
            const auto mid = edge.curve->point(edge.range.lo + .5 * edge.range.length());
            if (std::abs(mid.x()) < 1e-8) refs.insert(mid.y(), edgeReference(body, id, mid));
        }
        return refs;
    };
    const auto input = view.extrusions().first().forgeBody;
    require(input && input->faces().size() == 4 && sharedEdges(*input).size() == 1,
            "236: la lamina originale contiene un giunto cucito");
    const auto seamName = sharedEdges(*input).first().name;
    require(!seamName.isEmpty(), "236: il giunto cucito possiede un nome prima della divisione");
    const auto sourceNames = elementNamesOf(*input);
    require(bool(sourceNames), "236: le facce sorgenti hanno nomi topologici");
    QMap<double, QString> faceNames;
    for (const FaceId face : input->faces()) {
        const auto box = faceBox(*input, face);
        faceNames.insert(.5 * (box.lo.y() + box.hi.y()),
                         QString::fromStdString(sourceNames->primary(EntityKind::Face, face.index)));
    }
    ExtrusionObject division;
    division.feature = BodyFeature::SheetTrim;
    division.firstBody = 0;
    division.sketchIndex = 0;
    division.trimKeepAll = true;
    division.trimProject = true;
    clientOk(view.createSheetTrim(division, QStringLiteral("Dividi con proiezione sul giunto")));
    const auto &result = view.extrusions().last().forgeBody;
    require(result && result->faces().size() == 7 && checkBody(*result).empty(),
            "236: la proiezione lascia il giunto e divide tre facce");
    const auto refs = sharedEdges(*result);
    require(refs.size() == 3 && refs.value(0.).name == seamName
            && refs.value(9.).name.contains(QStringLiteral(":projectionFace.S"))
            && refs.value(18.).name.contains(QStringLiteral(":projectionFace.S"))
            && refs.value(9.).name != refs.value(18.).name,
            "236: il giunto conserva il nome e i due frammenti hanno alias distinti");

    const auto &features = view.extrusions();
    const auto snapshot = declaredHistorySnapshot(features.at(1), 1, features);
    require(bool(snapshot.labels), "236: la divisione espone gli alias dichiarati");
    const auto &labels = snapshot.labels->edges;
    const auto &seam = refs.value(0.);
    require(labels.at(std::size_t(seam.subshape)).empty(), "236: nessun alias di proiezione sul giunto preesistente");
    for (const double y : {9., 18.}) {
        const auto &edgeLabels = labels.at(std::size_t(refs.value(y).subshape));
        require(edgeLabels.size() == 1 && !faceNames.value(y).isEmpty()
                && QString::fromStdString(edgeLabels.front()).endsWith(QStringLiteral("@") + faceNames.value(y)),
                "236: l'alias del frammento identifica solo la sua faccia sorgente");
    }

    const auto createBridge = [&](const EdgePoint &point) {
        SpatialBridgeEnd start;
        start.source.kind = 4;
        start.source.index = 1;
        start.source.featureId = view.extrusions().at(1).featureId;
        start.source.point = point;
        start.position = .375;
        SpatialBridgeEnd end;
        end.source.kind = 0;
        end.source.point.z = 8.;
        end.tangent = false;
        SpatialCurve3D component;
        component.id = 1;
        component.spline = true;
        component.bridge = SpatialBridge{start, end};
        ExtrusionObject bridge;
        bridge.feature = BodyFeature::SpatialSketch;
        bridge.spatialSketch = {2, {component}};
        clientOk(view.createBody(bridge));
    };
    createBridge(refs.value(9.));
    createBridge(refs.value(0.));
    const auto original = view.currentDocument();
    const auto expectBridge = [&](int index, double y, const char *description) {
        const auto &active = view.extrusions().at(index);
        require(active.curve && active.error.isEmpty()
                && distance(active.curve->point(0.), Vec3(0., y, 0.)) < 1e-8
                && std::abs(dot(normalized(active.curve->derivative(0.)), Vec3(0., 1., 0.))) > 1. - 1e-10,
                description);
    };
    require(bool(view.extrusions().at(3).curve), "236: il ponte sul giunto si rigenera");
    const double seamY = view.extrusions().at(3).curve->point(0.).y();
    require(std::abs(std::abs(seamY) - .75) < 1e-8, "236: il ponte sul giunto parte a 3/8 dello spigolo");
    const auto seamTangent = normalized(view.extrusions().at(3).curve->derivative(0.));
    const auto expectSeam = [&](const char *description) {
        const auto &active = view.extrusions().at(3);
        const auto &result = view.extrusions().at(1).forgeBody;
        expectBridge(3, seamY, description);
        require(result && sharedEdges(*result).value(0.).name == seamName
                && dot(normalized(active.curve->derivative(0.)), seamTangent) > 1. - 1e-10, description);
    };
    const auto expectOrphan = [&](const char *description) {
        const auto &active = view.extrusions().at(2);
        require(!active.curve && active.error.contains(QStringLiteral("non è più risolvibile")), description);
    };
    const auto reopen = [&](const DocumentState &document, bool cache = false) {
        QByteArray bytes;
        clientOk(encodeDocument(document, bytes, cache));
        DocumentState read;
        clientOk(decodeDocument(bytes, read));
        view.loadDocument(read);
    };
    expectBridge(2, 8.25, "236: aggancio al frammento a 3/8");
    expectSeam("236: aggancio separato al giunto di piega");

    auto shortened = original;
    shortened.sketches[0].segments[0] = {{0., -4.}, {0., 13.}};
    reopen(shortened);
    const auto &shortenedSplit = view.extrusions().at(1).forgeBody;
    require(bool(shortenedSplit), "237: la divisione accorciata è valida");
    const auto shortenedRefs = sharedEdges(*shortenedSplit);
    require(shortenedRefs.size() == 2 && !shortenedRefs.contains(18.), "237: scompare il frammento lontano");
    expectBridge(2, 8.25, "237: il frammento rimasto conserva l'aggancio alla sua faccia");
    expectSeam("237: il giunto non eredita l'alias del frammento scomparso");

    auto seamOnly = original;
    seamOnly.sketches[0].segments[0] = {{0., -4.}, {0., 4.}};
    reopen(seamOnly);
    const auto &seamSplit = view.extrusions().at(1).forgeBody;
    require(seamSplit && sharedEdges(*seamSplit).size() == 1, "238: rimane il solo giunto a X=0");
    expectOrphan("238: l'aggancio al frammento scomparso resta orfano");
    expectSeam("238: l'aggancio al giunto conserva nome, posizione e verso");

    auto replaced = original;
    auto &sources = replaced.sketches[0].segmentSources;
    const auto survivor = sources.ids.at(1);
    sources.ids.clear();
    sources.materialize(2);
    sources.ids[1] = survivor;
    reopen(replaced);
    const auto &replacementSplit = view.extrusions().at(1).forgeBody;
    require(replacementSplit && sharedEdges(*replacementSplit).size() == 3,
            "239: il nuovo tratto produce gli stessi frammenti geometrici");
    expectOrphan("239: la nuova sorgente coincidente non eredita l'aggancio al frammento");
    expectSeam("239: il nuovo ID del tratto non cambia il giunto preesistente");

    for (bool cache : {false, true}) {
        reopen(original, cache);
        expectBridge(2, 8.25, "240: il PRT recupera il ponte sul frammento");
        expectSeam("240: il PRT recupera il ponte sul giunto");
        const auto restored = sharedEdges(*view.extrusions().at(1).forgeBody);
        require(restored.value(9.).name == refs.value(9.).name && restored.value(18.).name == refs.value(18.).name,
                "240: il PRT separa i nomi dei frammenti dal nome del giunto");
    }
    std::cout << "PASS Spline di ponte 236–240: giunto cucito, frammenti proiettati, sostituzione e PRT\n";
}

static void bridgeSinglePartitionFragment(bool project) {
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
    cutter.segments = {{{0., -11.}, {0., -3.}}};
    cutter.segmentSources.materialize(cutter.segments.size());
    state.sketches = {cutter};
    CadViewport view;
    view.resize(960, 720);
    view.loadDocument(state);

    ExtrusionObject division;
    division.feature = BodyFeature::SheetTrim;
    division.firstBody = 0;
    division.sketchIndex = 0;
    division.trimKeepAll = true;
    division.trimProject = project;
    clientOk(view.createSheetTrim(division, QStringLiteral("Dividi una lamina")));
    const auto &split = view.extrusions().last();
    require(split.forgeBody && split.forgeBody->faces().size() == 3 && checkBody(*split.forgeBody).empty(),
            "256/257: la divisione iniziale taglia una sola lamina");
    GeometryRef source;
    source.kind = 4;
    source.index = 1;
    source.featureId = split.featureId;
    for (const EdgeId id : split.forgeBody->edges()) {
        const auto &edge = split.forgeBody->edge(id);
        if (!edge.forward.valid() || !edge.backward.valid()) continue;
        const auto middle = edge.curve->point(edge.range.lo + .5 * edge.range.length());
        source.point = edgeReference(*split.forgeBody, id, middle);
    }
    const auto shortAlias = project ? QStringLiteral(":projection.S") : QStringLiteral(":through.S");
    const auto faceAlias = project ? QStringLiteral(":projectionFace.S") : QStringLiteral(":throughFace.S");
    require(source.point.name.contains(shortAlias), "260: il nome storico del tratto è ancora esposto");
    SpatialBridgeEnd start;
    view.lastMousePosition_ = view.projectWorldPoint(QVector3D(0., -7.75, 0.)).toPoint();
    require(view.spatialBridgeEndFromPick(source, 2, false, start, nullptr)
            && std::abs(start.position - .375) < .02,
            "256/257: il pick B-rep seleziona il punto in prossimità di 3/8");
    const double y = -10. + 6. * start.position;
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
    const auto reopen = [&](const DocumentState &document, bool cache) {
        QByteArray bytes;
        clientOk(encodeDocument(document, bytes, cache));
        DocumentState read;
        clientOk(decodeDocument(bytes, read));
        view.loadDocument(read);
    };
    const auto expectBridge = [&](const char *description) {
        const auto &active = view.extrusions().last();
        require(active.curve && active.error.isEmpty()
                && distance(active.curve->point(0.), Vec3(0., y, 0.)) < 1e-8
                && dot(normalized(active.curve->derivative(0.)), Vec3(0., 1., 0.)) > 1. - 1e-10,
                description);
    };
    expectBridge("256/257: posizione e tangente del ponte iniziale");

    auto longer = original;
    longer.sketches[0].segments[0].second.setY(11.);
    reopen(longer, false);
    const auto &expanded = view.extrusions().at(1).forgeBody;
    require(expanded && expanded->faces().size() == 4 && checkBody(*expanded).empty(),
            "256/257: lo stesso tratto taglia entrambe le lamine");
    expectBridge(project ? "256: il nuovo frammento proiettato conserva l'aggancio alla faccia iniziale"
                         : "257: il nuovo frammento passante conserva l'aggancio alla faccia iniziale");
    longer = view.currentDocument();
    require(start.source.point.name.contains(faceAlias), "256/257: il ponte conserva l'alias esplicito tratto/faccia");

    auto other = original;
    other.sketches[0].segments[0] = {{0., 3.}, {0., 11.}};
    reopen(other, false);
    const auto &otherSplit = view.extrusions().at(1).forgeBody;
    const auto &orphan = view.extrusions().last();
    require(otherSplit && otherSplit->faces().size() == 3 && checkBody(*otherSplit).empty()
            && !orphan.curve && orphan.error.contains(QStringLiteral("non è più risolvibile")),
            "258: l'unico frammento sull'altra faccia non eredita il ponte");

    auto legacy = original;
    legacy.extrusions.last().spatialSketch.entities[0].bridge.value()[0].source.point.name = source.point.name;
    for (bool cache : {false, true}) {
        for (const auto *state : std::array<const DocumentState *, 2>{&original, &longer}) {
            reopen(*state, cache);
            expectBridge("259: il PRT recupera il ponte prima e dopo l'estensione del tagliente");
            const auto &stored = view.extrusions().last().spatialSketch.entities.first().bridge.value()[0].source.point.name;
            require(stored == start.source.point.name, "259: il PRT conserva l'alias tratto/faccia del ponte");
        }
        reopen(legacy, cache);
        expectBridge("260: il PRT legge il riferimento storico al solo tratto quando è univoco");
    }
    // Ripara un ponte esistente selezionando il bordo della copia spostata.
    auto copyInput = original;
    copyInput.extrusions.removeLast();
    view.loadDocument(copyInput);
    ExtrusionObject copy;
    copy.feature = BodyFeature::Transform;
    copy.firstBody = 1;
    copy.move.copy = true;
    copy.move.translation[0] = 15.;
    clientOk(view.createBody(copy));
    clientOk(view.createBody(bridge));
    const auto &movedSplit = view.extrusions().at(2);
    require(movedSplit.forgeBody && checkBody(*movedSplit.forgeBody).empty(),
            "276/277: la copia conserva il B-rep valido della divisione");
    GeometryRef copiedRef = source;
    copiedRef.index = 2;
    copiedRef.featureId = movedSplit.featureId;
    for (const EdgeId id : movedSplit.forgeBody->edges()) {
        const auto &edge = movedSplit.forgeBody->edge(id);
        if (!edge.forward.valid() || !edge.backward.valid()) continue;
        const auto mid = edge.curve->point(edge.range.lo + .5 * edge.range.length());
        copiedRef.point = edgeReference(*movedSplit.forgeBody, id, mid);
    }
    const auto copyNames = elementNamesOf(*movedSplit.forgeBody);
    require(copiedRef.point.name == source.point.name && copyNames
            && copyNames->find(EntityKind::Edge, start.source.point.name.toStdString())
                == std::vector<int>{copiedRef.point.subshape},
            "276/277: il bordo copiato eredita sia l'alias breve sia quello della faccia");
    view.lastMousePosition_ = view.projectWorldPoint(QVector3D(15., -7.75, 0.)).toPoint();
    SpatialBridgeEnd repaired;
    require(view.spatialBridgeEndFromPick(copiedRef, 3, false, repaired, nullptr),
            "276/277: il bordo copiato è selezionabile per riparare il ponte");
    bridge.spatialSketch.entities[0].bridge.value()[0] = repaired;
    clientOk(view.updateBody(3, bridge));
    const auto repairedDocument = view.currentDocument();
    const double repairedY = -10. + 6. * repaired.position;
    const auto expectCopy = [&](const char *description) {
        const auto &active = view.extrusions().last();
        require(active.curve && active.error.isEmpty()
                && distance(active.curve->point(0.), Vec3(15., repairedY, 0.)) < 1e-8
                && dot(normalized(active.curve->derivative(0.)), Vec3(0., 1., 0.)) > 1. - 1e-10,
                description);
    };
    expectCopy("276/277: attacco e tangente del ponte riparato sulla copia");

    auto expandedCopy = repairedDocument;
    expandedCopy.sketches[0].segments[0].second.setY(11.);
    reopen(expandedCopy, false);
    require(view.extrusions().at(2).forgeBody && view.extrusions().at(2).forgeBody->faces().size() == 4,
            "276/277: anche la copia si estende alle due lamine");
    expectCopy(project ? "276: la riparazione sulla copia proiettata conserva la faccia dopo l'estensione"
                       : "277: la riparazione sulla copia passante conserva la faccia dopo l'estensione");
    expandedCopy = view.currentDocument();

    auto otherCopy = repairedDocument;
    otherCopy.sketches[0].segments[0] = {{0., 3.}, {0., 11.}};
    reopen(otherCopy, false);
    require(view.extrusions().at(2).forgeBody && !view.extrusions().last().curve
            && view.extrusions().last().error.contains(QStringLiteral("non è più risolvibile")),
            "278: la copia della sola altra faccia non eredita il ponte riparato");
    for (bool cache : {false, true}) {
        for (const auto *document : std::array<const DocumentState *, 2>{&repairedDocument, &expandedCopy}) {
            reopen(*document, cache);
            expectCopy("279: il PRT recupera il ponte riparato sulla copia con e senza cache");
            const auto &saved = view.extrusions().last().spatialSketch.entities.first().bridge.value()[0];
            require(saved.source.point.name == start.source.point.name && saved.source.featureId == copiedRef.featureId,
                    "279: il PRT mantiene la coppia tratto/faccia e l'identità della copia");
        }
        auto historicalCopy = repairedDocument;
        historicalCopy.extrusions.last().spatialSketch.entities[0].bridge.value()[0].source.point.name = copiedRef.point.name;
        reopen(historicalCopy, cache);
        expectCopy("280: il nome storico del solo tratto ereditato dalla copia rimane leggibile");
    }

}

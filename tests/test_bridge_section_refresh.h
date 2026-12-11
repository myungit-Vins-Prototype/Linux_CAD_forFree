static void bridgeSectionRefresh() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    const auto section = [](double x, double z) {
        return std::make_shared<const Body>(makePlaneSheet(Frame3({x,0,z},{1,0,0},{0,1,0}), 4.));
    };
    CadViewport view;
    ExtrusionObject sheet;
    sheet.feature = BodyFeature::Imported;
    sheet.featureId = 7021;
    sheet.forgeBody = section(4.,0.);
    sheet.solid = false;
    view.extrusions_ = {sheet};
    SketchObject profile;
    profile.storyId = 7022;
    profile.segments = {{{0.,4.},{4.,4.}}};
    clientOk(appendLinkedSketchReference(profile, {11,0,{}, {},sheet.featureId}, {}, view.extrusions_, false, false, 100., nullptr, true));
    require(profile.segments.size() == 2, "la lamina genera un solo segmento analitico");
    const auto join = profile.segments[1].first;
    profile.segments[0] = {join - QPointF(4.,0.), join};
    require(spatialBridgeSketchPath(profile).pieces.size() == 2, "la sezione e il segmento locale formano un solo percorso");
    view.sketches_ = {profile};
    SpatialBridgeEnd direct, vertex, independent, whole;
    direct.source = {7,0,{0,1,-1},{},profile.storyId};
    direct.position = .375;
    direct.tangent = true;
    vertex.source = {6,0,{0,1,1},{},profile.storyId};
    vertex.tangent = false;
    independent.source = {7,0,{0,0,-1},{},profile.storyId};
    independent.position = .5;
    whole = direct;
    whole.source.element = {};
    const auto chain = spatialBridgeSketchPath(profile);
    for (std::size_t i = 0; i < chain.sources.size(); ++i)
        if (chain.sources[i].entity.element == 1) whole.piece = int(i);
    SpatialBridgeEnd origin;
    origin.source.kind = 0;
    origin.tangent = false;
    const auto succeeds = [&](const SpatialBridgeEnd &end, double x) {
        QString error;
        std::array<Vec3,3> jet;
        return spatialBridgeJet(end, 1, view.sketches_, view.extrusions_, {}, jet, &error)
            && error.isEmpty() && std::abs(jet[0].x() - x) <= 1e-10;
    };
    const auto fails = [&](const SpatialBridgeEnd &end) {
        QString error;
        std::array<Vec3,3> jet;
        return !spatialBridgeJet(end, 1, view.sketches_, view.extrusions_, {}, jet, &error)
            && error.contains(QStringLiteral("Sezione"));
    };
    require(succeeds(direct, 4.) && succeeds(vertex, 4.) && succeeds(whole, 4.), "i tre agganci iniziali coincidono con la sezione");
    SpatialCurve3D entity;
    entity.id = 1;
    entity.bridge = SpatialBridge{direct, origin};
    ExtrusionObject sketch3D;
    sketch3D.feature = BodyFeature::SpatialSketch;
    sketch3D.featureId = 7023;
    sketch3D.spatialSketch.entities = {entity};
    sketch3D.spatialSketch.nextId = 2;
    view.sketches_[0].beforeFeatureId = sketch3D.featureId;
    view.extrusions_.append(sketch3D);
    view.regenerateFrom(1, {true,false}, {});
    require(bool(view.extrusions_[1].curve), "la rigenerazione iniziale costruisce il ponte");

    view.setStoryboardPosition(view.storyboardIndex(true, 0));
    view.extrusions_[0].forgeBody = section(4.,12.);
    view.regenerateFrom(1, {true,false}, {});
    require(view.sketches_[0].historyRebuildPending && view.extrusions_[1].historyRebuildPending,
            "il cursore rinvia la rigenerazione di sezione e ponte");
    view.setStoryboardPosition(view.storyboard().size());
    require(!view.sketches_[0].referenceError.isEmpty() && !view.extrusions_[1].curve,
            "avanzando il cursore la sezione persa rende il ponte irrisolto");
    require(fails(direct), "l'anteprima rifiuta il segmento della sezione persa");
    require(fails(vertex), "l'anteprima rifiuta il vertice della sezione persa");
    require(fails(whole), "l'anteprima rifiuta il percorso intero incompleto");
    require(succeeds(independent, 2.), "l'anteprima risolve il segmento locale");
    sketch3D.spatialSketch.entities[0].bridge = SpatialBridge{independent, origin};
    buildBody(sketch3D, 1, view.sketches_, view.extrusions_, 1, false);
    require(sketch3D.curve && std::abs(sketch3D.curve->point(0.).x() - 2.) <= 1e-10,
            "la rigenerazione segue lo stesso segmento indipendente");

    view.extrusions_[0].forgeBody = section(7.,0.);
    view.regenerateFrom(1, {true,false}, {});
    require(view.sketches_[0].referenceError.isEmpty() && succeeds(direct, 7.) && succeeds(vertex, 7.)
                && view.extrusions_[1].curve && std::abs(view.extrusions_[1].curve->point(0.).x() - 7.) <= 1e-10,
            "entrambi i riferimenti recuperano la sezione traslata");
    // Salva la definizione STEP aggiornata della lamina, come per una
    // normale importazione. Il file nativo non riceve la cache B-rep.
    ExchangeBody exchange;
    exchange.name = "Lamina";
    exchange.body = *view.extrusions_[0].forgeBody;
    view.extrusions_[0].importData = QByteArray::fromStdString(writeStep({exchange}));
    QByteArray bytes;
    DocumentState state;
    clientOk(encodeDocument(view.currentDocument(), bytes, false));
    clientOk(decodeDocument(bytes, state));
    CadViewport reopened;
    reopened.loadDocument(std::move(state));
    require(reopened.extrusions()[1].curve
                && std::abs(reopened.extrusions()[1].curve->point(0.).x() - 7.) <= 1e-10,
            "la riapertura senza cache conserva l'aggancio alla sezione traslata");

    enum class SectionConnection {
        Independent, Direct, ThroughConstruction, FixedSegment, FixedEndpoint, FixedEndpoints, DuplicateFix
    };
    const auto constructionSection = [&](SectionConnection connection) {
        SketchObject work;
        work.storyId = profile.storyId;
        work.beforeFeatureId = sketch3D.featureId;
        work.segments = {{{0.,4.},{4.,4.}}};
        const GeometryRef sectionSource{11,0,{}, {},sheet.featureId};
        clientOk(appendLinkedSketchReference(work, sectionSource, {}, view.extrusions_, false, true, 100., nullptr, true));
        const auto sectionPoint = work.segments[1].first;
        work.segments[0] = {sectionPoint - QPointF(4.,0.), sectionPoint};
        if (connection == SectionConnection::Direct || connection == SectionConnection::FixedSegment
            || connection == SectionConnection::FixedEndpoint || connection == SectionConnection::FixedEndpoints
            || connection == SectionConnection::DuplicateFix) {
            work.geometricConstraints.append(makeConstraint(work, ConstraintType::Coincident, {{0,0,1},{0,1,0}}));
        } else if (connection == SectionConnection::ThroughConstruction) {
            work.segments.append({sectionPoint, sectionPoint + QPointF(1.,1.)});
            work.constructionSegments.append(2);
            work.geometricConstraints.append(makeConstraint(work, ConstraintType::Coincident, {{0,2,0},{0,1,0}}));
            work.geometricConstraints.append(makeConstraint(work, ConstraintType::Coincident, {{0,0,1},{0,2,0}}));
        }
        if (connection == SectionConnection::FixedSegment || connection == SectionConnection::FixedEndpoint) {
            const int point = connection == SectionConnection::FixedSegment ? -1 : 0;
            work.geometricConstraints.append(makeConstraint(work, ConstraintType::Fix, {{0,0,point}}));
        }
        if (connection == SectionConnection::FixedEndpoints || connection == SectionConnection::DuplicateFix) {
            work.geometricConstraints.append(makeConstraint(work, ConstraintType::Fix, {{0,0,0}}));
            work.geometricConstraints.append(makeConstraint(work, ConstraintType::Fix,
                {{0,0,connection == SectionConnection::FixedEndpoints ? 1 : 0}}));
        }
        view.sketches_[0] = work;
        SpatialBridgeEnd wholeLocal = independent;
        wholeLocal.source.element = {};
        auto localVertex = vertex;
        localVertex.source.element = {0,0,1};
        view.extrusions_[1].spatialSketch.entities[0].bridge = SpatialBridge{wholeLocal, origin};
        view.regenerateFrom(1, {true,false}, {});
        require(succeeds(independent, 5.) && succeeds(wholeLocal, 5.) && succeeds(localVertex, 7.)
                    && view.extrusions_[1].curve,
                "la sezione di costruzione valida consente l’aggancio al tratto locale");
        view.extrusions_[0].forgeBody = section(7.,12.);
        view.regenerateFrom(1, {true,false}, {});
        require(!view.sketches_[0].referenceError.isEmpty() && fails(direct),
                "la sezione di costruzione persa mantiene la diagnosi e invalida l’aggancio esplicito");
        if (connection == SectionConnection::Independent) {
            require(succeeds(wholeLocal, 5.) && view.extrusions_[1].curve,
                    "la costruzione indipendente persa lascia utilizzabile il percorso intero");
        } else if (connection == SectionConnection::FixedSegment) {
            require(succeeds(independent, 5.) && succeeds(localVertex, 7.),
                    "segmento interamente fisso e vertice restano risolti senza la sezione");
            require(succeeds(wholeLocal, 5.), "il percorso intero resta risolto sul segmento fisso");
            require(view.extrusions_[1].curve && std::abs(view.extrusions_[1].curve->point(0.).x() - 5.) <= 1e-10,
                    "la rigenerazione conserva l'estremo esatto sul segmento fisso");
        } else if (connection == SectionConnection::FixedEndpoints) {
            const auto exact = [&](const SpatialBridgeEnd &end, double x) {
                QString error;
                std::array<Vec3,3> jet;
                return spatialBridgeJet(end, 1, view.sketches_, view.extrusions_, {}, jet, &error)
                    && error.isEmpty() && jet[0].x() == x;
            };
            require(exact(independent, 5.), "due Fissa distinti conservano il punto interno esatto");
            require(exact(localVertex, 7.), "due Fissa distinti conservano il vertice esatto");
            require(exact(wholeLocal, 5.), "due Fissa distinti conservano il percorso intero");
            require(view.extrusions_[1].curve && view.extrusions_[1].curve->point(0.).x() == 5.,
                    "due Fissa distinti conservano l'estremo esatto del ponte rigenerato");

            auto &constraint = view.sketches_[0].geometricConstraints.last();
            const auto position = constraint.positions.first();
            constraint.positions[0] += QPointF(0., 1.);
            require(fails(independent) && fails(localVertex) && fails(wholeLocal),
                    "un Fissa discordante dalla geometria residua lascia attiva la dipendenza");
            constraint.positions[0] = position;
        } else {
            require(fails(independent) && fails(localVertex),
                    "il tratto locale e il suo vertice rifiutano una sezione richiesta dai vincoli");
            require(fails(wholeLocal) && !view.extrusions_[1].curve,
                    "anche il percorso intero dipende dalla sezione di costruzione vincolante");
            auto localBridge = sketch3D;
            localBridge.spatialSketch.entities[0].bridge = SpatialBridge{independent, origin};
            buildBody(localBridge, 1, view.sketches_, view.extrusions_, 1, false);
            require(!localBridge.curve && localBridge.error.contains(QStringLiteral("Sezione")),
                    "la rigenerazione del riferimento diretto riporta la sezione mancante");
        }
        view.extrusions_[0].forgeBody = section(7.,0.);
        view.regenerateFrom(1, {true,false}, {});
        require(succeeds(wholeLocal, 5.) && view.extrusions_[1].curve,
                "il percorso e il ponte si rigenerano quando torna la sezione di costruzione");
    };
    for (const auto connection : {SectionConnection::Independent, SectionConnection::Direct,
                                  SectionConnection::ThroughConstruction, SectionConnection::FixedSegment,
                                  SectionConnection::FixedEndpoint, SectionConnection::DuplicateFix,
                                  SectionConnection::FixedEndpoints})
        constructionSection(connection);

    view.sketches_[0].supportError = QStringLiteral("appoggio assente");
    std::array<Vec3,3> jet;
    QString error;
    require(!spatialBridgeJet(independent, 1, view.sketches_, view.extrusions_, {}, jet, &error)
                && error == view.sketches_[0].supportError,
            "anche un segmento locale richiede un appoggio valido");

    // Cerchio ordinario: i due punti salvati da Fissa definiscono centro e raggio.
    enum class CircleFix { Whole, BothPoints, CenterOnly };
    for (const auto mode : {CircleFix::Whole, CircleFix::BothPoints, CircleFix::CenterOnly}) {
        const bool fullFix = mode != CircleFix::CenterOnly;
        SketchObject work;
        work.storyId = profile.storyId;
        work.beforeFeatureId = sketch3D.featureId;
        clientOk(appendLinkedSketchReference(work, {11,0,{}, {},sheet.featureId}, {}, view.extrusions_, false, true, 100., nullptr, true));
        const auto sectionPoint = work.segments[0].first;
        CurveObject circle;
        circle.tool = DrawingTool::Circle;
        circle.controlPoints = {sectionPoint - QPointF(2.,0.), sectionPoint};
        work.curves = {circle};
        work.geometricConstraints = {makeConstraint(work, ConstraintType::Fix,
                                                    {{1,0,mode == CircleFix::Whole ? -1 : 0}})};
        if (mode == CircleFix::BothPoints)
            work.geometricConstraints.append(makeConstraint(work, ConstraintType::Fix, {{1,0,1}}));
        const auto analysis = analyzeSketch(work);
        require(analysis.curveDefined.at(0) == fullFix && analysis.degreesOfFreedom == (fullFix ? 0 : 1),
                "Fissare centro e punto di raggio azzera i gradi di libertà del cerchio, il solo centro lascia libero il raggio");
        work.geometricConstraints.append(makeConstraint(work, ConstraintType::Coincident, {{1,0,1},{0,0,0}}));
        view.sketches_[0] = work;

        SpatialBridgeEnd circleContact = independent;
        circleContact.source.element = {1,0,-1};
        circleContact.position = .25;
        circleContact.curvature = true;
        SpatialBridgeEnd fullPath = circleContact;
        fullPath.source.element = {};
        SpatialBridgeEnd radiusPoint = vertex;
        radiusPoint.source.element = {1,0,1};
        SpatialBridgeEnd sectionEnd = direct;
        sectionEnd.source.element = {0,0,-1};
        view.extrusions_[1].spatialSketch.entities[0].bridge = SpatialBridge{fullPath, origin};
        view.regenerateFrom(1, {true,false}, {});
        std::array<Vec3,3> initial;
        require(spatialBridgeJet(circleContact, 1, view.sketches_, view.extrusions_, {}, initial)
                    && initial[0].x() == 5. && norm(initial[1]) > 0. && norm(initial[2]) > 0.
                    && view.extrusions_[1].curve,
                "la sezione valida permette un aggancio G2 alla circonferenza");
        const auto sameCircleContact = [&](const SpatialBridgeEnd &end) {
            std::array<Vec3,3> actual;
            return spatialBridgeJet(end, 1, view.sketches_, view.extrusions_, {}, actual)
                && distance(actual[0], initial[0]) == 0.
                && distance(actual[1], initial[1]) == 0.
                && distance(actual[2], initial[2]) == 0.;
        };
        const auto keepsBridge = [&] {
            return view.extrusions_[1].curve
                && distance(view.extrusions_[1].curve->point(0.), initial[0]) <= 1e-10;
        };
        view.extrusions_[0].forgeBody = section(7.,12.);
        view.regenerateFrom(1, {true,false}, {});
        require(fails(sectionEnd), "la sezione persa continua a rifiutare l'aggancio diretto");
        if (fullFix) {
            require(sameCircleContact(circleContact), "Il cerchio fissato conserva punto e due derivate del cerchio");
            require(succeeds(radiusPoint, 7.), "Il cerchio fissato conserva il punto di raggio");
            require(sameCircleContact(fullPath) && keepsBridge(),
                    "lo schizzo intero conserva il cerchio e l'estremo del ponte rigenerato");

            auto &live = view.sketches_[0];
            auto &fix = live.geometricConstraints[mode == CircleFix::BothPoints ? 1 : 0];
            const QPointF saved = fix.positions.last();
            fix.positions.last() += QPointF(1.,0.);
            require(fails(circleContact) && fails(radiusPoint) && fails(fullPath),
                    "un punto di raggio Fissa discordante mantiene la diagnosi");
            fix.positions.last() = saved;
            live.supportError = QStringLiteral("appoggio del cerchio assente");
            std::array<Vec3,3> ignored;
            QString support;
            require(!spatialBridgeJet(circleContact, 1, view.sketches_, view.extrusions_, {}, ignored, &support)
                        && support == live.supportError,
                    "il cerchio fissato richiede comunque un appoggio valido");
            live.supportError.clear();
        } else {
            require(fails(circleContact) && fails(radiusPoint) && fails(fullPath) && !view.extrusions_[1].curve,
                    "il centro fissato da solo lascia attiva la dipendenza per il raggio");
        }
        view.extrusions_[0].forgeBody = section(7.,0.);
        view.regenerateFrom(1, {true,false}, {});
        require(sameCircleContact(circleContact) && sameCircleContact(fullPath) && keepsBridge(),
                "il ritorno della sezione recupera cerchio e ponte");
    }

    enum class ArcFix { CenterAndStart, Whole, AllPoints };
    for (const auto mode : {ArcFix::CenterAndStart, ArcFix::Whole, ArcFix::AllPoints}) {
        const bool fullFix = mode != ArcFix::CenterAndStart;
        SketchObject work;
        work.storyId = profile.storyId;
        work.beforeFeatureId = sketch3D.featureId;
        clientOk(appendLinkedSketchReference(work, {11,0,{}, {},sheet.featureId}, {}, view.extrusions_, false, true, 100., nullptr, true));
        const QPointF sectionPoint = work.segments[0].first;
        const QPointF center = sectionPoint - QPointF(2.,0.);
        CurveObject arc;
        arc.tool = DrawingTool::Arc;
        arc.controlPoints = {center, center - QPointF(0.,2.), sectionPoint};
        work.curves = {arc};
        if (mode == ArcFix::Whole) {
            work.geometricConstraints = {makeConstraint(work, ConstraintType::Fix, {{1,0,-1}})};
        } else {
            for (int k = 0; k < (fullFix ? 3 : 2); ++k)
                work.geometricConstraints.append(makeConstraint(work, ConstraintType::Fix, {{1,0,k}}));
        }
        const auto analysis = analyzeSketch(work);
        require(analysis.curveDefined.at(0) == fullFix && analysis.degreesOfFreedom == (fullFix ? 0 : 1),
                "251. Fissare tutti e tre i punti azzera i gradi di libertà dell'arco, centro e inizio lasciano libero l'angolo finale");
        work.geometricConstraints.append(makeConstraint(work, ConstraintType::Coincident, {{1,0,2},{0,0,0}}));
        view.sketches_[0] = work;

        SpatialBridgeEnd arcContact = independent;
        arcContact.source.element = {1,0,-1};
        arcContact.curvature = true;
        SpatialBridgeEnd fullPath = arcContact;
        fullPath.source.element = {};
        SpatialBridgeEnd arcVertex = vertex;
        arcVertex.source.element = {1,0,2};
        SpatialBridgeEnd sectionEnd = direct;
        sectionEnd.source.element = {0,0,-1};
        view.extrusions_[1].spatialSketch.entities[0].bridge = SpatialBridge{fullPath, origin};
        view.regenerateFrom(1, {true,false}, {});
        std::array<Vec3,3> initial;
        require(spatialBridgeJet(arcContact, 1, view.sketches_, view.extrusions_, {}, initial)
                    && std::abs(initial[0].x() - (5. + std::sqrt(2.))) <= 1e-10
                    && norm(initial[1]) > 0. && norm(initial[2]) > 0. && view.extrusions_[1].curve,
                "la sezione valida permette un aggancio G2 a metà dell'arco");
        const auto sameArcContact = [&](const SpatialBridgeEnd &end) {
            std::array<Vec3,3> actual;
            return spatialBridgeJet(end, 1, view.sketches_, view.extrusions_, {}, actual)
                && distance(actual[0], initial[0]) == 0.
                && distance(actual[1], initial[1]) == 0.
                && distance(actual[2], initial[2]) == 0.;
        };
        const auto keepsBridge = [&] {
            return view.extrusions_[1].curve
                && distance(view.extrusions_[1].curve->point(0.), initial[0]) <= 1e-10;
        };
        view.extrusions_[0].forgeBody = section(7.,12.);
        view.regenerateFrom(1, {true,false}, {});
        require(fails(sectionEnd), "254. La sezione persa mantiene la diagnosi sul proprio aggancio");
        if (fullFix) {
            require(sameArcContact(arcContact), "252. L'arco fissato conserva posizione e due derivate");
            require(succeeds(arcVertex, 7.) && sameArcContact(fullPath),
                    "253. L'arco fissato conserva l'estremo e l'aggancio allo schizzo intero");
            require(keepsBridge(), "254. Il ponte rigenerato conserva l'attacco all'arco");
            auto &live = view.sketches_[0];
            auto &lastPosition = live.geometricConstraints[mode == ArcFix::Whole ? 0 : 2].positions.last();
            const QPointF saved = lastPosition;
            lastPosition += QPointF(0.,1.);
            require(fails(arcContact) && fails(arcVertex) && fails(fullPath),
                    "255. Un terzo punto di Fissa discordante mantiene la diagnosi");
            lastPosition = saved;
            live.supportError = QStringLiteral("appoggio dell'arco assente");
            std::array<Vec3,3> ignored;
            QString support;
            require(!spatialBridgeJet(arcContact, 1, view.sketches_, view.extrusions_, {}, ignored, &support)
                        && support == live.supportError,
                    "255. La perdita dell'appoggio prevale anche con l'arco fissato");
            live.supportError.clear();
        } else {
            require(fails(arcContact) && fails(arcVertex) && fails(fullPath) && !view.extrusions_[1].curve,
                    "255. L'arco fissato soltanto in centro e inizio mantiene la dipendenza dalla sezione");
        }
        view.extrusions_[0].forgeBody = section(7.,0.);
        view.regenerateFrom(1, {true,false}, {});
        require(sameArcContact(arcContact) && sameArcContact(fullPath) && keepsBridge() && succeeds(sectionEnd, 7.),
                "254. Il ritorno della lamina recupera sezione, arco e ponte");
    }

    enum class EllipseFix { CenterAndMajor, Whole, AllPoints };
    for (const auto mode : {EllipseFix::CenterAndMajor, EllipseFix::Whole, EllipseFix::AllPoints}) {
        const bool fullFix = mode != EllipseFix::CenterAndMajor;
        SketchObject work;
        work.storyId = profile.storyId;
        work.beforeFeatureId = sketch3D.featureId;
        clientOk(appendLinkedSketchReference(work, {11,0,{}, {},sheet.featureId}, {}, view.extrusions_, false, true, 100., nullptr, true));
        const QPointF sectionPoint = work.segments[0].first;
        const QPointF center = sectionPoint - QPointF(0.,2.);
        CurveObject ellipse;
        ellipse.tool = DrawingTool::Ellipse;
        ellipse.controlPoints = {center, center + QPointF(4.,0.), sectionPoint};
        work.curves = {ellipse};
        if (mode == EllipseFix::Whole) {
            work.geometricConstraints = {makeConstraint(work, ConstraintType::Fix, {{1,0,-1}})};
        } else {
            for (int k = 0; k < (fullFix ? 3 : 2); ++k)
                work.geometricConstraints.append(makeConstraint(work, ConstraintType::Fix, {{1,0,k}}));
        }
        const auto analysis = analyzeSketch(work);
        require(analysis.curveDefined.at(0) == fullFix && analysis.degreesOfFreedom == (fullFix ? 0 : 1),
                "271. Fissare tutti e tre i punti azzera i gradi di libertà dell'ellisse, centro e semiasse maggiore lasciano libero il semiasse minore");
        work.geometricConstraints.append(makeConstraint(work, ConstraintType::Coincident, {{1,0,2},{0,0,0}}));
        view.sketches_[0] = work;

        SpatialBridgeEnd ellipseContact = independent;
        ellipseContact.source.element = {1,0,-1};
        ellipseContact.position = .25;
        ellipseContact.curvature = true;
        SpatialBridgeEnd fullPath = ellipseContact;
        fullPath.source.element = {};
        SpatialBridgeEnd ellipseVertex = vertex;
        ellipseVertex.source.element = {1,0,2};
        SpatialBridgeEnd sectionEnd = direct;
        sectionEnd.source.element = {0,0,-1};
        view.extrusions_[1].spatialSketch.entities[0].bridge = SpatialBridge{fullPath, origin};
        view.regenerateFrom(1, {true,false}, {});
        std::array<Vec3,3> initial;
        require(spatialBridgeJet(ellipseContact, 1, view.sketches_, view.extrusions_, {}, initial)
                    && std::abs(initial[0].x() - 7.) <= 1e-10
                    && norm(initial[1]) > 0. && norm(initial[2]) > 0. && view.extrusions_[1].curve,
                "la sezione valida permette un aggancio G2 sull'ellisse");
        const auto sameEllipseContact = [&](const SpatialBridgeEnd &end) {
            std::array<Vec3,3> actual;
            return spatialBridgeJet(end, 1, view.sketches_, view.extrusions_, {}, actual)
                && distance(actual[0], initial[0]) == 0.
                && distance(actual[1], initial[1]) == 0.
                && distance(actual[2], initial[2]) == 0.;
        };
        const auto keepsBridge = [&] {
            return view.extrusions_[1].curve
                && distance(view.extrusions_[1].curve->point(0.), initial[0]) <= 1e-10;
        };
        view.extrusions_[0].forgeBody = section(7.,12.);
        view.regenerateFrom(1, {true,false}, {});
        require(fails(sectionEnd), "274. La sezione persa mantiene la diagnosi sul proprio aggancio");
        if (fullFix) {
            require(sameEllipseContact(ellipseContact), "272. L'ellisse fissata conserva posizione e due derivate");
            require(succeeds(ellipseVertex, 7.) && sameEllipseContact(fullPath),
                    "273. L'ellisse fissata conserva l'estremo e l'aggancio allo schizzo intero");
            require(keepsBridge(), "274. Il ponte rigenerato conserva l'attacco all'ellisse");
            auto &live = view.sketches_[0];
            auto &lastPosition = live.geometricConstraints[mode == EllipseFix::Whole ? 0 : 2].positions.last();
            const QPointF saved = lastPosition;
            lastPosition += QPointF(0.,1.);
            require(fails(ellipseContact) && fails(ellipseVertex) && fails(fullPath),
                    "275. Un terzo punto di Fissa discordante mantiene la diagnosi");
            lastPosition = saved;
            live.supportError = QStringLiteral("appoggio dell'ellisse assente");
            std::array<Vec3,3> ignored;
            QString support;
            require(!spatialBridgeJet(ellipseContact, 1, view.sketches_, view.extrusions_, {}, ignored, &support)
                        && support == live.supportError,
                    "275. La perdita dell'appoggio prevale anche con l'ellisse fissata");
            live.supportError.clear();
        } else {
            require(fails(ellipseContact) && fails(ellipseVertex) && fails(fullPath) && !view.extrusions_[1].curve,
                    "275. L'ellisse fissata soltanto in centro e sul semiasse maggiore mantiene la dipendenza dalla sezione");
        }
        view.extrusions_[0].forgeBody = section(7.,0.);
        view.regenerateFrom(1, {true,false}, {});
        require(sameEllipseContact(ellipseContact) && sameEllipseContact(fullPath) && keepsBridge() && succeeds(sectionEnd, 7.),
                "274. Il ritorno della lamina recupera sezione, ellisse e ponte");
    }
}

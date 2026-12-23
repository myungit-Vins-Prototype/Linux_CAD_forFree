#ifndef FORGECAD_TEST_EXTRUSION_HISTORY_H
#define FORGECAD_TEST_EXTRUSION_HISTORY_H

#include "fk_transform.h"
#include "fk_body_io.h"
#include "fk_primitives.h"

static void extractedShellRevisionTest() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    for (int count : {0, 8}) {
        std::vector<std::vector<Vec2>> holes;
        for (int i = 0; i < count; ++i) {
            const double x = 1 + 2*i;
            holes.push_back({{x,1},{x,2},{x+1,2},{x+1,1}});
        }
        const auto initial = publishBody(makePrism(Frame3(), {{0,0},{18,0},{18,3},{0,3}}, holes, 1.5));
        const auto base = forgeKeepShells(initial, [](const Body &, ShellId) { return true; });
        require(base && base != initial, "identita del corpo estratto");
        const auto bytes = writeBodyBinary(*base);
        const auto vertex = base->vertices().front();
        const auto face = base->faces().front();
        Body revision = *base;
        const Body &read = revision;
        const bool shared = count != 0;
        require((&read.vertex(vertex) == &base->vertex(vertex)) == shared &&
                (&read.face(face) == &base->face(face)) == shared, "condivisione adattiva del guscio");
        const auto old = base->vertex(vertex).tolerance;
        revision.vertex(vertex).tolerance = old + 1.e-8;
        const auto next = publishBody(std::move(revision));
        require(next != base && &next->vertex(vertex) != &base->vertex(vertex) &&
                next->vertex(vertex).tolerance == old + 1.e-8 &&
                (&next->face(face) == &base->face(face)) == shared, "distacco selettivo dei vertici");
        require(writeBodyBinary(*base) == bytes, "guscio originale invariato");
    }
}

static void extrusionHistoryTest() {
    extractedShellRevisionTest();
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    const auto rectangle = [](double x, double y, double w, double h) {
        SketchObject sketch; sketch.plane=0;
        const QPointF points[]={{x,y},{x+w,y},{x+w,y+h},{x,y+h}};
        for(int i=0;i<4;++i)sketch.segments.append({points[i],points[(i+1)%4]});
        return sketch;
    };
    const auto imported = [](const Body &body) {
        ExtrusionObject root;root.feature=BodyFeature::Imported;root.featureId=97000;
        ExchangeBody exchange;exchange.name="limite";exchange.body=body;
        root.importData=QByteArray::fromStdString(writeStep({exchange}));root.importSource=QStringLiteral("fixture.step");
        return root;
    };
    QTemporaryDir directory;
    require(directory.isValid(),"directory temporanea per estrusioni dichiarate");
    for(int mode=0;mode<12;++mode) {
        DocumentState definition;
        SketchObject sketch=rectangle(0,0,4,4);
        ExtrusionObject feature;feature.feature=BodyFeature::Extrusion;feature.featureId=97001;
        feature.sketchIndex=0;feature.distance=2;
        if(mode==1)feature.distance=-2;
        if(mode==2)feature.extrudeSides=1;
        if(mode==3||mode==4){feature.extrudeSides=2;feature.distance2=0.75;if(mode==4)feature.distance=-2;}
        if(mode==5){CurveObject circle;circle.tool=DrawingTool::Circle;circle.controlPoints={{2,2},{3,2}};sketch.curves={circle};}
        if(mode==6||mode==7){const auto second=rectangle(8,0,2,2);sketch.segments+=second.segments;}
        if(mode==7){feature.extrudeSurface=true;sketch.segments.append({{12,0},{13,1}});sketch.segments.append({{13,1},{14,1}});}
        if(mode==8){sketch.segments={{{0,0},{2,0}},{{2,3},{2,0}}};feature.distance=-2;}
        if(mode==9){sketch.segments.clear();CurveObject ellipse;ellipse.tool=DrawingTool::Ellipse;ellipse.controlPoints={{0,0},{3,0},{0,2}};sketch.curves={ellipse};}
        if(mode==10||mode==11) {
            ExtrusionObject root;root.feature=BodyFeature::Primitive;root.featureId=97000;
            root.primitive.size[0]=root.primitive.size[1]=4;root.primitive.size[2]=2;
            definition.extrusions.append(root);
            sketch=rectangle(1,1,2,2);feature.mergeBodies={0};feature.mergeOperation=mode==10?1:2;
            sketch.customFrame=true;
            if(mode==10){sketch.frame.origin[2]=1;feature.distance=3;}
            else {sketch.frame.origin[2]=-1;feature.distance=4;}
        }
        definition.sketches={sketch};definition.extrusions.append(feature);
        CadViewport view;view.loadDocument(definition);
        const auto original=view.currentDocument();const int index=original.extrusions.size()-1;
        const auto body=original.extrusions[index].forgeBody;
        require(body&&original.extrusions[index].error.isEmpty(),"estrusione della matrice costruita");
        const auto bytes=writeBodyBinary(*body);const auto names=elementNamesOf(*body);
        require(bool(names),"nomi dell'estrusione disponibili");
        const auto verify=[&](const DocumentState &state) {
            const auto shape=state.extrusions[index].forgeBody;
            require(shape&&state.extrusions[index].error.isEmpty()&&writeBodyBinary(*shape)==bytes,"geometria estrusione persistente");
            const auto history=featureHistoryOf(*shape);require(bool(history),"storia dell'estrusione disponibile");
            for(FaceId face:shape->faces())require(history->isDeclared(EntityKind::Face,face.index),"tutte le facce dell'estrusione dichiarate");
            const auto metadata=declaredHistorySnapshot(state.extrusions[index],index,state.extrusions);
            require(metadata.history&&metadata.labels,"etichette emesse presenti nella cache del registro");
            bool side=false;
            for(const auto &cell:metadata.labels->faces)for(const auto &label:cell)side=side||label.rfind("side.",0)==0;
            require(side,"fianchi riferiti ai tratti dello schizzo");
            const auto next=elementNamesOf(*shape);
            require(next&&next->faces==names->faces&&next->edges==names->edges&&next->vertices==names->vertices,
                "tutti i nomi dell'estrusione conservati dopo riapertura e rigenerazione");
        };
        verify(original);
        const auto history=featureHistoryOf(*body);
        view.setHistoryPosition(index);view.setHistoryPosition(index+1);
        require(view.extrusions()[index].forgeBody==body&&featureHistoryOf(*body)==history,"rollback dell'estrusione senza ricalcolo");
        const QString path=directory.filePath(QStringLiteral("estrusione-%1.prt").arg(mode));
        require(saveDocumentFile(path,original,true).isEmpty(),"salvataggio etichette emesse");
        DocumentState loaded;require(loadDocumentFile(path,loaded).isEmpty()&&loaded.extrusions[index].cachedGeometry,"estrusione ripristinata dalla cache 7");
        CadViewport reopened;reopened.loadDocument(loaded);verify(reopened.currentDocument());
        require(reopened.rebuildAllFeatures()==0,"rigenerazione estrusione riaperta");verify(reopened.currentDocument());
        if(mode<10) {
            auto changed=original;changed.extrusions[index].distance*=1.5;
            for(auto &f:changed.extrusions)f.cachedGeometry=false;
            CadViewport longer;longer.loadDocument(changed);
            const auto next=elementNamesOf(*longer.extrusions()[index].forgeBody);
            require(next&&next->faces==names->faces&&next->edges==names->edges&&next->vertices==names->vertices,
                "nomi indipendenti dalla distanza di estrusione");
        }
        if(mode==0) {
            QString error;auto pending=original;
            pending.extrusions[index].forgeBody=forgeExtrusion(sketch,2,&error);
            require(pending.extrusions[index].forgeBody&&!featureHistoryOf(*pending.extrusions[index].forgeBody),"estrusione preparata senza calcolo dei nomi");
            require(saveDocumentFile(path,pending,true).isEmpty()&&!featureHistoryOf(*pending.extrusions[index].forgeBody),"salvataggio senza inferenza");
            require(loadDocumentFile(path,loaded).isEmpty(),"rilettura etichette preparate");
            CadViewport prepared;prepared.loadDocument(loaded);verify(prepared.currentDocument());
            for(FaceId f:body->faces())require(!entityEvolutionText(*body,EntityKind::Face,f.index).contains(QStringLiteral("nessuna provenienza")),
                "diagnostica della sorgente nota dello schizzo");
        }
    }
    // Limiti su una faccia obliqua e su una faccia curva, anche con secondo verso.
    for(bool curved:{false,true}) {
        DocumentState definition;SketchObject sketch=rectangle(-0.5,-0.5,1,1);
        const Frame3 plane(Vec3(-5,-5,3),normalized(Vec3(-0.2,0,1)),Vec3(1,0,0.2));
        const Body tool=curved?makeCylinder(Frame3(Vec3(0,-5,3),Vec3(0,1,0),Vec3(1,0,0)),2,10):makeBox(plane,20,20,20);
        const Vec3 point=curved?Vec3(0,0,1):plane.toGlobal(Vec3(5,5,0));
        FaceId limit;
        for(FaceId face:tool.faces())if(projectPoint(*tool.face(face).surface,point).distance<1e-8
            &&classifyPointOnFace(tool,face,point,1e-8)==PointLocation::Inside)limit=face;
        require(limit.valid(),"faccia limite della fixture");
        ExtrusionObject feature;feature.feature=BodyFeature::Extrusion;feature.featureId=97001;feature.sketchIndex=0;
        feature.extent=3;feature.extentRef.kind=5;feature.extentRef.index=0;feature.extentRef.point=faceReference(tool,limit,point);
        if(curved){feature.extrudeSides=2;feature.distance2=0.75;}
        definition.sketches={sketch};definition.extrusions={imported(tool),feature};
        CadViewport view;view.loadDocument(definition);const auto original=view.currentDocument();
        const auto shape=original.extrusions[1].forgeBody;
        require(shape&&original.extrusions[1].error.isEmpty(),"estrusione fino alla faccia costruita");
        const auto history=featureHistoryOf(*shape);require(history&&history->operandCount()==1,"faccia limite tra gli operandi della genealogia");
        for(FaceId face:shape->faces())require(history->isDeclared(EntityKind::Face,face.index),"facce limitate dichiarate");
        const FaceId actual=resolveFaceReference(*original.extrusions[0].forgeBody,feature.extentRef.point,1e-5,ReferenceState::Other);
        require(actual.valid(),"faccia limite risolta sul corpo importato");
        const auto sources=history->generated(EntityKind::Face,EntityKind::Face,0,actual.index);
        require(!sources.empty(),"coperchio generato dalla faccia limite effettiva");
        const auto names=elementNamesOf(*shape);const auto bytes=writeBodyBinary(*shape);
        const QString path=directory.filePath(curved?QStringLiteral("curva.prt"):QStringLiteral("obliqua.prt"));
        require(saveDocumentFile(path,original,true).isEmpty(),"salvataggio limite dichiarato");
        DocumentState loaded;require(loadDocumentFile(path,loaded).isEmpty()&&loaded.extrusions[1].cachedGeometry,"ripristino limite dalla cache");
        CadViewport reopened;reopened.loadDocument(loaded);
        require(reopened.rebuildAllFeatures()==0,"rigenerazione limite dichiarato");
        const auto other=reopened.extrusions()[1].forgeBody;const auto next=elementNamesOf(*other);
        require(writeBodyBinary(*other)==bytes&&next&&next->faces==names->faces&&next->edges==names->edges&&next->vertices==names->vertices,
            "nomi e geometria del limite stabili");
    }
    // Etichette corrotte nella cache: rifiuto atomico, definizione intatta.
    for(int corruption=0;corruption<5;++corruption) {
        DocumentState state;state.sketches={rectangle(0,0,2,2)};
        ExtrusionObject feature;feature.feature=BodyFeature::Extrusion;feature.featureId=97001;feature.sketchIndex=0;feature.distance=2;
        state.extrusions={feature};
        QString error;
        const auto fresh=forgeExtrusion(state.sketches[0],2,&error);
        require(bool(fresh),"estrusione per fixture etichette corrotte");
        feature.forgeBody=std::make_shared<const Body>(*fresh);
        auto history=makeHistory({},*feature.forgeBody);
        const auto faces=feature.forgeBody->faces();
        for(FaceId face:faces)if(corruption!=4||face!=faces.back())history.declareOrigins(EntityKind::Face,face.index,{});
        FaceAliases labels(std::size_t(history.resultSize(EntityKind::Face)));
        labels[std::size_t(faces.front().index)]={"side.L0"};
        if(corruption==0){labels.resize(labels.size()+2);labels.back()={"invalid"};}
        if(corruption==1)labels[std::size_t(faces.front().index)]={"side.L0","side.L0"};
        if(corruption==2)labels[std::size_t(faces.front().index)]={""};
        if(corruption==3)labels[std::size_t(faces.front().index)]={std::string(4097,'x')};
        if(corruption==4)labels[std::size_t(faces.back().index)]={"cap.end"};
        registerDeclaredHistory(feature.forgeBody,{},std::move(history),std::move(labels));
        ExtrusionObject root;root.feature=BodyFeature::Primitive;root.featureId=97000;
        root.forgeBody=std::make_shared<const Body>(makeBox(Frame3(),1,1,1));
        state.extrusions={root,feature};
        const QString path=directory.filePath(QStringLiteral("etichette-corrotte-%1.prt").arg(corruption));
        require(saveDocumentFile(path,state,true).isEmpty(),"salvataggio fixture corrotta");
        DocumentState loaded;require(loadDocumentFile(path,loaded).isEmpty(),"definizione leggibile con etichette corrotte");
        for(const auto &body:loaded.extrusions)require(!body.cachedGeometry&&!body.forgeBody,"cache etichette incoerenti rifiutata atomicamente");
    }
}

static void extrusionProfileSourceHistoryTest() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;

    DocumentState state;
    SketchObject sketch;
    sketch.storyId = 9783;
    sketch.segments = {{{-10,-2},{-8,-2}},{{0,0},{6,0}},{{6,0},{6,5}},{{6,5},{0,5}},{{0,5},{0,0}}};
    sketch.constructionSegments = {0};
    CurveObject circle;
    circle.tool = DrawingTool::Circle;
    circle.controlPoints = {{3,2.5},{4,2.5}};
    auto construction = circle;
    construction.construction = true;
    sketch.curves = {construction,circle};
    state.sketches = {sketch};

    ExtrusionObject feature;
    feature.feature = BodyFeature::Extrusion;
    feature.featureId = 9784;
    feature.sketchIndex = 0;
    feature.distance = 4;
    state.extrusions = {feature};

    const auto solid = [](const DocumentState &definition) {
        auto body = definition.extrusions.front();
        QString error;
        body.forgeBody = forgeExtrusion(definition.sketches.front(),body.distance,&error);
        require(body.forgeBody && error.isEmpty(),"estrusione con profilo e foro");
        registerFeatureGenealogy(body,0,definition.sketches,definition.extrusions);
        return body.forgeBody;
    };
    const auto pick = [](const Body &body, const Vec3 &point, const QString &source) {
        for (const auto face : body.faces()) {
            const auto name = elementName(body,EntityKind::Face,face.index);
            if (name.endsWith(source) && projectPoint(*body.face(face).surface,point).distance<1e-8
                && classifyPointOnFace(body,face,point,1e-8)==PointLocation::Inside)
                return faceReference(body,face,point);
        }
        throw std::runtime_error("fianco corrispondente al tratto dello schizzo");
    };
    const auto verify = [](const Body &body, const EdgePoint &ref, const Vec3 &point) {
        TopologyReferenceResolution resolution;
        const auto face = resolveFaceReference(body,ref,1e-8,ReferenceState::Other,&resolution);
        require(face.valid() && resolution.method==TopologyResolutionMethod::Name
            && projectPoint(*body.face(face).surface,point).distance<1e-8
            && classifyPointOnFace(body,face,point,1e-8)==PointLocation::Inside,
            "riferimento nominale sullo stesso fianco fisico");
    };
    const Vec3 onWall(3,0,2), onHole(3+std::sqrt(0.5),2.5+std::sqrt(0.5),2);
    QByteArray legacyBytes;
    DocumentState legacyDefinition;
    require(encodeDocumentDefinitionForDrawing(state,legacyBytes).isEmpty()
        && decodeDocument(legacyBytes,legacyDefinition).isEmpty(),"definizione storica senza token espliciti");
    const auto legacy = solid(legacyDefinition);
    const auto wall = pick(*legacy,onWall,QStringLiteral(":side.L1"));
    const auto hole = pick(*legacy,onHole,QStringLiteral(":side.C1.0"));
    const auto legacyNames = elementNamesOf(*legacy);
    EdgePoint wallEdge, wallVertex;
    for (const auto edge : faceBoundaryEdges(*legacy,FaceId(wall.subshape))) {
        const auto &e=legacy->edge(edge);
        const auto ref=edgeReference(*legacy,edge,e.curve->point(0.5 * (e.range.lo + e.range.hi)));
        if (ref.name.contains(wall.name)) wallEdge=ref;
        const auto vertex=vertexReference(*legacy,legacy->edgeStart(edge));
        if (vertex.name.contains(wall.name)) wallVertex=vertex;
    }
    require(!wallEdge.name.isEmpty()&&!wallVertex.name.isEmpty(),"nomi composti del fianco prima della modifica");

    History history;
    history.record(state);
    removeSketchEntities(state.sketches[0],{0},{0});
    const auto edited = solid(state);
    verify(*edited,wall,onWall);
    verify(*edited,hole,onHole);
    require(resolveEdgeReference(*edited,wallEdge,1e-8).valid()
        && resolveVertexReference(*edited,wallVertex,1e-8).valid(),"bordi e vertici composti sopravvivono alla compattazione");
    const auto editedNames = elementNamesOf(*edited);
    require(editedNames->faces==legacyNames->faces && editedNames->edges==legacyNames->edges
        && editedNames->vertices==legacyNames->vertices,"compattazione di segmenti e curve conserva anche coperchi, bordi e vertici");

    auto resized = state;
    for (auto &segment : resized.sketches[0].segments) {
        segment.first.ry() += 1.5;
        segment.second.ry() += 1.5;
    }
    for (auto &point : resized.sketches[0].curves[0].controlPoints) point.ry() += 1.5;
    const auto resizedBody = solid(resized);
    verify(*resizedBody,wall,onWall+Vec3(0,1.5,0));
    verify(*resizedBody,hole,onHole+Vec3(0,1.5,0));

    QByteArray bytes, drawing;
    DocumentState loaded;
    require(encodeDocument(state,bytes,false).isEmpty() && decodeDocument(bytes,loaded).isEmpty()
        && !loaded.extrusions[0].cachedGeometry,"formato corrente con sorgenti e senza cache");
    const auto reloaded = solid(loaded);
    verify(*reloaded,wall,onWall);
    verify(*reloaded,hole,onHole);
    require(encodeDocumentDefinitionForDrawing(state,drawing).isEmpty() && decodeDocument(drawing,loaded).isEmpty()
        && loaded.sketches[0].segmentSources.id(0)==1,"firma Tavola 2D conserva le sorgenti del formato corrente");

    require(history.undo(state) && state.sketches[0].segments.size()==5,"Undo ripristina gli indici legacy");
    verify(*solid(state),wall,onWall);
    require(history.redo(state) && state.sketches[0].segments.size()==4,"Redo ripristina la provenienza compatta");
    verify(*solid(state),wall,onWall);
    history.record(state);
    const auto retired = state.sketches[0].segmentSources.id(0);
    removeSketchEntities(state.sketches[0],{0},{});
    auto &profile = state.sketches[0];
    profile.segments.append({{0,0},{6,0}});
    const auto abandoned = profile.segmentSources.id(profile.segments.size()-1);
    const auto replacedBody = solid(state);
    const auto replacedNames = elementNamesOf(*replacedBody);
    require(abandoned != retired && replacedNames->find(EntityKind::Face,wall.name.toStdString()).empty(),
        "un nuovo tratto riceve una sorgente diversa da quella tolta");
    TopologyReferenceResolution missing;
    require(!resolveFaceReference(*replacedBody,wall,1e-8,ReferenceState::Same,&missing).valid()
        && missing.method==TopologyResolutionMethod::Missing,"fianco rimosso segnalato anche se il sostituto occupa lo stesso piano");
    require(!resolveEdgeReference(*replacedBody,wallEdge,1e-8,ReferenceState::Same,&missing).valid()
        && missing.method==TopologyResolutionMethod::Missing,"lo spigolo composto del fianco eliminato non segue il sostituto");
    require(!resolveVertexReference(*replacedBody,wallVertex,1e-8,ReferenceState::Same,&missing).valid()
        && missing.method==TopologyResolutionMethod::Missing,"il vertice composto del fianco eliminato non segue il sostituto");

    auto outerDefinition = legacyDefinition;
    auto &around=outerDefinition.sketches[0];
    around.curves.clear();
    around.constructionSegments.clear();
    around.segments={{{-2,-2},{8,-2}},{{8,-2},{8,7}},{{8,7},{-2,7}},{{-2,7},{-2,-2}}};
    around.customFrame=true;
    around.frame.origin[2]=-1;
    outerDefinition.extrusions[0].featureId=9785;
    outerDefinition.extrusions[0].distance=8;
    const auto outer=solid(outerDefinition);
    ExtrusionObject originalOp=legacyDefinition.extrusions.front(), outerOp=outerDefinition.extrusions.front(), joined;
    originalOp.forgeBody=legacy;
    outerOp.forgeBody=outer;
    joined.featureId=9786;
    joined.operation=int(::BooleanOperation::Union);
    joined.firstBody=0;
    joined.secondBody=1;
    QString mergeError;
    joined.forgeBody=forgeBoolean(legacy,outer,::BooleanOperation::Union,&mergeError);
    require(joined.forgeBody&&mergeError.isEmpty(),"Unione con un operando assorbito interamente");
    registerFeatureGenealogy(joined,2,{}, {originalOp,outerOp});
    require(!resolveFaceReference(*joined.forgeBody,wall,1e3,ReferenceState::Same,&missing).valid()
        && missing.method==TopologyResolutionMethod::Missing,"l’Unione conserva l’evidenza di un operando consumato");
    require(history.undo(state),"Undo ripristina il ramo prima della sostituzione del tratto");
    state.sketches[0].segments.append({{-6,0},{-5,0}});
    require(state.sketches[0].segmentSources.id(state.sketches[0].segments.size()-1)>abandoned,
            "un nuovo ramo dopo Undo non riusa un nome già emesso");
    {
        History drawingHistory;
        auto work = legacyDefinition;
        QByteArray before, after;
        require(drawingModelDefinitionHash(work,before).isEmpty(),"firma Tavola prima di Undo");
        drawingHistory.record(work);
        work.sketches[0].segments.append({{-6,0},{-5,0}});
        require(drawingHistory.undo(work) && work.sketches[0].segmentSources.next>0
            && drawingModelDefinitionHash(work,after).isEmpty() && before==after,
            "il contatore delle sorgenti ritirate non cambia la firma della Tavola");
    }
    std::cout << "PASS extrusion profile source history" << std::endl;
}

static void sheetExtrusionRoleHistoryTest() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;

    SketchObject sketch;
    sketch.storyId = 9787;
    sketch.segments = {{{0,0},{4,0}}};
    ExtrusionObject definition;
    definition.feature = BodyFeature::Extrusion;
    definition.featureId = 9788;
    definition.sketchIndex = 0;
    definition.distance = 3.;
    sketch.beforeFeatureId = definition.featureId;

    const auto model = [](const SketchObject &input, const ExtrusionObject &feature) {
        DocumentState state;
        state.sketches = {input};
        state.extrusions = {feature};
        CadViewport view;
        view.loadDocument(state);
        const auto built = view.currentDocument();
        const auto &result = built.extrusions.front();
        require(result.forgeBody && result.forgeBody->isSheet() && result.error.isEmpty(), "lamina estrusa dalla definizione");
        return built;
    };
    const auto midpoint = [](const Body &body, EdgeId id) {
        const auto &edge = body.edge(id);
        return edge.curve->point(0.5 * (edge.range.lo + edge.range.hi));
    };
    const auto edgeAt = [&](const Body &body, const Vec3 &point) {
        for (const auto id : body.edges())
            if (distance(midpoint(body, id), point) < 1e-8) return edgeReference(body, id, point);
        throw std::runtime_error("spigolo atteso sulla lamina");
    };
    const auto vertexAt = [](const Body &body, const Vec3 &point) {
        for (const auto id : body.vertices())
            if (distance(body.vertex(id).point, point) < 1e-8) return vertexReference(body, id);
        throw std::runtime_error("vertice atteso sulla lamina");
    };
    const auto verifyEdge = [&](const Body &body, const EdgePoint &ref, const Vec3 &expected) {
        TopologyReferenceResolution resolution;
        const auto id = resolveEdgeReference(body, ref, 1.e-9, ReferenceState::Other, &resolution);
        require(id.valid() && resolution.method == TopologyResolutionMethod::Name &&
                distance(midpoint(body, id), expected) < 1e-8, "ruolo dello spigolo risolto nello stesso ramo");
    };
    const auto verifyVertex = [](const Body &body, const EdgePoint &ref, const Vec3 &expected) {
        TopologyReferenceResolution resolution;
        const auto id = resolveVertexReference(body, ref, 1.e-9, ReferenceState::Other, &resolution);
        require(id.valid() && resolution.method == TopologyResolutionMethod::Name &&
                distance(body.vertex(id).point, expected) < 1e-8, "ruolo del vertice risolto nello stesso ramo");
    };
    const auto sameTables = [](const Body &a, const Body &b) {
        const auto first = elementNamesOf(a), second = elementNamesOf(b);
        return first && second && first->faces == second->faces && first->edges == second->edges &&
            first->vertices == second->vertices;
    };

    const auto original = model(sketch, definition);
    const auto body = original.extrusions.front().forgeBody;
    const auto names = elementNamesOf(*body);
    require(names && body->edges().size() == 4 && body->vertices().size() == 4, "lamina a quattro spigoli e quattro vertici");
    const std::array<Vec3,4> edgePoints{Vec3(2.,0.,0.), Vec3(2.,0.,3.), Vec3(0.,0.,1.5), Vec3(4.,0.,1.5)};
    const std::array<Vec3,4> vertexPoints{Vec3(0.,0.,0.), Vec3(4.,0.,0.), Vec3(0.,0.,3.), Vec3(4.,0.,3.)};
    std::array<EdgePoint,4> edges, vertices;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        edges[i] = edgeAt(*body, edgePoints[i]);
        vertices[i] = vertexAt(*body, vertexPoints[i]);
        require(edges[i].name.startsWith(QStringLiteral("BRepEdge(")) &&
                names->find(EntityKind::Edge, edges[i].name.toStdString()).size() == 1, "quattro nomi univoci degli spigoli");
        require(vertices[i].name.startsWith(QStringLiteral("BRepVertex(")) &&
                names->find(EntityKind::Vertex, vertices[i].name.toStdString()).size() == 1, "quattro nomi univoci dei vertici");
    }

    auto changed = definition;
    changed.distance = -5.;
    const auto negative = model(sketch, changed).extrusions.front().forgeBody;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        const auto reverseHeight = [](Vec3 point) { point[2] *= -5. / 3.; return point; };
        verifyEdge(*negative, edges[i], reverseHeight(edgePoints[i]));
        verifyVertex(*negative, vertices[i], reverseHeight(vertexPoints[i]));
    }
    changed.distance = 8.;
    const auto taller = model(sketch, changed).extrusions.front().forgeBody;
    verifyEdge(*taller, edges[1], {2,0,8});
    verifyVertex(*taller, vertices[3], {4,0,8});

    changed.distance = 6.;
    changed.extrudeSides = 1;
    const auto symmetric = model(sketch, changed).extrusions.front().forgeBody;
    verifyEdge(*symmetric, edges[0], {2,0,-3});
    verifyEdge(*symmetric, edges[1], {2,0,3});
    changed.extrudeSides = 2;
    changed.distance = 4.;
    changed.distance2 = 2.;
    const auto twoSided = model(sketch, changed).extrusions.front().forgeBody;
    verifyVertex(*twoSided, vertices[0], {0,0,-2});
    verifyVertex(*twoSided, vertices[3], {4,0,4});

    const auto legacyNames = legacyDrawingElementNames(*body);
    auto oldEdge = edges[1], oldVertex = vertices[3];
    oldEdge.name = QString::fromStdString(legacyNames->primary(EntityKind::Edge, oldEdge.subshape));
    oldVertex.name = QString::fromStdString(legacyNames->primary(EntityKind::Vertex, oldVertex.subshape));
    require(names->find(EntityKind::Edge, oldEdge.name.toStdString()).size() == 4
        && names->find(EntityKind::Vertex, oldVertex.name.toStdString()).size() == 4,
        "i nomi composti storici rimangono alias");
    verifyEdge(*body, oldEdge, edgePoints[1]);
    verifyVertex(*body, oldVertex, vertexPoints[3]);

    SketchObject chain = sketch;
    chain.segments.prepend({{0,0},{-4,0}});
    const auto linked = model(chain, definition).extrusions.front().forgeBody;
    const auto join = edgeAt(*linked, {0,0,1.5});
    const auto linkedNames = elementNamesOf(*linked);
    const auto railOfKept = QStringLiteral("BRepEdge(f9788:side.L1|rail.first)");
    const auto railOfRemoved = QStringLiteral("BRepEdge(f9788:side.L0|rail.first)");
    require(linkedNames->find(EntityKind::Edge, railOfKept.toStdString()) == std::vector<int>{join.subshape} &&
            linkedNames->find(EntityKind::Edge, railOfRemoved.toStdString()) == std::vector<int>{join.subshape},
            "il montante comune registra gli estremi originari di entrambi i tratti");
    auto keptRail = join, removedRail = join;
    keptRail.name = railOfKept;
    removedRail.name = railOfRemoved;
    const auto farCorner = vertexAt(*linked, {4,0,3});
    removeSketchEntities(chain, {0}, {});
    const auto single = model(chain, definition).extrusions.front().forgeBody;
    verifyEdge(*single, keptRail, {0,0,1.5});
    verifyVertex(*single, farCorner, {4,0,3});
    TopologyReferenceResolution missing;
    require(!resolveEdgeReference(*single, removedRail, 1000., ReferenceState::Same, &missing).valid() &&
            missing.method == TopologyResolutionMethod::Missing, "il ruolo rimosso non si riaggancia al montante coincidente");
    removeSketchEntities(chain, {0}, {});
    chain.segments.append({{0,0},{4,0}});
    const auto replaced = model(chain, definition).extrusions.front().forgeBody;
    require(!resolveVertexReference(*replaced, farCorner, 1000., ReferenceState::Same, &missing).valid() &&
            missing.method == TopologyResolutionMethod::Missing, "il nuovo segmento coincidente ha una sorgente diversa");

    {
        SketchObject distinct = sketch;
        distinct.segments.append({{10,0},{14,0}});
        const auto disconnected = model(distinct, definition).extrusions.front().forgeBody;
        const auto disjointNames = elementNamesOf(*disconnected);
        require(disconnected->shells().size() == 2 &&
            disjointNames->find(EntityKind::Edge, edges[1].name.toStdString()).size() == 1,
            "catene disgiunte con nomi indipendenti");
        verifyEdge(*disconnected, edges[1], {2,0,3});
    }
    {
        SketchObject curve;
        curve.storyId = sketch.storyId;
        CurveObject arc;
        arc.tool = DrawingTool::Arc;
        arc.controlPoints = {{0,0},{3,0},{0,3}};
        curve.curves = {arc};
        const auto first = model(curve, definition).extrusions.front().forgeBody;
        const auto ref = edgeAt(*first, {3. / std::sqrt(2.), 3. / std::sqrt(2.), 3});
        auto reversed = definition;
        reversed.distance = -2.;
        const auto second = model(curve, reversed).extrusions.front().forgeBody;
        require(ref.name.contains(QStringLiteral("side.C0.0")), "ruolo emesso per il tratto di un arco");
        verifyEdge(*second, ref, {3. / std::sqrt(2.), 3. / std::sqrt(2.), -2});
    }
    {
        const Vec3 offset(9,3,2);
        BodyHistory history;
        auto transformed = definition;
        transformed.feature = BodyFeature::Transform;
        transformed.featureId = 9789;
        transformed.firstBody = 0;
        transformed.forgeBody = std::make_shared<const Body>(transformBody(*body, Transform3::translation(offset), &history));
        registerDeclaredHistory(transformed.forgeBody, {body}, std::move(history));
        registerFeatureGenealogy(transformed, 1, {sketch}, original.extrusions);
        verifyEdge(*transformed.forgeBody, edges[1], edgePoints[1] + offset);
        verifyVertex(*transformed.forgeBody, vertices[3], vertexPoints[3] + offset);

        const auto intermediate = forgeExtrusion(sketch, definition.distance, nullptr);
        auto rebased = definition;
        rebased.forgeBody = std::make_shared<const Body>(transformBody(*intermediate, Transform3::translation(offset), &history));
        registerDeclaredHistory(rebased.forgeBody, {intermediate}, std::move(history));
        registerFeatureGenealogy(rebased, 0, {sketch}, {});
        verifyEdge(*rebased.forgeBody, edges[1], edgePoints[1] + offset);
        verifyVertex(*rebased.forgeBody, vertices[3], vertexPoints[3] + offset);
    }
    for (const bool cache : {true,false}) {
        QByteArray bytes;
        DocumentState decoded;
        require(encodeDocument(original, bytes, cache).isEmpty() && decodeDocument(bytes, decoded).isEmpty()
            && decoded.extrusions.front().cachedGeometry == cache, "codec della lamina con e senza cache");
        CadViewport view;
        view.loadDocument(decoded);
        require(sameTables(*body, *view.extrusions().front().forgeBody), "ruoli e nomi storici conservati alla riapertura");
    }
    const auto metadata = declaredHistorySnapshot(original.extrusions.front(), 0, original.extrusions);
    require(metadata.history && metadata.labels && !metadata.labels->edges.empty() && !metadata.labels->vertices.empty(),
            "spigoli e vertici presenti nella genealogia dichiarata");
    {
        auto historical = original;
        auto &copy = historical.extrusions.front();
        copy.forgeBody = std::make_shared<const Body>(*body);
        registerDeclaredHistory(copy.forgeBody, {}, *metadata.history, metadata.labels->faces);
        QByteArray bytes;
        DocumentState decoded;
        require(encodeDocument(historical, bytes, true).isEmpty() && decodeDocument(bytes, decoded).isEmpty()
            && decoded.extrusions.front().cachedGeometry, "cache precedente con sole etichette delle facce");
        CadViewport view;
        view.loadDocument(decoded);
        verifyEdge(*view.extrusions().front().forgeBody, oldEdge, edgePoints[1]);
        require(view.rebuildAllFeatures() == 0 && sameTables(*body, *view.extrusions().front().forgeBody),
            "la rigenerazione della cache storica emette i ruoli");
    }
    SpatialCurve3D bridge;
    bridge.id = 1;
    bridge.spline = true;
    bridge.bridge.emplace();
    (*bridge.bridge)[0].source = {4, 0, {}, oldEdge, definition.featureId};
    (*bridge.bridge)[0].position = .5;
    (*bridge.bridge)[1].source = {3, 0, {}, oldVertex, definition.featureId};
    (*bridge.bridge)[1].tangent = false;
    ExtrusionObject dependent;
    dependent.feature = BodyFeature::SpatialSketch;
    dependent.featureId = 9789;
    dependent.spatialSketch = {2, {bridge}};
    const auto endsOf = [](const DocumentState &document) -> const SpatialBridge & {
        return *document.extrusions.at(1).spatialSketch.entities.front().bridge;
    };
    const auto editEnds = [](DocumentState &document) -> SpatialBridge & {
        return *document.extrusions[1].spatialSketch.entities[0].bridge;
    };
    const auto historicalBridge = [&](bool faceLabelsOnly, double distance = 3.) {
        auto fixture = original;
        auto &source = fixture.extrusions.front();
        source.distance = distance;
        if (faceLabelsOnly) {
            source.forgeBody = std::make_shared<const Body>(*body);
            auto history = makeHistory({}, *source.forgeBody);
            for (const auto face : source.forgeBody->faces()) history.declareOrigins(EntityKind::Face, face.index, {});
            registerDeclaredHistory(source.forgeBody, {}, std::move(history), metadata.labels->faces);
        }
        fixture.extrusions.append(dependent);
        QByteArray bytes;
        DocumentState cached;
        require(encodeDocument(fixture, bytes, true).isEmpty() && decodeDocument(bytes, cached).isEmpty()
                && cached.extrusions.front().cachedGeometry && endsOf(cached)[0].source.point.name == oldEdge.name,
                "file di prova con ponte storico sul B-rep salvato");
        return cached;
    };
    for (const bool faceLabelsOnly : {false, true}) {
        const auto cached = historicalBridge(faceLabelsOnly);
        QByteArray bytes;
        DocumentState fingerprint;
        require(encodeDocumentDefinitionForDrawing(cached, bytes).isEmpty() && decodeDocument(bytes, fingerprint).isEmpty()
                && endsOf(fingerprint)[0].source.point.name == oldEdge.name
                && endsOf(fingerprint)[1].source.point.name == oldVertex.name,
                "l'impronta della tavola conserva gli alias composti");
        DocumentState saved;
        require(encodeDocument(cached, bytes, false).isEmpty() && decodeDocument(bytes, saved).isEmpty()
                && endsOf(saved)[0].source.point.name == edges[1].name
                && endsOf(saved)[1].source.point.name == vertices[3].name
                && !saved.extrusions.front().forgeBody,
                "il salvataggio senza cache conserva i ruoli dello spigolo e del vertice");
        require(endsOf(saved)[0].source.point.subshape == oldEdge.subshape
                && endsOf(saved)[0].source.point.context == oldEdge.context
                && endsOf(saved)[0].source.point.z == oldEdge.z && endsOf(saved)[0].position == .5,
                "la migrazione conserva indice, punto, contesto e frazione del ponte");
        if (faceLabelsOnly) {
            DocumentState resaved;
            require(encodeDocument(cached, bytes, true).isEmpty() && decodeDocument(bytes, resaved).isEmpty()
                    && resaved.extrusions.front().cachedGeometry
                    && endsOf(resaved)[0].source.point.name == edges[1].name
                    && endsOf(resaved)[1].source.point.name == vertices[3].name,
                    "la nuova cache conserva la genealogia e i ruoli recuperati");
        }
        CadViewport view;
        view.loadDocument(cached);
        const auto &loaded = view.extrusions().at(1);
        require(loaded.curve && loaded.error.isEmpty()
                && distance(loaded.curve->point(0.), edgePoints[1]) < 1e-8
                && distance(loaded.curve->point(1.), vertexPoints[3]) < 1e-8,
                "il ponte storico funziona appena aperto sulla cache");
        auto reversed = definition;
        reversed.distance = -5.;
        require(view.updateBody(0, reversed).isEmpty(), "inversione dell'estrusione prima del salvataggio");
        const auto &updated = view.extrusions().at(1);
        require(updated.curve && updated.error.isEmpty()
                && distance(updated.curve->point(0.), Vec3(2.,0.,-5.)) < 1e-8
                && distance(updated.curve->point(1.), Vec3(4.,0.,-5.)) < 1e-8,
                "il ponte segue entrambi i ruoli anche dopo il cambio di verso");
        view.undo();
        require(view.extrusions().at(1).curve &&
                distance(view.extrusions().at(1).curve->point(0.), edgePoints[1]) < 1e-8,
                "annulla ripristina il ponte nello stato originale");
    }
    auto disputed = historicalBridge(false);
    const auto verifyDeclined = [&](DocumentState state, const char *description) {
        migrateLegacySheetReferences(state);
        require(endsOf(state)[0].source.point.name == oldEdge.name, description);
    };
    {
        auto bad = disputed;
        editEnds(bad)[0].source.point.x = 5.;
        verifyDeclined(bad, "il punto sul prolungamento dello spigolo non lo verifica");
        bad = disputed;
        editEnds(bad)[0].source.point.x = 4.;
        verifyDeclined(bad, "lo spigolo all'angolo è ambiguo fra due candidati");
        bad = disputed;
        editEnds(bad)[0].source.point.subshape = edges[0].subshape;
        verifyDeclined(bad, "l'indice di un altro spigolo omonimo non viene promosso");
        bad = disputed;
        ++editEnds(bad)[0].source.point.context;
        verifyDeclined(bad, "il contesto topologico diverso non viene promosso");
        bad = disputed;
        editEnds(bad)[0].source.featureId = 987654;
        verifyDeclined(bad, "l'indice di un proprietario diverso non sostituisce l'identità salvata");
        bad = disputed;
        bad.extrusions[0].cachedGeometry = false;
        verifyDeclined(bad, "un B-rep di runtime senza cache verificata non è un testimone");
        verifyDeclined(historicalBridge(true, 5.), "i ruoli rigenerati richiedono la stessa geometria della cache storica");
    }
    {
        ExtrusionObject extend;
        extend.feature = BodyFeature::SheetExtend;
        extend.featureId = 9790;
        extend.firstBody = 0;
        extend.blendBaseFeature = definition.featureId;
        extend.blendEdges = {oldEdge};
        disputed.extrusions.append(extend);
        auto foreign = extend;
        foreign.featureId = 9791;
        foreign.blendBaseFeature = 987654;
        disputed.extrusions.append(foreign);
        migrateLegacySheetReferences(disputed);
        require(disputed.extrusions.at(2).blendEdges.front().name == edges[1].name
                && disputed.extrusions.at(3).blendEdges.front().name == oldEdge.name,
                "il bordo dell'estensione riceve il ruolo sulla sola base originaria");
    }
    for (const bool vertex : {false,true}) {
        auto corrupt = original;
        auto &copy = corrupt.extrusions.front();
        copy.forgeBody = std::make_shared<const Body>(*body);
        auto aliases = *metadata.labels;
        if (vertex) {
            aliases.vertices.assign(aliases.vertices.size() + 1, {});
            aliases.vertices.back() = {"side.L0|end.last"};
        } else {
            auto &cell = aliases.edges.at(std::size_t(edges[0].subshape));
            cell.push_back(cell.front());
        }
        registerDeclaredHistory(copy.forgeBody, {}, *metadata.history, std::move(aliases));
        QByteArray bytes;
        DocumentState decoded;
        require(encodeDocument(corrupt, bytes, true).isEmpty() && decodeDocument(bytes, decoded).isEmpty()
                && !decoded.extrusions.front().forgeBody && decoded.sketches.size() == 1,
                "cache con ruolo duplicato o vertice inesistente rifiutata atomicamente");
    }
    std::cout << "PASS sheet extrusion roles, aliases, history and .prt" << std::endl;
}

static void compactTopologyAliasHistoryTest() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;

    const auto declare = [](const ForgeBody &body, const std::vector<ForgeBody> &operands,
                            BodyHistory history, std::size_t length, char key, bool shared) {
        FaceAliases labels(std::size_t(history.resultSize(EntityKind::Face)));
        for (const auto face : body->faces()) {
            if (operands.empty()) history.declareOrigins(EntityKind::Face, face.index, {});
            labels[std::size_t(face.index)] = {std::string(length, key) + (shared ? "" : std::to_string(face.index))};
        }
        registerDeclaredHistory(body, operands, std::move(history), std::move(labels));
    };
    const auto model = [&](std::size_t labelLength, char key, const Vec3 &offset = Vec3(), bool shared = false) {
        ExtrusionObject feature;
        feature.feature = BodyFeature::Primitive;
        feature.featureId = 9782;
        feature.forgeBody = std::make_shared<const Body>(makeBox(Frame3(offset, Vec3(0,0,1), Vec3(1,0,0)), 4., 4., 4.));
        declare(feature.forgeBody, {}, makeHistory({}, *feature.forgeBody), labelLength, key, shared);
        registerFeatureGenealogy(feature, 0, {}, {});
        return feature.forgeBody;
    };
    const auto facePoint = [](const Body &body, FaceId face) {
        Vec3 point;
        const auto fins = body.loopFins(body.face(face).loops.front());
        for (const auto fin : fins) point += body.vertex(body.finStart(fin)).point / double(fins.size());
        return point;
    };
    const auto pick = [&](const Body &body, EntityKind kind) {
        if (kind == EntityKind::Face) {
            const auto face = body.faces().front();
            return faceReference(body, face, facePoint(body, face));
        }
        if (kind == EntityKind::Edge) {
            const auto id = body.edges().front();
            const auto &edge = body.edge(id);
            return edgeReference(body, id, edge.curve->point(.5 * (edge.range.lo + edge.range.hi)));
        }
        return vertexReference(body, body.vertices().front());
    };
    const auto resolve = [](const Body &body, EntityKind kind, const EdgePoint &ref, ReferenceState state,
                            TopologyReferenceResolution &info) {
        if (kind == EntityKind::Face) return resolveFaceReference(body, ref, 100., state, &info).index;
        if (kind == EntityKind::Edge) return resolveEdgeReference(body, ref, 100., state, &info).index;
        return resolveVertexReference(body, ref, 100., state, &info).index;
    };
    const std::array<std::pair<EntityKind, std::size_t>, 3> sizes{{
        {EntityKind::Face, 170}, {EntityKind::Edge, 90}, {EntityKind::Vertex, 45}
    }};
    TopologyReferenceResolution resolution;
    for (const auto &[kind, length] : sizes) {
        const auto original = model(length, 'a');
        const auto ref = pick(*original, kind);
        require(ref.name.startsWith(QStringLiteral("f9782:H")) && ref.name.size() == 23,
                "il kernel genera davvero un alias compatto");
        require(resolve(*original, kind, ref, ReferenceState::Same, resolution) == ref.subshape
                && resolution.method == TopologyResolutionMethod::Name, "alias compatto corrente riconosciuto");

        const auto replaced = model(length, 'b');
        for (const auto state : {ReferenceState::Same, ReferenceState::Other})
            require(resolve(*replaced, kind, ref, state, resolution) < 0
                    && resolution.method == TopologyResolutionMethod::Missing
                    && resolution.warning.contains(QStringLiteral("compatto")),
                    "hash scomparso in presenza di geometria e ID coincidenti");
        const auto translated = model(length, 'a', {12,3,7});
        auto staleIndex = ref;
        staleIndex.subshape = -1;
        require(resolve(*translated, kind, staleIndex, ReferenceState::Other, resolution) == ref.subshape
                && resolution.method == TopologyResolutionMethod::Name, "hash conservato dopo traslazione con indice assente");

        auto wrongType = ref;
        wrongType.geometry = 99;
        require(resolve(*original, kind, wrongType, ReferenceState::Same, resolution) < 0
                && resolution.method == TopologyResolutionMethod::Missing, "tipo geometrico incompatibile con l'alias");
    }

    const auto shared = model(170, 'a', {}, true);
    auto point = pick(*shared, EntityKind::Face);
    require(resolve(*shared, EntityKind::Face, point, ReferenceState::Same, resolution) == point.subshape
            && resolution.method == TopologyResolutionMethod::Name && resolution.candidates == 6,
            "il punto sul solo candidato con alias condiviso lo identifica");
    const auto corner = shared->vertex(shared->vertices().front()).point;
    auto ambiguous = point;
    ambiguous.x = corner.x(); ambiguous.y = corner.y(); ambiguous.z = corner.z();
    require(resolve(*shared, EntityKind::Face, ambiguous, ReferenceState::Same, resolution) < 0
            && resolution.method == TopologyResolutionMethod::Ambiguous && resolution.candidates == 6,
            "più facce con l'alias sullo stesso punto restano ambigue");
    auto outside = point;
    outside.x = outside.y = outside.z = 15.;
    require(resolve(*shared, EntityKind::Face, outside, ReferenceState::Other, resolution) < 0
            && resolution.method == TopologyResolutionMethod::Ambiguous, "nessuna faccia con l'alias contiene il punto");
    auto ordinary = point;
    ordinary.name = QStringLiteral("f9782:H000000000000000z");
    require(resolve(*shared, EntityKind::Face, ordinary, ReferenceState::Same, resolution) == ordinary.subshape
            && resolution.method == TopologyResolutionMethod::Identity, "una sequenza non esadecimale mantiene la risoluzione ordinaria");

    ExtrusionObject root;
    root.feature = BodyFeature::Primitive;
    root.featureId = 9782;
    root.primitive.size[0] = root.primitive.size[1] = root.primitive.size[2] = 4.;
    buildGeometry(root, 0, {}, {});
    const auto rootBody = root.forgeBody;
    require(rootBody && root.error.isEmpty(), "primitiva di partenza");
    ExtrusionObject moved;
    moved.feature = BodyFeature::Transform;
    moved.featureId = 9783;
    moved.firstBody = 0;
    moved.move.translation[0] = 1.;
    BodyHistory history;
    moved.forgeBody = std::make_shared<const Body>(transformBody(*rootBody, Transform3::translation({1,0,0}), &history));
    declare(moved.forgeBody, {rootBody}, std::move(history), 170, 't', false);
    registerFeatureGenealogy(moved, 1, {}, {root,moved});
    const auto oldNames = legacyDrawingElementNames(*moved.forgeBody);
    require(bool(oldNames), "tabella dei nomi della sola feature");
    const auto direct = pick(*moved.forgeBody, EntityKind::Face);
    auto oldRef = direct;
    oldRef.name = QString::fromStdString(oldNames->primary(EntityKind::Face, oldRef.subshape));
    require(oldRef.name.startsWith(QStringLiteral("f9783:H")) && oldRef.name != direct.name,
            "hash storico differente dal nome genealogico corrente");
    require(resolve(*moved.forgeBody, EntityKind::Face, oldRef, ReferenceState::Same, resolution) < 0,
            "il risultato rigenerato non prova l'alias della sola feature");

    DocumentState document;
    document.extrusions = {root,moved};
    QByteArray bytes;
    DocumentState cached;
    require(encodeDocument(document, bytes, true).isEmpty() && decodeDocument(bytes, cached).isEmpty() &&
            cached.extrusions.at(1).cachedGeometry, "cache B-rep verificata dal lettore .prt");
    for (int i = 0; i < cached.extrusions.size(); ++i)
        registerFeatureGenealogy(cached.extrusions.at(i), i, cached.sketches, cached.extrusions);
    const auto &snapshot = *cached.extrusions.at(1).forgeBody;
    require(resolve(snapshot, EntityKind::Face, oldRef, ReferenceState::Same, resolution) == oldRef.subshape
            && resolution.method == TopologyResolutionMethod::Name, "la cache storica verifica il digest e il riferimento");
    require(resolve(snapshot, EntityKind::Face, oldRef, ReferenceState::Other, resolution) < 0,
            "la cache non viene usata come prova su un'altra base");
    auto mismatched = oldRef;
    mismatched.subshape = snapshot.faces().back().index;
    require(resolve(snapshot, EntityKind::Face, mismatched, ReferenceState::Same, resolution) < 0,
            "indice diverso dal testimone storico");
    mismatched = oldRef;
    ++mismatched.context;
    require(resolve(snapshot, EntityKind::Face, mismatched, ReferenceState::Same, resolution) < 0,
            "contesto diverso dal testimone storico");
    mismatched = oldRef;
    mismatched.x += 100.;
    require(resolve(snapshot, EntityKind::Face, mismatched, ReferenceState::Same, resolution) < 0,
            "punto esterno alla faccia storica");

    ExtrusionObject dependent;
    dependent.feature = BodyFeature::DatumPlane;
    dependent.featureId = 9784;
    dependent.datum.refs = {{5, 1, {}, oldRef, moved.featureId}};
    cached.extrusions.append(dependent);
    auto foreign = dependent;
    foreign.featureId = 9785;
    foreign.datum.refs.front().featureId = 987654;
    cached.extrusions.append(foreign);
    DocumentState fingerprint;
    require(encodeDocumentDefinitionForDrawing(cached, bytes).isEmpty() && decodeDocument(bytes, fingerprint).isEmpty()
            && fingerprint.extrusions.at(2).datum.refs.front().point.name == oldRef.name,
            "l'impronta della tavola conserva l'alias storico");
    DocumentState saved;
    require(encodeDocument(cached, bytes, false).isEmpty() && decodeDocument(bytes, saved).isEmpty() &&
            !saved.extrusions.at(1).cachedGeometry && saved.extrusions.at(2).datum.refs.front().point.name == direct.name,
            "il salvataggio senza cache promuove il nome verificato nella definizione");
    require(saved.extrusions.at(3).datum.refs.front().point.name == oldRef.name,
            "il salvataggio conserva l'alias di un altro proprietario");
    const auto rebuiltRef = saved.extrusions.at(2).datum.refs.front().point;
    for (int i = 0; i < 2; ++i)
        buildGeometry(saved.extrusions[i], i, saved.sketches, saved.extrusions);
    const auto rebuilt = saved.extrusions.at(1).forgeBody;
    require(rebuilt && resolve(*rebuilt, EntityKind::Face, rebuiltRef, ReferenceState::Same, resolution) == rebuiltRef.subshape,
            "il nome promosso si risolve dopo la rigenerazione senza snapshot");
    std::cout << "PASS compact topology aliases, verified snapshot and .prt" << std::endl;
}

#endif

#ifndef FORGECAD_TEST_EXTRUSION_HISTORY_H
#define FORGECAD_TEST_EXTRUSION_HISTORY_H

static void extrusionHistoryTest() {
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
            for(const auto &cell:*metadata.labels)for(const auto &label:cell)side=side||label.rfind("side.",0)==0;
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

#endif

static void mappingAndFillTools() {
    using namespace ForgeCad;using namespace Kernel;
    DocumentState initial;SketchObject boundary;boundary.name="Area";
    boundary.segments={{{0,0},{20,0}},{{20,0},{20,12}},{{20,12},{0,12}},{{0,12},{0,0}}};initial.sketches={boundary};
    ExtrusionObject seed;seed.feature=BodyFeature::Primitive;seed.name="Sorgente";seed.primitive.origin[0]=-50;initial.extrusions={seed};
    CadViewport view;view.loadDocument(initial);GeometryRef contour;contour.kind=7;contour.index=0;
    for(int kind=3;kind<=6;++kind) {
        PatternParameters p;p.kind=kind;p.refs={contour};p.spacing=4;p.spacing2=4;p.angle=0;
        std::vector<Transform3> places;QString error;
        require(patternPlacements(p,1,view.sketches(),view.extrusions(),places,&error,0),qPrintable(error));
        require(!places.empty()&&places.size()<=500,"riempimento con numero di copie valido");
        if(kind==3)require(places.size()==15,"riempimento rettangolare esatto");
        for(const auto &t:places){const Vec3 p=t.applyToPoint(Vec3(-50,0,0));require(p.x()>=-1e-7&&p.x()+1<=20+1e-7&&p.y()>=-1e-7&&p.y()+1<=12+1e-7,"copia oltre il contorno");}
    }
    auto hole=initial;hole.sketches[0].segments.append({{3,3},{7,3}});hole.sketches[0].segments.append({{7,3},{7,7}});hole.sketches[0].segments.append({{7,7},{3,7}});hole.sketches[0].segments.append({{3,7},{3,3}});
    CadViewport withHole;withHole.loadDocument(hole);PatternParameters p;p.kind=3;p.refs={contour};p.spacing=4;p.spacing2=4;p.angle=0;
    std::vector<Transform3> places;QString error;require(patternPlacements(p,1,withHole.sketches(),withHole.extrusions(),places,&error,0),qPrintable(error));
    require(places.size()<15,"copie nel foro escluse");
    auto touching=initial;touching.extrusions[0].primitive.size[0]=3;touching.extrusions[0].primitive.size[1]=3;
    touching.sketches[0].segments={{{0,0},{9,0}},{{9,0},{9,9}},{{9,9},{0,9}},{{0,9},{0,0}},{{3,3},{6,3}},{{6,3},{6,6}},{{6,6},{3,6}},{{3,6},{3,3}}};
    CadViewport coincident;coincident.loadDocument(touching);auto grid=p;grid.spacing=3;grid.spacing2=3;
    require(patternPlacements(grid,1,coincident.sketches(),coincident.extrusions(),places,&error,0)&&places.size()==8,"foro coincidente con l'ingombro escluso");
    ExtrusionObject fill;fill.feature=BodyFeature::Pattern;fill.firstBody=0;fill.name="Riempimento";fill.pattern=p;
    require(view.createBody(fill).isEmpty(),"creazione ripetizione di riempimento");const auto filled=view.currentDocument();
    require(filled.extrusions.size()>1&&!view.isBodyVisibleInScene(0),"originale fuori contorno consumato");
    view.undo();require(view.extrusions().size()==1,"undo riempimento");view.redo();require(view.extrusions().size()==filled.extrusions.size(),"redo riempimento");
    QByteArray bytes;require(encodeDocument(view.currentDocument(),bytes).isEmpty(),"codec riempimento");DocumentState decoded;require(decodeDocument(bytes,decoded).isEmpty(),"lettura riempimento");
    require(decoded.extrusions[1].pattern.kind==3&&decoded.extrusions[1].pattern.refs.size()==1,"pattern e contorno persistenti");
    p.spacing=.001;p.spacing2=.001;require(!patternPlacements(p,1,withHole.sketches(),withHole.extrusions(),places,&error,0)&&places.empty(),"limite copie prima della geometria");
    // Sviluppo associativo di una faccia cilindrica e nuova identita' di corpo.
    DocumentState cylindrical;ExtrusionObject c;c.feature=BodyFeature::Primitive;c.primitive.kind=PrimitiveKind::Cylinder;c.primitive.size[0]=10;c.primitive.size[1]=20;cylindrical.extrusions={c};CadViewport cylinder;cylinder.loadDocument(cylindrical);
    const auto carrier=cylinder.extrusions()[0].forgeBody;FaceId side;for(auto f:carrier->faces())if(carrier->face(f).surface->type()==SurfaceType::Cylinder)side=f;
    GeometryRef face;face.kind=5;face.index=0;face.point.subshape=side.index;face.point.geometry=int(SurfaceType::Cylinder);face.point.x=10;face.point.z=10;
    GeometryRef plane;plane.kind=1;plane.index=0;ExtrusionObject flat;flat.feature=BodyFeature::SurfaceTools;flat.surfaceTool.mode=3;flat.firstBody=0;flat.surfaceTool.targets={face,plane};
    require(cylinder.createBody(flat).isEmpty(),"sviluppo associativo");require(cylinder.extrusions()[0].modelBodyId!=cylinder.extrusions()[1].modelBodyId,"sviluppo indipendente dal cilindro");
    require(cylinder.isBodyVisibleInScene(0)&&cylinder.isBodyVisibleInScene(1),"sorgente sviluppo conservata");
    require(encodeDocument(cylinder.currentDocument(),bytes).isEmpty()&&decodeDocument(bytes,decoded).isEmpty(),"codec mappatura schema2");
    require(decoded.extrusions[1].surfaceTool.mode==3&&decoded.extrusions[1].surfaceTool.targets.size()==2,"riferimenti sviluppo persistenti");
    ExtrusionObject seedBox;seedBox.feature=BodyFeature::Primitive;seedBox.primitive.origin[0]=-2;seedBox.primitive.origin[1]=-1;seedBox.primitive.size[0]=4;seedBox.primitive.size[1]=2;
    require(cylinder.createBody(seedBox).isEmpty(),"sorgente deformazione");
    ExtrusionObject wrap;wrap.feature=BodyFeature::SurfaceTools;wrap.firstBody=2;wrap.surfaceTool.mode=4;wrap.surfaceTool.targets={face,plane};wrap.surfaceTool.mappingU=kHalfPi;wrap.surfaceTool.mappingV=10;
    require(cylinder.createBody(wrap).isEmpty(),"deformazione associativa");
    require(std::fabs(massProperties(*cylinder.extrusions().last().forgeBody).volume-8.4)<1e-4,"volume deformazione applicativa");
    require(encodeDocument(cylinder.currentDocument(),bytes).isEmpty()&&decodeDocument(bytes,decoded).isEmpty(),"codec deformazione");
    require(decoded.extrusions.last().surfaceTool.mode==4&&decoded.extrusions.last().surfaceTool.mappingU==kHalfPi,"ancoraggio deformazione persistente");
    const auto baseKey=Gui::FeaturePreviewBuilder::previewKey(wrap,-1);
    for(int parameter=0;parameter<10;++parameter) {
        auto changed=wrap;auto &m=changed.surfaceTool;
        if(parameter==0)m.mappingU+=.01;
        if(parameter==1)m.mappingV+=.01;
        if(parameter==2)m.mappingX+=1;
        if(parameter==3)m.mappingY+=1;
        if(parameter==4)m.mappingAngle+=1;
        if(parameter==5)m.mappingOffset+=1;
        if(parameter==6)m.mappingCopy=!m.mappingCopy;
        if(parameter==7)m.mappingRigid=true;
        if(parameter==9)m.mappingQuilt=true;
        if(parameter==8){GeometryRef source;source.kind=11;source.index=2;m.sources={source};}
        require(Gui::FeaturePreviewBuilder::previewKey(changed,-1)!=baseKey,"ogni parametro di mappatura invalida anteprima e modifica");
    }
    CadViewport reopened;reopened.loadDocument(decoded);require(reopened.extrusions().last().forgeBody&&reopened.extrusions().last().error.isEmpty(),"rigenerazione deformazione riaperta");
    cylinder.undo();require(cylinder.extrusions().size()==3,"Undo deformazione");cylinder.redo();require(cylinder.extrusions().size()==4,"Redo deformazione");
    auto quiltDefinition=wrap;quiltDefinition.surfaceTool.mappingQuilt=true;
    require(cylinder.createBody(quiltDefinition).isEmpty(),"piegatura applicativa da quilt appiattito");
    require(encodeDocument(cylinder.currentDocument(),bytes).isEmpty()&&decodeDocument(bytes,decoded).isEmpty(),"codec quilt schema6");
    require(decoded.extrusions.last().surfaceTool.mappingQuilt&&!decoded.extrusions.last().surfaceTool.mappingRigid,"metodo quilt persistente");
    auto quiltJson=QJsonDocument::fromJson(surfaceToolsExtras(cylinder.extrusions())).object();
    require(quiltJson["schema"].toInt()==6,"schema6 per mappa piano/quilt");
    quiltJson["schema"]=5;auto atomicQuilt=cylinder.extrusions();
    require(!applySurfaceToolsExtras(QJsonDocument(quiltJson).toJson(),atomicQuilt).isEmpty()&&atomicQuilt.last().surfaceTool.mappingQuilt,"downgrade quilt rifiutato atomicamente");
    auto quiltRead=decoded;quiltRead.extrusions.last().cachedGeometry=false;quiltRead.extrusions.last().forgeBody.reset();quiltRead.extrusions.last().display={};
    CadViewport quiltAgain;quiltAgain.loadDocument(quiltRead);
    require(quiltAgain.extrusions().last().forgeBody&&quiltAgain.extrusions().last().error.isEmpty(),"quilt rigenerato senza cache");
    // La mappa piano/superfici si riusa finche' vivono i corpi destinazione: a ogni
    // spostamento il risultato e' quello di una mappa costruita da capo su una copia.
    {
        const auto live=cylinder.extrusions();const int owner=live.size()-1;
        auto separate=live;
        for(auto &body:separate)if(body.forgeBody)body.forgeBody=Kernel::publishBody(Kernel::Body(*body.forgeBody));
        for(double shift:{0.,.05,0.}) {
            auto reused=live[owner],rebuilt=separate[owner];
            reused.surfaceTool.mappingX=rebuilt.surfaceTool.mappingX=quiltDefinition.surfaceTool.mappingX+shift;
            buildSurfaceMapping(reused,owner,cylinder.sketches(),live);
            buildSurfaceMapping(rebuilt,owner,cylinder.sketches(),separate);
            require(reused.forgeBody&&rebuilt.forgeBody&&reused.error.isEmpty()&&reused.notice==rebuilt.notice,"piegatura con mappa riusata");
            require(Kernel::writeBodyBinary(*reused.forgeBody)==Kernel::writeBodyBinary(*rebuilt.forgeBody),"mappa riusata identica a quella nuova");
        }
    }
    cylinder.undo();require(cylinder.extrusions().size()==4,"Undo piegatura quilt");cylinder.redo();require(cylinder.extrusions().last().surfaceTool.mappingQuilt,"Redo piegatura quilt");
    // Il nuovo appiattimento usa schema7; i vecchi metodi restano distinti.
    DocumentState flattenState;flattenState.extrusions={seedBox};CadViewport flattenView;flattenView.loadDocument(flattenState);
    const auto flattenSource=flattenView.extrusions()[0].forgeBody;const auto flattenFace=flattenSource->faces()[0];Vec3 flattenPoint;Vec2 flattenAnchor;
    require(faceInteriorPoint(*flattenSource,flattenFace,flattenPoint,&flattenAnchor),"punto interno da appiattire");
    GeometryRef flattenRef;flattenRef.kind=5;flattenRef.index=0;flattenRef.point.subshape=flattenFace.index;
    flattenRef.point.geometry=int(flattenSource->face(flattenFace).surface->type());flattenRef.point.x=flattenPoint.x();flattenRef.point.y=flattenPoint.y();flattenRef.point.z=flattenPoint.z();
    auto flattenDefinition=flat;flattenDefinition.surfaceTool.mappingQuilt=true;flattenDefinition.surfaceTool.mappingU=flattenAnchor.x();flattenDefinition.surfaceTool.mappingV=flattenAnchor.y();
    flattenDefinition.surfaceTool.targets={flattenRef,plane};flattenDefinition.surfaceTool.sources={flattenRef};flattenDefinition.firstBody=0;
    require(flattenView.createBody(flattenDefinition).isEmpty(),"creazione appiattimento associativo");
    require(flattenView.extrusions().last().notice.contains("campionata")&&flattenView.isBodyVisibleInScene(0),"deformazione indicata e sorgente conservata");
    QByteArray flattenBytes;DocumentState flattenDecoded;
    require(encodeDocument(flattenView.currentDocument(),flattenBytes).isEmpty()&&decodeDocument(flattenBytes,flattenDecoded).isEmpty()&&
        flattenDecoded.extrusions.last().surfaceTool.mappingQuilt,"codec appiattimento schema7");
    auto flattenJson=QJsonDocument::fromJson(surfaceToolsExtras(flattenView.extrusions())).object();
    require(flattenJson["schema"].toInt()==7,"schema7 esclusivo del nuovo appiattimento");flattenJson["schema"]=6;
    auto flattenAtomic=flattenView.extrusions();
    require(!applySurfaceToolsExtras(QJsonDocument(flattenJson).toJson(),flattenAtomic).isEmpty()&&flattenAtomic.last().surfaceTool.mappingQuilt,
        "appiattimento rifiutato atomicamente senza schema7");
    flattenView.undo();require(flattenView.extrusions().size()==1,"Undo appiattimento");flattenView.redo();require(flattenView.extrusions().size()==2,"Redo appiattimento");
    flattenDecoded.extrusions.last().cachedGeometry=false;flattenDecoded.extrusions.last().forgeBody.reset();flattenDecoded.extrusions.last().display={};
    CadViewport flattenAgain;flattenAgain.loadDocument(flattenDecoded);
    require(flattenAgain.extrusions().last().forgeBody&&flattenAgain.extrusions().last().error.isEmpty(),"appiattimento rigenerato senza cache");
    const auto beforeLinkedDecoded=decoded;
    // Il riempimento usa le coordinate effettive dell'appiattimento ruotato/traslato.
    auto movedFlat=flattenView.extrusions()[1];movedFlat.surfaceTool.mappingAngle=90;
    movedFlat.surfaceTool.mappingX=-3;movedFlat.surfaceTool.mappingY=2;
    require(flattenView.updateBody(1,movedFlat).isEmpty(),"appiattimento ruotato e traslato");
    const auto flatBody=flattenView.extrusions()[1].forgeBody;const auto flatBounds=faceBox(*flatBody,flatBody->faces()[0]);
    ExtrusionObject flatSeed;flatSeed.feature=BodyFeature::Primitive;flatSeed.primitive.origin[0]=.5*(flatBounds.lo.x()+flatBounds.hi.x())-.05;
    flatSeed.primitive.origin[1]=.5*(flatBounds.lo.y()+flatBounds.hi.y())-.05;flatSeed.primitive.size[0]=.1;flatSeed.primitive.size[1]=.1;flatSeed.primitive.size[2]=.05;
    require(flattenView.createBody(flatSeed).isEmpty(),"solido nell'appiattimento");
    GeometryRef mapRef;mapRef.kind=11;mapRef.index=1;mapRef.featureId=flattenView.extrusions()[1].featureId;
    GeometryRef flatSeedRef;flatSeedRef.kind=11;flatSeedRef.index=2;flatSeedRef.featureId=flattenView.extrusions()[2].featureId;
    ExtrusionObject linked;linked.feature=BodyFeature::SurfaceTools;linked.firstBody=2;linked.surfaceTool.mode=4;linked.surfaceTool.mappingQuilt=true;
    linked.surfaceTool.sources={flatSeedRef};linked.surfaceTool.targets={flattenRef,mapRef};
    auto inverse=linked.surfaceTool;GeometryRef originalPlane;QString inverseError;
    require(resolveFlattenedMapping(inverse,3,flattenView.extrusions(),originalPlane,&inverseError),qPrintable(inverseError));
    require(inverse.mappingAngle==-90&&std::fabs(inverse.mappingX+2)<1e-12&&std::fabs(inverse.mappingY+3)<1e-12&&originalPlane.kind==1,"inversa completa R(-A)(q-T)");
    require(flattenView.createBody(linked).isEmpty(),"piegatura collegata alla mappa originale");
    require(bodyOperands(flattenView.extrusions().last()).contains(1),"dipendenza esplicita dall'appiattimento");
    require(encodeDocument(flattenView.currentDocument(),bytes).isEmpty()&&decodeDocument(bytes,decoded).isEmpty(),"codec collegamento all'appiattimento");
    require(decoded.extrusions.last().surfaceTool.targets[1].kind==11,"mappa sorgente conservata");
    auto linkedJson=QJsonDocument::fromJson(surfaceToolsExtras(flattenView.extrusions())).object();require(linkedJson["schema"].toInt()==8,"schema8 per l'inversa associativa");
    linkedJson["schema"]=7;auto linkedAtomic=flattenView.extrusions();require(!applySurfaceToolsExtras(QJsonDocument(linkedJson).toJson(),linkedAtomic).isEmpty()&&linkedAtomic.last().surfaceTool.targets[1].kind==11,"downgrade collegamento rifiutato atomicamente");
    flattenView.undo();require(flattenView.extrusions().size()==3,"Undo inversa associativa");flattenView.redo();require(flattenView.extrusions().size()==4,"Redo inversa associativa");
    decoded.extrusions.last().cachedGeometry=false;decoded.extrusions.last().forgeBody.reset();decoded.extrusions.last().display={};
    CadViewport linkedAgain;linkedAgain.loadDocument(decoded);require(linkedAgain.extrusions().last().forgeBody&&linkedAgain.extrusions().last().error.isEmpty(),"inversa rigenerata senza cache");
    auto invalidLink=linked;invalidLink.surfaceTool.mappingQuilt=false;
    require(!flattenView.createBody(invalidLink).isEmpty(),"mappa esplicita incompatibile con metodi differenti");
    // L'anteprima copia anche il piano usato indirettamente dall'appiattimento.
    DocumentState datumMappingState;ExtrusionObject mappingDatum;mappingDatum.feature=BodyFeature::DatumPlane;
    mappingDatum.datum.mode=0;mappingDatum.datum.refs={plane};mappingDatum.datum.distance=2;
    datumMappingState.extrusions={mappingDatum,seedBox};CadViewport datumMapping;datumMapping.loadDocument(datumMappingState);
    require(datumMapping.extrusions()[0].datumValid,"piano sorgente indiretto valido");
    auto datumFace=flattenRef;datumFace.index=1;datumFace.featureId=datumMapping.extrusions()[1].featureId;
    GeometryRef datumRef;datumRef.kind=8;datumRef.index=0;datumRef.featureId=datumMapping.extrusions()[0].featureId;
    auto datumFlat=flattenDefinition;datumFlat.firstBody=1;datumFlat.surfaceTool.sources={datumFace};datumFlat.surfaceTool.targets={datumFace,datumRef};
    require(datumMapping.createBody(datumFlat).isEmpty(),"appiattimento su piano di costruzione");
    const auto datumSheet=datumMapping.extrusions()[2].forgeBody;const auto datumBounds=faceBox(*datumSheet,datumSheet->faces()[0]);
    auto datumSeed=flatSeed;datumSeed.primitive.origin[0]=.5*(datumBounds.lo.x()+datumBounds.hi.x())-.05;
    datumSeed.primitive.origin[1]=.5*(datumBounds.lo.y()+datumBounds.hi.y())-.05;datumSeed.primitive.origin[2]=datumBounds.lo.z();
    require(datumMapping.createBody(datumSeed).isEmpty(),"seme sul piano di costruzione");
    GeometryRef datumLink;datumLink.kind=11;datumLink.index=2;datumLink.featureId=datumMapping.extrusions()[2].featureId;
    GeometryRef datumSource;datumSource.kind=11;datumSource.index=3;datumSource.featureId=datumMapping.extrusions()[3].featureId;
    auto datumBend=linked;datumBend.firstBody=3;datumBend.surfaceTool.sources={datumSource};datumBend.surfaceTool.targets={datumFace,datumLink};
    datumMapping.requestPreview(datumBend);QElapsedTimer datumPreviewTime;datumPreviewTime.start();
    while(datumMapping.previewPending()&&datumPreviewTime.elapsed()<10000){QApplication::processEvents();QThread::msleep(1);}
    require(!datumMapping.previewPending()&&datumMapping.previewError().isEmpty()&&datumMapping.preview_.geometry,"anteprima con piano indiretto copiato nello snapshot");
    datumMapping.clearPreview();
    decoded=beforeLinkedDecoded;
    auto incompatible=flattenDefinition;incompatible.surfaceTool.mappingRigid=true;
    require(!flattenView.createBody(incompatible).isEmpty(),"posizionamento rigido incompatibile con distensione");
    DocumentState perforated;perforated.sketches={boundary};ExtrusionObject plate;plate.feature=BodyFeature::Primitive;plate.primitive.size[0]=20;plate.primitive.size[1]=12;plate.primitive.size[2]=3;
    ExtrusionObject tool;tool.feature=BodyFeature::Primitive;tool.primitive.kind=PrimitiveKind::Cylinder;tool.primitive.origin[0]=.5;tool.primitive.origin[1]=.5;tool.primitive.size[0]=.5;tool.primitive.size[1]=3;
    ExtrusionObject cut;cut.operation=2;cut.firstBody=0;cut.secondBody=1;perforated.extrusions={plate,tool,cut};CadViewport repeatedFeature;repeatedFeature.loadDocument(perforated);
    ExtrusionObject holes;holes.feature=BodyFeature::Pattern;holes.firstBody=2;holes.pattern.kind=3;holes.pattern.featureOnly=true;holes.pattern.refs={contour};holes.pattern.spacing=4;holes.pattern.spacing2=4;holes.pattern.angle=0;
    require(repeatedFeature.createBody(holes).isEmpty(),"riempimento di una funzione foro");
    require(std::fabs(massProperties(*repeatedFeature.extrusions().last().forgeBody).volume-(720-15*.75*kPi))<1e-6,"volume15fori ripetuti");
    DocumentState multiple;auto a=seedBox;a.name="Solido A";auto b=seedBox;b.name="Solido B";b.primitive.origin[0]=3;
    auto faceBody=seedBox;faceBody.name="Solo faccia";faceBody.primitive.origin[0]=-7;
    multiple.extrusions={c,a,b,faceBody};CadViewport multi;multi.loadDocument(multiple);
    GeometryRef bodyA;bodyA.kind=11;bodyA.index=1;GeometryRef bodyB=bodyA;bodyB.index=2;
    const auto selectedFace=[&](int body,int slot) {
        const auto shape=multi.extrusions()[body].forgeBody;const auto id=shape->faces().at(slot);
        Vec3 point;require(faceInteriorPoint(*shape,id,point),"punto interno della faccia sorgente");
        GeometryRef r;r.kind=5;r.index=body;r.point.subshape=id.index;r.point.geometry=int(shape->face(id).surface->type());r.point.x=point.x();r.point.y=point.y();r.point.z=point.z();return r;
    };
    const auto onlyFace=selectedFace(3,0),firstPlane=selectedFace(1,0),secondPlane=selectedFace(1,1);
    auto many=wrap;many.firstBody=3;many.surfaceTool.sources={onlyFace,bodyB,bodyA};many.surfaceTool.mappingCopy=false;
    require(multi.createBody(many).isEmpty(),"deformazione di due solidi e una faccia");
    const auto combined=multi.extrusions().last().forgeBody;
    require(combined&&combined->faces().size()==13&&checkBody(*combined,{true,true}).empty(),"due solidi e lamina conservati");
    require(multi.bodyComponents(4)==qMakePair(2,1),"albero della deformazione mista");
    // Una lamina cilindrica aperta con box che contiene il solido
    // riproduce il tentativo di ricostruire la lamina come solido.
    {
        const Body skin=facesAsSheet(*carrier,{side});
        const Body inside=makeBox(Frame3({0,0,1},{0,0,1},{1,0,0}),1,1,1);
        for(bool reverse:{false,true}) {
            const auto part=publishBody(reverse?Body::collect({&skin,&inside}):Body::collect({&inside,&skin}));
            int solids=0,sheets=0;
            forgeComponentCounts(part,solids,sheets);
            require(solids==1&&sheets==1,"la lamina avvolgente resta una superficie indipendente");
        }
        const Body outer=makeBox(Frame3({-2,-2,-2},{0,0,1},{1,0,0}),6,6,6);
        const auto hollow=sewSheets({&outer,&inside},1e-6,true);
        int solids=0,sheets=0;
        forgeComponentCounts(publishBody(Body::collect({&hollow.body,&skin})),solids,sheets);
        require(solids==1&&sheets==1,"la cavità resta esclusa dal conteggio misto");
    }
    require(std::fabs(massProperties(*combined).volume-16.8)<2e-4,"volume dei soli solidi nella selezione mista");
    const auto ancestry=featureHistoryOf(*combined);require(ancestry&&ancestry->operandCount()==3,"genealogia dichiarata di tutte le sorgenti");
    std::set<int> parents;for(auto f:combined->faces())for(const auto &link:ancestry->origins(EntityKind::Face,f.index))parents.insert(link.operand);
    require(parents.size()==3,"le facce deformate conservano tutti e tre i genitori");
    require(!multi.isBodyVisibleInScene(1)&&!multi.isBodyVisibleInScene(2)&&multi.isBodyVisibleInScene(3),"consumati solo i corpi interi");
    require(bodyOperands(multi.extrusions().last()).contains(3),"dipendenza della faccia sorgente");
    require(featureGenealogyOperandIndices(multi.extrusions().last(),4,multi.extrusions()).size()==3,"tutti i genitori della genealogia");
    require(encodeDocument(multi.currentDocument(),bytes).isEmpty(),"salvataggio sorgenti multiple");DocumentState reread;
    require(decodeDocument(bytes,reread).isEmpty()&&reread.extrusions.last().surfaceTool.sources.size()==3,"lettura schema3 sorgenti multiple");
    for(auto &object:reread.extrusions){object.cachedGeometry=false;object.forgeBody.reset();object.display={};}
    CadViewport remapped;remapped.loadDocument(reread);require(remapped.extrusions().last().error.isEmpty()&&remapped.extrusions().last().forgeBody,"rigenerazione sorgenti multiple senza cache");
    multi.undo();require(multi.extrusions().size()==4,"Undo multi sorgente");multi.redo();require(multi.extrusions().size()==5,"Redo multi sorgente");
    require(remapped.bodyComponents(4)==qMakePair(2,1)&&multi.bodyComponents(4)==qMakePair(2,1),"componenti dopo riapertura e Redo");
    auto reduced=many;reduced.surfaceTool.sources={onlyFace,bodyA};
    require(multi.updateBody(4,reduced).isEmpty()&&multi.bodyComponents(4)==qMakePair(1,1),"tolto un solido dalla piegatura mista");
    multi.undo();require(multi.bodyComponents(4)==qMakePair(2,1),"ripristino componenti misti");
    auto islands=flat;islands.firstBody=1;islands.surfaceTool.targets={firstPlane,plane};islands.surfaceTool.sources={firstPlane,secondPlane};
    require(multi.createBody(islands).isEmpty(),"sviluppo facce multiple");
    const auto developed=multi.extrusions().last().forgeBody;
    require(developed->faces().size()==2&&checkBody(*developed,{true,true}).empty(),"isole multiple piane valide");
    const auto left=faceBox(*developed,developed->faces()[0]),right=faceBox(*developed,developed->faces()[1]);
    require(left.hi.x()<right.lo.x(),"isole sviluppate senza sovrapposizioni");
    DocumentState supportState;SketchObject supportLeft,supportRight;
    supportLeft.segments={{{-3,-3},{0,-3}},{{0,-3},{0,3}},{{0,3},{-3,3}},{{-3,3},{-3,-3}}};
    supportRight.segments={{{0,-3},{3,-3}},{{3,-3},{3,3}},{{3,3},{0,3}},{{0,3},{0,-3}}};supportState.sketches={supportLeft,supportRight};
    ExtrusionObject supportA;supportA.feature=BodyFeature::PlanarSurface;supportA.sketchIndex=0;supportA.name="Appoggio A";
    auto supportB=supportA;supportB.sketchIndex=1;supportB.name="Appoggio B";
    auto bridge=seedBox;bridge.primitive.origin[0]=-1;bridge.primitive.origin[1]=-.5;bridge.primitive.size[0]=2;bridge.primitive.size[1]=1;bridge.primitive.size[2]=.2;
    supportState.extrusions={supportA,supportB,bridge};CadViewport joined;joined.loadDocument(supportState);
    const auto supportRef=[&](int index) {const auto body=joined.extrusions()[index].forgeBody;const auto id=body->faces()[0];Vec3 point;require(faceInteriorPoint(*body,id,point),"punto appoggio multiplo");GeometryRef r;r.kind=5;r.index=index;r.point.subshape=id.index;r.point.geometry=int(body->face(id).surface->type());r.point.x=point.x();r.point.y=point.y();r.point.z=point.z();return r;};
    const auto destinationA=supportRef(0),destinationB=supportRef(1);
    const auto beforeAreasDecoded=decoded;
    // Due facce coplanari adiacenti formano un dominio unico: copie anche sulla giunzione.
    auto areaState=supportState;areaState.sketches[0].segments={{{0,0},{3,0}},{{3,0},{3,4}},{{3,4},{0,4}},{{0,4},{0,0}}};
    areaState.sketches[1].segments={{{3,0},{6,0}},{{6,0},{6,4}},{{6,4},{3,4}},{{3,4},{3,0}}};
    areaState.extrusions[2].primitive.size[0]=2;areaState.extrusions[2].primitive.size[1]=2;CadViewport areas;areas.loadDocument(areaState);
    const auto areaRef=[&](int index){const auto body=areas.extrusions()[index].forgeBody;Vec3 p;require(faceInteriorPoint(*body,body->faces()[0],p),"interno contorno multifaccia");GeometryRef r;r.kind=5;r.index=index;r.featureId=areas.extrusions()[index].featureId;r.point.subshape=body->faces()[0].index;r.point.geometry=int(SurfaceType::Plane);r.point.x=p.x();r.point.y=p.y();r.point.z=p.z();return r;};
    PatternParameters tiled;tiled.kind=3;tiled.refs={areaRef(0),areaRef(1)};tiled.spacing=2;tiled.spacing2=2;tiled.angle=0;
    require(patternPlacements(tiled,3,areas.sketches(),areas.extrusions(),places,&error,2)&&places.size()==6,"riempimento multifaccia attraversa il bordo comune");
    ExtrusionObject tiledDefinition;tiledDefinition.feature=BodyFeature::Pattern;tiledDefinition.firstBody=2;tiledDefinition.pattern=tiled;
    require(areas.createBody(tiledDefinition).isEmpty(),"creazione riempimento multifaccia");
    require(encodeDocument(areas.currentDocument(),bytes).isEmpty()&&decodeDocument(bytes,decoded).isEmpty()&&decoded.extrusions[3].pattern.refs.size()==2,"codec contorno multifaccia");
    areas.undo();require(areas.extrusions().size()==3,"Undo contorno multifaccia");areas.redo();require(areas.extrusions()[3].pattern.refs.size()==2,"Redo contorno multifaccia");
    auto badAreas=tiled;badAreas.refs.append(badAreas.refs.front());require(!patternPlacements(badAreas,3,areas.sketches(),areas.extrusions(),places,&error,2),"faccia duplicata rifiutata");
    auto separateState=areaState;for(auto &segment:separateState.sketches[1].segments){segment.first.rx()+=2;segment.second.rx()+=2;}
    CadViewport separateAreas;separateAreas.loadDocument(separateState);auto separatePattern=tiled;separatePattern.refs[1].point.x+=2;
    require(patternPlacements(separatePattern,3,separateAreas.sketches(),separateAreas.extrusions(),places,&error,2)&&places.size()==4,"copie nel vuoto fra facce disgiunte escluse");
    auto offsetArea=areaState;offsetArea.sketches[1].customFrame=true;offsetArea.sketches[1].frame.origin[2]=1;
    CadViewport offsetAreas;offsetAreas.loadDocument(offsetArea);auto nonplanarPattern=tiled;nonplanarPattern.refs[1].point.z=1;
    require(!patternPlacements(nonplanarPattern,3,offsetAreas.sketches(),offsetAreas.extrusions(),places,&error,2)&&error.contains("complanari"),"facce su piani differenti rifiutate");
    decoded=beforeAreasDecoded;
    auto joinedDefinition=wrap;joinedDefinition.firstBody=2;joinedDefinition.surfaceTool.targets={destinationA,plane,destinationB};joinedDefinition.surfaceTool.mappingU=0;joinedDefinition.surfaceTool.mappingV=0;
    require(joined.createBody(joinedDefinition).isEmpty(),"un unico corpo attraversa due destinazioni");
    require(joined.extrusions().last().forgeBody->faces().size()==6&&std::fabs(massProperties(*joined.extrusions().last().forgeBody).volume-.4)<1e-7,"nessuna copia per destinazione");
    require(bodyOperands(joined.extrusions().last()).contains(0)&&bodyOperands(joined.extrusions().last()).contains(1),"dipendenze di tutte le destinazioni");
    require(encodeDocument(joined.currentDocument(),bytes).isEmpty(),"salvataggio destinazioni multiple");DocumentState joinedRead;
    require(decodeDocument(bytes,joinedRead).isEmpty()&&joinedRead.extrusions.last().surfaceTool.targets.size()==3,"schema4 conserva tutte le destinazioni");
    for(auto &object:joinedRead.extrusions){object.cachedGeometry=false;object.forgeBody.reset();object.display={};}
    CadViewport joinedAgain;joinedAgain.loadDocument(joinedRead);require(joinedAgain.extrusions().last().forgeBody&&joinedAgain.extrusions().last().error.isEmpty(),"rigenerazione multidestinazione senza cache");
    CadViewport previewCheck;previewCheck.loadDocument(supportState);
    const auto waitPreview=[&] {
        QElapsedTimer elapsed;elapsed.start();
        while(previewCheck.previewPending()&&elapsed.elapsed()<10000){QApplication::processEvents();QThread::msleep(1);}
        require(!previewCheck.previewPending(),"anteprima termina nei tempi");
    };
    auto badPlacement=joinedDefinition;badPlacement.surfaceTool.mappingX=100;badPlacement.surfaceTool.mappingRigid=true;
    previewCheck.requestPreview(badPlacement);waitPreview();require(!previewCheck.previewError().isEmpty(),"anteprima posizione fuori appoggio fallisce");
    auto fixedPlacement=badPlacement;fixedPlacement.surfaceTool.mappingX=0;
    previewCheck.requestPreview(fixedPlacement);waitPreview();require(previewCheck.previewError().isEmpty()&&previewCheck.preview_.valid,"correzione posizione elimina errore precedente");
    fixedPlacement.surfaceTool.mappingY=.25;
    previewCheck.requestPreview(fixedPlacement);waitPreview();require(previewCheck.previewError().isEmpty(),"spostamento valido ricalcolato");
    const auto movedBody=previewCheck.preview_.geometry;double centerY=0;for(auto id:movedBody->vertices())centerY+=movedBody->vertex(id).point.y();
    require(std::fabs(centerY/double(movedBody->vertices().size())-.25)<1e-10,"geometria anteprima rispetta nuova posizione");
    previewCheck.clearPreview();
    auto oldSchema=QJsonDocument::fromJson(surfaceToolsExtras(joined.extrusions())).object();oldSchema["schema"]=3;auto oldOutput=joined.extrusions();
    require(!applySurfaceToolsExtras(QJsonDocument(oldSchema).toJson(),oldOutput).isEmpty()&&oldOutput.last().surfaceTool.targets.size()==3,"destinazioni multiple senza schema4 rifiutate atomicamente");
    joined.undo();require(joined.extrusions().size()==3,"Undo appoggio multiplo");joined.redo();require(joined.extrusions().size()==4,"Redo appoggio multiplo");
    auto rigidDefinition=joinedDefinition;rigidDefinition.surfaceTool.mappingRigid=true;
    require(joined.createBody(rigidDefinition).isEmpty(),"creazione posizionamento rigido multifaccia");
    require(std::fabs(massProperties(*joined.extrusions().last().forgeBody).volume-.4)<1e-8,"volume rigido applicativo");
    require(encodeDocument(joined.currentDocument(),bytes).isEmpty()&&decodeDocument(bytes,joinedRead).isEmpty(),"codec rigido schema5");
    require(joinedRead.extrusions.last().surfaceTool.mappingRigid&&joinedRead.extrusions.last().surfaceTool.targets.size()==3,"metodo e superfici persistenti");
    auto rigidExtras=QJsonDocument::fromJson(surfaceToolsExtras(joined.extrusions())).object();
    require(rigidExtras["schema"].toInt()==5,"schema5 dichiarato per posizionamento rigido");
    rigidExtras["schema"]=4;oldOutput=joined.extrusions();
    require(!applySurfaceToolsExtras(QJsonDocument(rigidExtras).toJson(),oldOutput).isEmpty()&&oldOutput.last().surfaceTool.mappingRigid,"downgrade rigido rifiutato atomicamente");
    for(auto &object:joinedRead.extrusions){object.cachedGeometry=false;object.forgeBody.reset();object.display={};}
    CadViewport rigidAgain;rigidAgain.loadDocument(joinedRead);require(rigidAgain.extrusions().last().error.isEmpty()&&rigidAgain.extrusions().last().forgeBody,"rigenerazione posizionamento senza cache");
    joined.undo();require(joined.extrusions().size()==4,"Undo posizionamento rigido");joined.redo();require(joined.extrusions().last().surfaceTool.mappingRigid,"Redo posizionamento rigido");
    auto malformed=surfaceToolsExtras(decoded.extrusions);auto json=QJsonDocument::fromJson(malformed).object();auto records=json["features"].toArray();auto record=records[0].toObject();record["mapping"]=QJsonObject{};records[0]=record;json["features"]=records;
    auto unchanged=decoded.extrusions;require(!applySurfaceToolsExtras(QJsonDocument(json).toJson(),unchanged).isEmpty()&&unchanged[1].surfaceTool.mode==3,"parametri incompleti rifiutati atomicamente");
    PdfWindow window;window.resize(1100,800);window.show();QApplication::processEvents();
    for(const char *name:{"fillPatternAction","surfaceUnrollAction","surfaceWrapAction"})require(window.findChild<QAction*>(name),"comando disponibile nel menu/ribbon");
    auto *action=window.findChild<QAction*>("fillPatternAction");bool inspected=false;
    QTimer::singleShot(100,[&]{auto *combo=window.findChild<QComboBox*>("fillPatternKind");require(combo&&combo->count()==4,"quattro pattern selezionabili");for(int i=0;i<4;++i)require(!combo->itemIcon(i).isNull(),"icona di pattern presente");inspected=true;QWidget *parent=combo;while(parent&&!dynamic_cast<FunctionDialogPanel*>(parent))parent=parent->parentWidget();require(parent,"pannello proprietario");auto *buttons=parent->findChild<QDialogButtonBox*>();require(buttons&&buttons->button(QDialogButtonBox::Cancel),"Annulla disponibile");buttons->button(QDialogButtonBox::Cancel)->click();});
    action->trigger();require(inspected,"pannello riempimento aperto");window.hide();
    auto *windowView = window.findChild<CadViewport *>();
    require(windowView,"viewport del pannello multiplo");windowView->loadDocument(multiple);inspected=false;
    QTimer::singleShot(100,[&] {
        auto *button=window.findChild<QPushButton*>("mappingFacePick");auto *list=window.findChild<QListWidget*>("mappingSourceFaces");
        require(button&&list,"lista e pulsante facce multiple");button->click();
        auto namedA=firstPlane,namedB=secondPlane;namedA.point.name=namedB.point.name=QStringLiteral("origine condivisa");
        windowView->refPickFinished_(true,namedA);windowView->refPickFinished_(true,namedB);
        require(list->count()==2,"facce distinte con nome genealogico comune restano selezionate");
        windowView->refPickFinished_(true,namedA);require(list->count()==1,"secondo clic rimuove una faccia");
        button->click();inspected=true;QWidget *parent=list;while(parent&&!dynamic_cast<FunctionDialogPanel*>(parent))parent=parent->parentWidget();
        require(parent,"pannello multiplo proprietario");parent->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
    });
    window.findChild<QAction*>("surfaceUnrollAction")->trigger();require(inspected,"pannello sviluppo multiplo verificato");
    windowView->loadDocument(supportState);inspected=false;
    QTimer::singleShot(100,[&] {
        auto *button=window.findChild<QPushButton*>("mappingFacePick");auto *list=window.findChild<QListWidget*>("mappingTargetFaces");
        require(button&&list,"lista destinazioni multiple");button->click();windowView->refPickFinished_(true,destinationA);windowView->refPickFinished_(true,destinationB);
        require(list->count()==2,"due destinazioni restano nella selezione");windowView->refPickFinished_(true,destinationA);require(list->count()==1,"secondo clic rimuove solo la destinazione cliccata");
        windowView->refPickFinished_(true,destinationA);button->click();inspected=true;QWidget *parent=list;while(parent&&!dynamic_cast<FunctionDialogPanel*>(parent))parent=parent->parentWidget();
        parent->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
    });
    window.findChild<QAction*>("surfaceWrapAction")->trigger();require(inspected,"pannello multidestinazione verificato");
    windowView->loadDocument(joined.currentDocument());inspected=false;
    QTimer::singleShot(100,[&] {auto *list=window.findChild<QListWidget*>("mappingTargetFaces");require(list&&list->count()==2,"modifica mantiene entrambe le destinazioni");auto *method=window.findChild<QComboBox*>("mappingMethod");require(method&&method->count()==3&&method->currentIndex()==1,"pannello mantiene posizionamento rigido");inspected=true;QWidget *parent=list;while(parent&&!dynamic_cast<FunctionDialogPanel*>(parent))parent=parent->parentWidget();parent->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();});
    surfaceMappingDialog(&window,windowView,QStringLiteral("Modifica deformazione"),4,joined.extrusions().last(),[](const ExtrusionObject &){return QString();});require(inspected,"riapertura pannello multidestinazione");
    windowView->loadDocument(cylinder.currentDocument());inspected=false;
    QTimer::singleShot(100,[&] {auto *method=window.findChild<QComboBox*>("mappingMethod");require(method&&method->currentIndex()==2&&!method->itemText(2).contains("quilt",Qt::CaseInsensitive),"modifica conserva metodo con nome italiano");auto *dialog=method->parentWidget();while(dialog&&!dynamic_cast<FunctionDialogPanel*>(dialog))dialog=dialog->parentWidget();inspected=true;dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();});
    surfaceMappingDialog(&window,windowView,QStringLiteral("Modifica quilt"),4,cylinder.extrusions().last(),[](const ExtrusionObject &){return QString();});require(inspected,"riapertura metodo quilt verificata");
    windowView->loadDocument(flattenView.currentDocument());inspected=false;
    QTimer::singleShot(100,[&] {auto *method=window.findChild<QComboBox*>("mappingMethod");require(method&&method->count()==2,"pannello con due metodi di distensione");require(method->currentIndex()==1,"pannello conserva metodo di appiattimento");require(!method->isHidden(),"selettore del metodo non nascosto");inspected=true;auto *dialog=method->parentWidget();while(dialog&&!dynamic_cast<FunctionDialogPanel*>(dialog))dialog=dialog->parentWidget();dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();});
    surfaceMappingDialog(&window,windowView,QStringLiteral("Modifica appiattimento"),1,flattenView.extrusions()[1],[](const ExtrusionObject &){return QString();});require(inspected,"riapertura appiattimento verificata");
    windowView->loadDocument(filled);inspected=false;
    QTimer::singleShot(100,[&] {
        auto *list=window.findChild<QListWidget*>("mappingBodies");require(list,"elenco corpi riempimento");
        int rootRow=-1;for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toInt()==1)rootRow=i;
        require(rootRow>=0,"radice riempimento selezionabile");list->setCurrentRow(rootRow);
        window.findChild<QPushButton*>("mappingPatternBodies")->click();int count=0;
        for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked){++count;require(list->item(i)->data(Qt::UserRole).toInt()!=0,"sorgente originale esclusa dal gruppo");}
        require(count==filled.extrusions.size()-1,"tutte le copie e solo quelle selezionate");
        int bodyMarks=0,planeMarks=0;for(const auto &mark:windowView->refMarks_){bodyMarks+=mark.kind==9;planeMarks+=mark.kind==1||mark.kind==8;}
        require(bodyMarks==count&&planeMarks==1,"corpi selezionati e piano di centraggio evidenziati");
        const auto carrier=windowView->extrusions()[1].forgeBody;const auto f=carrier->faces()[0];Vec3 p;
        require(faceInteriorPoint(*carrier,f,p),"punto destinazione allineamento");GeometryRef destination;destination.kind=5;destination.index=1;destination.point.subshape=f.index;destination.point.geometry=int(carrier->face(f).surface->type());destination.point.x=p.x();destination.point.y=p.y();destination.point.z=p.z();
        auto *pick=window.findChild<QPushButton*>("mappingFacePick");pick->click();windowView->refPickFinished_(true,destination);pick->click();
        window.findChild<QPushButton*>("mappingAlignSource")->click();
        require(std::isfinite(window.findChild<QDoubleSpinBox*>("mappingU")->value())&&std::isfinite(window.findChild<QDoubleSpinBox*>("mappingV")->value()),"centratura finita");
        auto *dialog=window.findChild<QPushButton*>("mappingAlignSource")->parentWidget();while(dialog&&!dynamic_cast<FunctionDialogPanel*>(dialog))dialog=dialog->parentWidget();
        inspected=true;dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
    });
    window.findChild<QAction*>("surfaceWrapAction")->trigger();require(inspected,"selezione gruppo e centratura verificate");
    std::cout<<"PASS riempimento4pattern/fori/limiti, storia, Undo/Redo, codec, sviluppo associativo e icone GUI\n";
}

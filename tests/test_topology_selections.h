// Incluso in ViewportInteractionTest per esercitare la chiusura reale dello schizzo.
static void topologySelections() {
    using namespace ForgeCad;
    using namespace Kernel;
    const QVector<QPointF> points{{0,0},{40,0},{40,15},{18,15},{18,30},{0,30}};
    SketchObject sketch;
    sketch.name = "Profilo";
    sketch.storyId = 1;
    for (int i = 0; i < 6; ++i) sketch.segments.append({points[i],points[(i+1)%6]});
    ExtrusionObject pad;
    pad.name = "Estrusione";
    pad.feature = BodyFeature::Extrusion;
    pad.featureId = 10;
    pad.sketchIndex = 0;
    pad.distance = 12;
    DocumentState doc;
    doc.sketches = {sketch};
    doc.extrusions = {pad};
    const auto rebuild = [](const DocumentState &input) {
        CadViewport view;
        view.loadDocument(input);
        require(view.rebuildAllFeatures() == 0,"ricostruzione del profilo a L");
        return view.currentDocument();
    };
    const auto original = rebuild(doc);
    const auto &solid = *original.extrusions.first().forgeBody;
    ExtrusionObject blend;
    blend.feature = BodyFeature::Blend;
    blend.featureId = 12;
    blend.name = "Raccordo di prova";
    blend.blendSize = 1;
    blend.firstBody = 0;
    blend.blendBaseFeature = 10;
    for (bool chamfer : {false,true}) for (int a = 0; a < 6; ++a) {
        const int b = (a+1)%6;
        const Vec3 mid(points[b].x(),points[b].y(),6);
        const auto id = nearestEdge(solid,mid,1e-8);
        require(id.valid(),"spigolo verticale dell'angolo");
        auto input = original;
        blend.blendEdges = {edgeReference(solid,id,mid)};
        input.extrusions.append(blend);
        CadViewport edit;
        edit.loadDocument(input);
        require(edit.rebuildAllFeatures() == 0,"raccordo valido prima del taglio");
        edit.selectSketch(0);
        edit.activeSketch_ = 0;
        edit.recordUndo();
        auto &s = edit.sketches_[0];
        const auto center = [&](int i) { return .5*(s.segments[i].first+s.segments[i].second); };
        const auto result = blendSketchSegments(s,a,center(a),b,center(b),2.,chamfer);
        require(result.error.isEmpty(),"smusso o raccordo 2D sul vertice selezionato");
        edit.sketchEdited();
        if (edit.sketchMode_) edit.endSketchMode();
        const auto after = edit.currentDocument();
        const auto &failed = after.extrusions.last();
        require(after.extrusions.first().error.isEmpty() && failed.error.contains(blend.name),
                "segnalare la lavorazione che ha perso lo spigolo");
        require(!failed.referenceResolutions.isEmpty() && failed.referenceResolutions.first().resolvedSubshape < 0,
                "nessuna sostituzione sul nuovo indice");
    }

    // Anche per facce e vertici un indice ancora valido, con punto e
    // contesto coincidenti, non può sostituire un nome completo sparito.
    TopologyReferenceResolution info;
    for (auto v : solid.vertices()) {
        auto stale = vertexReference(solid,v);
        stale.name = "V(f10:cap.start|f10:side.L1|f10:side.L5)";
        require(!resolveVertexReference(solid,stale,0.,ReferenceState::Same,&info).valid()
                && info.method == TopologyResolutionMethod::Missing,"vertice con nome perso");
    }
    const auto face = *solid.faces().begin();
    auto stale = faceReference(solid,face,solid.vertex(*solid.vertices().begin()).point);
    stale.name = "f10:cap.assente";
    require(!resolveFaceReference(solid,stale,0.,ReferenceState::Other,&info).valid()
            && info.method == TopologyResolutionMethod::Missing,"faccia con nome perso");

    // Nei nomi storici di un cilindro aperto i due vertici di cucitura
    // hanno la stessa etichetta. Si sposta solo quello finale.
    {
        auto cylinder = doc;
        auto &profile = cylinder.sketches[0];
        profile.segments.clear();
        CurveObject circle;
        circle.tool = DrawingTool::Circle;
        circle.controlPoints = {{0,0},{5,0}};
        profile.curves = {circle};
        cylinder.extrusions[0].extrudeSurface = true;
        const auto initial = rebuild(cylinder);
        const auto &sheet = *initial.extrusions[0].forgeBody;
        const auto names = elementNamesOf(sheet);
        require(names && sheet.vertices().size() == 2,"due vertici di cucitura");
        VertexId top;
        for (auto v : sheet.vertices())
            if (std::abs(sheet.vertex(v).point.z()-12.) < 1e-8) top = v;
        require(top.valid(),"vertice finale dell'estrusione");
        GeometryRef end;
        end.kind = 3;
        end.index = 0;
        end.featureId = pad.featureId;
        end.point = vertexReference(sheet,top);
        end.point.edgeIdentity.reset();
        for (const auto &alias : names->vertices.at(top.index))
            if (names->find(EntityKind::Vertex,alias).size() == 2) end.point.name = QString::fromStdString(alias);
        require(names->find(EntityKind::Vertex,end.point.name.toStdString()).size() == 2,"nome di vertice condiviso");
        ExtrusionObject dependent;
        dependent.datum.refs = {end};
        refreshEdgeWitnesses(dependent,initial.extrusions);
        for (double factor : {.97,1.03}) {
            cylinder.extrusions[0].distance = factor*12.;
            const auto next = rebuild(cylinder);
            const auto &moved = *next.extrusions[0].forgeBody;
            require(!resolveVertexReference(moved,end.point,0.,ReferenceState::Same,&info).valid()
                    && info.method == TopologyResolutionMethod::Ambiguous,"la sola vicinanza non identifica il vertice");
            const auto id = resolveVertexReference(moved,dependent.datum.refs.first().point,0.,ReferenceState::Same,&info);
            require(id.valid() && info.method == TopologyResolutionMethod::Name &&
                    std::abs(moved.vertex(id).point.z()-factor*12.) < 1e-8,"identità del vertice finale dal verso del contorno");
        }
    }

    for (int kind = 0; kind < 4; ++kind) {
        auto input = doc;
        ExtrusionObject op;
        op.featureId = 11;
        op.firstBody = 0;
        op.name = "Operazione";
        if (kind == 1) { op.feature = BodyFeature::SurfaceOffset; op.distance = 0; }
        if (kind == 2) op.feature = BodyFeature::Sew;
        if (kind == 3) {
            op.feature = BodyFeature::Pattern;
            op.pattern.count = 3;
            op.pattern.spacing = 60;
            GeometryRef axis;
            axis.kind = 2;
            axis.index = 0;
            op.pattern.refs = {axis};
        }
        if (kind) input.extrusions.append(op);
        const int base = kind ? 1 : 0;
        const auto before = rebuild(input);
        const auto &body = *before.extrusions[base].forgeBody;
        const auto names = elementNamesOf(body);
        const int edges = kind == 3 ? 54 : 18;
        require(names && int(body.edges().size()) == edges,"spigoli iniziali del profilo");
        QVector<EdgePoint> picks;
        for (auto id : body.edges()) {
            const auto &e = body.edge(id);
            auto ref = edgeReference(body,id,e.curve->point(.5*(e.range.lo+e.range.hi)));
            const auto primary = elementName(body,EntityKind::Edge,id.index);
            const auto &aliases = names->edges.at(id.index);
            require(kind == 3 ? ref.name.contains(":base="+primary) : ref.name == primary,
                    "nome storico univoco o doppia identità dell'istanza");
            picks.append(ref);
            ref.edgeIdentity.reset();
            ref.name = primary;
            picks.append(ref);
            if (kind) {
                require(!aliases.empty() && aliases.back().front() == '~',"alias originale prima della modifica");
                ref.name = QString::fromStdString(aliases.back());
                picks.append(ref);
            }
        }
        // Un giro nel formato PRT elimina ogni testimone solo in memoria.
        auto saved = before;
        blend.firstBody = base;
        blend.blendBaseFeature = before.extrusions[base].featureId;
        blend.blendEdges = picks;
        saved.extrusions.append(blend);
        QByteArray bytes;
        DocumentState reopened;
        clientOk(encodeDocument(saved,bytes,false));
        clientOk(decodeDocument(bytes,reopened));
        const auto &restored = reopened.extrusions.last().blendEdges;
        require(restored.size() == picks.size(),"rilettura delle tre famiglie di nomi");
        for (int i = 0; i < picks.size(); ++i)
            require(restored[i].name == picks[i].name &&
                    resolveEdgeReference(body,restored[i],0.,ReferenceState::Same).index == picks[i].subshape,
                    "selezione nominale esatta dopo la rilettura");
        if (kind == 3) {
            auto reduced = input;
            reduced.extrusions[base].pattern.count = 2;
            const auto two = rebuild(reduced);
            int removed = 0;
            for (const auto &ref : restored) {
                if (!ref.name.contains(":copy.2:")) continue;
                require(!resolveEdgeReference(*two.extrusions[base].forgeBody,ref,0.,ReferenceState::Same).valid(),
                        "copia soppressa, nessun passaggio all'originale");
                ++removed;
            }
            require(removed == 36,"verificate tutte le selezioni qualificate della terza istanza");
        }
        int lost = 0;
        for (int a = 0; a < 6; ++a) {
            auto changed = input;
            auto &segments = changed.sketches[0].segments;
            const int b = (a+1)%6;
            const auto vertex = points[b];
            const auto cut = [&](QPointF p) {
                const auto v = p-vertex;
                return vertex + 2.*v/std::hypot(v.x(),v.y());
            };
            segments[a].second = cut(segments[a].first);
            segments[b].first = cut(segments[b].second);
            segments.append({segments[a].second,segments[b].first});
            const auto after = rebuild(changed);
            const auto &current = *after.extrusions[base].forgeBody;
            for (const auto &ref : restored) {
                const Vec3 mid(ref.x,ref.y,ref.z);
                const auto id = resolveEdgeReference(current,ref,0.,ReferenceState::Same,&info);
                const double x = ref.x - 60.*std::floor(ref.x/60.);
                if (std::abs(ref.z-6.) < 1e-8 && std::hypot(x-vertex.x(),ref.y-vertex.y()) < 1e-8) {
                    require(!id.valid() && info.resolvedSubshape < 0,"solo il vertice smussato deve sparire");
                    ++lost;
                } else {
                    require(id.valid() && info.method == TopologyResolutionMethod::Name,
                            "un nuovo vicino non invalida il nome sorgente");
                    const auto &e = current.edge(id);
                    require(projectPoint(*e.curve,mid,e.range).distance < 1e-8,"identità sullo stesso tratto e nella stessa copia");
                }
            }
        }
        require(lost == (kind == 3 ? 18 : 6)*(kind ? 3 : 2),"nessuna perdita ulteriore nei sei smussi");
    }
}

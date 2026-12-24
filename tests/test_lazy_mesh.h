// Incluso nella classe amica del viewport: verifica le cache, senza scrivere
// documenti e senza richiedere un contesto OpenGL valido.
static void lazyMeshTests() {
    using namespace ForgeCad;
    const bool wasSet=qEnvironmentVariableIsSet("FORGECAD_EAGER_MESH");
    const auto saved=qgetenv("FORGECAD_EAGER_MESH");
    struct Restore { bool set;QByteArray value;~Restore(){if(set)qputenv("FORGECAD_EAGER_MESH",value);else qunsetenv("FORGECAD_EAGER_MESH");}} restore{wasSet,saved};
    DocumentState source;
    ExtrusionObject base;base.name="Sfera";base.feature=BodyFeature::Primitive;
    base.primitive.kind=PrimitiveKind::Sphere;base.primitive.size[0]=10;
    source.extrusions.append(base);
    constexpr int count=20;
    for(int i=1;i<count;++i){
        ExtrusionObject step;step.name=QStringLiteral("Scala %1").arg(i);step.feature=BodyFeature::Scale;
        step.firstBody=i-1;step.scaleFactor=1.001;source.extrusions.append(step);
    }
    normalizeModelHistory(source);
    qputenv("FORGECAD_EAGER_MESH","0");
    CadViewport view;view.tessellationQuality_=0;view.loadDocument(source);
    int prepared=0;
    for(const auto &body:view.extrusions_) {
        require(body.forgeBody && body.error.isEmpty(),"mesh differita: tutti gli stadi geometrici validi");
        if(body.display.quality==0)++prepared;
    }
    require(prepared==1 && !view.extrusions_.last().display.vertices.isEmpty(),"mesh differita: preparato solo il risultato visibile");
    const auto tip=view.extrusions_.last().forgeBody;
    const double volume=Kernel::massProperties(*tip).volume;
    require(std::abs(volume-4.0/3.0*Kernel::kPi*1000*std::pow(1.001,3*(count-1)))<1e-6,"volume analitico indipendente dalla mesh");
    const auto old=view.documentState();
    {
        auto part=old;
        auto hidden=base;
        hidden.visible=false;
        part.extrusions.append(hidden);
        CadViewport original;original.tessellationQuality_=0;original.loadDocument(part);
        QByteArray packed;
        DocumentState decoded;
        require(encodeDocument(original.evaluatedDocument(),packed).isEmpty()
            && decodeDocument(packed,decoded).isEmpty(),"cache compatta in memoria");
        const auto finalBody=decoded.extrusions[count-1].forgeBody;
        const auto hiddenBody=decoded.extrusions[count].forgeBody;
        require(finalBody && hiddenBody && !decoded.extrusions[count].visible
            && decoded.extrusions[count].display.quality<0,"risultato nascosto senza mesh");
        CadViewport loaded;loaded.tessellationQuality_=0;loaded.loadDocument(decoded);
        const auto check=[&](int limit){
            for(int i=0;i<count-1;++i)require(loaded.extrusions_[i].deferredGeometry==(i>=limit)
                && bool(loaded.extrusions_[i].forgeBody)==(i<limit),"solo il prefisso richiesto");
        };
        check(0);
        auto damaged=packed;
        damaged[damaged.size()-1]^=1;
        DocumentState recovered;
        require(decodeDocument(damaged,recovered).isEmpty() && !recovered.extrusions[0].deferredGeometry,
            "cache compatta danneggiata ignorata");
        CadViewport fallback;fallback.tessellationQuality_=0;fallback.loadDocument(recovered);
        require(fallback.extrusions_[0].forgeBody && fallback.extrusions_[count-1].forgeBody
            && Kernel::massProperties(*fallback.extrusions_[count-1].forgeBody).volume==volume,
            "ripristino integrale dalla definizione");
        require(loaded.extrusions_[count-1].forgeBody==finalBody && Kernel::massProperties(*finalBody).volume==volume,
            "riuso e misura esatta del risultato");
        const auto names=elementNamesOf(*tip), restored=elementNamesOf(*finalBody);
        require(names && restored && names->faces==restored->faces && names->edges==restored->edges
            && names->vertices==restored->vertices,"nomi autosufficienti");
        QByteArray second;
        require(encodeDocument(loaded.evaluatedDocument(),second).isEmpty() && decodeDocument(second,decoded).isEmpty()
            && decoded.extrusions[0].deferredGeometry && decoded.extrusions[count-1].forgeBody,"risalvataggio compatto");
        check(0);
        auto scale=source.extrusions.last();scale.firstBody=count-1;scale.featureId=scale.modelBodyId=0;
        require(loaded.createBody(scale).isEmpty(),"nuova lavorazione sul risultato");
        check(0);loaded.undo();check(0);loaded.redo();check(0);loaded.undo();
        loaded.setHistoryPosition(5);check(5);
        const auto stage=loaded.extrusions_[4].forgeBody;
        loaded.setHistoryPosition(count+1);loaded.setHistoryPosition(5);check(5);
        require(loaded.extrusions_[4].forgeBody==stage,"rollback ripetuto senza ricostruzione");
        loaded.setHistoryPosition(count+1);
        require(loaded.extrusions_[count-1].forgeBody==finalBody,"ritorno al risultato salvato");
        auto changed=loaded.extrusions_[8];changed.scaleFactor=1.05;
        require(loaded.updateBody(8,changed).isEmpty() && loaded.extrusions_[count].forgeBody==hiddenBody
            && loaded.extrusions_[count-1].forgeBody!=finalBody
            && Kernel::massProperties(*loaded.extrusions_[count-1].forgeBody).volume>volume,
            "modifica a monte limitata al ramo interessato");
    }
    view.setHistoryPosition(5);
    require(view.extrusions_[4].display.quality==0 && view.isBodyDrawn(4),"rollback materializza lo stadio richiesto");
    require(old.extrusions[4].display.quality==-1,"cache differita conserva snapshot precedente");
    view.setHistoryPosition(count);
    view.setTessellationQuality(1);
    require(view.extrusions_.last().display.quality==1 && view.extrusions_[4].display.quality==0,"qualita' aggiornata soltanto dove serve");
    view.setHistoryPosition(5);
    require(view.extrusions_[4].display.quality==1,"rollback rispetta la nuova qualita'");
    view.restoreDocument(old);
    require(view.extrusions_.last().forgeBody==tip && !view.extrusions_.last().display.vertices.isEmpty(),"restore conserva geometria e scena");
    // Una curva osservabile permette di verificare sovrapposizione reale dei
    // worker, richieste duplicate e snapshot, senza asserzioni sui tempi.
    struct Observation {
        std::mutex mutex;
        std::condition_variable ready;
        int started=0, active=0, overlap=0;
        bool waitForGui=false, released=false;
        std::atomic<int> calls{0};
    };
    struct ObservedCurve final : Kernel::Curve<3> {
        std::shared_ptr<Observation> observation;
        mutable std::atomic<bool> first{true};
        double offset;
        bool fail;
        ObservedCurve(std::shared_ptr<Observation> state,double x,bool failure=false)
            : observation(std::move(state)),offset(x),fail(failure) {}
        Kernel::CurveType type() const override { return Kernel::CurveType::Other; }
        Kernel::Interval domain() const override { return {0,1}; }
        void evaluate(double t,int order,Kernel::Vec3 *out) const override {
            ++observation->calls;
            if (first.exchange(false)) {
                std::unique_lock<std::mutex> lock(observation->mutex);
                ++observation->started;
                ++observation->active;
                observation->overlap=std::max(observation->overlap,observation->active);
                observation->ready.notify_all();
                if (Kernel::threadCount(0)>1 && observation->started==1)
                    observation->ready.wait_for(lock,std::chrono::seconds(1),[&]{return observation->started>1;});
                if (observation->waitForGui)
                    observation->ready.wait_for(lock,std::chrono::seconds(2),[&]{return observation->released;});
                --observation->active;
            }
            if (fail) throw std::runtime_error("curva diagnostica");
            out[0]=Kernel::Vec3(offset+t,0,0);
            for (int i=1;i<=order;++i) out[i]=i==1 ? Kernel::Vec3(1,0,0) : Kernel::Vec3();
        }
    };
    auto observation=std::make_shared<Observation>();
    CadViewport batch;batch.tessellationQuality_=0;
    const int parallelCount=std::max(40,int(Kernel::threadCount(0))*4+1);
    for (int i=0;i<=parallelCount;++i) {
        ExtrusionObject curve;curve.feature=BodyFeature::Helix;curve.featureId=i+1;
        curve.curve=std::make_shared<ObservedCurve>(observation,i);
        curve.visible=i<parallelCount;batch.extrusions_.append(curve);
    }
    const auto untouched=batch.documentState();
    QVector<int> requested;
    for (int i=parallelCount-1;i>=0;--i) requested.append(i);
    requested << 0 << 0 << -1 << parallelCount+9;
    batch.ensureBodyDisplays(requested);
    require(Kernel::threadCount(0)==1 || observation->overlap>1,"mesh batch: worker realmente sovrapposti");
    require(observation->calls==parallelCount*201,"mesh batch: ogni richiesta calcolata una sola volta");
    for (int i=0;i<parallelCount;++i) {
        require(batch.extrusions_[i].display.quality==0 && batch.extrusions_[i].display.edges.size()==1,"mesh batch: tutte le curve richieste pronte");
        require(batch.extrusions_[i].display.edges[0][0]==QVector3D(i,0,0),"mesh batch: risultati pubblicati sull'indice corretto");
        require(untouched.extrusions[i].display.quality==-1 && untouched.extrusions[i].display.edges.isEmpty(),"mesh batch: snapshot immutabile");
    }
    require(batch.extrusions_.last().display.quality==-1,"mesh batch: curva nascosta non richiesta");
    batch.ensureVisibleBodyDisplays();
    require(observation->calls==parallelCount*201,"mesh batch: cache gia pronte riusate");
    const auto previousQuality=batch.documentState();
    batch.tessellationQuality_=1;batch.ensureVisibleBodyDisplays();
    require(observation->calls==parallelCount*(201+401),"mesh batch: nuova qualita' calcolata su piu' gruppi");
    for (int i=0;i<parallelCount;++i)
        require(batch.extrusions_[i].display.quality==1 && previousQuality.extrusions[i].display.quality==0,"mesh batch: sostituzione a gruppi conserva la vecchia istantanea");
    batch.tessellationQuality_=0;
    // Una cancellazione non pubblica risultati parziali del gruppo.
    for (auto &curve:batch.extrusions_) curve.display={};
    bool cancelled=false;
    try {
        Kernel::CancellationScope scope(std::make_shared<std::atomic<bool>>(true));
        batch.ensureVisibleBodyDisplays();
    } catch (const Kernel::OperationCancelled &) { cancelled=true; }
    require(cancelled,"mesh batch: cancellazione propagata");
    for (const auto &curve:batch.extrusions_) require(curve.display.quality==-1,"mesh batch: cancellazione senza pubblicazione parziale");
    batch.extrusions_[0].curve=std::make_shared<ObservedCurve>(observation,0,true);
    // L'errore di un corpo resta suo: gli altri del gruppo vengono pubblicati.
    batch.ensureVisibleBodyDisplays();
    for (int i=0;i<parallelCount;++i) {
        const auto &display=batch.extrusions_[i].display;
        require(display.quality==0 && display.failure.isEmpty()==(i!=0) && display.edges.isEmpty()==(i==0),
                "mesh batch: errore del worker confinato al suo corpo");
    }
    // Il worker mantiene la GUI attiva: un cambio qualita' rende superato il
    // gruppo in corso e un paint/richiesta rientrante non lo avvia di nuovo.
    auto liveObservation=std::make_shared<Observation>();
    liveObservation->waitForGui=true;
    CadViewport live;live.tessellationQuality_=0;
    for (int i=0;i<parallelCount;++i) {
        ExtrusionObject curve;curve.feature=BodyFeature::Helix;curve.featureId=i+1;
        curve.curve=std::make_shared<ObservedCurve>(liveObservation,i);live.extrusions_.append(curve);
    }
    live.setAttribute(Qt::WA_DontShowOnScreen);live.show();
    bool guiTick=false,protectedWorker=false;
    QTimer::singleShot(0,&live,[&] {
        guiTick=true;protectedWorker=live.responsiveWork_>0;
        live.ensureVisibleBodyDisplays();
        live.tessellationQuality_=1;
        std::lock_guard<std::mutex> lock(liveObservation->mutex);
        liveObservation->released=true;liveObservation->ready.notify_all();
    });
    live.ensureVisibleBodyDisplays();live.hide();
    require(guiTick && protectedWorker,"mesh batch: GUI attiva e rientro protetto durante il worker");
    for (const auto &curve:live.extrusions_) require(curve.display.quality==-1,"mesh batch: risultato di qualita' superata scartato");
    require(liveObservation->calls==parallelCount*201,"mesh batch: nessun lavoro duplicato durante il rientro");
    live.ensureVisibleBodyDisplays();
    for (const auto &curve:live.extrusions_) require(curve.display.quality==1,"mesh batch: successiva richiesta usa la nuova qualita'");
    // Un assieme con molti corpi indipendenti esercita anche la costruzione
    // e mesh nello stesso worker, conservando differiti i risultati nascosti.
    DocumentState assembly;
    for (int i=0;i<parallelCount;++i) {auto body=base;body.primitive.size[0]=1.0+i*.01;assembly.extrusions.append(body);}
    normalizeModelHistory(assembly);
    assembly.modelBodies.last().visible=false;assembly.extrusions.last().visible=false;
    CadViewport assembled;assembled.tessellationQuality_=0;assembled.loadDocument(assembly);
    require(assembled.extrusions_.last().forgeBody && assembled.extrusions_.last().display.quality==-1,"mesh pipeline: geometria nascosta pronta senza mesh");
    qputenv("FORGECAD_EAGER_MESH","1");
    CadViewport reference;reference.tessellationQuality_=0;reference.loadDocument(assembly);
    qputenv("FORGECAD_EAGER_MESH","0");
    for (int i=0;i<parallelCount;++i) {
        const auto &a=assembled.extrusions_[i],&b=reference.extrusions_[i];
        require(Kernel::writeBodyBinary(*a.forgeBody)==Kernel::writeBodyBinary(*b.forgeBody),"mesh pipeline: stessa geometria del riferimento");
        if (i<parallelCount-1) require(a.display.vertices==b.display.vertices && a.display.normals==b.display.normals,"mesh pipeline: stesse mesh dei corpi richiesti");
    }
    DocumentState repeated;
    auto sphere=base;sphere.primitive.size[0]=2;repeated.extrusions.append(sphere);
    ExtrusionObject pattern;pattern.feature=BodyFeature::Pattern;pattern.firstBody=0;
    pattern.pattern.count=3;pattern.pattern.spacing=10;
    GeometryRef axis;axis.kind=2;axis.index=0;pattern.pattern.refs={axis};
    repeated.extrusions.append(pattern);normalizeModelHistory(repeated);
    CadViewport instances;instances.tessellationQuality_=0;instances.loadDocument(repeated);
    for (auto &body:instances.extrusions_) body.display={};
    const auto beforeInstances=instances.documentState();
    instances.ensureBodyDisplays({1,1});
    require(instances.extrusions_[0].display.quality==0,"mesh batch: base della ripetizione preparata anche se non richiesta");
    const auto &display=instances.extrusions_[1].display;
    require(display.instancedBase && display.instanceTransforms.size()==3,"mesh batch: istanze configurate dopo la base");
    require(display.instancedBase->vertices.storageKey()==instances.extrusions_[0].display.vertices.storageKey(),"mesh batch: istanze condividono il buffer della base");
    require(beforeInstances.extrusions[0].display.quality==-1 && beforeInstances.extrusions[1].display.quality==-1,"mesh batch: dipendenze non mutano snapshot");
    QVector<double> times[2];
    for(int repeat=0;repeat<3;++repeat)for(int pass=0;pass<2;++pass){
        const int eager=(repeat%2)^pass;qputenv("FORGECAD_EAGER_MESH",eager?"1":"0");
        CadViewport work;work.tessellationQuality_=0;QElapsedTimer timer;timer.start();work.loadDocument(source);
        times[eager].append(timer.nsecsElapsed()/1e6);
        require(std::abs(Kernel::massProperties(*work.extrusions_.last().forgeBody).volume-volume)<1e-9,"mesh eager/differita: stessa geometria finale");
        int meshes=0;for(const auto &body:work.extrusions_)if(body.display.quality==0)++meshes;
        require(meshes==(eager?count:1),"numero di mesh richieste coerente");
    }
    for(auto &values:times)std::sort(values.begin(),values.end());
    std::cout<<"mesh history="<<count<<" eager_ms="<<times[1][1]<<" lazy_ms="<<times[0][1]
             <<" speedup="<<times[1][1]/times[0][1]<<" tessellations="<<count<<"->1"<<std::endl;
}

// Snapshot numerico diagnostico, esterno al documento e al timer di apertura.
// Schema esplicito little-endian, count uint64, float32 e int32. Non e' un
// nuovo formato CAD e non viene mai riletto dall'applicazione.
static QString writeDocumentMeshSnapshot(const QString &directory,int index,const BodyDisplay &display) {
    require(!display.instancedBase,"snapshot numerico: base instanziata annidata non coperta");
    require(QDir().mkpath(directory),"snapshot mesh: directory non disponibile");
    const QString path=QDir(directory).filePath(QStringLiteral("feature-%1.fcmesh").arg(index));
    require(!QFileInfo::exists(path),"snapshot mesh: destinazione gia' esistente");
    QByteArray bytes;QDataStream stream(&bytes,QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
    require(stream.writeRawData("FCMSH001",8)==8,"snapshot mesh: intestazione");
    const auto vectors=[&](const auto &values) {
        stream<<quint64(values.size());
        for(const auto &p:values)stream<<p.x()<<p.y()<<p.z();
    };
    const auto integers=[&](const auto &values) {
        stream<<quint64(values.size());
        for(int value:values)stream<<qint32(value);
    };
    vectors(display.vertices);vectors(display.normals);integers(display.triangleFaces);
    stream<<quint64(display.edges.size());for(const auto &edge:display.edges)vectors(edge);
    integers(display.edgeIds);integers(display.faceIds);vectors(display.faceLabelPoints);
    stream<<quint64(display.faceEdges.size());for(const auto &edges:display.faceEdges)integers(edges);
    stream<<quint64(display.instanceTransforms.size());
    for(const auto &matrix:display.instanceTransforms)for(int k=0;k<16;++k)stream<<matrix.constData()[k];
    require(stream.status()==QDataStream::Ok,"snapshot mesh: serializzazione incompleta");
    QSaveFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit(),"snapshot mesh: scrittura incompleta");
    return path;
}

// Sonda esplicita su documento reale: sola lettura, firme fuori dal timer.
static void documentMeshBenchmark(const QString &path, bool inventory, bool rebuild,const QString &snapshotDirectory={}) {
    using namespace ForgeCad;
    require(!path.isEmpty(), "specificare un documento per --document-mesh-benchmark");
    require(!inventory || snapshotDirectory.isEmpty(),"snapshot mesh richiede caricamento completo");
    DocumentState source;
    QElapsedTimer timer; timer.start();
    const QString error=loadDocumentFile(path,source);
    if(!error.isEmpty()) throw std::runtime_error(error.toStdString());
    const double readSeconds=timer.nsecsElapsed()/1e9;
    int cachedBodies=0,cachedMeshes=0;
    for(const auto &body:source.extrusions) {
        cachedBodies+=bool(body.forgeBody);
        cachedMeshes+=body.display.quality>=0;
    }
    QJsonObject result{{"features",source.extrusions.size()}, {"sketches",source.sketches.size()},
        {"cached_bodies",cachedBodies}, {"cached_meshes",cachedMeshes}, {"read_seconds",readSeconds}};
    result["forced_rebuild"]=rebuild;
    if(!inventory) {
        if(rebuild) for(auto &body:source.extrusions) {
            body.cachedGeometry=false;body.deferredGeometry=false;body.forgeBody.reset();body.display={};
        }
        CadViewport view;view.tessellationQuality_=1;
        const bool usable=QApplication::arguments().contains(QStringLiteral("--usable"));
        if(usable) view.resize(1000,800);
        timer.restart();view.loadDocument(source);
        const double loadSeconds=timer.nsecsElapsed()/1e9;
        result["load_seconds"]=loadSeconds;
        result["open_seconds"]=readSeconds+loadSeconds;
        result["deferred_stages"]=int(std::count_if(view.extrusions_.cbegin(),view.extrusions_.cend(),
            [](const auto &body){ return body.deferredGeometry; }));
        const bool roundtrip=QApplication::arguments().contains(QStringLiteral("--roundtrip"));
        if (roundtrip && usable) throw std::invalid_argument("Misurare --roundtrip e --usable in processi separati");
        if (roundtrip) {
            QByteArray bytes;
            timer.restart();
            require(encodeDocument(view.evaluatedDocument(),bytes).isEmpty(),"codifica PRT");
            result["save_seconds"]=timer.nsecsElapsed()/1e9;
            result["saved_bytes"]=double(bytes.size());
            QTemporaryFile file;
            require(file.open() && file.write(bytes)==bytes.size() && file.flush(),"copia temporanea PRT");
            DocumentState restored;
            timer.restart();
            require(loadDocumentFile(file.fileName(),restored).isEmpty(),"riapertura PRT");
            result["reread_seconds"]=timer.nsecsElapsed()/1e9;
            CadViewport reopened;
            reopened.tessellationQuality_=1;
            reopened.loadDocument(restored);
            result["reopen_seconds"]=timer.nsecsElapsed()/1e9;
            int deferred=0;
            for (int i=0;i<view.extrusions_.size();++i) {
                const auto &a=view.extrusions_.at(i), &b=reopened.extrusions_.at(i);
                deferred+=b.deferredGeometry;
                require(view.isBodyDrawn(i)==reopened.isBodyDrawn(i),"visibilità dopo riapertura");
                if (!a.forgeBody || b.deferredGeometry) continue;
                require(b.forgeBody && Kernel::writeBodyBinary(*a.forgeBody)==Kernel::writeBodyBinary(*b.forgeBody),
                    "B-rep dopo riapertura");
                const auto na=elementNamesOf(*a.forgeBody), nb=elementNamesOf(*b.forgeBody);
                require(na && nb && na->faces==nb->faces && na->edges==nb->edges && na->vertices==nb->vertices,
                    "nomi dopo riapertura");
                if (a.visible) require(a.display.vertices==b.display.vertices && a.display.normals==b.display.normals
                    && a.display.edges==b.display.edges && a.display.triangleFaces==b.display.triangleFaces,
                    "mesh dopo riapertura");
            }
            result["reopened_deferred"]=deferred;
        }
        // Include il primo fotogramma e una selezione esatta prima di serializzare i corpi.
        if(usable) {
            view.show();
            QApplication::processEvents();
            view.fitAll();
            require(view.isValid() && !view.grabFramebuffer().isNull(),"fotogramma iniziale non disponibile");
            result["frame_seconds"]=readSeconds+timer.nsecsElapsed()/1e9;
            bool found=false;
            for(int radius=0;radius<=12 && !found;++radius)
                for(int dy=-radius;dy<=radius && !found;++dy)
                    for(int dx=-radius;dx<=radius;++dx) {
                        if(std::max(std::abs(dx),std::abs(dy))!=radius) continue;
                        const QPoint pixel(500+40*dx,400+40*dy);
                        if(!view.rect().contains(pixel)) continue;
                        const auto hit=view.pickSceneObject(pixel);
                        FaceHit face;
                        if(hit.kind!=SceneObjectKind::Extrusion || !view.pickBodyFace(hit.index,pixel,face)) continue;
                        result["usable_seconds"]=readSeconds+timer.nsecsElapsed()/1e9;
                        result["pick"]=QJsonArray{hit.index,pixel.x(),pixel.y()};
                        found=true;
                        break;
                    }
            require(found,"nessuna faccia selezionabile");
        }
        result["gpu_pairs"]=double(gpuBoxPairsProcessed());
        result["cuda_points"]=double(cudaTessellationPoints());
        result["cuda_available"]=cudaTessellationAvailable();
        const auto pool=forgecad_cuda_pool_stats();
        result["cuda_pool"]=QJsonObject{{"active_bytes",double(pool.activeBytes)},
            {"idle_bytes",double(pool.idleBytes)}, {"active_slots",double(pool.activeSlots)},
            {"peak_active_bytes",double(pool.peakActiveBytes)}, {"peak_active_slots",double(pool.peakActiveSlots)},
            {"allocations",double(pool.allocations)}, {"reuses",double(pool.reuses)},
            {"budget_rejections",double(pool.budgetRejections)}};
        QJsonArray bodies;
        qint64 triangles=0;int valid=0,visible=0,prepared=0;
        for(int i=0;i<view.extrusions_.size();++i) {
            const auto &body=view.extrusions_[i];
            const bool drawn=view.isBodyDrawn(i);
            QJsonObject record{{"index",i}, {"drawn",drawn}, {"error",body.error}};
            if(body.forgeBody) {
                ++valid;
                const auto bytes=Kernel::writeBodyBinary(*body.forgeBody);
                record["brep_sha256"]=QString::fromLatin1(QCryptographicHash::hash(
                    QByteArrayView(bytes.data(),qsizetype(bytes.size())),QCryptographicHash::Sha256).toHex());
            }
            prepared+=body.display.quality>=0;
            if(drawn) {
                ++visible;
                const auto &d=body.display;
                triangles+=d.vertices.size()/3;
                require(d.vertices.size()==d.normals.size(),"mesh: normali incomplete");
                require(d.vertices.size()%3==0,"mesh: triangoli incompleti");
                QByteArray mesh;QDataStream stream(&mesh,QIODevice::WriteOnly);
                stream.setVersion(QDataStream::Qt_6_0);
                stream << d.vertices << d.normals << d.edges << d.edgeIds << d.faceIds
                       << d.triangleFaces << d.faceLabelPoints << d.faceEdges << d.instanceTransforms;
                record["mesh_sha256"]=QString::fromLatin1(QCryptographicHash::hash(mesh,QCryptographicHash::Sha256).toHex());
                record["triangles"]=double(d.vertices.size()/3);
                if(!snapshotDirectory.isEmpty())record["numeric_snapshot"]=writeDocumentMeshSnapshot(snapshotDirectory,i,d);
            }
            bodies.append(record);
        }
        result["bodies"]=bodies;result["valid_bodies"]=valid;
        result["visible_features"]=visible;result["prepared_meshes"]=prepared;
        result["visible_triangles"]=double(triangles);
    }
    std::cout << QJsonDocument(result).toJson(QJsonDocument::Compact).constData() << std::endl;
}

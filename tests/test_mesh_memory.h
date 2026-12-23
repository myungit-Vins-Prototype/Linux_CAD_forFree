// Sonda esplicita: ciclo bassa/massima/bassa, nessun salvataggio del modello.
// Il trim e' diagnostico e viene eseguito solo con --memory-trim.
static void meshMemoryBenchmark(const QString &path,bool gl) {
    using namespace ForgeCad;
    const bool trim=QApplication::arguments().contains(QStringLiteral("--memory-trim"));
    const auto args = QApplication::arguments();
    const auto at = args.indexOf(QStringLiteral("--mesh-cycles"));
    const int cycles = at < 0 ? 1 : args.value(at + 1).toInt();
    require(cycles > 0, "numero di cicli mesh non valido");
    int cycle = 0;
    QElapsedTimer elapsed;
    elapsed.start();
    CadViewport view;
    view.resize(640,480);
    const auto request=qgetenv("FORGECAD_RENDERER").trimmed().toLower();
    const bool native=gl && (view.bgfxSurface_ || request=="bgfx-vulkan"
                             || request=="bgfx-metal" || request=="bgfx-d3d11");
    const int initial=QApplication::arguments().contains(QStringLiteral("--medium")) ? 1 : 0;
    view.tessellationQuality_=initial;
    if(native) {
        view.setDisplayMode(2);
        view.setAntialiasing(8);
        view.setRendererCallback([](const QString &message){std::cerr<<message.toStdString()<<std::endl;});
    }
    const auto snapshot=[&](const QString &stage) {
        QJsonObject row{{"stage",initial ? QString(stage).replace("low-","medium-") : stage},{"quality",view.tessellationQuality_},{"features",view.extrusions_.size()},
                        {"frames",double(view.renderedFrameSerial_)}};
        row["cycle"] = cycle;
        row["elapsed_ms"] = double(elapsed.elapsed());
        std::set<const void *> arrays;
        quint64 bytes=0,triangles=0,pageBytes=0,blocks=0;
        const auto account=[&](auto &&visit,const BodyDisplay &d) -> void {
            const auto add=[&](const auto &a) {
                if(!a.isEmpty() && arrays.insert(a.constData()).second)bytes+=quint64(a.capacity())*sizeof(*a.constData());
            };
            const auto channel=[&](const auto &a) {
                if (!a.isEmpty() && a.mapped() && !arrays.count(a.constData())) {
                    pageBytes+=quint64(a.capacity())*sizeof(*a.constData());
                    ++blocks;
                }
                add(a);
            };
            d.vertices.visitStorage(channel);d.normals.visitStorage(channel);
            add(d.edges);for(const auto &e:d.edges)add(e);
            add(d.edgeIds);add(d.faceIds);add(d.triangleFaces);add(d.faceLabelPoints);
            add(d.faceEdges);for(const auto &e:d.faceEdges)add(e);add(d.instanceTransforms);
            if(d.instancedBase)visit(visit,*d.instancedBase);
        };
        for(const auto &body:view.extrusions_) {account(account,body.display);triangles+=body.display.vertices.size()/3;}
        if(const auto memory=view.renderMemory()) {
            row["gpu_mesh_bytes"]=double(memory->meshBytes);
            if(memory->device) {
                row["device_used_bytes"]=double(memory->device->usedBytes);
                row["device_budget_bytes"]=double(memory->device->budgetBytes);
                row["unified_available_bytes"]=double(memory->device->availableSystemBytes);
            }
        }
        const auto cache=view.displayCache_.statistics();
        row["page_bytes"]=double(pageBytes);row["page_blocks"]=double(blocks);
        row["mesh_storage_bytes"]=double(bytes);row["triangles"]=double(triangles);
        row["render_cache_entries"]=double(cache.entries);row["render_cache_source_bytes"]=double(cache.sourceStorageBytes);
        row["render_cache_ready_buffer_bytes"]=double(cache.readyBufferBytes);
        const auto policy = NativeMemory::meshPageStats();
        row["policy_live_bytes"] = double(policy.liveBytes);
        row["decisions_64k"] = double(policy.smallDecisions);
        row["decisions_128k"] = double(policy.normalDecisions);
        row["decisions_256k"] = double(policy.largeDecisions);
        const auto process=processMemory();
        if (process.residentBytes) row["Rss:"]=double(process.residentBytes);
        if (process.peakBytes) row["peak_rss_bytes"]=double(process.peakBytes);
        row["available_bytes"]=double(availableMemoryBytes());
#if defined(__linux__)
        QFile status(QStringLiteral("/proc/self/smaps_rollup"));
        if(status.open(QIODevice::ReadOnly))for(const auto &line:status.readAll().split('\n')) {
            const auto fields=line.simplified().split(' ');
            if(fields.size()>=2 && (fields[0]=="Rss:" || fields[0]=="Private_Dirty:" || fields[0]=="Private_Clean:"))
                row[QString::fromLatin1(fields[0])]=double(fields[1].toULongLong()*1024);
        }
#endif
#if defined(__GLIBC__)
#if __GLIBC_PREREQ(2,33)
        const auto allocator=mallinfo2();row["heap_arena_bytes"]=double(allocator.arena);
        row["heap_used_bytes"]=double(allocator.uordblks);row["heap_free_bytes"]=double(allocator.fordblks);
        row["heap_mapped_bytes"]=double(allocator.hblkhd);
#endif
#endif
        std::cout<<QJsonDocument(row).toJson(QJsonDocument::Compact).constData()<<std::endl;
    };
    const auto paint=[&] {
        if(!gl)return;
        const auto before=view.renderedFrameSerial_;view.update();
        QElapsedTimer deadline;deadline.start();
        require(!view.grabFramebuffer().isNull(),"fotogramma reale del viewport");
        while(view.renderedFrameSerial_==before && deadline.elapsed()<15000) {
            QApplication::processEvents(QEventLoop::AllEvents,10);QThread::msleep(1);
        }
        require(view.renderedFrameSerial_>before,"la sonda attende un nuovo fotogramma reale");
        if(native) {
            require(view.bgfxSurface_ && view.renderMemory() && view.renderMemory()->meshBytes,"mesh bgfx residenti");
            return;
        }
        view.makeCurrent();
        require(QOpenGLContext::currentContext(),"contesto GL corrente per la sonda");
        QOpenGLContext::currentContext()->functions()->glFinish();
        view.doneCurrent();
    };
    snapshot(QStringLiteral("empty"));
    DocumentState source;const auto error=loadDocumentFile(path,source);
    require(error.isEmpty(),qPrintable(error));snapshot(QStringLiteral("read"));
    const int limit=qEnvironmentVariableIntValue("FORGECAD_MEMORY_BODY_LIMIT");
    if(limit>0 && limit<source.extrusions.size()) {source.extrusions.resize(limit);source.modelBodies.clear();}
    view.loadDocument(std::move(source));snapshot(QStringLiteral("low-loaded"));
    std::vector<ForgeBody> geometry;for(const auto &body:view.extrusions_)geometry.push_back(body.forgeBody);
    const auto signature=[&] {
        QCryptographicHash hash(QCryptographicHash::Sha256);
        for(const auto &body:view.extrusions_) {
            const auto &d=body.display;
            hash.addData(QByteArrayView(reinterpret_cast<const char *>(d.vertices.expanded().constData()),d.vertices.size()*sizeof(QVector3D)));
            hash.addData(QByteArrayView(reinterpret_cast<const char *>(d.normals.expanded().constData()),d.normals.size()*sizeof(QVector3D)));
            hash.addData(QByteArrayView(reinterpret_cast<const char *>(d.triangleFaces.constData()),d.triangleFaces.size()*sizeof(int)));
        }
        return hash.result();
    };
    const auto low=signature();
    if(gl) {view.show();QApplication::processEvents();for(int i=0;i<4;++i)paint();}
    snapshot(QStringLiteral("low-painted"));
    // Stesso documento e stessa vista: le cache restano vive tra due cicli.
    while (cycle < cycles) {
        ++cycle;
        view.setTessellationQuality(2);snapshot(QStringLiteral("high-updated"));paint();snapshot(QStringLiteral("high-frame1"));
        for(int i=0;i<4;++i)paint();
        snapshot(QStringLiteral("high-frame5"));
        view.setTessellationQuality(initial);snapshot(QStringLiteral("low-updated"));paint();snapshot(QStringLiteral("low-frame1"));
        for(int i=0;i<4;++i)paint();
        snapshot(QStringLiteral("low-frame5"));
        require(low==signature(),"ciclo qualita': mesh iniziale riprodotta esattamente");
        require(geometry.size()==std::size_t(view.extrusions_.size()),"numero di corpi immutato");
        for(int i=0;i<view.extrusions_.size();++i)require(geometry[std::size_t(i)]==view.extrusions_[i].forgeBody,"B-rep non sostituito dal cambio qualita'");
        if(trim){releaseUnusedHeapMemory();snapshot(QStringLiteral("low-trimmed"));}
    }
    if(gl && !native){view.makeCurrent();view.displayCache_.clear();QOpenGLContext::currentContext()->functions()->glFinish();view.doneCurrent();}
    if(!native)snapshot(QStringLiteral("low-cache-cleared"));
    if(trim){releaseUnusedHeapMemory();snapshot(QStringLiteral("low-cleared-trimmed"));}
    view.hide();std::cerr<<"PASS ciclo qualita': geometria e mesh iniziale invariate\n";
}

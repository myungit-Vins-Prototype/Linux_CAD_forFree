#pragma once

static void documentLifetimeTests() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    const auto document=[] {
        DocumentState state;
        ExtrusionObject box; box.feature=BodyFeature::Primitive; box.name=QStringLiteral("Corpo durata");
        state.extrusions.append(box);
        SketchObject sketch; sketch.name=QStringLiteral("Schizzo durata");
        sketch.segments={{{-10,-10},{10,-10}}};
        state.sketches.append(sketch);
        return state;
    };
    const auto released=[](const auto &weak) {
        QElapsedTimer deadline;deadline.start();
        while(!weak.expired()&&deadline.elapsed()<3000) {
            QApplication::processEvents(QEventLoop::AllEvents,10);
            QThread::msleep(1);
        }
        return weak.expired();
    };
    // Due documenti reali: sostituire il primo non modifica o libera il secondo.
    CadViewport first,other;
    first.resize(900,680);other.resize(900,680);
    first.loadDocument(document());other.loadDocument(document());
    QThreadPool::globalInstance()->waitForDone();
    const auto otherBody=other.extrusions_[0].forgeBody;
    const auto otherBytes=writeBodyBinary(*otherBody);
    std::weak_ptr<const Body> previous=first.extrusions_[0].forgeBody;
    std::weak_ptr<const Surface> previousSurface=first.extrusions_[0].forgeBody->face(first.extrusions_[0].forgeBody->faces().front()).surface;

    // Il normale clic/rilascio di un estremo crea lo snapshot di drag,
    // anche quando non si e' ancora spostata la geometria.
    first.sketchMode_=true;first.activeSketch_=0;first.drawingTool_=DrawingTool::Select;
    first.geometrySnap_=false;first.gridSnap_=false;first.camera_.zoom_=40;
    first.setViewFrame(QVector3D(1,0,0),QVector3D(0,0,1));
    const auto pixel=first.projectWorldPoint(first.mapSketchPoint({-10,-10},first.sketches_[0]));
    QMouseEvent press(QEvent::MouseButtonPress,pixel,pixel,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    first.mousePressEvent(&press);
    QMouseEvent release(QEvent::MouseButtonRelease,pixel,pixel,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    first.mouseReleaseEvent(&release);
    require(!first.dragSnapshot_.extrusions.isEmpty(),"clic reale acquisisce snapshot di trascinamento");
    first.endSketchMode();
    first.loadDocument(document());
    require(released(previous)&&previousSurface.expired(),"cambio documento libera corpo e superfici dello snapshot precedente");
    require(first.dragSnapshot_.extrusions.isEmpty()&&first.planeResizeSnapshot_.extrusions.isEmpty(),"nessuno snapshot transitorio del vecchio file");
    require(other.extrusions_[0].forgeBody==otherBody&&writeBodyBinary(*otherBody)==otherBytes,"secondo viewport conserva il proprio B-rep esatto");

    // Definizioni dei pannelli: contengono anche il risultato precedente.
    // Chiudere anteprima o maniglia deve rinunciare a quel proprietario.
    for(int tool=0;tool<2;++tool) {
        ExtrusionObject definition;definition.feature=BodyFeature::Primitive;
        definition.forgeBody=forgePrimitive(definition.primitive,nullptr);
        std::weak_ptr<const Body> previewBody=definition.forgeBody;
        if(tool==0)first.requestPreview(definition);
        else first.setFeatureHandle(definition,[](double){});
        definition.forgeBody.reset();
        if(tool==0)first.clearPreview();else first.clearFeatureHandle();
        require(released(previewBody),"chiusura pannello libera il corpo nella definizione transitoria");
    }

    // Un nuovo documento può riutilizzare lo stesso indice del corpo.
    // Le due mesh e il contorno del test reticolo appartengono al file precedente.
    BodyDisplay lattice, retained;
    lattice.vertices = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    retained.vertices = {{0, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    first.setLatticeTrialRegion(0, {{0, 0, 0}, {1, 0, 0}});
    first.setLatticeTrialPreview(std::move(lattice), std::move(retained));
    first.loadDocument(document());
    require(first.latticeTrialSource_ == -1 && first.latticeTrialOutline_.isEmpty()
                && first.latticeTrialDisplay_.vertices.isEmpty() && first.latticeTrialRetained_.vertices.isEmpty(),
            "sostituzione con lo stesso indice corpo libera le mesh e il contorno del reticolo");

    // La sostituzione non e' un Undo: mentre il documento rimane aperto,
    // la sua cronologia deve continuare a tenere vivi i risultati necessari.
    previous=first.extrusions_[0].forgeBody;
    require(first.createPrimitive(PrimitiveParameters{},QStringLiteral("Secondo corpo")).isEmpty(),"modifica documento attivo");
    first.undo();require(first.extrusions_.size()==1&&!previous.expired(),"Undo mantiene la geometria necessaria");
    first.redo();require(first.extrusions_.size()==2,"Redo ancora disponibile");
    first.loadPreviewDocument({});
    require(released(previous)&&!first.history_.canUndo()&&!first.history_.canRedo(),"anteprima nuova scarta anche la vecchia cronologia");

    // Il viewport nascosto non riceve paintGL: il cambio deve liberare
    // subito anche le mesh CPU/GL, senza aspettare un nuovo fotogramma.
    if (QApplication::arguments().contains(QStringLiteral("--gl"))) {
        first.loadDocument(document());first.show();
        QElapsedTimer paint;paint.start();
        while(first.displayCache_.statistics().entries==0&&paint.elapsed()<3000) {
            QApplication::processEvents(QEventLoop::AllEvents,20);
            QThread::msleep(1);
        }
        require(first.isValid()&&first.displayCache_.statistics().entries>0,"contesto nativo e cache GL popolata");
        previous=first.extrusions_[0].forgeBody;
        first.hide();first.loadDocument({});
        require(first.displayCache_.statistics().entries==0&&released(previous),"viewport nascosto libera geometria e cache GL senza un paint");
    }

    // Una coda sospesa non deve possedere tutti i B-rep del documento.
    auto *pool=QThreadPool::globalInstance();pool->waitForDone();
    const int previousThreads=pool->maxThreadCount();pool->setMaxThreadCount(1);
    QSemaphore entered,unblock;
    pool->start([&]{entered.release();unblock.acquire();});entered.acquire();
    struct ReleasePool {
        QThreadPool *pool;QSemaphore &unblock;int threads;
        ~ReleasePool(){unblock.release();pool->waitForDone();pool->setMaxThreadCount(threads);}
    } releasePool{pool,unblock,previousThreads};
    first.loadDocument(document());
    previous=first.extrusions_[0].forgeBody;
    const auto cancellation=first.pickCacheCancellation_;
    first.loadDocument({});
    const bool cancelled=cancellation&&cancellation->load(std::memory_order_relaxed);
    const bool gone=released(previous);
    require(cancelled&&gone,"nuovo file cancella la coda senza trattenere i corpi vecchi");
    require(other.extrusions_[0].forgeBody==otherBody,"cancellazione confinata al viewport sostituito");
    // Un'anteprima di scala riferisce il B-rep sorgente. Il pool resta
    // bloccato mentre si annulla e si sostituisce o si chiude il documento.
    for (bool close : {false, true}) {
        auto view = std::make_unique<CadViewport>();
        view->loadDocument(document());
        std::weak_ptr<const Body> source = view->extrusions_[0].forgeBody;
        ExtrusionObject scale;
        scale.feature = BodyFeature::Scale;
        scale.firstBody = 0;
        view->requestPreview(scale);
        view->startPreviewJob();
        require(view->previewRunning_ && view->previewCancellation_, "anteprima con sorgente in coda");
        const auto token = view->previewCancellation_;
        if (close) {
            view.reset();
        } else {
            view->clearPreview();
            view->loadDocument({});
        }
        require(token->load(std::memory_order_relaxed) && source.expired(),
                "annullamento o chiusura libera il corpo sorgente senza avviare il worker");
    }
    // Le evidenziazioni hanno una coda dedicata. Bloccare solo il pool
    // globale lascia al worker il tempo di acquisire lo snapshot debole.
    auto &highlights = ForgeCad::featureHighlightPool();
    QSemaphore highlightEntered, highlightUnblock;
    highlights.start([&]{ highlightEntered.release(); highlightUnblock.acquire(); });
    highlightEntered.acquire();
    ReleasePool releaseHighlights{&highlights,highlightUnblock,highlights.maxThreadCount()};
    for (int action = 0; action < 3; ++action) {
        auto view = std::make_unique<CadViewport>();
        view->loadDocument(document());
        view->setFeatureHighlights({0});
        require(view->featureHighlightJobs_.size() == 1, "evidenziazione geometrica in coda");
        const auto token = view->featureHighlightCancellation_;
        const std::weak_ptr<const CadViewport::FeatureHighlightInputs> queued = view->featureHighlightJobs_.front();
        const std::weak_ptr<const Body> source = view->extrusions_[0].forgeBody;
        if (action == 0) view->clearFeatureHighlights();
        else if (action == 1) view->loadDocument({});
        else view.reset();
        require(token && token->load(std::memory_order_relaxed) && queued.expired(),
                "annullamento, sostituzione o chiusura libera i dati dell'evidenziazione in coda");
        if (action != 0) require(source.expired(), "l'evidenziazione non trattiene il corpo chiuso");
    }
    std::cout<<"PASS durata documenti: drag reale, pannelli, Undo/Redo, preview e selezione in coda, secondo viewport"<<std::endl;
}

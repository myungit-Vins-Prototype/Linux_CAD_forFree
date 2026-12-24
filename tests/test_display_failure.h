// Una mesh che fallisce deve restare confinata al proprio corpo: documento,
// B-rep e altri corpi non cambiano e l'utente riceve un avviso.
static void displayFailureTests() {
    using namespace ForgeCad;
    struct Refusing : Kernel::Curve<3> {
        std::shared_ptr<bool> cancelled;
        Kernel::CurveType type() const override { return Kernel::CurveType::Other; }
        Kernel::Interval domain() const override { return {0, 10}; }
        void evaluate(double, int, Kernel::Vec3 *) const override {
            if (cancelled) throw Kernel::OperationCancelled{};
            throw std::domain_error("guasto iniettato");
        }
    };
    const auto imported = [](Kernel::Body body, const QString &name) {
        ExtrusionObject feature;
        feature.feature = BodyFeature::Imported;
        feature.name = name;
        feature.solid = true;
        feature.forgeBody = Kernel::publishBody(std::move(body));
        return feature;
    };
    const auto brokenBox = [](std::shared_ptr<bool> cancelled = {}) {
        auto body = Kernel::makeBox(Kernel::Frame3(), 10, 10, 10);
        auto curve = std::make_shared<Refusing>();
        curve->cancelled = std::move(cancelled);
        body.edge(body.edges().front()).curve = curve;
        return body;
    };

    DocumentState source;
    source.extrusions = {imported(brokenBox(), "Guasto"),
        imported(Kernel::makeBox(Kernel::Frame3(Kernel::Vec3(30, 0, 0), Kernel::Vec3(0, 0, 1), Kernel::Vec3(1, 0, 0)), 10, 10, 10), "Integro")};
    normalizeModelHistory(source);
    CadViewport view;
    view.tessellationQuality_ = 0;
    view.restoreDocument(source);
    view.ensureVisibleBodyDisplays();
    const auto &broken = view.extrusions_.at(0), &sound = view.extrusions_.at(1);
    require(broken.display.failure.contains("guasto iniettato") && broken.display.quality == 0
            && broken.display.vertices.isEmpty(), "l'errore della mesh resta sul corpo");
    require(broken.forgeBody == source.extrusions.at(0).forgeBody && broken.error.isEmpty(),
            "la geometria esatta e lo stato della lavorazione non cambiano");
    require(!sound.display.vertices.isEmpty() && displayIssue(sound.display).isEmpty(), "gli altri corpi sono visibili");
    require(view.buildDiagnosticError_.contains("Guasto") && !view.buildDiagnosticError_.contains("Integro"),
            "avviso con il nome del corpo");
    view.clearBuildDiagnostic();
    view.ensureVisibleBodyDisplays();
    require(view.buildDiagnosticError_.isEmpty(), "l'avviso chiuso non si ripete a ogni fotogramma");

    // Dallo slot di un timer l'eccezione chiudeva il processo.
    bool alive = false;
    view.extrusions_[0].display = {};
    QTimer::singleShot(0, &view, [&] { view.ensureVisibleBodyDisplays(); alive = true; });
    for (int i = 0; i < 100 && !alive; ++i) QApplication::processEvents(QEventLoop::AllEvents, 10);
    require(alive && !view.extrusions_.at(0).display.failure.isEmpty(), "preparazione dal ciclo di eventi");

    // Un raffinamento fallito conserva la mesh precedente dello stesso B-rep.
    view.extrusions_[0].display = view.extrusions_.at(1).display;
    const auto triangles = view.extrusions_.at(0).display.vertices.size();
    view.tessellationQuality_ = 1;
    view.ensureVisibleBodyDisplays();
    require(view.extrusions_.at(0).display.vertices.size() == triangles && view.extrusions_.at(0).display.quality == 1
            && !view.extrusions_.at(0).display.failure.isEmpty(), "mesh precedente ancora in vista");

    // L'annullamento non e' un errore della mesh.
    bool cancelled = false;
    BodyDisplay display;
    try { tessellateForScene(imported(brokenBox(std::make_shared<bool>(true)), "Annullato"), 0, display); }
    catch (const Kernel::OperationCancelled &) { cancelled = true; }
    require(cancelled && display.failure.isEmpty(), "annullamento propagato");

    // Faccia il cui supporto non contiene il contorno: le altre restano.
    auto partial = Kernel::makeBox(Kernel::Frame3(), 10, 10, 10);
    const auto face = partial.faces().front();
    const auto &plane = static_cast<const Kernel::Plane &>(*partial.face(face).surface);
    for (auto loop : partial.face(face).loops)
        for (auto fin : partial.loopFins(loop)) partial.fin(fin).pcurve.reset();
    partial.face(face).surface = std::make_shared<Kernel::Plane>(
        Kernel::Frame3(plane.frame().origin(), plane.frame().xDir(), plane.frame().zDir()));
    DocumentState incomplete;
    incomplete.extrusions = {imported(std::move(partial), "Parziale")};
    normalizeModelHistory(incomplete);
    CadViewport second;
    second.tessellationQuality_ = 0;
    second.restoreDocument(incomplete);
    second.ensureVisibleBodyDisplays();
    const auto &shown = second.extrusions_.at(0).display;
    require(shown.failedFaces == 1 && shown.faceIds.size() == 5, "una faccia mancante e cinque visibili");
    require(second.buildDiagnosticError_.contains("1 faccia"), "avviso di vista incompleta");
    std::cout << "PASS errori della mesh confinati al corpo, avviso, raffinamento e annullamento\n";
}

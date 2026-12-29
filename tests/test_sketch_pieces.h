// Incluso in ViewportInteractionTest. Geometrie in memoria, comprese le riletture.
static void sketchPieceRegressions() {
    using namespace ForgeCad;
    using T = ConstraintType;
    const auto reread = [](const SketchObject &sketch) {
        DocumentState state, loaded;
        state.sketches = {sketch};
        QByteArray bytes;
        require(encodeDocument(state, bytes, false).isEmpty() && decodeDocument(bytes, loaded).isEmpty()
            && loaded.sketches.size() == 1, "andata e ritorno dei tratti collegati");
        return loaded.sketches.front();
    };
    const auto count = [](const SketchObject &s, T type) {
        return std::count_if(s.geometricConstraints.begin(), s.geometricConstraints.end(),
                             [=](const auto &c) { return c.type == type; });
    };
    const auto disk = [] {
        SketchObject s;
        CurveObject c;
        c.tool = DrawingTool::Circle;
        c.controlPoints = {{0, 0}, {40, 0}};
        s.curves = {c};
        s.geometricConstraints.append(makeConstraint(s, T::Coincident, {{1, 0, 0}, {2, 0, -1}}));
        auto diameter = makeConstraint(s, T::Diameter, {{1, 0, -1}});
        diameter.value = 80.;
        s.geometricConstraints.append(diameter);
        return s;
    };
    const auto fix = [](SketchObject &s, QPointF a, QPointF b) {
        int i = int(s.segments.size());
        s.segments.append({a, b});
        s.geometricConstraints.append(makeConstraint(s, T::Fix, {{0, i, -1}}));
    };
    const auto arcAt = [](const SketchObject &s, const QPointF &p) {
        for (int i = 0; i < s.curves.size(); ++i)
            for (const auto &part : curveGeometry(s.curves[i]))
                if (Kernel::projectPoint(*part.curve, Kernel::Vec2(p.x(), p.y()), part.range).distance < 1.e-8)
                    return i;
        throw std::runtime_error("arco del taglio successivo assente");
    };
    const auto checkArcs = [&](SketchObject &s, QPointF center, double r) {
        require(solveSketch(s).ok && count(s, T::Diameter) == 1, "un diametro per tutti gli archi");
        for (const auto &arc : s.curves) {
            const auto &p = arc.controlPoints;
            require(p.size() >= 3 && QLineF(p[0], center).length() < 1.e-7
                && std::abs(QLineF(p[0], p[1]).length() - r) < 1.e-7
                && std::abs(QLineF(p[0], p[2]).length() - r) < 1.e-7,
                "il centro e il raggio aggiornati devono valere per ogni arco");
        }
    };
    const double pi = std::acos(-1.);
    const auto radial = [](double a) { return QPointF(40. * std::cos(a), 40. * std::sin(a)); };
    for (bool split : {false, true}) for (int n : {2, 3, 4}) {
        SketchObject s = disk();
        if (!split) {
            if (n == 2) {
                fix(s, {-10, -60}, {-10, 60});
                fix(s, {10, -60}, {10, 60});
            } else {
                for (int j = 0; j < n; ++j) {
                    const auto p = 2. * radial(j * pi / n);
                    fix(s, -p, p);
                }
            }
        }
        require(solveSketch(s).ok && analyzeSketch(s).fullyDefined(), "cerchio D80 definito");
        const auto source = s.curveSources.id(0);
        for (int i = 0; i < n; ++i) {
            const auto p = radial((split ? .13 : n == 2 ? pi / 2. : pi / (2 * n)) + i * (2 * pi / n));
            const SketchEntity hit{1, arcAt(s, p)};
            const auto edit = split ? splitSketchEntity(s, hit, p, 1.e-6) : trimSketchEntity(s, hit, p);
            require(edit.error.isEmpty() && s.curves.size() == i + 1 && solveSketch(s).ok,
                    "Taglia e Spezza ripetuti sul cerchio");
            if (!split) require(analyzeSketch(s).fullyDefined(), "il taglio fra rette fisse mantiene zero libertà");
        }
        require(s.curveSources.id(0) == source && s.curveSources.id(1) != source,
                "identità di profilo del primo arco e nuovo ID per il secondo");
        s = reread(s);
        require(s.supportGroups.size() == 1 && s.supportGroups.front().members.size() == n,
                "un solo gruppo dopo i tagli e la rilettura");
        if (split) require(analyzeSketch(s).degreesOfFreedom <= n, "restano libere soltanto le posizioni di divisione");
        for (int removed = -1; removed < n; ++removed) {
            auto edited = s;
            if (removed >= 0) removeSketchEntities(edited, {}, {removed});
            for (auto &c : edited.geometricConstraints) if (c.type == T::Diameter) c.value = 100.;
            checkArcs(edited, {}, 50.);
            if (!split) require(analyzeSketch(edited).fullyDefined(), "cancellazione senza perdita del centro o della quota");
        }
        if (split) {
            s.geometricConstraints.removeIf([](const auto &c) {
                return c.type == T::Coincident && (c.first.kind == 2 || c.second.kind == 2);
            });
            require(solveSketch(s, {{{1, n - 1, 0}, {3, 4}}}).ok, "trascinamento dal centro di un figlio");
            checkArcs(s, {3, 4}, 40.);
        }
        const int chosen = n - 1;
        require(unlinkSketchSupport(s, {1, chosen}).error.isEmpty() && !sketchSupportLinked(s, {1, chosen}),
                "scollegamento selettivo");
        s = reread(s);
        const auto proposals = sketchSupportCandidates(s, {1, 0});
        require(std::any_of(proposals.begin(), proposals.end(), [chosen](const auto &c) {
            return c.entity.kind == 1 && c.entity.index == chosen;
        }) && !sketchSupportLinked(s, {1, chosen}), "la proposta non cambia lo schizzo");
        require(linkSketchSupport(s, {1, 0}, {{1, chosen}}).error.isEmpty()
                && sketchSupportLinked(s, {1, chosen}) && count(s, T::Diameter) == 1, "ricollegamento esplicito");
    }
}

static void sketchSupportLines() {
    using namespace ForgeCad;
    using T = ConstraintType;
    const double rad = std::acos(-1.) / 180.;
    for (bool split : {false, true}) for (int n : {2, 3}) {
        SketchObject s;
        const double slope = std::tan(30. * rad);
        s.segments = {{{0., 0.}, {80., 80. * slope}}, {{0., 0.}, {100., 0.}}};
        if (!split) for (int cut = 0; cut < n - 1; ++cut) {
            for (double x : {20. + 30. * cut, 30. + 30. * cut})
                s.segments.append({{x, -10.}, {x, 90.}});
        }
        for (int i = 1; i < s.segments.size(); ++i)
            s.geometricConstraints.append(makeConstraint(s, T::Fix, {{0, i, -1}}));
        s.geometricConstraints.append(makeConstraint(s, T::Coincident, {{0, 0, 0}, {2, 0, -1}}));
        auto angle = makeConstraint(s, T::Angle, {{0, 0, -1}, {0, 1, -1}});
        angle.parameterId = 987;
        s.nextParameterId = 988;
        s.geometricConstraints.append(angle);
        require(solveSketch(s).ok && analyzeSketch(s).degreesOfFreedom == 1, "retta con angolo quotato");
        int piece = 0;
        for (int i = 0; i < n - 1; ++i) {
            const double x = 25. + 30. * i;
            const QPointF at(x, x * slope);
            const auto edit = split ? splitSketchEntity(s, {0, piece}, at, 1.e-6) : trimSketchEntity(s, {0, piece}, at);
            require(edit.error.isEmpty() && solveSketch(s).ok, "segmento diviso più volte");
            piece = int(s.segments.size()) - 1;
        }
        require(s.supportGroups.size() == 1 && s.supportGroups.front().members.size() == n,
                "tutti i segmenti appartengono alla stessa retta");
        require(analyzeSketch(s).degreesOfFreedom == (split ? n : 1), "sole libertà longitudinali");
        DocumentState state, loaded;
        state.sketches = {s};
        QByteArray bytes;
        require(encodeDocument(state, bytes, false).isEmpty() && decodeDocument(bytes, loaded).isEmpty(),
                "andata e ritorno dei segmenti");
        const auto pieces = s.supportGroups.front().members;
        for (int removed = -1; removed < n; ++removed) {
            auto changed = loaded.sketches.front();
            QVector<int> map;
            if (removed >= 0) map = removeSketchEntities(changed, {pieces.at(removed)}, {});
            int dimensions = 0;
            for (auto &c : changed.geometricConstraints) if (c.type == T::Angle) {
                ++dimensions;
                require(c.parameterId == 987, "identità della quota angolare trasferita");
                c.value *= 40. / 30.;
            }
            require(dimensions == 1 && solveSketch(changed).ok, "una sola quota angolare sul gruppo");
            double intercept = 0.;
            bool first = true;
            for (int i = 0; i < n; ++i) if (i != removed) {
                const int old = pieces[i];
                const auto &line = changed.segments.at(map.isEmpty() ? old : map.at(old));
                for (auto p : {line.first, line.second}) {
                    const double b = p.y() - std::tan(40. * rad) * p.x();
                    if (first) intercept = b;
                    first = false;
                    require(std::abs(b - intercept) < 1.e-7, "ogni estremo segue la stessa retta a 40 gradi");
                }
            }
        }
    }

    for (bool reverse : {true, false}) {
        SketchObject s;
        s.segments = {{{0, 0}, {10, 0}}, {{20, 0}, {30, 0}}};
        if (reverse) std::swap(s.segments[1].first, s.segments[1].second);
        s.geometricConstraints = {makeConstraint(s, T::Angle, {{0, 0, -1}, {2, 1, -1}})};
        require(linkSketchSupport(s, {0, 0}, {{0, 1}}).error.isEmpty(), "ricollega rette in entrambi i versi");
        removeSketchEntities(s, {0}, {});
        require(s.geometricConstraints.size() == 1 && s.geometricConstraints.front().angleSides == int(reverse),
                "trasferimento del settore angolare");
    }
    SketchObject measured;
    measured.segments = {{{0, 0}, {30, 0}}};
    measured.geometricConstraints = {makeConstraint(measured, T::Horizontal, {{0, 0, -1}}),
                                      makeConstraint(measured, T::Distance, {{0, 0, -1}})};
    const auto edit = splitSketchEntity(measured, {0, 0}, {10, 0}, 0.);
    require(edit.error.isEmpty() && edit.warning.contains(QStringLiteral("Distanza")) && solveSketch(measured).ok,
            "Spezza avvisa della lunghezza rimossa");
    require(std::count_if(measured.geometricConstraints.begin(), measured.geometricConstraints.end(),
                          [](const auto &c) { return c.type == T::Horizontal; }) == 1
            && analyzeSketch(measured).degreesOfFreedom == 4, "orizzontalità senza duplicati");
}

static void sketchSupportTangency() {
    using namespace ForgeCad;
    using T = ConstraintType;
    SketchObject sketch;
    CurveObject circle;
    circle.tool = DrawingTool::Circle;
    circle.controlPoints = {{0., 0.}, {40., 0.}};
    sketch.curves = {circle};
    sketch.segments = {{{40., -60.}, {40., 60.}}};
    sketch.geometricConstraints = {
        makeConstraint(sketch, T::Fix, {{0, 0, -1}}),
        makeConstraint(sketch, T::Coincident, {{1, 0, 0}, {2, 0, -1}}),
        makeConstraint(sketch, T::Tangent, {{1, 0, -1}, {0, 0, -1}})
    };
    require(solveSketch(sketch).ok && splitSketchEntity(sketch, {1, 0}, {0, 40}, 1.e-6).error.isEmpty()
        && splitSketchEntity(sketch, {1, 0}, {0, -40}, 1.e-6).error.isEmpty(), "cerchio tangente diviso");
    for (int removed : {0, 1}) {
        auto edited = sketch;
        removeSketchEntities(edited, {}, {removed});
        require(edited.curves.size() == 1 && edited.supportGroups.isEmpty(), "scioglimento dell'ultimo gruppo");
        auto tangent = std::find_if(edited.geometricConstraints.begin(), edited.geometricConstraints.end(),
                                    [](const auto &c) { return c.type == T::Tangent; });
        require(tangent != edited.geometricConstraints.end() && refersTo(*tangent, 1, 0),
                "tangenza riferita al tratto superstite");
        require(solveSketch(edited).ok, "tangenza dopo cancellazione del tratto");
        const auto &p = edited.curves.front().controlPoints;
        require(QLineF(p.front(), {}).length() < 1.e-7 && std::abs(QLineF(p[0], p[1]).length() - 40.) < 1.e-7,
                "il tratto conserva la tangenza al supporto della retta");
    }
}

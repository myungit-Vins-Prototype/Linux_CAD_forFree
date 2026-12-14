#pragma once
#include "../cad_assembly.h"
#include "../cad_document_io.h"
#include "../cad_topology_ref.h"
#include "../cad_feature_dependencies.h"
#include "../kernel/fk_primitives.h"

#include <QMouseEvent>
#include <QKeyEvent>
#include <QApplication>

static void simultaneousAssemblyTests() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    CadViewport v;
    v.resize(900,600);
    PrimitiveParameters box;
    box.size[0] = box.size[1] = box.size[2] = 4;
    require(v.createPrimitive(box, "Mobile").isEmpty(), "box per vincoli simultanei");
    const auto plane = [&](int axis, double offset) {
        const int base = int(v.extrusions().size()) - 1;
        const auto &shape = *v.extrusions().at(base).forgeBody;
        GeometryRef face;
        face.kind = 5;
        face.index = base;
        GeometryRef fixed;
        fixed.kind = 1;
        fixed.index = 2-axis;
        Vec3 normal;
        normal[axis] = 1;
        for (auto id : shape.faces()) {
            face.point = faceReference(shape,id,{2,2,2});
            ResolvedRef ref;
            if (resolveGeometryRef(face,base+1,{},v.extrusions(),ref,nullptr) && ref.hasPlane
                && dot(ref.direction,normal) > .9999) {
                face.point = faceReference(shape,id,ref.point);
                ExtrusionObject result;
                result.name = "Piano";
                result.feature = BodyFeature::Transform;
                result.firstBody = base;
                result.move.mate.kind = MateKind::Planes;
                result.move.mate.offset = offset;
                result.move.mate.refs = {face,fixed};
                return result;
            }
        }
        throw std::runtime_error("faccia mobile assente");
    };
    AssemblyFreedom freedom;
    Transform3 pose;
    QString error;
    const auto solve = [&](ExtrusionObject &body, const AssemblyMotion *motion = nullptr) {
        return solveAssembly(body.move.mate,body.firstBody,int(v.extrusions().size()),{},v.extrusions(),pose,&error,freedom,motion);
    };
    auto perpendicular = plane(0,4);
    require(v.createBody(perpendicular).isEmpty(), "primo piano per inversione");
    auto opposite = plane(2,7);
    opposite.move.mate.reverse = true;
    require(solve(opposite) && freedom.translations == 1 && freedom.rotations == 0
            && distance(pose.applyToVector({1,0,0}),{1,0,0}) < 1e-9
            && distance(pose.applyToVector({0,0,1}),{0,0,-1}) < 1e-9, "mezzo giro sul primo asse");
    v.undo();
    auto first = plane(2,4);
    require(solve(first) && freedom.translations == 2 && freedom.rotations == 1, "piano 3 GDL");
    require(v.createBody(first).isEmpty(), "primo piano");
    v.setViewNormal(0);
    v.fitAll();
    v.setAssemblyDragMode(true);
    const auto drag = [&](bool escape, bool rotate) {
        const QPointF a = v.loftControlScreen({2,2,4}), b = a + QPointF(46,27);
        const auto modifiers = rotate ? Qt::ShiftModifier : Qt::NoModifier;
        QMouseEvent press(QEvent::MouseButtonPress,a,a,Qt::LeftButton,Qt::LeftButton,modifiers);
        QApplication::sendEvent(&v,&press);
        QMouseEvent move(QEvent::MouseMove,b,b,Qt::NoButton,Qt::LeftButton,modifiers);
        QApplication::sendEvent(&v,&move);
        if (escape) {
            QKeyEvent key(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(&v,&key);
        }
        QMouseEvent release(QEvent::MouseButtonRelease,b,b,Qt::LeftButton,Qt::NoButton,modifiers);
        QApplication::sendEvent(&v,&release);
    };
    drag(true,false);
    require(v.extrusions().last().move.mate.slide[0] == 0, "Esc annulla il drag");
    drag(false,false);
    const auto after = v.extrusions().last().move.mate;
    require(after.slide[0] != 0 && after.slide[2] == 0 && v.extrusions().size() == 2, "drag nel piano");
    v.undo();
    require(v.extrusions().last().move.mate.slide[0] == 0, "un solo undo del trascinamento");
    v.redo();
    require(v.extrusions().last().move.mate.slide == after.slide, "redo del trascinamento");
    drag(false,true);
    require(std::abs(v.extrusions().last().move.mate.spin[3]) > .1, "rotazione attorno alla normale");
    QByteArray bytes;
    DocumentState state;
    require(encodeDocument(v.currentDocument(),bytes,false).isEmpty() && decodeDocument(bytes,state).isEmpty(),
            "salva posa preferita senza cache");
    v.loadDocument(state);
    require(v.rebuildAllFeatures() == 0 && v.extrusions().last().move.mate.slide == after.slide
            && std::abs(v.extrusions().last().move.mate.spin[3]) > .1, "ricostruisce la posa preferita");
    v.setAssemblyDragMode(false);
    require(v.updateBody(1,first).isEmpty(), "ripristina posa neutra");
    auto duplicate = plane(2,4);
    require(solve(duplicate) && freedom.redundant == 3 && freedom.rotations == 1, "rango con vincolo duplicato");
    duplicate.move.mate.offset = 7;
    require(!solve(duplicate) && !error.isEmpty(), "piani in conflitto");
    duplicate.move.mate.legacyDirect = true;
    require(solve(duplicate) && freedom.count == 1, "comportamento diretto PRT95");
    auto second = plane(0,7);
    require(solve(second) && freedom.translations == 1 && freedom.rotations == 0, "due piani 1 GDL");
    AssemblyMotion pull;
    pull.translation = {2,3,7};
    require(solve(second,&pull) && distance(pose.applyToPoint({4,4,4}),{7,7,4}) < 1e-8, "proiezione lungo Y");
    require(v.createBody(second).isEmpty(), "conferma secondo piano");
    auto third = plane(1,10);
    require(solve(third,&pull) && freedom.translations == 0 && freedom.rotations == 0
            && distance(pose.applyToPoint({7,7,4}),{7,10,4}) < 1e-8, "tre piani bloccano la posa");
    require(v.createBody(third).isEmpty(), "conferma terzo piano");
    auto edited = v.extrusions()[1];
    edited.move.mate.offset = 9;
    require(v.updateBody(1,edited).isEmpty() && v.rebuildAllFeatures() == 0, "cambia primo appoggio");
    Vec3 maximum(-1e6,-1e6,-1e6);
    for (const auto &vertex : vertexReferences(*v.extrusions().last().forgeBody)) {
        const Vec3 point(vertex.x,vertex.y,vertex.z);
        for (int i = 0; i < 3; ++i) maximum[i] = std::max(maximum[i],point[i]);
    }
    require(distance(maximum,{7,10,9}) < 1e-8, "conserva simultaneamente i tre appoggi");
}

static void assemblyTests() {
    simultaneousAssemblyTests();
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    CadViewport view;
    PrimitiveParameters box;
    box.origin[0] = 4;
    require(view.createPrimitive(box, "Mobile").isEmpty(), "componente mobile");
    box.origin[0] = 10;
    require(view.createPrimitive(box, "Base").isEmpty(), "base");
    auto bodies = view.extrusions();
    const auto vertex = [&](int i) {
        GeometryRef r;
        r.kind = 3;
        r.index = i;
        r.point = vertexReferences(*bodies[i].forgeBody).first();
        return r;
    };
    auto mobile = vertex(0), target = vertex(1);
    auto point = [](const GeometryRef &r) { return Vec3(r.point.x, r.point.y, r.point.z); };
    GeometryRef origin, xy, z;
    origin.kind = 0;
    xy.kind = 1; xy.index = 0;
    z.kind = 2; z.index = 2;
    AssemblyMate mate;
    Transform3 pose;
    QString error;
    const auto solve = [&](bool ok = true) {
        error.clear();
        require(assemblyPlacement(mate, 0, 2, {}, bodies, pose, &error) == ok, "esito vincolo assieme");
        require(error.isEmpty() == ok, "diagnosi vincolo assieme");
    };
    const auto check = [&](Vec3 expected) {
        solve();
        require(distance(pose.applyToPoint(point(mobile)), expected) < 1e-9, "posizione del vertice");
    };
    mate.kind = MateKind::Points;
    mate.refs = {mobile, target};
    check(point(target));
    mate.refs[1] = mobile;
    solve(false);
    mate.kind = MateKind::PointPlane;
    mate.refs[1] = xy;
    mate.offset = -2;
    check({mobile.point.x, mobile.point.y, -2});
    mate.kind = MateKind::Slot;
    mate.refs = {mobile, origin, target};
    mate.offset = 25;
    check(0.25 * point(target));
    AssemblyMotion pull;
    pull.translation = 2 * point(target);
    AssemblyFreedom freedom;
    auto slotted = mate;
    require(solveAssembly(slotted,0,2,{},bodies,pose,&error,freedom,&pull) && slotted.offset == 100
            && distance(pose.applyToPoint(point(mobile)),point(target)) < 1e-8, "arresto alla fine dell’asola");
    mate.offset = 101;
    solve(false);
    mate.offset = 25;
    ExtrusionObject feature;
    feature.feature = BodyFeature::Transform;
    feature.firstBody = 0;
    feature.name = "Asola";
    feature.move.mate = mate;
    require(bodyOperands(feature) == QVector<int>({0,1}), "dipendenze assieme");
    require(view.createBody(feature).isEmpty(), "crea asola");
    require(view.extrusions()[1].visible && !view.extrusions()[0].visible, "solo il mobile viene sostituito");
    auto changed = view.extrusions().last();
    changed.move.mate.offset = 80;
    require(view.updateBody(2, changed).isEmpty(), "modifica asola");
    view.undo();
    require(view.extrusions()[2].move.mate.offset == 25, "undo asola");
    view.redo();
    for (bool cache : {false,true}) {
        QByteArray bytes;
        DocumentState state;
        require(encodeDocument(view.currentDocument(), bytes, cache).isEmpty()
            && decodeDocument(bytes, state).isEmpty(), "codec assieme");
        view.loadDocument(state);
        require(view.rebuildAllFeatures() == 0, "ricostruzione assieme");
        const auto &result = view.extrusions().at(2);
        require(result.move.mate.offset == 80 && result.move.mate.refs.size() == 3, "parametri asola");
        auto v = vertexReferences(*result.forgeBody).first();
        require(distance({v.x,v.y,v.z}, 0.8 * point(target)) < 1e-8, "B-rep dopo riapertura");
    }
    mate.kind = MateKind::Cam;
    mate.refs = {mobile,z,target};
    mate.offset = 5; mate.lead = 3;
    Vec3 center(0,0,target.point.z);
    const auto radial = normalized(point(target) - center);
    check(center + 8 * radial);
    mate.angle = 90;
    check(center + 4 * radial);
    mate.angle = 180;
    check(center + 2 * radial);
    mate.lead = 5;
    solve(false);
    GeometryRef face;
    face.kind = 5; face.index = 0;
    const auto &base = *bodies[0].forgeBody;
    face.point = faceReference(base, *base.faces().begin(), point(mobile));
    ResolvedRef resolved;
    require(resolveGeometryRef(face, 2, {}, bodies, resolved, &error), "faccia piana");
    mate.kind = MateKind::Planes;
    mate.refs = {face, xy};
    mate.reverse = true;
    solve();
    require(distance(pose.applyToVector(resolved.direction), {0,0,-1}) < 1e-9
        && std::abs(pose.applyToPoint(resolved.point).z() - 5) < 1e-9, "normali opposte e distanza");
    bodies[0].forgeBody = std::make_shared<const Body>(makeCylinder(Frame3({3,0,1},{0,0,1},{1,0,0}),1,5));
    const auto &cylinder = *bodies[0].forgeBody;
    for (auto id : cylinder.faces()) {
        face.point = faceReference(cylinder, id, {4,0,2});
        if (resolveGeometryRef(face, 2, {}, bodies, resolved, &error) && resolved.hasLine) break;
    }
    mate.kind = MateKind::Coaxial;
    mate.refs = {face,z};
    mate.reverse = false;
    solve();
    require(distance(pose.applyToPoint({3,0,1}), {0,0,1}) < 1e-9, "allineamento assi");
    auto coaxial = mate;
    require(solveAssembly(coaxial,0,2,{},bodies,pose,&error,freedom)
            && freedom.translations == 1 && freedom.rotations == 1, "GDL coassiale");
    mate.kind = MateKind::Screw;
    mate.offset = 0; mate.angle = 810; mate.lead = -2;
    solve();
    require(distance(pose.applyToPoint({4,0,1}), {0,1,-3.5}) < 1e-9, "vite sinistra multigiro");
    pull.driverDegrees = 360;
    require(solveAssembly(mate,0,2,{},bodies,pose,&error,freedom,&pull)
            && freedom.translations == 0 && freedom.rotations == 0
            && distance(pose.applyToPoint({4,0,1}),{0,1,-5.5}) < 1e-8, "trascinamento guidato vite");
    mate.lead = 0;
    solve(false);
}

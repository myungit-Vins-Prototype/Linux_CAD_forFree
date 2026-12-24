#include <BRepAdaptor_Curve.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <STEPControl_Reader.hxx>
#include <TopExp_Explorer.hxx>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_boolean.h"
#include "fk_curve_ops.h"
#include "fk_exchange.h"
#include "fk_helix.h"
#include "fk_loft.h"
#include "fk_mass.h"
#include "fk_pcurve.h"
#include "fk_nurbs.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_step.h"
#include "fk_transform.h"
#include "fk_sweep.h"
#include "fk_tessellate.h"
#include "fk_test_path.h"
#include "fk_test_profiles.h"

using namespace fktest;

namespace {

// I body di prova: primitive (facce periodiche senza cucitura, sfera intera),
// booleana, raccordi, sweep lungo un'elica, loft liscio (B-spline).
std::vector<std::pair<std::string, Body>> sampleBodies() {
    std::vector<std::pair<std::string, Body>> bodies;
    const Frame3 base(Vec3(0, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0));
    const Body box = makeBox(base, 4.0, 3.0, 2.0);
    bodies.push_back({"box", box});
    const Body inner = makeBox(Frame3(Vec3(1, 1, 0.5), Vec3(0, 0, 1), Vec3(1, 0, 0)), 1.0, 1.0, 1.0);
    bodies.push_back({"cavita", booleanOperation(box, inner, BooleanOperation::Subtract)});
    bodies.push_back({"cilindro", makeCylinder(Frame3(Vec3(6, 0, 0), normalized(Vec3(0, 1, 1)), Vec3(1, 0, 0)), 1.0, 3.0)});
    bodies.push_back({"sfera", makeSphere(Frame3(Vec3(0, 6, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 1.5)});
    bodies.push_back({"toro", makeTorus(Frame3(Vec3(8, 6, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 2.0, 0.5)});
    bodies.push_back({"cono", makeCone(base, 2.0, 0.5, 3.0)});
    const Body hole = makeCylinder(Frame3(Vec3(2, 1.5, -1), Vec3(0, 0, 1), Vec3(1, 0, 0)), 0.8, 4.0);
    const Body cut = booleanOperation(box, hole, BooleanOperation::Subtract);
    bodies.push_back({"forato", cut});
    std::vector<EdgeId> top;
    for (EdgeId e : cut.edges()) {
        const Edge &edge = cut.edge(e);
        if (std::fabs(edge.curve->point(edge.range.lo).z() - 2.0) < 1e-9 && std::fabs(edge.curve->point(edge.range.hi).z() - 2.0) < 1e-9) top.push_back(e);
    }
    bodies.push_back({"raccordato", blendEdges(cut, top, 0.3, false)});
    HelixSpec spec;
    spec.frame = base;
    spec.radius = 3.0;
    spec.pitch = 2.0;
    spec.turns = 1.5;
    const auto helix = std::make_shared<HelixCurve>(spec);
    ProfileRegion circle;
    circle.outer.segments = {arcSegment(Vec2(0, 0), 0.4, 0.0, kTwoPi)};
    const Vec3 start = helix->point(0.0), tangent = normalized(helix->derivative(0.0));
    bodies.push_back({"molla", sweepRegions(Frame3(start, tangent, Vec3(0, 0, 1)), {circle}, {{helix, helix->domain()}})});
    LoftSection a, b;
    a.frame = base;
    a.loop.segments = {arcSegment(Vec2(0, 0), 2.0, 0.0, kTwoPi)};
    b.frame = Frame3(Vec3(0, 0, 3), Vec3(0, 0, 1), Vec3(1, 0, 0));
    b.loop.segments = {lineSegment(Vec2(1, 0), Vec2(1, 1)), lineSegment(Vec2(1, 1), Vec2(-1, 1)), lineSegment(Vec2(-1, 1), Vec2(-1, -1)),
                       lineSegment(Vec2(-1, -1), Vec2(1, -1)), lineSegment(Vec2(1, -1), Vec2(1, 0))};
    bodies.push_back({"loft", loftSolid({a, b}, false)});
    return bodies;
}

TopoDS_Shape readWithOcct(const std::string &content) {
    const std::string path = fktest::temporaryPath("forgekernel_step_test.step");
    {
        std::ofstream file(path, std::ios::binary);
        file << content;
    }
    STEPControl_Reader reader;
    FK_CHECK(reader.ReadFile(path.c_str()) == IFSelect_RetDone);
    reader.TransferRoots();
    std::remove(path.c_str());
    return reader.OneShape();
}

}

FK_TEST(StepWriteReadByOcct) {
    // Ogni body scritto da solo e riletto da OCCT: forma valida, volume uguale.
    for (const auto &[name, body] : sampleBodies()) {
        for (StepSchema schema : {StepSchema::AP214, StepSchema::AP242, StepSchema::AP203}) {
            ExchangeBody exchange;
            exchange.name = name;
            exchange.body = body;
            exchange.hasColor = true;
            exchange.color[0] = 0.2, exchange.color[1] = 0.5, exchange.color[2] = 0.9;
            StepWriteOptions options;
            options.schema = schema;
            const std::string content = writeStep({exchange}, options);
            const TopoDS_Shape shape = readWithOcct(content);
            FK_CHECK(!shape.IsNull());
            if (shape.IsNull()) continue;
            int solids = 0;
            for (TopExp_Explorer s(shape, TopAbs_SOLID); s.More(); s.Next()) ++solids;
            FK_CHECK(solids == 1);
            if (!BRepCheck_Analyzer(shape).IsValid()) reportFailure(__FILE__, __LINE__, name + ": forma OCCT non valida");
            GProp_GProps props;
            BRepGProp::VolumeProperties(shape, props, 1e-9);
            const double ours = massProperties(body, 1e-9).volume;
            if (std::fabs(props.Mass() - ours) > 1e-5 * ours)
                reportFailure(__FILE__, __LINE__, name + ": volume OCCT " + std::to_string(props.Mass()) + " invece di " + std::to_string(ours));
        }
    }
}

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRepPrimAPI_MakeTorus.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Interface_Static.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <STEPControl_Writer.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopoDS.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Circ.hxx>

namespace {

std::string writeWithOcct(const TopoDS_Shape &shape, const char *unit = "MM") {
    const std::string path = fktest::temporaryPath("forgekernel_step_occt.step");
    Interface_Static::SetCVal("write.step.unit", unit);
    STEPControl_Writer writer;
    writer.Transfer(shape, STEPControl_AsIs);
    writer.Write(path.c_str());
    Interface_Static::SetCVal("write.step.unit", "MM");
    std::ifstream file(path, std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::remove(path.c_str());
    return content;
}

double occtVolume(const TopoDS_Shape &shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props, 1e-10);
    return props.Mass();
}

double readVolume(const std::string &content, int expectedBodies = 1) {
    const StepReadResult read = readStep(content);
    for (const std::string &n : read.notes)
        if (n.find("non ricostruito") != std::string::npos) reportFailure(__FILE__, __LINE__, n);
    FK_CHECK(int(read.bodies.size()) == expectedBodies);
    double volume = 0.0;
    for (const ExchangeBody &b : read.bodies) {
        for (const CheckIssue &issue : checkBody(b.body)) reportFailure(__FILE__, __LINE__, describe(issue.code) + ": " + issue.message);
        volume += massProperties(b.body, 1e-9).volume;
    }
    return volume;
}

TopoDS_Face splineFace() {
    Handle(TColgp_HArray1OfPnt) points = new TColgp_HArray1OfPnt(1, 5);
    const double xy[5][2] = {{0, 0}, {1, 0.4}, {2, -0.3}, {3, 0.5}, {4, 0}};
    for (int i = 0; i < 5; ++i) points->SetValue(i + 1, gp_Pnt(xy[i][0], xy[i][1] + 1.0, 0.0));
    GeomAPI_Interpolate interpolate(points, false, 1e-9);
    interpolate.Perform();
    const TopoDS_Edge spline = BRepBuilderAPI_MakeEdge(interpolate.Curve()).Edge();
    return BRepBuilderAPI_MakeFace(BRepBuilderAPI_MakeWire(spline, BRepBuilderAPI_MakeEdge(gp_Pnt(4, 1, 0), gp_Pnt(4, 3, 0)).Edge(),
                                                           BRepBuilderAPI_MakeEdge(gp_Pnt(4, 3, 0), gp_Pnt(0, 3, 0)).Edge(),
                                                           BRepBuilderAPI_MakeEdge(gp_Pnt(0, 3, 0), gp_Pnt(0, 1, 0)).Edge())
                                       .Wire())
        .Face();
}

}

FK_TEST(StepRoundTrip) {
    // Scritti e riletti dal kernel: stessi volumi (la geometria e' la stessa, a parte le curve approssimate delle eliche).
    std::vector<ExchangeBody> bodies;
    for (const auto &[name, body] : sampleBodies()) {
        ExchangeBody e;
        e.name = name;
        e.body = body;
        bodies.push_back(e);
    }
    const std::string content = writeStep(bodies);
    const StepReadResult read = readStep(content);
    const StepReadResult serial = readStep(content, {1});
    FK_CHECK(read.notes == serial.notes && read.bodies.size() == serial.bodies.size());
    for (std::size_t i = 0; i < std::min(read.bodies.size(), serial.bodies.size()); ++i)
        FK_CHECK(writeBodyBinary(read.bodies[i].body) == writeBodyBinary(serial.bodies[i].body));
    FK_CHECK(read.bodies.size() == bodies.size());
    for (std::size_t k = 0; k < read.bodies.size() && k < bodies.size(); ++k) {
        FK_CHECK(read.bodies[k].name == bodies[k].name);
        for (const CheckIssue &issue : checkBody(read.bodies[k].body)) reportFailure(__FILE__, __LINE__, bodies[k].name + ": " + describe(issue.code) + ": " + issue.message);
        const double v0 = massProperties(bodies[k].body, 1e-9).volume, v1 = massProperties(read.bodies[k].body, 1e-9).volume;
        if (std::fabs(v0 - v1) > 1e-8 * v0) reportFailure(__FILE__, __LINE__, bodies[k].name + ": " + std::to_string(v1) + " invece di " + std::to_string(v0));
    }
}

FK_TEST(StepReadOcctFiles) {
    // STEP scritti da OCCT (con le cuciture e i bordi degeneri che OCCT mette): i volumi.
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(-2, -2, 0), 4.0, 4.0, 2.0).Shape();
    const TopoDS_Shape cut = BRepAlgoAPI_Cut(box, BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0.5, 0, -1), gp_Dir(0, 0, 1)), 1.0, 4.0).Shape()).Shape();
    FK_CHECK_NEAR(readVolume(writeWithOcct(cut)), 32.0 - 2.0 * kPi, 1e-9 * 32.0);
    FK_CHECK_NEAR(readVolume(writeWithOcct(BRepPrimAPI_MakeSphere(gp_Pnt(1, 2, 3), 1.5).Shape())), 4.0 / 3.0 * kPi * 3.375, 1e-9);
    FK_CHECK_NEAR(readVolume(writeWithOcct(BRepPrimAPI_MakeTorus(gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 1, 0)), 3.0, 1.0).Shape())), 6.0 * kPi * kPi, 1e-9);
    BRepFilletAPI_MakeFillet fillet(cut);
    for (TopExp_Explorer e(cut, TopAbs_EDGE); e.More(); e.Next()) {
        BRepAdaptor_Curve curve(TopoDS::Edge(e.Current()));
        if (curve.GetType() == GeomAbs_Line && std::fabs(curve.Line().Direction().Z()) > 0.99) fillet.Add(0.3, TopoDS::Edge(e.Current()));
    }
    fillet.Build();
    FK_CHECK_NEAR(readVolume(writeWithOcct(fillet.Shape())), occtVolume(fillet.Shape()), 1e-6 * 32.0);
    const TopoDS_Face face = splineFace();
    const TopoDS_Shape revolved = BRepPrimAPI_MakeRevol(face, gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0))).Shape();
    FK_CHECK_NEAR(readVolume(writeWithOcct(revolved)), occtVolume(revolved), 1e-6 * occtVolume(revolved));
    GProp_GProps area;
    BRepGProp::SurfaceProperties(face, area, 1e-13);
    FK_CHECK_NEAR(readVolume(writeWithOcct(BRepPrimAPI_MakePrism(face, gp_Vec(0, 0, 2.5)).Shape())), area.Mass() * 2.5, 1e-9 * area.Mass());
    BRepOffsetAPI_ThruSections loft(true, false, 1e-7);
    const double radii[3] = {2.0, 1.0, 2.0};
    for (int i = 0; i < 3; ++i)
        loft.AddWire(BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(gp_Pnt(0, 0, 2.0 * i), gp_Dir(0, 0, 1)), radii[i])).Edge()).Wire());
    loft.Build();
    FK_CHECK_NEAR(readVolume(writeWithOcct(loft.Shape())), occtVolume(loft.Shape()), 1e-6 * occtVolume(loft.Shape()));
    // In pollici: il box di 1" x 2" x 3" diventa di 25.4 x 50.8 x 76.2 mm.
    const TopoDS_Shape inches = BRepPrimAPI_MakeBox(25.4, 50.8, 76.2).Shape();
    FK_CHECK_NEAR(readVolume(writeWithOcct(inches, "INCH")), 25.4 * 50.8 * 76.2, 1e-9 * 25.4 * 50.8 * 76.2);
}

FK_TEST(StepReadAssembly) {
    // Assieme XCAF con tre istanze posizionate dello stesso cilindro e un box.
    const Handle(XCAFApp_Application) application = XCAFApp_Application::GetApplication();
    Handle(TDocStd_Document) document;
    application->NewDocument(TCollection_ExtendedString("MDTV-XCAF"), document);
    const Handle(XCAFDoc_ShapeTool) tool = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const TDF_Label assembly = tool->NewShape();
    TDataStd_Name::Set(assembly, "gruppo");
    const TDF_Label pin = tool->AddShape(BRepPrimAPI_MakeCylinder(0.5, 2.0).Shape(), false);
    TDataStd_Name::Set(pin, "perno");
    const TDF_Label block = tool->AddShape(BRepPrimAPI_MakeBox(3.0, 2.0, 1.0).Shape(), false);
    TDataStd_Name::Set(block, "blocco");
    gp_Trsf a, b, c;
    a.SetTranslation(gp_Vec(10, 0, 0));
    b.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0)), kHalfPi);
    b.SetTranslationPart(gp_Vec(0, 7, 0));
    c.SetTranslation(gp_Vec(0, -7, 0));
    tool->AddComponent(assembly, pin, TopLoc_Location(a));
    tool->AddComponent(assembly, pin, TopLoc_Location(b));
    tool->AddComponent(assembly, pin, TopLoc_Location(c));
    tool->AddComponent(assembly, block, TopLoc_Location());
    tool->UpdateAssemblies();
    const std::string path = fktest::temporaryPath("forgekernel_step_assembly.step");
    STEPCAFControl_Writer writer;
    writer.Transfer(document, STEPControl_AsIs);
    writer.Write(path.c_str());
    application->Close(document);
    std::ifstream file(path, std::ios::binary);
    const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::remove(path.c_str());
    const StepReadResult read = readStep(content);
    const StepReadResult serial = readStep(content, {1});
    FK_CHECK(read.notes == serial.notes && read.bodies.size() == serial.bodies.size());
    for (std::size_t i = 0; i < std::min(read.bodies.size(), serial.bodies.size()); ++i)
        FK_CHECK(writeBodyBinary(read.bodies[i].body) == writeBodyBinary(serial.bodies[i].body));
    FK_CHECK(read.bodies.size() == 4);
    int pins = 0;
    for (const ExchangeBody &body : read.bodies) {
        const MassProperties m = massProperties(body.body, 1e-10);
        if (body.name.find("perno") == 0) {
            ++pins;
            FK_CHECK_NEAR(m.volume, kPi * 0.25 * 2.0, 1e-10);
            // Le tre istanze: traslazioni e una rotazione attorno a X.
            const bool first = distance(m.centroid, Vec3(10, 0, 1)) < 1e-9, second = distance(m.centroid, Vec3(0, 6, 0)) < 1e-9;
            FK_CHECK(first || second || distance(m.centroid, Vec3(0, -7, 1)) < 1e-9);
        } else {
            FK_CHECK(body.name == "blocco");
            FK_CHECK_NEAR(m.volume, 6.0, 1e-10);
        }
    }
    FK_CHECK(pins == 3);
}

#include <GCPnts_AbscissaPoint.hxx>
#include <TopoDS.hxx>

#include "fk_curve_algo.h"

FK_TEST(StepCurveByOcct) {
    // Un'elica (curva senza forma STEP) e un arco di cerchio: OCCT li rilegge
    // come edge con la stessa lunghezza e gli stessi estremi.
    HelixSpec spec;
    spec.frame = Frame3(Vec3(1, 2, 3), normalized(Vec3(0, 1, 1)), Vec3(1, 0, 0));
    spec.radius = 2.0, spec.pitch = 0.7, spec.turns = 3.5, spec.taper = 0.1;
    const CurvePtr<3> helix = std::make_shared<HelixCurve>(spec);
    const CurvePtr<3> circle = std::make_shared<Circle<3>>(makeCircle(Frame3(Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(1, 0, 0)), 1.5));
    const std::vector<std::pair<CurvePtr<3>, Interval>> curves = {{helix, helix->domain()}, {circle, {0.3, 2.5}}};
    for (const auto &[curve, range] : curves) {
        ExchangeBody exchange;
        exchange.name = "curva";
        exchange.curve = curve;
        exchange.curveRange = range;
        const TopoDS_Shape shape = readWithOcct(writeStep({exchange}));
        FK_CHECK(!shape.IsNull());
        if (shape.IsNull()) continue;
        double length = 0.0;
        int edges = 0;
        for (TopExp_Explorer e(shape, TopAbs_EDGE); e.More(); e.Next(), ++edges)
            length += GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(TopoDS::Edge(e.Current())), 1e-10);
        FK_CHECK(edges == 1);
        const double expected = arcLength(*curve, range);
        FK_CHECK_NEAR(length, expected, 1e-7 * expected);
    }
}

#include <clocale>

#include "fk_exchange.h"

FK_TEST(StepNumbersIgnoreLocale) {
    // Con un locale a virgola decimale (quello di un'applicazione Qt in
    // italiano) i numeri si scrivono e si leggono ancora con il punto.
    const std::string saved = std::setlocale(LC_NUMERIC, nullptr);
    const bool comma = std::setlocale(LC_NUMERIC, "it_IT.UTF-8") || std::setlocale(LC_NUMERIC, "de_DE.UTF-8");
    for (double x : {1.5, -2.0, 1e-7, 123456789.125, 0.1, 6.02214076e23, -3.0e-300,
                     std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::max()}) {
        const std::string s = detail::formatReal(x);
        FK_CHECK(s.find(',') == std::string::npos && s.find('.') != std::string::npos);
        double back = 0.0;
        FK_CHECK(detail::parseReal(s.data(), s.data() + s.size(), back) == s.size());
        FK_CHECK(back == x);
    }
    const Body box = makeBox(Frame3(Vec3(0.5, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 1.25, 2.5, 0.75);
    ExchangeBody exchange;
    exchange.name = "box";
    exchange.body = box;
    const StepReadResult read = readStep(writeStep({exchange}));
    std::setlocale(LC_NUMERIC, saved.c_str());
    (void)comma;  // senza locale a virgola il test verifica solo il formato
    FK_CHECK(read.bodies.size() == 1);
    if (!read.bodies.empty()) FK_CHECK_NEAR(massProperties(read.bodies.front().body, 1e-10).volume, 1.25 * 2.5 * 0.75, 1e-12);
}

FK_TEST(StepNumbersRespectBufferAndRange) {
    const char bounded[] = {'+', '.', '5', '9'};
    double value = 42;
    FK_CHECK(detail::parseReal(bounded, bounded + 3, value) == 3);
    FK_CHECK(value == 0.5);
    for (const std::string text : {"", "+", "-", ".", " 1", "1e9999", "1e-9999"}) {
        value = 42;
        FK_CHECK(detail::parseReal(text.data(), text.data() + text.size(), value) == 0);
        FK_CHECK(value == 42);
    }
    for (const std::string text : {"1.E+,", "1.5,", "1.5;"}) {
        value = 42;
        const std::size_t used = detail::parseReal(text.data(), text.data() + text.size(), value);
        FK_CHECK(used == (text[1] == '.' && text[2] == 'E' ? 2 : 3));
        FK_CHECK(value == (text[2] == 'E' ? 1.0 : 1.5));
    }
}

#include <BRepGProp.hxx>

FK_TEST(StepReadSolidWorksFile) {
    // File reale di SolidWorks 2023 (AP214, 267 facce con B-spline) con edge
    // lontani dalle facce fino a 9e-4: si legge se c'e' nella radice del progetto.
    const std::string path = std::string(FORGECAD_SOURCE_DIR) + "/D260297-REV00.STEP";
    std::ifstream file(path, std::ios::binary);
    if (!file) return;
    const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const StepReadResult read = readStep(content);
    FK_CHECK(read.bodies.size() == 1);
    if (read.bodies.empty()) return;
    const Body &body = read.bodies.front().body;
    FK_CHECK(checkBody(body).empty());
    FK_CHECK(!body.isSheet());
    const TopoDS_Shape shape = readWithOcct(content);
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props, 1e-9);
    FK_CHECK_NEAR(massProperties(body, 1e-9).volume, props.Mass(), 1e-6 * props.Mass());
}

FK_TEST(ExchangeClosedSplineSeamClosesFaceDomain) {
    // Mezzo cilindro delimitato da due semicerchi e due generatrici. La
    // generatrice sul seam puo' essere proiettata a u=0, mentre gli archi
    // terminano a u=2*pi: il loop deve usare quest'ultimo ramo.
    detail::RawModel model;
    model.points = {Vec3(-3, 0, 0), Vec3(3, 0, 0), Vec3(3, 0, 2), Vec3(-3, 0, 2)};
    const auto bottom = std::make_shared<Circle<3>>(Vec3(), Vec3(1, 0, 0), Vec3(0, 1, 0), 3.0);
    const auto top = std::make_shared<Circle<3>>(Vec3(0, 0, 2), Vec3(1, 0, 0), Vec3(0, 1, 0), 3.0);
    model.edges = {{0, 1, bottom, true, {kPi, kTwoPi}},
                   {1, 2, std::make_shared<Line<3>>(Vec3(3, 0, 0), Vec3(0, 0, 1)), true, {0, 2}},
                   {3, 2, top, true, {kPi, kTwoPi}},
                   {0, 3, std::make_shared<Line<3>>(Vec3(-3, 0, 0), Vec3(0, 0, 1)), true, {0, 2}}};
    detail::RawFace face;
    face.surface = std::make_shared<BSplineSurface>(
        toBSplineSurface(CylindricalSurface(Frame3(), 3.0), {0, kTwoPi}, {0, 2}));
    face.loops = {{{0, true}, {1, true}, {2, false}, {3, false}}};
    model.faces.push_back(face);
    const Body body = detail::assembleBody(model, false);
    FK_CHECK(checkBody(body).empty());
    FK_CHECK_NEAR(faceArea(body, body.faces().front(), 1e-9), 6.0 * kPi, 1e-6);
    const auto fins = body.loopFins(body.face(body.faces().front()).loops.front());
    for (std::size_t i = 0; i < fins.size(); ++i) {
        const Fin &a = body.fin(fins[i]), &b = body.fin(fins[(i + 1) % fins.size()]);
        const Edge &ea = body.edge(a.edge), &eb = body.edge(b.edge);
        FK_CHECK_NEAR(distance(a.pcurve->point(a.sense ? ea.range.hi : ea.range.lo),
                               b.pcurve->point(b.sense ? eb.range.lo : eb.range.hi)), 0.0, 1e-6);
    }
}

FK_TEST(StepReadD250227SolidWorksFile) {
    const std::string path = std::string(FORGECAD_SOURCE_DIR) + "/File_Esempio/D250227-REV00.step";
    std::ifstream file(path, std::ios::binary);
    if (!file) return;  // file reale facoltativo; caso sintetico sempre eseguito
    const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto read = readStep(content);
    for (const auto &note : read.notes)
        if (note.find("non ricostruito") != std::string::npos) fktest::reportFailure(__FILE__, __LINE__, note);
    FK_CHECK(read.bodies.size() == 1);
    if (read.bodies.empty()) return;
    const Body &body = read.bodies.front().body;
    FK_CHECK(!body.isSheet());
    FK_CHECK(body.faces().size() == 33);
    FK_CHECK(body.edges().size() == 80);
    FK_CHECK(checkBody(body).empty());
    const auto mesh = tessellate(body, {});
    FK_CHECK(mesh.failedFaces == 0);
    FK_CHECK(mesh.faces.size() == body.faces().size());
    for (const auto &face : mesh.faces) FK_CHECK(!face.triangles.empty());
    const TopoDS_Shape reference = readWithOcct(content);
    FK_CHECK(BRepCheck_Analyzer(reference).IsValid());
    GProp_GProps props;
    BRepGProp::VolumeProperties(reference, props, 1e-9);
    FK_CHECK_NEAR(massProperties(body, 1e-9).volume, props.Mass(), 1e-4 * props.Mass());
    double meshVolume = 0.0;
    for (const auto &face : mesh.faces)
        for (const auto &triangle : face.triangles)
            meshVolume += dot(face.points[std::size_t(triangle[0])],
                              cross(face.points[std::size_t(triangle[1])], face.points[std::size_t(triangle[2])])) / 6.0;
    FK_CHECK_NEAR(meshVolume, props.Mass(), 1e-3 * props.Mass());
    const auto restored = readStep(writeStep(read.bodies));
    FK_CHECK(restored.bodies.size() == 1);
    if (!restored.bodies.empty()) FK_CHECK(checkBody(restored.bodies.front().body).empty());
}

FK_TEST(StepReadD260320SolidWorksAssembly) {
    const std::string path = std::string(FORGECAD_SOURCE_DIR) + "/File_Esempio/D260320.STEP";
    std::ifstream file(path, std::ios::binary);
    if (!file) return;  // fixture reale facoltativa
    const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto read = readStep(content);
    for (const auto &note : read.notes)
        if (note.find("non ricostruito") != std::string::npos) fktest::reportFailure(__FILE__, __LINE__, note);
    FK_CHECK(read.bodies.size() == 6);
    std::size_t faces = 0;
    int solids = 0;
    double meshVolume = 0.0;
    TessellationOptions meshOptions;
    meshOptions.deflection = 0.001;
    meshOptions.angle = 0.05;
    for (const auto &part : read.bodies) {
        const Body &body = part.body;
        faces += body.faces().size();
        if (!body.isSheet()) ++solids;
        FK_CHECK(checkBody(body).empty());
        const auto mesh = tessellate(body, meshOptions);
        FK_CHECK(mesh.failedFaces == 0);
        FK_CHECK(mesh.faces.size() == body.faces().size());
        for (const auto &face : mesh.faces) FK_CHECK(!face.triangles.empty());
        if (!body.isSheet())
            for (const auto &face : mesh.faces)
                for (const auto &triangle : face.triangles)
                    meshVolume += dot(face.points[std::size_t(triangle[0])],
                        cross(face.points[std::size_t(triangle[1])], face.points[std::size_t(triangle[2])])) / 6.0;
    }
    FK_CHECK(faces == 290);
    FK_CHECK(solids == 5);
    const TopoDS_Shape reference = readWithOcct(content);
    double referenceVolume = 0.0;
    int referenceSolids = 0;
    for (TopExp_Explorer ex(reference, TopAbs_SOLID); ex.More(); ex.Next()) {
        GProp_GProps props;
        BRepGProp::VolumeProperties(ex.Current(), props, 1e-9);
        referenceVolume += props.Mass();
        ++referenceSolids;
    }
    FK_CHECK(referenceSolids == solids);
    FK_CHECK_NEAR(meshVolume, referenceVolume, 1e-3 * referenceVolume);
    const auto restored = readStep(writeStep(read.bodies));
    FK_CHECK(restored.bodies.size() == read.bodies.size());
    for (const auto &part : restored.bodies) FK_CHECK(checkBody(part.body).empty());
}

FK_TEST(StepReadSignedMajorTorus) {
    const Frame3 frame(Vec3(3, -2, 7), normalized(Vec3(1, 2, 3)), Vec3(1, 0, 0));
    ExchangeBody source;
    source.body = makeTorus(frame, 10.5, 1.0);
    const std::string original = writeStep({source});
    for (const std::string type : {"TOROIDAL_SURFACE", "DEGENERATE_TOROIDAL_SURFACE"}) {
        std::string content = original;
        const auto start = content.find("TOROIDAL_SURFACE(");
        FK_CHECK(start != std::string::npos);
        if (start == std::string::npos) return;
        const auto placementEnd = content.find(',', content.find(',', start) + 1);
        const auto end = content.find(')', placementEnd);
        content.replace(placementEnd + 1, end - placementEnd - 1,
                        type == "TOROIDAL_SURFACE" ? "-10.5,13." : "-10.5,13.,.T.");
        content.replace(start, std::string("TOROIDAL_SURFACE").size(), type);
        const auto read = readStep(content);
        FK_CHECK(read.bodies.size() == 1);
        if (read.bodies.empty()) continue;
        const Body &body = read.bodies.front().body;
        FK_CHECK(checkBody(body).empty());
        FK_CHECK(body.faces().size() == 1);
        const Surface &surface = *body.face(body.faces().front()).surface;
        FK_CHECK(surface.type() == SurfaceType::Revolution);
        for (double u : {0.0, 0.7, 2.1, 5.8}) {
            for (double v : {0.0, 0.3, 1.4, 3.2, 5.7}) {
                const Vec3 radial = std::cos(u) * frame.xDir() + std::sin(u) * frame.yDir();
                const Vec3 tangent = -std::sin(u) * frame.xDir() + std::cos(u) * frame.yDir();
                const double rho = -10.5 + 13.0 * std::cos(v);
                const Vec3 expected = frame.origin() + rho * radial + 13.0 * std::sin(v) * frame.zDir();
                FK_CHECK_NEAR(distance(surface.point(u, v), expected), 0.0, 1e-10);
                const Vec3 normal = normalized(cross(rho * tangent,
                    -13.0 * std::sin(v) * radial + 13.0 * std::cos(v) * frame.zDir()));
                FK_CHECK_NEAR(distance(surface.normal(u, v), normal), 0.0, 1e-10);
            }
        }
    }
}

FK_TEST(StepReadAP0730SolidWorksFile) {
    const std::string path = std::string(FORGECAD_SOURCE_DIR) + "/File_Esempio/AP0730-REV00.STEP";
    std::ifstream file(path, std::ios::binary);
    if (!file) return;  // fixture reale facoltativa, test sintetico sempre eseguito
    const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto read = readStep(content);
    FK_CHECK(read.bodies.size() == 1);
    if (read.bodies.empty()) return;
    const Body &body = read.bodies.front().body;
    FK_CHECK(!body.isSheet());
    FK_CHECK(checkBody(body).empty());
    int revolutions = 0;
    for (FaceId id : body.faces())
        if (body.face(id).surface->type() == SurfaceType::Revolution) ++revolutions;
    FK_CHECK(revolutions == 2);
    const auto mesh = tessellate(body, {});
    // Tutte le facce si triangolano, anche quelle sottili tra un segmento e
    // un arco con freccia sotto la deflessione. L'area dei triangoli non
    // supera quella esatta: sul toro della faccia 249 un campione quasi
    // doppio (salto di 6e-12 tra le SP-curve) dava una "membrana" piatta
    // percorsa nei due versi, sei volte l'area della faccia.
    FK_CHECK(mesh.failedFaces == 0);
    FK_CHECK(mesh.faces.size() == body.faces().size());
    for (FaceId id : body.faces()) {
        const auto found = std::find_if(mesh.faces.begin(), mesh.faces.end(),
            [id](const FaceMesh &face) { return face.face == id; });
        FK_CHECK(found != mesh.faces.end());
        if (found == mesh.faces.end()) continue;
        FK_CHECK(!found->triangles.empty());
        double area = 0.0;
        for (const auto &t : found->triangles)
            area += 0.5 * norm(cross(found->points[std::size_t(t[1])] - found->points[std::size_t(t[0])],
                                     found->points[std::size_t(t[2])] - found->points[std::size_t(t[0])]));
        FK_CHECK(area <= 1.05 * faceArea(body, id, 1e-9));
    }
    const Body restored = readBodyBinary(writeBodyBinary(body));
    FK_CHECK(restored.faces().size() == body.faces().size());
    FK_CHECK(checkBody(restored).empty());
}

namespace {

// Sostituisce il testo dopo "=" dell'entita' `id` (con o senza spazi attorno a "=").
std::string replaceEntity(std::string text, int id, const std::string &body) {
    const std::string head = "\n#" + std::to_string(id);
    for (std::size_t at = text.find(head); at != std::string::npos; at = text.find(head, at + 1)) {
        std::size_t equal = at + head.size();
        while (text[equal] == ' ') ++equal;
        if (text[equal] != '=') continue;
        const std::size_t end = text.find(';', equal);
        return text.replace(equal + 1, end - equal - 1, body);
    }
    return text;
}

// Numero dell'entita' e testo dopo "=" delle righe che cominciano con `name`.
std::vector<std::pair<int, std::string>> entities(const std::string &text, const std::string &name) {
    std::vector<std::pair<int, std::string>> found;
    std::size_t at = 0;
    while ((at = text.find("\n#", at)) != std::string::npos) {
        const std::size_t equal = text.find('=', at), end = text.find(';', at);
        std::size_t start = equal + 1;
        while (text[start] == ' ') ++start;
        if (text.compare(start, name.size(), name) == 0)
            found.push_back({std::stoi(text.substr(at + 2, equal - at - 2)), text.substr(start, end - start)});
        at = end;
    }
    return found;
}

std::vector<int> references(const std::string &entity) {
    std::vector<int> ids;
    for (std::size_t at = entity.find('#'); at != std::string::npos; at = entity.find('#', at + 1)) ids.push_back(std::stoi(entity.substr(at + 1)));
    return ids;
}

}

// Sfera con l'asse quasi nel piano di un suo cerchio massimo (come negli STEP
// di SolidWorks, dove l'asse e' arbitrario): il cerchio passa a 0.006 R dai
// poli e la sua SP-curve non si approssima; la lettura cambia l'asse della
// sfera (la geometria e' la stessa) e il corpo si legge.
FK_TEST(StepReadSphereEdgeNearPole) {
    const double radius = 3.0;
    ProfileRegion quarter = buildProfile({lineSegment(Vec2(0, 0), Vec2(radius, 0)), arcSegment(Vec2(0, 0), radius, 0.0, kHalfPi),
                                          lineSegment(Vec2(0, radius), Vec2(0, 0))}, 1e-9).regions.front();
    const Body hemisphere = makeRevolution(Frame3(Vec3(1, 2, 3), Vec3(0, 0, 1), Vec3(1, 0, 0)), quarter);
    ExchangeBody exchange;
    exchange.name = "semisfera";
    exchange.body = hemisphere;
    std::string text = writeStep({exchange});
    const auto spheres = entities(text, "SPHERICAL_SURFACE");
    FK_CHECK(spheres.size() == 1);
    if (spheres.empty()) return;
    const int placement = references(spheres.front().second).front();
    std::string axis2;
    for (const auto &entity : entities(text, "AXIS2_PLACEMENT_3D"))
        if (entity.first == placement) axis2 = entity.second;
    const std::vector<int> parts = references(axis2);
    FK_CHECK(parts.size() == 3);
    if (parts.size() != 3) return;
    // Asse quasi orizzontale: il cerchio dell'equatore (piano z = 3) passa vicino ai poli.
    const double tilt = 0.006;
    text = replaceEntity(text, parts[1], "DIRECTION ( 'NONE', ( " + std::to_string(std::cos(tilt)) + ", 0.0, " + std::to_string(std::sin(tilt)) + " ) )");
    text = replaceEntity(text, parts[2], "DIRECTION ( 'NONE', ( " + std::to_string(-std::sin(tilt)) + ", 0.0, " + std::to_string(std::cos(tilt)) + " ) )");
    const auto read = readStep(text);
    FK_CHECK(read.bodies.size() == 1);
    if (read.bodies.empty()) return;
    const Body &body = read.bodies.front().body;
    FK_CHECK(checkBody(body).empty());
    const double exact = 2.0 / 3.0 * kPi * radius * radius * radius;
    FK_CHECK_NEAR(massProperties(body).volume, exact, 1e-8 * exact);
    FK_CHECK(tessellate(body, {}).failedFaces == 0);
}

// Faccia con same_sense sbagliato nel file: il verso viene dai loop (la
// topologia e' coerente con le facce vicine) e il volume resta giusto.
FK_TEST(StepReadRepairsFaceSense) {
    const Body box = makeBox(Frame3(Vec3(1, 2, 3), Vec3(0, 0, 1), Vec3(1, 0, 0)), 2.0, 3.0, 4.0);
    ExchangeBody exchange;
    exchange.name = "blocco";
    exchange.body = box;
    std::string text = writeStep({exchange});
    const auto faces = entities(text, "ADVANCED_FACE");
    FK_CHECK(faces.size() == 6);
    if (faces.empty()) return;
    std::string face = faces.front().second;
    const std::size_t flag = face.rfind(face.find(".T.") != std::string::npos ? ".T." : ".F.");
    face.replace(flag, 3, face.compare(flag, 3, ".T.") == 0 ? ".F." : ".T.");
    text = replaceEntity(text, faces.front().first, face);
    const auto read = readStep(text);
    FK_CHECK(read.bodies.size() == 1);
    if (read.bodies.empty()) return;
    const Body &body = read.bodies.front().body;
    FK_CHECK(checkBody(body).empty());
    FK_CHECK_NEAR(massProperties(body).volume, 24.0, 1e-10);
    FK_CHECK_NEAR(massProperties(body).area, 52.0, 1e-10);
    bool noted = false;
    for (const std::string &note : read.notes) noted = noted || note.find("same_sense") != std::string::npos;
    FK_CHECK(noted);
}

// L407-P3.STEP (SolidWorks): cerchio massimo vicino al polo di una sfera e due
// raccordi B-spline con same_sense opposto ai loop.
FK_TEST(StepReadL407SolidWorksFile) {
    const std::string path = std::string(FORGECAD_SOURCE_DIR) + "/File_Esempio/L407-P3.STEP";
    std::ifstream file(path, std::ios::binary);
    if (!file) return;  // fixture reale facoltativa
    const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto read = readStep(content);
    FK_CHECK(read.bodies.size() == 1);
    if (read.bodies.empty()) return;
    const Body &body = read.bodies.front().body;
    FK_CHECK(!body.isSheet());
    FK_CHECK(checkBody(body).empty());
    for (FaceId id : body.faces()) FK_CHECK(faceArea(body, id, 1e-9) > 0.0);
    const MassProperties mass = massProperties(body);
    // Riferimenti: OCCT 16379.188 (volume) e 33614.327 (area); la tassellazione
    // fine converge verso 16379.1.
    FK_CHECK_NEAR(mass.volume, 16379.15, 0.1);
    FK_CHECK_NEAR(mass.area, 33614.33, 0.05);
    FK_CHECK(tessellate(body, {}).failedFaces == 0);
}

FK_TEST(StepParallelBodiesAndEntityOrder) {
    std::vector<ExchangeBody> bodies;
    for (int i = 0; i < 16; ++i) {
        ExchangeBody b;
        b.name = "gruppo";
        b.body = makeBox(Frame3(Vec3(i * 5, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 4, 3, 2);
        b.hasColor = true;
        b.color[0] = 0.25; b.color[1] = 0.5; b.color[2] = 0.75;
        bodies.push_back(std::move(b));
    }
    const std::string content = writeStep(bodies);
    const auto compare = [&](const StepReadResult &a, const StepReadResult &b) {
        FK_CHECK(a.notes == b.notes);
        FK_CHECK(a.bodies.size() == b.bodies.size());
        for (std::size_t i = 0; i < std::min(a.bodies.size(), b.bodies.size()); ++i) {
            FK_CHECK(a.bodies[i].name == b.bodies[i].name);
            FK_CHECK(a.bodies[i].hasColor == b.bodies[i].hasColor);
            for (int k = 0; k < 3; ++k) FK_CHECK(a.bodies[i].color[k] == b.bodies[i].color[k]);
            FK_CHECK(writeBodyBinary(a.bodies[i].body) == writeBodyBinary(b.bodies[i].body));
        }
    };
    const auto serial = readStep(content, {1});
    FK_CHECK(serial.bodies.size() == bodies.size() && serial.notes.empty());
    compare(serial, readStep(content, {4}));
    // ID in ordine fisico inverso: la tabella hash non deve cambiare l'ordine
    // dei prodotti o delle istanze rispetto agli ID STEP.
    const std::size_t start = content.find("DATA;\n") + 6, end = content.find("ENDSEC;", start);
    std::istringstream stream(content.substr(start, end - start));
    std::vector<std::string> records;
    for (std::string line; std::getline(stream, line);) records.push_back(line);
    std::string reversed = content.substr(0, start);
    for (auto it = records.rbegin(); it != records.rend(); ++it) reversed += *it + "\n";
    reversed += content.substr(end);
    compare(serial, readStep(reversed, {4}));
    // Shell inesistente: le altre istanze restano importabili, avvisi in ordine.
    std::string broken = content;
    const std::size_t solid = broken.find("MANIFOLD_SOLID_BREP(");
    const std::size_t shell = broken.find('#', solid), close = broken.find(')', shell);
    broken.replace(shell + 1, close - shell - 1, "0");
    const auto failed = readStep(broken, {1});
    FK_CHECK(failed.bodies.size() == bodies.size() - 1 && !failed.notes.empty());
    compare(failed, readStep(broken, {4}));
}

namespace {

// Triangolo il cui primo lato usa soltanto la coda di una spline chiusa.
// I molti nodi sul resto della curva simulano i bordi delle ripetizioni CT0578.
Body closedSplineEndSheet(bool rational, bool wrapped) {
    BSplineCurve<3> spline(1, {0, 0, 1, 2, 3, 4, 4},
                            {Vec3(0, 0, 0), Vec3(5, 0, 0), Vec3(5, 5, 0), Vec3(0, 5, 0), Vec3(0, 0, 0)},
                            rational ? std::vector<double>{1, 2, 1, 3, 1} : std::vector<double>{});
    for (int i = 1; i < 192; ++i) if (i % 64) spline = spline.insertKnot(double(i) / 64.0);
    CurvePtr<3> curve = std::make_shared<BSplineCurve<3>>(spline);
    const Vec3 offset = wrapped ? Vec3(10, -3, 7) : Vec3();
    if (wrapped) curve = std::make_shared<TrimmedCurve<3>>(
        std::make_shared<TransformedCurve>(curve, Transform3::translation(offset)), 3.2, 4);
    const Vec3 a = curve->point(3.2), b = curve->point(4), c = Vec3(1, 2, 0) + offset;
    const double bc = distance(b, c), ca = distance(c, a);
    Body body = Body::buildSheet({a, b, c},
        {{0, 1, curve, {3.2, 4}}, {1, 2, std::make_shared<Line<3>>(b, c - b), {0, bc}},
         {2, 0, std::make_shared<Line<3>>(c, a - c), {0, ca}}},
        {{std::make_shared<Plane>(Frame3(offset, Vec3(0, 0, 1), Vec3(1, 0, 0))), true,
          {{{0, true, nullptr}, {1, true, nullptr}, {2, true, nullptr}}}}});
    FK_CHECK(computePCurves(body) == 0);
    return body;
}

}

FK_TEST(StepWritesRestrictedSplineEdges) {
    for (bool rational : {false, true}) for (bool wrapped : {false, true}) {
        const Body body = closedSplineEndSheet(rational, wrapped);
        const double expectedArea = faceArea(body, body.faces().front());
        for (StepSchema schema : {StepSchema::AP203, StepSchema::AP214, StepSchema::AP242}) {
            ExchangeBody exchange; exchange.name = "tratto finale"; exchange.body = body;
            StepWriteOptions options; options.schema = schema;
            const std::string content = writeStep({exchange}, options);
            FK_CHECK(content.size() < 6000); // il resto della spline non deve gonfiare ogni bordo
            const auto read = readStep(content);
            FK_CHECK(read.bodies.size() == 1);
            if (read.bodies.empty()) continue;
            const Body &restored = read.bodies.front().body;
            FK_CHECK(checkBody(restored).empty());
            FK_CHECK_NEAR(faceArea(restored, restored.faces().front()), expectedArea, 1e-9);
            const Edge &edge = restored.edge(restored.edges().front());
            for (int k = 0; k <= 20; ++k) {
                const double t = 3.2 + 0.8 * k / 20.0;
                FK_CHECK(near(edge.curve->point(t), body.edge(body.edges().front()).curve->point(t), 1e-11));
            }
            const TopoDS_Shape shape = readWithOcct(content);
            FK_CHECK(!shape.IsNull() && BRepCheck_Analyzer(shape).IsValid());
            GProp_GProps area; BRepGProp::SurfaceProperties(shape, area);
            FK_CHECK_NEAR(area.Mass(), expectedArea, 1e-9);
        }
    }
}

FK_TEST(ExchangeClosedSplineKeepsEndSpan) {
    // Riproduce i vecchi STEP con la spline intera: i vertici indicano la
    // coda [3.2,4], ma la proiezione della chiusura sceglie t=0.
    for (bool rational : {false, true}) {
        Body source = closedSplineEndSheet(rational, false);
        detail::RawModel model;
        for (auto v : source.vertices()) model.points.push_back(source.vertex(v).point);
        for (auto id : source.edges()) {
            const auto &edge = source.edge(id);
            detail::RawEdge raw; raw.start = source.edgeStart(id).index; raw.end = source.edgeEnd(id).index;
            raw.curve = edge.curve; model.edges.push_back(raw);
        }
        detail::RawFace face; face.surface = source.face(source.faces().front()).surface;
        face.loops = {{{0, true}, {1, true}, {2, true}}}; model.faces.push_back(face);
        const Body read = detail::assembleBody(model, false);
        FK_CHECK(checkBody(read).empty());
        const Edge &edge = read.edge(read.edges().front());
        FK_CHECK_NEAR(edge.range.lo, 3.2, 1e-11);
        FK_CHECK_NEAR(edge.range.hi, 4.0, 1e-11);
        FK_CHECK_NEAR(faceArea(read, read.faces().front()), faceArea(source, source.faces().front()), 1e-9);
    }
}

FK_TEST(ExchangeSplineRestrictionPreservesGeometry) {
    for (int degree : {1, 2, 3, 5}) for (bool rational : {false, true}) {
        std::vector<double> knots(degree + 1, 0.0), weights;
        knots.insert(knots.end(), {1, 2, 3}); knots.insert(knots.end(), degree + 1, 4.0);
        std::vector<Vec3> poles;
        for (int i = 0; i < degree + 4; ++i) {
            poles.push_back(Vec3(i, std::sin(double(i)), std::cos(2.0 * i)));
            if (rational) weights.push_back(1.0 + 0.1 * i);
        }
        const BSplineCurve<3> source(degree, knots, poles, weights);
        for (const Interval &range : {Interval{0, 4}, Interval{0, 0.75}, Interval{0.25, 4}, Interval{1, 3}, Interval{0.25, 2.75}}) {
            const auto restricted = detail::boundedExchangeSpline(source, range);
            FK_CHECK(restricted.domain().lo == range.lo && restricted.domain().hi == range.hi);
            FK_CHECK(restricted.isRational() == rational);
            for (int k = 0; k <= 20; ++k) {
                const double t = range.lo + range.length() * k / 20.0;
                FK_CHECK(near(restricted.point(t), source.point(t), 1e-11));
                if (k && k < 20) FK_CHECK(near(restricted.derivative(t), source.derivative(t), 1e-10));
            }
        }
    }
}

namespace {

// File STEP di un cilindro scritto dal kernel: base valida per costruire
// riferimenti malformati con una sola modifica.
std::string cylinderStep() {
    return writeStep({{"cilindro", makeCylinder(Frame3(Vec3(0, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 5.0, 12.0)}});
}

int largestId(const std::string &text) {
    int largest = 0;
    for (std::size_t at = text.find('#'); at != std::string::npos; at = text.find('#', at + 1))
        largest = std::max(largest, std::atoi(text.c_str() + at + 1));
    return largest;
}

// Sostituisce il k-esimo argomento (da 0) dell'istanza `id`.
std::string withArgument(const std::string &text, int id, int k, const std::string &value) {
    const std::string head = "#" + std::to_string(id) + "=";
    const std::size_t start = text.find(head);
    FK_CHECK(start != std::string::npos);
    if (start == std::string::npos) return text;
    std::size_t open = text.find('(', start), at = open + 1;
    for (int i = 0, depth = 0; i < k; ++at) {
        if (text[at] == '(') ++depth;
        else if (text[at] == ')') --depth;
        else if (text[at] == ',' && depth == 0) ++i;
    }
    std::size_t end = at;
    for (int depth = 0; depth > 0 || (text[end] != ',' && text[end] != ')'); ++end) {
        if (text[end] == '(') ++depth;
        else if (text[end] == ')') --depth;
    }
    return text.substr(0, at) + value + text.substr(end);
}

int firstOfType(const std::string &text, const std::string &type) {
    const std::size_t at = text.find("=" + type + "(");
    FK_CHECK(at != std::string::npos);
    if (at == std::string::npos) return -1;
    const std::size_t hash = text.rfind('#', at);
    return std::atoi(text.c_str() + hash + 1);
}

std::string appendEntities(const std::string &text, const std::string &entities) {
    const std::size_t end = text.rfind("ENDSEC;");
    return text.substr(0, end) + entities + text.substr(end);
}

bool notesMention(const StepReadResult &result, const std::string &fragment) {
    for (const auto &note : result.notes)
        if (note.find(fragment) != std::string::npos) return true;
    return false;
}

}  // namespace

// Un ORIENTED_EDGE che rimanda a se stesso (o due che si rimandano a
// vicenda) bloccava readStep in un ciclo infinito.
FK_TEST(StepRejectsCyclicOrientedEdges) {
    const std::string valid = cylinderStep();
    FK_CHECK(readStep(valid).bodies.size() == 1);
    const int oriented = firstOfType(valid, "ORIENTED_EDGE");
    const std::string self = withArgument(valid, oriented, 3, "#" + std::to_string(oriented));
    const StepReadResult a = readStep(self);
    FK_CHECK(a.bodies.empty());
    FK_CHECK(notesMention(a, "ORIENTED_EDGE ciclico"));
    // Coppia che si rimanda a vicenda.
    const int other = largestId(valid) + 1;
    const std::string pair = appendEntities(withArgument(valid, oriented, 3, "#" + std::to_string(other)),
                                            "#" + std::to_string(other) + "=ORIENTED_EDGE('',*,*,#" + std::to_string(oriented) + ",.T.);\n");
    const StepReadResult b = readStep(pair);
    FK_CHECK(b.bodies.empty());
    FK_CHECK(notesMention(b, "ORIENTED_EDGE ciclico"));
}

// Curve e superfici autoreferenziate (anche in ciclo o in catene molto
// profonde) portavano a ricorsione infinita e stack overflow.
FK_TEST(StepRejectsSelfReferencingGeometry) {
    const std::string valid = cylinderStep();
    const int edge = firstOfType(valid, "EDGE_CURVE"), next = largestId(valid) + 1;
    const std::string id = "#" + std::to_string(next);
    // TRIMMED_CURVE con base se stessa.
    const std::string trimmed = appendEntities(withArgument(valid, edge, 3, id),
                                               id + "=TRIMMED_CURVE(''," + id + ",(PARAMETER_VALUE(0.)),(PARAMETER_VALUE(1.)),.T.,.PARAMETER.);\n");
    const StepReadResult a = readStep(trimmed);
    FK_CHECK(a.bodies.empty());
    FK_CHECK(notesMention(a, "riferimento ciclico"));
    // Due SURFACE_CURVE in ciclo.
    const std::string other = "#" + std::to_string(next + 1);
    const std::string cycle = appendEntities(withArgument(valid, edge, 3, id),
                                             id + "=SURFACE_CURVE(''," + other + ",(),.CURVE_3D.);\n" + other + "=SURFACE_CURVE(''," + id + ",(),.CURVE_3D.);\n");
    const StepReadResult b = readStep(cycle);
    FK_CHECK(b.bodies.empty());
    FK_CHECK(notesMention(b, "riferimento ciclico"));
    // OFFSET_SURFACE con base se stessa.
    const int face = firstOfType(valid, "ADVANCED_FACE");
    const std::string offset = appendEntities(withArgument(valid, face, 2, id), id + "=OFFSET_SURFACE(''," + id + ",1.,.F.);\n");
    const StepReadResult c = readStep(offset);
    FK_CHECK(c.bodies.empty());
    FK_CHECK(notesMention(c, "riferimento ciclico"));
    // Catena lecita ma troppo profonda: errore esplicito, non stack overflow.
    std::string chain;
    const int depth = 2000;
    for (int k = 0; k < depth; ++k)
        chain += "#" + std::to_string(next + k) + "=TRIMMED_CURVE('',#" + std::to_string(next + k + 1)
                 + ",(PARAMETER_VALUE(0.)),(PARAMETER_VALUE(1.)),.T.,.PARAMETER.);\n";
    chain += "#" + std::to_string(next + depth) + "=TRIMMED_CURVE('',#" + std::to_string(next + depth)
             + ",(PARAMETER_VALUE(0.)),(PARAMETER_VALUE(1.)),.T.,.PARAMETER.);\n";
    const StepReadResult d = readStep(appendEntities(withArgument(valid, edge, 3, id), chain));
    FK_CHECK(d.bodies.empty());
    FK_CHECK(notesMention(d, "annidamento troppo profondo"));
}

FK_TEST(StepWriteSplineInstancesPortableByOcct) {
    const auto samples = sampleBodies();
    const Body &source = samples.back().second;
    const Body mirror = mirrorBody(source, {4, 0, 0}, normalized(Vec3(1, .3, -.2)));
    ExchangeBody first, second;
    first.body = source; second.body = mirror;
    for (auto schema : {StepSchema::AP203, StepSchema::AP214, StepSchema::AP242}) {
        StepWriteOptions options; options.schema = schema;
        const auto content = writeStep({first, second}, options);
        FK_CHECK(content.find("SURFACE_REPLICA") == std::string::npos);
        const TopoDS_Shape read = readWithOcct(content);
        FK_CHECK(!read.IsNull());
        if (read.IsNull()) continue;
        FK_CHECK(BRepCheck_Analyzer(read).IsValid());
        GProp_GProps properties;
        BRepGProp::VolumeProperties(read, properties, 1e-9);
        const double expected = 2 * massProperties(source, 1e-9).volume;
        FK_CHECK_NEAR(properties.Mass(), expected, 1e-7 * expected);
    }
}

FK_TEST(StepWriteDirectSplineReplicaByOcct) {
    const auto samples = sampleBodies();
    const Body &source = samples.back().second;
    const Body moved = transformBody(source, Transform3::translation({7, 3, 5}));
    ExchangeBody first, second;
    first.body = source; second.body = moved;
    const auto content = writeStep({first, second});
    FK_CHECK(content.find("SURFACE_REPLICA") != std::string::npos);
    const TopoDS_Shape read = readWithOcct(content);
    FK_CHECK(!read.IsNull());
    if (read.IsNull()) return;
    FK_CHECK(BRepCheck_Analyzer(read).IsValid());
    GProp_GProps properties;
    BRepGProp::VolumeProperties(read, properties, 1e-9);
    const double expected = 2 * massProperties(source, 1e-9).volume;
    FK_CHECK_NEAR(properties.Mass(), expected, 1e-7 * expected);
}


FK_TEST(StepPlacedSplineTransfersByOcct) {
    const auto spline = std::make_shared<BSplineCurve<3>>(5,
        std::vector<double>{0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1},
        std::vector<Vec3>{{0, 0, 0}, {-0.005, 0, 0}, {0, 0, 0}, {0.5, 0.125, 0}, {0.75, 0, 0}, {1, 0, 0}});
    ExchangeBody exchange;
    exchange.name = "Ponte";
    exchange.curveRange = {0, 1};
    exchange.curve = std::make_shared<TransformedCurve>(spline, Transform3::translation(Vec3(400000, 400000, 0)));
    for (StepSchema schema : {StepSchema::AP203, StepSchema::AP214, StepSchema::AP242}) {
        StepWriteOptions options;
        options.schema = schema;
        const TopoDS_Shape shape = readWithOcct(writeStep({exchange}, options));
        int edges = 0;
        for (TopExp_Explorer edge(shape, TopAbs_EDGE); edge.More(); edge.Next()) {
            ++edges;
            const BRepAdaptor_Curve restored(TopoDS::Edge(edge.Current()));
            for (int k = 0; k <= 16; ++k) {
                const double parameter = double(k) / 16.0;
                gp_Pnt point;
                gp_Vec first, second;
                restored.D2(parameter, point, first, second);
                Vec3 expected[3];
                exchange.curve->evaluate(parameter, 2, expected);
                FK_CHECK(near(Vec3(point.X(), point.Y(), point.Z()), expected[0], 2e-10));
                FK_CHECK(near(Vec3(first.X(), first.Y(), first.Z()), expected[1], 2e-10));
                FK_CHECK(near(Vec3(second.X(), second.Y(), second.Z()), expected[2], 1e-9));
            }
        }
        FK_CHECK(edges == 1);
    }
    exchange.curveRange = {0.5, 0.5};
    FK_CHECK_THROWS(writeStep({exchange}));
}

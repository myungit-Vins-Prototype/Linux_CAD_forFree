#include <atomic>
#include <filesystem>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <GProp_GProps.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <IGESControl_Controller.hxx>
#include <IGESControl_Reader.hxx>
#include <IGESControl_Writer.hxx>
#include <IGESData_IGESModel.hxx>
#include <IGESGeom_BSplineCurve.hxx>
#include <IGESGeom_TransformationMatrix.hxx>
#include <Interface_Static.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <random>

#include "fk_blend.h"
#include "fk_bspline.h"
#include "fk_pcurve.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_exchange.h"
#include <algorithm>
#include "fk_boolean.h"
#include "fk_iges.h"
#include "fk_loft.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_test_profiles.h"

using namespace fktest;

namespace {

std::vector<std::pair<std::string, Body>> igesBodies() {
    std::vector<std::pair<std::string, Body>> bodies;
    const Frame3 base(Vec3(0, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0));
    const Body box = makeBox(base, 4.0, 3.0, 2.0);
    bodies.push_back({"box", box});
    bodies.push_back({"cilindro", makeCylinder(Frame3(Vec3(6, 0, 0), normalized(Vec3(0, 1, 1)), Vec3(1, 0, 0)), 1.0, 3.0)});
    bodies.push_back({"sfera", makeSphere(Frame3(Vec3(0, 6, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 1.5)});
    bodies.push_back({"toro", makeTorus(Frame3(Vec3(8, 6, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 2.0, 0.5)});
    bodies.push_back({"cono", makeCone(base, 2.0, 0.5, 3.0)});
    const Body cut = booleanOperation(box, makeCylinder(Frame3(Vec3(2, 1.5, -1), Vec3(0, 0, 1), Vec3(1, 0, 0)), 0.8, 4.0), BooleanOperation::Subtract);
    bodies.push_back({"forato", cut});
    std::vector<EdgeId> top;
    for (EdgeId e : cut.edges()) {
        const Edge &edge = cut.edge(e);
        if (std::fabs(edge.curve->point(edge.range.lo).z() - 2.0) < 1e-9 && std::fabs(edge.curve->point(edge.range.hi).z() - 2.0) < 1e-9) top.push_back(e);
    }
    bodies.push_back({"raccordato", blendEdges(cut, top, 0.3, false)});
    LoftSection a, b;
    a.frame = base;
    a.loop.segments = {arcSegment(Vec2(0, 0), 2.0, 0.0, kTwoPi)};
    b.frame = Frame3(Vec3(0, 0, 3), Vec3(0, 0, 1), Vec3(1, 0, 0));
    b.loop.segments = {lineSegment(Vec2(1, 0), Vec2(1, 1)), lineSegment(Vec2(1, 1), Vec2(-1, 1)), lineSegment(Vec2(-1, 1), Vec2(-1, -1)),
                       lineSegment(Vec2(-1, -1), Vec2(1, -1)), lineSegment(Vec2(1, -1), Vec2(1, 0))};
    bodies.push_back({"loft", loftSolid({a, b}, false)});
    return bodies;
}

// Il lettore OCCT richiede un nome di file. Prenotare una directory
// in modo atomico anche se un processo precedente ha lasciato residui.
class TemporaryIges {
    std::filesystem::path directory_;
    std::string file_;
public:
    TemporaryIges() {
        static std::atomic<unsigned long long> sequence{0};
#ifdef _WIN32
        const auto pid = _getpid();
#else
        const auto pid = getpid();
#endif
        const auto root = std::filesystem::temp_directory_path();
        do {
            directory_ = root / ("forgekernel-iges-" + std::to_string(pid) + "-" +
                                 std::to_string(sequence.fetch_add(1, std::memory_order_relaxed)));
            file_ = (directory_ / "exchange.igs").string();
        } while (!std::filesystem::create_directory(directory_));
    }
    TemporaryIges(const TemporaryIges &) = delete;
    TemporaryIges &operator=(const TemporaryIges &) = delete;
    const char *path() const { return file_.c_str(); }
    ~TemporaryIges() {
        std::error_code ec;
        std::filesystem::remove(file_, ec);
        std::filesystem::remove(directory_, ec);
    }
};

TopoDS_Shape readWithOcct(const std::string &content) {
    TemporaryIges temporary;
    {
        std::ofstream file(temporary.path(), std::ios::binary);
        file << content;
    }
    IGESControl_Controller::Init();
    IGESControl_Reader reader;
    FK_CHECK(reader.ReadFile(temporary.path()) == IFSelect_RetDone);
    reader.TransferRoots();
    return reader.OneShape();
}

// Il volume OCCT: i solidi, o le facce cucite e chiuse in un solido.
double occtVolume(const TopoDS_Shape &shape) {
    double volume = 0.0;
    int solids = 0;
    for (TopExp_Explorer s(shape, TopAbs_SOLID); s.More(); s.Next()) {
        GProp_GProps props;
        BRepGProp::VolumeProperties(s.Current(), props, 1e-9);
        volume += props.Mass();
        ++solids;
    }
    if (solids > 0) return volume;
    BRepBuilderAPI_Sewing sewing(1e-6);
    for (TopExp_Explorer f(shape, TopAbs_FACE); f.More(); f.Next()) sewing.Add(f.Current());
    sewing.Perform();
    for (TopExp_Explorer s(sewing.SewedShape(), TopAbs_SHELL); s.More(); s.Next()) {
        BRepBuilderAPI_MakeSolid solid(TopoDS::Shell(s.Current()));
        TopoDS_Solid made = solid.Solid();
        BRepLib::OrientClosedSolid(made);
        GProp_GProps props;
        BRepGProp::VolumeProperties(made, props, 1e-9);
        volume += props.Mass();
    }
    return volume;
}

std::string writeWithOcct(const TopoDS_Shape &shape, int brepMode) {
    TemporaryIges temporary;
    IGESControl_Controller::Init();
    Interface_Static::SetIVal("write.iges.brep.mode", brepMode);
    IGESControl_Writer writer("MM", brepMode);
    writer.AddShape(shape);
    writer.ComputeModel();
    writer.Write(temporary.path());
    std::ifstream file(temporary.path(), std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return content;
}

double ourVolume(const IgesReadResult &read) {
    for (const std::string &n : read.notes)
        if (n.find("non ricostruito") != std::string::npos || n.find("saltata") != std::string::npos) reportFailure(__FILE__, __LINE__, n);
    double volume = 0.0;
    for (const ExchangeBody &b : read.bodies) {
        for (const CheckIssue &issue : checkBody(b.body)) reportFailure(__FILE__, __LINE__, b.name + ": " + describe(issue.code) + ": " + issue.message);
        FK_CHECK(!b.body.isSheet());
        volume += massProperties(b.body, 1e-9).volume;
    }
    return volume;
}

}

FK_TEST(IgesWriteReadByOcct) {
    for (const auto &[name, body] : igesBodies()) {
        const double expected = massProperties(body, 1e-9).volume;
        for (IgesMode mode : {IgesMode::Solids, IgesMode::Surfaces}) {
            ExchangeBody exchange;
            exchange.name = name;
            exchange.body = body;
            exchange.hasColor = true;
            exchange.color[0] = 0.8, exchange.color[1] = 0.2, exchange.color[2] = 0.1;
            IgesWriteOptions options;
            options.mode = mode;
            const TopoDS_Shape shape = readWithOcct(writeIges({exchange}, options));
            FK_CHECK(!shape.IsNull());
            if (shape.IsNull()) continue;
            const double occt = occtVolume(shape);
            if (std::fabs(occt - expected) > 1e-5 * expected)
                reportFailure(__FILE__, __LINE__, name + (mode == IgesMode::Solids ? " (solidi)" : " (superfici)") + ": volume OCCT " + std::to_string(occt) +
                                                      " invece di " + std::to_string(expected));
        }
    }
}

FK_TEST(IgesRoundTrip) {
    for (IgesMode mode : {IgesMode::Solids, IgesMode::Surfaces}) {
        std::vector<ExchangeBody> bodies;
        double expected = 0.0;
        for (const auto &[name, body] : igesBodies()) {
            ExchangeBody e;
            e.name = name;
            e.body = body;
            bodies.push_back(e);
            expected += massProperties(body, 1e-9).volume;
        }
        IgesWriteOptions options;
        options.mode = mode;
        const std::string content = writeIges(bodies, options);
        const IgesReadResult read = readIges(content);
        const IgesReadResult serial = readIges(content, {1});
        FK_CHECK(read.notes == serial.notes);
        FK_CHECK(read.bodies.size() == serial.bodies.size());
        for (std::size_t k = 0; k < std::min(read.bodies.size(), serial.bodies.size()); ++k)
            FK_CHECK(writeBodyBinary(read.bodies[k].body) == writeBodyBinary(serial.bodies[k].body));
        FK_CHECK(read.bodies.size() == bodies.size());
        FK_CHECK_NEAR(ourVolume(read), expected, 1e-8 * expected);
        if (mode == IgesMode::Solids)
            for (std::size_t k = 0; k < read.bodies.size() && k < bodies.size(); ++k) FK_CHECK(read.bodies[k].name == bodies[k].name);
    }
}

FK_TEST(IgesReadOcctFiles) {
    // IGES di OCCT: B-rep (MSBO) e superfici limitate (144) da cucire.
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(-2, -2, 0), 4.0, 4.0, 2.0).Shape();
    const TopoDS_Shape cut = BRepAlgoAPI_Cut(box, BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(0.5, 0, -1), gp_Dir(0, 0, 1)), 1.0, 4.0).Shape()).Shape();
    BRepFilletAPI_MakeFillet fillet(cut);
    for (TopExp_Explorer e(cut, TopAbs_EDGE); e.More(); e.Next()) {
        BRepAdaptor_Curve curve(TopoDS::Edge(e.Current()));
        if (curve.GetType() == GeomAbs_Line && std::fabs(curve.Line().Direction().Z()) > 0.99) fillet.Add(0.3, TopoDS::Edge(e.Current()));
    }
    fillet.Build();
    const std::vector<std::pair<std::string, TopoDS_Shape>> shapes = {
        {"forato", cut}, {"sfera", BRepPrimAPI_MakeSphere(gp_Pnt(1, 2, 3), 1.5).Shape()}, {"raccordato", fillet.Shape()}};
    for (const auto &[name, shape] : shapes) {
        GProp_GProps props;
        BRepGProp::VolumeProperties(shape, props, 1e-10);
        for (int mode : {1, 0}) {
            const std::string label = name + (mode ? " (MSBO)" : " (144)");
            double ours = 0.0;
            try {
                ours = ourVolume(readIges(writeWithOcct(shape, mode)));
            } catch (const std::exception &e) {
                reportFailure(__FILE__, __LINE__, label + ": " + e.what());
                continue;
            }
            if (std::fabs(ours - props.Mass()) > 1e-6 * props.Mass())
                reportFailure(__FILE__, __LINE__, label + ": " + std::to_string(ours) + " invece di " + std::to_string(props.Mass()));
        }
    }
}

#include <GCPnts_AbscissaPoint.hxx>

#include "fk_curve_algo.h"
#include "fk_helix.h"

FK_TEST(IgesCurveByOcct) {
    HelixSpec spec;
    spec.frame = Frame3(Vec3(1, 2, 3), normalized(Vec3(0, 1, 1)), Vec3(1, 0, 0));
    spec.radius = 2.0, spec.pitch = 0.7, spec.turns = 3.5, spec.taper = 0.1;
    const CurvePtr<3> helix = std::make_shared<HelixCurve>(spec);
    ExchangeBody exchange;
    exchange.name = "elica";
    exchange.curve = helix;
    exchange.curveRange = helix->domain();
    const TopoDS_Shape shape = readWithOcct(writeIges({exchange}));
    FK_CHECK(!shape.IsNull());
    if (shape.IsNull()) return;
    double length = 0.0;
    int edges = 0;
    for (TopExp_Explorer e(shape, TopAbs_EDGE); e.More(); e.Next(), ++edges)
        length += GCPnts_AbscissaPoint::Length(BRepAdaptor_Curve(TopoDS::Edge(e.Current())), 1e-10);
    FK_CHECK(edges == 1);
    const double expected = arcLength(*helix, helix->domain());
    FK_CHECK_NEAR(length, expected, 1e-7 * expected);
}

// Stessa geometria, ordine, nomi, colori e diagnostica con uno o piu' worker.
FK_TEST(IgesParallelComponents) {
    std::vector<ExchangeBody> bodies;
    for (int i = 0; i < 24; ++i) {
        ExchangeBody b;
        b.name = i < 12 ? "gruppo" : "parte " + std::to_string(i);
        b.body = makeBox(Frame3(Vec3(0, i * 5.0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 4, 3, 2);
        b.hasColor = true;
        b.color[0] = 0.25; b.color[1] = 0.5; b.color[2] = 0.75;
        bodies.push_back(std::move(b));
    }
    for (IgesMode mode : {IgesMode::Solids, IgesMode::Surfaces}) {
        IgesWriteOptions options;
        options.mode = mode;
        const std::string content = writeIges(bodies, options);
        const IgesReadResult serial = readIges(content, {1});
        const IgesReadResult parallel = readIges(content, {4});
        FK_CHECK(serial.notes == parallel.notes);
        FK_CHECK(serial.notes.empty());
        FK_CHECK(serial.bodies.size() == bodies.size());
        FK_CHECK(parallel.bodies.size() == serial.bodies.size());
        for (std::size_t i = 0; i < std::min(serial.bodies.size(), parallel.bodies.size()); ++i) {
            const auto &a = serial.bodies[i], &b = parallel.bodies[i];
            FK_CHECK(a.name == b.name);
            FK_CHECK(a.hasColor && b.hasColor);
            for (int k = 0; k < 3; ++k) FK_CHECK(a.color[k] == b.color[k]);
            FK_CHECK(writeBodyBinary(a.body) == writeBodyBinary(b.body));
            FK_CHECK(checkBody(b.body).empty());
            FK_CHECK_NEAR(massProperties(b.body).volume, 24.0, 1e-8);
        }
        if (mode == IgesMode::Solids) {
            // Punta la prima shell a DE 0: il fallimento non deve cambiare
            // l'ordine dei corpi superstiti o degli avvisi.
            std::string broken = content;
            for (std::size_t line = 0; line + 80 <= broken.size(); line += 81) {
                if (broken[line + 72] != 'P' || broken.compare(line, 4, "186,") != 0) continue;
                const std::size_t end = broken.find(',', line + 4);
                broken.replace(line + 4, end - line - 4, end - line - 4, '0');
                break;
            }
            const auto a = readIges(broken, {1}), b = readIges(broken, {4});
            FK_CHECK(a.bodies.size() == bodies.size() - 1);
            FK_CHECK(a.bodies.size() == b.bodies.size());
            FK_CHECK(!a.notes.empty() && a.notes == b.notes);
            for (std::size_t i = 0; i < std::min(a.bodies.size(), b.bodies.size()); ++i)
                FK_CHECK(writeBodyBinary(a.bodies[i].body) == writeBodyBinary(b.bodies[i].body));
        }
    }
}

FK_TEST(IgesSewSpatialRepresentatives) {
    // Confronta i rappresentanti con la fusione precedente: catene non
    // transitive, confini delle celle, coordinate negative e x coincidenti.
    for (double tolerance : {0.0, 0.1, 1.0, 1e-20}) {
        detail::RawModel model;
        for (int i = -30; i < 30; ++i)
            for (double offset : {0.0, 0.09, 0.18}) model.points.push_back(Vec3(0, i * 0.2 + offset, 0));
        model.points.push_back(Vec3(-0.2, -0.2, -0.2));
        model.points.push_back(Vec3(-0.1, -0.2, -0.2));
        model.points.push_back(Vec3(1e10, 0, 0));
        std::mt19937 random(73);
        std::uniform_real_distribution<double> coordinate(-2.0, 2.0);
        for (int i = 0; i < 300; ++i) {
            const Vec3 p(coordinate(random), coordinate(random), coordinate(random));
            model.points.push_back(p);
            model.points.push_back(p + Vec3(0.04, -0.04, 0.04));
        }
        std::vector<int> order(model.points.size()), expected(model.points.size());
        for (std::size_t i = 0; i < order.size(); ++i) {
            order[i] = expected[i] = int(i);
            detail::RawEdge edge;
            edge.start = edge.end = int(i);
            edge.curve = std::make_shared<Line<3>>(model.points[i], Vec3(1, 0, 0));
            edge.hasRange = true;
            edge.range = {0, 1};
            model.edges.push_back(edge);
        }
        std::sort(order.begin(), order.end(), [&](int a, int b) { return model.points[a].x() < model.points[b].x(); });
        for (std::size_t i = 0; i < order.size(); ++i) {
            const int a = order[i];
            if (expected[a] != a) continue;
            for (std::size_t j = i + 1; j < order.size(); ++j) {
                const int b = order[j];
                if (model.points[b].x() - model.points[a].x() > tolerance) break;
                if (expected[b] == b && distance(model.points[a], model.points[b]) <= tolerance) expected[b] = a;
            }
        }
        detail::sewModel(model, tolerance);
        for (std::size_t i = 0; i < expected.size(); ++i) FK_CHECK(model.edges[i].start == expected[i]);
    }
}

FK_TEST(IgesPreservesNonUniformSplineEdgeParameters) {
    const Frame3 frame(Vec3(), Vec3(0, 0, 1), Vec3(1, 0, 0));
    Body body = makeBox(frame, 4, 3, 2);
    for (auto id : body.edges()) {
        Edge &edge = body.edge(id);
        const double a = edge.range.lo, b = edge.range.hi;
        BSplineCurve<3> spline(1, {a, a, b, b}, {edge.curve->point(a), edge.curve->point(b)});
        for (double fraction : {1e-6, 1e-4, 0.01, 0.3, 0.7, 0.999})
            spline = spline.insertKnot(a + (b - a) * fraction);
        edge.curve = std::make_shared<BSplineCurve<3>>(spline);
    }
    ExchangeBody exchange; exchange.name = "nodi non uniformi"; exchange.body = body;
    for (IgesMode mode : {IgesMode::Solids, IgesMode::Surfaces}) {
        IgesWriteOptions options; options.mode = mode;
        const auto read = readIges(writeIges({exchange}, options));
        FK_CHECK(read.bodies.size() == 1);
        if (read.bodies.empty()) continue;
        const Body &restored = read.bodies.front().body;
        FK_CHECK(checkBody(restored).empty());
        FK_CHECK_NEAR(massProperties(restored).volume, 24.0, 1e-9);
        for (auto id : restored.edges()) {
            const Edge &edge = restored.edge(id);
            // Il parametro resta una lunghezza: la giunzione dei Bezier non
            // deve assegnare una unita' a ogni tratto, qualunque sia la sua lunghezza.
            const double length = distance(restored.vertex(restored.edgeStart(id)).point,
                                           restored.vertex(restored.edgeEnd(id)).point);
            FK_CHECK_NEAR(edge.range.length(), length, 1e-10);
            for (double fraction : {0.001, 0.2, 0.8})
                FK_CHECK_NEAR(norm(edge.curve->derivative(edge.range.lo + fraction * edge.range.length())), 1.0, 1e-10);
        }
    }
}

namespace {

// Sostituisce `from` con `to` nella prima riga P che lo contiene, entro le 64
// colonne dei dati: la larghezza si conserva togliendo o aggiungendo spazi.
std::string editParameterLine(const std::string &igs, const std::string &from, const std::string &to) {
    std::size_t start = 0;
    while (start < igs.size()) {
        const std::size_t end = igs.find('\n', start);
        const std::size_t length = (end == std::string::npos ? igs.size() : end) - start;
        std::string line = igs.substr(start, length);
        if (line.size() >= 73 && line[72] == 'P') {
            std::string data = line.substr(0, 64);
            const std::size_t at = data.find(from);
            if (at != std::string::npos) {
                data.replace(at, from.size(), to);
                while (data.size() > 64 && data.back() == ' ') data.pop_back();
                FK_CHECK(data.size() <= 64);
                data.resize(64, ' ');
                return igs.substr(0, start) + data + line.substr(64) + igs.substr(start + length);
            }
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    FK_CHECK(false);
    return igs;
}

// Un file malformato deve dare un errore esplicito o nessun corpo, mai un
// crash, una lettura fuori dai buffer o un'attesa senza fine.
// Per un pezzo letto per facce, l'entita' guasta puo' lasciare gli altri
// corpi: basta che sia stata scartata con una nota.
bool rejected(const std::string &igs) {
    try {
        const IgesReadResult result = readIges(igs);
        return result.bodies.empty() || !result.notes.empty();
    } catch (const std::domain_error &) {
        return true;
    }
}

}  // namespace

// Conteggi e gradi della B-spline 126 vengono dal file: M negativo, M > K o
// K enorme leggevano fuori dai nodi o allocavano senza limite.
FK_TEST(IgesRejectsInvalidSplineParameters) {
    const Body cylinder = makeCylinder(Frame3(Vec3(0, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 5.0, 12.0);
    IgesWriteOptions options;
    options.timeStamp = "20261102.120000";
    const std::string valid = writeIges({{"cilindro", cylinder}}, options);
    const IgesReadResult reference = readIges(valid);
    FK_CHECK(reference.bodies.size() == 1 && reference.notes.empty());
    FK_CHECK(valid.find("126,8,2,") != std::string::npos);
    // Le varianti piu' larghe accorciano un nodo della stessa riga per restare
    // nelle 64 colonne: l'entita' va comunque scartata.
    const std::string rest = "0,0,0,0,0.,0.,0.,1.5707963267948966,", shortRest = "0,0,0,0,0.,0.,0.,1.5707963,";
    for (const std::string bad : {"126,8,-1,", "126,8,0,", "126,8,9,", "126,9999999,2,", "126,8,1E300,", "126,-3,2,"})
        FK_CHECK(rejected(editParameterLine(valid, "126,8,2," + rest, bad + shortRest)));
}

// Una curva composta 102 che rimanda a se stessa ricorreva fino allo stack
// overflow; un conteggio enorme scorreva milioni di parametri inesistenti.
FK_TEST(IgesRejectsCyclicCompositeCurves) {
    const Body cylinder = makeCylinder(Frame3(Vec3(0, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), 5.0, 12.0);
    IgesWriteOptions options;
    options.mode = IgesMode::Surfaces;
    options.timeStamp = "20261102.120000";
    const std::string valid = writeIges({{"cilindro", cylinder}}, options);
    const IgesReadResult reference = readIges(valid);
    FK_CHECK(!reference.bodies.empty() && reference.notes.empty());
    // Il puntatore DE della riga P (colonne 65-72) e' quello della composta stessa.
    const std::size_t at = valid.find("\n102,1,");
    FK_CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    const std::string line = valid.substr(at + 1, 80);
    const std::string self = std::to_string(std::atoi(line.substr(64, 8).c_str()));
    const std::string target = line.substr(6, line.find(';') - 6);
    FK_CHECK(rejected(editParameterLine(valid, "102,1," + target + ";", "102,1," + self + ";")));
    FK_CHECK(rejected(editParameterLine(valid, "102,1," + target + ";", "102,99999999," + target + ";")));
}


FK_TEST(IgesPlacedSplinePreservesLocalPoles) {
    // Ponte alla scala fisica della regressione G2: lo scarto Y dei poli
    // è molto più piccolo della distanza fra due double attorno a 400000.
    const double chord = std::ldexp(1.0, -30);
    const double rise = 800.0 * chord * chord / 20.0;
    const auto spline = std::make_shared<BSplineCurve<3>>(5,
        std::vector<double>{0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1},
        std::vector<Vec3>{{0, 0, 0}, {-chord * 0.005, 0, 0}, {0, 0, 0},
                          {chord / 2.0, rise, 0}, {chord * 0.75, 0, 0}, {chord, 0, 0}});
    const Vec3 origin(400000, 400000, 0);
    const auto place = [](const CurvePtr<3> &curve, const Transform3 &transform) {
        return std::make_shared<TransformedCurve>(curve, transform);
    };
    ExchangeBody exchange;
    exchange.name = "Ponte";
    exchange.curveRange = {0, 1};

    const auto check = [&](const BSplineCurve<3> &expected, const Transform3 &placement) {
        TemporaryIges temporary;
        const std::string content = writeIges({exchange});
        {
            std::ofstream file(temporary.path(), std::ios::binary);
            file << content;
        }
        IGESControl_Controller::Init();
        IGESControl_Reader reader;
        const auto status = reader.ReadFile(temporary.path());
        FK_CHECK(status == IFSelect_RetDone);
        if (status != IFSelect_RetDone) return;
        const auto model = reader.IGESModel();
        Handle(IGESGeom_BSplineCurve) restored;
        for (int k = 1; k <= model->NbEntities(); ++k) {
            const auto candidate = Handle(IGESGeom_BSplineCurve)::DownCast(model->Entity(k));
            if (!candidate.IsNull()) restored = candidate;
        }
        FK_CHECK(!restored.IsNull());
        if (restored.IsNull()) return;
        const auto matrix = Handle(IGESGeom_TransformationMatrix)::DownCast(restored->Transf());
        FK_CHECK(!matrix.IsNull());
        if (matrix.IsNull()) return;
        FK_CHECK(matrix->FormNumber() == 0);
        FK_CHECK(restored->Degree() == expected.degree());
        FK_CHECK(restored->NbPoles() == int(expected.poles().size()));
        FK_CHECK(restored->NbKnots() == int(expected.knots().size()));
        for (int k = 0; k < restored->NbPoles() && k < int(expected.poles().size()); ++k) {
            const gp_Pnt local = restored->Pole(k);
            const Vec3 &pole = expected.poles()[k];
            FK_CHECK(near(Vec3(local.X(), local.Y(), local.Z()), pole, 1e-30));
            const gp_Pnt world = restored->TransformedPole(k);
            FK_CHECK(near(Vec3(world.X(), world.Y(), world.Z()), placement.applyToPoint(pole), 1e-14));
        }
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column)
                FK_CHECK_NEAR(matrix->Data(row + 1, column + 1), placement.matrix(row, column), 1e-15);
            FK_CHECK_NEAR(matrix->Data(row + 1, 4), placement.translationPart()[row], 1e-14);
        }
        FK_CHECK_NEAR(restored->UMin(), exchange.curveRange.lo, 1e-15);
        FK_CHECK_NEAR(restored->UMax(), exchange.curveRange.hi, 1e-15);
    };
    const Transform3 translation = Transform3::translation(origin);
    exchange.curve = place(spline, translation);
    check(*spline, translation);

    // Rifilo interposto fra due piazzamenti, con rotazione e traslazione
    // aggiuntive. Una seconda esportazione a una posizione diversa conserva
    // gli stessi poli locali sullo stesso intervallo.
    const Transform3 inner = Transform3::translation(Vec3(chord, 0, 0));
    const Transform3 rotation = Transform3::rotation(Vec3(), Vec3(0, 0, 1), 0.4);
    exchange.curveRange = {0.25, 0.75};
    const auto trim = std::make_shared<TrimmedCurve<3>>(place(spline, inner), 0.25, 0.75);
    const auto expected = detail::boundedExchangeSpline(*spline, exchange.curveRange);
    exchange.curve = place(trim, translation * rotation);
    check(expected, translation * rotation * inner);
    const Transform3 moved = Transform3::translation(-origin);
    exchange.curve = place(trim, moved * rotation);
    check(expected, moved * rotation * inner);

    exchange.curveRange = {0.5, 0.5};
    FK_CHECK_THROWS(writeIges({exchange}));
}


FK_TEST(IgesPlacedSplineTransfersByOcct) {
    const auto spline = std::make_shared<BSplineCurve<3>>(3,
        std::vector<double>{0, 0, 0, 0, 1, 1, 1, 1},
        std::vector<Vec3>{{0, 0, 0}, {0.25, 0, 0}, {0.75, 0.125, 0}, {1, 0, 0}});
    ExchangeBody exchange;
    exchange.name = "Ponte";
    exchange.curveRange = {0, 1};
    const Transform3 placement = Transform3::translation(Vec3(400000, 400000, 0)) *
        Transform3::rotation(Vec3(), Vec3(0, 0, 1), 0.4);
    exchange.curve = std::make_shared<TransformedCurve>(spline, placement);
    const TopoDS_Shape shape = readWithOcct(writeIges({exchange}));
    int edges = 0;
    for (TopExp_Explorer edge(shape, TopAbs_EDGE); edge.More(); edge.Next()) {
        ++edges;
        const BRepAdaptor_Curve restored(TopoDS::Edge(edge.Current()));
        for (int k = 0; k <= 16; ++k) {
            const double parameter = double(k) / 16.0;
            const gp_Pnt point = restored.Value(parameter);
            FK_CHECK(near(Vec3(point.X(), point.Y(), point.Z()), exchange.curve->point(parameter), 2e-10));
        }
    }
    FK_CHECK(edges == 1);
}

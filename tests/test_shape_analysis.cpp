#include "cad_shape_analysis.h"
#include "fk_bspline_surface.h"
#include "fk_sew.h"
#include "cad_draft_analysis.h"
#include "fk_primitives.h"
#include "fk_loft.h"
#include "fk_fill.h"
#include "fk_surface_tools.h"
#include "fk_revolve.h"
#include "fk_extrude.h"
#include "fk_tessellate.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
using namespace ForgeCad;
using namespace ForgeCad::Kernel;
static void require(bool ok, const char *message) { if(!ok) throw std::runtime_error(message); }
static bool near(double a,double b) { return std::abs(a-b)<1e-9; }
// z = u*v: curvatura gaussiana negativa nell'origine.
class Saddle final : public Surface {
public:
    SurfaceType type() const override { return SurfaceType::BSpline; }
    Interval uDomain() const override { return {-1,1}; }
    Interval vDomain() const override { return {-1,1}; }
    void evaluate(double u,double v,int order,Vec3 *out) const override {
        for(int i=0;i<(order+1)*(order+1);++i) out[i]={};
        out[0]={u,v,u*v};
        if(order>0) { out[derivativeIndex(1,0,order)]={1,0,v}; out[derivativeIndex(0,1,order)]={0,1,u}; }
        if(order>1) out[derivativeIndex(1,1,order)]={0,0,1};
    }
};
// Curva piana con flesso nell'origine: (t,t^3,0).
class Inflection final : public Curve<3> {
public:
    CurveType type() const override { return CurveType::Other; }
    Interval domain() const override { return {-1,1}; }
    void evaluate(double t,int order,Vec3 *out) const override {
        out[0]={t,t*t*t,0}; if(order>0) out[1]={1,3*t*t,0}; if(order>1) out[2]={0,6*t,0};
    }
};
static Body analysisSheet(BSplineSurfacePtr surface, bool hole=false) {
    std::vector<Vec3> vertices{surface->point(0, 0), surface->point(1, 0), surface->point(1, 1), surface->point(0, 1)};
    std::vector<Body::BuildEdge> edges{{0, 1, std::make_shared<BSplineCurve<3>>(surface->vIsoCurve(0)), {0, 1}, 1e-9},
                                       {1, 2, std::make_shared<BSplineCurve<3>>(surface->uIsoCurve(1)), {0, 1}, 1e-9},
                                       {3, 2, std::make_shared<BSplineCurve<3>>(surface->vIsoCurve(1)), {0, 1}, 1e-9},
                                       {0, 3, std::make_shared<BSplineCurve<3>>(surface->uIsoCurve(0)), {0, 1}, 1e-9}};
    const auto line = [](Vec2 a, Vec2 b) {
        return std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0, 0, 1, 1}, std::vector<Vec2>{a, b});
    };
    Body::BuildFace face;
    face.surface = surface;
    face.loops = {{{0, true, line({0, 0}, {1, 0}), 1e-9},
                   {1, true, line({1, 0}, {1, 1}), 1e-9},
                   {2, false, line({0, 1}, {1, 1}), 1e-9},
                   {3, false, line({0, 0}, {0, 1}), 1e-9}}};
    if (hole) {
        constexpr double a=.35,b=.65;
        for (auto q : {Vec2(a,a),Vec2(b,a),Vec2(b,b),Vec2(a,b)})
            vertices.push_back(surface->point(q.x(),q.y()));
        edges.push_back({4,5,std::make_shared<BSplineCurve<3>>(surface->vIsoCurve(a)),{a,b},1e-9});
        edges.push_back({5,6,std::make_shared<BSplineCurve<3>>(surface->uIsoCurve(b)),{a,b},1e-9});
        edges.push_back({7,6,std::make_shared<BSplineCurve<3>>(surface->vIsoCurve(b)),{a,b},1e-9});
        edges.push_back({4,7,std::make_shared<BSplineCurve<3>>(surface->uIsoCurve(a)),{a,b},1e-9});
        face.loops.push_back({{7,true,line({a,0},{a,1}),1e-9},{6,true,line({0,b},{1,b}),1e-9},
                              {5,false,line({b,0},{b,1}),1e-9},{4,false,line({0,a},{1,a}),1e-9}});
    }
    return Body::buildSheet(vertices, edges, {face});
}
static BSplineSurfacePtr jointPatch(bool top, double center) {
    std::vector<double> knots{0,0,0,0};
    for (int i=-2; i<=2; ++i) knots.push_back(center+i/256.);
    knots.insert(knots.end(),4,1.);
    std::vector<Vec3> xyz;
    for(int i=0;i<9;++i)for(int j=0;j<3;++j)
        xyz.emplace_back(64.*(knots[i+1]+knots[i+2]+knots[i+3])/3.,.5*j-(top?0:1),
                         top && center!=.25 && i==4 && j==2 ? .015 : 0.);
    return std::make_shared<const BSplineSurface>(3,2,knots,std::vector<double>{0,0,0,1,1,1},9,3,xyz);
}

static void testSectionComb() {
    ExtrusionObject object;
    using Lines = PreviewInspectionOptions::Lines;
    PreviewInspectionOptions options;
    options.lines = Lines::SectionZ;
    options.scale = 10;
    options.sectionPercent = 25;
    object.forgeBody = std::make_shared<Body>(makeCylinder(Frame3{},10,8));
    auto section = analyzeSectionComb(object,options);
    const auto report = section.report.join(' ');
    require(!section.grid.isEmpty() && report.contains("Estremi interni 0") && report.contains("Cambi di segno 0") &&
            report.contains("0.1 mm⁻¹"), "cylinder with constant curvature");
    for (const auto &v : section.lines) {
        const auto p = v.position;
        const double r = std::hypot(p.x(),p.y());
        require(std::abs(p.z()-2)<1e-5 && (std::abs(r-10)<1e-5 || std::abs(r-11)<1e-5), "section scale and position");
    }
    for (auto id : object.forgeBody->faces())
        if (object.forgeBody->face(id).surface->type()==SurfaceType::Plane)
            require(analyzeSectionComb(object,options,{id.index}).grid.isEmpty(),"section ignores hidden cylinder");
    object.forgeBody = std::make_shared<Body>(makeSphere(Frame3{},5));
    options.sectionCoordinate = 3;
    section = analyzeSectionComb(object,options);
    require(section.report.join(' ').contains("0.25 mm⁻¹"), "small circle of radius 4 on sphere of radius 5");
    options.lines=Lines::Oblique;
    options.azimuth=45;
    options.elevation=30;
    section=analyzeSectionComb(object,options);
    require(!section.grid.isEmpty() && section.report.join(' ').contains("0.25 mm⁻¹"), "oblique small circle");
    for (const auto &vertex:section.grid) {
        const auto &p=vertex.position;
        require(std::abs(std::sqrt(.375)*(p.x()+p.y())+.5*p.z()-3)<1.e-5,"oblique plane equation");
    }
    options.sectionCoordinate = 6;
    require(analyzeSectionComb(object,options).lines.isEmpty(), "outside oblique section");
    options.lines=Lines::SectionZ;
    require(analyzeSectionComb(object,options).lines.isEmpty(), "outside section");

    // x = u, y = v, z = (u-1/2)^3. Due estremi, un flesso.
    std::vector<Vec3> poles;
    for (int i=0;i<4;++i) for (int j=0;j<2;++j)
        poles.emplace_back(i/3.,j,i%2 ? .125 : -.125);
    auto wave = std::make_shared<const BSplineSurface>(3,1,std::vector<double>{0,0,0,0,1,1,1,1},
                    std::vector<double>{0,0,1,1},4,2,poles);
    object.forgeBody = std::make_shared<Body>(analysisSheet(wave));
    options.lines = Lines::SectionY;
    options.sectionCoordinate = .5;
    section = analyzeSectionComb(object,options);
    const auto changes = section.report.join(' ');
    require(changes.contains("Estremi interni 2") && changes.contains("Cambi di segno 1"), "inflection and curvature extrema");
    require(!changes.contains("supporto NURBS"), "optional section peak off");
    options.verifySectionPeak=true;
    const auto verified=analyzeSectionComb(object,options);
    const auto peak=verified.report.join(' ');
    require(peak.contains("massimo |κ| sul supporto NURBS senza rifili · [") &&
            verified.grid.size()==section.grid.size(),"NURBS peak enclosure independent from display teeth");
    options.verifySectionPeak=false;
    options.verifySectionInflections=true;
    for (int density:{1,16}) {
        options.density=density;
        const auto flex=analyzeSectionComb(object,options);
        require(flex.report.join(' ').contains("flessi interni verificati 1"),"inflection independent of density");
    }
    options.density=5;
    object.forgeBody = std::make_shared<Body>(analysisSheet(wave,true));
    const auto throughHole=analyzeSectionComb(object,options);
    require(throughHole.report.join(' ').contains("flessi interni verificati 0"),"inflection removed by trim");
    options.verifySectionInflections=false;
    object.forgeBody = std::make_shared<Body>(analysisSheet(wave,true));
    options.lines = Lines::SectionX;
    section = analyzeSectionComb(object,options);
    require(!section.grid.isEmpty() && section.report.join(' ').contains("Tratti 2"), "section interrupted by hole");
    for (qsizetype i=0;i<section.grid.size();i+=2) {
        const auto a=section.grid[i].position, b=section.grid[i+1].position;
        require(std::abs(a.x()-.5)<1e-6 && (std::max(a.y(),b.y())<=.35001 || std::min(a.y(),b.y())>=.64999),
                "no section segment through hole");
    }
}

static void testConstructionSections() {
    const auto line = [](Vec3 a, Vec3 b) {
        return PathSegment{std::make_shared<Line<3>>(a,b-a), {0.,distance(a,b)}};
    };
    const auto crown = [&](double height) {
        return PathSegment{std::make_shared<BSplineCurve<3>>(2,std::vector<double>{0,0,0,1,1,1},
                          std::vector<Vec3>{{5,0,0},{5,5,2*height},{5,10,0}}), {0,1}};
    };
    const auto x0=line({0,0,0},{0,10,0}), x1=line({10,0,0},{10,10,0});
    const auto y0=line({0,0,0},{10,0,0}), y1=line({0,10,0},{10,10,0});
    PreviewInspectionOptions options;
    options.lines=PreviewInspectionOptions::Lines::SectionY;
    options.sectionCoordinate=4;
    ExtrusionObject object;
    auto inspect=[&](Body b) {
        object.forgeBody=std::make_shared<Body>(std::move(b));
        auto r=analyzeSectionComb(object,options);
        require(r.section && !r.grid.isEmpty(), "section in construction");
        return r;
    };
    for (double h : {0.,1.}) {
        auto network=inspect(curveNetworkSheet({y0,y1},{x0,crown(h),x1}));
        auto j=analyzePreviewJoints(object);
        require(j.report.join(' ').contains(h ? "Salti G0/G1 1" : "Entro soglia 1"),"diagnose ridge between Coons cells");
        require(network.section->scale==1. && network.report.join(' ').contains("Cambi di segno 0"),
                "no false inflection along straight sections");
        auto fill=inspect(fillSurface({x0,y0,x1,y1},{crown(h)},{}));
        require(fill.report.join(' ').contains(h ? "Estremi interni 1" : "Estremi interni 0"),
                "interior curvature of guided fill");
    }
    const auto bezier=[](std::vector<Vec3> poles, std::vector<double> weights = {}) {
        const int degree = int(poles.size()) - 1;
        std::vector<double> knots(degree + 1, 0);
        knots.insert(knots.end(), degree + 1, 1);
        return std::make_shared<BSplineCurve<3>>(degree, knots, std::move(poles), std::move(weights));
    };
    const auto rim = bezier({{-30,-40,0},{-58,-15,0},{-55,50,0},{0,50,0}});
    const auto tip = bezier({{-5,-50,0},{-5,-55,0},{0,-55,0}}, {1, std::sqrt(.5), 1});
    options.lines=PreviewInspectionOptions::Lines::SectionX;
    options.sectionCoordinate=-3;
    for (double influence : {.35,1.}) {
        LoftOptions config;
        config.startContinuity=config.endContinuity=1;
        config.startInfluence=influence;
        config.reverseSections={false,true};
        config.correspondencePoints={{rim->point(0), rim->point(1)}, {tip->point(0), tip->point(1)}};
        LoftSection a,b;
        a.path={{rim,rim->domain()}};
        b.path={{tip,tip->domain()}};
        auto loft=inspect(loftSheet({a,b},config));
        if (!options.reference) {
            options.reference=loft.section;
            options.sectionCoordinate=-7;
        } else {
            const auto &prior=*options.reference;
            require(loft.section->coordinate==-3 && prior.scale==loft.section->scale &&
                    loft.grid.size()>prior.outline.size() && loft.grid.first().position==prior.outline.first().position,
                    "compare loft influence at fixed world coordinate and scale");
        }
    }
}

static void testTransverseVariation() {
    ExtrusionObject object;
    const std::vector<double> linear{0,0,1,1};
    // La cubica troncata z = max(x-1/2,0)^3 è C2, salto di derivata 6.
    std::vector<Vec3> poles;
    for (double x : {0.,1./6,.5,5./6,1.}) for (double y : {0.,1.})
        poles.emplace_back(x,y,x==1. ? .125 : 0.);
    auto seam = std::make_shared<const BSplineSurface>(3,1,std::vector<double>{0,0,0,0,.5,1,1,1,1},linear,5,2,poles);
    object.forgeBody = std::make_shared<Body>(analysisSheet(seam));
    require(!analyzeJoints(object,.1,.001).report.join(' ').contains("U=0.5"),"skip C2 knots by default");
    const auto report = analyzeJoints(object,.1,.001,-1,true).report.join(' ');
    require(report.contains("U=0.5") && report.contains("regolare nei campioni") &&
            report.contains("trasversale 6 mm⁻²"),"curvature rate jump at C2 knot");

    // Due grafici z = y², con direzioni UV opposte e velocità diverse.
    // Sul secondo y = v + v², z = (v + v²)² + c v³. Le derivate
    // parametriche terze differiscono anche con c=0. Quelle geometriche no.
    const std::vector<double> fourth{0,0,0,0,0,1,1,1,1,1};
    const auto patch = [&](bool top, double c) {
        poles.clear();
        for (double x : {0.,1.}) for (int i=0;i<5;++i) {
            const double v=i/4., v2=i*(i-1)/12., v3=i*(i-1)*(i-2)/24., v4=i==4;
            poles.emplace_back(x,top ? v+v2 : -v, top ? v2+(2+c)*v3+v4 : v2);
        }
        return analysisSheet(std::make_shared<const BSplineSurface>(1,4,linear,fourth,2,5,poles));
    };
    for (double c : {0.,.5}) {
        Body a=patch(false,0), b=patch(true,c);
        auto pair=sewSheets({&a,&b},1e-8,false);
        object.forgeBody=std::make_shared<const Body>(std::move(pair.body));
        auto joint=analyzeJoints(object,.1,.001,-1,true);
        const auto text=joint.report.join(' ');
        bool ok=false;
        const double jump=text.section("trasversale ",1).section(' ',0,0).toDouble(&ok);
        require(text.contains("regolare nei campioni") && ok && near(jump,6*c),
                "geometric rate independent of UV speed and orientation");
    }
}

static void testPrincipalAndJointAnalysis() {
    ExtrusionObject object;
    object.forgeBody = std::make_shared<Body>(makeCylinder(Frame3{},10,8));
    auto cylinder = analyzePrincipalLines(object,4);
    int axial = 0, circumferential = 0;
    for (qsizetype i=0; i+1<cylinder.lines.size(); i+=2) {
        const auto a = cylinder.lines[i].position, b = cylinder.lines[i+1].position;
        require(std::abs(std::hypot(a.x(),a.y())-10)<1e-5, "principal line on cylinder");
        const auto v = b-a;
        if (std::abs(v.z()) < 1e-5) ++circumferential;
        else if (std::hypot(v.x(),v.y()) < 1e-5) ++axial;
        else require(false,"principal lines do not spiral on a cylinder");
    }
    require(axial>40 && circumferential>40,"both cylinder directions");
    for (auto id : object.forgeBody->faces())
        if (object.forgeBody->face(id).surface->type()==SurfaceType::Plane)
            require(analyzePrincipalLines(object,4,{id.index}).lines.isEmpty(),"skip plane and filter local patch");
    object.forgeBody = std::make_shared<Body>(makeSphere(Frame3{},3));
    require(analyzePrincipalLines(object,4).lines.isEmpty(),"no privileged directions on sphere");
    // z = (u+v)^2. In proiezione XY le due direzioni sono diagonali,
    // a differenza dei pettini lungo le isoparametriche U e V.
    std::vector<Vec3> poles;
    for(int i=0;i<3;++i) for(int j=0;j<3;++j)
        poles.emplace_back(i*.5,j*.5,(i==2)+(j==2)+i*j*.5);
    const std::vector<double> knots{0,0,0,1,1,1};
    auto diagonal = std::make_shared<const BSplineSurface>(2,2,knots,knots,3,3,poles);
    object.forgeBody = std::make_shared<Body>(analysisSheet(diagonal,true));
    const auto curved = analyzePrincipalLines(object,5);
    require(curved.lines.size()>80,"trimmed principal lines");
    for (qsizetype i=0;i+1<curved.lines.size();i+=2) {
        const auto a = curved.lines[i].position, b = curved.lines[i+1].position;
        const auto m = (a+b)*.5f;
        require(std::abs(std::abs(a.x()-b.x())-std::abs(a.y()-b.y()))<1e-5, "eigenvector on oblique grid");
        require(m.x()<=.35001 || m.x()>=.64999 || m.y()<=.35001 || m.y()>=.64999, "no line across hole");
    }

    // A densità 10 alcuni semi cadono sul bordo del foro (.35 e .65).
    const auto onTrim = analyzePrincipalLines(object,10);
    require(!onTrim.lines.isEmpty(), "traces survive seeds on trim");
    for (qsizetype i=0;i+1<onTrim.lines.size();i+=2) {
        const auto m = .5f*(onTrim.lines[i].position+onTrim.lines[i+1].position);
        require(m.x()<=.35001 || m.x()>=.64999 || m.y()<=.35001 || m.y()>=.64999, "no seed into hole");
    }

    // Stesso difetto G2 prima sul campione centrale e poi fra due
    // posizioni della vecchia griglia. L'edge 3D non contiene nodi.
    for (double c : {.25, .5, 33./64.}) {
        Body a = analysisSheet(jointPatch(false,c)), b = analysisSheet(jointPatch(true,c));
        auto pair = sewSheets({&a,&b},1e-8,false);
        require(pair.freeEdges==6,"two joined spline patches");
        for (auto id : pair.body.edges()) {
            auto &edge = pair.body.edge(id);
            if (!edge.forward.valid() || !edge.backward.valid()) continue;
            const auto p=edge.curve->point(edge.range.lo), q=edge.curve->point(edge.range.hi);
            edge.curve=std::make_shared<BSplineCurve<3>>(1,
                std::vector<double>{edge.range.lo,edge.range.lo,edge.range.hi,edge.range.hi},std::vector<Vec3>{p,q});
        }
        object.forgeBody=std::make_shared<Body>(std::move(pair.body));
        auto j=analyzeShape(object,3,1,.1,.001);
        const auto report=j.report.join(' ');
        const auto preview=analyzePreviewJoints(object);
        require(!preview.lines.isEmpty() && preview.report.join(' ').contains(c==.25 ? "Entro soglia 1" : "Salti G2 1"),
                "common edge in preview");
        require(analyzePreviewJoints(object,{0}).lines.isEmpty(),"do not show joints to hidden faces");
        if (c==.25) require(report.contains("regolare nei campioni"),"planar control");
        else {
            require(report.contains("salto di curvatura") && report.contains("G2 0.02"),"narrow G2 defect");
            require(report.contains(c==.5 ? "in (32," : "in (33,"),"location of peak");
        }
    }
    // C1 nel nodo semplice di una quadratica. Curvatura nulla da
    // sinistra, 2 mm^-1 da destra, senza giunzione topologica.
    poles.clear();
    for (double x : {0.,.25,.75,1.}) for (double y : {0.,1.})
        poles.emplace_back(x,y,x==1. ? .25 : 0.);
    const auto seam=std::make_shared<const BSplineSurface>(2,1,std::vector<double>{0,0,0,.5,1,1,1},
        std::vector<double>{0,0,1,1},4,2,poles);
    object.forgeBody=std::make_shared<Body>(analysisSheet(seam));
    const auto internal=analyzeShape(object,3,1,.1,.001).report.join(' ');
    require(internal.contains("U=0.5") && internal.contains("salto di curvatura") && internal.contains("G2 2 "),
            "G2 break inside single face");
    object.forgeBody=std::make_shared<Body>(analysisSheet(seam,true));
    const auto split = analyzeShape(object,3,1,.1,.001);
    int parts = 0;
    for (const auto &border : split.borders) if (border.color.y()==.65f) {
        ++parts;
        require(!border.points.isEmpty(), "nonempty trimmed joint");
        const auto a=border.points.front().y(), b=border.points.back().y();
        require((std::abs(a)<1e-6 && std::abs(b-.35)<1e-6) ||
                (std::abs(a-.65)<1e-6 && std::abs(b-1.)<1e-6), "exact trimmed seam ends");
    }
    require(parts==2, "internal joint split by hole");
    Body noTrim = analysisSheet(seam,true);
    const auto face = noTrim.faces().front();
    noTrim.fin(noTrim.loop(noTrim.face(face).loops.front()).first).pcurve.reset();
    object.forgeBody=std::make_shared<Body>(std::move(noTrim));
    const auto missing = analyzeShape(object,3,1,.1,.001).report.join(' ');
    require(missing.contains("incompleta",Qt::CaseInsensitive) && !missing.contains("regolare nei campioni"),
            "missing trim cannot validate joint");
}

static void testDraftAnalysis() {
    ExtrusionObject object;
    DraftAnalysisOptions options;
    const auto &legend = draftAnalysisLegend();
    const auto count = [&](const ShapeAnalysis &analysis, int category) {
        return std::count_if(analysis.triangles.begin(), analysis.triangles.end(),
                             [&](const OverlayVertex &vertex) { return vertex.color == legend[category].color; });
    };
    object.forgeBody = std::make_shared<Body>(makeCylinder(Frame3{}, 5, 12));
    auto analysis = analyzeDraft(object, options);
    require(count(analysis, 0) > 0 && count(analysis, 1) > 0 && count(analysis, 2) > 0,
            "axial cylinder: opposite caps and neutral wall");
    require(count(analysis, 3) == 0 && count(analysis, 4) == 0 && count(analysis, 5) == 0,
            "axial cylinder: no false undercuts or unknown samples at rim");
    options.direction = {0, 0, -2};
    const auto reverse = analyzeDraft(object, options);
    require(reverse.triangles.size() == analysis.triangles.size(), "reverse preserves sampling");
    for (qsizetype i = 0; i < reverse.triangles.size(); ++i) {
        const auto color = analysis.triangles[i].color;
        const auto expected = color == legend[0].color ? legend[1].color :
                              color == legend[1].color ? legend[0].color : color;
        require(reverse.triangles[i].color == expected, "reverse flips only signed classes");
    }

    // Sezione I estrusa lungo -Y: flange sopra e sotto l'anima lungo Z.
    const Frame3 vertical({}, {0, -1, 0}, {1, 0, 0});
    object.forgeBody = std::make_shared<Body>(makePrism(vertical,
        {{0, 0}, {8, 0}, {8, 2}, {5, 2}, {5, 8}, {8, 8}, {8, 10}, {0, 10},
         {0, 8}, {3, 8}, {3, 2}, {0, 2}}, {}, 5));
    options.direction = {0, 0, 1};
    analysis = analyzeDraft(object, options);
    require(count(analysis, 4) > 0 && count(analysis, 0) > 0 && count(analysis, 1) > 0
            && count(analysis, 2) > 0 && count(analysis, 5) == 0, "I beam blocked flange faces, free ends and neutral walls");
    for (const auto &vertex : analysis.triangles) {
        if (vertex.color != legend[4].color) continue;
        require(vertex.position.z() >= 2 - 1e-5 && vertex.position.z() <= 8 + 1e-5,
                "only the inner flange and web samples are blocked");
    }
    options.direction = {0, 1, 0};
    require(count(analyzeDraft(object, options), 4) == 0, "I extrusion clears along its own axis");

    // La lamina è quasi parallela al tiro e ha sformo di 1°.
    ProfileLoop chain;
    chain.segments.push_back({std::make_shared<Line<2>>(Vec2(0, 0), Vec2(1, 0)), {0, 10}});
    const double radians = kPi / 180;
    const Frame3 tilted({}, {0, -std::cos(radians), std::sin(radians)}, {1, 0, 0});
    object.forgeBody = std::make_shared<Body>(makeSheetExtrusion(tilted, {chain}, 5));
    options.direction = {0, 1, 0};
    analysis = analyzeDraft(object, options);
    require(!analysis.triangles.isEmpty() && count(analysis, 3) == analysis.triangles.size(),
            "tilted sheet below 2 degree minimum");
    options.neutralTolerance = 1.1;
    analysis = analyzeDraft(object, options);
    require(!analysis.triangles.isEmpty() && count(analysis, 2) == analysis.triangles.size(), "neutral tolerance configurable");

    options.direction = {};
    bool invalid = false;
    try { analyzeDraft(object, options); } catch (const std::invalid_argument &) { invalid = true; }
    require(invalid, "zero draw direction rejected");
}

int main() {
    try {
        testPrincipalAndJointAnalysis();
        testSectionComb();
        testTransverseVariation();
        testConstructionSections();
        testDraftAnalysis();
        SurfaceCurvature k;
        Plane plane(Frame3{});
        require(surfaceCurvature(plane,0,0,k) && near(k.minimum,0) && near(k.maximum,0),"plane");
        Saddle saddle;
        require(surfaceCurvature(saddle,0,0,k) && near(k.minimum,-1) && near(k.maximum,1),"saddle principal curvature");
        CylindricalSurface cylinder(Frame3{},10);
        require(surfaceCurvature(cylinder,.6,2,k) && near(k.minimum,-.1) && near(k.maximum,0),"cylinder");
        SphericalSurface sphere(Frame3{},5);
        require(surfaceCurvature(sphere,.6,.3,k) && near(k.minimum,-.2) && near(k.maximum,-.2),"sphere");
        double tensorNorm=0; for(auto &row:k.tensor) for(double v:row) tensorNorm+=v*v;
        require(near(tensorNorm,.08),"world tensor rotation invariance");
        ConicalSurface cone(Frame3{},.4,0);
        require(!surfaceCurvature(cone,0,0,k),"singular cone");
        Circle<3> circle(Vec3{},Vec3(1,0,0),Vec3(0,1,0),10);
        Vec3 p,c;
        require(curveCurvature(circle,0,p,c) && near(norm(c),.1) && c.x()<0,"circle curvature");
        Line<3> line(Vec3{},Vec3(1,0,0));
        require(curveCurvature(line,1,p,c) && near(norm(c),0),"line curvature");
        Inflection inflection;
        require(curveCurvature(inflection,0,p,c) && near(norm(c),0),"zero at inflection");
        require(curveCurvature(inflection,-.2,p,c) && c.y()<0,"left of inflection");
        require(curveCurvature(inflection,.2,p,c) && c.y()>0,"right of inflection");
        ExtrusionObject object;
        object.curve=std::make_shared<Circle<3>>(circle);
        auto comb=analyzeShape(object,4,100,.1,.001);
        require(!comb.lines.empty(),"comb");
        require(near((comb.lines[1].position-comb.lines[0].position).length(),10),"comb scale");
        const auto automatic=analyzeShape(object,4,0,.1,.001);
        require((automatic.lines[1].position-automatic.lines[0].position).length()<5,"automatic comb bounded");
        require(automatic.lines[1].position.length()>automatic.lines[0].position.length(),"comb outside bend");
        object.curve.reset(); object.forgeBody=std::make_shared<Body>(makeBox(Frame3{},10,20,30));
        auto joins=analyzeShape(object,3,1,.1,.001);
        require(joins.borders.size()==12,"box edges");
        for(const auto &b:joins.borders) require(b.color.x()>.9 && b.color.y()<.2,"box sharp boundaries");
        const auto box=object.forgeBody;
        ProfileLoop chain;
        chain.segments.push_back({std::make_shared<Line<2>>(Vec2(0,0),Vec2(1,0)),{0,10}});
        chain.segments.push_back({std::make_shared<Circle<2>>(Vec2(10,10),Vec2(1,0),Vec2(0,1),10),{-kHalfPi,0}});
        object.forgeBody=std::make_shared<Body>(makeSheetExtrusion(Frame3{}, {chain},5));
        joins=analyzeShape(object,3,1,.1,.001);
        int amber=0,gray=0;
        for(const auto &border:joins.borders) { amber+=border.color.x()==1 && border.color.y()>.6; gray+=border.color.x()==.5f; }
        require(amber==1 && gray==6,"tangent plane-cylinder is curvature jump, free borders gray");
        chain.segments[1]={std::make_shared<Line<2>>(Vec2(10,0),Vec2(1,0)),{0,10}};
        object.forgeBody=std::make_shared<Body>(makeSheetExtrusion(Frame3{}, {chain},5));
        joins=analyzeShape(object,3,1,.1,.001);
        int green=0;
        for(const auto &border:joins.borders) green+=border.color.y()>.85f;
        require(green==1,"coplanar joined faces green");
        object.forgeBody=box;
        Body smooth=*object.forgeBody;
        for(auto id:smooth.faces()) smooth.face(id).surface=std::make_shared<Plane>(Frame3{});
        object.forgeBody=std::make_shared<Body>(smooth);
        object.display.vertices={{0,0,0},{1,0,0},{0,1,0}};
        object.display.triangleFaces={smooth.faces().front().index};
        auto map=analyzeShape(object,1,.1,.1,.001);
        require(map.triangles.size()==3 && map.triangles[0].color.z()==1,"plane curvature map");
        object.display.triangleFaces={-1};
        map=analyzeShape(object,1,.1,.1,.001);
        require(map.triangles[0].color.x()==.5f,"unknown face gray");
        // Curvatura normale della superficie e curvatura della curva UV non coincidono sempre.
        require(surfaceIsoCurvature(cylinder,.3,2,true,true,p,c) && near(norm(c),.1),"cylinder U direction normal curvature");
        require(surfaceIsoCurvature(cylinder,.3,2,false,true,p,c) && near(norm(c),0),"cylinder V direction straight");
        require(surfaceIsoCurvature(sphere,.3,kPi/3,true,true,p,c) && near(norm(c),.2),"sphere normal curvature constant");
        require(surfaceIsoCurvature(sphere,.3,kPi/3,true,false,p,c) && near(norm(c),.4),"sphere latitude curve curvature");
        require(!surfaceIsoCurvature(cone,0,0,true,true,p,c),"singular surface comb omitted");
        object.forgeBody=std::make_shared<Body>(makeCylinder(Frame3{},10,8));
        SurfaceCombOptions options; options.uLines=3; options.vLines=4; options.samples=12;
        const auto grid=analyzeSurfaceComb(object,0,options);
        require(!grid.grid.empty() && !grid.lines.empty(),"surface UV grid and teeth");
        for(const auto &vertex:grid.lines) require(std::isfinite(vertex.position.x()) && std::isfinite(vertex.position.y()) && std::isfinite(vertex.position.z()),"finite surface comb");
        for(qsizetype i=0;i+1<grid.grid.size();i+=2)
            require((grid.grid[i+1].position-grid.grid[i].position).length()>1e-6f,"no collapsed grid intervals at periodic seam");
        options.uLines=0; options.vLines=1; options.samples=32;
        const auto singleRing=analyzeSurfaceComb(object,0,options);
        int ringSegments=0;
        for(qsizetype i=0;i+1<singleRing.grid.size();i+=2) {
            const auto a=singleRing.grid[i].position;
            if(a.z()>1e-5 && a.z()<8-1e-5) ++ringSegments;
        }
        require(ringSegments>=30 && ringSegments<=40,"uniform tooth density across periodic pieces");
        options.uLines=0; options.vLines=0;
        const auto empty=analyzeSurfaceComb(object,0,options);
        require(empty.grid.empty() && empty.lines.empty(),"both UV families disabled");
        options.uLines=5; options.vLines=5;
        object.forgeBody=std::make_shared<Body>(makePrism(Frame3{},{{0,0},{10,0},{10,10},{0,10}},
            {{{3,3},{7,3},{7,7},{3,7}}},2));
        const auto perforated=analyzeSurfaceComb(object,1,options);
        require(!perforated.grid.empty(),"trimmed face grid");
        int capSegments=0;
        for(qsizetype i=0;i+1<perforated.grid.size();i+=2) {
            const auto a=perforated.grid[i].position, b=perforated.grid[i+1].position;
            if(std::abs(a.z()-2)<1e-5 && std::abs(b.z()-2)<1e-5) {
                ++capSegments; const auto mid=(a+b)*.5f;
                require(!(mid.x()>3.00001 && mid.x()<6.99999 && mid.y()>3.00001 && mid.y()<6.99999),"UV grid does not bridge hole");
            }
        }
        require(capSegments>0,"grid on cap with hole");
        object.forgeBody=std::make_shared<Body>(makeCylinder(Frame3{},10,8));
        object.display={};
        int cap=-1;
        for(const auto &fm:tessellate(*object.forgeBody,{}).faces) {
            if(object.forgeBody->face(fm.face).surface->type()==SurfaceType::Plane) cap=fm.face.index;
            for(const auto &tri:fm.triangles) {
                for(int index:tri) {
                    const auto p=fm.points[index],n=fm.normals[index];
                    object.display.vertices.append({float(p.x()),float(p.y()),float(p.z())});
                    object.display.normals.append({float(n.x()),float(n.y()),float(n.z())});
                }
                object.display.triangleFaces.append(fm.face.index);
            }
        }
        require(cap>=0,"cap face available");
        const auto faceDisplay=analysisFaceDisplay(object.display,cap);
        require(!faceDisplay.vertices.empty() && faceDisplay.vertices.size()<object.display.vertices.size(),"single face display filtering");
        const auto faceMap=analyzeShape(object,1,.1,.1,.001,cap);
        require(faceMap.triangles.size()==faceDisplay.vertices.size(),"curvature map face filtering");
        const auto faceJoins=analyzeShape(object,3,1,.1,.001,cap);
        require(faceJoins.borders.size()==1 && faceJoins.borders[0].color.x()==1,"single cap edge evaluated against adjacent cylinder");
        const auto faceComb=analyzeShape(object,4,1,.1,.001,cap);
        require(!faceComb.lines.empty(),"face boundary comb");
        options.faceId=cap; options.uLines=3; options.vLines=3;
        const auto faceGrid=analyzeSurfaceComb(object,1,options);
        require(!faceGrid.grid.empty(),"single face UV grid");
        const auto surface=object.forgeBody->face(FaceId(cap)).surface;
        const Vec3 origin=surface->point(0,0),normal=surface->normal(0,0);
        for(const auto &v:faceGrid.grid) require(std::abs(dot(Vec3(v.position.x(),v.position.y(),v.position.z())-origin,normal))<1e-5,"UV points confined to selected cap");
        bool rejected=false;
        try { analyzeShape(object,1,1,.1,.001,999999); } catch(const std::invalid_argument &) { rejected=true; }
        require(rejected,"invalid face rejected");
        std::cout<<"Shape analysis: PASS\n";
    } catch(const std::exception &e) { std::cerr<<e.what()<<'\n'; return 1; }
}

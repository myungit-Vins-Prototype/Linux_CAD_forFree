#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_boolean.h"
#include "fk_draft.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_shell.h"
#include "fk_step.h"
#include "fk_surface_tools.h"
#include "fk_tessellate.h"
#include "fk_test.h"
#include "fk_transform.h"
#include <algorithm>
#include <cmath>

using namespace ForgeCad::Kernel;
namespace {
const auto turn = Transform3::rotation(Vec3(12,-23,7), Vec3(1,2,.3), .42);

Body inPose(const Body &b, bool rotated) {
    return rotated ? readBodyBinary(writeBodyBinary(transformBody(b,turn))) : b;
}

Body elbow(double x, double y, double a, double c, double h) {
    return makePrism(Frame3(), {Vec2(),Vec2(x,0),Vec2(x,c),Vec2(a,c),Vec2(a,y),Vec2(0,y)}, {}, h);
}

Body circular(double x, double y, double h, double r, bool boss) {
    const Frame3 axis(Vec3(x/2,y/2,h*(boss ? .25 : .4)),Vec3(0,0,1),Vec3(1,0,0));
    return booleanOperation(makeBox(Frame3(),x,y,boss ? h*.5 : h),makeCylinder(axis,r,boss ? h*.75 : h),
                            boss ? BooleanOperation::Unite : BooleanOperation::Subtract);
}

// Le quote complete conservano le tangenze della sonda esterna. Ogni
// lavorazione deve riuscire in entrambe le pose, con le stesse facce.
void chain(const Body &base, const char *order, const std::vector<EdgeId> &edges,
           double r, double t=0., int openFace=-1, double angle=0.,
           const Transform3 &placement=turn) {
    Body local = base, rotated = readBodyBinary(writeBodyBinary(transformBody(base,placement)));
    for (; *order; ++order) {
        if (*order=='D' && local.shells().size()==2) {
            // Seme 10514, lo sformo richiede un solo guscio. Conserva lo
            // stadio di rifiuto e gli operandi in entrambe le pose.
            for (const auto *b : {&local,&rotated}) {
                const auto before=writeBodyBinary(*b);
                const Vec3 up=b==&local ? Vec3(0,0,1) : placement.applyToVector(Vec3(0,0,1));
                bool rejected=false;
                try {
                    (void)draftFaces(*b,draftSideFaces(*b,up),b==&local ? Vec3() : placement.applyToPoint(Vec3()),up,angle);
                } catch (const std::domain_error &error) {
                    rejected=std::string(error.what()).find("unico corpo connesso")!=std::string::npos;
                }
                FK_CHECK(rejected && before==writeBodyBinary(*b));
            }
            return;
        }
        auto apply=[&](const Body &b, bool posed) {
            const Vec3 up = posed ? placement.applyToVector(Vec3(0,0,1)) : Vec3(0,0,1);
            if (*order=='D')
                return draftFaces(b,draftSideFaces(b,up),posed?placement.applyToPoint(Vec3()):Vec3(),up,angle);
            if (*order=='R') return blendEdges(b,edges,r,false);
            std::vector<FaceId> remove;
            if (openFace>=0) remove.push_back(FaceId{openFace});
            return shellBody(b,remove,t);
        };
        local=apply(local,false);
        rotated=apply(rotated,true);
        FK_CHECK(checkBody(local,{true,true,true}).empty());
        FK_CHECK(checkBody(rotated,{true,true,true}).empty());
        FK_CHECK(local.faces().size()==rotated.faces().size());
        const auto a=massProperties(local,1e-9), b=massProperties(rotated,1e-9);
        FK_CHECK(a.volume>0.);
        FK_CHECK_NEAR(a.volume,b.volume,1e-6*a.volume);
        FK_CHECK_NEAR(a.area,b.area,1e-6*a.area);
        FK_CHECK(norm(placement.applyToPoint(a.centroid)-b.centroid)<1e-6);
    }
}
} // namespace

// Successi recuperati dalla stessa correzione in entrambe le pose.
FK_TEST(ExtendedPose531) {
    chain(makeBox(Frame3(),33.79615917801857,26.289372090250254,19.679132267832756),
          "SR", {EdgeId{15},EdgeId{12},EdgeId{7},EdgeId{4}}, 2.9610814460087567,2.1884368536993861,0);
}
FK_TEST(ExtendedPose10743) {
    chain(circular(29.806149560026824,22.226293166168034,26.680487845093012,5.682194113265723,true),
          "RS", {EdgeId{13},EdgeId{9},EdgeId{7}}, .51237406998407098,2.1386575722135603,6);
}
FK_TEST(ExtendedPose6232) {
    chain(circular(38.725088457576931, 30.660599572584033, 29.304352447390556, 5.6946158094797283, false),
          "SR", {EdgeId{26}, EdgeId{8}}, 0.85629665195010607, 1.3460806445218623, 0);
}
FK_TEST(ExtendedPose6340) {
    chain(elbow(39.20630085747689, 39.88756412640214, 20.459302401080475, 23.432724476451646, 27.165131848305464),
          "RS", {EdgeId{4}, EdgeId{12}, EdgeId{10}, EdgeId{1}}, 2.5150739086791871, 2.418225318659097);
}
FK_TEST(ExtendedPose6450) {
    chain(elbow(26.003302033059299, 28.737795618362725, 13.213656038723864, 17.817763236472203, 19.229862682521343),
          "RS", {EdgeId{14}, EdgeId{15}, EdgeId{17}}, 2.4685127550736068, 2.3850157461129129);
}
FK_TEST(ExtendedPose6889) {
    chain(elbow(31.434096675366163, 35.256986240856349, 15.377030224101965, 21.378245889689939, 23.219903971999884),
          "DSR", {EdgeId{15}, EdgeId{1}, EdgeId{12}, EdgeId{14}}, 2.9939062987687066, 0.8193959966301918, 0, 0.047146647948208616);
}
FK_TEST(ExtendedPose9000) {
    chain(circular(25.844496246427298, 22.303864485584199, 29.796911757439375, 5.6373198044020683, false),
          "SR", {EdgeId{13}, EdgeId{22}}, 0.66286011000629519, 0.52368985628709197);
}
FK_TEST(ExtendedPose9570) {
    chain(circular(37.95357184484601, 34.891106095165014, 14.394208692014217, 3.2057854011654854, false),
          "RS", {EdgeId{9}, EdgeId{10}}, 1.7304735972778873, 1.5047734063118696, 0);
}
FK_TEST(ExtendedPose9834) {
    chain(circular(20.924244937486947, 22.125171599909663, 19.51574717834592, 5.6467368139419705, true),
          "RS", {EdgeId{11}, EdgeId{2}}, 2.8176177376415579, 1.6920048259198666);
}
FK_TEST(ExtendedPose10062) {
    chain(makePrism(Frame3(), {{18.515315142827269,6.8660611701757226},{-5.7967894953889818,18.877418318640704},
        {-19.446994260879983,-3.4313415813795842},{10.045825796357427,-17.001208042372848}}, {}, 21.646875191479921),
          "RS", {EdgeId{5}, EdgeId{10}, EdgeId{7}}, 2.0059576862957331, 0.82110927673056722);
}
FK_TEST(ExtendedPose10514) {
    chain(makePrism(Frame3(), {{-15.149108626894845,17.56210033795616},{-14.417787719574646,-18.16728537077519},
        {22.55471824626937,-5.4044005496727614}}, {}, 14.787729892879725),
          "RSD", {EdgeId{6}, EdgeId{5}, EdgeId{2}, EdgeId{7}}, 1.4115151816047729, 0.69019369641318917, -1, 0.060142045273907624);
}
FK_TEST(ExtendedPose10801) {
    chain(elbow(32.880384265445173, 39.530507577583194, 20.825662445524141, 18.339338258409992, 29.807389844208956),
          "RS", {EdgeId{14}, EdgeId{15}, EdgeId{8}}, 1.1522103261435406, 2.4831841825507581, 0);
}
FK_TEST(ExtendedPose11409) {
    chain(circular(38.885539355687797, 28.629739028401673, 14.207379393279552, 5.1914812149479985, true),
          "RS", {EdgeId{2}}, 1.9265527741285042, 1.846364825963974);
}
FK_TEST(ExtendedPose11815) {
    chain(circular(27.836205642670393, 30.747616714797914, 17.948942344635725, 4.7365929849911481, false),
          "R", {EdgeId{13}, EdgeId{8}}, 0.4740423690760508);
}
FK_TEST(ExtendedPose11850) {
    chain(circular(37.596729430370033, 26.424076412804425, 26.304740313440561, 5.4876722451299429, false),
          "R", {EdgeId{3}, EdgeId{10}, EdgeId{13}}, 0.49988282185513527);
}

// Due coppie di spigoli verticali, due soglie di collasso distinte.
// La sezione della cavità perde (1-π/4)r² per ogni angolo ancora tondo.
FK_TEST(ExtendedMultipleCollapses) {
    Body base=makeBox(Frame3(),20,16,12);
    for (double x : {0.,20.}) {
        std::vector<EdgeId> edges;
        for (double y : {0.,16.}) edges.push_back(nearestEdge(base,Vec3(x,y,6),linearResolution()));
        base=blendEdges(base,edges,x==0.?1.:2.,false);
    }
    const double loss=2.*(1.-kPi/4);
    const double outer=(20.*16.-loss*5.)*12.;
    for (bool posed : {false,true}) {
        const Body b=inPose(base,posed);
        const auto tool=inPose(makeCylinder(Frame3(Vec3(10,8,-1),Vec3(0,0,1),Vec3(1,0,0)),1.,14.),posed);
        const auto before=writeBodyBinary(b);
        for (double t : {.8,1.,1.2,1.8,2.,2.2}) {
            const double a=std::max(0.,1.-t), c=std::max(0.,2.-t);
            const double cavity=((20.-2*t)*(16.-2*t)-loss*(a*a+c*c))*(12.-2*t);
            const auto hollow=shellBody(b,{},t);
            FK_CHECK(checkBody(hollow,{true,true,true}).empty());
            FK_CHECK_NEAR(massProperties(hollow).volume,outer-cavity,1e-6);
            const auto drilled=booleanOperation(hollow,tool,BooleanOperation::Subtract);
            FK_CHECK(checkBody(drilled,{true,true,true}).empty());
            FK_CHECK_NEAR(massProperties(drilled).volume,outer-cavity-2*t*kPi,1e-6);
            FK_CHECK(before==writeBodyBinary(b));
        }
    }
}

// Un giro completo di otto bordi tangenti con legge non costante.
// Il foro è interno alla zona piana, la perdita di volume è nota.
FK_TEST(ExtendedTangentProfile) {
    const Body box=makeBox(Frame3(),10,6,3);
    std::vector<EdgeId> vertical;
    for(double x:{0.,10.}) for(double y:{0.,6.})
        vertical.push_back(nearestEdge(box,Vec3(x,y,1.5),linearResolution()));
    const auto base=blendEdges(box,vertical,1.5,false);
    const auto edge=nearestEdge(base,Vec3(5,0,3),linearResolution());
    const auto top=blendTangentChain(base,edge);
    FK_CHECK(top.size()==8);
    BlendProfileSpec law;
    law.radii={.5,.7,.5,.6,.5};
    double volume=0.;
    for (bool posed:{false,true}) {
        const auto input=inPose(base,posed);
        const auto tool=inPose(makeCylinder(Frame3(Vec3(5,3,-1),Vec3(0,0,1),Vec3(1,0,0)),.7,5.),posed);
        const auto varied=blendProfileEdges(input,top,.7,law,false);
        FK_CHECK(checkBody(varied,{true,true,true}).empty());
        FK_CHECK(varied.faces().size()==18);
        const double current=massProperties(varied).volume;
        if(posed) FK_CHECK_NEAR(current,volume,1e-6);
        volume=current;
        const auto drilled=booleanOperation(varied,tool,BooleanOperation::Subtract);
        FK_CHECK(checkBody(drilled,{true,true,true}).empty());
        FK_CHECK_NEAR(massProperties(drilled).volume,current-3.*kPi*.7*.7,1e-6);
    }
}

// Nessun riferimento locale disponibile. Il pezzo e l'utensile passano
// separatamente dal codec STEP prima di raccordo, svuotamento e taglio.
FK_TEST(ExtendedPoseStep) {
    for (auto schema : {StepSchema::AP203, StepSchema::AP214, StepSchema::AP242}) {
        for (bool posed : {false,true}) {
            const Transform3 pose=posed ? turn : Transform3::translation(Vec3());
            ExchangeBody part, tool;
            part.name="base";
            part.body=transformBody(makeBox(Frame3(),20,16,12),pose);
            tool.name="tool";
            tool.body=transformBody(makeCylinder(Frame3({10,8,-1},{0,0,1},{1,0,0}),1.,14.),pose);
            StepWriteOptions options;
            options.schema=schema;
            const auto data=writeStep({part,tool},options);
            for (int threads : {1,4}) {
                const auto decoded=readStep(data,{threads});
                FK_CHECK(decoded.bodies.size()==2 && decoded.notes.empty());
                if (decoded.bodies.size()!=2) continue;
                const Body &b=decoded.bodies[0].body;
                const auto edge=nearestEdge(b,pose.applyToPoint(Vec3(0,0,6)),linearResolution());
                FK_CHECK(edge.valid());
                const auto rounded=blendEdges(b,{edge},2.,false);
                const auto hollow=shellBody(rounded,{},1.);
                const auto cut=booleanOperation(hollow,decoded.bodies[1].body,BooleanOperation::Subtract);
                for (auto result : {&rounded,&hollow,&cut})
                    FK_CHECK(checkBody(*result,{true,true,true}).empty());
                const double expected=12.*(320.-4.+kPi)-10.*(252.-1.+kPi/4)-2.*kPi;
                FK_CHECK(cut.faces().size()==16);
                FK_CHECK_NEAR(massProperties(cut).volume,expected,1e-6);
            }
        }
    }
}

// Seme 3272. Sul bordo aperto, la larghezza residua del ramo stretto
// è a - 2 h tan(α) - 2 t / cos(α). A zero il ramo non è più aperto.
FK_TEST(ExtendedPose3272) {
    const double x=25.361849847249687, y=36.679465407505631;
    const double a=9.7430576438111576, c=21.883796125937788, h=25.837416339665651;
    const double angle=.13803717106141752;
    const double limit=.5*a*std::cos(angle)-h*std::sin(angle);
    const auto volume=[&](double t) {
        const auto area=[&](double z) {
            const double d=2*(z*std::tan(angle)+t/std::cos(angle));
            return (a-d)*(y-d)+(x-a)*(c-d);
        };
        // Simpson è esatto per la sezione quadratica. Il fondo sale di t.
        return (h-t)/6.*(area(t)+4.*area((h+t)/2.)+area(h));
    };
    for (bool posed : {false,true}) {
        const auto base=inPose(elbow(x,y,a,c,h),posed);
        const Vec3 up=posed ? turn.applyToVector(Vec3(0,0,1)) : Vec3(0,0,1);
        const auto body=draftFaces(base,draftSideFaces(base,up),posed ? turn.applyToPoint(Vec3()) : Vec3(),up,angle);
        const auto original=writeBodyBinary(body);
        FK_CHECK_NEAR(massProperties(body).volume,volume(0.),1e-6);
        for (double t : {limit-.1,limit-.001,limit-.0001}) {
            const auto hollow=shellBody(body,{FaceId{0}},t);
            FK_CHECK(checkBody(hollow,{true,true,true}).empty());
            FK_CHECK_NEAR(massProperties(hollow).volume,volume(0.)-volume(t),1e-6);
        }
        for (double t : {limit,limit+.0001,2.3878429341129959}) {
            bool refused=false;
            try { (void)shellBody(body,{FaceId{0}},t); }
            catch (const std::domain_error &) { refused=true; }
            FK_CHECK(refused && writeBodyBinary(body)==original);
        }
    }
}

static void checkPeriodicMesh(const Body &body) {
    const auto mass = massProperties(body,1e-9);
    for (double d : {.01,.005}) {
        TessellationOptions options;
        options.deflection = d;
        const auto mesh = tessellate(body,options);
        FK_CHECK(mesh.failedFaces == 0 && mesh.faces.size() == body.faces().size());
        double volume = 0., world = 0.;
        for (const auto &f : mesh.faces) {
            double area = 0.;
            for (const auto &t : f.triangles) {
                const auto &a = f.points[t[0]];
                const auto n = cross(f.points[t[1]]-a,f.points[t[2]]-a);
                area += .5*norm(n);
                volume += dot(a-mass.centroid,n)/6.;
                world += dot(a,n)/6.;
            }
            const double exact = faceArea(body,f.face);
            FK_CHECK(std::abs(area-exact) < .01*exact);
        }
        FK_CHECK(std::abs(world-mass.volume) < .01*mass.volume);
        FK_CHECK(std::abs(volume-mass.volume) < .01*mass.volume);
    }
}

// 22933. Il meridiano della cucitura ha più campioni anche se la
// faccia del raccordo è delimitata da due soli anelli completi.
FK_TEST(ExtendedPoseTorusMesh) {
    const auto base = circular(20.610176650807261,37.118385755456984,22.004832278937101,4.276248131878674,false);
    for (double scale : {1.,.97,1.02}) {
        const auto pose = Transform3::rotation(Vec3(4000,2500,-3000)*scale,Vec3(.8,.6,-.2),2.9);
        const auto input = readBodyBinary(writeBodyBinary(transformBody(base,pose)));
        const auto round = blendEdges(input,{EdgeId{7},EdgeId{13}},1.0096310986205936,false);
        const auto body = shellBody(round,{FaceId{0}},1.9246255443431437);
        FK_CHECK_NEAR(massProperties(body,1e-9).volume,6638.849151,.001);
        FK_CHECK(body.face(FaceId{18}).surface->type()==SurfaceType::Torus);
        FK_CHECK_NEAR(faceArea(body,FaceId{18}),148.698,.001);
        checkPeriodicMesh(body);
    }
}

// Semi 972 e 2009. Le aree locali scoprono triangoli ripiegati anche
// quando i contributi di volume di due facce si compensano.
FK_TEST(ExtendedPoseCylinderMesh) {
    const auto pose = Transform3::rotation(Vec3(-310,95,41),Vec3(-.7,.4,1),2.13);
    struct Boss { double x, y, halfHeight, radius, wall; };
    for (const Boss &b : {
        Boss{39.866329105570912,25.565010099671781,14.244415123015642,4.6316912574693561,1.3667609430849552},
        Boss{21.204516859725118,26.740618110634387,13.962795067578554,3.467291348380968,.58060325542464852}}) {
        const Body base = circular(b.x,b.y,2*b.halfHeight,b.radius,true);
        const Body body = shellBody(readBodyBinary(writeBodyBinary(transformBody(base,pose))),{},b.wall);
        checkPeriodicMesh(body);
    }
}

FK_TEST(ExtendedPoseRemote) {
    const auto far=Transform3::rotation(Vec3(-310,95,41),Vec3(-.7,.4,1),2.13);
    // 255, 260 e 5355. La posa lontana amplifica la cancellazione nelle tangenze.
    chain(makeBox(Frame3(),29.278730391524732,26.800847840495408,17.56856619939208),
          "DRS",{EdgeId{4},EdgeId{0}},1.5316542786313223,1.0171850556507707,0,-.11060761689895843,far);
    chain(circular(21.93223481066525,21.212654779665172,2*8.7406347878277302,3.7780030597932637,true),
          "RS",{EdgeId{3},EdgeId{4},EdgeId{10}},2.0211929951794447,1.8646133174188435,6,0.,far);
    chain(circular(22.717769090086222,34.074357938952744,2*13.562031298875809,5.7916142523754388,true),
          "DRS",{EdgeId{4},EdgeId{2},EdgeId{1}},1.2228616144973785,.61574669787660241,6,-.016285666769231339,far);
    // 4181. Le basi del raccordo interno non hanno lo stesso intervallo.
    chain(makeBox(Frame3(),32.211366654373705,36.265808767639101,26.860851481556892),
          "SRD",{EdgeId{21}},.57517974860966214,2.0240552965551615,0,-.12409045822389465,far);
    // 17772. Due circonferenze complete con cuciture diverse.
    chain(circular(26.92943484056741,32.817496540956199,28.070773977786303,4.7397607290185988,false),
          "DRS",{EdgeId{12},EdgeId{4},EdgeId{13}},.48991753568407148,1.6047734250314534,0,-.12756547245790018);
}

FK_TEST(ExtendedPoseConicalOffsets) {
    // 116, 2749. L'offset può esaurire il raccordo anche solo a una delle due estremità.
    chain(circular(27.503372677601874,31.537701762281358,19.579318508505821,5.7859304293524474,false),
          "RDS",{EdgeId{10}},.30672708016354588,1.7405037633143365,0,.11134056506728685);
    chain(makeBox(Frame3(),21.341523113660514,33.711251765489578,17.759117607027292),
          "RDS",{EdgeId{4}},1.413103977427818,2.4815393001772463,-1,-.082581177866229608);
    // 461, 1624 e 11954. Raccordo concavo, poi tasca e collo cavo con apice interno.
    chain(elbow(26.993214045651257,31.507545229978859,10.285574188220863,18.956373100873961,29.29102548211813),
          "RD",{EdgeId{9},EdgeId{7}},1.4654404178028928,0.,-1,-.12976455282794827);
    chain(makeBox(Frame3(),33.072708579711616,27.449080841615796,18.838852256536484),
          "RSD",{EdgeId{6}},2.539159321063198,1.4712505610659719,0,-.059728281570417131);
    chain(circular(26.767690400592983,27.218664838001132,2*12.372059382498264,4.7536227924283594,true),
          "SRD",{EdgeId{12},EdgeId{24}},.9818718389840797,1.1491025844588876,6,-.11850428149149707);
}

FK_TEST(ExtendedPoseConcaveApex) {
    // 4008 e 11526. L'apice del raccordo concavo si sposta, quello
    // convesso può rientrare fra i piani della cavità.
    chain(elbow(32.209483925253153,32.449507717974484,14.706837363486628,19.796460638699578,25.369575675576925),
          "RDS",{EdgeId{8},EdgeId{9}},.66462882841005921,.96122453268617392,16,-.066787331966295715);
    chain(elbow(25.43292619753629,32.142612491734326,16.124688929967729,14.972367581262562,24.576613046228886),
          "RDS",{EdgeId{9},EdgeId{7}},.43111597057431938,2.4609167701564729,16,-.097113609455575206);
}

// La proiezione XY resta la stessa sui due lati, anche a peso variabile.
// B_1^4 ha massimo 27/64 a un quarto della campata. B_3^4 è speculare.
// La distanza minima fra i grafici si calcola senza proiettare né triangolare.
namespace {
Body freeformWalls(double depth, double weight, bool both, int i, int j, bool split, bool group=false) {
    Body box=makeBox(Frame3(),20,20,1);
    for (int k=0;k<=(both?1:0);++k) {
        const int n=split?9:5;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        std::vector<double> u(5,0.);
        if (split) u.insert(u.end(),4,4.);
        u.insert(u.end(),5,20.);
        auto v=u;
        if (k) for (int c=0;c<n+5;++c) v[c]=-u[n+4-c];
        const auto coord=[split](int a) { return !split ? 5*a : a<=4 ? a : 4+4*(a-4); };
        for (int a=0;a<n;++a)
            for (int c=0;c<n;++c) {
                const int b=k?n-1-c:c;
                const bool changed=(a==i || (group && a==2)) && (b==j || (group && b==2));
                const double dz=changed ? depth/(both?2:1) : 0.;
                poles.emplace_back(coord(a),coord(b),k ? dz : 1.-dz);
                weights.push_back(changed ? weight : 1.);
            }
        box.face(FaceId{k}).surface=std::make_shared<BSplineSurface>(4,4,u,v,n,n,poles,weights);
    }
    return box;
}
}

FK_TEST(ExtendedPoseFreeformInterference) {
    // Quattro poli contigui: (B1+B2)'=4(B0³-B2³) si annulla a
    // t=1/(1+√3), fra due campioni. Invertendo l'indice si usa 1-t.
    const double t=1./(1.+std::sqrt(3.));
    const double f=4*t*std::pow(1.-t,3)+6*t*t*std::pow(1.-t,2);
    const auto far=Transform3::rotation(Vec3(-310,95,41),Vec3(-.7,.4,1),2.13);
    for (bool group : {false,true}) {
        const double peak=group ? f*f : 729./4096.;
        for (bool both : {false,true})
            for (double weight : {1.,2.})
                for (bool split : {false,true})
                    for (int i : {1,3})
                        for (double ratio : {.999,1.,1.001,1.3}) {
                            const double threshold=(1.+(weight-1.)*peak)/(weight*peak);
                            const auto source=freeformWalls(ratio*threshold,weight,both,i,4-i,split,group);
                            for (const auto &pose : {Transform3(),turn,far}) {
                                const Body part=readBodyBinary(writeBodyBinary(transformBody(source,pose)));
                                const auto saved=writeBodyBinary(part);
                                FK_CHECK(checkBody(part,{true,true}).empty());
                                const auto issues=checkBody(part,{true,true,true});
                                if (ratio>1.) {
                                    FK_CHECK(issues.size()==1 && issues.front().code==CheckCode::FaceCrossing);
                                } else FK_CHECK(issues.empty());
                                FK_CHECK(saved==writeBodyBinary(part));
                            }
                        }
    }
}

FK_TEST(ExtendedPoseFreeformPoleEdit) {
    for (bool both : {false,true}) {
        const Body source=freeformWalls(0.,1.,both,1,1,false);
        const auto saved=writeBodyBinary(source);
        const auto move=[&](double dz,BodyHistory &history) {
            std::vector<SurfaceFacePoleChange> edits{{FaceId{0},{{1,1,Vec3(0,0,-dz)}},{}}};
            if (both) edits.push_back({FaceId{1},{{1,3,Vec3(0,0,dz)}},{}});
            return editBodyFacesPoles(source,edits,1e-6,&history);
        };
        BodyHistory history=makeHistory({&source},source);
        const auto good=move(both?2.:4.,history);
        FK_CHECK(checkBody(good,{true,true,true}).empty());
        FK_CHECK(history.operandCount()==1);
        auto untouched=makeHistory({&source},source);
        untouched.declareOrigins(EntityKind::Face,0,{{0,EntityKind::Face,1,HistoryRelation::Generated}});
        bool rejected=false;
        try { (void)move(both?3.:6.,untouched); }
        catch (const std::domain_error &e) {
            rejected=std::string(e.what()).find("interferenza")!=std::string::npos;
        }
        FK_CHECK(rejected);
        FK_CHECK(untouched.operandCount()==1 && untouched.isDeclared(EntityKind::Face,0));
        const auto &origins=untouched.origins(EntityKind::Face,0);
        FK_CHECK(origins.size()==1 && origins.front().index==1 &&
                 origins.front().relation==HistoryRelation::Generated);
        FK_CHECK(writeBodyBinary(source)==saved);
    }
}

// Riproduce le due configurazioni di FlaconeSephora senza usare il PRT.
// Le due strisce condividono y=0. z(t)=h*t*(t-.6) torna a zero
// a distanza 0.6 h dal bordo. Solo il budget del bordo comune conta.
FK_TEST(ExtendedPoseSharedTrimTolerance) {
    for (bool both : {false,true}) {
        const double budget=both ? 1.26864e-3 : 2.22015e-4; // E79 ed E751
        const double h=budget*1.2;
        const std::vector<double> knots{0,0,1,1};
        const auto patch=[&](bool raised) {
            std::vector<Vec3> poles;
            for (double x : {0.,1.}) {
                poles.emplace_back(x,0.,0.);
                poles.emplace_back(x,h*.5,raised ? -.3*h : 0.);
                poles.emplace_back(x,h,raised ? .4*h : 0.);
            }
            return std::make_shared<BSplineSurface>(1,2,knots,std::vector<double>{0,0,0,1,1,1},2,3,poles);
        };
        auto a=patch(true), b=patch(false);
        const auto map=[&](Vec2 p,Vec2 q) {
            return std::make_shared<BSplineCurve<2>>(1,knots,std::vector<Vec2>{p,q});
        };
        std::vector<Vec3> points{{0,0,0},{1,0,0},a->point(1,1),a->point(0,1),b->point(1,1),b->point(0,1)};
        std::vector<Body::BuildEdge> edges{{0,1,a->vIso(0),{0,1},budget}};
        const auto face=[&](bool upper) {
            auto s=upper?a:b;
            const int i=upper?2:4, e=int(edges.size());
            const double v=upper || both ? 1. : h;
            edges.push_back({1,i,s->uIso(1),{0,1}});
            edges.push_back({i+1,i,s->vIso(1),{0,1}});
            edges.push_back({0,i+1,s->uIso(0),{0,1}});
            std::vector<Body::BuildFin> loop{{0,true,map({0,0},{1,0})},{e,true,map({1,0},{1,v})},
                {e+1,false,map({0,v},{1,v})},{e+2,false,map({0,0},{0,v})}};
            if (!upper) {
                std::reverse(loop.begin(),loop.end());
                for (auto &f:loop) f.sense=!f.sense;
            }
            SurfacePtr support=s;
            if (!upper && !both) support=std::make_shared<Plane>(Frame3());
            return Body::BuildFace{support,upper,{loop}};
        };
        const auto first=face(true),second=face(false);
        auto part=Body::buildSheet(points,edges,{first,second});
        for (auto pose : {Transform3(),turn}) {
            auto placed=readBodyBinary(writeBodyBinary(transformBody(part,pose)));
            FK_CHECK(checkBody(placed,{true,true}).empty());
            FK_CHECK(checkFaceCrossings(placed).empty());
            placed.edge(EdgeId{0}).tolerance=budget*.5;
            placed.edge(EdgeId{1}).tolerance=budget*2.;
            const auto issues=checkFaceCrossings(placed);
            FK_CHECK(!issues.empty() && issues.front().code==CheckCode::FaceCrossing);
        }
    }
}

// Quote della campagna 20000–26999. La rilettura elimina il riferimento
// alla geometria prima della trasformazione.
FK_TEST(ExtendedPoseDistant) {
    const auto far = Transform3::rotation({4000,2500,-3000},{.8,.6,-.2},2.9);
    // 23340 e 24614, raccordi che terminano all'apice durante lo sformo.
    chain(circular(25.239448565989733,33.18993887398392,2*10.142360301688313,3.4198965195100754,true),
          "RD",{EdgeId{9},EdgeId{11}},.4923584718257189,0.,-1,.10550131246754929,far);
    chain(makePrism(Frame3(),{{13.238467588192769,6.117248218141329},{-12.994882027952707,6.6189720444775624},
           {.025028527106074398,-14.583453754814551}}, {},22.193577136844397),
          "RSD",{EdgeId{5},EdgeId{3}},2.9482857619179414,2.3587534916587174,0,-.11773724821576806,far);
    // 24823, anche con una traslazione dieci volte più piccola.
    for (auto pose : {far,Transform3::rotation({400,250,-300},{.8,.6,-.2},2.9)})
        chain(elbow(28.187234601937234,30.883996482007205,11.55672774843276,19.964618418628952,25.85098385065794),
              "SRD",{EdgeId{22},EdgeId{30},EdgeId{34}},.55068578633945431,2.1678824815899134,0,-.097798563091405374,pose);
    // 25343, l'ellisse fra due cilindri deve sopravvivere allo svuotamento.
    chain(makePrism(Frame3(),{{15.266370806693924,.81530648066036571},{-6.8320233172537108,13.67663188279135},
           {-13.91537221415164,-6.3316047260153363},{5.6556388769182906,-14.203540092483061}}, {},20.204802382737398),
          "RSD",{EdgeId{2},EdgeId{3},EdgeId{6}},.75187186757102609,.6354188253171742,-1,.034229224521864061,far);
}

FK_TEST(ExtendedPoseBoreClosure) {
    // 20545, il raggio interno al collo è R-t + 2h tan(angolo).
    const double h=7.0124119333922863, r=3.0911900536157191, t=2.1238822098821402;
    const auto boss=circular(32.716400288045406,36.751073175109923,2*h,r,true);
    const auto pose=Transform3::rotation({700,-1200,350},{.3,-1,.55},1.13);
    const double limit=-std::atan((r-t)/(2*h));
    chain(boss,"SD",{},0.,t,6,limit+.001,pose);
    for (bool placed : {false,true}) {
        auto body=shellBody(placed ? readBodyBinary(writeBodyBinary(transformBody(boss,pose))) : boss,{FaceId{6}},t);
        auto before=writeBodyBinary(body);
        const auto up=placed ? pose.applyToVector({0,0,1}) : Vec3(0,0,1);
        for (double angle : {limit-.001,-.12975930558461762}) {
            bool refused=false;
            try {
                (void)draftFaces(body,draftSideFaces(body,up),placed ? pose.applyToPoint(Vec3()) : Vec3(),up,angle);
            } catch (const std::domain_error &) { refused=true; }
            FK_CHECK(refused && writeBodyBinary(body)==before);
        }
    }
}

// Campione indipendente 27000–28999: vertici con due cilindri
// tangenti al medesimo piano, anche se il raggio residuo è piccolo.
FK_TEST(ExtendedPoseCommonPlane) {
    const auto pose=Transform3::rotation({-1800,3900,820},{-.9,.05,.74},1.97);
    // 27245
    chain(makeBox(Frame3(),34.417475396767259,37.579723629169166,14.535927627235651),
          "DRS",{EdgeId{5},EdgeId{4},EdgeId{10},EdgeId{6}},2.5126665074843912,2.4501281813718379,
          -1,.030890993219702404,pose);
    // 27742
    chain(circular(31.524773589335382,25.741948680952191,26.415371354669333,4.2967764639761299,false),
          "RSD",{EdgeId{7},EdgeId{1},EdgeId{2}},1.0957920462358743,1.3069372540339828,0,-.13563684595062292,pose);
    // 28778. I cilindri orizzontali impediscono lo sformo successivo,
    // ma lo svuotamento deve comunque riuscire.
    const auto other=Transform3::rotation({810,-430,33},{.6,.44,.7},2.4);
    const auto base=makeBox(Frame3(),32.838213737122715,35.451574893668294,19.84950839728117);
    chain(base,"RS",{EdgeId{4},EdgeId{2},EdgeId{3}},1.8013603871455417,1.5532528604380786,0,0.,other);
}

FK_TEST(ExtendedPoseDistantRounds) {
    // 41575 e 42464. Preservare i riferimenti di uno sformo dopo il raccordo.
    const auto a = Transform3::rotation({2600,1900,-750},{.45,.2,-1},.77);
    const auto b = Transform3::rotation({-5200,300,4100},{1,.35,.6},2.35);
    chain(elbow(28.713714084587991,21.428640587255359,10.749327628813504,13.122123153422788,16.332340326160192),
          "RD",{EdgeId{10}},.65457246007863434,0.,-1,.055296116366279423,a);
    for (auto pose : {b,Transform3::rotation({-1700,100,1350},{1,.35,.6},2.35)})
        chain(elbow(28.87682618573308,22.851741807535291,15.679856991497232,9.9241967711101946,16.997009843587875),
              "RSD",{EdgeId{10},EdgeId{8},EdgeId{11}},2.7519906538305805,1.7517655226401985,0,-.081724422879897868,pose);
    // 43884. Svuotare la borchia fino al fondo dei raccordi.
    chain(circular(37.927788277156651,25.501801664941013,2*7.6429466139525175,5.8536031683906913,true),
          "RS",{EdgeId{12},EdgeId{6},EdgeId{0},EdgeId{7}},2.5618429355788974,1.7766099614091218,6,0.,b);
}

FK_TEST(ExtendedPoseDistantEllipses) {
    // 42959 e 43812. Intersezioni fra cilindri di uguale raggio.
    const auto pose = Transform3::rotation({-5200,300,4100},{1,.35,.6},2.35);
    chain(makeBox(Frame3(),36.527661713771522,35.175351868383586,24.91219774261117),
          "RS",{EdgeId{4},EdgeId{2},EdgeId{1}},1.1048285504803061,1.0714005380868912,0,0.,pose);
    chain(makeBox(Frame3(),29.472529934719205,33.282989449799061,15.804665483534336),
          "DRS",{EdgeId{0},EdgeId{4},EdgeId{1}},1.7078372409800069,1.5342207909561694,-1,.042802944577432764,pose);
}

FK_TEST(ExtendedPoseDistantPocket) {
    // 47855 e 47861, emersi sulle pose di verifica.
    const auto pose = Transform3::rotation({4720,-3700,-991},{1,.75,-.4},2.77);
    chain(elbow(20.59146064799279,32.029298669658601,10.315386338406579,18.414911749475042,17.847982726991177),
          "SR",{EdgeId{3},EdgeId{0},EdgeId{1},EdgeId{12}},2.8200485696084798,1.8874631295911968,0,0.,pose);
    chain(circular(26.714911418966949,20.346256038174033,14.723909288644791,4.7762410689610988,false),
          "DRS",{EdgeId{4},EdgeId{1},EdgeId{2},EdgeId{3}},.78872546092607076,.6851385310292244,-1,-.11258892710086207,pose);
}

FK_TEST(ExtendedPoseDistantObliqueCuts) {
    // 41016. I tre tagli devono lasciare raccordi riducibili fino
    // al collasso. Solo lo sformo successivo richiede un guscio unico.
    const auto base = makePrism(Frame3(),{{4.2556682399739767,23.260149393086721},
        {-21.662530156404014,9.4805089093530501},{-4.3700651505122483,-23.238928386173793},
        {18.852178950942633,-14.273773529066212}}, {},27.857727501541376);
    chain(base,"RSD",{EdgeId{8},EdgeId{11},EdgeId{5}},.35659288668539374,2.3034296720288694,
          -1,7.290972*kPi/180.,Transform3::rotation({2600,1900,-750},{.45,.2,-1},.77));
}

FK_TEST(ExtendedPoseDistantProfile) {
    // Due casi di controllo, 48885 e 48920, con apertura piana.
    const auto pose = Transform3::rotation({-3680,4250,-2270},{-.55,.29,1},1.32);
    chain(makeBox(Frame3(),26.595164709724486,24.345280383713543,17.329264421015978),
          "RS",{EdgeId{9},EdgeId{1},EdgeId{5}},1.0058910647174344,1.1898192744702101,0,0.,pose);
    chain(makeBox(Frame3(),32.616360629908741,27.869752971455455,29.206336572766304),
          "RSD",{EdgeId{6},EdgeId{7}},2.6054439324885608,1.0214408137835562,0,-.056265326322526316,pose);
}

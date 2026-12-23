#include "fk_test.h"
#include "fk_blend.h"
#include "fk_pcurve.h"
#include "fk_blend_band.h"
#include "fk_boolean.h"
#include "fk_primitives.h"
#include "fk_blend_contour.h"
#include "fk_blend_loop.h"
#include "fk_body_io.h"
#include "fk_body_check.h"
#include "fk_bspline_surface.h"
#include "fk_curve_ops.h"
#include "fk_extrude.h"
#include "fk_history.h"
#include "fk_tessellate.h"
#include "fk_transform.h"
#include <fstream>
#include <algorithm>
#include <set>
using namespace ForgeCad::Kernel;
namespace {
Body opposedSplits() {
    std::ifstream file(std::string(FORGECAD_SOURCE_DIR) + "/kernel/tests/data/blend_opposed_splits.body",std::ios::binary);
    if (!file) throw std::runtime_error("fixture dei passaggi tangenti mancante");
    return readBodyBinary(std::string(std::istreambuf_iterator<char>(file),{}));
}
void checkRadius(const Body &body, const BodyHistory &history, double radius) {
    int generated = 0;
    for (FaceId face : body.faces()) {
        FK_CHECK(history.isDeclared(EntityKind::Face,face.index));
        bool blend=false;
        for (const auto &origin:history.origins(EntityKind::Face,face.index))
            blend=blend || origin.relation==HistoryRelation::Generated;
        if (!blend) continue;
        ++generated;
        const auto *surface=dynamic_cast<const BSplineSurface *>(body.face(face).surface.get());
        FK_CHECK(surface && surface->vDegree()==2);
        if (!surface) continue;
        for(double fraction:{.2,.5,.8}) {
            const double u=surface->uDomain().lo+fraction*surface->uDomain().length();
            const Vec3 p=surface->point(u,0),a=surface->point(u,.5)-p,b=surface->point(u,1)-p,n=cross(a,b);
            FK_CHECK(norm(n)>0);
            const Vec3 center=p+(squaredNorm(a)*cross(b,n)+squaredNorm(b)*cross(n,a))/(2*squaredNorm(n));
            FK_CHECK_NEAR(distance(center,p),radius,1e-7);
            for(double v:{.25,.75,1.})FK_CHECK_NEAR(distance(center,surface->point(u,v)),radius,1e-7);
        }
    }
    FK_CHECK(generated>0);
}
}
FK_TEST(BlendOpposedSplitsAllSeedsAndWrap) {
    const Body body=opposedSplits();
    const auto before=writeBodyBinary(body);
    for(int seed:{10,11,12,13,14,23,24,25,26,27}) {
        BodyHistory history;
        const auto result=blendEdges(body,{EdgeId(seed)},2.,false,&history);
        FK_CHECK(result.faces().size()==28);
        FK_CHECK(checkBody(result,{true,true}).empty());
        FK_CHECK(checkBody(readBodyBinary(writeBodyBinary(result)),{true,true}).empty());
        checkRadius(result,history,2.);
    }
    FK_CHECK(writeBodyBinary(body)==before);
}
FK_TEST(BlendOpposedSplitsMirrorScalePoseAndRadius) {
    const Body source=opposedSplits();
    for(int mode:{0,1,2,3}) {
        BodyHistory transform;
        const auto motion= mode==0 ? Transform3() : mode==1 ? Transform3::reflection(Vec3(),Vec3(1,0,0)) :
            mode==2 ? Transform3::scaling(Vec3(3,2,1),2.5) :
            Transform3::translation(Vec3(21,-17,9))*Transform3::rotation(Vec3(),normalized(Vec3(1,2,3)),.37);
        const Body body=transformBody(source,motion,&transform);
        std::vector<EdgeId> selected;
        for(int e:{10,11,26,27})for(int d:transform.descendants(EntityKind::Edge,0,e))selected.emplace_back(d);
        if(mode%2)std::reverse(selected.begin(),selected.end());
        const double radius=mode==0?1.5:mode==2?5.:2.;
        BodyHistory history;
        const auto result=blendEdges(body,selected,radius,false,&history);
        FK_CHECK(checkBody(result,{true,true}).empty());
        checkRadius(result,history,radius);
        TessellationOptions options;options.deflection=.1;options.threads=2;
        FK_CHECK(tessellate(result,options).failedFaces==0);
    }
}
FK_TEST(BlendClosedPlanarTangentContourUsesLocalTrims) {
    ProfileRegion region;
    const auto line=[](Vec2 a,Vec2 b){return ProfileSegment{std::make_shared<Line<2>>(a,b-a),{0.,distance(a,b)}};};
    region.outer.segments={line(Vec2(-10,-5),Vec2(10,-5)),
        {std::make_shared<Circle<2>>(makeCircle(Vec2(10,0),5)),{-kHalfPi,kHalfPi}},
        line(Vec2(10,5),Vec2(-10,5)),
        {std::make_shared<Circle<2>>(makeCircle(Vec2(-10,0),5)),{kHalfPi,3*kHalfPi}}};
    const Body body=makeExtrusion(Frame3(),region,10.);
    const auto before=writeBodyBinary(body);
    BodyHistory history;
    const auto result=blendEdges(body,{nearestEdge(body,Vec3(15,0,10),1e-7)},1.,false,&history);
    FK_CHECK(checkBody(result,{true,true}).empty());
    for(auto edge:result.edges())FK_CHECK(!result.isLaminar(edge));
    checkRadius(result,history,1.);
    FK_CHECK(writeBodyBinary(body)==before);
}

namespace {
Body concaveCircularBlend() {
    const Body block = makeBox(Frame3({-14, -12, 0}, {0, 0, 1}, {1, 0, 0}), 28, 24, 24);
    const Body cylinder = makeCylinder(Frame3({-14, 0, 24}, {1, 0, 0}, {0, 1, 0}), 12, 40);
    const Body body = booleanOperation(block, cylinder, BooleanOperation::Unite);
    const EdgeId edge = nearestEdge(body, {14, 0, 12}, linearResolution());
    if (!edge.valid()) throw std::runtime_error("spigolo concavo di prova mancante");
    return blendEdges(body, {edge}, 12, false);
}
}

FK_TEST(BlendConcaveCircularEndTrimmedByTangentPlanes) {
    const Body result = concaveCircularBlend();
    FK_CHECK(checkBody(result, {true, true}).empty());
    bool radiusPreserved = false;
    for (FaceId face : result.faces()) {
        const auto *torus = dynamic_cast<const ToroidalSurface *>(result.face(face).surface.get());
        radiusPreserved |= torus && std::abs(torus->minorRadius() - 12) <= linearResolution();
    }
    FK_CHECK(radiusPreserved);
    double maxY = 0.0;
    for (EdgeId id : result.edges()) {
        const auto &rim = result.edge(id);
        for (int step = 0; step <= 16; ++step) {
            const Vec3 point = rim.curve->point(rim.range.lo + step * rim.range.length() / 16.);
            maxY = std::max(maxY, std::abs(point.y()));
        }
    }
    FK_CHECK(std::abs(maxY - 12) <= booleanConnectionTolerance());
}


FK_TEST(BlendPlaneTorusTangentEndKeepsConstantRadius) {
    const Body body = concaveCircularBlend();
    const Vec3 tip(26, 12, 24);
    EdgeId selected;
    for (EdgeId id : body.edges()) {
        const auto &edge = body.edge(id);
        const auto a = body.face(body.finFace(edge.forward)).surface->type();
        const auto b = body.face(body.finFace(edge.backward)).surface->type();
        if (!((a == SurfaceType::Plane && b == SurfaceType::Torus)
              || (a == SurfaceType::Torus && b == SurfaceType::Plane))) continue;
        if (distance(tip, edge.curve->point(edge.range.lo)) > linearResolution()
            && distance(tip, edge.curve->point(edge.range.hi)) > linearResolution()) continue;
        const Vec3 middle = edge.curve->point(0.5 * (edge.range.lo + edge.range.hi));
        if (std::abs(middle.y() - tip.y()) <= linearResolution()) selected = id;
    }
    if (!selected.valid()) throw std::runtime_error("spigolo piano-toro di prova mancante");
    const auto before = writeBodyBinary(body);
    BodyHistory history;
    const auto result = blendEdges(body, {selected}, 1.5, false, &history, false);
    checkRadius(result, history, 1.5);
    FK_CHECK(checkBody(result, {true, true}).empty());
    FK_CHECK(!result.isSheet());
    FK_CHECK(writeBodyBinary(body) == before);
    const auto faces = history.generated(EntityKind::Face, EntityKind::Edge, 0, selected.index);
    FK_CHECK(faces.size() == 1);
    bool closesAtTip = false;
    for (int id : faces) {
        const auto &surface = *result.face(FaceId(id)).surface;
        for (double u : {surface.uDomain().lo, surface.uDomain().hi})
            closesAtTip |= distance(surface.point(u, 0.0), tip) <= linearResolution()
                && distance(surface.point(u, 0.5), tip) <= linearResolution()
                && distance(surface.point(u, 1.0), tip) <= linearResolution();
    }
    FK_CHECK(closesAtTip);
    FK_CHECK(tessellate(result, TessellationOptions()).failedFaces == 0);
}

// Un anello piano e' diviso da una cucitura ondulata fra raggi 14 e 16.
// Il contatto del raccordo R5 sul cilindro R20 la attraversa due volte.
// Il contorno e le due fasce sono ciascuno suddivisi in due semicirconferenze.
namespace {
Body splitAnnulus(bool capped = false) {
    const std::vector<Vec3> directions{{1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {-1, 1, 0}, {-1, 0, 0}};
    std::vector<Vec3> vertices;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    const auto ringRadius = [](int ring, int k) { return ring == 0 ? 20. : ring == 2 ? 10. : 14. + .5 * k; };
    for (int ring = 0; ring < 3; ++ring) {
        vertices.emplace_back(ringRadius(ring, 0), 0., 0.);
        vertices.emplace_back(-ringRadius(ring, 4), 0., 0.);
    }
    const auto patch = [&](int row, int half) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 5; ++i)
            for (int j : {0, 1}) {
                poles.push_back((half ? -1. : 1.) * ringRadius(row + j, half ? 4 - i : i) * directions[i]);
                weights.push_back(i % 2 ? std::sqrt(.5) : 1.);
            }
        return std::make_shared<BSplineSurface>(2, 1, std::vector<double>{0, 0, 0, 1, 1, 2, 2, 2}, std::vector<double>{0, 0, 1, 1}, 5,
                                                2, poles, weights);
    };
    for (int ring = 0; ring < 3; ++ring)
        for (int half : {0, 1})
            edges.push_back({2 * ring + half, 2 * ring + 1 - half, patch(std::min(ring, 1), half)->vIso(ring == 2 ? 1. : 0.), {0, 2}});
    for (int row : {0, 1})
        for (int half : {0, 1}) {
            const int edge = 2 * row + half, next = 2 * row + 1 - half;
            auto surface = patch(row, half);
            edges.push_back({edge, edge + 2, surface->uIso(0.), {0, 1}});
            faces.push_back(
                {surface,
                 true,
                 {{{edge, true, {}, 0.}, {6 + next, true, {}, 0.}, {edge + 2, false, {}, 0.}, {6 + edge, false, {}, 0.}}}});
        }
    auto cylinder = std::make_shared<CylindricalSurface>(Frame3(), 20.);
    vertices.emplace_back(20., 0., -15.);
    edges.push_back({6, 6, cylinder->vIso(-15.), {0, kTwoPi}});
    faces.push_back({cylinder, true, {{{1, false, {}, 0.}, {0, false, {}, 0.}}, {{10, true, {}, 0.}}}});
    if (capped)
        faces.push_back({std::make_shared<Plane>(Frame3({0, 0, -15.}, {0, 0, 1}, {1, 0, 0})),
                         false, {{{10, false, {}, 0.}}}});
    auto sheet = Body::buildSheet(vertices, edges, faces);
    FK_CHECK(computePCurves(sheet) == 0);
    FK_CHECK(checkBody(sheet, {true, true}).empty());
    return sheet;
}
} // namespace

FK_TEST(BlendCrossesTangentBand) {
    const auto body = splitAnnulus();
    const auto before = writeBodyBinary(body);
    for (int seed : {0, 1}) {
        BodyHistory history;
        auto result = blendEdges(body, {EdgeId(seed)}, 5., false, &history);
        FK_CHECK(result.faces().size() == 9);
        for (auto e : result.edges())
            FK_CHECK(history.isDeclared(EntityKind::Edge, e.index));
        for (auto v : result.vertices())
            FK_CHECK(history.isDeclared(EntityKind::Vertex, v.index));
        FK_CHECK(checkBody(result, {true, true}).empty());
        checkRadius(result, history, 5.);
        FK_CHECK(tessellate(result, {}).failedFaces == 0);
    }
    FK_CHECK_THROWS(detail::blendTangentBand(body, {EdgeId(1)}, 5., nullptr));
    FK_CHECK_THROWS(detail::blendTangentBand(body, {EdgeId(0), EdgeId(1)}, 12., nullptr));
    FK_CHECK(writeBodyBinary(body) == before);
}

FK_TEST(BlendDisjointBandAndCap) {
    const auto body = splitAnnulus(true);
    const auto before = writeBodyBinary(body);
    for (int first : {1, 10}) {
        BodyHistory history;
        auto result = blendEdges(body, {EdgeId(first), EdgeId(11 - first)}, 5., false, &history);
        FK_CHECK(result.faces().size() > 10);
        for (int seed : {0, 1, 10})
            FK_CHECK(history.descendants(EntityKind::Edge, 0, seed).empty());
        FK_CHECK(checkBody(result, {true, true}).empty());
        FK_CHECK(tessellate(result, {}).failedFaces == 0);
    }
    FK_CHECK(writeBodyBinary(body) == before);
}

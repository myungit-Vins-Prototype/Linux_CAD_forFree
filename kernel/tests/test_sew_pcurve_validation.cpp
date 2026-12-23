#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_curve_fit_bounds.h"
#include "fk_history.h"
#include "fk_classify.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include <cmath>
#include "fk_pcurve.h"
#include "fk_sew_volume.h"
#include "fk_surface.h"
#include "fk_surface_curve_bounds.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
using namespace ForgeCad::Kernel;
namespace {
void require(bool value, const char *message) {
  if (!value)
    throw std::runtime_error(message);
}

// Reverse the exact fixture's normals and boundary traversal together.
Body boxSheet(Vec3 origin, double side, bool invert) {
  const Body box = makeBox(Frame3(origin, {0,0,1}, {1,0,0}),side,side,side);
  if (!invert) return facesAsSheet(box,box.faces());
  std::vector<Vec3> points;
  std::vector<Body::BuildEdge> edges;
  std::vector<Body::BuildFace> faces;
  for (auto v:box.vertices()) points.push_back(box.vertex(v).point);
  for (auto e:box.edges()) {
    const auto &edge=box.edge(e);
    edges.push_back({box.edgeStart(e).index,box.edgeEnd(e).index,edge.curve,edge.range,edge.tolerance});
  }
  for (auto f:box.faces()) {
    const auto &face=box.face(f);
    auto &copy=faces.emplace_back(Body::BuildFace{face.surface,!face.sense,{}});
    for (auto l:face.loops) {
      auto &loop=copy.loops.emplace_back();
      for (auto u:box.loopFins(l)) {
        const auto &fin=box.fin(u);
        loop.push_back({fin.edge.index,!fin.sense,fin.pcurve,fin.pcurveTolerance});
      }
      std::reverse(loop.begin(),loop.end());
    }
  }
  return Body::buildSheet(points,edges,faces);
}
void thickeningOrientation() {
  const auto compare=[](const Body &sheet, double thickness) {
    BodyHistory history;
    const auto expected=sewSheets({&sheet},1e-6,true);
    const auto actual=detail::sewThickening({&sheet},1e-6,thickness,&history);
    require(actual.solid && actual.freeEdges==0 && actual.shells==1,"thickening did not close");
    require(writeBodyBinary(actual.body)==writeBodyBinary(expected.body),"orientation changed the sewn solid");
    require(history.operandCount()==1,"thickening lost its source");
    for(auto id:actual.body.faces())
      require(history.origins(EntityKind::Face,id.index).size()==1,"thickening lost a face origin");
  };
  for(bool inverted:{false,true}) compare(boxSheet({10,-4,3},2,inverted),2.);
  // Fra i bracci della U le due pareti della cavità distano 2.
  // Oltre la seconda parete c'è ancora materiale, il raggio va scartato.
  const auto u=makePrism(Frame3(),{{0,0},{4,0},{4,4},{3,4},{3,1},{1,1},{1,4},{0,4}}, {},4);
  compare(facesAsSheet(u,u.faces()),2.);
  // Il centro delle due facce parallele è nel foro.
  const auto ring=makePrism(Frame3(),{{0,0},{6,0},{6,6},{0,6}},{{{2,2},{2,4},{4,4},{4,2}}},1.);
  compare(facesAsSheet(ring,ring.faces()),1.);
  const auto tilted=makeBox(Frame3({8,9,10},{.5,.4,1},{1,0,0}),6,4,.5);
  compare(facesAsSheet(tilted,tilted.faces()),.5);
}

void multishellCase(int depth, unsigned mask, const std::vector<int> &order) {
  std::vector<Body> sheets;
  sheets.push_back(boxSheet({0,0,0},2,mask&1));
  sheets.push_back(boxSheet(depth ? Vec3{.5,.5,.5}:Vec3{10,0,0},1,mask&2));
  if (depth==2) sheets.push_back(boxSheet({.75,.75,.75},.5,mask&4));
  std::vector<const Body*> operands;
  for (int i:order) operands.push_back(&sheets.at(i));
  BodyHistory history;
  const auto r=sewSheets(operands,1e-6,true,&history);
  require(r.closed && r.solid && r.freeEdges==0,"closed shells did not produce a solid");
  require(r.shells==int(sheets.size()) && r.body.shells().size()==sheets.size(),"shell lost by sewing");
  require(checkBody(r.body,{true,true}).empty(),"invalid sewn topology or geometry");
  const double expected=depth==0?9:depth==1?7:7.125;
  const double volume=massProperties(r.body).volume;
  if (std::abs(volume-expected)>1e-8)
    throw std::runtime_error("volume="+std::to_string(volume)+" expected="+std::to_string(expected));
  const SolidClassifier classifier(r.body,linearResolution());
  require(classifier.classify({.25,.25,.25})==PointLocation::Inside,"outer material outside");
  require(classifier.classify({20,20,20})==PointLocation::Outside,"exterior inside");
  require(classifier.classify(depth?Vec3{.6,.6,.6}:Vec3{10.5,.5,.5})==
          (depth?PointLocation::Outside:PointLocation::Inside),"cavity or disjoint component misclassified");
  if (depth==2) require(classifier.classify({1,1,1})==PointLocation::Inside,"depth-two material island outside");
  require(history.operandCount()==int(operands.size()),"genealogy lost operand");
  for (auto f:r.body.faces()) {
    require(history.isDeclared(EntityKind::Face,f.index),"face genealogy not declared");
    const auto &origins=history.origins(EntityKind::Face,f.index);
    require(origins.size()==1,"face origin not unique");
    const auto &o=origins.front();
    require(o.kind==EntityKind::Face && o.operand>=0 && o.operand<int(operands.size()) &&
            operands[o.operand]->contains(FaceId(o.index)),"face origin invalid");
    require(r.body.face(f).surface==operands[o.operand]->face(FaceId(o.index)).surface,
            "face origin reassociated to another surface");
  }
  for (std::size_t i=0;i<operands.size();++i)
    for (auto f:operands[i]->faces())
      require(history.descendants(EntityKind::Face,int(i),f.index).size()==1,"source face lost or duplicated");
}


void crossingPrismsRejected() {
  const Body a=makeBox(Frame3({-2,-.5,-.5},{0,0,1},{1,0,0}),4,1,1);
  const Body b=makeBox(Frame3({-.5,-2,-.25},{0,0,1},{1,0,0}),1,4,.5);
  // Every vertex is outside the other prism, but their interiors overlap.
  for (const auto &pair:std::vector<std::pair<const Body*,const Body*>>{{&a,&b},{&b,&a}}) {
    const SolidClassifier classifier(*pair.second,linearResolution());
    for (auto v:pair.first->vertices())
      require(classifier.classify(pair.first->vertex(v).point)==PointLocation::Outside,
              "crossing fixture has a vertex in the other prism");
  }
  require(SolidClassifier(a,linearResolution()).classify({0,0,0})==PointLocation::Inside &&
          SolidClassifier(b,linearResolution()).classify({0,0,0})==PointLocation::Inside,
          "crossing fixture interiors do not overlap");
  for (bool reverse:{false,true}) {
    BodyHistory history=makeHistory({&a},a); // Failure must clear existing output.
    bool rejected=false;
    try { sewSheets(reverse?std::vector<const Body*>{&b,&a}:std::vector<const Body*>{&a,&b},1e-6,true,&history); }
    catch (const std::domain_error &) {rejected=true;}
    require(rejected,"crossing closed shells accepted as disjoint or nested solids");
    require(history.operandCount()==0 && history.resultSize(EntityKind::Face)==0 &&
            history.resultSize(EntityKind::Edge)==0 && history.resultSize(EntityKind::Vertex)==0,
            "rejected crossing published partial genealogy");
  }
}
void concentricSphereCavity(unsigned mask, bool reverse) {
  const Vec3 center{3,-2,4};
  const Frame3 frame(center,{0,0,1},{1,0,0});
  Body outer=makeSphere(frame,2), inner=makeSphere(frame,1);
  require(outer.faces().size()==1 && inner.faces().size()==1 &&
          outer.edges().empty() && inner.edges().empty(),"sphere fixture is not a closed edge-free face");
  const auto outerFace=outer.faces().front(), innerFace=inner.faces().front();
  const bool outward=outer.face(outerFace).sense;
  if (mask&1) outer.face(outerFace).sense=!outer.face(outerFace).sense;
  if (mask&2) inner.face(innerFace).sense=!inner.face(innerFace).sense;
  BodyHistory history;
  const auto result=sewSheets(reverse?std::vector<const Body*>{&inner,&outer}:
                                     std::vector<const Body*>{&outer,&inner},1e-6,true,&history);
  require(result.closed && result.solid && result.freeEdges==0 && result.shells==2,
          "closed edge-free sphere shells lost during sewing");
  require(checkBody(result.body,{true,true}).empty(),"sphere cavity invalid");
  const auto mass=massProperties(result.body);
  require(std::abs(mass.volume-4*kPi*7/3)<1e-8,"sphere cavity volume incorrect");
  require(distance(mass.centroid,center)<1e-9,"sphere cavity centroid incorrect");
  const SolidClassifier classifier(result.body,linearResolution());
  require(classifier.classify(center)==PointLocation::Outside,"sphere cavity center is material");
  require(classifier.classify(center+Vec3{1.5,0,0})==PointLocation::Inside,"sphere wall is outside");
  require(classifier.classify(center+Vec3{3,0,0})==PointLocation::Outside,"sphere exterior is material");
  for (auto f:result.body.faces()) {
    const auto &face=result.body.face(f);
    const bool isOuter=face.surface==outer.face(outerFace).surface;
    require(face.surface==(isOuter?outer.face(outerFace).surface:inner.face(innerFace).surface),
            "sphere sewing changed support surface");
    require(face.sense==(isOuter?outward:!outward),"sphere cavity normal orientation incorrect");
    const auto &origins=history.origins(EntityKind::Face,f.index);
    require(history.isDeclared(EntityKind::Face,f.index) && origins.size()==1 &&
            origins.front().operand==(isOuter?(reverse?1:0):(reverse?0:1)),
            "sphere cavity face genealogy incorrect");
  }
}


void obliqueSpherePair(double separation, bool touching) {
  const Vec3 direction=normalized(Vec3{1,2,3});
  const Vec3 innerCenter=separation*direction;
  const Body outer=makeSphere(Frame3(),2);
  const Body inner=makeSphere(Frame3(innerCenter,{0,0,1},{1,0,0}),1);
  for (bool reverse:{false,true}) {
    const std::vector<const Body*> operands=reverse?
        std::vector<const Body*>{&inner,&outer}:std::vector<const Body*>{&outer,&inner};
    BodyHistory history=makeHistory({&outer},outer);
    if (touching) {
      bool rejected=false;
      try {sewSheets(operands,1e-6,true,&history);}
      catch (const std::domain_error &) {rejected=true;}
      require(rejected,"oblique point-tangent sphere shells accepted");
      require(history.operandCount()==0 && history.resultSize(EntityKind::Face)==0 &&
              history.resultSize(EntityKind::Edge)==0 && history.resultSize(EntityKind::Vertex)==0,
              "point-tangent sphere rejection published genealogy");
      continue;
    }
    const auto result=sewSheets(operands,1e-6,true,&history);
    require(result.closed && result.solid && result.shells==2 && result.freeEdges==0,
            "separated or strictly nested spheres rejected");
    require(checkBody(result.body,{true,true}).empty(),"oblique sphere pair invalid");
    const bool nested=separation<1;
    const auto mass=massProperties(result.body);
    require(std::abs(mass.volume-4*kPi*(nested?7:9)/3)<1e-8,
            "oblique valid sphere volume incorrect");
    const Vec3 centroid=(nested?-1.0/7:1.0/9)*innerCenter;
    require(distance(mass.centroid,centroid)<1e-9,"oblique sphere centroid incorrect");
    const SolidClassifier classifier(result.body,linearResolution());
    require(classifier.classify(innerCenter)==(nested?PointLocation::Outside:PointLocation::Inside),
            "oblique sphere center classification incorrect");
    require(classifier.classify(-1.5*direction)==PointLocation::Inside,
            "oblique outer sphere material classified outside");
  }
}


void disjointShellsWithNestedBounds() {
  // Same U-shaped domain as the exchange robustness fixture, built directly
  // as a prism so this sewing regression does not depend on a Boolean.
  const Body concave=makePrism(Frame3(),
      {{0,0},{4,0},{4,4},{3,4},{3,1},{1,1},{1,4},{0,4}}, {},4);
  const Body cube=makeBox(Frame3({1.5,2,1},{0,0,1},{1,0,0}),1,1,1);
  require(std::abs(massProperties(concave).volume-40)<1e-9,"U-prism fixture volume incorrect");
  for (auto v:cube.vertices())
    for (int axis=0;axis<3;++axis)
      require(cube.vertex(v).point[axis]>0 && cube.vertex(v).point[axis]<4,
              "cube bounds are not strictly inside U-prism bounds");
  for (bool reverse:{false,true}) {
    const auto result=sewSheets(reverse?std::vector<const Body*>{&cube,&concave}:
                                       std::vector<const Body*>{&concave,&cube},1e-6,true);
    require(result.closed && result.solid && result.shells==2 && result.freeEdges==0,
            "disjoint shells with nested bounds did not produce two closed shells");
    require(checkBody(result.body,{true,true}).empty(),"nested-bounds sewing invalid");
    require(std::abs(massProperties(result.body).volume-41)<1e-9,
            "nested AABB cube mistaken for a cavity");
    const SolidClassifier classifier(result.body,linearResolution());
    require(classifier.classify({2,2.5,1.5})==PointLocation::Inside,
            "cube in concave exterior notch classified as a void");
    require(classifier.classify({2,3.5,1.5})==PointLocation::Outside,
            "free notch space classified as material");
    require(classifier.classify({.5,2,2})==PointLocation::Inside,
            "U-prism material classified outside");
  }
}

struct Options {
  bool affine = false, reverseInputs = false, reverseTarget = false,
       trim = false;
  double scale = 1;
  Interval targetRange{0, 1};
  bool rational = false;
};
Body sourceSheet(bool upper, const Options &options) {
  const double scale = options.scale, y = upper ? 0 : -scale;
  const std::vector<Vec3> vertices = {
      {0, y, 0}, {scale, y, 0}, {scale, y + scale, 0}, {0, y + scale, 0}};
  std::vector<Body::BuildEdge> edges;
  for (int i = 0; i < 4; ++i) {
    int a = i, b = (i + 1) % 4;
    if (!upper && i == 2)
      std::swap(a, b);
    edges.push_back(
        {a,
         b,
         std::make_shared<Line<3>>(vertices[a], vertices[b] - vertices[a]),
         {0, scale},
         0});
  }
  Body::BuildFace face;
  face.surface = std::make_shared<Plane>(Frame3());
  face.loops = {{{0, true, nullptr, 0},
                 {1, true, nullptr, 0},
                 {2, upper, nullptr, 0},
                 {3, true, nullptr, 0}}};
  if (upper) {
    const int degree = options.rational ? 4 : 128;
    // A positive, stable Bernstein lobe: peak1.12e-7 at3/128,
    // maximum at the old64-point grid9.7273e-8. The rest is t or t².
    constexpr double hiddenPole = 4.940214000122462e-7;
    std::vector<Vec3> poles;
    std::vector<Vec2> uv;
    std::vector<double> weights;
    std::vector<double> knots(degree + 1, options.targetRange.lo);
    knots.insert(knots.end(), degree + 1, options.targetRange.hi);
    for (int i = 0; i <= degree; ++i) {
      const double base = options.affine
                              ? double(i) / degree
                              : double(i) * (i - 1) / (degree * (degree - 1));
      const double weight = options.rational ? 1 + .2 * i / degree : 1.;
      const double q =
          scale * (options.rational ? 1.2 * base / weight
                                    : base + (i == 3 ? hiddenPole : 0));
      if (options.rational)
        weights.push_back(weight);
      poles.emplace_back(q, 0, 0);
      uv.emplace_back(q, 0);
    }
    if (options.reverseTarget) {
      std::reverse(poles.begin(), poles.end());
      std::reverse(uv.begin(), uv.end());
      std::reverse(weights.begin(), weights.end());
      std::swap(edges[0].start, edges[0].end);
      face.loops[0][0].sense = false;
    }
    edges[0].curve =
        std::make_shared<BSplineCurve<3>>(degree, knots, poles, weights);
    edges[0].range = options.targetRange;
    face.loops[0][0].pcurve =
        std::make_shared<BSplineCurve<2>>(degree, knots, uv, weights);
    if (options.trim) {
      edges[0].curve = std::make_shared<TrimmedCurve<3>>(
          edges[0].curve, options.targetRange.lo, options.targetRange.hi);
      face.loops[0][0].pcurve = std::make_shared<TrimmedCurve<2>>(
          face.loops[0][0].pcurve, options.targetRange.lo,
          options.targetRange.hi);
    }
  }
  auto body = Body::buildSheet(vertices, edges, {face});
  require(computePCurves(body) == 0,
          "original pcurves could not be constructed");
  return body;
}
void hex(std::ostream &s, double x) {
  s << '"' << std::hexfloat << x << std::defaultfloat << '"';
}
template <int N> void vec(std::ostream &s, const Vec<N> &v) {
  s << '[';
  for (int i = 0; i < N; ++i) {
    if (i)
      s << ',';
    hex(s, v[i]);
  }
  s << ']';
}
void numbers(std::ostream &s, const std::vector<double> &a) {
  s << '[';
  bool first = true;
  for (double v : a) {
    if (!first)
      s << ',';
    first = false;
    hex(s, v);
  }
  s << ']';
}
template <int N> void curve(std::ostream &s, const CurvePtr<N> &c) {
  s << '{';
  if (c->type() == CurveType::Line) {
    auto &l = static_cast<const Line<N> &>(*c);
    s << "\"type\":\"line\",\"origin\":";
    vec(s, l.origin());
    s << ",\"direction\":";
    vec(s, l.direction());
  } else if (c->type() == CurveType::BSpline) {
    auto &b = static_cast<const BSplineCurve<N> &>(*c);
    s << "\"type\":\"bspline\",\"degree\":" << b.degree() << ",\"knots\":";
    numbers(s, b.knots());
    s << ",\"weights\":";
    numbers(s, b.weights());
    s << ",\"poles\":[";
    bool first = true;
    for (auto p : b.poles()) {
      if (!first)
        s << ',';
      first = false;
      vec(s, p);
    }
    s << ']';
  } else if (c->type() == CurveType::Trimmed) {
    auto &t = static_cast<const TrimmedCurve<N> &>(*c);
    s << "\"type\":\"trimmed\",\"range\":[";
    hex(s, t.domain().lo);
    s << ',';
    hex(s, t.domain().hi);
    s << "],\"basis\":";
    curve(s, t.basis());
  } else if constexpr (N == 3) {
    if (c->type() == CurveType::Transformed) {
      auto &t = static_cast<const TransformedCurve &>(*c);
      s << "\"type\":\"transformed\",\"matrix\":[";
      for (int i = 0; i < 3; ++i) {
        if (i)
          s << ',';
        s << '[';
        for (int j = 0; j < 3; ++j) {
          if (j)
            s << ',';
          hex(s, t.transform().matrix(i, j));
        }
        s << ']';
      }
      s << "],\"translation\":";
      vec(s, t.transform().translationPart());
      s << ",\"basis\":";
      curve(s, t.basis());
    } else
      throw std::runtime_error("unsupported exporter curve");
  } else
    throw std::runtime_error("unsupported exporter curve");
  s << '}';
}
void exportFins(std::ostream &s, const Body &body, double legacyCap,
                int operand = -1, const BodyHistory *history = nullptr,
                int lowerOperand = -1) {
  s << '[';
  bool first = true;
  for (auto id : body.fins()) {
    const auto &fin = body.fin(id);
    const auto &edge = body.edge(fin.edge);
    const auto faceId = body.finFace(id);
    const auto &face = body.face(faceId);
    require(face.surface->type() == SurfaceType::Plane,
            "export requires actual Plane support");
    int originOperand = operand, originFace = faceId.index;
    if (history) {
      const auto &origins = history->origins(EntityKind::Face, faceId.index);
      require(origins.size() == 1 && origins.front().kind == EntityKind::Face,
              "explicit face provenance missing");
      originOperand = origins.front().operand;
      originFace = origins.front().index;
    }
    const bool migrated =
        history && originOperand == lowerOperand && !body.isLaminar(fin.edge);
    const auto &frame = static_cast<const Plane &>(*face.surface).frame();
    if (!first)
      s << ',';
    first = false;
    s << "{\"fin\":" << id.index << ",\"edge\":" << fin.edge.index
      << ",\"face\":" << faceId.index << ",\"source_operand\":" << originOperand
      << ",\"source_face\":" << originFace
      << ",\"migrated\":" << (migrated ? "true" : "false")
      << ",\"sense\":" << (fin.sense ? "true" : "false") << ",\"range\":[";
    hex(s, edge.range.lo);
    s << ',';
    hex(s, edge.range.hi);
    s << "],\"budget\":";
    hex(s, history ? legacyCap : fin.pcurveTolerance);
    s << ",\"legacy_cap\":";
    hex(s, legacyCap);
    s << ",\"fin_tolerance\":";
    hex(s, fin.pcurveTolerance);
    s << ",\"edge_tolerance\":";
    hex(s, edge.tolerance);
    s << ",\"standard_resolution\":";
    hex(s, linearResolution());
    s << ",\"plane\":{\"origin\":";
    vec(s, frame.origin());
    s << ",\"x\":";
    vec(s, frame.xDir());
    s << ",\"y\":";
    vec(s, frame.yDir());
    s << ",\"z\":";
    vec(s, frame.zDir());
    s << "},\"curve\":";
    curve(s, edge.curve);
    s << ",\"pcurve\":";
    curve(s, fin.pcurve);
    s << '}';
  }
  s << ']';
}
void exportCase(const std::string &directory, const std::string &name,
                const Body &upper, const Body &lower, const SewResult &result,
                const BodyHistory &history, const Options &options, double cap,
                double tolerance) {
  if (directory.empty())
    return;
  const int upperOperand = options.reverseInputs ? 1 : 0,
            lowerOperand = 1 - upperOperand;
  std::ofstream s(directory + "/" + name + ".json");
  s << "{\"case\":\"" << name << "\",\"tolerance\":";
  hex(s, tolerance);
  s << ",\"standard_resolution\":";
  hex(s, linearResolution());
  s << ",\"legacy_cap\":";
  hex(s, cap);
  s << ",\"source\":";
  std::ostringstream top, bottom;
  exportFins(top, upper, cap, upperOperand);
  exportFins(bottom, lower, cap, lowerOperand);
  auto a = top.str(), b = bottom.str();
  s << '[' << a.substr(1, a.size() - 2) << ',' << b.substr(1, b.size() - 2)
    << ']';
  s << ",\"actual\":";
  exportFins(s, result.body, cap, -1, &history, lowerOperand);
  s << "}\n";
}
void publicCase(const Options &options, const std::string &name,
                const std::string &directory) {
  auto upper = sourceSheet(true, options), lower = sourceSheet(false, options);
  require(checkBody(upper).empty() && checkBody(lower).empty(),
          "original sheets fail topology/geometric checker");
  const auto upperBefore = writeBodyBinary(upper),
             lowerBefore = writeBodyBinary(lower);
  const auto upperEdge = upper.edges().front();
  const auto originalTarget = upper.edge(upperEdge).curve;
  const auto lowerFin =
      lower.loopFins(lower.face(lower.faces().front()).loops.front())[2];
  const auto &sourceFin = lower.fin(lowerFin);
  const auto &sourceEdge = lower.edge(sourceFin.edge);
  const auto &sourcePlane = *lower.face(lower.finFace(lowerFin)).surface;
  const double tolerance = 1e-8 * options.scale;
  const double original = pcurveDeviation(
      sourcePlane, *sourceEdge.curve, *sourceFin.pcurve, sourceEdge.range, 16);
  const double cap = original + std::max(1e-7, 10 * tolerance);
  require(original <= linearResolution(),
          "source original fin is inconsistent before sewing");
  BodyHistory history;
  const auto result =
      options.reverseInputs
          ? sewSheets({&lower, &upper}, tolerance, false, &history)
          : sewSheets({&upper, &lower}, tolerance, false, &history);
  require(upperBefore == writeBodyBinary(upper) &&
              lowerBefore == writeBodyBinary(lower),
          "sewing mutated an original body");
  require(result.body.faces().size() == 2 && result.body.edges().size() == 7 &&
              result.freeEdges == 6 && result.shells == 1 && !result.closed,
          "operation omitted the intended shared edge or changed its sheet "
          "topology");
  require(checkBody(result.body).empty(),
          "assembled result fails original checker");
  exportCase(directory, name, upper, lower, result, history, options, cap,
             tolerance);
  const int lowerOperand = options.reverseInputs ? 0 : 1;
  int migratedCount = 0;
  double worst = 0, published = 0, edgeTolerance = 0, at = 0;
  for (auto id : result.body.fins()) {
    const auto &fin = result.body.fin(id);
    const auto &edge = result.body.edge(fin.edge);
    const auto faceId = result.body.finFace(id);
    const auto &face = result.body.face(faceId);
    const auto &origins = history.origins(EntityKind::Face, faceId.index);
    require(origins.size() == 1 && origins.front().kind == EntityKind::Face &&
                origins.front().index == 0,
            "declared face provenance lost");
    if (result.body.isLaminar(fin.edge))
      continue;
    require(edge.curve == originalTarget &&
                edge.range.lo == options.targetRange.lo &&
                edge.range.hi == options.targetRange.hi,
            "sewing changed the chosen target curve or its original parameter");
    if (origins.front().operand != lowerOperand)
      continue;
    ++migratedCount;
    const auto evaluate = [&](double t) {
      const auto uv = fin.pcurve->point(t);
      const double error =
          distance(face.surface->point(uv.x(), uv.y()), edge.curve->point(t));
      if (error > worst) {
        worst = error;
        at = t;
        published = fin.pcurveTolerance;
        edgeTolerance = edge.tolerance;
      }
    };
    for (int i = 0; i <= 256; ++i)
      evaluate(edge.range.lo + edge.range.length() * i / 256.);
    const double peak = options.reverseTarget ? 1 - 3. / 128 : 3. / 128;
    evaluate(edge.range.lo + edge.range.length() * peak);
#ifdef HAVE_PLANE_SEW_PROVIDER
    require(fin.pcurveTolerance > 0 && fin.pcurveTolerance <= cap,
            "migrated fin does not publish a finite bound within the fixed "
            "legacy cap");
    const double bound = detail::requirePCurveOnPlane(
        edge.curve, face.surface, fin.pcurve, edge.range, fin.pcurveTolerance);
    require(std::isfinite(bound) && bound <= fin.pcurveTolerance,
            "actual emitted fin violates its published certificate");
#endif
  }
  require(migratedCount == 1,
          "explicit source face does not identify exactly one remapped fin");
  std::cout << " source_original=" << original << " residual=" << worst
            << " legacy_cap=" << cap << " fin_tolerance=" << published
            << " edge_tolerance=" << edgeTolerance << " witness_t=" << at;
  require(worst <= cap,
          "actual remapped fin exceeds the original legacy 3D budget");
}
Body ruledSeamSheet(bool upper, double firstWeight, bool reverseTarget,
                    bool nonlinearCarrier) {
  const double y = upper ? 0 : -1;
  const std::vector<Vec3> vertices{{0,y,0},{1,y,0},{1,y+1,0},{0,y+1,0}};
  const std::vector<double> unitKnots{0,0,0,1,1,1};
  SurfacePtr carrier = std::make_shared<Plane>(Frame3());
  if (!upper) {
    std::vector<Vec3> poles;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        poles.emplace_back(i == 1 && nonlinearCarrier ? .25 : i * .5,
                           j * .5 - 1, j == 1 ? .25 : 0);
    carrier = std::make_shared<BSplineSurface>(2, 2, unitKnots, unitKnots,
                                               3, 3, std::move(poles));
  }
  std::vector<Body::BuildEdge> edges;
  std::vector<Body::BuildFin> fins;
  for (int i = 0; i < 4; ++i) {
    int a = i, b = (i + 1) % 4;
    const bool reverse = (upper && i == 0 && reverseTarget) || (!upper && i == 2);
    if (reverse)
      std::swap(a, b);
    const double vShift = upper ? 0 : 1;
    const Vec2 p(vertices[a].x(), vertices[a].y() + vShift);
    const Vec2 q(vertices[b].x(), vertices[b].y() + vShift);
    CurvePtr<3> edge;
    CurvePtr<2> pcurve;
    Interval range{0, 1};
    if (upper && i == 0) {
      range = {-2, 2};
      const double w = firstWeight;
      const std::vector<double> weights{w, w + (1-w)/3, w + 2*(1-w)/3, 1};
      const std::vector<double> knots{-2,-2,-2,-2,2,2,2,2};
      const std::array<double, 4> abscissae{0, 1 / (3 * weights[1]),
                                          2 / (3 * weights[2]), 1};
      // Elevazione a cubica del parametro razionale compresso x=q/(w+(1-w)q).
      std::vector<Vec3> poles;
      std::vector<Vec2> uv;
      for (double x : abscissae) {
        if (reverseTarget)
          x = 1 - x;
        poles.emplace_back(x, 0, 0);
        uv.emplace_back(x, 0);
      }
      edge = std::make_shared<BSplineCurve<3>>(3, knots, std::move(poles), weights);
      pcurve = std::make_shared<BSplineCurve<2>>(3, knots, std::move(uv), weights);
    } else {
      if (!upper && (i == 1 || i == 3)) {
        auto iso = static_cast<const BSplineSurface &>(*carrier).uIsoCurve(p[0]);
        auto poles = iso.poles();
        if (i == 3)
          std::reverse(poles.begin(), poles.end());
        edge = std::make_shared<BSplineCurve<3>>(2, unitKnots, std::move(poles));
      } else if (!upper && nonlinearCarrier) {
        edge = carrier->vIso(p[1]);
      } else {
        edge = std::make_shared<Line<3>>(vertices[a], vertices[b] - vertices[a]);
      }
      pcurve = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0,0,1,1},
                                               std::vector<Vec2>{p,q});
    }
    edges.push_back({a,b,std::move(edge),range,0});
    fins.push_back({i,!reverse,std::move(pcurve),0});
  }
  return Body::buildSheet(vertices, edges, {{carrier,true,{fins}}});
}

void certifiedRuledSeam(bool reverseTarget, bool reverseInputs) {
  const auto upper = ruledSeamSheet(true, 1e-6, reverseTarget, false);
  const auto lower = ruledSeamSheet(false, 1, false, false);
  require(checkBody(upper).empty() && checkBody(lower).empty(),
          "invalid source laminas");
  const auto upperBefore = writeBodyBinary(upper), lowerBefore = writeBodyBinary(lower);
  const auto targetId = upper.edges().front();
  const auto &target = upper.edge(targetId);
  const auto &targetBasis = static_cast<const BSplineCurve<3> &>(*target.curve);
  const std::vector<const Body *> operands =
      reverseInputs ? std::vector<const Body *>{&lower,&upper}
                    : std::vector<const Body *>{&upper,&lower};
  BodyHistory history;
  constexpr double tolerance = 1e-8, cap = 1e-7;
  const auto result = sewSheets(operands, tolerance, false, &history);
  require(result.body.faces().size() == 2 && result.body.edges().size() == 7 &&
              result.freeEdges == 6 && result.shells == 1 && !result.closed &&
              checkBody(result.body).empty(),
          "the sewn ruled sheet has invalid topology");
  int remappedCount = 0;
  for (auto id : result.body.fins()) {
    const auto &fin = result.body.fin(id);
    const auto faceId = result.body.finFace(id);
    const auto &face = result.body.face(faceId);
    if (result.body.isLaminar(fin.edge) || face.surface->type() != SurfaceType::BSpline)
      continue;
    ++remappedCount;
    const auto &edge = result.body.edge(fin.edge);
    const auto *uv = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
    const auto &origins = history.origins(EntityKind::Face, faceId.index);
    require(origins.size() == 1 && origins.front().operand == (reverseInputs ? 0 : 1) &&
                origins.front().kind == EntityKind::Face &&
                origins.front().index == lower.faces().front().index,
            "sewn face provenance lost");
    require(edge.curve == target.curve && edge.range.lo == target.range.lo &&
                edge.range.hi == target.range.hi && uv &&
                uv->degree() == targetBasis.degree() && uv->knots() == targetBasis.knots() &&
                uv->weights() == targetBasis.weights() && uv->poleCount() == 4,
            "shared edge or exact target parameter basis changed");
    for (std::size_t i = 0; i < uv->poles().size(); ++i)
      require(uv->poles()[i].x() == targetBasis.poles()[i].x() && uv->poles()[i].y() == 1,
              "inherited ruling coordinate changed");
    const auto proof = detail::surfaceCurveResidualBound(edge.curve, face.surface, fin.pcurve,
                                                          edge.range, fin.pcurveTolerance);
    require(fin.pcurveTolerance > 0 && fin.pcurveTolerance <= cap &&
                proof.status == detail::SurfaceCurveBoundStatus::Certified &&
                proof.upperBound <= fin.pcurveTolerance,
            "the actual emitted fin exceeds its continuous physical budget");
    std::cout << " bound_mm=" << proof.upperBound;
  }
  require(remappedCount == 1 && upperBefore == writeBodyBinary(upper) &&
              lowerBefore == writeBodyBinary(lower),
          "the expected fin was omitted or an input was changed");
}

enum class RationalUVTrace { None, SingleSpan, MultiSpan, TrimmedMultiSpan };

std::pair<CurvePtr<3>, CurvePtr<2>> piecewiseNonprojectiveSeam(bool upper, bool reverse) {
  // The source has two distinct quadratic pieces with different Y bends.
  // Its C0 join at u=.5 is also the critical knot of the UV trace.
  const double cut = (std::sqrt(113.) - 1.) / 14.;
  const std::array<double, 3> parameters = upper ? std::array<double, 3>{-2., -2. + 4. * cut, 2.}
                                                 : std::array<double, 3>{0., .5, 1.};
  const int degree = upper ? 4 : 2;
  std::vector<double> knots(degree + 1, parameters.front());
  std::vector<Vec3> edgePoles;
  std::vector<Vec2> uvPoles;
  for (int span = 0; span < 2; ++span) {
    const int direction = reverse ? -1 : 1;
    const double first = (reverse ? 1. : 0.) + direction * .5 * span;
    const double last = first + direction * .5;
    const double bend = (span == 0) != reverse ? .0625 : -.03125;
    // Values (u, worldY, u²) in the quadratic Bernstein basis.
    const Vec3 a(first, 0., first * first), b((first + last) / 2., bend, first * last),
               c(last, 0., last * last);
    std::vector<Vec3> controls{a, b, c};
    if (upper) {
      const double x0 = span ? cut : 0., x1 = span ? 1. : cut;
      // q(x)=x/8+7x²/8. Normalize q to this source span.
      const double middle = (1. + 14. * x0) / (2. + 14. * (x0 + x1));
      const Vec3 ab = (1. - middle) * a + middle * b, bc = (1. - middle) * b + middle * c;
      controls = {a, ab, b / 3. + (2. / 3.) * ((1. - middle) * ab + middle * bc), bc, c};
    }
    for (int i = span ? 1 : 0; i <= degree; ++i) {
      const double u = controls[i].x(), y = controls[i].y(), square = controls[i].z();
      const double v = .125 + .25 * u + .5 * y + (upper ? 0. : .5 + .25 * (u - square));
      edgePoles.emplace_back(.4 * u + .6 * square, y, .5 * (u - square));
      uvPoles.emplace_back(u, v);
    }
    knots.insert(knots.end(), degree + span, parameters[span + 1]);
  }
  return {std::make_shared<BSplineCurve<3>>(degree, knots, std::move(edgePoles)),
          std::make_shared<BSplineCurve<2>>(degree, knots, std::move(uvPoles))};
}


// Compose the rational quadratic in homogeneous power coordinates to provide
// a target independent of the kernel's Bernstein blossom implementation.
template<int N>
BSplineCurve<N> rationalQuinticTarget(const std::array<Vec<N>, 3> &poles, bool reverse) {
  constexpr int degree = 10;
  constexpr std::array<double, 6> map{0., .375, .25, 0., 0., .375};
  const std::array<double, 3> w{reverse ? 2.25 : 1., 1.5, reverse ? 1. : 2.25};
  const auto bernstein = [](int index, int exponent) {
    if (index < exponent) return 0.;
    double value = 1.;
    for (int j = 0; j < exponent; ++j) value *= double(index - j) / (degree - j);
    return value;
  };
  std::vector<Vec<N>> transformed;
  std::vector<double> weights;
  for (int k = 0; k <= degree; ++k) {
    double q = 0., q2 = 0.;
    for (int i = 1; i <= 5; ++i) {
      q += map[i] * bernstein(k, i);
      for (int j = 1; j <= 5; ++j)
        q2 += map[i] * map[j] * bernstein(k, i + j);
    }
    const double a = (1. - 2. * q + q2) * w[0], b = 2. * (q - q2) * w[1], c = q2 * w[2];
    weights.push_back(a + b + c);
    transformed.push_back((a * poles[0] + b * poles[1] + c * poles[2]) / weights.back());
  }
  std::vector<double> knots(2 * (degree + 1), 2.);
  std::fill_n(knots.begin(), degree + 1, -2.);
  return BSplineCurve<N>(degree, std::move(knots), std::move(transformed), std::move(weights));
}

Body curvedSeamSheet(bool upper, bool reverseTarget, bool quadratic, bool oblique, bool curvedUV = false, bool trimmedUV = false, RationalUVTrace rationalUV = RationalUVTrace::None, bool favorQuartic = false, int mapDegree = 0, bool mapMultiSpan = false, bool piecewise = false, bool rationalQuintic = false) {
  const double y = upper ? 0 : -1;
  const std::vector<Vec3> vertices{{0,y,0},{1,y,0},{1,y+1,0},{0,y+1,0}};
  const std::vector<double> knots{0,0,0,1,1,1};
  std::vector<Vec3> poles;
  // With curvedUV, the carrier subtracts u(1-u)/2 from world Y.
  // Its horizontal boundaries therefore inherit quadratic UV traces.
  for (int u = 0; u < 3; ++u)
    for (int v = 0; v < 3; ++v)
      poles.emplace_back(u == 1 ? .2 : u * .5,
                         (oblique ? y + v - .25 - u * .25 : y + v * .5) -
                             (curvedUV && u == 1 ? .25 : 0),
                         u == 1 ? .25 : 0);
  const auto carrier = std::make_shared<BSplineSurface>(2, 2, knots, knots, 3, 3, poles);
  std::vector<Body::BuildEdge> edges;
  std::vector<Body::BuildFin> fins;
  for (int i = 0; i < 4; ++i) {
    int a = i, b = (i + 1) % 4;
    const bool reverse = (upper && i == 0 && reverseTarget) || (!upper && i == 2);
    if (reverse)
      std::swap(a, b);
    const auto parameters = [&](int index) {
      const auto &vertex = vertices[index];
      const double u = vertex.x(), v = vertex.y() - y;
      return Vec2(u, oblique ? .125 + .5 * v + .25 * u : v);
    };
    const Vec2 p = parameters(a), q = parameters(b);
    CurvePtr<3> edge;
    CurvePtr<2> uv;
    Interval range{0, 1};
    if (piecewise && ((upper && i == 0) || (!upper && i == 2))) {
      std::tie(edge, uv) = piecewiseNonprojectiveSeam(upper, upper && reverse);
      range = edge->domain();
    } else if (upper && i == 0 && rationalQuintic) {
      const auto rationalEdge = rationalQuinticTarget<3>(
          {vertices[a], Vec3(.2, 0., .25), vertices[b]}, reverse);
      const auto trace = rationalQuinticTarget<2>({p, (p + q) / 2., q}, reverse);
      edge = std::make_shared<BSplineCurve<3>>(rationalEdge);
      uv = std::make_shared<BSplineCurve<2>>(trace.insertKnot(0));
      range = rationalEdge.domain();
    } else if (!upper && i == 2 && rationalQuintic) {
      // This weighting changes the parameter of the same quadratic conic.
      const std::vector<double> weights{1., 1.5, 2.25};
      edge = std::make_shared<BSplineCurve<3>>(2, knots,
          std::vector<Vec3>{{0,0,0},{.2,0,.25},{1,0,0}}, weights);
      const Vec2 mid = (p + q) / 2. + Vec2(0., .125);
      if (trimmedUV) {
        uv = std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0,0,0,1,1,2,2,2},
            std::vector<Vec2>{p, mid, q, q + Vec2(0., .125), q + Vec2(0., .25)},
            std::vector<double>{1., 1.5, 2.25, 1., 1.});
      } else {
        uv = std::make_shared<BSplineCurve<2>>(2, knots, std::vector<Vec2>{p, mid, q}, weights);
      }
    } else if (upper && i == 0 && mapDegree >= 4) {
      // Expand C(q) independently in the power basis. The sextic has
      // a nonzero third derivative at the start.
      const std::array<std::array<double, 7>, 3> coefficients{{
          {0., .5, .25, 0., .25, 0., 0.},
          {0., .375, .25, 0., 0., .375, 0.},
          {0., .375, .25, .125, 0., 0., .25},
      }};
      const auto &powers = coefficients.at(mapDegree - 4);
      const auto monomial = [](int index, int exponent, int degree) {
        if (index < exponent) return 0.;
        double value = 1.;
        for (int j = 0; j < exponent; ++j) value *= double(index - j) / (degree - j);
        return value;
      };
      const int degree = 2 * mapDegree;
      std::vector<Vec3> controls;
      for (int k = 0; k <= degree; ++k) {
        double u = 0., square = 0.;
        for (int a = 1; a <= mapDegree; ++a) {
          u += powers[a] * monomial(k, a, degree);
          for (int b = 1; b <= mapDegree; ++b)
            square += powers[a] * powers[b] * monomial(k, a + b, degree);
        }
        const double x = reverse ? .4 * (1. - u) + .6 * (1. - 2. * u + square) : .4 * u + .6 * square;
        controls.emplace_back(x, 0., .5 * (u - square));
      }
      range = {-2, 2};
      std::vector<double> edgeKnots(2 * (degree + 1), 2.);
      std::fill_n(edgeKnots.begin(), degree + 1, -2.);
      edge = std::make_shared<BSplineCurve<3>>(degree, std::move(edgeKnots), std::move(controls));
      std::vector<double> traceKnots(2 * (mapDegree + 1), 2.);
      std::fill_n(traceKnots.begin(), mapDegree + 1, -2.);
      std::vector<Vec2> traceControls;
      for (int k = 0; k <= mapDegree; ++k) {
        double fraction = 0.;
        for (int a = 1; a <= mapDegree; ++a)
          fraction += powers[a] * monomial(k, a, mapDegree);
        traceControls.push_back(p + (q - p) * fraction);
      }
      const BSplineCurve<2> trace(mapDegree, std::move(traceKnots), std::move(traceControls));
      uv = std::make_shared<BSplineCurve<2>>(mapMultiSpan ? trace.insertKnot(0) : trace);
    } else if (upper && i == 0 && mapDegree == 3) {
      // Bernstein q=(0,1/8,5/8,1). Independently expand the 3D curve
      // C(q)=(2q/5+3q²/5,0,q(1-q)/2), or use C(1-q) in reverse.
      const std::vector<Vec3> forward{
          {0,0,0}, {1./40,0,1./32}, {137./1600,0,61./640}, {631./3200,0,203./1280},
          {657./1600,0,101./640}, {7./10,0,3./32}, {1,0,0}};
      const std::vector<Vec3> backward{
          {1,0,0}, {9./10,0,1./32}, {1097./1600,0,61./640}, {1351./3200,0,203./1280},
          {337./1600,0,101./640}, {3./40,0,3./32}, {0,0,0}};
      range = {-2,2};
      std::vector<double> sexticKnots(14, 2);
      std::fill_n(sexticKnots.begin(), 7, -2);
      edge = std::make_shared<BSplineCurve<3>>(6, std::move(sexticKnots), reverse ? backward : forward);
      const BSplineCurve<2> trace(3, {-2,-2,-2,-2,2,2,2,2},
          {p, p + (q - p) / 8, p + (q - p) * (5./8), q});
      uv = std::make_shared<BSplineCurve<2>>(mapMultiSpan ? trace.insertKnot(0) : trace);
    } else if (upper && i == 0 && quadratic) {
      // q(x) = x/8 + 7x^2/8 (or 1-q after reversing the edge).
      // Compose q with C(u) = (2u/5+3u^2/5, 0, u(1-u)/2).
      const std::vector<Vec3> forward{
          {0,0,0}, {1./80,0,1./64}, {163./1920,0,79./768},
          {1./4,0,15./64}, {1,0,0}};
      const std::vector<Vec3> reversePoles{
          {1,0,0}, {19./20,0,1./64}, {1283./1920,0,79./768},
          {3./16,0,15./64}, {0,0,0}};
      range = {-2,2};
      edge = std::make_shared<BSplineCurve<3>>(4,
          std::vector<double>{-2,-2,-2,-2,-2,2,2,2,2,2}, reverse ? reversePoles : forward);
      const BSplineCurve<2> trace(2, {-2,-2,-2,2,2,2}, {p, p + (q - p) / 16, q});
      uv = std::make_shared<BSplineCurve<2>>(favorQuartic ? trace.insertKnot(0) : trace);
    } else if (upper && i == 0) {
      // Compose the quadratic isoparametric with x/(w(1-x)+x), then
      // elevate its homogeneous degree from two to three.
      constexpr double w = 1e-6;
      const double start = reverse ? 1 : 0, end = 1 - start;
      const std::vector<double> weights{w*w, (w*w+2*w)/3, (2*w+1)/3, 1};
      const std::vector<double> cubicKnots{-2,-2,-2,-2,2,2,2,2};
      const std::vector<Vec3> homogeneous{
          {start*w*w,0,0}, {(start*w*w+.4*w)/3,0,.5*w/3},
          {(.4*w+end)/3,0,.5*w/3}, {end,0,0}};
      const std::vector<double> parameters{start*w*w, (start*w*w+(start+end)*w)/3,
                                           ((start+end)*w+end)/3, end};
      std::vector<Vec3> cartesian;
      std::vector<Vec2> parameterPoles;
      for (int j = 0; j < 4; ++j) {
        cartesian.push_back(homogeneous[j] / weights[j]);
        const double u = parameters[j] / weights[j];
        parameterPoles.emplace_back(u, oblique ? .125 + .25 * u : 0);
      }
      range = {-2, 2};
      edge = std::make_shared<BSplineCurve<3>>(3, cubicKnots, cartesian, weights);
      uv = std::make_shared<BSplineCurve<2>>(3, cubicKnots, parameterPoles, weights);
      if (rationalUV != RationalUVTrace::None) {
        // Give the representative the higher remap cost in either operand order.
        const auto &trace = static_cast<const BSplineCurve<2> &>(*uv);
        uv = std::make_shared<BSplineCurve<2>>(trace.insertKnot(-1).insertKnot(0).insertKnot(1));
      }
    } else if (!upper && rationalUV != RationalUVTrace::None && i == 2) {
      // Both quadratics use the same projective parameter on the curved seam.
      const std::vector<double> weights{.25, .5, 1};
      BSplineCurve<2> trace(2, knots, {p, (p + q) / 2 + Vec2(0, .125), q}, weights);
      if (rationalUV == RationalUVTrace::TrimmedMultiSpan) {
        // The inactive continuation at the C0 trim is not a seam trace.
        trace = BSplineCurve<2>(2, {0,0,0,1,1,2,2,2},
            {p, (p + q) / 2 + Vec2(0, .125), q, q + Vec2(0, .125), q + Vec2(0, .25)},
            {.25,.5,1,1,1});
      }
      if (rationalUV != RationalUVTrace::SingleSpan)
        trace = trace.insertKnot(.375);
      uv = std::make_shared<BSplineCurve<2>>(std::move(trace));
      edge = std::make_shared<BSplineCurve<3>>(2, knots,
          std::vector<Vec3>{{0,1+y,0},{.2,1+y,.25},{1,1+y,0}}, weights);
    } else {
      if (i == 0 || i == 2) {
        // In the oblique carrier coordinates v=.125+.5*(worldY-y)+.25*u.
        // Along this UV segment the carrier is the same quadratic in X/Z.
        const double edgeY = vertices[a].y();
        std::vector<Vec3> controls{{0,edgeY,0},{.2,edgeY,.25},{1,edgeY,0}};
        if (p[0] > q[0])
          std::reverse(controls.begin(), controls.end());
        if (!upper && i == 2) {
          // The reverse correspondence starts at the trim's upper C0 knot.
          // Its right-hand tangent belongs to the unused continuation.
          controls.emplace_back(1, .25, .25);
          controls.emplace_back(1, .5, .5);
          edge = std::make_shared<BSplineCurve<3>>(2,
              std::vector<double>{0,0,0,1,1,2,2,2}, std::move(controls));
        } else {
          edge = std::make_shared<BSplineCurve<3>>(2, knots, std::move(controls));
        }
      } else {
        edge = std::make_shared<Line<3>>(vertices[a], vertices[b] - vertices[a]);
      }
      if (trimmedUV && i == 2) {
        // Extend the same quadratic polynomial to [-.5, 1.5] while keeping the
        // seam edge on [0, 1]. The original seam controls must be recovered.
        const Vec2 delta = q - p;
        uv = std::make_shared<BSplineCurve<2>>(2, std::vector<double>{-.5,-.5,-.5,1.5,1.5,1.5},
            std::vector<Vec2>{p - delta / 2 - Vec2(0, .1875), (p + q) / 2 + Vec2(0, .3125),
                              q + delta / 2 - Vec2(0, .1875)});
      } else if (curvedUV && (i == 0 || i == 2)) {
        uv = std::make_shared<BSplineCurve<2>>(2, knots,
            std::vector<Vec2>{p, (p + q) / 2 + Vec2(0, .125), q});
      } else {
        uv = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0,0,1,1},
                                              std::vector<Vec2>{p,q});
      }
    }
    if (!upper && i == 2 && mapMultiSpan) {
      const auto &trace = static_cast<const BSplineCurve<2> &>(*uv);
      uv = std::make_shared<BSplineCurve<2>>(trace.insertKnot(13./32));
    }
    edges.push_back({a,b,edge,range,0});
    fins.push_back({i,!reverse,uv,0});
  }
  return Body::buildSheet(vertices, edges, {{carrier,true,{fins}}});
}

void certifiedCurvedSeam(bool reverseTarget, bool reverseInputs, bool quadratic, bool oblique, bool curvedUV = false, bool trimmedUV = false, RationalUVTrace rationalUV = RationalUVTrace::None) {
  const auto upper = curvedSeamSheet(true, reverseTarget, quadratic, oblique, false, false, rationalUV);
  const auto lower = curvedSeamSheet(false, false, false, oblique, curvedUV, trimmedUV, rationalUV);
  const bool multispanUV = rationalUV == RationalUVTrace::MultiSpan ||
                           rationalUV == RationalUVTrace::TrimmedMultiSpan;
  require(checkBody(upper).empty() && checkBody(lower).empty(), "invalid source laminas");
  const auto upperBefore = writeBodyBinary(upper), lowerBefore = writeBodyBinary(lower);
  const auto &target = upper.edge(upper.edges().front());
  const auto lowerSurface = lower.face(lower.faces().front()).surface;
  const std::vector<const Body *> operands = reverseInputs
      ? std::vector<const Body *>{&lower,&upper} : std::vector<const Body *>{&upper,&lower};
  BodyHistory history;
  constexpr double tolerance = 1e-8, cap = 1e-7;
  const auto result = sewSheets(operands, tolerance, false, &history);
  require(result.freeEdges == 6 && result.shells == 1 && !result.closed &&
              result.body.faces().size() == 2 && result.body.edges().size() == 7 &&
              checkBody(result.body).empty(),
          "curved seam did not produce a valid sheet");
  int remappedCount = 0;
  for (auto id : result.body.fins()) {
    const auto &fin = result.body.fin(id);
    const auto faceId = result.body.finFace(id);
    const auto &face = result.body.face(faceId);
    if (result.body.isLaminar(fin.edge) || face.surface != lowerSurface)
      continue;
    ++remappedCount;
    const auto &edge = result.body.edge(fin.edge);
    const auto *uv = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
    const auto &origins = history.origins(EntityKind::Face, faceId.index);
    require(origins.size() == 1 && origins.front().operand == (reverseInputs ? 0 : 1) &&
                origins.front().kind == EntityKind::Face &&
                origins.front().index == lower.faces().front().index,
            "sewn face provenance lost");
    require(edge.curve == target.curve && edge.range.lo == target.range.lo &&
                edge.range.hi == target.range.hi && uv && uv->degree() == (quadratic || curvedUV ? 2 : 1) &&
                uv->isRational() != quadratic && uv->poleCount() == (multispanUV ? 4 : quadratic || curvedUV ? 3 : 2) &&
                (multispanUV || std::all_of(uv->poles().begin(), uv->poles().end(),
                            [&](const Vec2 &p) { return p.y() == (oblique ? .625 + .25 * p.x() : 1)
                                             + (curvedUV && p.x() == .5 ? .125 : 0); })),
            "curved seam lost the representative parameter or inherited UV trace");
    if (multispanUV) {
      const double fraction = reverseTarget ? .625 : .375;
      const double scale = reverseTarget ? 2e6 : 5e5;
      const double mapped = -2 + 4 * fraction / (scale * (1 - fraction) + fraction);
      require(std::abs(uv->knots()[3] - mapped) <= 1e-14,
              "projective remap misplaced the interior knot");
      const auto &oldTrace = static_cast<const BSplineCurve<2> &>(
          *lower.fin(lower.fins()[2]).pcurve);
      for (int i = 0; i < uv->poleCount(); ++i)
        require(distance(uv->poles()[i], oldTrace.poles()[reverseTarget ? uv->poleCount() - 1 - i : i])
                    < 1e-14, "projective remap changed a multispan UV pole");
    }
    if (trimmedUV)
      require(uv->poles()[0].x() == (reverseTarget ? 1 : 0) &&
                  uv->poles()[1].x() == .5 && uv->poles()[2].x() == (reverseTarget ? 0 : 1),
              "projective remap did not preserve the restricted UV controls in edge order");
    const auto proof = detail::surfaceCurveResidualBound(edge.curve, face.surface, fin.pcurve,
                                                          edge.range, fin.pcurveTolerance,
                                                          detail::SurfaceCurveEdgeDegree::CubicOrQuartic);
    require(fin.pcurveTolerance > 0 && fin.pcurveTolerance <= cap &&
                proof.status == detail::SurfaceCurveBoundStatus::Certified &&
                proof.upperBound <= fin.pcurveTolerance,
            "the actual emitted curved fin exceeds its continuous physical budget");
    if (quadratic) {
      const auto &spline = dynamic_cast<const BSplineCurve<3> &>(*edge.curve);
      auto poles = spline.poles();
      // A middle pole perturbation preserves endpoints and initial speed.
      poles[2][2] += 1e-5;
      const auto nonmatching = std::make_shared<BSplineCurve<3>>(spline.degree(), spline.knots(),
                                                               std::move(poles));
      require(detail::surfaceCurveResidualBound(edge.curve, face.surface, fin.pcurve, edge.range, cap)
                  .status == detail::SurfaceCurveBoundStatus::Unsupported,
              "quartic edges must remain outside the default proof scope");
      const auto perturbed = detail::surfaceCurveResidualBound(nonmatching, face.surface, fin.pcurve,
          edge.range, cap, detail::SurfaceCurveEdgeDegree::CubicOrQuartic);
      require(perturbed.status == detail::SurfaceCurveBoundStatus::Failed,
              "a quartic edge with an out-of-budget interior displacement was certified");
    }
    if (curvedUV) {
      const auto &spline = dynamic_cast<const BSplineCurve<3> &>(*edge.curve);
      auto poles = spline.poles();
      // A pole displacement preserves both endpoints and the initial jet.
      poles[2][1] += 1e-5;
      const auto nonmatching = std::make_shared<BSplineCurve<3>>(spline.degree(), spline.knots(),
                                                               std::move(poles), spline.weights());
      const auto perturbed = detail::surfaceCurveResidualBound(nonmatching, face.surface, fin.pcurve,
                                                               edge.range, cap);
      require(perturbed.status == detail::SurfaceCurveBoundStatus::Failed,
              "a cubic edge with an out-of-budget interior displacement was certified");
    }
    std::cout << " bound_mm=" << proof.upperBound;
  }
  require(remappedCount == 1 && upperBefore == writeBodyBinary(upper) &&
              lowerBefore == writeBodyBinary(lower),
          "the expected fin was omitted or an input was changed");
}

void certifiedNonprojectiveCurvedUVSeam(bool reverseTarget, bool reverseInputs, bool trimmed, bool piecewise = false) {
  const auto upper = curvedSeamSheet(true, reverseTarget, true, true, false, false,
                                     RationalUVTrace::None, true, false, false, piecewise);
  const auto lower = curvedSeamSheet(false, false, false, true, true, trimmed,
                                     RationalUVTrace::None, false, false, false, piecewise);
  require(checkBody(upper).empty() && checkBody(lower).empty(), "invalid source laminas");
  const auto upperBefore = writeBodyBinary(upper), lowerBefore = writeBodyBinary(lower);
  const auto &target = upper.edge(upper.edges().front());
  const auto lowerSurface = lower.face(lower.faces().front()).surface;
  const auto &source = lower.fin(lower.fins()[2]);
  const std::vector<const Body *> operands = reverseInputs
      ? std::vector<const Body *>{&lower,&upper} : std::vector<const Body *>{&upper,&lower};
  constexpr double tolerance = 1e-8, cap = 1e-7;
  const auto result = sewSheets(operands, tolerance, false);
  require(result.freeEdges == 6 && result.shells == 1 && !result.closed &&
              result.body.faces().size() == 2 && result.body.edges().size() == 7 &&
              checkBody(result.body).empty(),
          "nonprojective seam did not produce a valid sheet");
  int remappedCount = 0;
  for (auto id : result.body.fins()) {
    const auto &fin = result.body.fin(id);
    const auto &face = result.body.face(result.body.finFace(id));
    if (result.body.isLaminar(fin.edge) || face.surface != lowerSurface) continue;
    ++remappedCount;
    const auto &edge = result.body.edge(fin.edge);
    const auto *uv = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
    require(edge.curve == target.curve && edge.range.lo == target.range.lo &&
                edge.range.hi == target.range.hi && uv && uv->degree() == 4 &&
                uv->poleCount() == (piecewise ? 9 : 5) && !uv->isRational(),
            "the sewn fin lost the inherited quartic trace");
    if (piecewise) {
      const double mapped = -2. + 4. * (std::sqrt(113.) - 1.) / 14.;
      require(std::fabs(uv->knots()[5] - mapped) < 2e-15 && uv->multiplicity(uv->knots()[5]) == 4,
              "the mapped C0 knot of the two distinct UV pieces was lost");
    }
    for (double x : {0., .125, .5, .875, 1.}) {
      const double mapped = x / 8 + 7 * x * x / 8;
      const auto expected = source.pcurve->point(reverseTarget ? 1 - mapped : mapped);
      require(distance(uv->point(-2 + 4 * x), expected) <= 1e-14,
              "the sewn fin changed the inherited UV trace");
    }
    const auto proof = detail::surfaceCurveResidualBound(edge.curve, face.surface, fin.pcurve,
        edge.range, fin.pcurveTolerance, detail::SurfaceCurveEdgeDegree::CubicOrQuartic);
    require(fin.pcurveTolerance > 0 && fin.pcurveTolerance <= cap &&
                proof.status == detail::SurfaceCurveBoundStatus::Certified &&
                proof.upperBound <= fin.pcurveTolerance,
            "the actual emitted quartic fin exceeds its continuous physical budget");
    const auto &spline = static_cast<const BSplineCurve<3> &>(*edge.curve);
    auto poles = spline.poles();
    // The interior displacement leaves both endpoint positions and tangents unchanged.
    poles[piecewise ? 6 : 2][1] += 1e-5;
    const auto displaced = std::make_shared<BSplineCurve<3>>(4, spline.knots(), std::move(poles));
    const auto rejected = detail::surfaceCurveResidualBound(displaced, face.surface, fin.pcurve,
        edge.range, cap, detail::SurfaceCurveEdgeDegree::CubicOrQuartic);
    require(rejected.status == detail::SurfaceCurveBoundStatus::Failed,
            "an interior displacement of the quartic representative was certified");
    std::cout << " bound_mm=" << proof.upperBound;
  }
  require(remappedCount == 1 && upperBefore == writeBodyBinary(upper) &&
              lowerBefore == writeBodyBinary(lower),
          "the quartic fin was omitted or an input was changed");
}

void ruledSeamFallback() {
  const auto lower = ruledSeamSheet(false, 1, false, true);
  const auto moderate = ruledSeamSheet(true, .1, false, false);
  const auto accepted = sewSheets({&moderate,&lower}, 1e-8, false);
  require(accepted.freeEdges == 6 && accepted.shells == 1 &&
              checkBody(accepted.body).empty(),
          "the legacy fit must still join a valid nonlinear carrier parameter");
  int fittedCount = 0;
  for (auto id : accepted.body.fins()) {
    const auto &fin = accepted.body.fin(id);
    const auto &carrier = *accepted.body.face(accepted.body.finFace(id)).surface;
    if (accepted.body.isLaminar(fin.edge) || carrier.type() != SurfaceType::BSpline)
      continue;
    ++fittedCount;
    const double witness = -1.6;
    const Vec3 point = accepted.body.edge(fin.edge).curve->point(witness);
    const Vec2 uv = fin.pcurve->point(witness);
    require(distance(carrier.point(point.x(), 1), point) > .05 &&
                distance(carrier.point(uv.x(), uv.y()), point) < 1e-7 &&
                fin.pcurveTolerance == 0,
            "invalid affine-in-position proposal was published on the nonlinear carrier");
  }
  require(fittedCount == 1, "legacy fit did not emit the curved seam fin");
  const auto compressed = ruledSeamSheet(true, 1e-6, false, false);
  const auto upperBefore = writeBodyBinary(compressed), lowerBefore = writeBodyBinary(lower);
  BodyHistory history(1, {1}, {1}, {1}, 1, 1, 1);
  bool rejected = false;
  try {
    sewSheets({&compressed,&lower}, 1e-8, false, &history);
  } catch (const std::domain_error &error) {
    rejected = std::string(error.what()).find("fitCurve:") != std::string::npos;
  }
  require(rejected && history.operandCount() == 0 && history.resultSize(EntityKind::Face) == 0 &&
              upperBefore == writeBodyBinary(compressed) && lowerBefore == writeBodyBinary(lower),
          "failed curved remapping returned output or changed input history or operands");
}

void certifiedHigherMapCurvedUVSeam(int mapDegree, bool reverseTarget, bool reverseInputs, bool trimmed, bool multiSpan, bool rational = false) {
  const auto upper = curvedSeamSheet(true, reverseTarget, false, true, false, false,
                                     RationalUVTrace::None, false, mapDegree, multiSpan, false, rational);
  const auto lower = curvedSeamSheet(false, false, false, true, true, trimmed,
                                     RationalUVTrace::None, false, 0, multiSpan, false, rational);
  require(checkBody(upper).empty() && checkBody(lower).empty(), "invalid polynomial-map source laminas");
  const auto upperBefore = writeBodyBinary(upper), lowerBefore = writeBodyBinary(lower);
  const auto &target = upper.edge(upper.edges().front());
  const auto carrier = lower.face(lower.faces().front()).surface;
  const auto &source = lower.fin(lower.fins()[2]);
  const std::vector<const Body *> operands = reverseInputs
      ? std::vector<const Body *>{&lower, &upper} : std::vector<const Body *>{&upper, &lower};
  constexpr double tolerance = 1e-8, cap = 1e-7;
  const auto sewn = sewSheets(operands, tolerance, false);
  require(sewn.freeEdges == 6 && sewn.shells == 1 && !sewn.closed &&
              sewn.body.faces().size() == 2 && sewn.body.edges().size() == 7 &&
              checkBody(sewn.body).empty(),
          "polynomial-map seam did not produce a valid sheet");
  const int degree = 2 * mapDegree;
  const auto map = [mapDegree](double x) {
    if (mapDegree == 3) return x * (3 + x * (9 - 4 * x)) / 8;
    if (mapDegree == 4) return x * (2 + x * (1 + x * x)) / 4;
    if (mapDegree == 5) return x * (3 + x * (2 + 3 * x * x * x)) / 8;
    return x * (3 + x * (2 + x * (1 + 2 * x * x * x))) / 8;
  };
  int remapped = 0;
  for (const auto id : sewn.body.fins()) {
    const auto &fin = sewn.body.fin(id);
    const auto &surface = sewn.body.face(sewn.body.finFace(id)).surface;
    if (sewn.body.isLaminar(fin.edge) || surface != carrier) continue;
    ++remapped;
    const auto &edge = sewn.body.edge(fin.edge);
    const auto *uv = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
    require(edge.curve == target.curve && edge.range.lo == target.range.lo &&
                edge.range.hi == target.range.hi && uv && uv->degree() == degree &&
                uv->poleCount() == (multiSpan ? 2 * degree + 1 : degree + 1) && uv->isRational() == rational,
            "the polynomial-map seam lost the inherited trace");
    if (multiSpan) {
      const double knot = uv->knots()[degree + 1];
      const double x = (knot + 2) / 4;
      const double mapped = map(x);
      require(uv->multiplicity(knot) == degree &&
                  std::abs((reverseTarget ? 1 - mapped : mapped) - 13./32) <= 1e-14,
              "the polynomial-map seam misplaced the active UV knot");
    }
    for (double x : {0., .125, .5, .875, 1.}) {
      const double mapped = map(x);
      const auto expected = source.pcurve->point(reverseTarget ? 1 - mapped : mapped);
      require(distance(uv->point(-2 + 4 * x), expected) <= 1e-14,
              "the polynomial-map seam changed the inherited UV trace");
    }
    using EdgeDegree = detail::SurfaceCurveEdgeDegree;
    const std::array policies{EdgeDegree::CubicQuarticOrSextic, EdgeDegree::CubicQuarticSexticOrOctic,
                              EdgeDegree::CubicQuarticSexticOcticOrDecic, EdgeDegree::Sewing};
    const auto policy = policies.at(mapDegree - 3);
    const auto proof = detail::surfaceCurveResidualBound(edge.curve, surface, fin.pcurve,
        edge.range, fin.pcurveTolerance, policy);
    require(fin.pcurveTolerance > 0 && fin.pcurveTolerance <= cap &&
                proof.status == detail::SurfaceCurveBoundStatus::Certified &&
                proof.upperBound <= fin.pcurveTolerance,
            "the emitted mapped fin exceeds its continuous physical budget");
    const auto &spline = static_cast<const BSplineCurve<3> &>(*edge.curve);
    auto poles = spline.poles();
    poles[degree / 2][1] += 1e-5;
    const auto displaced = std::make_shared<BSplineCurve<3>>(degree, spline.knots(), std::move(poles), spline.weights());
    const auto rejected = detail::surfaceCurveResidualBound(displaced, surface, fin.pcurve,
        edge.range, cap, policy);
    require(rejected.status == detail::SurfaceCurveBoundStatus::Failed,
            "an interior displacement with the same endpoint jets was certified");
    std::cout << " bound_mm=" << proof.upperBound;
  }
  require(remapped == 1 && upperBefore == writeBodyBinary(upper) &&
              lowerBefore == writeBodyBinary(lower),
          "the mapped fin was omitted or an input was changed");
}

void publicFailures() {
  auto upper = sourceSheet(true, {}), lower = sourceSheet(false, {});
  const auto a = writeBodyBinary(upper), b = writeBodyBinary(lower);
  auto token = std::make_shared<std::atomic<bool>>(true);
  CancellationScope scope(token);
  bool cancelled = false;
  try {
    sewSheets({&upper, &lower}, 1e-8, false);
  } catch (const OperationCancelled &) {
    cancelled = true;
  }
  require(cancelled && a == writeBodyBinary(upper) &&
              b == writeBodyBinary(lower),
          "cancelled sewing changed source bodies or returned output");
}
#ifdef HAVE_PLANE_SEW_PROVIDER
void normalResidual() {
  auto plane = std::make_shared<Plane>(Frame3());
  auto edge = std::make_shared<Line<3>>(Vec3(0, 0, 5e-8), Vec3(1, 0, 0));
  double deviation = 123;
  const auto pc =
      detail::fitPCurveOnPlane(edge, plane, {-2, 5}, 1e-8, 1e-7, &deviation);
  require(pc && deviation >= 5e-8 && deviation <= 1e-7,
          "normal target residual was discarded or the legacy cap was raised");
  require(detail::requirePCurveOnPlane(edge, plane, pc, {-2, 5}, deviation) <=
              deviation,
          "returned final candidate lacks a whole-domain residual bound");
  auto far = std::make_shared<Line<3>>(Vec3(0, 0, 2e-7), Vec3(1, 0, 0));
  deviation = 123;
  bool rejected = false;
  try {
    detail::fitPCurveOnPlane(far, plane, {-2, 5}, 1e-8, 1e-7, &deviation);
  } catch (const std::domain_error &) {
    rejected = true;
  }
  require(rejected && deviation == 123,
          "off-plane rejection published partial deviation or widened the cap");
}
void physicalMetric() {
  auto basis = std::make_shared<BSplineCurve<3>>(
      4, std::vector<double>{0, 0, 0, 0, 0, 1, 1, 1, 1, 1},
      std::vector<Vec3>{{0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {1, 0, 0}});
  const Vec3 origin(4, -8, 2);
  auto edge = std::make_shared<TransformedCurve>(
      std::make_shared<TrimmedCurve<3>>(basis, 0, 1),
      Transform3::translation(origin));
  auto plane = std::make_shared<Plane>(
      Frame3::fromAxes(origin, {1e-12, 0, 0}, {.25, 1, 0}, {0, 0, 1}));
  double deviation = 123;
  const auto pc =
      detail::fitPCurveOnPlane(edge, plane, {0, 1}, 1e-8, 1e-7, &deviation);
  require(
      pc && deviation <= 1e-7,
      "physical Plane metric rejected supported original scaled/sheared axes");
  double physical = 0, parameter = 0;
  for (int i = 0; i <= 100; ++i) {
    const double t = i / 100.;
    const auto uv = pc->point(t);
    physical = std::max(physical,
                        distance(plane->point(uv.x(), uv.y()), edge->point(t)));
    parameter = std::max(parameter, std::fabs(uv.x() - 1e12 * t * t * t * t));
  }
  require(physical <= 1e-8 && parameter > 1.,
          "test did not distinguish physical mm from UV coordinate error");
  require(detail::requirePCurveOnPlane(edge, plane, pc, {0, 1}, deviation) <=
              deviation,
          "actual controls lost wrapper or Plane metric provenance");
  std::cout << " physical=" << physical << " uv_coordinate_error=" << parameter;
}
Body compressedSeamSheet(bool upper, double middleHeight, bool wrapped) {
  const double y = upper ? 0 : -1;
  const std::vector<Vec3> vertices{{0,y,0},{1,y,0},{1,y+1,0},{0,y+1,0}};
  std::vector<Body::BuildEdge> edges;
  for (int i = 0; i < 4; ++i) {
    int a = i, b = (i+1)%4;
    if (!upper && i == 2) std::swap(a,b);
    edges.push_back({a,b,std::make_shared<Line<3>>(vertices[a],vertices[b]-vertices[a]),{0,1},0});
  }
  Body::BuildFace face{std::make_shared<Plane>(Frame3()),true,{{{0,true},{1,true},{2,upper},{3,true}}}};
  if (upper) {
    const std::vector<double> knots{0,0,0,1,1,1};
    const std::vector<double> weights{1e-6,.5000005,1};
    if (wrapped) {
      // The last span is out of plane and outside the emitted edge range.
      auto basis = std::make_shared<BSplineCurve<3>>(2,
          std::vector<double>{0,0,0,1,1,2,2,3,3,3},
          std::vector<Vec3>{{2,-1,0},{2.25,-1,middleHeight*.5},{2.5,-1,0},
                            {2.75,-1,0},{3,-1,0},{3.25,-1,5e-3},{3.5,-1,5e-3}},
          std::vector<double>{1e-6,.5000005,1,1,1,1,1});
      edges[0].curve = std::make_shared<TransformedCurve>(basis, Transform3::scaling({},2.));
      edges[0].curve = std::make_shared<TrimmedCurve<3>>(edges[0].curve,0,1);
      edges[0].curve = std::make_shared<TransformedCurve>(edges[0].curve, Transform3::translation({-4,2,0}));
      require(distance(edges[0].curve->point(3),{3,0,0})>.009, "trim fixture needs off-plane inactive controls");
    } else {
      edges[0].curve = std::make_shared<BSplineCurve<3>>(2,knots,
          std::vector<Vec3>{{0,0,0},{.5,0,middleHeight},{1,0,0}},weights);
    }
    face.loops[0][0].pcurve = std::make_shared<BSplineCurve<2>>(2,knots,
        std::vector<Vec2>{{0,0},{.5,0},{1,0}},weights);
  }
  auto body = Body::buildSheet(vertices,edges,{face});
  require(computePCurves(body)==0, "could not construct source sheet");
  return body;
}
void compressedRationalSeam(bool wrapped) {
  constexpr double tolerance = 1e-8;
  constexpr double cap = 1e-7;
  for (double height : {0.,5e-8}) {
    const auto upper = compressedSeamSheet(true,height,wrapped);
    const auto lower = compressedSeamSheet(false,0,false);
    const auto target = upper.edge(upper.edges().front()).curve;
    const auto basis = wrapped
        ? static_cast<const TransformedCurve &>(
            *static_cast<const TrimmedCurve<3> &>(
                *static_cast<const TransformedCurve &>(*target).basis()).basis()).basis()
        : target;
    const auto *e = dynamic_cast<const BSplineCurve<3> *>(basis.get());
    for (bool reversed : {false,true}) {
      BodyHistory history;
      const auto result = sewSheets(reversed ? std::vector<const Body*>{&lower,&upper} :
          std::vector<const Body*>{&upper,&lower},tolerance,false,&history);
      require(result.freeEdges==6 && result.shells==1, "compressed rational seam was not sewn");
      int migrated = 0;
      for (auto id : result.body.fins()) {
        const auto &fin = result.body.fin(id);
        if (result.body.isLaminar(fin.edge)) continue;
        const auto &face = result.body.face(result.body.finFace(id));
        if (face.surface != lower.face(lower.faces().front()).surface) continue;
        ++migrated;
        const auto &edge = result.body.edge(fin.edge);
        const auto *q = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
        require(edge.curve==target && edge.range.lo==0 && edge.range.hi==1 && e && q &&
            e->degree()==q->degree() && e->knots()==q->knots() && e->weights()==q->weights(),
            "sewing changed the representative rational basis or range");
        require(fin.pcurveTolerance>=height && fin.pcurveTolerance<=cap &&
            detail::requirePCurveOnPlane(edge.curve,face.surface,fin.pcurve,edge.range,fin.pcurveTolerance)
                <= fin.pcurveTolerance, "sewn rational fin lost its continuous bound");
        auto wrongPoles = q->poles();
        wrongPoles[1][1] = 2e-7;
        const auto wrong = std::make_shared<BSplineCurve<2>>(q->degree(),q->knots(),wrongPoles,q->weights());
        bool rejected = false;
        try { detail::requirePCurveOnPlane(edge.curve,face.surface,wrong,edge.range,cap); }
        catch (const std::domain_error &) { rejected = true; }
        require(rejected,"the verifier accepted a corrupted rational control");
      }
      require(migrated==1, "the expected migrated rational fin is absent");
    }
  }
  if (wrapped) return;
  const Vec3 origin{4,-8,2};
  const auto scaledPlane = std::make_shared<Plane>(
      Frame3::fromAxes(origin,{1e-12,0,0},{.25,1,0},{0,0,1}));
  const auto edgeWithHeight = [&](double height) {
    return std::make_shared<BSplineCurve<3>>(2,std::vector<double>{0,0,0,1,1,1},
        std::vector<Vec3>{origin,origin+Vec3(.5,0,height),origin+Vec3(1,0,0)},
        std::vector<double>{1e-6,.5000005,1});
  };
  const auto near = edgeWithHeight(5e-8);
  double deviation = 123;
  const auto pcurve = detail::fitPCurveOnPlane(near,scaledPlane,{0,1},tolerance,cap,&deviation);
  const auto *uv = dynamic_cast<const BSplineCurve<2> *>(pcurve.get());
  require(uv && uv->weights()==near->weights() && deviation>=5e-8 && deviation<=cap &&
      detail::requirePCurveOnPlane(near,scaledPlane,pcurve,{0,1},deviation)<=deviation,
      "scaled and sheared Plane lost its physical residual or rational basis");
  auto weights = uv->weights();
  weights[1] *= 2;
  const auto wrongWeight = std::make_shared<BSplineCurve<2>>(uv->degree(),uv->knots(),uv->poles(),weights);
  bool wrongWeightRejected = false;
  try { detail::requirePCurveOnPlane(near,scaledPlane,wrongWeight,{0,1},cap); }
  catch (const std::domain_error &) { wrongWeightRejected = true; }
  require(wrongWeightRejected,"different rational weights acquired the shared-basis certificate");
  deviation = 123;
  bool rejected = false;
  try {
    detail::fitPCurveOnPlane(edgeWithHeight(3e-7),scaledPlane,{0,1},tolerance,cap,&deviation);
  } catch (const std::domain_error &) { rejected = true; }
  require(rejected && deviation==123, "out-of-budget rational residual published a fin or bound");
}
void candidateContracts() {
  auto plane = std::make_shared<Plane>(Frame3());
  auto edge = std::make_shared<Line<3>>(Vec3(), Vec3(1, 0, 0));
  double deviation = 123;
  const auto pc =
      detail::fitPCurveOnPlane(edge, plane, {-2, 5}, 1e-8, 1e-7, &deviation);
  const auto *spline = dynamic_cast<const BSplineCurve<2> *>(pc.get());
  require(spline, "expected actual C0 cubic pcurve");
  auto poles = spline->poles();
  poles[1][1] += 1e-4;
  auto wrong = std::make_shared<BSplineCurve<2>>(
      spline->degree(), spline->knots(), poles, spline->weights());
  bool rejected = false;
  try {
    detail::requirePCurveOnPlane(edge, plane, wrong, {-2, 5}, 1e-7);
  } catch (const std::domain_error &) {
    rejected = true;
  }
  require(rejected,
          "a corrupted original emitted control was silently accepted");
  deviation = 123;
  rejected = false;
  try {
    detail::fitPCurveOnPlane(edge, plane, {-2, 5}, 1e-8,
                             std::numeric_limits<double>::quiet_NaN(),
                             &deviation);
  } catch (const std::exception &) {
    rejected = true;
  }
  require(rejected && deviation == 123,
          "recognized invalid budget published a partial bound");
  auto token = std::make_shared<std::atomic<bool>>(true);
  CancellationScope scope(token);
  bool cancelled = false;
  try {
    detail::fitPCurveOnPlane(edge, plane, {-2, 5}, 1e-8, 1e-7, &deviation);
  } catch (const OperationCancelled &) {
    cancelled = true;
  }
  require(cancelled && deviation == 123,
          "cancelled Plane construction published partial deviation");
}
#endif
} // namespace
int main(int argc, char **argv) {
  const std::string directory = argc > 1 ? argv[1] : "";
  int passed = 0, failed = 0;
  std::cout << std::setprecision(17);
  const auto run = [&](const std::string &name, const auto &fn) {
    std::cout << name << std::flush;
    try {
      fn();
      ++passed;
      std::cout << " PASS\n";
    } catch (const std::exception &e) {
      ++failed;
      std::cout << " FAIL " << e.what() << '\n';
    } catch (const OperationCancelled &) {
      ++failed;
      std::cout << " FAIL unexpected cancellation\n";
    }
  };
  run("thickening_orientation",thickeningOrientation);
  run("disjoint_shells_with_nested_AABB",[] {disjointShellsWithNestedBounds();});
  run("oblique_spheres_internal_point_tangency_rejected",[] {obliqueSpherePair(1,true);});
  run("oblique_spheres_external_point_tangency_rejected",[] {obliqueSpherePair(3,true);});
  run("oblique_spheres_strictly_nested_valid",[] {obliqueSpherePair(.5,false);});
  run("oblique_spheres_disjoint_valid",[] {obliqueSpherePair(3.1,false);});
  run("crossing_prisms_all_vertices_outside_rejected",[] {crossingPrismsRejected();});
  for (unsigned mask=0;mask<4;++mask)
    for (bool reverse:{false,true})
      run("concentric_spheres_orientation"+std::to_string(mask)+(reverse?"_BA":"_AB"),
          [&] {concentricSphereCavity(mask,reverse);});
  // Exhaust every component orientation and operand permutation.
  for (int depth=0;depth<=2;++depth)
    for (unsigned mask=0;mask<(depth==2?8u:4u);++mask) {
      std::vector<int> order=depth==2?std::vector<int>{0,1,2}:std::vector<int>{0,1};
      do {
        std::string name="multishell_depth"+std::to_string(depth)+"_orientation"+std::to_string(mask)+"_order";
        for (int i:order) name+=std::to_string(i);
        run(name,[&] {multishellCase(depth,mask,order);});
      } while (std::next_permutation(order.begin(),order.end()));
    }
  std::vector<std::pair<std::string, Options>> cases = {
      {"nonaffine_polynomial", {}},
      {"nonaffine_reverse_inputs", {false, true}},
      {"nonaffine_shift_trim", {false, false, false, true, 1, {-3, 5}}},
      {"nonaffine_reverse_target", {false, false, true}},
      {"nonaffine_scale", {false, false, false, false, 1000}},
      {"reuse_sampled_same_parameter", {true}},
      {"reuse_affine_range", {true, false, false, false, 1, {-3, 5}}}};
  Options rational;
  rational.rational = true;
  cases.push_back({"rational_original_weights", rational});
  for (const auto &entry : cases)
    run(entry.first, [&] { publicCase(entry.second, entry.first, directory); });
  run("public_cancellation_atomic", [] { publicFailures(); });
  for (bool reverseTarget : {false,true})
    for (bool reverseInputs : {false,true})
      run(std::string("certified_ruled_seam") + (reverseTarget ? "_reverse_edge" : "") +
              (reverseInputs ? "_reverse_inputs" : ""),
          [&] { certifiedRuledSeam(reverseTarget, reverseInputs); });
  for (bool reverseTarget : {false,true})
    for (bool reverseInputs : {false,true})
      run(std::string("certified_projective_seam") + (reverseTarget ? "_reverse_edge" : "") +
              (reverseInputs ? "_reverse_inputs" : ""),
          [&] { certifiedCurvedSeam(reverseTarget, reverseInputs, false, false); });
  for (bool reverseTarget : {false,true})
    for (bool reverseInputs : {false,true})
      run(std::string("certified_quadratic_seam") + (reverseTarget ? "_reverse_edge" : "") +
              (reverseInputs ? "_reverse_inputs" : ""),
          [&] { certifiedCurvedSeam(reverseTarget, reverseInputs, true, false); });
  for (bool quadratic : {false,true})
    for (bool reverseTarget : {false,true})
      for (bool reverseInputs : {false,true})
        run(std::string(quadratic ? "certified_oblique_quadratic_seam" : "certified_oblique_projective_seam") +
                (reverseTarget ? "_reverse_edge" : "") + (reverseInputs ? "_reverse_inputs" : ""),
            [&] { certifiedCurvedSeam(reverseTarget, reverseInputs, quadratic, true); });
  for (bool reverseTarget : {false,true})
    for (bool reverseInputs : {false,true})
      run(std::string("certified_projective_curved_uv_seam") + (reverseTarget ? "_reverse_edge" : "") +
              (reverseInputs ? "_reverse_inputs" : ""),
          [&] { certifiedCurvedSeam(reverseTarget, reverseInputs, false, true, true); });
  for (bool reverseTarget : {false,true})
    for (bool reverseInputs : {false,true})
      for (const auto &test : std::array{
               std::pair{"certified_projective_rational_uv_seam", RationalUVTrace::SingleSpan},
               std::pair{"certified_projective_rational_multispan_uv_seam", RationalUVTrace::MultiSpan},
               std::pair{"certified_projective_trimmed_rational_multispan_uv_seam", RationalUVTrace::TrimmedMultiSpan}})
        run(std::string(test.first) + (reverseTarget ? "_reverse_edge" : "") +
                (reverseInputs ? "_reverse_inputs" : ""),
            [&] { certifiedCurvedSeam(reverseTarget, reverseInputs, false, true, true, false, test.second); });
  for (bool reverseTarget : {false,true})
    for (bool reverseInputs : {false,true})
      run(std::string("certified_projective_trimmed_curved_uv_seam") + (reverseTarget ? "_reverse_edge" : "") +
              (reverseInputs ? "_reverse_inputs" : ""),
          [&] { certifiedCurvedSeam(reverseTarget, reverseInputs, false, true, true, true); });
  for (bool reverseTarget : {false, true})
    for (bool reverseInputs : {false, true})
      for (bool trimmed : {false, true})
        run(std::string("certified_nonprojective_curved_uv_seam") + (reverseTarget ? "_reverse_edge" : "") +
            (reverseInputs ? "_reverse_inputs" : "") + (trimmed ? "_trimmed" : ""),
            [=] { certifiedNonprojectiveCurvedUVSeam(reverseTarget, reverseInputs, trimmed); });
  for (bool reverseTarget : {false, true})
    for (bool reverseInputs : {false, true})
      run(std::string("certified_nonprojective_distinct_uv_spans") + (reverseTarget ? "_reverse_edge" : "") +
          (reverseInputs ? "_reverse_inputs" : ""),
          [=] { certifiedNonprojectiveCurvedUVSeam(reverseTarget, reverseInputs, false, true); });
  run("ruled_seam_fallback_and_history_atomicity", [] { ruledSeamFallback(); });
  const std::array mapNames{"cubic", "quartic", "quintic", "sextic"};
  for (const bool reverseTarget : {false, true})
    for (const bool reverseInputs : {false, true})
      for (const bool trimmed : {false, true})
        run(std::string("certified_quintic_map_rational_multispan_uv_seam") +
            (reverseTarget ? "_reverse_edge" : "") + (reverseInputs ? "_reverse_inputs" : "") +
            (trimmed ? "_trimmed" : ""),
            [=] { certifiedHigherMapCurvedUVSeam(5, reverseTarget, reverseInputs, trimmed, true, true); });
  for (const int degree : {3, 4, 5, 6})
    for (const bool reverseTarget : {false, true})
      for (const bool reverseInputs : {false, true})
        for (const bool trimmed : {false, true})
          for (const bool multiSpan : {false, true})
            run(std::string("certified_") + mapNames.at(degree - 3) + "_map_curved_uv_seam" +
                (reverseTarget ? "_reverse_edge" : "") + (reverseInputs ? "_reverse_inputs" : "") +
                (trimmed ? "_trimmed" : "") + (multiSpan ? "_multispan" : ""),
                [=] { certifiedHigherMapCurvedUVSeam(degree, reverseTarget, reverseInputs, trimmed, multiSpan); });
#ifdef HAVE_PLANE_SEW_PROVIDER
  run("plane_sew_compressed_rational_same_basis", [] { compressedRationalSeam(false); });
  run("plane_sew_compressed_rational_wrapped_basis", [] { compressedRationalSeam(true); });
  run("plane_fit_original_normal_and_atomic_budget", [] { normalResidual(); });
  run("plane_actual_controls_invalid_budget_and_cancellation",
      [] { candidateContracts(); });
  run("plane_fit_physical_metric_original_wrappers", [] { physicalMetric(); });
#endif
  std::cout << passed << " passed " << failed << " failed\n";
  return failed ? 1 : 0;
}

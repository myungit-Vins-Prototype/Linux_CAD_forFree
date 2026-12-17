#include "fk_draft_profile.h"
#include "fk_body_check.h"
#include "fk_classify.h"
#include "fk_history_tools.h"
#include "fk_mass.h"
#include "fk_mapping_fit.h"
#include "fk_curve_ops.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include "fk_sheet.h"
#include <algorithm>
#include <map>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
struct Parallel {
    double radius,rate;
    bool outward;
};
struct DraftBands {
    FaceId face;
    Vec3 center;
    std::vector<FinId> ends;
    std::vector<Parallel> parallels;
    std::vector<SurfacePtr> tilted{};
};

// Ogni coppia di fasce condivide una cresta, circolare nel caso assiale
// e ricavata dalla prima superficie nel caso obliquo. I bordi alle due
// estremita' conservano la loro identita'.
Body splitBands(const Body &source,const Body &shape,const std::vector<DraftBands> &bands,
                Vec3 pull,BodyHistory *history) {
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::map<int,int> vertices,edgeIds;
    std::vector<int> owners;
    for (auto v : shape.vertices()) {
        vertices.emplace(v.index,int(points.size()));
        points.push_back(shape.vertex(v).point);
    }
    for (auto key : shape.edges()) {
        const auto &e=shape.edge(key);
        edgeIds.emplace(key.index,int(edges.size()));
        edges.push_back({vertices.at(shape.edgeStart(key).index),vertices.at(shape.edgeEnd(key).index),
                         e.curve,e.range,e.tolerance});
    }
    std::vector<HistoryLink> newEdges,newVertices;
    std::map<int,std::vector<int>> segments;
    const auto modified=[](int edge){return HistoryLink{0,EntityKind::Edge,edge,HistoryRelation::Modified};};
    for (auto id : shape.faces()) {
        const auto &face=shape.face(id);
        const auto it=std::find_if(bands.begin(),bands.end(),[&](const auto &b){return b.face==id;});
        if (it==bands.end()) {
            Body::BuildFace copy{face.surface,face.sense,{}};
            for (auto loop : face.loops) {
                auto &path=copy.loops.emplace_back();
                for (auto key : shape.loopFins(loop)) {
                    const auto &fin=shape.fin(key);
                    path.push_back({edgeIds.at(fin.edge.index),fin.sense,fin.pcurve,fin.pcurveTolerance});
                }
            }
            faces.push_back(std::move(copy));
            owners.push_back(id.index);
            continue;
        }
        const auto &first=shape.fin(it->ends.front()),&last=shape.fin(it->ends.back());
        const bool tilted=!it->tilted.empty();
        const auto &circle=static_cast<const Circle<3> &>(*source.edge(first.edge).curve);
        const auto &end=static_cast<const Circle<3> &>(*source.edge(last.edge).curve);
        const bool sector=face.loops.size()==1;
        const auto arc=shape.edge(first.edge).range;
        int start=edgeIds.at(first.edge.index);
        double h0=dot(circle.center()-it->center,pull);
        const auto count=tilted ? it->tilted.size() : it->parallels.size();
        for (std::size_t k=0;k<count;++k) {
            const bool final=k+1==count;
            SurfacePtr support;
            CurvePtr<3> ridge;
            bool sense=first.sense;
            int finish=edgeIds.at(last.edge.index);
            double h1=dot(end.center()-it->center,pull);
            if (tilted) {
                support=it->tilted[k];
                if (!final) ridge=support->vIso(1.);
            } else {
                const auto &branch=it->parallels[k];
                if (!final) {
                    const auto &next=it->parallels[k+1];
                    if (branch.rate==next.rate) throw std::domain_error("sformo: paralleli neutri senza cresta");
                    h1=(next.radius-branch.radius)/(branch.rate-next.rate);
                    const double r=branch.radius+h1*branch.rate;
                    if (r<=linearResolution()) throw std::domain_error("sformo: cresta oltre l'asse");
                    ridge=std::make_shared<Circle<3>>(it->center+h1*pull,circle.xAxis(),circle.yAxis(),r);
                }
                if (std::abs(h1-h0)<=linearResolution() ||
                    (h0*h1>0. && std::min(std::abs(h0),std::abs(h1))>linearResolution()))
                    throw std::domain_error("sformo: invertire il segno per congiungere le fasce di rivoluzione");
                const double semi=std::atan(branch.rate);
                support=std::make_shared<ConicalSurface>(Frame3(it->center,pull,circle.xAxis()),semi,branch.radius);
                const bool forward=first.sense==(dot(cross(circle.xAxis(),circle.yAxis()),pull)>0.);
                sense=forward==(h1>h0);
                if (sense!=branch.outward)
                    throw std::domain_error("sformo: invertire il segno per orientare la fascia di rivoluzione");
            }
            if (!final) {
                const int v=int(points.size());
                points.push_back(ridge->point(arc.lo));
                const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
                if (sector) {
                    points.push_back(ridge->point(arc.hi));
                    for (auto f : {first.sense ? first.previous : first.next,first.sense ? first.next : first.previous})
                        newVertices.push_back({0,EntityKind::Edge,shape.fin(f).edge.index,HistoryRelation::Generated});
                } else newVertices.push_back(generated);
                finish=int(edges.size());
                edges.push_back({v,sector ? v+1 : v,ridge,arc});
                newEdges.push_back(generated);
            }
            const bool finishSense=final ? last.sense : !first.sense;
            // Le due fasce condividono il bordo 3D. Le pcurve rettilinee
            // evitano una nuova proiezione sui due supporti approssimati.
            const auto use=[&](int index,bool direction,Vec2 a,Vec2 b,bool flip) {
                Body::BuildFin fin{index,direction,{}};
                if (tilted) {
                    const auto &e=edges[index];
                    if (flip) std::swap(a,b);
                    fin.pcurve=std::make_shared<BSplineCurve<2>>(1,
                        std::vector<double>{e.range.lo,e.range.lo,e.range.hi,e.range.hi},std::vector<Vec2>{a,b});
                    fin.pcurveTolerance=pcurveDeviation(*support,*e.curve,*fin.pcurve,e.range);
                    if (fin.pcurveTolerance>linearResolution())
                        throw std::domain_error("sformo: bordo comune obliquo fuori tolleranza");
                }
                return fin;
            };
            const auto lower=use(start,first.sense,{arc.lo,0},{arc.hi,0},false);
            const auto upper=use(finish,finishSense,{arc.lo,1},{arc.hi,1},finishSense==first.sense);
            if (sector) {
                const auto rail=[&](FinId key,int from,int to) {
                    const auto &fin=shape.fin(key);
                    if (!fin.sense) std::swap(from,to);
                    const auto d=points[to]-points[from];
                    if (norm(d)<=linearResolution()) throw std::domain_error("sformo: bordo laterale degenere");
                    Body::BuildEdge piece{from,to,std::make_shared<Line<3>>(points[from],d),{0.,norm(d)}};
                    const bool ascending=key==first.next ? fin.sense : !fin.sense;
                    const double u=((key==first.next)==first.sense) ? arc.hi : arc.lo;
                    if (tilted) {
                        auto path=support->uIso(u);
                        piece.curve=ascending ? path : reversedCurve(path);
                        piece.range=piece.curve->domain();
                    }
                    const int old=edgeIds.at(fin.edge.index);
                    auto &pieces=segments[old];
                    int index=old;
                    if (pieces.empty()) edges[old]=piece;
                    else {
                        index=int(edges.size());
                        edges.push_back(piece);
                        newEdges.push_back(modified(fin.edge.index));
                    }
                    if (ascending) pieces.push_back(index);
                    else pieces.insert(pieces.begin(),index);
                    return use(index,fin.sense,{u,0},{u,1},!ascending);
                };
                const auto a=edges[start],b=edges[finish];
                const auto right=rail(first.next,first.sense ? a.end : a.start,finishSense ? b.start : b.end);
                const auto left=rail(first.previous,finishSense ? b.end : b.start,first.sense ? a.start : a.end);
                faces.push_back({support,sense,{{lower,right,upper,left}}});
            } else faces.push_back({support,sense,{{lower},{upper}}});
            owners.push_back(id.index);
            start=finish;
            h0=h1;
        }
    }
    // I piani di chiusura del settore usano gli stessi bordi divisi,
    // nel verso della fin originale. Il piano puo' precedere il fianco.
    for (auto &face : faces) if (face.surface->type()==SurfaceType::Plane)
        for (auto &path : face.loops) {
            std::vector<Body::BuildFin> split;
            for (const auto &fin : path) {
                auto it=segments.find(fin.edge);
                if (it==segments.end()) split.push_back(fin);
                else {
                    const auto &ids=it->second;
                    for (std::size_t i=0;i<ids.size();++i)
                        split.push_back({ids[fin.sense ? i : ids.size()-1-i],fin.sense,{}});
                }
            }
            path=std::move(split);
        }
    Body out=shape.isSheet() ? Body::buildSheet(points,edges,faces) : Body::build(points,edges,faces);
    for (auto v : shape.vertices()) out.vertex(VertexId(vertices.at(v.index))).tolerance=shape.vertex(v).tolerance;
    if (history) {
        auto links=makeHistory({&source},out);
        for (auto f : out.faces()) links.declareOrigins(EntityKind::Face,f.index,{{0,EntityKind::Face,owners.at(f.index),HistoryRelation::Modified}});
        for (auto e : edgeIds) links.declareOrigins(EntityKind::Edge,e.second,{{0,EntityKind::Edge,e.first,HistoryRelation::Modified}});
        for (auto v : vertices) links.declareOrigins(EntityKind::Vertex,v.second,{{0,EntityKind::Vertex,v.first,HistoryRelation::Modified}});
        for (std::size_t i=0;i<newEdges.size();++i)
            links.declareOrigins(EntityKind::Edge,int(edgeIds.size()+i),{newEdges[i]});
        for (std::size_t i=0;i<newVertices.size();++i)
            links.declareOrigins(EntityKind::Vertex,int(vertices.size()+i),{newVertices[i]});
        *history=std::move(links);
    }
    return out;
}

std::pair<double,double> meridianEnds(const Body &source,const Face &face,const std::vector<FinId> &ends,double hand) {
    const auto &s=*face.surface;
    const auto parameter=[&](int k) {
        const auto &fin=source.fin(ends[k]);
        if (!fin.pcurve) throw std::domain_error("sformo: parametro del parallelo assente");
        return fin.pcurve->point(source.edge(fin.edge).range.lo).y();
    };
    const double v0=parameter(0);
    double v1=parameter(1);
    // I due paralleli di un toro possono avere pcurve su lati opposti
    // della cucitura. Il verso del primo bordo individua il ramo interno
    // alla faccia, anche quando copre più di mezzo periodo.
    if (s.isVPeriodic()) {
        const double sign=hand*(source.fin(ends[0]).sense==face.sense ? 1. : -1.);
        const double span=std::fmod(sign*(v1-v0),s.vPeriod());
        v1=v0+sign*(span>0. ? span : span+s.vPeriod());
    }
    return {v0,v1};
}

// Su una fascia sferica completa il cerchio neutro puo' passare
// accanto al polo senza circondare l'asse. Parametrizzarlo attorno
// al tiro evita di perdere i due rami alla tangenza col meridiano.
Circle<3> sphereSection(const SphericalSurface &s,Vec3 origin,Vec3 pull,double slope,
                        double z0,double z1,Vec3 x,double hand) {
    const double tol=linearResolution();
    const auto axis=s.frame().zDir(),base=s.frame().origin();
    const double r=s.radius();
    const double h=dot(origin-base,pull),cosine=dot(pull,axis);
    if (std::abs(h)>=r-tol)
        throw std::domain_error("sformo: piano esterno o tangente alla sfera");
    const double radius=std::sqrt((r-h)*(r+h));
    const auto center=base+h*pull;
    const double sine=norm(cross(axis,pull));
    if (std::abs(cosine)<=std::abs(slope)*sine+angularResolution())
        throw std::domain_error("sformo: il cono sferico non si chiude sulle basi");
    // Il raggio firmato sulla base e' (r*cos - pendenza*dz)
    // diviso per la componente assiale della generatrice.
    for (double z : {z0,z1}) {
        const double numerator=radius*cosine-slope*(z-h*cosine);
        if (std::copysign(1.,cosine)*numerator<=tol*(std::abs(cosine)+std::abs(slope)*sine))
            throw std::domain_error("sformo: vertice del cono tra le basi");
    }
    const auto xDir=normalized(x-dot(x,pull)*pull);
    return Circle<3>(center,xDir,hand*std::copysign(1.,cosine)*cross(pull,xDir),radius);
}

// Lungo la sezione neutra il vettore normale proiettato sul piano
// e' perpendicolare alla traccia. Le generatrici cosi' inclinate si
// rifilano alle quote dei paralleli, senza inclinare i piani delle basi.
void tiltedBand(const Body &source,Body &out,FaceId id,const std::vector<FinId> &ends,
                Vec3 axis,Vec3 base,Vec3 origin,Vec3 pull,double angle,std::set<int> &moved,
                std::set<int> &arcs,std::set<int> &rails,std::vector<DraftBands> &bands) {
    const auto &face=source.face(id);
    const auto &s=*face.surface;
    const bool sector=face.loops.size()==1;
    const double tol=linearResolution();
    const auto rim=[&](int side)->const Edge &{return source.edge(source.fin(ends[side]).edge);};
    const auto circle=[&](int side)->const Circle<3> &{return static_cast<const Circle<3> &>(*rim(side).curve);};
    const auto range=rim(0).range;
    const double z0=dot(circle(0).center()-base,axis),z1=dot(circle(1).center()-base,axis);

    const auto hand=[&](int k){return dot(axis,cross(circle(k).xAxis(),circle(k).yAxis()))>0. ? 1. : -1.;};
    const auto [v0,v1]=meridianEnds(source,face,ends,hand(0));
    const Interval meridian{std::min(v0,v1),std::max(v0,v1)};
    const Vec3 radial=normalized(s.point(0.,v0)-circle(0).center());
    const double phase=std::atan2(dot(axis,cross(radial,circle(0).xAxis())),dot(radial,circle(0).xAxis()));
    // L'altezza sul piano di ogni parallelo e' una sinusoide con gli
    // stessi estremi angolari. Se un bordo attraversa il piano, seguiamo
    // la radice sul prolungamento del meridiano fino all'azimut piu' lontano.
    const double peak=std::atan2(dot(pull,circle(0).yAxis()),dot(pull,circle(0).xAxis()));
    std::vector<double> extrema{range.lo,range.hi};
    for (double t=peak+kPi*std::ceil((range.lo-peak)/kPi);t<range.hi;t+=kPi)
        extrema.push_back(t);
    const double slope=(face.sense ? 1. : -1.)*std::tan(angle);
    std::optional<Circle<3>> sphere;
    if (!sector && s.type()==SurfaceType::Sphere)
        sphere=sphereSection(static_cast<const SphericalSurface &>(s),origin,pull,slope,z0,z1,circle(0).xAxis(),hand(0));
    const auto *rev=dynamic_cast<const RevolutionSurface *>(&s);
    const Curve<3> *basis=rev ? rev->meridian().get() : nullptr;
    while (const auto *trim=dynamic_cast<const TrimmedCurve<3> *>(basis))
        basis=trim->basis().get();
    const auto *spline=dynamic_cast<const BSplineCurve<3> *>(basis);
    const bool circular=s.type()==SurfaceType::Sphere || s.type()==SurfaceType::Torus ||
                        (basis && (basis->type()==CurveType::Circle || basis->type()==CurveType::Ellipse));
    const auto extendEnd=[&](double v,double side) {
        if (sphere || (!spline && !circular)) return v;
        // Limitare il riconoscimento al settore scelto. Per il rifilo
        // laterale la generatrice puo' invece provenire da fuori settore.
        if (sector && std::abs(z1-z0)>tol) {
            double lo=0.,hi=0.;
            for (double t : extrema) {
                const double h=dot(s.point(phase+hand(0)*t,v)-origin,pull);
                lo=std::min(lo,h);
                hi=std::max(hi,h);
            }
            if (lo>=-tol || hi<=tol) return v;
        }
        double low=0.,high=0.,outside=v;
        for (double t : {peak,peak+kPi}) {
            const double h=dot(s.point(phase+hand(0)*t,v)-origin,pull);
            low=std::min(low,h);
            high=std::max(high,h);
        }
        if (low>=-tol || high<=tol) return v;
        for (double t : {peak,peak+kPi}) {
            const auto c=s.uIso(phase+hand(0)*t);
            const double rate=dot(c->derivative(v),pull);
            if (side*rate*dot(c->point(v)-origin,pull)>=0.) continue;
            double x=v;
            for (int step=0;;++step) {
                const double h=dot(c->point(x)-origin,pull);
                if (std::abs(h)<=tol*.0001) break;
                const auto tangent=c->derivative(x);
                const double speed=dot(tangent,pull);
                if (step==24 || speed*rate<=0. || std::abs(speed)<=angularResolution()*norm(tangent))
                    throw std::domain_error("sformo: traccia tangente oltre il bordo");
                x-=h/speed;
                if (!std::isfinite(x) || side*(x-v)<0. || (circular && std::abs(x-v)>=kPi))
                    throw std::domain_error("sformo: prolungamento del meridiano ambiguo");
            }
            if (side*(x-outside)>0.) outside=x;
        }
        // Un margine separa la radice estrema dall'estremo numerico
        // del tratto. Evita la duplicazione della stessa intersezione.
        return outside==v ? v : outside+side*meridian.length()*1.e-6;
    };
    const Interval extended{extendEnd(meridian.lo,-1.),extendEnd(meridian.hi,1.)};
    if (circular && extended.length()>=kTwoPi)
        throw std::domain_error("sformo: il meridiano prolungato si sovrappone");
    const bool extendFirst=(v0<v1 ? extended.lo : extended.hi)!=v0;
    const bool extendLast=(v0<v1 ? extended.hi : extended.lo)!=v1;
    SurfacePtr longer;
    if (spline && (extendFirst || extendLast)) {
        auto profile=std::make_shared<BSplineCurve<3>>(extendBSpline(*spline,extended.lo,extended.hi));
        longer=std::make_shared<RevolutionSurface>(profile,base,axis);
    }
    const auto &carrier=longer ? *longer : s;
    struct Ruling { Vec3 point,dir,normal; };
    std::map<double,std::vector<Ruling>> cache;
    std::size_t count=0;
    const auto lines=[&](double t)->const std::vector<Ruling> & {
        auto it=cache.find(t);
        if (it!=cache.end()) return it->second;
        if (sphere) {
            const auto p=sphere->point(t);
            const Vec3 e=(p-sphere->center())/sphere->radius();
            const Vec3 d=pull-slope*e;
            const Ruling g{p,d/dot(d,axis),e+slope*pull};
            return cache.emplace(t,std::vector<Ruling>{g}).first->second;
        }
        const double u=phase+hand(0)*t;
        const auto curve=carrier.uIso(u);
        if (!curve) throw std::domain_error("sformo: meridiano obliquo degenere");
        std::vector<double> params;
        if (s.type()==SurfaceType::Cylinder || s.type()==SurfaceType::Cone) {
            // Le generatrici rettilinee si prolungano fino al piano esterno.
            const double rate=dot(curve->derivative(0.),pull);
            if (std::abs(rate)<=angularResolution())
                throw std::domain_error("sformo: generatrice parallela al piano neutro");
            const double v=dot(origin-curve->point(0.),pull)/rate;
            params.push_back(v);
            if (s.type()==SurfaceType::Cone) {
                const auto &cone=static_cast<const ConicalSurface &>(s);
                if (cone.referenceRadius()+v*std::sin(cone.semiAngle())<=tol)
                    throw std::domain_error("sformo: sezione oltre il vertice del cono");
            }
        } else {
            const auto roots=planeRoots(*curve,extended,pull,dot(origin,pull),tol*.001);
            if (roots.parameters.empty() || !roots.coincident.empty())
                throw std::domain_error("sformo: manca una traccia obliqua trasversale");
            params=roots.parameters;
            if (v0>v1) std::reverse(params.begin(),params.end());
        }
        if (count && params.size()!=count)
            throw std::domain_error("sformo: le tracce cambiano numero anche sul meridiano prolungato");
        std::vector<Ruling> result;
        for (double v : params) {
            const auto tangent=curve->derivative(v);
            if (std::abs(dot(tangent,pull))<=angularResolution()*norm(tangent))
                throw std::domain_error("sformo: meridiano tangente al piano obliquo");
            const auto point=carrier.point(u,v);
            if ((extendFirst || extendLast) && dot(point-base,circle(0).point(t)-circle(0).center())<=tol*circle(0).radius())
                throw std::domain_error("sformo: traccia oltre l'asse di rivoluzione");
            const auto n=carrier.normal(u,v)*(face.sense ? 1. : -1.);
            const auto across=n-dot(n,pull)*pull;
            if (norm(across)<=angularResolution())
                throw std::domain_error("sformo: sezione obliqua tangente al fianco");
            const auto d=pull-std::tan(angle)*normalized(across);
            if (std::abs(dot(d,axis))<=angularResolution())
                throw std::domain_error("sformo: generatrice parallela alle basi");
            result.push_back({point,d/dot(d,axis),normalized(across)+std::tan(angle)*pull});
        }
        return cache.emplace(t,std::move(result)).first->second;
    };
    count=lines(range.lo).size();
    for (double t : extrema) lines(t);
    if (count==1 && std::abs(z1-z0)<=tol)
        throw std::domain_error("sformo: basi oblique alla stessa quota");
    const auto at=[&](std::size_t k,double t,double z) {
        const auto &g=lines(t)[k];
        return g.point+(z-dot(g.point-base,axis))*g.dir;
    };
    // Nei settori anche i due meridiani laterali vanno rifilati:
    // l'azimut della generatrice che intercetta il piano varia in quota.
    const auto boundary=[&](std::size_t k,double t,double z) {
        const auto planeNormal=normalized(cross(axis,circle(0).point(t)-circle(0).center()));
        double a=t;
        for (int step=0;step<24;++step) {
            const double error=dot(at(k,a,z)-base,planeNormal);
            if (std::abs(error)<=tol*.0001) return a;
            const double h=1.e-5;
            const double speed=dot(at(k,a+h,z)-at(k,a-h,z),planeNormal)/(2.*h);
            if (std::abs(speed)<=tol) break;
            a-=std::clamp(error/speed,-.25,.25);
            if (std::abs(a-t)>kHalfPi) break;
        }
        throw std::domain_error("sformo: generatrice esterna al settore");
    };
    // A un azimut fisico fissato le normali delle due rigate danno
    // dR/dZ. Risolviamo R1(Z)=R2(Z) una sola volta per entrambe le fasce.
    struct Join { double z,left,right; };
    std::map<std::pair<std::size_t,double>,Join> crests;
    const auto ridge=[&](std::size_t k,double t) {
        const auto key=std::make_pair(k,t);
        auto it=crests.find(key);
        if (it!=crests.end()) return it->second;
        const Vec3 radialDir=normalized(circle(0).point(t)-circle(0).center());
        double z=dot(lines(t)[k].point-base,axis);
        const auto slope=[&](Vec3 n) {
            const double r=dot(n,radialDir);
            if (std::abs(r)<=angularResolution())
                throw std::domain_error("sformo: cresta tangente al meridiano");
            return -dot(n,axis)/r;
        };
        for (int step=0;step<20;++step) {
            const double a=boundary(k,t,z),b=boundary(k+1,t,z);
            const auto p=at(k,a,z),q=at(k+1,b,z);
            if (std::min(dot(p-base,radialDir),dot(q-base,radialDir))<=tol) break;
            const double speed=slope(lines(a)[k].normal)-slope(lines(b)[k+1].normal);
            if (std::abs(speed)<=angularResolution()) break;
            if (norm(p-q)<=tol*.0005)
                return crests.emplace(key,Join{z,a,b}).first->second;
            z-=dot(p-q,radialDir)/speed;
            if (!std::isfinite(z)) break;
        }
        throw std::domain_error("sformo: fasce oblique prive di cresta regolare");
    };
    auto &wall=out.face(id);
    wall.sense=source.fin(ends.front()).sense;
    std::vector<SurfacePtr> surfaces;
    for (std::size_t k=0;k<count;++k) {
        std::map<double,Interval> cuts;
        struct Span { double za,zb,a,b; };
        std::map<double,Span> spans;
        const auto span=[&](double t) {
            auto it=spans.find(t);
            if (it!=spans.end()) return it->second;
            const auto a=k ? ridge(k-1,t) : Join{z0,t,t};
            const auto b=k+1<count ? ridge(k,t) : Join{z1,t,t};
            if (count>1) {
                const double ha=dot(at(k,a.right,a.z)-origin,pull);
                const double hb=dot(at(k,b.left,b.z)-origin,pull);
                // Se la traccia esce dalla base, il bordo deve ancora
                // precedere la cresta nel verso di percorrenza della fascia.
                const bool clipped=(k==0 && extendFirst && std::abs(ha)<std::abs(hb)) ||
                                   (k+1==count && extendLast && std::abs(hb)<std::abs(ha));
                if (std::abs(b.z-a.z)<=tol || (!clipped && ha*hb>0. && std::min(std::abs(ha),std::abs(hb))>tol))
                    throw std::domain_error("sformo: invertire il segno per congiungere le fasce oblique");
            }
            return spans.emplace(t,Span{a.z,b.z,a.right,b.left}).first->second;
        };
        // Il parametro angolare della generatrice varia fra le creste.
        // Sui lati aperti imponiamo anche la rifilatura ai piani radiali.
        const auto map=[&](double t,double v) {
            const auto h=span(t);
            const double z=h.za+v*(h.zb-h.za);
            double alpha=h.a+v*(h.b-h.a);
            if (sector && !(v==0. && k) && !(v==1. && k+1<count)) {
                auto it=cuts.find(v);
                if (it==cuts.end()) {
                    const auto shift=[&](double u) {
                        const auto end=span(u);
                        return boundary(k,u,end.za+v*(end.zb-end.za))-(end.a+v*(end.b-end.a));
                    };
                    const Interval offsets{shift(range.lo),shift(range.hi)};
                    const double width=range.length()+offsets.hi-offsets.lo;
                    if (width<=angularResolution() || width>=kTwoPi)
                        throw std::domain_error("sformo: settore obliquo invertito");
                    it=cuts.emplace(v,offsets).first;
                }
                const auto &d=it->second;
                alpha+=d.lo+(t-range.lo)*(d.hi-d.lo)/range.length();
            }
            const auto p=at(k,alpha,z);
            if (!sphere && dot(p-base,circle(0).point(alpha)-circle(0).center())<=tol*circle(0).radius())
                throw std::domain_error("sformo: il fianco obliquo attraversa l'asse");
            return p;
        };
        double error=0.;
        auto surface=fitMappingSurface(rim(0).curve->breakpoints(range),{0.,1.},map,{},tol*.1,error,.005,5);
        if (!sector) surface=periodicWall(static_cast<const BSplineSurface &>(*surface));
        for (double v : {0.,.5,1.}) for (int i=0;i<=32;++i) {
            const double t=range.lo+range.length()*i/32.;
            const Vec3 normal=surface->normal(t,v)*(wall.sense ? 1. : -1.);
            if (std::abs(dot(normal,pull)-std::sin(angle))>1.e-5)
                throw std::domain_error("sformo: angolo incoerente sul fianco obliquo");
        }
        surfaces.push_back(surface);
    }
    const auto attach=[&](FinId key,const SurfacePtr &support,CurvePtr<3> curve,Vec2 p,Vec2 q,bool flip) {
        auto &fin=out.fin(key);
        auto &edge=out.edge(fin.edge);
        edge.curve=flip ? reversedCurve(curve) : curve;
        edge.range=edge.curve->domain();
        if (flip) std::swap(p,q);
        const auto r=edge.range;
        fin.pcurve=std::make_shared<BSplineCurve<2>>(1,std::vector<double>{r.lo,r.lo,r.hi,r.hi},std::vector<Vec2>{p,q});
        fin.pcurveTolerance=pcurveDeviation(*support,*edge.curve,*fin.pcurve,r);
        if (fin.pcurveTolerance>tol) throw std::domain_error("sformo: bordo obliquo fuori tolleranza");
        const auto other=out.otherFin(key);
        if (other.valid()) {out.fin(other).pcurve.reset();out.fin(other).pcurveTolerance=0.;}
        out.vertex(out.edgeStart(fin.edge)).point=edge.curve->point(r.lo);
        out.vertex(out.edgeEnd(fin.edge)).point=edge.curve->point(r.hi);
        moved.insert(out.edgeStart(fin.edge).index);
        moved.insert(out.edgeEnd(fin.edge).index);
        arcs.insert(fin.edge.index);
        rails.erase(fin.edge.index);
    };
    for (int k : {0,1}) {
        const auto &support=k ? surfaces.back() : surfaces.front();
        attach(ends[k],support,support->vIso(k),{range.lo,double(k)},{range.hi,double(k)},hand(0)!=hand(k));
    }
    if (count>1) {
        if (sector) {
            const auto &first=source.fin(ends.front());
            for (auto key : {first.previous,first.next}) arcs.insert(source.fin(key).edge.index);
        }
        bands.push_back({id,base,ends,{},std::move(surfaces)});
        return;
    }
    wall.surface=surfaces.front();
    if (sector) {
        const auto &first=source.fin(ends.front());
        for (auto key : {first.previous,first.next}) {
            const auto &fin=source.fin(key);
            const bool after=key==first.next;
            const double t=first.sense==after ? range.hi : range.lo;
            attach(key,wall.surface,wall.surface->uIso(t),{t,0},{t,1},after!=fin.sense);
        }
    }
}

} // namespace

// Con estrazione assiale ogni traccia neutra e' circolare.
// Il verso radiale della normale distingue un foro dal mantello,
// anche se la parametrizzazione del meridiano e' invertita.
std::optional<Body> axialDraft(const Body &source,const std::set<int> &chosen,Vec3 origin,
                              Vec3 pull,double angle,BodyHistory *history) {
    bool revolved=false;
    for (int i : chosen) {
        if (!source.face(FaceId(i)).surface) return {};
        const auto type=source.face(FaceId(i)).surface->type();
        if (type==SurfaceType::Revolution || type==SurfaceType::Sphere || type==SurfaceType::Torus)
            revolved=true;
        else if (type!=SurfaceType::Cone && type!=SurfaceType::Cylinder) return {};
    }
    if (!revolved && !source.isSheet()) {
        bool tilted=false;
        for (int i : chosen) {
            const auto &s=*source.face(FaceId(i)).surface;
            const auto &frame=s.type()==SurfaceType::Cylinder ? static_cast<const CylindricalSurface &>(s).frame()
                                                           : static_cast<const ConicalSurface &>(s).frame();
            if (norm(cross(frame.zDir(),pull))>angularResolution()) tilted=true;
        }
        if (!tilted) return {};
    }
    std::set<int> moved,rails,arcs;
    std::vector<DraftBands> bands;
    Body out=source;
    const auto tol=linearResolution();
    for (int index : chosen) {
        const FaceId id(index);
        const auto &face=source.face(id);
        const auto &s=*face.surface;
        const bool sector=face.loops.size()==1;
        if (!sector && face.loops.size()!=2) return {};
        Vec3 axis,base;
        const auto setAxis=[&](const Frame3 &f){axis=f.zDir();base=f.origin();};
        switch (s.type()) {
        case SurfaceType::Revolution: {
            const auto &rev=static_cast<const RevolutionSurface &>(s);
            axis=rev.axisDirection(); base=rev.axisPoint();
            break;
        }
        case SurfaceType::Sphere: setAxis(static_cast<const SphericalSurface &>(s).frame());break;
        case SurfaceType::Torus: setAxis(static_cast<const ToroidalSurface &>(s).frame());break;
        case SurfaceType::Cylinder: setAxis(static_cast<const CylindricalSurface &>(s).frame());break;
        case SurfaceType::Cone: setAxis(static_cast<const ConicalSurface &>(s).frame());break;
        default: return {};
        }
        const bool tilted=norm(cross(axis,pull))>angularResolution();
        const auto center=tilted ? base : base+dot(origin-base,pull)*pull;
        std::vector<FinId> ends;
        for (auto loop : face.loops) {
            const auto fins=source.loopFins(loop);
            if (fins.size()!=(sector ? 4u : 1u)) return {};
            for (auto fin : fins) {
                const auto key=source.fin(fin).edge;
                const auto &edge=source.edge(key);
                const auto *c=dynamic_cast<const Circle<3> *>(edge.curve.get());
                const bool parallel=c && norm(cross(cross(c->xAxis(),c->yAxis()),axis))<=angularResolution()
                                  && norm(cross(c->center()-center,axis))<=tol;
                const auto other=source.otherFin(fin);
                if (other.valid()) {
                    const auto &cap=*source.face(source.finFace(other)).surface;
                    if (cap.type()!=SurfaceType::Plane) return {};
                    const auto &frame=static_cast<const Plane &>(cap).frame();
                    if (parallel) {
                        if (norm(cross(frame.zDir(),axis))>angularResolution()) return {};
                    } else if (std::abs(dot(frame.zDir(),axis))>angularResolution() ||
                               std::abs(dot(frame.zDir(),center-frame.origin()))>tol) return {};
                }
                if (parallel) {
                    if (!sector && std::abs(edge.range.length()-kTwoPi)>angularResolution()) return {};
                    ends.push_back(fin);
                } else if (sector) rails.insert(key.index);
                else return {};
            }
        }
        if (ends.size()!=2) return {};
        if (tilted) {
            tiltedBand(source,out,id,ends,axis,base,origin,pull,angle,moved,arcs,rails,bands);
            continue;
        }
        const auto &rim=source.edge(source.fin(ends.front()).edge);
        const auto &circle=static_cast<const Circle<3> &>(*rim.curve);
        const auto radialDirection=normalized(circle.point(rim.range.lo+.5*rim.range.length())-circle.center());
        std::vector<Parallel> parallels;
        double radius=0.;
        bool outward=face.sense;
        if (s.type()==SurfaceType::Cylinder) radius=static_cast<const CylindricalSurface &>(s).radius();
        else if (s.type()==SurfaceType::Cone) {
            const auto &cone=static_cast<const ConicalSurface &>(s);
            radius=cone.referenceRadius()+dot(center-base,axis)*std::tan(cone.semiAngle());
        } else {
            const auto meridian=s.uIso(0.);
            if (!meridian || !s.vDomain().isFinite()) return {};
            auto limits=s.vDomain();
            if (s.isVPeriodic()) {
                const double hand=dot(axis,cross(circle.xAxis(),circle.yAxis()))>0. ? 1. : -1.;
                auto [a,b]=meridianEnds(source,face,ends,hand);
                if (b<a) {
                    std::swap(a,b);
                    std::reverse(ends.begin(),ends.end());
                }
                limits={a,b};
            }
            const auto roots=planeRoots(*meridian,limits,pull,dot(origin,pull),tol);
            if (!roots.coincident.empty()) return {};
            for (double t : roots.parameters) {
                const auto p=meridian->point(t);
                const auto sample=center+norm(p-center)*radialDirection;
                if (classifyPointOnFace(source,id,sample,tol)==PointLocation::Outside) continue;
                const auto delta=p-center;
                if (norm(delta)<=tol) return {};
                if (std::any_of(parallels.begin(),parallels.end(),[&](const auto &branch){
                    return std::abs(norm(delta)-branch.radius)<=tol;
                })) continue;
                const auto radial=dot(s.normal(0.,t),normalized(delta))*(face.sense ? 1. : -1.);
                radius=norm(delta);
                const auto add=[&](bool outer) {
                    parallels.push_back({radius,std::tan(outer ? -angle : angle),outer});
                };
                if (std::abs(radial)<=angularResolution()) {
                    // In una radice doppia il parallelo e' gia' la cresta.
                    // La curvatura assiale distingue le due normali laterali.
                    if (dot(s.normal(0.,t),pull)*angle*(face.sense ? 1. : -1.)<=0.)
                        throw std::domain_error("sformo: invertire il segno per conservare i lati del parallelo tangente");
                    Vec3 jet[3];
                    meridian->evaluate(t,2,jet);
                    const double bend=dot(jet[2],axis)*(face.sense ? 1. : -1.);
                    if (std::abs(bend)<=angularResolution()*norm(jet[2]) ||
                        t<=limits.lo || t>=limits.hi) return {};
                    add(bend<0.);
                    add(bend>0.);
                } else {
                    outward=radial>0.;
                    add(outward);
                }
            }
        }
        if (radius<=tol) throw std::domain_error("sformo: manca un parallelo neutro regolare sul fianco");
        if (parallels.empty()) parallels.push_back({radius,std::tan(outward ? -angle : angle),outward});
        if (parallels.size()>1) {
            if (!s.isVPeriodic()) {
                if (s.type()!=SurfaceType::Revolution) return {};
                const auto &first=source.edge(source.fin(ends.front()).edge);
                const auto &c=static_cast<const Circle<3> &>(*first.curve);
                const auto p=s.point(0.,s.vDomain().lo);
                if (std::abs(norm(p-c.center())-c.radius())>tol || std::abs(dot(p-c.center(),pull))>tol)
                    std::reverse(ends.begin(),ends.end());
            }
            bands.push_back({id,center,ends,parallels});
        }
        const double semi=outward ? -angle : angle;
        for (auto fin : ends) {
            const auto key=source.fin(fin).edge;
            auto &edge=out.edge(key);
            const auto &c=static_cast<const Circle<3> &>(*source.edge(key).curve);
            const auto &branch=fin==ends.front() ? parallels.front() : parallels.back();
            const double r=branch.radius+dot(c.center()-center,pull)*branch.rate;
            if (r<=tol) throw std::domain_error("sformo: il fianco raggiunge l'asse di rivoluzione");
            edge.curve=std::make_shared<Circle<3>>(c.center(),c.xAxis(),c.yAxis(),r);
            arcs.insert(key.index);
            moved.insert(out.edgeStart(key).index);
            moved.insert(out.edgeEnd(key).index);
            out.vertex(out.edgeStart(key)).point=edge.curve->point(edge.range.lo);
            out.vertex(out.edgeEnd(key)).point=edge.curve->point(edge.range.hi);
            for (auto f : {fin,source.otherFin(fin)}) if (f.valid()) {
                out.fin(f).pcurve.reset();
                out.fin(f).pcurveTolerance=0.;
            }
        }
        out.face(id).surface=std::make_shared<ConicalSurface>(Frame3(center,pull,circle.xAxis()),semi,radius);
        out.face(id).sense=outward;
    }
    // I due meridiani del settore diventano generatrici. Aggiornare le
    // chiusure radiali solo dopo aver mosso anche l'eventuale foro.
    for (auto key : out.edges()) {
        const auto a=out.edgeStart(key),b=out.edgeEnd(key);
        if (arcs.count(key.index) || (!moved.count(a.index) && !moved.count(b.index))) continue;
        auto &edge=out.edge(key);
        const auto p=out.vertex(a).point,d=out.vertex(b).point-p;
        if (!rails.count(key.index)) {
            if (edge.curve->type()!=CurveType::Line) return {};
            if (dot(d,edge.curve->derivative(edge.range.lo))<=tol)
                throw std::domain_error("sformo: bordo radiale invertito");
        }
        if (norm(d)<=tol) throw std::domain_error("sformo: generatrice degenere");
        edge.curve=std::make_shared<Line<3>>(p,d);
        edge.range={0.,norm(d)};
        for (auto f : {edge.forward,edge.backward}) if (f.valid()) {
            out.fin(f).pcurve.reset();
            out.fin(f).pcurveTolerance=0.;
        }
    }
    // Su una base anulare i cerchi possono scambiarsi di posto senza
    // incrociarsi sulla base finale. Verificare anche l'ordine iniziale.
    for (auto f : source.faces()) {
        const auto &face=source.face(f);
        if (face.surface->type()!=SurfaceType::Plane || face.loops.size()<2) continue;
        std::vector<EdgeId> rims;
        for (auto loop : face.loops) {
            const auto fins=source.loopFins(loop);
            if (fins.size()!=1) continue;
            const auto key=source.fin(fins.front()).edge;
            if (out.edge(key).curve->type()!=CurveType::Circle) continue;
            const auto *c=dynamic_cast<const Circle<3> *>(source.edge(key).curve.get());
            if (!c) continue;
            for (auto old : rims) {
                if (!arcs.count(key.index) && !arcs.count(old.index)) continue;
                const auto &d=static_cast<const Circle<3> &>(*source.edge(old).curve);
                const double gap=distance(c->center(),d.center());
                const double r=static_cast<const Circle<3> &>(*out.edge(key).curve).radius();
                const double q=static_cast<const Circle<3> &>(*out.edge(old).curve).radius();
                const bool nested=gap<std::abs(c->radius()-d.radius());
                const double free=nested ? (c->radius()>d.radius() ? r-q : q-r)-gap : gap-r-q;
                if (free<=tol) throw std::domain_error("sformo: i paralleli della base si sovrappongono");
            }
            rims.push_back(key);
        }
    }
    BodyHistory changes;
    if (!bands.empty()) out=splitBands(source,out,bands,pull,history ? &changes : nullptr);
    if (computePCurves(out)!=0 || !checkBody(out,{true,true}).empty() ||
        (!out.isSheet() && !(massProperties(out).volume>tol*tol*tol)))
        throw std::domain_error("sformo: profilo di rivoluzione non valido");
    if (history) *history=bands.empty() ? detail::indexHistory(source,out) : std::move(changes);
    return out;
}
}

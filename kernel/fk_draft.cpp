#include "fk_bore_closure.h"
#include "fk_draft_band.h"
#include "fk_draft_triangle.h"
#include "fk_shell_draft.h"
#include "fk_draft_channel.h"
#include "fk_bernstein.h"
#include "fk_bspline_surface.h"
#include "fk_cap_offset.h"
#include "fk_transform.h"
#include "fk_draft.h"
#include "fk_draft_convex.h"
#include "fk_draft_profile.h"
#include "fk_history_tools.h"
#include "fk_body_check.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include "fk_intersect.h"
#include "fk_offset.h"
#include "fk_sew.h"
#include "fk_mass.h"
#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace ForgeCad::Kernel {
std::vector<FaceId> draftSideFaces(const Body &body,const Vec3 &pullDirection) {
    if (const auto *model = detail::RigidModel::of(body))
        return draftSideFaces(*model->local, model->localVector(pullDirection));
    const auto pull=normalized(pullDirection);
    Vec3 axis{},center{};
    bool common=true, radial=true;
    std::vector<FaceId> curved,planes,ordinary;
    for (auto id : body.faces()) {
        const auto &s=body.face(id).surface;
        if (!s) continue;
        if (s->type()==SurfaceType::Plane) {
            planes.push_back(id);
            if (norm(cross(static_cast<const Plane &>(*s).frame().zDir(),pull))>angularResolution())
                ordinary.push_back(id);
            continue;
        }
        ordinary.push_back(id);
        Vec3 direction,base;
        switch (s->type()) {
        case SurfaceType::BSpline: {
            auto axisHint=detail::splineCapAxis(body,id);
            if (!axisHint) {common=false;continue;}
            direction=*axisHint;
            radial=false;
            break;
        }
        case SurfaceType::Extrusion:
            direction=static_cast<const ExtrusionSurface &>(*s).direction();
            radial=false;
            break;
        case SurfaceType::Cylinder: {
            const auto &frame=static_cast<const CylindricalSurface &>(*s).frame();
            direction=frame.zDir(); base=frame.origin(); break;
        }
        case SurfaceType::Cone: {
            const auto &frame=static_cast<const ConicalSurface &>(*s).frame();
            direction=frame.zDir(); base=frame.origin(); break;
        }
        case SurfaceType::Sphere: {
            const auto &frame=static_cast<const SphericalSurface &>(*s).frame();
            direction=frame.zDir(); base=frame.origin(); break;
        }
        case SurfaceType::Torus: {
            const auto &frame=static_cast<const ToroidalSurface &>(*s).frame();
            direction=frame.zDir(); base=frame.origin(); break;
        }
        case SurfaceType::Revolution: {
            const auto &rev=static_cast<const RevolutionSurface &>(*s);
            direction=rev.axisDirection(); base=rev.axisPoint(); break;
        }
        default: common=false; continue;
        }
        if (curved.empty()) {axis=direction;center=base;}
        else {
            if (norm(cross(direction,axis))>angularResolution()) common=false;
            if (norm(cross(base-center,axis))>linearResolution()) radial=false;
        }
        curved.push_back(id);
    }
    if (!common || curved.empty() || std::abs(dot(axis,pull))<=angularResolution()) return ordinary;
    // Un settore di rivoluzione ha due chiusure passanti per l'asse.
    // Una parete piana tangente a un arco, invece, fa parte del profilo.
    std::vector<FaceId> lateral;
    int caps=0;
    for (auto id : planes) {
        const auto &frame=static_cast<const Plane &>(*body.face(id).surface).frame();
        if (norm(cross(frame.zDir(),axis))<=angularResolution()) {++caps;continue;}
        if (std::abs(dot(frame.zDir(),axis))>angularResolution()) return ordinary;
        lateral.push_back(id);
        if (std::abs(dot(frame.origin()-center,frame.zDir()))>linearResolution()) radial=false;
    }
    // Un meridiano che torna alla quota di partenza ha una sola
    // base anulare anche quando il piano neutro lo taglia piu' volte.
    if (radial && caps>0 && (lateral.empty() || lateral.size()==2)) return curved;
    if (caps!=2) return ordinary;
    if (norm(cross(axis,pull))<=angularResolution()) return ordinary;
    curved.insert(curved.end(),lateral.begin(),lateral.end());
    return curved;
}

// Un raccordo cilindrico trasversale non è un fianco da trasformare in
// cono. Le due generatrici G1 identificano i piani da cui dipende.
// L'asse è la loro intersezione dopo un offset di raggio con segno.
static SurfacePtr draftedRound(const Body &body, FaceId id, const std::map<int, SurfacePtr> &planes) {
    const auto &face = body.face(id);
    const auto &cylinder = static_cast<const CylindricalSurface &>(*face.surface);
    const auto &frame = cylinder.frame();
    const Vec3 center = frame.origin(), axis = frame.zDir();
    const double r = (face.sense ? 1. : -1.) * cylinder.radius();
    std::set<int> contacts;
    for (auto loop : face.loops) for (auto fin : body.loopFins(loop)) {
        const auto &edge = body.edge(body.fin(fin).edge);
        const auto other = body.otherFin(fin);
        if (!other.valid() || !edge.curve || edge.curve->type() != CurveType::Line) continue;
        const FaceId fid = body.finFace(other);
        const auto &neighbour = body.face(fid);
        if (neighbour.surface->type() != SurfaceType::Plane) continue;
        const auto &plane = static_cast<const Plane &>(*neighbour.surface).frame();
        const Vec3 n = plane.zDir() * (neighbour.sense ? 1. : -1.);
        if (std::abs(dot(n, axis)) > angularResolution() ||
            std::abs(dot(plane.origin() - center, n) - r) > linearResolution()) continue;
        const Vec3 base = center + r*n;
        if (norm(cross(edge.curve->point(edge.range.lo) - base, axis)) <= linearResolution() &&
            norm(cross(edge.curve->point(edge.range.hi) - base, axis)) <= linearResolution())
            contacts.insert(fid.index);
    }
    if (contacts.size() != 2) return {};
    const int first = *contacts.begin(), second = *contacts.rbegin();
    if (!planes.count(first) && !planes.count(second)) return {};
    const auto support = [&](int index) {
        const auto &f = body.face(FaceId(index));
        const auto &surface = planes.count(index) ? planes.at(index) : f.surface;
        const auto &p = static_cast<const Plane &>(*surface).frame();
        const Vec3 n = p.zDir() * (f.sense ? 1. : -1.);
        return detail::DraftPlane{n, dot(p.origin() - center, n) - r};
    };
    const auto a = support(first), b = support(second);
    const Vec3 direction = cross(a.normal, b.normal);
    const double denom = squaredNorm(direction);
    if (denom <= angularResolution()*angularResolution()) return {};
    const Vec3 shift = cross(a.offset*b.normal - b.offset*a.normal, direction) / denom;
    if (std::abs(dot(shift, a.normal)-a.offset) > linearResolution() ||
        std::abs(dot(shift, b.normal)-b.offset) > linearResolution()) return {};
    const Vec3 moved = center + shift;
    const Vec3 along = dot(direction, axis) < 0. ? -direction : direction;
    return std::make_shared<CylindricalSurface>(Frame3(moved, along, frame.xDir()), cylinder.radius());
}

// La sfera iniziale non segue in generale le tre tangenze. Per un
// triedro ortogonale facciamo scorrere il centro delle sezioni circolari
// fino al punto comune dei due cilindri sulla base. Le due prime righe
// hanno centro in asse col cono: la derivata meridiana è la generatrice.
static SurfacePtr draftedCap(const Body &body, FaceId id, const std::map<int,SurfacePtr> &targets) {
    const auto &face = body.face(id);
    if (face.loops.size()!=1) return {};
    const auto fins = body.loopFins(face.loops.front());
    if (fins.size()!=3) return {};
    const auto *sphere=dynamic_cast<const SphericalSurface *>(face.surface.get());
    const auto patch=std::dynamic_pointer_cast<const BSplineSurface>(face.surface);
    if (!sphere && !patch) return {};
    FinId foot;
    const ConicalSurface *cone = nullptr;
    for (auto f : fins) {
        const auto other = body.otherFin(f);
        if (!other.valid()) return {};
        const auto adj = body.finFace(other);
        if (!targets.count(adj.index)) return {};
        const auto &s = *targets.at(adj.index);
        if (s.type()==SurfaceType::Cone && !cone) {
            cone = &static_cast<const ConicalSurface &>(s);
            foot = f;
        } else if (s.type()!=SurfaceType::Cylinder) return {};
    }
    if (!cone) return {};
    const auto left = body.fin(foot).previous, right = body.fin(foot).next;
    const auto &basis = cone->frame();
    const auto across=[&](FinId f)->const Face & {return body.face(body.finFace(body.otherFin(f)));};
    const bool outward=across(foot).sense;
    if (across(left).sense!=outward || across(right).sense!=outward || (sphere && face.sense!=outward)) return {};
    const auto point=[&](FinId f){return body.vertex(body.finStart(f)).point;};
    Vec3 o,z;
    double r;
    if (sphere) {
        o=sphere->frame().origin();
        r=sphere->radius();
        z=(point(left)-o)/r;
    } else {
        // Il certificato controlla tutti i poli e i pesi, anche con una
        // parametrizzazione specchiata. Il centro della prima sezione
        // è sul cono, a r*sin(a) dal piano degli assi trasversali.
        const auto *old=dynamic_cast<const ConicalSurface *>(across(foot).surface.get());
        if (!old) return detail::draftTriangle(body,id,foot,*cone,targets);
        try { const CapOffsetSurface certificate(patch,0.); }
        catch (const std::domain_error &) { return {}; }
        const Vec3 base=patch->pole(0,0)+patch->pole(2,0)-patch->pole(1,0);
        const Vec3 axis=old->frame().zDir();
        const double h=dot(point(left)-base,axis);
        z=h>0. ? axis : -axis;
        const double sn=2.*std::pow(patch->weight(0,1),2)-1.;
        r=std::abs(h)/(1.-sn);
        o=base-r*sn*z;
        const double rho=old->referenceRadius()+dot(base-old->frame().origin(),axis)*std::tan(old->semiAngle());
        if (std::abs(sn+dot(z,axis)*std::sin(old->semiAngle()))>angularResolution() ||
            std::abs(rho-distance(base,patch->pole(0,0)))>linearResolution() ||
            distance(point(left),patch->pole(0,2))>linearResolution() ||
            distance(point(face.sense ? foot : right),patch->pole(0,0))>linearResolution() ||
            distance(point(face.sense ? right : foot),patch->pole(2,0))>linearResolution()) return {};
    }
    const auto direction=[&](FinId f) {
        const auto d=point(f)-o;
        return sphere ? d/r : normalized(d-z*dot(z,d));
    };
    const auto x=direction(face.sense ? foot : right), y=direction(face.sense ? right : foot);
    const double orientation=face.sense==outward ? 1. : -1.;
    if (std::abs(norm(x)-1.)>angularResolution() || std::abs(norm(y)-1.)>angularResolution() ||
        std::abs(norm(z)-1.)>angularResolution() || std::abs(dot(x,y))>angularResolution() ||
        distance(cross(x,y),orientation*z)>angularResolution() || norm(cross(z,basis.zDir()))>angularResolution() ||
        norm(cross(o-basis.origin(),z))>linearResolution()) return {};
    const double a = dot(z,basis.zDir())>0. ? -cone->semiAngle() : cone->semiAngle();
    const double h = r*std::sin(a);
    const double rho = cone->referenceRadius()-(dot(o-basis.origin(),z)+h)*std::tan(a);
    const double delta = rho-r*std::cos(a);
    const double mid = delta+r*(1.-std::sin(a))/std::cos(a);
    const auto tip = o+delta*(x+y)+r*z;
    // Un polo ripiegato oppure una sezione già oltre l'apice richiedono
    // un'altra topologia. Non prolungare il cono sulla falda opposta.
    if (rho<=linearResolution())
        throw std::domain_error("sformo: il cono termina prima del contatto con la calotta");
    if (mid<=std::max(0.,std::sqrt(2.)*delta)+linearResolution())
        throw std::domain_error("sformo: il polo della calotta si richiude o si ripiega");
    for (auto fin : {left,right}) {
        const auto adj = body.finFace(body.otherFin(fin));
        const auto &c = static_cast<const CylindricalSurface &>(*targets.at(adj.index));
        const auto radial = fin==left ? direction(foot) : direction(right);
        const auto &frame = c.frame();
        if (std::abs(c.radius()-r)>linearResolution() ||
            std::abs(dot(frame.zDir(),radial))>angularResolution() ||
            std::abs(dot(frame.zDir(),z))>angularResolution() ||
            norm(cross(tip-r*z-frame.origin(),frame.zDir()))>linearResolution()) return {};
    }
    const double w = std::cos(.5*(kHalfPi-a));
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (const Vec3 radial : {x,x+y,y}) {
        const double u = dot(radial,radial)>1.5 ? std::sqrt(.5) : 1.;
        poles.insert(poles.end(),{o+h*z+rho*radial,o+r*z+mid*radial,tip});
        weights.insert(weights.end(),{u,u*w,u});
    }
    const std::vector<double> knots{0,0,0,1,1,1};
    return std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles,weights);
}

// Giunto a canale fra il cono e il raccordo sul piano di testa.
// Lungo l'arco maggiore, N=(0,cos t,sin t), A=(c,0,s) sono le
// normali dei due appoggi. Il centro P della sfera è all'intersezione
// dei loro offset di raggio q. Nella sezione all'ingresso del cono
// P' è assiale. All'uscita è parallelo all'asse del cilindro minore.
static SurfacePtr draftedChannel(const Body &b,FaceId id,FinId foot,const ConicalSurface &cone,
                                  const std::map<int,SurfacePtr> &targets) {
    const auto &face=b.face(id);
    const auto across=[&](FinId f){return b.finFace(b.otherFin(f));};
    const auto left=b.face(across(b.fin(foot).previous)).surface->type()==SurfaceType::Plane ? b.fin(foot).previous : b.fin(foot).next;
    const auto other=across(b.fin(b.fin(foot).next).next);
    const auto side=across(left), big=across(left==b.fin(foot).next ? b.fin(foot).previous : b.fin(foot).next);
    if (!targets.count(side.index) || !targets.count(big.index) || !targets.count(other.index) ||
        face.sense!=b.face(big).sense || face.sense!=b.face(other).sense) return {};
    const auto *plane=dynamic_cast<const Plane *>(targets.at(side.index).get());
    const auto *large=dynamic_cast<const CylindricalSurface *>(targets.at(big.index).get());
    const auto *small=dynamic_cast<const CylindricalSurface *>(targets.at(other.index).get());
    if (!plane || !large || !small || b.face(big).surface->type()!=SurfaceType::Cylinder) return {};
    const auto &torus=static_cast<const ToroidalSurface &>(*face.surface);
    const double r=small->radius(), R=large->radius();
    if (std::abs(r-torus.minorRadius())>linearResolution() ||
        std::abs(R-r-torus.majorRadius())>linearResolution()) return {};
    const auto base=cone.frame().origin(), axis=cone.frame().zDir();
    const auto z=dot(small->frame().origin()-large->frame().origin(),axis)>0. ? axis : -axis;
    const auto n=(face.sense==b.face(side).sense ? 1. : -1.)*plane->normal(0,0);
    const double a=dot(z,axis)>0. ? -cone.semiAngle() : cone.semiAngle();
    const double s=std::sin(a), c=std::cos(a), L=cone.referenceRadius()*c;
    const auto x=(n-s*z)/c;
    const auto y0=small->frame().zDir();
    const auto &old=static_cast<const CylindricalSurface &>(*b.face(big).surface);
    const auto y=dot(base-old.frame().origin(),y0)>0. ? y0 : -y0;
    const auto dz=dot(large->frame().origin()-base,z), dy=dot(large->frame().origin()-base,y);
    if (std::abs(dot(n,z)-s)>angularResolution() || norm(cross(x,large->frame().zDir()))>angularResolution() ||
        std::abs(dot(y,z))>angularResolution() || std::abs(dot(y,x))>angularResolution() ||
        std::abs(dot(n,plane->frame().origin()-base)-L)>linearResolution() ||
        std::abs(dy*c+dz*s+R-L)>linearResolution() ||
        std::abs(dot(n,small->frame().origin()-base)+r-L)>linearResolution() ||
        std::abs(dot(small->frame().origin()-base,z)-dz-(R-r))>linearResolution()) return {};
    return detail::channelSurface({base,x,y,z,a,L,R,r,dy,dz});
}

std::shared_ptr<const BSplineSurface> detail::channelSurface(const ChannelFrame &frame,
                                                            double thickness, ChannelState *state, bool truncate) {
    const auto &[base,x,y,z,a,L,R,r,dy,dz]=frame;
    const double s=std::sin(a), c=std::cos(a), g0=-dy/c, g1=R-r;
    if (g0<=linearResolution() || g1<=linearResolution() || R-g0<=linearResolution())
        throw std::domain_error("sformo: il canale fra cono e cilindro si esaurisce al contatto");
    using P=BernsteinPolynomial;
    using V=std::array<P,3>;

    // Legge cubica di Hermite per g=R-q nel parametro razionale.
    // Il rapporto degli intervalli radiali distribuisce la rotazione.
    // In espansione lo smorziamo per limitare la pendenza iniziale.
    const double m=std::min(g1/g0,std::pow(g1/g0,.75));
    const double k=m*std::tan(.5*(kHalfPi-a));
    const P one({1.}), v({0.,k}), u({1.,m}), W=u*u+v*v;
    const P Y=(u*u-v*v)*c-u*v*(2.*s), Z=(u*u-v*v)*s+u*v*(2.*c);
    const P g({g0,g0*(1.+2.*k*s/(3.*c)),g1,g1}), q=one*R-g;
    const P level=W*dz+g*Z;
    const V center{((one*L-q)*W-level*s)*(1./c),W*dy+g*Y,level};
    const auto derivative=[&](const P &f){return f.derivative()*W-f*W.derivative();};
    const V T{derivative(center[0]),derivative(center[1]),derivative(center[2])};
    const P scale=W*(k*(g0+g1));
    // Parametrizzazione razionale del cerchio. D interpola la tangente
    // iniziale P' x A e la corda N-A. La seconda intersezione della
    // retta A+lambda D con la sfera unitaria è A-2(A.D)D/(D.D).
    const V D[2]={{T[1]*s,T[2]*c-T[0]*s,T[1]*(-c)},
                  {W*scale*(-c),Y*scale,(Z-W*s)*scale}};
    const auto scalar=[](const V &p,const V &d){return p[0]*d[0]+p[1]*d[1]+p[2]*d[2];};
    const double A[3]={c,0.,s};
    std::vector<Vec3> poles;
    std::vector<double> weights;
    const bool reverse=dot(cross(x,y),z)<0.;
    const int degree=17;
    P jac[3];
    // |P'|²-q'²-q(q''+P''.N) è la componente del moto della
    // sezione lungo P'. Il suo segno esclude la regressione
    // dell'inviluppo. Portiamo tutto al denominatore W^4 (D.D).
    const auto acceleration=[&](const P &f){return f.derivative()*W-f*W.derivative()*2.;};
    const V B{acceleration(T[0]),acceleration(T[1]),acceleration(T[2])};
    const auto offset=truncate ? q-one*thickness : q;
    const P speed=scalar(T,T)-W*W*W*W*(q.derivative()*q.derivative()+offset*q.derivative().derivative());
    const auto positive=[](auto &&self,const P &p,int depth)->bool {
        const auto &coeff=p.coefficients();
        if (*std::min_element(coeff.begin(),coeff.end())>0.) return true;
        if (!depth || !(coeff.front()>0.) || !(coeff.back()>0.)) return false;
        P lo,hi;
        p.split(.5,lo,hi);
        return self(self,lo,depth-1) && self(self,hi,depth-1);
    };
    if (state) {
        const auto residual=q-one*thickness;
        *state=positive(positive,residual-one*linearResolution(),12) ? ChannelState::Regular :
               positive(positive,residual*(-1.),12) ? ChannelState::Exhausted : ChannelState::Partial;
    }
    if (!positive(positive,g,12) || !positive(positive,q,12) ||
        !positive(positive,scalar(T,T)-W*W*W*W*q.derivative()*q.derivative(),12))
        throw std::domain_error("sformo: sezione del canale degenere");
    // Per un solo attraversamento semplice tagliare numeratori,
    // denominatore e certificato di regolarità sullo stesso intervallo.
    // La sezione di raggio zero diventa il polo della pezza triangolare.
    double end=1.;
    if (truncate) {
        const auto roots=offset.roots();
        if (roots.size()!=1 || std::abs(offset.derivative().evaluate(roots.front()))<=linearResolution() ||
            offset.evaluate(0.)*offset.evaluate(1.)>=0. || std::abs(offset.evaluate(0.))<=linearResolution() ||
            std::abs(offset.evaluate(1.))<=linearResolution())
            throw std::domain_error("guscio: arresto del canale non isolato");
        end=roots.front();
    }
    const auto segment=[&](const P &p) {
        if (!truncate) return p;
        P left,right;
        p.split(end,left,right);
        return offset.evaluate(0.)>0. ? left : right;
    };
    for (int col=0;col<=2;++col) {
        const int row=reverse ? 2-col : col;
        const auto &d=D[row==2], &e=D[row!=0];
        const P den=scalar(d,e), ad=d[0]*c+d[2]*s, ae=e[0]*c+e[2]*s;
        V normal,point;
        for (int i=0;i<3;++i) {
            normal[i]=den*A[i]-ad*e[i]-ae*d[i];
            point[i]=segment((center[i]*den+offset*W*normal[i]).elevated(degree));
        }
        jac[col]=segment(speed*den-offset*W*scalar(B,normal));
        const auto wt=segment((W*den).elevated(degree));
        for (int i=0;i<=degree;++i) {
            const double w=wt.coefficients()[i];
            if (!(w>0.)) throw std::domain_error("sformo: settore del canale non regolare");
            poles.push_back(base+(point[0].coefficients()[i]*x+point[1].coefficients()[i]*y+point[2].coefficients()[i]*z)/w);
            weights.push_back(w);
        }
    }
    const auto regular=[&](auto &&self,const P &l,const P &m,const P &h,int depth)->bool {
        if (positive(positive,m,12)) return true;
        if (!depth) return false;
        const auto a=(l+m)*.5, b=(m+h)*.5, center=(a+b)*.5;
        return positive(positive,center,12) && self(self,l,a,center,depth-1) && self(self,center,b,h,depth-1);
    };
    if (!positive(positive,jac[0],12) || !positive(positive,jac[2],12) ||
        !regular(regular,jac[0],jac[1],jac[2],12))
        throw std::domain_error("sformo: regolarità del canale fra i raccordi non garantita");
    std::vector<double> knots(degree+1,0.);
    knots.resize(2*degree+2,1.);
    return std::make_shared<BSplineSurface>(2,degree,std::vector<double>{0,0,0,1,1,1},knots,3,degree+1,poles,weights);
}

// Il raccordo di raggio r che gira attorno allo spigolo assiale
// è un toro. Si sposta il cerchio dei centri alla distanza r dal
// cono, mantenendolo nel piano degli assi dei due cilindri.
static SurfacePtr draftedTorus(const Body &body, FaceId id, const std::map<int,SurfacePtr> &targets) {
    const auto &face=body.face(id);
    if (face.loops.size()!=1) return {};
    const auto fins=body.loopFins(face.loops.front());
    if (fins.size()!=4) return {};
    const auto &torus=static_cast<const ToroidalSurface &>(*face.surface);
    const auto center=torus.frame().origin();
    const double r=torus.minorRadius();
    FinId foot;
    for (auto f : fins) {
        const auto other=body.otherFin(f);
        if (!other.valid()) return {};
        const auto adj=body.finFace(other);
        if (targets.count(adj.index) && targets.at(adj.index)->type()==SurfaceType::Cone) {
            if (foot.valid() || face.sense!=body.face(adj).sense) return {};
            foot=f;
        }
    }
    if (!foot.valid()) return {};
    const auto across=[&](FinId f){return body.finFace(body.otherFin(f));};
    const auto &cone=static_cast<const ConicalSurface &>(*targets.at(across(foot).index));
    const auto left=body.fin(foot).previous, right=body.fin(foot).next;
    const auto cap=across(body.fin(right).next);
    const auto &base=body.face(cap);
    if (targets.count(cap.index)) return draftedChannel(body,id,foot,cone,targets);
    if (base.surface->type()!=SurfaceType::Plane || targets.count(cap.index)) return {};
    const auto z=(base.sense==face.sense ? 1. : -1.)*base.surface->normal(0,0);
    const auto axis=cone.frame().zDir();
    const auto d=center-cone.frame().origin();
    if (norm(cross(z,axis))>angularResolution() || norm(cross(z,torus.frame().zDir()))>angularResolution() ||
        norm(cross(d,z))>linearResolution() ||
        std::abs(dot(base.surface->point(0,0)-center,z)-r)>linearResolution()) return {};
    const double major=cone.referenceRadius()+dot(d,axis)*std::tan(cone.semiAngle())-r/std::cos(cone.semiAngle());
    // Sul secondo sformo il contatto è già alla latitudine del cono.
    const auto *old=dynamic_cast<const ConicalSurface *>(body.face(across(foot)).surface.get());
    const double angle=old ? -dot(z,old->frame().zDir())*old->semiAngle() : 0.;
    const auto radial=[&](FinId f) {
        return (body.vertex(body.finStart(f)).point-center-r*std::sin(angle)*z)/
               (torus.majorRadius()+r*std::cos(angle));
    };
    const auto x=radial(face.sense ? foot : right), y=radial(face.sense ? right : foot);
    if (std::abs(norm(x)-1.)>angularResolution() || std::abs(norm(y)-1.)>angularResolution() ||
        std::abs(dot(x,z))>angularResolution() || std::abs(dot(y,z))>angularResolution() ||
        dot(cross(x,y),z)<=angularResolution()) return {};
    for (auto f : {left,right}) {
        const auto adj=across(f);
        if (!targets.count(adj.index) || face.sense!=body.face(adj).sense) return {};
        const auto *c=dynamic_cast<const CylindricalSurface *>(targets.at(adj.index).get());
        if (!c || std::abs(c->radius()-r)>linearResolution()) return {};
        const auto u=radial(f==left ? foot : right);
        const auto &frame=c->frame();
        if (norm(cross(frame.zDir(),cross(z,u)))>angularResolution() ||
            norm(cross(center+major*u-frame.origin(),frame.zDir()))>linearResolution()) return {};
    }
    if (major<=linearResolution())
        throw std::domain_error("sformo: il raggio maggiore del raccordo toroidale si annulla o cambia segno");
    return std::make_shared<ToroidalSurface>(Frame3(center,z,x),major,r);
}

// La cucitura trasporta le facce. Su cilindri e coni la sezione circolare
// intera è univoca per coppia di supporti (fianco, piano). La fase della
// curva, e quindi il vertice di chiusura, è conservata da sectionCircle.
static void draftRingHistory(const Body &input,const Body &out,BodyHistory &history) {
    using Rings=std::map<std::pair<int,int>,EdgeId>;
    auto rings=[](const Body &b,const BodyHistory *links) {
        Rings ids;
        for (auto e : b.edges()) {
            const auto &edge=b.edge(e);
            if (b.edgeStart(e)!=b.edgeEnd(e) || edge.curve->type()!=CurveType::Circle) continue;
            auto side=b.finFace(edge.forward), cap=b.finFace(edge.backward);
            if (b.face(side).surface->type()==SurfaceType::Plane) std::swap(side,cap);
            const auto type=b.face(side).surface->type();
            if ((type!=SurfaceType::Cylinder && type!=SurfaceType::Cone) ||
                b.face(cap).surface->type()!=SurfaceType::Plane) continue;
            auto source=[&](FaceId f) {
                if (!links) return f.index;
                const auto &from=links->origins(EntityKind::Face,f.index);
                return from.size()==1 && from.front().kind==EntityKind::Face &&
                       from.front().relation!=HistoryRelation::Generated ? from.front().index : -1;
            };
            const auto pair=std::make_pair(source(side),source(cap));
            if (!ids.emplace(pair,e).second) ids[pair]={};
        }
        return ids;
    };
    const auto old=rings(input,nullptr);
    if (old.empty()) return;
    for (const auto &[pair,id] : rings(out,&history)) {
        const auto it=old.find(pair);
        if (!id.valid() || it==old.end() || !it->second.valid()) continue;
        const auto e=it->second;
        history.declareOrigins(EntityKind::Edge,id.index,{{0,EntityKind::Edge,e.index,HistoryRelation::Modified}});
        history.declareOrigins(EntityKind::Vertex,out.edgeStart(id).index,
            {{0,EntityKind::Vertex,input.edgeStart(e).index,HistoryRelation::Modified}});
    }
}

static Body draftConnected(const Body &input, const std::vector<FaceId> &selected,
                const Vec3 &origin, const Vec3 &direction, double angle, BodyHistory *history) {
    if(history)*history={};
    if (input.shells().size() != 1 || input.faces().empty())
        throw std::domain_error("lo sformo richiede un unico corpo connesso");
    if (selected.empty()) throw std::domain_error("scegli almeno una faccia da sformare");
    if (!isFinite(origin) || !isFinite(direction) || norm(direction) < 1e-12 || !std::isfinite(angle)
        || std::fabs(angle) < 1e-10 || std::fabs(angle) >= 89.0 * kPi / 180.0)
        throw std::domain_error("piano, direzione o angolo di sformo non validi (0 < |angolo| < 89 gradi)");
    const Vec3 pull = normalized(direction);
    Box bounds;
    for (VertexId v : input.vertices()) bounds.add(input.vertex(v).point);
    const double tolerance = std::max(linearResolution(), bounds.diagonal() * 1e-9);
    std::set<int> chosen;
    for (FaceId f : selected) {
        if (!input.contains(f)) throw std::domain_error("una faccia scelta non esiste piu'");
        chosen.insert(f.index);
    }
    if (auto axial=detail::axialDraft(input,chosen,origin,pull,angle,history)) return std::move(*axial);
    // Conserva il percorso analitico storico per le lamine piane e i
    // poliedri convessi; gli altri solidi rifilano i supporti adiacenti.
    bool polyhedral = true, convex = true;
    for (FaceId f : input.faces()) {
        const auto &face = input.face(f);
        if (!face.surface || face.surface->type() != SurfaceType::Plane) { polyhedral = false; continue; }
        const auto &frame = static_cast<const Plane &>(*face.surface).frame();
        const Vec3 n = frame.zDir() * (face.sense ? 1.0 : -1.0);
        for (VertexId v : input.vertices())
            if (dot(n, input.vertex(v).point - frame.origin()) > tolerance) convex = false;
    }
    for (EdgeId e : input.edges())
        if (!input.edge(e).curve || input.edge(e).curve->type() != CurveType::Line) polyhedral = false;
    bool freeform = false, tiltedCylinder = false;
    for (auto f : input.faces()) {
        const auto &s = input.face(f).surface;
        if (!s) throw std::domain_error("sformo: supporto della faccia assente");
        if (s->type()==SurfaceType::Cylinder) {
            const auto axis=static_cast<const CylindricalSurface &>(*s).frame().zDir();
            tiltedCylinder |= norm(cross(axis,pull))>angularResolution() && std::abs(dot(axis,pull))>angularResolution();
        }
        freeform |= s->type()==SurfaceType::Extrusion || s->type()==SurfaceType::BSpline;
    }
    // Su un profilo di soli archi e segmenti usa la propagazione anche
    // quando la catena attraversa la selezione. I cilindri interi restano
    // sul percorso analitico esatto.
    bool tangentBoundary = false;
    if (!freeform && !polyhedral && !input.isSheet()) for (auto e : input.edges()) {
        const auto &edge = input.edge(e);
        if (!edge.forward.valid() || !edge.backward.valid() || !edge.curve ||
            edge.curve->type()!=CurveType::Line ||
            norm(cross(edge.curve->derivative(edge.range.lo),pull))>angularResolution()) continue;
        const auto a = input.finFace(edge.forward), b = input.finFace(edge.backward);
        if (chosen.count(a.index)==chosen.count(b.index)) continue;
        if (input.face(a).surface->type()!=SurfaceType::Cylinder &&
            input.face(b).surface->type()!=SurfaceType::Cylinder) continue;
        const auto normal = [&](FinId id) {
            const auto &f = input.face(input.finFace(id));
            if (!input.fin(id).pcurve) return Vec3{};
            const auto uv = input.fin(id).pcurve->point(edge.range.lo+.5*edge.range.length());
            return (f.sense ? 1. : -1.)*f.surface->normal(uv.x(),uv.y());
        };
        const auto n = normal(edge.forward);
        if (norm(n)>0. && distance(n,normal(edge.backward))<=angularResolution()) {
            tangentBoundary = true;
            break;
        }
    }
    if (!polyhedral && !input.isSheet()) {
        if (auto result=detail::draftContact(input,chosen,origin,pull,angle,history,tangentBoundary))
            return std::move(*result);
    }
    // Anche con tutti i fianchi selezionati un raccordo puo' finire
    // al vertice del cono. Il percorso a topologia fissa lo invertirebbe.
    bool vanishingRound=false;
    if (!input.isSheet() && !tiltedCylinder) for (int index : chosen) {
        const auto &face=input.face(FaceId(index));
        if (face.surface->type()!=SurfaceType::Cylinder || face.loops.size()!=1) continue;
        const auto &c=static_cast<const CylindricalSurface &>(*face.surface);
        if (norm(cross(c.frame().zDir(),pull))>angularResolution()) continue;
        for (auto fin : input.loopFins(face.loops.front())) {
            const auto p=input.vertex(input.finStart(fin)).point;
            if (c.radius()-(face.sense ? 1. : -1.)*dot(p-origin,pull)*std::tan(angle)<=tolerance) vanishingRound=true;
        }
    }
    if (freeform || tiltedCylinder || tangentBoundary || vanishingRound || (input.isSheet() && !polyhedral)) {
        if (auto result = detail::draftProfile(input,chosen,origin,pull,angle,history)) {
            return std::move(*result);
        }
        if (input.isSheet()) throw std::domain_error("sformo: usa un profilo estruso lungo la normale o una lamina con sezioni neutre trasversali compatibili");
    }
    if (!input.isSheet() && polyhedral && !convex) {
        if (auto result = detail::draftConcave(input,chosen,origin,pull,angle,history))
            return std::move(*result);
    }
    if (!input.isSheet() && (!polyhedral || !convex)) {
        std::vector<FaceOffset> specs;
        std::map<int, SurfacePtr> planes;
        std::vector<std::size_t> rounds, caps;
        for (FaceId f : input.faces()) {
            FaceOffset spec; spec.face = f;
            const auto &face = input.face(f);
            if (chosen.count(f.index)) {
                if (!face.surface) throw std::domain_error("sformo: supporto della faccia assente");
                if (face.surface->type() == SurfaceType::Plane) {
                    const auto &frame = static_cast<const Plane &>(*face.surface).frame();
                    const Vec3 outward = frame.zDir() * (face.sense ? 1.0 : -1.0);
                    const Vec3 transverse = outward - pull * dot(outward, pull);
                    const double length = norm(transverse);
                    if (length < 1e-8) throw std::domain_error("una faccia scelta e' parallela al piano neutro");
                    const Vec3 normal = transverse / length * std::cos(angle) + pull * std::sin(angle);
                    const double offset = dot(outward, frame.origin() - origin) * std::cos(angle) / length;
                    const Vec3 oriented = normal * (face.sense ? 1.0 : -1.0);
                    spec.replacement = std::make_shared<Plane>(Frame3(origin + normal * offset, oriented, frame.xDir()));
                    planes.emplace(f.index, spec.replacement);
                } else if (face.surface->type() == SurfaceType::Cylinder || face.surface->type() == SurfaceType::Cone) {
                    const bool cylinder = face.surface->type() == SurfaceType::Cylinder;
                    const Frame3 &frame = cylinder ? static_cast<const CylindricalSurface &>(*face.surface).frame()
                                                  : static_cast<const ConicalSurface &>(*face.surface).frame();
                    if (norm(cross(frame.zDir(), pull)) > 1e-8) {
                        if (!cylinder)
                            throw std::domain_error("sformo: l'asse della faccia curva deve essere parallelo all'estrazione");
                        // I piani adiacenti possono seguire il raccordo nell'ordine delle facce.
                        rounds.push_back(specs.size());
                        specs.push_back(std::move(spec));
                        continue;
                    }
                    const double height = dot(origin - frame.origin(), frame.zDir());
                    const double radius = cylinder ? static_cast<const CylindricalSurface &>(*face.surface).radius()
                        : static_cast<const ConicalSurface &>(*face.surface).referenceRadius()
                          + height * std::tan(static_cast<const ConicalSurface &>(*face.surface).semiAngle());
                    if (radius <= tolerance) throw std::domain_error("sformo: sezione neutra degenere");
                    // Il rifilo a topologia fissa conserva entrambi gli anelli.
                    // Oltre il vertice del cono la seconda falda ribalterebbe il foro.
                    if (cylinder && face.loops.size()==2 && !face.sense)
                        for (auto loop : face.loops) for (auto fin : input.loopFins(loop)) {
                            const auto p=input.vertex(input.finStart(fin)).point;
                            if (radius+dot(p-origin,pull)*std::tan(angle)<=tolerance)
                                throw detail::boreClosure(input,f,radius,std::tan(angle));
                        }
                    const double semiAngle = -angle * dot(frame.zDir(), pull) * (face.sense ? 1.0 : -1.0);
                    spec.replacement = std::make_shared<ConicalSurface>(Frame3(frame.origin() + frame.zDir() * height,
                        frame.zDir(), frame.xDir()), semiAngle, radius);
                } else if (face.surface->type()==SurfaceType::Sphere || face.surface->type()==SurfaceType::Torus ||
                           face.surface->type()==SurfaceType::BSpline) {
                    caps.push_back(specs.size());
                } else {
                    throw std::domain_error("sformo: la faccia scelta richiede una superficie di sformo non ancora supportata");
                }
            }
            specs.push_back(std::move(spec));
        }
        for (auto index : rounds) {
            auto &spec = specs[index];
            spec.replacement = draftedRound(input, spec.face, planes);
            if (!spec.replacement)
                throw std::domain_error("sformo: l'asse della faccia curva deve essere parallelo all'estrazione");
        }
        if (!caps.empty()) {
            std::map<int,SurfacePtr> targets;
            for (const auto &spec : specs) if (spec.replacement) targets.emplace(spec.face.index,spec.replacement);
            for (auto i : caps) {
                auto &spec = specs[i];
                if (input.face(spec.face).surface->type()==SurfaceType::Torus) {
                    spec.replacement=draftedTorus(input,spec.face,targets);
                    if (!spec.replacement)
                        throw std::domain_error("sformo: disposizione degli appoggi del raccordo toroidale non ancora supportata");
                } else spec.replacement = draftedCap(input,spec.face,targets);
                if (!spec.replacement) {
                    // Riprova solo dopo aver convertito almeno una fascia
                    // NURBS. La topologia e la selezione restano identiche.
                    if (auto analytic=detail::analyticBands(input,chosen))
                        return draftConnected(*analytic,selected,origin,direction,angle,history);
                }
                if (!spec.replacement)
                    throw std::domain_error("sformo: superficie o disposizione degli appoggi della calotta non ancora supportata");
            }
        }
        OffsetResult refitted;
        try {
            refitted=offsetJoinedFaces(input, specs, linearResolution());
        } catch (const std::domain_error &) {
            auto trimmed=detail::retryDraftTrims(input,specs);
            if (!trimmed) throw;
            refitted=std::move(*trimmed);
        }
        BodyHistory sewnHistory;
        auto sewn = sewSheets({&refitted.body}, linearResolution(), true, &sewnHistory);
        if (!sewn.solid || sewn.shells != 1) throw std::domain_error("sformo: il risultato non e' un solido chiuso connesso");
        const auto issues = checkBody(sewn.body, {true, true});
        if (!issues.empty()) throw std::domain_error("sformo non valido: " + issues.front().message);
        // Il rifilo a topologia fissa può scambiare il contorno esterno e
        // quello interno di una parete sottile. Dopo la cucitura il piano
        // può risultare orientato al contrario pur avendo loop coerenti.
        // Un supporto piano non sformato deve conservare il lato materiale.
        auto evolution = detail::transportHistory(sewnHistory, {&refitted.history});
        for (FaceId id : sewn.body.faces()) {
            const auto &face = sewn.body.face(id);
            if (face.surface->type() != SurfaceType::Plane) continue;
            const auto normal = face.surface->normal(0,0) * (face.sense ? 1. : -1.);
            for (const auto &source : evolution.origins(EntityKind::Face, id.index)) {
                if (source.kind != EntityKind::Face || chosen.count(source.index)) continue;
                const Face &old = input.face(FaceId(source.index));
                if (old.surface->type() != SurfaceType::Plane) continue;
                if (dot(normal, old.surface->normal(0,0)) * (old.sense ? 1. : -1.) < 0.)
                    throw std::domain_error("sformo: inversione di una faccia piana dopo il rifilo");
            }
        }
        if (history) {
            draftRingHistory(input,sewn.body,evolution);
            *history = std::move(evolution);
        }
        return std::move(sewn.body);
    }
    using Support = detail::DraftPlane;
    std::map<int, Support> supports;
    std::map<int, std::set<int>> incident;
    for (FaceId f : input.faces()) {
        const Face &face = input.face(f);
        if (!face.surface || face.surface->type() != SurfaceType::Plane)
            throw std::domain_error("lo sformo supporta facce piane e bordi rettilinei");
        const Frame3 &frame = static_cast<const Plane &>(*face.surface).frame();
        Vec3 n = frame.zDir() * (face.sense ? 1.0 : -1.0);
        double offset = dot(n, frame.origin() - origin);
        if (!input.isSheet()) for (VertexId v : input.vertices())
            if (dot(n, input.vertex(v).point - origin) - offset > tolerance)
                throw std::domain_error("per ora lo sformo richiede un solido convesso");
        if (chosen.count(f.index)) {
            const Vec3 transverse = n - pull * dot(n, pull);
            const double length = norm(transverse);
            if (length < 1e-8) throw std::domain_error("una faccia scelta e' parallela al piano neutro");
            // La traccia n.(x-origin)=offset sul piano neutro resta immobile.
            // L'angolo e' assoluto rispetto all'estrazione, non incrementale.
            n = transverse / length * std::cos(angle) + pull * std::sin(angle);
            offset *= std::cos(angle) / length;
        }
        supports.emplace(f.index, Support{n, offset});
        for (LoopId l : face.loops)
            for (FinId fin : input.loopFins(l)) incident[input.finStart(fin).index].insert(f.index);
    }
    for (EdgeId e : input.edges())
        if (!input.edge(e).curve || input.edge(e).curve->type() != CurveType::Line)
            throw std::domain_error("per ora lo sformo richiede bordi rettilinei");
    const auto rebuild = [&]() {
        if (input.isSheet()) throw std::domain_error("sformo: contorno della lamina degenere");
        return detail::rebuildDraftHull(input,supports,origin,pull,tolerance,history);
    };
    Body result = input;
    for (VertexId v : input.vertices()) {
        const auto &ids = incident.at(v.index);
        std::vector<Support> planes;
        for (int id : ids) planes.push_back(supports.at(id));
        // Su un bordo aperto mancano i piani di chiusura del solido.
        // Conserva la quota lungo l'estrazione; con una sola faccia conserva
        // anche la coordinata lungo la sua traccia sul piano neutro.
        if (input.isSheet()) {
            const Vec3 old = input.vertex(v).point - origin;
            const auto independent = [&](const Vec3 &normal) {
                std::vector<Vec3> basis;
                for (const auto &plane : planes) {
                    Vec3 q = plane.normal;
                    for (const Vec3 &b : basis) q -= dot(q,b)*b;
                    if (norm(q) > 1e-8) basis.push_back(normalized(q));
                }
                Vec3 q = normal;
                for (const Vec3 &b : basis) q -= dot(q,b)*b;
                return norm(q) > 1e-8;
            };
            if (independent(pull)) planes.push_back({pull, dot(pull, old)});
            for (const Vec3 axis : {Vec3(1,0,0),Vec3(0,1,0),Vec3(0,0,1)}) {
                Vec3 along = cross(pull, planes.front().normal);
                if (norm(along) < 1e-8) along = axis;
                else along = normalized(along);
                if (independent(along)) planes.push_back({along, dot(along, old)});
            }
        }
        Vec3 point;
        double best = 0.0;
        for (std::size_t i = 0; i < planes.size(); ++i)
            for (std::size_t j = i + 1; j < planes.size(); ++j)
                for (std::size_t k = j + 1; k < planes.size(); ++k) {
                    const auto &a = planes[i], &b = planes[j], &c = planes[k];
                    const double det = dot(a.normal, cross(b.normal, c.normal));
                    if (std::fabs(det) <= best) continue;
                    best = std::fabs(det);
                    point = (a.offset * cross(b.normal, c.normal) + b.offset * cross(c.normal, a.normal)
                             + c.offset * cross(a.normal, b.normal)) / det;
                }
        if (best < 1e-10 || !isFinite(point)) return rebuild();
        for (const auto &plane : planes)
            if (std::fabs(dot(plane.normal, point) - plane.offset) > tolerance)
                return rebuild();
        if (!input.isSheet()) for (const auto &entry : supports)
            if (dot(entry.second.normal, point) - entry.second.offset > tolerance)
                return rebuild();
        result.vertex(v).point = origin + point;
        result.vertex(v).tolerance = 0.0;
    }
    for (FaceId f : result.faces()) {
        const auto &s = supports.at(f.index);
        const Vec3 x = std::fabs(s.normal.x()) < 0.8 ? Vec3(1,0,0) : Vec3(0,1,0);
        result.face(f).surface = std::make_shared<Plane>(Frame3(origin + s.normal * s.offset, s.normal, x));
        result.face(f).sense = true;
    }
    for (EdgeId e : result.edges()) {
        const Vec3 a = result.vertex(result.edgeStart(e)).point;
        const Vec3 b = result.vertex(result.edgeEnd(e)).point;
        const Vec3 old = input.vertex(input.edgeEnd(e)).point - input.vertex(input.edgeStart(e)).point;
        if (distance(a,b) <= tolerance || dot(b-a, old) <= 0.0)
            return rebuild();
        result.edge(e).curve = std::make_shared<Line<3>>(a, b-a);
        result.edge(e).range = {0.0, distance(a,b)};
        result.edge(e).tolerance = 0.0;
    }
    for (FinId f : result.fins()) { result.fin(f).pcurve.reset(); result.fin(f).pcurveTolerance = 0.0; }
    if (computePCurves(result) != 0) throw std::domain_error("non e' possibile ricostruire i bordi dello sformo");
    CheckOptions check;
    check.loopCrossings = true;
    const auto issues = checkBody(result, check);
    if (!issues.empty()) throw std::domain_error("sformo non valido: " + issues.front().message);
    if(history)*history=detail::indexHistory(input,result);
    return result;
}

// Body::build raggruppa i gusci in una regione. I gusci positivi
// disgiunti dello sformo devono invece essere solidi indipendenti.
Body draftFaces(const Body &input,const std::vector<FaceId> &faces,
                const Vec3 &origin,const Vec3 &direction,double angle,BodyHistory *history) {
    if (history) *history={};
    BodyHistory raw;
    if (const auto *model = detail::RigidModel::of(input)) {
        auto result = draftFaces(*model->local, faces, model->localVector(origin - model->pose.translationPart()),
                                model->localVector(direction), angle, history ? &raw : nullptr);
        return model->place(input, result, history, raw);
    }
    Body result=draftConnected(input,faces,origin,direction,angle,history ? &raw : nullptr);
    if (!result.isSheet()) {
        const auto issues = checkFaceCrossings(result);
        if (!issues.empty()) throw std::domain_error("sformo: " + issues.front().message);
    }
    const auto shells=result.shells();
    if (result.isSheet() || shells.size()<=1) {
        if (history) *history=std::move(raw);
        return result;
    }
    std::vector<Body> pieces;
    std::vector<BodyHistory> sources(shells.size());
    std::vector<const Body *> pointers;
    std::vector<const BodyHistory *> links;
    pieces.reserve(shells.size());
    for (std::size_t i=0;i<shells.size();++i) {
        BodyHistory extraction;
        auto piece=facesAsSheet(result,result.shell(shells[i]).faces,history ? &extraction : nullptr);
        for (auto r : piece.regions()) if (r!=piece.exteriorRegion()) piece.region(r).solid=true;
        if (!(massProperties(piece).volume>0.) || !checkBody(piece,{true,true}).empty())
            throw std::domain_error("sformo: componente aperta, interna o degenere");
        pieces.push_back(std::move(piece));
        pointers.push_back(&pieces.back());
        if (history) {
            sources[i]=detail::transportHistory(extraction,{&raw});
            links.push_back(&sources[i]);
        }
    }
    BodyHistory collected;
    auto out=Body::collect(pointers,history ? &collected : nullptr);
    if (history) *history=detail::transportHistory(collected,links);
    return out;
}
}

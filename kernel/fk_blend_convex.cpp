#include "fk_blend_convex.h"
#include "fk_body_check.h"
#include "fk_cancel.h"
#include "fk_bspline.h"
#include "fk_convex_hull.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include <algorithm>
#include <set>
#include <limits>

namespace ForgeCad::Kernel::detail {
namespace {
using Kind = EntityKind;
using Relation = HistoryRelation;

// Per ogni vertice del nucleo si conserva un punto di tangenza per
// piano attivo. Un piano di arresto taglia invece il cilindro in un'ellisse.
struct Joint {
    std::vector<int> supports, stops;
    std::map<int,int> contacts;
    int patch = -1;
    int original = -1;
};

// L'orientamento viene dall'incidenza nel nucleo. Ogni bordo entra in
// due cicli opposti, anche quando una calotta ha più di tre lati.
struct Skin {
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<std::map<int,Body::BuildFin>> outgoing;
    std::vector<HistoryLink> sources[3];

    int point(Vec3 p, int v, Relation relation = Relation::Generated) {
        points.push_back(p);
        sources[int(Kind::Vertex)].push_back({0,Kind::Vertex,v,relation});
        return int(points.size())-1;
    }
    int face(SurfacePtr surface, Kind kind, int source, bool sense=true) {
        faces.push_back({surface,sense,{}});
        outgoing.emplace_back();
        sources[int(Kind::Face)].push_back({0,kind,source,kind==Kind::Face ? Relation::Modified : Relation::Generated});
        return int(faces.size())-1;
    }
    void edge(int a, int b, int left, int right, Kind kind, int source,
              CurvePtr<3> curve={}, Interval range={}, Relation relation=Relation::Generated) {
        const int id = int(edges.size());
        if (distance(points[a],points[b])<=linearResolution() ||
            !outgoing[left].emplace(a,Body::BuildFin{id,true,{}}).second ||
            !outgoing[right].emplace(b,Body::BuildFin{id,false,{}}).second)
            throw std::domain_error("raccordo: contatti coincidenti o invertiti");
        if (!curve) {
            curve = std::make_shared<Line<3>>(points[a],points[b]-points[a]);
            range = {0.,distance(points[a],points[b])};
        }
        edges.push_back({a,b,curve,range});
        sources[int(Kind::Edge)].push_back({0,kind,source,relation});
    }
    Body finish(const Body &core, const BodyHistory &parents, BodyHistory *history) {
        for (std::size_t i=0; i<faces.size(); ++i) {
            cancellationPoint();
            auto &links = outgoing[i];
            if (links.size()<3) throw std::domain_error("raccordo: faccia degenere");
            auto &loop = faces[i].loops.emplace_back();
            const int first = links.begin()->first;
            int next = first;
            do {
                const auto it = links.find(next);
                if (it==links.end()) throw std::domain_error("raccordo: contorno aperto");
                const auto fin = it->second;
                loop.push_back(fin);
                links.erase(it);
                next = fin.sense ? edges[fin.edge].end : edges[fin.edge].start;
            } while (next!=first);
            if (!links.empty()) throw std::domain_error("raccordo: contorno disgiunto");
        }
        Body out = Body::build(points,edges,faces);
        if (computePCurves(out)!=0 || out.shells().size()!=1 || !checkBody(out,{true,true}).empty())
            throw std::domain_error("raccordo: verifica dei contatti sul solido fallita");
        if (history) {
            auto step = makeHistory({&core},out);
            for (int k=0; k<3; ++k)
                for (int i=0; i<int(sources[k].size()); ++i)
                    step.declareOrigins(Kind(k),i,{sources[k][i]});
            *history = BodyHistory::compose(parents,step,0);
        }
        return out;
    }
};

// Proiezione lungo l'asse d della sezione normale sul piano di arresto.
// Il semiasse maggiore si dilata di 1/|n.d|, l'altro conserva il raggio.
struct Section {
    CurvePtr<3> curve;
    Interval range;
};
Section endSection(Vec3 center, Vec3 d, Vec3 from, double angle, double radius, Vec3 normal) {
    const double cosTilt = dot(normal,d);
    const Vec3 lateral = normal-cosTilt*d;
    if (norm(lateral)<=angularResolution() && radius*norm(lateral)<=linearResolution())
        return {std::make_shared<Circle<3>>(center,from,cross(d,from),radius),{0.,angle}};
    if (std::abs(cosTilt)<=angularResolution())
        throw std::domain_error("raccordo: piano di arresto parallelo al cilindro");
    const Vec3 x = normalized(lateral), y = normalized(cross(d,x));
    const Vec3 major = normalized(x-(dot(normal,x)/cosTilt)*d);
    const double start = std::atan2(dot(from,y),dot(from,x));
    return {std::make_shared<Ellipse<3>>(center,major,y,radius/std::abs(cosTilt),radius),{start,start+angle}};
}

// Massimo analitico di a cos(t) + b sin(t) su un arco minore.
double arcMaximum(double a, double b, double angle) {
    const double t = std::atan2(b,a);
    if (t>=0. && t<=angle) return std::hypot(a,b);
    return std::max(a,a*std::cos(angle)+b*std::sin(angle));
}

Body roll(const Body &body, const Body &core, const BodyHistory &parents,
          const std::set<int> &active, double radius, BodyHistory *history) {
    Skin skin;
    const auto count = core.counts();
    std::vector<Joint> joints(count.vertices);
    std::vector<Vec3> normals(count.faces);
    std::vector<bool> moving(count.faces);
    std::vector<int> plates(count.faces);
    for (auto f : core.faces()) {
        const int parent = parents.origins(Kind::Face,f.index).front().index;
        const auto &face = body.face(FaceId(parent));
        normals[f.index] = static_cast<const Plane &>(*face.surface).frame().zDir()*(face.sense ? 1. : -1.);
        moving[f.index] = active.count(parent)!=0;
        plates[f.index] = skin.face(face.surface,Kind::Face,f.index,face.sense);
        for (auto fin : core.loopFins(core.face(f).loops.front())) {
            auto &joint = joints[core.finStart(fin).index];
            (moving[f.index] ? joint.supports : joint.stops).push_back(f.index);
        }
    }
    for (auto v : core.vertices()) {
        cancellationPoint();
        auto &joint = joints[v.index];
        const Vec3 center = core.vertex(v).point;
        if (joint.stops.empty()) {
            for (auto f : core.faces()) {
                if (moving[f.index]) continue;
                const auto &plane = static_cast<const Plane &>(*core.face(f).surface);
                // Se tutte le normali puntano lontano dall'arresto, lo
                // stesso vale per il loro cono e per l'intera calotta.
                if (std::all_of(joint.supports.begin(),joint.supports.end(),
                    [&](int i){return dot(normals[f.index],normals[i])<=0.;})) continue;
                if (dot(normals[f.index],plane.frame().origin()-center)<=radius+linearResolution())
                    throw std::domain_error("raccordo: la calotta raggiunge un piano di arresto");
            }
            // Le direzioni uscenti dal nucleo hanno prodotto positivo
            // con la somma delle direzioni degli spigoli entranti. I poli
            // ortogonali a questa somma restano fuori dalla calotta.
            Vec3 outward;
            for (int f : joint.supports) {
                const auto fin = core.findFin(core.face(FaceId(f)).loops.front(),v);
                outward += normalized(center-core.vertex(core.finEnd(fin)).point);
                joint.contacts[f] = skin.point(center+radius*normals[f],v.index);
            }
            const auto x = normalized(outward);
            const Vec3 ref = std::abs(x.x())<.8 ? Vec3{1,0,0} : Vec3{0,1,0};
            const auto frame = Frame3(center,cross(x,ref),x);
            joint.patch = skin.face(std::make_shared<SphericalSurface>(frame,radius),Kind::Vertex,v.index);
            continue;
        }
        // Un arresto non deve cambiare le adiacenze del contorno esterno.
        const auto &origins = parents.origins(Kind::Vertex,v.index);
        if (origins.size()!=1 || origins.front().kind!=Kind::Vertex)
            throw std::domain_error("raccordo: il piano di arresto cambia contorno");
        if (joint.supports.size()<2) {
            joint.original = skin.point(body.vertex(VertexId(origins.front().index)).point,v.index,Relation::Modified);
            continue;
        }
        if (joint.stops.size()!=1 || joint.supports.size()!=2)
            throw std::domain_error("raccordo: più arresti nello stesso vertice");
        joint.patch = plates[joint.stops.front()];
    }
    // Prima i cilindri. Ogni arco viene condiviso con una calotta o con
    // il piano di arresto, ogni generatrice con il suo piano tangente.
    for (auto e : core.edges()) {
        cancellationPoint();
        const int a = core.finFace(core.edge(e).forward).index, b = core.finFace(core.edge(e).backward).index;
        if (!moving[a] || !moving[b]) continue;
        const auto v = core.edgeStart(e), w = core.edgeEnd(e);
        const auto p = core.vertex(v).point, q = core.vertex(w).point;
        const auto d = normalized(cross(normals[a],normals[b]));
        const double angle = std::atan2(norm(cross(normals[a],normals[b])),dot(normals[a],normals[b]));
        const int cylinder = skin.face(std::make_shared<CylindricalSurface>(Frame3(p,d,normals[a]),radius),Kind::Edge,e.index);
        // La differenza delle due quote assiali è una costante più
        // una sinusoide. Il suo minimo deve essere positivo su tutto l'arco.
        Vec3 shortening;
        double span = dot(q-p,d);
        const auto y = cross(d,normals[a]);
        for (auto end : {v,w}) {
            auto &joint = joints[end.index];
            const bool start = end==v;
            const Vec3 normal = joint.stops.empty() ? d : normals[joint.stops.front()];
            Vec3 center = core.vertex(end).point;
            if (!joint.stops.empty()) {
                const auto source = parents.origins(Kind::Face,joint.stops.front()).front().index;
                const auto &plane = static_cast<const Plane &>(*body.face(FaceId(source)).surface);
                if (std::abs(dot(normal,d))<=angularResolution())
                    throw std::domain_error("raccordo: arresto parallelo alla generatrice");
                const double shift = dot(normal,plane.frame().origin()-center)/dot(normal,d);
                center += shift*d;
                span += start ? -shift : shift;
            }
            const auto arc = endSection(center,d,normals[a],angle,radius,normal);
            if (!joint.stops.empty()) {
                const auto slope = normal/dot(normal,d);
                shortening += (start ? -1. : 1.)*slope;
                // Escludi interferenze con i piani estranei per l'intero
                // arco proiettato, anche quando gli estremi sono interni.
                for (auto f : body.faces()) {
                    if (f.index==parents.origins(Kind::Face,joint.stops.front()).front().index) continue;
                    const auto &face = body.face(f);
                    const auto &frame = static_cast<const Plane &>(*face.surface).frame();
                    const auto n = frame.zDir()*(face.sense ? 1. : -1.);
                    const auto m = n-dot(n,d)*slope;
                    const double reach = radius*arcMaximum(dot(m,normals[a]),dot(m,y),angle);
                    if (dot(n,center-frame.origin())+reach>linearResolution())
                        throw std::domain_error("raccordo: il taglio obliquo invade una faccia adiacente");
                }
                joint.contacts[a] = skin.point(arc.curve->point(arc.range.lo),end.index);
                joint.contacts[b] = skin.point(arc.curve->point(arc.range.hi),end.index);
            }
            skin.edge(joint.contacts.at(a),joint.contacts.at(b),start ? cylinder : joint.patch,
                      start ? joint.patch : cylinder,Kind::Vertex,end.index,arc.curve,arc.range);
        }
        const double length = span-radius*arcMaximum(dot(shortening,normals[a]),dot(shortening,y),angle);
        if (!(length>linearResolution())) throw std::domain_error("raccordo: gli arresti invadono il cilindro");
        auto &u = joints[v.index].contacts, &t = joints[w.index].contacts;
        skin.edge(u.at(a),t.at(a),plates[a],cylinder,Kind::Edge,e.index);
        skin.edge(u.at(b),t.at(b),cylinder,plates[b],Kind::Edge,e.index);
    }
    for (auto e : core.edges()) {
        const int a = core.finFace(core.edge(e).forward).index, b = core.finFace(core.edge(e).backward).index;
        if (moving[a] && moving[b]) continue;
        const auto point = [&](VertexId v) {
            const auto &joint = joints[v.index];
            return joint.original>=0 ? joint.original : joint.contacts.at(moving[a] ? a : b);
        };
        const int i = point(core.edgeStart(e)), j = point(core.edgeEnd(e));
        if (dot(skin.points[j]-skin.points[i],normalized(cross(normals[a],normals[b])))<=linearResolution())
            throw std::domain_error("raccordo: spigolo residuo invertito");
        skin.edge(i,j,plates[a],plates[b],Kind::Edge,e.index,{},{},Relation::Modified);
    }
    return skin.finish(core,parents,history);
}

// Il loft liscio verso un punto può rappresentare le generatrici
// rettilinee come spline. Verifica tutto il poligono di controllo,
// inclusa la monotonia, prima di usare i semispazi dei piani.
bool straightEdge(const Curve<3> &curve, Interval range) {
    if (curve.type()==CurveType::Line) return true;
    const auto *s = dynamic_cast<const BSplineCurve<3>*>(&curve);
    if (!s || range.lo<s->domain().lo || range.hi>s->domain().hi) return false;
    const auto a = s->point(range.lo), d = s->point(range.hi)-a;
    const double length = norm(d);
    if (!(length>linearResolution())) return false;
    const auto axis = d/length;
    double previous = -std::numeric_limits<double>::infinity();
    for (const auto &p : s->poles()) {
        const double t = dot(p-a,axis);
        if (t<previous || norm(cross(p-a,axis))>linearResolution()) return false;
        previous = t;
    }
    return true;
}
} // namespace

std::optional<Body> blendConvexEdges(const Body &body, const std::vector<EdgeId> &edges,
                                     double radius, BodyHistory *history) {
    if (edges.size()<3 || body.isSheet() || body.shells().size()!=1) return {};
    std::set<int> active, selected;
    for (auto e : edges) {
        if (!selected.insert(e.index).second) return {};
        for (auto fin : {body.edge(e).forward,body.edge(e).backward})
            active.insert(body.finFace(fin).index);
    }
    // Una coppia di appoggi mobili genera sempre un cilindro. Se il
    // bordo comune non è scelto serve la costruzione locale a mitra.
    for (auto e : body.edges()) {
        const auto &edge = body.edge(e);
        if (!edge.curve || !straightEdge(*edge.curve,edge.range) || body.isLaminar(e)) return {};
        if (active.count(body.finFace(edge.forward).index) && active.count(body.finFace(edge.backward).index)
            && !selected.count(e.index)) return {};
    }
    std::map<int,HalfSpace> planes;
    const auto vertices = body.vertices();
    if (vertices.empty()) return {};
    const auto origin = body.vertex(vertices.front()).point;
    for (auto f : body.faces()) {
        cancellationPoint();
        const auto &face = body.face(f);
        const auto *plane = dynamic_cast<const Plane *>(face.surface.get());
        if (!plane || face.loops.size()!=1) return {};
        const auto n = plane->frame().zDir()*(face.sense ? 1. : -1.);
        const auto offset = dot(n,plane->frame().origin()-origin);
        for (auto v : vertices)
            if (dot(n,body.vertex(v).point-origin)>offset+linearResolution()) return {};
        planes[f.index] = {n,offset-(active.count(f.index) ? radius : 0.)};
    }
    // Gli spigoli divisi artificialmente richiedono la genealogia
    // del percorso locale, non deducibile dalla sola coppia di facce.
    std::set<std::pair<int,int>> pairs;
    for (auto e : body.edges()) {
        const int a = body.finFace(body.edge(e).forward).index, b = body.finFace(body.edge(e).backward).index;
        if (!pairs.insert(std::minmax(a,b)).second ||
            norm(cross(planes.at(a).normal,planes.at(b).normal))<=angularResolution()) return {};
    }
    // Su una piramide bassa i centri possono scendere sotto la base.
    // Una combinazione conica normalizzata delle normali attive si
    // allontana dal piano almeno quanto la meno inclinata. Estendi il
    // solo nucleo di tale quota e taglia i cilindri sulla base originale.
    if (active.size()+1==planes.size()) for (auto &[id,stop] : planes) {
        if (active.count(id)) continue;
        double lift = 1.;
        for (int f : active) lift = std::min(lift,-dot(stop.normal,planes.at(f).normal));
        if (lift>0.) stop.offset += radius*lift;
    }
    BodyHistory parents;
    Body core;
    try {
        core = intersectHalfSpaces(body,planes,origin,linearResolution(),&parents);
    } catch (const std::domain_error &) {
        if (active.size()!=planes.size()) throw;
        return blendLimit(body,planes,origin,radius,history);
    }
    for (auto f : body.faces()) {
        if (active.count(f.index)) continue;
        if (parents.deleted(Kind::Face,0,f.index))
            throw std::domain_error("raccordo: scompare un piano di arresto");
        for (auto fin : body.loopFins(body.face(f).loops.front()))
            if (parents.deleted(Kind::Edge,0,body.fin(fin).edge.index))
                throw std::domain_error("raccordo: scompare uno spigolo non scelto");
    }
    return roll(body,core,parents,active,radius,history);
}
}

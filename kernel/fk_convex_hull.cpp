#include "fk_convex_hull.h"
#include "fk_body_check.h"
#include "fk_cancel.h"
#include "fk_history.h"
#include "fk_mass.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include <algorithm>
#include <iterator>
#include <limits>
#include <set>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
using Incidence = std::map<int,std::set<int>>;
Incidence incidence(const Body &body, EntityKind kind, const std::vector<int> &parents) {
    Incidence ids;
    for (auto face : body.faces()) {
        const int parent = parents.empty() ? face.index : parents.at(face.index);
        for (auto loop : body.face(face).loops) for (auto fin : body.loopFins(loop))
            ids[kind==EntityKind::Edge ? body.fin(fin).edge.index : body.finStart(fin).index].insert(parent);
    }
    return ids;
}

template<class Visitor>
void visitSegments(const std::map<int,HalfSpace> &planes, double tol, double minLength,
                   const std::string &prefix, Visitor visit) {
    // La retta di due piani sopravvive solo sul tratto interno a tutti
    // gli altri semispazi. Il verso n1 x n2 orienta il contorno del primo.
    for (auto i=planes.begin(); i!=planes.end(); ++i) {
        cancellationPoint();
        const auto &a = i->second;
        for (auto j=std::next(i); j!=planes.end(); ++j) {
            cancellationPoint();
            const auto &b = j->second;
            const Vec3 d = cross(a.normal,b.normal);
            const double length = norm(d);
            if (length<=angularResolution()) continue;
            const Vec3 dir = d/length;
            const Vec3 ref = (a.offset*cross(b.normal,dir)+b.offset*cross(dir,a.normal))/length;
            double hi = std::numeric_limits<double>::infinity(), lo = -hi;
            for (const auto &entry : planes) {
                if (entry.first==i->first || entry.first==j->first) continue;
                const auto &c = entry.second;
                const double rate = dot(c.normal,dir), gap = c.offset-dot(c.normal,ref);
                if (std::abs(rate)<=angularResolution()) {
                    if (gap< -tol) { hi=-1.; lo=1.; break; }
                } else if (rate>0.) hi = std::min(hi,gap/rate);
                else lo = std::max(lo,gap/rate);
                if (hi-lo<=minLength) break;
            }
            if (hi-lo<=minLength) continue;
            if (!std::isfinite(lo) || !std::isfinite(hi))
                throw std::domain_error(prefix+"intersezione dei piani non limitata");
            visit(i->first,j->first,ref+lo*dir,ref+hi*dir);
        }
    }
}

} // namespace

std::vector<Vec3> halfSpaceExtrema(const std::map<int,HalfSpace> &planes, double tol) {
    std::vector<Vec3> points;
    // Anche un intervallo puntiforme può essere l'intero nucleo.
    visitSegments(planes,tol,-tol,"raccordo: ",[&](int, int, Vec3 first, Vec3 last) {
        for (auto point : {first,last}) {
            if (std::any_of(points.begin(),points.end(),[&](Vec3 p) { return distance(p,point)<=tol; })) continue;
            for (const auto &[id,h] : planes)
                if (dot(h.normal,point)>h.offset+tol) throw std::domain_error("raccordo: centro fuori dai semispazi");
            points.push_back(point);
        }
    });
    return points;
}

// Uno spigolo nuovo nasce dalla coppia di facce che lo delimita.
// Non eredita il nome di uno spigolo scomparso solo per vicinanza.
BodyHistory incidenceHistory(const Body &source, const Body &out, const std::vector<int> &parents) {
    auto history = makeHistory({&source},out);
    for (auto f : out.faces())
        history.declareOrigins(EntityKind::Face,f.index,{{0,EntityKind::Face,parents.at(f.index),HistoryRelation::Modified}});
    for (auto kind : {EntityKind::Edge,EntityKind::Vertex}) {
        std::map<std::set<int>,int> old;
        for (const auto &item : incidence(source,kind,{})) old.emplace(item.second,item.first);
        for (const auto &item : incidence(out,kind,parents)) {
            std::vector<HistoryLink> links;
            auto same = old.find(item.second);
            if (same!=old.end()) links.push_back({0,kind,same->second,HistoryRelation::Modified});
            else for (int face : item.second) links.push_back({0,EntityKind::Face,face,HistoryRelation::Generated});
            history.declareOrigins(kind,item.first,std::move(links));
        }
    }
    return history;
}

Body intersectHalfSpaces(const Body &source, const std::map<int,HalfSpace> &planes,
                         const Vec3 &origin, double tol, BodyHistory *history,
                         const std::optional<Vec3> &protectedAxis) {
    const std::string prefix = protectedAxis ? "sformo: " : "raccordo: ";
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<int> parents;
    std::map<int,std::map<int,Body::BuildFin>> outgoing;
    const auto vertex = [&](Vec3 p) {
        p += origin;
        for (std::size_t i=0; i<points.size(); ++i)
            if (distance(points[i],p)<=tol) return int(i);
        points.push_back(p);
        return int(points.size()-1);
    };
    visitSegments(planes,tol,tol,prefix,[&](int left, int right, Vec3 first, Vec3 last) {
        const int start = vertex(first), end = vertex(last);
        if (start==end) return;
        const int id = int(edges.size());
        const Vec3 delta = points[end]-points[start];
        edges.push_back({start,end,std::make_shared<Line<3>>(points[start],delta),{0.,norm(delta)}});
        if (!outgoing[left].emplace(start,Body::BuildFin{id,true,{}}).second ||
            !outgoing[right].emplace(end,Body::BuildFin{id,false,{}}).second)
            throw std::domain_error(prefix+"piani coincidenti o spigolo ambiguo");
    });
    for (const auto &entry : planes) {
        const auto &p = entry.second;
        auto &links = outgoing[entry.first];
        if (links.empty()) {
            if (protectedAxis && norm(cross(p.normal,*protectedAxis))<=angularResolution())
                throw std::domain_error(prefix+"l'angolo elimina una base del solido");
            continue;
        }
        const Vec3 x = std::abs(p.normal.x())<.8 ? Vec3{1,0,0} : Vec3{0,1,0};
        auto surface = std::make_shared<Plane>(Frame3(origin+p.offset*p.normal,p.normal,x));
        std::vector<Body::BuildFin> loop;
        const int first = links.begin()->first;
        int next = first;
        do {
            const auto it = links.find(next);
            if (it==links.end()) throw std::domain_error(prefix+"contorno non chiuso");
            const auto fin = it->second;
            loop.push_back(fin);
            links.erase(it);
            next = fin.sense ? edges[fin.edge].end : edges[fin.edge].start;
        } while (next!=first);
        if (!links.empty() || loop.size()<3) throw std::domain_error(prefix+"contorno degenere");
        faces.push_back({surface,true,{std::move(loop)}});
        parents.push_back(entry.first);
    }
    if (faces.size()<4) throw std::domain_error(prefix+"il solido collassa");
    Body out = Body::build(points,edges,faces);
    if (computePCurves(out)!=0 || out.shells().size()!=1 || !checkBody(out,{true,true}).empty()
        || !(massProperties(out).volume>tol*tol*tol))
        throw std::domain_error(prefix+"ricostruzione del solido non valida");
    if (history) *history = incidenceHistory(source,out,parents);
    return out;
}
}

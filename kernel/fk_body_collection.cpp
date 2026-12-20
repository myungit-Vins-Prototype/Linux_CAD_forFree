#include "fk_topology.h"
#include "fk_history.h"
#include "fk_cancel.h"
#include <limits>
#include <stdexcept>

namespace ForgeCad::Kernel {
Body Body::collect(const std::vector<const Body *> &bodies, BodyHistory *history) {
    if (bodies.empty()) throw std::invalid_argument("Collezione: nessun corpo.");
    Body result;
    struct Offsets { int vertex, edge, fin, loop, face, shell, region; };
    std::vector<Offsets> offsets;
    const auto shifted=[](auto id,int offset) { if(id.valid())id.index+=offset;return id; };
    const auto size=[](const auto &v) {
        if (v.size()>std::size_t(std::numeric_limits<int>::max()/2))
            throw std::length_error("Collezione: troppe entita'.");
        return int(v.size());
    };
    for (const auto *body:bodies) {
        cancellationPoint();
        if (!body) throw std::invalid_argument("Collezione: corpo nullo.");
        const Offsets o{size(result.tables_.read<Vertex>()),size(result.tables_.read<Edge>()),size(result.tables_.read<Fin>()),size(result.tables_.read<Loop>()),
                        size(result.tables_.read<Face>()),size(result.tables_.read<Shell>()),size(result.tables_.read<Region>())-1};
        offsets.push_back(o);
        for (const auto &v:body->tables_.read<Vertex>()) result.tables_.edit<Vertex>().push_back(v);
        for (auto e:body->tables_.read<Edge>()) {
            e.forward=shifted(e.forward,o.fin);e.backward=shifted(e.backward,o.fin);result.tables_.edit<Edge>().push_back(std::move(e));
        }
        for (auto f:body->tables_.read<Fin>()) {
            f.loop=shifted(f.loop,o.loop);f.edge=shifted(f.edge,o.edge);f.vertex=shifted(f.vertex,o.vertex);
            f.next=shifted(f.next,o.fin);f.previous=shifted(f.previous,o.fin);result.tables_.edit<Fin>().push_back(std::move(f));
        }
        for (auto l:body->tables_.read<Loop>()) {
            l.face=shifted(l.face,o.face);l.first=shifted(l.first,o.fin);l.isolatedVertex=shifted(l.isolatedVertex,o.vertex);result.tables_.edit<Loop>().push_back(std::move(l));
        }
        for (auto f:body->tables_.read<Face>()) {
            f.shell=shifted(f.shell,o.shell);for(auto &l:f.loops)l=shifted(l,o.loop);result.tables_.edit<Face>().push_back(std::move(f));
        }
        for (auto s:body->tables_.read<Shell>()) {
            if(s.region.index>0)s.region=shifted(s.region,o.region);
            for(auto &f:s.faces)f=shifted(f,o.face);
            result.tables_.edit<Shell>().push_back(std::move(s));
        }
        for (const auto shell:body->region(body->exteriorRegion()).shells)
            result.tables_.edit<Region>()[0].shells.push_back(shifted(shell,o.shell));
        for (std::size_t i=1;i<body->tables_.read<Region>().size();++i) {
            auto r=body->tables_.read<Region>()[i];for(auto &s:r.shells)s=shifted(s,o.shell);result.tables_.edit<Region>().push_back(std::move(r));
        }
    }
    if (history) {
        *history=makeHistory(bodies,result);
        for(std::size_t operand=0;operand<bodies.size();++operand) {
            const auto &o=offsets[operand];const auto &b=*bodies[operand];
            const auto add=[&](EntityKind kind,int index,int offset) {
                history->declareOrigins(kind,index+offset,{{int(operand),kind,index,HistoryRelation::Same}});
            };
            for(auto f:b.faces())add(EntityKind::Face,f.index,o.face);
            for(auto e:b.edges())add(EntityKind::Edge,e.index,o.edge);
            for(auto v:b.vertices())add(EntityKind::Vertex,v.index,o.vertex);
        }
    }
    return result;
}
}

#include "fk_blend.h"
#include "fk_blend_section.h"
#include "fk_body_check.h"
#include "fk_draft.h"
#include "fk_draft_band.h"
#include "fk_history_tools.h"
#include "fk_offset.h"
#include "fk_sew.h"
#include <algorithm>
#include <map>
#include <set>
namespace ForgeCad::Kernel {
namespace {
struct Fillet {
    double radius;
    std::set<int> supports;
};
// Una guida è nominata dalla coppia di appoggi, senza
// riaggancio per coordinate. Due tratti con gli stessi appoggi sono ambigui.
EdgeId sharpEdge(const Body &b, const BodyHistory &h, const Fillet &round, bool required = true) {
    EdgeId found;
    for (auto e : b.edges()) {
        std::set<int> adjacent;
        for (auto fin : {b.edge(e).forward, b.edge(e).backward}) {
            if (!fin.valid())
                continue;
            const auto &links = h.origins(EntityKind::Face, b.finFace(fin).index);
            if (links.size() == 1 && links.front().kind == EntityKind::Face)
                adjacent.insert(links.front().index);
        }
        if (adjacent != round.supports)
            continue;
        if (found.valid())
            throw std::domain_error("sformo: più spigoli fra gli stessi appoggi del raccordo");
        found = e;
    }
    if (required && !found.valid())
        throw std::domain_error("sformo: gli appoggi del raccordo non condividono più uno spigolo");
    return found;
}
} // namespace
static Body restoreRounds(const Body &input, const std::vector<FaceId> &faces, const Vec3 &origin, const Vec3 &direction,
                         double angle, BodyHistory *history, bool neutral, bool &recognized) {
    if (history)
        *history = {};
    if (input.isSheet() || input.shells().size() != 1)
        throw std::domain_error("sformo a raggio costante: serve un solido con un guscio");
    if (!isFinite(direction) || norm(direction) <= linearResolution() || !isFinite(origin) || !std::isfinite(angle))
        throw std::invalid_argument("sformo: piano o angolo non valido");
    const auto pull = normalized(direction);
    std::set<int> selected;
    for (auto f : faces) {
        if (!input.contains(f))
            throw std::invalid_argument("sformo: faccia assente");
        selected.insert(f.index);
    }
    std::map<int, Fillet> rounds;
    for (auto f : input.faces()) {
        const auto &face = input.face(f);
        const auto *cylinder = dynamic_cast<const CylindricalSurface *>(face.surface.get());
        if (face.loops.size() != 1)
            continue;
        const double radius = cylinder ? cylinder->radius() : detail::circularBlendRadius(input, face, kSizeBox);
        if (!(radius > 0.))
            continue;
        Fillet r{radius, {}};
        for (auto use : input.loopFins(face.loops.front())) {
            auto other = input.otherFin(use);
            if (!other.valid())
                continue;
            auto id = input.finFace(other);
            auto &adj = input.face(id);
            if (adj.surface->type() != SurfaceType::Plane)
                continue;
            auto n = (adj.sense ? 1. : -1.) * adj.surface->normal(0, 0);
            if (!cylinder) {
                const auto &fin = input.fin(use);
                const auto &e = input.edge(fin.edge);
                if (!fin.pcurve)
                    continue;
                bool tangent = true;
                for (int k = 1; k < 5; ++k) {
                    auto uv = fin.pcurve->point(e.range.lo + k * e.range.length() / 5.);
                    const Vec3 normal = (face.sense ? 1. : -1.) * face.surface->normal(uv.x(), uv.y());
                    if (dot(n, normal) < 1. - angularResolution())
                        tangent = false;
                }
                if (tangent)
                    r.supports.insert(id.index);
                continue;
            }
            const auto &frame = cylinder->frame();
            if (std::abs(dot(n, frame.zDir())) > angularResolution())
                continue;
            const auto &e = input.edge(input.fin(use).edge);
            if (e.curve->type() != CurveType::Line)
                continue;
            auto p = e.curve->point((e.range.lo + e.range.hi) * .5) - frame.origin();
            if (norm(p - dot(p, frame.zDir()) * frame.zDir() - (face.sense ? 1. : -1.) * r.radius * n) <=
                linearResolution())
                r.supports.insert(id.index);
        }
        if (r.supports.size() == 2)
            rounds.emplace(f.index, r);
    }
    // Se è scelto il raccordo, includere i suoi fianchi prima di
    // raccogliere i raccordi interessati, indipendentemente dagli ID.
    for (const auto &[id, r] : rounds)
        if (selected.count(id))
            for (int i : r.supports)
                if (norm(cross(input.face(FaceId{i}).surface->normal(0, 0), pull)) > angularResolution())
                    selected.insert(i);
    std::set<int> collapse;
    std::map<double, std::vector<int>, std::greater<double>> groups;
    for (const auto &[id, r] : rounds) {
        if (!selected.count(id) &&
            std::none_of(r.supports.begin(), r.supports.end(), [&](int i) { return selected.count(i); }))
            continue;

        collapse.insert(id);
        auto group = std::find_if(groups.begin(), groups.end(),
                                  [&](const auto &g) { return std::abs(g.first - r.radius) <= linearResolution(); });
        if (group == groups.end())
            groups[r.radius].push_back(id);
        else
            group->second.push_back(id);
    }
    // Una cintura trasversale non può essere ripristinata prima
    // delle generatrici che ne definivano l'arco di contatto.
    std::set<int> axial, rims, caps;
    for (int id : collapse) {
        const auto *cylinder = dynamic_cast<const CylindricalSurface *>(input.face(FaceId{id}).surface.get());
        if (cylinder && norm(cross(cylinder->frame().zDir(), pull)) <= angularResolution()) {
            axial.insert(id);
        } else {
            for (int support : rounds.at(id).supports)
                if (norm(cross(input.face(FaceId{support}).surface->normal(0, 0), pull)) <= angularResolution()) {
                    caps.insert(support);
                    rims.insert(id);
                }
        }
    }
    const bool layered = !axial.empty() && !rims.empty() && axial.size() + rims.size() == collapse.size();
    if (neutral && (!layered || caps.size() != 1))
        throw std::domain_error("sformo: manca una cintura trasversale univoca");
    if (collapse.empty() && std::all_of(faces.begin(), faces.end(),
                                        [&](FaceId f) { return input.face(f).surface->type() == SurfaceType::Plane; }))
        return draftFaces(input, faces, origin, direction, angle, history);
    if (collapse.empty())
        throw std::domain_error("sformo: nessun raccordo cilindrico con due appoggi piani tangenti");

    // Si rimuove una chiusura solo assieme a tutti i tratti
    // che ne determinano la forma. Non inventare nuovi supporti.
    std::set<int> junctions;
    for (auto f : input.faces()) {
        const auto &face = input.face(f);
        if (collapse.count(f.index) || face.surface->type() == SurfaceType::Plane)
            continue;
        bool touches = false, cap = face.surface->type() == SurfaceType::Sphere;
        for (auto l : face.loops)
            for (auto use : input.loopFins(l)) {
                auto other = input.otherFin(use);
                const bool hit = other.valid() && collapse.count(input.finFace(other).index);
                touches |= hit;
                cap &= hit;
            }
        // Una giunzione del percorso ha un unico appoggio residuo
        // e tre raccordi adiacenti da ricostruire in ordine di raggio.
        bool junction = touches && face.loops.size() == 1 && input.loopFins(face.loops.front()).size() == 4;
        if (junction) {
            const auto *torus = dynamic_cast<const ToroidalSurface *>(face.surface.get());
            const double r = torus ? torus->minorRadius() : detail::circularBlendRadius(input, face, kSizeBox);
            int planes = 0, same = 0, larger = 0;
            for (auto use : input.loopFins(face.loops.front())) {
                const auto other = input.otherFin(use);
                if (!other.valid())
                    continue;
                const auto id = input.finFace(other);
                if (input.face(id).surface->type() == SurfaceType::Plane)
                    ++planes;
                if (collapse.count(id.index)) {
                    const auto delta = rounds.at(id.index).radius - r;
                    if (std::abs(delta) <= linearResolution())
                        ++same;
                    if (delta > linearResolution())
                        ++larger;
                }
            }
            junction = planes == 1 && ((same == 2 && larger == 1) || (layered && same == 3 && torus));
        }
        if (cap || junction)
            junctions.insert(f.index);
        else if (touches || (selected.count(f.index) &&
                             !(layered && face.surface->type() == SurfaceType::Cylinder &&
                               norm(cross(static_cast<const CylindricalSurface &>(*face.surface).frame().zDir(), pull)) <=
                                   angularResolution())))
            throw std::domain_error("sformo: raccordo a raggio costante senza appoggi piani riconoscibili");
    }
    bool complete = false;
    if (layered && caps.size() == 1 && !junctions.empty()) {
        for (auto loop : input.face(FaceId{*caps.begin()}).loops) {
            std::set<int> onCap;
            bool closed = true;
            for (auto fin : input.loopFins(loop)) {
                const int id = input.finFace(input.otherFin(fin)).index;
                if (rims.count(id))
                    onCap.insert(id);
                else if (!junctions.count(id))
                    closed = false;
            }
            if (closed && onCap == rims)
                complete = true;
        }
    }
    // Un loop può essere interamente raccordato ma contenere
    // mitre vive. La propagazione da un singolo bordo le oltrepassa
    // solo se ciascun fianco ha i due verticali di raccordo.
    if (complete) {
        std::map<int,int> incidence;
        for (int id : axial)
            for (int support : rounds.at(id).supports) ++incidence[support];
        for (int id : rims)
            for (int support : rounds.at(id).supports)
                if (!caps.count(support) && incidence[support] != 2) complete = false;
    }
    if (neutral) {
        if (!complete)
            throw std::domain_error("sformo: bordo non interamente raccordato");
        for (int id : collapse)
            for (int support : rounds.at(id).supports)
                if (!caps.count(support) && !selected.count(support))
                    throw std::domain_error("sformo: fianchi selezionati solo in parte");
        const auto &cap = input.face(FaceId{*caps.begin()});
        const double rt = rounds.at(*rims.begin()).radius;
        for (int id : rims)
            if (std::abs(rounds.at(id).radius - rt) > linearResolution())
                throw std::domain_error("sformo: bordo a raggio variabile");
        // Il piano dei centri è a Rt dalla calotta. A quella quota
        // il cono convesso deve ancora contenere la palla di profilo.
        const Vec3 n = (cap.sense ? 1. : -1.) * cap.surface->normal(0, 0);
        const double z = dot(cap.surface->point(0, 0) - origin - rt * n, pull);
        const double retreat = z * std::tan(angle) + rt / std::cos(angle);
        recognized = true;
        for (int id : axial)
            if (input.face(FaceId{id}).sense && rounds.at(id).radius - retreat <= linearResolution())
                throw std::domain_error("sformo: il percorso dei centri del raccordo superiore si annulla o si inverte. "
                                        "Riduci il raggio superiore o scegli Raggio costante.");
    }
    collapse.insert(junctions.begin(), junctions.end());
    std::vector<FaceOffset> specs;
    for (auto f : input.faces())
        specs.push_back({f, 0., collapse.count(f.index) != 0});
    auto sharp = offsetJoinedFaces(input, specs);
    BodyHistory sewn;
    auto solid = sewSheets({&sharp.body}, linearResolution(), true, &sewn);
    if (!solid.solid)
        throw std::domain_error("sformo: supporti aperti dopo la rimozione dei raccordi");
    auto names = detail::transportHistory(sewn, {&sharp.history});
    auto result = std::move(solid.body);
    const auto applyDraft = [&] {
        std::vector<FaceId> sides;
        for (auto f : result.faces()) {
            const auto &origins = names.origins(EntityKind::Face, f.index);
            if (origins.size() == 1 && origins.front().kind == EntityKind::Face &&
                (selected.count(origins.front().index) || (neutral && axial.count(origins.front().index))))
                sides.push_back(f);
        }
        BodyHistory drafted;
        result = draftFaces(result, sides, origin, direction, angle, &drafted);
        names = detail::transportHistory(drafted, {&names});
    };
    // Su un cilindro assiale inclinato il suo offset di pari raggio
    // collassa. Le sfere di vertice si costruiscono insieme ai tre
    // spigoli dei piani, prima di perdere il vertice comune.
    const bool simultaneous = !neutral && complete && groups.size()==1;
    const auto restore = [&](bool vertical) {
        for (const auto &[radius, ids] : groups) {
            std::vector<EdgeId> rails;
            for (int id : ids) {
                if (layered && !simultaneous && bool(axial.count(id)) != vertical)
                    continue;
                auto e = sharpEdge(result, names, rounds.at(id));
                names.declareOrigins(EntityKind::Edge, e.index, {{0, EntityKind::Face, id, HistoryRelation::Generated}});
                rails.push_back(e);
            }
            if (rails.empty())
                continue;
            BodyHistory blend;
            // Usa una guida unica solo se tutti gli archi
            // intermedi sono tangenti. Verifica gli appoggi a valle.
            if (complete && !simultaneous && !vertical && rails.size() == rims.size())
                rails.resize(1);
            result = blendEdges(result, rails, radius, false, &blend, !junctions.empty());
            names = detail::transportHistory(blend, {&names});
        }
    };
    // Conico: ripristina prima i verticali e sforma anche quelli.
    // Raggio costante: sforma solo i piani e poi ripristina i due livelli.
    if (!neutral)
        applyDraft();
    if (layered && !simultaneous)
        restore(true);
    if (neutral)
        applyDraft();
    restore(false);
    // Nessuna coppia di appoggi può ancora condividere lo spigolo
    // vivo. Un solido valido da solo non prova che la catena sia completa.
    if (layered)
        for (int id : collapse)
            if (rounds.count(id) && sharpEdge(result,names,rounds.at(id),false).valid())
                throw std::domain_error("sformo: la catena non ha ripristinato tutti i raccordi");
    auto issues = checkBody(result, {true, true, true});
    if (!issues.empty() || result.shells().size() != input.shells().size())
        throw std::domain_error("sformo: il ripristino dei raccordi cambia il guscio");
    if (history)
        *history = std::move(names);
    return result;
}
Body draftConstantRadius(const Body &input, const std::vector<FaceId> &faces, const Vec3 &origin, const Vec3 &direction,
                         double angle, BodyHistory *history) {
    bool recognized = false;
    return restoreRounds(input, faces, origin, direction, angle, history, false, recognized);
}

std::optional<Body> detail::draftRoundedRim(const Body &input, const std::vector<FaceId> &faces, const Vec3 &origin,
                                            const Vec3 &direction, double angle, BodyHistory *history) {
    if (input.isSheet() || faces.empty() || !std::isfinite(angle) || std::abs(angle) < 1e-10 ||
        std::abs(angle) >= 89. * kPi / 180. || norm(direction) <= linearResolution())
        return {};
    bool recognized = false;
    try {
        return restoreRounds(input, faces, origin, direction, angle, history, true, recognized);
    } catch (const std::domain_error &) {
        if (recognized)
            throw;
        return {};
    }
}
} // namespace ForgeCad::Kernel

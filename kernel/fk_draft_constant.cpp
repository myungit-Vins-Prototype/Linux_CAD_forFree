#include "fk_blend.h"
#include "fk_blend_section.h"
#include "fk_body_check.h"
#include "fk_draft.h"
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
EdgeId sharpEdge(const Body &b, const BodyHistory &h, const Fillet &round) {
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
    if (!found.valid())
        throw std::domain_error("sformo: gli appoggi del raccordo non condividono più uno spigolo");
    return found;
}
} // namespace
Body draftConstantRadius(const Body &input, const std::vector<FaceId> &faces, const Vec3 &origin, const Vec3 &direction,
                         double angle, BodyHistory *history) {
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
            junction = planes == 1 && same == 2 && larger == 1;
        }
        if (cap || junction)
            junctions.insert(f.index);
        else if (touches || selected.count(f.index))
            throw std::domain_error("sformo: raccordo a raggio costante senza appoggi piani riconoscibili");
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
    std::vector<FaceId> sides;
    for (auto f : solid.body.faces()) {
        const auto &origins = names.origins(EntityKind::Face, f.index);
        if (origins.size() == 1 && selected.count(origins.front().index))
            sides.push_back(f);
    }
    BodyHistory drafted;
    auto result = draftFaces(solid.body, sides, origin, direction, angle, &drafted);
    names = detail::transportHistory(drafted, {&names});
    for (const auto &[radius, ids] : groups) {
        std::vector<EdgeId> rails;
        for (int id : ids) {
            auto e = sharpEdge(result, names, rounds.at(id));
            names.declareOrigins(EntityKind::Edge, e.index, {{0, EntityKind::Face, id, HistoryRelation::Generated}});
            rails.push_back(e);
        }
        BodyHistory blend;
        result = blendEdges(result, rails, radius, false, &blend, !junctions.empty());
        names = detail::transportHistory(blend, {&names});
    }
    auto issues = checkBody(result, {true, true, true});
    if (!issues.empty() || result.shells().size() != input.shells().size())
        throw std::domain_error("sformo: il ripristino dei raccordi cambia il guscio");
    if (history)
        *history = std::move(names);
    return result;
}
} // namespace ForgeCad::Kernel

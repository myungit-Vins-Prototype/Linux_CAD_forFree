#include "fk_blend_band.h"
#include "fk_blend_model.h"
#include "fk_blend_contour.h"
#include "fk_bspline_surface.h"
#include "fk_body_check.h"
#include "fk_cancel.h"
#include "fk_classify.h"
#include "fk_pcurve.h"
#include <map>
#include <optional>
#include <set>

namespace ForgeCad::Kernel::detail {
namespace {

void requireBand(bool ok) {
    if (!ok) throw std::domain_error("blendEdges: cambio di appoggio non regolare");
}

Vec3 oriented(const Face &face, Vec2 uv) {
    Vec3 n = normalAt(*face.surface, uv.x(), uv.y());
    return face.sense ? n : -n;
}

// Taglio di un bordo del fianco. La palla di centro P-RN deve toccare
// anche l'appoggio comune. Positivo dal lato che il raccordo asporta.
struct Cut {
    double parameter;
    BandContact contact;
    int edge;
    bool trimHigh;
};

struct Seam {
    int a, b, arc;
    int uses = 0;
};

struct Patch {
    int from, to;
    Body::BuildFin base;
};

Seam joinSection(BlendModel &model, std::map<int, Seam> &seams, const SurfacePtr &surface, const Cut &cut) {
    const double t = cut.contact.side.x();
    const auto arc = surface->uIso(t);
    const auto found = seams.find(cut.edge);
    if (found != seams.end()) {
        auto &joint = found->second;
        for (double h : {0., .25, .5, .75, 1.})
            requireBand(distance(arc->point(h), model.edges[joint.arc].curve->point(h)) <= linearResolution());
        requireBand(++joint.uses == 2);
        return joint;
    }
    const int a = model.addPoint(arc->point(0)), b = model.addPoint(arc->point(1));
    auto &edge = model.edges[cut.edge];
    requireBand(distance(edge.curve->point(cut.parameter), model.points[b]) <= linearResolution());
    if (cut.trimHigh) {
        edge.end = b;
        edge.range.hi = cut.parameter;
    } else {
        edge.start = b;
        edge.range.lo = cut.parameter;
    }
    const int k = model.addEdge(a, b, arc, {0, 1});
    return seams.emplace(cut.edge, Seam{a, b, k, 1}).first->second;
}

void validateBand(const Body &body, const Body &result, const BlendModel &model, const std::set<int> &visited) {
    const auto faces = result.faces();
    std::vector<FaceId> modified;
    for (int i : visited)
        modified.push_back(faces.at(model.faceIndex.at(i)));
    validateBlendTrimOrientation(result, modified);
    // Verifica la tangenza sulle superfici effettivamente emesse, comprese
    // le sezioni condivise fra appoggi differenti.
    for (std::size_t k = body.faceIds().size(); k < faces.size(); ++k) {
        const auto &patch = result.face(faces[k]);
        for (auto fin : result.loopFins(patch.loops.front())) {
            const auto mate = result.otherFin(fin);
            requireBand(mate.valid());
            const auto &adjacent = result.face(result.finFace(mate));
            const auto range = result.edge(result.fin(fin).edge).range;
            for (int j = 0; j <= 32; ++j) {
                const double t = range.lo + j * range.length() / 32.;
                requireBand(dot(oriented(patch, result.fin(fin).pcurve->point(t)),
                                oriented(adjacent, result.fin(mate).pcurve->point(t))) > 1. - 1.e-9);
            }
        }
    }
    const auto issues = checkBody(result, {true, true});
    if (!issues.empty()) throw std::domain_error(issues.front().message);
}

Body buildBand(const Body &body, FaceId common, LoopId loop, const std::set<int> &selected, double radius, BodyHistory *history) {
    const Face &base = body.face(common);
    BlendModel model(body, history ? &body : nullptr);
    std::map<int, Seam> seams;
    std::vector<Patch> patches;
    // Ogni lato del contorno ha un fianco distinto. Si attraversano soltanto
    // cuciture tangenti raggiunte dal contatto, mai bordi liberi o vivi.
    std::map<int, int> pending;
    std::set<int> visited;
    for (FinId f : body.loopFins(loop)) {
        const auto other = body.otherFin(f);
        const int edge = body.fin(f).edge.index;
        requireBand(other.valid() && selected.count(edge));
        requireBand(pending.emplace(body.finFace(other).index, edge).second);
        const auto &rim = body.edge(EdgeId(edge));
        const auto &side = body.face(body.finFace(other));
        requireBand(body.fin(f).pcurve && body.fin(other).pcurve && rim.curve);
        for (double fraction : {.1, .5, .9}) {
            const double t = rim.range.lo + fraction * rim.range.length();
            const Vec3 n = oriented(base, body.fin(f).pcurve->point(t));
            const Vec3 m = oriented(side, body.fin(other).pcurve->point(t));
            const Vec3 tangent = normalized(rim.curve->derivative(t));
            requireBand(dot(cross(m, body.fin(f).sense ? -tangent : tangent), n) < -angularResolution());
        }
    }
    while (!pending.empty()) {
        cancellationPoint();
        auto [index, source] = *pending.begin();
        pending.erase(pending.begin());
        if (!visited.insert(index).second) continue;
        const FaceId id(index);
        const Face &side = body.face(id);
        requireBand(side.loops.size() == 1 && side.surface->type() == SurfaceType::BSpline);
        // Un solo ingresso e una sola uscita sul loop. Se il fianco viene
        // consumato per intero, o servono piu' tagli, questa via non si applica.
        std::optional<Cut> start, end;
        std::vector<Body::BuildFin> kept;
        std::size_t insertion = 0;
        bool first = true, previous = false, initial = false;
        for (FinId fin : body.loopFins(side.loops.front())) {
            const auto &f = body.fin(fin);
            const auto &edge = body.edge(f.edge);
            requireBand(bool(f.pcurve));
            auto residual = [&](double t, BandContact &contact) {
                const Vec2 uv = f.pcurve->point(t);
                const Vec3 point = side.surface->point(uv.x(), uv.y());
                const Vec3 center = point - radius * oriented(side, uv);
                const auto q = projectPoint(*base.surface, center);
                contact = {{q.u, q.v}, uv, point};
                return radius + dot(center - q.point, oriented(base, contact.base));
            };
            BandContact probe;
            double lo = edge.range.lo, hi = edge.range.hi;
            const double a = residual(lo, probe), b = residual(hi, probe);
            requireBand(std::abs(a) > linearResolution() && std::abs(b) > linearResolution());
            const bool before = (f.sense ? a : b) > 0., after = (f.sense ? b : a) > 0.;
            if (first)
                initial = before;
            else
                requireBand(before == previous);
            first = false;
            previous = after;
            // Scarta le intersezioni multiple rilevate sul bordo. Le due
            // facce risolvono indipendentemente e devono concordare sull'arco.
            bool last = a > 0;
            int changes = 0;
            for (int j = 1; j <= 32; ++j) {
                const bool positive = (j == 32 ? b : residual(lo + (hi - lo) * j / 32., probe)) > 0.;
                if (positive != last) ++changes;
                last = positive;
            }
            requireBand(changes <= 1);
            if (selected.count(f.edge.index)) {
                requireBand(before && after);
                continue;
            }
            if (before || after) {
                const FinId other = body.otherFin(fin);
                requireBand(other.valid() && body.finFace(other) != common && bool(body.fin(other).pcurve));
                const Face &next = body.face(body.finFace(other));
                for (int k = 0; k <= 16; ++k) {
                    const double t = lo + (hi - lo) * k / 16.;
                    requireBand(dot(oriented(side, f.pcurve->point(t)), oriented(next, body.fin(other).pcurve->point(t))) > 1. - 1e-9);
                }
                pending.emplace(body.finFace(other).index, source);
            }
            if (before && after) continue;
            const int edgeIndex = model.edgeIndex.at(f.edge.index);
            kept.push_back({edgeIndex, f.sense, f.pcurve, f.pcurveTolerance});
            if (before == after) continue;
            for (int iteration = 0; iteration < 60; ++iteration) {
                const double t = .5 * (lo + hi);
                if (t == lo || t == hi) break;
                if ((residual(t, probe) > 0.) == (a > 0.))
                    lo = t;
                else
                    hi = t;
            }
            const double t = .5 * (lo + hi);
            requireBand(std::abs(residual(t, probe)) <= linearResolution());
            auto &cut = before ? end : start;
            requireBand(!cut);
            cut = Cut{t, probe, edgeIndex, b > 0.};
            if (!before) insertion = kept.size();
        }
        requireBand(initial == previous && start && end && start->edge != end->edge);
        const double u = start->contact.side.x(), v = end->contact.side.x();
        requireBand(u != v);
        const bool forward = u < v;
        const Interval span{std::min(u, v), std::max(u, v)};
        const auto surface = fitBandPatch(base, side, radius, start->contact, end->contact);
        // Le due linee di contatto devono rimanere dentro le facce originali.
        for (int j = 1; j < 16; ++j) {
            const double t = span.lo + j * span.length() / 16.;
            requireBand(classifyPointOnFace(body, common, surface->point(t, 0.), linearResolution()) != PointLocation::Outside);
            requireBand(classifyPointOnFace(body, id, surface->point(t, 1.), linearResolution()) != PointLocation::Outside);
        }
        // Un arco comune per cucitura, con vertici riutilizzati sui due lati.
        const Seam l = joinSection(model, seams, surface, *start);
        const Seam r = joinSection(model, seams, surface, *end);
        const int ca = model.addEdge(forward ? l.a : r.a, forward ? r.a : l.a, surface->vIso(0), span);
        const int cb = model.addEdge(forward ? l.b : r.b, forward ? r.b : l.b, surface->vIso(1), span);
        kept.insert(kept.begin() + insertion, {cb, forward, {}, 0.});
        model.faces[model.faceIndex.at(index)].loops = {kept};
        Body::BuildFace round;
        round.surface = surface;
        round.sense = forward;
        round.loops = {{{ca, forward, {}, 0.}, {r.arc, true, {}, 0.}, {cb, !forward, {}, 0.}, {l.arc, false, {}, 0.}}};
        model.addGeneratedFace(round, EntityKind::Edge, source);
        patches.push_back({r.a, l.a, {ca, !forward, {}, 0.}});
    }
    requireBand(visited.size() > selected.size());
    for (auto &item : seams)
        requireBand(item.second.uses == 2);
    // Sul supporto comune il verso e' l'opposto del bordo nuovo della pezza.
    std::vector<Body::BuildFin> ring;
    requireBand(!patches.empty());
    const int firstVertex = patches.front().from;
    int vertex = firstVertex;
    while (!patches.empty()) {
        auto it = std::find_if(patches.begin(), patches.end(), [&](const Patch &p) { return p.from == vertex; });
        requireBand(it != patches.end());
        ring.push_back(it->base);
        vertex = it->to;
        patches.erase(it);
    }
    requireBand(vertex == firstVertex);
    for (std::size_t i = 0; i < base.loops.size(); ++i)
        if (base.loops[i] == loop) model.faces[model.faceIndex.at(common.index)].loops[i] = ring;
    BodyHistory declared;
    Body result;
    try {
        result = model.build(history ? &declared : nullptr);
    } catch (const std::invalid_argument &) {
        throw std::domain_error("blendEdges: raccordo non richiudibile sul fianco tangente");
    }
    requireBand(computePCurves(result) == 0);
    validateBand(body, result, model, visited);
    if (history) *history = std::move(declared);
    return result;
}
} // namespace

Body blendTangentBand(const Body &body, const std::vector<EdgeId> &edges, double radius, BodyHistory *history) {
    std::set<int> selected;
    for (auto e : edges)
        selected.insert(e.index);
    requireBand(body.isSheet() && selected.size() > 1 && selected.size() == edges.size());
    const auto paths = blendPaths(body, edges);
    requireBand(paths.size() == 1 && paths.front().closed);
    const auto &seed = body.edge(edges.front());
    for (FinId f : {seed.forward, seed.backward}) {
        if (!f.valid()) continue;
        const FaceId common = body.finFace(f);
        const auto type = body.face(common).surface->type();
        if (type != SurfaceType::Revolution && type != SurfaceType::Cylinder) continue;
        const LoopId loop = body.fin(f).loop;
        if (body.loopFins(loop).size() != selected.size()) continue;
        return buildBand(body, common, loop, selected, radius, history);
    }
    throw std::domain_error("blendEdges: manca un appoggio comune");
}
} // namespace ForgeCad::Kernel::detail

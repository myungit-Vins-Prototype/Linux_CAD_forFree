#include "fk_sew_volume.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

#include "fk_boolean.h"
#include "fk_classify.h"
#include "fk_bspline_surface.h"
#include "fk_precision.h"
#include "fk_curve_algo.h"
#include "fk_history.h"
#include "fk_exchange.h"
#include "fk_intersect.h"
#include "fk_mass.h"
#include "fk_parallel.h"
#include "fk_surface_algo.h"
#include "fk_timing.h"

namespace ForgeCad::Kernel {

namespace {

// Le facce come modello grezzo: punti, edge con tratto e loop, come nei file.
// `only` (facoltativo) limita le facce del primo body a quelle indicate.
detail::RawModel rawModel(const std::vector<const Body *> &bodies, std::vector<int> &edgeBody, std::vector<bool> &boundary,
                          const std::vector<FaceId> *only = nullptr, std::vector<int> *faceBody = nullptr,
                          std::vector<HistoryLink> *faceOrigins = nullptr) {
    detail::RawModel model;
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        const Body &body = *bodies[b];
        const auto wanted = [&](FaceId f) { return !only || std::find(only->begin(), only->end(), f) != only->end(); };
        std::map<int, int> pointOf, edgeOf;
        for (VertexId v : body.vertices()) {
            pointOf[v.index] = int(model.points.size());
            model.points.push_back(body.vertex(v).point);
        }
        for (EdgeId e : body.edges()) {
            const Edge &edge = body.edge(e);
            if (!edge.curve) continue;
            detail::RawEdge raw;
            raw.start = pointOf.at(body.edgeStart(e).index);
            raw.end = pointOf.at(body.edgeEnd(e).index);
            raw.curve = edge.curve;
            raw.hasRange = true;
            raw.range = edge.range;
            edgeOf[e.index] = int(model.edges.size());
            model.edges.push_back(raw);
            edgeBody.push_back(int(b));
            boundary.push_back(!(edge.forward.valid() && edge.backward.valid()));
        }
        for (FaceId f : body.faces()) {
            if (!wanted(f)) continue;
            const Face &face = body.face(f);
            detail::RawFace raw;
            raw.surface = face.surface;
            raw.sense = face.sense;
            for (LoopId l : face.loops) {
                std::vector<detail::RawFin> loop;
                for (FinId fin : body.loopFins(l)) {
                    const Fin &source = body.fin(fin);
                    loop.push_back({edgeOf.at(source.edge.index), source.sense, source.pcurve, source.pcurveTolerance});
                }
                if (!loop.empty()) raw.loops.push_back(std::move(loop));
            }
            model.faces.push_back(std::move(raw));
            if (faceBody) faceBody->push_back(int(b));
            if (faceOrigins) faceOrigins->push_back({int(b), EntityKind::Face, f.index, HistoryRelation::Modified});
        }
    }
    return model;
}

// Una superficie sostitutiva non conosce necessariamente i trim della faccia
// eliminata: un cilindro nuovo, per esempio, nasce con due soli cerchi anche
// se il collo originale era stato tagliato da una filettatura. Se un body di
// input e' una singola faccia e i bordi liberi degli altri body giacciono sul
// suo supporto, usa quei bordi come loop della faccia prima della cucitura.
// Gli edge sono condivisi direttamente: non rimangono copie coincidenti che
// impediscono alla shell di chiudersi.
void imprintReplacementFaces(detail::RawModel &model, const std::vector<int> &edgeBody,
                             std::vector<bool> &boundary, const std::vector<int> &faceBody,
                             double tolerance) {
    if (faceBody.size() != model.faces.size()) return;
    int bodyCount = 0;
    for (int body : faceBody) bodyCount = std::max(bodyCount, body + 1);
    std::vector<int> facesPerBody(std::size_t(bodyCount), 0);
    for (int body : faceBody) ++facesPerBody[std::size_t(body)];

    const auto usage = [&]() {
        std::vector<std::vector<std::pair<int, bool>>> uses(model.edges.size());
        for (std::size_t f = 0; f < model.faces.size(); ++f)
            for (const auto &loop : model.faces[f].loops)
                for (const detail::RawFin &fin : loop) uses[std::size_t(fin.edge)].push_back({int(f), fin.sense});
        return uses;
    };
    auto uses = usage();
    const double limit = 10.0 * tolerance;
    for (std::size_t faceIndex = 0; faceIndex < model.faces.size(); ++faceIndex) {
        const int owner = faceBody[faceIndex];
        if (facesPerBody[std::size_t(owner)] != 1) continue;
        detail::RawFace &replacement = model.faces[faceIndex];
        if (!replacement.surface || replacement.surface->type() != SurfaceType::Cylinder) continue;
        double vMin = std::numeric_limits<double>::infinity(), vMax = -std::numeric_limits<double>::infinity();
        for (const auto &loop : replacement.loops)
            for (const detail::RawFin &fin : loop) {
                const detail::RawEdge &edge = model.edges[std::size_t(fin.edge)];
                for (double f : {0.0, 0.5, 1.0}) {
                    const double t = edge.range.lo + f * edge.range.length();
                    try {
                        const SurfaceProjection projection = projectPoint(*replacement.surface, edge.curve->point(t));
                        vMin = std::min(vMin, projection.v);
                        vMax = std::max(vMax, projection.v);
                    } catch (const std::exception &) {
                    }
                }
            }
        if (!(vMin <= vMax)) continue;

        struct OrientedEdge { int edge = -1; bool sense = true; int start = -1, end = -1; };
        std::vector<OrientedEdge> selected;
        for (std::size_t e = 0; e < model.edges.size(); ++e) {
            if (e >= boundary.size() || !boundary[e] || edgeBody[e] == owner || uses[e].size() != 1) continue;
            const detail::RawEdge &edge = model.edges[e];
            bool onSupport = true;
            for (double f : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                const double t = edge.range.lo + f * edge.range.length();
                try {
                    const SurfaceProjection projection = projectPoint(*replacement.surface, edge.curve->point(t));
                    if (projection.distance <= limit && projection.v >= vMin - limit && projection.v <= vMax + limit) continue;
                } catch (const std::exception &) {
                }
                onSupport = false;
                break;
            }
            if (!onSupport) continue;
            const bool sense = !uses[e].front().second;
            selected.push_back({int(e), sense, sense ? edge.start : edge.end, sense ? edge.end : edge.start});
        }
        if (selected.empty()) continue;

        std::vector<bool> used(selected.size(), false);
        std::vector<std::vector<detail::RawFin>> loops;
        bool complete = true;
        for (std::size_t seed = 0; seed < selected.size() && complete; ++seed) {
            if (used[seed]) continue;
            std::vector<detail::RawFin> loop;
            const int origin = selected[seed].start;
            int at = origin;
            while (true) {
                int found = -1;
                for (std::size_t k = 0; k < selected.size(); ++k)
                    if (!used[k] && selected[k].start == at) {
                        if (found >= 0) { found = -2; break; }
                        found = int(k);
                    }
                if (found < 0) {
                    complete = at == origin && !loop.empty();
                    break;
                }
                used[std::size_t(found)] = true;
                const OrientedEdge &edge = selected[std::size_t(found)];
                loop.push_back({edge.edge, edge.sense});
                at = edge.end;
                if (at == origin) break;
            }
            if (!loop.empty()) loops.push_back(std::move(loop));
        }
        if (!complete || std::find(used.begin(), used.end(), false) != used.end()) continue;
        replacement.loops = std::move(loops);
        uses = usage();
        boundary.assign(model.edges.size(), false);
        for (std::size_t e = 0; e < uses.size(); ++e) boundary[e] = uses[e].size() == 1;
    }
}

// Giunzioni a T: un vertice di un'altra superficie che sta (entro la
// tolleranza) all'interno di un bordo libero lo divide in quel punto.
void splitAtJunctions(detail::RawModel &model, const std::vector<int> &edgeBody, const std::vector<bool> &boundary, double tolerance) {
    // Vertici dei bordi liberi, per superficie.
    std::vector<std::pair<int, int>> boundaryPoints;  // (punto, superficie)
    for (std::size_t e = 0; e < boundary.size(); ++e)
        if (boundary[e])
            for (int p : {model.edges[e].start, model.edges[e].end}) boundaryPoints.push_back({p, edgeBody[e]});
    std::sort(boundaryPoints.begin(), boundaryPoints.end());
    boundaryPoints.erase(std::unique(boundaryPoints.begin(), boundaryPoints.end()), boundaryPoints.end());
    const std::size_t original = boundary.size();
    struct SplitJob {
        std::size_t edge = 0;
        std::vector<std::pair<double, int>> cuts;
        std::string failure;
    };
    std::vector<SplitJob> jobs;
    for (std::size_t e = 0; e < original; ++e)
        if (boundary[e]) jobs.push_back({e, {}, {}});
    // Le proiezioni di ogni bordo sono indipendenti. Non si modifica il modello
    // dai worker: i nuovi edge vengono materializzati sotto, nello stesso ordine
    // dell'implementazione seriale, dopo che tutti i trim sono stati calcolati.
    parallelFor(jobs.size(), threadCount(0), [&](std::size_t index) {
        SplitJob &job = jobs[index];
        try {
            const std::size_t e = job.edge;
            const detail::RawEdge &edge = model.edges[e];
            const Box box = curveBox(*edge.curve, edge.range).padded(tolerance);
            const Vec3 &a = model.points[std::size_t(edge.start)], &b = model.points[std::size_t(edge.end)];
            for (const auto &[p, owner] : boundaryPoints) {
                if (owner == edgeBody[e]) continue;
                const Vec3 &q = model.points[std::size_t(p)];
                if (q.x() < box.lo.x() || q.y() < box.lo.y() || q.z() < box.lo.z() || q.x() > box.hi.x() || q.y() > box.hi.y() || q.z() > box.hi.z())
                    continue;
                if (distance(q, a) <= tolerance || distance(q, b) <= tolerance) continue;
                const CurveProjection<3> projection = projectPoint(*edge.curve, q, edge.range);
                if (projection.distance > tolerance) continue;
                const double margin = 1e-9 * edge.range.length();
                if (projection.parameter <= edge.range.lo + margin || projection.parameter >= edge.range.hi - margin) continue;
                job.cuts.push_back({projection.parameter, p});
            }
            std::sort(job.cuts.begin(), job.cuts.end());
        } catch (const std::exception &error) {
            job.failure = error.what();
        }
    });
    std::map<int, std::vector<int>> replacement;  // edge -> edge nuovi nel verso della curva
    for (const SplitJob &job : jobs) {
        if (!job.failure.empty()) throw std::domain_error(job.failure);
        if (job.cuts.empty()) continue;
        const std::size_t e = job.edge;
        const detail::RawEdge edge = model.edges[e];
        std::vector<int> pieces;
        double lo = edge.range.lo;
        int start = edge.start;
        for (const auto &[t, p] : job.cuts) {
            if (t - lo < 1e-9 * edge.range.length()) continue;
            detail::RawEdge piece = edge;
            piece.start = start;
            piece.end = p;
            piece.range = {lo, t};
            pieces.push_back(int(model.edges.size()));
            model.edges.push_back(piece);
            lo = t;
            start = p;
        }
        detail::RawEdge last = edge;
        last.start = start;
        last.range = {lo, edge.range.hi};
        pieces.push_back(int(model.edges.size()));
        model.edges.push_back(last);
        replacement[int(e)] = std::move(pieces);
    }
    if (replacement.empty()) return;
    for (detail::RawFace &face : model.faces)
        for (auto &loop : face.loops) {
            std::vector<detail::RawFin> fins;
            for (const detail::RawFin &fin : loop) {
                const auto found = replacement.find(fin.edge);
                if (found == replacement.end()) {
                    fins.push_back(fin);
                    continue;
                }
                if (fin.sense)
                    for (int piece : found->second) fins.push_back({piece, true, fin.pcurve, fin.pcurveTolerance});
                else
                    for (auto it = found->second.rbegin(); it != found->second.rend(); ++it) fins.push_back({*it, false, fin.pcurve, fin.pcurveTolerance});
            }
            loop = std::move(fins);
        }
}

// Le shell con bordi disgiunti sono esterne o annidate. Ogni guscio
// contenitore cambia il lato del materiale, anche per un'isola in una cavita'.
struct SewnShell {
    ShellId id;
    Vec3 point;
    const SphericalSurface *sphere;
    Box box;
    std::vector<Box> faceBoxes;
    std::optional<SolidClassifier> classifier;
    std::optional<Body> sheet;
    bool reverse;
};

// Una sfera intera puo' toccarne un'altra in un solo punto, senza
// produrre alcuna curva di sezione. Due centri e i raggi decidono anche
// il contenimento per qualsiasi orientamento delle parametrizzazioni.
const SphericalSurface *wholeSphere(const Body &body, ShellId id) {
    const auto &faces = body.shell(id).faces;
    if (faces.size() != 1) return nullptr;
    const Face &face = body.face(faces.front());
    for (LoopId loop : face.loops)
        if (body.loop(loop).first.valid()) return nullptr;
    return dynamic_cast<const SphericalSurface *>(face.surface.get());
}

void classifySpheres(SewnShell &a, SewnShell &b, double tolerance) {
    const double r = a.sphere->radius(), s = b.sphere->radius();
    const double d = distance(a.sphere->frame().origin(), b.sphere->frame().origin());
    if (d > r + s + tolerance) return;
    if (d + tolerance >= std::abs(r - s)) throw std::domain_error("cucitura: gusci sferici a contatto o intersecanti");
    auto &inner = r < s ? a : b;
    inner.reverse = !inner.reverse;
}

// Lungo una semiretta che parte dall'interno di una faccia piana,
// attraversa la parete opposta e poi raggiunge l'infinito, la seconda
// faccia espone il lato esterno. Basta escludere tutte le altre facce
// dal percorso. Il box globale di un raccordo può contenere l'asse
// anche se le singole pezze non lo incontrano.
bool clearWallRay(const Body &body, FaceId first, FaceId second, const Frame3 &frame, double tolerance) {
    const auto misses = [&](const Box &box) {
        if (box.isEmpty()) return false;
        const double margin = tolerance + 512 * kMachineEpsilon *
            std::max({1., norm(frame.origin()), norm(box.lo), norm(box.hi)});
        Box local;
        for (int i = 0; i < 8; ++i)
            local.add(frame.toLocal({i & 1 ? box.hi.x() : box.lo.x(), i & 2 ? box.hi.y() : box.lo.y(),
                                     i & 4 ? box.hi.z() : box.lo.z()}));
        return local.hi.z() < -margin || local.lo.x() > margin || local.hi.x() < -margin ||
               local.lo.y() > margin || local.hi.y() < -margin;
    };
    for (FaceId id : body.shell(body.face(first).shell).faces) {
        if (id == first || id == second) continue;
        cancellationPoint();
        const Box box = faceBox(body, id);
        if (misses(box)) continue;
        // Sul bordo anulare di uno spessore il box del cilindro contiene
        // anche l'asse. La distanza radiale lungo il raggio può variare
        // al più della lunghezza percorsa per il seno fra le direzioni.
        if (const auto *cylinder = dynamic_cast<const CylindricalSurface *>(body.face(id).surface.get())) {
            const auto &axis = cylinder->frame();
            const Vec3 delta = frame.origin() - axis.origin();
            const double radial = norm(cross(delta, axis.zDir()));
            const double reach = norm(box.lo - frame.origin()) + box.diagonal();
            const double drift = reach * norm(cross(frame.zDir(), axis.zDir()));
            const double noise = 512 * kMachineEpsilon *
                std::max({1., reach, norm(frame.origin()), norm(axis.origin()), cylinder->radius()});
            if (!box.isEmpty() && std::abs(radial - cylinder->radius()) > drift + tolerance + noise) continue;
        }
        const auto *s = dynamic_cast<const BSplineSurface *>(body.face(id).surface.get());
        if (!s || std::size_t(s->uPoleCount()) * s->vPoleCount() > 300000) return false;
        const auto tree = s->cachedPatchTree();
        if (tree->nodes.empty()) return false;
        std::vector<int> pending{0};
        while (!pending.empty()) {
            cancellationPoint();
            const auto &node = tree->nodes[pending.back()];
            pending.pop_back();
            if (misses({node.lo, node.hi})) continue;
            if (node.leaf >= 0) return false;
            pending.push_back(node.first);
            pending.push_back(node.second);
        }
    }
    return true;
}

std::optional<bool> rayInward(const Body &body, ShellId shell, double thickness, double tolerance) {
    const auto &faces = body.shell(shell).faces;
    // Anche i bordi tolleranti dei due offset devono restare lontani
    // dal passaggio. Allarga soltanto la fascia di esclusione.
    double clearance = tolerance;
    for (FaceId id : faces) {
        cancellationPoint();
        for (auto loop : body.face(id).loops)
            for (auto fin : body.loopFins(loop)) {
                const auto &data = body.fin(fin);
                clearance = std::max({clearance, data.pcurveTolerance, body.edge(data.edge).tolerance});
            }
    }
    if (thickness > 0. && !(thickness > 4 * clearance)) return {};
    // Il confronto fra pareti opposte richiede uno spessore noto.
    int candidates = 0;
    if (thickness > 0.) {
        for (FaceId a : faces) {
            const auto &face = body.face(a);
            if (face.surface->type() != SurfaceType::Plane || face.loops.size() != 1) continue;
            if (++candidates > 8) break;
            const auto &frame = static_cast<const Plane &>(*face.surface).frame();
            const auto box = faceBox(body, a);
            if (box.isEmpty()) continue;
            const auto center = .5 * (box.lo + box.hi);
            const auto z = frame.zDir();
            const auto p = center - dot(center - frame.origin(), z) * z;
            if (classifyPointOnFace(body, a, p, clearance) != PointLocation::Inside) continue;
            for (FaceId b : faces) {
                cancellationPoint();
                const auto &other = body.face(b);
                if (a == b || other.surface->type() != SurfaceType::Plane || other.loops.size() != 1) continue;
                const auto &opposite = static_cast<const Plane &>(*other.surface).frame();
                const auto n = opposite.zDir();
                if (norm((face.sense ? z : -z) + (other.sense ? n : -n)) > angularResolution()) continue;
                const double t = dot(opposite.origin() - p, n) / dot(z, n);
                if (!std::isfinite(t) || std::abs(std::abs(t) - thickness) > tolerance) continue;
                if (classifyPointOnFace(body, b, p + t * z, clearance) != PointLocation::Inside) continue;
                const auto direction = t > 0. ? z : -z;
                if (clearWallRay(body, a, b, Frame3(p, direction, frame.xDir()), clearance))
                    return dot(direction, other.sense ? n : -n) < 0.;
                break;
            }
        }
    }
    // Un piano non può essere incontrato due volte dalla propria
    // normale. Se la semiretta da un punto interno non può incontrare
    // nessun'altra faccia, quel lato comunica direttamente con l'esterno.
    // Vale anche per il bordo piano fra due offset curvi (più anelli).
    candidates = 0;
    for (FaceId id : faces) {
        cancellationPoint();
        const auto &face = body.face(id);
        const auto *plane = dynamic_cast<const Plane *>(face.surface.get());
        if (!plane) continue;
        if (++candidates > 8) break;
        Vec3 p;
        if (!faceInteriorPoint(body, id, p) ||
            classifyPointOnFace(body, id, p, clearance) != PointLocation::Inside) continue;
        const auto &frame = plane->frame();
        const auto n = face.sense ? frame.zDir() : -frame.zDir();
        for (bool reverse : {false, true})
            if (clearWallRay(body, id, id, Frame3(p, reverse ? -n : n, frame.xDir()), clearance))
                return reverse;
    }
    return {};
}

std::set<int> shellsToReverse(const Body &body, double tolerance, double *cavity, double thickness) {
    const auto ids = body.shells();
    if (ids.size() == 1) {
        // Per una sola shell senza confronto di volumi basta il verso.
        // Limita il tentativo alle cuciture con supporti spline.
        const auto &faces = body.shell(ids.front()).faces;
        if (thickness > 0. || (!cavity && std::any_of(faces.begin(), faces.end(), [&](FaceId id) {
                return body.face(id).surface->type() == SurfaceType::BSpline;
            }))) {
            try {
                if (auto inward = rayInward(body, ids.front(), thickness, tolerance))
                    return *inward ? std::set<int>{ids.front().index} : std::set<int>{};
            } catch (const std::domain_error &) {
                // Inversione o box inconcludenti: resta il volume orientato.
            }
        }
        const double signedVolume = cavity ? detail::cavityOrientation(body, ids.front(), tolerance, *cavity)
                                           : detail::shellSignedVolume(body, ids.front(), tolerance);
        return signedVolume < 0.0 ? std::set<int>{ids.front().index} : std::set<int>{};
    }

    std::vector<SewnShell> shells;
    for (ShellId id : ids) {
        const bool inward = detail::shellSignedVolume(body, id, tolerance) < 0.0;
        SewnShell shell{id, shellBoundaryPoint(body, id), wholeSphere(body, id), {}, {}, {}, {}, inward};
        for (FaceId face : body.shell(id).faces) {
            shell.faceBoxes.push_back(faceBox(body, face).padded(tolerance));
            shell.box.add(shell.faceBoxes.back());
        }
        shells.push_back(std::move(shell));
    }
    const auto sheet = [&](SewnShell &s) -> const Body & {
        if (!s.sheet) s.sheet = facesAsSheet(body, body.shell(s.id).faces);
        return *s.sheet;
    };
    const auto contains = [&](SewnShell &s, const Vec3 &p) {
        if (!s.classifier) s.classifier.emplace(body, s.id, tolerance);
        const auto side = s.classifier->classify(p);
        if (side == PointLocation::Boundary) throw std::domain_error("cucitura: gusci a contatto");
        return side == PointLocation::Inside;
    };
    BooleanOptions options;
    options.tolerance = tolerance;
    for (std::size_t i = 0; i < shells.size(); ++i) {
        auto &a = shells[i];
        for (std::size_t j = i + 1; j < shells.size(); ++j) {
            cancellationPoint();
            auto &b = shells[j];
            if (!a.box.overlaps(b.box)) continue;
            if (a.sphere && b.sphere) {
                classifySpheres(a, b, tolerance);
                continue;
            }
            bool near = false;
            for (const auto &box : a.faceBoxes) {
                near = std::any_of(b.faceBoxes.begin(), b.faceBoxes.end(),
                                   [&](const Box &other) { return box.overlaps(other); });
                if (near) break;
            }
            if (near && !bodySectionCurvesWithOrigins(sheet(a), sheet(b), options).empty())
                throw std::domain_error("cucitura: i contorni dei gusci si intersecano");
            const bool aInB = contains(b, a.point), bInA = contains(a, b.point);
            if (aInB && bInA) throw std::domain_error("cucitura: contenimento dei gusci incoerente");
            if (aInB) a.reverse = !a.reverse;
            if (bInA) b.reverse = !b.reverse;
        }
    }
    std::set<int> reversed;
    for (const auto &shell : shells)
        if (shell.reverse) reversed.insert(shell.id.index);
    return reversed;
}

}  // namespace

static Body copyFaceSubset(const Body &body, const std::vector<FaceId> &faces, bool solid, BodyHistory *history) {
    if (history) *history = {};
    if (faces.empty()) throw std::domain_error("nessuna faccia scelta");
    std::vector<int> edgeBody;
    std::vector<bool> boundary;
    std::vector<HistoryLink> origins;
    detail::RawModel model = rawModel({&body}, edgeBody, boundary, &faces, nullptr, history ? &origins : nullptr);
    // Solo i punti e gli edge delle facce scelte (gli altri restano sciolti nel modello e si scartano).
    detail::RawModel used;
    std::map<int, int> pointOf, edgeOf;
    const auto point = [&](int p) {
        auto found = pointOf.find(p);
        if (found != pointOf.end()) return found->second;
        used.points.push_back(model.points[std::size_t(p)]);
        return pointOf[p] = int(used.points.size()) - 1;
    };
    for (detail::RawFace face : model.faces) {
        for (auto &loop : face.loops)
            for (detail::RawFin &fin : loop) {
                auto found = edgeOf.find(fin.edge);
                if (found == edgeOf.end()) {
                    detail::RawEdge edge = model.edges[std::size_t(fin.edge)];
                    edge.start = point(edge.start);
                    edge.end = point(edge.end);
                    used.edges.push_back(edge);
                    found = edgeOf.emplace(fin.edge, int(used.edges.size()) - 1).first;
                }
                fin.edge = found->second;
            }
        used.faces.push_back(std::move(face));
    }
    detail::AssemblyMap assembled;
    Body result = detail::assembleBody(used,solid,nullptr,history?&assembled:nullptr);
    if (history) {
        BodyHistory declared = makeHistory({&body}, result);
        const auto built = result.faces();
        if (built.size() != origins.size()) throw std::logic_error("facesAsSheet: mappa delle facce incoerente");
        for (std::size_t i = 0; i < built.size(); ++i) {
            origins[i].relation = HistoryRelation::Same;
            declared.declareOrigins(EntityKind::Face, built[i].index, {origins[i]});
        }
        const auto vertices=body.vertices();std::vector<EdgeId> edges;
        for(EdgeId e:body.edges())if(body.edge(e).curve)edges.push_back(e);
        for(const auto &[raw,kept]:edgeOf) {
            const EdgeId target=assembled.edges.at(std::size_t(kept));
            if(target.valid())declared.declareOrigins(EntityKind::Edge,target.index,{{0,EntityKind::Edge,edges.at(std::size_t(raw)).index,HistoryRelation::Same}});
        }
        for(const auto &[raw,kept]:pointOf) {
            const VertexId target=assembled.points.at(std::size_t(kept));
            if(target.valid())declared.declareOrigins(EntityKind::Vertex,target.index,{{0,EntityKind::Vertex,vertices.at(std::size_t(raw)).index,HistoryRelation::Same}});
        }
        *history = std::move(declared);
    }
    return result;
}

Body facesAsSheet(const Body &body, const std::vector<FaceId> &faces, BodyHistory *history) {
    return copyFaceSubset(body, faces, false, history);
}

Body closedFacesAsSolid(const Body &body, const std::vector<FaceId> &faces) {
    return copyFaceSubset(body, faces, true, nullptr);
}

static SewResult sewSheetsImpl(const std::vector<const Body *> &bodies, double tolerance, bool makeSolid,
                               BodyHistory *history, double *cavity, double thickness) {
    if (history) *history = {};
    if (bodies.empty()) throw std::domain_error("cucitura: nessuna superficie");
    std::vector<int> edgeBody;
    std::vector<bool> boundary;
    std::vector<int> faceBody;
    std::vector<HistoryLink> origins;
    detail::RawModel model = rawModel(bodies, edgeBody, boundary, nullptr, &faceBody, history ? &origins : nullptr);
    if (model.faces.empty()) throw std::domain_error("cucitura: nessuna faccia");
    SewResult result;
    {
        const detail::PhaseTimer timer("cucitura: giunzioni a T e unione di vertici ed edge");
        splitAtJunctions(model, edgeBody, boundary, tolerance);
        result.closed = detail::sewModel(model, tolerance);
    }
    if (makeSolid && !result.closed) {
        edgeBody.clear();
        boundary.clear();
        faceBody.clear();
        model = rawModel(bodies, edgeBody, boundary, nullptr, &faceBody);
        imprintReplacementFaces(model, edgeBody, boundary, faceBody, tolerance);
        splitAtJunctions(model, edgeBody, boundary, tolerance);
        result.closed = detail::sewModel(model, tolerance);
    }
    result.solid = result.closed && makeSolid;
    // Edge usati da una faccia sola (dopo la cucitura).
    std::map<int, int> uses;
    for (const detail::RawFace &face : model.faces)
        for (const auto &loop : face.loops)
            for (const detail::RawFin &fin : loop) ++uses[fin.edge];
    for (const auto &[edge, n] : uses) {
        if (n == 1) ++result.freeEdges;
        if (thickness > 0. && n > 2)
            throw std::domain_error("spessore: verificare i bordi liberi della superficie di partenza (" +
                                    std::to_string(n) + " incidenze sullo spigolo " + std::to_string(edge) + ")");
    }
    detail::AssemblyMap assembled;
    {
        const detail::PhaseTimer timer("cucitura: assemblaggio");
        result.body = detail::assembleBody(model, result.solid, &result.notes, result.solid || history ? &assembled : nullptr);
    }
    if (result.solid) {
        const detail::PhaseTimer timer("cucitura: verso dei gusci");
        const auto reversed = shellsToReverse(result.body, tolerance, cavity, thickness);
        if (!reversed.empty()) {
            for (std::size_t i = 0; i < model.faces.size(); ++i) {
                if (!reversed.count(result.body.face(assembled.faces.at(i)).shell.index)) continue;
                detail::RawFace &face = model.faces[i];
                face.sense = !face.sense;
                for (auto &loop : face.loops) {
                    std::reverse(loop.begin(), loop.end());
                    for (detail::RawFin &fin : loop) fin.sense = !fin.sense;
                }
            }
            result.notes.clear();
            result.body = detail::assembleBody(model, true, &result.notes, &assembled);
        }
    }
    result.shells = int(result.body.shells().size());
    if (history) {
        BodyHistory declared = makeHistory(bodies, result.body);
        if (assembled.faces.size() != origins.size()) throw std::logic_error("sewSheets: mappa delle facce incoerente");
        for (std::size_t i = 0; i < origins.size(); ++i)
            declared.declareOrigins(EntityKind::Face, assembled.faces[i].index, {origins[i]});
        // Per una lamina già chiusa l'assemblaggio non divide né unisce
        // bordi liberi. La mappa dei bordi conserva la genealogia dei
        // raccordi contratti, anche se il guscio è stato riorientato.
        if (bodies.size()==1 && result.solid &&
            std::none_of(boundary.begin(),boundary.end(),[](bool open){return open;})) {
            const auto edges=bodies.front()->edges();
            if (edges.size()==assembled.edges.size()) {
                for (std::size_t i=0; i<edges.size(); ++i) {
                    const auto e=assembled.edges[i];
                    if (e.valid() && result.body.edge(e).curve==bodies.front()->edge(edges[i]).curve)
                        declared.declareOrigins(EntityKind::Edge,e.index,{{0,EntityKind::Edge,edges[i].index,HistoryRelation::Same}});
                }
            }
        }
        *history = std::move(declared);
    }
    return result;
}

SewResult sewSheets(const std::vector<const Body *> &bodies, double tolerance, bool makeSolid, BodyHistory *history) {
    return sewSheetsImpl(bodies, tolerance, makeSolid, history, nullptr, 0.);
}

SewResult detail::sewThickening(const std::vector<const Body *> &layers, double tolerance, double thickness, BodyHistory *history) {
    return sewSheetsImpl(layers, tolerance, true, history, nullptr, thickness);
}

SewResult detail::sewCavity(const Body &sheet, double tolerance, BodyHistory &history, double &volume) {
    volume = 0.;
    return sewSheetsImpl({&sheet}, tolerance, true, &history, &volume, 0.);
}

}

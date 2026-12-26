#include "cad_fillet_paths.h"
#include "cad_topology_ref.h"
#include "fk_blend_contour.h"
#include "fk_curve_algo.h"
#include "fk_surface_algo.h"
#include "fk_precision.h"
#include "fk_profile.h"
#include <set>
#include <algorithm>
#include <map>
namespace ForgeCad {
QVector<EdgePoint> filletCavityContours(const ForgeBody &body, const QVector<EdgePoint> &references, QString *error) {
    if (error) error->clear();
    QVector<EdgePoint> result;
    if (!body || references.isEmpty()) {
        if (error) *error = QStringLiteral("Seleziona un bordo del contorno dell’incavo.");
        return result;
    }
    std::set<int> selected;
    for (const auto &reference : references) {
        const auto edge = reference.role == kEdgePointEdge
            ? resolveEdgeReference(*body, reference, 1e-4) : Kernel::EdgeId();
        if (selected.count(edge.index)) continue;
        const auto contour = Kernel::blendCavityContour(*body, edge);
        if (contour.empty()) {
            if (error) *error = QStringLiteral("Nessun contorno chiuso univoco: seleziona i bordi manualmente.");
            return {};
        }
        for (auto e : contour) if (selected.insert(e.index).second) {
            const auto &data = body->edge(e);
            result.append(edgeReference(*body, e, data.curve->point(0.5*(data.range.lo + data.range.hi))));
        }
    }
    return result;
}
namespace {
// I due estremi di uno spigolo di parete terminano su due anelli.
// Identificare i loop evita di includere altre tasche sulla stessa faccia.
std::set<int> endLoops(const Kernel::Body &body, Kernel::EdgeId id, Kernel::VertexId vertex) {
    std::set<int> loops;
    const auto &edge = body.edge(id);
    for (auto fin : {edge.forward, edge.backward}) {
        const auto &use = body.fin(fin);
        const auto other = body.otherFin(use.vertex == vertex ? use.previous : use.next);
        if (other.valid()) loops.insert(body.fin(other).loop.index);
    }
    return loops;
}

// Il verso delle curve parametriche distingue l'apertura dal perimetro
// esterno anche quando i loop della faccia non sono ordinati.
bool innerRim(const Kernel::Body &body, Kernel::LoopId id) {
    using namespace Kernel;
    const auto &face = body.face(body.loop(id).face);
    if (face.loops.size() < 2) return false;
    ProfileLoop rim;
    for (auto use : body.loopFins(id)) {
        const auto &fin = body.fin(use);
        if (!fin.pcurve) return false;
        ProfileSegment segment{fin.pcurve, body.edge(fin.edge).range};
        rim.segments.push_back(fin.sense ? segment : reversed(segment));
    }
    return (face.sense ? 1.0 : -1.0) * signedArea(rim) < 0.0;
}

// Su una parete curva le generatrici fra le due aperture possono divergere.
// Segui il bordo del foro scelto e verifica entrambi gli anelli per identità.
std::vector<Kernel::EdgeId> holeCorners(const Kernel::Body &body, Kernel::EdgeId seed) {
    using namespace Kernel;
    const auto first = endLoops(body, seed, body.edgeStart(seed));
    const auto last = endLoops(body, seed, body.edgeEnd(seed));
    if (first.size() != 1 || last.size() != 1 || first == last) return {};
    const LoopId entry(*first.begin()), exit(*last.begin());
    if (!innerRim(body, entry) || !innerRim(body, exit)) return {};

    std::vector<EdgeId> corners;
    for (auto use : body.loopFins(entry)) {
        const auto side = body.otherFin(use);
        if (!side.valid()) continue;
        const auto candidate = body.fin(body.fin(side).next).edge;
        if (candidate == seed || body.isLaminar(candidate)) continue;
        const auto at = body.fin(use).vertex;
        const auto other = body.edgeStart(candidate) == at ? body.edgeEnd(candidate) : body.edgeStart(candidate);
        if (endLoops(body, candidate, at) == first && endLoops(body, candidate, other) == last)
            corners.push_back(candidate);
    }
    return corners;
}

struct ParallelGroup {
    std::vector<Kernel::EdgeId> local, all;
};

ParallelGroup parallelEdges(const Kernel::Body &body, Kernel::EdgeId seed) {
    using namespace Kernel;
    ParallelGroup result;
    const auto vector = [&](EdgeId id) {
        return body.vertex(body.edgeEnd(id)).point - body.vertex(body.edgeStart(id)).point;
    };
    const auto delta = vector(seed);
    const double length = norm(delta);
    if (length <= linearResolution()) return result;
    // Anche una retta importata come NURBS può essere uno spigolo di parete.
    const auto straight = [&](EdgeId id) {
        const auto &edge = body.edge(id);
        return edge.curve->type() == CurveType::Line
            || std::abs(arcLength(*edge.curve, edge.range) - length) <= linearResolution();
    };
    if (!straight(seed)) return result;
    const auto first = endLoops(body,seed,body.edgeStart(seed));
    const auto last = endLoops(body,seed,body.edgeEnd(seed));
    const auto shares = [](const auto &a, const auto &b) {
        return std::any_of(a.begin(), a.end(), [&](int loop) { return b.count(loop); });
    };
    for (auto id : body.edges()) {
        if (id == seed || body.isLaminar(id)) continue;
        const auto &e = body.edge(id);
        if (!e.curve || body.finFace(e.forward) == body.finFace(e.backward)) continue;
        const auto d = vector(id);
        const bool reversed = dot(delta,d) < 0;
        if (norm(delta - (reversed ? -d : d)) > linearResolution() || !straight(id)) continue;
        result.all.push_back(id);
        const auto a = reversed ? body.edgeEnd(id) : body.edgeStart(id);
        const auto b = reversed ? body.edgeStart(id) : body.edgeEnd(id);
        if (shares(first,endLoops(body,id,a)) && shares(last,endLoops(body,id,b)))
            result.local.push_back(id);
    }
    return result;
}
} // namespace

QVector<FilletEdgeSuggestion> filletEdgeSuggestions(const ForgeBody &body,
    const QVector<EdgePoint> &refs, int row, QString *error) {
    using namespace Kernel;
    if (error) error->clear();
    QVector<FilletEdgeSuggestion> choices;
    if (!body || refs.isEmpty()) return choices;
    if (row < 0 || row >= refs.size()) row = int(refs.size()) - 1;
    try {
        std::set<int> selected;
        std::vector<FaceId> faces;
        EdgeId seed;
        for (int i = 0; i < refs.size(); ++i) {
            const auto &ref = refs.at(i);
            if (ref.role == kEdgePointFaceBoundary) {
                const auto face = resolveFaceReference(*body, ref, 1e-4);
                if (!face.valid()) throw std::domain_error("Faccia non disponibile.");
                faces.push_back(face);
                for (auto loop : body->face(face).loops)
                    for (auto fin : body->loopFins(loop)) selected.insert(body->fin(fin).edge.index);
            } else {
                const auto id = resolveEdgeReference(*body, ref, 1e-4);
                if (!id.valid()) throw std::domain_error("Bordo non disponibile.");
                selected.insert(id.index);
                if (i == row) seed = id;
            }
        }
        // Il medesimo bordo può comparire in più gruppi. Verifica una volta
        // sola la continuità fra le due facce, distinta dalla tangenza fra curve.
        std::map<int, bool> eligibleEdges;
        const auto eligible = [&](EdgeId id) {
            const auto cached = eligibleEdges.find(id.index);
            if (cached != eligibleEdges.end()) return cached->second;
            const auto &e = body->edge(id);
            const bool ok = e.curve && !body->isLaminar(id) && !smoothBlendEdge(*body, id);
            eligibleEdges.emplace(id.index, ok);
            return ok;
        };
        const auto offer = [&](const QString &name, const QString &caption, const std::vector<EdgeId> &ids, bool replaceFaces = false) {
            FilletEdgeSuggestion choice;
            choice.label = name;
            choice.caption = caption;
            std::set<int> used;
            if (replaceFaces) {
                for (const auto &ref : refs) if (ref.role == kEdgePointEdge) {
                    choice.selection.append(ref);
                    used.insert(resolveEdgeReference(*body, ref, 1e-4).index);
                }
            } else {
                choice.selection = refs;
                used = selected;
            }
            for (auto id : ids) {
                if (!eligible(id) || !used.insert(id.index).second) continue;
                const auto &e = body->edge(id);
                const auto ref = edgeReference(*body, id, e.curve->point(.5 * (e.range.lo + e.range.hi)));
                choice.preview.append(ref);
                choice.selection.append(ref);
            }
            if (!choice.preview.isEmpty()) {
                const auto count = (replaceFaces ? QStringLiteral("  (%1)") : QStringLiteral("  (+%1)"))
                    .arg(choice.preview.size());
                choice.label += count;
                choice.caption += count;
                choices.append(std::move(choice));
            }
        };
        const auto common = [&](FaceId a, FaceId b, bool replace) {
            std::vector<EdgeId> shared;
            for (auto loop : body->face(a).loops)
                for (auto fin : body->loopFins(loop)) {
                    const auto other = body->otherFin(fin);
                    if (other.valid() && body->finFace(other) == b) shared.push_back(body->fin(fin).edge);
                }
            offer((replace ? QStringLiteral("Solo bordi comuni F%1 e F%2")
                           : QStringLiteral("Bordi comuni F%1 e F%2")).arg(a.index).arg(b.index),
                  replace ? QStringLiteral("Solo bordi comuni") : QStringLiteral("Bordi comuni"), shared, replace);
        };
        if (faces.size() == 2) common(faces[0], faces[1], true);
        if (!seed.valid()) {
            if (error && choices.isEmpty()) *error = faces.size() == 2
                ? QStringLiteral("Le due facce non hanno bordi comuni.")
                : QStringLiteral("Scegli un bordo o due facce adiacenti.");
            return choices;
        }
        if (!eligible(seed)) {
            if (error) *error = QStringLiteral("Scegli uno spigolo tra due facce non tangenti.");
            return choices;
        }
        offer(QStringLiteral("Catena tangente"), QStringLiteral("Tangenti"), blendTangentChain(*body, seed));
        {
            // Su una lamiera piana il gruppo del foro può coincidere con
            // quello dei paralleli. Confronta le sole aggiunte effettive.
            std::set<std::set<int>> shown;
            const auto corners = [&](const QString &label, const QString &caption, const std::vector<EdgeId> &ids) {
                std::set<int> additions;
                for (auto id : ids)
                    if (!selected.count(id.index) && eligible(id)) additions.insert(id.index);
                if (!additions.empty() && shown.insert(std::move(additions)).second)
                    offer(label, caption, ids);
            };
            corners(QStringLiteral("Spigoli tra i due contorni dello stesso foro"),
                    QStringLiteral("Spigoli del foro"), holeCorners(*body, seed));
            const auto parallel = parallelEdges(*body, seed);
            corners(QStringLiteral("Paralleli di pari lunghezza fra gli stessi contorni"),
                    QStringLiteral("Paralleli sul profilo"), parallel.local);
            corners(QStringLiteral("Paralleli di pari lunghezza sul corpo"),
                    QStringLiteral("Paralleli sul corpo"), parallel.all);
        }
        const auto &edge = body->edge(seed);
        common(body->finFace(edge.forward), body->finFace(edge.backward), false);
        for (auto fin : {edge.forward, edge.backward}) {
            if (!fin.valid()) continue;
            std::vector<EdgeId> ring;
            for (auto use : body->loopFins(body->fin(fin).loop)) ring.push_back(body->fin(use).edge);
            const int face = body->finFace(fin).index;
            offer(QStringLiteral("Contorno della faccia F%1").arg(face), QStringLiteral("Contorno F%1").arg(face), ring);
        }
        if (faces.empty()) {
            const auto cavity = filletCavityContours(body, refs);
            std::vector<EdgeId> ids;
            for (const auto &ref : cavity) ids.emplace_back(ref.subshape);
            offer(QStringLiteral("Contorno dell’incavo"), QStringLiteral("Incavo"), ids);
        }
        const auto start = body->edgeStart(seed), end = body->edgeEnd(seed);
        if (start != end) {
            std::vector<EdgeId> first, last;
            for (auto id : body->edges()) {
                const auto a = body->edgeStart(id), b = body->edgeEnd(id);
                if (a == start || b == start) first.push_back(id);
                if (a == end || b == end) last.push_back(id);
            }
            offer(QStringLiteral("Bordi del vertice V%1").arg(start.index), QStringLiteral("Vertice V%1").arg(start.index), first);
            offer(QStringLiteral("Bordi del vertice V%1").arg(end.index), QStringLiteral("Vertice V%1").arg(end.index), last);
        }
    } catch (const std::exception &e) {
        if (error) *error = QString::fromUtf8(e.what());
        return {};
    }
    return choices;
}

QVector<FilletPathGeometry>
filletPathGeometry(const ForgeBody &body, const QVector<EdgePoint> &references,
                   QString *error) {
  QVector<FilletPathGeometry> result;
  if (error)
    error->clear();
  if (!body)
    return result;
  try {
    std::vector<Kernel::EdgeId> selected;
    std::map<int, int> indices;
    for (int i = 0; i < references.size(); ++i) {
      if (references[i].role != kEdgePointEdge)
        throw std::domain_error(
            "Nel modo Variabile seleziona singoli bordi nella vista.");
      const auto edge = resolveEdgeReference(*body, references[i], 1e-4);
      if (!edge.valid())
        throw std::domain_error(
            "Uno dei bordi non e piu disponibile: selezionalo di nuovo.");
      selected.push_back(edge);
      indices.emplace(edge.index, i);
    }
    for (auto &path : Kernel::blendPaths(*body, selected)) {
      FilletPathGeometry geometry;
      for (const auto &piece : path.edges)
        geometry.edges.append(indices.at(piece.edge.index));
      geometry.path = std::move(path);
      result.append(std::move(geometry));
    }
  } catch (const std::exception &e) {
    if (error)
      *error = QString::fromUtf8(e.what());
    result.clear();
  }
  return result;
}
QVector<FilletRadiusHandle> filletStations(const ForgeBody &body,
                                           const FilletPathGeometry &geometry,
                                           const FilletPathSpec &parameters,
                                           int pathIndex) {
  QVector<FilletRadiusHandle> handles;
  if (!body || parameters.radii.size() < 2)
    return handles;
  const auto display = [](const Kernel::Vec3 &v) {
    return QVector3D(v.x(), v.y(), v.z());
  };
  for (int i = 0; i < parameters.radii.size(); ++i) {
    if (geometry.path.closed && i + 1 == parameters.radii.size())
      continue;
    const double fraction = double(i) / (parameters.radii.size() - 1);
    const auto station = Kernel::blendPathPoint(
        *body, geometry.path, parameters.reverse ? 1.0 - fraction : fraction);
    const auto &edge = body->edge(station.edge);
    Kernel::Vec3 direction;
    for (auto fin : {edge.forward, edge.backward}) {
      const auto &face = body->face(body->finFace(fin));
      const auto &use = body->fin(fin);
      Kernel::Vec2 uv;
      if (use.pcurve)
        uv = use.pcurve->point(station.parameter);
      if (!use.pcurve || Kernel::distance(face.surface->point(uv.x(), uv.y()),
                                          station.point) > 1e-6) {
        const auto projected =
            Kernel::projectPoint(*face.surface, station.point);
        uv = {projected.u, projected.v};
      }
      direction += (face.sense ? -1.0 : 1.0) *
                   Kernel::normalAt(*face.surface, uv.x(), uv.y());
    }
    direction -= Kernel::dot(direction, station.tangent) * station.tangent;
    if (Kernel::norm(direction) < 1e-10)
      direction = Kernel::cross(station.tangent, Kernel::Vec3(0, 0, 1));
    if (Kernel::norm(direction) < 1e-10)
      direction = Kernel::cross(station.tangent, Kernel::Vec3(0, 1, 0));
    handles.append({display(station.point),
                    display(Kernel::normalized(direction)), parameters.radii[i],
                    pathIndex, i});
  }
  return handles;
}
} // namespace ForgeCad

#include "cad_topology_ref.h"
#include "cad_geometry_refs.h"

#include <algorithm>
#include <exception>
#include <limits>
#include <map>
#include <unordered_set>
#include <QThreadStorage>
#include <utility>

#include "cad_element_names.h"
#include "fk_classify.h"
#include "fk_curve_algo.h"
#include "fk_precision.h"
#include "fk_surface_algo.h"

namespace ForgeCad {
namespace {

using namespace Kernel;

struct RecordedResolution {
    const Body *body = nullptr;  // usato soltanto per associare l'operando a fine calcolo
    TopologyReferenceResolution resolution;
};
using ResolutionFrame = QVector<RecordedResolution>;
QThreadStorage<std::vector<ResolutionFrame>> resolutionFrames;

void recordResolution(const Body &body, int kind, const EdgePoint &reference,
                      TopologyReferenceResolution info, TopologyReferenceResolution *output) {
    info.kind = kind;
    info.reference = reference;
    if (output) *output = info;
    else if (!info.warning.isEmpty()) addReferenceWarning(info.warning);
    auto &frames = resolutionFrames.localData();
    if (!frames.empty()) frames.back().append({&body, info});
}

int edgeContext(const Body &body, EdgeId id) {
    const Edge &edge = body.edge(id);
    int a = -1, b = -1;
    if (edge.forward.valid()) a = int(body.face(body.finFace(edge.forward)).surface->type());
    if (edge.backward.valid()) b = int(body.face(body.finFace(edge.backward)).surface->type());
    if (a > b) std::swap(a, b);
    return (a + 1) | ((b + 1) << 8);
}

int faceContext(const Body &body, FaceId id) {
    const Face &face = body.face(id);
    int edges = 0;
    for (LoopId loop : face.loops) edges += int(body.loopFins(loop).size());
    return std::min(int(face.loops.size()), 0x7fff) | (std::min(edges, 0xffff) << 15);
}

int vertexContext(const Body &body, VertexId id) {
    int valence = 0;
    for (EdgeId edge : body.edges()) {
        const Edge &e = body.edge(edge);
        for (FinId fin : {e.forward, e.backward})
            if (fin.valid() && body.fin(fin).vertex == id) { ++valence; break; }
    }
    return valence;
}

// Dove sta il punto di riferimento rispetto a un candidato: sull'entita'
// (lo spigolo nel suo tratto, la faccia dentro i suoi bordi), solo sul suo
// supporto (la curva o la superficie oltre i bordi attuali) o altrove.
enum class Placement { On = 0, OnCarrier = 1, Elsewhere = 2 };

// Grammatica dei nomi abbreviati da compact() in fk_history.cpp.
bool isCompactName(const QString &name) {
    if (name.size() < 20 || name.size() > 39 || (name.front() != u'f' && name.front() != u'i')) return false;
    const auto separator = name.size() - 18;
    if (name.at(separator) != u':' || name.at(separator + 1) != u'H') return false;
    const auto digit = [](QChar c) { return c >= u'0' && c <= u'9'; };
    for (qsizetype i = 1; i < separator; ++i)
        if (!digit(name.at(i))) return false;
    for (qsizetype i = separator + 2; i < name.size(); ++i) {
        const auto c = name.at(i);
        if (!digit(c) && (c < u'a' || c > u'f')) return false;
    }
    return true;
}

// Riferimento persistente (ID, tipo, contesto) o solo punto (documenti fino
// al 19).
//  - Stesso stato (`ReferenceState::Same`: la feature su cui il riferimento e'
//    stato preso, anche rigenerata con altri parametri): l'ID con tipo e
//    contesto uguali vale piu' del punto, che dopo una modifica parametrica
//    puo' essere rimasto dove l'entita' non e' piu'; altrimenti la piu' vicina
//    con tipo e contesto uguali.
//  - Stato diverso o non noto (la feature spostata nella storia prima di
//    quelle che hanno creato i suoi bordi, documenti senza lo stato): lo
//    stesso indice puo' essere un'altra entita'. Vale l'ID se contiene il
//    punto; poi, tra le entita' dello stesso tipo, quella che contiene il
//    punto (il contesto topologico solo come preferenza); se nessuna lo
//    contiene, l'ID con tipo e contesto uguali (la geometria si e' spostata),
//    salvo che l'ID sia oltre `legacyTolerance` e un'altra entita' entro;
//    poi quella sul cui supporto sta il punto (una faccia rimpicciolita, uno
//    spigolo accorciato); infine la piu' vicina entro `legacyTolerance`.
template <class Id, class Range, class TypeMatches, class ContextMatches, class Locate, class Metric>
Id resolve(const Body &body, EntityKind kind, const EdgePoint &reference, const Range &range,
           TypeMatches typeMatches, ContextMatches contextMatches, Locate locate, Metric metric,
           double legacyTolerance, ReferenceState state, const std::vector<Id> &named, TopologyReferenceResolution &info,
           bool followEndpoint = false, bool split = false) {
    const auto finish = [&](Id id, TopologyResolutionMethod method, int candidates = 1, const QString &warning = QString()) {
        if (method == TopologyResolutionMethod::Geometry && candidates > 1) method = TopologyResolutionMethod::Ambiguous;
        const bool knownCandidates = id.valid() || method == TopologyResolutionMethod::Ambiguous;
        info.method = knownCandidates ? method : TopologyResolutionMethod::Missing;
        info.resolvedSubshape = id.index;
        info.candidates = knownCandidates ? candidates : 0;
        info.warning = warning;
        if (method == TopologyResolutionMethod::Ambiguous && warning.isEmpty())
            info.warning = QStringLiteral("Riferimento ambiguo per geometria: %1 entita' ugualmente vicine al punto salvato.").arg(candidates);
        if (!id.valid() && info.warning.isEmpty()) info.warning = QStringLiteral("Riferimento non risolto: nessuna entita' compatibile.");
        else if (method == TopologyResolutionMethod::Geometry)
            info.warning = reference.name.isEmpty()
                ? QStringLiteral("Riferimento risolto per geometria: nome topologico assente.")
                : QStringLiteral("Riferimento risolto per geometria: nome \"%1\" non ritrovato.").arg(reference.name);
        else if (method == TopologyResolutionMethod::Identity && !reference.name.isEmpty())
            info.warning = QStringLiteral("Nome \"%1\" non ritrovato: riferimento risolto per ID.").arg(reference.name);
        return id;
    };
    if (split) {
        // Anche un unico discendente può non contenere il punto salvato.
        // Sul taglio stesso due discendenti sono entrambi validi: non
        // sceglierne uno per indice, contesto o minima distanza.
        Id match;
        int count = 0;
        for (auto id : named) {
            try {
                if (typeMatches(id) && locate(id) == Placement::On) {
                    match = id;
                    ++count;
                }
            } catch (const std::exception &) {
                return finish({}, TopologyResolutionMethod::Missing, 0,
                              QStringLiteral("Impossibile verificare il tratto di profilo dopo il taglio."));
            }
        }
        if (count == 1) return finish(match, TopologyResolutionMethod::Name, int(named.size()));
        return count == 0
            ? finish({}, TopologyResolutionMethod::Missing, 0, QStringLiteral("Il tratto di profilo selezionato è stato rimosso."))
            : finish({}, TopologyResolutionMethod::Ambiguous, count, QStringLiteral("Il riferimento cade sulla divisione del profilo."));
    }
    const bool persistent = reference.subshape >= 0 && reference.geometry >= 0 && reference.context != -1;
    const Id exact(reference.subshape);
    const bool compact = isCompactName(reference.name);
    // Nome topologico (genealogia): vale piu' dell'indice e del punto in ogni
    // stato, perche' non dipende dall'ordine delle entita'. Piu' entita' con
    // lo stesso nome (una faccia divisa): decide il punto, e se non basta il
    // riferimento e' ambiguo e lo si segnala.
    if (!named.empty()) {
        std::vector<Id> candidates;
        for (Id id : named) {
            try {
                if (typeMatches(id)) candidates.push_back(id);
            } catch (const std::exception &) {
            }
        }
        if (candidates.size() == 1) return finish(candidates.front(), TopologyResolutionMethod::Name);
        if (candidates.size() > 1) {
            Id best;
            int bestTier = 3, onCount = 0, carriers = 0;
            bool complete = true;
            double closest = std::numeric_limits<double>::max();
            for (Id id : candidates) {
                try {
                    const int tier = int(locate(id));
                    const double d = metric(id);
                    if (tier == int(Placement::On)) ++onCount;
                    if (tier == int(Placement::OnCarrier)) ++carriers;
                    if (tier < bestTier || (tier == bestTier && d < closest)) best = id, bestTier = tier, closest = d;
                } catch (const std::exception &) {
                    complete = false;
                }
            }
            // Il punto salvato identifica il bordo, mentre l'attacco del
            // ponte è sul limite mobile. Escludere copie e tratti omonimi
            // sullo stesso supporto, anche se uno risulta più vicino.
            if (followEndpoint && persistent && state == ReferenceState::Same && !compact && complete
                && onCount == 0 && carriers == 1 && best.valid() && contextMatches(best))
                return finish(best, TopologyResolutionMethod::Name, int(candidates.size()));
            if (compact && onCount != 1)
                return finish({}, TopologyResolutionMethod::Ambiguous, int(candidates.size()),
                    QStringLiteral("Alias topologico compatto ambiguo: %1 entità per «%2».")
                        .arg(candidates.size()).arg(reference.name));
            if (best.valid()) {
                const QString warning = onCount != 1
                    ? QStringLiteral("Riferimento ambiguo \"%1\": %2 entita' con lo stesso nome, scelta la piu' vicina al punto salvato.")
                        .arg(reference.name).arg(candidates.size()) : QString();
                return finish(best, onCount == 1 ? TopologyResolutionMethod::Name : TopologyResolutionMethod::Ambiguous,
                              int(candidates.size()), warning);
            }
        }
    }
    if (compact) {
        // Il valore del digest non descrive gli operandi. La ricostruzione
        // storica vale soltanto sul B-rep della cache, con il rimando originale.
        if (named.empty() && state == ReferenceState::Same && persistent && body.contains(exact)) {
            try {
                const auto legacy = cachedLegacyElementNames(body);
                if (legacy && legacy->find(kind, reference.name.toStdString()) == std::vector<int>{exact.index}
                    && typeMatches(exact) && contextMatches(exact) && locate(exact) == Placement::On)
                    return finish(exact, TopologyResolutionMethod::Name);
            } catch (const std::exception &) {
            }
        }
        return finish({}, TopologyResolutionMethod::Missing, 0,
            QStringLiteral("Alias topologico compatto «%1» non verificato.").arg(reference.name));
    }
    bool exactMatches = false;
    if (persistent) {
        try {
            exactMatches = typeMatches(exact) && contextMatches(exact);
            if (exactMatches && (state == ReferenceState::Same || locate(exact) == Placement::On)) return finish(exact, TopologyResolutionMethod::Identity);
        } catch (const std::exception &) {
            exactMatches = false;
        }
    }
    if (!persistent || state == ReferenceState::Same) {
        Id best;
        double closest = persistent ? std::numeric_limits<double>::max() : legacyTolerance;
        int closestCount = 0;
        for (Id candidate : range) {
            try {
                if (persistent && !(typeMatches(candidate) && contextMatches(candidate))) continue;
                const double d = metric(candidate);
                const bool tied = best.valid() && std::fabs(d - closest) <= 1e-9 * (1.0 + std::fabs(d));
                if (d <= closest) { closestCount = tied ? closestCount + 1 : 1; closest = d; best = candidate; }
                else if (tied) ++closestCount;
            } catch (const std::exception &) {
            }
        }
        return finish(best, TopologyResolutionMethod::Geometry, closestCount);
    }
    Id best;
    int bestTier = 3;
    bool bestContext = false;
    int closestCount = 0;
    double closest = std::numeric_limits<double>::max();
    for (Id candidate : range) {
        try {
            if (!typeMatches(candidate)) continue;
            const int tier = int(locate(candidate));
            const bool context = contextMatches(candidate);
            const double d = metric(candidate);
            const bool better = tier < bestTier || (tier == bestTier && context && !bestContext)
                             || (tier == bestTier && context == bestContext && d < closest);
            const bool tied = best.valid() && tier == bestTier && context == bestContext
                && std::fabs(d - closest) <= 1e-9 * (1.0 + std::fabs(d));
            if (better) { closestCount = tied ? closestCount + 1 : 1; best = candidate; bestTier = tier; bestContext = context; closest = d; }
            else if (tied) ++closestCount;
        } catch (const std::exception &) {
        }
    }
    if (bestTier == int(Placement::On)) return finish(best, TopologyResolutionMethod::Geometry, closestCount);
    if (exactMatches) {
        // L'ID senza il punto vale solo se nessun'altra entita' sta entro la
        // tolleranza mentre la sua e' lontana: rigenerando la storia con una
        // topologia diversa a monte (sei facce diventate due) lo stesso
        // indice e' un altro spigolo, e quello giusto passa a 1e-4 dal punto.
        try {
            if (best != exact && closest <= legacyTolerance && !(metric(exact) <= legacyTolerance)) return finish(best, TopologyResolutionMethod::Geometry, closestCount);
        } catch (const std::exception &) {
        }
        return finish(exact, TopologyResolutionMethod::Identity);
    }
    if (bestTier == int(Placement::Elsewhere) && !(closest <= legacyTolerance)) return finish(Id(), TopologyResolutionMethod::Missing, 0);
    return finish(best, TopologyResolutionMethod::Geometry, closestCount);
}

// Distanza alla quale il punto conta come sull'entita': i punti presi dalla
// vista vengono dalle polilinee in float (circa 1e-7 relativo), quelli delle
// entita' tolleranti possono stare fuori della loro tolleranza.
double placementTolerance(const Vec3 &point, double entityTolerance) {
    return 1e-5 * (1.0 + norm(point)) + 10.0 * entityTolerance;
}

// Estrae i nomi di fianco anche dai riferimenti E(...) e V(...).
std::vector<std::string> profileSides(const std::string &name) {
    std::vector<std::string> sides;
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    for (auto side = name.find(":side."); side != std::string::npos; side = name.find(":side.", side + 6)) {
        auto first = side;
        while (first && digit(name[first - 1])) --first;
        if (first == side || !first || name[first - 1] != 'f') continue;
        --first;
        if (first && name[first - 1] != '(' && name[first - 1] != '|' && name[first - 1] != ',') continue;
        auto last = side + 6;
        if (last == name.size() || (name[last] != 'L' && name[last] != 'C')) continue;
        const bool curve = name[last++] == 'C';
        const auto indexStart = last;
        while (last < name.size() && digit(name[last])) ++last;
        if (last == indexStart) continue;
        if (curve) {
            if (last == name.size() || name[last++] != '.') continue;
            const auto pieceStart = last;
            while (last < name.size() && digit(name[last])) ++last;
            if (last == pieceStart) continue;
        }
        if (last < name.size() && name[last] == '@') {
            const auto generation = ++last;
            while (last < name.size() && digit(name[last])) ++last;
            if (last == generation) continue;
        }
        if (last < name.size() && name[last] != ')' && name[last] != '|' && name[last] != ',') continue;
        sides.push_back(name.substr(first,last - first));
    }
    std::sort(sides.begin(), sides.end());
    sides.erase(std::unique(sides.begin(), sides.end()), sides.end());
    return sides;
}

// Dopo un taglio si possono risolvere anche le chiavi composte di bordi
// e vertici. Ricostruire il nome storico con le sole discendenze dichiarate.
// L'ordine lessicografico in E e V può essere cambiato con gli ID dei figli.
static std::string historicalName(std::string name, const std::map<std::string, std::string> &parents) {
    for (const auto &side : profileSides(name)) {
        const auto old = parents.find(side);
        if (old == parents.end()) continue;
        for (auto pos = name.find(side); pos != std::string::npos; pos = name.find(side, pos)) {
            const auto end = pos + side.size();
            if ((!pos || name[pos-1] == '(' || name[pos-1] == '|' || name[pos-1] == ',') &&
                (end == name.size() || name[end] == ')' || name[end] == '|' || name[end] == ',')) {
                name.replace(pos, side.size(), old->second);
                pos += old->second.size();
            } else pos = end;
        }
    }
    const auto order = [&](std::size_t start, bool vertex) {
        std::vector<std::string> parts;
        int depth = 0;
        for (std::size_t i = start + 2, from = i; i < name.size(); ++i) {
            if (depth == 0 && (name[i] == '|' || name[i] == ')')) {
                parts.push_back(name.substr(from, i - from));
                from = i + 1;
                if (name[i] == ')') {
                    std::sort(parts.begin(), parts.end());
                    if (vertex) parts.erase(std::unique(parts.begin(), parts.end()), parts.end());
                    std::string body = parts.front();
                    for (std::size_t k = 1; k < parts.size(); ++k) body += "|" + parts[k];
                    name.replace(start + 2, i - start - 2, body);
                    break;
                }
            } else if (name[i] == '(') ++depth;
            else if (name[i] == ')') --depth;
        }
    };
    for (auto e = name.find("E("); e != std::string::npos; e = name.find("E(", e + 2)) order(e, false);
    if (name.compare(0, 2, "V(") == 0) order(0, true);
    return name;
}

// In assenza del nome esatto, cercare il ruolo del padre fra le
// dichiarazioni dei fianchi. Un nome composito deve coincidere interamente.
template <class Id>
std::vector<Id> namedEntities(const Body &body, EntityKind kind, const EdgePoint &reference, bool &split) {
    std::vector<Id> result;
    if (reference.name.isEmpty()) return result;
    const auto names = elementNamesOf(body);
    if (!names) return result;
    const auto key = reference.name.toStdString();
    for (int index : names->find(kind, key))
        if (body.contains(Id(index))) result.push_back(Id(index));
    if (!result.empty()) return result;
    const auto sides = profileSides(key);
    if (sides.empty()) return result;
    std::map<std::string, std::string> parents;
    for (const auto &aliases : names->faces) for (const auto &alias : aliases) {
        const auto splitAt = alias.find(":split.");
        if (splitAt == std::string::npos) continue;
        const auto sep = alias.find('=', splitAt + 7);
        if (sep == std::string::npos) continue;
        const auto prefix = alias.substr(0, splitAt) + ":side.";
        const auto parent = prefix + alias.substr(splitAt + 7, sep - splitAt - 7);
        if (std::binary_search(sides.begin(), sides.end(), parent))
            parents.emplace(prefix + alias.substr(sep + 1), parent);
    }
    if (parents.empty()) return result;
    split = true;
    const auto &table = names->table(kind);
    for (std::size_t i = 0; i < table.size(); ++i)
        if (body.contains(Id(int(i))) && std::any_of(table[i].begin(), table[i].end(),
                [&](const auto &name) { return historicalName(name, parents) == key; }))
            result.push_back(Id(int(i)));
    return result;
}

bool reportMissingProfileSide(const Body &body, int kind, const EdgePoint &reference, TopologyReferenceResolution *resolution) {
    auto sides = profileSides(reference.name.toStdString());
    if (sides.empty()) return false;
    const bool namedRole = reference.name.startsWith(QStringLiteral("BRepEdge("))
        || reference.name.startsWith(QStringLiteral("BRepVertex("));
    const auto current = elementNamesOf(body);
    if (!current && !namedRole) return false;
    if (!namedRole) {
        sides.erase(std::remove_if(sides.begin(), sides.end(), [&](const std::string &name) {
            return !current->find(EntityKind::Face,name).empty();
        }), sides.end());
    }
    if (sides.empty()) return false;
    std::vector<std::string> owners;
    for (const auto &name : sides) owners.push_back(name.substr(0,name.find(':') + 1));
    const auto containsOwner = [&](const ElementNames &names) {
        for (const auto &aliases : names.faces)
            for (const auto &alias : aliases)
                for (const auto &owner : owners)
                    if (alias.compare(0,owner.size(),owner) == 0
                        && (alias.compare(owner.size(),5,"side.") == 0 || alias.compare(owner.size(),4,"cap.") == 0))
                        return true;
        return false;
    };
    bool retired = namedRole || containsOwner(*current);
    // Una booleana può consumare tutte le facce di un operando. I suoi
    // antenati registrati attestano ancora la provenienza del riferimento.
    auto pending = retired ? QVector<GenealogyOperand>{} : genealogyOperandsOf(body);
    std::unordered_set<const Body *> visited{&body};
    while (!pending.isEmpty() && !retired) {
        const auto operand = pending.takeLast().body.lock();
        if (!operand || !visited.insert(operand.get()).second) continue;
        if (const auto names = elementNamesOf(*operand); names && containsOwner(*names)) retired = true;
        else pending += genealogyOperandsOf(*operand);
    }
    if (!retired) return false;
    TopologyReferenceResolution info;
    info.warning = (namedRole ? QStringLiteral("Il ruolo topologico \"%1\" non è più disponibile.")
                              : QStringLiteral("Il fianco di origine del riferimento \"%1\" non esiste più.")).arg(reference.name);
    recordResolution(body, kind, reference, info, resolution);
    return true;
}

void nameReference(const Body &body, EntityKind kind, int index, EdgePoint &reference) {
    reference.name = elementName(body, kind, index);
}

}

EdgePoint edgeReference(const Body &body, EdgeId edge, const Vec3 &point) {
    const Edge &e = body.edge(edge);
    EdgePoint reference{point.x(), point.y(), point.z(), edge.index, int(e.curve->type()), edgeContext(body, edge)};
    nameReference(body, EntityKind::Edge, edge.index, reference);
    return reference;
}

EdgePoint faceReference(const Body &body, FaceId face, const Vec3 &point) {
    EdgePoint reference{point.x(), point.y(), point.z(), face.index, int(body.face(face).surface->type()), faceContext(body, face)};
    nameReference(body, EntityKind::Face, face.index, reference);
    return reference;
}

EdgePoint vertexReference(const Body &body, VertexId vertex) {
    const Vec3 &point = body.vertex(vertex).point;
    EdgePoint reference{point.x(), point.y(), point.z(), vertex.index, 0, vertexContext(body, vertex)};
    nameReference(body, EntityKind::Vertex, vertex.index, reference);
    return reference;
}

QVector<EdgePoint> vertexReferences(const Body &body) {
    std::map<int, int> valences;
    for (EdgeId edge : body.edges()) {
        const Edge &e = body.edge(edge);
        VertexId first;
        for (FinId fin : {e.forward, e.backward}) {
            if (!fin.valid()) continue;
            const VertexId vertex = body.fin(fin).vertex;
            if (vertex != first) ++valences[vertex.index];
            first = vertex;
        }
    }
    QVector<EdgePoint> result;
    for (VertexId vertex : body.vertices()) {
        const Vec3 &p = body.vertex(vertex).point;
        EdgePoint ref{p.x(), p.y(), p.z(), vertex.index, 0, valences[vertex.index]};
        nameReference(body, EntityKind::Vertex, vertex.index, ref);
        result.append(ref);
    }
    return result;
}

QVector<EdgePoint> freeBoundaryLoop(const Body &body, EdgeId edge) {
    QVector<EdgePoint> result;
    if (!body.contains(edge) || !body.isLaminar(edge)) return result;
    // Edge di bordo per vertice.
    std::vector<std::vector<EdgeId>> around;
    for (EdgeId e : body.edges()) {
        if (!body.isLaminar(e)) continue;
        for (VertexId v : {body.edgeStart(e), body.edgeEnd(e)}) {
            if (std::size_t(v.index) >= around.size()) around.resize(std::size_t(v.index) + 1);
            around[std::size_t(v.index)].push_back(e);
        }
    }
    const auto other = [&](VertexId v, EdgeId from) {
        const std::vector<EdgeId> &list = around[std::size_t(v.index)];
        // Un edge chiuso (stesso vertice ai due estremi) compare due volte.
        if (list.size() != 2 || list[0] == list[1]) return EdgeId();
        return list[0] == from ? list[1] : list[0];
    };
    // Si cammina in avanti dalla fine dell'edge, poi all'indietro dall'inizio.
    std::vector<EdgeId> forward{edge}, backward;
    bool closed = false;
    for (int pass = 0; pass < 2 && !closed; ++pass) {
        EdgeId current = edge;
        VertexId vertex = pass == 0 ? body.edgeEnd(edge) : body.edgeStart(edge);
        while (true) {
            const EdgeId next = other(vertex, current);
            if (!next.valid()) break;
            if (next == edge) {
                closed = true;
                break;
            }
            (pass == 0 ? forward : backward).push_back(next);
            vertex = body.edgeStart(next) == vertex ? body.edgeEnd(next) : body.edgeStart(next);
            current = next;
            if (forward.size() + backward.size() > body.edges().size()) break;  // sicurezza
        }
    }
    std::vector<EdgeId> chain(backward.rbegin(), backward.rend());
    chain.insert(chain.end(), forward.begin(), forward.end());
    for (EdgeId e : chain) {
        const Edge &data = body.edge(e);
        result.append(edgeReference(body, e, data.curve->point(0.5 * (data.range.lo + data.range.hi))));
    }
    return result;
}

EdgeId resolveEdgeReference(const Body &body, const EdgePoint &reference, double legacyTolerance, ReferenceState state,
                            TopologyReferenceResolution *resolution, EdgeAttachment attachment) {
    const Vec3 point(reference.x, reference.y, reference.z);
    bool split = false;
    const std::vector<EdgeId> named = namedEntities<EdgeId>(body, EntityKind::Edge, reference, split);
    if (named.empty() && reportMissingProfileSide(body, 4, reference, resolution)) return {};
    TopologyReferenceResolution info;
    // Prima degli offset analitici lo spigolo interno fra due piani
    // era una B-spline. Solo sulla stessa base, con lo stesso nome, ID
    // e contesto, la retta esatta ne conserva l'identità. Il punto-cache
    // può appartenere a uno spessore precedente.
    if (!split && state==ReferenceState::Same && reference.geometry==int(CurveType::BSpline) &&
        !isCompactName(reference.name) && !named.empty() &&
        std::all_of(named.begin(),named.end(),[&](EdgeId id) {
            return body.edge(id).curve->type()==CurveType::Line;
        })) {
        const EdgeId exact(reference.subshape);
        if (std::find(named.begin(),named.end(),exact)!=named.end() && edgeContext(body,exact)==reference.context) {
            const auto &e=body.edge(exact);
            if (e.forward.valid() && e.backward.valid()) {
                const auto &a=*body.face(body.finFace(e.forward)).surface;
                const auto &b=*body.face(body.finFace(e.backward)).surface;
                if (a.type()==SurfaceType::Plane && b.type()==SurfaceType::Plane &&
                    norm(cross(a.normal(0,0),b.normal(0,0)))>angularResolution()) {
                    info.method=TopologyResolutionMethod::Name;
                    info.candidates=1;
                    info.resolvedSubshape=exact.index;
                    recordResolution(body,4,reference,info,resolution);
                    return exact;
                }
            }
        }
        info.method=TopologyResolutionMethod::Missing;
        info.warning=QStringLiteral("Riferimento alla retta fra i piani non confermato.");
        recordResolution(body,4,reference,info,resolution);
        return {};
    }
    const EdgeId result = resolve<EdgeId>(body, EntityKind::Edge, reference, body.edges(), [&](EdgeId edge) {
        return int(body.edge(edge).curve->type()) == reference.geometry;
    }, [&](EdgeId edge) {
        return edgeContext(body, edge) == reference.context;
    }, [&](EdgeId edge) {
        const Edge &e = body.edge(edge);
        const double tolerance = split ? std::max(linearResolution(), e.tolerance) : placementTolerance(point, e.tolerance);
        if (projectPoint(*e.curve, point, e.range).distance <= tolerance) return Placement::On;
        try {
            if (projectPoint(*e.curve, point).distance <= tolerance) return Placement::OnCarrier;
        } catch (const std::exception &) {
        }
        return Placement::Elsewhere;
    }, [&](EdgeId edge) {
        const Edge &e = body.edge(edge);
        return projectPoint(*e.curve, point, e.range).distance;
    }, legacyTolerance, state, named, info, attachment == EdgeAttachment::Endpoint, split);
    recordResolution(body, 4, reference, info, resolution);
    return result;
}

FaceId resolveFaceReference(const Body &body, const EdgePoint &reference, double legacyTolerance, ReferenceState state, TopologyReferenceResolution *resolution) {
    const Vec3 point(reference.x, reference.y, reference.z);
    bool split = false;
    const std::vector<FaceId> named = namedEntities<FaceId>(body, EntityKind::Face, reference, split);
    if (named.empty() && reportMissingProfileSide(body, 5, reference, resolution)) return {};
    // Tolleranza delle facce: quella degli edge dei loro bordi.
    const auto faceTolerance = [&](FaceId face) {
        double tolerance = 0.0;
        for (LoopId loop : body.face(face).loops)
            for (FinId fin : body.loopFins(loop)) tolerance = std::max(tolerance, body.edge(body.fin(fin).edge).tolerance);
        return tolerance;
    };
    TopologyReferenceResolution info;
    const FaceId result = resolve<FaceId>(body, EntityKind::Face, reference, body.faces(), [&](FaceId face) {
        return int(body.face(face).surface->type()) == reference.geometry;
    }, [&](FaceId face) {
        return faceContext(body, face) == reference.context;
    }, [&](FaceId face) {
        const double tolerance = split ? std::max(linearResolution(), faceTolerance(face)) : placementTolerance(point, faceTolerance(face));
        const SurfaceProjection projection = projectPoint(*body.face(face).surface, point);
        if (projection.distance > tolerance) return Placement::Elsewhere;
        return classifyPointOnFace(body, face, projection.point, tolerance) == PointLocation::Outside ? Placement::OnCarrier : Placement::On;
    }, [&](FaceId face) {
        const SurfaceProjection projection = projectPoint(*body.face(face).surface, point);
        const double tolerance = std::max(legacyTolerance, 1e-9);
        if (classifyPointOnFace(body, face, projection.point, tolerance) != PointLocation::Outside) return distance(projection.point, point);
        // Fuori dai bordi: la distanza dal bordo piu' vicino.
        double nearest = std::numeric_limits<double>::max();
        for (LoopId loop : body.face(face).loops)
            for (FinId fin : body.loopFins(loop)) {
                const Edge &e = body.edge(body.fin(fin).edge);
                nearest = std::min(nearest, projectPoint(*e.curve, point, e.range).distance);
            }
        return nearest;
    }, legacyTolerance, state, named, info, false, split);
    recordResolution(body, 5, reference, info, resolution);
    return result;
}

std::vector<EdgeId> faceBoundaryEdges(const Body &body, FaceId face) {
    std::vector<EdgeId> edges;
    for (LoopId loop : body.face(face).loops)
        for (FinId fin : body.loopFins(loop)) {
            const EdgeId edge = body.fin(fin).edge;
            if (std::find(edges.begin(), edges.end(), edge) == edges.end()) edges.push_back(edge);
        }
    return edges;
}

bool resolveBlendEdges(const Body &body, const QVector<EdgePoint> &references, double legacyTolerance, std::vector<EdgeId> &edges, ReferenceState state) {
    edges.clear();
    const auto add = [&](EdgeId edge) {
        if (std::find(edges.begin(), edges.end(), edge) == edges.end()) edges.push_back(edge);
    };
    for (const EdgePoint &reference : references) {
        if (reference.role == kEdgePointFaceBoundary) {
            // Il contesto di una faccia (quanti bordi) cambia proprio con le
            // feature che li toccano: la faccia si cerca sempre dalla sua
            // superficie e dal punto, anche sulla stessa base.
            const FaceId face = resolveFaceReference(body, reference, legacyTolerance, ReferenceState::Other);
            if (!face.valid()) return false;
            for (EdgeId edge : faceBoundaryEdges(body, face)) add(edge);
        } else {
            const EdgeId edge = resolveEdgeReference(body, reference, legacyTolerance, state);
            if (!edge.valid()) return false;
            add(edge);
        }
    }
    return true;
}

VertexId resolveVertexReference(const Body &body, const EdgePoint &reference, double legacyTolerance, ReferenceState state, TopologyReferenceResolution *resolution) {
    const Vec3 point(reference.x, reference.y, reference.z);
    bool split = false;
    const std::vector<VertexId> named = namedEntities<VertexId>(body, EntityKind::Vertex, reference, split);
    if (named.empty() && reportMissingProfileSide(body, 3, reference, resolution)) return {};
    TopologyReferenceResolution info;
    const VertexId result = resolve<VertexId>(body, EntityKind::Vertex, reference, body.vertices(), [&](VertexId) { return reference.geometry == 0; },
                             [&](VertexId vertex) { return vertexContext(body, vertex) == reference.context; },
                             [&](VertexId vertex) {
                                 const auto tolerance = body.vertex(vertex).tolerance;
                                 return distance(body.vertex(vertex).point, point) <=
                                         (split ? std::max(linearResolution(), tolerance) : placementTolerance(point, tolerance))
                                     ? Placement::On : Placement::Elsewhere;
                             },
                             [&](VertexId vertex) { return distance(body.vertex(vertex).point, point); }, legacyTolerance, state, named, info, false, split);
    recordResolution(body, 3, reference, info, resolution);
    return result;
}

void beginTopologyResolutionCapture() { resolutionFrames.localData().emplace_back(); }

QVector<TopologyReferenceResolution> endTopologyResolutionCapture(const QVector<ExtrusionObject> &features) {
    auto &frames = resolutionFrames.localData();
    if (frames.empty()) return {};
    const auto records = std::move(frames.back());
    frames.pop_back();
    if (!frames.empty()) frames.back() += records;
    QVector<TopologyReferenceResolution> result;
    for (const auto &record : records) {
        auto info = record.resolution;
        for (int index = 0; index < features.size(); ++index) if (features.at(index).forgeBody.get() == record.body) {
            info.sourceIndex = index;
            info.sourceFeatureId = features.at(index).featureId;
            break;
        }
        const auto same = [&](const TopologyReferenceResolution &old) {
            const auto &a = old.reference;
            const auto &b = info.reference;
            return old.sourceIndex == info.sourceIndex && old.kind == info.kind && old.method == info.method
                && old.resolvedSubshape == info.resolvedSubshape && a.name == b.name && a.subshape == b.subshape
                && a.geometry == b.geometry && a.context == b.context && a.role == b.role
                && a.x == b.x && a.y == b.y && a.z == b.z && old.warning == info.warning;
        };
        if (std::none_of(result.begin(), result.end(), same)) result.append(info);
    }
    return result;
}

QString topologyResolutionText(const TopologyReferenceResolution &info) {
    QString method;
    switch (info.method) {
    case TopologyResolutionMethod::Name: method = QStringLiteral("per nome"); break;
    case TopologyResolutionMethod::Identity: method = QStringLiteral("per ID"); break;
    case TopologyResolutionMethod::Geometry: method = QStringLiteral("per geometria"); break;
    case TopologyResolutionMethod::Ambiguous: method = QStringLiteral("AMBIGUO"); break;
    case TopologyResolutionMethod::Missing: method = QStringLiteral("NON RISOLTO"); break;
    }
    const QChar prefix = info.kind == 5 ? QChar(u'F') : info.kind == 4 ? QChar(u'E') : QChar(u'V');
    QString text = QStringLiteral("%1%2 [%3] -> %1%4: %5; %6 candidati; sorgente #%7, ID %8")
        .arg(prefix).arg(info.reference.subshape).arg(info.reference.name).arg(info.resolvedSubshape)
        .arg(method).arg(info.candidates).arg(info.sourceIndex).arg(info.sourceFeatureId);
    if (info.currentCheck) text += QStringLiteral(" (verifica sullo stato corrente; audit del calcolo non disponibile)");
    if (!info.warning.isEmpty()) text += QStringLiteral("\nAvviso: ") + info.warning;
    return text;
}

namespace {

bool isLegacySheetName(int kind, const QString &name) {
    return (kind == 4 && name.startsWith(QStringLiteral("E(")))
        || (kind == 3 && name.startsWith(QStringLiteral("V(")));
}

bool matchesSheetReference(const Body &body, EntityKind kind, const EdgePoint &ref) {
    const Vec3 point(ref.x, ref.y, ref.z);
    if (!isFinite(point)) return false;
    TopologyReferenceResolution resolution;
    if (kind == EntityKind::Edge) {
        const EdgeId id(ref.subshape);
        if (!body.contains(id)) return false;
        const Edge &edge = body.edge(id);
        if (int(edge.curve->type()) != ref.geometry || edgeContext(body, id) != ref.context
            || !(projectPoint(*edge.curve, point, edge.range).distance <= placementTolerance(point, edge.tolerance))) return false;
        resolveEdgeReference(body, ref, 0., ReferenceState::Same, &resolution);
    } else {
        const VertexId id(ref.subshape);
        if (!body.contains(id) || ref.geometry != 0 || vertexContext(body, id) != ref.context) return false;
        const Vertex &vertex = body.vertex(id);
        if (!(distance(vertex.point, point) <= placementTolerance(point, vertex.tolerance))) return false;
        resolveVertexReference(body, ref, 0., ReferenceState::Same, &resolution);
    }
    return resolution.method == TopologyResolutionMethod::Name && resolution.resolvedSubshape == ref.subshape;
}

std::string sheetRole(const ElementNames &names, EntityKind kind, int index, const std::vector<std::string> &side) {
    const auto &table = names.table(kind);
    if (std::size_t(index) >= table.size()) return {};
    const char *prefix = kind == EntityKind::Edge ? "BRepEdge(" : "BRepVertex(";
    std::string role;
    for (const auto &alias : table[std::size_t(index)]) {
        if (alias.rfind(prefix, 0) != 0 || profileSides(alias) != side) continue;
        if (!role.empty() || names.find(kind, alias) != std::vector<int>{index}) return {};
        role = alias;
    }
    return role;
}

}

void migrateLegacySheetReferences(DocumentState &document) {
    if (!document.pendingSketchChanges.isEmpty()) return;
    PrecisionScope precision(document.calculationAccuracy);
    auto &features = document.extrusions;
    int registeredThrough = -1;
    const auto migrate = [&](int base, quint64 owner, int kind, EdgePoint &ref) {
        if (!isLegacySheetName(kind, ref.name) || ref.subshape < 0 || base < 0 || base >= features.size()) return;
        const auto &source = features.at(base);
        if (!source.cachedGeometry || !source.forgeBody || !source.forgeBody->isSheet() || source.suppressed
            || source.historyRebuildPending || !source.error.isEmpty() || (owner && source.featureId != owner)) return;
        const auto oldName = ref.name.toStdString();
        const auto side = profileSides(oldName);
        if (side.size() != 1) return;
        const auto entityKind = static_cast<EntityKind>(kind - 3);
        const auto hasSavedAlias = [&](const ElementNames &names) {
            const auto indices = names.find(entityKind, oldName);
            return std::find(indices.begin(), indices.end(), ref.subshape) != indices.end();
        };
        try {
            const Body &body = *source.forgeBody;
            auto names = elementNamesOf(body);
            if (!names || !hasSavedAlias(*names)) {
                // Il codec può salvare anche uno snapshot mai caricato nella vista.
                while (registeredThrough < base) {
                    const int index = ++registeredThrough;
                    registerFeatureGenealogy(features.at(index), index, document.sketches, features);
                }
                names = elementNamesOf(body);
            }
            if (!names || !hasSavedAlias(*names) || !matchesSheetReference(body, entityKind, ref)) return;
            const auto role = sheetRole(*names, entityKind, ref.subshape, side);
            if (!role.empty()) ref.name = QString::fromStdString(role);
        } catch (const std::exception &) {
            // Una prova geometrica inconcludente lascia il riferimento storico.
        }
    };
    const auto migrateRef = [&](GeometryRef &ref) {
        if (!isLegacySheetName(ref.kind, ref.point.name)) return;
        int base = ref.index;
        if (ref.featureId && (base < 0 || base >= features.size() || features.at(base).featureId != ref.featureId)) {
            base = -1;
            for (int i = 0; i < features.size(); ++i)
                if (features.at(i).featureId == ref.featureId) { base = i; break; }
        }
        migrate(base, ref.featureId, ref.kind, ref.point);
    };
    for (auto &feature : features) {
        visitGeometryRefs(feature, [&](GeometryRef &ref, GeometryRefFamily, int) { migrateRef(ref); });
        if ((feature.feature == BodyFeature::Blend && feature.blendBaseFeature)
            || feature.feature == BodyFeature::SheetExtend
            || (feature.feature == BodyFeature::SurfaceTools && feature.surfaceTool.mode == 0)) {
            for (auto &ref : feature.blendEdges)
                if (ref.role == kEdgePointEdge) migrate(feature.firstBody, feature.blendBaseFeature, 4, ref);
        }
        if (feature.feature == BodyFeature::Helix && feature.helix.source == 1)
            migrate(feature.firstBody, 0, 4, feature.helix.reference);
    }
    for (auto &sketch : document.sketches) {
        bool hasCandidate = false;
        visitSketchGeometryRefs(std::as_const(sketch), [&](const GeometryRef &ref, SketchGeometryRefFamily, int) {
            hasCandidate |= isLegacySheetName(ref.kind, ref.point.name);
        });
        if (hasCandidate)
            visitSketchGeometryRefs(sketch, [&](GeometryRef &ref, SketchGeometryRefFamily, int) { migrateRef(ref); });
    }
}

void upgradeTopologyReferences(QVector<ExtrusionObject> &features, bool migrateCompactAliases) {
    const auto upgradeHash = [&](const Body &body, EntityKind kind, EdgePoint &ref, ReferenceState state) {
        if (!migrateCompactAliases || !isCompactName(ref.name) || state != ReferenceState::Same || ref.subshape < 0) return;
        const auto names = elementNamesOf(body);
        if (!names || !names->find(kind, ref.name.toStdString()).empty()) return;
        TopologyReferenceResolution resolution;
        if (kind == EntityKind::Edge) resolveEdgeReference(body, ref, 0., state, &resolution);
        else if (kind == EntityKind::Face) resolveFaceReference(body, ref, 0., state, &resolution);
        else resolveVertexReference(body, ref, 0., state, &resolution);
        if (resolution.method != TopologyResolutionMethod::Name || resolution.resolvedSubshape != ref.subshape) return;
        const auto replacement = names->primary(kind, ref.subshape);
        if (!replacement.empty() && names->find(kind, replacement) == std::vector<int>{ref.subshape})
            ref.name = QString::fromStdString(replacement);
    };
    const auto owner = [&](const GeometryRef &ref) -> int {
        if (ref.featureId)
            for (int index = 0; index < features.size(); ++index)
                if (features.at(index).featureId == ref.featureId) return index;
        return ref.index;
    };
    // Dal formato 49 i riferimenti hanno anche il nome topologico: quelli
    // presi prima lo ricevono qui dall'entita' in cui si risolvono ora.
    const auto upgrade = [&](GeometryRef &ref) {
        if (ref.kind < 3 || ref.kind > 5) return;
        if (ref.point.subshape >= 0 && !ref.point.name.isEmpty() &&
            (!migrateCompactAliases || !isCompactName(ref.point.name))) return;
        const int index = owner(ref);
        if (index < 0 || index >= features.size() || !features.at(index).forgeBody) return;
        const Body &body = *features.at(index).forgeBody;
        if (ref.point.subshape >= 0 && !ref.point.name.isEmpty()) {
            if (!ref.featureId || features.at(index).featureId == ref.featureId)
                upgradeHash(body, EntityKind(ref.kind - 3), ref.point, ReferenceState::Same);
            return;
        }
        if (ref.kind == 3) {
            const VertexId vertex = resolveVertexReference(body, ref.point, std::numeric_limits<double>::max());
            if (vertex.valid()) ref.point = vertexReference(body, vertex);
        } else if (ref.kind == 4) {
            const EdgeId edge = resolveEdgeReference(body, ref.point, std::numeric_limits<double>::max());
            if (edge.valid()) ref.point = edgeReference(body, edge, Vec3(ref.point.x, ref.point.y, ref.point.z));
        } else {
            Box box;
            for (VertexId vertex : body.vertices()) box.add(body.vertex(vertex).point);
            const double tolerance = 1e-3 * std::max(1.0, box.diagonal());
            const FaceId face = resolveFaceReference(body, ref.point, tolerance);
            if (face.valid()) ref.point = faceReference(body, face, Vec3(ref.point.x, ref.point.y, ref.point.z));
        }
    };
    const auto upgradeEdges = [&](QVector<EdgePoint> &refs, int base, bool sameBase, ReferenceState state) {
        if (base < 0 || base >= features.size() || !features.at(base).forgeBody) return;
        const Body &body = *features.at(base).forgeBody;
        Box box;
        for (VertexId vertex : body.vertices()) box.add(body.vertex(vertex).point);
        const double tolerance = 1e-3 * std::max(1.0, box.diagonal());
        for (EdgePoint &ref : refs) {
            // Un riferimento persistente si completa con il nome solo sulla
            // base su cui e' stato preso (dopo un riordino l'indice e' un altro).
            if (ref.subshape >= 0 && (!ref.name.isEmpty() || !sameBase)) {
                if (sameBase && (ref.role == kEdgePointFaceBoundary || ref.role == kEdgePointEdge))
                    upgradeHash(body, ref.role == kEdgePointFaceBoundary ? EntityKind::Face : EntityKind::Edge, ref, state);
                continue;
            }
            const Vec3 point(ref.x,ref.y,ref.z);
            if(ref.role==kEdgePointFaceBoundary){
                const FaceId face=resolveFaceReference(body,ref,tolerance,state);
                if(face.valid()){ref=faceReference(body,face,point);ref.role=kEdgePointFaceBoundary;}
            }else if(ref.role==kEdgePointEdge){
                const EdgeId edge=resolveEdgeReference(body,ref,tolerance,state);
                if(edge.valid())ref=edgeReference(body,edge,point);
            }
        }
    };
    for (ExtrusionObject &feature : features) {
        visitGeometryRefs(feature, [&](GeometryRef &ref, GeometryRefFamily, int) { upgrade(ref); });
        if (feature.feature == BodyFeature::Blend || feature.feature == BodyFeature::SheetExtend || (feature.feature==BodyFeature::SurfaceTools&&feature.surfaceTool.mode==0)) {
            const bool sameBase = feature.firstBody >= 0 && feature.firstBody < features.size()
                               && (feature.blendBaseFeature == 0 || feature.blendBaseFeature == features.at(feature.firstBody).featureId);
            // Come buildGeometry: una base sconosciuta (ID zero) usa la
            // geometria, non l'indice. La migrazione deve nominare proprio
            // l'entita' usata dal calcolo, senza cambiarne il significato.
            const ReferenceState state=feature.feature==BodyFeature::Blend&&feature.blendBaseFeature==0
                ? ReferenceState::Other : ReferenceState::Same;
            upgradeEdges(feature.blendEdges, feature.firstBody, sameBase,state);
        }
        if ((feature.feature == BodyFeature::Draft || feature.feature == BodyFeature::Thicken || feature.feature == BodyFeature::SurfaceOffset || feature.feature == BodyFeature::DeleteFace || feature.feature == BodyFeature::Shell) && feature.firstBody >= 0 && feature.firstBody < features.size()
            && features.at(feature.firstBody).forgeBody) {
            const Body &body = *features.at(feature.firstBody).forgeBody;
            for (EdgePoint &ref : feature.offsetFaces) {
                if (ref.subshape >= 0 && !ref.name.isEmpty()) {
                    upgradeHash(body, EntityKind::Face, ref, ReferenceState::Same);
                    continue;
                }
                const FaceId face = resolveFaceReference(body, ref, std::numeric_limits<double>::max());
                if (face.valid()) ref = faceReference(body, face, Vec3(ref.x, ref.y, ref.z));
            }
        }
        if (feature.feature == BodyFeature::Thread && feature.firstBody >= 0 && feature.firstBody < features.size()
            && features.at(feature.firstBody).forgeBody) {
            const Body &body = *features.at(feature.firstBody).forgeBody;
            auto &ref = feature.thread.face;
            if (ref.subshape >= 0 && !ref.name.isEmpty()) {
                upgradeHash(body, EntityKind::Face, ref, ReferenceState::Same);
            } else {
                const Vec3 point(ref.x, ref.y, ref.z);
                const FaceId face = resolveFaceReference(body, ref, std::numeric_limits<double>::max());
                if (face.valid()) ref = faceReference(body, face, point);
            }
        }
        if (feature.feature == BodyFeature::Helix && feature.helix.source != 0 && feature.firstBody >= 0
            && feature.firstBody < features.size() && features.at(feature.firstBody).forgeBody) {
            const Body &body = *features.at(feature.firstBody).forgeBody;
            auto &ref = feature.helix.reference;
            if (ref.subshape >= 0 && !ref.name.isEmpty()) {
                upgradeHash(body, feature.helix.source == 1 ? EntityKind::Edge : EntityKind::Face, ref, ReferenceState::Same);
            } else {
                const Vec3 point(ref.x, ref.y, ref.z);
                if (feature.helix.source == 1) {
                    const EdgeId edge = resolveEdgeReference(body, ref, std::numeric_limits<double>::max());
                    if (edge.valid()) ref = edgeReference(body, edge, point);
                } else {
                    const FaceId face = resolveFaceReference(body, ref, std::numeric_limits<double>::max());
                    if (face.valid()) ref = faceReference(body, face, point);
                }
            }
        }
    }
}

}

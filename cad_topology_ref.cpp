#include "cad_topology_ref.h"
#include "cad_geometry_refs.h"

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <map>
#include <unordered_set>
#include <QThreadStorage>
#include <utility>

#include "cad_element_names.h"
#include "fk_classify.h"
#include "fk_history.h"
#include "fk_curve_algo.h"
#include "fk_precision.h"
#include "fk_surface_algo.h"

struct EdgeIdentity {
    using Sides = std::vector<std::array<std::string,3>>;
    QString name;
    Sides sides;
    ForgeCad::Kernel::Vec3 start, end, middle;
    std::array<std::vector<std::string>,2> aliases;
    struct Member {
        ForgeCad::Kernel::Vec3 start, end, middle;
    };
    std::vector<Member> members;
    std::vector<std::vector<std::string>> boundaries;
    std::vector<std::string> boundary;
    std::array<double,3> boundaryPick{};
    std::size_t homonyms = 0;
    int basisType = -1;
    int groupSize = 1;
    bool unique = false;
    ForgeCad::Kernel::Vec3 capNormal{};
    std::array<ForgeCad::Kernel::Vec3,3> samples{};
};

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

// Un nome completo su un corpo nominato richiede conferma genealogica.
// Le regole seguenti riguardano il ripiego storico senza nomi.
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
        if (method == TopologyResolutionMethod::Ambiguous) id = {};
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
        if (kind == EntityKind::Edge && candidates.empty())
            return finish({}, TopologyResolutionMethod::Missing, 0,
                          QStringLiteral("Nessuno spigolo omonimo ha il tipo di curva salvato."));
        if (candidates.size() == 1 && (kind != EntityKind::Edge || named.size() == 1))
            return finish(candidates.front(), TopologyResolutionMethod::Name);
        if (!candidates.empty()) {
            Id best;
            int onCount = 0, carriers = 0;
            bool complete = true;
            for (Id id : candidates) {
                try {
                    const auto placement = locate(id);
                    if (placement == Placement::On) {
                        ++onCount;
                        best = id;
                    } else if (placement == Placement::OnCarrier) {
                        ++carriers;
                        if (!onCount) best = id;
                    }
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
            // La vicinanza a un tratto omonimo non dimostra che sia
            // sopravvissuto il tratto selezionato. Vale il dominio rifilato.
            if (kind == EntityKind::Edge && onCount > 1)
                return finish({}, TopologyResolutionMethod::Ambiguous, onCount,
                    QStringLiteral("Il punto appartiene a più spigoli omonimi."));
            if (kind == EntityKind::Edge && !onCount)
                return finish({}, TopologyResolutionMethod::Missing, 0,
                    QStringLiteral("Spigolo «%1» perso: nessun tratto omonimo contiene il punto salvato.").arg(reference.name));
            if (compact && onCount != 1)
                return finish({}, TopologyResolutionMethod::Ambiguous, int(candidates.size()),
                    QStringLiteral("Alias topologico compatto ambiguo: %1 entità per «%2».")
                        .arg(candidates.size()).arg(reference.name));
            if (complete && onCount == 1) return finish(best, TopologyResolutionMethod::Name, int(candidates.size()));
            return finish({}, TopologyResolutionMethod::Ambiguous, int(candidates.size()),
                    QStringLiteral("Riferimento ambiguo «%1». Selezionare nuovamente l'entità.").arg(reference.name));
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
    if (!reference.name.isEmpty() && elementNamesOf(body))
        return finish({}, TopologyResolutionMethod::Missing, 0,
            QStringLiteral("Riferimento «%1» perso. Verificare la selezione nella lavorazione.").arg(reference.name));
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

// L'alias completo contiene anche il verso e i bordi adiacenti. La
// parte stabile identifica la lavorazione, le copie e tutte le sorgenti.
// Anche gli alias già scritti senza :base= hanno queste informazioni.
std::string sourceKey(const std::string &alias) {
    auto begin = alias.find(":op.");
    if (begin == std::string::npos || alias.find(":copy.") >= begin) return {};
    std::string key = alias.substr(0,begin);
    std::vector<std::string> sources;
    while (begin != std::string::npos) {
        const auto next = alias.find(":op.",begin+4);
        const auto side = std::min(alias.find(".+",begin),alias.find(".-",begin));
        if (side >= next) return {};
        sources.push_back(alias.substr(begin,side-begin));
        begin = next;
    }
    std::sort(sources.begin(),sources.end());
    for (const auto &source : sources) key += source;
    return key;
}

std::vector<int> edgeNames(const ElementNames &names, const std::string &key, bool wholeGroup = false) {
    if (key.empty() || key.front() != '~') return names.find(EntityKind::Edge,key);
    const auto suffix = key.find(":base=");
    const auto full = key.substr(0,suffix);
    const auto exact = names.find(EntityKind::Edge,full);
    if (!wholeGroup && exact.size() == 1) return exact;
    const auto origin = sourceKey(full);
    if (origin.empty()) return exact;
    std::vector<int> matches;
    for (std::size_t i = 0; i < names.edges.size(); ++i) {
        const auto &list = names.edges[i];
        if (std::any_of(list.begin(),list.end(),[&](const auto &alias) {
            return !alias.empty() && alias.front() == '~' && sourceKey(alias) == origin;
        })) matches.push_back(int(i));
    }
    if (matches.size() > 1 && suffix != std::string::npos) {
        const auto base = key.substr(suffix+6);
        std::vector<int> common;
        for (auto i : matches) {
            const auto &list = names.edges[std::size_t(i)];
            if (std::find(list.begin(),list.end(),base) != list.end()) common.push_back(i);
        }
        if (!common.empty()) return common;
    }
    return matches;
}

bool oldRole(const QString &role) {
    return role.startsWith(u'i') || (role.startsWith(u'f') && role.contains(QStringLiteral(":F")));
}

// Per un nome storico numerato la coincidenza dell'indice non basta.
// Occorrono entrambi gli appoggi e la presa sul tratto rifilato.
std::vector<int> historicalEdges(const Body &body, const ElementNames &names, const EdgePoint &ref) {
    if (!ref.name.startsWith(QStringLiteral("E(")) || !ref.name.endsWith(u')')) return {};
    const auto sides = ref.name.mid(2,ref.name.size()-3).split(u'|');
    if (sides.size() != 2 || (!oldRole(sides[0]) && !oldRole(sides[1]))) return {};
    const auto faces = [&](const QString &role) {
        if (role.isEmpty()) return std::vector<int>{-1};
        if (oldRole(role)) return historicalSupportFaces(body,role);
        return names.find(EntityKind::Face,role.toStdString());
    };
    const auto a = faces(sides[0]), b = faces(sides[1]);
    const auto fits = [&](int left, int right) {
        return std::find(a.begin(),a.end(),left) != a.end() && std::find(b.begin(),b.end(),right) != b.end();
    };
    const Vec3 point(ref.x,ref.y,ref.z);
    std::vector<int> ids;
    for (auto id : body.edges()) {
        const auto &edge = body.edge(id);
        const auto x = edge.forward.valid() ? body.finFace(edge.forward).index : -1;
        const auto y = edge.backward.valid() ? body.finFace(edge.backward).index : -1;
        if (!fits(x,y) && !fits(y,x)) continue;
        if (int(edge.curve->type()) == ref.geometry && edgeContext(body,id) == ref.context &&
            projectPoint(*edge.curve,point,edge.range).distance <= placementTolerance(point,edge.tolerance))
            ids.push_back(id.index);
    }
    return ids;
}

// Se un raccordo o uno smusso interposto ha rifilato uno dei due appoggi,
// il vecchio punto deve ancora appartenere a entrambi i supporti. Il
// bordo nuovo è ammissibile soltanto tra l'altra faccia (ancora presa
// nel suo dominio) e la faccia generata sul primo appoggio. Non vale
// il raccordo del bordo stesso, che consuma proprio quella giunzione.
EdgeId generatedJunction(const Body &body, const ElementNames &names, const EdgePoint &ref) {
    if (!ref.name.startsWith(QStringLiteral("E(")) || !ref.name.endsWith(u')')) return {};
    const auto sides = ref.name.mid(2,ref.name.size()-3).split(u'|');
    if (sides.size() != 2 || sides[0].isEmpty() || sides[1].isEmpty() || sides[0] == sides[1]) return {};
    const Vec3 point(ref.x,ref.y,ref.z);
    const auto tol = placementTolerance(point,0.);
    FaceId kept, clipped;
    QString oldSide, keptSide;
    for (const auto &side : sides) {
        for (auto index : names.find(EntityKind::Face,side.toStdString())) {
            const FaceId face(index);
            const auto p = projectPoint(*body.face(face).surface,point);
            if (!(p.distance <= tol)) continue;
            const auto location = classifyPointOnFace(body,face,p.point,tol);
            if (location == PointLocation::Outside && !clipped.valid()) {
                clipped = face;
                oldSide = side;
            } else if (location == PointLocation::Inside && !kept.valid()) {
                kept = face;
                keptSide = side;
            } else return {};
        }
    }
    if (!kept.valid() || !clipped.valid() || oldSide == keptSide) return {};
    EdgeId match;
    for (auto id : faceBoundaryEdges(body,kept)) {
        const auto &edge = body.edge(id);
        if (body.isLaminar(id) || int(edge.curve->type()) != ref.geometry) continue;
        const auto a = body.finFace(edge.forward), b = body.finFace(edge.backward);
        const auto transition = a == kept ? b : a;
        const auto name = QString::fromStdString(names.primary(EntityKind::Face,transition.index));
        const auto at = name.indexOf(QStringLiteral(":G(E("));
        if (at < 1 || at != name.indexOf(u':') || !name.endsWith(QStringLiteral("))"))) continue;
        const auto origin = name.mid(at+5,name.size()-at-7).split(u'|');
        if (origin.size() != 2 || origin[0].isEmpty() || origin[1].isEmpty() ||
            !origin.contains(oldSide) || origin.contains(keptSide)) continue;
        const auto p = projectPoint(*body.face(transition).surface,point);
        if (classifyPointOnFace(body,transition,p.point,tol) != PointLocation::Inside) continue;
        const auto contour = faceBoundaryEdges(body,transition);
        if (std::none_of(contour.begin(),contour.end(),[&](EdgeId other) {
            const auto &e = body.edge(other);
            return !body.isLaminar(other) && (body.finFace(e.forward) == clipped || body.finFace(e.backward) == clipped);
        })) continue;
        if (match.valid()) return {};
        match = id;
    }
    return match;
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
    auto ids = kind == EntityKind::Edge ? edgeNames(*names,key) : names->find(kind,key);
    try {
        if (ids.empty() && kind == EntityKind::Edge) ids = historicalEdges(body,*names,reference);
        if (ids.empty() && kind == EntityKind::Face && oldRole(reference.name)) {
            const Vec3 point(reference.x,reference.y,reference.z);
            for (auto index : historicalSupportFaces(body,reference.name)) {
                const FaceId face(index);
                if (int(body.face(face).surface->type()) != reference.geometry) continue;
                const auto p = projectPoint(*body.face(face).surface,point);
                if (p.distance <= placementTolerance(point,0.) &&
                    classifyPointOnFace(body,face,p.point,placementTolerance(point,0.)) != PointLocation::Outside)
                    ids.push_back(index);
            }
        }
    } catch (const std::exception &) {
        return {};
    }
    for (int index : ids)
        if (body.contains(Id(index))) result.push_back(Id(index));
    if (!result.empty() || reference.name.startsWith(u'~')) return result;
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

// Ordinare le facce ma non i vicini. Il verso del contorno distingue le copie speculari e le estremità di estrusione.
EdgeIdentity::Sides edgeSides(const Body &body, const ElementNames &names, EdgeId id) {
    EdgeIdentity::Sides sides;
    const auto &edge = body.edge(id);
    for (FinId fin : {edge.forward, edge.backward}) {
        if (!fin.valid()) continue;
        const auto &use = body.fin(fin);
        const auto neighbour = [&](FinId adjacent) {
            return names.primary(EntityKind::Edge, body.fin(adjacent).edge.index);
        };
        auto face = names.primary(EntityKind::Face, body.finFace(fin).index);
        if (face.empty()) return {};
        sides.push_back({face, neighbour(use.previous), neighbour(use.next)});
    }
    std::sort(sides.begin(), sides.end());
    return sides;
}

// Il coperchio di un'estrusione dà una direzione di trasporto alla
// presa. Solo una coppia di appoggi identificati, con un solo coperchio.
Vec3 capNormal(const Body &body, const ElementNames &names, EdgeId id) {
    const auto &edge = body.edge(id);
    if (!edge.forward.valid() || !edge.backward.valid()) return {};
    Vec3 normal{};
    for (auto fin : {edge.forward, edge.backward}) {
        const auto f = body.finFace(fin);
        const auto &face = body.face(f);
        const auto name = names.primary(EntityKind::Face,f.index);
        const auto pos = name.rfind(':');
        if (pos == std::string::npos || (name.compare(pos,std::string::npos,":cap.end") &&
            name.compare(pos,std::string::npos,":cap.start"))) continue;
        if (norm(normal) || face.surface->type() != SurfaceType::Plane) return {};
        normal = face.surface->normal(0,0) * (face.sense ? 1. : -1.);
    }
    return normal;
}

// Il confronto avviene fra gruppi della stessa curva, contesto, facce
// e vicini orientati. Si elimina la traslazione comune e si richiede che
// ogni membro resti nella propria regione disgiunta in entrambe le basi.
// La distanza fra tratti ignora l'inversione della parametrizzazione.
// Nessuna assegnazione parziale, nessun pareggio risolto tramite ID.
EdgeId matchGroup(const Body &body, const EdgeIdentity &key, const std::vector<EdgeId> &group) {
    using Member = EdgeIdentity::Member;
    if (group.size() != key.members.size() || group.size() < 2) return {};
    std::vector<Member> next;
    Vec3 shift{};
    for (auto id : group) {
        const auto &e = body.edge(id);
        const auto mid = e.curve->point(.5*(e.range.lo+e.range.hi));
        shift += mid - key.members[next.size()].middle;
        next.push_back({e.curve->point(e.range.lo),e.curve->point(e.range.hi),mid});
    }
    shift = shift / double(next.size());
    const auto gap = [](const Member &a, const Member &b) {
        const auto direct = std::max(distance(a.start,b.start),distance(a.end,b.end));
        const auto reverse = std::max(distance(a.start,b.end),distance(a.end,b.start));
        return std::max(distance(a.middle,b.middle),std::min(direct,reverse));
    };
    const auto radii = [&](const std::vector<Member> &members) {
        std::vector<double> limits(members.size(),std::numeric_limits<double>::max());
        for (std::size_t i = 0; i < members.size(); ++i)
            for (std::size_t j = 0; j < i; ++j) {
                const double r = .5 * gap(members[i],members[j]);
                limits[i] = std::min(limits[i],r);
                limits[j] = std::min(limits[j],r);
            }
        return limits;
    };
    const auto before = radii(key.members), after = radii(next);
    std::vector<bool> used(group.size());
    EdgeId selected;
    for (std::size_t i = 0; i < group.size(); ++i) {
        const auto &old = key.members[i];
        const Member moved{old.start+shift,old.end+shift,old.middle+shift};
        bool found = false;
        for (std::size_t j = 0; j < group.size(); ++j) {
            if (!(gap(moved,next[j]) + linearResolution() < std::min(before[i],after[j]))) continue;
            if (found || used[j]) return {};
            used[j] = found = true;
            if (i == 0) selected = group[j];
        }
        if (!found) return {};
    }
    return selected;
}

// I coperchi omonimi possono essere complanari. Sono i nomi dei
// fianchi sul contorno a identificare il foro che porta lo schizzo.
using Boundary = std::vector<std::string>;
std::vector<Boundary> faceBoundaries(const Body &body, const ElementNames &names,
                                     const std::vector<FaceId> &faces) {
    std::vector<Boundary> result;
    for (FaceId id : faces) {
        Boundary boundary{std::to_string(int(body.face(id).surface->type())), std::to_string(faceContext(body,id)),
                          body.face(id).sense ? "+" : "-"};
        for (LoopId loop : body.face(id).loops)
            for (FinId use : body.loopFins(loop)) {
                auto name = names.primary(EntityKind::Edge,body.fin(use).edge.index);
                if (name.empty()) return {};
                boundary.push_back(std::move(name));
            }
        std::sort(boundary.begin()+3,boundary.end());
        result.push_back(std::move(boundary));
    }
    return result;
}

// Ogni uso uscente fissa il verso sul contorno: appoggio, spigolo
// entrante e spigolo uscente. Distingue i due estremi di una parete
// aperta anche quando l'estrusione sposta un solo estremo.
std::vector<Boundary> vertexBoundaries(const Body &body, const ElementNames &names,
                                       const std::vector<VertexId> &vertices) {
    std::vector<Boundary> result(vertices.size());
    for (auto id : body.edges()) {
        const auto &edge = body.edge(id);
        for (auto use : {edge.forward,edge.backward}) {
            if (!use.valid()) continue;
            const auto &fin = body.fin(use);
            const auto it = std::find(vertices.begin(),vertices.end(),fin.vertex);
            if (it == vertices.end()) continue;
            const auto face = names.primary(EntityKind::Face,body.finFace(use).index);
            const auto incoming = names.primary(EntityKind::Edge,body.fin(fin.previous).edge.index);
            const auto outgoing = names.primary(EntityKind::Edge,id.index);
            if (face.empty() || incoming.empty() || outgoing.empty()) return {};
            result[std::size_t(it-vertices.begin())].push_back(face + (fin.sense ? ".+" : ".-") +
                                                              incoming + ".to." + outgoing);
        }
    }
    for (auto &incident : result) {
        if (incident.empty()) return {};
        std::sort(incident.begin(),incident.end());
    }
    return result;
}

template<class Id, class Describe>
void rememberBoundary(const Body &body, EntityKind kind, Id id, EdgePoint &ref, Describe describe) {
    if (ref.name.isEmpty() || isCompactName(ref.name)) return;
    bool split = false;
    const auto group = namedEntities<Id>(body,kind,ref,split);
    if (split || group.size() < 2) return;
    const auto found = std::find(group.begin(),group.end(),id);
    const auto names = elementNamesOf(body);
    if (!names || found == group.end()) return;
    auto boundaries = describe(body,*names,group);
    if (boundaries.empty()) return;
    const auto &target = boundaries[std::size_t(found-group.begin())];
    if (std::count(boundaries.begin(),boundaries.end(),target) != 1) return;
    auto key = std::make_shared<EdgeIdentity>();
    key->name = ref.name;
    key->boundaryPick = {ref.x,ref.y,ref.z};
    key->boundary = target;
    std::sort(boundaries.begin(),boundaries.end());
    key->boundaries = std::move(boundaries);
    ref.edgeIdentity = std::move(key);
}

void rememberFace(const Body &body, FaceId face, EdgePoint &ref) {
    rememberBoundary(body,EntityKind::Face,face,ref,faceBoundaries);
}

template<class Id, class Describe>
Id matchBoundary(const Body &body, const EdgePoint &ref, const std::vector<Id> &named, Describe describe) {
    const auto &key = ref.edgeIdentity;
    if (!key || key->name != ref.name || key->boundary.empty() ||
        key->boundaryPick != std::array<double,3>{ref.x,ref.y,ref.z} || named.size() != key->boundaries.size()) return {};
    const auto names = elementNamesOf(body);
    if (!names) return {};
    auto current = describe(body,*names,named);
    const auto found = std::find(current.begin(),current.end(),key->boundary);
    if (found == current.end()) return {};
    const auto id = named[std::size_t(found-current.begin())];
    std::sort(current.begin(),current.end());
    return current == key->boundaries ? id : Id{};
}

// Una copia puo' mantenere il trasformatore oppure incorporarlo nei
// poli. Per il confronto del gruppo conta la curva che viene trasformata.
int basisType(const Edge &edge) {
    auto curve = edge.curve.get();
    while (const auto *moved = dynamic_cast<const TransformedCurve *>(curve))
        curve = moved->basis().get();
    return int(curve->type());
}

void rememberIdentity(const Body &body, EdgeId edge, EdgePoint &ref) {
    ref.edgeIdentity.reset();
    if (ref.name.isEmpty() || isCompactName(ref.name)) return;
    const auto names = elementNamesOf(body);
    if (!names) return;
    const auto ids = edgeNames(*names,ref.name.toStdString(),true);
    if (ids.empty()) return;
    if (ids.size() == 1 && !ref.name.contains(QStringLiteral(":cap."))) return;
    const auto normal = capNormal(body,*names,edge);
    if (ids.size() == 1 && !norm(normal)) return;
    auto sides = edgeSides(body, *names, edge);
    if (sides.empty()) return;
    const auto &e = body.edge(edge);
    EdgeIdentity key;
    key.name = ref.name;
    key.sides = std::move(sides);
    key.start = e.curve->point(e.range.lo);
    key.end = e.curve->point(e.range.hi);
    key.middle = e.curve->point(.5*(e.range.lo+e.range.hi));
    key.unique = ids.size() == 1;
    if (norm(normal)) {
        const Vec3 point(ref.x,ref.y,ref.z);
        const auto hit = projectPoint(*e.curve,point,e.range);
        const double step = e.range.length() / 16.;
        if (hit.distance <= placementTolerance(point,e.tolerance) && step > 0. &&
            hit.parameter-step >= e.range.lo && hit.parameter+step <= e.range.hi &&
            distance(hit.point,e.curve->point(hit.parameter-step)) > linearResolution() &&
            distance(hit.point,e.curve->point(hit.parameter+step)) > linearResolution()) {
            key.capNormal = normal;
            key.samples = {hit.point,e.curve->point(hit.parameter-step),e.curve->point(hit.parameter+step)};
        }
        if (key.unique && !norm(key.capNormal)) return;
    }
    if (e.forward.valid() && e.backward.valid()) {
        key.aliases[0] = names->faces.at(body.finFace(e.forward).index);
        key.aliases[1] = names->faces.at(body.finFace(e.backward).index);
    }
    // Membro zero = presa. Le altre posizioni servono soltanto per
    // verificare la corrispondenza dell'intera classe di appoggi.
    key.homonyms = ids.size();
    key.basisType = basisType(e);
    key.members.push_back({key.start,key.end,key.middle});
    for (int index : ids) {
        const EdgeId other(index);
        if (other == edge || !body.contains(other)) continue;
        const auto &candidate = body.edge(other);
        if (basisType(candidate) != key.basisType || edgeContext(body,other) != ref.context ||
            edgeSides(body,*names,other) != key.sides) continue;
        const auto mid = candidate.curve->point(.5*(candidate.range.lo+candidate.range.hi));
        key.members.push_back({candidate.curve->point(candidate.range.lo),
                               candidate.curve->point(candidate.range.hi),mid});
        ++key.groupSize;
    }
    ref.edgeIdentity = std::make_shared<EdgeIdentity>(std::move(key));
}

// I campioni sono già sulla curva (anche quando la presa proveniva
// dalla vista). Qui si applica il budget del kernel, non quello del mouse.
bool transportedCap(const Edge &edge, const EdgeIdentity &key, double shift) {
    return std::all_of(key.samples.begin(),key.samples.end(),[&](const Vec3 &p) {
        const auto hit = projectPoint(*edge.curve,p+shift*key.capNormal,edge.range);
        return hit.distance <= std::max(edge.tolerance,linearResolution());
    });
}

// Una faccia piana nata dall'unione di due coperchi può separarsi
// nuovamente. Il nome principale e i due vicini allora cambiano insieme.
// Conservare la provenienza su ENTRAMBI gli appoggi. Un tratto accorpato
// deve contenere la presa. Se traslato deve mantenere estremi e punto medio.
bool unmergedEdge(const Body &body, const ElementNames &names, EdgeId id,
                  const EdgeIdentity &key, const Vec3 &point) {
    const auto &edge = body.edge(id);
    if (!edge.forward.valid() || !edge.backward.valid()) return false;
    const auto shares = [&](int side, FinId fin) {
        const auto &labels = names.faces.at(body.finFace(fin).index);
        for (const auto &name : key.aliases[side])
            if (!name.empty() && std::find(labels.begin(), labels.end(), name) != labels.end()) return true;
        return false;
    };
    if (!(shares(0,edge.forward) && shares(1,edge.backward)) &&
        !(shares(0,edge.backward) && shares(1,edge.forward))) return false;
    const auto &curve = *edge.curve;
    if (projectPoint(curve,point,edge.range).distance <= placementTolerance(point,edge.tolerance)) return true;
    const auto offset = curve.point(.5*(edge.range.lo+edge.range.hi)) - key.middle;
    const auto a = curve.point(edge.range.lo)-offset, b = curve.point(edge.range.hi)-offset;
    return (distance(a,key.start) <= linearResolution() && distance(b,key.end) <= linearResolution()) ||
           (distance(a,key.end) <= linearResolution() && distance(b,key.start) <= linearResolution());
}

// Vecchi documenti con due orli di rivoluzione omonimi. Se cambia il
// raggio resta il piano dell'orlo. Verificare entrambi i loop interi
// della stessa faccia e rifiutare i piani coincidenti.
EdgeId revolutionRim(const Body &body, const std::vector<EdgeId> &named, const EdgePoint &ref) {
    if (named.size() != 2 || ref.context != ((1 + int(SurfaceType::Revolution)) << 8)) return {};
    FaceId owner;
    EdgeId match;
    for (auto id : named) {
        const auto &e = body.edge(id);
        if (int(e.curve->type()) != ref.geometry || edgeContext(body,id) != ref.context) return {};
        const auto fin = e.forward.valid() ? e.forward : e.backward;
        const auto face = body.finFace(fin);
        if (body.fin(fin).next != fin || (owner.valid() && face != owner)) return {};
        owner = face;
        const auto &surface = static_cast<const RevolutionSurface &>(*body.face(face).surface);
        const auto &axis = surface.axisDirection();
        const auto p = e.curve->point(e.range.lo);
        for (double t : {0.25, 0.5, 0.75, 1.0}) {
            const auto q = e.curve->point(e.range.lo + t * (e.range.hi - e.range.lo));
            if (std::abs(dot(q-p,axis)) > linearResolution() ||
                std::abs(distance(q,surface.axisPoint()) - distance(p,surface.axisPoint())) > linearResolution()) return {};
        }
        if (std::abs(dot(Vec3(ref.x,ref.y,ref.z)-p,axis)) <= linearResolution()) {
            if (match.valid()) return {};
            match = id;
        }
    }
    return match;
}

void nameReference(const Body &body, EntityKind kind, int index, EdgePoint &reference) {
    reference.name = elementName(body, kind, index);
    if (kind != EntityKind::Edge) return;
    if (const auto names = elementNamesOf(body)) {
        if (index < 0 || std::size_t(index) >= names->edges.size()) return;
        const auto primary = reference.name.toStdString();
        if (primary.empty() || primary.front() == '~' || names->find(kind,primary).size() == 1) return;
        // Gli alias ereditati possono descrivere una sorgente comune a
        // più istanze. Preferire quello che distingue la copia scelta.
        std::size_t best = std::numeric_limits<std::size_t>::max();
        const auto &aliases = names->edges[std::size_t(index)];
        for (auto it = aliases.rbegin(); it != aliases.rend(); ++it) {
            if (it->empty() || it->front() != '~') break;
            const auto group = edgeNames(*names,*it,true);
            if (group.empty() || group.size() >= best) continue;
            best = group.size();
            reference.name = QString::fromStdString(*it) + QStringLiteral(":base=") + QString::fromStdString(primary);
            if (best == 1) break;
        }
    }
}

}

EdgePoint edgeReference(const Body &body, EdgeId edge, const Vec3 &point) {
    const Edge &e = body.edge(edge);
    EdgePoint reference{point.x(), point.y(), point.z(), edge.index, int(e.curve->type()), edgeContext(body, edge)};
    nameReference(body, EntityKind::Edge, edge.index, reference);
    rememberIdentity(body,edge,reference);
    return reference;
}

EdgePoint faceReference(const Body &body, FaceId face, const Vec3 &point) {
    EdgePoint reference{point.x(), point.y(), point.z(), face.index, int(body.face(face).surface->type()), faceContext(body, face)};
    nameReference(body, EntityKind::Face, face.index, reference);
    // Il punto può essere una presa storica da proiettare sul coperchio.
    // In tal caso la faccia sorgente dev'essere prima confermata dal
    // risolutore dello schizzo, anche se l'indice esiste ancora.
    if (!reference.name.isEmpty() && !isCompactName(reference.name) &&
        body.face(face).surface->type() == SurfaceType::Plane) {
        const auto projection = projectPoint(*body.face(face).surface,point);
        const double tolerance = placementTolerance(point,0.);
        if (projection.distance <= tolerance &&
            classifyPointOnFace(body,face,projection.point,tolerance) != PointLocation::Outside)
            rememberFace(body,face,reference);
    }
    return reference;
}

EdgePoint vertexReference(const Body &body, VertexId vertex) {
    const Vec3 &point = body.vertex(vertex).point;
    EdgePoint reference{point.x(), point.y(), point.z(), vertex.index, 0, vertexContext(body, vertex)};
    nameReference(body, EntityKind::Vertex, vertex.index, reference);
    rememberBoundary(body,EntityKind::Vertex,vertex,reference,vertexBoundaries);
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
    auto named = namedEntities<EdgeId>(body, EntityKind::Edge, reference, split);
    if (!split && named.empty() && state == ReferenceState::Same && reference.name.startsWith(QStringLiteral("E("))) {
        try {
            if (const auto names = elementNamesOf(body)) {
                const auto junction = generatedJunction(body,*names,reference);
                if (junction.valid()) named.push_back(junction);
            }
        } catch (const std::exception &) {
            // Impossibile dimostrare la discendenza sul supporto.
        }
    }
    const bool qualified = reference.name.startsWith(u'~');
    if (qualified && named.empty()) {
        TopologyReferenceResolution missing;
        missing.method = TopologyResolutionMethod::Missing;
        missing.warning = QStringLiteral("Operando, copia o spigolo sorgente non più disponibile.");
        recordResolution(body,4,reference,missing,resolution);
        return {};
    }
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
    if (state == ReferenceState::Same && !split && !isCompactName(reference.name) &&
        !(qualified && named.size() == 1)) {
        const auto &key = reference.edgeIdentity;
        // Un coperchio accorpato può tornare a dividersi. Se cambia il
        // gruppo, verifica la presa traslata lungo la normale al coperchio
        // sul tratto rifilato. Richiedi anche due punti interni ai suoi lati
        // e la stessa coppia di facce. Mai scegliere per minima distanza.
        if (key && key->name == reference.name && norm(key->capNormal) > 0. &&
            attachment != EdgeAttachment::Endpoint && (!key->unique || named.size() > 1)) {
            const auto names = elementNamesOf(body);
            EdgeId selected;
            int count = 0;
            // Un tratto può essere stato assorbito dal vicino o tornare a
            // separarsi. Per uscire dal gruppo nominale serve una fusione
            // documentata su uno degli appoggi prima o dopo la modifica.
            bool stationary = false;
            const bool wasMerged = key->aliases[0].size() > 1 || key->aliases[1].size() > 1;
            const auto consider = [&](EdgeId id, bool byAlias) {
                const auto &e = body.edge(id);
                if (int(e.curve->type()) != reference.geometry || edgeContext(body,id) != reference.context ||
                    distance(capNormal(body,*names,id),key->capNormal) > angularResolution()) return;
                if (byAlias && !wasMerged && names->faces.at(body.finFace(e.forward).index).size() < 2 &&
                    names->faces.at(body.finFace(e.backward).index).size() < 2) return;
                const auto sides = edgeSides(body,*names,id);
                if (sides.size() != key->sides.size() ||
                    !std::equal(sides.begin(),sides.end(),key->sides.begin(),
                        [](const auto &x, const auto &y) { return x[0] == y[0]; })) return;
                const double shift = dot(e.curve->point(e.range.lo)-key->samples[0],key->capNormal);
                if (std::abs(shift) <= placementTolerance(point,e.tolerance)) {
                    if (!byAlias) stationary = true;
                    return;
                }
                if (transportedCap(e,*key,shift)) {
                    selected = id;
                    ++count;
                }
            };
            for (auto id : named) consider(id,false);
            // Se il piano non si è mosso, lascia decidere le normali
            // regole dei contorni. Una cava può aver eliminato la presa.
            if (stationary) count = 0;
            else if (!qualified && !count && !key->unique && names) {
                for (auto id : body.edges())
                    if (std::find(named.begin(),named.end(),id) == named.end()) consider(id,true);
            }
            if (count > 1) {
                info.method = TopologyResolutionMethod::Ambiguous;
                info.candidates = count;
                info.warning = QStringLiteral("Più spigoli corrispondono alla presa sul coperchio traslato.");
                recordResolution(body,4,reference,info,resolution);
                return {};
            }
            if (count == 1) {
                info.method = TopologyResolutionMethod::Name;
                info.resolvedSubshape = selected.index;
                info.candidates = std::max(1,int(named.size()));
                recordResolution(body,4,reference,info,resolution);
                return selected;
            }
        }
        if (key && !key->unique && key->name == reference.name) {
            // Una quota può traslare l'intero bordo lontano dal punto.
            // Se il bordo resta sul supporto originale ma perde il tratto
            // scelto (cava), la sola corrispondenza dei fianchi non basta.
            const auto names = elementNamesOf(body);
            EdgeId selected;
            std::vector<EdgeId> group;
            int count = 0;
            for (auto id : named) {
                const auto &e = body.edge(id);
                if ((key->groupSize > 1 ? basisType(e) != key->basisType : int(e.curve->type()) != reference.geometry)
                    || edgeContext(body,id) != reference.context || edgeSides(body,*names,id) != key->sides) continue;
                ++count;
                selected = id;
                if (key->groupSize > 1) group.push_back(id);
            }
            if (key->groupSize > 1 && count == key->groupSize) {
                selected = named.size() == key->homonyms ? matchGroup(body,*key,group) : EdgeId{};
                count = selected.valid() ? 1 : 0;
            }
            if (!qualified && !count && key->groupSize == 1 && names && (key->aliases[0].size() > 1 || key->aliases[1].size() > 1)) {
                for (auto id : body.edges()) {
                    if (int(body.edge(id).curve->type()) != reference.geometry || edgeContext(body,id) != reference.context ||
                        !unmergedEdge(body,*names,id,*key,point)) continue;
                    selected = id;
                    ++count;
                }
            }
            if (key->groupSize > 1 && (int(group.size()) != key->groupSize || count != 1)) {
                // Il gruppo è cambiato. Serve la prova diretta di
                // appartenenza a un unico tratto del contorno originario.
                count = 0;
                for (auto id : named) {
                    const auto &e = body.edge(id);
                    if (int(e.curve->type()) != reference.geometry || edgeContext(body,id) != reference.context ||
                        !(projectPoint(*e.curve,point,e.range).distance <= placementTolerance(point,e.tolerance))) continue;
                    // I vicini possono cambiare dopo una rifilatura,
                    // devono però restare entrambe le facce di supporto.
                    const auto sides = edgeSides(body,*names,id);
                    if (sides.size() != key->sides.size() ||
                        !std::equal(sides.begin(),sides.end(),key->sides.begin(),
                            [](const auto &x, const auto &y) { return x[0] == y[0]; })) continue;
                    selected = id;
                    ++count;
                }
            }
            if (count == 1 && attachment != EdgeAttachment::Endpoint) {
                const auto &e = body.edge(selected);
                const auto tol = placementTolerance(point,e.tolerance);
                // Un arco può scorrere sulla stessa circonferenza fra
                // due limiti mobili. Un estremo rimasto fermo distingue
                // invece la rifilatura del tratto su quel supporto.
                const auto fixed = [&](double t) {
                    const auto p = e.curve->point(t);
                    return distance(p,key->start) <= tol || distance(p,key->end) <= tol;
                };
                if ((fixed(e.range.lo) || fixed(e.range.hi)) &&
                    projectPoint(*e.curve,point,e.range).distance > tol &&
                    projectPoint(*e.curve,point).distance <= tol) selected = {};
            }
            // Un estremo mobile può uscire dal dominio salvato senza che
            // cambi il gruppo di bordi omonimi. Se tutti hanno conservato
            // fianchi, vicini, tipo e contesto, lascia al risolutore del
            // ponte la prova del supporto univoco, come dopo riapertura.
            if (attachment == EdgeAttachment::Endpoint && !count && reference.context != -1
                && key->groupSize > 1 && int(group.size()) == key->groupSize && group.size() == named.size()) {
                auto endpoint = reference;
                endpoint.edgeIdentity.reset();
                return resolveEdgeReference(body, endpoint, legacyTolerance, state, resolution, attachment);
            }
            if (count != 1 || !selected.valid()) {
                info.method = count > 1 ? TopologyResolutionMethod::Ambiguous : TopologyResolutionMethod::Missing;
                info.candidates = count;
                info.warning = QStringLiteral("Spigolo «%1» perso o ambiguo dopo la modifica del contorno.").arg(reference.name);
                recordResolution(body,4,reference,info,resolution);
                return {};
            }
            info.method = TopologyResolutionMethod::Name;
            info.resolvedSubshape = selected.index;
            info.candidates = std::max(count,int(named.size()));
            recordResolution(body,4,reference,info,resolution);
            return selected;
        }
        if (const auto rim = revolutionRim(body,named,reference); rim.valid()) {
            info.method = TopologyResolutionMethod::Name;
            info.resolvedSubshape = rim.index;
            info.candidates = int(named.size());
            recordResolution(body,4,reference,info,resolution);
            return rim;
        }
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
    if (state == ReferenceState::Same && !split) {
        const auto id = matchBoundary(body,reference,named,faceBoundaries);
        if (id.valid()) {
            TopologyReferenceResolution matched;
            matched.method = TopologyResolutionMethod::Name;
            matched.resolvedSubshape = id.index;
            matched.candidates = int(named.size());
            recordResolution(body,5,reference,matched,resolution);
            return id;
        }
    }
    // Tolleranza delle facce: quella degli edge dei loro bordi.
    const auto faceTolerance = [&](FaceId face) {
        double tolerance = 0.0;
        for (LoopId loop : body.face(face).loops)
            for (FinId fin : body.loopFins(loop)) tolerance = std::max(tolerance, body.edge(body.fin(fin).edge).tolerance);
        return tolerance;
    };
    TopologyReferenceResolution info;
    // Una presa da triangolazione può cadere fuori dal supporto.
    // Tra facce omonime verifica il dominio interno della proiezione,
    // escludendo parità, prese su più facce e proiezioni sul bordo.
    if (!split && named.size() > 1 && !isCompactName(reference.name)) {
        FaceId inside;
        int count = 0;
        bool on = false;
        try {
            for (auto face : named) {
                const auto &surface = *body.face(face).surface;
                if (int(surface.type()) != reference.geometry) continue;
                const auto p = projectPoint(surface,point);
                const auto tol = placementTolerance(point,faceTolerance(face));
                const auto where = classifyPointOnFace(body,face,p.point,tol);
                if (where != PointLocation::Outside && p.distance <= tol) on = true;
                if (where == PointLocation::Inside) { ++count; inside = face; }
            }
        } catch (const std::exception &) {
            count = 0;
        }
        if (!on && count == 1 && faceContext(body,inside) == reference.context) {
            info.method = TopologyResolutionMethod::Name;
            info.resolvedSubshape = inside.index;
            info.candidates = int(named.size());
            recordResolution(body,5,reference,info,resolution);
            return inside;
        }
    }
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
    if (state == ReferenceState::Same && !split) {
        const auto id = matchBoundary(body,reference,named,vertexBoundaries);
        if (id.valid()) {
            TopologyReferenceResolution matched;
            matched.method = TopologyResolutionMethod::Name;
            matched.resolvedSubshape = id.index;
            matched.candidates = int(named.size());
            recordResolution(body,3,reference,matched,resolution);
            return id;
        }
    }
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

// Vecchi loft guidati. Il profilo salvato può nominare una linea
// divenuta di costruzione, mentre i ponti nominano il fianco corrente.
// Occorrono la sezione intera comune ai due B-rep e, per entrambi i
// ponti, l'incidenza della guida nel loft con il suo estremo opposto.
void migrateGuidedSection(DocumentState &doc, ExtrusionObject &loft) {
    auto &features = doc.extrusions;
    if (loft.feature != BodyFeature::Loft || !loft.cachedGeometry || !loft.forgeBody || !loft.forgeBody->isSheet()
        || loft.suppressed || !loft.error.isEmpty() || loft.historyRebuildPending || loft.loftSections.size() != 2
        || loft.loftEdgeGuides.size() != 2 || loft.loftEndFaces.size() != 1 || loft.forgeBody->edges().size() != 4) return;
    auto &section = loft.loftSections.last();
    auto &support = loft.loftEndFaces.first();
    if (section.kind != 4 || support.kind != 5 || !section.featureId || support.featureId != section.featureId
        || section.index < 0 || section.index >= features.size() || support.index != section.index
        || section.point.name != QStringLiteral("E(|%1)").arg(support.point.name)) return;
    const auto &source = features.at(section.index);
    if (source.featureId != section.featureId || source.feature != BodyFeature::Extrusion || !source.cachedGeometry
        || !source.forgeBody || !source.forgeBody->isSheet() || source.suppressed || source.historyRebuildPending
        || !source.error.isEmpty() || source.sketchIndex < 0 || source.sketchIndex >= doc.sketches.size()) return;
    const auto prefix = QStringLiteral("f%1:side.L").arg(source.featureId);
    bool line = false;
    const int old = support.point.name.mid(prefix.size()).toInt(&line);
    if (!support.point.name.startsWith(prefix) || !line ||
        !doc.sketches.at(source.sketchIndex).constructionSegments.contains(old)) return;
    const auto &sheet = *source.forgeBody;
    const auto names = elementNamesOf(sheet);
    if (!names || sheet.faces().size() != 1 || sheet.edges().size() != 4 ||
        !names->find(EntityKind::Face,support.point.name.toStdString()).empty()) return;
    const auto face = sheet.faces().front();
    const auto side = QString::fromStdString(names->primary(EntityKind::Face,face.index));
    if (!side.startsWith(prefix) || sheet.face(face).surface->type() != SurfaceType::Plane) return;
    const auto ends = [](const Edge &e) {
        return std::array<Vec3,2>{e.curve->point(e.range.lo),e.curve->point(e.range.hi)};
    };
    const auto same = [](Vec3 a, Vec3 b) { return distance(a,b) <= linearResolution(); };
    const auto &patch = *loft.forgeBody;
    EdgeId common;
    for (auto id : sheet.edges()) {
        const auto &edge = sheet.edge(id);
        if (edge.curve->type() != CurveType::Line) return;
        const auto [a,b] = ends(edge);
        for (auto candidate : patch.edges()) {
            const auto &e = patch.edge(candidate);
            if (e.curve->type() != CurveType::Line) continue;
            const auto [p,q] = ends(e);
            if ((same(a,p) && same(b,q)) || (same(a,q) && same(b,p))) {
                if (common.valid()) return;
                common = id;
            }
        }
    }
    if (!common.valid() || common.index != section.point.subshape) return;
    const auto [a,b] = ends(sheet.edge(common));
    std::array<GeometryRef *,2> refs{};
    std::array<EdgePoint,2> points{};
    for (const auto &guide : std::as_const(loft.loftEdgeGuides)) {
        if (guide.kind != 9 || !guide.featureId || guide.index < 0 || guide.index >= features.size()) return;
        auto &sketch = features[guide.index];
        if (sketch.feature != BodyFeature::SpatialSketch || sketch.featureId != guide.featureId ||
            sketch.suppressed || !sketch.error.isEmpty() || sketch.historyRebuildPending) return;
        SpatialBridge *bridge = nullptr;
        for (auto &ent : sketch.spatialSketch.entities)
            if (ent.id == guide.point.subshape && ent.bridge) bridge = &*ent.bridge;
        if (!bridge) return;
        auto &dest = (*bridge)[1].source;
        const auto &start = (*bridge)[0].source;
        if (dest.kind != 4 || dest.featureId != source.featureId || dest.index != section.index
            || dest.point.name != QStringLiteral("E(|%1)").arg(side) || (*bridge)[1].position != 0.
            || start.kind != 4 || start.index < 0 || start.index >= features.size() || (*bridge)[0].position != 1.) return;
        const auto &other = features.at(start.index);
        if (!other.cachedGeometry || !other.forgeBody || other.featureId != start.featureId || other.historyRebuildPending
            || !other.error.isEmpty() || other.suppressed) return;
        TopologyReferenceResolution info;
        const auto from = resolveEdgeReference(*other.forgeBody,start.point,0.,ReferenceState::Same,&info);
        if (!from.valid() || info.method != TopologyResolutionMethod::Name) return;
        const Vec3 origin = ends(other.forgeBody->edge(from))[1];
        EdgeId rail;
        int which = -1;
        for (auto id : sheet.edges()) {
            if (id == common) continue;
            const auto p = ends(sheet.edge(id))[0];
            if (!same(p,a) && !same(p,b)) continue;
            for (auto eid : patch.edges()) {
                const auto [x,y] = ends(patch.edge(eid));
                if (!((same(x,origin) && same(y,p)) || (same(y,origin) && same(x,p)))) continue;
                if (rail.valid()) return;
                rail = id;
                which = same(p,a) ? 0 : 1;
            }
        }
        if (!rail.valid() || rail.index != dest.point.subshape || refs[which]) return;
        const auto [lo,hi] = ends(sheet.edge(rail));
        refs[which] = &dest;
        points[which] = edgeReference(sheet,rail,.5*(lo+hi));
    }
    if (!refs[0] || !refs[1]) return;
    const auto edge = edgeReference(sheet,common,.5*(a+b));
    const auto contact = faceReference(sheet,face,.5*(a+b));
    for (int i=0; i<2; ++i) refs[i]->point = points[i];
    section.point = edge;
    support.point = contact;
}


}

void migrateLegacySheetReferences(DocumentState &document) {
    if (!document.pendingSketchChanges.isEmpty()) return;
    PrecisionScope precision(document.calculationAccuracy);
    auto &features = document.extrusions;
    for (auto &loft : features) {
        try { migrateGuidedSection(document,loft); }
        catch (const std::exception &) { /* Senza prova completa rimangono i riferimenti del file. */ }
    }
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

namespace {
void refreshBoundary(GeometryRef &ref, const QVector<ExtrusionObject> &features, bool sketchSupport = false) {
    if ((ref.kind != 3 && ref.kind != 5) || ref.index < 0 || ref.index >= features.size() ||
        ref.point.name.isEmpty() || isCompactName(ref.point.name)) return;
    const auto &source = features.at(ref.index);
    if (!source.forgeBody || (ref.featureId && ref.featureId != source.featureId) ||
        source.suppressed || !source.error.isEmpty()) return;
    const auto &body = *source.forgeBody;
    TopologyReferenceResolution info;
    auto &point = ref.point;
    if (ref.kind == 3) {
        const auto vertex = resolveVertexReference(body,point,0.,ReferenceState::Same,&info);
        if (vertex.valid() && info.method == TopologyResolutionMethod::Name) {
            const auto &p = body.vertex(vertex).point;
            point.x = p.x();
            point.y = p.y();
            point.z = p.z();
            point.subshape = vertex.index;
            rememberBoundary(body,EntityKind::Vertex,vertex,point,vertexBoundaries);
        }
    } else {
        const auto face = resolveFaceReference(body,point,0.,ReferenceState::Same,&info);
        if (face.valid() && info.method == TopologyResolutionMethod::Name) {
            // Vecchi schizzi con l'origine del piano fuori dal rifilo.
            // La faccia deve essere già risolta per nome, mai per distanza.
            if (sketchSupport && body.face(face).surface->type() == SurfaceType::Plane) {
                const Vec3 old(point.x, point.y, point.z);
                Vec3 picked = projectPoint(*body.face(face).surface, old).point;
                const double tol = placementTolerance(picked, 0.);
                if (classifyPointOnFace(body, face, picked, tol) == PointLocation::Outside &&
                    (!faceInteriorPoint(body, face, picked) ||
                     classifyPointOnFace(body, face, picked, tol) != PointLocation::Inside)) return;
                point.x = picked.x();
                point.y = picked.y();
                point.z = picked.z();
            }
            point.subshape = face.index;
            rememberFace(body,face,point);
        }
    }
}

bool refreshWitness(EdgePoint &ref, int index, quint64 owner, const QVector<ExtrusionObject> &features,
                    ReferenceState state = ReferenceState::Same) {
    if (ref.name.isEmpty() || index < 0 || index >= features.size()) return false;
    const auto &source = features.at(index);
    if ((owner && owner != source.featureId) || !source.forgeBody || source.suppressed || !source.error.isEmpty()) return false;
    try {
        const auto &body = *source.forgeBody;
        TopologyReferenceResolution result;
        const auto id = resolveEdgeReference(body, ref, 0., state, &result);
        if (!id.valid() || result.method != TopologyResolutionMethod::Name || !result.warning.isEmpty()) return false;
        const auto &edge = body.edge(id);
        const Vec3 point(ref.x,ref.y,ref.z);
        const auto projected = projectPoint(*edge.curve,point,edge.range);
        if (state == ReferenceState::Other && projected.distance > placementTolerance(point,edge.tolerance))
            return false;
        // Conservare il punto di presa finché appartiene al tratto, anche
        // su un estremo. Dopo uno spostamento evitare la divisione fra tratti.
        auto p = projected.distance <= placementTolerance(point,edge.tolerance)
            ? projected.point : edge.curve->point(0.5 * (edge.range.lo + edge.range.hi));
        // Due prese confluite sullo stesso arco devono restare distinte.
        const auto &key = ref.edgeIdentity;
        if (key && key->name == ref.name && norm(key->capNormal) > 0. &&
            projected.distance > placementTolerance(point,edge.tolerance)) {
            const double shift = dot(edge.curve->point(edge.range.lo)-key->samples[0],key->capNormal);
            if (transportedCap(edge,*key,shift))
                p = projectPoint(*edge.curve,key->samples[0]+shift*key->capNormal,edge.range).point;
        }
        EdgePoint next{p.x(),p.y(),p.z(),id.index,int(edge.curve->type()),edgeContext(body,id),ref.role,ref.name};
        if (!isCompactName(ref.name)) {
            const auto names = elementNamesOf(body);
            if (names) {
                const auto ids = edgeNames(*names,ref.name.toStdString());
                if (std::find(ids.begin(),ids.end(),id.index) == ids.end())
                    nameReference(body,EntityKind::Edge,id.index,next);
            }
        }
        rememberIdentity(body,id,next);
        ref = std::move(next);
        return true;
    } catch (const std::exception &) {
        // Una proiezione non disponibile lascia intatta la presa precedente.
        return false;
    }
}
}

void refreshEdgeWitnesses(ExtrusionObject &feature, const QVector<ExtrusionObject> &features) {
    if (feature.suppressed || !feature.error.isEmpty()) return;
    visitGeometryRefs(feature, [&](GeometryRef &ref, GeometryRefFamily family, int) {
        if (ref.kind == 4) refreshWitness(ref.point,ref.index,ref.featureId,features);
        else if (ref.kind == 3 || family == GeometryRefFamily::Extent) refreshBoundary(ref,features);
    });
    // Pareti interna ed esterna dello spessore possono ereditare
    // lo stesso nome. Ricordare l'intero gruppo di contorni orientati
    // solo sulla base già verificata, prima che una quota la sposti.
    if (!feature.offsetFaces.isEmpty() && feature.firstBody >= 0 && feature.firstBody < features.size()) {
        const auto &source = features.at(feature.firstBody);
        if (source.forgeBody && source.error.isEmpty() && !source.suppressed) {
            for (auto &ref : feature.offsetFaces) {
                if (ref.name.isEmpty() || isCompactName(ref.name)) continue;
                TopologyReferenceResolution info;
                const auto face = resolveFaceReference(*source.forgeBody,ref,0.,ReferenceState::Same,&info);
                if (face.valid() && info.method == TopologyResolutionMethod::Name)
                    rememberFace(*source.forgeBody,face,ref);
            }
        }
    }
    // Dopo un riordino della storia, la base di un raccordo può essere
    // diversa da quella del clic. Riassociare solo il gruppo intero, con
    // una costruzione riuscita e tutte le prese ancora sui bordi nominati.
    if (feature.feature == BodyFeature::Blend && !feature.referenceResolutions.isEmpty() && feature.forgeBody
        && feature.firstBody >= 0 && feature.firstBody < features.size() && !feature.blendEdges.isEmpty()
        && feature.blendBaseFeature != features.at(feature.firstBody).featureId) {
        auto updated = feature.blendEdges;
        for (auto &ref : updated)
            if (ref.role != kEdgePointEdge ||
                !refreshWitness(ref,feature.firstBody,0,features,ReferenceState::Other)) return;
        feature.blendEdges = std::move(updated);
        feature.blendBaseFeature = features.at(feature.firstBody).featureId;
        return;
    }
    if (feature.feature == BodyFeature::Blend || feature.feature == BodyFeature::SheetExtend ||
        (feature.feature == BodyFeature::SurfaceTools && feature.surfaceTool.mode == 0))
        for (auto &ref : feature.blendEdges)
            if (ref.role == kEdgePointEdge) refreshWitness(ref,feature.firstBody,feature.blendBaseFeature,features);
    if (feature.feature == BodyFeature::Helix && feature.helix.source == 1)
        refreshWitness(feature.helix.reference,feature.firstBody,0,features);
}

void refreshEdgeWitnesses(SketchObject &sketch, const QVector<ExtrusionObject> &features) {
    if (!sketch.referenceError.isEmpty()) return;
    visitSketchGeometryRefs(sketch, [&](GeometryRef &ref, SketchGeometryRefFamily family, int) {
        if (ref.kind == 4) refreshWitness(ref.point,ref.index,ref.featureId,features);
        else if (ref.kind == 3 || (family == SketchGeometryRefFamily::Support && sketch.supportError.isEmpty()))
            refreshBoundary(ref,features,family == SketchGeometryRefFamily::Support);
    });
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

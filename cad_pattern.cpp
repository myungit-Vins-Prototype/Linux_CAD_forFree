#include "cad_assembly_instance.h"
#include "fk_instance.h"
#include "cad_pattern.h"
#include "cad_assembly.h"
#include "cad_fill_pattern.h"
#include "cad_forge.h"
#include "cad_feature_dependencies.h"
#include "cad_element_names.h"
#include "fk_history_tools.h"

#include <cmath>
#include <exception>
#include <memory>
#include <map>
#include <set>

#include "cad_datum.h"
#include "fk_boolean.h"
#include "fk_topology.h"
#include "fk_sew.h"
#include "fk_mass.h"
#include "fk_classify.h"
#include "fk_transform.h"

namespace ForgeCad {
namespace {

using namespace Kernel;

void setError(QString *error, const QString &message) {
    if (error) *error = message;
}

// Le copie delle superfici restano shell indipendenti, anche se coincidenti.
// La cucitura cambierebbe i bordi e potrebbe creare una topologia non manifold.
ForgeBody collectSheets(const std::vector<ForgeBody> &bodies) {
    std::vector<HistoryLink> faceOrigins,edgeOrigins,pointOrigins;
    std::vector<Vec3> points;
    std::vector<double> tolerances;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    for(std::size_t operand=0;operand<bodies.size();++operand) {
        const Body &body=*bodies[operand];
        std::map<int, int> pointOf, edgeOf;
        std::set<int> used;
        for (EdgeId e : body.edges()) used.insert({body.edgeStart(e).index, body.edgeEnd(e).index});
        for (VertexId v : body.vertices()) {
            if (!used.count(v.index)) continue;
            pointOf[v.index] = int(points.size());
            points.push_back(body.vertex(v).point);
            pointOrigins.push_back({int(operand),EntityKind::Vertex,v.index,HistoryRelation::Same});
            tolerances.push_back(body.vertex(v).tolerance);
        }
        for (EdgeId e : body.edges()) {
            const Edge &edge = body.edge(e);
            edgeOf[e.index] = int(edges.size());
            edgeOrigins.push_back({int(operand),EntityKind::Edge,e.index,HistoryRelation::Same});
            edges.push_back({pointOf.at(body.edgeStart(e).index), pointOf.at(body.edgeEnd(e).index),
                             edge.curve, edge.range, edge.tolerance});
        }
        for (FaceId f : body.faces()) {
            const Face &face = body.face(f);
            Body::BuildFace copy;
            copy.surface = face.surface;
            copy.sense = face.sense;
            for (LoopId l : face.loops) {
                std::vector<Body::BuildFin> loop;
                for (FinId id : body.loopFins(l)) {
                    const Fin &fin = body.fin(id);
                    loop.push_back({edgeOf.at(fin.edge.index), fin.sense, fin.pcurve, fin.pcurveTolerance});
                }
                if (!loop.empty()) copy.loops.push_back(std::move(loop));
            }
            faceOrigins.push_back({int(operand),EntityKind::Face,f.index,HistoryRelation::Same});
            faces.push_back(std::move(copy));
        }
    }
    Body result = Body::buildSheet(points, edges, faces);
    // I vertici isolati delle facce senza bordo sono aggiunti dopo i punti.
    std::size_t k = 0;
    for (VertexId v : result.vertices())
        if (k < tolerances.size()) result.vertex(v).tolerance = tolerances[k++];
    std::vector<const Body *> pointers;for(const auto &b:bodies)pointers.push_back(b.get());
    auto history=makeHistory(pointers,result);
    const auto fs=result.faces();for(std::size_t i=0;i<fs.size();++i)history.declareOrigins(EntityKind::Face,fs[i].index,{faceOrigins[i]});
    const auto es=result.edges();for(std::size_t i=0;i<edgeOrigins.size();++i)history.declareOrigins(EntityKind::Edge,es.at(i).index,{edgeOrigins[i]});
    const auto vs=result.vertices();for(std::size_t i=0;i<pointOrigins.size();++i)history.declareOrigins(EntityKind::Vertex,vs.at(i).index,{pointOrigins[i]});
    const auto geometry=Kernel::publishBody(std::move(result));registerDeclaredHistory(geometry,bodies,std::move(history));return geometry;
}

static ForgeBody moved(const ForgeBody &base,const Transform3 &transform, int occurrence = 0) {
    BodyHistory history;
    Body body = transformBody(*base,transform,&history);
    DeclaredAliases labels;
    if (occurrence) {
        // Conservare l'istanza prima che collectSheets o la booleana
        // riuniscano i collegamenti alla medesima sorgente.
        labels.edges.resize(std::size_t(history.resultSize(EntityKind::Edge)));
        for (auto e : body.edges())
            labels.edges[std::size_t(e.index)].push_back("@copy." + std::to_string(occurrence));
    }
    const auto result = Kernel::publishBody(std::move(body));
    registerDeclaredHistory(result,{base},std::move(history),std::move(labels));
    return result;
}
// Nell'unione di istanze disgiunte la booleana può dichiarare solo le
// facce. Prima di ricondurre la storia alla base comune, conserva anche
// l'operando degli spigoli che riusano proprio la stessa curva e lo stesso
// intervallo. Una curva condivisa da più tratti non prova la provenienza.
ForgeBody uniteInstances(const ForgeBody &first, const ForgeBody &second) {
    BodyHistory history;
    auto result = Kernel::booleanOperation(*first,*second,Kernel::BooleanOperation::Unite,{},&history);
    std::map<const Curve<3> *,HistoryLink> source;
    const ForgeBody operands[]{first,second};
    for (int i = 0; i < 2; ++i) {
        for (auto id : operands[i]->edges()) {
            const auto &edge = operands[i]->edge(id);
            const auto inserted = source.emplace(edge.curve.get(),HistoryLink{i,EntityKind::Edge,id.index,HistoryRelation::Same});
            if (!inserted.second) inserted.first->second.operand = -1;
        }
    }
    for (auto id : result.edges()) {
        if (history.isDeclared(EntityKind::Edge,id.index)) continue;
        const auto &edge = result.edge(id);
        const auto found = source.find(edge.curve.get());
        if (found == source.end() || found->second.operand < 0) continue;
        const auto &from = found->second;
        const auto &original = operands[from.operand]->edge(EdgeId(from.index));
        if (edge.range.lo == original.range.lo && edge.range.hi == original.range.hi)
            history.declareOrigins(EntityKind::Edge,id.index,{from});
    }
    const auto body = Kernel::publishBody(std::move(result));
    registerDeclaredHistory(body,{first,second},std::move(history));
    return body;
}


// Unione a coppie (albero bilanciato): le booleane restano tra corpi piccoli.
ForgeBody uniteAll(std::vector<ForgeBody> bodies) {
    while (bodies.size() > 1) {
        std::vector<ForgeBody> next;
        for (std::size_t k = 0; k + 1 < bodies.size(); k += 2) next.push_back(uniteInstances(bodies[k],bodies[k+1]));
        if (bodies.size() % 2) next.push_back(std::move(bodies.back()));
        bodies = std::move(next);
    }
    return std::move(bodies.front());
}

}

bool patternFeatureSupported(const ExtrusionObject &source) {
    if (source.operation >= 0) return source.operation == 0 || source.operation == 2;
    return mergingFeature(source) && source.mergeOperation != 0 && !source.mergeBodies.isEmpty()
        && !(source.feature == BodyFeature::Sweep && source.sweepSurface);
}

bool patternPlacements(const PatternParameters &p, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                       std::vector<Transform3> &placements, QString *error, int source) {
    if (p.kind >= 3) return fillPatternPlacements(p, source, owner, sketches, bodies, placements, error);
    placements.clear();
    constexpr quint64 maximumPlacements = 500;
    const auto resolve = [&](int k, ResolvedRef &r) {
        if (k >= p.refs.size() || p.refs.at(k).kind < 0) {
            setError(error, k == 0 ? QStringLiteral("Manca il riferimento della ripetizione.") : QStringLiteral("Manca la seconda direzione."));
            return false;
        }
        QString reason;
        if (!resolveGeometryRef(p.refs.at(k), owner, sketches, bodies, r, &reason)) {
            setError(error, QStringLiteral("Riferimento della ripetizione non valido: %1.").arg(reason));
            return false;
        }
        return true;
    };
    // Direzione di una retta o normale di un piano.
    const auto direction = [&](int k, bool flip, Vec3 &d) {
        ResolvedRef r;
        if (!resolve(k, r)) return false;
        if (!r.hasLine && !r.hasPlane) {
            setError(error, QStringLiteral("La direzione deve essere una retta (asse, spigolo rettilineo, segmento) o un piano (la normale)."));
            return false;
        }
        d = flip ? -r.direction : r.direction;
        return true;
    };
    const auto nonFinitePlacement = [&] {
        placements.clear();
        setError(error, QStringLiteral("Posizione di ripetizione non finita."));
        return false;
    };
    switch (p.kind) {
    case 0: {
        if (p.count < 1 || p.count2 < 1 || (p.count == 1 && p.count2 == 1))
            return setError(error, QStringLiteral("Servono almeno due istanze.")), false;
        // Conta prima di generare o risolvere la geometria. La divisione evita
        // anche l'overflow del prodotto dei conteggi letti dal documento.
        if (quint64(p.count) > (maximumPlacements + 1) / quint64(p.count2))
            return setError(error, QStringLiteral("Troppe istanze (al massimo 500).")), false;
        const auto copies = std::size_t(p.count) * std::size_t(p.count2) - 1;
        if ((p.count > 1 && !std::isfinite(p.spacing)) || (p.count2 > 1 && !std::isfinite(p.spacing2)))
            return setError(error, QStringLiteral("Il passo deve essere finito.")), false;
        if (!(std::fabs(p.spacing) > 1e-9) || (p.count2 > 1 && !(std::fabs(p.spacing2) > 1e-9)))
            return setError(error, QStringLiteral("Il passo deve essere diverso da zero.")), false;
        Vec3 d1, d2;
        if (!direction(0, p.flip, d1)) return false;
        if (p.count2 > 1 && !direction(1, p.flip2, d2)) return false;
        if (p.count2 > 1 && norm(cross(d1, d2)) < 1e-9) return setError(error, QStringLiteral("Le due direzioni sono parallele.")), false;
        placements.reserve(copies);
        for (int j = 0; j < p.count2; ++j) {
            const Vec3 rowOffset = j > 0 ? j * p.spacing2 * d2 : Vec3{};
            for (int i = 0; i < p.count; ++i) {
                if (i == 0 && j == 0) continue;
                const Vec3 offset = i > 0 ? i * p.spacing * d1 + rowOffset : rowOffset;
                if (!isFinite(offset)) return nonFinitePlacement();
                placements.push_back(Transform3::translation(offset));
            }
        }
        break;
    }
    case 1: {
        if (p.count < 2) return setError(error, QStringLiteral("Servono almeno due istanze.")), false;
        if (quint64(p.count) - 1 > maximumPlacements)
            return setError(error, QStringLiteral("Troppe istanze (al massimo 500).")), false;
        ResolvedRef r;
        if (!resolve(0, r)) return false;
        if (!r.hasLine) return setError(error, QStringLiteral("L'asse deve essere una retta (asse del modello, spigolo rettilineo, faccia cilindrica o conica, segmento).")), false;
        if (!std::isfinite(p.angle)) return setError(error, QStringLiteral("L'angolo deve essere finito.")), false;
        double step = p.angle;
        if (p.spread) step = std::fabs(std::fabs(p.angle) - 360.0) < 1e-9 ? p.angle / p.count : p.angle / (p.count - 1);
        if (!(std::fabs(step) > 1e-9)) return setError(error, QStringLiteral("L'angolo deve essere diverso da zero.")), false;
        const Vec3 axis = p.flip ? -r.direction : r.direction;
        placements.reserve(std::size_t(p.count) - 1);
        for (int i = 1; i < p.count; ++i) {
            const double angle = i * step * kPi / 180.0;
            if (!std::isfinite(angle)) return nonFinitePlacement();
            const auto rotation = Transform3::rotation(r.point, axis, angle);
            if (!isFinite(rotation.translationPart())) return nonFinitePlacement();
            placements.push_back(rotation);
        }
        break;
    }
    case 2: {
        ResolvedRef r;
        if (!resolve(0, r)) return false;
        if (!r.hasPlane) return setError(error, QStringLiteral("Lo specchio vuole un piano (di riferimento, di costruzione o una faccia piana).")), false;
        placements.push_back(Transform3::reflection(r.point, r.direction));
        break;
    }
    default:
        return setError(error, QStringLiteral("Tipo di ripetizione non valido.")), false;
    }
    // Filtra dopo aver numerato tutte le posizioni: un'esclusione non sposta
    // le altre e un indice temporaneamente fuori conteggio resta memorizzato.
    for (std::size_t i = placements.size(); i > 0; --i)
        if (p.excluded.contains(int(i))) placements.erase(placements.begin() + (i - 1));
    return true;
}

QVector<ForgeBody> forgePatternComponents(const ForgeBody &result, QString *error) {
    if (!result) return {};
    try {
        const auto shells = result->shells();
        if (shells.size() <= 1) return {result};
        const auto extract = [&](const std::vector<FaceId> &faces) {
            BodyHistory history;
            Body piece = facesAsSheet(*result, faces, &history);
            if (!result->isSheet())
                for (auto region : piece.regions())
                    if (region != piece.exteriorRegion()) piece.region(region).solid = true;
            const auto body = Kernel::publishBody(std::move(piece));
            registerDeclaredHistory(body, {result}, std::move(history));
            return body;
        };
        QVector<ForgeBody> pieces;
        std::vector<double> volumes;
        std::vector<std::vector<FaceId>> groups;
        for (auto shell : shells) {
            groups.push_back(result->shell(shell).faces);
            pieces.append(extract(groups.back()));
            if (!result->isSheet()) volumes.push_back(massProperties(*pieces.last()).volume);
        }
        if (result->isSheet()) return pieces;
        // Le shell interne hanno verso opposto. Non diventano solidi separati:
        // vanno nel piu' piccolo involucro positivo contenente un loro punto.
        std::vector<bool> internal(shells.size(), false);
        for (std::size_t i = 0; i < shells.size(); ++i) if (volumes[i] < 0) {
            const Vec3 point = pieces[int(i)]->vertex(pieces[int(i)]->vertices().front()).point;
            int owner = -1;
            for (std::size_t j = 0; j < shells.size(); ++j)
                if (volumes[j] > 0 && (owner < 0 || volumes[j] < volumes[owner])
                    && SolidClassifier(*pieces[int(j)], linearResolution()).classify(point) == PointLocation::Inside)
                    owner = int(j);
            if (owner < 0) throw std::domain_error("shell interna priva di involucro");
            groups[owner].insert(groups[owner].end(), groups[i].begin(), groups[i].end());
            internal[i] = true;
        }
        QVector<ForgeBody> separated;
        for (std::size_t i = 0; i < shells.size(); ++i) if (!internal[i]) {
            if (!(volumes[i] > 0)) throw std::domain_error("componente solida senza volume positivo");
            separated.append(groups[i].size() == result->shell(shells[i]).faces.size() ? pieces[int(i)] : extract(groups[i]));
        }
        if (separated.size() == 1) return {result};
        return separated;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Separazione della ripetizione non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return {};
    }
}

ForgeBody forgePatternBodies(const std::vector<ForgeBody> &bodies, QString *error) {
    if (bodies.empty()) return setError(error, QStringLiteral("Nessuna istanza.")), nullptr;
    try {
        for (const auto &body : bodies)
            if (!body || body->isSheet() != bodies.front()->isSheet())
                return setError(error, QStringLiteral("Le istanze devono essere tutte solide o tutte superfici.")), nullptr;
        if (bodies.size() == 1) return bodies.front();
        return bodies.front()->isSheet() ? collectSheets(bodies) : uniteAll(bodies);
    } catch (const std::exception &failure) {
        setError(error, QString::fromUtf8(failure.what())); return nullptr;
    }
}

ForgeBody forgePattern(const ForgeBody &base, const std::vector<Transform3> &placements, bool keepOriginal, QString *error) {
    if (!base) return setError(error, QStringLiteral("Il corpo da ripetere non ha geometria valida.")), nullptr;
    try {
        std::vector<ForgeBody> copies;
        if (keepOriginal) copies.push_back(base);
        int occurrence = 0;
        for (const Transform3 &t : placements) copies.push_back(moved(base,t,++occurrence));
        if (copies.empty()) return setError(error, QStringLiteral("Nessuna istanza.")), nullptr;
        if (copies.size() == 1) return copies.front();
        if (base->isSheet()) return collectSheets(copies);
        return uniteAll(std::move(copies));
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Ripetizione non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgePatternFeature(const ForgeBody &target, const ForgeBody &tool, ::BooleanOperation operation, const std::vector<Transform3> &placements,
                              QString *error, bool keepOriginal) {
    if (!target || !tool) return setError(error, QStringLiteral("Gli operandi della funzione non hanno geometria valida.")), nullptr;
    if (operation != ::BooleanOperation::Union && operation != ::BooleanOperation::Difference)
        return setError(error, QStringLiteral("Si ripetono solo le unioni e le differenze.")), nullptr;
    try {
        std::vector<ForgeBody> tools;
        if (keepOriginal) tools.push_back(tool);
        int occurrence = 0;
        for (const Transform3 &t : placements) tools.push_back(moved(tool,t,++occurrence));
        if (tools.empty()) return setError(error, QStringLiteral("Nessuna occorrenza attiva.")), nullptr;
        const auto allTools=uniteAll(std::move(tools));
        const auto result=forgeBooleanWithHistory(target,allTools,operation==::BooleanOperation::Union?Kernel::BooleanOperation::Unite:Kernel::BooleanOperation::Subtract);
        if (result->faces().empty()) return setError(error, QStringLiteral("Il risultato e' vuoto.")), nullptr;
        return result;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Ripetizione della funzione non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeMoveBody(const ForgeBody &base, const TransformParameters &move, int mobile, int owner, const QVector<SketchObject> &sketches,
                        const QVector<ExtrusionObject> &bodies, QString *error) {
    if (!base) {
        setError(error, QStringLiteral("Il corpo da spostare non ha geometria."));
        return nullptr;
    }
    if (!move.copy && mobile>=0 && mobile<bodies.size() && !bodies.at(mobile).suppressed &&
        bodies.at(mobile).move.mate.kind==MateKind::Fixed) {
        setError(error,QStringLiteral("Sblocca il componente prima di spostarlo."));
        return nullptr;
    }
    try {
        if (move.mate.kind != MateKind::None) {
            Transform3 pose;
            if (!assemblyPlacement(move.mate, mobile, owner, sketches, bodies, pose, error)) return nullptr;
            if (mobile>=0 && mobile<bodies.size() && instanceSource(bodies.at(mobile),mobile,bodies)>=0) {
                BodyHistory history;
                auto result=Kernel::publishBody(placeInstance(*base,pose,&history));
                registerDeclaredHistory(result,{base},std::move(history));
                registerInstancePose(result,base,pose);
                return result;
            }
            return moved(base, pose);
        }
        Transform3 m = Transform3::translation(Vec3(move.translation[0], move.translation[1], move.translation[2]));
        if (std::fabs(move.angle) > 1e-12) {
            ResolvedRef axis;
            QString why;
            if (!resolveGeometryRef(move.axis, owner, sketches, bodies, axis, &why) || !axis.hasLine) {
                setError(error, QStringLiteral("L'asse della rotazione non e' valido%1.").arg(why.isEmpty() ? QString() : QStringLiteral(": ") + why));
                return nullptr;
            }
            m = m * Transform3::rotation(axis.point, axis.direction, move.angle * M_PI / 180.0);
        }
        return moved(base,m);
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Spostamento non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

}

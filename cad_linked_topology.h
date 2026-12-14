#pragma once

#include "cad_element_names.h"
#include "cad_linked_part.h"
#include "cad_topology_ref.h"
#include "fk_classify.h"
#include "fk_curve_algo.h"
#include "fk_surface_algo.h"
#include "fk_precision.h"
#include <QCryptographicHash>
#include <QHash>

namespace ForgeCad::LinkedTopology {
using namespace Kernel;

// La stessa parte può comparire più volte e avere facce coincidenti.
// La chiave del componente segue la catena degli ID dei corpi nel sottoassieme.
struct Origin { QByteArray owner, name; };
using Table = QHash<quint64,Origin>;
inline quint64 key(int kind, int index) { return (quint64(kind)<<32) | quint32(index); }
inline QByteArray digest(const QByteArray &text) {
    return QCryptographicHash::hash(text,QCryptographicHash::Sha256).left(16);
}
inline Table table(const QByteArray &data) {
    Table result;
    if (!data.startsWith("FBR3") && !data.startsWith("FBR4")) return result;
    const auto end = LinkedPart::recordsEnd(data);
    for (qsizetype i=LinkedPart::headerSize+4; i<end; i+=LinkedPart::recordSize) {
        const auto id=key(data.at(i),qFromBigEndian<qint32>(data.constData()+i+1));
        result.insert(id,{data.mid(i+5,16),data.mid(i+21,16)});
    }
    return result;
}

inline int baseOf(const QVector<ExtrusionObject> &bodies,int index) {
    while (index>=0 && index<bodies.size()) {
        const auto &body=bodies.at(index);
        if (body.feature!=BodyFeature::Transform || body.firstBody<0 || body.firstBody>=index) break;
        index=body.firstBody;
    }
    return index;
}

inline QByteArray records(const QVector<ExtrusionObject> &bodies,const QVector<int> &tips,
                          const Body &shape,const BodyHistory *collection) {
    QVector<Table> nested;
    for (int tip:tips) nested.append(table(bodies.at(baseOf(bodies,tip)).importData));
    QByteArray data;
    const auto add=[&](EntityKind kind,int index) {
        int component=0,local=index;
        if (collection) {
            const auto &link=collection->origins(kind,index).at(0);
            component=link.operand;
            local=link.index;
        }
        const int role=3+int(kind);
        const auto &source=bodies.at(tips.at(component));
        const auto child=nested.at(component).value(key(role,local));
        const auto owner=digest(QByteArray::number(source.modelBodyId)+"/"+child.owner);
        auto name=child.name;
        if (name.isEmpty()) {
            const auto label=elementName(*source.forgeBody,kind,local);
            // I nomi F<indice> degli importati descrivono soltanto l'ordine locale.
            name=label.isEmpty() || label.contains(":F") ? QByteArray(16,0) : digest(label.toUtf8());
        }
        data.append(char(role));
        const auto id=qToBigEndian(qint32(index));
        data.append(reinterpret_cast<const char *>(&id),4);
        data+=owner;
        data+=name;
    };
    for (auto v:shape.vertices()) add(EntityKind::Vertex,v.index);
    for (auto e:shape.edges()) add(EntityKind::Edge,e.index);
    for (auto f:shape.faces()) add(EntityKind::Face,f.index);
    return data;
}

// Una trasformazione rigida conserva indici, parametri delle curve e coordinate UV.
// Riporta il punto selezionato al sistema locale della B-rep importata.
inline Vec3 localPoint(const Body &picked,const Body &base,const GeometryRef &ref) {
    const auto &p=ref.point;
    const Vec3 point(p.x,p.y,p.z);
    if (ref.kind==3) return base.vertex(VertexId(p.subshape)).point;
    if (ref.kind==4) {
        const EdgeId id(p.subshape);
        const auto &e=picked.edge(id);
        return base.edge(id).curve->point(projectPoint(*e.curve,point,e.range).parameter);
    }
    const FaceId id(p.subshape);
    const auto uv=projectPoint(*picked.face(id).surface,point);
    return base.face(id).surface->point(uv.u,uv.v);
}

inline bool rebind(GeometryRef &ref,const Body &picked,const Body &before,const Body &after,
                   const Table &oldKeys,const Table &newKeys,bool unchanged) {
    const int kind=ref.kind,old=ref.point.subshape;
    if (old<0 || (kind==3 && (!before.contains(VertexId(old)) || !picked.contains(VertexId(old))))
        || (kind==4 && (!before.contains(EdgeId(old)) || !picked.contains(EdgeId(old))))
        || (kind==5 && (!before.contains(FaceId(old)) || !picked.contains(FaceId(old))))) return false;
    const auto origin=oldKeys.value(key(kind,old));
    if (!oldKeys.isEmpty() && origin.owner.isEmpty()) return false;
    const auto point=localPoint(picked,before,ref);
    const double tol=std::max(linearResolution(),1e-8);
    QVector<int> named,compatible;
    const auto consider=[&](int id) {
        const auto current=newKeys.value(key(kind,id));
        if (current.owner.isEmpty() || (!origin.owner.isEmpty() && origin.owner!=current.owner)) return;
        compatible.append(id);
        if (origin.name==current.name && origin.name!=QByteArray(16,0)) named.append(id);
    };
    if (kind==3) {
        for (auto id:after.vertices()) consider(id.index);
    } else if (kind==4) {
        const auto &edge=before.edge(EdgeId(old));
        for (auto id:after.edges()) if (after.edge(id).curve->type()==edge.curve->type()) consider(id.index);
    } else {
        const auto &face=before.face(FaceId(old));
        for (auto id:after.faces()) if (after.face(id).surface->type()==face.surface->type()) consider(id.index);
    }
    int chosen=-1;
    if (named.size()==1) chosen=named.first();
    else if (unchanged && named.isEmpty() && compatible.contains(old)
             && (origin.owner.isEmpty() || origin.name==QByteArray(16,0))) chosen=old;
    else {
        // Faccia divisa o nome storico assente: soltanto la porzione che contiene
        // il punto originale, mai la faccia semplicemente più vicina.
        for (int id:(named.isEmpty()?compatible:named)) {
            if (kind==3) {
                if (distance(after.vertex(VertexId(id)).point,point)>tol) continue;
            } else if (kind==4) {
                const auto &edge=after.edge(EdgeId(id));
                const auto &prev=before.edge(EdgeId(old));
                const auto a=projectPoint(*edge.curve,point,edge.range);
                const auto b=projectPoint(*prev.curve,point,prev.range);
                if (a.distance>tol || norm(cross(normalized(edge.curve->derivative(a.parameter)),
                    normalized(prev.curve->derivative(b.parameter))))>1e-7) continue;
            } else {
                const auto &face=after.face(FaceId(id)), &prev=before.face(FaceId(old));
                if (!sameSurface(*face.surface,*prev.surface,tol)
                    || classifyPointOnFace(after,FaceId(id),point,tol)==PointLocation::Outside) continue;
                const auto a=projectPoint(*face.surface,point),b=projectPoint(*prev.surface,point);
                if (dot(face.surface->normal(a.u,a.v),prev.surface->normal(b.u,b.v))
                    *(face.sense==prev.sense ? 1 : -1)<0.999999) continue;
            }
            if (chosen>=0) return false;
            chosen=id;
        }
    }
    if (chosen<0) return false;
    const auto role=ref.point.role;
    if (kind==3) ref.point=vertexReference(after,VertexId(chosen));
    if (kind==4) {
        const auto &edge=after.edge(EdgeId(chosen));
        ref.point=edgeReference(after,EdgeId(chosen),projectPoint(*edge.curve,point,edge.range).point);
    }
    if (kind==5) {
        const auto id=FaceId(chosen);
        auto anchor=projectPoint(*after.face(id).surface,point).point;
        if (classifyPointOnFace(after,id,anchor,tol)==PointLocation::Outside && !faceInteriorPoint(after,id,anchor)) return false;
        ref.point=faceReference(after,id,anchor);
    }
    ref.point.role=role;
    return !ref.point.name.isEmpty();
}

// Le pose definitive sono note soltanto dopo la soluzione di tutti i vincoli.
// Salva i punti nella posa della feature effettivamente selezionata.
inline void updateAnchors(QVector<ExtrusionObject> &bodies,const QVector<int> &changed) {
    for (int j=0;j<bodies.size();++j) for (auto &ref:bodies[j].move.mate.refs) {
        if (ref.kind<3 || ref.kind>5 || ref.index<0 || ref.index>=j) continue;
        const int base=baseOf(bodies,ref.index);
        if (base==ref.index || !changed.contains(base)) continue;
        const auto &original=bodies.at(base).forgeBody, &posed=bodies.at(ref.index).forgeBody;
        if (!original || !posed) continue;
        const auto point=localPoint(*original,*posed,ref);
        ref.point.x=point.x(); ref.point.y=point.y(); ref.point.z=point.z();
    }
}
}

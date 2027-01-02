#include "fk_instance.h"
#include "cad_assembly_instance.h"
#include "cad_volume_structure.h"
#include "cad_memory.h"
#include <QSettings>
#include "cad_document_io.h"
#include "cad_thread.h"
#include "cad_spatial_sketch.h"
#include "cad_sketch_apparent.h"
#include "cad_surface_tools.h"
#include "cad_document_read.h"
#include "cad_workspace.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <exception>
#include <memory>
#include <string>
#include <vector>

#include <QBuffer>
#include <QtEndian>
#include <QElapsedTimer>
#include <QSet>
#include <QCryptographicHash>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QSaveFile>

#include "cad_constraints.h"
#include "cad_sketch_edit.h"
#include "cad_ellipse.h"
#include "cad_model_history.h"
#include "cad_history_chain.h"
#include "cad_element_names.h"
#include "cad_feature_dependencies.h"
#include "cad_extrude.h"
#include "cad_snapshot_chunks.h"
#include "cad_topology_ref.h"
#include "fk_body_io.h"
#include "fk_classify.h"
#include "fk_parallel.h"
#include "forgecad_source_hash.h"

namespace ForgeCad {
namespace {

using ReadStream = DocumentReadDetail::DataStream;

constexpr char kMagic[4] = {'F', 'C', 'A', 'D'};
// Versioni: 1 prima; 2 aggiunge il piano degli schizzi su una faccia (SketchFrame, faceSource);
// 3 i vincoli geometrici come oggetti (i vecchi dati si convertono all'apertura);
// 4 la posizione delle quote e l'orientamento degli assi del documento;
// 5 taglio ed estensione delle superfici (piano e punto del taglio, tipo dell'estensione);
// 6 scala dei corpi, smussi con due distanze o distanza e angolo; 7 elica, sweep, loft;
// 8 corpi importati (STEP/IGES) e piani di costruzione, schizzi sui piani di costruzione;
// 9 corpi importati come testo STEP; 10 ripetizioni dei corpi; 11 ripetizioni
// parametriche negli schizzi (vincolo Pattern), estrusioni fino a un
// riferimento e fuse con altri solidi, booleane con piu' strumenti.
// 12 curve di riferimento prese dai corpi (nodi e grado), spostamento dei corpi.
// 13 assi di simmetria degli schizzi, simmetrie (terzo riferimento dei vincoli), quote di raggio e diametro dall'asse.
// 14 copia dei corpi calcolati dopo la definizione (stessa definizione del 13).
// 15 curve guida, continuita' G0/G1/G2 e influenze del loft.
// 16 collegamento delle coppie di maniglie tangenti delle spline.
// 17 catene parziali di schizzo per sweep e guide del loft.
// 18 grado di continuita' imposto dalle guide del loft.
// 19 identita' persistenti delle feature e corpi logici della storyboard.
// 20 riferimenti persistenti a feature e sotto-entita' topologiche; 21
// estrusione nei due versi; 22 colore della mesh dei corpi logici.
// 23 offset di superficie e cucitura.
// 24 loft e sweep di superficie (senza coperchi), superficie rigata (le due
// catene di riferimenti), superficie planare (bordi scelti nella vista).
// 25 svuotamento dei solidi; 26 unita' lineare preferita del documento;
// 27 filettature parametriche su facce cilindriche o coniche; 28 componenti
// connesse separate prodotte dall'eliminazione delle facce. 29 riferimenti di
// faccia dei raccordi; 30 asse della rivoluzione scelto nella vista;
// 31 settore delle quote d'angolo (`SketchConstraint::angleSides`).
// 32 mantenimento della cucitura dell’offset.
// 37 quota associativa degli offset di schizzo.
// 38 taglio superficie con la proiezione di uno schizzo e curve proiettate.
// 39 spessore delle superfici (lato e direzione).
// 40 facce adiacenti e continuita' dei profili per loft e superficie rigata.
// 41 vincolo Pierce associativo a una faccia esterna.
// 42 sezioni e guide loft da bordi; 43 ordine delle guide.
// 44 estrazione associativa di curve 3D, segmento e vista salvata del taglio.
// 45 schizzi spaziali con entita' e punti XYZ in double.
// 50 identita' del documento, check-in archiviato e base della copia di lavoro.
// 51 schizzi autonomi nella storyboard e appoggio associativo su faccia.
// 52 punti autonomi nello schizzo (DrawingTool::Point).
// 53 strumenti sulle superfici e relative estensioni opzionali SRF1.
// 54 nomi topologici di appoggi schizzo e superfici dei vincoli Pierce.
// 57 riferimenti associativi dello schizzo (sorgente persistente e cache).
// 60 visibilita delle conversioni esplicite, distinta dalle cache automatiche.
// 61 verso normale indipendente per i profili iniziale/finale del loft.
// 68 nomi leggibili delle sorgenti associative, conservati dopo eliminazione.
// 69 contorni apparenti associativi: faccia e lato analitico nel GeometryRef dello schizzo.
// 70 ellisse definita dai quattro estremi quotabili dei due assi (EllipseExtremes).
// 62 condizioni trasversali alle guide e riferimenti ai loro appoggi.
// 91 quote associative di distanza massima su cerchi e archi.
// 92 quote associative di distanza minima su cerchi e archi.
// 93 divisione associativa di una superficie con tutte le facce mantenute.
// 97 catene cinematiche piane chiuse.
// 99 vincoli di coincidenza planare e fissaggio nel formato nativo.
// 101 percorso HDRI opzionale nel blocco RND5.
// 100 chiusura opzionale a raggio zero sui vertici misti di ordine superiore.
// 98 materiale, texture e composizione fotografica del pavimento.
// 96 soluzione simultanea dei vincoli e posa libera.
// 95 vincoli di assieme.
// 94 indice di rifrazione del materiale per corpo.
constexpr quint16 kVersion = kDocumentFormatVersion;
constexpr quint8 kZlib = 1;
constexpr quint8 kZstd = 2;

// Controllo strutturale della legge; apertura e verso del percorso sono
// verificati dal kernel sulla topologia, anche quando manca la cache.
bool validFilletRadii(const QVector<double> &values) {
    bool positive = values.isEmpty();
    for (int i = 0; i < values.size(); ++i) {
        const double radius = values[i];
        if (!std::isfinite(radius) || radius < 0.0 ||
            (radius == 0.0 && i != 0 && i + 1 != values.size())) return false;
        positive = positive || radius > 0.0;
    }
    return positive;
}

void write(QDataStream &out, const CurveObject &curve) {
    out << qint32(curve.tool) << curve.controlPoints << curve.weights << curve.tangentHandles << qint32(curve.sides)
        << curve.construction;
    out << curve.knots << qint32(curve.degree);  // formato 12
    out << curve.tangentLinked;                  // formato 16
}

bool validStoredEllipse(const CurveObject &curve, quint16 version, bool geometry) {
    if (curve.tool != DrawingTool::EllipseExtremes) return true;
    if (version < 70 || curve.controlPoints.size() != 4 || !curve.weights.isEmpty() || !curve.knots.isEmpty()
        || !curve.tangentHandles.isEmpty() || !curve.tangentLinked.isEmpty()) return false;
    for (const auto &point : curve.controlPoints)
        if (!std::isfinite(point.x()) || !std::isfinite(point.y())) return false;
    QPointF center, axisA, axisB;
    return !geometry || ellipseAxes(curve, center, axisA, axisB);
}

void read(ReadStream &in, CurveObject &curve, quint16 version) {
    qint32 tool = 0, sides = 0;
    in >> tool >> curve.controlPoints >> curve.weights >> curve.tangentHandles >> sides >> curve.construction;
    curve.tool = DrawingTool(tool);
    curve.sides = sides;
    if (version >= 12) {
        qint32 degree = 3;
        in >> curve.knots >> degree;
        curve.degree = degree;
    }
    if (version >= 16) in >> curve.tangentLinked;
    // Il profilo del documento arriva dopo gli schizzi nel payload: qui
    // solo struttura/numeri; la geometria viene validata dopo averlo letto.
    if (tool < int(DrawingTool::Line) || tool > int(DrawingTool::EllipseExtremes)
        || !validStoredEllipse(curve, version, false)) in.setStatus(QDataStream::ReadCorruptData);
}

void write(QDataStream &out, const CoincidentConstraint &c) {
    out << qint32(c.firstKind) << qint32(c.firstElement) << qint32(c.firstPoint) << qint32(c.secondKind)
        << qint32(c.secondElement) << qint32(c.secondPoint);
}

void read(ReadStream &in, CoincidentConstraint &c) {
    qint32 v[6] = {};
    for (qint32 &value : v) in >> value;
    c = {v[0], v[1], v[2], v[3], v[4], v[5]};
}

void writeRef(QDataStream &out, const ConstraintRef &r) { out << qint32(r.kind) << qint32(r.element) << qint32(r.point); }
void readRef(ReadStream &in, ConstraintRef &r) {
    qint32 kind = -1, element = -1, point = -1;
    in >> kind >> element >> point;
    r = {kind, element, point};
}

void writePathRef(QDataStream &out, const SketchPathRef &path) {
    out << qint32(path.sketch) << path.segments << path.curves;
}
bool readPathRef(ReadStream &in, SketchPathRef &path) {
    qint32 sketch = -1;
    in >> sketch >> path.segments >> path.curves;
    path.sketch = sketch;
    return in.status() == QDataStream::Ok;
}

void writePattern(QDataStream &out, const SketchPatternData &p) {
    out << qint32(p.kind) << quint32(p.sources.size());
    for (const ConstraintRef &r : p.sources) writeRef(out, r);
    out << quint32(p.copies.size());
    for (const ConstraintRef &r : p.copies) writeRef(out, r);
    out << qint32(p.count) << qint32(p.count2) << p.spacing << p.spacing2 << p.angle << p.spread << p.dimensioned << p.dimensioned2;
    for (const ConstraintRef &r : {p.direction, p.direction2, p.center, p.axis}) writeRef(out, r);
    out << p.directionAngle << p.directionAngle2 << p.centerPoint << p.axisPoint << p.axisDirection;
}

bool readCount(ReadStream &in, quint32 &count, quint32 minimumBytes = 1);

bool readPattern(ReadStream &in, SketchPatternData &p) {
    qint32 kind = 0, count = 0, count2 = 0;
    quint32 n = 0;
    in >> kind;
    if (!readCount(in, n, 12)) return false;
    p.sources.resize(int(n));
    for (ConstraintRef &r : p.sources) readRef(in, r);
    if (!readCount(in, n, 12)) return false;
    p.copies.resize(int(n));
    for (ConstraintRef &r : p.copies) readRef(in, r);
    in >> count >> count2 >> p.spacing >> p.spacing2 >> p.angle >> p.spread >> p.dimensioned >> p.dimensioned2;
    for (ConstraintRef *r : {&p.direction, &p.direction2, &p.center, &p.axis}) readRef(in, *r);
    in >> p.directionAngle >> p.directionAngle2 >> p.centerPoint >> p.axisPoint >> p.axisDirection;
    p.kind = kind;
    p.count = count;
    p.count2 = count2;
    return in.status() == QDataStream::Ok;
}

void writeRefs(QDataStream &out, const QVector<GeometryRef> &refs);
bool readRefs(ReadStream &in, QVector<GeometryRef> &refs, quint16 version);

void write(QDataStream &out, const SketchObject &sketch, quint16 version) {
    out << sketch.name << qint32(sketch.plane) << sketch.segments << sketch.constraints << sketch.segmentLengths
        << sketch.segmentAngles << sketch.visible << sketch.constructionSegments;
    out << quint32(sketch.curves.size());
    for (const CurveObject &curve : sketch.curves) write(out, curve);
    out << quint32(sketch.coincidentConstraints.size());
    for (const CoincidentConstraint &c : sketch.coincidentConstraints) write(out, c);
    for (double v : sketch.frame.origin) out << v;
    for (double v : sketch.frame.xAxis) out << v;
    for (double v : sketch.frame.normal) out << v;
    out << sketch.faceSource << sketch.customFrame;
    out << quint32(sketch.geometricConstraints.size());
    for (const SketchConstraint &c : sketch.geometricConstraints) {
        if (version >= 63) out << c.parameterId;
        out << qint32(c.type);
        for (const ConstraintRef &r : {c.first, c.second}) out << qint32(r.kind) << qint32(r.element) << qint32(r.point);
        out << c.value << c.positions << c.placement << c.placed;
        if (c.type == ConstraintType::Pierce) {
            out << bool(c.pierce);
            if (c.pierce) {
                writeRefs(out,{c.pierce->surface});
                if (version >= 54) out << c.pierce->surface.point.name;
                out << c.pierce->name << c.pierce->error << c.pierce->segments << quint32(c.pierce->curves.size());
                for (const auto &curve : c.pierce->curves) write(out,curve);
            }
        }
        if (c.type == ConstraintType::Pattern) writePattern(out, c.pattern);  // formato 11
        writeRef(out, c.third);                                               // formato 13
        out << qint32(c.angleSides);                                          // formato 31
        if (c.type == ConstraintType::Offset) {
            out << quint32(c.offset.sources.size());
            for (const auto &r : c.offset.sources) writeRef(out, r);
            out << quint32(c.offset.copies.size());
            for (const auto &r : c.offset.copies) writeRef(out, r);
            out << c.offset.reverse << c.offset.bothSides << c.offset.roundCorners;
        }
    }
    if (version >= 63) out << sketch.nextParameterId;
    out << qint32(sketch.datumPlane);  // formato 8
    out << sketch.symmetryAxes;        // formato 13
    out << sketch.storyId << sketch.beforeFeatureId << qint32(sketch.storyOrder); // formato 51
    writeRefs(out, sketch.support ? QVector<GeometryRef>{*sketch.support} : QVector<GeometryRef>{});
    if (version >= 54 && sketch.support) out << sketch.support->point.name;
    if (version >= 57) {
        out << quint32(sketch.linkedReferences.size());
        for (const auto &link : sketch.linkedReferences) {
            const SketchLinkedReference data = link ? *link : SketchLinkedReference{};
            writeRefs(out, {data.source});
            out << data.source.point.name << data.contact << data.construction << data.halfLength << data.error;
            if (version >= 60) out << data.visible;
            if (version >= 68) out << data.sourceLabel;
            out << quint32(data.entities.size());
            for (const auto &entity : data.entities) writeRef(out, entity);
        }
    }
    if (version >= 83)
        for (const auto *sources : {&sketch.segmentSources, &sketch.curveSources})
            out << sources->next << sources->ids;
    if (version >= 106) {
        out << quint32(sketch.divisions.size());
        for (const auto &d : sketch.divisions) out << qint32(d.kind) << qint32(d.source) << d.parts;
    }
    // Le equazioni di supporto sono implicite. Si salva solo il gruppo,
    // indipendente dagli ID delle quote e dai vincoli creati a mano.
    if (version >= 111) {
        out << quint32(sketch.supportGroups.size());
        for (const auto &g : sketch.supportGroups) out << qint32(g.kind) << g.members;
        out << sketch.segmentSources.splits << sketch.curveSources.splits;
    }
}

// Dimensione minima serializzata, mai sizeof dell'oggetto in memoria.
bool readCount(ReadStream &in, quint32 &count, quint32 minimumBytes) {
    return in.readCount(count, minimumBytes);
}

bool validProfileSources(const SketchProfileSources &sources, qsizetype entityCount) {
    constexpr quint64 limit = quint64(1) << 63;
    if (sources.ids.size() > entityCount || sources.after(entityCount) >= limit
        || sources.next >= limit) return false;
    QSet<quint64> seen;
    for (const quint64 id : sources.ids) {
        if (id >= sources.next || seen.contains(id)) return false;
        seen.insert(id);
    }
    // L'ID di ogni nuovo tratto è emesso dopo il suo genitore. L'ordine
    // stretto esclude cicli e riutilizzo di un figlio già dichiarato.
    quint64 previous = 0;
    for (const auto &[parent, child] : sources.splits) {
        if (parent >= child || child <= previous || child >= sources.next) return false;
        previous = child;
    }
    return true;
}

bool read(ReadStream &in, SketchObject &sketch, quint16 version) {
    qint32 plane = 0;
    in >> sketch.name >> plane >> sketch.segments >> sketch.constraints >> sketch.segmentLengths >> sketch.segmentAngles
        >> sketch.visible >> sketch.constructionSegments;
    sketch.plane = plane;
    quint32 count = 0;
    if (!readCount(in, count, 21)) return false; // campi obbligatori di CurveObject anche nel formato 1
    if (!in.readRecords(sketch.curves, count, [&](CurveObject &curve) {
        read(in, curve, version);
        if (curve.tool == DrawingTool::Point)
            return version >= 52 && curve.controlPoints.size()==1
                && std::isfinite(curve.controlPoints[0].x()) && std::isfinite(curve.controlPoints[0].y())
                && in.status()==QDataStream::Ok;
        return curve.tool != DrawingTool::Slot && in.status() == QDataStream::Ok;
    })) return false;
    if (!readCount(in, count, 24)) return false;
    sketch.coincidentConstraints.resize(int(count));
    for (CoincidentConstraint &c : sketch.coincidentConstraints) read(in, c);
    if (version >= 2) {
        for (double &v : sketch.frame.origin) in >> v;
        for (double &v : sketch.frame.xAxis) in >> v;
        for (double &v : sketch.frame.normal) in >> v;
        in >> sketch.faceSource;
    }
    if (version >= 4) in >> sketch.customFrame;
    if (version >= 3) {
        quint32 constraintCount = 0;
        if (!readCount(in, constraintCount, 40)) return false;
        if (!in.readRecords(sketch.geometricConstraints, constraintCount, [&](SketchConstraint &c) {
            if (version >= 63) in >> c.parameterId;
            qint32 type = 0;
            in >> type;
            c.type = ConstraintType(type);
            if ((version < 91 && maximumCircularDimension(c.type))
                || (version < 92 && minimumCircularDimension(c.type))) return false;
            for (ConstraintRef *r : {&c.first, &c.second}) {
                qint32 kind = -1, element = -1, point = -1;
                in >> kind >> element >> point;
                *r = {kind, element, point};
            }
            in >> c.value >> c.positions;
            if (version >= 4) in >> c.placement >> c.placed;
            if (c.type == ConstraintType::Pierce) {
                if (version<41) return false;
                bool present=false; in >> present;
                if (present) {
                    auto data=std::make_shared<SketchPierceData>();
                    QVector<GeometryRef> refs;
                    if (!readRefs(in,refs,version) || refs.size()!=1) return false;
                    data->surface=refs.first();
                    if (version >= 54) in >> data->surface.point.name;
                    quint32 n=0;
                    in >> data->name >> data->error >> data->segments;
                    if (!readCount(in,n,21)) return false;
                    if (!in.readRecords(data->curves, n, [&](CurveObject &curve) {
                        read(in, curve, version); return in.status() == QDataStream::Ok;
                    })) return false;
                    c.pierce=data;
                }
            }
            if (c.type == ConstraintType::Pattern && (version < 11 || !readPattern(in, c.pattern))) return false;
            if (version >= 13) readRef(in, c.third);
            if (version >= 31) {
                qint32 sides = 0;
                in >> sides;
                c.angleSides = sides & 3;
            }
            if (c.type == ConstraintType::Offset) {
                if (version < 37) return false;
                quint32 n = 0;
                if (!readCount(in,n,12)) return false;
                c.offset.sources.resize(int(n));
                for (auto &r : c.offset.sources) readRef(in,r);
                if (!readCount(in,n,12)) return false;
                c.offset.copies.resize(int(n));
                for (auto &r : c.offset.copies) readRef(in,r);
                in >> c.offset.reverse >> c.offset.bothSides >> c.offset.roundCorners;
            }
            return in.status() == QDataStream::Ok;
        })) return false;
    }
    if (version >= 63) {
        in >> sketch.nextParameterId;
        if (!sketch.nextParameterId || sketch.nextParameterId == std::numeric_limits<quint64>::max()) return false;
        QSet<quint64> ids;
        for (const auto &constraint : sketch.geometricConstraints) {
            if (!constraint.parameterId || constraint.parameterId >= sketch.nextParameterId || ids.contains(constraint.parameterId)) return false;
            ids.insert(constraint.parameterId);
        }
    }
    if (version >= 8) {
        qint32 datum = -1;
        in >> datum;
        sketch.datumPlane = datum;
    }
    if (version >= 13) in >> sketch.symmetryAxes;
    if (version >= 51) {
        qint32 order = 0;
        in >> sketch.storyId >> sketch.beforeFeatureId >> order;
        sketch.storyOrder = order;
        QVector<GeometryRef> support;
        if (!readRefs(in, support, version) || support.size() > 1) return false;
        if (!support.isEmpty()) {
            if (version >= 54) in >> support.front().point.name;
            sketch.support = std::make_shared<GeometryRef>(support.front());
        }
    }
    if (version >= 57) {
        quint32 links = 0;
        if (!readCount(in, links, 36)) return false;
        for (quint32 i = 0; i < links; ++i) {
            auto data = std::make_shared<SketchLinkedReference>();
            QVector<GeometryRef> refs;
            if (!readRefs(in, refs, version) || refs.size() != 1) return false;
            data->source = refs.front();
            in >> data->source.point.name >> data->contact >> data->construction >> data->halfLength >> data->error;
            if (version >= 60) in >> data->visible;
            if (version >= 68) in >> data->sourceLabel;
            if (!std::isfinite(data->halfLength) || data->halfLength <= 0.0) return false;
            quint32 entities = 0;
            if (!readCount(in, entities, 12) || !entities) return false;
            for (quint32 j = 0; j < entities; ++j) {
                ConstraintRef entity; readRef(in, entity);
                if (entity.point != -1 || entity.element < 0
                    || (entity.kind != 0 && entity.kind != 1)
                    || (entity.kind == 0 && entity.element >= sketch.segments.size())
                    || (entity.kind == 1 && entity.element >= sketch.curves.size())
                    || isLinkedSketchEntity(sketch, entity.kind, entity.element)) return false;
                data->entities.append(entity);
            }
            sketch.linkedReferences.append(data);
        }
    }
    if (version >= 83) {
        const auto readSources = [&](SketchProfileSources &sources, qsizetype entityCount) {
            in >> sources.next >> sources.ids;
            return in.status() == QDataStream::Ok && validProfileSources(sources, entityCount);
        };
        if (!readSources(sketch.segmentSources, sketch.segments.size())
            || !readSources(sketch.curveSources, sketch.curves.size())) return false;
    }
    if (version >= 106) {
        if (!readCount(in, count, 20) || !in.readRecords(sketch.divisions, count, [&](SketchDivision &d) {
            in >> d.kind >> d.source >> d.parts;
            return in.status() == QDataStream::Ok && d.parts.size() <= kMaxSketchDivisionParts;
        }) || !validSketchDivisions(sketch)) return false;
    }
    if (version >= 111) {
        if (!readCount(in, count, 16) || !in.readRecords(sketch.supportGroups, count, [&](SketchSupportGroup &g) {
            in >> g.kind >> g.members;
            return in.status() == QDataStream::Ok;
        }) || !validSketchSupportGroups(sketch)) return false;
        in >> sketch.segmentSources.splits >> sketch.curveSources.splits;
        if (in.status() != QDataStream::Ok || !validProfileSources(sketch.segmentSources, sketch.segments.size())
            || !validProfileSources(sketch.curveSources, sketch.curves.size())) return false;
    }
    for(int c=0;c<sketch.curves.size();++c) {
        const auto &curve=sketch.curves[c];
        if(curve.tool==DrawingTool::Converted && curve.degree==0) {
            if(version<60 || curve.controlPoints.size()!=2 || !curve.weights.isEmpty() || !curve.knots.isEmpty()
                || !curve.tangentHandles.isEmpty() || !isLinkedSketchEntity(sketch,1,c))return false;
            for(const auto &point:curve.controlPoints)if(!std::isfinite(point.x()) || !std::isfinite(point.y()))return false;
        }
    }
    if (sketch.plane < 0 || sketch.plane > kFacePlane) return false;
    // Gli array paralleli dei segmenti devono restare allineati.
    const int segments = sketch.segments.size();
    sketch.constraints.resize(segments, -1);
    sketch.segmentLengths.resize(segments);
    // Un valore assente non deve diventare una quota di zero gradi.
    sketch.segmentAngles.resize(segments, -1.);
    if (in.status() != QDataStream::Ok) return false;
    if (!finiteSketchNumbers(sketch)) return false;
    migrateLegacyConstraints(sketch);  // i file vecchi: codici, quote e coincidenze diventano vincoli
    return true;
}

// Riferimenti geometrici (piani di costruzione, ripetizioni).
void writeRefs(QDataStream &out, const QVector<GeometryRef> &refs) {
    out << quint32(refs.size());
    for (const GeometryRef &r : refs)
        out << qint32(r.kind) << qint32(r.index) << qint32(r.element.kind) << qint32(r.element.element) << qint32(r.element.point) << r.point.x << r.point.y
            << r.point.z << r.featureId << qint32(r.point.subshape) << qint32(r.point.geometry) << qint32(r.point.context);
}

bool readRefs(ReadStream &in, QVector<GeometryRef> &refs, quint16 version) {
    quint32 count = 0;
    if (!readCount(in, count, version >= 20 ? 64 : 44)) return false;
    refs.resize(int(count));
    for (GeometryRef &r : refs) {
        qint32 kind = -1, index = -1, elementKind = -1, element = -1, point = -1;
        in >> kind >> index >> elementKind >> element >> point >> r.point.x >> r.point.y >> r.point.z;
        r.kind = kind;
        r.index = index;
        r.element = {elementKind, element, point};
        if (version >= 20) in >> r.featureId >> r.point.subshape >> r.point.geometry >> r.point.context;
    }
    return in.status() == QDataStream::Ok;
}

// Tutti i riferimenti a sotto-entita' B-rep della feature, in un ordine fisso
// (formato 49: i nomi topologici si scrivono e si leggono in quest'ordine).
template <class Body, class Visit>
void forEachEdgePoint(Body &body, Visit visit) {
    for (auto &e : body.blendEdges) visit(e);
    visit(body.trimKeep);
    visit(body.scaleCenter);
    visit(body.helix.reference);
    for (auto &e : body.offsetFaces) visit(e);
    visit(body.thread.face);
    visit(body.trimToolKeep);
    for (auto &r : body.datum.refs) visit(r.point);
    for (auto &r : body.pattern.refs) visit(r.point);
    visit(body.extentRef.point);
    visit(body.move.axis.point);
    for (auto *refs : {&body.ruledFirst, &body.ruledSecond, &body.planarRefs, &body.loftStartFaces, &body.loftEndFaces, &body.loftSections,
                       &body.loftEdgeGuides, &body.curveExtraction.sources})
        for (auto &r : *refs) visit(r.point);
    visit(body.revolveAxisRef.point);
    visit(body.draftNeutral.point);
    visit(body.thickenDirection.point);
    visit(body.curveExtraction.source.point);
    visit(body.curveExtraction.tool.point);
    visit(body.sweepProfileRef.point);
    visit(body.sweepPathRef.point);
}

bool validThreadPilot(const ThreadParameters &t, quint16 version) {
    const auto &axis = t.drillDirection;
    if (axis.kind != -1) {
        if (version < 114 || !t.throughHole || !t.centers.isEmpty()) return false;
        if (axis.kind == 2 || axis.kind == 1) {
            if (axis.index < 0 || axis.index > 2) return false;
        } else if ((axis.kind != 8 && axis.kind != 7) || (axis.index < 0 && !axis.featureId)
                   || axis.element != ConstraintRef{}) return false;
    }
    if (!t.centers.isEmpty() && (t.nominalDiameter <= 0 || (!t.throughHole && t.holeDepth <= 0))) return false;
    for (const auto &c : t.centers) {
        const auto &r = c.source;
        if (!std::isfinite(r.point.x) || !std::isfinite(r.point.y) || !std::isfinite(r.point.z)) return false;
        if (wholeThreadSketch(t)) {
            if (version < 105 || r.element != ConstraintRef{} || c.second != ConstraintRef{} || (r.index < 0 && !r.featureId)) return false;
            continue;
        }
        if (r.kind != -1 && r.kind != 6 && r.kind != 7 && r.kind != 10) return false;
        if ((r.kind == 6 || r.kind == 7) && (r.element.kind < 0 || r.element.kind > 1)) return false;
        if (c.second.kind != -1 && (r.kind != 7 || c.second.kind < 0 || c.second.kind > 1)) return false;
    }
    return std::isfinite(t.holeDepth) && t.holeDepth >= 0
        && std::isfinite(t.tipAngle) && t.tipAngle > 0 && t.tipAngle <= 180
        && std::isfinite(t.nominalDiameter) && t.nominalDiameter >= 0
        && std::isfinite(t.manualPilot) && t.manualPilot >= 0
        && (t.manualPilot == 0 || t.manualPilot < t.nominalDiameter)
        && t.pilotClass >= 4 && t.pilotClass <= 8
        && (t.nominalDiameter == 0 || (!t.legacySweep && t.standard == 0));
}

void write(QDataStream &out, const ExtrusionObject &body, quint16 version) {
    out << body.name << qint32(body.sketchIndex) << qint32(body.plane) << body.distance << body.visible
        << qint32(body.operation) << qint32(body.feature) << qint32(body.revolveAxis) << body.revolveAngle;
    const PrimitiveParameters &p = body.primitive;
    out << qint32(p.kind) << qint32(p.plane);
    for (double v : p.origin) out << v;
    for (double v : p.size) out << v;
    out << body.blendChamfer << body.blendSize << quint32(body.blendEdges.size());
    for (const EdgePoint &e : body.blendEdges) out << e.x << e.y << e.z;
    out << qint32(body.firstBody) << qint32(body.secondBody);
    out << qint32(body.trimPlane) << body.trimKeep.x << body.trimKeep.y << body.trimKeep.z << body.extendLinear;
    out << body.scaleFactor << qint32(body.scaleCenterMode) << body.scaleCenter.x << body.scaleCenter.y << body.scaleCenter.z;
    out << qint32(body.chamferSpec.mode) << body.chamferSpec.second << body.chamferSpec.flip;
    // Formato 7: elica, sweep, loft.
    const HelixParameters &h = body.helix;
    out << h.spiral << qint32(h.mode) << h.pitch << h.turns << h.height << h.taper << h.startAngle << h.leftHanded << h.reverse
        << qint32(h.source) << qint32(h.curve) << h.reference.x << h.reference.y << h.reference.z;
    out << qint32(body.sweepPath) << qint32(body.pathSketch) << qint32(body.sweepMode);
    out << quint32(body.loftSketches.size());
    for (int sketch : body.loftSketches) out << qint32(sketch);
    out << body.loftRuled;
    // Formato 8: forma importata, piano di costruzione.
    out << body.importData << body.importSource;
    const DatumParameters &d = body.datum;
    out << qint32(d.mode);
    writeRefs(out, d.refs);
    out << d.distance << d.angle << d.flip << d.modeFlag() << d.size;
    // Formato 10: ripetizione.
    const PatternParameters &r = body.pattern;
    out << qint32(r.kind);
    writeRefs(out, r.refs);
    out << qint32(r.count) << qint32(r.count2) << r.spacing << r.spacing2 << r.angle << r.spread << r.flip << r.flip2 << r.keepOriginal << r.featureOnly;
    // Formato 11: fine delle estrusioni e fusione di estrusioni/sweep, strumenti delle booleane.
    out << qint32(body.extent);
    writeRefs(out, {body.extentRef});
    out << qint32(body.mergeOperation) << body.mergeAuto << body.mergeBodies << body.booleanTools;
    // Formato 12: spostamento.
    const TransformParameters &m = body.move;
    for (double v : m.translation) out << v;
    writeRefs(out, {m.axis});
    out << m.angle << m.copy;
    // Formato 15: guide e continuita' del loft.
    out << quint32(body.loftGuides.size());
    for (int sketch : body.loftGuides) out << qint32(sketch);
    out << qint32(body.loftStartContinuity) << qint32(body.loftEndContinuity) << body.loftGuideInfluence
        << body.loftStartInfluence << body.loftEndInfluence;
    // Formato 17: porzioni di schizzo scelte graficamente.
    out << body.pathSegments << body.pathCurves << quint32(body.loftGuidePaths.size());
    for (const SketchPathRef &path : body.loftGuidePaths) writePathRef(out, path);
    out << qint32(body.loftGuideContinuity);
    // Formato 19: identita' persistente nella storyboard.
    out << body.featureId << body.modelBodyId << body.suppressed;
    // Formato 20: firme topologiche dei punti usati direttamente dalle feature.
    for (const EdgePoint &e : body.blendEdges) out << qint32(e.subshape) << qint32(e.geometry) << qint32(e.context);
    for (const EdgePoint *p : {&body.trimKeep, &body.scaleCenter, &body.helix.reference})
        out << qint32(p->subshape) << qint32(p->geometry) << qint32(p->context);
    // Formato 21: estrusione simmetrica o nei due versi.
    out << qint32(body.extrudeSides) << body.distance2;
    // Formato 23: facce dell'offset di superficie, parametri della cucitura.
    out << quint32(body.offsetFaces.size());
    for (const EdgePoint &e : body.offsetFaces) out << e.x << e.y << e.z << qint32(e.subshape) << qint32(e.geometry) << qint32(e.context);
    out << body.sewTolerance << body.sewSolid;
    // Formato 24: superfici da loft e sweep, rigata e planare.
    out << body.loftSurface << body.sweepSurface;
    writeRefs(out, body.ruledFirst);
    writeRefs(out, body.ruledSecond);
    writeRefs(out, body.planarRefs);
    // Formato 27: filettatura.
    const ThreadParameters &t = body.thread;
    out << qint32(t.standard) << t.designation << t.pitch << t.length << t.leftHanded << t.reverse
        << t.face.x << t.face.y << t.face.z << qint32(t.face.subshape) << qint32(t.face.geometry) << qint32(t.face.context);
    // Formato 28: indice della componente di DeleteFace o Draft.
    out << qint32(body.deleteComponent);
    // Formato 29: riferimenti di faccia dei raccordi e degli smussi (tutti i
    // bordi) e la feature della base su cui sono stati presi.
    for (const EdgePoint &e : body.blendEdges) out << qint32(e.role);
    out << body.blendBaseFeature;
    // Formato 30: asse della rivoluzione dato da un riferimento.
    writeRefs(out, {body.revolveAxisRef});
    out << body.offsetSew;
    // Formato 33: taglio reciproco di due corpi/superfici.
    out << body.trimBoth << body.trimToolKeep.x << body.trimToolKeep.y << body.trimToolKeep.z
        << qint32(body.trimToolKeep.subshape) << qint32(body.trimToolKeep.geometry) << qint32(body.trimToolKeep.context);
    // Formato 34: estrusione di sola superficie.
    out << body.extrudeSurface;
    // Formato 35: superficie di riempimento.
    out << qint32(body.fillContinuity) << body.fillInfluence << body.fillGuideWeight;
    // Formato 36: sformo parametrico a piano neutro.
    writeRefs(out, {body.draftNeutral});
    out << body.draftAngle << body.draftReverse;
    if (version >= 110 && body.feature == BodyFeature::Draft) out << body.draftConstantRadius;
    // Formato 38: proiezione di uno schizzo (taglio e curve).
    out << body.trimProject << qint32(body.projectionMode) << body.projectionReverse;
    // Formato 39: spessore delle superfici.
    out << qint32(body.thickenSide);
    writeRefs(out, {body.thickenDirection});
    writeRefs(out, body.loftStartFaces);
    writeRefs(out, body.loftEndFaces);
    writeRefs(out, body.loftSections);
    if (version >= 112) for (const auto &section : body.loftSections) {
        if (!section.isSketchChain()) continue;
        out << quint32(section.sketchChain.size());
        for (const auto &member : section.sketchChain) writeRef(out, member);
    }
    writeRefs(out, body.loftEdgeGuides);
    out << quint32(body.loftGuideOrder.size());
    for (int index : body.loftGuideOrder) out << qint32(index);
    const auto &c = body.curveExtraction;
    writeRefs(out, {c.source, c.tool});
    out << c.trimmed << c.projected << c.keepStart << c.cutHint;
    for (double v : c.view.origin) out << v;
    for (double v : c.view.normal) out << v;
    for (double v : c.view.xAxis) out << v;
    out << qint32(body.spatialSketch.nextId) << quint32(body.spatialSketch.entities.size());
    for(const auto &entity:body.spatialSketch.entities) {
        out << qint32(entity.id) << entity.spline << entity.closed << quint32(entity.points.size());
        for(const auto &point:entity.points)out << point.x << point.y << point.z;
        if (version >= 79) {
            out << bool(entity.bridge);
            if (entity.bridge) for (const auto &end : *entity.bridge) {
                writeRefs(out, {end.source});
                out << end.source.point.name << qint32(end.localCurve) << qint32(end.localNode)
                    << qint32(end.piece) << end.position << end.influence
                    << end.tangent << end.curvature << end.reverse;
            }
        }
    }
    // Formato 46: condizioni per guida loft e influenza per faccia fill.
    out << quint32(body.loftGuideContinuities.size());
    for (int value : body.loftGuideContinuities) out << qint32(value);
    out << quint32(body.loftGuideInfluences.size());
    for (double value : body.loftGuideInfluences) out << value;
    out << quint32(body.fillFaceInfluences.size());
    for (double value : body.fillFaceInfluences) out << value;
    out << qint32(body.fillShapeFace) << body.fillShapeWeight;
    writeRefs(out,body.curveExtraction.sources);
    // Formato 48: sezione e percorso sweep da bordi e curve 3D.
    writeRefs(out, {body.sweepProfileRef, body.sweepPathRef});
    // Formato 49: nomi topologici persistenti dei riferimenti (genealogia).
    QStringList names;
    forEachEdgePoint(body, [&](const EdgePoint &e) { names.append(e.name); });
    out << names;
    if (version >= 55) out << qint32(body.patternComponent) << body.pattern.excluded;
    if (version >= 58) {
        const auto &f = body.chamferSpec.fillet;
        out << qint32(f.mode) << qint32(f.conicType) << qint32(f.conicControl) << f.rho << f.conicRadius
            << f.radii << f.smooth << f.reverse << f.propagate;
        if (version >= 59) {
            out << quint32(f.paths.size());
            for (const auto &path : f.paths) out << path.edges << path.radii << path.smooth << path.reverse;
        }
    }
    if (version >= 61) out << body.loftStartReverse << body.loftEndReverse;
    if (version >= 62) {
        out << quint32(body.loftGuideCrossConditions.size());
        for (const auto &condition : body.loftGuideCrossConditions) {
            out << qint32(condition.mode) << condition.reverse;
            writeRefs(out, condition.references);
            for (const auto &ref : condition.references) out << ref.point.name;
        }
    }
    if (version >= 63) {
        out << quint32(body.pattern.variations.size());
        for (const auto &v : body.pattern.variations)
            out << v.sketch << v.ownerId << v.parameterId << v.parameter << v.increment;
    }
    if (version >= 65) out << body.loftMergeTangentFaces;
    if (version >= 64) {
        out << quint32(body.loftCorrespondences.size());
        for (const auto &row : body.loftCorrespondences) out << row.reverse << row.positions;
    }
    if (version >= 107 && body.feature == BodyFeature::SheetTrim) out << body.trimSharedTool;
    if (version >= 108 && body.feature == BodyFeature::SheetTrim) out << body.trimRemove;
    if (version >= 71) {
        out << quint32(body.trimRegions.size());
        for (const auto &group : body.trimRegions) {
            out << quint32(group.size());
            for (const auto &p : group) out << p.x << p.y << p.z;
        }
    }
    if (version >= 72 && body.feature == BodyFeature::VolumetricStructure) {
        const auto &p = body.volumeStructure;
        out << qint32(p.mode) << qint32(p.axis) << p.from << p.to << p.samplingPitch << p.cellPitch
            << p.strutWidth << p.filamentWidth << p.amplitude << p.automaticSampling;
        if (version >= 73) out << p.wallThickness;
        if (version >= 80 && p.mode == VolumeStructureMode::PerforatedCells)
            out << p.cellDiameter << p.poreDiameter << p.pocketDepth << p.ligament;
        if (version >= 81 && p.mode == VolumeStructureMode::RevolvedCellular) {
            out << p.poreDiameter << p.pocketDepth << qint32(p.cellularLevels);
            if (version >= 82) out << p.seamDiameter;
        }
    }
    if (version >= 77 && body.feature == BodyFeature::Blend && (version >= 78 || body.blendChamfer))
        out << body.chamferSpec.tangentRunout;
    if (version >= 100 && body.feature == BodyFeature::Blend) out << body.chamferSpec.fillet.saddleRunout;
    if (version >= 84 && body.feature == BodyFeature::ExtractedCurve) {
        const auto &extraction = body.curveExtraction;
        out << extraction.retainedHint;
        writeRefs(out, extraction.additionalTools);
        for (const auto &ref : extraction.additionalTools) out << ref.point.name;
    }
    if (version >= 93 && body.feature == BodyFeature::SheetTrim) out << body.trimKeepAll;
    if (version >= 95 && body.feature == BodyFeature::Transform) {
        const auto &mate = body.move.mate;
        out << qint32(mate.kind);
        if (mate.kind != MateKind::None) {
            out << mate.offset << mate.angle << mate.lead << mate.reverse;
            writeRefs(out, mate.refs);
            for (const auto &ref : mate.refs) out << ref.point.name;
            if (version >= 96) {
                out << mate.legacyDirect;
                for (double v : mate.slide) out << v;
                for (double v : mate.spin) out << v;
                if (version >= 97 && mate.kind == MateKind::ClosedChain) {
                    out << qint32(mate.chainPlane);
                    for (double angle : mate.chainAngles) out << angle;
                }
            }
        }
    }
    if (version >= 103 && body.feature == BodyFeature::Thread)
        out << t.legacySweep << t.nominalDiameter << qint32(t.pilotClass) << t.manualPilot
            << t.holeDepth << t.tipAngle << t.throughHole;
    if (version >= 114 && body.feature == BodyFeature::Thread)
        writeRefs(out, t.drillDirection.kind < 0 ? QVector<GeometryRef>{} : QVector<GeometryRef>{t.drillDirection});
    if (version >= 104 && body.feature == BodyFeature::Thread) {
        QVector<GeometryRef> sources;
        sources.reserve(t.centers.size());
        for (const auto &c : t.centers) sources.append(c.source);
        writeRefs(out, sources);
        for (const auto &c : t.centers) {
            writeRef(out, c.second);
            out << c.firstId << c.secondId;
        }
    }
    if (version >= 102 && (body.feature == BodyFeature::Extrusion || body.feature == BodyFeature::Revolution)) {
        out << quint32(body.sketchRegions.size());
        for (const SketchRegionRef &region : body.sketchRegions) {
            out << qint32(region.siblings) << quint32(region.sides.size());
            for (const auto &side : region.sides) {
                out << quint32(side.size());
                for (const SketchRegionSide &s : side) out << quint8(s.kind) << s.source << qint32(s.part) << s.reversed << qint32(s.fragment);
            }
        }
    }
}

bool validSheetDivision(const ExtrusionObject &body) {
    return body.feature == BodyFeature::SheetTrim && body.operation < 0
        && body.firstBody >= 0 && body.secondBody >= -1 && body.firstBody != body.secondBody
        && body.sketchIndex >= -1 && (body.secondBody < 0 || body.sketchIndex < 0)
        && (!body.trimProject || body.sketchIndex >= 0)
        && !body.trimBoth && body.trimRegions.isEmpty() && body.booleanTools.isEmpty();
}

// `extras` (solo formato 5): i file scritti durante lo sviluppo del formato 5
// possono avere anche i campi della scala (1) e dello smusso (2).
bool read(ReadStream &in, ExtrusionObject &body, quint16 version, int extras) {
    qint32 sketchIndex = 0, plane = 0, operation = 0, feature = 0, revolveAxis = 0;
    in >> body.name >> sketchIndex >> plane >> body.distance >> body.visible >> operation >> feature >> revolveAxis
        >> body.revolveAngle;
    body.sketchIndex = sketchIndex;
    body.plane = plane;
    body.operation = operation;
    body.feature = BodyFeature(feature);
    body.revolveAxis = revolveAxis;
    PrimitiveParameters &p = body.primitive;
    qint32 kind = 0, primitivePlane = 0;
    in >> kind >> primitivePlane;
    p.kind = PrimitiveKind(kind);
    p.plane = primitivePlane;
    for (double &v : p.origin) in >> v;
    for (double &v : p.size) in >> v;
    quint32 count = 0;
    in >> body.blendChamfer >> body.blendSize;
    if (!readCount(in, count, 24)) return false;
    body.blendEdges.resize(int(count));
    for (EdgePoint &e : body.blendEdges) in >> e.x >> e.y >> e.z;
    qint32 first = -1, second = -1;
    in >> first >> second;
    body.firstBody = first;
    body.secondBody = second;
    if (version >= 5) {
        qint32 trimPlane = 0;
        in >> trimPlane >> body.trimKeep.x >> body.trimKeep.y >> body.trimKeep.z >> body.extendLinear;
        body.trimPlane = trimPlane;
    }
    if (version >= 6 || extras >= 1) {
        qint32 centerMode = 0;
        in >> body.scaleFactor >> centerMode >> body.scaleCenter.x >> body.scaleCenter.y >> body.scaleCenter.z;
        body.scaleCenterMode = centerMode;
    }
    if (version >= 6 || extras >= 2) {
        qint32 chamferMode = 0;
        in >> chamferMode >> body.chamferSpec.second >> body.chamferSpec.flip;
        body.chamferSpec.mode = chamferMode;
    }
    if (version >= 7) {
        HelixParameters &h = body.helix;
        qint32 mode = 0, source = 0, curve = -1, sweepPath = 0, pathSketch = -1, sweepMode = 0;
        in >> h.spiral >> mode >> h.pitch >> h.turns >> h.height >> h.taper >> h.startAngle >> h.leftHanded >> h.reverse >> source >> curve
            >> h.reference.x >> h.reference.y >> h.reference.z;
        h.mode = mode;
        h.source = source;
        h.curve = curve;
        in >> sweepPath >> pathSketch >> sweepMode;
        body.sweepPath = sweepPath;
        body.pathSketch = pathSketch;
        body.sweepMode = sweepMode;
        quint32 sections = 0;
        if (!readCount(in, sections, 4)) return false;
        body.loftSketches.clear();
        for (quint32 k = 0; k < sections; ++k) {
            qint32 sketch = -1;
            in >> sketch;
            body.loftSketches.append(sketch);
        }
        in >> body.loftRuled;
    }
    if (version >= 8) {
        in >> body.importData >> body.importSource;
        // Formato 8: la forma importata era un B-rep binario di OpenCASCADE,
        // che il kernel non legge: il corpo resta vuoto (va importato di nuovo).
        if (version < 9) body.importData.clear();
        DatumParameters &d = body.datum;
        qint32 mode = 0;
        in >> mode;
        if (!readRefs(in, d.refs, version)) return false;
        d.mode = mode;
        bool modeFlag = true;
        in >> d.distance >> d.angle >> d.flip >> modeFlag >> d.size;
        if (d.hasOffsetPoint()) d.oppositePoint = !modeFlag;
        else d.onCurve = modeFlag;
    }
    if (version >= 10) {
        PatternParameters &p = body.pattern;
        qint32 kind = 0, count = 0, count2 = 0;
        in >> kind;
        if (!readRefs(in, p.refs, version)) return false;
        in >> count >> count2 >> p.spacing >> p.spacing2 >> p.angle >> p.spread >> p.flip >> p.flip2 >> p.keepOriginal >> p.featureOnly;
        p.kind = kind;
        p.count = count;
        p.count2 = count2;
    }
    if (version >= 11) {
        qint32 extent = 0, merge = 0;
        QVector<GeometryRef> refs;
        in >> extent;
        if (extent < 0 || extent > 4) return false;
        if (!readRefs(in, refs, version) || refs.size() != 1) return false;
        in >> merge >> body.mergeAuto >> body.mergeBodies >> body.booleanTools;
        body.extent = extent;
        body.extentRef = refs.first();
        body.mergeOperation = merge;
    }
    if (version >= 12) {
        TransformParameters &m = body.move;
        for (double &v : m.translation) in >> v;
        QVector<GeometryRef> refs;
        if (!readRefs(in, refs, version) || refs.size() != 1) return false;
        m.axis = refs.first();
        in >> m.angle >> m.copy;
    }
    if (version >= 15) {
        quint32 guides = 0;
        if (!readCount(in, guides, 4)) return false;
        body.loftGuides.clear();
        for (quint32 k = 0; k < guides; ++k) {
            qint32 sketch = -1;
            in >> sketch;
            body.loftGuides.append(sketch);
        }
        qint32 start = 0, end = 0;
        in >> start >> end >> body.loftGuideInfluence >> body.loftStartInfluence >> body.loftEndInfluence;
        body.loftStartContinuity = start;
        body.loftEndContinuity = end;
        if (start < 0 || start > (version >= 66 ? 4 : version >= 40 ? 3 : 2) || end < 0 || end > (version >= 66 ? 4 : version >= 40 ? 3 : 2) || body.loftGuideInfluence < 0.0 || body.loftGuideInfluence > 1.0
            || body.loftStartInfluence < 0.0 || body.loftStartInfluence > 1.0 || body.loftEndInfluence < 0.0 || body.loftEndInfluence > 1.0)
            return false;
    }
    if (version >= 17) {
        quint32 paths = 0;
        in >> body.pathSegments >> body.pathCurves;
        if (!readCount(in, paths, 12)) return false;
        body.loftGuidePaths.clear();
        for (quint32 k = 0; k < paths; ++k) {
            SketchPathRef path;
            if (!readPathRef(in, path)) return false;
            body.loftGuidePaths.append(std::move(path));
        }
    }
    if (version >= 18) {
        qint32 continuity = 1;
        in >> continuity;
        if (continuity < 0 || continuity > 2) return false;
        body.loftGuideContinuity = continuity;
    } else {
        // Fino al formato 17 le guide trasferivano sempre anche la curvatura.
        body.loftGuideContinuity = 2;
    }
    if (version >= 19) in >> body.featureId >> body.modelBodyId >> body.suppressed;
    if (version >= 20) {
        for (EdgePoint &e : body.blendEdges) in >> e.subshape >> e.geometry >> e.context;
        for (EdgePoint *p : {&body.trimKeep, &body.scaleCenter, &body.helix.reference}) in >> p->subshape >> p->geometry >> p->context;
    }
    if (version >= 21) {
        qint32 sides = 0;
        in >> sides >> body.distance2;
        if (sides < 0 || sides > 2 || !std::isfinite(body.distance2)) return false;
        body.extrudeSides = sides;
    }
    if (version >= 23) {
        quint32 faces = 0;
        if (!readCount(in, faces, 36)) return false;
        body.offsetFaces.resize(int(faces));
        for (EdgePoint &e : body.offsetFaces) {
            qint32 subshape = -1, geometry = -1, context = -1;
            in >> e.x >> e.y >> e.z >> subshape >> geometry >> context;
            e.subshape = subshape, e.geometry = geometry, e.context = context;
        }
        in >> body.sewTolerance >> body.sewSolid;
        if (!std::isfinite(body.sewTolerance) || body.sewTolerance <= 0.0) return false;
    }
    if (version >= 24) {
        in >> body.loftSurface >> body.sweepSurface;
        if (!readRefs(in, body.ruledFirst, version) || !readRefs(in, body.ruledSecond, version) || !readRefs(in, body.planarRefs, version))
            return false;
    }
    if (version >= 27) {
        ThreadParameters &t = body.thread;
        qint32 standard = 0, subshape = -1, geometry = -1, context = -1;
        in >> standard >> t.designation >> t.pitch >> t.length >> t.leftHanded >> t.reverse
           >> t.face.x >> t.face.y >> t.face.z >> subshape >> geometry >> context;
        t.standard = standard;
        t.face.subshape = subshape;
        t.face.geometry = geometry;
        t.face.context = context;
        if (standard < 0 || standard > 7 || !std::isfinite(t.pitch) || t.pitch <= 0.0 || !std::isfinite(t.length) || t.length < 0.0)
            return false;
    }
    if (version >= 28) {
        qint32 component = -1;
        in >> component;
        if (component < -1) return false;
        body.deleteComponent = component;
    }
    if (version >= 29)
        for (EdgePoint &e : body.blendEdges) {
            qint32 role = kEdgePointEdge;
            in >> role;
            if (role != kEdgePointEdge && role != kEdgePointFaceBoundary) return false;
            e.role = role;
        }
    if (version >= 29) in >> body.blendBaseFeature;
    if (version >= 30) {
        QVector<GeometryRef> refs;
        if (!readRefs(in, refs, version) || refs.size() != 1) return false;
        body.revolveAxisRef = refs.first();
    }
    body.offsetSew = false;  // i documenti precedenti conservano il risultato originale
    if (version >= 32) in >> body.offsetSew;
    if (version >= 33)
        in >> body.trimBoth >> body.trimToolKeep.x >> body.trimToolKeep.y >> body.trimToolKeep.z
           >> body.trimToolKeep.subshape >> body.trimToolKeep.geometry >> body.trimToolKeep.context;
    if (version >= 34) in >> body.extrudeSurface;
    if (version >= 35) {
        qint32 continuity = 1;
        in >> continuity >> body.fillInfluence >> body.fillGuideWeight;
        if (continuity < 0 || continuity > 2 || !std::isfinite(body.fillInfluence) || !std::isfinite(body.fillGuideWeight)) return false;
        body.fillContinuity = continuity;
    }
    if (version >= 36) {
        QVector<GeometryRef> refs;
        if (!readRefs(in, refs, version) || refs.size() != 1) return false;
        body.draftNeutral = refs.first();
        in >> body.draftAngle >> body.draftReverse;
        if (version >= 110 && body.feature == BodyFeature::Draft) in >> body.draftConstantRadius;
        if (!std::isfinite(body.draftAngle)) return false;
    }
    if (version >= 38) {
        qint32 mode = 0;
        in >> body.trimProject >> mode >> body.projectionReverse;
        if (mode < 0 || mode > 2) return false;
        body.projectionMode = mode;
    }
    if (version >= 39) {
        qint32 side = 0;
        in >> side;
        QVector<GeometryRef> refs;
        if (side < 0 || side > 2 || !readRefs(in, refs, version) || refs.size() != 1) return false;
        body.thickenSide = side;
        body.thickenDirection = refs.first();
    }
    if (version >= 40 && (!readRefs(in, body.loftStartFaces, version) || !readRefs(in, body.loftEndFaces, version))) return false;
    if (version >= 42) {
        if (!readRefs(in, body.loftSections, version)) return false;
        for (auto &section : body.loftSections) {
            if (!section.isSketchChain()) continue;
            quint32 count = 0;
            if (version < 112 || !readCount(in, count, 12) || count < 2
                || !in.readRecords(section.sketchChain, count, [&](ConstraintRef &member) {
                    readRef(in, member);
                    // -1 conserva un tratto eliminato come riferimento da riparare.
                    return (member.kind == 0 || member.kind == 1) && member.element >= -1 && member.point == -1;
                })) return false;
        }
        if (!readRefs(in, body.loftEdgeGuides, version)) return false;
    }
    if (version >= 43) {
        quint32 count;
        if (!readCount(in, count, 4)) return false;
        const int total = body.loftGuides.size() + body.loftGuidePaths.size() + body.loftEdgeGuides.size();
        if (count && count != quint32(total)) return false;
        QVector<bool> seen(total, false);
        for (quint32 k = 0; k < count; ++k) {
            qint32 index; in >> index;
            if (index < 0 || index >= total || seen[index]) return false;
            seen[index] = true; body.loftGuideOrder.append(index);
        }
    }
    if (version >= 44) {
        auto &c = body.curveExtraction;
        QVector<GeometryRef> refs;
        if (!readRefs(in, refs, version) || refs.size() != 2) return false;
        c.source = refs[0]; c.tool = refs[1];
        in >> c.trimmed >> c.projected >> c.keepStart >> c.cutHint;
        if (!std::isfinite(c.cutHint) || c.cutHint < 0 || c.cutHint > 1) return false;
        for (double &v : c.view.origin) { in >> v; if (!std::isfinite(v)) return false; }
        for (double &v : c.view.normal) { in >> v; if (!std::isfinite(v)) return false; }
        for (double &v : c.view.xAxis) { in >> v; if (!std::isfinite(v)) return false; }
    }
    if(version>=45) {
        qint32 next;quint32 count;
        in >> next;if(next<1 || !readCount(in,count,10))return false;
        body.spatialSketch.nextId=next;QSet<int> ids;
        for(quint32 k=0;k<count;++k) {
            SpatialCurve3D entity;qint32 id;quint32 points;
            in >> id >> entity.spline >> entity.closed;
            if(id<=0 || id>=next || ids.contains(id) || !readCount(in,points,24))return false;
            ids.insert(id);entity.id=id;
            for(quint32 j=0;j<points;++j) {
                SpatialPoint point;in >> point.x >> point.y >> point.z;
                if(!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))return false;
                entity.points.append(point);
            }
            if (version >= 79) {
                bool bridge = false;
                in >> bridge;
                if (bridge) {
                    if (!entity.points.isEmpty() || entity.closed) return false;
                    entity.bridge.emplace();
                    for (auto &end : *entity.bridge) {
                        QVector<GeometryRef> refs;
                        if (!readRefs(in, refs, version) || refs.size() != 1) return false;
                        end.source = refs.front();
                        in >> end.source.point.name >> end.localCurve >> end.localNode
                           >> end.piece >> end.position >> end.influence
                           >> end.tangent >> end.curvature >> end.reverse;
                        if (!validSpatialBridgeEnd(end)) return false;
                    }
                }
            }
            body.spatialSketch.entities.append(entity);
        }
    }
    if (version >= 46) {
        const int total = body.loftGuides.size() + body.loftGuidePaths.size() + body.loftEdgeGuides.size();
        quint32 count;
        if (!readCount(in, count, 4) || (count && count != quint32(total))) return false;
        for (quint32 i = 0; i < count; ++i) { qint32 value; in >> value; if (value < 0 || value > 2) return false; body.loftGuideContinuities.append(value); }
        if (!readCount(in, count, 8) || (count && count != quint32(total))) return false;
        for (quint32 i = 0; i < count; ++i) { double value; in >> value; if (!std::isfinite(value) || value < 0 || value > 1) return false; body.loftGuideInfluences.append(value); }
        if (!readCount(in, count, 8) || (count && count != quint32(body.ruledSecond.size()))) return false;
        for (quint32 i = 0; i < count; ++i) { double value; in >> value; if (!std::isfinite(value) || value <= 0) return false; body.fillFaceInfluences.append(value); }
    }
    if(version>=47){qint32 face;in>>face>>body.fillShapeWeight;
        if(face < -1 || face>=body.ruledSecond.size() || !std::isfinite(body.fillShapeWeight) || body.fillShapeWeight<0)return false;
        body.fillShapeFace=face;
        if(!readRefs(in,body.curveExtraction.sources,version))return false;
    }
    if (version >= 48) {
        QVector<GeometryRef> refs;
        if (!readRefs(in, refs, version) || refs.size() != 2) return false;
        body.sweepProfileRef = refs[0]; body.sweepPathRef = refs[1];
    }
    if (version >= 49) {
        QStringList names;
        in >> names;
        int count = 0;
        forEachEdgePoint(body, [&](EdgePoint &) { ++count; });
        if (in.status() != QDataStream::Ok || names.size() != count) return false;
        int next = 0;
        forEachEdgePoint(body, [&](EdgePoint &e) { e.name = names.at(next++); });
    }
    if (version >= 55) {
        qint32 component = -1;
        quint32 count = 0;
        in >> component;
        if (component < -1 || component > 1000000 || !readCount(in, count, 4) || count > 501) return false;
        body.patternComponent = component;
        for (quint32 i = 0; i < count; ++i) {
            qint32 excluded = -1; in >> excluded;
            if (excluded < 0 || excluded > 500 || body.pattern.excluded.contains(excluded)) return false;
            body.pattern.excluded.append(excluded);
        }
    }
    if (version >= 58) {
        auto &f = body.chamferSpec.fillet; qint32 mode, type, control; quint32 count;
        in >> mode >> type >> control >> f.rho >> f.conicRadius;
        if (mode < 0 || mode > 3 || type < 0 || type > 2 || control < 0 || control > 1
            || !std::isfinite(f.rho) || f.rho <= 0 || f.rho >= 1
            || !std::isfinite(f.conicRadius) || f.conicRadius <= 0 || !readCount(in,count,8) || count > 64) return false;
        f.mode=mode; f.conicType=type; f.conicControl=control;
        for (quint32 k=0;k<count;++k) {double value;in>>value;f.radii.append(value);}
        if (!validFilletRadii(f.radii)) return false;
        in >> f.smooth >> f.reverse >> f.propagate;
        if (version >= 59) {
            quint32 paths; if(!readCount(in,paths,4)||paths>512) return false;
            QSet<int> used;
            for(quint32 i=0;i<paths;++i) {
                FilletPathSpec path; quint32 n;
                if(!readCount(in,n,4)||n==0||n>4096) return false;
                for(quint32 j=0;j<n;++j) {qint32 edge;in>>edge;if(edge<0||edge>=body.blendEdges.size()||used.contains(edge))return false;used.insert(edge);path.edges.append(edge);}
                if(!readCount(in,n,8)||n<2||n>64)return false;
                for(quint32 j=0;j<n;++j) {double radius;in>>radius;path.radii.append(radius);}
                if (!validFilletRadii(path.radii)) return false;
                in >> path.smooth >> path.reverse; f.paths.append(path);
            }
            if(f.mode==2&&!f.paths.isEmpty()&&used.size()!=body.blendEdges.size())return false;
        }
        if (f.mode==2 && f.paths.isEmpty() && f.radii.size()<2) return false;
        if (version >= 113 && body.blendChamfer && f.mode == 1 &&
            (!std::isfinite(body.chamferSpec.second) || body.chamferSpec.second <= 0.)) return false;
        // I vecchi smussi usavano solo la propagazione dei parametri di raccordo.
        if (version < 113 && body.blendChamfer) {
            const bool propagate = f.propagate;
            f = FilletSpec{};
            f.propagate = propagate;
        }
    }
    if (version >= 61) in >> body.loftStartReverse >> body.loftEndReverse;
    if (version >= 62) {
        quint32 count;
        const int total = body.loftGuides.size() + body.loftGuidePaths.size() + body.loftEdgeGuides.size();
        if (!readCount(in, count, 9) || (count != 0 && count != quint32(total))) return false;
        for (quint32 i = 0; i < count; ++i) {
            LoftGuideCrossCondition condition; qint32 mode;
            in >> mode >> condition.reverse;
            if (mode < 0 || mode > 2 || !readRefs(in, condition.references, version)) return false;
            condition.mode = mode;
            if ((mode == 0 && !condition.references.isEmpty()) || (mode == 1 && condition.references.size() > 1)) return false;
            for (auto &ref : condition.references) in >> ref.point.name;
            body.loftGuideCrossConditions.append(std::move(condition));
        }
    }
    if (version >= 63) {
        quint32 count;
        if (!readCount(in, count, 29) || count > 256) return false;
        for (quint32 i=0; i<count; ++i) {
            PatternVariation v;
            in >> v.sketch >> v.ownerId >> v.parameterId >> v.parameter >> v.increment;
            if (!v.ownerId || v.parameter.isEmpty() || v.parameter.size()>256 || !std::isfinite(v.increment)
                || (v.sketch ? !v.parameterId : v.parameterId != 0)) return false;
            body.pattern.variations.append(v);
        }
    }
    if (version >= 65) in >> body.loftMergeTangentFaces;
    if (version >= 64) {
        quint32 count;
        const int sections = body.loftSections.isEmpty() ? body.loftSketches.size() : body.loftSections.size();
        if (!readCount(in, count, 5) || (count && count != quint32(sections))) return false;
        int columns = -1;
        for (quint32 i = 0; i < count; ++i) {
            LoftSectionCorrespondence row; quint32 points;
            in >> row.reverse;
            if (!readCount(in, points, 8) || !points || points > 64 || (columns >= 0 && points != quint32(columns))) return false;
            columns = int(points);
            for (quint32 j = 0; j < points; ++j) {
                double value; in >> value;
                if (!std::isfinite(value) || value < 0 || value > 1) return false;
                row.positions.append(value);
            }
            body.loftCorrespondences.append(std::move(row));
        }
    }
    if (version >= 107 && body.feature == BodyFeature::SheetTrim) in >> body.trimSharedTool;
    if (version >= 108 && body.feature == BodyFeature::SheetTrim) in >> body.trimRemove;
    if (version >= 71) {
        quint32 groups = 0;
        if (!readCount(in, groups, 4) ||
            (groups && (body.feature != BodyFeature::SheetTrim || groups != quint32((body.trimSharedTool && !body.trimBoth ? 1 : 2) + body.booleanTools.size()))))
            return false;
        if (!in.readRecords(body.trimRegions, groups, [&](QVector<SpatialPoint> &group) {
            quint32 points = 0;
            return readCount(in, points, 24) && in.readRecords(group, points, [&](SpatialPoint &p) {
                in >> p.x >> p.y >> p.z;
                return in.status() == QDataStream::Ok && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
            });
        })) return false;
    }
    if (version >= 72 && body.feature == BodyFeature::VolumetricStructure) {
        auto &p = body.volumeStructure;
        qint32 mode = 0, axis = -1;
        in >> mode >> axis >> p.from >> p.to >> p.samplingPitch >> p.cellPitch
           >> p.strutWidth >> p.filamentWidth >> p.amplitude >> p.automaticSampling;
        p.mode = VolumeStructureMode(mode);
        p.axis = axis;
        if (version >= 73) in >> p.wallThickness;
        else if (isGyroidMode(p.mode)) return false;
        if (version < 74 && p.mode == VolumeStructureMode::CurvedGyroid) return false;
        if (version < 75 && p.mode == VolumeStructureMode::SplineGyroid) return false;
        if (version < 76 && p.mode == VolumeStructureMode::TrimmedSplineGyroid) return false;
        if (p.mode == VolumeStructureMode::PerforatedCells) {
            if (version < 80) return false;
            in >> p.cellDiameter >> p.poreDiameter >> p.pocketDepth >> p.ligament;
        }
        if (p.mode == VolumeStructureMode::RevolvedCellular) {
            if (version < 81) return false;
            qint32 levels = 0;
            in >> p.poreDiameter >> p.pocketDepth >> levels;
            p.cellularLevels = levels;
            if (version >= 82) in >> p.seamDiameter;
        }
        if (body.operation >= 0 || body.firstBody < 0 || !validVolumetricStructureParameters(p)) return false;
    }
    if (version >= 77 && body.feature == BodyFeature::Blend && (version >= 78 || body.blendChamfer)) {
        in >> body.chamferSpec.tangentRunout;
        if (body.chamferSpec.tangentRunout
            && (body.chamferSpec.fillet.propagate || (!body.blendChamfer && body.chamferSpec.fillet.mode != 0))) return false;
    }
    if (version >= 100 && body.feature == BodyFeature::Blend) {
        auto &f = body.chamferSpec.fillet;
        in >> f.saddleRunout;
        if (f.saddleRunout && ((body.blendChamfer && version < 113) || body.chamferSpec.tangentRunout || (f.mode!=0 && f.mode!=2))) return false;
        if (body.blendChamfer && (f.saddleRunout || f.mode != 0)
            && (body.chamferSpec.mode != 0 || body.chamferSpec.tangentRunout)) return false;
    }
    if (version >= 84 && body.feature == BodyFeature::ExtractedCurve) {
        auto &extraction = body.curveExtraction;
        in >> extraction.retainedHint;
        if (!std::isfinite(extraction.retainedHint) || extraction.retainedHint < 0 || extraction.retainedHint > 1
            || !readRefs(in, extraction.additionalTools, version)) return false;
        for (auto &ref : extraction.additionalTools) in >> ref.point.name;
    }
    if (version >= 93 && body.feature == BodyFeature::SheetTrim) {
        in >> body.trimKeepAll;
        if (body.trimKeepAll && !validSheetDivision(body)) return false;
        if (body.trimSharedTool && ((body.trimBoth && version < 109) || !validSharedTrim(body))) return false;
        if (!validTrimRemoval(body)) return false;
    }
    if (version >= 95 && body.feature == BodyFeature::Transform) {
        qint32 kind = 0;
        in >> kind;
        if (kind < 0 || kind > int(version >= 99 ? MateKind::Fixed : version >= 97 ? MateKind::ClosedChain : MateKind::Cam)) return false;
        auto &mate = body.move.mate;
        mate.kind = MateKind(kind);
        if (mate.kind != MateKind::None) {
            in >> mate.offset >> mate.angle >> mate.lead >> mate.reverse;
            if (!std::isfinite(mate.offset) || !std::isfinite(mate.angle) || !std::isfinite(mate.lead)
                || !readRefs(in, mate.refs, version)) return false;
            if (mate.kind>=MateKind::Coincident && (body.move.copy || body.firstBody<0)) return false;
            if (mate.kind==MateKind::Coincident && (mate.refs.size()!=2 || mate.refs[0].kind!=5 || mate.refs[1].kind!=5)) return false;
            if (mate.kind == MateKind::ClosedChain) {
                if (mate.refs.size() < 8 || mate.refs.size() > 26 || mate.refs.size() % 2) return false;
            } else if (mate.kind==MateKind::Fixed) {
                if (!mate.refs.isEmpty() || mate.offset!=0) return false;
            } else if (mate.refs.size() != (mate.kind == MateKind::Slot || mate.kind == MateKind::Cam ? 3 : 2)) return false;
            for (auto &ref : mate.refs) in >> ref.point.name;
            if (version >= 96) {
                in >> mate.legacyDirect;
                for (double &v : mate.slide) {
                    in >> v;
                    if (!std::isfinite(v)) return false;
                }
                double length2 = 0;
                for (double &v : mate.spin) {
                    in >> v;
                    length2 += v * v;
                }
                if (!std::isfinite(length2) || std::abs(length2 - 1) > 1e-10) return false;
                if (mate.kind == MateKind::ClosedChain) {
                    qint32 plane = -1;
                    in >> plane;
                    if (plane < 0 || plane > 2) return false;
                    mate.chainPlane = plane;
                    mate.chainAngles.resize(mate.refs.size()/2 - 3);
                    for (auto &angle : mate.chainAngles) {
                        in >> angle;
                        if (!std::isfinite(angle)) return false;
                    }
                }
            } else mate.legacyDirect = true;
        }
    }
    if (body.feature == BodyFeature::Thread) {
        auto &t = body.thread;
        t.legacySweep = version < 103;
        if (version >= 103) {
            qint32 pilotClass = 0;
            in >> t.legacySweep >> t.nominalDiameter >> pilotClass >> t.manualPilot >> t.holeDepth >> t.tipAngle >> t.throughHole;
            t.pilotClass = pilotClass;
            if (version >= 114) {
                QVector<GeometryRef> direction;
                if (!readRefs(in,direction,version) || direction.size() > 1) return false;
                if (!direction.isEmpty()) t.drillDirection = direction.front();
            }
            if (version >= 104) {
                QVector<GeometryRef> sources;
                if (!readRefs(in, sources, version) || !in.readRecords(t.centers, sources.size(), [&](ThreadCenter &c) {
                    readRef(in, c.second);
                    in >> c.firstId >> c.secondId;
                    return in.status() == QDataStream::Ok;
                })) return false;
                for (int i = 0; i < sources.size(); ++i) t.centers[i].source = sources.at(i);
            }
            if (!validThreadPilot(t,version)) return false;
        }
    }
    if (version >= 102 && (body.feature == BodyFeature::Extrusion || body.feature == BodyFeature::Revolution)) {
        const auto readSide = [&](SketchRegionSide &side) {
            quint8 kind = 0;
            qint32 part = 0, fragment = 0;
            in >> kind >> side.source >> part >> side.reversed >> fragment;
            side.kind = kind;
            side.part = part;
            side.fragment = fragment;
            return kind <= 1 && part >= 0 && fragment >= 0;
        };
        const auto readAlternatives = [&](QVector<SketchRegionSide> &side) {
            quint32 count = 0;
            return readCount(in, count, 18) && count > 0 && in.readRecords(side, count, readSide);
        };
        const auto readRegion = [&](SketchRegionRef &region) {
            qint32 siblings = 0;
            in >> siblings;
            region.siblings = siblings;
            quint32 count = 0;
            return siblings >= 1 && readCount(in, count, 22) && count > 0 && in.readRecords(region.sides, count, readAlternatives);
        };
        quint32 count = 0;
        if (!readCount(in, count, 30) || !in.readRecords(body.sketchRegions, count, readRegion)) return false;
    }
    const BodyFeature last = version >= 72 ? BodyFeature::VolumetricStructure : version >= 53 ? BodyFeature::SurfaceTools : version >= 45 ? BodyFeature::SpatialSketch : version >= 44 ? BodyFeature::ExtractedCurve : version >= 39 ? BodyFeature::Thicken : version >= 38 ? BodyFeature::ProjectedCurve : version >= 36 ? BodyFeature::Draft : version >= 35 ? BodyFeature::FillSurface : version >= 27 ? BodyFeature::Thread : version >= 25 ? BodyFeature::Shell : BodyFeature::PlanarSurface;
    if (int(body.feature) < 0 || int(body.feature) > int(last)) return false;
    return in.status() == QDataStream::Ok;
}

}

namespace {

// Snapshot dello stato calcolato, in un blocco compresso dopo la definizione.
// Dal formato interno 2 comprende sia il B-rep esatto sia la mesh pronta per
// il viewport. La definizione parametrica resta sempre la fonte autorevole:
// una modifica o una rigenerazione esplicita sostituisce immediatamente lo
// snapshot. Il tag rende leggibili anche le cache precedenti (solo B-rep).
constexpr quint32 kBodyCacheTag = 0x46434332;  // "FCC2"
// 9: raccordi ricalcolati sui nodi degli appoggi; derivate laterali corrette.
// 11: griglie loft senza molteplicita' superflue nei nodi adattivi delle guide.
// 12: lift G1 cubico indipendente dal grado e raccordi con jet unilaterali.
// 23: pose rigide relative al modello padre. 24: R0 su lamine e
// vertici a concavità concorde, senza variazioni al formato dei record.
// 25: corrispondenza automatica fra svolte di profili concavi.
constexpr quint32 kBodyCacheVersion = 26;
bool usesAutomaticLoftAlignment(const ExtrusionObject &body) {
    if (body.feature != BodyFeature::Loft || !body.loftCorrespondences.isEmpty() || !body.loftGuides.isEmpty()
        || !body.loftEdgeGuides.isEmpty() || !body.loftGuidePaths.isEmpty()) return false;
    if (body.loftSections.isEmpty()) return body.loftSketches.size() >= 2;
    return std::count_if(body.loftSections.cbegin(), body.loftSections.cend(), [](const GeometryRef &section) {
        return section.kind == 7 && section.element.kind == -1;
    }) >= 2;
}
bool usesVertexRunout(const ExtrusionObject &body) {
    return body.feature == BodyFeature::Blend && body.chamferSpec.fillet.saddleRunout;
}
constexpr qsizetype kMaxDisplayValues = 200000000;

QByteArray definitionHash(const QByteArray &payload) { return QCryptographicHash::hash(payload, QCryptographicHash::Sha256); }

bool supportsSuppressedBodyCache(const ExtrusionObject &body) {
    if (body.operation >= 0) return true;
    switch (body.feature) {
    case BodyFeature::Primitive:
    case BodyFeature::VolumetricStructure:
    case BodyFeature::Scale:
    case BodyFeature::Blend:
    case BodyFeature::Shell:
    case BodyFeature::DeleteFace:
    case BodyFeature::SheetExtend:
    case BodyFeature::SurfaceOffset:
    case BodyFeature::Sew:
        return true;
    case BodyFeature::Thicken:
        return body.thickenDirection.kind < 0;
    default:
        return false;
    }
}

QByteArray suppressedBodyDefinition(const ExtrusionObject &body, double accuracy) {
    ExtrusionObject definition = body;
    definition.name.clear();
    definition.visible = false;
    definition.suppressed = false;
    QByteArray data;
    QDataStream stream(&data, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setFloatingPointPrecision(QDataStream::DoublePrecision);
    stream << accuracy;
    write(stream, definition, kVersion);
    return definitionHash(data);
}

std::shared_ptr<const SuppressedBodyCache> makeSuppressedBodyCache(const ExtrusionObject &body, int index,
                            const QVector<ExtrusionObject> &bodies, double accuracy) {
    if (!supportsSuppressedBodyCache(body) || !body.forgeBody || !body.error.isEmpty()) return {};
    auto cache = std::make_shared<SuppressedBodyCache>();
    cache->result = body.forgeBody;
    for (int operand : bodyOperands(body)) {
        if (operand < 0 || operand >= index || operand >= bodies.size()) return {};
        const auto &source = bodies.at(operand);
        if (source.historyRebuildPending || !source.forgeBody || !source.error.isEmpty()
            || source.forgeBody == body.forgeBody) return {};
        cache->operands.append(source.forgeBody);
    }
    cache->definition = suppressedBodyDefinition(body, accuracy);
    return cache;
}

bool suppressedBodyCacheMatches(const ExtrusionObject &body, int index,
                                const QVector<ExtrusionObject> &bodies, double accuracy) {
    const auto &cache = body.suppressedBodyCache;
    if (!cache || !supportsSuppressedBodyCache(body)) return false;
    const auto operands = bodyOperands(body);
    if (operands.size() != cache->operands.size()) return false;
    for (int i = 0; i < operands.size(); ++i) {
        const int operand = operands.at(i);
        if (operand < 0 || operand >= index || operand >= bodies.size()) return false;
        const auto &source = bodies.at(operand);
        if (source.historyRebuildPending || !source.forgeBody || !source.error.isEmpty()
            || cache->operands.at(i).lock() != source.forgeBody) return false;
    }
    return cache->definition == suppressedBodyDefinition(body, accuracy);
}

bool hasDisplaySnapshot(const BodyDisplay &display) {
    // Una mesh incompleta si ricalcola all'apertura, cosi' l'avviso non si perde.
    return display.quality >= 0 && !display.failedFaces && display.failure.isEmpty()
        && (!display.vertices.isEmpty() || !display.edges.isEmpty() || !display.constructionCurves.isEmpty());
}

void writeDisplay(QDataStream &out, const BodyDisplay &display) {
    const auto precision = out.floatingPointPrecision();
    out.setFloatingPointPrecision(QDataStream::SinglePrecision); // QVector3D contiene float: stessi bit, meno byte.
    out << qint32(display.quality) << display.vertices << display.normals << display.edges << display.edgeIds
        << display.constructionCurves << display.faceEdges << display.faceIds << display.faceLabelPoints << display.triangleFaces;
    out.setFloatingPointPrecision(precision);
}

bool reasonableDisplay(const BodyDisplay &display) {
    qsizetype values = display.vertices.size() + display.normals.size() + display.edgeIds.size()
                     + display.faceIds.size() + display.faceLabelPoints.size() + display.triangleFaces.size();
    for (const QVector<QVector3D> &line : display.edges) values += line.size();
    for (const QVector<QVector3D> &line : display.constructionCurves) values += line.size();
    for (const QVector<int> &face : display.faceEdges) values += face.size();
    return values <= kMaxDisplayValues
        && (display.normals.isEmpty() || display.normals.size() == display.vertices.size())
        && display.edgeIds.size() <= display.edges.size()
        && display.faceIds.size() == display.faceLabelPoints.size()
        && (display.triangleFaces.isEmpty() || display.triangleFaces.size() * 3 == display.vertices.size());
}

bool readDisplay(ReadStream &in, BodyDisplay &display, quint32 cacheVersion) {
    qint32 quality = -1;
    const auto precision = in.floatingPointPrecision();
    if (cacheVersion >= 5) in.setFloatingPointPrecision(QDataStream::SinglePrecision);
    in >> quality >> display.vertices.writable() >> display.normals.writable() >> display.edges >> display.edgeIds
       >> display.constructionCurves >> display.faceEdges;
    if (cacheVersion >= 3) in >> display.faceIds >> display.faceLabelPoints;
    if (cacheVersion >= 4) in >> display.triangleFaces;
    in.setFloatingPointPrecision(precision);
    display.quality = quality;
    display.rayIndex.reset();
    display.instancedBase.reset();
    display.instanceTransforms.clear();
    return in.status() == QDataStream::Ok && quality >= 0 && reasonableDisplay(display);
}

// Schemi 1–3: origini dichiarate. Con operandi differiti lo schema 4
// conserva anche dimensioni, origini inferite e nomi già risolti.
QByteArray writeDeclaredHistory(const DeclaredHistorySnapshot &snapshot, const QVector<ExtrusionObject> &bodies) {
    if (!snapshot.history) return {};
    const auto &history = *snapshot.history;
    bool any = false;
    for (int k = 0; k < 3; ++k)
        for (int r = 0; r < history.resultSize(Kernel::EntityKind(k)); ++r)
            any = any || history.isDeclared(Kernel::EntityKind(k), r);
    if ((!any && !snapshot.names) || history.operandCount() != snapshot.operandIndices.size()) return {};
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    const auto hasAliases = [](const Kernel::FaceAliases &table) {
        return std::any_of(table.begin(), table.end(), [](const auto &aliases) { return !aliases.empty(); });
    };
    const bool hasSubshapes = snapshot.labels && (hasAliases(snapshot.labels->edges) || hasAliases(snapshot.labels->vertices));
    const bool hasFaces = snapshot.labels && hasAliases(snapshot.labels->faces);
    const quint32 schema = snapshot.names ? 4 : hasSubshapes ? 3 : hasFaces ? 2 : 1;
    out << schema << quint32(snapshot.operandIndices.size()); // Gli schemi 1 e 2 mantengono lo stesso formato.
    for (int n = 0; n < snapshot.operandIndices.size(); ++n) {
        const int operand = snapshot.operandIndices.at(n);
        out << qint32(operand) << quint64(bodies.at(operand).featureId);
        if (schema == 4)
            for (int k = 0; k < 3; ++k) out << qint32(history.operandSize(n, Kernel::EntityKind(k)));
    }
    for (int k = 0; k < 3; ++k) {
        const auto kind = Kernel::EntityKind(k);
        QVector<int> covered;
        for (int r = 0; r < history.resultSize(kind); ++r)
            if (history.isDeclared(kind, r) || (snapshot.names && !history.origins(kind, r).empty())) covered.append(r);
        out << quint32(covered.size());
        for (int r : covered) {
            const auto &links = history.origins(kind, r);
            out << qint32(r) << quint32(links.size());
            if (schema == 4) out << history.isDeclared(kind, r);
            for (const auto &link : links)
                out << qint32(link.operand) << quint8(link.kind) << qint32(link.index) << quint8(link.relation);
        }
    }
    const auto writeAliases = [&](const Kernel::FaceAliases &table) {
        QVector<int> ids;
        for (std::size_t i = 0; i < table.size(); ++i)
            if (!table[i].empty()) ids.append(int(i));
        out << quint32(ids.size());
        for (int id : ids) {
            const auto &aliases = table[std::size_t(id)];
            out << qint32(id) << quint32(aliases.size());
            for (const auto &alias : aliases) out << QString::fromStdString(alias);
        }
    };
    const DeclaredAliases empty;
    const auto &labels = snapshot.labels ? *snapshot.labels : empty;
    if (schema >= 2) writeAliases(labels.faces);
    if (schema >= 3) {
        writeAliases(labels.edges);
        writeAliases(labels.vertices);
    }
    if (snapshot.names)
        for (int k = 0; k < 3; ++k) writeAliases(snapshot.names->table(Kernel::EntityKind(k)));
    return out.status() == QDataStream::Ok ? data : QByteArray();
}

bool readDeclaredHistory(const QByteArray &data, const ExtrusionObject &body, int index,
                         const QVector<ExtrusionObject> &bodies, DeclaredHistorySnapshot &snapshot) {
    if (data.isEmpty()) return true;
    if (!body.forgeBody) return false;
    ReadStream in(data);
    in.setVersion(QDataStream::Qt_6_0);
    quint32 version = 0, count = 0;
    in >> version >> count;
    const auto expected = featureGenealogyOperandIndices(body, index, bodies);
    if (in.status() != QDataStream::Ok || version < 1 || version > 4 || count != quint32(expected.size())) return false;
    std::vector<const Kernel::Body *> operands;
    std::vector<int> sizes[3];
    for (int operand : expected) {
        qint32 savedIndex = -1;
        quint64 savedId = 0;
        in >> savedIndex >> savedId;
        if (in.status() != QDataStream::Ok || savedIndex != operand || savedId != bodies.at(operand).featureId) return false;
        operands.push_back(bodies.at(operand).forgeBody.get());
        if (version == 4) {
            for (auto &table : sizes) {
                qint32 size = 0;
                in >> size;
                if (size < 0 || in.status() != QDataStream::Ok) return false;
                table.push_back(size);
            }
        } else if (!operands.back()) return false;
    }
    const auto alive = [](const Kernel::Body &shape, Kernel::EntityKind kind, int entity) {
        if (kind == Kernel::EntityKind::Face) return shape.contains(Kernel::FaceId(entity));
        if (kind == Kernel::EntityKind::Edge) return shape.contains(Kernel::EdgeId(entity));
        return shape.contains(Kernel::VertexId(entity));
    };
    Kernel::BodyHistory history = Kernel::makeHistory(operands, *body.forgeBody);
    if (version == 4) {
        for (int n = 0; n < int(count); ++n)
            for (int k = 0; k < 3; ++k)
                if (operands[n] && sizes[k][n] != history.operandSize(n, Kernel::EntityKind(k))) return false;
        history = Kernel::BodyHistory(int(count), sizes[2], sizes[1], sizes[0],
            history.resultSize(Kernel::EntityKind::Face), history.resultSize(Kernel::EntityKind::Edge),
            history.resultSize(Kernel::EntityKind::Vertex));
    }
    for (int k = 0; k < 3; ++k) {
        const auto kind = Kernel::EntityKind(k);
        quint32 entities = 0;
        in >> entities;
        if (in.status() != QDataStream::Ok || entities > quint32(history.resultSize(kind))
            || quint64(entities) * 8 > quint64(in.device()->bytesAvailable())) return false;
        int previous = -1;
        for (quint32 r = 0; r < entities; ++r) {
            qint32 entity = -1;
            quint32 origins = 0;
            in >> entity >> origins;
            bool declared = true;
            if (version == 4) {
                in >> declared;
                if (entity <= previous || (!declared && !origins)) return false;
                previous = entity;
            }
            if (in.status() != QDataStream::Ok || !alive(*body.forgeBody, kind, entity) || history.isDeclared(kind, entity)
                || quint64(origins) * 10 > quint64(in.device()->bytesAvailable())) return false;
            std::vector<Kernel::HistoryLink> links;
            for (quint32 l = 0; l < origins; ++l) {
                qint32 operand = -1, source = -1;
                quint8 sourceKind = 255, relation = 255;
                in >> operand >> sourceKind >> source >> relation;
                if (in.status() != QDataStream::Ok || operand < 0 || operand >= int(operands.size()) || sourceKind > 2 || relation > 2
                    || source < 0 || source >= history.operandSize(operand, Kernel::EntityKind(sourceKind))
                    || (operands[operand] && !alive(*operands[operand], Kernel::EntityKind(sourceKind), source))) return false;
                links.push_back({operand, Kernel::EntityKind(sourceKind), source, Kernel::HistoryRelation(relation)});
            }
            if (declared) history.declareOrigins(kind, entity, std::move(links));
            else for (const auto &link : links) history.addOrigin(kind, entity, link);
            if (history.origins(kind, entity).size() != origins) return false; // origini duplicate
        }
    }
    DeclaredAliases labels;
    auto names = version == 4 ? std::make_shared<Kernel::ElementNames>() : nullptr;
    const auto readAliases = [&](Kernel::EntityKind kind, bool resolved = false) {
        quint32 count = 0;
        in >> count;
        const auto capacity = history.resultSize(kind);
        if (in.status() != QDataStream::Ok || count > quint32(capacity)
            || quint64(count) * 8 > quint64(in.device()->bytesAvailable())) return false;
        if (!count) return true;
        auto &table = resolved ? names->table(kind) : labels.table(kind);
        table.resize(std::size_t(capacity));
        for (quint32 i = 0; i < count; ++i) {
            qint32 id = -1;
            quint32 aliases = 0;
            in >> id >> aliases;
            if (in.status() != QDataStream::Ok || !alive(*body.forgeBody, kind, id)
                || (!resolved && !history.isDeclared(kind, id)) || !table[std::size_t(id)].empty()
                || aliases == 0 || quint64(aliases) * 4 > quint64(in.device()->bytesAvailable())) return false;
            auto &cell = table[std::size_t(id)];
            for (quint32 a = 0; a < aliases; ++a) {
                QString label;
                in >> label;
                if (in.status() != QDataStream::Ok || label.isEmpty() || label.size() > 4096) return false;
                const auto text = label.toStdString();
                if (std::find(cell.begin(), cell.end(), text) != cell.end()) return false;
                cell.push_back(text);
            }
        }
        return true;
    };
    if (version >= 2 && !readAliases(Kernel::EntityKind::Face)) return false;
    if (version >= 3 && (!readAliases(Kernel::EntityKind::Edge) || !readAliases(Kernel::EntityKind::Vertex))) return false;
    if (names) {
        names->body = body.forgeBody.get();
        for (int k = 0; k < 3; ++k) {
            const auto kind = Kernel::EntityKind(k);
            if (!readAliases(kind, true)) return false;
            for (int i = 0; i < history.resultSize(kind); ++i)
                if (alive(*body.forgeBody, kind, i) && names->primary(kind, i).empty()) return false;
        }
        snapshot.names = names;
    }
    if (in.status() != QDataStream::Ok || !in.atEnd()) return false;
    snapshot.history = std::make_shared<const Kernel::BodyHistory>(std::move(history));
    snapshot.operandIndices = expected;
    if (!labels.empty()) snapshot.labels = std::make_shared<const DeclaredAliases>(std::move(labels));
    return true;
}

// Il tip di un corpo nascosto a mano resta un risultato. Un utensile consumato
// e uno stadio superato, invece, servono solo alla modifica o al rollback.
QVector<bool> deferredStages(const DocumentState &state) {
    const auto &features = state.extrusions;
    QVector<bool> deferred(features.size(), false);
    QSet<quint64> tips, consumed;
    for (const auto &model : state.modelBodies) tips.insert(model.tipFeatureId);
    for (const auto &f : features) {
        if (f.suppressed || !f.error.isEmpty() || f.historyRebuildPending) continue;
        for (int operand : hiddenOperands(f, features)) {
            if (operand < 0 || operand >= features.size()) continue;
            const auto id = features.at(operand).modelBodyId;
            if (id && id != f.modelBodyId) consumed.insert(id);
        }
    }
    for (int i = 0; i < features.size(); ++i) {
        const auto &f = features.at(i);
        deferred[i] = (!state.assemblyDocument && f.modelBodyId && (f.deferredGeometry || f.forgeBody)
            && !f.suppressed && !f.historyRebuildPending && f.error.isEmpty()
            && (!tips.contains(f.featureId) || consumed.contains(f.modelBodyId)));
    }
    // Mantieni l'identità di passaggio degli stadi soppressi e i prototipi
    // condivisi dalle pose. Le sorgenti importate restano nella definizione.
    QHash<quint64, int> previous;
    for (int i = 0; i < features.size(); ++i) {
        const auto &f = features.at(i);
        const int base = f.suppressed ? previous.value(f.modelBodyId, -1) : instanceSource(f, i, features);
        if (base >= 0 && features.at(base).forgeBody) deferred[base] = false;
        previous.insert(f.modelBodyId, i);
    }
    return deferred;
}

// Le grandi griglie di poli sono terne di double. Raggruppare gli stessi
// byte di coordinate successive aiuta Zstandard. Nessuna conversione numerica.
// Blocchi indipendenti in cache CPU, coda incompleta invariata.
constexpr int kByteLanes = 3 * sizeof(double);
constexpr int kLaneBlock = 2048 * kByteLanes;

template<bool encode>
void transposeCoordinates(char *bytes, qsizetype size) {
    // Anche una parte con un solo risultato grande distribuisce il lavoro
    // per blocchi. Sui campioni piccoli evita di avviare altri thread.
    const auto workers = std::min<unsigned>(Kernel::threadCount(0), unsigned(size / (512 * 1024)));
    Kernel::parallelFor(size / kLaneBlock, workers, [bytes](std::size_t n) {
        std::array<char, kLaneBlock> block;
        auto *dest = bytes + n * kLaneBlock;
        std::memcpy(block.data(), dest, kLaneBlock);
        for (int lane = 0; lane < kByteLanes; ++lane)
            for (int i = 0; i < kLaneBlock / kByteLanes; ++i) {
                const int raw = i * kByteLanes + lane, grouped = lane * (kLaneBlock / kByteLanes) + i;
                dest[encode ? grouped : raw] = block[encode ? raw : grouped];
            }
    });
}

bool preferGroupedCoordinates(const std::string &data, quint8 compression) {
    if (data.size() < 4 * 1024 * 1024) return false;
    QByteArray sample;
    for (int i : {1, 3, 5, 7})
        sample.append(data.data() + (data.size() / kLaneBlock * i / 8) * kLaneBlock, kLaneBlock);
    const auto plain = DocumentReadDetail::compress(sample, compression, 1).size();
    transposeCoordinates<true>(sample.data(), sample.size());
    return DocumentReadDetail::compress(sample, compression, 1).size() * 10 < plain * 9;
}

QByteArray bodyCache(const QByteArray &payload, const DocumentState &state, quint8 compression) {
    auto deferred = deferredStages(state);
    // Anteprime non registrate e B-rep opachi (es. un passaggio identico
    // alla base) non forniscono nomi risolti. Tieni i loro operandi, senza
    // forzare l'inferenza al salvataggio.
    for (int i = state.extrusions.size() - 1; i >= 0; --i) {
        const auto &f = state.extrusions.at(i);
        if (deferred.at(i) || !f.forgeBody || f.cachedGeometry) continue;
        for (int operand : bodyOperands(f)) {
            if (operand < 0 || operand >= i || !deferred.at(operand)) continue;
            const auto &source = state.extrusions.at(operand);
            if (source.forgeBody && (source.forgeBody == f.forgeBody || !elementNamesOf(*f.forgeBody)))
                deferred[operand] = false;
        }
    }
    const bool compact = deferred.contains(true);
    QVector<int> suppressedResults;
    for (int index = 0; index < state.extrusions.size(); ++index) {
        const auto &body = state.extrusions.at(index);
        if (body.suppressed && suppressedBodyCacheMatches(body, index, state.extrusions, state.calculationAccuracy))
            suppressedResults.append(index);
    }
    QByteArray cache;
    QBuffer buffer(&cache);
    buffer.open(QIODevice::WriteOnly);
    QDataStream out(&buffer);
    out.setVersion(QDataStream::Qt_6_0);
    const bool instances=std::any_of(state.extrusions.cbegin(),state.extrusions.cend(),assemblyInstance);
    const bool runout = std::any_of(state.extrusions.cbegin(), state.extrusions.cend(), usesVertexRunout);
    const bool autoLoft = std::any_of(state.extrusions.cbegin(), state.extrusions.cend(), usesAutomaticLoftAlignment);
    const quint32 version = compact ? kBodyCacheVersion : autoLoft ? 25u : runout ? 24u : (instances ? 23u : 22u);
    out << QByteArray(FORGECAD_SOURCE_HASH) << definitionHash(payload) << kBodyCacheTag;
    const auto versionOffset = buffer.pos();
    out << version << quint32(state.extrusions.size());
    bool resolved = false;
    SnapshotChunkWriter chunks(out);
    for (int index = 0; index < state.extrusions.size(); ++index) {
        const ExtrusionObject &body = state.extrusions.at(index);
        if (deferred.at(index)) {
            out << quint8(3) << quint8(0);
            chunks.write({});
            continue;
        }
        std::string data;
        const bool shared = assemblyInstance(body) && body.firstBody >= 0 && body.firstBody < index &&
                            body.forgeBody && body.forgeBody == state.extrusions.at(body.firstBody).forgeBody;
        Kernel::Transform3 pose;
        const bool positioned = !shared && !body.historyRebuildPending && !body.suppressed &&
            body.error.isEmpty() && instanceSource(body,index,state.extrusions)>=0 &&
            instancePose(body.forgeBody,state.extrusions.at(body.firstBody).forgeBody,pose);
        if (!positioned && !shared && !body.historyRebuildPending && body.forgeBody) {
            try {
                data = Kernel::writeBodyBinary(*body.forgeBody);
            } catch (const std::exception &) {
                data.clear();  // geometria che il formato non conosce: si ricalcolera'
            }
        }
        const bool grouped = compact && preferGroupedCoordinates(data, compression);
        if (grouped) transposeCoordinates<true>(data.data(), qsizetype(data.size()));
        out << quint8(positioned ? 2 : grouped ? 4 : data.empty() ? 0 : 1);
        if (positioned) for (int r=0;r<3;++r) {
            for (int c=0;c<3;++c) out << pose.matrix(r,c);
            out << pose.translationPart()[r];
        }
        if (!data.empty()) {
            out << body.error;
            chunks.write(QByteArray(data.data(), qsizetype(data.size())));
        }
        // I risultati nascosti a mano conservano la sola geometria esatta.
        const bool display = !shared && !body.historyRebuildPending && body.visible && hasDisplaySnapshot(body.display)
            && instanceSource(body,index,state.extrusions)<0;
        out << quint8(display ? 1 : 0);
        if (display) writeDisplay(out, body.display);
        auto declared = data.empty() && !positioned ? DeclaredHistorySnapshot() : declaredHistorySnapshot(body, index, state.extrusions);
        if (compact && !shared && body.forgeBody && !body.suppressed && !declared.names) {
            const auto indices = featureGenealogyOperandIndices(body, index, state.extrusions);
            if (std::any_of(indices.cbegin(), indices.cend(), [&](int i) { return deferred.at(i); })) {
                // Il salvataggio diretto di una cache legacy può precedere il viewport.
                if (body.cachedGeometry)
                    for (int i = 0; i <= index; ++i)
                        registerFeatureGenealogy(state.extrusions.at(i), i, state.sketches, state.extrusions);
                declared.names = elementNamesOf(*body.forgeBody);
                declared.history = featureHistoryOf(*body.forgeBody);
                declared.operandIndices = indices;
                if (!declared.names || !declared.history || declared.history->operandCount() != indices.size())
                    return {}; // nessuna cache parziale con una genealogia incompleta
            }
        }
        resolved |= bool(declared.names);
        chunks.write(writeDeclaredHistory(declared, state.extrusions));
    }
    out << quint32(suppressedResults.size());
    for (int index : suppressedResults) {
        auto active = state.extrusions.at(index);
        active.forgeBody = active.suppressedBodyCache->result;
        active.suppressed = false;
        QByteArray geometry;
        try {
            const auto exact = Kernel::writeBodyBinary(*active.forgeBody);
            geometry = QByteArray(exact.data(), qsizetype(exact.size()));
        } catch (const std::exception &) {
            // Geometria opzionale: il risultato puo' essere rigenerato.
        }
        out << qint32(index);
        chunks.write(geometry);
        const auto snapshot = declaredHistorySnapshot(active, index, state.extrusions);
        resolved |= bool(snapshot.names);
        chunks.write(geometry.isEmpty() ? QByteArray() : writeDeclaredHistory(snapshot, state.extrusions));
    }
    // Dopo un rollback tutti gli operandi possono essere tornati in RAM,
    // ma una storia risolta richiede comunque un lettore dello schema 4.
    if (resolved && !compact) {
        if (!buffer.seek(versionOffset)) return {};
        out << kBodyCacheVersion;
    }
    return out.status() == QDataStream::Ok ? DocumentReadDetail::compress(cache, compression, 9) : QByteArray();
}

void recoverLegacySheetRoles(const DocumentState &document, const QVector<ExtrusionObject> &snapshot,
                             int index, DeclaredHistorySnapshot &history) {
    const auto &source = snapshot.at(index);
    if (!history.history || !history.labels || !history.labels->edges.empty() || !history.labels->vertices.empty()
        || !source.forgeBody || !source.forgeBody->isSheet() || source.suppressed || source.operation >= 0
        || source.feature != BodyFeature::Extrusion || source.extent != 0 || source.mergeOperation != 0
        || source.sketchIndex < 0 || source.sketchIndex >= document.sketches.size()) return;
    const auto &sketch = document.sketches.at(source.sketchIndex);
    if (sketch.segments.size() != 1 || sketch.isConstructionSegment(0) || !sketch.curves.isEmpty()) return;
    try {
        auto rebuilt = source;
        rebuilt.forgeBody = forgeExtrusionFeature(rebuilt, index, document.sketches, snapshot, nullptr);
        // Le cache con le sole etichette delle facce non distinguono i ruoli.
        // Si ammettono quelli rigenerati solo a parità di B-rep serializzato,
        // inclusi indici, orientamento e incidenze della geometria salvata.
        if (!rebuilt.forgeBody || Kernel::writeBodyBinary(*rebuilt.forgeBody) != Kernel::writeBodyBinary(*source.forgeBody)) return;
        const auto generated = declaredHistorySnapshot(rebuilt, index, snapshot);
        if (!generated.labels || !generated.history || generated.labels->faces != history.labels->faces) return;
        auto coverage = *history.history;
        auto labels = *history.labels;
        for (const auto kind : {Kernel::EntityKind::Edge, Kernel::EntityKind::Vertex}) {
            const auto &roles = generated.labels->table(kind);
            for (std::size_t entity = 0; entity < roles.size(); ++entity) {
                const int id = int(entity);
                if (!roles[entity].empty() && !coverage.isDeclared(kind, id))
                    coverage.declareOrigins(kind, id, generated.history->origins(kind, id));
            }
            labels.table(kind) = roles;
        }
        auto restoredHistory = std::make_shared<const Kernel::BodyHistory>(std::move(coverage));
        history.labels = std::make_shared<const DeclaredAliases>(std::move(labels));
        history.history = std::move(restoredHistory);
    } catch (const std::exception &) {
        // La cache rimane leggibile anche quando la prova non è disponibile.
    }
}

void applyBodyCache(const QByteArray &compressed, const QByteArray &payload, DocumentState &state, bool previewCache,
                    const DocumentReadLimits &limits, quint8 compression) {
    // Anche i costruttori letti dal B-rep (per esempio cerchi molto piccoli)
    // devono usare il profilo salvato, prima di creare i worker di lettura.
    Kernel::PrecisionScope precision(state.calculationAccuracy);
    const bool profile=qEnvironmentVariableIsSet("FORGECAD_PROFILE_READ");
    QElapsedTimer timer;if(profile)timer.start();
    const auto stage=[&](const char *name){if(profile)qInfo("LETTURA cache %s: %lld ms",name,static_cast<long long>(timer.restart()));};
    QByteArray cache;
    if (!DocumentReadDetail::uncompress(compressed, limits.cacheBytes, cache, compression) || cache.isEmpty()) return;
    stage("decompressione");
    ReadStream in(cache);
    in.setVersion(QDataStream::Qt_6_0);
    QByteArray sourceHash, payloadHash;
    quint32 marker = 0, cacheVersion = 1, count = 0;
    in >> sourceHash >> payloadHash >> marker;
    (void)sourceHash;  // informativa: lo snapshot resta valido tra versioni del kernel
    if (marker == kBodyCacheTag) in >> cacheVersion >> count;
    else count = marker;  // cache storica: il terzo valore era direttamente il numero dei corpi
    if (in.status() != QDataStream::Ok || cacheVersion > kBodyCacheVersion
        || payloadHash != definitionHash(payload) || count != quint32(state.extrusions.size()))
        return;
    // I vecchi loft potevano trasformare salti di velocita' parametrica
    // delle curve G1 in creste della superficie. La definizione resta valida,
    // ma quel risultato non va riutilizzato. Scartare lo snapshot intero
    // rigenera anche i derivati senza mescolare B-rep di generazioni diverse.
    // Gli altri documenti conservano la portabilita' delle cache tra kernel.
    // Le revisioni check-in sono snapshot immutabili: la loro lettura e
    // validazione devono conservare la geometria storica, anche dopo il fix.
    // Anche i raccordi precedenti potevano introdurre curvature spurie
    // attraversando nodi degli appoggi: rigenerare insieme tutti i derivati.
    // Rigenerare anche specchi/ripetizioni precedenti alle istanze condivise,
    // cosi' la prossima cache non conserva le vecchie griglie duplicate.
    // Le loft precedenti alla cache 12 concentravano la correzione G1
    // in una riga di poli; i raccordi usavano il jet opposto sui nodi.
    // Cache 13: i tagli per lunghezza vicini ai nodi non creano piu'
    // micro campate NURBS che falsavano la normale delle loft adiacenti.
    // Cache 14: pose NURBS conservano le SP-curve dei poli singolari;
    // cucitura elimina solo i bordi realmente collassati, prima di unirli.
    // Cache 15: guide del loft con nodi comuni entro arrotondamento e
    // offset cuciti stabili sulle sezioni quasi tangenti.
    if (state.version.checkinId.isNull()
        && std::any_of(state.extrusions.cbegin(), state.extrusions.cend(),
            [cacheVersion](const ExtrusionObject &body) {
                return !body.suppressed && ((cacheVersion < 14 && (body.feature == BodyFeature::Pattern
                        || body.feature == BodyFeature::Transform || body.feature == BodyFeature::Sew))
                    || (cacheVersion < 15 && body.feature == BodyFeature::Loft)
                    || (cacheVersion < 12 && body.feature == BodyFeature::Blend)
                    || (cacheVersion < 10 && (body.feature == BodyFeature::Pattern || body.feature == BodyFeature::Transform)));
            }))
        return;

    struct CachedBody {
        QString error;
        QByteArray data;
        QByteArray declared;
        BodyDisplay display;
        std::optional<Kernel::Transform3> pose;
        bool deferred = false;
        bool grouped = false;
        bool hasBody = false;
        bool hasDisplay = false;
    };
    if (quint64(count) > quint64(in.device()->bytesAvailable())) return;
    std::vector<CachedBody> records;
    SnapshotChunkReader chunks(in, limits.cacheBytes);
    for (quint32 i = 0; i < count; ++i) {
        CachedBody record;
        quint8 has = 0;
        in >> has;
        if (has > (cacheVersion >= 26 ? 4 : cacheVersion >= 23 ? 2 : 1)) return;
        record.deferred = has == 3;
        record.grouped = has == 4;
        record.hasBody = has == 1 || record.grouped;
        if (has==2) {
            const auto &feature=state.extrusions.at(int(i));
            if (feature.suppressed || assemblyInstance(feature) || instanceSource(feature,int(i),state.extrusions)<0) return;
            double matrix[3][3]{};
            Kernel::Vec3 translation;
            for (int r=0;r<3;++r) {
                for (int c=0;c<3;++c) in >> matrix[r][c];
                in >> translation[r];
            }
            record.pose=Kernel::Transform3::fromParts(matrix,translation);
        } else if (record.hasBody) {
            in >> record.error;
            if (cacheVersion >= 5) record.data = chunks.read();
            else in >> record.data;
        }
        if (cacheVersion >= 2) {
            quint8 hasDisplay = 0;
            in >> hasDisplay;
            record.hasDisplay = hasDisplay != 0;
            if (record.hasDisplay && !readDisplay(in, record.display, cacheVersion)) return;
            // Le mesh precedenti possono contenere vertici prodotti mentre
            // l'upload CUDA era ancora in corso. Conservare i B-rep esatti,
            // rigenerando solo il display al primo caricamento.
            if (cacheVersion < 5) {
                record.hasDisplay = false;
                record.display = {};
            }
        }
        if (cacheVersion >= 6) record.declared = chunks.read();
        if (in.status() != QDataStream::Ok) return;
        if (record.deferred && (record.hasDisplay || !record.declared.isEmpty())) return;
        records.push_back(std::move(record));
    }
    struct SuppressedRecord {
        int index;
        QByteArray data, declared;
    };
    std::vector<SuppressedRecord> suppressedResults;
    if (cacheVersion >= 19) {
        quint32 saved = 0;
        if (!in.readCount(saved, 12) || saved > count) return;
        int previous = -1;
        for (quint32 i = 0; i < saved; ++i) {
            qint32 index = -1;
            in >> index;
            if (index <= previous || index >= int(count) || !state.extrusions.at(index).suppressed) return;
            auto geometry = chunks.read();
            auto declared = chunks.read();
            if (in.status() != QDataStream::Ok) return;
            suppressedResults.push_back({index, std::move(geometry), std::move(declared)});
            previous = index;
        }
    }
    if (!in.atEnd()) return;
    stage("record e mesh");

    // Uno stadio soppresso passa lo stesso corpo dello stadio precedente.
    // La condivisione va ripristinata prima di confrontare la genealogia.
    QVector<int> passThrough(count, -1);
    QHash<quint64, int> lastByBody;
    for (quint32 i = 0; i < count; ++i) {
        const auto &feature = state.extrusions.at(int(i));
        if (!feature.modelBodyId) continue;
        const int previous = lastByBody.value(feature.modelBodyId, -1);
        if (feature.suppressed && previous >= 0 && records[i].hasBody
            && records[std::size_t(previous)].hasBody && records[i].data == records[std::size_t(previous)].data)
            passThrough[int(i)] = previous;
        lastByBody.insert(feature.modelBodyId, int(i));
    }

    // I body sono indipendenti nello snapshot: lettura binaria e indici per il
    // picking vengono ricostruiti su tutti i core. Eventuali record non piu'
    // leggibili ricadranno nella normale rigenerazione parametrica.
    std::vector<ForgeBody> bodies(count);
    for (auto &record : records)
        if (record.grouped) transposeCoordinates<false>(record.data.data(), record.data.size());
    const auto geometryPool = Kernel::makeBodyReadPool();
    std::vector<std::shared_ptr<const Kernel::RayFaceIndex>> rayIndices(count);
    Kernel::parallelFor(count, Kernel::threadCount(0), [&](std::size_t i) {
        if (!records[i].hasBody || passThrough.at(int(i)) >= 0) return;
        try {
            bodies[i] = Kernel::publishBody(
                Kernel::readBodyBinary(std::string_view(records[i].data.constData(), std::size_t(records[i].data.size())), *geometryPool));
            if (records[i].hasDisplay) {
                try {
                    rayIndices[i] = std::make_shared<const Kernel::RayFaceIndex>(*bodies[i]);
                } catch (const std::exception &) {
                    rayIndices[i].reset();
                }
            }
        } catch (const std::exception &) {
            bodies[i].reset();
        }
    });
    for (quint32 i = 0; i < count; ++i) {
        const int previous = passThrough.at(int(i));
        if (previous >= 0) {
            bodies[i] = bodies[std::size_t(previous)];
            rayIndices[i] = rayIndices[std::size_t(previous)];
        }
        if (records[i].hasBody && !bodies[i]) return;  // snapshot atomico: niente dipendenze miste
    }
    stage("B-rep e indici");
    // Si validano anche tutte le dichiarazioni prima di applicare lo snapshot
    // o di registrarle. Una cache incoerente ricade nella rigenerazione dalla
    // definizione, evitando B-rep salvati con nomi di provenienza sbagliati.
    // Ripristina le identità condivise prima di validare la provenienza delle pose.
    for (quint32 i = 0; i < count; ++i) {
        const auto &feature = state.extrusions.at(int(i));
        if (records[i].pose) {
            const auto &parent=bodies[feature.firstBody];
            if (!parent || records[i].hasDisplay) return;
            try {
                bodies[i]=Kernel::publishBody(Kernel::placeInstance(*parent,*records[i].pose));
            } catch (const std::exception &) { return; }
        } else if (!bodies[i] && assemblyInstance(feature) && feature.firstBody >= 0 && feature.firstBody < int(i))
            bodies[i] = bodies[feature.firstBody];
    }
    QVector<ExtrusionObject> snapshotBodies = state.extrusions;
    for (quint32 i = 0; i < count; ++i) {
        snapshotBodies[int(i)].forgeBody = bodies[i];
        snapshotBodies[int(i)].deferredGeometry = records[i].deferred;
    }
    std::vector<DeclaredHistorySnapshot> histories(count);
    for (quint32 i = 0; i < count; ++i) {
        const auto &f = snapshotBodies.at(int(i));
        if (!readDeclaredHistory(records[i].declared, f, int(i), snapshotBodies, histories[i])) return;
        if (histories[i].names && cacheVersion < 26) return;
        if (cacheVersion >= 26 && bodies[i] && !f.suppressed && !histories[i].names)
            for (int operand : featureGenealogyOperandIndices(f, int(i), snapshotBodies))
                if (records[operand].deferred) return;
    }
    if (cacheVersion >= 26) {
        auto check = state;
        check.extrusions = snapshotBodies;
        const auto allowed = deferredStages(check);
        for (quint32 i = 0; i < count; ++i)
            if (records[i].deferred && !allowed.at(i)) return;
    }
    stage("storia");
    // Cache precedenti: le copie di una funzione potevano perdere le
    // dichiarazioni delle facce costruite dallo strumento. Il B-rep era
    // corretto, ma i nomi cambiavano alla riapertura. Rigenerare soltanto
    // queste feature e i loro derivati, conservando gli altri snapshot.
    // Cache 18 riusa gli attraversamenti del B-rep per il contorno campionato della TPMS.
    // I check-in mantengono sempre la propria geometria storica.
    QVector<bool> rebuildFeature(count, false);
    // Le copie di lavoro precedenti possono avere la spunta attiva ma
    // una calotta già calcolata. Conserva gli snapshot degli altri rami.
    // Rigenera anche i derivati di un loft con cucitura automatica precedente.
    if (cacheVersion < 25 && state.version.checkinId.isNull()
        && (cacheVersion < 22 || std::any_of(snapshotBodies.cbegin(), snapshotBodies.cend(), usesAutomaticLoftAlignment)
            || (cacheVersion < 24 && std::any_of(snapshotBodies.cbegin(), snapshotBodies.cend(), usesVertexRunout)))) {
        for (quint32 i = 0; i < count; ++i) {
            const auto &feature = snapshotBodies.at(int(i));
            bool obsolete = usesAutomaticLoftAlignment(feature) || (cacheVersion < 24 && usesVertexRunout(feature))
                || (cacheVersion < 16 && feature.feature == BodyFeature::Pattern && feature.pattern.featureOnly)
                || (cacheVersion < 18 && feature.feature == BodyFeature::VolumetricStructure
                    && feature.volumeStructure.mode == VolumeStructureMode::CurvedGyroid);
            // Fino alla cache 19 il secondo raccordo poteva essere costruito
            // prima del suo predecessore quando aveva misura maggiore.
            if (feature.operation < 0 && feature.feature == BodyFeature::Blend && feature.chamferSpec.fillet.mode == 0
                && feature.firstBody >= 0 && feature.firstBody < int(i)) {
                const auto &base = snapshotBodies.at(feature.firstBody);
                obsolete = obsolete || (cacheVersion < 20 && base.feature == BodyFeature::Blend
                                        && base.chamferSpec.fillet.mode == 0 && feature.blendSize > base.blendSize);
                // Fino alla cache 20 il raccordo poteva lasciare una faccia
                // piana dentro il bordo cilindrico, anche su un corpo importato.
                if (cacheVersion < 21 && !obsolete && (!feature.blendChamfer || feature.chamferSpec.mode == 0)) {
                    if (!base.forgeBody) obsolete = true;
                    else for (Kernel::FaceId id : base.forgeBody->faces()) {
                        const auto &face = base.forgeBody->face(id);
                        const auto *cylinder = dynamic_cast<const Kernel::CylindricalSurface *>(face.surface.get());
                        if (face.sense && cylinder && cylinder->radius() <= feature.blendSize) {
                            obsolete = true;
                            break;
                        }
                    }
                }
            }
            // La cache 21 può contenere un raccordo circolare concavo che
            // oltrepassa una faccia terminale piana tangente al cilindro.
            const int filletMode = feature.chamferSpec.fillet.mode;
            if (cacheVersion < 22 && !obsolete && feature.operation < 0 && feature.feature == BodyFeature::Blend
                && !feature.blendChamfer && (filletMode == 0 || filletMode == 3)
                && feature.firstBody >= 0 && feature.firstBody < int(i)) {
                const auto &base = snapshotBodies.at(feature.firstBody).forgeBody;
                if (!base) obsolete = true;
                else for (Kernel::EdgeId id : base->edges()) {
                    const auto &edge = base->edge(id);
                    if (edge.curve->type() != Kernel::CurveType::Circle || base->edgeStart(id) == base->edgeEnd(id)
                        || base->isLaminar(id)) continue;
                    const auto &a = base->face(base->finFace(edge.forward));
                    const auto &b = base->face(base->finFace(edge.backward));
                    if ((a.sense && a.surface->type() == Kernel::SurfaceType::Cylinder
                            && b.surface->type() == Kernel::SurfaceType::Plane)
                        || (b.sense && b.surface->type() == Kernel::SurfaceType::Cylinder
                            && a.surface->type() == Kernel::SurfaceType::Plane)) {
                        obsolete = true;
                        break;
                    }
                }
            }
            rebuildFeature[int(i)] = obsolete;
        }
        rebuildFeature = historyDependents(state.sketches, snapshotBodies, rebuildFeature, {}).features;
    }
    for (quint32 i = 0; i < count; ++i) {
        ExtrusionObject &body = state.extrusions[int(i)];
        if (records[i].deferred && !rebuildFeature[i]) body.deferredGeometry = true;
        if (!bodies[i] || rebuildFeature[i]) continue;
        body.forgeBody = std::move(bodies[i]);
        body.solid = !body.forgeBody->isSheet();
        body.error = records[i].error;
        if (records[i].hasDisplay) {
            body.display = std::move(records[i].display);
            body.display.rayIndex = std::move(rayIndices[i]);
        }
        // Lo snapshot e' uno stato CAD completo, non un risultato usa-e-getta
        // della build: puo' aprirsi anche dopo un aggiornamento del kernel.
        // Alla prima modifica della storia cachedGeometry viene azzerato e il
        // corpo torna a essere calcolato dalla definizione parametrica.
        body.cachedGeometry = true;
        if (histories[i].names) {
            registerResolvedHistory(body, snapshotBodies, histories[i]);
            if (records[i].pose)
                registerInstancePose(body.forgeBody, snapshotBodies.at(body.firstBody).forgeBody, *records[i].pose);
        } else if (histories[i].history) {
            if (!previewCache && state.version.checkinId.isNull())
                recoverLegacySheetRoles(state, snapshotBodies, int(i), histories[i]);
            std::vector<ForgeBody> operands;
            for (int operand : histories[i].operandIndices) operands.push_back(snapshotBodies.at(operand).forgeBody);
            registerDeclaredHistory(body.forgeBody, operands, *histories[i].history,
                                   histories[i].labels ? *histories[i].labels : DeclaredAliases{});
            if (records[i].pose)
                registerInstancePose(body.forgeBody,snapshotBodies.at(body.firstBody).forgeBody,*records[i].pose);
        }
    }

    for (const auto &saved : suppressedResults) {
        if (saved.data.isEmpty() || rebuildFeature.at(saved.index)) continue;
        try {
            auto active = state.extrusions.at(saved.index);
            active.suppressed = false;
            active.error.clear();
            active.forgeBody = Kernel::publishBody(
                Kernel::readBodyBinary(std::string_view(saved.data.constData(), std::size_t(saved.data.size())), *geometryPool));
            const auto retained = makeSuppressedBodyCache(active, saved.index, state.extrusions, state.calculationAccuracy);
            if (!retained) continue;
            DeclaredHistorySnapshot history;
            if (!readDeclaredHistory(saved.declared, active, saved.index, state.extrusions, history)) continue;
            if (history.history) {
                std::vector<ForgeBody> operands;
                for (int operand : history.operandIndices) operands.push_back(state.extrusions.at(operand).forgeBody);
                registerDeclaredHistory(active.forgeBody, operands, *history.history,
                                        history.labels ? *history.labels : DeclaredAliases{});
            }
            state.extrusions[saved.index].suppressedBodyCache = retained;
        } catch (const std::exception &) {
            // Un risultato opzionale illeggibile non e' necessario alla scena.
        }
    }
}

void upgradeCachedLegacySketchSupports(DocumentState &state) {
    using namespace Kernel;
    PrecisionScope precision(state.calculationAccuracy);
    int registeredThrough = -1;
    for (auto &sketch : state.sketches) {
        if (sketch.plane != kFacePlane || !sketch.support || sketch.support->kind != 5) continue;
        const auto &support = *sketch.support;
        const auto &point = support.point;
        if (!point.name.isEmpty() || point.geometry != int(SurfaceType::Plane) || point.context == -1) continue;

        int owner = support.index;
        if (support.featureId) {
            owner = -1;
            for (int i = 0; i < state.extrusions.size(); ++i)
                if (state.extrusions.at(i).featureId == support.featureId) { owner = i; break; }
        }
        if (owner < 0 || owner >= state.extrusions.size()) continue;
        const auto &feature = state.extrusions.at(owner);
        if (!feature.cachedGeometry || !feature.forgeBody || !feature.error.isEmpty() || feature.suppressed) continue;
        const Body &body = *feature.forgeBody;
        const FaceId face(point.subshape);
        if (!body.contains(face)) continue;
        const auto *plane = dynamic_cast<const Plane *>(body.face(face).surface.get());
        if (!plane) continue;

        const Vec3 picked(point.x, point.y, point.z);
        const Vec3 origin(sketch.frame.origin[0], sketch.frame.origin[1], sketch.frame.origin[2]);
        const Vec3 normal(sketch.frame.normal[0], sketch.frame.normal[1], sketch.frame.normal[2]);
        if (!isFinite(picked) || !isFinite(origin) || !isFinite(normal)) continue;
        const Vec3 outward = body.face(face).sense ? plane->frame().zDir() : -plane->frame().zDir();
        const double tolerance = std::max(linearResolution(), 4e-7 * std::max(1.0, norm(picked)));
        if (!(norm(normal) > 0) || dot(normal, outward) < (1.0 - 1e-8) * norm(normal)
            || std::abs(dot(origin - plane->frame().origin(), outward)) > tolerance) continue;

        const auto location = [&](FaceId candidate) {
            const auto *surface = dynamic_cast<const Plane *>(body.face(candidate).surface.get());
            if (!surface) return PointLocation::Outside;
            const auto &frame = surface->frame();
            const double height = dot(picked - frame.origin(), frame.zDir());
            if (std::abs(height) > tolerance) return PointLocation::Outside;
            return classifyPointOnFace(body, candidate, picked - height * frame.zDir(), tolerance);
        };
        try {
            if (location(face) != PointLocation::Inside) continue;
            const auto faces = body.faces();
            if (std::any_of(faces.begin(), faces.end(), [&](FaceId other) {
                    return other != face && location(other) != PointLocation::Outside;
                })) continue;
        } catch (const std::logic_error &) {
            // Una classificazione inconcludente lascia utilizzabile il riferimento storico.
            continue;
        }

        // Il payload verificato della cache descrive il B-rep sul quale si
        // controlla l'indice storico. Non si usa il risolutore con ripiego.
        while (registeredThrough < owner) {
            const int index = ++registeredThrough;
            registerFeatureGenealogy(state.extrusions.at(index), index, state.sketches, state.extrusions);
        }
        const auto named = faceReference(body, face, picked);
        const auto names = elementNamesOf(body);
        const auto role = named.name.section(QLatin1Char(':'), 1);
        if (named.context != point.context || role.isEmpty() || role.startsWith(QLatin1Char('F'))
            || role.startsWith(QLatin1Char('H')) || !names
            || names->find(EntityKind::Face, named.name.toStdString()).size() != 1) continue;

        auto migrated = std::make_shared<GeometryRef>(support);
        migrated->index = owner;
        migrated->featureId = feature.featureId;
        migrated->point.name = named.name;
        sketch.support = std::move(migrated);
    }
}

}

void rememberSuppressedBody(ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies, double accuracy) {
    body.suppressedBodyCache = body.historyRebuildPending ? nullptr : makeSuppressedBodyCache(body, index, bodies, accuracy);
}

void reuseSuppressedBody(ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies, double accuracy) {
    if (body.suppressed || !body.suppressedBodyCache) return;
    body.cachedGeometry = false; // Lo snapshot di passaggio vale solo durante la soppressione.
    if (suppressedBodyCacheMatches(body, index, bodies, accuracy)) {
        body.forgeBody = body.suppressedBodyCache->result;
        body.cachedGeometry = true;
        body.error.clear();
        body.notice.clear();
        body.referenceResolutions.clear();
        body.buildDiagnostic = {};
        body.display = {};
    }
    body.suppressedBodyCache.reset();
}

DocumentReadLimits documentOpenReadLimits(quint64 availableBytes,int requestedMiB) {
    DocumentReadLimits limits;
    constexpr quint64 mib=1024*1024;
    const quint64 requested=requestedMiB>0?quint64(requestedMiB)*mib:4096*mib;
    const quint64 memoryBudget=availableBytes?availableBytes/8:quint64(limits.cacheBytes);
    limits.cacheBytes=qsizetype(std::min({requested,memoryBudget,quint64(4096)*mib,
                                        quint64(std::numeric_limits<qsizetype>::max())}));
    return limits;
}
DocumentReadLimits documentOpenReadLimits() {
    return documentOpenReadLimits(availableMemoryBytes(),
        QSettings().value(QStringLiteral("document/openCacheMiB"),0).toInt());
}

QString canonicalDocumentPath(const QString &path) {
    const QFileInfo info(path);
    const QString existing = info.canonicalFilePath();
    if (!existing.isEmpty()) return existing;
    const QString parent = info.dir().canonicalPath();
    return QDir::cleanPath(parent.isEmpty() ? info.absoluteFilePath() : QDir(parent).filePath(info.fileName()));
}

QString documentFileFingerprint(const QString &path, QByteArray &fingerprint) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
        return QStringLiteral("Impossibile verificare la copia su disco: %1").arg(path);
    fingerprint = hash.result();
    return {};
}

DocumentFileLock::DocumentFileLock(const QString &path)
    : path_(canonicalDocumentPath(path)), lock_(path_ + QStringLiteral(".lock")) {
    lock_.setStaleLockTime(0);
}

QString DocumentFileLock::acquire() {
    if (lock_.isLocked()) return owns(path_) ? QString() : QStringLiteral("Il blocco esclusivo del documento e' stato perso.");
    if (!lock_.tryLock(0)) {
        if (lock_.error() == QLockFile::LockFailedError) {
            qint64 pid = 0; QString host, app;
            const bool known = lock_.getLockInfo(&pid, &host, &app);
            return QStringLiteral("Il documento e' gia' aperto o bloccato da un'altra sessione.\n%1%2")
                .arg(path_, known ? QStringLiteral("\nComputer: %1 — Applicazione: %2 — Processo: %3").arg(host, app).arg(pid) : QString());
        }
        return QStringLiteral("Impossibile ottenere l'accesso esclusivo a %1.\nVerifica la connessione e i permessi di scrittura nella cartella del documento.").arg(path_);
    }
    QFile marker(lock_.fileName());
    if (!marker.open(QIODevice::ReadOnly) || (identity_ = marker.readAll()).isEmpty()) {
        lock_.unlock();
        return QStringLiteral("Impossibile verificare il blocco esclusivo di %1.").arg(path_);
    }
    return {};
}

bool DocumentFileLock::owns(const QString &path) const {
    if (!lock_.isLocked() || identity_.isEmpty() || canonicalDocumentPath(path) != path_) return false;
    QFile marker(lock_.fileName());
    return marker.open(QIODevice::ReadOnly) && marker.readAll() == identity_;
}

namespace {
bool hasProfileSourceHistory(const DocumentState &state) {
    return std::any_of(state.sketches.cbegin(), state.sketches.cend(), [](const SketchObject &sketch) {
        return sketch.segmentSources.next != 0 || sketch.curveSources.next != 0;
    });
}

QString encodeDocumentVersion(const DocumentState &state, QByteArray &bytes, bool bodies, int compressionLevel,
                              quint16 version, bool migrateLegacyAliases = false) {
    try {
        if (!Kernel::validCalculationAccuracy(state.calculationAccuracy))
            return QStringLiteral("Precisione di calcolo del documento non valida.");
        if (version < 83 && hasProfileSourceHistory(state))
            return QStringLiteral("La genealogia dei fianchi richiede il formato 83.");
        Kernel::PrecisionScope precision(state.calculationAccuracy);
        const auto ellipseError = [&](const CurveObject &curve) -> QString {
            if (curve.tool != DrawingTool::EllipseExtremes) return {};
            if (version < 70) return QStringLiteral("L'ellisse per estremi richiede il formato 70.");
            return validStoredEllipse(curve, version, true) ? QString()
                : QStringLiteral("Definizione dell'ellisse per estremi non valida.");
        };
        for (const auto &sketch : state.sketches) {
            if ((version < 111 && (!sketch.supportGroups.isEmpty() || !sketch.segmentSources.splits.isEmpty()
                                   || !sketch.curveSources.splits.isEmpty())) || !validSketchSupportGroups(sketch))
                return QStringLiteral("Legami fra tratti dello schizzo non validi o incompatibili con il formato.");
            if ((!sketch.divisions.isEmpty() && version < 106) || !validSketchDivisions(sketch))
                return QStringLiteral("Divisione dello schizzo non valida o incompatibile con il formato.");
            if (!validProfileSources(sketch.segmentSources, sketch.segments.size())
                || !validProfileSources(sketch.curveSources, sketch.curves.size()))
                return QStringLiteral("Identificatori del profilo dello schizzo non validi.");
            if (!finiteSketchNumbers(sketch)) return QStringLiteral("Lo schizzo contiene valori numerici non finiti.");
            for (const auto &curve : sketch.curves) {
                const auto error = ellipseError(curve);
                if (!error.isEmpty()) return error;
            }
            for (const auto &constraint : sketch.geometricConstraints) if (constraint.pierce)
                for (const auto &curve : constraint.pierce->curves) {
                    const auto error = ellipseError(curve);
                    if (!error.isEmpty()) return error;
                }
        }
        if (version < 67 && state.calculationAccuracy != Kernel::kLinearResolution)
            return QStringLiteral("La precisione personalizzata richiede il formato 67.");
        if (state.version.documentId.isNull() || (!state.version.checkinId.isNull() && state.version.checkinId == state.baseCheckinId))
            return QStringLiteral("Identita' del documento non valida.");
        if (version < 69)
            for (const auto &sketch : state.sketches)
                for (const auto &link : sketch.linkedReferences)
                    if (link && isSketchApparentReference(link->source))
                        return QStringLiteral("I contorni apparenti associativi richiedono il formato 69.");
        for (const auto &body : state.extrusions) {
            for (const auto &section : body.loftSections) {
                if (!section.isSketchChain() && section.sketchChain.isEmpty()) continue;
                if (version < 112 || !section.isSketchChain() || section.sketchChain.size() < 2
                    || std::any_of(section.sketchChain.cbegin(), section.sketchChain.cend(), [](const ConstraintRef &member) {
                        return (member.kind != 0 && member.kind != 1) || member.element < -1 || member.point != -1;
                    })) return QStringLiteral("Catena della sezione Loft non valida o incompatibile con il formato.");
            }
            if (body.feature == BodyFeature::ExtractedCurve) {
                const auto &extraction = body.curveExtraction;
                if (version < 84 && !extraction.additionalTools.isEmpty())
                    return QStringLiteral("Il taglio con più linee richiede il formato 84.");
                if (!std::isfinite(extraction.retainedHint) || extraction.retainedHint < 0 || extraction.retainedHint > 1)
                    return QStringLiteral("Posizione del tratto da conservare non valida.");
            }
            const auto &spatial = body.spatialSketch;
            if (spatial.nextId < 1)
                return QStringLiteral("Prossimo identificatore dello schizzo 3D non valido.");
            QSet<int> spatialIds;
            for (const auto &entity : spatial.entities) {
                if (entity.id <= 0 || entity.id >= spatial.nextId || spatialIds.contains(entity.id))
                    return QStringLiteral("Identificatori delle entità dello schizzo 3D non validi.");
                spatialIds.insert(entity.id);
                for (const auto &point : entity.points)
                    if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z))
                        return QStringLiteral("Lo schizzo 3D contiene coordinate non finite.");
                if (!entity.bridge) continue;
                if (version < 79) return QStringLiteral("La spline ponte richiede il formato 79.");
                if (!entity.points.isEmpty() || entity.closed ||
                    !std::all_of(entity.bridge->begin(), entity.bridge->end(), validSpatialBridgeEnd))
                    return QStringLiteral("Definizione della spline ponte non valida.");
            }
            if (version < 66 && (body.loftStartContinuity==4 || body.loftEndContinuity==4))
                return QStringLiteral("La tangenza della loft a un piano richiede il formato 66.");
            if (version < 65 && body.loftMergeTangentFaces)
                return QStringLiteral("L’unione delle facce della loft richiede il formato 65.");
            if (version < 64 && !body.loftCorrespondences.isEmpty())
                return QStringLiteral("Le corrispondenze della loft richiedono il formato 64.");
            const int sections = body.loftSections.isEmpty() ? body.loftSketches.size() : body.loftSections.size();
            if (!body.loftCorrespondences.isEmpty() && body.loftCorrespondences.size() != sections)
                return QStringLiteral("Numero di corrispondenze della loft non valido.");
            for (const auto &row : body.loftCorrespondences) {
                if (row.positions.isEmpty() || row.positions.size() > 64 || row.positions.size() != body.loftCorrespondences.front().positions.size())
                    return QStringLiteral("Collegamenti della loft incompleti.");
                for (double value : row.positions)
                    if (!std::isfinite(value) || value < 0 || value > 1) return QStringLiteral("Posizione del collegamento non valida.");
            }

            if (body.feature == BodyFeature::VolumetricStructure) {
                if (version < 72) return QStringLiteral("La struttura volumetrica richiede il formato 72.");
                if (version < 81 && body.volumeStructure.mode == VolumeStructureMode::RevolvedCellular)
                    return QStringLiteral("Le celle a più livelli richiedono il formato 81.");
                if (version < 82 && body.volumeStructure.mode == VolumeStructureMode::RevolvedCellular
                    && body.volumeStructure.seamDiameter > 0.)
                    return QStringLiteral("Le costole delle celle richiedono il formato 82.");
                if (version < 80 && body.volumeStructure.mode == VolumeStructureMode::PerforatedCells)
                    return QStringLiteral("Le celle curve perforate richiedono il formato 80.");
                if (version < 76 && body.volumeStructure.mode == VolumeStructureMode::TrimmedSplineGyroid)
                    return QStringLiteral("La TPMS con rifilo spline richiede il formato 76.");
                if (version < 75 && body.volumeStructure.mode == VolumeStructureMode::SplineGyroid)
                    return QStringLiteral("La TPMS con parete spline richiede il formato 75.");
                if (version < 74 && body.volumeStructure.mode == VolumeStructureMode::CurvedGyroid)
                    return QStringLiteral("La TPMS a parete curva richiede il formato 74.");
                if (version < 73 && isGyroidMode(body.volumeStructure.mode))
                    return QStringLiteral("Il giroide a parete richiede il formato 73.");
                if (body.operation >= 0 || body.firstBody < 0 || !validVolumetricStructureParameters(body.volumeStructure))
                    return QStringLiteral("Parametri della struttura volumetrica non validi.");
            }
            if (body.move.mate.kind==MateKind::Fixed || body.move.mate.kind==MateKind::Coincident) {
                const bool fixed=body.move.mate.kind==MateKind::Fixed;
                if (version<99 || body.feature!=BodyFeature::Transform || body.firstBody<0 ||
                    body.move.copy || body.move.mate.refs.size()!=(fixed ? 0 : 2) ||
                    (fixed ? body.move.mate.offset!=0 : (body.move.mate.refs[0].kind!=5 || body.move.mate.refs[1].kind!=5)))
                    return QStringLiteral("Vincolo di posizionamento non valido o formato precedente al 99.");
            }
            if (body.move.mate.kind == MateKind::ClosedChain) {
                const auto &chain = body.move.mate;
                if (version < 97 || chain.chainPlane < 0 || chain.chainPlane > 2 || chain.refs.size() < 8
                    || chain.refs.size() > 26 || chain.refs.size() != 6 + 2*chain.chainAngles.size()
                    || !std::all_of(chain.chainAngles.begin(),chain.chainAngles.end(),[](double a){ return std::isfinite(a); }))
                    return QStringLiteral("Catena chiusa non valida o formato precedente al 97.");
            }
            if (body.feature == BodyFeature::Thread) {
                if (!validThreadPilot(body.thread,version)) return QStringLiteral("Parametri del preforo non validi.");
                if (!body.thread.centers.isEmpty() && version < 104)
                    return QStringLiteral("I centri della filettatura richiedono il formato 104.");
                if (!body.thread.legacySweep && version < 103)
                    return QStringLiteral("La nuova filettatura richiede il formato 103.");
            }
            if (body.feature == BodyFeature::Draft && body.draftConstantRadius && version < 110)
                return QStringLiteral("Lo sformo a raggio costante richiede il formato 110.");
            if (body.move.mate.kind != MateKind::None && version < 96)
                return QStringLiteral("I vincoli di assieme richiedono il formato 96.");
            if (body.trimKeepAll) {
                if (version < 93) return QStringLiteral("La divisione di superficie richiede il formato 93.");
                if (!validSheetDivision(body)) return QStringLiteral("Riferimenti della divisione di superficie non validi.");
            }
            if (body.trimRemove && (version < 108 || !validTrimRemoval(body)))
                return QStringLiteral("Parti da eliminare non valide o formato precedente al 108.");
            if (body.trimSharedTool && body.trimBoth && version < 109)
                return QStringLiteral("Il rifilo dello strumento comune richiede il formato 109.");
            if (body.trimSharedTool && (version < 107 || !validSharedTrim(body)))
                return QStringLiteral("Taglio con strumento comune non valido o formato precedente al 107.");
            if (!body.trimRegions.isEmpty()) {
                if (version < 71) return QStringLiteral("Il rifilo multiplo richiede il formato 71.");
                if (body.feature != BodyFeature::SheetTrim || body.trimRegions.size() != (body.trimSharedTool && !body.trimBoth ? 1 : 2) + body.booleanTools.size())
                    return QStringLiteral("Le regioni del rifilo non corrispondono ai corpi selezionati.");
                for (const auto &group : body.trimRegions) for (const auto &p : group)
                    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                        return QStringLiteral("Punto di rifilo non valido.");
            }
            if (version < 63 && !body.pattern.variations.isEmpty())
                return QStringLiteral("Le variazioni richiedono il formato 63.");
            if (body.pattern.variations.size() > 256) return QStringLiteral("Troppe variazioni parametriche.");
            for (const auto &v : body.pattern.variations)
                if (!v.ownerId || v.parameter.isEmpty() || v.parameter.size()>256 || !std::isfinite(v.increment)
                    || (v.sketch ? !v.parameterId : v.parameterId != 0))
                    return QStringLiteral("Variazione parametrica non valida.");
            if (body.chamferSpec.tangentRunout) {
                const int required = body.blendChamfer ? 77 : 78;
                if (version < required)
                    return QStringLiteral("La chiusura tangente richiede il formato %1.").arg(required);
                if (body.feature != BodyFeature::Blend || body.chamferSpec.fillet.propagate
                    || (!body.blendChamfer && body.chamferSpec.fillet.mode != 0))
                    return QStringLiteral("L'opzione di chiusura tangente non è valida.");
            }
            const auto &f=body.chamferSpec.fillet;
            if (body.blendChamfer && (f.mode != 0 || f.saddleRunout)
                && (version < 113 || body.chamferSpec.mode != 0 || body.chamferSpec.tangentRunout))
                return QStringLiteral("Lo smusso avanzato richiede il formato 113 e distanze uguali senza chiusura tangente.");
            if (f.saddleRunout && (version<100 || body.feature!=BodyFeature::Blend
                || body.chamferSpec.tangentRunout || (f.mode!=0 && f.mode!=2)))
                return QStringLiteral("Chiusura a zero dei vertici misti non valida o formato precedente al 100.");
            if (body.blendChamfer && f.mode == 1 && (!std::isfinite(body.chamferSpec.second) || body.chamferSpec.second <= 0.))
                return QStringLiteral("Distanza centrale dello smusso conico non valida.");
            if(f.mode<0||f.mode>3||f.conicType<0||f.conicType>2||f.conicControl<0||f.conicControl>1
                ||!std::isfinite(f.rho)||f.rho<=0||f.rho>=1||!std::isfinite(f.conicRadius)||f.conicRadius<=0
                ||f.radii.size()>64||(f.mode==2&&f.paths.isEmpty()&&f.radii.size()<2))
                return QStringLiteral("Parametri del raccordo non validi: impossibile salvare il documento.");
            if(!validFilletRadii(f.radii))return QStringLiteral("Raggi variabili non validi: impossibile salvare il documento.");
            if(f.paths.size()>512)return QStringLiteral("Troppi percorsi di raggio variabile.");
            QSet<int> used;
            for(const auto &path:f.paths) {
                if(path.edges.isEmpty()||path.edges.size()>4096||path.radii.size()<2||path.radii.size()>64)return QStringLiteral("Tabella del raggio variabile non valida.");
                for(int edge:path.edges){if(edge<0||edge>=body.blendEdges.size()||used.contains(edge))return QStringLiteral("Associazione bordo/percorso non valida.");used.insert(edge);}
                if(!validFilletRadii(path.radii))return QStringLiteral("Raggio del percorso non valido.");
            }
            if(f.mode==2&&!f.paths.isEmpty()&&used.size()!=body.blendEdges.size())return QStringLiteral("Manca una tabella del raggio variabile.");
        }
        DocumentState normalized = state;
        normalizeModelHistory(normalized);
        if (migrateLegacyAliases) migrateLegacySheetReferences(normalized);
        upgradeTopologyReferences(normalized.extrusions, migrateLegacyAliases);
        const auto surfaceExtras=surfaceToolsExtras(normalized.extrusions);
        auto checkedSurfaces=normalized.extrusions;
        const auto surfaceError=applySurfaceToolsExtras(surfaceExtras,checkedSurfaces);
        if(!surfaceError.isEmpty())return surfaceError;
        QByteArray payload;
        {
            QBuffer buffer(&payload);
            buffer.open(QIODevice::WriteOnly);
            QDataStream out(&buffer);
            out.setVersion(QDataStream::Qt_6_0);
            out.setFloatingPointPrecision(QDataStream::DoublePrecision);
            out << quint32(normalized.sketches.size());
            for (const SketchObject &sketch : normalized.sketches) write(out, sketch, version);
            out << quint32(normalized.extrusions.size());
            for (const ExtrusionObject &body : normalized.extrusions) write(out, body, version);
            for (const double *axis : {normalized.orientation.right, normalized.orientation.up, normalized.orientation.toward})
                for (int k = 0; k < 3; ++k) out << axis[k];
            out << quint32(normalized.modelBodies.size());
            for (const ModelBody &body : normalized.modelBodies) {
                out << body.id << body.name << body.visible << body.tipFeatureId << body.meshColor;
                if (version >= 85) {
                    const auto &m = body.renderMaterial;
                    if (!m.valid()) return QStringLiteral("Materiale di rendering non valido.");
                    out << m.color << m.metallic << m.roughness << m.opacity << quint8(m.preset);
                    if (version >= 94) out << m.ior;
                }
            }
            out << qint32(normalized.lengthUnit);
            out << normalized.version.documentId << normalized.version.checkinId << normalized.baseCheckinId;
            if (version >= 67) out << normalized.calculationAccuracy;
            if(!surfaceExtras.isEmpty())out << quint32(0x53524631) << surfaceExtras;
            const auto &assets = normalized.renderAssets;
            if (version >= 86 && !assets.valid()) return QStringLiteral("Risorse di rendering non valide.");
            if (version >= 86 && !assets.sameAppearance(RenderSceneAssets{})) {
                out << quint32(0x524E4431) << assets.backgroundName << assets.background
                    << assets.environmentName << (assets.environmentLink.isEmpty() ? assets.environment : QByteArray{})
                    << assets.reflections << assets.floor << assets.floorMaterial.color;
                if (version >= 89) out << assets.environmentIntensity;
                if (version >= 101 && !assets.environmentLink.isEmpty())
                    out << quint32(0x524E4435) << assets.environmentLink;
            }
            if (version >= 87 && (assets.hasFloorPose()
                || std::any_of(normalized.modelBodies.begin(), normalized.modelBodies.end(), [](const auto &body) {
                    return !(body.renderMaterial.texture == RenderTexture{});
                }))) {
                out << quint32(0x524E4432) << assets.floorOffset << assets.floorRotation
                    << quint32(normalized.modelBodies.size());
                for (const auto &body : normalized.modelBodies) {
                    const auto &texture = body.renderMaterial.texture;
                    out << texture.name << texture.image << texture.repeat;
                    if (version >= 88) out << texture.displacement;
                }
            }
            if (version >= 90 && assets.lights) {
                out << quint32(0x524E4433) << quint32(assets.lights->size());
                for (const auto &light : *assets.lights) {
                    out << light.name << light.position << light.orientation << light.color
                        << light.intensity << light.enabled << light.size;
                }
            }
            if (version >= 98) {
                const auto &m = assets.floorMaterial;
                auto legacy = RenderSceneAssets{}.floorMaterial;
                legacy.color = m.color; // RND1 conserva il colore anche nei documenti precedenti.
                if (!(m == legacy) || !assets.floorShadowsOnPhoto)
                    out << quint32(0x524E4434) << m.metallic << m.roughness << m.opacity << quint8(m.preset) << m.ior
                        << m.texture.name << m.texture.image << m.texture.repeat << m.texture.displacement
                        << assets.floorShadowsOnPhoto;
            }
        }
        QByteArray prepared;
        QDataStream out(&prepared, QIODevice::WriteOnly);
        out.writeRawData(state.assemblyDocument && version >= 97 ? "FASM" : kMagic, 4);
        const quint8 compression = version >= 56 ? kZstd : kZlib;
        out << version << compression;
        const QByteArray compressed = DocumentReadDetail::compress(payload, compression, compressionLevel);
        out << quint32(compressed.size());
        out.writeRawData(compressed.constData(), int(compressed.size()));
        if (bodies && state.pendingSketchChanges.isEmpty()) {
            const QByteArray cache = bodyCache(payload, normalized, compression);
            out.writeRawData(cache.constData(), int(cache.size()));
        }
        if (out.status() != QDataStream::Ok) return QStringLiteral("Codifica del documento fallita.");
        bytes = std::move(prepared);
        return {};
    } catch (const std::exception &error) { return QString::fromUtf8(error.what()); }
}
}

QString encodeDocument(const DocumentState &state, QByteArray &bytes, bool bodies, int compressionLevel) {
    return encodeDocumentVersion(state, bytes, bodies, compressionLevel, kVersion, true);
}

QString encodeDocumentDefinitionForDrawing(const DocumentState &state, QByteArray &bytes) {
    DocumentState drawing = state;
    if (hasProfileSourceHistory(state)) {
        const auto normalize = [](SketchProfileSources &sources, qsizetype size) {
            if (!sources.splits.isEmpty()) return;
            bool usesIndices = true;
            quint64 next = 0;
            for (qsizetype i = 0; i < size; ++i) {
                const quint64 id = sources.id(i);
                usesIndices = usesIndices && id == quint64(i);
                next = std::max(next, id + 1);
            }
            if (usesIndices) sources = {};
            else {
                sources.materialize(size);
                sources.next = next;
            }
        };
        for (auto &sketch : drawing.sketches) {
            normalize(sketch.segmentSources, sketch.segments.size());
            normalize(sketch.curveSources, sketch.curves.size());
        }
    }
    quint16 version = hasProfileSourceHistory(drawing) ? 83 : 76;
    for (const auto &sketch : drawing.sketches) {
        if (!sketch.supportGroups.isEmpty() || !sketch.segmentSources.splits.isEmpty() || !sketch.curveSources.splits.isEmpty())
            version = std::max<quint16>(version, 111);
        if (!sketch.divisions.isEmpty()) version = std::max<quint16>(version, 106);
        for (const auto &constraint : sketch.geometricConstraints) {
            if (minimumCircularDimension(constraint.type)) version = std::max<quint16>(version, 92);
            if (maximumCircularDimension(constraint.type)) version = std::max<quint16>(version, 91);
        }
    }
    for (const auto &body : drawing.extrusions) {
        for (const auto &section : body.loftSections)
            if (section.isSketchChain()) version = std::max<quint16>(version, 112);
        if (body.feature == BodyFeature::Thread && body.thread.drillDirection.kind >= 0)
            version = std::max<quint16>(version, 114);
        if (body.feature == BodyFeature::Thread && !body.thread.legacySweep)
            version = std::max<quint16>(version, wholeThreadSketch(body.thread) ? 105 : body.thread.centers.isEmpty() ? 103 : 104);
        if (body.move.mate.kind>=MateKind::Coincident) version=std::max<quint16>(version,99);
        if (body.move.mate.kind == MateKind::ClosedChain) version = std::max<quint16>(version, 97);
        if (body.move.mate.kind != MateKind::None) version = std::max<quint16>(version, 96);
        if (body.feature == BodyFeature::Draft && body.draftConstantRadius) version = std::max<quint16>(version, 110);
        if (body.trimRemove) version = std::max<quint16>(version, 108);
        if (body.trimSharedTool) version = std::max<quint16>(version, body.trimBoth ? 109 : 107);
        if (body.trimKeepAll) version = std::max<quint16>(version, 93);
        if (std::any_of(body.spatialSketch.entities.begin(), body.spatialSketch.entities.end(),
                        [](const SpatialCurve3D &entity) { return entity.bridge.has_value(); }))
            version = std::max<quint16>(version, 79);
        if (body.feature == BodyFeature::ExtractedCurve && !body.curveExtraction.additionalTools.isEmpty())
            version = std::max<quint16>(version, 84);
        if (body.blendChamfer && (body.chamferSpec.fillet.mode != 0 || body.chamferSpec.fillet.saddleRunout))
            version = std::max<quint16>(version, 113);
        if (body.chamferSpec.fillet.saddleRunout) version = std::max<quint16>(version,100);
        if (body.chamferSpec.tangentRunout)
            version = std::max<quint16>(version, body.blendChamfer ? 77 : 78);
    }
    return encodeDocumentVersion(drawing, bytes, false, 9, version);
}

QString encodeDocumentDefinition70ForHash(const DocumentState &state, QByteArray &bytes) {
    return encodeDocumentVersion(state, bytes, false, 9, 70);
}

QString encodeDocumentDefinition69ForHash(const DocumentState &state, QByteArray &bytes) {
    return encodeDocumentVersion(state, bytes, false, 9, 69);
}

QString encodeDocumentDefinition66ForHash(const DocumentState &state, QByteArray &bytes) {
    return encodeDocumentVersion(state, bytes, false, 9, 66);
}

QString encodeDocumentDefinition65ForHash(const DocumentState &state, QByteArray &bytes) {
    return encodeDocumentVersion(state, bytes, false, 9, 65);
}

QString encodeDocumentDefinition64ForHash(const DocumentState &state, QByteArray &bytes) {
    return encodeDocumentVersion(state, bytes, false, 9, 64);
}

QString encodeDocumentDefinition63ForHash(const DocumentState &state, QByteArray &bytes) {
    return encodeDocumentVersion(state, bytes, false, 9, 63);
}

QString encodeDocumentDefinition62ForHash(const DocumentState &state, QByteArray &bytes) {
    return encodeDocumentVersion(state, bytes, false, 9, 62);
}

QString encodeDocumentDefinition61ForHash(const DocumentState &state, QByteArray &bytes) {
    for (const auto &body : state.extrusions)
        if (!body.loftGuideCrossConditions.isEmpty())
            return QStringLiteral("Le condizioni trasversali delle guide non sono rappresentabili nel formato 61.");
    return encodeDocumentVersion(state, bytes, false, 9, 61);
}

QString encodeDocumentDefinition60ForHash(const DocumentState &state, QByteArray &bytes) {
    for (const auto &body : state.extrusions)
        if (body.loftStartReverse || body.loftEndReverse || !body.loftGuideCrossConditions.isEmpty())
            return QStringLiteral("Il verso del loft non e' rappresentabile nel formato 60.");
    return encodeDocumentVersion(state, bytes, false, 9, 60);
}

QString encodeDocumentDefinition53ForHash(const DocumentState &state, QByteArray &bytes) {
    for (const auto &body : state.extrusions)
        if (body.loftStartReverse || body.loftEndReverse || !body.loftGuideCrossConditions.isEmpty())
            return QStringLiteral("Il verso del loft non e' rappresentabile nel formato 53.");
    for (const auto &body : state.extrusions)
        if (body.blendChamfer && !body.chamferSpec.fillet.propagate)
            return QStringLiteral("La propagazione dello smusso non e' rappresentabile nel formato 53.");
        else if (body.chamferSpec.fillet.mode != 0 || !body.chamferSpec.fillet.propagate)
            return QStringLiteral("I nuovi raccordi non sono rappresentabili nel formato 53.");
        else if (body.patternComponent >= 0 || !body.pattern.excluded.isEmpty())
            return QStringLiteral("La ripetizione non e' rappresentabile nel formato 53.");
    for (const auto &sketch : state.sketches) {
        if (!sketch.linkedReferences.isEmpty())
            return QStringLiteral("I riferimenti associativi dello schizzo non sono rappresentabili nel formato 53.");
        if (sketch.support && !sketch.support->point.name.isEmpty())
            return QStringLiteral("L'appoggio nominato dello schizzo non e' rappresentabile nel formato 53.");
        for (const auto &constraint : sketch.geometricConstraints)
            if (constraint.pierce && !constraint.pierce->surface.point.name.isEmpty())
                return QStringLiteral("Il riferimento Pierce nominato non e' rappresentabile nel formato 53.");
    }
    return encodeDocumentVersion(state, bytes, false, 9, 53);
}

void forkDocumentIdentity(DocumentState &state) {
    state.version = {QUuid::createUuid(), {}};
    state.baseCheckinId = QUuid{};
}

QString saveDocumentFile(const QString &path, const DocumentState &state, bool bodies, const DocumentFileLock *lock) {
    if (!state.version.checkinId.isNull())
        return QStringLiteral("Documento archiviato: usare una copia di lavoro o Salva con nome.");
    std::unique_ptr<DocumentFileLock> temporary;
    if (!lock) {
        temporary = std::make_unique<DocumentFileLock>(path);
        const QString error = temporary->acquire();
        if (!error.isEmpty()) return error;
        lock = temporary.get();
    }
    if (!lock->owns(path)) return QStringLiteral("Salvataggio annullato: il documento non ha piu' un blocco esclusivo valido.");
    QByteArray bytes;
    DocumentState storage = state;
    if (QFileInfo(path).suffix().compare(kAssemblySuffix, Qt::CaseInsensitive) == 0) storage.assemblyDocument = true;
    const auto error = encodeDocument(storage, bytes, bodies);
    if (!error.isEmpty()) return error;
    QSaveFile file(lock->path());
    if (!file.open(QIODevice::WriteOnly)) return QStringLiteral("Impossibile scrivere %1: %2").arg(path, file.errorString());
    if (file.write(bytes) != bytes.size()) return QStringLiteral("Errore di scrittura su %1: %2").arg(path, file.errorString());
    if (!lock->owns(path)) {
        file.cancelWriting();
        return QStringLiteral("Salvataggio annullato: il blocco esclusivo del documento e' stato perso.");
    }
    WorkspacePaths workspace;
    const auto workspaceError = ensureDocumentWorkspace(lock->path(), workspace);
    if (!workspaceError.isEmpty()) return QStringLiteral("Salvataggio annullato: %1").arg(workspaceError);
    if (!lock->owns(path)) return QStringLiteral("Salvataggio annullato: blocco esclusivo perso durante la preparazione del workspace.");
    if (!file.commit()) return QStringLiteral("Errore di scrittura su %1: %2").arg(path, file.errorString());
    return {};
}

namespace {

QString parsePayload(const QByteArray &payload, quint16 version, int extras, DocumentState &loaded) {
    QBuffer buffer;
    buffer.setData(payload);
    buffer.open(QIODevice::ReadOnly);
    ReadStream in(&buffer);
    in.setVersion(QDataStream::Qt_6_0);
    in.setFloatingPointPrecision(QDataStream::DoublePrecision);
    quint32 count = 0;
    // Limiti inferiori dei record del formato 1, conservativi anche per tutti
    // i formati successivi: si verifica l'intera sequenza prima di allocare.
    if (!readCount(in, count, 37)) return QStringLiteral("Il file e' danneggiato.");
    if (!in.readRecords(loaded.sketches, count, [&](SketchObject &sketch) { return read(in, sketch, version); }))
        return QStringLiteral("Il file e' danneggiato (schizzi).");
    if (!readCount(in, count, 118)) return QStringLiteral("Il file e' danneggiato.");
    if (!in.readRecords(loaded.extrusions, count, [&](ExtrusionObject &body) { return read(in, body, version, extras); }))
        return QStringLiteral("Il file e' danneggiato (corpi).");
    if (version >= 4) {
        for (double *axis : {loaded.orientation.right, loaded.orientation.up, loaded.orientation.toward})
            for (int k = 0; k < 3; ++k) in >> axis[k];
        if (in.status() != QDataStream::Ok) return QStringLiteral("Il file e' danneggiato (orientamento degli assi).");
        loaded.orientationSet = true;
    }
    if (version >= 19) {
        if (!readCount(in, count, 21)) return QStringLiteral("Il file e' danneggiato (storyboard).");
        if (!in.readRecords(loaded.modelBodies, count, [&](ModelBody &body) {
            in >> body.id >> body.name >> body.visible >> body.tipFeatureId;
            if (version >= 22) in >> body.meshColor;
            if (version >= 85) {
                auto &m = body.renderMaterial;
                quint8 preset = 0;
                in >> m.color >> m.metallic >> m.roughness >> m.opacity >> preset;
                m.preset = RenderMaterial::Preset(preset);
                if (version >= 94) in >> m.ior;
                if (!m.valid()) return false;
            }
            return in.status() == QDataStream::Ok;
        })) return QStringLiteral("Il file e' danneggiato (storyboard).");
        if (in.status() != QDataStream::Ok) return QStringLiteral("Il file e' danneggiato (storyboard).");
    }
    if (version >= 26) {
        qint32 unit = 0;
        in >> unit;
        if (in.status() != QDataStream::Ok) return QStringLiteral("Il file e' danneggiato (unita' di misura).");
        if (unit < int(LengthUnit::Millimeter) || unit > int(LengthUnit::Foot))
            return QStringLiteral("Il file contiene un'unita' di misura non valida.");
        loaded.lengthUnit = LengthUnit(unit);
        loaded.lengthUnitSet = true;
    } else {
        // Tutti i formati precedenti mostravano e accettavano millimetri.
        loaded.lengthUnit = LengthUnit::Millimeter;
        loaded.lengthUnitSet = true;
    }
    if (version >= 50) {
        in >> loaded.version.documentId >> loaded.version.checkinId >> loaded.baseCheckinId;
        if (in.status() != QDataStream::Ok || loaded.version.documentId.isNull()
            || (!loaded.version.checkinId.isNull() && loaded.version.checkinId == loaded.baseCheckinId))
            return QStringLiteral("Il file e' danneggiato (identita' del documento).");
    }
    if (version >= 67) {
        in >> loaded.calculationAccuracy;
        if (in.status() != QDataStream::Ok || !Kernel::validCalculationAccuracy(loaded.calculationAccuracy))
            return QStringLiteral("Il file contiene una precisione di calcolo non valida.");
    }
    if (version >= 53) {
        QByteArray surfaceExtras;
        bool haveSurfaces = false, haveRender = false, haveRenderPose = false, haveLights = false;
        while (!buffer.atEnd()) {
            quint32 tag = 0;
            in >> tag;
            if (tag == 0x53524631 && !haveSurfaces && !haveRender && !haveRenderPose && !haveLights) {
                in >> surfaceExtras;
                haveSurfaces = true;
            } else if (tag == 0x524E4431 && version >= 86 && !haveRender && !haveRenderPose && !haveLights) {
                auto &assets = loaded.renderAssets;
                in >> assets.backgroundName >> assets.background >> assets.environmentName >> assets.environment
                   >> assets.reflections >> assets.floor >> assets.floorMaterial.color;
                if (version >= 89) in >> assets.environmentIntensity;
                if (!assets.valid()) return QStringLiteral("Risorse di rendering non valide.");
                haveRender = true;
            } else if (tag == 0x524E4435 && version >= 101 && haveRender && loaded.renderAssets.environmentLink.isEmpty()) {
                auto &assets = loaded.renderAssets;
                in >> assets.environmentLink;
                if (!assets.environment.isEmpty() || assets.environmentLink.isEmpty() || !assets.valid())
                    return QStringLiteral("Collegamento HDRI non valido.");
            } else if (tag == 0x524E4432 && version >= 87 && !haveRenderPose && !haveLights) {
                auto &assets = loaded.renderAssets;
                in >> assets.floorOffset >> assets.floorRotation;
                if (!assets.valid() || !readCount(in, count, 16) || count != quint32(loaded.modelBodies.size()))
                    return QStringLiteral("Posa del pavimento o elenco delle texture non valido.");
                for (auto &body : loaded.modelBodies) {
                    auto &texture = body.renderMaterial.texture;
                    in >> texture.name >> texture.image >> texture.repeat;
                    if (version >= 88) in >> texture.displacement;
                    if (in.status() != QDataStream::Ok || !texture.valid())
                        return QStringLiteral("Texture di un materiale non valida.");
                }
                haveRenderPose = true;
            } else if (tag == 0x524E4433 && version >= 90 && !haveLights) {
                auto &assets = loaded.renderAssets;
                if (!readCount(in, count, 35) || count > quint32(RenderSceneAssets::maxLights))
                    return QStringLiteral("Elenco delle luci di rendering non valido.");
                auto &lights = assets.lights.emplace();
                lights.reserve(count);
                for (quint32 i = 0; i < count; ++i) {
                    RenderSceneLight light;
                    in >> light.name >> light.position >> light.orientation >> light.color
                       >> light.intensity >> light.enabled >> light.size;
                    if (in.status() != QDataStream::Ok || !light.valid())
                        return QStringLiteral("Luce di rendering non valida.");
                    lights.append(std::move(light));
                }
                haveLights = true;
            } else if (tag == 0x524E4434 && version >= 98 && haveRender) {
                auto &assets = loaded.renderAssets;
                auto &m = assets.floorMaterial;
                quint8 preset = 0;
                in >> m.metallic >> m.roughness >> m.opacity >> preset >> m.ior
                   >> m.texture.name >> m.texture.image >> m.texture.repeat >> m.texture.displacement
                   >> assets.floorShadowsOnPhoto;
                m.preset = RenderMaterial::Preset(preset);
                if (!buffer.atEnd() || !assets.valid())
                    return QStringLiteral("Materiale del pavimento non valido.");
            } else {
                return QStringLiteral("Estensioni del documento danneggiate.");
            }
            if (in.status() != QDataStream::Ok) return QStringLiteral("Estensioni del documento danneggiate.");
        }
        const auto error = applySurfaceToolsExtras(surfaceExtras, loaded.extrusions);
        if (!error.isEmpty()) return error;
    }
    if (!buffer.atEnd()) return QStringLiteral("Il file e' danneggiato (dati in piu' alla fine).");
    {
        Kernel::PrecisionScope precision(loaded.calculationAccuracy);
        for (auto &sketch : loaded.sketches) {
            const QString error = refreshSketchDivisions(sketch);
            if (!error.isEmpty()) return error;
            for (const auto &curve : sketch.curves)
                if (!validStoredEllipse(curve, version, true)) return QStringLiteral("Il file contiene un'ellisse per estremi non valida.");
            for (const auto &constraint : sketch.geometricConstraints) if (constraint.pierce)
                for (const auto &curve : constraint.pierce->curves)
                    if (!validStoredEllipse(curve, version, true)) return QStringLiteral("Il file contiene un'ellisse per estremi non valida.");
        }
    }
    normalizeModelHistory(loaded);
    return {};
}

}

QString loadDocumentFile(const QString &path, DocumentState &state, bool previewCache) {
    return loadDocumentFile(path, state, DocumentReadLimits{}, previewCache);
}

QString loadDocumentFile(const QString &path, DocumentState &state, const DocumentReadLimits &limits, bool previewCache) {
    if (limits.fileBytes < 0 || limits.definitionBytes < 0 || limits.cacheBytes < 0)
        return QStringLiteral("Limiti di lettura del documento non validi.");
    try {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return QStringLiteral("Impossibile aprire %1: %2").arg(path, file.errorString());
        if (file.size() > limits.fileBytes) return QStringLiteral("Il file supera il limite di lettura (%1 byte).").arg(limits.fileBytes);
        QByteArray data;
        // Il file puo' crescere dopo size(): non usare readAll o un'unica grande
        // allocazione basata sul limite. Controllare anche i byte realmente letti.
        while (!file.atEnd()) {
            const auto chunk = file.read(65536);
            if (file.error() != QFileDevice::NoError) return QStringLiteral("Errore di lettura su %1: %2").arg(path, file.errorString());
            if (chunk.isEmpty()) return QStringLiteral("Lettura del documento interrotta.");
            if (chunk.size() > limits.fileBytes - data.size())
                return QStringLiteral("Il file supera il limite di lettura (%1 byte).").arg(limits.fileBytes);
            data.append(chunk);
            // La verifica preliminare della definizione non deve leggere anche
            // la cache, spesso la quasi totalità del file.
            if (!limits.cacheBytes && data.size() >= 11 && qFromBigEndian<quint16>(data.constData() + 4) >= 14) {
                const qint64 end = 11LL + qFromBigEndian<quint32>(data.constData() + 7);
                if (data.size() >= end) {
                    data.truncate(end);
                    break;
                }
            }
        }
        return decodeDocument(data, state, limits, previewCache);
    } catch (const std::bad_alloc &) {
        return QStringLiteral("Memoria insufficiente durante la lettura del file.");
    }
}

QString decodeDocument(const QByteArray &data, DocumentState &state, bool previewCache) {
    return decodeDocument(data, state, DocumentReadLimits{}, previewCache);
}

QString decodeDocument(const QByteArray &data, DocumentState &state, const DocumentReadLimits &limits, bool previewCache) {
    if (limits.fileBytes < 0 || limits.definitionBytes < 0 || limits.cacheBytes < 0)
        return QStringLiteral("Limiti di lettura del documento non validi.");
    if (data.size() > limits.fileBytes) return QStringLiteral("Il file supera il limite di lettura (%1 byte).").arg(limits.fileBytes);
    try {
        const bool assembly = data.startsWith("FASM");
        if (data.size() < 7 || (!assembly && !data.startsWith(QByteArray(kMagic, 4)))) return QStringLiteral("Dati non riconosciuti come documento ForgeCAD.");
        ReadStream header(data);
        header.skipRawData(4);
        quint16 version = 0;
        quint8 compression = 0;
        header >> version >> compression;
        if (assembly && version < 97) return QStringLiteral("Versione del file di assieme non valida.");
        if (version > kVersion) return QStringLiteral("Il file e' stato scritto da una versione piu' recente di ForgeCAD (formato %1).").arg(version);
        if (compression != kZlib && (compression != kZstd || version < 56)) return QStringLiteral("Compressione sconosciuta nel file.");
        // Viste locali sul buffer del chiamante: nessuna copia dei grandi
        // blocchi compressi. Non escono da decodeDocument e non vengono mutati.
        QByteArray compressed, cache;
        if (version >= 14) {
            quint32 size = 0;
            header >> size;
            if (header.status() != QDataStream::Ok || qsizetype(size) > data.size() - 11) return QStringLiteral("Il file e' danneggiato (lunghezza dei dati).");
            compressed = QByteArray::fromRawData(data.constData()+11,qsizetype(size));
            cache = QByteArray::fromRawData(data.constData()+11+qsizetype(size),data.size()-11-qsizetype(size));
        } else compressed = QByteArray::fromRawData(data.constData()+7,data.size()-7);
        QByteArray payload;
        if (!DocumentReadDetail::uncompress(compressed, limits.definitionBytes, payload, compression) || payload.isEmpty())
            return QStringLiteral("Dati compressi del documento non validi o definizione oltre il limite di lettura (%1 byte).").arg(limits.definitionBytes);
        // Formato 5: tre varianti (senza e con i campi della scala e dello smusso),
        // vale la prima che si legge tutta.
        QString error;
        DocumentState loaded;
        for (int extras : version == 5 ? std::vector<int>{2, 1, 0} : std::vector<int>{0}) {
            loaded = DocumentState();
            error = parsePayload(payload, version, extras, loaded);
            if (error.isEmpty()) break;
        }
        if (!error.isEmpty()) return error;
        loaded.assemblyDocument = assembly;
        if (!cache.isEmpty()) {
            applyBodyCache(cache, payload, loaded, previewCache, limits, compression);
            if (limits.migrateLegacySketchSupports && !previewCache && loaded.version.checkinId.isNull())
                upgradeCachedLegacySketchSupports(loaded);
        }
        state = std::move(loaded);
        return {};
    } catch (const std::bad_alloc &) {
        return QStringLiteral("Memoria insufficiente durante la lettura del documento.");
    } catch (const std::exception &error) {
        return QStringLiteral("Impossibile leggere il documento: %1").arg(QString::fromUtf8(error.what()));
    }
}

}

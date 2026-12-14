#pragma once
#include "cad_assembly.h"
#include "cad_linked_part.h"
#include <QDataStream>
#include <QIODevice>
#include <QMap>

namespace ForgeCad::Flexible {
// Le quote, i riferimenti e la geometria restano di proprietà del file sorgente.
struct Pose {
    quint64 model=0;
    MateKind kind=MateKind::None;
    Kernel::Transform3 freePose;
    std::array<double,3> slide{};
    std::array<double,4> spin{1,0,0,0};
    double driver=0;
    QVector<double> angles;

    void capture(const ExtrusionObject &body) {
        const auto &m=body.move.mate;
        model=body.modelBodyId;
        kind=m.kind;
        slide=m.slide;
        spin=m.spin;
        if (kind==MateKind::Slot) driver=m.offset;
        if (kind==MateKind::Screw || kind==MateKind::Cam) driver=m.angle;
        angles=m.chainAngles;
    }
    void apply(AssemblyMate &m) const {
        m.legacyDirect=false;
        m.slide=slide;
        m.spin=spin;
        if (kind==MateKind::Slot) m.offset=driver;
        if (kind==MateKind::Screw || kind==MateKind::Cam) m.angle=driver;
        if (kind==MateKind::ClosedChain) m.chainAngles=angles;
    }
};
struct Configuration {
    bool enabled=false;
    QMap<quint64,Pose> poses;
    // Chiave locale dell'importazione, anche quando due fratelli usano lo stesso file.
    struct Nested {
        QUuid document;
        QByteArray config;
    };
    QMap<quint64,Nested> nested;
    QByteArray encode() const {
        QByteArray data;
        QDataStream out(&data,QIODevice::WriteOnly);
        out << quint8(enabled) << quint32(poses.size());
        for (auto i=poses.cbegin(); i!=poses.cend(); ++i) {
            const auto &p=i.value();
            out << i.key() << p.model << quint8(p.kind);
            if (p.kind==MateKind::None) {
                for (int r=0;r<3;++r) {
                    for (int c=0;c<3;++c) out << p.freePose.matrix(r,c);
                    out << p.freePose.translationPart()[r];
                }
            } else {
                for (double v:p.slide) out << v;
                for (double v:p.spin) out << v;
                out << p.driver << quint32(p.angles.size());
                for (double v:p.angles) out << v;
            }
        }
        // Estensione facoltativa. Le pose a un livello conservano la codifica originale.
        if (!nested.isEmpty()) {
            out << quint32(nested.size());
            for (auto i=nested.cbegin();i!=nested.cend();++i) {
                out << i.key() << i->document << quint32(i->config.size());
                out.writeRawData(i->config.constData(),int(i->config.size()));
            }
        }
        return data;
    }
    static Configuration read(const QByteArray &data) {
        if (!data.startsWith("FBR4")) return {};
        return decode(LinkedPart::configuration(data));
    }
    static Configuration decode(const QByteArray &bytes) {
        Configuration result;
        QDataStream in(bytes);
        auto check=[](bool ok) {
            if (!ok) throw std::invalid_argument("Posa del sottoassieme non valida.");
        };
        auto number=[&]() {
            double v=0;
            in >> v;
            check(in.status()==QDataStream::Ok && std::isfinite(v));
            return v;
        };
        quint8 enabled;
        quint32 count;
        in >> enabled >> count;
        check(in.status()==QDataStream::Ok && enabled<=1 && count<=100000);
        result.enabled=enabled;
        for (quint32 i=0;i<count;++i) {
            quint64 id;
            Pose p;
            quint8 kind;
            in >> id >> p.model >> kind;
            check(in.status()==QDataStream::Ok && id && p.model && !result.poses.contains(id)
                  && kind<=quint8(MateKind::Coincident));
            p.kind=MateKind(kind);
            if (p.kind==MateKind::None) {
                double matrix[3][3];
                Kernel::Vec3 t;
                for (int r=0;r<3;++r) {
                    for (double &v:matrix[r]) v=number();
                    t[r]=number();
                }
                p.freePose=Kernel::Transform3::fromParts(matrix,t);
                double scale;
                const auto &m=p.freePose;
                check(m.isSimilarity(&scale) && std::abs(scale-1)<1e-9 &&
                      dot(cross(m.applyToVector({1,0,0}),m.applyToVector({0,1,0})),m.applyToVector({0,0,1}))>0);
            } else {
                for (double &v:p.slide) v=number();
                double length=0;
                for (double &v:p.spin) { v=number(); length+=v*v; }
                check(std::abs(length-1)<1e-7);
                p.driver=number();
                quint32 n;
                in >> n;
                check(in.status()==QDataStream::Ok && n<=10);
                while (n--) p.angles.append(number());
            }
            result.poses.insert(id,p);
        }
        if (!in.atEnd()) {
            quint32 children=0;
            in >> children;
            check(in.status()==QDataStream::Ok && children && children<=100000);
            for (quint32 i=0;i<children;++i) {
                quint64 id=0;
                quint32 n=0;
                Nested child;
                in >> id >> child.document >> n;
                check(in.status()==QDataStream::Ok && id && !child.document.isNull()
                      && !result.nested.contains(id) && n>=5 && n<=in.device()->bytesAvailable());
                child.config.resize(n);
                check(in.readRawData(child.config.data(),int(n))==int(n));
                result.nested.insert(id,std::move(child));
            }
        }
        check(in.atEnd());
        return result;
    }
};
}

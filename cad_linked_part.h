#pragma once
#include <QtEndian>
#include <QUuid>
#include <QByteArray>
#include <stdexcept>

namespace ForgeCad {
// FBR1: copia. FBR2: UUID e corpo. FBR3: anche origine delle entità,
// prima della B-rep autonoma. Il corpo 0 identifica l'intero sottoassieme.
struct LinkedPart {
    QUuid document;
    quint64 body = 0;
    static constexpr int headerSize = 4 + 16 + 8;
    static constexpr int recordSize = 1 + 4 + 16 + 16; // tipo, indice, componente, nome
    static bool linked(const QByteArray &data) {
        return data.startsWith("FBR2") || data.startsWith("FBR3") || data.startsWith("FBR4");
    }
    static qsizetype recordsEnd(const QByteArray &data) {
        if (data.startsWith("FBR1")) return 4;
        if (!linked(data) || data.size() <= headerSize) throw std::invalid_argument("Collegamento incompleto.");
        if (data.startsWith("FBR2")) return headerSize;
        if (data.size() <= headerSize+4) throw std::invalid_argument("Tabella dei riferimenti assente.");
        const auto size = qFromBigEndian<quint32>(data.constData()+headerSize);
        if (size%recordSize || size>=data.size()-headerSize-4)
            throw std::invalid_argument("Tabella dei riferimenti incompleta.");
        return headerSize+4+size;
    }
    // FBR4 aggiunge la posa locale alla tabella di FBR3.
    static qsizetype geometryOffset(const QByteArray &data) {
        const auto end=recordsEnd(data);
        if (!data.startsWith("FBR4")) return end;
        if (data.size()<=end+4) throw std::invalid_argument("Configurazione assente.");
        const auto n=qFromBigEndian<quint32>(data.constData()+end);
        if (!n || n>16777216 || n>=data.size()-end-4)
            throw std::invalid_argument("Configurazione incompleta.");
        return end+4+n;
    }
    static QByteArray configuration(const QByteArray &data) {
        if (!data.startsWith("FBR4")) return {};
        const auto start=recordsEnd(data)+4;
        return data.mid(start,geometryOffset(data)-start);
    }
    static QByteArray withConfiguration(const QByteArray &data,const QByteArray &config) {
        if ((!data.startsWith("FBR3") && !data.startsWith("FBR4")) || config.isEmpty() || config.size()>16777216)
            throw std::invalid_argument("Configurazione del sottoassieme non valida.");
        auto result=data.left(recordsEnd(data));
        result[3]='4';
        const auto n=qToBigEndian(quint32(config.size()));
        result.append(reinterpret_cast<const char *>(&n),sizeof(n));
        return result+config+data.mid(geometryOffset(data));
    }
    QByteArray header(const QByteArray &records) const {
        QByteArray result = QByteArrayLiteral("FBR3") + document.toRfc4122();
        const auto id = qToBigEndian(body);
        result.append(reinterpret_cast<const char *>(&id),sizeof(id));
        if (records.size()>0xffffffffLL) throw std::length_error("Troppi riferimenti.");
        const auto size = qToBigEndian(quint32(records.size()));
        result.append(reinterpret_cast<const char *>(&size),sizeof(size));
        return result + records;
    }
    static LinkedPart read(const QByteArray &data) {
        if (!linked(data) || data.size() <= headerSize) return {};
        return {QUuid::fromRfc4122(data.mid(4,16)),qFromBigEndian<quint64>(data.constData()+20)};
    }
};
}

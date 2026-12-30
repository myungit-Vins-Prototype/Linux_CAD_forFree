#pragma once

#include "cad_document_io.h"
#include "cad_model_history.h"
#include "forgeCad2026_viewport.h"
#include "fk_mass.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QSaveFile>
#include <QJsonDocument>
#include <cmath>
#include <stdexcept>

// Una sola distanza libera per prova. L'Undo ripristina anche la genealogia
// e i riferimenti associativi, prima della variante successiva.
inline QJsonArray auditDistanceVariants(CadViewport &view, const DocumentState &original) {
    using namespace ForgeCad;
    QJsonArray rows;
    for (int i = 0; i < original.extrusions.size(); ++i) {
        const auto &source = original.extrusions[i];
        if (source.feature != BodyFeature::Extrusion || source.operation >= 0 || source.extent != 0
            || source.suppressed || !std::isfinite(source.distance) || source.distance == 0.) continue;
        for (const int percent : {3, -3}) {
            auto variant = source;
            variant.distance *= 1. + percent / 100.;
            const auto reason = view.updateBody(i, variant);
            QJsonArray errors;
            if (reason.isEmpty()) {
                for (const auto &f : view.extrusions())
                    if (!f.suppressed && !f.error.isEmpty())
                        errors.append(QJsonObject{{"id",QString::number(f.featureId)},{"name",f.name},{"error",f.error}});
                view.undo();
                if (view.extrusions().size() != original.extrusions.size()
                    || view.extrusions().at(i).featureId != source.featureId || view.extrusions().at(i).distance != source.distance)
                    throw std::runtime_error("Undo della variante non riuscito");
            }
            rows.append(QJsonObject{{"id",QString::number(source.featureId)},{"index",i},{"name",source.name},
                {"percent",percent},{"distance",variant.distance},{"rejected",reason},{"errors",errors}});
        }
    }
    return rows;
}

// Una sola rigenerazione completa. Le superfici aperte non hanno volume.
// Mantiene tutte le lavorazioni, comprese quelle fallite e quelle soppresse.
inline void auditRebuild(const QString &path, const QString &report, bool measureMass = true, bool variants = false) {
    using namespace ForgeCad;
    if (!report.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive) || QFileInfo::exists(report))
        throw std::invalid_argument("indicare un nuovo file .json per la verifica");
    DocumentState state;
    const auto error=loadDocumentFile(path,state);
    if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
    normalizeModelHistory(state);
    CadViewport view;
    view.loadDocument(std::move(state));
    const int failures=view.rebuildAllFeatures();
    const auto rebuilt=view.currentDocument();
    QJsonArray rows;
    for (const auto &f : rebuilt.extrusions) {
        QJsonObject row{{"index",int(rows.size())},{"id",QString::number(f.featureId)},
            {"name",f.name},{"error",f.error},{"suppressed",f.suppressed},
            {"faces",QJsonValue()},{"volume",QJsonValue()}};
        if (f.buildNanoseconds >= 0) row["build_ms"] = f.buildNanoseconds / 1e6;
        if (f.forgeBody) {
            const auto &body=*f.forgeBody;
            row["faces"]=int(body.faces().size());
            row["sheet"]=body.isSheet();
            if (measureMass && !body.isSheet()) {
                try {
                    const double v=Kernel::massProperties(body,1e-8).volume;
                    if (!std::isfinite(v)) throw std::domain_error("volume non finito");
                    row["volume"]=v;
                } catch (const std::exception &e) {
                    row["mass_error"]=QString::fromUtf8(e.what());
                }
            }
        }
        rows.append(row);
    }
    QJsonObject result{{"measure_mass",measureMass},{"rebuild_errors",failures},{"features",rows}};
    if (variants) result["variants"] = auditDistanceVariants(view, rebuilt);
    const auto bytes=QJsonDocument(result).toJson();
    QSaveFile file(report);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit())
        throw std::runtime_error(file.errorString().toStdString());
}

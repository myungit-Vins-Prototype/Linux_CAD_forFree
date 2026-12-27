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

// Una sola rigenerazione completa. Le superfici aperte non hanno volume.
// Mantiene tutte le lavorazioni, comprese quelle fallite e quelle soppresse.
inline void auditRebuild(const QString &path, const QString &report) {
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
        if (f.forgeBody) {
            const auto &body=*f.forgeBody;
            row["faces"]=int(body.faces().size());
            row["sheet"]=body.isSheet();
            if (!body.isSheet()) {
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
    const QJsonObject result{{"rebuild_errors",failures},{"features",rows}};
    const auto bytes=QJsonDocument(result).toJson();
    QSaveFile file(report);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit())
        throw std::runtime_error(file.errorString().toStdString());
}

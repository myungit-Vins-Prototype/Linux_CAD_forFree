#pragma once

// Prove su copie in memoria. Ogni variazione riparte dal medesimo stato.
// "ricostruito" rigenera tutto dopo la modifica, "aperto" percorre updateBody.
// Il programma tools/audit_dimensions.py verifica le impronte e gli ID.
#include "cad_constraints.h"
#include "cad_document_io.h"
#include "cad_model_history.h"
#include "forgeCad2026_viewport.h"
#include <QApplication>
#include <QStringList>
#include <cmath>
#include <cstdio>
namespace DimensionAudit {
using namespace ForgeCad;

static QString clean(QString s) { return s.replace('\n', ' ').replace('\t', ' '); }

static double ExtrusionObject::*field(const QString &name) {
    if (name == "distance") return &ExtrusionObject::distance;
    if (name == "blendSize") return &ExtrusionObject::blendSize;
    if (name == "revolveAngle") return &ExtrusionObject::revolveAngle;
    return nullptr;
}

static int report(const char *mode, const QString &key, const DocumentState &d, const QString &rejected = {}) {
    int errors = 0;
    QString first;
    for (int i = 0; i < d.extrusions.size(); ++i) {
        const auto &x = d.extrusions[i];
        if (x.error.isEmpty()) continue;
        if (!errors++) first = QString("%1 %2 [ID %3]: %4").arg(i).arg(x.name).arg(x.featureId).arg(x.error.left(300));
    }
    std::printf("%s\t%s\t%d\t%s\t%s\n", mode, qPrintable(key), errors, qPrintable(clean(first)), qPrintable(clean(rejected)));
    std::fflush(stdout);
    return errors;
}

static void list(const DocumentState &d) {
    const auto row = [](const char *kind, int index, quint64 id, const QString &name, const char *type, const QString &key,
                        quint64 parameter, int constraintType, double value) {
        std::printf("%s\t%d\t%llu\t%s\t%s\t%s\t%llu\t%d\t%s\n", kind, index, static_cast<unsigned long long>(id), qPrintable(clean(name)), type,
                    qPrintable(key), static_cast<unsigned long long>(parameter), constraintType, qPrintable(QString::number(value, 'g', 17)));
    };
    for (int k = 0; k < d.extrusions.size(); ++k) {
        const auto &x = d.extrusions[k];
        if (x.suppressed) continue;
        const auto f = x.feature;
        if (f == BodyFeature::Extrusion && x.distance != 0) row("corpo", k, x.featureId, x.name, "distanza", "distance", 0, -1, x.distance);
        if (f == BodyFeature::Blend) row("corpo", k, x.featureId, x.name, "raggio", "blendSize", 0, -1, x.blendSize);
        if ((f == BodyFeature::Shell || f == BodyFeature::SurfaceOffset || f == BodyFeature::Thicken) && x.distance != 0)
            row("corpo", k, x.featureId, x.name, "spessore", "distance", 0, -1, x.distance);
        if (f == BodyFeature::Revolution && x.revolveAngle < 359) row("corpo", k, x.featureId, x.name, "angolo", "revolveAngle", 0, -1, x.revolveAngle);
    }
    for (int k = 0; k < d.sketches.size(); ++k)
        for (int j = 0; j < d.sketches[k].geometricConstraints.size(); ++j) {
            const auto &q = d.sketches[k].geometricConstraints[j];
            const auto t = q.type;
            if ((t != ConstraintType::Distance && t != ConstraintType::Radius && t != ConstraintType::Diameter
                 && t != ConstraintType::HorizontalDistance && t != ConstraintType::VerticalDistance) || std::fabs(q.value) < 1e-6) continue;
            row("schizzo", k, d.sketches[k].storyId, d.sketches[k].name, "quota", QString::number(j), q.parameterId, int(t), q.value);
        }
}

inline int run(const QStringList &args) {
    if (args.size() < 3) return 2;
    DocumentState opened;
    const auto error = loadDocumentFile(args[2], opened);
    if (!error.isEmpty()) { std::fprintf(stderr, "%s\n", qPrintable(error)); return 1; }
    normalizeModelHistory(opened);
    if (args[1] == "elenco") { list(opened); return 0; }
    if (args[1] != "prova" || args.size() < 7 || (args.size()-3)%4) return 2;
    DocumentState base;
    {
        CadViewport view;
        view.loadDocument(opened);
        view.rebuildAllFeatures();
        base = view.currentDocument();
        report("nominale", "-", base);
    }
    for (int a = 3; a + 3 < args.size(); a += 4) {
        const QString key = args[a] + " " + args[a + 1] + " " + args[a + 2] + " " + args[a + 3];
        bool valid = false;
        const int index = args[a + 1].toInt(&valid);
        const double factor = args[a + 3].toDouble();
        if (!valid || index < 0 || !std::isfinite(factor) || factor <= 0.) return 2;
        auto state = base;
        ExtrusionObject changed;
        if (args[a] == "corpo") {
            const auto member = field(args[a + 2]);
            if (!member || index < 0 || index >= state.extrusions.size()) return 2;
            state.extrusions[index].*member *= factor;
            changed = state.extrusions[index];
        } else {
            if (args[a] != "schizzo" || index >= state.sketches.size()) return 2;
            auto &sketch = state.sketches[index];
            const int constraint = args[a + 2].toInt(&valid);
            if (!valid || constraint < 0 || constraint >= sketch.geometricConstraints.size()) return 2;
            sketch.geometricConstraints[constraint].value *= factor;
            const auto solved = solveSketch(sketch);
            if (!solved.ok) { std::printf("schizzo_non_risolto\t%s\t-1\t%s\t\n", qPrintable(key), qPrintable(clean(solved.error))); continue; }
        }
        {
            CadViewport view;
            view.loadDocument(std::move(state));
            view.rebuildAllFeatures();
            report("ricostruito", key, view.currentDocument());
        }
        if (args[a] == "corpo") {
            CadViewport view;
            view.loadDocument(opened);
            auto body = view.currentDocument().extrusions[index];
            const auto member = field(args[a + 2]);
            body.*member = changed.*member;
            const auto rejected = view.updateBody(index, body);
            report("aperto", key, view.currentDocument(), rejected);
        }
    }
    return 0;
}
} // namespace DimensionAudit

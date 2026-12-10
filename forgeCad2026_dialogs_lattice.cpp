#include "forgeCad2026_dialogs.h"
#include "forgeCad2026_viewport.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMainWindow>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>

#include "cad_expression.h"
#include "cad_forge.h"
#include "cad_lattice_preview.h"
#include "fk_cancel.h"
#include "fk_classify.h"
#include "fk_precision.h"

namespace {
namespace Kernel = ForgeCad::Kernel;
using ForgeCad::Gui::LatticePreviewMeshes;

struct TrialInput {
    ForgeCad::ForgeBody source;
    ExtrusionObject definition;
    ForgeCad::PreparedVolumeStructure prepared;
    std::shared_ptr<const Kernel::CurvedGyroidEnvelope> envelope;
    int quality = 0;
    double accuracy = 1e-7;
    bool automaticCellular = false;
};

struct LatticeTrial {
    Kernel::CancellationToken cancellation = std::make_shared<std::atomic<bool>>(false);
    LatticePreviewMeshes meshes;
    ForgeCad::ForgeBody body;
    BodyDisplay display;
    QString status;
    std::optional<double> adjustedPitch;
    std::shared_ptr<const Kernel::CurvedGyroidEnvelope> envelope;
};

struct LivePreview {
    Kernel::CancellationToken cancellation = std::make_shared<std::atomic<bool>>(false);
    BodyDisplay source;
    LatticePreviewMeshes meshes;
    std::shared_ptr<LatticeTrial> native;
};

// Euler–Bernoulli, mensola a sezione costante con carico in punta.
double cantileverShape(double u) {
    return .5 * u * u * (3. - u);
}

struct BendingTips {
    double solid = 0.;
    double reticle = 0.;
};

class BendingPlot final : public QWidget {
public:
    explicit BendingPlot(QWidget *parent) : QWidget(parent) {
        setObjectName(QStringLiteral("cellularBendingPlot"));
        setAccessibleName(QStringLiteral("Confronto della flessione nominale"));
        setToolTip(QStringLiteral("Mensola con carico trasversale in punta. Stessi materiale, carico, "
                                  "lunghezza e vincoli. Il modello elastico lineare usa la sezione "
                                  "mediana costante e presuppone piccoli spostamenti."));
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    QSize sizeHint() const override {
        return {260, 78 + 5 * fontMetrics().height()};
    }

    void setDeflections(BendingTips reference, double fraction) {
        reference_ = reference;
        loadFraction_ = fraction;
        setAccessibleDescription(QStringLiteral("Freccia in punta. Pieno %1, con reticolo %2.")
            .arg(displacement(reference_.solid * loadFraction_), displacement(reference_.reticle * loadFraction_)));
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto text = palette().color(QPalette::WindowText);
        const auto reticle = palette().color(QPalette::Highlight);
        QColor grid = text;
        grid.setAlpha(75);
        const QFontMetrics metrics(font());
        const int row = metrics.height();
        const double maxDeflection = reference_.reticle > 0. ? reference_.reticle : 1.;
        const auto tick = [&](double value) { return locale().toString(value, 'g', 3); };
        const int left = 10 + std::max(metrics.horizontalAdvance(tick(maxDeflection)),
                                       metrics.horizontalAdvance(tick(.5 * maxDeflection)));
        const int right = 3 + metrics.horizontalAdvance(QStringLiteral("100%")) / 2;
        const QRectF plot(QPointF(left, row + 5), QPointF(width() - right, height() - 4 * row - 5));
        if (plot.width() < 30 || plot.height() < 10) return;

        painter.setPen(text);
        painter.drawText(QRectF(0, 0, width(), row), Qt::AlignLeft, QStringLiteral("Freccia stimata (mm)"));
        for (double fraction : {0., .5, 1.}) {
            const double y = plot.bottom() - fraction * plot.height();
            painter.setPen(grid);
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            painter.setPen(text);
            painter.drawText(QRectF(0, y - row / 2., left - 5, row),
                             Qt::AlignRight | Qt::AlignVCenter, tick(fraction * maxDeflection));
        }
        painter.setPen(grid);
        painter.drawLine(plot.topLeft(), plot.bottomLeft());
        for (int percent : {0, 50, 100}) {
            const double x = plot.left() + plot.width() * percent / 100.;
            painter.setPen(grid);
            painter.drawLine(QPointF(x, plot.bottom()), QPointF(x, plot.bottom() + 4));
            const QString label = locale().toString(percent) + QStringLiteral("%");
            const double labelWidth = metrics.horizontalAdvance(label);
            painter.setPen(text);
            painter.drawText(QRectF(x - labelWidth / 2., plot.bottom() + 5, labelWidth, row),
                             Qt::AlignCenter, label);
        }
        painter.drawText(QRectF(plot.left(), plot.bottom() + row + 5, plot.width(), row),
                         Qt::AlignCenter, QStringLiteral("Posizione lungo l’asse"));

        const auto drawCurve = [&](double tip, const QColor &color, Qt::PenStyle style,
                                   int legendRow, const QString &label) {
            // u è la distanza dall'incastro divisa per la lunghezza.
            const double activeTip = tip * loadFraction_;
            QPainterPath curve(plot.bottomLeft());
            for (int i = 1; i <= 48; ++i) {
                const double u = i / 48.;
                const double deflection = cantileverShape(u) * (activeTip / maxDeflection);
                curve.lineTo(plot.left() + u * plot.width(), plot.bottom() - deflection * plot.height());
            }
            painter.setPen(QPen(color, 2., style));
            painter.drawPath(curve);
            const double y = plot.bottom() + legendRow * row + 5;
            painter.drawLine(QPointF(1, y + row / 2.), QPointF(24, y + row / 2.));
            painter.setPen(text);
            painter.drawText(QRectF(31, y, width() - 31, row), Qt::AlignVCenter,
                             label + QStringLiteral("  ") + displacement(activeTip));
        };
        drawCurve(reference_.solid, text, Qt::DashLine, 2, QStringLiteral("Pieno"));
        drawCurve(reference_.reticle, reticle, Qt::SolidLine, 3, QStringLiteral("Con reticolo"));
    }

private:
    QString displacement(double millimeters) const {
        return locale().toString(millimeters, 'g', 4) + QStringLiteral(" mm");
    }

    BendingTips reference_;
    double loadFraction_ = 1.;
};

class BendingShape final : public QWidget {
public:
    explicit BendingShape(QWidget *parent) : QWidget(parent) {
        setObjectName(QStringLiteral("cellularBendingShape"));
        setAccessibleName(QStringLiteral("Contorno a riposo e contorni deformati"));
        setToolTip(QStringLiteral("Profilo del solido di partenza con incastro a sinistra. "
                                  "La scala illustrativa della deformazione è comune al pieno e al reticolo. "
                                  "Il cursore applica una percentuale del carico impostato."));
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    QSize sizeHint() const override {
        return {260, 118 + 2 * fontMetrics().height()};
    }

    void setProfile(std::vector<Kernel::Vec2> profile) {
        profile_ = std::move(profile);
    }

    void setDeflections(BendingTips reference, double fraction) {
        reference_ = reference;
        loadFraction_ = fraction;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        if (profile_.size() < 2) return;
        const double start = profile_.front().y();
        const double length = profile_.back().y() - start;
        if (!(length > 0.)) return;
        const double radius = std::max_element(profile_.begin(), profile_.end(),
            [](const Kernel::Vec2 &a, const Kernel::Vec2 &b) { return a.x() < b.x(); })->x();
        const auto [lower, upper] = std::minmax_element(profile_.begin(), profile_.end(),
            [](const Kernel::Vec2 &a, const Kernel::Vec2 &b) { return a.y() < b.y(); });
        // La scala grafica è comune. Limita la freccia illustrativa entro
        // l'inquadratura anche per reticoli nominalmente molto cedevoli.
        const double visualTip = std::min(20. * reference_.reticle, .26 * length);
        const double solidShare = reference_.reticle > 0. ? reference_.solid / reference_.reticle : 0.;
        const double tiltMargin = radius * 1.5 * visualTip / length;
        const int row = fontMetrics().height();
        const QRectF viewport(8, row + 4, width() - 16, height() - 2 * row - 8);
        if (viewport.isEmpty()) return;
        const QRectF model(lower->y() - start - tiltMargin, -radius,
                           upper->y() - lower->y() + 2 * tiltMargin, 2 * radius + visualTip);
        const double scale = std::min(viewport.width() / model.width(), viewport.height() / model.height());
        const auto screen = [&](const QPointF &point) {
            return viewport.center() + scale * (point - model.center());
        };
        const auto contour = [&](double tip) {
            QPainterPath path;
            const auto mapped = [&](const Kernel::Vec2 &sample, double sign) {
                const double x = sample.y() - start;
                const double u = std::clamp(x / length, 0., 1.);
                const double slope = 1.5 * tip / length * u * (2. - u);
                const double normalOffset = sign * sample.x() / std::hypot(1., slope);
                return screen({x - normalOffset * slope, tip * cantileverShape(u) + normalOffset});
            };
            path.moveTo(mapped(profile_.front(), 1.));
            for (std::size_t i = 1; i < profile_.size(); ++i)
                path.lineTo(mapped(profile_[i], 1.));
            for (auto it = profile_.rbegin(); it != profile_.rend(); ++it)
                path.lineTo(mapped(*it, -1.));
            path.closeSubpath();
            return path;
        };

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor text = palette().color(QPalette::WindowText);
        QColor rest = text;
        rest.setAlpha(145);
        painter.setPen(text);
        painter.drawText(QRectF(0, 0, width(), row), Qt::AlignLeft, QStringLiteral("Profilo in flessione"));
        painter.setPen(QPen(rest, 1.6, Qt::DotLine));
        painter.drawPath(contour(0.));
        if (visualTip > 0. && loadFraction_ > 0.) {
            painter.setPen(QPen(text, 1.6, Qt::DashLine));
            painter.drawPath(contour(loadFraction_ * visualTip * solidShare));
            painter.setPen(QPen(palette().color(QPalette::Highlight), 1.9));
            painter.drawPath(contour(loadFraction_ * visualTip));
        }
        painter.setPen(text);
        painter.drawText(QRectF(0, height() - row, width(), row), Qt::AlignCenter,
                         QStringLiteral("Riposo puntinato · scala illustrativa"));
    }

private:
    std::vector<Kernel::Vec2> profile_;
    BendingTips reference_;
    double loadFraction_ = 1.;
};

ForgeCad::ExpressionSpinBox *trialLength(QWidget *parent, double value, bool coordinate = false) {
    auto *field = new ForgeCad::ExpressionSpinBox(parent);
    field->setDecimals(6);
    field->setRange(coordinate ? -Kernel::kSizeBox : 0.000001, Kernel::kSizeBox);
    field->setSingleStep(0.1);
    field->setValue(value);
    field->setKeyboardTracking(false);
    // Invio applica la quota tramite valueChanged e resta nel pannello.
    field->onReturn = [] {};
    return field;
}

QVector<QVector3D> outlineFor(const Kernel::Box &box) {
    std::array<QVector3D, 8> corners;
    for (int n = 0; n < 8; ++n)
        for (int axis = 0; axis < 3; ++axis)
            corners[n][axis] = float((n & (1 << axis)) ? box.hi[axis] : box.lo[axis]);
    QVector<QVector3D> outline;
    outline.reserve(24);
    for (int axis = 0; axis < 3; ++axis)
        for (int n = 0; n < 8; ++n)
            if (!(n & (1 << axis))) {
                outline.append(corners[n]);
                outline.append(corners[n | (1 << axis)]);
            }
    return outline;
}

LatticePreviewMeshes displayTrialResult(const BodyDisplay &display, const TrialInput &in) {
    if (!ForgeCad::isInterpolatedGyroid(in.prepared.mode))
        return ForgeCad::Gui::latticeResultMeshes(display, in.prepared.region, in.prepared.axis);

    // Mantiene i colori delle due zone senza mostrare gli spigoli
    // delle facce triangolari della parete.
    BodyDisplay faces;
    faces.vertices = display.vertices;
    faces.normals = display.normals;
    return ForgeCad::Gui::latticeResultMeshes(std::move(faces), in.prepared.region, in.prepared.axis);
}

void runLatticeTrial(LatticeTrial &trial, const TrialInput &in) {
    using Clock = std::chrono::steady_clock;
    try {
        const Kernel::CancellationScope cancel(trial.cancellation);
        const Kernel::PrecisionScope precision(in.accuracy);
        const auto start = Clock::now();
        if (ForgeCad::usesSampledGyroidEnvelope(in.prepared.mode)) {
            trial.envelope = in.envelope;
            if (!trial.envelope)
                trial.envelope = Kernel::sampleCurvedGyroidEnvelope(*in.source, in.prepared.settings.samplingPitch);
        }
        auto prepared = in.prepared;
        for (int attempt = 0;; ++attempt) {
            Kernel::cancellationPoint();
            try {
                trial.body = std::make_shared<const Kernel::Body>(prepared.build(*in.source, trial.envelope.get()));
                if (attempt > 0) trial.adjustedPitch = prepared.cellular.pitch;
                break;
            } catch (const Kernel::RevolvedCellularAssemblyError &) {
                if (!in.automaticCellular || attempt == 3) throw;
                prepared.cellular.pitch = std::ceil(1.3e6 * prepared.cellular.pitch) / 1e6;
            }
        }
        const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
        Kernel::cancellationPoint();
        trial.status = QStringLiteral("Un solido chiuso, %1 facce. Calcolo %2 s.")
            .arg(trial.body->faces().size()).arg(seconds, 0, 'f', 2);
        if (trial.adjustedPitch)
            trial.status += QStringLiteral(" Passo automatico aumentato per concludere l’unione delle costole.");
        try {
            if (ForgeCad::isInterpolatedGyroid(in.prepared.mode))
                ForgeCad::forgeTessellateFacetedSolid(*trial.body, in.quality, trial.display);
            else
                ForgeCad::forgeTessellate(*trial.body, in.quality, trial.display);
            trial.meshes = displayTrialResult(trial.display, in);
        } catch (const Kernel::OperationCancelled &) {
            throw;
        } catch (const std::exception &) {
            trial.display = {};
            trial.status += QStringLiteral(" Visualizzazione del risultato non disponibile.");
        }
    } catch (const Kernel::OperationCancelled &) {
        trial.body.reset();
        trial.status = QStringLiteral("Calcolo interrotto.");
    } catch (const std::exception &error) {
        trial.status = QString::fromUtf8(error.what());
    }
}
}

void volumeStructureDialog(QMainWindow *parent, CadViewport *viewport, int editIndex,
                           const ExtrusionObject &original) {
    const bool editing = editIndex >= 0;
    const auto &saved = original.volumeStructure;
    FunctionDialogPanel dialog(parent);
    ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
    dialog.setWindowTitle(editing ? QStringLiteral("Modifica struttura volumetrica")
                                  : QStringLiteral("Struttura volumetrica"));
    dialog.setSizeIdentity(QStringLiteral("volume-structure"));
    dialog.setObjectName(QStringLiteral("wovenLatticeTrial"));
    auto *form = dialog.createScrollableForm();
    auto *body = new QComboBox(&dialog);
    std::vector<int> solids;
    const auto &bodies = viewport->extrusions();
    const SceneSelection selection = viewport->selection();
    int selected = -1, lastVisible = -1;
    const int historyLimit = viewport->historyPosition();
    for (int index = 0; index < bodies.size(); ++index) {
        const auto &candidate = bodies.at(index);
        if (editing ? index != original.firstBody : (historyLimit >= 0 && index >= historyLimit)) continue;
        if (!candidate.forgeBody || candidate.forgeBody->isSheet() || candidate.suppressed) continue;
        body->addItem(candidate.name);
        solids.push_back(index);
        const int row = body->count() - 1;
        if (candidate.visible) lastVisible = row;
        if (selection.kind == SceneObjectKind::Extrusion && selection.index == index)
            selected = row;
    }
    if (solids.empty()) {
        QMessageBox::information(parent, dialog.windowTitle(), QStringLiteral("Serve un solido di partenza disponibile a questo punto della storyboard."));
        return;
    }
    body->setCurrentIndex(selected >= 0 ? selected : std::max(lastVisible, 0));
    body->setEnabled(!editing);
    body->setObjectName(QStringLiteral("volumeStructureSource"));

    auto *mode = new QComboBox(&dialog);
    mode->setObjectName(QStringLiteral("volumeStructureMode"));
    mode->addItems({QStringLiteral("Reticolo intrecciato"), QStringLiteral("Reticolo cubico"),
                    QStringLiteral("Voxelizzazione"), QStringLiteral("Giroide a parete (sperimentale)"),
                    QStringLiteral("TPMS a parete curva"),
                    QStringLiteral("TPMS con parete spline (sperimentale)"),
                    QStringLiteral("TPMS con rifilo spline (sperimentale)"),
                    QStringLiteral("Celle curve perforate (sperimentale)"),
                    QStringLiteral("Celle a più livelli su rivoluzione (sperimentale)")});
    mode->setCurrentIndex(int(saved.mode));

    auto *axis = new QComboBox(&dialog);
    axis->setObjectName(QStringLiteral("latticeTrialAxis"));
    axis->addItems({QStringLiteral("Intero solido"), QStringLiteral("Intervallo X"),
                    QStringLiteral("Intervallo Y"), QStringLiteral("Intervallo Z")});
    axis->setCurrentIndex(saved.axis + 1);
    auto *from = trialLength(&dialog, saved.from, true);
    auto *to = trialLength(&dialog, saved.to, true);
    from->setObjectName(QStringLiteral("latticeTrialFrom"));
    to->setObjectName(QStringLiteral("latticeTrialTo"));
    auto *sampling = trialLength(&dialog, saved.samplingPitch);
    auto *pitch = trialLength(&dialog, saved.cellPitch);
    auto *strut = trialLength(&dialog, saved.strutWidth);
    auto *filament = trialLength(&dialog, saved.filamentWidth);
    auto *amplitude = trialLength(&dialog, saved.amplitude);
    auto *wall = trialLength(&dialog, saved.wallThickness);
    auto *cellDiameter = trialLength(&dialog, saved.cellDiameter);
    auto *poreDiameter = trialLength(&dialog, saved.poreDiameter);
    auto *pocketDepth = trialLength(&dialog, saved.pocketDepth);
    auto *ligament = trialLength(&dialog, saved.ligament);
    auto *levels = new QComboBox(&dialog);
    levels->setObjectName(QStringLiteral("cellularLevels"));
    levels->addItem(QStringLiteral("2"), 2);
    levels->addItem(QStringLiteral("3"), 3);
    levels->setCurrentIndex(saved.cellularLevels == 2 ? 0 : 1);
    auto *ribs = new QCheckBox(QStringLiteral("Costole circolari U/V"), &dialog);
    ribs->setObjectName(QStringLiteral("cellularRoundedSeams"));
    ribs->setChecked(saved.seamDiameter > 0.);
    ribs->setToolTip(QStringLiteral("Aggiunge costole centrate sui bordi esterni. Le costole possono chiudere i pori che attraversano."));
    auto *seamDiameter = trialLength(&dialog, saved.seamDiameter > 0. ? saved.seamDiameter : .10 * saved.cellPitch);
    seamDiameter->setObjectName(QStringLiteral("cellularSeamDiameter"));
    seamDiameter->setToolTip(QStringLiteral("Diametro della sezione circolare. Il valore massimo è il 16% del passo."));
    cellDiameter->setObjectName(QStringLiteral("perforatedCellDiameter"));
    poreDiameter->setObjectName(QStringLiteral("perforatedPoreDiameter"));
    pocketDepth->setObjectName(QStringLiteral("perforatedPocketDepth"));
    ligament->setObjectName(QStringLiteral("perforatedLigament"));
    pocketDepth->setToolTip(QStringLiteral("Profondità della tasca rispetto alla superficie esterna locale."));
    ligament->setToolTip(QStringLiteral("Distanza minima fra le impronte delle celle e fra quelle dei pori."));
    wall->setObjectName(QStringLiteral("volumeStructureWall"));
    wall->setToolTip(QStringLiteral("Spessore nominale della fascia del giroide prima del campionamento."));
    sampling->setObjectName(QStringLiteral("volumeStructureSampling"));
    strut->setObjectName(QStringLiteral("volumeStructureStrut"));
    pitch->setObjectName(QStringLiteral("latticeTrialPitch"));
    filament->setObjectName(QStringLiteral("latticeTrialFilament"));
    form->addRow(QStringLiteral("Solido"), body);
    form->addRow(QStringLiteral("Struttura"), mode);
    form->addRow(QStringLiteral("Zona"), axis);
    form->addRow(QStringLiteral("Da"), from);
    form->addRow(QStringLiteral("A"), to);
    auto *suggest = new QPushButton(QStringLiteral("Parametri automatici"), &dialog);
    suggest->setObjectName(QStringLiteral("latticeTrialSuggest"));
    form->addRow(suggest);
    form->addRow(QStringLiteral("Passo di campionamento"), sampling);
    form->addRow(QStringLiteral("Passo del reticolo"), pitch);
    form->addRow(QStringLiteral("Larghezza aste"), strut);
    form->addRow(QStringLiteral("Larghezza fili"), filament);
    form->addRow(QStringLiteral("Ampiezza intreccio"), amplitude);
    form->addRow(QStringLiteral("Spessore nominale parete"), wall);
    form->addRow(QStringLiteral("Diametro celle"), cellDiameter);
    form->addRow(QStringLiteral("Diametro pori"), poreDiameter);
    form->addRow(QStringLiteral("Profondità tasche"), pocketDepth);
    form->addRow(QStringLiteral("Legamento in sezione"), ligament);
    form->addRow(QStringLiteral("Livelli concentrici"), levels);
    form->addRow(ribs);
    form->addRow(QStringLiteral("Diametro costole"), seamDiameter);
    auto *bending = new QLabel(&dialog);
    bending->setObjectName(QStringLiteral("cellularBendingEstimate"));
    bending->setWordWrap(true);
    bending->setToolTip(QStringLiteral("Stima a mezza altezza con pareti lisce e concentriche. "
                                      "Pori, tasche e costole sono esclusi dal modello. "
                                      "La rigidezza vale E × I. Il carico ammissibile dipende da materiale, "
                                      "vincoli e sollecitazioni."));
    form->addRow(QStringLiteral("Flessione nominale"), bending);

    auto *bendingMaterial = new QComboBox(&dialog);
    bendingMaterial->setObjectName(QStringLiteral("cellularBendingMaterial"));
    // GPa. Per le resine si usa il modulo flessionale dichiarato dopo la cura.
    bendingMaterial->addItem(QStringLiteral("Acciaio strutturale"), 210.);
    bendingMaterial->addItem(QStringLiteral("Alluminio 6061-T6"), 68.9);
    bendingMaterial->addItem(QStringLiteral("Formlabs Tough 1500 V2"), 1.370);
    bendingMaterial->addItem(QStringLiteral("Formlabs Tough 2000 V2"), 1.701);
    // Moduli flessionali SLS in GPa, salvo PA 2200 (modulo a trazione).
    bendingMaterial->addItem(QStringLiteral("SLS · Formlabs Nylon 11"), 1.4);
    bendingMaterial->addItem(QStringLiteral("SLS · Formlabs Nylon 12"), 1.6);
    bendingMaterial->addItem(QStringLiteral("SLS · Formlabs Nylon 12 Tough"), 1.1);
    bendingMaterial->addItem(QStringLiteral("SLS · Formlabs Nylon 12 GF"), 2.4);
    bendingMaterial->addItem(QStringLiteral("SLS · Formlabs Nylon 11 CF"), 4.2);
    bendingMaterial->addItem(QStringLiteral("SLS · EOS PA 2200"), 1.65);
    bendingMaterial->addItem(QStringLiteral("SLS · EOS TPU 1301 (XY)"), .064);
    bendingMaterial->addItem(QStringLiteral("SLS · 3D Systems DuraForm PA"), 1.387);
    bendingMaterial->addItem(QStringLiteral("Personalizzato"));
    bendingMaterial->setToolTip(QStringLiteral("Valori di riferimento delle schede tecniche. "
        "Per i pezzi stampati il modulo dipende anche da orientamento, processo e post-trattamento."));
    auto *bendingModulus = trialLength(&dialog, bendingMaterial->currentData().toDouble());
    bendingModulus->setObjectName(QStringLiteral("cellularBendingModulus"));
    bendingModulus->setLengthMeasurement(false);
    bendingModulus->setSuffix(QStringLiteral(" GPa"));
    bendingModulus->setReadOnly(true);
    auto *bendingForce = trialLength(&dialog, 1.);
    bendingForce->setObjectName(QStringLiteral("cellularBendingForce"));
    bendingForce->setLengthMeasurement(false);
    bendingForce->setRange(0., 1e9);
    bendingForce->setSuffix(QStringLiteral(" N"));
    bendingForce->setToolTip(QStringLiteral("Forza trasversale in punta. Il cursore ne applica una percentuale."));
    form->addRow(QStringLiteral("Materiale"), bendingMaterial);
    form->addRow(QStringLiteral("Modulo elastico E"), bendingModulus);
    form->addRow(QStringLiteral("Carico in punta"), bendingForce);
    auto *bendingPlot = new BendingPlot(&dialog);
    form->addRow(bendingPlot);
    auto *bendingSimulation = new QWidget(&dialog);
    auto *simulationLayout = new QVBoxLayout(bendingSimulation);
    simulationLayout->setContentsMargins(0, 0, 0, 0);
    auto *bendingShape = new BendingShape(bendingSimulation);
    simulationLayout->addWidget(bendingShape);
    auto *loadRow = new QHBoxLayout;
    auto *bendingLoad = new QSlider(Qt::Horizontal, bendingSimulation);
    bendingLoad->setObjectName(QStringLiteral("cellularBendingLoad"));
    bendingLoad->setAccessibleName(QStringLiteral("Percentuale del carico in punta"));
    bendingLoad->setRange(0, 100);
    bendingLoad->setValue(100);
    auto *loadLabel = new QLabel(QStringLiteral("Carico applicato"), bendingSimulation);
    loadLabel->setBuddy(bendingLoad);
    auto *loadValue = new QLabel(QStringLiteral("100%"), bendingSimulation);
    loadValue->setMinimumWidth(loadValue->sizeHint().width());
    loadRow->addWidget(loadLabel);
    loadRow->addWidget(bendingLoad, 1);
    loadRow->addWidget(loadValue);
    simulationLayout->addLayout(loadRow);
    form->addRow(bendingSimulation);
    auto *status = new QLabel(&dialog);
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    status->setObjectName(QStringLiteral("latticeTrialStatus"));
    form->addRow(status);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto *run = buttons->addButton(QStringLiteral("Calcola"), QDialogButtonBox::ActionRole);
    auto *confirm = buttons->addButton(QStringLiteral("Conferma"), QDialogButtonBox::AcceptRole);
    auto *close = buttons->button(QDialogButtonBox::Close);
    close->setText(QStringLiteral("Annulla"));
    run->setObjectName(QStringLiteral("latticeTrialCalculate"));
    confirm->setObjectName(QStringLiteral("volumeStructureConfirm"));
    static_cast<QVBoxLayout *>(dialog.layout())->addWidget(buttons);
    confirm->setEnabled(false);

    const double accuracy = viewport->calculationAccuracy();
    Kernel::Box bounds;
    int boundsIndex = -1;
    BodyDisplay cachedSource;
    QTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(160);
    quint64 revision = 0;
    bool automatic = !editing, automaticSampling = saved.automaticSampling, running = false;
    bool preserveSampling = editing, showingSaved = false, pendingNative = false;
    double preferredSampling = sampling->value();
    std::optional<TrialInput> requested;
    std::shared_ptr<LivePreview> live;
    std::shared_ptr<LatticeTrial> trial;
    std::shared_ptr<const Kernel::CurvedGyroidEnvelope> cachedEnvelope;
    ForgeCad::ForgeBody envelopeSource;
    double envelopeStep = 0;
    std::optional<BendingTips> bendingCompliance;
    const auto updateDeflections = [&] {
        const double fraction = bendingLoad->value() / 100.;
        const double force = bendingForce->value();
        loadValue->setText(QStringLiteral("%1% · %2 N")
            .arg(bendingLoad->value()).arg(bendingForce->locale().toString(force * fraction, 'g', 4)));
        if (!bendingCompliance) return;
        const double factor = force / bendingModulus->value();
        const BendingTips reference{bendingCompliance->solid * factor, bendingCompliance->reticle * factor};
        bendingPlot->setDeflections(reference, fraction);
        bendingShape->setDeflections(reference, fraction);
    };
    QObject::connect(bendingMaterial, &QComboBox::currentIndexChanged, &dialog, [&] {
        const auto preset = bendingMaterial->currentData();
        const QSignalBlocker blocker(bendingModulus);
        bendingModulus->setReadOnly(preset.isValid());
        if (preset.isValid())
            bendingModulus->setValue(preset.toDouble());
        updateDeflections();
    });
    QObject::connect(bendingModulus, &QDoubleSpinBox::valueChanged, &dialog, updateDeflections);
    QObject::connect(bendingForce, &QDoubleSpinBox::valueChanged, &dialog, updateDeflections);
    QObject::connect(bendingLoad, &QSlider::valueChanged, &dialog, updateDeflections);

    const auto updateBending = [&] {
        bendingCompliance.reset();
        bending->setText(QStringLiteral("Stima non disponibile"));
        bendingPlot->hide();
        bendingSimulation->hide();
        if (!requested || requested->prepared.mode != VolumeStructureMode::RevolvedCellular)
            return;
        try {
            const Kernel::PrecisionScope precision(accuracy);
            auto estimate = Kernel::estimateRevolvedCellularBending(
                *requested->source, requested->prepared.cellular);
            const auto &profile = estimate.meridianProfile;
            const double length = profile.back().y() - profile.front().y();
            // PL³/(3EI), con L in mm ed E in GPa (1 GPa = 1000 N/mm²).
            const double reticleCompliance = length * length * length / (3000. * estimate.secondMoment);
            bendingCompliance = BendingTips{reticleCompliance * estimate.solidFraction, reticleCompliance};
            const QLocale locale;
            bending->setText(QStringLiteral("I ≈ %1 mm⁴ (%2% del pieno)\nW ≈ %3 mm³")
                .arg(locale.toString(estimate.secondMoment, 'g', 4),
                     locale.toString(100 * estimate.solidFraction, 'f', 1),
                     locale.toString(estimate.sectionModulus, 'g', 4)));
            bendingShape->setProfile(std::move(estimate.meridianProfile));
            updateDeflections();
            bendingPlot->show();
            bendingSimulation->show();
        } catch (const std::invalid_argument &) {
            // Le quote proposte possono essere ancora incomplete.
        }
    };
    const auto useCachedEnvelope = [&](TrialInput &in) {
        if (in.source == envelopeSource && in.prepared.settings.samplingPitch == envelopeStep)
            in.envelope = cachedEnvelope;
    };
    const auto cacheEnvelope = [&](const TrialInput &in, const LatticeTrial &built) {
        if (!built.envelope || !requested || requested->source != in.source
            || requested->prepared.settings.samplingPitch != in.prepared.settings.samplingPitch) return;
        cachedEnvelope = built.envelope;
        envelopeSource = in.source;
        envelopeStep = in.prepared.settings.samplingPitch;
    };

    const auto cancelLive = [&] {
        timer.stop();
        if (live) live->cancellation->store(true, std::memory_order_relaxed);
    };
    const auto refresh = [&] {
        ++revision;
        cancelLive();
        if (ForgeCad::usesCalculatedVolumePreview(VolumeStructureMode(mode->currentIndex()))
            || (requested && ForgeCad::usesCalculatedVolumePreview(requested->prepared.mode)))
            viewport->setLatticeTrialPreview({}, {});
        trial.reset();
        requested.reset();
        updateBending();
        confirm->setEnabled(false);
        run->setEnabled(false);
        showingSaved = pendingNative = false;
        try {
            const Kernel::PrecisionScope precision(accuracy);
            TrialInput in;
            in.accuracy = accuracy;
            in.quality = viewport->tessellationQuality();
            in.definition = original;
            in.definition.feature = BodyFeature::VolumetricStructure;
            const int source = solids.at(body->currentIndex());
            in.definition.firstBody = source;
            in.source = viewport->extrusions().at(source).forgeBody;
            auto &p = in.definition.volumeStructure;
            p.mode = VolumeStructureMode(mode->currentIndex());
            const bool cellular = p.mode == VolumeStructureMode::RevolvedCellular;
            p.axis = cellular ? -1 : axis->currentIndex() - 1;
            p.from = from->value();
            p.to = to->value();
            p.automaticSampling = automaticSampling;
            const auto region = ForgeCad::volumeStructureRegion(bounds, p.axis, p.from, p.to);
            viewport->setLatticeTrialRegion(source, outlineFor(region));
            const bool woven = p.mode == VolumeStructureMode::Woven;
            const bool voxel = p.mode == VolumeStructureMode::Voxel;
            const bool curved = ForgeCad::isInterpolatedGyroid(p.mode);
            const bool gyroid = ForgeCad::isGyroidMode(p.mode);
            if (!editing || original.name == mode->itemText(int(saved.mode)))
                in.definition.name = mode->currentText();

            const bool perforated = p.mode == VolumeStructureMode::PerforatedCells;
            if (automatic && cellular) {
                const auto cells = Kernel::suggestRevolvedCellular(*in.source);
                const QSignalBlocker bp(pitch), bt(wall), bq(poreDiameter), bh(pocketDepth);
                // Conserva la struttura scelta. Con costole attive il loro diametro
                // impone anche un limite inferiore al passo proposto.
                pitch->setValue(ribs->isChecked()
                    ? std::max(cells.pitch, std::ceil(seamDiameter->value() / .16 * 1e6) / 1e6)
                    : cells.pitch);
                wall->setValue(cells.wall);
                poreDiameter->setValue(cells.pore);
                pocketDepth->setValue(cells.depth);
                if (!ribs->isChecked()) {
                    const QSignalBlocker bd(seamDiameter);
                    seamDiameter->setValue(.10 * cells.pitch);
                }
            } else if (automatic && perforated) {
                const auto cells = Kernel::suggestPerforatedCells(region, p.axis);
                const QSignalBlocker bp(pitch), bd(cellDiameter), bq(poreDiameter), bh(pocketDepth), bl(ligament);
                pitch->setValue(cells.pitch);
                cellDiameter->setValue(cells.cellDiameter);
                poreDiameter->setValue(cells.poreDiameter);
                pocketDepth->setValue(cells.depth);
                ligament->setValue(cells.ligament);
            } else if (automatic) {
                const auto values = Kernel::suggestWovenLattice(region);
                const QSignalBlocker bs(sampling), bp(pitch), ba(strut), bf(filament), bw(amplitude), bt(wall);
                sampling->setValue(values.samplingPitch);
                preferredSampling = sampling->value();
                if (gyroid) {
                    pitch->setValue((curved ? 20.0 : 14.0) * preferredSampling);
                    wall->setValue((curved ? 3.5 : 2.2) * preferredSampling);
                } else {
                    pitch->setValue(values.pattern.frame.cellPitch);
                    strut->setValue(values.pattern.frame.strutWidth);
                    filament->setValue(values.pattern.filamentWidth);
                    amplitude->setValue(values.pattern.amplitude);
                }
            } else if (!ForgeCad::usesCalculatedVolumePreview(p.mode) && automaticSampling && !preserveSampling) {
                const Kernel::WovenLattice pattern{{{}, pitch->value(), strut->value()}, filament->value(), amplitude->value()};
                double limit = preferredSampling;
                if (woven) limit = Kernel::wovenLatticeSamplingLimit(pattern);
                else if (curved) limit = Kernel::curvedGyroidSamplingLimit({{}, pitch->value(), wall->value()});
                else if (gyroid) limit = Kernel::sheetGyroidSamplingLimit({{}, pitch->value(), wall->value()});
                else if (!voxel) limit = std::min(strut->value(), pitch->value() - strut->value());
                if (limit > 0 && std::isfinite(limit)) {
                    const double compatible = std::floor(std::min(preferredSampling, limit) * 1e6) / 1e6;
                    const QSignalBlocker blocker(sampling);
                    sampling->setValue(compatible);
                }
            }
            preserveSampling = false;
            p.samplingPitch = sampling->value();
            p.cellPitch = pitch->value();
            p.strutWidth = strut->value();
            p.filamentWidth = filament->value();
            p.amplitude = amplitude->value();
            p.wallThickness = wall->value();
            p.cellDiameter = cellDiameter->value();
            p.poreDiameter = poreDiameter->value();
            p.pocketDepth = pocketDepth->value();
            p.ligament = ligament->value();
            p.cellularLevels = levels->currentData().toInt();
            p.seamDiameter = cellular && ribs->isChecked() ? seamDiameter->value() : 0.;
            in.prepared = ForgeCad::prepareVolumeStructure(bounds, p);
            in.automaticCellular = automatic && cellular && ribs->isChecked();
            requested = std::move(in);
            updateBending();
            run->setEnabled(true);
            if (editing && revision == 1 && original.error.isEmpty() && !original.suppressed
                && original.forgeBody && !original.display.vertices.isEmpty()) {
                auto meshes = displayTrialResult(original.display, *requested);
                if (!meshes.lattice.vertices.isEmpty()) {
                    viewport->setLatticeTrialPreview(std::move(meshes.lattice), std::move(meshes.retained));
                    status->setText(QStringLiteral("Struttura corrente. Modifica i parametri per aggiornare l’anteprima."));
                    showingSaved = true;
                    confirm->setEnabled(true);
                    return;
                }
            }
            if (ForgeCad::usesCalculatedVolumePreview(p.mode)) {
                status->setText(cellular
                    ? QStringLiteral("Intero solido. L’asse viene ricavato dal meridiano. Premi Calcola per l’anteprima.")
                    : QStringLiteral("Premi Calcola per vedere il solido rifilato."));
            } else {
                status->setText(QStringLiteral("Aggiornamento anteprima…"));
                timer.start();
            }
        } catch (const std::exception &error) {
            status->setText(QString::fromUtf8(error.what()));
        }
    };
    const auto updateZone = [&](bool keepInterval) {
        const int index = solids.at(body->currentIndex());
        const int direction = mode->currentIndex() == int(VolumeStructureMode::RevolvedCellular)
            ? -1 : axis->currentIndex() - 1;
        form->setRowVisible(from, direction >= 0);
        form->setRowVisible(to, direction >= 0);
        try {
            if (index != boundsIndex) {
                const Kernel::PrecisionScope precision(accuracy);
                bounds = Kernel::RayFaceIndex(*viewport->extrusions().at(index).forgeBody).bounds;
                boundsIndex = index;
                cachedSource = viewport->extrusions().at(index).display;
            }
            if (direction >= 0 && !keepInterval) {
                const QSignalBlocker low(from), high(to);
                from->setValue(bounds.lo[direction]);
                to->setValue(bounds.hi[direction]);
            }
            refresh();
        } catch (const std::exception &error) {
            cancelLive();
            ++revision;
            requested.reset();
            updateBending();
            trial.reset();
            run->setEnabled(false);
            confirm->setEnabled(false);
            viewport->clearLatticeTrialPreview();
            status->setText(QString::fromUtf8(error.what()));
        }
    };
    const auto showModeFields = [&] {
        const auto current = VolumeStructureMode(mode->currentIndex());
        const bool perforated = current == VolumeStructureMode::PerforatedCells;
        const bool cellular = current == VolumeStructureMode::RevolvedCellular;
        form->setRowVisible(axis, !cellular);
        form->setRowVisible(from, !cellular && axis->currentIndex() > 0);
        form->setRowVisible(to, !cellular && axis->currentIndex() > 0);
        axis->setItemText(0, perforated ? QStringLiteral("Intero solido lungo Z") : QStringLiteral("Intero solido"));
        form->setRowVisible(pitch, current != VolumeStructureMode::Voxel);
        form->setRowVisible(sampling, !ForgeCad::usesCalculatedVolumePreview(current));
        form->setRowVisible(cellDiameter, perforated);
        form->setRowVisible(ligament, perforated);
        form->setRowVisible(poreDiameter, perforated || cellular);
        form->setRowVisible(pocketDepth, perforated || cellular);
        form->setRowVisible(levels, cellular);
        form->setRowVisible(ribs, cellular);
        form->setRowVisible(seamDiameter, cellular && ribs->isChecked());
        form->setRowVisible(bending, cellular);
        form->setRowVisible(bendingMaterial, cellular);
        form->setRowVisible(bendingModulus, cellular);
        form->setRowVisible(bendingForce, cellular);
        poreDiameter->setToolTip(cellular
            ? QStringLiteral("Diametro di riferimento. Le dimensioni locali seguono la curvatura del meridiano.")
            : QString());
        form->setRowVisible(strut, current == VolumeStructureMode::Woven || current == VolumeStructureMode::Cubic);
        form->setRowVisible(wall, cellular || ForgeCad::isGyroidMode(current));
        wall->setToolTip(cellular
            ? QStringLiteral("Spessore di riferimento lungo il raggio massimo del corpo.")
            : QStringLiteral("Spessore nominale della fascia del giroide prima del campionamento."));
        const bool curved = ForgeCad::isInterpolatedGyroid(current);
        if (auto *label = qobject_cast<QLabel *>(form->labelForField(from)))
            label->setText(curved ? QStringLiteral("Punto di partenza") : QStringLiteral("Da"));
        from->setToolTip(curved ? QStringLiteral("Quota sull’asse scelto. La parte prima di questa quota resta piena.")
                                : QString());
        form->setRowVisible(filament, current == VolumeStructureMode::Woven);
        form->setRowVisible(amplitude, current == VolumeStructureMode::Woven);
        if (auto *label = qobject_cast<QLabel *>(form->labelForField(sampling)))
            label->setText(current == VolumeStructureMode::Voxel ? QStringLiteral("Lato del voxel")
                                                                : QStringLiteral("Passo di campionamento"));
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, &dialog, [&] {
        showModeFields();
        refresh();
    });
    for (auto *choice : {body, axis})
        QObject::connect(choice, &QComboBox::currentIndexChanged, &dialog, [&] { updateZone(false); });
    for (auto *field : {from, to})
        QObject::connect(field, &QDoubleSpinBox::valueChanged, &dialog, refresh);
    QObject::connect(sampling, &QDoubleSpinBox::valueChanged, &dialog, [&] {
        automatic = automaticSampling = false;
        refresh();
    });
    QObject::connect(ribs, &QCheckBox::toggled, &dialog, [&] {
        showModeFields();
        refresh();
    });
    for (auto *field : {pitch, strut, filament, amplitude, wall, cellDiameter, poreDiameter,
                         pocketDepth, ligament, seamDiameter})
        QObject::connect(field, &QDoubleSpinBox::valueChanged, &dialog, [&] {
            automatic = false;
            refresh();
        });
    QObject::connect(levels, &QComboBox::currentIndexChanged, &dialog, [&] {
        automatic = false;
        refresh();
    });
    QObject::connect(suggest, &QPushButton::clicked, &dialog, [&] {
        automatic = automaticSampling = true;
        refresh();
    });

    QObject::connect(&timer, &QTimer::timeout, &dialog, [&] {
        if (!requested || running || trial || live || ForgeCad::usesCalculatedVolumePreview(requested->prepared.mode))
            return;
        TrialInput in = *requested;
        useCachedEnvelope(in);
        const quint64 started = revision;
        live = std::make_shared<LivePreview>();
        if (pendingNative) {
            run->setEnabled(false);
            live->native = std::make_shared<LatticeTrial>();
            live->native->cancellation = live->cancellation;
        } else {
            live->source = cachedSource;
        }
        auto *worker = QThread::create([job = live, in] {
            if (job->native) {
                runLatticeTrial(*job->native, in);
                return;
            }
            try {
                const Kernel::CancellationScope cancel(job->cancellation);
                const Kernel::PrecisionScope precision(in.accuracy);
                if (job->source.vertices.isEmpty()) ForgeCad::forgeTessellate(*in.source, 0, job->source);
                job->meshes = ForgeCad::Gui::latticePreviewMeshes(job->source, in.prepared, in.definition.volumeStructure.axis);
            } catch (const Kernel::OperationCancelled &) {
            } catch (const std::exception &) {
                job->meshes = {};
            }
        });
        QObject::connect(worker, &QThread::finished, &dialog, [&, job = live, in, started] {
            live.reset();
            if (job->native) cacheEnvelope(in, *job->native);
            if (in.definition.firstBody == boundsIndex && cachedSource.vertices.isEmpty() && !job->cancellation->load())
                cachedSource = std::move(job->source);
            if (running || trial || !requested) return;
            if (started != revision) {
                if (!timer.isActive()) timer.start();
                return;
            }
            if (job->native) {
                trial = job->native;
                status->setText(trial->status);
                if (!trial->meshes.lattice.vertices.isEmpty())
                    viewport->setLatticeTrialPreview(std::move(trial->meshes.lattice), std::move(trial->meshes.retained));
                run->setEnabled(!trial->body);
                confirm->setEnabled(bool(trial->body));
                return;
            }
            const bool hasMesh = !job->meshes.lattice.vertices.isEmpty();
            if (hasMesh)
                viewport->setLatticeTrialPreview(std::move(job->meshes.lattice), std::move(job->meshes.retained));
            if (ForgeCad::usesSampledGyroidEnvelope(in.prepared.mode)) {
                status->setText(hasMesh ? QStringLiteral("Anteprima indicativa. Calcolo della parete TPMS…")
                                        : QStringLiteral("Calcolo della parete TPMS…"));
                pendingNative = true;
                timer.start();
            } else if (in.prepared.mode == VolumeStructureMode::TrimmedSplineGyroid) {
                status->setText(hasMesh ? QStringLiteral("Anteprima indicativa. Premi Calcola per il rifilo spline.")
                                        : QStringLiteral("Premi Calcola per il rifilo spline."));
            } else if (hasMesh) {
                status->setText(job->meshes.simplified ? QStringLiteral("Anteprima semplificata. Calcola per verificare il solido.")
                                                      : QStringLiteral("Anteprima grafica. Calcola per verificare il solido."));
            } else {
                status->setText(QStringLiteral("Anteprima grafica vuota. Usa Calcola per verificare il solido."));
            }
        });
        QObject::connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        worker->start();
    });

    const auto setRunning = [&](bool active) {
        running = active;
        for (QWidget *field : std::initializer_list<QWidget *>{mode, axis, from, to, sampling, pitch, strut, filament, amplitude, wall,
                                                               cellDiameter, poreDiameter, pocketDepth, ligament, levels, ribs,
                                                               seamDiameter, suggest, run})
            field->setEnabled(!active);
        body->setEnabled(!editing && !active);
        close->setText(active ? QStringLiteral("Annulla calcolo") : QStringLiteral("Annulla"));
    };
    QObject::connect(run, &QPushButton::clicked, &dialog, [&] {
        if (!requested) return;
        cancelLive();
        showingSaved = false;
        TrialInput in = *requested;
        useCachedEnvelope(in);
        confirm->setEnabled(false);
        trial = std::make_shared<LatticeTrial>();
        auto *worker = QThread::create([job = trial, in] { runLatticeTrial(*job, in); });
        QObject::connect(worker, &QThread::finished, &dialog, [&, job = trial, in] {
            setRunning(false);
            cacheEnvelope(in, *job);
            if (job->body && job->adjustedPitch) {
                const QSignalBlocker blocker(pitch);
                pitch->setValue(*job->adjustedPitch);
                auto &parameters = requested->definition.volumeStructure;
                parameters.cellPitch = pitch->value();
                requested->prepared = ForgeCad::prepareVolumeStructure(bounds, parameters);
                updateBending();
            }
            status->setText(job->status);
            if (!job->meshes.lattice.vertices.isEmpty())
                viewport->setLatticeTrialPreview(std::move(job->meshes.lattice), std::move(job->meshes.retained));
            confirm->setEnabled(bool(job->body));
        });
        QObject::connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        setRunning(true);
        status->setText(QStringLiteral("Calcolo e verifica del solido…"));
        worker->start();
    });
    const auto commit = [&]() -> QString {
        if (showingSaved) return {};
        if (!requested || !trial || !trial->body)
            return QStringLiteral("Calcola il risultato prima di confermare.");
        const auto &definition = requested->definition;
        const int source = definition.firstBody;
        if (source >= viewport->extrusions().size() || viewport->extrusions().at(source).forgeBody != requested->source) {
            confirm->setEnabled(false);
            run->setEnabled(false);
            return QStringLiteral("Il solido di partenza è cambiato. Riapri il comando.");
        }
        viewport->stageVolumeStructureResult(definition, trial->body, trial->display, editIndex);
        const QString error = editing ? viewport->updateBody(editIndex, definition) : viewport->createBody(definition);
        viewport->closeFunctionPreview();
        return error;
    };
    runFunctionPanel(parent, viewport, dialog, form, buttons, commit, [&] {
        showModeFields();
        updateZone(editing);
    });
    cancelLive();
    if (trial) trial->cancellation->store(true, std::memory_order_relaxed);
    viewport->clearLatticeTrialPreview();
}

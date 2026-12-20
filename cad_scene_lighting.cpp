#include "cad_scene_lighting.h"
#include "forgeCad2026_dialogs.h"
#include "forgeCad2026_dialogs_common.h"
#include "forgeCad2026_viewport.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <cmath>

namespace ForgeCad {
namespace {
constexpr double maxOffset = 100.0;
constexpr double maxIntensity = 4.0;
constexpr double minPanelSize = 0.02;
constexpr double maxPanelSize = 30.0;

QString activeLightsPath(int preset) {
    return QStringLiteral("interface/sceneLights/%1/").arg(preset);
}

QString savedLightsPath(int preset) {
    return QStringLiteral("interface/sceneLightConfigurations/%1/").arg(preset);
}

QString configurationPath(int preset, const QString &name) {
    const auto key = QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256).toHex();
    return savedLightsPath(preset) + QString::fromLatin1(key) + QLatin1Char('/');
}

QStringList savedLightNames(QSettings &settings, int preset) {
    QStringList names;
    settings.beginGroup(savedLightsPath(preset));
    for (const auto &group : settings.childGroups()) {
        const auto name = settings.value(group + QStringLiteral("/name")).toString();
        if (!name.isEmpty()) names.append(name);
    }
    settings.endGroup();
    names.sort(Qt::CaseInsensitive);
    return names;
}

double readNumber(QSettings &settings, const QString &key, double fallback, double min, double max) {
    bool ok = false;
    const double value = settings.value(key, fallback).toDouble(&ok);
    return ok && std::isfinite(value) ? qBound(min, value, max) : fallback;
}
}

SceneLights defaultSceneLights(int preset) {
    if (preset == 2) {
        return {{
            {{-1.10f, 0.0f, 2.45f}, QColor::fromRgbF(1.0, 0.96, 0.88), 1.0f, true, {0.32, 4.8}},
            {{ 1.30f, 0.0f, 2.65f}, QColor::fromRgbF(0.78, 0.89, 1.0), 0.90f, true, {0.52, 4.6}}
        }};
    }
    return {{
        {3.0f * QVector3D(0.5f, 0.7f, 1.0f).normalized(), QColor::fromRgbF(1.0, 0.92, 0.80), 1.0f, true},
        {3.0f * QVector3D(-0.6f, 0.3f, 0.5f).normalized(), QColor::fromRgbF(0.60, 0.76, 1.0), 1.0f, preset != 1}
    }};
}

namespace {
SceneLights readSceneLights(QSettings &settings, int preset, const QString &path) {
    auto lights = defaultSceneLights(preset);
    for (size_t i = 0; i < lights.size(); ++i) {
        auto &light = lights[i];
        const QString key = path + QString::number(i) + QLatin1Char('/');
        light.offset = {
            float(readNumber(settings, key + QStringLiteral("x"), light.offset.x(), -maxOffset, maxOffset)),
            float(readNumber(settings, key + QStringLiteral("y"), light.offset.y(), -maxOffset, maxOffset)),
            float(readNumber(settings, key + QStringLiteral("z"), light.offset.z(), -maxOffset, maxOffset))
        };
        const QColor color = settings.value(key + QStringLiteral("color")).value<QColor>();
        if (color.isValid()) light.color = color;
        light.intensity = float(readNumber(settings, key + QStringLiteral("intensity"), light.intensity, 0, maxIntensity));
        light.enabled = settings.value(key + QStringLiteral("enabled"), light.enabled).toBool();
        if (preset == 2) {
            light.rotationDegrees = float(readNumber(settings, key + QStringLiteral("rotationDegrees"), 0, -180, 180));
            light.size = {
                readNumber(settings, key + QStringLiteral("width"), light.size.width(), minPanelSize, maxPanelSize),
                readNumber(settings, key + QStringLiteral("height"), light.size.height(), minPanelSize, maxPanelSize)
            };
        }
    }
    return lights;
}

void writeSceneLights(QSettings &settings, int preset, const QString &path, const SceneLights &lights) {
    for (size_t i = 0; i < lights.size(); ++i) {
        const auto &light = lights[i];
        const QString key = path + QString::number(i) + QLatin1Char('/');
        settings.setValue(key + QStringLiteral("x"), light.offset.x());
        settings.setValue(key + QStringLiteral("y"), light.offset.y());
        settings.setValue(key + QStringLiteral("z"), light.offset.z());
        settings.setValue(key + QStringLiteral("color"), light.color);
        settings.setValue(key + QStringLiteral("intensity"), light.intensity);
        settings.setValue(key + QStringLiteral("enabled"), light.enabled);
        if (preset == 2) {
            settings.setValue(key + QStringLiteral("rotationDegrees"), light.rotationDegrees);
            settings.setValue(key + QStringLiteral("width"), light.size.width());
            settings.setValue(key + QStringLiteral("height"), light.size.height());
        }
    }
}

} // namespace

SceneLights loadSceneLights(QSettings &settings, int preset) {
    return readSceneLights(settings, preset, activeLightsPath(preset));
}

void saveSceneLights(QSettings &settings, int preset, const SceneLights &lights) {
    writeSceneLights(settings, preset, activeLightsPath(preset), lights);
}

void editSceneLights(QMainWindow *window, CadViewport *viewport) {
    const int preset = viewport->lightingPreset();
    const auto original = viewport->sceneLights();
    auto lights = original;
    const QStringList presets{QStringLiteral("Studio"), QStringLiteral("Morbida"), QStringLiteral("Ispezione")};
    const bool rectangular = preset == 2;
    FunctionDialogPanel dialog(window);
    dialog.setObjectName(QStringLiteral("sceneLightingDialog"));
    dialog.setSizeIdentity(QStringLiteral("scene-lighting"));
    dialog.setWindowTitle(QStringLiteral("Luci scena — %1").arg(presets.at(preset)));
    auto *form = dialog.createScrollableForm();

    auto *configurations = new QComboBox(&dialog);
    configurations->setObjectName(QStringLiteral("sceneLightConfigurations"));
    configurations->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    configurations->setMinimumContentsLength(18);
    auto *saveAs = new QPushButton(QStringLiteral("Salva con nome…"), &dialog);
    saveAs->setObjectName(QStringLiteral("sceneLightSaveAs"));
    form->addRow(QStringLiteral("Configurazioni salvate"), configurations);
    form->addRow(saveAs);
    const auto refreshConfigurations = [&](const QString &selected = {}) {
        QSettings settings;
        configurations->clear();
        configurations->addItem(QStringLiteral("Scegli una configurazione"));
        for (const auto &name : savedLightNames(settings, preset)) configurations->addItem(name, name);
        configurations->setCurrentIndex(qMax(0, configurations->findData(selected)));
    };
    refreshConfigurations();

    auto *choice = new QComboBox(&dialog);
    choice->setObjectName(QStringLiteral("sceneLightChoice"));
    choice->addItems(rectangular ? QStringList{QStringLiteral("Pannello 1"), QStringLiteral("Pannello 2")}
                                : QStringList{QStringLiteral("Principale"), QStringLiteral("Riempimento")});
    auto *enabled = new QCheckBox(QStringLiteral("Accesa"), &dialog);
    enabled->setObjectName(QStringLiteral("sceneLightEnabled"));
    form->addRow(QStringLiteral("Luce"), choice);
    form->addRow(enabled);

    const QString units = QStringLiteral(" × raggio");
    const auto spin = [&](QString name, double min, double max, double step, const QString &suffix) {
        auto *box = new QDoubleSpinBox(&dialog);
        box->setObjectName(std::move(name));
        box->setDecimals(2);
        box->setRange(min, max);
        box->setSingleStep(step);
        box->setSuffix(suffix);
        return box;
    };
    auto *x = spin(QStringLiteral("sceneLightX"), -maxOffset, maxOffset, .1, units);
    auto *y = spin(QStringLiteral("sceneLightY"), -maxOffset, maxOffset, .1, units);
    auto *z = spin(QStringLiteral("sceneLightZ"), -maxOffset, maxOffset, .1, units);
    auto *positionHint = new QLabel(QStringLiteral("Dal centro della scena. X a destra, Y in alto, Z verso chi guarda."), &dialog);
    positionHint->setWordWrap(true);
    form->addRow(QStringLiteral("X"), x);
    form->addRow(QStringLiteral("Y"), y);
    form->addRow(QStringLiteral("Z"), z);
    form->addRow(positionHint);
    auto *intensity = spin(QStringLiteral("sceneLightIntensity"), 0, maxIntensity * 100, 5, QStringLiteral(" %"));
    auto *color = new QPushButton(&dialog);
    color->setObjectName(QStringLiteral("sceneLightColor"));
    form->addRow(QStringLiteral("Intensità"), intensity);
    form->addRow(QStringLiteral("Colore"), color);
    auto *width = spin(QStringLiteral("sceneLightWidth"), minPanelSize, maxPanelSize, .1, units);
    auto *height = spin(QStringLiteral("sceneLightHeight"), minPanelSize, maxPanelSize, .1, units);
    QDoubleSpinBox *rotation = nullptr;
    if (rectangular) {
        rotation = spin(QStringLiteral("sceneLightRotation"), -180, 180, 1, QStringLiteral("°"));
        rotation->setWrapping(true);
        rotation->setToolTip(QStringLiteral("Ruota il pannello attorno al suo centro nel piano della vista. "
                                            "Gli angoli positivi sono antiorari."));
        form->addRow(QStringLiteral("Larghezza pannello"), width);
        form->addRow(QStringLiteral("Altezza pannello"), height);
        form->addRow(QStringLiteral("Rotazione pannello"), rotation);
    } else {
        width->hide();
        height->hide();
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto *reset = buttons->addButton(QStringLiteral("Ripristina preset"), QDialogButtonBox::ResetRole);
    form->addRow(buttons);
    const auto current = [&]() -> SceneLight & { return lights[size_t(choice->currentIndex())]; };
    const auto preview = [&] {
        if (viewport->lightingPreset() == preset) viewport->setSceneLights(lights);
    };
    const auto refresh = [&] {
        const auto &light = current();
        const QSignalBlocker a(enabled), b(x), c(y), d(z), e(intensity), f(width), g(height);
        enabled->setChecked(light.enabled);
        x->setValue(light.offset.x());
        y->setValue(light.offset.y());
        z->setValue(light.offset.z());
        intensity->setValue(light.intensity * 100);
        color->setText(light.color.name().toUpper());
        color->setStyleSheet(QStringLiteral("background-color: %1; color: %2;")
            .arg(light.color.name(), light.color.lightness() > 128 ? QStringLiteral("#111") : QStringLiteral("#fff")));
        if (rectangular) {
            width->setValue(light.size.width());
            height->setValue(light.size.height());
            const QSignalBlocker blockRotation(rotation);
            rotation->setValue(light.rotationDegrees);
        }
    };
    QObject::connect(configurations, &QComboBox::activated, &dialog, [&](int index) {
        if (index <= 0) return;
        QSettings settings;
        const auto path = configurationPath(preset, configurations->itemText(index));
        if (!settings.contains(path + QStringLiteral("name"))) return;
        lights = readSceneLights(settings, preset, path);
        refresh();
        preview();
    });
    QObject::connect(saveAs, &QPushButton::clicked, &dialog, [&] {
        bool accepted = false;
        const QString selected = configurations->currentIndex() > 0 ? configurations->currentText() : QString();
        const auto name = QInputDialog::getText(&dialog, QStringLiteral("Salva configurazione luci"),
            QStringLiteral("Nome"), QLineEdit::Normal, selected, &accepted).trimmed().normalized(QString::NormalizationForm_C);
        if (!accepted) return;
        if (name.isEmpty() || name.size() > 80) {
            QMessageBox::warning(&dialog, QStringLiteral("Configurazione luci"),
                                 QStringLiteral("Inserisci un nome da 1 a 80 caratteri."));
            return;
        }
        QSettings settings;
        const auto path = configurationPath(preset, name);
        const auto nameKey = path + QStringLiteral("name");
        if (settings.contains(nameKey)) {
            QMessageBox overwrite(QMessageBox::Question, QStringLiteral("Configurazione luci"),
                QStringLiteral("Sostituire la configurazione «%1» con le luci correnti?").arg(name),
                QMessageBox::Yes | QMessageBox::No, &dialog);
            overwrite.setTextFormat(Qt::PlainText);
            overwrite.setDefaultButton(QMessageBox::No);
            if (overwrite.exec() != QMessageBox::Yes) return;
        }
        writeSceneLights(settings, preset, path, lights);
        settings.setValue(nameKey, name);
        settings.sync();
        if (settings.status() != QSettings::NoError) {
            QMessageBox::warning(&dialog, QStringLiteral("Configurazione luci"),
                                 QStringLiteral("Impossibile salvare la configurazione."));
            return;
        }
        refreshConfigurations(name);
    });
    const auto selectGuide = [&] {
        viewport->setProperty("sceneLightGuideIndex", choice->currentIndex());
        viewport->update();
    };
    QObject::connect(choice, &QComboBox::currentIndexChanged, &dialog, [&] {
        refresh();
        selectGuide();
    });
    QObject::connect(enabled, &QCheckBox::toggled, &dialog, [&](bool on) { current().enabled = on; preview(); });
    const std::array<QDoubleSpinBox *, 3> positions{x, y, z};
    for (int axis = 0; axis < 3; ++axis)
        QObject::connect(positions[size_t(axis)], &QDoubleSpinBox::valueChanged, &dialog, [&, axis](double value) {
            current().offset[axis] = float(value);
            preview();
        });
    QObject::connect(intensity, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        current().intensity = float(value / 100);
        preview();
    });
    QObject::connect(width, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        current().size.setWidth(value);
        preview();
    });
    QObject::connect(height, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        current().size.setHeight(value);
        preview();
    });
    if (rotation) {
        QObject::connect(rotation, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
            current().rotationDegrees = float(value);
            preview();
        });
    }
    QObject::connect(color, &QPushButton::clicked, &dialog, [&] {
        const QColor selected = QColorDialog::getColor(current().color, &dialog, QStringLiteral("Colore luce"));
        if (!selected.isValid()) return;
        current().color = selected;
        refresh();
        preview();
    });
    QObject::connect(reset, &QPushButton::clicked, &dialog, [&] {
        lights = defaultSceneLights(preset);
        configurations->setCurrentIndex(0);
        refresh();
        preview();
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    const bool saved = runFunctionPanel(window, viewport, dialog, form, buttons, [&] {
        QSettings settings;
        saveSceneLights(settings, preset, lights);
        settings.setValue(QStringLiteral("interface/lighting"), viewport->lightingPreset());
        settings.sync();
        return settings.status() == QSettings::NoError ? QString()
            : QStringLiteral("Impossibile salvare le impostazioni delle luci.");
    }, selectGuide);
    viewport->setProperty("sceneLightGuideIndex", QVariant());
    if (!saved && viewport->lightingPreset() == preset) viewport->setSceneLights(original);
    else viewport->update();
}

} // namespace ForgeCad

#include "cad_icons.h"
#include "cad_render_material_preview.h"
#include "cad_menu.h"
#include "cad_datum.h"
#include "cad_expression.h"
#include "forgeCad2026_dialogs.h"
#include "forgeCad2026_dialogs_common.h"
#include "forgeCad2026_viewport.h"

#include <QColorDialog>
#include <QCheckBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QFormLayout>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSaveFile>

namespace ForgeCad::Gui {
namespace {
RenderMaterial presetMaterial(RenderMaterial::Preset preset) {
    switch (preset) {
    case RenderMaterial::PolishedSteel: return {QColor(199, 202, 205), 1.0, .10, 1.0, preset};
    case RenderMaterial::SatinAluminum: return {QColor(234, 237, 241), 1.0, .38, 1.0, preset};
    case RenderMaterial::Plastic: return {QColor(56, 106, 170), 0.0, .34, 1.0, preset};
    case RenderMaterial::Transparent: return {QColor(169, 209, 224), 0.0, .16, .32, preset};
    case RenderMaterial::Custom: return {};
    }
    return {};
}

void editRenderMaterials(CadViewport *viewport, QAction *render, RenderImageValidator validate, bool floor = false) {
    auto *window = qobject_cast<QMainWindow *>(viewport->parentWidget());
    if (!window || !validate || viewport->documentReadOnly()) return;
    auto bodies = floor ? QVector<ModelBody>{} : viewport->modelBodies();
    auto assets = viewport->renderAssets();
    FunctionDialogPanel dialog(window);
    dialog.setObjectName(floor ? QStringLiteral("renderFloorDialog") : QStringLiteral("renderMaterialDialog"));
    dialog.setSizeIdentity(floor ? QStringLiteral("render-floor") : QStringLiteral("render-materials"));
    dialog.setWindowTitle(floor ? QStringLiteral("Pavimento") : QStringLiteral("Materiali dei corpi"));
    auto *form = dialog.createScrollableForm();
    QComboBox *body = nullptr;
    QPushButton *pick = nullptr;
    QCheckBox *shadowsOnPhoto = nullptr;
    if (floor) {
        auto *enabled = new QCheckBox(QStringLiteral("Mostra pavimento e ombre"), &dialog);
        enabled->setObjectName(QStringLiteral("renderFloorEnabled"));
        enabled->setChecked(assets.floor);
        form->addRow(enabled);
        QObject::connect(enabled, &QCheckBox::toggled, &dialog, [&](bool on) {
            assets.floor = on;
            viewport->previewRenderAssets(assets);
        });
        shadowsOnPhoto = new QCheckBox(QStringLiteral("Solo ombre sulla foto di sfondo"), &dialog);
        shadowsOnPhoto->setObjectName(QStringLiteral("renderFloorShadowsOnPhoto"));
        shadowsOnPhoto->setChecked(assets.floorShadowsOnPhoto);
        shadowsOnPhoto->setToolTip(QStringLiteral("Modificare il materiale rende visibile il pavimento anche sulla foto."));
        form->addRow(shadowsOnPhoto);
        QObject::connect(shadowsOnPhoto, &QCheckBox::toggled, &dialog, [&](bool on) {
            assets.floorShadowsOnPhoto = on;
            viewport->previewRenderAssets(assets);
        });
    } else {
        body = new QComboBox(&dialog);
        body->setObjectName(QStringLiteral("renderMaterialBody"));
        for (int index : viewport->storyboardBodyIndices(viewport->storyboardRoots()))
            body->addItem(bodies.at(index).name, index);
        if (body->count() == 0) return;
        const auto selected = viewport->selection();
        if (selected.kind == SceneObjectKind::Extrusion)
            body->setCurrentIndex(qMax(0, body->findData(viewport->modelBodyIndexForFeature(selected.index))));
        form->addRow(QStringLiteral("Corpo"), body);
        pick = new QPushButton(QStringLiteral("Scegli nella vista"), &dialog);
        pick->setObjectName(QStringLiteral("pickRenderMaterialBody"));
        pick->setCheckable(true);
        form->addRow(pick);
        auto *pickStatus = new QLabel(&dialog);
        pickStatus->setWordWrap(true);
        pickStatus->hide();
        form->addRow(pickStatus);
        const auto showPickStatus = [pickStatus](const QString &message) {
            pickStatus->setText(message);
            pickStatus->setVisible(!message.isEmpty());
        };
        QObject::connect(pick, &QPushButton::clicked, &dialog, [=](bool enabled) {
            if (!enabled) {
                viewport->cancelReferencePick();
                showPickStatus({});
                return;
            }
            const auto error = viewport->beginReferencePick(DatumRoleFace, -1);
            if (!error.isEmpty()) {
                pick->setChecked(false);
                showPickStatus(error);
                return;
            }
            showPickStatus(QStringLiteral("Clicca una faccia del corpo. Esc annulla la scelta."));
            viewport->setReferencePickCallback([=](bool accepted, GeometryRef reference) {
                pick->setChecked(false);
                showPickStatus({});
                if (!accepted) return;
                const int row = body->findData(viewport->modelBodyIndexForFeature(reference.index));
                if (row >= 0) body->setCurrentIndex(row);
                else showPickStatus(QStringLiteral("Il corpo scelto non compare in Corpi."));
            });
        });
    }
    auto *preset = new QComboBox(&dialog);
    preset->setObjectName(QStringLiteral("renderMaterialPreset"));
    preset->addItems({QStringLiteral("Personalizzato"), QStringLiteral("Acciaio lucidato"),
                      QStringLiteral("Alluminio satinato"), QStringLiteral("Plastica"), QStringLiteral("Trasparente")});
    form->addRow(QStringLiteral("Materiale"), preset);
    auto *color = new QPushButton(&dialog);
    color->setObjectName(QStringLiteral("renderMaterialColor"));
    form->addRow(QStringLiteral("Colore"), color);
    const auto percent = [&](const QString &label, const char *name) {
        auto *spin = new QDoubleSpinBox(&dialog);
        spin->setObjectName(QLatin1String(name));
        spin->setRange(0, 100);
        spin->setDecimals(2);
        spin->setSuffix(QStringLiteral(" %"));
        form->addRow(label, spin);
        return spin;
    };
    auto *metallic = percent(QStringLiteral("Metallicità"), "renderMaterialMetallic");
    auto *roughness = percent(QStringLiteral("Rugosità"), "renderMaterialRoughness");
    auto *transparent = percent(QStringLiteral("Trasparenza"), "renderMaterialTransparency");
    auto *ior = new QDoubleSpinBox(&dialog);
    ior->setObjectName(QStringLiteral("renderMaterialIor"));
    ior->setRange(RenderMaterial::minIor, RenderMaterial::maxIor);
    ior->setDecimals(3);
    ior->setSingleStep(.01);
    ior->setKeyboardTracking(false);
    ior->setToolTip(QStringLiteral("Indice rispetto all’aria. A 1 il raggio non devia. "
                                    "Il valore 1,5 è tipico del vetro comune."));
    form->addRow(QStringLiteral("Indice di rifrazione (IOR)"), ior);
    auto *textureControls = new QHBoxLayout;
    auto *textureName = new QLabel(&dialog);
    textureName->setTextFormat(Qt::PlainText);
    textureName->setWordWrap(true);
    auto *chooseTexture = new QPushButton(QStringLiteral("Carica…"), &dialog);
    chooseTexture->setObjectName(QStringLiteral("renderMaterialTextureChoose"));
    auto *clearTexture = new QPushButton(QStringLiteral("Rimuovi"), &dialog);
    textureControls->addWidget(textureName, 1);
    textureControls->addWidget(chooseTexture);
    textureControls->addWidget(clearTexture);
    form->addRow(QStringLiteral("Texture colore"), textureControls);
    auto *repeatTexture = new QDoubleSpinBox(&dialog);
    repeatTexture->setObjectName(QStringLiteral("renderMaterialTextureRepeat"));
    repeatTexture->setRange(.01, 100);
    repeatTexture->setSingleStep(.25);
    form->addRow(QStringLiteral("Ripetizioni texture"), repeatTexture);
    const double lengthUnit = millimetersPerUnit(viewport->lengthUnit());
    auto *displacement = new QDoubleSpinBox(&dialog);
    displacement->setObjectName(QStringLiteral("renderMaterialDisplacement"));
    displacement->setDecimals(4);
    displacement->setRange(0, RenderTexture::maxDisplacement / lengthUnit);
    displacement->setSingleStep(.1);
    displacement->setKeyboardTracking(false);
    displacement->setSuffix(QStringLiteral(" ") + lengthUnitSymbol(viewport->lengthUnit()));
    displacement->setToolTip(QStringLiteral("Altezza del rilievo dalla texture colore. Nero verso l’interno, "
                                             "grigio medio neutro, bianco verso l’esterno."));
    form->addRow(QStringLiteral("Displacement"), displacement);
    if (floor) {
        const double unit = millimetersPerUnit(viewport->lengthUnit());
        const QString suffix = QStringLiteral(" ") + lengthUnitSymbol(viewport->lengthUnit());
        std::array<QDoubleSpinBox *, 3> rotations;
        for (int axis = 0; axis < 3; ++axis) {
            const QChar name = QLatin1Char("XYZ"[axis]);
            auto *offset = new QDoubleSpinBox(&dialog);
            offset->setObjectName(QStringLiteral("renderFloorOffset%1").arg(name));
            offset->setDecimals(4);
            offset->setRange(-1e9, 1e9);
            offset->setSuffix(suffix);
            offset->setValue(assets.floorOffset[axis] / unit);
            form->addRow(QStringLiteral("Spostamento %1").arg(name), offset);
            QObject::connect(offset, &QDoubleSpinBox::valueChanged, &dialog, [&, axis, unit](double value) {
                assets.floorOffset[axis] = float(value * unit);
                viewport->previewRenderAssets(assets);
            });
        }
        for (int axis = 0; axis < 3; ++axis) {
            const QChar name = QLatin1Char("XYZ"[axis]);
            auto *angle = new QDoubleSpinBox(&dialog);
            rotations[size_t(axis)] = angle;
            angle->setObjectName(QStringLiteral("renderFloorRotation%1").arg(name));
            angle->setRange(-360, 360);
            angle->setWrapping(true);
            angle->setSuffix(QStringLiteral("°"));
            angle->setValue(assets.floorRotation[axis]);
            form->addRow(QStringLiteral("Rotazione %1").arg(name), angle);
            QObject::connect(angle, &QDoubleSpinBox::valueChanged, &dialog, [&, axis](double value) {
                assets.floorRotation[axis] = float(value);
                viewport->previewRenderAssets(assets);
            });
        }
        auto *up = new QHBoxLayout;
        for (const bool yUp : {false, true}) {
            auto *axis = new QPushButton(yUp ? QStringLiteral("Y verso l’alto") : QStringLiteral("Z verso l’alto"), &dialog);
            axis->setObjectName(yUp ? QStringLiteral("renderFloorYUp") : QStringLiteral("renderFloorZUp"));
            up->addWidget(axis);
            QObject::connect(axis, &QPushButton::clicked, &dialog, [&, yUp, rotations] {
                assets.floorRotation = {yUp ? -90.f : 0.f, 0, 0};
                for (int i = 0; i < 3; ++i) {
                    const QSignalBlocker blocker(rotations[size_t(i)]);
                    rotations[size_t(i)]->setValue(assets.floorRotation[i]);
                }
                viewport->previewRenderAssets(assets);
            });
        }
        form->addRow(QStringLiteral("Asse verticale"), up);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);

    const auto current = [&]() -> RenderMaterial & {
        return floor ? assets.floorMaterial : bodies[body->currentData().toInt()].renderMaterial;
    };
    const auto baseColor = [&]() {
        return current().color.isValid() ? current().color : viewport->modelBodyMeshColor(body->currentData().toInt());
    };
    const auto refresh = [&] {
        const QSignalBlocker a(preset), b(metallic), c(roughness), d(transparent), e(repeatTexture), f(displacement), g(ior);
        const auto &m = current();
        preset->setCurrentIndex(m.preset);
        metallic->setValue(100 * m.metallic);
        roughness->setValue(100 * m.roughness);
        transparent->setValue(100 * (1 - m.opacity));
        ior->setValue(m.ior);
        const bool textured = !m.texture.image.isEmpty();
        textureName->setText(textured ? m.texture.name : QStringLiteral("Nessuna"));
        clearTexture->setEnabled(textured);
        repeatTexture->setEnabled(textured);
        repeatTexture->setValue(m.texture.repeat);
        displacement->setEnabled(textured);
        displacement->setValue(m.texture.displacement / lengthUnit);
        const QColor display = baseColor();
        color->setText(display.name().toUpper());
        color->setStyleSheet(QStringLiteral("background: %1; color: %2").arg(display.name(),
            display.lightness() > 128 ? QStringLiteral("#111") : QStringLiteral("#fff")));
    };
    const auto preview = [&] {
        if (floor) {
            const QSignalBlocker blocker(shadowsOnPhoto);
            shadowsOnPhoto->setChecked(false);
            assets.floorShadowsOnPhoto = false;
            viewport->previewRenderAssets(assets);
        } else viewport->previewRenderMaterials(bodies);
    };
    if (body) QObject::connect(body, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(preset, &QComboBox::activated, &dialog, [&](int index) {
        if (index == RenderMaterial::Custom) current().preset = RenderMaterial::Custom;
        else {
            auto texture = std::move(current().texture);
            current() = presetMaterial(RenderMaterial::Preset(index));
            current().texture = std::move(texture);
        }
        refresh();
        preview();
    });
    QObject::connect(color, &QPushButton::clicked, &dialog, [&] {
        const auto value = QColorDialog::getColor(baseColor(), &dialog, QStringLiteral("Colore del materiale"));
        if (!value.isValid()) return;
        current().color = value;
        refresh();
        preview();
    });
    QObject::connect(chooseTexture, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getOpenFileName(&dialog, QStringLiteral("Carica texture colore"), {},
            QStringLiteral("Immagini (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(&dialog, QStringLiteral("Texture colore"), file.errorString());
            return;
        }
        auto bytes = file.read(RenderSceneAssets::maxAssetBytes + 1);
        const auto error = validate(bytes, false);
        if (!error.isEmpty()) {
            QMessageBox::warning(&dialog, QStringLiteral("Texture colore"), error);
            return;
        }
        current().texture.image = std::move(bytes);
        current().texture.name = QFileInfo(path).fileName();
        refresh();
        preview();
    });
    QObject::connect(clearTexture, &QPushButton::clicked, &dialog, [&] {
        current().texture = {};
        refresh();
        preview();
    });
    QObject::connect(repeatTexture, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        current().texture.repeat = float(value);
        preview();
    });
    QObject::connect(displacement, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        current().texture.displacement = qMin(RenderTexture::maxDisplacement, float(value * lengthUnit));
        preview();
    });
    QObject::connect(metallic, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) { current().metallic = value / 100; preview(); });
    QObject::connect(roughness, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) { current().roughness = value / 100; preview(); });
    QObject::connect(transparent, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) { current().opacity = 1 - value / 100; preview(); });
    QObject::connect(ior, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) { current().ior = value; preview(); });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    const bool wasRendering = render->isChecked();
    render->setChecked(true);
    const bool applied = runFunctionPanel(window, viewport, dialog, form, buttons, [&] {
        if (!floor) return viewport->setRenderMaterials(bodies);
        assets.lights = viewport->renderAssets().lights;
        viewport->setRenderAssets(assets);
        return QString();
    });
    if (floor) viewport->previewRenderAssets(std::nullopt);
    else {
        if (pick->isChecked()) viewport->cancelReferencePick();
        viewport->setReferencePickCallback({});
        viewport->previewRenderMaterials({});
    }
    if (!applied) render->setChecked(wasRendering);
}
void editRenderImages(CadViewport *viewport, QAction *render, RenderImageValidator validate) {
    auto *window = qobject_cast<QMainWindow *>(viewport->parentWidget());
    if (!window || !validate || viewport->documentReadOnly()) return;
    viewport->loadLinkedEnvironment();
    auto assets = viewport->renderAssets();
    FunctionDialogPanel dialog(window);
    dialog.setObjectName(QStringLiteral("renderSceneImagesDialog"));
    dialog.setWindowTitle(QStringLiteral("Sfondo e HDRI"));
    dialog.setSizeIdentity(QStringLiteral("render-scene-images"));
    auto *form = dialog.createScrollableForm();
    auto *intensity = new QDoubleSpinBox(&dialog);
    intensity->setObjectName(QStringLiteral("renderHdriIntensity"));
    intensity->setDecimals(1);
    intensity->setSuffix(QStringLiteral(" %"));
    intensity->setRange(0, 100 * RenderSceneAssets::maxEnvironmentIntensity);
    intensity->setSingleStep(5);
    intensity->setValue(100 * assets.environmentIntensity);
    QObject::connect(intensity, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        assets.environmentIntensity = float(value / 100);
    });
    auto *embed = new QCheckBox(QStringLiteral("Incorpora HDRI nel documento"), &dialog);
    embed->setObjectName(QStringLiteral("embedRenderHdri"));
    embed->setChecked(assets.environmentLink.isEmpty() && !assets.environment.isEmpty());
    embed->setToolTip(QStringLiteral("Disattiva per collegare il file esterno e ridurre la dimensione del documento."));
    const auto addImage = [&](bool environment) {
        auto *row = new QWidget(&dialog);
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *name = new QLabel(row);
        name->setWordWrap(true);
        name->setTextFormat(Qt::PlainText);
        auto *choose = new QPushButton(QStringLiteral("Carica…"), row);
        choose->setObjectName(environment ? QStringLiteral("chooseRenderHdri") : QStringLiteral("chooseRenderBackground"));
        auto *clear = new QPushButton(QStringLiteral("Rimuovi"), row);
        layout->addWidget(name, 1);
        layout->addWidget(choose);
        layout->addWidget(clear);
        form->addRow(environment ? QStringLiteral("HDRI riflessi") : QStringLiteral("Immagine di sfondo"), row);
        auto &data = environment ? assets.environment : assets.background;
        auto &filename = environment ? assets.environmentName : assets.backgroundName;
        const auto refresh = [name, clear, intensity, environment, embed, &assets, &data, &filename] {
            const bool missing = environment && !assets.environmentLink.isEmpty() && data.isEmpty();
            name->setText(missing ? QStringLiteral("HDRI non disponibile. Ricarica %1").arg(filename)
                                  : data.isEmpty() ? QStringLiteral("Studio") : filename);
            clear->setEnabled(missing || !data.isEmpty());
            if (environment) {
                name->setToolTip(assets.environmentLink);
                intensity->setEnabled(!data.isEmpty());
                embed->setEnabled(!missing);
            }
        };
        QObject::connect(choose, &QPushButton::clicked, &dialog, [&, environment, refresh] {
            const QString filter = environment ? QStringLiteral("Panorami HDRI (*.hdr *.exr)")
                : QStringLiteral("Immagini (*.png *.jpg *.jpeg *.webp *.bmp)");
            const auto path = QFileDialog::getOpenFileName(&dialog, environment ? QStringLiteral("Carica HDRI")
                : QStringLiteral("Carica immagine di sfondo"), {}, filter);
            if (path.isEmpty()) return;
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                QMessageBox::warning(&dialog, QStringLiteral("Immagine di scena"), file.errorString());
                return;
            }
            const auto loaded = file.read(RenderSceneAssets::maxAssetBytes + 1);
            const auto error = validate(loaded, environment);
            if (!error.isEmpty()) {
                QMessageBox::warning(&dialog, QStringLiteral("Immagine di scena"), error);
                return;
            }
            if (environment) assets.environmentLink = QFileInfo(path).absoluteFilePath();
            data = loaded;
            filename = QFileInfo(path).fileName();
            refresh();
        });
        QObject::connect(clear, &QPushButton::clicked, &dialog, [&data, &filename, &assets, environment, embed, refresh] {
            if (environment) { assets.environmentLink.clear(); embed->setChecked(false); }
            data.clear();
            filename.clear();
            refresh();
        });
        refresh();
    };
    addImage(false);
    addImage(true);
    form->addRow(embed);
    form->addRow(QStringLiteral("Intensità HDRI"), intensity);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (runFunctionPanel(window, viewport, dialog, form, buttons, [&] {
        if (embed->isChecked()) assets.environmentLink.clear();
        else if (!assets.environment.isEmpty() && assets.environmentLink.isEmpty()) {
            // Le vecchie parti conservano solo il nome. Esporta i byte originali alla conferma.
            const auto path = QFileDialog::getSaveFileName(&dialog, QStringLiteral("Salva HDRI esterno"),
                QFileInfo(assets.environmentName).fileName(), QStringLiteral("Panorami HDRI (*.hdr *.exr)"));
            if (path.isEmpty()) return QStringLiteral("Scegli un file esterno oppure mantieni l’HDRI incorporato.");
            if (!path.endsWith(QStringLiteral(".exr"), Qt::CaseInsensitive)
                && !path.endsWith(QStringLiteral(".hdr"), Qt::CaseInsensitive))
                return QStringLiteral("Usa l’estensione .exr o .hdr.");
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(assets.environment) != assets.environment.size()
                || !file.commit()) return file.errorString();
            assets.environmentLink = QFileInfo(path).absoluteFilePath();
            assets.environmentName = QFileInfo(path).fileName();
        }
        viewport->setRenderAssets(assets);
        return QString();
    })) render->setChecked(true);
}
class RenderLightDrag final : public QObject {
public:
    RenderLightDrag(CadViewport *viewport, const QVector<RenderSceneLight> &lights, QComboBox *selection,
                    std::function<void(int, QVector3D)> move)
        : viewport_(viewport), lights_(lights), selection_(selection), move_(std::move(move)) {
        viewport_->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::MouseButtonPress) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() != Qt::LeftButton) return false;
            const auto cursor = mouse->position();
            const auto distance = [&](int index) {
                const auto delta = viewport_->renderLightHandle(lights_.at(index).position) - cursor;
                return QPointF::dotProduct(delta, delta);
            };
            const int selected = selection_->currentIndex();
            int hit = -1;
            double best = 12. * 12.;
            if (selected >= 0 && distance(selected) <= best) {
                hit = selected;
            } else {
                for (int i = 0; i < lights_.size(); ++i) {
                    const double candidate = distance(i);
                    if (candidate < best) {
                        hit = i;
                        best = candidate;
                    }
                }
            }
            if (hit < 0) return false;
            selection_->setCurrentIndex(hit);
            dragging_ = true;
            paintedPosition_ = viewport_->renderLightHandle(lights_.at(hit).position);
            mouseStart_ = cursor;
            worldStart_ = lights_.at(hit).position;
            return true;
        }
        if (!dragging_) return false;
        if (event->type() == QEvent::MouseButtonRelease
            && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
            dragging_ = false;
            return true;
        }
        if (event->type() != QEvent::MouseMove) return false;
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const int index = selection_->currentIndex();
        if (index >= 0 && mouse->buttons().testFlag(Qt::LeftButton)) {
            const auto cursor = mouse->position();
            const auto source = viewport_->renderLightHandle(worldStart_, false);
            // Se la sorgente parte fuori campo, al primo movimento rientra dal suo indicatore sul bordo.
            move_(index, viewport_->translateRenderLight(worldStart_, cursor - mouseStart_ + paintedPosition_ - source));
        }
        return true;
    }

private:
    CadViewport *viewport_;
    const QVector<RenderSceneLight> &lights_;
    QComboBox *selection_;
    std::function<void(int, QVector3D)> move_;
    bool dragging_ = false;
    QPointF mouseStart_, paintedPosition_;
    QVector3D worldStart_;
};

void editRenderLights(CadViewport *viewport, QAction *render) {
    auto *window = qobject_cast<QMainWindow *>(viewport->parentWidget());
    if (!window || viewport->documentReadOnly()) return;
    const bool wasRendering = render->isChecked();
    render->setChecked(true);
    viewport->initializeRenderLighting();
    auto assets = viewport->renderAssets();
    if (!assets.lights) return;
    auto &lights = *assets.lights;

    FunctionDialogPanel dialog(window);
    dialog.setObjectName(QStringLiteral("renderLightsDialog"));
    dialog.setSizeIdentity(QStringLiteral("render-lights"));
    dialog.setWindowTitle(QStringLiteral("Luci di scena"));
    auto *form = dialog.createScrollableForm();
    auto *selection = new QComboBox(&dialog);
    selection->setObjectName(QStringLiteral("renderLightSelector"));
    for (const auto &light : lights) selection->addItem(light.name);
    form->addRow(QStringLiteral("Lampada"), selection);

    auto *actions = new QHBoxLayout;
    auto *add = new QPushButton(QStringLiteral("Aggiungi…"), &dialog);
    auto *kind = new CadMenu(add);
    add->setMenu(kind);
    auto *remove = new QPushButton(QStringLiteral("Rimuovi"), &dialog);
    remove->setObjectName(QStringLiteral("removeRenderLight"));
    actions->addWidget(add);
    actions->addWidget(remove);
    form->addRow(actions);

    auto *name = new QLineEdit(&dialog);
    name->setMaxLength(1024);
    auto *enabled = new QCheckBox(QStringLiteral("Accesa"), &dialog);
    auto *color = new QPushButton(&dialog);
    auto *strength = new QDoubleSpinBox(&dialog);
    strength->setObjectName(QStringLiteral("renderLightIntensity"));
    strength->setRange(0, 100. * RenderSceneLight::maxIntensity);
    strength->setSuffix(QStringLiteral(" %"));
    form->addRow(QStringLiteral("Nome"), name);
    form->addRow(enabled);
    form->addRow(QStringLiteral("Intensità"), strength);
    form->addRow(QStringLiteral("Colore"), color);

    const double unit = millimetersPerUnit(viewport->lengthUnit());
    const QString suffix = QStringLiteral(" ") + lengthUnitSymbol(viewport->lengthUnit());
    const auto distance = [&](double minimum) {
        auto *spin = new QDoubleSpinBox(&dialog);
        spin->setDecimals(4);
        spin->setRange(minimum, 1.e9);
        spin->setSuffix(suffix);
        return spin;
    };
    auto *position = new QWidget(&dialog);
    auto *coordinates = new QHBoxLayout(position);
    coordinates->setContentsMargins(0, 0, 0, 0);
    std::array<QDoubleSpinBox *, 3> axes;
    for (int axis = 0; axis < 3; ++axis) {
        const auto letter = QString(QChar::fromLatin1("XYZ"[axis]));
        axes[axis] = distance(-1.e9);
        axes[axis]->setObjectName(QStringLiteral("renderLightPosition") + letter);
        axes[axis]->setPrefix(letter + QStringLiteral(" "));
        coordinates->addWidget(axes[axis], 1);
    }
    form->addRow(QStringLiteral("Posizione"), position);
    auto *width = distance(.0001);
    auto *height = distance(.0001);
    form->addRow(QStringLiteral("Larghezza pannello"), width);
    form->addRow(QStringLiteral("Altezza pannello"), height);
    auto *hint = new QLabel(QStringLiteral("Trascina un indicatore nel viewport per spostare la lampada."), &dialog);
    hint->setWordWrap(true);
    form->addRow(hint);

    const auto current = [&]() -> RenderSceneLight * {
        return selection->currentIndex() < 0 ? nullptr : &lights[selection->currentIndex()];
    };
    const auto preview = [&] {
        viewport->setProperty("renderLightGuideIndex", selection->currentIndex());
        viewport->previewRenderAssets(assets);
    };
    const auto syncPosition = [&](const RenderSceneLight &light) {
        for (int axis = 0; axis < 3; ++axis) {
            const QSignalBlocker blocked(axes[axis]);
            axes[axis]->setValue(light.position[axis] / unit);
        }
    };
    const auto syncColor = [&](const RenderSceneLight &light) {
        color->setText(light.color.name(QColor::HexRgb).toUpper());
    };
    const auto refresh = [&] {
        const auto *light = current();
        for (QWidget *widget : std::initializer_list<QWidget *>{name, enabled, color, strength, position, remove})
            widget->setEnabled(light != nullptr);
        const bool panel = light && light->isArea();
        form->setRowVisible(width, panel);
        form->setRowVisible(height, panel);
        add->setEnabled(lights.size() < RenderSceneAssets::maxLights);
        if (light) {
            const QSignalBlocker first(name), second(enabled), third(strength), fourth(width), fifth(height);
            name->setText(light->name);
            enabled->setChecked(light->enabled);
            strength->setValue(100. * light->intensity);
            syncPosition(*light);
            syncColor(*light);
            if (panel) {
                width->setValue(light->size.x() / unit);
                height->setValue(light->size.y() / unit);
            }
        }
        preview();
    };

    QObject::connect(selection, &QComboBox::currentIndexChanged, &dialog, refresh);
    const auto addKind = [&](const QString &label, bool fill, bool area) {
        QObject::connect(kind->addAction(label), &QAction::triggered, &dialog, [&, fill, area] {
            if (lights.size() >= RenderSceneAssets::maxLights) return;
            lights.append(viewport->newRenderLight(fill, area));
            selection->addItem(lights.last().name);
            selection->setCurrentIndex(int(lights.size()) - 1);
        });
    };
    addKind(QStringLiteral("Luce puntiforme"), false, false);
    addKind(QStringLiteral("Luce di riempimento"), true, false);
    addKind(QStringLiteral("Pannello luminoso"), false, true);
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        const int index = selection->currentIndex();
        if (index < 0) return;
        const QSignalBlocker blocked(selection);
        lights.removeAt(index);
        selection->removeItem(index);
        selection->setCurrentIndex(qMin(index, int(lights.size()) - 1));
        refresh();
    });
    QObject::connect(name, &QLineEdit::textEdited, &dialog, [&](const QString &text) {
        if (auto *light = current()) {
            light->name = text;
            selection->setItemText(selection->currentIndex(), text);
            preview();
        }
    });
    QObject::connect(enabled, &QCheckBox::toggled, &dialog, [&](bool on) {
        if (auto *light = current()) { light->enabled = on; preview(); }
    });
    QObject::connect(strength, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        if (auto *light = current()) { light->intensity = float(value / 100.); preview(); }
    });
    QObject::connect(color, &QPushButton::clicked, &dialog, [&] {
        if (!current()) return;
        const int index = selection->currentIndex();
        const auto value = QColorDialog::getColor(current()->color, &dialog, QStringLiteral("Colore della luce"));
        if (!value.isValid()) return;
        lights[index].color = value;
        if (selection->currentIndex() == index) syncColor(lights[index]);
        preview();
    });
    for (int axis = 0; axis < 3; ++axis) {
        QObject::connect(axes[axis], &QDoubleSpinBox::valueChanged, &dialog, [&, axis](double value) {
            if (auto *light = current()) { light->position[axis] = float(value * unit); preview(); }
        });
    }
    QObject::connect(width, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        if (auto *light = current()) { light->size.setX(float(value * unit)); preview(); }
    });
    QObject::connect(height, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        if (auto *light = current()) { light->size.setY(float(value * unit)); preview(); }
    });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    const RenderLightDrag drag(viewport, lights, selection, [&](int index, QVector3D position) {
        auto &light = lights[index];
        light.position = position;
        syncPosition(light);
        preview();
    });
    refresh();
    const bool applied = runFunctionPanel(window, viewport, dialog, form, buttons, [&] {
        if (!assets.valid()) return QStringLiteral("Impostazioni delle luci non valide.");
        viewport->setRenderAssets(assets);
        return QString();
    });
    viewport->setProperty("renderLightGuideIndex", {});
    viewport->previewRenderAssets(std::nullopt);
    if (!applied) render->setChecked(wasRendering);
}

} // namespace

QMenu *installCadRenderActions(QMenu *menu, CadViewport *viewport, RenderImageValidator validate) {
    auto *tools = addCadMenu(menu, QStringLiteral("Rendering"));
    tools->setIcon(ForgeCad::commandIcon("renderScene"));
    tools->setObjectName(QStringLiteral("cadRenderingMenu"));
    tools->setEnabled(validate != nullptr);
    auto *render = tools->addAction(QStringLiteral("Vista rendering"));
    render->setIcon(ForgeCad::commandIcon("renderRaster"));
    render->setObjectName(QStringLiteral("bgfxCadRenderAction"));
    render->setCheckable(true);
    render->setStatusTip(QStringLiteral("Ruota la vista con le frecce o con I, J, K e L"));
    QObject::connect(render, &QAction::triggered, viewport, [viewport](bool on) {
        if (on) viewport->setFocus(Qt::ShortcutFocusReason);
    });
    QObject::connect(render, &QAction::toggled, viewport, [viewport](bool on) {
        viewport->setProperty("bgfxRenderScene", on);
        if (on) viewport->initializeRenderLighting();
        viewport->update();
    });
    auto *materials = tools->addAction(QStringLiteral("Materiali dei corpi…"));
    materials->setIcon(ForgeCad::commandIcon("renderMaterials"));
    materials->setObjectName(QStringLiteral("bgfxCadMaterialsAction"));
    QObject::connect(materials, &QAction::triggered, viewport, [viewport, render, validate] { editRenderMaterials(viewport, render, validate); });
    auto *images = tools->addAction(QStringLiteral("Sfondo e HDRI…"));
    images->setIcon(ForgeCad::commandIcon("renderHDRI"));
    images->setObjectName(QStringLiteral("bgfxRenderSceneImagesAction"));
    QObject::connect(images, &QAction::triggered, viewport, [viewport, render, validate] { editRenderImages(viewport, render, validate); });
    auto *lights = tools->addAction(QStringLiteral("Luci di scena…"));
    lights->setIcon(ForgeCad::commandIcon("renderLights"));
    lights->setObjectName(QStringLiteral("bgfxRenderSceneLightsAction"));
    QObject::connect(lights, &QAction::triggered, viewport, [viewport, render] {
        editRenderLights(viewport, render);
    });
    auto *floor = tools->addAction(QStringLiteral("Pavimento…"));
    floor->setIcon(ForgeCad::commandIcon("renderFloor"));
    floor->setObjectName(QStringLiteral("bgfxRenderFloorPoseAction"));
    QObject::connect(floor, &QAction::triggered, viewport, [viewport, render, validate] {
        editRenderMaterials(viewport, render, validate, true);
    });
    tools->addSeparator();
    const auto setting = [&](const QString &text, bool RenderSceneAssets::*value) {
        auto *action = tools->addAction(text);
        action->setCheckable(true);
        action->setChecked(viewport->renderAssets().*value);
        QObject::connect(action, &QAction::toggled, viewport, [viewport, value](bool on) {
            auto assets = viewport->renderAssets();
            assets.*value = on;
            viewport->setRenderAssets(assets);
        });
        return action;
    };
    auto *reflections = setting(QStringLiteral("Ambiente riflesso"), &RenderSceneAssets::reflections);
    reflections->setIcon(ForgeCad::commandIcon("renderReflection"));
    QObject::connect(tools, &QMenu::aboutToShow, viewport, [=] {
        const bool editable = !viewport->documentReadOnly();
        materials->setEnabled(editable && !viewport->storyboardBodyIndices(viewport->storyboardRoots()).isEmpty());
        images->setEnabled(editable);
        lights->setEnabled(editable);
        const QSignalBlocker blocker(reflections);
        reflections->setChecked(viewport->renderAssets().reflections);
        reflections->setEnabled(editable);
        floor->setEnabled(editable);
    });
    return tools;
}
} // namespace ForgeCad::Gui

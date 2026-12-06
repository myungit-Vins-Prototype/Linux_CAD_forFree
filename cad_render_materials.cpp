#include "cad_render_material_preview.h"
#include "cad_menu.h"
#include "cad_scene_lighting.h"
#include "forgeCad2026_dialogs.h"
#include "forgeCad2026_dialogs_common.h"
#include "forgeCad2026_viewport.h"

#include <QColorDialog>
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

void editRenderMaterials(CadViewport *viewport, QAction *render) {
    auto *window = qobject_cast<QMainWindow *>(viewport->parentWidget());
    if (!window || viewport->documentReadOnly()) return;
    auto bodies = viewport->modelBodies();
    FunctionDialogPanel dialog(window);
    dialog.setObjectName(QStringLiteral("renderMaterialDialog"));
    dialog.setSizeIdentity(QStringLiteral("render-materials"));
    dialog.setWindowTitle(QStringLiteral("Materiali dei corpi"));
    auto *form = dialog.createScrollableForm();
    auto *body = new QComboBox(&dialog);
    body->setObjectName(QStringLiteral("renderMaterialBody"));
    for (qsizetype i = 0; i < bodies.size(); ++i) {
        const int tip = viewport->modelBodyTip(int(i));
        if (tip < 0 || !viewport->extrusions().at(tip).forgeBody) continue;
        body->addItem(bodies[i].name, int(i));
    }
    if (body->count() == 0) return;
    const int active = viewport->modelBodyIndexForFeature(viewport->selectedFeatureIndex());
    body->setCurrentIndex(qMax(0, body->findData(active)));
    form->addRow(QStringLiteral("Corpo"), body);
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
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);

    const auto current = [&]() -> RenderMaterial & { return bodies[body->currentData().toInt()].renderMaterial; };
    const auto baseColor = [&]() {
        return current().color.isValid() ? current().color : viewport->modelBodyMeshColor(body->currentData().toInt());
    };
    const auto refresh = [&] {
        const QSignalBlocker a(preset), b(metallic), c(roughness), d(transparent);
        const auto &m = current();
        preset->setCurrentIndex(m.preset);
        metallic->setValue(100 * m.metallic);
        roughness->setValue(100 * m.roughness);
        transparent->setValue(100 * (1 - m.opacity));
        const QColor display = baseColor();
        color->setText(display.name().toUpper());
        color->setStyleSheet(QStringLiteral("background: %1; color: %2").arg(display.name(),
            display.lightness() > 128 ? QStringLiteral("#111") : QStringLiteral("#fff")));
    };
    const auto preview = [&] { viewport->previewRenderMaterials(bodies); };
    QObject::connect(body, &QComboBox::currentIndexChanged, &dialog, refresh);
    QObject::connect(preset, &QComboBox::activated, &dialog, [&](int index) {
        if (index == RenderMaterial::Custom) current().preset = RenderMaterial::Custom;
        else current() = presetMaterial(RenderMaterial::Preset(index));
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
    QObject::connect(metallic, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) { current().metallic = value / 100; preview(); });
    QObject::connect(roughness, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) { current().roughness = value / 100; preview(); });
    QObject::connect(transparent, &QDoubleSpinBox::valueChanged, &dialog, [&](double value) { current().opacity = 1 - value / 100; preview(); });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    refresh();
    const bool wasRendering = render->isChecked();
    render->setChecked(true);
    const bool applied = runFunctionPanel(window, viewport, dialog, form, buttons, [&] {
        return viewport->setRenderMaterials(bodies);
    });
    viewport->previewRenderMaterials({});
    if (!applied) render->setChecked(wasRendering);
}
void editRenderImages(CadViewport *viewport, QAction *render, RenderImageValidator validate) {
    auto *window = qobject_cast<QMainWindow *>(viewport->parentWidget());
    if (!window || !validate || viewport->documentReadOnly()) return;
    auto assets = viewport->renderAssets();
    FunctionDialogPanel dialog(window);
    dialog.setObjectName(QStringLiteral("renderSceneImagesDialog"));
    dialog.setWindowTitle(QStringLiteral("Sfondo e HDRI"));
    dialog.setSizeIdentity(QStringLiteral("render-scene-images"));
    auto *form = dialog.createScrollableForm();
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
        const auto refresh = [name, clear, &data, &filename] {
            name->setText(data.isEmpty() ? QStringLiteral("Studio") : filename);
            clear->setEnabled(!data.isEmpty());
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
            data = loaded;
            filename = QFileInfo(path).fileName();
            refresh();
        });
        QObject::connect(clear, &QPushButton::clicked, &dialog, [&data, &filename, refresh] {
            data.clear();
            filename.clear();
            refresh();
        });
        refresh();
    };
    addImage(false);
    addImage(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (runFunctionPanel(window, viewport, dialog, form, buttons, [&] {
        viewport->setRenderAssets(assets);
        return QString();
    })) render->setChecked(true);
}
} // namespace

QMenu *installCadRenderActions(QMenu *menu, CadViewport *viewport, RenderImageValidator validate) {
    auto *tools = addCadMenu(menu, QStringLiteral("Rendering"));
    tools->setObjectName(QStringLiteral("cadRenderingMenu"));
    tools->setEnabled(validate != nullptr);
    auto *render = tools->addAction(QStringLiteral("Vista rendering"));
    render->setObjectName(QStringLiteral("bgfxCadRenderAction"));
    render->setCheckable(true);
    QObject::connect(render, &QAction::toggled, viewport, [viewport](bool on) {
        viewport->setProperty("bgfxRenderScene", on);
        viewport->update();
    });
    auto *materials = tools->addAction(QStringLiteral("Materiali dei corpi…"));
    materials->setObjectName(QStringLiteral("bgfxCadMaterialsAction"));
    QObject::connect(materials, &QAction::triggered, viewport, [viewport, render] { editRenderMaterials(viewport, render); });
    auto *images = tools->addAction(QStringLiteral("Sfondo e HDRI…"));
    images->setObjectName(QStringLiteral("bgfxRenderSceneImagesAction"));
    QObject::connect(images, &QAction::triggered, viewport, [viewport, render, validate] { editRenderImages(viewport, render, validate); });
    auto *lights = tools->addAction(QStringLiteral("Luci di scena…"));
    lights->setObjectName(QStringLiteral("bgfxRenderSceneLightsAction"));
    QObject::connect(lights, &QAction::triggered, viewport, [viewport, render] {
        auto *window = qobject_cast<QMainWindow *>(viewport->parentWidget());
        if (!window) return;
        render->setChecked(true);
        editSceneLights(window, viewport);
    });
    auto *color = tools->addAction(QStringLiteral("Colore del pavimento…"));
    color->setObjectName(QStringLiteral("bgfxRenderFloorColorAction"));
    QObject::connect(color, &QAction::triggered, viewport, [viewport, render] {
        if (viewport->documentReadOnly()) return;
        auto assets = viewport->renderAssets();
        const auto selected = QColorDialog::getColor(assets.floorColor, viewport, QStringLiteral("Colore del pavimento"));
        if (!selected.isValid()) return;
        assets.floorColor = selected;
        viewport->setRenderAssets(assets);
        render->setChecked(true);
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
    auto *floor = setting(QStringLiteral("Pavimento e ombre"), &RenderSceneAssets::floor);
    QObject::connect(tools, &QMenu::aboutToShow, viewport, [=] {
        const bool editable = !viewport->documentReadOnly();
        materials->setEnabled(editable && !viewport->modelBodies().isEmpty());
        images->setEnabled(editable);
        color->setEnabled(editable);
        const QSignalBlocker first(reflections), second(floor);
        reflections->setChecked(viewport->renderAssets().reflections);
        floor->setChecked(viewport->renderAssets().floor);
        reflections->setEnabled(editable);
        floor->setEnabled(editable);
    });
    return tools;
}
} // namespace ForgeCad::Gui

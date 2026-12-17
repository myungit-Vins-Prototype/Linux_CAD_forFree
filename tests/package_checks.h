#pragma once
#include "forgeCad2026_application_theme.h"
#include "forgeCad2026_dialogs_common.h"

// Eseguire il test sul binario distribuito, con il plugin Qt della piattaforma.
static int checkPanelContrast(QApplication &app) {
    QTemporaryDir settings;
    if (!settings.isValid()) return 2;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    app.setOrganizationName("ForgeCADTest");
    app.setApplicationName("Panel");
    ForgeCad::initializeApplicationTheme(app);
    QMainWindow owner;
    FunctionDialogPanel panel(&owner, false);
    auto *form = panel.createScrollableForm();
    auto *value = new QDoubleSpinBox(&panel);
    value->setValue(12.54);
    auto *button = new QPushButton("Conferma", &panel);
    auto *cancel = new QPushButton("Annulla", &panel);
    auto *reverse = new QPushButton("Inverti il verso", &panel);
    reverse->setCheckable(true);
    reverse->setChecked(true);
    auto *combo = new QComboBox(&panel);
    combo->addItem("Valore");
    form->addRow("Distanza", value);
    form->addRow(combo);
    form->addRow(button);
    form->addRow(cancel);
    form->addRow(reverse);
    panel.show();
    for (bool dark : {false, true, false}) {
        ForgeCad::setApplicationThemeMode(app, dark ? ForgeCad::ApplicationThemeMode::Dark
                                                     : ForgeCad::ApplicationThemeMode::Light);
        button->setEnabled(dark);
        app.processEvents();
        for (auto *control : QList<QWidget *>{value, combo, button, cancel, reverse}) {
            const auto bounds = QRect(control->mapTo(&panel, QPoint()), control->size());
            const auto image = panel.grab(bounds).toImage();
            int foreground = 0, background = 0;
            // Escludi bordi e frecce. Conta sia l'inchiostro sia il fondo opaco.
            for (int y = image.height()/5; y < image.height()*4/5; ++y)
                for (int x = 4; x < image.width()*3/4; ++x) {
                    const auto pixel = image.pixelColor(x, y);
                    if (pixel.alpha() < (dark ? 180 : 245)) continue;
                    const int brightness = dark ? 255 - qGray(pixel.rgb()) : qGray(pixel.rgb());
                    foreground += brightness < (control->isEnabled() ? 105 : 140);
                    background += brightness > 170;
                }
            QTextStream(stdout) << control->metaObject()->className() << " dark=" << dark << " text=" << foreground << " background=" << background << Qt::endl;
            if (foreground < 6 || background < image.width()*image.height()/6) return 3;
        }
    }
    return 0;
}

#include "cad_path_trace_dialog.h"
#include "cad_path_trace_oidn.h"

// Il modulo CPU viene caricato dinamicamente: verificare anche la sua esecuzione.
static int checkOidnFilter() {
    using namespace ForgeCad::Gui;
    constexpr int side = 64;
    PathTraceHdrLayers layers;
    layers[0].assign(side * side, {.25f, .5f, .75f, 1.f});
    layers[1].assign(side * side, {.5f, .5f, .5f, 1.f});
    layers[2].assign(side * side, {0.f, 0.f, 1.f, 1.f});
    auto job = startPathTraceOidn(PathTraceDenoiser::Oidn, {side, side}, 1, std::move(layers));
    while (!job->ready.load(std::memory_order_acquire)) QThread::msleep(5);
    if (!job->error.isEmpty() || job->image.isNull()) {
        QTextStream(stderr) << job->error << Qt::endl;
        return 4;
    }
    const auto color = job->image.pixelColor(side / 2, side / 2);
    return color.red() > 0 && color.blue() > color.red() ? 0 : 5;
}

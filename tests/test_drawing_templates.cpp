#include "cad_drawing_editor.h"
#include "cad_drawing_template.h"
#include "cad_drawing_template_editor.h"
#include "cad_icons.h"
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QGraphicsView>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QTabWidget>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
using namespace ForgeCad;
namespace {
double colorContrast(const QColor &first, const QColor &second) {
    const auto linear = [](double channel) {
        return channel <= .04045 ? channel / 12.92 : std::pow((channel + .055) / 1.055, 2.4);
    };
    const auto luminance = [&](const QColor &color) {
        return .2126 * linear(color.redF()) + .7152 * linear(color.greenF()) + .0722 * linear(color.blueF());
    };
    const double a = luminance(first), b = luminance(second);
    return (std::max(a, b) + .05) / (std::min(a, b) + .05);
}
void require(bool yes, const char *why) {
    if (!yes)
        throw std::runtime_error(why);
}
void ok(const QString &e) {
    if (!e.isEmpty())
        throw std::runtime_error(e.toStdString());
}
QByteArray bytes(const DrawingSheet &s) {
    QByteArray b;
    ok(encodeDrawingSheet(s, b));
    return b;
}
template <typename Check>
void editTemplateOptions(QDialog &editor, Check check) {
    std::exception_ptr failure;
    QTimer::singleShot(0, &editor, [&] {
        auto *dialog = editor.findChild<QDialog *>("drawingOptionsDialog");
        try {
            require(dialog, "dialogo condiviso Opzioni tavola 2D nel template");
            check(*dialog);
        } catch (...) {
            failure = std::current_exception();
            if (dialog)
                dialog->reject();
        }
    });
    editor.findChild<QPushButton *>("templateDrawingOptions")->click();
    if (failure)
        std::rethrow_exception(failure);
}
void checks() {
    QTemporaryDir config;
    require(config.isValid(), "config temporanea");
    qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, config.path());
    // Su macOS QStandardPaths ignora XDG_CONFIG_HOME: la cartella riservata a
    // questo test conserva i predefiniti dell'esecuzione precedente.
    for (const QSizeF &size : {QSizeF(420, 297), QSizeF(297, 420)}) ok(removeDefaultDrawingTemplate(size));
    DrawingSheet sheet;
    sheet.size = {420, 297};
    sheet.drawing.model.documentId = QUuid::createUuid();
    sheet.titleBlock.visible = true;
    sheet.titleBlock.organization = "Officina prova";
    sheet.titleBlock.customLayout = true;
    sheet.titleBlock.items = standardDrawingFrame();
    DrawingFrameItem logo;
    logo.kind = DrawingFrameKind::Image;
    logo.rect = {-40, -65, 35, 15};
    QImage image(80, 32, QImage::Format_ARGB32);
    image.fill(QColor("#2486ab"));
    QBuffer buffer(&logo.imagePng);
    buffer.open(QIODevice::WriteOnly);
    require(image.save(&buffer, "PNG"), "logo fixture");
    sheet.titleBlock.items.append(logo);
    auto appearance = drawingTemplateOf(sheet);
    appearance.style.dimensionHeight = 4;
    appearance.scale = .5;
    QByteArray encoded;
    ok(encodeDrawingTemplate(appearance, encoded));
    require(!encoded.contains(sheet.drawing.model.documentId.toString(QUuid::WithoutBraces).toUtf8()) &&
                !encoded.contains("drawing\""),
            "template non conserva identita o viste CAD");
    DrawingSheetTemplate decoded;
    ok(decodeDrawingTemplate(encoded, decoded));
    QByteArray again;
    ok(encodeDrawingTemplate(decoded, again));
    require(again == encoded, "roundtrip template e PNG");
    const auto path = config.path() + "/officina.drwt";
    ok(saveDrawingTemplate(path, appearance));
    ok(loadDrawingTemplate(path, decoded));
    bool found = false;
    ok(saveDefaultDrawingTemplate(decoded, true));
    DrawingSheetTemplate def;
    ok(loadDefaultDrawingTemplate({420, 297}, def, found));
    require(found && def.titleBlock.organization == "Officina prova" &&
                preferredDrawingTemplateSize() == QSizeF(420, 297),
            "predefinito per A3 orizzontale");
    ok(loadDefaultDrawingTemplate({297, 420}, def, found));
    require(!found, "orientamenti separati");
    auto portrait = appearance;
    portrait.size = {297, 420};
    portrait.titleBlock.organization = "Verticale";
    ok(saveDefaultDrawingTemplate(portrait, false));
    ok(removeDefaultDrawingTemplate({420, 297}));
    ok(loadDefaultDrawingTemplate({297, 420}, def, found));
    require(found && def.titleBlock.organization == "Verticale", "rimozione di un formato conserva gli altri");
    DrawingSheet emptyCustom = sheet;
    emptyCustom.titleBlock.items.clear();
    emptyCustom.revisionTable.visible = true;
    DrawingRevisionTableLayout revision;
    ok(layoutDrawingRevisionTable(emptyCustom, defaultDrawingPageContext(emptyCustom), revision));
    require(revision.rect.bottom() < emptyCustom.size.height(), "template vuoto conserva tabella revisioni");
    auto small = emptyCustom;
    small.revisionTable.visible = false;
    small.size = {100, 100};
    require(!bytes(small).isEmpty(), "cartiglio personalizzato su formato piccolo");
    DrawingSheet loaded;
    ok(decodeDrawingSheet(bytes(sheet), loaded));
    require(loaded.titleBlock.customLayout && loaded.titleBlock.items.back().imagePng == logo.imagePng,
            "drw incorpora logo/layout");
    auto invalid = QJsonDocument::fromJson(bytes(sheet)).object();
    invalid["schema"] = 29;
    require(!decodeDrawingSheet(QJsonDocument(invalid).toJson(), loaded).isEmpty(), "downgrade schema rifiutato");
    auto bad = appearance;
    bad.titleBlock.items[0].rect.moveLeft(-99999);
    require(!encodeDrawingTemplate(bad, again).isEmpty(), "template fuori foglio rifiutato");
    bad = appearance;
    bad.titleBlock.items.back().imagePng = "bad PNG";
    require(!encodeDrawingTemplate(bad, again).isEmpty(), "logo malformato rifiutato");
    DrawingSheet legacy = sheet;
    legacy.titleBlock.customLayout = false;
    legacy.titleBlock.items.clear();
    ok(encodeDrawingTemplate(drawingTemplateOf(legacy), again));
    ok(decodeDrawingTemplate(again, decoded));
    require(!decoded.titleBlock.customLayout, "template standard compatibile");
    DrawingEditorModel model;
    model.snapshot.version = sheet.drawing.model;
    DrawingSheetEditor editor(legacy, model);
    const auto before = bytes(editor.sheet());
    ok(editor.applyPageTemplate(appearance));
    require(editor.sheet().scale == .5 && editor.sheet().style.dimensionHeight == 4 &&
                editor.sheet().titleBlock.customLayout,
            "applica stile e formato");
    ok(editor.undo());
    require(bytes(editor.sheet()) == before, "template applicato con un solo Undo");
    ok(editor.redo());
    editor.setReadOnly(true);
    require(!editor.applyPageTemplate(portrait).isEmpty(), "sola lettura");
    editor.setReadOnly(false);
    bool seen = false;
    QString failure;
    QTimer::singleShot(0, [&] {
        try {
            auto *dialog = editor.findChild<QDialog *>("drawingTemplateEditor");
            require(dialog, "editor template reale");
            seen = true;
            auto *items = dialog->findChild<QListWidget *>("templateItems");
            require(items && items->count() > 20, "cartiglio modificabile");
            auto *defaultStatus = dialog->findChild<QLabel *>("templateDefaultStatus");
            auto *orientation = dialog->findChild<QComboBox *>("templatePaperOrientation");
            auto *load = dialog->findChild<QPushButton *>("templateLoadDefault");
            require(defaultStatus && orientation && load, "stato del predefinito disponibile");
            require(defaultStatus->text().contains("A3 orizzontale") && defaultStatus->text().contains("Standard ForgeCAD")
                    && !load->isEnabled(), "A3 orizzontale senza predefinito personalizzato");
            orientation->setCurrentIndex(1);
            require(defaultStatus->text().contains("A3 verticale") && defaultStatus->text().contains("personalizzato")
                    && load->isEnabled(), "A3 verticale con predefinito distinto");
            orientation->setCurrentIndex(0);

            editTemplateOptions(*dialog, [&](QDialog &options) {
                options.findChild<QDoubleSpinBox *>("drawingStyleArrowWidth")->setValue(8);
                options.reject();
            });
            editTemplateOptions(*dialog, [&](QDialog &options) {
                auto *tabs = options.findChild<QTabWidget *>("drawingOptionsTabs");
                require(tabs && tabs->count() == 3, "Testi, Quote e frecce e Viste nel template");
                auto *width = options.findChild<QDoubleSpinBox *>("drawingStyleArrowWidth");
                require(std::abs(width->value() - appearance.style.arrowBaseWidth()) < 1e-8,
                        "Annulla lascia lo stile della bozza intatto");
                width->setValue(1.55);
                options.findChild<QDoubleSpinBox *>("drawingStyleArrowLength")->setValue(2.75);
                options.findChild<QComboBox *>("drawingStyleArrow")->setCurrentIndex(int(DrawingArrowStyle::Filled));
                options.findChild<QDoubleSpinBox *>("drawingStyleExtensionGap")->setValue(.2);
                options.findChild<QDoubleSpinBox *>("drawingStyleDimensionOffset")->setValue(8);
                options.findChild<QComboBox *>("drawingStyleTextOrientation")->setCurrentIndex(int(DrawingTextOrientation::Aligned));
                options.findChild<QComboBox *>("drawingStyleTextPosition")->setCurrentIndex(int(DrawingTextPosition::Above));
                options.findChild<QDoubleSpinBox *>("drawingStyleTextGap")->setValue(1.25);
                options.findChild<QDoubleSpinBox *>("drawingStyleTitleHeight")->setValue(3.75);
                options.findChild<QDoubleSpinBox *>("drawingStyleTitleGap")->setValue(5.5);
                options.findChild<QCheckBox *>("drawingStyleTitleSnaps")->setChecked(false);
                tabs->setCurrentIndex(1);
                const auto preview = qEnvironmentVariable("FORGECAD_TEMPLATE_OPTIONS_PREVIEW");
                if (!preview.isEmpty())
                    require(options.grab().save(preview), "anteprima opzioni nel template");
                options.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            });
            require(editor.sheet().style == appearance.style, "confermare le opzioni modifica solo la bozza");
            dialog->findChild<QPushButton *>("templateSetDefault")->click();
            require(defaultStatus->text().contains("personalizzato") && load->isEnabled(),
                    "lo stato si aggiorna dopo il salvataggio del predefinito");
            DrawingSheetTemplate saved;
            bool available = false;
            ok(loadDefaultDrawingTemplate({420, 297}, saved, available));
            require(available && saved.style.arrow == DrawingArrowStyle::Filled && saved.style.arrowLength == 2.75
                    && saved.style.arrowWidth == 1.55 && saved.style.extensionGap == .2
                    && saved.style.dimensionOffset == 8 && saved.style.dimensionTextGap == 1.25
                    && saved.style.dimensionTextOrientation == DrawingTextOrientation::Aligned
                    && saved.style.dimensionTextPosition == DrawingTextPosition::Above
                    && saved.style.viewTitleHeight == 3.75 && saved.style.titleGap == 5.5 && !saved.style.titleSnaps,
                    "il predefinito salva tutte le opzioni di quote e viste");
            dialog->findChild<QPushButton *>("templateRemoveDefault")->click();
            require(defaultStatus->text().contains("Standard ForgeCAD") && !load->isEnabled(),
                    "lo stato torna allo standard dopo la rimozione");
            ok(loadDefaultDrawingTemplate({297, 420}, def, found));
            require(found && def.titleBlock.organization == "Verticale", "l'altro orientamento conserva il predefinito");
            dialog->findChild<QLineEdit *>("templateOrganization")->setText("Editor prova");
            dialog->findChild<QAction *>("templateAddText")->trigger();
            dialog->findChild<QLineEdit *>("templateItemText")->setText("NOTA {formato}");
            dialog->findChild<QPushButton *>("templateApply")->click();
            QApplication::processEvents();
            auto *status = dialog->findChild<QLabel *>("templateStatus");
            auto *itemX = dialog->findChild<QDoubleSpinBox *>("templateItemX");
            require(status && itemX, "stato e posizione del template disponibili");
            const auto paletteBefore = QApplication::palette();
            const auto setThemePalette = [&](bool dark) {
                auto palette = paletteBefore;
                palette.setColor(QPalette::Window, QColor(dark ? "#111820" : "#f0f0f0"));
                palette.setColor(QPalette::WindowText, QColor(dark ? "#d8e4ea" : "#202020"));
                QApplication::setPalette(palette);
                QApplication::processEvents();
            };
            const auto foreground = [status] { return status->palette().color(status->foregroundRole()); };
            setThemePalette(false);
            const double previousX = itemX->value();
            itemX->setValue(itemX->maximum());
            const QString error = status->text();
            const QColor light = foreground();
            const double lightContrast = colorContrast(light, dialog->palette().color(QPalette::Window));
            setThemePalette(true);
            const QColor dark = foreground();
            const double darkContrast = colorContrast(dark, dialog->palette().color(QPalette::Window));
            const bool errorPersisted = status->text() == error;
            setThemePalette(false);
            const bool lightRestored = foreground() == light;
            itemX->setValue(previousX);
            const bool normalRestored = status->text().isEmpty() &&
                foreground() == dialog->palette().color(QPalette::WindowText);
            QApplication::setPalette(paletteBefore);
            QApplication::processEvents();
            require(error.contains("esterno al foglio") && errorPersisted, "errore reale durante il cambio tema");
            std::cout << "Contrasto errore template chiaro=" << lightContrast << " scuro=" << darkContrast << '\n';
            require(lightContrast >= 4.5 && darkContrast >= 4.5, "contrasto leggibile del messaggio template nei due temi");
            require(light != dark && lightRestored && normalRestored, "colore di errore segue il tema e si ripristina");
            const auto out = qEnvironmentVariable("FORGECAD_TEMPLATE_PREVIEW");
            if (!out.isEmpty())
                require(dialog->grab().save(out), "anteprima template");
            dialog->findChild<QPushButton *>("templateClose")->click();
        } catch (const std::exception &e) {
            failure = e.what();
            if (auto *d = QApplication::activeModalWidget())
                d->close();
        }
    });
    showDrawingTemplateEditor(&editor, &editor);
    require(seen && failure.isEmpty(), failure.toUtf8().constData());
    require(editor.sheet().titleBlock.organization == "Editor prova" &&
                editor.sheet().titleBlock.items.back().text == "NOTA {formato}",
            "UI applica testi e campi");
    require(editor.sheet().style.arrowWidth == 1.55 && editor.sheet().style.titleGap == 5.5,
            "Applica al foglio usa anche lo stile completo della bozza");
    DrawingPdfReport report;
    ok(editor.exportPdf(config.path() + "/template.pdf", report));
    require(QFileInfo(config.path() + "/template.pdf").size() > 1000, "PDF con template incorporato");
    QSet<QByteArray> icons;
    for (const auto &name :
         {"drawingSection", "drawingTechnicalSection", "drawingSteppedSection", "drawingAlignedSection",
          "drawingLocalSection", "drawingDatum", "drawingGeometricTolerance", "drawingSurfaceTexture"}) {
        auto icon = commandIcon(name);
        require(!icon.isNull(), "icona mancante");
        QByteArray png;
        QBuffer b(&png);
        b.open(QIODevice::WriteOnly);
        icon.pixmap(32, 32).save(&b, "PNG");
        require(!icons.contains(png), "icone duplicate");
        icons.insert(png);
    }
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("ForgeCADTemplateTests");
    QApplication::setApplicationName("DrawingTemplates");
    try {
        checks();
        std::cout << "PASS template: codec, immagini, default formato/orientamento, editor, Undo, PDF e icone\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

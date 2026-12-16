#include "forgeCad2026_application_theme.h"

#include <QApplication>
#include <QMenu>
#include <QDoubleValidator>
#include <QMouseEvent>
#include <QSpinBox>
#include <QStyleOptionSpinBox>
#include <QTableWidget>
#include <QSettings>
#include <QTemporaryDir>
#include <QComboBox>
#include <QEvent>
#include <QLineEdit>
#include <QStyle>
#include <QStyleHints>
#include <QStyleFactory>
#include <QPointer>
#include <memory>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <iostream>
#include <stdexcept>

namespace {
int nativeChanges = 0, simulatedChanges = 0;
void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}

void numericSelectionTests() {
    const auto click = [](QWidget *target, QPoint at) {
        for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent event(type, at, target->mapToGlobal(at), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(target, &event);
        }
    };
    QSpinBox spin;
    spin.setPrefix("R ");
    spin.setSuffix(" mm");
    spin.setValue(42);
    spin.show();
    auto *line = spin.findChild<QLineEdit *>();
    require(line, "editor intero");
    line->deselect();
    click(line, line->rect().center());
    require(line->selectedText() == "42", "seleziona solo il valore intero");
    QStyleOptionSpinBox option;
    option.initFrom(&spin);
    option.frame = spin.hasFrame();
    option.buttonSymbols = spin.buttonSymbols();
    option.stepEnabled = QAbstractSpinBox::StepUpEnabled | QAbstractSpinBox::StepDownEnabled;
    const auto up = spin.style()->subControlRect(QStyle::CC_SpinBox, &option, QStyle::SC_SpinBoxUp, &spin);
    click(&spin, up.center());
    require(spin.value() == 43, "pulsante di incremento attivo");

    QLineEdit field("1234");
    click(&field, field.rect().center());
    require(!field.hasSelectedText(), "nome numerico resta testo");
    field.setValidator(new QDoubleValidator(&field));
    click(&field, field.rect().center());
    require(field.selectedText() == field.text(), "campo con validatore numerico");
    field.setReadOnly(true);
    field.deselect();
    click(&field, field.rect().center());
    require(!field.hasSelectedText(), "campo in sola lettura");

    QTableWidget table(1, 1);
    table.viewport()->setProperty("numericCellEditors", true);
    table.setItem(0, 0, new QTableWidgetItem("45.1"));
    table.editItem(table.item(0, 0));
    auto *cell = table.findChild<QLineEdit *>();
    require(cell, "editor di coordinate");
    cell->deselect();
    click(cell, cell->rect().center());
    require(cell->selectedText() == "45.1", "selezione coordinata in tabella");
}

bool fusionMetrics(QApplication &app) {
    std::unique_ptr<QStyle> fusion(QStyleFactory::create(QStringLiteral("Fusion")));
    for (auto metric : {QStyle::PM_MenuPanelWidth, QStyle::PM_DefaultFrameWidth, QStyle::PM_ButtonMargin})
        if (app.style()->pixelMetric(metric) != fusion->pixelMetric(metric)) return false;
    return true;
}

void settle() {
    for (int i = 0; i < 8; ++i) QApplication::processEvents();
}

class PaletteEvents final : public QObject {
public:
    int count = 0;
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::ApplicationPaletteChange) ++count;
        return false;
    }
};

void chooseScheme(QApplication &app, bool dark) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    const bool simulate=app.arguments().contains(QStringLiteral("--simulate-theme"));
    if(!simulate)app.styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    if (simulate || app.styleHints()->colorScheme() != (dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light)) {
        ++simulatedChanges;
        // Offscreen non espone il tema dell'OS. Esercita la connessione reale
        // al segnale Qt, senza attribuire la prova a un cambio nativo.
        require(QMetaObject::invokeMethod(app.styleHints(), "colorSchemeChanged", Qt::DirectConnection,
                    Q_ARG(Qt::ColorScheme, dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light)),
                "segnale Qt del cambio tema disponibile");
    } else ++nativeChanges;
#elif QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    ++simulatedChanges;
    require(QMetaObject::invokeMethod(app.styleHints(), "colorSchemeChanged", Qt::DirectConnection,
                Q_ARG(Qt::ColorScheme, dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light)),
            "segnale Qt del cambio tema disponibile");
#else
    // Qt più vecchio: esercita il fallback tramite la palette di piattaforma.
    QPalette platform(QColor(dark ? "#151515" : "#fafafa"));
    app.setPalette(platform);
#endif
    settle();
}
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    try {
        QCoreApplication::setOrganizationName(QStringLiteral("ForgeCADTests"));
        QCoreApplication::setApplicationName(QStringLiteral("ApplicationTheme"));
        QTemporaryDir settings;
        require(settings.isValid(), "preferenze isolate disponibili");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        using ForgeCad::ApplicationThemeMode;
        require(ForgeCad::applicationThemeMode() == ApplicationThemeMode::Desktop, "default segue desktop");
        QSettings().setValue(QStringLiteral("view/applicationTheme"), QStringLiteral("invalid"));
        require(ForgeCad::applicationThemeMode() == ApplicationThemeMode::Desktop, "preferenza sconosciuta segue desktop");
        QSettings().setValue(QStringLiteral("view/applicationTheme"), QStringLiteral("dark"));
        PaletteEvents events;
        app.installEventFilter(&events);
        ForgeCad::initializeApplicationTheme(app);
        require(app.palette().color(QPalette::Window).lightness() < 128, "tema salvato ripristinato all'avvio");
        ForgeCad::setApplicationThemeMode(app, ApplicationThemeMode::Desktop);
        ForgeCad::initializeApplicationTheme(app);
        require(app.findChildren<QObject *>(QStringLiteral("forgecadApplicationTheme"), Qt::FindDirectChildrenOnly).size() == 1,
                "una sola gestione del tema per applicazione");
        numericSelectionTests();
        require(fusionMetrics(app),
                "stile Fusion senza argomenti da terminale");

        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *tabs = new QTabBar(&window);
        tabs->addTab(QStringLiteral("Modello")); tabs->addTab(QStringLiteral("Superfici"));
        auto *button = new QToolButton(&window);
        button->setText(QStringLiteral("Estrudi")); button->setAutoRaise(true);
        auto *field = new QLineEdit(QStringLiteral("Dimensione"), &window);
        auto *disabled = new QLineEdit(QStringLiteral("Disabilitato"), &window);
        disabled->setEnabled(false);
        auto *combo = new QComboBox(&window); combo->addItem(QStringLiteral("Millimetri"));
        layout->addWidget(tabs); layout->addWidget(button); layout->addWidget(field);
        layout->addWidget(disabled); layout->addWidget(combo);
        window.resize(360, 280); window.show();
        QWidget secondWindow;
        secondWindow.show();
        chooseScheme(app, false);
        const QPalette light = app.palette();
        const QSize tabSize = tabs->sizeHint(), buttonSize = button->sizeHint();
        require(light.color(QPalette::Window).lightness() > 128, "palette iniziale chiara");

        for (bool dark : {true, false, true, false}) {
            chooseScheme(app, dark);
            const auto palette = app.palette();
            require((palette.color(QPalette::Window).lightness() < 128) == dark, "cambio della palette a ogni transizione");
            require((field->palette().color(QPalette::Base).lightness() < 128) == dark, "campi aggiornati nella finestra aperta");
            require(secondWindow.palette().color(QPalette::Window) == palette.color(QPalette::Window), "anche la seconda finestra segue il tema");
            require(disabled->palette().color(QPalette::Disabled, QPalette::Text) != palette.color(QPalette::Active, QPalette::Text),
                    "testo disabilitato distinto e coerente");
            require(tabs->sizeHint() == tabSize && button->sizeHint() == buttonSize, "metriche dei controlli conservate al cambio tema");
            const auto expected = palette;
            auto foreign = palette; foreign.setColor(QPalette::Highlight, Qt::red);
            app.setPalette(foreign); settle();
            require(app.palette() == expected, "gli accenti esterni non sostituiscono la palette comune");
            const int before = events.count; settle();
            require(events.count == before, "nessun ciclo di eventi generato dalla palette applicativa");
        }
        require(app.palette() == light, "ritorno alla medesima palette chiara");
        QMenu parent, otherParent;
        auto *menu = parent.addMenu(QStringLiteral("Tema"));
        auto *otherMenu = otherParent.addMenu(QStringLiteral("Tema"));
        ForgeCad::setupApplicationThemeMenu(*menu);
        ForgeCad::setupApplicationThemeMenu(*otherMenu);
        require(menu->actions().size() == 3 && menu->actions()[0]->isChecked(), "menu con tre opzioni e desktop selezionato");
        for (bool dark : {true, false}) {
            menu->actions()[dark ? 2 : 1]->trigger(); settle();
            require(ForgeCad::applicationThemeMode() == (dark ? ApplicationThemeMode::Dark : ApplicationThemeMode::Light), "azione menu salva la scelta");
            require((app.palette().color(QPalette::Window).lightness() < 128) == dark, "tema manuale applicato subito");
            chooseScheme(app, !dark);
            require((field->palette().color(QPalette::Base).lightness() < 128) == dark
                    && secondWindow.palette().color(QPalette::Window) == app.palette().color(QPalette::Window), "tema manuale stabile con cambio desktop e finestre aperte");
            QSettings saved; saved.sync();
            require(saved.value(QStringLiteral("view/applicationTheme")).toString() == QString(dark ? "dark" : "light"), "preferenza su disco");
            QMetaObject::invokeMethod(otherMenu, "aboutToShow", Qt::DirectConnection);
            int selected = 0;
            for (auto *action : otherMenu->actions()) selected += action->isChecked();
            require(selected == 1 && otherMenu->actions()[dark ? 2 : 1]->isChecked(), "menu seconda finestra sincronizzato");
            menu->actions()[0]->trigger(); settle();
            require((app.palette().color(QPalette::Window).lightness() < 128) == !dark, "ritorno al desktop usa l'ultimo schema ricevuto");
            chooseScheme(app, dark);
            require((app.palette().color(QPalette::Window).lightness() < 128) == dark, "desktop torna a seguire le transizioni");
        }
        // Plasma può rimpiazzare QStyle, oltre a notificare il nuovo colore.
        const auto commonPalette=app.palette();
        for (const auto &styleName : QStyleFactory::keys()) {
            if (styleName.compare(QStringLiteral("Windows"),Qt::CaseInsensitive)!=0 && styleName.compare(QStringLiteral("Breeze"),Qt::CaseInsensitive)!=0) continue;
            QPointer<QStyle> replacement=QStyleFactory::create(styleName);app.setStyle(replacement.data());settle();
            require(fusionMetrics(app),
                    "Fusion ripristinato dopo sostituzione esterna dello stile");
            require(replacement.isNull(),"stile esterno rilasciato senza conservare filtri sui widget");
            app.setStyleSheet(QStringLiteral("QToolButton { color: palette(button-text); }"));
            replacement=QStyleFactory::create(styleName);app.setStyle(replacement.data());settle();
            std::unique_ptr<QStyle> reference(QStyleFactory::create(QStringLiteral("Fusion")));
            require(replacement.isNull() && app.style()->pixelMetric(QStyle::PM_MenuPanelWidth)==reference->pixelMetric(QStyle::PM_MenuPanelWidth),
                    "Fusion conservato anche sotto il wrapper del foglio di stile");
            require(app.palette()==commonPalette,"palette comune conservata dopo sostituzione di stile");
            app.setStyleSheet(QString());settle();
            require(fusionMetrics(app),"rimozione stylesheet non cambia lo stile comune");
        }

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        require(QMetaObject::invokeMethod(app.styleHints(), "colorSchemeChanged", Qt::DirectConnection,
                    Q_ARG(Qt::ColorScheme, Qt::ColorScheme::Unknown)), "schema assente simulato");
#endif
        for (bool dark : {true, false}) {
            app.setPalette(QPalette(QColor(dark ? "#151515" : "#fafafa"))); settle();
            require((app.palette().color(QPalette::Window).lightness() < 128) == dark,
                    "fallback su palette quando il backend non espone lo schema");
        }
        std::cout << "PASS Fusion, quattro transizioni chiaro/scuro, finestre aperte, campi, disabilitati, metriche e stabilità eventi (Qt "
                  << qVersion() << "); richieste native=" << nativeChanges << ", segnali simulati=" << simulatedChanges
                  << "; fallback palette, menu, preferenze e override manuale PASS\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}

#include "forgeCad2026_application.h"

#include "fk_cancel.h"

#include <QMessageBox>
#include <cstdio>
#include <exception>
#include <new>

namespace ForgeCad {

bool Application::notify(QObject *receiver, QEvent *event) {
    try {
        return QApplication::notify(receiver, event);
    } catch (const Kernel::OperationCancelled &) {
        // Annullamento richiesto: non e' un errore da mostrare.
    } catch (const std::bad_alloc &) {
        report(QStringLiteral("Memoria insufficiente."));
    } catch (const std::exception &failure) {
        report(QString::fromUtf8(failure.what()));
    } catch (...) {
        report(QStringLiteral("Errore non previsto."));
    }
    return true;
}

void Application::setFailureReporter(std::function<void(const QString &)> reporter) {
    reporter_ = std::move(reporter);
}

// Puo' essere chiamata da qualunque thread con un ciclo di eventi. La
// finestra si apre dopo l'evento fallito, mai dentro un paint.
void Application::report(const QString &reason) noexcept {
    try {
        std::fprintf(stderr, "ForgeCAD: errore non gestito in un evento: %s\n", qPrintable(reason));
        QMetaObject::invokeMethod(this, [this, reason] {
            if (reported_.contains(reason)) return;
            reported_.insert(reason);
            if (reporter_) {
                reporter_(reason);
                return;
            }
            auto *box = new QMessageBox(QMessageBox::Warning, QStringLiteral("Operazione interrotta"),
                QStringLiteral("Un errore imprevisto ha interrotto l'operazione in corso.\n\n%1\n\n"
                               "Controlla il modello e salva una copia con un altro nome prima di continuare.").arg(reason),
                QMessageBox::Ok, activeWindow());
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->open();
        }, Qt::QueuedConnection);
    } catch (...) {
        std::fputs("ForgeCAD: errore non gestito, avviso non disponibile\n", stderr);
    }
}

}

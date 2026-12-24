#include "forgeCad2026_application.h"
#include "fk_cancel.h"

#include <QEvent>
#include <QStringList>
#include <QTimer>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#if __has_include(<unwind.h>)
#include <unwind.h>
#define FORGECAD_TEST_UNWIND 1
#endif

// Alcune build di Qt non consentono a un'eccezione di attraversare i propri
// frame: la' notify non puo' intervenire e il test non e' applicabile.
#ifdef FORGECAD_TEST_UNWIND
__attribute__((noinline))
#endif
static bool exceptionsCrossQt() {
#ifdef FORGECAD_TEST_UNWIND
    struct Probe : QObject {
        bool crosses = false;
        bool event(QEvent *) override {
            _Unwind_Backtrace([](_Unwind_Context *context, void *data) {
                // Il frame di main si raggiunge solo superando quelli di Qt.
                const auto ip = reinterpret_cast<char *>(_Unwind_GetIP(context));
                if (!ip) return _URC_NO_REASON;
                const auto start = _Unwind_FindEnclosingFunction(ip - 1);
                if (start == reinterpret_cast<void *>(&exceptionsCrossQt)) *static_cast<bool *>(data) = true;
                return _URC_NO_REASON;
            }, &crosses);
            return true;
        }
    } probe;
    QEvent event(QEvent::User);
    // La sonda deve riconoscere questa funzione quando Qt non e' nel mezzo.
    probe.event(&event);
    if (!probe.crosses) {
        std::fputs("sonda dello stack non valida\n", stderr);
        std::exit(2);
    }
    probe.crosses = false;
    QCoreApplication::sendEvent(&probe, &event);
    return probe.crosses;
#else
    return true;
#endif
}

// Senza Application::notify ognuna di queste eccezioni chiude il processo.
int main(int argc, char **argv) {
    ForgeCad::Application app(argc, argv);
    if (!exceptionsCrossQt()) {
        std::puts("SKIP questa build di Qt non lascia passare le eccezioni");
        return 77;
    }
    QStringList messages;
    app.setFailureReporter([&](const QString &reason) { messages.append(reason); });
    QTimer::singleShot(0, &app, [] { throw std::domain_error("primo"); });
    QTimer::singleShot(5, &app, [] { throw std::domain_error("primo"); });
    QTimer::singleShot(10, &app, [] { throw ForgeCad::Kernel::OperationCancelled{}; });
    QTimer::singleShot(15, &app, [] { throw std::bad_alloc(); });
    QTimer::singleShot(20, &app, [] { throw 7; });
    QTimer::singleShot(100, &app, [&] { app.exit(3); });
    const int code = app.exec();
    const QStringList expected{"primo", "Memoria insufficiente.", "Errore non previsto."};
    if (code != 3 || messages != expected) {
        std::fprintf(stderr, "codice %d, avvisi: %s\n", code, qPrintable(messages.join(" | ")));
        return 1;
    }
    std::puts("PASS eccezioni negli eventi: applicazione attiva, avvisi senza ripetizioni");
    return 0;
}

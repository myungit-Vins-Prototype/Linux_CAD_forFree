#ifndef FORGECAD2026_APPLICATION_H
#define FORGECAD2026_APPLICATION_H

#include <QApplication>
#include <QSet>
#include <functional>

namespace ForgeCad {

// Ultima difesa per le eccezioni che escono da un evento Qt: senza questo
// punto raggiungono std::terminate e chiudono l'applicazione. I comandi
// devono comunque gestire i propri errori: qui l'operazione resta a meta' e
// alcune build di Qt (Homebrew 6.12) non lasciano passare le eccezioni.
class Application : public QApplication {
public:
    using QApplication::QApplication;
    bool notify(QObject *receiver, QEvent *event) override;
    // Sostituisce la finestra di avviso, per i test.
    void setFailureReporter(std::function<void(const QString &)> reporter);

private:
    void report(const QString &reason) noexcept;
    std::function<void(const QString &)> reporter_;
    QSet<QString> reported_; // solo thread GUI: un errore a ogni paint avvisa una volta
};

}

#endif

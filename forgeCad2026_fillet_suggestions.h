#pragma once
#include "cad_fillet_paths.h"
#include "forgeCad2026_dialogs_common.h"

namespace ForgeCad::Gui {

// Menu non modale. Condivide l'intestazione trascinabile e il vetro dei pannelli.
class FilletSuggestionMenu final : public QObject {
  public:
    FilletSuggestionMenu(CadViewport *viewport, QWidget *owner);
    void suggest(int body, const QVector<EdgePoint> &edges, int row, bool automatic = false);
    void dismiss();
    std::function<void(QVector<EdgePoint>)> apply;

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    void createPanel();
    void present(int body, const QVector<FilletEdgeSuggestion> &choices, const QVector<QImage> &images,
                 const QString &message, QPoint anchor);
    void highlight(int body, const QVector<EdgePoint> &edges);
    CadViewport *viewport_;
    QWidget *owner_;
    std::unique_ptr<FunctionDialogPanel> menu_;
    QScrollArea *scroll_ = nullptr;
    std::shared_ptr<int> request_;
    int body_ = -1;
    QVector<FilletEdgeSuggestion> choices_;
    bool highlighting_ = false;
};
} // namespace ForgeCad::Gui

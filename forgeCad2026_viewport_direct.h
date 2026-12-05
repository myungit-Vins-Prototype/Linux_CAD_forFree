#ifndef FORGECAD2026_VIEWPORT_DIRECT_H
#define FORGECAD2026_VIEWPORT_DIRECT_H

#include "forgeCad2026_viewport_rhi.h"

#include <QPointer>

namespace ForgeCad::Gui {

// A transparent area in the QWidget backing store. The independent Vulkan
// swapchain is in a Wayland subsurface below that backing store.
class ViewportDirectSurface final : public QWidget {
public:
    using Submitted = std::function<void()>;

    static QList<int> supportedSampleCounts();
    ViewportDirectSurface(ViewportRhiWidget::PrepareFrame prepare, ViewportRhiWidget::BuildFrame build,
                          ViewportRhiWidget::ReportDevice report, Submitted submitted,
                          QWidget *parent, RenderMetrics *metrics = nullptr);
    ~ViewportDirectSurface() override;

    void requestFrame();
    void setSampleCount(int samples);
    int sampleCount() const { return samples_; }
    bool ready() const;
    QImage grabFramebuffer();
    RhiGlassCompositor &glass() { return glass_; }

protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    class RenderWindow;
    void syncWindow();

    ViewportRhiWidget::PrepareFrame prepare_;
    ViewportRhiWidget::BuildFrame build_;
    ViewportRhiWidget::ReportDevice report_;
    Submitted submitted_;
    RenderMetrics *metrics_;
    RhiGlassCompositor glass_;
    QPointer<RenderWindow> renderWindow_;
    QPointer<QWidget> host_;
    int samples_ = 1;
    bool syncQueued_ = false;
    bool transparent_ = false;
};

} // namespace ForgeCad::Gui

#endif

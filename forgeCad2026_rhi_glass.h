#ifndef FORGECAD2026_RHI_GLASS_H
#define FORGECAD2026_RHI_GLASS_H

#include <QHash>
#include <QRect>
#include <memory>

class QPainter;
class QRhiCommandBuffer;
class QRhiTexture;
class QRhiRenderTarget;

namespace ForgeCad::Gui {

// The viewport owns the source texture. These passes sample it after
// the scene has resolved, then blend only the registered panel areas.
class RhiGlassCompositor {
public:
    RhiGlassCompositor();
    ~RhiGlassCompositor();
    bool setPanel(quintptr id, const QRect &rect, int blur, int radius, bool visible);
    bool removePanel(quintptr id);
    bool available() const;
    void clipAnnotations(QPainter &painter, const QRect &bounds) const;
    bool draw(QRhiCommandBuffer *commands, QRhiTexture *scene, const QSize &logicalSize,
              QRhiRenderTarget *presentation = nullptr);
    void clearResources();

private:
    struct Panel { QRect rect; int blur; int radius; };
    struct Resources;
    QHash<quintptr, Panel> panels_;
    std::unique_ptr<Resources> resources_;
    bool failed_ = false;
};

} // namespace ForgeCad::Gui

#endif

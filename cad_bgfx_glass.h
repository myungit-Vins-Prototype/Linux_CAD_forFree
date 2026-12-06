#ifndef CAD_BGFX_GLASS_H
#define CAD_BGFX_GLASS_H

#include <QHash>
#include <QRect>

#include <cstdint>
#include <memory>

class QPainter;

namespace bgfx { struct ShaderHandle; }

namespace ForgeCad::Gui {

bgfx::ShaderHandle loadBgfxShader(const char *name);

// La vista 0 è riservata alla mappa ombre, davanti alla scena e al vetro.
inline constexpr std::uint16_t bgfxSceneView = 1;

// Passate GPU del vetro nel frame bgfx, dopo il resolve della scena.
class BgfxGlassCompositor {
public:
    BgfxGlassCompositor();
    ~BgfxGlassCompositor();

    bool setPanel(quintptr id, const QRect &rect, int blur, int radius, bool visible);
    bool removePanel(quintptr id);
    bool available() const { return !failed_; }
    static int supportedSampleCount(int requested);
    void clipAnnotations(QPainter &painter, const QRect &bounds) const;

    // La geometria va a bgfxSceneView. compose risolve la scena nel
    // framebuffer di destinazione del chiamante, prima di bgfx::frame.
    bool beginScene(const QSize &pixels, const QSize &logicalSize, int samples,
                    std::uint16_t targetIndex, bool includePanels = true);
    bool compose();
    std::uint64_t sceneTextureBytes() const;
    std::uint64_t blurTextureBytes() const;
    void detachOutput();
    // Richiede il device attivo e conserva le regioni per il prossimo contesto.
    void clearResources();

private:
    struct Panel {
        QRect rect;
        int blur;
        int radius;
    };
    struct Resources;
    QHash<quintptr, Panel> panels_;
    std::unique_ptr<Resources> resources_;
    QSize logicalSize_;
    std::uint16_t targetIndex_ = UINT16_MAX;
    int blur_ = 0;
    bool failed_ = false;
};

} // namespace ForgeCad::Gui

#endif

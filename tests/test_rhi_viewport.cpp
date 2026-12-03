#include "forgeCad2026_viewport_rhi.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QThread>
#include <iostream>

using ForgeCad::Gui::RhiViewportFrame;
using ForgeCad::Gui::ViewportRhiWidget;
using Pass = RhiViewportFrame::Pass;

static RhiViewportFrame testFrame() {
    RhiViewportFrame frame;
    frame.clipPlane = QVector4D(1, 0, 0, 0);
    const auto rectangle = [&](Pass pass, float left, float right, float bottom, float top, float depth,
                               const QVector4D &color, bool clip, const QVector3D &normal = {}) {
        auto &vertices = frame.batches[size_t(pass)];
        const QVector3D corners[] = {{left, bottom, depth}, {right, bottom, depth},
                                    {right, top, depth}, {left, top, depth}};
        for (const int index : {0, 1, 2, 0, 2, 3})
            vertices.append({corners[index], normal, color, float(clip)});
    };
    rectangle(Pass::Faces, -0.8f, 0.8f, 0.1f, 0.8f, -0.5f, {1, 0, 0, 1}, true);
    rectangle(Pass::Faces, -0.8f, 0.8f, 0.1f, 0.8f, 0.5f, {0, 1, 0, 1}, false);
    frame.lighting.ambient = {0.2f, 0.2f, 0.2f, 1};
    frame.lighting.positions[0] = {0, 0, 1, 0};
    frame.lighting.colors[0] = {0.5f, 0.5f, 0.5f, 1};
    frame.lighting.specularShininess = {0.8f, 0.8f, 0.8f, 16};
    rectangle(Pass::Faces, 0.10f, 0.43f, -0.78f, -0.40f, 0, {0.18f, 0.18f, 0.18f, 1}, false, {0, 0, 1});

    rectangle(Pass::Faces, -0.85f, -0.15f, -0.8f, -0.2f, 0.5f, {0, 0, 1, 1}, false);
    rectangle(Pass::PreviewFaces, -0.85f, -0.15f, -0.8f, -0.2f, 0, {1, 0.6f, 0, 0.42f}, false);
    frame.line(Pass::PreviewEdges, {-0.80f, -0.65f, 0}, {-0.20f, -0.65f, 0}, {0.30f, 0.95f, 1, 1});
    return frame;
}

static bool checkPixels(const QImage &frame, const QSize &pixels) {
    if (frame.size() != pixels) return false;
    const auto right = frame.pixelColor(pixels.width() * 3 / 4, pixels.height() / 4);
    const auto left = frame.pixelColor(pixels.width() / 4, pixels.height() / 4);
    const auto bottom = frame.pixelColor(pixels.width() * 3 / 4, pixels.height() * 3 / 4);
    if (!(right.red() > 230 && right.green() < 30 && left.green() > 230
          && left.red() < 30 && bottom.red() < 30 && bottom.green() < 30)) return false;

    const auto shiny = frame.pixelColor(pixels.width() * 63 / 100, pixels.height() * 78 / 100);
    const auto blended = frame.pixelColor(pixels.width() / 4, pixels.height() * 73 / 100);
    if (shiny.red() < 115 || blended.red() < 90 || blended.red() > 125
        || blended.blue() < 130 || blended.blue() > 165) return false;

    // Il tratto da un pixel può attraversare due righe con MSAA.
    const int row = qRound(pixels.height() * 0.825);
    int cyanSamples = 0;
    for (int y = row - 2; y <= row + 2; ++y)
        for (int x = pixels.width() / 5; x < pixels.width() / 3; ++x) {
            const auto ink = frame.pixelColor(x, y);
            if (ink.green() > 130 && ink.blue() > 175) ++cyanSamples;
        }
    return cyanSamples > 5;
}

static RhiViewportFrame inspectionFrame() {
    RhiViewportFrame frame;
    const auto rectangle = [&](Pass pass, float left, float right, float depth, const QVector4D &color,
                               QVector3D normal = {}, RhiViewportFrame::Material material = RhiViewportFrame::Material::Standard) {
        const QVector3D corners[] = {{left, -0.75f, depth}, {right, -0.75f, depth},
                                    {right, 0.75f, depth}, {left, 0.75f, depth}};
        for (const int index : {0, 1, 2, 0, 2, 3})
            frame.batches[size_t(pass)].append({corners[index], normal, color, 0.0f, float(material)});
    };
    rectangle(Pass::Faces, -0.95f, 0.95f, 0.0f, {0, 0, 1, 1});
    rectangle(Pass::HighlightFaces, -0.87f, -0.65f, 0.0f, {1, 0.7f, 0, 1});
    rectangle(Pass::HighlightFaces, -0.65f, -0.43f, 0.5f, {1, 0.7f, 0, 1});
    rectangle(Pass::AnalysisFaces, -0.43f, -0.21f, 0.0f, {0, 0.8f, 0.3f, 1});
    frame.lighting.zebraDirectionFrequency = {1, 0, 0.5f, 0};
    rectangle(Pass::AnalysisFaces, -0.21f, 0.01f, 0.0f, {0, 0, 1, 1},
              {0.6f, 0, 0.8f}, RhiViewportFrame::Material::Zebra);
    rectangle(Pass::AnalysisFaces, 0.01f, 0.23f, 0.0f, {0, 0, 1, 1},
              {-0.6f, 0, 0.8f}, RhiViewportFrame::Material::Zebra);
    frame.line(Pass::AnalysisLines, {0.30f, 0.35f, 0}, {0.88f, 0.35f, 0}, {1, 0, 1, 1});
    frame.line(Pass::AnalysisLines, {0.30f, 0, 0.5f}, {0.88f, 0, 0.5f}, {1, 0, 1, 1});
    frame.line(Pass::Overlay, {0.30f, -0.35f, 0.5f}, {0.88f, -0.35f, 0.5f}, {0, 1, 1, 1});
    rectangle(Pass::PickHighlight, 0.89f, 0.94f, 0.5f, {0, 1, 1, 1});
    return frame;
}

static bool checkInspection(const QImage &frame) {
    if (frame.isNull()) return false;
    const auto center = [&](int percent) { return frame.pixelColor(frame.width() * percent / 100, frame.height() / 2); };
    const auto highlight = center(12), occluded = center(23), map = center(34);
    const auto zebraA = center(45), zebraB = center(56);
    if (highlight.red() < 220 || highlight.green() < 140 || occluded != QColor(0, 0, 255)
        || map.green() < 160 || map.blue() < 60 || map.red() > 10
        || zebraA.red() < 220 || zebraB.red() > 40 || center(96) != QColor(0, 255, 255)) return false;

    const auto countInk = [&](float row, bool cyan) {
        int count = 0;
        const int centerY = qRound(row * frame.height());
        for (int y = centerY - 2; y <= centerY + 2; ++y)
            for (int x = frame.width() * 7 / 10; x < frame.width() * 9 / 10; ++x) {
                const auto color = frame.pixelColor(x, y);
                if ((cyan ? color.green() : color.red()) > 60 && color.blue() > 240) ++count;
            }
        return count;
    };
    return countInk(0.325f, false) > 5 && countInk(0.50f, false) == 0 && countInk(0.675f, true) > 5;
}

static RhiViewportFrame sectionFrame(bool caps) {
    using Vertex = RhiViewportFrame::Vertex;
    using Key = RhiViewportFrame::GeometryKey;
    RhiViewportFrame frame;
    frame.clipPlane = {0, 0, 1, 0};

    const auto rectangle = [](QVector<Vertex> &vertices, float left, float right, float bottom, float top,
                              float depth, const QVector4D &color, bool clip) {
        const QVector3D corners[] = {{left, bottom, depth}, {right, bottom, depth},
                                    {right, top, depth}, {left, top, depth}};
        for (const int index : {0, 1, 2, 0, 2, 3})
            vertices.append({corners[index], {}, color, float(clip)});
    };
    QVector<Vertex> ring, second;
    const QVector4D blue(0, 0, 1, 1);
    // Looking along Z, the walls project to zero area. The front and rear
    // faces leave the same central hole and cover the same material.
    for (const float z : {-0.4f, 0.4f}) {
        rectangle(ring, -0.85f, 0.25f, 0.22f, 0.65f, z, blue, true);
        rectangle(ring, -0.85f, 0.25f, -0.65f, -0.22f, z, blue, true);
        rectangle(ring, -0.85f, -0.55f, -0.22f, 0.22f, z, blue, true);
        rectangle(ring, -0.25f, 0.25f, -0.22f, 0.22f, z, blue, true);
        rectangle(second, -0.12f, 0.8f, -0.44f, 0.44f, z, blue, true);
    }
    for (const auto &solid : {ring, second}) {
        const Key key{Key::Source::Faces, {solid.constData(), nullptr, nullptr}, blue, true};
        const RhiViewportFrame::Geometry mesh{key, [solid] { return solid; }};
        frame.geometry[size_t(Pass::Faces)].append(mesh);
        if (caps) frame.geometry[size_t(Pass::SectionMask)].append(mesh);
    }
    if (caps) frame.sectionCap({{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}});
    rectangle(frame.batches[size_t(Pass::Faces)], -0.59f, -0.34f, 0.31f, 0.52f,
              -0.2f, {0, 1, 0, 1}, false);
    return frame;
}

static bool checkSection(const QImage &frame, bool caps) {
    if (frame.isNull()) return false;
    const auto pixel = [&](float x, float y) {
        return frame.pixelColor(int(x * frame.width()), int(y * frame.height()));
    };
    const QColor background(9, 17, 27);
    if (pixel(0.30f, 0.50f) != background || pixel(0.94f, 0.50f) != background
        || pixel(0.26f, 0.29f) != QColor(0, 255, 0)) return false;
    for (const float start : {0.11f, 0.48f, 0.71f}) {
        int dark = 0, light = 0;
        for (float x = start; x < start + 0.1f; x += 1.0f / frame.width()) {
            const auto ink = pixel(x, 0.5f);
            dark += ink.red() > 100 && ink.red() < 130;
            light += ink.red() > 180 && ink.red() < 215;
            if (!caps && ink != QColor(0, 0, 255)) return false;
        }
        if (caps && (!dark || !light)) return false;
    }
    return true;
}

static RhiViewportFrame glassFrame() {
    RhiViewportFrame frame;
    auto &batch = frame.batches[size_t(Pass::Background)];
    const auto rectangle = [&](float x, float y, const QVector4D &color) {
        const QVector3D corners[] = {{x, y, 0}, {x + 1, y, 0}, {x + 1, y + 1, 0}, {x, y + 1, 0}};
        for (const int index : {0, 1, 2, 0, 2, 3})
            batch.append({corners[index], {}, color, -1.0f});
    };
    rectangle(-1, -1, {0, 0, 0, 1});
    rectangle(0, -1, {1, 0, 0, 1});
    rectangle(-1, 0, {1, 1, 1, 1});
    rectangle(0, 0, {0, 0, 1, 1});
    return frame;
}

static bool checkGlass(ViewportRhiWidget &viewport) {
    const auto raw = viewport.grabFramebuffer();
    if (raw.isNull()) return false;
    const QRect panel(viewport.width() / 4, viewport.height() / 10,
                      viewport.width() / 2, viewport.height() * 6 / 10);
    if (!viewport.glass().setPanel(1, panel, viewport.width() / 10, viewport.height() / 10, true))
        return false;
    const auto blurred = viewport.grabFramebuffer();
    if (!viewport.glass().available() || blurred.size() != raw.size()) return false;

    const auto sample = [&](const QImage &image, float x, float y) {
        return image.pixelColor(int(x * image.width()), int(y * image.height()));
    };
    const auto topEdge = sample(blurred, 0.51f, 0.34f);
    const auto vertical = sample(blurred, 0.65f, 0.51f);
    if (topEdge.red() < 30 || topEdge.red() > 225 || topEdge.blue() < 220
        || vertical.red() < 30 || vertical.blue() < 30
        || sample(blurred, 0.51f, 0.85f) != sample(raw, 0.51f, 0.85f)
        || sample(blurred, 0.26f, 0.11f) != sample(raw, 0.26f, 0.11f)) return false;

    viewport.glass().setPanel(1, panel.translated(-viewport.width(), 0), 16, 10, true);
    if (viewport.grabFramebuffer() != raw) return false;
    viewport.glass().removePanel(1);
    return viewport.grabFramebuffer() == raw;
}

int main(int argc, char **argv) {
    QApplication application(argc, argv);
    const bool requireWindow = application.arguments().contains(QStringLiteral("--require-window"));
    const auto api = ViewportRhiWidget::requestedApi("auto");
    const auto samples = ViewportRhiWidget::probe(api);
    if (samples.isEmpty()) {
        std::cerr << "QRhi: GPU non disponibile\n";
        return requireWindow ? 1 : 77;
    }

    QString device;
    QWidget window;
    bool inspecting = false;
    bool frosting = false;
    bool cutting = false;
    bool caps = false;
    auto inspectedFaces = inspectionFrame().batches[size_t(Pass::Faces)];
    int packedFaces = 0;
    auto *viewport = new ViewportRhiWidget(api, {}, [&] {
        if (frosting) return glassFrame();
        if (cutting) return sectionFrame(caps);
        if (!inspecting) return testFrame();
        auto frame = inspectionFrame();
        frame.batches[size_t(Pass::Faces)].clear();
        using Key = RhiViewportFrame::GeometryKey;
        const Key key{Key::Source::Faces, {inspectedFaces.constData(), nullptr, nullptr}, {}, false};
        frame.geometry[size_t(Pass::Faces)].append({key, [faces = inspectedFaces, &packedFaces] {
            ++packedFaces;
            return faces;
        }});
        return frame;
    },
        [&](const QString &description) { device = description; }, &window);
    viewport->setFixedColorBufferSize(96, 80);
    if (requireWindow) {
        bool submitted = false;
        int failed = 0;
        const auto submission = QObject::connect(viewport, &QRhiWidget::frameSubmitted, &window,
                                                 [&] { submitted = true; });
        const auto failure = QObject::connect(viewport, &QRhiWidget::renderFailed, &window, [&] { ++failed; });
        window.resize(320, 240);
        viewport->setGeometry(window.rect());
        window.show();
        QElapsedTimer timer;
        timer.start();
        while (!submitted && !failed && timer.elapsed() < 5000) {
            application.processEvents();
            QThread::msleep(5);
        }
        QObject::disconnect(submission);
        QObject::disconnect(failure);
        if (!submitted || failed) {
            std::cerr << "QRhi: composizione nella finestra non riuscita\n";
            return 1;
        }
    }

    if (!checkPixels(viewport->grabFramebuffer(), QSize(96, 80))) {
        std::cerr << "QRhi: profondita, ritaglio, luce, trasparenza o griglia non corretti\n";
        return 1;
    }
    viewport->setFixedColorBufferSize(137, 95);
    if (samples.contains(4)) viewport->setSampleCount(4);
    if (!checkPixels(viewport->grabFramebuffer(), QSize(137, 95))) {
        std::cerr << "QRhi: resize o MSAA non corretti\n";
        return 1;
    }
    inspecting = true;
    if (!checkInspection(viewport->grabFramebuffer())) {
        std::cerr << "QRhi: evidenziazione, zebra, mappa o visibilità delle linee di analisi non corrette\n";
        return 1;
    }
    const int firstPacking = packedFaces;
    if (firstPacking == 0 || !checkInspection(viewport->grabFramebuffer()) || packedFaces != firstPacking) {
        std::cerr << "QRhi: geometria immutata ricreata tra fotogrammi\n";
        return 1;
    }
    // Cambia il buffer sorgente sullo stesso widget. Il puntatore precedente
    // resta vivo nella cache finché la passata nuova è pronta.
    for (auto &vertex : inspectedFaces) vertex.color = {0, 0.3f, 0, 1};
    const auto changed = viewport->grabFramebuffer();
    if (changed.isNull() || changed.pixelColor(changed.width() * 23 / 100, changed.height() / 2).green() < 65
        || packedFaces != firstPacking + 1) {
        std::cerr << "QRhi: geometria modificata non sostituita\n";
        return 1;
    }
    cutting = true;
    caps = true;
    if (!checkSection(viewport->grabFramebuffer(), true)) {
        std::cerr << "QRhi: stencil, fori o occlusione della sezione non corretti\n";
        return 1;
    }
    caps = false;
    if (!checkSection(viewport->grabFramebuffer(), false)) {
        std::cerr << "QRhi: disattivazione della campitura di sezione non riuscita\n";
        return 1;
    }
    frosting = true;
    if (!checkGlass(*viewport)) {
        std::cerr << "QRhi: blur, maschera del pannello o composizione del frame non corretti\n";
        return 1;
    }
    std::cout << device.toStdString() << ", campioni " << viewport->sampleCount() << '\n';
    return 0;
}

#ifndef FORGECAD_SKETCH_MARKERS_H
#define FORGECAD_SKETCH_MARKERS_H

#include <QColor>
#include <QPainterPath>
#include <QPicture>
#include <QVector>
#include <functional>

namespace ForgeCad::Gui {

// Parte del fotogramma, senza riferimenti allo schizzo o alla camera correnti.
// Le guide precedono i punti, le frecce e il resto delle annotazioni li seguono.
struct SketchMarkerLayer {
    struct Batch {
        QVector<QPointF> points;
        QColor color;
    };
    QVector<Batch> batches;
    QPainterPath arrows;
    QPicture foreground;
    // Simboli fra quote e selezione. Il callback conserva solo dati del frame.
    std::function<void(QPainter &)> paintConstraints;
    QPicture overlay;

    void paint(QPainter &painter) const;
};

} // namespace ForgeCad::Gui
#endif

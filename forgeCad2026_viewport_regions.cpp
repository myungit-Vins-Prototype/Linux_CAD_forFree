#include "forgeCad2026_viewport_internal.h"
#include "cad_sketch_regions.h"

#include <cstring>

// Aree racchiuse degli schizzi nella vista: riconoscimento con cache,
// evidenziazione e scelta, nello schizzo e dai pannelli di estrusione e
// rivoluzione. La geometria e' in cad_sketch_regions; qui i campioni servono
// solo a disegnare.

struct SketchAreaView {
    SketchObject source;  // geometria riconosciuta (dati condivisi con lo schizzo)
    ForgeCad::SketchAreas areas;
    QVector<QVector<QVector<QPointF>>> loops;  // per area, coordinate dello schizzo
    QVector<QRectF> bounds;
    bool unrecognized = false;  // incontri fra tratti non risolti
    // Ultima traduzione dei riferimenti in aree.
    mutable bool resolved = false;
    mutable QVector<SketchRegionRef> references, unresolved;
    mutable QVector<int> chosen;
};

namespace {

template <class T> bool sameData(const QVector<T> &a, const QVector<T> &b) {
    return a.size() == b.size() && (a.constData() == b.constData() || a.isEmpty()
                                    || std::memcmp(a.constData(), b.constData(), std::size_t(a.size()) * sizeof(T)) == 0);
}

// Stessi tratti: contano geometria, costruzione e identita', non i vincoli.
bool sameProfile(const SketchObject &a, const SketchObject &b) {
    if (!sameData(a.segments, b.segments) || !sameData(a.constructionSegments, b.constructionSegments)
        || !sameData(a.segmentSources.ids, b.segmentSources.ids) || a.segmentSources.next != b.segmentSources.next
        || !sameData(a.curveSources.ids, b.curveSources.ids) || a.curveSources.next != b.curveSources.next
        || a.curves.size() != b.curves.size()) return false;
    if (a.curves.constData() == b.curves.constData()) return true;
    for (int i = 0; i < a.curves.size(); ++i) {
        const CurveObject &x = a.curves.at(i), &y = b.curves.at(i);
        if (x.tool != y.tool || x.sides != y.sides || x.degree != y.degree || x.construction != y.construction
            || x.referenceCurve != y.referenceCurve || !sameData(x.controlPoints, y.controlPoints) || !sameData(x.weights, y.weights)
            || !sameData(x.tangentHandles, y.tangentHandles) || !sameData(x.knots, y.knots)) return false;
    }
    return true;
}

}

const SketchAreaView *CadViewport::sketchAreaView(int sketch) const {
    if (sketch < 0 || sketch >= sketches_.size()) return nullptr;
    const SketchObject &source = sketches_.at(sketch);
    if (sketchAreaView_ && sameProfile(sketchAreaView_->source, source)) return sketchAreaView_.get();
    auto view = std::make_shared<SketchAreaView>();
    view->source.segments = source.segments;
    view->source.constructionSegments = source.constructionSegments;
    view->source.curves = source.curves;
    view->source.segmentSources = source.segmentSources;
    view->source.curveSources = source.curveSources;
    try {
        view->areas = ForgeCad::sketchAreas(source);
        for (const auto &cell : view->areas.arrangement.cells) {
            QVector<QVector<QPointF>> loops;
            QPolygonF outline;
            for (const auto &loop : cell.loops) {
                QVector<QPointF> points;
                for (const auto &side : loop) {
                    const auto &segment = view->areas.arrangement.edges[std::size_t(side.edge)].segment;
                    QVector<QPointF> piece;
                    const double size = std::sqrt(cell.area);
                    ForgeCad::sampleCurve(*segment.curve, segment.range, 0.09, 1e-3 * size, piece);
                    if (!side.forward) std::reverse(piece.begin(), piece.end());
                    points += piece;
                }
                outline += QPolygonF(points);
                loops.append(points);
            }
            view->loops.append(loops);
            view->bounds.append(outline.boundingRect());
        }
    } catch (const std::exception &) {
        // Incontri fra tratti non risolti: lo schizzo resta usabile senza aree.
        view->unrecognized = true;
        view->areas = {};
        view->loops.clear();
        view->bounds.clear();
    }
    sketchAreaView_ = std::move(view);
    return sketchAreaView_.get();
}

QVector<int> CadViewport::sketchAreasOf(int sketch, const QVector<SketchRegionRef> &references, int *missing) const {
    if (missing) *missing = 0;
    if (references.isEmpty()) return {};
    const auto *view = sketchAreaView(sketch);
    if (!view) return {};
    if (!view->resolved || view->references != references) {
        view->unresolved.clear();
        try {
            view->chosen = ForgeCad::referencedSketchAreas(view->areas, references, &view->unresolved);
        } catch (const std::exception &) {
            view->chosen.clear();
            view->unresolved = references;
        }
        view->references = references;
        view->resolved = true;
    }
    if (missing) *missing = int(view->unresolved.size());
    return view->chosen;
}

int CadViewport::shownAreaSketch() const {
    if (areaPickChanged_) return refPicking_ || edgePicking_ ? -1 : areaPickSketch_;
    // Durante un trascinamento le aree cambiano a ogni passo: si ricalcolano al rilascio.
    const bool dragging = pointDragActive_ || draggingControlPoint_ || bodyDragSegment_ >= 0 || circleRadiusDrag_ >= 0;
    if (!sketchMode_ || sketchViewUnlocked_ || drawingTool_ != DrawingTool::Select || dragging || sketchOffsetSelectionCallback_) return -1;
    return activeSketch_;
}

int CadViewport::sketchAreaAtPointer(const QPoint &position) const {
    const int sketch = shownAreaSketch();
    if (sketch < 0) return -1;
    QPointF point;
    if (!areaPickChanged_) point = screenToSketchPoint(position);
    else if (!rayToSketchPlane(position, sketches_.at(sketch), point)) return -1;
    const auto *view = sketchAreaView(sketch);
    if (!view) return -1;
    for (int area = 0; area < view->bounds.size(); ++area)
        if (view->bounds.at(area).adjusted(-1e-9, -1e-9, 1e-9, 1e-9).contains(point)) return ForgeCad::sketchAreaAt(view->areas, point);
    return -1;
}

void CadViewport::hoverSketchArea(int area) {
    if (area == sketchAreaHover_) return;
    sketchAreaHover_ = area;
    update();
}

const QVector<SketchRegionRef> &CadViewport::selectedSketchRegions() const { return sketchRegions_; }

void CadViewport::clearSketchRegions() {
    sketchRegions_.clear();
    sketchAreaHover_ = sketchAreaPress_ = -1;
    update();
}

QVector<SketchRegionRef> CadViewport::toggledSketchRegions(int sketch, int area, const QVector<SketchRegionRef> &current) const {
    const auto *view = sketchAreaView(sketch);
    if (!view) return current;
    QVector<SketchRegionRef> references;
    // I riferimenti che non si ritrovano piu' lasciano il posto alla scelta nuova.
    sketchAreasOf(sketch, current);
    for (const SketchRegionRef &reference : current)
        if (!view->unresolved.contains(reference)) references.append(reference);
    ForgeCad::toggleSketchArea(view->areas, area, references);
    return references;
}

void CadViewport::selectSketchArea(int area, bool additive) {
    if (area < 0) sketchRegions_.clear();
    else {
        try {
            sketchRegions_ = toggledSketchRegions(activeSketch_, area, additive ? sketchRegions_ : QVector<SketchRegionRef>());
        } catch (const std::exception &failure) {
            showStatus(QString::fromUtf8(failure.what()));
            return;
        }
        showStatus(sketchRegions_.isEmpty() ? QStringLiteral("Nessuna area selezionata.")
            : sketchAreasText(activeSketch_, sketchRegions_) + QStringLiteral(". Estrusione e Rivoluzione useranno solo la selezione; Maiusc+clic aggiunge o toglie."));
    }
    update();
}

QString CadViewport::sketchAreasText(int sketch, const QVector<SketchRegionRef> &references) const {
    if (references.isEmpty()) {
        const auto *view = sketchAreaView(sketch);
        return view && view->unrecognized ? QStringLiteral("Tutto il profilo. Aree non riconosciute: controlla i tratti sovrapposti.")
                                          : QStringLiteral("Tutto il profilo");
    }
    int missing = 0;
    const auto areas = sketchAreasOf(sketch, references, &missing);
    const auto *view = sketchAreaView(sketch);
    double total = 0.0;
    for (int area : areas) total += view->areas.arrangement.cells[std::size_t(area)].area;
    QString text = areas.size() == 1 ? QStringLiteral("1 area, ") : QStringLiteral("%1 aree, ").arg(areas.size());
    text += ForgeCad::formatArea(total, 3, true, this);
    if (missing > 0) text = areas.isEmpty() ? QString() : text + QStringLiteral("; ");
    if (missing == 1) text += QStringLiteral("1 area da scegliere di nuovo");
    else if (missing > 1) text += QStringLiteral("%1 aree da scegliere di nuovo").arg(missing);
    return text;
}

int CadViewport::sketchAreaCount(int sketch) const {
    const auto *view = sketchAreaView(sketch);
    return view ? view->areas.count() : 0;
}

QVector<SketchRegionRef> CadViewport::initialSketchRegions(int sketch) const {
    if (sketchMode_ && sketch == activeSketch_ && !sketchRegions_.isEmpty()) return sketchRegions_;
    // Un solo contorno chiuso ma con tratti che sporgono: il profilo intero non
    // lo descrive, l'area si'.
    const auto *view = sketchAreaView(sketch);
    if (!view || !view->areas.divided() || view->areas.count() != 1) return {};
    return {ForgeCad::sketchAreaReference(view->areas, 0)};
}

void CadViewport::beginSketchAreaPick(int sketch, const QVector<SketchRegionRef> &references,
                                      std::function<void(const QVector<SketchRegionRef> &)> changed) {
    areaPickSketch_ = sketch;
    areaPickReferences_ = references;
    areaPickChanged_ = std::move(changed);
    sketchAreaHover_ = -1;
    update();
}

void CadViewport::endSketchAreaPick() {
    areaPickChanged_ = {};
    areaPickReferences_.clear();
    areaPickSketch_ = sketchAreaHover_ = -1;
    update();
}

bool CadViewport::pickSketchArea(const QPoint &position) {
    if (!areaPickChanged_) return false;
    const int area = sketchAreaAtPointer(position);
    if (area < 0) return false;
    try {
        areaPickReferences_ = toggledSketchRegions(areaPickSketch_, area, areaPickReferences_);
    } catch (const std::exception &failure) {
        showStatus(QString::fromUtf8(failure.what()));
        return true;
    }
    const auto changed = areaPickChanged_;
    changed(areaPickReferences_);
    update();
    return true;
}

bool CadViewport::sketchRegionsCenter(int sketch, const QVector<SketchRegionRef> &references, QPointF &center) const {
    const auto areas = sketchAreasOf(sketch, references);
    if (areas.isEmpty()) return false;
    QRectF bounds;
    for (int area : areas) bounds |= sketchAreaView(sketch)->bounds.at(area);
    center = bounds.center();
    return true;
}

void CadViewport::drawSketchAreas(QPainter &painter) {
    const int sketch = shownAreaSketch();
    if (sketch < 0) return;
    const auto *view = sketchAreaView(sketch);
    if (!view || view->loops.isEmpty()) return;
    const auto &references = areaPickChanged_ ? areaPickReferences_ : sketchRegions_;
    const auto chosen = sketchAreasOf(sketch, references);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    for (int area = 0; area < view->loops.size(); ++area) {
        const bool selected = chosen.contains(area), hovered = area == sketchAreaHover_;
        QColor fill = selected ? kSelectionColor : kHoverColor;
        fill.setAlpha(selected ? (hovered ? 120 : 85) : hovered ? 80 : 22);
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        for (const auto &loop : view->loops.at(area)) {
            path.addPolygon(QPolygonF(projectSketchPolyline(loop, sketches_.at(sketch))));
            path.closeSubpath();
        }
        QColor outline = fill;
        outline.setAlpha(selected || hovered ? 230 : 110);
        // Nello schizzo i tratti sono gia' disegnati; fuori lo schizzo puo' essere nascosto.
        painter.setPen(selected || hovered || areaPickChanged_ ? QPen(outline, selected || hovered ? 2.0 : 1.0) : QPen(Qt::NoPen));
        painter.setBrush(fill);
        painter.drawPath(path);
    }
    painter.restore();
}

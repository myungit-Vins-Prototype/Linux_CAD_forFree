#include "forgeCad2026_viewport_internal.h"
#include "cad_mesh_edges.h"
#include "cad_thread.h"
#include "cad_sketch_markers.h"
#include <QCache>
#include <QPaintEngine>
#include <memory>

#include <QDialog>
#include <QImage>
#include <QLocale>
#include <QRegion>
#include <QTextOption>
#include <cmath>
#include <limits>
#include <optional>

namespace {
const QColor kSketchSegmentColor(255, 191, 38);
const QColor kSketchTrimDiscardColor(255, 80, 70);
}

void CadViewport::showBuildDiagnostic(const QString &error, const ForgeCad::BuildDiagnostic &diagnostic) {
    if (error.isEmpty()) {
        clearBuildDiagnostic();
        return;
    }
    ++buildDiagnosticRevision_;
    buildDiagnosticPanel_.clear();
    buildDiagnosticFromHistory_ = false;
    buildDiagnosticError_ = error;
    buildDiagnostic_ = diagnostic;
    update();
}

void CadViewport::clearBuildDiagnostic() {
    if (buildDiagnosticError_.isEmpty()) return;
    ++buildDiagnosticRevision_;
    buildDiagnosticPanel_.clear();
    buildDiagnosticFromHistory_ = false;
    buildDiagnosticError_.clear();
    buildDiagnostic_ = {};
    update();
}

namespace {

// Gli overlay arrivano dopo la risoluzione del framebuffer multisample della scena.
// Il motore raster di Qt calcola la copertura dei bordi anche senza campioni GL.
template<class Draw>
void paintSmoothOverlay(QPainter &target, const QRectF &bounds, Draw draw) {
    if (bounds.isEmpty()) return;
    const qreal dpr = target.device()->devicePixelRatioF();
    const QRect pixels = QRectF(bounds.topLeft() * dpr, bounds.size() * dpr).toAlignedRect();
    QImage layer(pixels.size(), QImage::Format_ARGB32_Premultiplied);
    if (layer.isNull()) {
        target.save();
        target.setRenderHint(QPainter::Antialiasing);
        draw(target);
        target.restore();
        return;
    }
    layer.setDevicePixelRatio(dpr);
    layer.setDotsPerMeterX(qRound(target.device()->logicalDpiX() / 0.0254));
    layer.setDotsPerMeterY(qRound(target.device()->logicalDpiY() / 0.0254));
    layer.fill(Qt::transparent);
    const QPointF origin = QPointF(pixels.topLeft()) / dpr;
    {
        QPainter raster(&layer);
        raster.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
        raster.setFont(target.font());
        raster.setLayoutDirection(target.layoutDirection());
        raster.translate(-origin);
        draw(raster);
    }
    target.drawImage(origin, layer);
}

// Restituisce un tratto effettivamente visibile anche se entrambi gli estremi
// sono fuori campo. Il richiamo termina sulla polilinea diagnostica.
std::optional<QLineF> visibleDiagnosticSegment(QPointF a, QPointF b, const QRectF &rect) {
    double lo = 0.0, hi = 1.0;
    const auto clip = [&](double start, double end, double min, double max) {
        if (start == end) return start >= min && start <= max;
        double first = (min - start) / (end - start);
        double last = (max - start) / (end - start);
        if (first > last) std::swap(first, last);
        lo = std::max(lo, first);
        hi = std::min(hi, last);
        return lo <= hi;
    };
    if (!clip(a.x(), b.x(), rect.left(), rect.right()) || !clip(a.y(), b.y(), rect.top(), rect.bottom()))
        return std::nullopt;
    const QLineF segment(a, b);
    return QLineF(segment.pointAt(lo), segment.pointAt(hi));
}

QRectF lightGuideBounds(const QRectF &viewport, const QRectF &panel, const QPointF &source) {
    if (panel.isEmpty()) return viewport;
    const std::array<QRectF, 4> sides{
        QRectF(viewport.topLeft(), QPointF(panel.left(), viewport.bottom())),
        QRectF(QPointF(panel.right(), viewport.top()), viewport.bottomRight()),
        QRectF(viewport.topLeft(), QPointF(viewport.right(), panel.top())),
        QRectF(QPointF(viewport.left(), panel.bottom()), viewport.bottomRight())
    };
    QRectF nearest = viewport;
    double nearestDistance = std::numeric_limits<double>::infinity();
    for (const auto &side : sides) {
        if (side.width() < 130 || side.height() < 48) continue;
        const QRectF safe = side.adjusted(20, 20, -20, -20);
        const double x = qBound(safe.left(), source.x(), safe.right());
        const double y = qBound(safe.top(), source.y(), safe.bottom());
        const double distance = std::hypot(x - source.x(), y - source.y());
        if (distance < nearestDistance) {
            nearest = side;
            nearestDistance = distance;
        }
    }
    return nearest;
}

void paintSceneLightGuide(QPainter &painter, const QRectF &viewport, const QRectF &editor,
                          const QPointF &source, const QPointF &target, const QSizeF &panel,
                          const ForgeCad::SceneLight &light, const QString &name) {
    if (!std::isfinite(source.x()) || !std::isfinite(source.y())
        || !std::isfinite(target.x()) || !std::isfinite(target.y())) return;
    const QRectF bounds = lightGuideBounds(viewport, editor, source);
    const QRectF safe = bounds.adjusted(20, 20, -20, -20);
    if (safe.isEmpty()) return;
    const bool offscreen = !safe.contains(source);
    QPointF marker = source;
    if (offscreen) {
        const auto visible = visibleDiagnosticSegment(target, source, safe);
        marker = visible ? visible->p2()
            : QPointF(qBound(safe.left(), source.x(), safe.right()), qBound(safe.top(), source.y(), safe.bottom()));
    }

    const float alpha = light.enabled ? 1.0f : 0.65f;
    const QColor accent = QColor::fromRgbF(.36f + .64f * light.color.redF(), .36f + .64f * light.color.greenF(),
                                           .36f + .64f * light.color.blueF(), alpha);
    const QColor halo(15, 20, 28, 230);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setClipRect(viewport, Qt::IntersectClip);
    painter.setBrush(Qt::NoBrush);
    if (!panel.isEmpty()) {
        const QSizeF size = offscreen ? QSizeF(16, 28) : panel;
        painter.save();
        painter.translate(marker);
        painter.rotate(-light.rotationDegrees); // Y dello schermo verso il basso
        painter.setPen(QPen(accent, 1.4, Qt::DashLine));
        painter.drawRect(QRectF(-size.width() / 2, -size.height() / 2, size.width(), size.height()));
        painter.restore();
    }

    const QPointF delta = target - source;
    const double length = std::hypot(delta.x(), delta.y());
    if (length > 2.0) {
        const QPointF dir = delta / length;
        const QPointF cross(-dir.y(), dir.x());
        const QPointF tail = marker + 8.0 * dir;
        const QPointF tip = marker + qBound(24.0, length, 52.0) * dir;
        QPainterPath arrow;
        arrow.moveTo(tail);
        arrow.lineTo(tip);
        arrow.lineTo(tip - 9.0 * dir + 4.5 * cross);
        arrow.moveTo(tip);
        arrow.lineTo(tip - 9.0 * dir - 4.5 * cross);
        painter.setPen(QPen(halo, 4.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(arrow);
        painter.setPen(QPen(accent, 2.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(arrow);
    }

    painter.setPen(QPen(accent, 1.6));
    painter.setBrush(halo);
    painter.drawEllipse(marker, 6, 6);
    if (length <= 2.0 && light.offset.z() > 0) {
        // La direzione verso il centro entra nel piano della vista.
        painter.drawLine(marker - QPointF(2.5, 2.5), marker + QPointF(2.5, 2.5));
        painter.drawLine(marker + QPointF(-2.5, 2.5), marker + QPointF(2.5, -2.5));
    } else {
        painter.setBrush(accent);
        painter.drawEllipse(marker, 1.8, 1.8);
    }

    const QString depth = QLocale().toString(light.offset.z(), 'f', 2);
    QString text = QStringLiteral("%1 · Z %2%3").arg(name, light.offset.z() > 0 ? QStringLiteral("+") : QString(), depth);
    if (editor.contains(source)) text += QStringLiteral(" · dietro il pannello");
    else if (!viewport.contains(source)) text += QStringLiteral(" · fuori campo");
    if (!light.enabled) text += QStringLiteral(" · spenta");
    const auto metrics = painter.fontMetrics();
    text = metrics.elidedText(text, Qt::ElideRight, qMax(0, int(bounds.width()) - 20));
    const QSizeF label(metrics.horizontalAdvance(text) + 12, metrics.height() + 6);
    const QPointF labelPosition(
        qBound(bounds.left() + 4, marker.x() + 12, bounds.right() - label.width() - 4),
        qBound(bounds.top() + 4, marker.y() - label.height() - 8, bounds.bottom() - label.height() - 4));
    const QRectF badge(labelPosition, label);
    painter.setBrush(halo);
    painter.setPen(Qt::NoPen);
    painter.drawRoundedRect(badge, 4, 4);
    painter.setPen(accent);
    painter.drawText(badge.adjusted(6, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
    painter.restore();
}

} // namespace

void CadViewport::drawBuildDiagnostic(QPainter &painter) const {
    if (buildDiagnosticError_.isEmpty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);

    const QColor accent(255, 111, 101);
    const QColor outline(30, 14, 20);
    const QRectF viewport(rect());
    const QPointF center = viewport.center();
    QPainterPath strokes;
    QVector<QPointF> points;
    QVector<QPointF> targets, offscreenTargets;
    for (const auto &path : buildDiagnostic_.paths) {
        QPointF start, anchor, nearest;
        double longest = -1.0;
        double nearestDistance = std::numeric_limits<double>::infinity();
        qsizetype runLength = 0;
        for (const QVector3D &world : path) {
            const QPointF screen = projectWorldPoint(world);
            if (!std::isfinite(screen.x()) || !std::isfinite(screen.y())) {
                if (runLength == 1) points.append(start);
                runLength = 0;
                continue;
            }
            if (runLength > 0) {
                const auto visible = visibleDiagnosticSegment(strokes.currentPosition(), screen, viewport);
                if (visible && visible->length() > longest) {
                    longest = visible->length();
                    anchor = visible->center();
                }
            }
            if (longest < 0) {
                if (viewport.contains(screen)) {
                    anchor = screen;
                    longest = 0.0;
                } else {
                    const double distance = QLineF(center, screen).length();
                    if (distance < nearestDistance) {
                        nearestDistance = distance;
                        nearest = screen;
                    }
                }
            }
            if (runLength == 0) {
                start = screen;
                strokes.moveTo(screen);
                runLength = 1;
            } else if (strokes.currentPosition() != screen) {
                strokes.lineTo(screen);
                ++runLength;
            }
        }
        if (runLength == 1) points.append(start);
        if (longest >= 0) targets.append(anchor);
        else if (std::isfinite(nearestDistance)) offscreenTargets.append(nearest);
    }

    const QString message = buildDiagnostic_.context.isEmpty() ? buildDiagnosticError_
        : buildDiagnosticError_ + QLatin1Char('\n') + buildDiagnostic_.context;
    painter.setFont(uiFont(10, QFont::DemiBold));
    QTextOption textLayout(Qt::AlignLeft | Qt::AlignVCenter);
    textLayout.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    const auto measure = [&](int width) {
        const auto text = painter.boundingRect(QRectF(0, 0, width, 0), message, textLayout);
        return QSize(qCeil(text.width()), qCeil(text.height()));
    };
    const QRect bounds = rect().adjusted(12, 12, -12, -12);
    QRegion available(bounds);
    for (QWidget *widget : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (widget != annotationSurface_ && widget != bgfxSurface_ && widget != glPaintDevice()
            && widget->isVisible() && !widget->isWindow())
            available -= widget->geometry().adjusted(-8, -8, 8, 8);
    }
    QRect label;
    qsizetype coveredTargets = std::numeric_limits<qsizetype>::max();
    for (const QRect &area : available) {
        const int textWidth = qMin(420, area.width() - 20);
        if (textWidth < 60) continue;
        const QSize text = measure(textWidth);
        const QSize labelSize(qMin(text.width(), textWidth) + 20, text.height() + 14);
        if (labelSize.height() > area.height()) continue;
        const int right = area.right() - labelSize.width() + 1;
        const int bottom = area.bottom() - labelSize.height() + 1;
        for (const QPoint &origin : {QPoint(area.left(), bottom), QPoint(right, bottom),
                                     area.topLeft(), QPoint(right, area.top())}) {
            const QRect candidate(origin, labelSize);
            const QRectF margin = candidate.adjusted(-7, -7, 7, 7);
            const auto covered = std::count_if(targets.begin(), targets.end(),
                [&](const QPointF &p) { return margin.contains(p); });
            if (covered < coveredTargets || (covered == coveredTargets && candidate.bottom() > label.bottom())) {
                coveredTargets = covered;
                label = candidate;
            }
        }
    }
    if (!label.isValid() && bounds.width() > 20 && bounds.height() > 14) {
        const int textWidth = qMin(420, bounds.width() - 20);
        const QSize text = measure(textWidth);
        const int labelHeight = qMin(bounds.height(), text.height() + 14);
        label = QRect(bounds.left(), bounds.bottom() - labelHeight + 1, textWidth + 20, labelHeight);
    }
    if (label.isValid()) available -= label.adjusted(-6, -6, 6, 6);
    QPainterPath arrowheads;
    for (const QPointF &offscreenTarget : offscreenTargets) {
        QPointF tip;
        QPointF direction;
        double bestDistance = std::numeric_limits<double>::infinity();
        for (const QRect &area : available) {
            const QRectF inset = QRectF(area).adjusted(12, 12, -12, -12);
            if (!inset.isValid()) continue;
            const QPointF delta = offscreenTarget - inset.center();
            const double length = std::hypot(delta.x(), delta.y());
            if (length == 0.0 || !std::isfinite(length)) continue;
            // Incontra il primo lato del riquadro lungo il raggio verso il bersaglio.
            const double scale = 0.5 / qMax(std::abs(delta.x()) / inset.width(),
                                           std::abs(delta.y()) / inset.height());
            const QPointF candidate = inset.center() + scale * delta;
            const double distance = length * (1.0 - scale);
            if (distance < bestDistance) {
                bestDistance = distance;
                tip = candidate;
                direction = delta / length;
            }
        }
        if (std::isfinite(bestDistance)) {
            const QPointF base = tip - 12.0 * direction;
            const QPointF side(-direction.y(), direction.x());
            targets.append(tip);
            arrowheads.addPolygon(QPolygonF{tip, base + 5.0 * side, base - 5.0 * side});
            arrowheads.closeSubpath();
        }
    }
    QRectF inkBounds;
    if (label.isValid()) inkBounds = QRectF(label).adjusted(-2, -2, 2, 2);
    if (!strokes.isEmpty()) inkBounds |= strokes.controlPointRect().adjusted(-5, -5, 5, 5);
    if (!arrowheads.isEmpty()) inkBounds |= arrowheads.controlPointRect().adjusted(-3, -3, 3, 3);
    for (const auto &point : points)
        inkBounds |= QRectF(point - QPointF(8, 8), QSizeF(16, 16));
    paintSmoothOverlay(painter, inkBounds.intersected(viewport), [&](QPainter &layer) {
        if (label.isValid()) {
            QPainterPath leaders;
            for (const auto &target : targets) {
                leaders.moveTo(QRectF(label).center());
                leaders.lineTo(target);
            }
            layer.setBrush(Qt::NoBrush);
            layer.setPen(QPen(outline, 3.0));
            layer.drawPath(leaders);
            layer.setPen(QPen(QColor(255, 177, 164), 1.4));
            layer.drawPath(leaders);
        }
        layer.setBrush(Qt::NoBrush);
        layer.setPen(QPen(outline, 7.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        layer.drawPath(strokes);
        layer.setPen(QPen(accent, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        layer.drawPath(strokes);
        for (const QPointF &point : points) {
            layer.setPen(QPen(outline, 2.0));
            layer.setBrush(accent);
            layer.drawEllipse(point, 6.0, 6.0);
        }

        layer.setPen(QPen(outline, 2.0));
        layer.setBrush(accent);
        arrowheads.setFillRule(Qt::WindingFill);
        layer.drawPath(arrowheads);
        if (label.isValid()) {
            layer.setPen(QPen(accent, 1.5));
            layer.setBrush(QColor(31, 19, 26));
            layer.drawRoundedRect(label, 5.0, 5.0);
            layer.setPen(Qt::white);
            layer.drawText(QRectF(label.adjusted(10, 7, -10, -7)), message, textLayout);
        }
    });
    painter.restore();
}

void CadViewport::drawSelectionBox(QPainter &painter) const {
    if (!boxSelecting_) return;
    const bool window = boxWindowMode();
    const QColor color = window ? QColor(90, 170, 255) : QColor(110, 230, 140);
    painter.save();
    painter.setPen(QPen(color, 1.2, window ? Qt::SolidLine : Qt::DashLine));
    painter.setBrush(QColor(color.red(), color.green(), color.blue(), 40));
    painter.drawRect(boxRect());
    painter.restore();
}

void CadViewport::drawMeasureOverlay(QPainter &painter) const {
    if (!measureValid_) return;
    const QPointF a = projectWorldPoint(measureFrom_), b = projectWorldPoint(measureTo_);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QColor accent(255, 170, 60);
    painter.setPen(QPen(QColor(0, 0, 0, 150), 4.0, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(a, b);
    painter.setPen(QPen(accent, 2.0, Qt::DashLine, Qt::RoundCap));
    painter.drawLine(a, b);
    painter.setPen(QPen(Qt::black, 1.0));
    painter.setBrush(accent);
    painter.drawEllipse(a, 4.5, 4.5);
    painter.drawEllipse(b, 4.5, 4.5);
    if (!measureLabel_.isEmpty()) {
        QFont font = uiFont(10, QFont::DemiBold);
        painter.setFont(font);
        const QFontMetricsF metrics(font);
        const QPointF middle = 0.5 * (a + b) + QPointF(10.0, -12.0);
        QRectF box(middle, QSizeF(metrics.horizontalAdvance(measureLabel_) + 12.0, metrics.height() + 6.0));
        box.moveTo(qBound(2.0, box.left(), qMax(2.0, width() - box.width() - 2.0)), qBound(2.0, box.top(), qMax(2.0, height() - box.height() - 2.0)));
        painter.setPen(QPen(accent, 1.2));
        painter.setBrush(QColor(25, 28, 34, 225));
        painter.drawRoundedRect(box, 4.0, 4.0);
        painter.setPen(QColor(255, 225, 180));
        painter.drawText(box, Qt::AlignCenter, measureLabel_);
    }
    painter.restore();
}

void CadViewport::drawOffsetDirection(QPainter &painter) const {
    if (!offsetDirection_) return;
    const auto &indicator = *offsetDirection_;
    const QPointF origin = projectWorldPoint(indicator.origin);
    const QVector3D axis = camera_.modelViewMatrix().mapVector(indicator.axis);
    const QPointF projected(axis.x(), -axis.y());
    const double length = pointLength(projected);
    const QColor ink(255, 183, 71), outline(42, 29, 17);
    // La freccia arriva a 50 pixel logici dal punto di applicazione.
    const QRectF bounds(origin - QPointF(54, 54), QSizeF(108, 108));
    paintSmoothOverlay(painter, bounds.intersected(QRectF(rect())), [&](QPainter &layer) {
        for (int side : {1, -1}) {
            if (side < 0 && !indicator.symmetric) break;
            if (length < 0.08) {
                // Lungo la vista: punta verso l'osservatore (punto), coda verso l'interno (croce).
                const QPointF p = origin + QPointF(indicator.symmetric ? side * 8.0 : 0.0, 0);
                layer.setPen(QPen(ink, 2));
                layer.setBrush(outline);
                layer.drawEllipse(p, 7.0, 7.0);
                if (side * axis.z() > 0) {
                    layer.setBrush(ink);
                    layer.drawEllipse(p, 2.0, 2.0);
                } else {
                    layer.drawLine(p + QPointF(-3, -3), p + QPointF(3, 3));
                    layer.drawLine(p + QPointF(-3, 3), p + QPointF(3, -3));
                }
            } else {
                const QPointF direction = side * projected / length;
                const QPointF across(-direction.y(), direction.x());
                const QPointF tip = origin + 50.0 * direction;
                const QPointF base = tip - 15.0 * direction;
                layer.setPen(QPen(outline, 5.0, Qt::SolidLine, Qt::RoundCap));
                layer.drawLine(origin, base);
                layer.setPen(QPen(ink, 2.5, Qt::SolidLine, Qt::RoundCap));
                layer.drawLine(origin, base);
                layer.setPen(QPen(outline, 1.0));
                layer.setBrush(ink);
                layer.drawPolygon(QPolygonF{tip, base + 6.0 * across, base - 6.0 * across});
            }
        }
    });
}

void CadViewport::drawFeatureHandle(QPainter &painter) {
    if (!featureHandleGeometry(featureHandleOrigin_, featureHandleAxis_, featureHandleRadial_)) {
        featureHandlePath_.clear();
        if (featureHandleBox_) featureHandleBox_->hide();
        return;
    }
    const bool angular = angularFeatureHandle();
    const bool plane = featureHandleDefinition_.feature == BodyFeature::DatumPlane;
    const double value = featureHandleValue();
    const float unit = camera_.zoom_ / qMax(1, height());
    featureHandleRadius_ = 90.0f * unit;
    featureHandlePath_.clear();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(255, 194, 100), 1.5, Qt::DashLine));
    if (angular) {
        const int steps = qMax(2, int(std::abs(value) / 3.0));
        for (int k = 0; k <= steps; ++k)
            featureHandlePath_ << projectWorldPoint(featureHandleOrigin_ + featureHandleRadius_ * featureHandleRadialAt(value * k / steps));
        const auto start = plane ? featureHandleOrigin_ : featureHandleSketchCenter(featureHandleDefinition_);
        painter.drawLine(projectWorldPoint(start), featureHandlePath_.first());
        painter.drawLine(projectWorldPoint(featureHandleOrigin_), featureHandlePath_.last());
    } else {
        // Nella simmetrica il parametro rappresenta la distanza totale.
        const double length = featureHandleDefinition_.extrudeSides == 1 ? value * 0.5 : value;
        featureHandlePath_ << projectWorldPoint(featureHandleOrigin_) << projectWorldPoint(featureHandleOrigin_ + float(length) * featureHandleAxis_);
    }
    painter.setPen(QPen(QColor(255, 174, 70), featureHandleDragging_ ? 4.0 : 3.0, Qt::SolidLine, Qt::RoundCap));
    painter.drawPolyline(featureHandlePath_);
    const QPointF tip = featureHandlePath_.last();
    QPointF tangent = tip - featureHandlePath_.at(featureHandlePath_.size() - 2);
    if (plane && std::hypot(tangent.x(), tangent.y()) < 0.01) {
        const auto direction = angular ? QVector3D::crossProduct(featureHandleAxis_, featureHandleRadial_) : featureHandleAxis_;
        tangent = projectWorldPoint(featureHandleOrigin_ + std::copysign(featureHandleRadius_, float(value)) * direction)
                - projectWorldPoint(featureHandleOrigin_);
    }
    if (std::hypot(tangent.x(), tangent.y()) < 0.01) tangent = QPointF(0, std::signbit(value) ? 1 : -1);
    tangent /= std::hypot(tangent.x(), tangent.y());
    const QPointF normal(-tangent.y(), tangent.x());
    painter.setBrush(QColor(255, 194, 100));
    painter.drawPolygon(QPolygonF({tip, tip - 14 * tangent + 6 * normal, tip - 14 * tangent - 6 * normal}));
    painter.drawEllipse(featureHandlePath_.first(), 3, 3);
    painter.setBrush(QColor(255, 174, 70));
    painter.drawEllipse(tip, 5, 5);
    painter.restore();
    const int maxX = qMax(0, width() - featureHandleBox_->width());
    const int maxY = qMax(0, height() - featureHandleBox_->height());
    QPoint boxPosition(qRound(qBound(0.0, tip.x() + 18, double(maxX))),
                       qRound(qBound(0.0, tip.y() - 16, double(maxY))));
    for (auto *panel : findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (panel->isVisible() && panel->geometry().intersects(QRect(boxPosition, featureHandleBox_->size()))) {
            const int left = panel->x() - featureHandleBox_->width() - 12;
            boxPosition.setX(qBound(0, left >= 0 ? left : panel->geometry().right() + 12, maxX));
        }
    }
    featureHandleBox_->move(boxPosition);
    featureHandleBox_->show();
    featureHandleBox_->raise();
}

void CadViewport::drawSectionHandle(QPainter &painter) const {
    auto *editor=section_.angleEditor.data();
    AxisGizmo g;
    if (!sectionHandlesAvailable() || !layoutSectionGizmo(g)) {
        if (editor) editor->hide();
        return;
    }
    g.draw(painter,int(sectionDrag_));
    if (editor && sectionRotated_) {
        const int top=qMax(4,property("functionPanelTopInset").toInt());
        const QRect area(4,top,qMax(1,width()-8),qMax(1,height()-top-4));
        const QSize size=editor->sizeHint().boundedTo(area.size());
        const auto center=g.center.toPoint();
        int y=center.y()+108;
        if (y+size.height()>area.bottom()+1) y=center.y()-108-size.height();
        const int maxX=area.right()+1-size.width();
        QRect box(qBound(area.left(),center.x()-size.width()/2,maxX),
                  qBound(top,y,area.bottom()+1-size.height()),size.width(),size.height());
        auto *panel=findChild<QDialog *>(QStringLiteral("sectionPanel"),Qt::FindDirectChildrenOnly);
        if (panel && panel->isVisible() && panel->geometry().intersects(box)) {
            const int left=panel->x()-size.width()-8;
            const int right=panel->geometry().right()+9;
            if (left>=area.left()) box.moveLeft(left);
            else if (right<=maxX) box.moveLeft(right);
        }
        editor->setGeometry(box);
        editor->show();
    } else if (editor) editor->hide();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    if (sectionSnap_) {
        const auto target = projectWorldPoint(*sectionSnap_);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(20, 29, 37), 5));
        painter.drawEllipse(target, 7, 7);
        painter.setPen(QPen(QColor("#82e8bd"), 2));
        painter.drawEllipse(target, 7, 7);
    }
    painter.restore();
}

void CadViewport::initializeGL() {
    initializeOpenGLFunctions();
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] {
        makeCurrent();
        displayCache_.clear();
        overlayRenderer_.clear();
        sceneRenderer_.clearResources();
        gpuPicker_.clearResources();
        surfacePoleVisibility_.clearResources();
        // Anche shader e framebuffer del vetro appartengono al contesto che
        // sta per sparire: riusarli dopo la ricreazione sarebbe un errore GL.
        glassCompositor_.clearResources();
        doneCurrent();
    }, Qt::DirectConnection);
    const QString renderer = QString::fromLatin1(reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
    const bool modernRenderer = displayCache_.shaderAvailable() && overlayRenderer_.available();
    if (rendererCallback_)
        rendererCallback_(QStringLiteral("OpenGL: ") + renderer + (modernRenderer ? QStringLiteral(" | shader 3.3, VAO/VBO solidi e overlay, picking GPU")
                                                      : QStringLiteral(" | renderer Core non disponibile")));
    sceneRenderer_.initialize();
    initializeGlassShader();
}

bool CadViewport::prepareDisplayFrame(bool deferMeshes) {
    QVector<int> requested;
    if (trimPartPickDisplays_.isEmpty()) {
        for (int index = 0; index < extrusions_.size(); ++index)
            if (isBodyDrawn(index) || index == edgePickBody_ || pickBodies_.contains(index)
                || preview_.replaced.contains(index) || preview_.restored.contains(index)
                || (!preview_.key.isEmpty() && index == preview_.definition.firstBody)) requested.append(index);
    } else {
        // I frammenti hanno già una mesh. Carica solo i corpi di contesto visibili.
        for (int index = 0; index < extrusions_.size(); ++index)
            if (isBodyVisibleInScene(index)) requested.append(index);
    }
    if (deferMeshes && std::any_of(requested.cbegin(), requested.cend(), [this](int index) {
        const auto &body = extrusions_.at(index);
        return body.display.quality != tessellationQuality_ && (body.forgeBody || body.curve);
    })) {
        // La tassellazione può servire eventi Qt mentre aspetta il worker.
        // Fallo dopo il paint corrente, prima di registrare il prossimo frame.
        if (!displayPreparationQueued_) {
            displayPreparationQueued_ = true;
            QTimer::singleShot(0, this, [this] {
                displayPreparationQueued_ = false;
                if (!isVisible() || responsiveWork_) return;
                prepareDisplayFrame();
                update();
            });
        }
        return false;
    }
    ensureBodyDisplays(requested);
    if (!painted_) {
        painted_ = true;
        if (!pendingFit_.isEmpty()) fitView(pendingFit_);
        pendingFit_.clear();
    }
    return true;
}

void CadViewport::paintGL() {
    // Prepara le mesh mancanti fuori dal paint, come per bgfx. La
    // tessellazione responsiva serve eventi Qt e puo' rientrare nel paint.
    if (responsiveWork_ || !prepareDisplayFrame(true)) return;
    makeCurrent();
    glViewport(0,0,qRound(width()*devicePixelRatioF()),qRound(height()*devicePixelRatioF()));
    displayCache_.beginFrame();
    const QSize pixels = sceneRenderer_.render(size(), [this] {
        drawBackgroundGradient();
        const QMatrix4x4 projection = sceneProjectionMatrix();
        const QMatrix4x4 modelView = sceneModelViewMatrix();
        setRenderMatrices(projection, modelView);
        drawReferencePlanes();
        drawDatumPlanes();
        drawGrid();
        if (!axesOnTop_) drawAxes();
        displayCache_.setLighting(sceneLighting(modelView));
        const auto extractedCurves = drawExtrusions();
        drawExportMeshPreview();
        drawPickedEdges();
        drawSketch();
        drawExtractedCurves(extractedCurves);
        if (axesOnTop_) drawAxes();
    });
    if (!surfacePoleOverlay_.isEmpty()) visibleSurfacePoles();
    {
        QPainter painter(glPaintDevice());
        drawViewportAnnotations(painter);
    }
    // Il vetro copre anche etichette e selezioni: niente overlay della
    // scena viene disegnato sopra il fondale del pannello.
    // QPainter puo' lasciare scissor/stencil attivi dopo gli overlay.
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    drawGpuGlassPanels(pixels, nullptr);
    displayCache_.endFrame();
    ++renderedFrameSerial_;
}

bool CadViewport::renderMaterialsActive() const {
    return property("bgfxRenderScene").toBool() && !sketchMode_ && preview_.key.isEmpty()
        && !refPicking_ && !edgePicking_ && !section_.enabled;
}

QVector<ForgeCad::RenderSceneLight> CadViewport::copyModelLights() const {
    const auto view = sceneModelViewMatrix();
    const auto world = view.inverted();
    const auto lighting = sceneLighting(view);
    const auto orientation = QQuaternion::fromRotationMatrix(world.normalMatrix()).normalized();
    QVector<ForgeCad::RenderSceneLight> lights;
    for (size_t i = 0; i < sceneLights_.size(); ++i) {
        const auto &source = sceneLights_[i];
        const auto extent = lighting.rectangles[i];
        const bool panel = extent.x() > 0.f && extent.y() > 0.f;
        const QString name = panel ? QStringLiteral("Pannello %1").arg(i + 1)
            : i == 0 ? QStringLiteral("Principale") : QStringLiteral("Riempimento");
        const auto rotation = panel ? orientation * QQuaternion::fromAxisAndAngle(0, 0, 1, source.rotationDegrees)
                                    : orientation;
        lights.append({name, world.map(lighting.positions[i].toVector3D()), rotation,
                       source.color, source.intensity, source.enabled,
                       panel ? QVector2D(2.f * extent.x(), 2.f * extent.y()) : QVector2D()});
    }
    return lights;
}

void CadViewport::initializeRenderLighting() {
    loadLinkedEnvironment();
    if (renderAssets_.lights) return;
    if (documentReadOnly_) {
        renderAssets_.lights = copyModelLights();
        return;
    }
    auto assets = renderAssets_;
    assets.lights = copyModelLights();
    setRenderAssets(assets);
}

ForgeCad::RenderSceneLight CadViewport::newRenderLight(bool fill, bool area) const {
    updateSceneBounds();
    const auto world = sceneModelViewMatrix().inverted();
    const auto center = (sceneMin_ + sceneMax_) * .5f;
    const auto radius = qMax(4.f, (sceneMax_ - sceneMin_).length() * .5f);
    const auto offset = world.mapVector(fill ? QVector3D(.48f, .32f, 1.5f) : QVector3D(-.42f, .54f, 1.5f));
    return {area ? QStringLiteral("Pannello") : fill ? QStringLiteral("Riempimento") : QStringLiteral("Luce"),
            center + radius * offset, QQuaternion::fromRotationMatrix(world.normalMatrix()).normalized(),
            fill ? QColor(213, 227, 255) : QColor(Qt::white), fill ? .3f : 1.f, true,
            area ? QVector2D(radius * .6f, radius * .35f) : QVector2D()};
}

QPointF CadViewport::renderLightHandle(const QVector3D &position, bool bounded) const {
    const QPointF screen = projectWorldPoint(position);
    if (!bounded) return screen;
    const auto *panel = findChild<QDialog *>(QStringLiteral("renderLightsDialog"), Qt::FindDirectChildrenOnly);
    const QRectF editor = panel && panel->isVisible() ? panel->geometry().intersected(rect()) : QRect();
    const auto safe = lightGuideBounds(rect(), editor, screen).adjusted(12, 12, -12, -12);
    if (safe.isEmpty()) return screen;
    return {qBound(safe.left(), screen.x(), safe.right()), qBound(safe.top(), screen.y(), safe.bottom())};
}

QVector3D CadViewport::translateRenderLight(const QVector3D &position, QPointF pixels) const {
    if (width() <= 0 || height() <= 0) return position;
    const auto camera = sceneProjectionMatrix() * sceneModelViewMatrix();
    bool invertible = false;
    const auto world = camera.inverted(&invertible);
    if (!invertible) return position;
    auto clip = camera * QVector4D(position, 1);
    clip.setX(clip.x() + float(2. * pixels.x() / width()) * clip.w());
    clip.setY(clip.y() - float(2. * pixels.y() / height()) * clip.w());
    return (world * clip).toVector3DAffine();
}

void CadViewport::drawRenderLightGuides(QPainter &painter, int selected) const {
    const auto &assets = renderAssetDraft_ ? *renderAssetDraft_ : renderAssets_;
    if (!assets.lights) return;
    updateSceneBounds();
    const QPointF target = projectWorldPoint((sceneMin_ + sceneMax_) * .5f);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const auto draw = [&](int index) {
        const auto &light = assets.lights->at(index);
        const QPointF handle = renderLightHandle(light.position);
        const bool active = index == selected;
        const QColor color = active ? QColor(255, 202, 97) : QColor(201, 221, 241);
        painter.setPen(QPen(QColor(21, 31, 44), 4));
        painter.setBrush(light.enabled ? color : QColor(99, 110, 125));
        painter.drawEllipse(handle, active ? 7 : 5, active ? 7 : 5);
        if (!active) return;
        painter.setPen(QPen(color, 1.6, Qt::DashLine));
        painter.drawLine(handle, target);
        if (light.isArea()) {
            const auto x = light.orientation.rotatedVector({light.size.x() * .5f, 0, 0});
            const auto y = light.orientation.rotatedVector({0, light.size.y() * .5f, 0});
            painter.drawPolygon(QPolygonF{projectWorldPoint(light.position - x - y), projectWorldPoint(light.position + x - y),
                                          projectWorldPoint(light.position + x + y), projectWorldPoint(light.position - x + y)});
        }
        const int textWidth = painter.fontMetrics().horizontalAdvance(light.name);
        const QPointF label(qBound(4., handle.x() + 10., qMax(4., width() - textWidth - 8.)),
                            qMax(20., handle.y() - 10.));
        painter.fillRect(QRectF(label + QPointF(-4, -15), QSizeF(textWidth + 8, 20)), QColor(21, 31, 44, 225));
        painter.setPen(color);
        painter.drawText(label, light.name);
    };
    for (int i = 0; i < assets.lights->size(); ++i) {
        if (i != selected) draw(i);
    }
    if (selected >= 0 && selected < assets.lights->size()) draw(selected);
    painter.restore();
}

namespace {
struct SymbolKey {
    QString text;
    QSizeF size;
    QPointF phase;
    bool dot;

    bool operator==(const SymbolKey &other) const {
        return dot == other.dot && text == other.text
            && size.width() == other.size.width() && size.height() == other.size.height()
            && phase.x() == other.phase.x() && phase.y() == other.phase.y();
    }
    friend size_t qHash(const SymbolKey &key, size_t seed) {
        return qHashMulti(seed, key.text, key.dot, key.size.width(), key.size.height(),
                          key.phase.x(), key.phase.y());
    }
};

class SymbolCache {
public:
    bool prepare(QPainter &painter) {
        transform_ = painter.deviceTransform();
        const qreal scale = transform_.m11();
        if (painter.paintEngine()->type() != QPaintEngine::Raster
            || transform_.type() > QTransform::TxScale || scale < 1 || scale > 4
            || scale != transform_.m22() || scale != painter.device()->devicePixelRatioF()
            || painter.compositionMode() != QPainter::CompositionMode_SourceOver || painter.opacity() != 1)
            return false;
        const QSize dpi(painter.device()->logicalDpiX(), painter.device()->logicalDpiY());
        if (scale_ != scale || dpi_ != dpi || font_ != painter.font() || hints_ != painter.renderHints()) {
            images_.clear();
            scale_ = scale;
            dpi_ = dpi;
            font_ = painter.font();
            hints_ = painter.renderHints();
        }
        return true;
    }

    template<class Glyph, class Draw>
    bool draw(QPainter &target, const Glyph &glyph, Draw paint) {
        // Solo nel raster: fase a 1/256 di pixel fisico per riusare i
        // simboli durante il pan. Coordinate di modello e hit-test intatte.
        const auto corner = transform_.map(glyph.rect.topLeft());
        const auto aligned = [](qreal x) { return std::round(x * 256) / 256; };
        const QPointF pixel(aligned(corner.x()), aligned(corner.y()));
        const QPointF origin(std::floor(pixel.x()) - 3, std::floor(pixel.y()) - 3);
        const SymbolKey key{glyph.text, glyph.rect.size(), pixel - origin, glyph.dot};
        auto *image = images_.object(key);
        if (!image) {
            const QSizeF extent = key.size * scale_;
            if (extent.width() > 256 || extent.height() > 128) return false;
            auto stamp = std::make_unique<QImage>(qCeil(extent.width()) + 7, qCeil(extent.height()) + 7,
                                                  QImage::Format_ARGB32_Premultiplied);
            if (stamp->isNull()) return false;
            stamp->setDevicePixelRatio(scale_);
            stamp->setDotsPerMeterX(qRound(dpi_.width() / 0.0254));
            stamp->setDotsPerMeterY(qRound(dpi_.height() / 0.0254));
            stamp->fill(Qt::transparent);
            QPainter painter(stamp.get());
            painter.setFont(font_);
            painter.setRenderHints(hints_);
            paint(painter, QRectF(key.phase / scale_, key.size));
            painter.end();
            image = stamp.release();
            if (!images_.insert(key, image, image->sizeInBytes())) return false;
        }
        target.drawImage((origin - QPointF(transform_.dx(), transform_.dy())) / scale_, *image);
        return true;
    }

private:
    QTransform transform_;
    qreal scale_ = 0;
    QSize dpi_;
    QFont font_;
    QPainter::RenderHints hints_;
    QCache<SymbolKey, QImage> images_{16 * 1024 * 1024};
};

template<class Glyph>
void paintConstraintGlyphs(QPainter &painter, const QVector<Glyph> &glyphs, const QFont &font,
                           const QVector<int> &selection, int hover) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(font);
    static thread_local SymbolCache cache;
    const bool reuse = glyphs.size() >= 64 && cache.prepare(painter);
    for (const auto &glyph : glyphs) {
        const bool selected = selection.contains(glyph.constraint), hovered = glyph.constraint == hover;
        const QColor color = selected ? kSelectionColor : hovered ? kHoverColor : QColor(150, 200, 235);
        const auto paint = [&](QPainter &target, const QRectF &rect) {
            if (glyph.dot) {
                target.setPen(QPen(selected || hovered ? color : QColor(20, 30, 40), 1.2));
                target.setBrush(selected || hovered ? color : QColor(120, 225, 150));
                target.drawEllipse(rect.center(), 3.2, 3.2);
                return;
            }
            target.setPen(QPen(color, selected ? 1.6 : 1.0));
            target.setBrush(QColor(12, 20, 30, 215));
            target.drawRoundedRect(rect, 3.0, 3.0);
            target.drawText(rect, Qt::AlignCenter, glyph.text);
        };
        if (reuse && !selected && !hovered && cache.draw(painter, glyph, paint)) continue;
        paint(painter, glyph.rect);
    }
    painter.restore();
}
}

void CadViewport::drawSketchConstraints(QPainter &painter) const {
    paintConstraintGlyphs(painter, constraintGlyphs(), uiFont(8, QFont::DemiBold), selectedConstraints_, constraintHover_);
}

void CadViewport::drawViewportAnnotations(QPainter &base, ForgeCad::Gui::SketchMarkerLayer *markers) {
    const bool rendering = renderMaterialsActive();
    QPainter foreground;
    if (!rendering) {
        drawSketchAreas(base);  // sotto punti, quote e simboli
        drawTopologyHighlight(base);
        drawSketchLoftFailure(base);
        drawSketchCurvature(base);
        drawSketchEditMarkers(base, markers);
        if (markers && !markers->batches.isEmpty()) {
            foreground.begin(&markers->foreground);
            foreground.setFont(base.font());
        }
    }
    QPainter &painter = foreground.isActive() ? foreground : base;
    if (!rendering) {
        painter.save();
        // Solo questo frame condivide i risultati fra quote e simboli.
        // Una quota non rappresentabile conserva il simbolo di riserva.
        QVector<bool> dimensions;
        drawReferenceLabels(painter, foreground.isActive() ? &dimensions : nullptr);
        if (sketchMode_ && !foreground.isActive()) drawSketchConstraints(painter);
        painter.restore();
        // Evita la serializzazione in QPicture di centinaia di testi e simboli.
        // La lettura GPU e' asincrona: posizione, font e colori devono restare
        // quelli del frame inviato, anche se il puntatore si e' gia' mosso.
        if (foreground.isActive() && constraintsVisible_) {
            auto glyphs = constraintGlyphs(&dimensions);
            if (!glyphs.isEmpty()) {
                markers->paintConstraints = [glyphs = std::move(glyphs), font = uiFont(8, QFont::DemiBold),
                                             selection = selectedConstraints_, hover = constraintHover_](QPainter &target) {
                    paintConstraintGlyphs(target, glyphs, font, selection, hover);
                };
                foreground.end();
                foreground.begin(&markers->overlay);
                foreground.setFont(base.font());
            }
        }
        painter.save();
        drawSelectionHighlight(painter);
        drawAssemblyGizmo(painter);
        painter.restore();
        painter.save();
        drawPlaneResizeHandles(painter);
        painter.restore();
        if (!previewLoftErrors_.isEmpty())
            paintSmoothOverlay(painter, rect(), [this](QPainter &layer) { drawLoftDiagnostics(layer); });
        drawBuildDiagnostic(painter);
        drawCurveTrimPreview(painter);
        if (loftCorrespondenceOverlay_) loftCorrespondenceOverlay_(painter);
        drawSurfaceTangencies(painter);
    } else if (section_.angleEditor) {
        section_.angleEditor->hide();
    }

    const auto renderGuide = property("renderLightGuideIndex");
    if (renderGuide.isValid()) {
        drawRenderLightGuides(painter, renderGuide.toInt());
        return;
    }
    bool hasGuide = false;
    const int guide = property("sceneLightGuideIndex").toInt(&hasGuide);
    if (!hasGuide || guide < 0 || guide >= int(sceneLights_.size())) return;
    const QMatrix4x4 view = sceneModelViewMatrix();
    const auto world = view.inverted();
    const auto lighting = sceneLighting(view);
    const auto position = lighting.positions[size_t(guide)].toVector3D();
    const auto rectangle = lighting.rectangles[size_t(guide)];
    const QPointF source = projectWorldPoint(world.map(position));
    const QPointF target = projectWorldPoint(0.5f * (sceneMin_ + sceneMax_));
    QSizeF size;
    if (rectangle.x() > 0) {
        const auto corner = projectWorldPoint(world.map(position + QVector3D(rectangle.x(), rectangle.y(), 0)));
        size = {2 * std::abs(corner.x() - source.x()), 2 * std::abs(corner.y() - source.y())};
    }
    const QString name = lightingPreset_ == 2 ? QStringLiteral("Pannello %1").arg(guide + 1)
        : guide == 0 ? QStringLiteral("Principale") : QStringLiteral("Riempimento");
    const auto *panel = findChild<QDialog *>(QStringLiteral("sceneLightingDialog"), Qt::FindDirectChildrenOnly);
    const QRectF editor = panel && panel->isVisible() ? panel->geometry().intersected(rect()) : QRect();
    paintSceneLightGuide(painter, rect(), editor, source, target, size, sceneLights_[size_t(guide)], name);
}

void CadViewport::drawCurvePreview(QPainter &painter, const SketchObject &sketch) const {
    CurveObject curve;
    if (!previewCurve(curve)) return;
    if (drawingTool_ == DrawingTool::ThreePointArc) {
        // Prima di avere tre punti non esiste un centro da mostrare.
        if (curve.tool != DrawingTool::Arc || curve.controlPoints.isEmpty()) return;
        const auto center = projectWorldPoint(mapSketchPoint(curve.controlPoints.first(), sketch));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 150, 60));
        painter.drawEllipse(center, 3.5, 3.5);
    }
    painter.setBrush(Qt::NoBrush);
    const bool centered = curve.tool == DrawingTool::Circle || curve.tool == DrawingTool::Arc || curve.tool == DrawingTool::Polygon
                       || curve.tool == DrawingTool::Ellipse || curve.tool == DrawingTool::CenterRectangle;
    if (centered && drawingTool_!=DrawingTool::ThreePointArc && drawingTool_!=DrawingTool::ThreePointCircle) {
        painter.setPen(QPen(QColor(255, 170, 90, 170), 1.2, Qt::DotLine));
        painter.drawLine(projectWorldPoint(mapSketchPoint(curve.controlPoints.first(), sketch)),
                         projectWorldPoint(mapSketchPoint(cursorSketchPoint_, sketch)));
    }
    if (drawingTool_ == DrawingTool::EllipseExtremes && curve.controlPoints.size() == 4) {
        const auto screenPoint = [&](const QPointF &point) { return projectWorldPoint(mapSketchPoint(point, sketch)); };
        painter.setPen(QPen(QColor(255, 190, 100, 190), 1.2, Qt::DotLine));
        painter.drawLine(screenPoint(curve.controlPoints.at(0)), screenPoint(curve.controlPoints.at(1)));
        painter.drawLine(screenPoint(curve.controlPoints.at(2)), screenPoint(curve.controlPoints.at(3)));
        painter.setBrush(QColor(255, 190, 100));
        for (const QPointF &point : curve.controlPoints) painter.drawEllipse(screenPoint(point), 3.5, 3.5);
        painter.setBrush(Qt::NoBrush);
    }
    const bool radiusOnly = drawingTool_ == DrawingTool::Arc && curveControlPoints_.size() == 1;
    const bool spline = curve.tool == DrawingTool::Spline;
    painter.setPen(QPen(spline ? QColor(242, 166, 255) : QColor(255, 150, 60, radiusOnly ? 110 : 230),
                        spline ? 3.5 : 2.0, radiusOnly ? Qt::DotLine : Qt::DashLine, Qt::RoundCap));
    const QVector<QPointF> screen = projectSketchPolyline(curve.samples, sketch);
    painter.drawPolyline(screen.data(), int(screen.size()));
}

void CadViewport::drawInferenceTags(QPainter &painter) const {
    if (!sketchMode_ || activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const SketchObject &sketch = sketches_.at(activeSketch_);
    const auto toScreen = [&](const QPointF &point) { return projectWorldPoint(mapSketchPoint(point, sketch)); };
    const bool lineTool = drawingTool_ == DrawingTool::Line || drawingTool_ == DrawingTool::Polyline
                       || drawingTool_ == DrawingTool::ConstructionLine;
    painter.setRenderHint(QPainter::Antialiasing);
    if (lineTool) {
        const QColor previewColor(255, 115, 51);
        painter.setPen(QPen(previewColor, 1.5, Qt::SolidLine, Qt::RoundCap));
        if (hasPendingPoint_) {
            const QPointF start = toScreen(pendingPoint_);
            painter.drawLine(start, toScreen(currentInference_.point));
            painter.setPen(Qt::NoPen);
            painter.setBrush(previewColor);
            painter.drawEllipse(start, 3.0, 3.0);
        } else {
            const double arm = pickTolerance(10.0);
            for (const QPointF &offset : {QPointF(arm, 0.0), QPointF(0.0, arm)})
                painter.drawLine(toScreen(cursorSketchPoint_ - offset), toScreen(cursorSketchPoint_ + offset));
        }
    }
    if (lastSnapKind_ != SnapKind::None) {
        const QColor color = lastSnapKind_ == SnapKind::Nearest ? QColor(38, 217, 255)
            : lastSnapKind_ == SnapKind::Midpoint ? QColor(64, 255, 89) : QColor(255, 217, 38);
        painter.setPen(QPen(color, 2.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(toScreen(lastSnapPoint_), 5.5, 5.5);
    }
    if (!underMouse()) return;
    QStringList labels = currentInference_.labels;
    if (drawingTool_ == DrawingTool::Select) {
        labels.clear();
    } else if (isEditTool()) {
        labels = QStringList{editToolLabel()};
    } else if (!lineTool) {
        labels.clear();
        if (lastSnapKind_ != SnapKind::None) labels.append(snapLabelAt(lastSnapKind_, lastSnapPoint_));
        labels += previewMeasures();
        if (drawingTool_ == DrawingTool::Dimension) labels += sketchReferenceHoverLabels_;
    } else if (hasPendingPoint_) {
        // Quote del segmento in costruzione.
        const QPointF delta = currentInference_.point - pendingPoint_;
        double angle = std::atan2(delta.y(), delta.x()) * 180.0 / M_PI;
        if (angle < 0.0) angle += 360.0;
        labels.prepend(QStringLiteral("L = %1   A = %2°").arg(pointLength(delta), 0, 'f', 4).arg(angle, 0, 'f', 2));
    }
    if (lineTool && currentInference_.reference >= 0 && currentInference_.reference < sketch.segments.size()
        && !isHiddenSketchReference(sketch, 0, currentInference_.reference)) {
        const SketchSegment &segment = sketch.segments.at(currentInference_.reference);
        QPen pen(QColor(120, 255, 170), 2.0, Qt::DashLine);
        painter.setPen(pen);
        painter.drawLine(projectWorldPoint(mapSketchPoint(segment.first, sketch)),
                         projectWorldPoint(mapSketchPoint(segment.second, sketch)));
    }
    if (labels.isEmpty()) return;
    painter.setFont(uiFont(9, QFont::DemiBold));
    const QFontMetrics metrics(painter.font());
    QPointF position = QPointF(lastMousePosition_) + QPointF(18.0, 22.0);
    // Etichette dentro la vista: vicino al bordo destro o in basso vanno dall'altra parte del cursore.
    double widest = 0.0;
    for (const QString &label : labels) widest = qMax(widest, double(metrics.horizontalAdvance(label)) + 10.0);
    if (position.x() + widest > width() - 4.0) position.setX(qMax(4.0, double(lastMousePosition_.x()) - 18.0 - widest));
    const double total = labels.size() * (metrics.height() + 6.0);
    if (position.y() + total > height() - 4.0) position.setY(qMax(4.0, double(lastMousePosition_.y()) - 12.0 - total));
    for (const QString &label : labels) {
        const QRectF box(position, QSizeF(metrics.horizontalAdvance(label) + 10.0, metrics.height() + 4.0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(20, 30, 40, 210));
        painter.drawRoundedRect(box, 4.0, 4.0);
        painter.setPen(QColor(120, 255, 170));
        painter.drawText(box, Qt::AlignCenter, label);
        position.ry() += box.height() + 2.0;
    }
    painter.setBrush(Qt::NoBrush);
}

void CadViewport::drawDimensions(QPainter &painter, QVector<bool> *dimensions) const {
    const SketchObject *sketch = activeSketchObject();
    if (!sketch || !constraintsVisible_) return;
    painter.save();
    painter.setFont(uiFont(9, QFont::DemiBold));
    // La selezione di un tratto risalta lungo la maniglia, la punta ha un marcatore.
    if (drawingTool_ == DrawingTool::Dimension) {
        const auto screen = [&](const QPointF &point) { return projectWorldPoint(mapSketchPoint(point, *sketch)); };
        const auto drawSelection = [&](const ConstraintRef &ref, const QPointF &tip, bool handleDirection, double radius) {
            QPointF node;
            if (handleDirection && ForgeCad::refPoint(*sketch, {ref.kind, ref.element, (ref.point - kHandlePoint) / 2}, node))
                painter.drawLine(screen(node), screen(tip));
            else
                painter.drawEllipse(screen(tip), radius, radius);
        };
        QPointF hovered;
        if (dimensionHover_.kind >= 0 && ForgeCad::refPoint(*sketch, dimensionHover_, hovered)) {
            painter.setPen(QPen(kHoverColor, 2.0));
            painter.setBrush(Qt::NoBrush);
            drawSelection(dimensionHover_, hovered, dimensionHoverHandleDirection_, 6.0);
        }
        for (const SelectedPoint &point : selectedPoints_) {
            if (!isValidSelectedPoint(point)) continue;
            painter.setPen(QPen(kSelectionColor, 2.0));
            painter.setBrush(kSelectionColor);
            drawSelection({point.kind, point.element, point.point}, selectedPointPosition(point), point.handleDirection, 4.0);
        }
    }
    if (dimensions) dimensions->fill(false, sketch->geometricConstraints.size());
    QVector<int> ordinary;
    for (int i = 0; i < sketch->geometricConstraints.size(); ++i) {
        const auto type = sketch->geometricConstraints.at(i).type;
        if (type != ConstraintType::Offset && ForgeCad::isDimension(type)) ordinary.append(i);
    }
    const auto errors = ForgeCad::constraintErrors(*sketch, ordinary);
    int nextError = 0;
    const int previewIndex = drawingTool_ == DrawingTool::Dimension && dimensionPreviewValid_ ? int(sketch->geometricConstraints.size()) : -1;
    for (int index = 0; index < sketch->geometricConstraints.size() || index == previewIndex; ++index) {
        DimensionGraphic g;
        const bool preview = index == previewIndex;
        const double error = nextError < ordinary.size() && ordinary.at(nextError) == index
            ? errors.at(nextError++) : 0.;
        if (preview ? !dimensionGraphic(*sketch, dimensionPreview_, g) : !dimensionGraphic(*sketch, index, g)) continue;
        const bool selected = !preview && selectedConstraints_.contains(index), hovered = index == constraintHover_;
        bool broken = false;
        if (!preview) {
            if (dimensions) (*dimensions)[index] = true;
            const auto &constraint = sketch->geometricConstraints.at(index);
            if (constraint.type == ConstraintType::Offset) {
                auto &measurement = offsetDimensionMeasurement(*sketch, index);
                if (!measurement.error) measurement.error = ForgeCad::constraintError(*sketch, constraint);
                broken = *measurement.error > 1e-7;
            } else {
                broken = error > 1e-7;
            }
        }
        const QColor color = preview ? QColor(255, 170, 70) : selected ? kSelectionColor : hovered ? kHoverColor : broken ? QColor(255, 140, 90) : QColor(185, 215, 240);
        painter.setPen(QPen(color, selected || preview ? 1.6 : 1.1));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(g.lines);
        painter.setBrush(color);
        painter.setPen(Qt::NoPen);
        for (const QPolygonF &arrow : g.arrows) painter.drawPolygon(arrow);
        painter.save();
        painter.translate(g.textCenter);
        painter.rotate(g.textAngle);
        const QFontMetricsF metrics(painter.font());
        const QRectF box(-0.5 * metrics.horizontalAdvance(g.text) - 2.0, -0.5 * metrics.height(), metrics.horizontalAdvance(g.text) + 4.0, metrics.height());
        painter.setBrush(QColor(8, 14, 22, 190));
        painter.drawRect(box);
        painter.setPen(color);
        painter.drawText(box, Qt::AlignCenter, g.text);
        painter.restore();
    }
    painter.restore();
}

void CadViewport::highlightConstraintEntities(QPainter &painter, const SketchObject &sketch, int index, const QColor &color) const {
    if (index < 0 || index >= sketch.geometricConstraints.size()) return;
    const SketchConstraint &c = sketch.geometricConstraints.at(index);
    if (c.type == ConstraintType::Pattern) {
        for (const QVector<ConstraintRef> *refs : {&c.pattern.sources, &c.pattern.copies})
            for (const ConstraintRef &ref : *refs)
                if (ref.kind == 0 || ref.kind == 1) highlightSketchElement(painter, sketch, {ref.kind, ref.element}, color);
        return;
    }
    for (const ConstraintRef &ref : {c.first, c.second, c.third}) {
        if (ref.kind < 0) continue;
        QPointF point;
        if (ForgeCad::refPoint(sketch, ref, point)) {
            painter.setPen(QPen(color, 2.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(projectWorldPoint(mapSketchPoint(point, sketch)), 6.0, 6.0);
        } else if (ref.kind == 0 || ref.kind == 1) {
            highlightSketchElement(painter, sketch, {ref.kind, ref.element}, color);
        }
    }
}

void CadViewport::drawBackgroundGradient() {
    sceneRenderer_.drawBackgroundGradient(overlayRenderer_, size(), background_);
}

void CadViewport::drawSketchCurvature(QPainter &painter) {
    if (!sketchMode_ || !sketchCombVisible_) return;
    const auto *sketch = activeSketchObject();
    if (!sketch) return;
    sketchCombCache_.resize(sketch->curves.size());
    QHash<QRgb, QPainterPath> strokes;
    const auto project = [&](const QVector3D &point) {
        return projectWorldPoint(mapSketchPoint(QPointF(point.x(), point.y()), *sketch));
    };
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < sketch->curves.size(); ++i) {
        if (isHiddenSketchReference(*sketch, 1, i)) continue;
        const auto &curve = i == sketchCombPreviewIndex_ ? sketchCombPreview_ : sketch->curves.at(i);
        if (curve.tool != DrawingTool::Spline && curve.tool != DrawingTool::Nurbs) continue;
        const auto &lines = sketchCurveComb(i, curve);
        for (qsizetype j = 0; j + 1 < lines.size(); j += 2) {
            const auto &color = lines.at(j).color;
            auto &path = strokes[QColor::fromRgbF(color.x(), color.y(), color.z(), color.w()).rgba()];
            path.moveTo(project(lines.at(j).position));
            path.lineTo(project(lines.at(j + 1).position));
        }
        if (i == sketchCombPreviewIndex_) {
            painter.setPen(QPen(QColor(51, 255, 115), 1.0));
            painter.drawPolyline(QPolygonF(projectSketchPolyline(curve.samples, *sketch)));
        }
    }
    for (auto it = strokes.cbegin(); it != strokes.cend(); ++it)
        painter.strokePath(it.value(), QPen(QColor::fromRgba(it.key()), 1.0));
    painter.restore();
}

void CadViewport::drawReferenceLabels(QPainter &painter, QVector<bool> *dimensions) {
    painter.setRenderHint(QPainter::Antialiasing);
    // Lettere degli assi oltre la punta delle frecce.
    painter.setFont(uiFont(12, QFont::Bold));
    const float tipDistance = float(axisDisplayLength()) * 1.1f;
    const QPointF origin = projectWorldPoint(QVector3D());
    for (int axis = 0; axis < 3 && axesVisible_; ++axis) {
        QVector3D tip;
        tip[axis] = tipDistance;
        QPointF position = projectWorldPoint(tip);
        // Asse visto di punta: la lettera accanto all'origine.
        if (pointDistance(position, origin) < 6.0) position = origin + QPointF(8.0, -8.0 - 14.0 * axis);
        painter.setPen(axisColor(axis));
        painter.drawText(QRectF(position - QPointF(10.0, 10.0), QSizeF(20.0, 20.0)), Qt::AlignCenter,
                         QString(QChar(u'X' + axis)));
    }
    painter.setFont(uiFont(10, QFont::DemiBold));
    painter.setPen(QColor(150, 200, 255));
    QSizeF size = referencePlaneExtents(0);
    if (isPlaneShown(0)) painter.drawText(projectWorldPoint(QVector3D(0.75f * float(size.width()), 0.75f * float(size.height()), 0.0f)), QStringLiteral("Piano XY"));
    painter.setPen(QColor(150, 240, 190));
    size = referencePlaneExtents(1);
    if (isPlaneShown(1)) painter.drawText(projectWorldPoint(QVector3D(0.75f * float(size.width()), 0.0f, 0.75f * float(size.height()))), QStringLiteral("Piano XZ"));
    painter.setPen(QColor(255, 170, 140));
    size = referencePlaneExtents(2);
    if (isPlaneShown(2)) painter.drawText(projectWorldPoint(QVector3D(0.0f, 0.75f * float(size.width()), 0.75f * float(size.height()))), QStringLiteral("Piano YZ"));
    if(!surfacePoleOverlay_.isEmpty()){
        painter.save();
        const auto &visible = surfacePoleVisibility_.visible();
        for (int pass=0;pass<2;++pass) {
            painter.setPen(pass==0?QPen(QColor(15,25,35,220),3):QPen(QColor(255,215,100,230),1,Qt::DashLine));
            painter.drawLines(surfacePoleVisibility_.lines());
        }
        for(int k=0;k<surfacePoleOverlay_.size();++k) if (visible.testBit(k)) {
            const bool selected=surfacePoleSelection_.contains(k);painter.setPen(Qt::black);
            painter.setBrush(selected?QColor(255,195,50):surfacePoleFollowers_.contains(k)?QColor(110,235,135):QColor(65,220,255));
            painter.drawEllipse(surfacePoleScreen(k),selected?5:3,selected?5:3);
        }
        if (!surfacePoleSelection_.isEmpty()) {
            const auto center = surfacePoleGizmoCenter();
            const std::array<QColor,3> colors{{QColor(245,85,85),QColor(80,215,115),QColor(85,155,255)}};
            for (int axis=0; axis<3; ++axis) {
                const auto tip=surfacePoleAxisScreen(axis);
                const auto d=(tip-center)/std::hypot(tip.x()-center.x(),tip.y()-center.y());
                const QPointF n(-d.y(),d.x());
                painter.setPen(QPen(QColor(20,25,30,190),5)); painter.drawLine(center,tip);
                painter.setPen(QPen(colors[axis],2.5)); painter.drawLine(center,tip);
                painter.setBrush(colors[axis]); painter.setPen(Qt::NoPen);
                painter.drawPolygon(QPolygonF{tip,tip-11*d+5*n,tip-11*d-5*n});
                painter.setPen(colors[axis]);
                painter.drawText(tip+QPointF(6,-4),surfacePoleLocal_ ? QStringList{"U","V","N"}[axis] : QString(QChar(u'X'+axis)));
            }
            painter.setPen(QPen(Qt::white,2)); painter.setBrush(QColor(45,50,60)); painter.drawEllipse(center,6,6);
            painter.setPen(QColor(255,210,80));
            const auto label = surfacePoleSelection_.size()>1 ? QStringLiteral("%1 poli").arg(surfacePoleSelection_.size())
                : surfacePoleLabel_;
            painter.drawText(center+QPointF(10,20),label);
        }
        painter.restore();
    }
    drawDatumLabels(painter);
    drawTopologyLabels(painter);
    drawParameterDimensions(painter);
    drawTrimPartLabel(painter);
    if (sketchMode_) drawDimensions(painter, dimensions);
}

void CadViewport::drawTopologyLabels(QPainter &painter) const {
    const QVector<TopologyLabelItem> labels = topologyLabelItems();
    if (labels.isEmpty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(uiFont(8, QFont::DemiBold));
    for (const TopologyLabelItem &item : labels) {
        const QColor color = item.edge ? QColor(105, 225, 255) : QColor(255, 205, 95);
        const QPointF center = item.box.center();
        const QPointF delta = item.anchor - center;
        const double dx = std::fabs(delta.x()), dy = std::fabs(delta.y());
        const double tx = dx > 1e-9 ? 0.5 * item.box.width() / dx : std::numeric_limits<double>::max();
        const double ty = dy > 1e-9 ? 0.5 * item.box.height() / dy : std::numeric_limits<double>::max();
        const QPointF start = center + qMin(tx, ty) * delta;
        const double length = std::hypot(double(start.x() - item.anchor.x()), double(start.y() - item.anchor.y()));
        painter.setPen(QPen(color, 1.4));
        painter.setBrush(color);
        painter.drawLine(start, item.anchor);
        if (length > 1e-6) {
            const QPointF back((start.x() - item.anchor.x()) / length, (start.y() - item.anchor.y()) / length);
            const QPointF side(-back.y(), back.x());
            QPolygonF arrow;
            arrow << item.anchor << item.anchor + 6.0 * back + 2.8 * side << item.anchor + 6.0 * back - 2.8 * side;
            painter.drawPolygon(arrow);
        }
        painter.setPen(QPen(QColor(10, 15, 22, 220), 2.0));
        painter.setBrush(QColor(20, 29, 40, 215));
        painter.drawRoundedRect(item.box, 3.0, 3.0);
        painter.setPen(color);
        painter.drawText(item.box, Qt::AlignCenter, item.text);
    }
    painter.restore();
}

void CadViewport::drawSketchDimensions(QPainter &painter) const {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const SketchObject &sketch = sketches_.at(activeSketch_);
    painter.setFont(uiFont(9, QFont::DemiBold));
    for (int index = 0; index < sketch.segments.size(); ++index) {
        if (isHiddenSketchReference(sketch, 0, index)) continue;
        const auto &segment = sketch.segments.at(index);
        const QVector3D first = mapSketchPoint(segment.first, sketch);
        const QVector3D second = mapSketchPoint(segment.second, sketch);
        const QPointF firstScreen = projectWorldPoint(first);
        const QPointF secondScreen = projectWorldPoint(second);
        const QPointF midpoint = (firstScreen + secondScreen) * 0.5;
        const float dx = float(secondScreen.x() - firstScreen.x());
        const float dy = float(secondScreen.y() - firstScreen.y());
        const float scale = qMax(1.0f, qMax(qAbs(dx), qAbs(dy)));
        const QPointF labelPosition = midpoint + QPointF(-dy / scale * 14.0, dx / scale * 14.0);
        const double length = pointDistance(segment.first, segment.second);
        bool constrained = false;
        for (const SketchConstraint &c : sketch.geometricConstraints)
            constrained = constrained || (c.type == ConstraintType::Distance && c.first == ConstraintRef{0, index, -1} && c.second.kind < 0);
        painter.setPen(constrained ? QColor(255, 215, 90) : QColor(180, 220, 235));
        painter.drawLine(midpoint, labelPosition);
        painter.drawText(labelPosition + QPointF(4.0, -4.0),
                         QStringLiteral("L = %1").arg(ForgeCad::formatLength(length, 4, true, this)));
        if (index < sketch.segmentAngles.size() && sketch.segmentAngles.at(index) >= 0.0) {
            painter.drawText(labelPosition + QPointF(4.0, 10.0),
                             QStringLiteral("A = %1 deg")
                                 .arg(sketch.segmentAngles.at(index), 0, 'f', 4));
        }
    }
}

namespace {
const QColor tangentColor(139, 91, 246);
constexpr int markerDiameter = 7;

// Un solo disco antialias per colore, scala e frazione del pixel fisico.
// La precisione è 1/64 di pixel, indipendente dal rapporto Retina.
class SketchDotCache {
public:
    bool draw(QPainter &painter, const QVector<QPointF> &points, QColor color) {
        const auto transform = painter.deviceTransform();
        const qreal scale = transform.m11();
        if (transform.type() > QTransform::TxScale || scale < 1 || scale > 4
            || !qFuzzyCompare(scale, transform.m22())) return false;
        if (scale_ != scale) {
            images_.clear();
            scale_ = scale;
        }
        const int radius = qCeil(markerDiameter * scale / 2.) + 1;
        painter.save();
        painter.resetTransform();
        const qreal dpr = painter.device()->devicePixelRatioF();
        painter.scale(1. / dpr, 1. / dpr);
        const auto origin = painter.deviceTransform().map(QPointF());
        for (const QPointF &point : points) {
            const auto pixel = transform.map(point);
            const int x = qRound(pixel.x() * phases), y = qRound(pixel.y() * phases);
            const int fx = x & (phases - 1), fy = y & (phases - 1);
            const quint64 key = (quint64(color.rgba()) * phases + fy) * phases + fx;
            auto *image = images_.object(key);
            if (!image) {
                image = new QImage(2 * radius, 2 * radius, QImage::Format_ARGB32_Premultiplied);
                image->fill(Qt::transparent);
                QPainter stamp(image);
                stamp.setRenderHint(QPainter::Antialiasing);
                stamp.scale(scale, scale);
                stamp.setPen(QPen(color, markerDiameter, Qt::SolidLine, Qt::RoundCap));
                const QPointF center(radius + fx / qreal(phases), radius + fy / qreal(phases));
                stamp.drawPoint(center / scale);
                stamp.end();
                images_.insert(key, image, int(image->sizeInBytes()));
            }
            const QPointF topLeft((x - fx) / phases - radius, (y - fy) / phases - radius);
            painter.drawImage(topLeft - origin, *image);
        }
        painter.restore();
        return true;
    }

private:
    static constexpr int phases = 64;
    qreal scale_ = 0;
    QCache<quint64, QImage> images_{12 * 1024 * 1024};
};
}

void ForgeCad::Gui::SketchMarkerLayer::paint(QPainter &painter) const {
    // Solo la superficie Qt raster riproduce questi lotti. Nessuna immagine
    // serializzata dentro QPicture e nessuna nuova proiezione durante il paint.
    static thread_local SketchDotCache cache;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    for (const auto &batch : batches) {
        if (cache.draw(painter, batch.points, batch.color)) continue;
        painter.setPen(QPen(batch.color, markerDiameter, Qt::SolidLine, Qt::RoundCap));
        painter.drawPoints(batch.points.constData(), int(batch.points.size()));
    }
    painter.fillPath(arrows, tangentColor);
    painter.restore();
}

void CadViewport::drawSketchEditMarkers(QPainter &painter, ForgeCad::Gui::SketchMarkerLayer *markers) const {
    if (!sketchMode_) return;
    const auto *sketch = activeSketchObject();
    if (!sketch) return;

    QVector<QPointF> controls, nurbs, endpoints, midpoints, pending;
    QPainterPath tangentArrows, tangentGuides;
    tangentArrows.setFillRule(Qt::WindingFill);
    const auto project = [&](const QPointF &point) {
        return projectWorldPoint(mapSketchPoint(point, *sketch));
    };
    const QRectF markerBounds = QRectF(rect()).adjusted(-5.0, -5.0, 5.0, 5.0);
    const auto addPoint = [&](QVector<QPointF> &points, const QPointF &point) {
        const auto center = project(point);
        if (markerBounds.contains(center)) points.append(center);
    };
    for (int i = 0; i < sketch->curves.size(); ++i) {
        if (isHiddenSketchReference(*sketch, 1, i)) continue;
        const auto &curve = sketch->curves.at(i);
        if (sketch->isDivisionPart(1, i)) {
            if (!curve.controlPoints.isEmpty()) addPoint(endpoints, curve.controlPoints.last());
            continue;
        }
        if (curve.tool == DrawingTool::Converted) {
            // Le curve derivate espongono solo gli estremi.
            if (!curve.controlPoints.isEmpty()) {
                addPoint(endpoints, curve.controlPoints.first());
                addPoint(endpoints, curve.controlPoints.last());
            }
            continue;
        }
        const bool hovered = sketchHover_.kind == 1 && sketchHover_.index == i;
        auto &markers = curve.tool == DrawingTool::Nurbs ? nurbs : controls;
        for (const QPointF &point : curveEditMarkers(curve, hovered)) addPoint(markers, point);

        const auto count = qMin(curve.controlPoints.size(), curve.tangentHandles.size());
        for (int k = 0; k < count; ++k) {
            const auto &pair = curve.tangentHandles.at(k);
            const auto &control = curve.controlPoints.at(k);
            for (int side : {0, 1}) {
                if (!visibleSplineHandle(curve, k, side)) continue;
                const auto &handle = side == 0 ? pair.first : pair.second;
                if (handle == control) continue;
                const QPointF start = project(control);
                const QPointF tip = project(handle);
                const QPointF delta = tip - start;
                const double length = std::hypot(delta.x(), delta.y());
                if (length <= 0.0) continue;

                const QPointF direction = delta / length;
                const QPointF normal(-direction.y(), direction.x());
                const double arrowLength = qMin(9.0, 0.75 * length);
                const QPointF base = tip - arrowLength * direction;
                const QPointF wing = (0.55 * arrowLength) * normal;
                tangentGuides.moveTo(start);
                tangentGuides.lineTo(base);
                tangentArrows.moveTo(tip);
                tangentArrows.lineTo(base + wing);
                tangentArrows.lineTo(base - wing);
                tangentArrows.closeSubpath();
            }
        }
    }
    for (const QPointF &point : curveControlPoints_) addPoint(pending, point);
    for (int i = 0; i < sketch->segments.size(); ++i) {
        if (isHiddenSketchReference(*sketch, 0, i)) continue;
        const auto &segment = sketch->segments.at(i);
        addPoint(endpoints, segment.first);
        addPoint(endpoints, segment.second);
        if (!sketch->isDivisionPart(0, i)) addPoint(midpoints, (segment.first + segment.second) * 0.5);
    }

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.strokePath(tangentGuides, QPen(tangentColor, 3.0, Qt::SolidLine, Qt::RoundCap));
    // Un tratto tondo di diametro 7 per punto. Evita di tessellare un
    // unico percorso con migliaia di ellissi a ogni movimento della camera.
    // Per pochi punti evita la seconda registrazione. OpenGL resta vettoriale.
    const bool defer = markers && controls.size() + nurbs.size() + endpoints.size()
        + midpoints.size() + pending.size() >= 64;
    const auto dots = [&](QVector<QPointF> &points, QColor color) {
        if (points.isEmpty()) return;
        if (defer) {
            markers->batches.append({std::move(points), color});
            return;
        }
        painter.setPen(QPen(color, markerDiameter, Qt::SolidLine, Qt::RoundCap));
        painter.drawPoints(points.constData(), int(points.size()));
    };
    dots(controls, QColor(255, 89, 191));
    dots(nurbs, QColor(242, 89, 191));
    dots(endpoints, QColor(255, 217, 38));
    dots(midpoints, QColor(64, 255, 89));
    dots(pending, QColor(255, 115, 64));
    if (defer) markers->arrows = std::move(tangentArrows);
    else painter.fillPath(tangentArrows, tangentColor);
    painter.restore();
}

void CadViewport::strokeHighlight(QPainter &painter, const QVector<QPointF> &points,
                                bool closed, const QColor &color, bool soften) {
    if (points.size() < 2) return;
    QPainterPath path(points.first());
    for (int index = 1; index < points.size(); ++index) path.lineTo(points.at(index));
    if (closed) path.closeSubpath();
    painter.setBrush(Qt::NoBrush);
    if (soften) {
        QColor halo = color;
        halo.setAlpha(70);
        painter.setPen(QPen(halo, 9.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
    }
    painter.setPen(QPen(color, 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(path);
}

void CadViewport::highlightSketchElement(QPainter &painter, const SketchObject &sketch,
                                const SketchElementSelection &element, const QColor &color) const {
    if (!isSketchEntityDisplayed(sketch, element.kind, element.index)
        && !(isHiddenSketchReference(sketch, element.kind, element.index) && sketchSelections_.contains(element))) return;
    if (element.kind == 0 && element.index >= 0 && element.index < sketch.segments.size()) {
        const auto &segment = sketch.segments.at(element.index);
        const QVector<QPointF> points = projectSketchPolyline({segment.first, segment.second}, sketch);
        strokeHighlight(painter, points, false, color);
        painter.setBrush(color);
        for (const QPointF &point : points) painter.drawEllipse(point, 4.0, 4.0);
    } else if (element.kind == 1 && element.index >= 0 && element.index < sketch.curves.size()) {
        const auto &curve = sketch.curves.at(element.index);
        strokeHighlight(painter, projectSketchPolyline(curve.samples, sketch), false, color);
        if (curve.tool == DrawingTool::Arc && !curve.controlPoints.isEmpty() && &sketch == activeSketchObject()) {
            const auto center = projectWorldPoint(mapSketchPoint(curve.controlPoints.first(), sketch));
            painter.setBrush(color);
            painter.drawEllipse(center, 4.0, 4.0);
        }
    }
}

void CadViewport::highlightSceneObject(QPainter &painter, const SceneSelection &target, const QColor &color) const {
    if (target.kind == SceneObjectKind::Plane && isPlaneShown(target.index)) {
        QVector<QPointF> corners;
        for (const QVector3D &corner : planeCorners(target.index)) corners.append(projectWorldPoint(corner));
        strokeHighlight(painter, corners, true, color, false);
    } else if (target.kind == SceneObjectKind::Sketch && target.index >= 0
               && target.index < sketches_.size() && sketches_.at(target.index).visible) {
        const SketchObject &sketch = sketches_.at(target.index);
        for (int index = 0; index < sketch.segments.size(); ++index)
            highlightSketchElement(painter, sketch, {0, index}, color);
        for (int index = 0; index < sketch.curves.size(); ++index)
            highlightSketchElement(painter, sketch, {1, index}, color);
    }
    if (target.kind == SceneObjectKind::Extrusion && isDatumShown(target.index)) {
        const ExtrusionObject &body = extrusions_.at(target.index);
        QVector<QPointF> corners;
        for (const QVector3D &corner : datumCorners(body.datumFrame, body.datum.size)) corners.append(projectWorldPoint(corner));
        strokeHighlight(painter, corners, true, color, false);
    }
    // I solidi estrusi vengono evidenziati dal renderer della scena.
}

void CadViewport::drawSelectionHighlight(QPainter &painter) {
    drawSectionHandle(painter);
    if (trimPartPickFinished_) return;
    painter.setRenderHint(QPainter::Antialiasing);
    drawFeatureHandle(painter);
    drawOffsetDirection(painter);
    drawFilletRadiusHandles(painter);
    drawSelectionBox(painter);
    if (sketchMode_ && activeSketch_ >= 0 && activeSketch_ < sketches_.size()) {
        if (drawingTool_ == DrawingTool::Dimension) {
            int kind = -1, index = -1;
            if (findSketchElement(cursorSketchPoint_).kind < 0 && pickSketchReferencePlaneAxis(lastMousePosition_, kind, index)) {
                GeometryRef ref;
                ref.kind = kind; ref.index = index;
                drawGeometryRef(painter, ref, kHoverColor);
            }
        }
        drawSketchReferenceHover(painter);
        if (drawingTool_ == DrawingTool::Select && !sketchViewUnlocked_
            && (hover_.kind == SceneObjectKind::Plane
                || (hover_.kind == SceneObjectKind::Extrusion && isDatumShown(hover_.index))))
            highlightSceneObject(painter, hover_, kHoverColor);
        const SketchObject &sketch = sketches_.at(activeSketch_);
        if (sketchHover_.kind >= 0 && !sketchSelections_.contains(sketchHover_))
            highlightSketchElement(painter, sketch, sketchHover_, kHoverColor);
        for (const SketchElementSelection &selected : sketchSelections_)
            highlightSketchElement(painter, sketch, selected, kSelectionColor);
        // Spigolo o curva di un corpo sotto il puntatore (strumento dei riferimenti).
        if (drawingTool_ == DrawingTool::ConvertEdges && convertHover_.body >= 0 && convertHover_.body < extrusions_.size()) {
            const QVector<QVector<QVector3D>> &edges = extrusions_.at(convertHover_.body).display.edges;
            if (convertHover_.polyline >= 0 && convertHover_.polyline < edges.size()) {
                QVector<QPointF> points;
                for (const QVector3D &p : edges.at(convertHover_.polyline)) points.append(projectWorldPoint(p));
                strokeHighlight(painter, points, false, kHoverColor);
            }
        } else if (drawingTool_ == DrawingTool::ConvertEdges && convertHover_.sketch >= 0
                   && convertHover_.sketch < sketches_.size()) {
            const SketchObject &source = sketches_.at(convertHover_.sketch);
            if (convertHover_.entityKind == 0 && convertHover_.entity >= 0 && convertHover_.entity < source.segments.size()) {
                const SketchSegment &segment = source.segments.at(convertHover_.entity);
                strokeHighlight(painter, projectSketchPolyline({segment.first, segment.second}, source), false, kHoverColor);
            } else if (convertHover_.entityKind == 1 && convertHover_.entity >= 0 && convertHover_.entity < source.curves.size()) {
                strokeHighlight(painter, projectSketchPolyline(source.curves.at(convertHover_.entity).samples, source), false, kHoverColor);
            }
        }
        if (blendFirst_ >= 0 && blendFirst_ < sketch.segments.size())
            highlightSketchElement(painter, sketch, {0, blendFirst_}, kSelectionColor);
        if (drawingTool_ == DrawingTool::Select) {
            const int midpoint = segmentMidpointAt(screenToSketchPoint(lastMousePosition_));
            for (int i = 0; i < sketch.segments.size(); ++i) {
                if (isHiddenSketchReference(sketch, 0, i)) continue;
                if (i != midpoint && !sketchSelections_.contains({0, i})) continue;
                const QPointF center = projectWorldPoint(mapSketchPoint(
                    0.5 * (sketch.segments.at(i).first + sketch.segments.at(i).second), sketch));
                painter.setPen(QPen(i == midpoint ? kHoverColor : kSelectionColor, 2.0));
                painter.setBrush(Qt::NoBrush);
                painter.drawPolygon(QPolygonF({center + QPointF(0,-5), center + QPointF(5,4), center + QPointF(-5,4)}));
                if (i == midpoint) painter.drawText(center + QPointF(9,-7), QStringLiteral("Punto medio"));
            }
        }
        // Punti scelti (Ctrl+clic) e entita' dei vincoli selezionati o sotto il puntatore.
        painter.setPen(QPen(kSelectionColor, 2.0));
        painter.setBrush(Qt::NoBrush);
        for (const SelectedPoint &point : selectedPoints_)
            if (isValidSelectedPoint(point))
                painter.drawEllipse(projectWorldPoint(mapSketchPoint(selectedPointPosition(point), sketch)), 6.0, 6.0);
        if (constraintHover_ >= 0 && !selectedConstraints_.contains(constraintHover_)) highlightConstraintEntities(painter, sketch, constraintHover_, kHoverColor);
        for (int index : selectedConstraints_) highlightConstraintEntities(painter, sketch, index, kSelectionColor);
        if (sketchMenuHover_.kind >= 0) {
            // Evidenzia anche l'entità proprietaria per distinguere punti
            // coincidenti, in particolare i centri di archi dello stesso cerchio.
            const auto &ref = sketchMenuHover_;
            if (ref.kind != 2) {
                if (const auto *division = sketch.divisionFor(ref.kind, ref.element);
                    division && division->source == ref.element) {
                    for (int i : division->parts) highlightSketchElement(painter, sketch, {ref.kind, i}, kHoverColor);
                } else highlightSketchElement(painter, sketch, {ref.kind, ref.element}, kHoverColor);
            }
            const SelectedPoint selected{ref.kind, ref.element, ref.point};
            if (ref.isPoint() && isValidSelectedPoint(selected)) {
                painter.setPen(QPen(kHoverColor, 2.5));
                painter.setBrush(Qt::NoBrush);
                painter.drawEllipse(projectWorldPoint(mapSketchPoint(selectedPointPosition(selected), sketch)), 7., 7.);
            }
        }
        drawCurvePreview(painter, sketch);
        if (!sketchDivisionPreview_.isEmpty()) {
            painter.save();
            painter.setBrush(QColor(255, 170, 60));
            painter.setPen(QPen(QColor(60, 40, 15), 1.2));
            for (const QPointF &cut : sketchDivisionPreview_)
                painter.drawEllipse(projectWorldPoint(mapSketchPoint(cut, sketch)), 4.5, 4.5);
            painter.restore();
        }
        if (!sketchPatternPreview_.isEmpty()) {
            painter.setPen(QPen(QColor(255, 170, 60), 1.8, Qt::DashLine, Qt::RoundCap));
            for (const QVector<QPointF> &polyline : sketchPatternPreview_)
                if (polyline.size() >= 2) painter.drawPolyline(projectSketchPolyline(polyline, sketch).data(), int(polyline.size()));
        }
        if (drawingTool_ == DrawingTool::Trim && trimPreview_.size() >= 2) {
            painter.setPen(QPen(kSketchTrimDiscardColor, 4.0, Qt::SolidLine, Qt::RoundCap));
            painter.drawPolyline(projectSketchPolyline(trimPreview_, sketch).data(), int(trimPreview_.size()));
        }
        drawInferenceTags(painter);
        return;
    }
    drawSpatialBridgeControls(painter);
    if(spatialAdd_) {
        painter.save();painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor(130,220,255),2));painter.setBrush(QColor(35,105,145));
        for(const auto &p:spatialNodes_)painter.drawEllipse(projectWorldPoint(QVector3D(p.x,p.y,p.z)),5,5);
        if(spatialHoverValid_) {
            const QPointF cursor=projectWorldPoint(QVector3D(spatialHover_.x,spatialHover_.y,spatialHover_.z));
            painter.setPen(QPen(QColor(255,195,90),2,Qt::DashLine));
            if(!spatialNodes_.isEmpty()){const auto &p=spatialNodes_.last();painter.drawLine(projectWorldPoint(QVector3D(p.x,p.y,p.z)),cursor);}
            painter.drawEllipse(cursor,5,5);
        }
        painter.restore();
    }
    drawMeasureOverlay(painter);
    if (refPicking_ || !refMarks_.isEmpty() || !referenceListMarks_.isEmpty()) {
        const auto referenceColor = [this](const GeometryRef &ref, const QColor &fallback) {
            const bool edge = ref.kind == 4 || (ref.kind == 5 && ref.point.role == kEdgePointFaceBoundary);
            return edge ? featureHighlightColor_ : fallback;
        };
        if (refPicking_ && (refPickRoles_ & ForgeCad::DatumRolePoint)) {
            painter.setPen(QPen(QColor(130, 215, 255, 210), 1.5));
            painter.setBrush(QColor(35, 105, 145, 210));
            for (int index = 0; index < sketches_.size(); ++index) {
                if (!referenceSketchEligible(index)) continue;
                const auto &sketch = sketches_.at(index);
                for (int i = 0; i < sketch.curves.size(); ++i) {
                    const auto &curve = sketch.curves.at(i);
                    if (curve.tool != DrawingTool::Spline || !isSketchEntityDisplayed(sketch, 1, i)) continue;
                    for (const QPointF &node : curve.controlPoints)
                        painter.drawEllipse(projectWorldPoint(mapSketchPoint(node, sketch)), 4.5, 4.5);
                }
            }
            for (int body = 0; body < extrusions_.size(); ++body) {
                const auto &feature = extrusions_.at(body);
                for (int entity = 0; entity < qMax(1, int(feature.curves.size())); ++entity) {
                    QVector3D point;
                    if (!curveBodyEndpoint(body, 0, point, entity)) continue;
                    painter.drawEllipse(projectWorldPoint(point), 4.5, 4.5);
                    if (curveBodyEndpoint(body, 1, point, entity))
                        painter.drawEllipse(projectWorldPoint(point), 4.5, 4.5);
                    if (feature.feature != BodyFeature::SpatialSketch || entity >= feature.spatialSketch.entities.size()) continue;
                    const auto &curve = feature.spatialSketch.entities.at(entity);
                    if (curve.bridge || (!curve.spline && !spatialBridgePicking_)) continue;
                    const auto end = curve.points.size() - (curve.closed ? 0 : 1);
                    for (int n = 1; n < end; ++n) {
                        const auto &node = curve.points.at(n);
                        painter.drawEllipse(projectWorldPoint(QVector3D(float(node.x), float(node.y), float(node.z))), 4.5, 4.5);
                    }
                }
            }
        }
        for (const GeometryRef &mark : refMarks_)
            drawGeometryRef(painter, mark, edgePicking_ && mark.kind == 4
                ? QColor(255, 175, 40) : referenceColor(mark, kSelectionColor));
        if (refPicking_ && refHoverValid_ && !spatialBridgePicking_)
            drawGeometryRef(painter, refHover_, referenceColor(refHover_, kHoverColor),
                            &refHoverFace_, refHoverFaceBody_);
        for (const GeometryRef &mark : referenceListMarks_)
            drawGeometryRef(painter, mark, referenceColor(mark, kHoverColor));
        return;
    }
    if (hover_ != selection_ && !selectedObjects_.contains(hover_)) highlightSceneObject(painter, hover_, kHoverColor);
    highlightSceneObject(painter, selection_, kSelectionColor);
    for (const SceneSelection &object : selectedObjects_)
        if (object != selection_) highlightSceneObject(painter, object, kSelectionColor);
}

void CadViewport::drawPlaneResizeHandles(QPainter &painter) {
    SceneSelection target;
    QVector<QVector3D> corners;
    QVector3D center;
    double half;
    if (!resizablePlane(target, corners, center, half)) return;
    painter.setPen(QPen(kSelectionColor, 1.5));
    painter.setBrush(QColor(35, 45, 60));
    for (const auto &corner : corners) {
        const QPointF p = projectWorldPoint(corner);
        painter.drawRect(QRectF(p - QPointF(4, 4), QSizeF(8, 8)));
    }
}

void CadViewport::drawReferencePlanes() {
    std::array<ForgeCad::Gui::SceneRenderer::ReferencePlane, 3> planes;
    for (int plane = 0; plane < 3; ++plane) {
        auto &display = planes[plane];
        display.visible = isPlaneShown(plane);
        if (!display.visible) continue;
        display.corners = planeCorners(plane);
        if (selectedPlane_ == plane) display.emphasis += 1.0f;
        if (hover_ == SceneSelection{SceneObjectKind::Plane, plane, -1}) display.emphasis += 0.8f;
    }
    sceneRenderer_.drawReferencePlanes(overlayRenderer_, planes);
}

void CadViewport::drawDatumQuad(const QVector<QVector3D> &corners, const GLfloat *color, float emphasis) {
    sceneRenderer_.drawDatumQuad(overlayRenderer_, corners, color, emphasis);
}

void CadViewport::drawDatumPlanes() {
    sceneRenderer_.drawPlanePass([this] {
        static const GLfloat datumColor[] = {0.72f, 0.52f, 0.98f}, previewColor[] = {0.98f, 0.66f, 0.28f};
        for (int index = 0; index < extrusions_.size(); ++index) {
            if (!isDatumShown(index)) continue;
            const ExtrusionObject &body = extrusions_.at(index);
            const SceneSelection self{SceneObjectKind::Extrusion, index, -1};
            const float emphasis = (selection_ == self ? 1.0f : 0.0f) + (hover_ == self ? 0.8f : 0.0f);
            drawDatumQuad(datumCorners(body.datumFrame, body.datum.size), datumColor, emphasis);
        }
        if (datumPreviewValid_) drawDatumQuad(datumCorners(datumPreviewFrame_, datumPreviewSize_), previewColor, 1.0f);
    });
}

void CadViewport::drawDatumLabels(QPainter &painter) const {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(uiFont(9, QFont::DemiBold));
    const auto drawNormal = [&](const QVector3D &origin, const QVector3D &normal, double half, const QColor &color, const QVector<QVector3D> &corners) {
        if (normal.lengthSquared() < 1e-12f) return;
        const QVector3D direction = normal.normalized();
        const double unit = double(camera_.zoom_) / qMax(1, height());
        const float length = float(qBound(36.0 * unit, 0.65 * half, 90.0 * unit));
        QVector3D anchor = origin;
        const auto unobscured = [&](const QVector3D &point) {
            QRectF bounds(projectWorldPoint(point), QSizeF(1, 1));
            for (float sign : {-1.0f, 1.0f})
                bounds = bounds.united(QRectF(projectWorldPoint(point + sign * length * direction), QSizeF(1, 1)));
            bounds.adjust(-18.0, -24.0, 26.0, 18.0);
            if (!QRectF(rect()).contains(bounds)) return false;
            for (auto *panel : findChildren<QDialog *>(QStringLiteral("functionDialogPanel")))
                if (panel->isVisible() && bounds.intersects(QRectF(panel->mapTo(this, QPoint()), panel->size()))) return false;
            return true;
        };
        if (!unobscured(anchor)) {
            bool placed = false;
            // L'attacco rimane sul piano; considerare entrambi i versi evita
            // spostamenti dell'attacco quando si inverte la normale.
            for (float fraction : {0.5f, 0.75f}) {
                for (const auto &corner : corners) {
                    const auto candidate = origin + fraction * (corner - origin);
                    if (unobscured(candidate)) { anchor = candidate; placed = true; break; }
                }
                if (placed) break;
            }
        }
        const QPointF base = projectWorldPoint(anchor), tip = projectWorldPoint(anchor + length * direction);
        const double pixels = pointDistance(base, tip);
        const QColor outline(20, 25, 32, 220);
        QPointF label;
        if (pixels >= 8.0) {
            const QPointF along = (tip - base) / pixels, side(-along.y(), along.x());
            const double head = qMin(10.0, 0.4 * pixels);
            painter.setPen(QPen(outline, 5.0, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(base, tip);
            painter.setPen(QPen(color, 2.5, Qt::SolidLine, Qt::RoundCap));
            painter.drawLine(base, tip);
            painter.setPen(QPen(outline, 1.2));
            painter.setBrush(color);
            painter.drawPolygon(QPolygonF{tip, tip - head * along + 0.45 * head * side,
                                         tip - head * along - 0.45 * head * side});
            painter.drawEllipse(base, 2.5, 2.5);
            label = tip + QPointF(7.0, -7.0);
        } else {
            // Vista di punta: punto verso l'osservatore, croce nel verso opposto.
            QVector3D rayOrigin, rayDirection;
            viewRay(base.toPoint(), rayOrigin, rayDirection);
            painter.setPen(QPen(outline, 4.0));
            painter.setBrush(outline);
            painter.drawEllipse(base, 7.0, 7.0);
            painter.setPen(QPen(color, 1.8));
            painter.drawEllipse(base, 7.0, 7.0);
            if (QVector3D::dotProduct(direction, rayDirection) < 0.0f) {
                painter.setBrush(color);
                painter.setPen(Qt::NoPen);
                painter.drawEllipse(base, 2.5, 2.5);
            } else {
                painter.drawLine(base + QPointF(-3, -3), base + QPointF(3, 3));
                painter.drawLine(base + QPointF(-3, 3), base + QPointF(3, -3));
            }
            label = base + QPointF(11.0, -9.0);
        }
        const QFontMetricsF metrics(painter.font());
        const QRectF box(label.x() - 3.0, label.y() - metrics.ascent() - 2.0,
                         metrics.horizontalAdvance(QStringLiteral("N")) + 6.0, metrics.height() + 4.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(outline);
        painter.drawRoundedRect(box, 3.0, 3.0);
        painter.setPen(color);
        painter.drawText(label, QStringLiteral("N"));
    };
    const bool showHoverNormals = property("planeNormalsOnHover").toBool();
    const std::array<QVector3D, 3> normals{{{0, 0, 1}, {0, 1, 0}, {1, 0, 0}}};
    const std::array<QColor, 3> colors{{QColor(80, 165, 250), QColor(60, 200, 150), QColor(245, 140, 90)}};
    for (int plane = 0; plane < 3; ++plane) {
        const bool hovered = hover_ == SceneSelection{SceneObjectKind::Plane, plane, -1}
            || (refPicking_ && refHoverValid_ && refHover_.kind == 1 && refHover_.index == plane);
        if (!showHoverNormals || !isPlaneShown(plane) || !hovered) continue;
        const auto corners = planeCorners(plane);
        const auto center = 0.5f * (corners[0] + corners[2]);
        const auto size = referencePlaneExtents(plane);
        // L'attacco resta sul piano, distinto dagli assi globali nell'origine.
        drawNormal(center + 0.22f * (corners[2] - center), normals[plane], qMin(size.width(), size.height()), colors[plane], corners);
    }
    for (int index = 0; index < extrusions_.size(); ++index) {
        if (!isDatumShown(index)) continue;
        const ExtrusionObject &body = extrusions_.at(index);
        const QVector<QVector3D> corners = datumCorners(body.datumFrame, body.datum.size);
        const QVector3D c(float(body.datumFrame.origin[0]), float(body.datumFrame.origin[1]), float(body.datumFrame.origin[2]));
        const QVector3D n(float(body.datumFrame.normal[0]), float(body.datumFrame.normal[1]), float(body.datumFrame.normal[2]));
        const bool hovered = hover_ == SceneSelection{SceneObjectKind::Extrusion, index, -1}
            || (refPicking_ && refHoverValid_ && refHover_.kind == 8 && refHover_.index == index);
        if (showHoverNormals && hovered) drawNormal(c, n, datumHalf(body.datum.size), QColor(195, 150, 255), corners);
        painter.setPen(QColor(205, 180, 255));
        painter.drawText(projectWorldPoint(c + 0.8f * (corners.at(2) - c)), body.name);
    }
    if (datumPreviewValid_) {
        const auto &f = datumPreviewFrame_;
        QVector3D anchor(float(f.origin[0]), float(f.origin[1]), float(f.origin[2]));
        if (featureHandleChanged_ && featureHandleDefinition_.feature == BodyFeature::DatumPlane)
            anchor += 0.45f * (datumCorners(f, datumPreviewSize_).at(2) - anchor);
        drawNormal(anchor,
                   QVector3D(float(f.normal[0]), float(f.normal[1]), float(f.normal[2])),
                   datumHalf(datumPreviewSize_), QColor(255, 185, 90), datumCorners(f, datumPreviewSize_));
    }
    painter.restore();
}

void CadViewport::drawGeometryRef(QPainter &painter, const GeometryRef &ref, const QColor &color, const FaceHit *face , int faceBody ) const {
    // Il contorno di un appoggio già memorizzato viene disegnato
    // separatamente dalla mesh. Vale la stessa visibilità del picker.
    if (refPicking_ || edgePicking_) {
        if (ForgeCad::isBodyRef(ref) && !isBodyVisibleInScene(ref.index)) return;
        if (ForgeCad::isSketchRef(ref) &&
            (ref.index < 0 || ref.index >= sketches_.size() || !isSketchDrawn(ref.index))) return;
    }
    const auto dot = [&](const QVector3D &p) {
        const QPointF q = projectWorldPoint(p);
        painter.setPen(QPen(color, 2.0));
        painter.setBrush(color);
        painter.drawEllipse(q, 5.0, 5.0);
    };
    const QVector3D point(float(ref.point.x), float(ref.point.y), float(ref.point.z));
    if (ForgeCad::isDatumEdgePoint(ref)) {
        ForgeCad::ResolvedRef resolved;
        if (ForgeCad::resolveGeometryRef(ref, extrusions_.size(), sketches_, extrusions_, resolved, nullptr))
            dot(QVector3D(resolved.point.x(), resolved.point.y(), resolved.point.z()));
        return;
    }
    if (ref.kind == 5 && ref.element.kind == ForgeCad::kThreadCenterRole) {
        const auto center = projectWorldPoint(point);
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(Qt::NoBrush);
        if (ref.element.point & 2) {
            painter.setPen(QPen(QColor(246,164,45),2));
            painter.drawEllipse(center,15,15);
        }
        painter.setPen(QPen((ref.element.point & 1) ? QColor(60,225,164) : color,2));
        painter.drawEllipse(center,7,7);
        painter.drawLine(center-QPointF(12,0),center+QPointF(12,0));
        painter.drawLine(center-QPointF(0,12),center+QPointF(0,12));
        if (ref.element.element >= 0) painter.drawText(center+QPointF(15,-10),QString::number(ref.element.element+1));
        painter.restore();
        return;
    }
    switch (ref.kind) {
    case 0: dot(QVector3D()); break;
    case 1:
        if (ref.index >= 0 && ref.index < 3) {
            QVector<QPointF> corners;
            for (const QVector3D &corner : planeCorners(ref.index)) corners.append(projectWorldPoint(corner));
            strokeHighlight(painter, corners, true, color);
        }
        break;
    case 2: {
        QVector3D tip;
        tip[qBound(0, ref.index, 2)] = float(axisDisplayLength());
        strokeHighlight(painter, {projectWorldPoint(QVector3D()), projectWorldPoint(tip)}, false, color);
        break;
    }
    case 3: dot(point); break;
    case 4: {
        FaceHit points;
        points.edges = {ref.point};
        for (int e : faceDisplayEdges(ref.index, points)) {
            QVector<QPointF> projected;
            for (const QVector3D &p : extrusions_.at(ref.index).display.edges.at(e)) projected.append(projectWorldPoint(p));
            strokeHighlight(painter, projected, false, color);
        }
        break;
    }
    case 5: {
        // La faccia sotto il puntatore, oppure (riferimento gia' scelto) quella
        // ritrovata come nella risoluzione: l'indice salvato puo' essere vecchio.
        FaceHit resolved;
        const FaceHit *edgesOf = face && faceBody == ref.index ? face : nullptr;
        if (!face && ref.index >= 0 && ref.index < extrusions_.size() && extrusions_.at(ref.index).forgeBody) {
            resolved.face = ForgeCad::resolveFaceReference(*extrusions_.at(ref.index).forgeBody, ref.point,
                                                           std::numeric_limits<double>::max()).index;
            edgesOf = &resolved;
        }
        if (edgesOf)
            for (int e : faceDisplayEdges(ref.index, *edgesOf)) {
                QVector<QPointF> projected;
                for (const QVector3D &p : extrusions_.at(ref.index).display.edges.at(e)) projected.append(projectWorldPoint(p));
                strokeHighlight(painter, projected, false, color);
            }
        break;
    }
    case 6:
        if (ref.index >= 0 && ref.index < sketches_.size()) {
            const SketchObject &sketch = sketches_.at(ref.index);
            const ConstraintRef &e = ref.element;
            if (e.kind == 0 && e.element >= 0 && e.element < sketch.segments.size())
                dot(mapSketchPoint(e.point == 0 ? sketch.segments.at(e.element).first : sketch.segments.at(e.element).second, sketch));
            else if (e.kind == 1 && e.element >= 0 && e.element < sketch.curves.size() && e.point >= 0 && e.point < sketch.curves.at(e.element).controlPoints.size())
                dot(mapSketchPoint(sketch.curves.at(e.element).controlPoints.at(e.point), sketch));
        }
        break;
    case 7:
        if (ref.index >= 0 && ref.index < sketches_.size()) {
            const SketchObject &sketch = sketches_.at(ref.index);
            if (ref.isSketchChain()) {
                for (const auto &member : ref.sketchChain)
                    if (member.element >= 0) highlightSketchElement(painter, sketch, {member.kind, member.element}, color);
            } else if (ref.element.kind < 0) {
                for (int i = 0; i < sketch.segments.size(); ++i) highlightSketchElement(painter, sketch, {0, i}, color);
                for (int i = 0; i < sketch.curves.size(); ++i) highlightSketchElement(painter, sketch, {1, i}, color);
            } else highlightSketchElement(painter, sketch, {ref.element.kind, ref.element.element}, color);
        }
        break;
    case 8:
        if (ref.index >= 0 && ref.index < extrusions_.size() && extrusions_.at(ref.index).datumValid) {
            QVector<QPointF> corners;
            for (const QVector3D &corner : datumCorners(extrusions_.at(ref.index).datumFrame, extrusions_.at(ref.index).datum.size))
                corners.append(projectWorldPoint(corner));
            strokeHighlight(painter, corners, true, color);
        }
        break;
    case 9:
        if (ref.index >= 0 && ref.index < extrusions_.size())
            for (const QVector<QVector3D> &polyline : extrusions_.at(ref.index).display.edges) {
                QVector<QPointF> projected;
                for (const QVector3D &p : polyline) projected.append(projectWorldPoint(p));
                strokeHighlight(painter, projected, false, color);
            }
        break;
    case 10: {
        if (ref.point.geometry == ForgeCad::kSpatialCurveReference && ref.element.element != -1) {
            ForgeCad::ResolvedRef resolved;
            if (ForgeCad::resolveGeometryRef(ref, int(extrusions_.size()), sketches_, extrusions_, resolved, nullptr) && resolved.hasPoint)
                dot(QVector3D(float(resolved.point.x()), float(resolved.point.y()), float(resolved.point.z())));
        } else {
            QVector3D endpoint;
            if (snapRefPosition(ref, endpoint)) dot(endpoint);
            else dot(point);
        }
        break;
    }
    case ForgeCad::kGeometryRefEdgeMidpoint:
    case ForgeCad::kGeometryRefEdgeCenter: {
        QVector3D p = point;
        if (snapRefPosition(ref, p)) {
            const bool center = ref.kind == ForgeCad::kGeometryRefEdgeCenter;
            dot(p);
            const QPointF q = projectWorldPoint(p);
            painter.setPen(color);
            painter.drawText(q + QPointF(9.0, -7.0), center ? QStringLiteral("⊙ Centro") : QStringLiteral("◇ Punto medio"));
        }
        break;
    }
    default: break;
    }
}



ForgeCad::DisplayCache::Lighting CadViewport::sceneLighting(const QMatrix4x4 &modelView) const {
    ForgeCad::DisplayCache::Lighting lighting;
    const bool inspection = lightingPreset_ == 2;
    lighting.ambient = inspection ? QVector4D(0.13f, 0.14f, 0.17f, 1.0f) : QVector4D(0.20f, 0.22f, 0.26f, 1.0f);
    // Lo zero disattiva solo il riflesso Phong. In Ispezione restano la luce
    // diffusa dello sfondo e i riflessi geometrici dei due pannelli.
    lighting.shininess = inspection ? 0.0f : (lightingPreset_ == 1 ? 36.0f : 110.0f);
    updateSceneBounds();
    const QVector3D centerEye = modelView.map(0.5f * (sceneMin_ + sceneMax_));
    const float radius = qMax(0.5f * (sceneMax_ - sceneMin_).length(), 4.0f);
    // Le luci seguono la vista. L'ambiente conserva due slot indipendenti.
    const float keyScale = background_.affectsLighting
        ? 1.0f - 0.35f * qBound(0.0f, background_.lightingStrength, 1.0f) : 1.0f;
    for (size_t i = 0; i < sceneLights_.size(); ++i) {
        const auto &light = sceneLights_[i];
        lighting.positions[i] = QVector4D(centerEye + radius * light.offset, 1.0f);
        const float strength = light.intensity * keyScale;
        lighting.colors[i] = QVector4D(light.color.redF() * strength, light.color.greenF() * strength,
                                       light.color.blueF() * strength, 1.0f);
        lighting.enabled[i] = light.enabled && strength > 0;
        if (inspection) {
            const float angle = light.rotationDegrees * float(M_PI) / 180.0f;
            lighting.rectangles[i] = QVector4D(0.5f * radius * float(light.size.width()),
                                              0.5f * radius * float(light.size.height()),
                                              std::cos(angle), std::sin(angle));
        }
    }
    configureEnvironmentLighting(lighting);
    return lighting;
}

void CadViewport::configureEnvironmentLighting(ForgeCad::DisplayCache::Lighting &lighting) const {
    if (!background_.affectsLighting) return;
    const float strength = qBound(0.0f, background_.lightingStrength, 1.0f);
    const QColor start = background_.startColor;
    const QColor end = background_.gradient ? background_.endColor : start;
    lighting.ambient = QVector4D(
        lighting.ambient.x() * (1.0f - 0.5f * strength) + float(start.redF() + end.redF()) * 0.25f * strength,
        lighting.ambient.y() * (1.0f - 0.5f * strength) + float(start.greenF() + end.greenF()) * 0.25f * strength,
        lighting.ambient.z() * (1.0f - 0.5f * strength) + float(start.blueF() + end.blueF()) * 0.25f * strength, 1.0f);
    const float radians = background_.angle * float(M_PI) / 180.0f;
    const float dx = std::cos(radians), dy = std::sin(radians);
    const float diffuse = 0.55f * strength;
    lighting.positions[2] = QVector4D(-dx, -dy, 0.6f, 0.0f);
    lighting.positions[3] = QVector4D(dx, dy, 0.6f, 0.0f);
    lighting.colors[2] = QVector4D(float(start.redF()) * diffuse, float(start.greenF()) * diffuse,
                                   float(start.blueF()) * diffuse, 1.0f);
    lighting.colors[3] = QVector4D(float(end.redF()) * diffuse, float(end.greenF()) * diffuse,
                                   float(end.blueF()) * diffuse, 1.0f);
    lighting.enabled[2] = lighting.enabled[3] = 1;
}

QVector<QVector3D> CadViewport::dashedSketchSegments(const QVector<QVector3D> &points,
                                                    double dash, double gap) const {
    QVector<QVector3D> segments;
    const QRectF viewport = QRectF(rect()).adjusted(-2.0, -2.0, 2.0, 2.0);
    const double period = dash + gap;
    double phase = 0.0;
    for (qsizetype i = 1; i < points.size(); ++i) {
        const auto &from = points.at(i - 1), &to = points.at(i);
        const auto a = projectWorldPoint(from), b = projectWorldPoint(to);
        const double length = pointDistance(a, b);
        if (!(length > 1e-9) || !std::isfinite(length)) continue;
        if (const auto visible = visibleDiagnosticSegment(a, b, viewport)) {
            const double start = pointDistance(a, visible->p1());
            const double visibleLength = visible->length();
            const double offset = std::fmod(phase + start, period);
            // Conserva la fase tra i segmenti, anche quando il tratto
            // precedente è fuori campo. Emetti solo i trattini visibili.
            for (double at = -offset; at < visibleLength; at += period) {
                const double first = qMax(0.0, at), last = qMin(visibleLength, at + dash);
                if (first < last) {
                    segments.append(from + float((start + first) / length) * (to - from));
                    segments.append(from + float((start + last) / length) * (to - from));
                }
            }
        }
        phase = std::fmod(phase + length, period);
    }
    return segments;
}

void CadViewport::drawSketch() {
    // In modalita' schizzo gli schizzi stanno sopra i corpi: anche le entita'
    // dentro un solido (sezioni) o sugli spigoli (riferimenti) si vedono.
    if (sketchMode_) glDisable(GL_DEPTH_TEST);
    const auto drawDashedPolyline = [this](const QVector<QVector3D> &points, const QVector4D &color,
                                           double dash = 7.0, double gap = 5.0) {
        overlayRenderer_.draw(GL_LINES, dashedSketchSegments(points, dash, gap), color);
    };
    glLineWidth(2.0f);
    const double markerSize = pickTolerance(7.0);
    QVector<QMatrix4x4> segmentInstances[2];  // definito, normale
    QVector<QVector3D> constructionLines, axisLines;
    QVector<QVector3D> constructionMarkers;
    const auto lineTransform = [](const QVector3D &first, const QVector3D &second) {
        const QVector3D delta = second - first;
        return QMatrix4x4(delta.x(), 0.0f, 0.0f, first.x(),
                          delta.y(), 0.0f, 0.0f, first.y(),
                          delta.z(), 0.0f, 0.0f, first.z(),
                          0.0f,      0.0f, 0.0f, 1.0f);
    };
    // Nello schizzo attivo le entita' completamente definite sono bianche (come in SolidWorks, dove sono nere).
    const ForgeCad::SketchAnalysis *analysis = sketchMode_ && activeSketchObject() ? &sketchAnalysis() : nullptr;
    for (int sketchIndex = 0; sketchIndex < sketches_.size(); ++sketchIndex) {
        if (!isSketchDrawn(sketchIndex)) continue;
        const SketchObject &sketch = sketches_.at(sketchIndex);
        const bool active = analysis && sketchIndex == activeSketch_;
        for (int index = 0; index < sketch.segments.size(); ++index) {
            if (!isSketchEntityDisplayed(sketch, 0, index)) continue;
            const auto &segment = sketch.segments.at(index);
            const bool construction = sketch.isConstructionSegment(index);
            const QVector3D first = mapSketchPoint(segment.first, sketch);
            const QVector3D second = mapSketchPoint(segment.second, sketch);
            if (pointDistance(segment.first, segment.second) <= ForgeCad::sketchConnectionTolerance() && construction) {
                for (const QPointF &arm : {QPointF(markerSize, 0.0), QPointF(0.0, markerSize)}) {
                    const QVector3D a = mapSketchPoint(segment.first - arm, sketch), b = mapSketchPoint(segment.first + arm, sketch);
                    constructionMarkers.push_back(a);
                    constructionMarkers.push_back(b);
                }
                continue;
            }
            if (sketch.symmetryAxes.contains(index)) axisLines += QVector<QVector3D>{first, second};
            else if (construction) constructionLines += QVector<QVector3D>{first, second};
            else {
                const int style = active && analysis->segmentDefined.value(index) ? 0 : 1;
                segmentInstances[style].push_back(lineTransform(first, second));
            }
        }
    }
    const QVector<QVector3D> unitLine{QVector3D(0, 0, 0), QVector3D(1, 0, 0)};
    const QVector4D definedColor(0.94f, 0.96f, 1.0f, 1.0f);
    const QVector4D normalColor(kSketchSegmentColor.redF(), kSketchSegmentColor.greenF(), kSketchSegmentColor.blueF(), 1);
    overlayRenderer_.setStipple(false);
    overlayRenderer_.drawInstanced(GL_LINES, unitLine, definedColor, segmentInstances[0]);
    overlayRenderer_.drawInstanced(GL_LINES, unitLine, normalColor, segmentInstances[1]);
    for (int k = 0; k + 1 < constructionLines.size(); k += 2)
        drawDashedPolyline({constructionLines.at(k), constructionLines.at(k + 1)}, QVector4D(0.55f, 0.78f, 0.92f, 1.0f));
    for (int k = 0; k + 1 < axisLines.size(); k += 2)
        drawDashedPolyline({axisLines.at(k), axisLines.at(k + 1)}, QVector4D(0.35f, 0.92f, 0.82f, 1.0f), 11.0, 4.0);
    overlayRenderer_.setStipple(false);
    overlayRenderer_.draw(GL_LINES, constructionMarkers, QVector4D(0.35f, 0.92f, 0.92f, 1.0f));
    // Lo stato resta pieno per tutti gli overlay disegnati dopo gli schizzi.
    overlayRenderer_.setStipple(false);
    glLineWidth(2.5f);
    for (int sketchIndex = 0; sketchIndex < sketches_.size(); ++sketchIndex) {
        if (!isSketchDrawn(sketchIndex)) continue;
        const SketchObject &sketch = sketches_.at(sketchIndex);
        const bool active = analysis && sketchIndex == activeSketch_;
        for (int curveIndex = 0; curveIndex < sketch.curves.size(); ++curveIndex) {
            if (!isSketchEntityDisplayed(sketch, 1, curveIndex)) continue;
            const CurveObject &curve = sketch.curves.at(curveIndex);
            QVector4D color(0.55f, 0.78f, 0.92f, 1.0f);
            if (!curve.construction) {
                if (active && analysis->curveDefined.value(curveIndex)) color = QVector4D(0.94f, 0.96f, 1.0f, 1.0f);
                else color = QVector4D(curve.tool == DrawingTool::Nurbs ? 0.85f : 0.95f,
                                       curve.tool == DrawingTool::Nurbs ? 0.35f : 0.65f, 1.0f, 1.0f);
            }
            QVector<QVector3D> samples;
            samples.reserve(curve.samples.size());
            if(curve.tool==DrawingTool::Point && curve.controlPoints.size()==1) {
                QVector<QVector3D> marker;const auto p=curve.controlPoints[0];
                for(const QPointF &arm:{QPointF(markerSize*0.6,0),QPointF(0,markerSize*0.6)})
                    marker<<mapSketchPoint(p-arm,sketch)<<mapSketchPoint(p+arm,sketch);
                overlayRenderer_.draw(GL_LINES,marker,color);continue;
            }
            for (const QPointF &sample : curve.samples) {
                const QVector3D world = mapSketchPoint(sample, sketch);
                samples.push_back(world);
            }
            if (curve.construction) drawDashedPolyline(samples, color);
            else if (curve.tool == DrawingTool::Spline) overlayRenderer_.drawWideLineStrip(samples, color, 3.5f);
            else overlayRenderer_.draw(GL_LINE_STRIP, samples, color);
            // Il poligono di controllo di un arco aggiungerebbe raggio e corda.
            if (curve.construction || sketch.isDivisionPart(1, curveIndex) || curve.tool == DrawingTool::Converted
                || curve.tool == DrawingTool::Spline || curve.tool == DrawingTool::Circle || curve.tool == DrawingTool::Arc) continue;
            QVector<QVector3D> controls;
            controls.reserve(curve.controlPoints.size());
            for (const QPointF &control : curve.controlPoints) {
                const QVector3D world = mapSketchPoint(control, sketch);
                controls.push_back(world);
            }
            overlayRenderer_.draw(GL_LINE_STRIP, controls, QVector4D(0.75f, 0.75f, 0.80f, 1.0f));
        }
    }
    glEnable(GL_DEPTH_TEST);
}

void CadViewport::drawSketchLoftFailure(QPainter &painter) const {
    // Una sezione non attraversata dalla guida resta visibile sopra la scena
    // fino a quando l'anteprima viene corretta o chiusa.
    if (!previewLoftErrors_.isEmpty() || previewErrorSketch_ < 0 || previewErrorSketch_ >= sketches_.size()) return;
    const auto &sketch = sketches_.at(previewErrorSketch_);
    QPainterPath path;
    const auto add = [&](const QVector<QPointF> &points) {
        const auto screen = projectSketchPolyline(points, sketch);
        if (screen.size() >= 2) path.addPolygon(QPolygonF(screen));
    };
    for (int i = 0; i < sketch.segments.size(); ++i)
        if (isSketchEntityDisplayed(sketch, 0, i)) {
            const auto &segment = sketch.segments.at(i);
            add({segment.first, segment.second});
        }
    for (int i = 0; i < sketch.curves.size(); ++i)
        if (isSketchEntityDisplayed(sketch, 1, i)) add(sketch.curves.at(i).samples);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.strokePath(path, QPen(QColor(255, 41, 31), 6.0, Qt::SolidLine, Qt::RoundCap));
    painter.strokePath(path, QPen(QColor(255, 217, 51), 2.0, Qt::SolidLine, Qt::RoundCap));
    painter.restore();
}

void CadViewport::drawExtrusionOutline(const ExtrusionObject &extrusion, const QColor &color, float width) {
    displayCache_.outline(extrusion.display, ForgeCad::isCurveBody(extrusion), color, width);
}

// Il punto del clic serve alla risoluzione topologica, non è un vertice.
// Un unico colore per faccia anche quando compare in più campi del pannello.
std::map<int, QColor> CadViewport::referenceFaceColors(int index) const {
    std::map<int, QColor> colors;
    const auto &body = extrusions_.at(index);
    const auto collect = [&](const QVector<GeometryRef> &refs, const QColor &color) {
        for (const auto &ref : refs) {
            // I mirini numerati sono già in coordinate modello. Una ricerca
            // della faccia per ogni centro ad ogni fotogramma sarebbe inutile.
            if (ref.kind != 5 || ref.element.kind == ForgeCad::kThreadCenterRole || ref.index != index || !body.forgeBody) continue;
            const auto face = ForgeCad::resolveFaceReference(*body.forgeBody, ref.point,
                                                             std::numeric_limits<double>::max());
            if (face.valid()) colors[face.index] = color;
        }
    };
    collect(refMarks_, kSelectionColor);
    collect(referenceListMarks_, kHoverColor);
    if (refPicking_ && refHoverValid_ && refHoverFaceBody_ == index && refHoverFace_.face >= 0)
        colors[refHoverFace_.face] = kHoverColor;
    if (edgePicking_ && edgePickHelix_ && hoverEdgeBody_ == index && hoverEdgeFace_ >= 0)
        colors[hoverEdgeFace_] = kHoverColor;
    return colors;
}

void CadViewport::drawFeatureHighlightFaces(int index) {
    const auto references = referenceFaceColors(index);
    if (!references.empty()) {
        for (const auto &[id, color] : references) {
            const auto face = ForgeCad::analysisFaceDisplay(extrusions_.at(index).display, id);
            sceneRenderer_.drawHighlightFaces(displayCache_, face, false, color);
        }
        return;
    }
    if (sketchMode_ && sketchBodyOpacity_ < 0.999) return;
    if (index == bodyHighlight_)
        sceneRenderer_.drawHighlightFaces(displayCache_, extrusions_.at(index).display, true, featureHighlightColor_);
    for (const FeatureHighlight &highlight : featureHighlights_)
        if (highlight.body == index && !highlight.display.vertices.isEmpty())
            sceneRenderer_.drawHighlightFaces(displayCache_, highlight.display, false, featureHighlightColor_);
}

void CadViewport::drawFeatureHighlightEdges(int index) {
    const QColor edge = featureHighlightColor_.lighter(120);
    if (index == bodyHighlight_)
        sceneRenderer_.drawHighlightEdges(displayCache_, extrusions_.at(index).display, true, edge);
    for (const FeatureHighlight &highlight : featureHighlights_)
        if (highlight.body == index && !highlight.display.edges.isEmpty())
            sceneRenderer_.drawHighlightEdges(displayCache_, highlight.display, false, edge);
}

void CadViewport::drawSelectedFace() {
    if (trimPartPickFinished_ || edgePicking_ || sketchMode_ || selectedFace_.body < 0
        || selectedFace_.body >= extrusions_.size()) return;
    sceneRenderer_.drawSelectedFace(overlayRenderer_, extrusions_.at(selectedFace_.body).display,
                                     faceDisplayEdges(selectedFace_.body, selectedFace_.hit), kSelectionColor);
}

void CadViewport::drawTopologyHighlight(QPainter &painter) const {
    if (!topologyIdsVisible_ || topologyHighlightBody_ < 0 || topologyHighlightBody_ >= extrusions_.size()) return;
    const BodyDisplay &display = extrusions_.at(topologyHighlightBody_).display;
    QVector<int> indices;
    QColor color;
    if (topologyHighlightEdge_ >= 0) {
        const int index = display.edgeIds.indexOf(topologyHighlightEdge_);
        if (index >= 0) indices.append(index);
        color = QColor(90, 245, 255);
    } else if (topologyHighlightFace_ >= 0 && topologyHighlightFace_ < display.faceEdges.size()) {
        indices = display.faceEdges.at(topologyHighlightFace_);
        color = QColor(255, 220, 70);
    }
    QPainterPath path;
    for (const int index : indices) {
        if (index < 0 || index >= display.edges.size()) continue;
        const auto &points = display.edges.at(index);
        if (points.size() < 2) continue;
        path.moveTo(projectWorldPoint(points.first()));
        for (qsizetype i = 1; i < points.size(); ++i) path.lineTo(projectWorldPoint(points.at(i)));
    }
    if (path.isEmpty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.strokePath(path, QPen(QColor(8, 13, 18), 6.0, Qt::SolidLine, Qt::RoundCap));
    painter.strokePath(path, QPen(color, 3.5, Qt::SolidLine, Qt::RoundCap));
    painter.restore();
}

void CadViewport::drawPickedEdges() {
    drawSelectedFace();
    if (!edgePicking_) return;
    const BodyDisplay *body = edgePickBody_ >= 0 && edgePickBody_ < extrusions_.size()
        ? &extrusions_.at(edgePickBody_).display : nullptr;
    const BodyDisplay *hoverBody = hoverEdgeBody_ >= 0 && hoverEdgeBody_ < extrusions_.size()
        ? &extrusions_.at(hoverEdgeBody_).display : nullptr;
    ForgeCad::Gui::SceneRenderer::EdgePickStyle style;
    style.hiddenEdgesVisible = hiddenEdgesVisible_;
    style.hoveredSelected = hoverEdgeBody_ == edgePickBody_ && pickedEdges_.contains(hoverEdge_);
    style.hoverEdge = hoverEdge_;
    style.hoverColor = featureHighlightColor_;
    style.selectionColor = featureHighlightColor_;
    style.devicePixelRatio = float(devicePixelRatioF());
    sceneRenderer_.drawPickedEdges(overlayRenderer_, body, hoverBody, hoverFaceEdges_, pickedEdges_, style);
}

void CadViewport::drawSectionCaps(const QVector<int> &solids) {
    if (!section_.enabled || !section_.caps || solids.isEmpty()) return;
    const QVector<QVector3D> quad = sectionQuad(1.5f);
    QVector<const BodyDisplay *> displays;
    displays.reserve(solids.size());
    for (int index : solids) displays.append(&extrusions_.at(index).display);
    const QVector3D n = section_.normal;
    const QVector4D plane(-n.x(), -n.y(), -n.z(), QVector3D::dotProduct(n, section_.point));
    sceneRenderer_.drawSectionCaps(displayCache_, overlayRenderer_, displays, quad, plane);
}

void CadViewport::drawSectionPlane() {
    if (!section_.enabled || !section_.showPlane) return;
    sceneRenderer_.drawSectionPlane(overlayRenderer_, sectionQuad(), sectionHover_ != SectionHandle::None || sectionDrag_ != SectionHandle::None);
}

QVector<int> CadViewport::drawExtrusions() {
    glDisable(GL_CULL_FACE);
    overlayRenderer_.setStipple(false);
    enableSectionClip();
    QVector<int> sectionSolids;
    // I comandi di feature possono partire dallo schizzo: l'editing resta
    // attivo, ma SketchViewUnlock permette la vista 3D della lavorazione.
    const bool previewing = (!sketchMode_ || sketchViewUnlocked_) && !preview_.key.isEmpty();
    const bool latticePreview = !latticeTrialDisplay_.vertices.isEmpty()
        && latticeTrialSource_ >= 0 && latticeTrialSource_ < extrusions_.size();
    const auto replacesLatticeSource = [this, latticePreview](int index) {
        if (!latticePreview || index < 0 || index >= extrusions_.size()) return false;
        const quint64 logicalBody = extrusions_.at(latticeTrialSource_).modelBodyId;
        return index == latticeTrialSource_ || (logicalBody && extrusions_.at(index).modelBodyId == logicalBody);
    };
    const auto projection = sceneProjectionMatrix(), modelView = sceneModelViewMatrix();
    QVector<int> drawn, extractedCurves;
    for (int index = 0; index < extrusions_.size(); ++index) {
        const ExtrusionObject &extrusion = extrusions_.at(index);
        // Con un'anteprima il corpo modificato non si vede. Per raccordi e
        // smussi la base resta invece opaca sotto la sola patch locale,
        // anche quando e' un operando nascosto di una lavorazione esistente.
        if (!isBodyVisibleInScene(index) || (extrusion.display.vertices.isEmpty() && extrusion.display.edges.isEmpty())) continue;
        // La base resta interrogabile dal picker dei bordi, ma il risultato
        // completo ne sostituisce tutte le facce e gli spigoli di display.
        if (previewing && preview_.valid && preview_.sceneResult && preview_.replaced.contains(index)) continue;
        if (replacesLatticeSource(index)) continue;
        if (extrusion.feature == BodyFeature::ExtractedCurve) extractedCurves.append(index);
        else drawn.append(index);
    }
    // Un solo strato trasparente per pixel: prima trova la superficie piu
    // vicina fra tutti i corpi, poi applica l'opacita soltanto su quella.
    if(sketchMode_ && sketchBodyOpacity_<0.999 && displayMode_!=0) {
        glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);
        glEnable(GL_POLYGON_OFFSET_FILL);glPolygonOffset(1.0f,2.0f);
        for(int index:drawn)displayCache_.displayFaces(extrusions_.at(index).display);
        glDisable(GL_POLYGON_OFFSET_FILL);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    }
    for(int index:drawn) {
        const auto &extrusion=extrusions_.at(index);
        const SceneSelection self{SceneObjectKind::Extrusion, index, -1};
        const bool hovered = hover_ == self;
        const auto meshColor = meshColorForFeature(index);
        if (displayMode_ != 0 || index == shapeAnalysisBody_) {
            ForgeCad::Gui::SceneRenderer::BodyFaceStyle style;
            style.color = meshColor;
            style.hoverColor = kHoverColor;
            style.hovered = hovered;
            style.seeThrough = sketchMode_ && sketchBodyOpacity_ < 0.999 && displayMode_ != 0;
            style.opacity = float(sketchBodyOpacity_);
            style.analyzing = index == shapeAnalysisBody_;
            style.faceOnly = style.analyzing && shapeAnalysisFace_ >= 0;
            style.analysisMode = shapeAnalysisMode_;
            style.zebraFrequency = zebraFrequency_;
            style.zebraAngle = zebraAngle_;
            sceneRenderer_.drawBodyFaces(displayCache_, overlayRenderer_, extrusion.display, style,
                                         shapeAnalysisFaceDisplay_, shapeAnalysis_.triangles,
                                         [this, index] { drawFeatureHighlightFaces(index); });
            // Il prepass trasparente dello schizzo ripristina la profondità
            // prima di disegnare la faccia limite dell'estrusione.
            if (style.seeThrough && sketchViewUnlocked_ && !style.analyzing)
                drawFeatureHighlightFaces(index);
        }
        if (section_.enabled && extrusion.solid && displayMode_ != 0 && !extrusion.display.vertices.isEmpty()) sectionSolids.append(index);
        ForgeCad::Gui::SceneRenderer::BodyEdgeStyle edgeStyle;
        edgeStyle.curve = ForgeCad::isCurveBody(extrusion);
        edgeStyle.spatial = extrusion.feature == BodyFeature::SpatialSketch || extrusion.feature == BodyFeature::ExtractedCurve;
        edgeStyle.hovered = hovered;
        edgeStyle.hoverColor = kHoverColor;
        edgeStyle.meshColor = meshColor;
        edgeStyle.displayMode = displayMode_;
        edgeStyle.hiddenEdgesVisible = hiddenEdgesVisible_;
        edgeStyle.thread = extrusion.feature == BodyFeature::Thread;
        if (edgeStyle.thread) edgeStyle.threadGeometry = extrusion.forgeBody;
        edgeStyle.devicePixelRatio = float(devicePixelRatioF());
        const bool offset = !edgeStyle.curve && displayMode_ == 2 && !hiddenEdgesVisible_;
        if (offset) {
            auto shifted = projection;
            shifted(2, 3) -= std::abs(projection(2, 2)) *
                ForgeCad::Gui::meshEdgeBias(extrusion.display, pickTolerance(1.0), 1.5 / devicePixelRatioF());
            setRenderMatrices(shifted, modelView);
            glDepthMask(GL_FALSE);
        }
        sceneRenderer_.drawBodyEdges(displayCache_, overlayRenderer_, extrusion.display, edgeStyle);
        if (offset) {
            glDepthMask(GL_TRUE);
            setRenderMatrices(projection, modelView);
        }
        if (!ForgeCad::isCurveBody(extrusion) && index != shapeAnalysisBody_) drawFeatureHighlightEdges(index);
    }
    if (shapeAnalysisMode_ >= 0 && (!sketchMode_ || isBodyDrawn(shapeAnalysisBody_))) {
        const bool through = shapeAnalysisThrough_ && (shapeAnalysisMode_ == 4 || shapeAnalysisMode_ == 5);
        sceneRenderer_.drawAnalysisLines(overlayRenderer_, shapeAnalysis_.grid, shapeAnalysis_.lines, through);
        for (const auto &border : shapeAnalysis_.borders)
            overlayRenderer_.drawWideLineStrip(border.points, border.color, 4.0f);
    }
    const auto outline = [this, &replacesLatticeSource](const SceneSelection &target, const QColor &color, float width) {
        if (target.kind == SceneObjectKind::Extrusion && replacesLatticeSource(target.index)) return;
        if (target.kind != SceneObjectKind::Extrusion || target.index < 0
            || target.index >= extrusions_.size()) return;
        const ExtrusionObject &extrusion = extrusions_.at(target.index);
        if (!isBodyVisibleInScene(target.index) || (extrusion.display.vertices.isEmpty() && extrusion.display.edges.isEmpty())) return;
        if (extrusion.feature != BodyFeature::ExtractedCurve) drawExtrusionOutline(extrusion, color, width);
    };
    // La superficie in costruzione non e' un appoggio: durante la scelta
    // delle facce storiche lascia scoperte quelle realmente selezionabili.
    const bool pickingHistoricalFace = refPicking_ && refPickOwner_ >= 0 && (refPickRoles_ & ForgeCad::DatumRoleFace);
    if (!trimPartPickDisplays_.isEmpty()) drawTrimParts();
    else if (previewing && (preview_.valid || previewDragVisible_) && !pickingHistoricalFace) drawPreview();
    if (latticePreview) {
        ForgeCad::Gui::SceneRenderer::PreviewStyle style;
        style.displayMode = 1;
        style.retainedColor = meshColorForFeature(latticeTrialSource_);
        sceneRenderer_.drawFeaturePreview(displayCache_, overlayRenderer_,
                                          latticeTrialDisplay_, latticeTrialRetained_, style);
    }
    disableSectionClip();
    drawSectionCaps(sectionSolids);
    enableSectionClip();
    if (!edgePicking_ && !previewing && !trimPartPickFinished_) {
        if (hover_ != selection_ && !selectedObjects_.contains(hover_)) outline(hover_, kHoverColor, 6.0f);
        outline(selection_, kSelectionColor, 7.0f);
        for (const SceneSelection &object : selectedObjects_)
            if (object != selection_) outline(object, kSelectionColor, 7.0f);
    }
    disableSectionClip();
    drawSectionPlane();
    if (!latticeTrialOutline_.isEmpty()) {
        const QColor color = palette().color(QPalette::Highlight);
        const QVector4D rgba(float(color.redF()), float(color.greenF()), float(color.blueF()), 1.0f);
        const bool depth = glIsEnabled(GL_DEPTH_TEST);
        glDisable(GL_DEPTH_TEST);
        for (qsizetype i = 0; i + 1 < latticeTrialOutline_.size(); i += 2)
            overlayRenderer_.drawWideLineStrip({latticeTrialOutline_[i], latticeTrialOutline_[i + 1]},
                                                rgba, 2.0f * float(devicePixelRatioF()));
        if (depth) glEnable(GL_DEPTH_TEST);
    }
    return extractedCurves;
}

void CadViewport::drawExtractedCurves(const QVector<int> &bodies) {
    if (bodies.isEmpty()) return;
    enableSectionClip();
    if (sketchMode_) glDisable(GL_DEPTH_TEST);
    const bool showSelection = !edgePicking_ && !trimPartPickFinished_
        && ((sketchMode_ && !sketchViewUnlocked_) || preview_.key.isEmpty());
    for (int index : bodies) {
        const auto &body = extrusions_.at(index);
        const SceneSelection object{SceneObjectKind::Extrusion, index, -1};
        const bool selected = showSelection && (selection_ == object || selectedObjects_.contains(object));
        ForgeCad::Gui::SceneRenderer::BodyEdgeStyle style;
        style.curve = style.spatial = true;
        style.hovered = selected || hover_ == object;
        style.hoverColor = selected ? kSelectionColor : kHoverColor;
        style.devicePixelRatio = float(devicePixelRatioF());
        sceneRenderer_.drawBodyEdges(displayCache_, overlayRenderer_, body.display, style);
    }
    if (sketchMode_) glEnable(GL_DEPTH_TEST);
    disableSectionClip();
}

void CadViewport::setCurveTrimPreview(const QVector<ForgeCad::ForgeCurve> &kept, const QVector<ForgeCad::ForgeCurve> &discarded) {
    const auto tessellate = [&](const QVector<ForgeCad::ForgeCurve> &curves) {
        QVector<QVector<QVector3D>> lines;
        for (const auto &curve : curves) {
            BodyDisplay display;
            ForgeCad::curveDisplay(*curve, tessellationQuality_, display);
            lines += display.edges;
        }
        return lines;
    };
    keptCurveTrim_ = tessellate(kept);
    discardedCurveTrim_ = tessellate(discarded);
    update();
}

void CadViewport::drawCurveTrimPreview(QPainter &painter) {
    if (keptCurveTrim_.isEmpty() && discardedCurveTrim_.isEmpty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const auto draw = [&](const QVector<QVector<QVector3D>> &lines, const QColor &color) {
        painter.setPen(QPen(color, 4.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for (const auto &line : lines) {
            QPolygonF screen;
            screen.reserve(line.size());
            for (const auto &point : line) screen.append(projectWorldPoint(point));
            painter.drawPolyline(screen);
        }
    };
    draw(discardedCurveTrim_, kSketchTrimDiscardColor);
    draw(keptCurveTrim_, kSketchSegmentColor);
    painter.restore();
}

void CadViewport::setLoftCorrespondenceOverlay(std::function<void(QPainter &)> draw) {
    loftCorrespondenceOverlay_ = std::move(draw);
    update();
}

void CadViewport::setLoftGuideNormal(std::optional<QPair<QVector3D, QVector3D>> arrow) {
    loftGuideNormal_ = std::move(arrow);
    update();
}

void CadViewport::setSurfaceTangencies(ForgeCad::Kernel::SurfaceTangencies arrows) {
    surfaceTangencies_ = std::move(arrows);
    update();
}

void CadViewport::drawSurfaceTangencies(QPainter &painter) {
    if (!loftGuideNormal_ && surfaceTangencies_.empty()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor outline(16, 36, 52, 225);
    const QColor cyan(100, 235, 255), amber(255, 190, 64);
    QVector<QLineF> drawn;
    const auto view = camera_.modelViewMatrix();
    const auto draw = [&](QVector3D origin, QVector3D normal, int order, bool bilateral) {
        const QPointF base = projectWorldPoint(origin);
        if (!QRectF(rect()).adjusted(-46, -46, 46, 46).contains(base)) return;
        const QVector3D axis = view.mapVector(normal);
        const QPointF delta(axis.x(), -axis.y());
        const double length = pointLength(delta);
        if (!std::isfinite(length)) return;
        const QPointF dir = length > .08 ? delta / length : QPointF();
        const QPointF side(-dir.y(), dir.x());
        const QPointF tip = base + (bilateral ? 22 : 40) * dir;
        for (const auto &line : drawn)
            if (QLineF(line.p1(), base).length() < 16 && QLineF(line.p2(), tip).length() < 16) return;
        drawn.append(QLineF(base, tip));
        const QColor color = order == 2 ? amber : cyan;
        if (dir.isNull()) {
            painter.setPen(QPen(color, 2));
            for (int sign : {1, -1}) {
                if (sign < 0 && !bilateral) break;
                const auto center = base + QPointF(bilateral ? sign * 8.0 : 0.0, 0);
                painter.setBrush(outline);
                painter.drawEllipse(center, 7, 7);
                if (sign * axis.z() > 0) {
                    painter.setBrush(color);
                    painter.drawEllipse(center, 1.6, 1.6);
                } else {
                    painter.drawLine(center - QPointF(3, 3), center + QPointF(3, 3));
                    painter.drawLine(center + QPointF(-3, 3), center + QPointF(3, -3));
                }
            }
            return;
        }
        for (bool halo : {true, false}) {
            const QColor ink = halo ? outline : color;
            painter.setPen(QPen(ink, halo ? 4.5 : 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF start = bilateral ? base - 22 * dir : base;
            painter.drawLine(start, tip);
            painter.setBrush(ink);
            const auto head = [&](QPointF end, QPointF forward) {
                painter.drawPolygon(QPolygonF({end, end - 9 * forward + 4 * side, end - 9 * forward - 4 * side}));
            };
            head(tip, dir);
            if (bilateral) head(start, -dir);
            else painter.drawEllipse(base, 1.8, 1.8);
        }
    };
    const auto vector = [](const auto &v) { return QVector3D(float(v.x()), float(v.y()), float(v.z())); };
    for (const auto &arrow : surfaceTangencies_)
        draw(vector(arrow.point), vector(arrow.direction), arrow.continuity, arrow.bilateral);
    if (loftGuideNormal_ && surfaceTangencies_.empty()) draw(loftGuideNormal_->first, loftGuideNormal_->second, 1, false);
    painter.restore();
}

void CadViewport::drawTrimParts() {
    for (int i = 0; i < trimPartPickDisplays_.size(); ++i) {
        if (trimPartFocusBody_ >= 0 && trimPartPickBodies_.at(i) != trimPartFocusBody_) continue;
        sceneRenderer_.drawTrimRegion(displayCache_, trimPartPickDisplays_.at(i),
                                      trimPartKept_.testBit(i), i == trimPartHover_);
    }
}

void CadViewport::drawTrimPartLabel(QPainter &painter) const {
    const int part = trimPartHover_;
    if (part < 0 || part >= trimPartPickDisplays_.size()) return;
    painter.save();
    painter.setFont(uiFont(11, QFont::DemiBold));
    const QString text = QStringLiteral("%1 · Parte %2 · %3")
        .arg(extrusions_.at(trimPartPickBodies_.at(part)).name).arg(trimPartPickIndices_.at(part) + 1)
        .arg(trimPartKept_.testBit(part) ? QStringLiteral("Da conservare") : QStringLiteral("Da scartare"));
    const QFontMetrics metrics(painter.font());
    const int available = qMax(0, width() - 28);
    const QString caption = metrics.elidedText(text, Qt::ElideMiddle, available);
    const QSize size(metrics.horizontalAdvance(caption) + 16, metrics.height() + 10);
    const QPoint topLeft(qBound(4, lastMousePosition_.x() + 14, qMax(4, width() - size.width() - 4)),
        qBound(4, lastMousePosition_.y() + 18, qMax(4, height() - size.height() - 4)));
    const QRect badge(topLeft, size);
    painter.setBrush(palette().brush(QPalette::ToolTipBase));
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRoundedRect(badge, 5, 5);
    painter.setPen(palette().color(QPalette::ToolTipText));
    painter.drawText(badge, Qt::AlignCenter, caption);
    painter.restore();
}

ForgeCad::Gui::SceneRenderer::PreviewStyle CadViewport::previewRenderStyle() const {
    const BodyDisplay &retained = preview_.retainedDisplay;
    const bool transparentResult = preview_.definition.operation < 0 &&
        (preview_.definition.feature == BodyFeature::Loft || preview_.definition.feature == BodyFeature::Draft);
    const bool blend = preview_.definition.operation < 0 && preview_.definition.feature == BodyFeature::Blend;
    // Su un riempimento curvo due lembi possono sovrapporsi nella vista.
    // Applica l'alpha una sola volta, come sulle sweep.
    const bool nearestSurface = localMergePreview(preview_.definition)
        || (preview_.definition.operation < 0 && preview_.definition.feature == BodyFeature::FillSurface);
    ForgeCad::Gui::SceneRenderer::PreviewStyle style;
    style.displayMode = displayMode_;
    // Il riuso della mesh di scena non cambia lo stile della lavorazione.
    style.transparent = transparentResult || nearestSurface || (blend && !preview_.sceneResult);
    style.nearestSurface = nearestSurface;
    style.xray = blend && !preview_.sceneResult;
    if (previewInspection_.enabled() && preview_.valid && !previewDragVisible_) {
        style.inspection = true;
        style.zebra = previewInspection_.zebra;
        style.zebraAngle = previewInspection_.angle;
        style.zebraFrequency = previewInspection_.frequency;
        style.displayMode = 1;
        style.nearestSurface = style.transparent = false;
    }
    style.spatial = preview_.definition.feature == BodyFeature::SpatialSketch
                 || preview_.definition.feature == BodyFeature::ExtractedCurve;
    style.thread = preview_.definition.feature == BodyFeature::Thread;
    if (style.thread) style.threadGeometry = preview_.geometry;
    style.devicePixelRatio = float(devicePixelRatioF());
    if (!retained.vertices.isEmpty() || !retained.edges.isEmpty()) {
        int base = preview_.replaced.isEmpty() ? -1 : preview_.replaced.first();
        if (base < 0 && !preview_.definition.mergeBodies.isEmpty()) base = preview_.definition.mergeBodies.first();
        style.retainedColor = base >= 0 && base < extrusions_.size() ? meshColorForFeature(base) : QColor::fromRgbF(0.25, 0.65, 0.90);
    }
    return style;
}

void CadViewport::drawPreview() {
    const BodyDisplay &display = previewDragVisible_ ? previewDragDisplay_ : preview_.display;
    const auto style = previewRenderStyle();
    sceneRenderer_.drawFeaturePreview(displayCache_, overlayRenderer_, display, preview_.retainedDisplay, style);
    if (!previewDragVisible_)
        for (const auto &part : preview_.additionalDisplays)
            sceneRenderer_.drawFeaturePreview(displayCache_, overlayRenderer_, part, {}, style);
    if (style.inspection && !previewLines_.lines.isEmpty()) {
        const auto projection = sceneProjectionMatrix();
        const auto modelView = sceneModelViewMatrix();
        if (!previewInspection_.through) {
            auto shifted = projection;
            shifted(2,3) -= std::abs(projection(2,2)) *
                ForgeCad::Gui::meshEdgeBias(display,pickTolerance(1.),1.5/devicePixelRatioF());
            overlayRenderer_.setMatrices(shifted,modelView);
        }
        glDepthMask(GL_FALSE);
        sceneRenderer_.drawAnalysisLines(overlayRenderer_, previewLines_.grid, previewLines_.lines, previewInspection_.through);
        glDepthMask(GL_TRUE);
        if (!previewInspection_.through) overlayRenderer_.setMatrices(projection,modelView);
    }
}

void CadViewport::drawExportMeshPreview() {
    sceneRenderer_.drawExportMeshPreview(displayCache_, exportMeshPreview_, exportMeshPreviewQuadrangular_);
}



void CadViewport::initializeGlassShader() {
    glassCompositor_.initialize();
}







void CadViewport::drawGpuGlassPanels(const QSize &pixels, QOpenGLFramebufferObject *resolvedScene) {
    glassCompositor_.draw(pixels, size(), devicePixelRatioF(), defaultFramebufferObject(), overlayRenderer_, resolvedScene);
}

void CadViewport::drawAxes() {
    if (!axesVisible_) return;
    const float length = float(axisDisplayLength());
    const std::array<QColor, 3> colors{axisColor(0), axisColor(1), axisColor(2)};
    sceneRenderer_.drawAxes(overlayRenderer_, length, colors);
}

void CadViewport::drawGrid() {
    if (!gridVisible_) return;
    const float step = niceCeiling(qMax(0.25f * planeHalf(), 1e-4f));
    sceneRenderer_.drawGrid(overlayRenderer_, camera_.orientation_, step);
}

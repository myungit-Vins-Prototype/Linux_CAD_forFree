#include "cad_constraints.h"
#include "cad_datum.h"
#include "fk_precision.h"
#include "forgeCad2026_viewport_internal.h"
#include "forgeCad2026_dialogs_common.h"
#include "cad_geometry_refs.h"
#include "cad_ellipse.h"
#include "cad_sketch_reference_usage.h"
#include <QLineEdit>
#include <QMap>
#include <QStyleOptionSpinBox>

namespace {

class DimensionValueSpinBox final : public ForgeCad::ExpressionSpinBox {
public:
    explicit DimensionValueSpinBox(QWidget *parent) : ExpressionSpinBox(parent) {
        connect(lineEdit(), &QLineEdit::textChanged, this, [this] { updateGeometry(); });
    }

    QSize sizeHint() const override {
        const QSize base = ExpressionSpinBox::sizeHint();
        QStyleOptionSpinBox option;
        initStyleOption(&option);
        const int textWidth = lineEdit()->fontMetrics().horizontalAdvance(lineEdit()->displayText());
        const int margins = lineEdit()->textMargins().left() + lineEdit()->textMargins().right();
        const QSize textSize(textWidth + margins + lineEdit()->fontMetrics().horizontalAdvance(QLatin1Char(' ')), 0);
        const QSize styled = style()->sizeFromContents(QStyle::CT_SpinBox, &option, textSize, this);
        return QSize(qMax(base.width(), styled.width()), base.height());
    }
};

ForgeCad::BuildDiagnostic sketchDiagnostic(const SketchObject &sketch, const QVector<ConstraintRef> &refs, const QString &context,
                                           const QVector<ForgeCad::PointTarget> &targets = {}) {
    ForgeCad::BuildDiagnostic diagnostic;
    diagnostic.context = context;
    std::optional<ForgeCad::Kernel::Frame3> frame;
    try {
        frame = ForgeCad::sketchAxes(sketch);
    } catch (const std::logic_error &) {
        return diagnostic;
    }
    const auto append = [&](const QVector<QPointF> &points) {
        if (points.isEmpty()) return;
        QVector<QVector3D> path;
        path.reserve(points.size());
        for (const QPointF &point : points) {
            const auto world = frame->toGlobal(ForgeCad::Kernel::Vec3(point.x(), point.y(), 0.0));
            path.append(QVector3D(float(world.x()), float(world.y()), float(world.z())));
        }
        diagnostic.paths.append(std::move(path));
    };
    for (const auto &target : targets)
        if (std::isfinite(target.position.x()) && std::isfinite(target.position.y()))
            append({target.position});
    for (const ConstraintRef &ref : refs) {
        if (ref.kind == 2 && ref.element == 0) {
            append({QPointF()});
        } else if (ref.kind == 0 && ref.element >= 0 && ref.element < sketch.segments.size()) {
            const auto &segment = sketch.segments.at(ref.element);
            if (ref.point == 0) append({segment.first});
            else if (ref.point == 1) append({segment.second});
            else if (ref.point < 0) append({segment.first, segment.second});
        } else if (ref.kind == 1 && ref.element >= 0 && ref.element < sketch.curves.size()) {
            const auto &curve = sketch.curves.at(ref.element);
            if (isHandlePoint(ref.point)) {
                const int handle = ref.point - kHandlePoint;
                if (handle / 2 < curve.tangentHandles.size()) {
                    const auto &pair = curve.tangentHandles.at(handle / 2);
                    append({handle % 2 == 0 ? pair.first : pair.second});
                }
            } else if (ref.point >= 0 && ref.point < curve.controlPoints.size()) {
                append({curve.controlPoints.at(ref.point)});
            } else if (ref.point < 0) {
                append(curve.samples);
                if (curve.samples.isEmpty() && curve.tool == DrawingTool::Converted && curve.degree == 0)
                    for (const QPointF &endpoint : curve.controlPoints) append({endpoint});
            }
        }
    }
    return diagnostic;
}

} // namespace

void CadViewport::setSplineShapeOptions(const ForgeCad::SplineShapeOptions &options) { splineShapeOptions_ = options; update(); }

void CadViewport::setDrawingTool(DrawingTool tool) {
    if (tool == DrawingTool::Line) tool = DrawingTool::Polyline; // alias dei vecchi comandi personalizzati
    const bool changed = drawingTool_ != tool;
    if (sketchMode_ && changed && preview_.key.isEmpty()) clearBuildDiagnostic();
    if (changed && tool == DrawingTool::Select) {
        sketchSelections_.clear(); selectedPoints_.clear();
    }
    pruneActiveSketchReferences(true);
    drawingTool_ = tool;
    if (tool == DrawingTool::Select) lastSnapKind_ = SnapKind::None;
    if (changed && toolChangedCallback_) toolChangedCallback_(tool);
    hasPendingPoint_ = false;
    curveControlPoints_.clear();
    tangentStarts_.clear();
    blendFirst_ = -1;
    trimPreview_.clear();
    convertHover_ = {};
    if (sketchMode_) hover_ = {};
    sketchReferenceHoverLabels_.clear(); sketchReferenceHoverSource_ = {};
    if(tool==DrawingTool::Slot)showStatus(QStringLiteral("Asola: primo centro, secondo centro, poi larghezza"));
    if(tool==DrawingTool::ThreePointCircle)showStatus(QStringLiteral("Cerchio per tre punti: scegli tre punti distinti sulla circonferenza"));
    if(tool==DrawingTool::EllipseExtremes)showStatus(QStringLiteral("Ellisse per estremi: scegli il primo estremo del primo asse"));
    if(tool==DrawingTool::Point)showStatus(QStringLiteral("Punto: clic per inserire un punto; Esc per terminare"));
    dimensionPreviewValid_ = false;
    dimensionHover_ = {};
    if (!panKeyHeld_) unsetCursor();
    update();
}

void CadViewport::setSketchBlendSize(bool chamfer, double size) { (chamfer ? sketchChamferDistance_ : sketchFilletRadius_) = size; update(); }

double CadViewport::sketchBlendSize(bool chamfer) const { return chamfer ? sketchChamferDistance_ : sketchFilletRadius_; }

QString CadViewport::editSegmentDimension(int index ) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (!sketchMode_ || activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return QStringLiteral("Entra in modalita' schizzo.");
    if (index < 0)
        for (const SketchElementSelection &element : sketchSelections_)
            if (element.kind == 0) {
                index = element.index;
                break;
            }
    // Senza segmenti scelti: la quota di un cerchio, arco o poligono selezionato.
    if (index < 0)
        for (const SketchElementSelection &element : sketchSelections_)
            if (element.kind == 1) return editCurveDimension(element.index);
    const SketchObject &active = sketches_.at(activeSketch_);
    if (index < 0 || index >= active.segments.size()) return QStringLiteral("Seleziona prima un segmento dello schizzo.");
    const SketchSegment segment = active.segments.at(index);
    const QPointF delta = segment.second - segment.first;
    FunctionDialogPanel dialog(this);
    dialog.setWindowTitle(QStringLiteral("Quota del segmento"));
    dialog.setSizeIdentity(QStringLiteral("sketchSegmentDimension"));
    auto *form = dialog.createScrollableForm();
    auto *lengthBox = new ForgeCad::ExpressionSpinBox(&dialog);
    lengthBox->setDecimals(6);
    lengthBox->setRange(1e-6, 100000.0);
    lengthBox->setValue(pointLength(delta));
    auto *angleBox = new ForgeCad::ExpressionSpinBox(&dialog);
    angleBox->setDecimals(6);
    angleBox->setRange(-360.0, 360.0);
    const double oldAngle = std::atan2(delta.y(), delta.x()) * 180.0 / M_PI;
    angleBox->setValue(oldAngle);
    const double initialAngle = angleBox->value();
    angleBox->setSuffix(QStringLiteral(" \u00B0"));
    form->addRow(QStringLiteral("Lunghezza:"), lengthBox);
    form->addRow(QStringLiteral("Angolo rispetto all'asse X:"), angleBox);
    form->addRow(wrappedNote(QStringLiteral("La prima quota di lunghezza ridimensiona in proporzione lo schizzo libero."), &dialog));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) return {};
    const double angle = angleBox->value() * M_PI / 180.0, length = lengthBox->value();
    const DocumentState snapshot = documentState();
    SketchObject &sketch = sketches_[activeSketch_];
    const SketchObject before = sketch;
    const ConstraintRef self{0, index, -1};
    SketchConstraint dimension = ForgeCad::makeConstraint(sketch, ConstraintType::Distance, {self});
    dimension.value = length;
    const bool scaled = ForgeCad::scaleSketchForFirstDimension(sketch, dimension, segment.first);
    const SketchSegment current = sketch.segments.at(index);
    QPointF second = current.second;
    if (!scaled || angleBox->value() != initialAngle) {
        second = current.first + QPointF(std::cos(angle), std::sin(angle)) * length;
        moveSketchPoint(sketch, index, current.second, second - current.second, current.first);
    }
    bool found = false;
    for (SketchConstraint &c : sketch.geometricConstraints)
        if (c.type == ConstraintType::Distance && c.first == self && c.second.kind < 0) {
            c.value = length;
            found = true;
        }
    if (!found) sketch.geometricConstraints.append(dimension);
    // Le quote d'angolo del segmento seguono la direzione scelta.
    for (SketchConstraint &c : sketch.geometricConstraints)
        if (c.type == ConstraintType::Angle && (c.first == self || c.second == self)) c.value = ForgeCad::currentMeasure(sketch, c);
    QVector<ForgeCad::PointTarget> targets = targetsAt(sketch, current.first);
    targets += targetsAt(sketch, second);
    QString failure;
    if (!solveActive(targets, before, &failure)) return failure;
    if (scaled) keepScaledSketchVisible(sketch);
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    history_.record(snapshot);
    sketchEdited();
    return {};
}

QString CadViewport::beginDimensionTool(SketchDimensionMode mode) {
    if (!activeSketchObject()) return QStringLiteral("Entra in modalita' schizzo.");
    selectedConstraints_.clear();
    dimensionOrientation_ = 0;
    dimensionMode_ = mode;
    setDrawingTool(DrawingTool::Dimension);
    refreshDimensionPreview(screenToSketchPoint(mapFromGlobal(QCursor::pos())));
    showDimensionGuidance();
    return {};
}

void CadViewport::setDimensionOrientation(int orientation) {
    dimensionOrientation_ = qBound(0, orientation, 3);
    refreshDimensionPreview(screenToSketchPoint(mapFromGlobal(QCursor::pos())));
    showDimensionGuidance();
    update();
}

void CadViewport::cycleDimensionMode() {
    switch (dimensionMode_) {
    case SketchDimensionMode::Standard: dimensionMode_ = SketchDimensionMode::Maximum; break;
    case SketchDimensionMode::Maximum: dimensionMode_ = SketchDimensionMode::Minimum; break;
    case SketchDimensionMode::Minimum: dimensionMode_ = SketchDimensionMode::Standard; break;
    }
    refreshDimensionPreview(screenToSketchPoint(mapFromGlobal(QCursor::pos())));
    showDimensionGuidance();
    update();
}

void CadViewport::showDimensionGuidance() {
    QString mode, next, instruction;
    switch (dimensionMode_) {
    case SketchDimensionMode::Standard:
        mode = QStringLiteral("Quota al centro");
        next = QStringLiteral("Massimo");
        instruction = QStringLiteral("scegli i riferimenti");
        break;
    case SketchDimensionMode::Maximum:
        mode = QStringLiteral("Quota massima");
        next = QStringLiteral("Minimo");
        break;
    case SketchDimensionMode::Minimum:
        mode = QStringLiteral("Quota minima");
        next = QStringLiteral("Centro");
        break;
    }
    if (dimensionPreviewValid_) instruction = QStringLiteral("clic nel vuoto per posizionare");
    else if (instruction.isEmpty()) instruction = QStringLiteral("scegli il bordo di un cerchio o arco e un punto o una retta");
    static const char *orientations[] = {"automatico", "obliquo", "orizzontale", "verticale"};
    showStatus(QStringLiteral("%1: %2 (H/V/O/A: %3, M: %4)")
               .arg(mode, instruction, QLatin1String(orientations[dimensionOrientation_]), next));
}

bool CadViewport::dimensionRefAt(const QPointF &point, ConstraintRef &ref, bool *handleDirection) const {
    if (handleDirection) *handleDirection = false;
    const SketchObject *sketch = activeSketchObject();
    if (!sketch) return false;
    double best = pickTolerance();
    bool found = false;
    ConstraintRef handleBody;
    double handleGap = best;
    const auto consider = [&](const QPointF &candidate, const ConstraintRef &candidateRef) {
        const double d = pointDistance(point, candidate);
        if (d < best) {
            best = d;
            ref = candidateRef;
            found = true;
        }
    };
    const auto considerPoints = [&](bool hidden) {
        for (int s = 0; s < sketch->segments.size(); ++s) {
            if (isHiddenSketchReference(*sketch, 0, s) != hidden) continue;
            consider(sketch->segments.at(s).first, {0, s, 0});
            consider(sketch->segments.at(s).second, {0, s, 1});
        }
        for (int c = 0; c < sketch->curves.size(); ++c) {
            if (isHiddenSketchReference(*sketch, 1, c) != hidden) continue;
            const CurveObject &curve = sketch->curves.at(c);
            for (int k = 0; k < curve.controlPoints.size(); ++k) {
                // Il punto del raggio di un cerchio non e' un punto notevole.
                if (curve.tool == DrawingTool::Circle && k == 1) continue;
                if (curve.tool == DrawingTool::Polygon && k > 0) continue;
                consider(curve.controlPoints.at(k), {1, c, k});
            }
            if (hidden || curve.tool != DrawingTool::Spline
                || curve.tangentHandles.size() != curve.controlPoints.size()) continue;
            for (int k = 0; k < curve.tangentHandles.size(); ++k) {
                const auto &handles = curve.tangentHandles.at(k);
                for (int side : {0, 1}) {
                    if (!visibleSplineHandle(curve, k, side)) continue;
                    const QPointF tip = side == 0 ? handles.first : handles.second;
                    const ConstraintRef handle{1, c, handlePoint(k, side)};
                    consider(tip, handle);
                    if (dimensionMode_ == SketchDimensionMode::Standard) {
                        const double gap = distanceToSegment(point, curve.controlPoints.at(k), tip);
                        if (gap < handleGap) {
                            handleGap = gap;
                            handleBody = handle;
                        }
                    }
                }
            }
        }
    };
    considerPoints(false);
    consider(QPointF(0.0, 0.0), {2, 0, -1});
    if (found) return true;
    const SketchElementSelection hit = findSketchElement(point);
    const bool visible = hit.kind >= 0 && !isHiddenSketchReference(*sketch, hit.kind, hit.index);
    if (handleBody.kind >= 0) {
        // Una maniglia è spesso tangente alla spline anche nella zona di pick.
        // Il tratto disegnato prevale sulla spline, mentre una retta più vicina
        // rimane selezionabile come riferimento.
        double segmentGap = std::numeric_limits<double>::infinity();
        if (visible && hit.kind == 0) {
            const auto &segment = sketch->segments.at(hit.index);
            segmentGap = distanceToSegment(point, segment.first, segment.second);
        }
        if (handleGap < segmentGap) {
            ref = handleBody;
            if (handleDirection) *handleDirection = true;
            return true;
        }
    }
    if (visible) {
        ref = {hit.kind, hit.index, -1};
        return true;
    }
    // Gli estremi delle cache non prevalgono sul tratto visibile; restano
    // utilizzabili quando si sceglie un riferimento esterno per la quota.
    considerPoints(true);
    if (found) return true;
    if (hit.kind < 0) return false;
    ref = {hit.kind, hit.index, -1};
    return true;
}

bool CadViewport::dimensionHandleDirectionSelected(const ConstraintRef &ref) const {
    return std::any_of(selectedPoints_.cbegin(), selectedPoints_.cend(), [&](const SelectedPoint &point) {
        return point.handleDirection && point.kind == ref.kind && point.element == ref.element && point.point == ref.point;
    });
}

bool CadViewport::buildDimension(const QVector<ConstraintRef> &input, const QPointF &cursor, SketchConstraint &result) {
    const SketchObject *sketch = activeSketchObject();
    if (!sketch || input.isEmpty() || input.size() > 2) return false;
    const auto isCircle = [&](const ConstraintRef &r) {
        if (r.kind != 1 || r.point >= 0 || r.element < 0 || r.element >= sketch->curves.size()) return false;
        const DrawingTool tool = sketch->curves.at(r.element).tool;
        return tool == DrawingTool::Circle || tool == DrawingTool::Arc || tool == DrawingTool::Polygon || tool == DrawingTool::Ellipse;
    };
    const auto isLine = [](const ConstraintRef &r) { return (r.kind == 0 && r.point < 0) || (r.kind == 2 && (r.element == 1 || r.element == 2)); };
    const auto isPoint = [](const ConstraintRef &r) { return r.point >= 0 || (r.kind == 2 && r.element == 0); };
    QVector<ConstraintRef> refs = input;
    if (dimensionMode_ != SketchDimensionMode::Standard) {
        if (refs.size() != 2) return false;
        const auto circular = [&](const ConstraintRef &ref) {
            if (!isCircle(ref)) return false;
            const auto tool = sketch->curves.at(ref.element).tool;
            return tool == DrawingTool::Circle || tool == DrawingTool::Arc;
        };
        if (!circular(refs.at(0)) && !circular(refs.at(1))) return false;
        if (circular(refs.at(0)) && isCircle(refs.at(1))) refs[1].point = 0;
        else if (isCircle(refs.at(0)) && circular(refs.at(1))) refs[0].point = 0;
        using T = ConstraintType;
        const bool minimum = dimensionMode_ == SketchDimensionMode::Minimum;
        const T horizontal = minimum ? T::MinimumHorizontalDistance : T::MaximumHorizontalDistance;
        const T vertical = minimum ? T::MinimumVerticalDistance : T::MaximumVerticalDistance;
        const T aligned = minimum ? T::MinimumDistance : T::MaximumDistance;
        const T type = dimensionOrientation_ == 2 ? horizontal : dimensionOrientation_ == 3 ? vertical : aligned;
        auto constraint = ForgeCad::makeConstraint(*sketch, type, refs);
        QPointF p, q;
        if (!std::isfinite(constraint.value) || constraint.value < 0 || (!minimum && constraint.value == 0)
            || !ForgeCad::dimensionPoints(*sketch, constraint, p, q)) return false;
        constraint.placement = cursor;
        constraint.placed = true;
        result = constraint;
        return true;
    }
    // Con un'altra entita' un cerchio o un arco vale per il suo centro.
    if (refs.size() == 2)
        for (ConstraintRef &r : refs)
            if (isCircle(r)) r.point = 0;
    const auto make = [&](ConstraintType type) {
        if (!ForgeCad::applicableConstraints(*sketch, refs).contains(type)) return false;
        result = ForgeCad::makeConstraint(*sketch, type, refs);
        result.placement = cursor;
        result.placed = true;
        return true;
    };
    const auto makeAngle = [&] {
        if (!make(ConstraintType::Angle)) return false;
        QPointF vertex, first, second;
        if (!ForgeCad::angleDirections(*sketch, result, vertex, first, second)) return false;
        ForgeCad::chooseAngleSector(*sketch, result, cursor);
        return true;
    };
    // Quota lineare tra due punti (o gli estremi di un segmento): l'orientamento.
    const auto linear = [&](const QPointF &p, const QPointF &q) {
        int orientation = dimensionOrientation_;
        if (orientation == 0) {
            const double x0 = std::min(p.x(), q.x()), x1 = std::max(p.x(), q.x());
            const double y0 = std::min(p.y(), q.y()), y1 = std::max(p.y(), q.y());
            const bool insideX = cursor.x() >= x0 && cursor.x() <= x1, insideY = cursor.y() >= y0 && cursor.y() <= y1;
            orientation = insideX && !insideY ? 2 : insideY && !insideX ? 3 : 1;
        }
        const double tiny = 1e-9 * std::max(1.0, pointDistance(p, q));
        if (orientation == 2 && std::fabs(q.x() - p.x()) <= tiny) orientation = 1;
        if (orientation == 3 && std::fabs(q.y() - p.y()) <= tiny) orientation = 1;
        return make(orientation == 2 ? ConstraintType::HorizontalDistance : orientation == 3 ? ConstraintType::VerticalDistance : ConstraintType::Distance);
    };
    if (refs.size() == 1) {
        const ConstraintRef &r = refs.first();
        if (r.kind == 0 && r.point < 0) {
            const SketchSegment &segment = sketch->segments.at(r.element);
            return linear(segment.first, segment.second);
        }
        if (isCircle(r)) {
            const bool arc = sketch->curves.at(r.element).tool == DrawingTool::Arc;
            return make(arc ? ConstraintType::Radius : ConstraintType::Diameter) || make(ConstraintType::Radius);
        }
        return false;
    }
    const ConstraintRef &a = refs.at(0), &b = refs.at(1);
    const auto isHandle = [](const ConstraintRef &ref) { return ref.kind == 1 && isHandlePoint(ref.point); };
    const bool firstDirection = dimensionHandleDirectionSelected(a);
    const bool secondDirection = dimensionHandleDirectionSelected(b);
    if ((firstDirection && (isLine(b) || secondDirection)) || (isLine(a) && secondDirection))
        return makeAngle();
    if (isPoint(a) && isPoint(b)) {
        QPointF p, q;
        if (!ForgeCad::refPoint(*sketch, a, p) || !ForgeCad::refPoint(*sketch, b, q)) return false;
        return linear(p, q);
    }
    if ((isPoint(a) && isLine(b)) || (isLine(a) && isPoint(b))) {
        if (isHandle(a) || isHandle(b)) return make(ConstraintType::Distance);
        const ConstraintRef &line = isLine(a) ? a : b;
        if (ForgeCad::isAxisReference(*sketch, line) && make(ConstraintType::AxisRadius)) {
            placeAxisDimension(result, cursor);
            return true;
        }
        return make(ConstraintType::Distance);
    }
    if (isLine(a) && isLine(b)) {
        const auto direction = [&](const ConstraintRef &r) {
            if (r.kind == 2) return r.element == 1 ? QPointF(1.0, 0.0) : QPointF(0.0, 1.0);
            const SketchSegment &s = sketch->segments.at(r.element);
            return s.second - s.first;
        };
        const QPointF d = direction(a), e = direction(b);
        const double sine = std::fabs(d.x() * e.y() - d.y() * e.x()) / std::max(pointLength(d) * pointLength(e), 1e-300);
        if (sine < 1e-9) return make(ConstraintType::Distance);
        return makeAngle();
    }
    return make(ConstraintType::Distance);
}

void CadViewport::refreshDimensionPreview(const QPointF &cursor) {
    dimensionPreviewValid_ = drawingTool_ == DrawingTool::Dimension && buildDimension(constraintSelection(), cursor, dimensionPreview_);
}

void CadViewport::dimensionToolClick(const QPointF &point, ConstraintRef explicitReference) {
    ConstraintRef ref = explicitReference;
    bool handleDirection = false;
    if (ref.kind >= 0 || dimensionRefAt(point, ref, &handleDirection)) {
        QVector<ConstraintRef> refs = constraintSelection();
        if (refs.contains(ref)) {
            if (dimensionHandleDirectionSelected(ref) == handleDirection) refs.removeAll(ref);
        } else if (refs.size() >= 2) refs = {ref};
        else refs.append(ref);
        QVector<SelectedPoint> points;
        sketchSelections_.clear();
        for (const ConstraintRef &r : refs) {
            if (r.point >= 0 || r.kind == 2)
                points.append({r.kind, r.element, r.point, r == ref ? handleDirection : dimensionHandleDirectionSelected(r)});
            else sketchSelections_.append({r.kind, r.element});
        }
        selectedPoints_ = std::move(points);
        refreshDimensionPreview(point);
        if (!dimensionPreviewValid_ && dimensionMode_ == SketchDimensionMode::Standard && refs.size() == 1
                 && refs.first().kind == 1 && isHandlePoint(refs.first().point))
            showStatus(dimensionHandleDirectionSelected(refs.first())
                ? QStringLiteral("Tratto della maniglia. Scegli un asse o segmento per l’angolo.")
                : QStringLiteral("Punta della maniglia. Scegli un punto, un segmento o un asse per la distanza."));
        else showDimensionGuidance();
        selectionChanged();
        update();
        return;
    }
    refreshDimensionPreview(point);
    if (!dimensionPreviewValid_) {
        showDimensionGuidance();
        return;
    }
    SketchConstraint constraint = dimensionPreview_;
    dimensionPreviewValid_ = false;
    const QString error = placeDimension(constraint);
    if (!error.isEmpty()) showStatus(error);
    selectedPoints_.clear();
    sketchSelections_.clear();
    selectionChanged();
    update();
}

double CadViewport::signedAngleInput(double input, double current) {
    return current < 0.0 ? -input : input;
}

static QString linkedArcDimension(const SketchObject &sketch, const SketchConstraint &constraint) {
    const auto radial = [](const SketchConstraint &c) {
        return (c.type == ConstraintType::Radius || c.type == ConstraintType::Diameter)
            && c.first.kind == 1 && c.first.point < 0;
    };
    if (!radial(constraint)) return {};
    for (const auto &group : sketch.supportGroups) {
        if (group.kind != 1 || !group.members.contains(constraint.first.element)) continue;
        for (const auto &c : sketch.geometricConstraints)
            if (radial(c) && group.members.contains(c.first.element))
                return QStringLiteral("Questi archi hanno già una quota comune. Modifica la quota di %1.")
                    .arg(ForgeCad::describeRef(sketch, c.first));
    }
    return {};
}

QString CadViewport::placeDimension(SketchConstraint constraint) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const SketchObject *active = activeSketchObject();
    if (!active) return QStringLiteral("Entra in modalita' schizzo.");
    if (auto error = linkedArcDimension(*active, constraint); !error.isEmpty()) return error;
    for (const SketchConstraint &other : active->geometricConstraints)
        if (other.type == constraint.type
            && ((other.first == constraint.first && other.second == constraint.second) || (other.first == constraint.second && other.second == constraint.first)))
            return QStringLiteral("La quota c'e' gia'.");
    using T = ConstraintType;
    const QVector<ConstraintRef> refs = constraint.second.kind >= 0 ? QVector<ConstraintRef>{constraint.first, constraint.second}
                                                                    : QVector<ConstraintRef>{constraint.first};
    const QVector<T> applicable = ForgeCad::applicableConstraints(*active, refs);
    QVector<T> variants;
    QStringList labels;
    const bool linear = constraint.type == T::Distance || constraint.type == T::HorizontalDistance || constraint.type == T::VerticalDistance;
    if (circularExtremumDimension(constraint.type)) {
        const QList<T> types = minimumCircularDimension(constraint.type)
            ? QList<T>{T::MinimumDistance, T::MinimumHorizontalDistance, T::MinimumVerticalDistance}
            : QList<T>{T::MaximumDistance, T::MaximumHorizontalDistance, T::MaximumVerticalDistance};
        const QStringList names{QStringLiteral("Obliqua (allineata ai punti)"), QStringLiteral("Orizzontale (lungo X)"), QStringLiteral("Verticale (lungo Y)")};
        for (int i = 0; i < types.size(); ++i) {
            auto probe = constraint;
            probe.type = types.at(i);
            QPointF p, q;
            if (!ForgeCad::dimensionPoints(*active, probe, p, q)) continue;
            variants.append(probe.type);
            labels.append(names.at(i));
        }
    } else if (linear && applicable.contains(T::HorizontalDistance)) {
        variants = {T::Distance, T::HorizontalDistance, T::VerticalDistance};
        labels = {QStringLiteral("Obliqua (allineata ai punti)"), QStringLiteral("Orizzontale (lungo X)"), QStringLiteral("Verticale (lungo Y)")};
    } else if (constraint.type == T::Radius || constraint.type == T::Diameter) {
        variants = {T::Radius, T::Diameter};
        labels = {QStringLiteral("Raggio"), QStringLiteral("Diametro")};
    } else if (constraint.type == T::AxisRadius || constraint.type == T::AxisDiameter) {
        variants = {T::AxisRadius, T::AxisDiameter};
        labels = {QStringLiteral("Raggio dall'asse"), QStringLiteral("Diametro dall'asse")};
    }
    FunctionDialogPanel dialog(this);
    dialog.setWindowTitle(QStringLiteral("Quota"));
    auto *form = dialog.createCompactForm();
    form->addRow(wrappedNote(ForgeCad::describeConstraint(*active, constraint), &dialog));
    auto *kindBox = new QComboBox(&dialog);
    kindBox->addItems(labels);
    kindBox->setCurrentIndex(qMax(0, int(variants.indexOf(constraint.type))));
    if (!variants.isEmpty()) form->addRow(QStringLiteral("Tipo:"), kindBox);
    else kindBox->hide();
    auto *valueBox = new DimensionValueSpinBox(&dialog);
    valueBox->setDecimals(6);
    valueBox->setRange(constraint.type == T::Angle ? -360.0 : minimumCircularDimension(constraint.type) ? 0.0 : 1e-9, 1e6);
    if (constraint.type == T::Angle) valueBox->setSuffix(QStringLiteral(" °"));
    // Angolo: il valore come appare nella quota (senza segno); il verso resta quello attuale.
    valueBox->setValue(constraint.type == T::Angle ? std::fabs(constraint.value) : constraint.value);
    form->addRow(QStringLiteral("Valore:"), valueBox);
    connect(kindBox, &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        const auto *current = activeSketchObject();
        if (!current || index < 0 || index >= variants.size()) return;
        constraint.type = variants.at(index);
        valueBox->setValue(ForgeCad::currentMeasure(*current, constraint));
        valueBox->selectAll();
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    valueBox->setFocus();
    valueBox->selectAll();
    QString result;
    const bool applied = runUntilApplied(dialog, form, buttons, [&] {
        valueBox->interpretText();
        SketchConstraint placed = constraint;
        placed.value = constraint.type == T::Angle ? signedAngleInput(valueBox->value(), constraint.value) : valueBox->value();
        const QString failure = solveNewSketchConstraint(placed);
        if (!failure.isEmpty()) return failure;
        const int index = int(sketches_.at(activeSketch_).geometricConstraints.size()) - 1;
        selectedConstraints_ = {index};
        if (!placed.placed && (placed.type == T::AxisRadius || placed.type == T::AxisDiameter))
            dimensionPlacing_ = index;
        sketchEdited();
        selectionChanged();
        return QString();
    });
    if (!applied) clearBuildDiagnostic();
    return result;
}

QString CadViewport::toggleConstruction() {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (!sketchMode_ || activeSketch_ < 0 || activeSketch_ >= sketches_.size())
        return QStringLiteral("Entra in modalita' schizzo e seleziona le entita' (clic o Ctrl+clic).");
    if (sketchSelections_.isEmpty()) return QStringLiteral("Seleziona prima le entita' dello schizzo (clic o Ctrl+clic).");
    const SketchObject before = sketches_.at(activeSketch_);
    QVector<SketchElementSelection> targets;
    for (const auto &element : sketchSelections_) {
        if (const auto *d = before.divisionFor(element.kind, element.index)) {
            for (int index : d->parts) targets.append({d->kind, index});
        } else targets.append(element);
    }
    bool allConstruction = true;
    for (const SketchElementSelection &element : targets) {
        if (element.kind == 0 && element.index < before.segments.size()) allConstruction &= before.isConstructionSegment(element.index);
        if (element.kind == 1 && element.index < before.curves.size()) allConstruction &= before.curves.at(element.index).construction;
    }
    recordUndo();
    SketchObject &sketch = sketches_[activeSketch_];
    for (const SketchElementSelection &element : targets) {
        if (element.kind == 0 && element.index >= 0 && element.index < sketch.segments.size()) {
            sketch.constructionSegments.removeAll(element.index);
            if (!allConstruction) sketch.constructionSegments.append(element.index);
            else sketch.symmetryAxes.removeAll(element.index);  // un asse di simmetria e' sempre di costruzione
        } else if (element.kind == 1 && element.index >= 0 && element.index < sketch.curves.size()) {
            sketch.curves[element.index].construction = !allConstruction;
        }
    }
    std::sort(sketch.constructionSegments.begin(), sketch.constructionSegments.end());
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    sketchEdited();
    return {};
}

QString CadViewport::toggleSymmetryAxis() {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (!activeSketchObject()) return QStringLiteral("Entra in modalita' schizzo e seleziona i segmenti.");
    QVector<int> segments;
    for (const SketchElementSelection &element : sketchSelections_)
        if (element.kind == 0 && element.index >= 0 && element.index < sketches_.at(activeSketch_).segments.size()) segments.append(element.index);
    if (segments.isEmpty()) return QStringLiteral("Seleziona prima uno o piu' segmenti dello schizzo.");
    const SketchObject before = sketches_.at(activeSketch_);
    bool all = true;
    for (int index : segments) all = all && before.symmetryAxes.contains(index);
    recordUndo();
    SketchObject &sketch = sketches_[activeSketch_];
    for (int index : segments) {
        sketch.symmetryAxes.removeAll(index);
        if (all) continue;
        sketch.symmetryAxes.append(index);
        if (!sketch.isConstructionSegment(index)) sketch.constructionSegments.append(index);
    }
    std::sort(sketch.constructionSegments.begin(), sketch.constructionSegments.end());
    if (sketch.constructionSegments != before.constructionSegments)
        remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    sketchEdited();
    return {};
}

void CadViewport::markSymmetryAxis(SketchObject &sketch, const SketchConstraint &c) {
    const ConstraintRef axis = c.type == ConstraintType::Symmetric ? c.third
                             : c.type == ConstraintType::AxisRadius || c.type == ConstraintType::AxisDiameter ? c.second : ConstraintRef();
    if (axis.kind == 0 && axis.point < 0 && sketch.isConstructionSegment(axis.element) && !sketch.symmetryAxes.contains(axis.element))
        sketch.symmetryAxes.append(axis.element);
}

void CadViewport::placeAxisDimension(SketchConstraint &c, const QPointF &pointer) {
    if (c.type != ConstraintType::AxisRadius && c.type != ConstraintType::AxisDiameter) return;
    const SketchObject &sketch = sketches_.at(activeSketch_);
    QPointF p, q, a0, a1;
    if (!ForgeCad::dimensionPoints(sketch, c, p, q)) return;
    if (c.second.kind == 2) {
        a0 = QPointF(0, 0);
        a1 = c.second.element == 1 ? QPointF(1, 0) : QPointF(0, 1);
    } else if (c.second.kind == 0 && c.second.element >= 0 && c.second.element < sketch.segments.size()) {
        a0 = sketch.segments.at(c.second.element).first;
        a1 = sketch.segments.at(c.second.element).second;
    } else {
        return;
    }
    const auto side = [&](const QPointF &x) {
        const QPointF d = a1 - a0, r = x - a0;
        return d.x() * r.y() - d.y() * r.x();
    };
    const bool sameSide = side(pointer) * side(p) >= 0.0;
    const ConstraintType wanted = sameSide ? ConstraintType::AxisRadius : ConstraintType::AxisDiameter;
    if (wanted != c.type) {
        c.value = wanted == ConstraintType::AxisDiameter ? 2.0 * c.value : 0.5 * c.value;
        c.type = wanted;
    }
    c.placement = pointer;
    c.placed = true;
}

void CadViewport::selectSketchReference(int kind, int index) {
    if (!activeSketchObject()) { showStatus(QStringLiteral("Entra in modalita' schizzo.")); return; }
    SketchObject work = *activeSketchObject();
    QPointF point, direction;
    QString error, name;
    if (kind == 2 && index >= 0 && index < 3) {
        ForgeCad::Kernel::Vec3 axis;
        axis[index] = 1.0;
        error = ForgeCad::sketchAxisReference(work, {}, axis, point, direction);
        name = QStringLiteral("Asse %1").arg(QStringLiteral("XYZ").at(index));
    } else {
        SketchFrame plane;
        if (kind == 1 && index >= 0 && index < 3) {
            plane = ForgeCad::referenceSketchFrame(index, camera_.orientation_);
            name = QStringLiteral("Piano %1").arg(index == 0 ? QStringLiteral("XY") : index == 1 ? QStringLiteral("XZ") : QStringLiteral("YZ"));
        } else if (kind == 8 && index >= 0 && index < extrusions_.size() && ForgeCad::isDatumBody(extrusions_.at(index)) && extrusions_.at(index).datumValid) {
            plane = extrusions_.at(index).datumFrame;
            name = extrusions_.at(index).name;
        } else return;
        error = ForgeCad::sketchPlaneReference(work, plane, point, direction);
    }
    if (!error.isEmpty()) { showStatus(error); return; }
    const int before = int(work.segments.size());
    GeometryRef source; source.kind = kind; source.index = index;
    if (kind == 8) source.featureId = extrusions_[index].featureId;
    if (!allowedSketchReference(source)) { showStatus(QStringLiteral("Il piano deve precedere lo schizzo nella storia.")); return; }
    QVector<ForgeCad::SketchEntity> created;
    error = ForgeCad::appendLinkedSketchReference(work, source, sketches_, extrusions_, false, true,
                                                std::max(1e-4, double(camera_.zoom_) * 0.35), &created);
    if (!error.isEmpty() || created.isEmpty()) { showStatus(error); return; }
    const int segment = created.first().index;
    if (work.segments.size() != before) {
        sketches_[activeSketch_] = work;
    }
    if (drawingTool_ == DrawingTool::Dimension) {
        selectedConstraints_.clear();
        dimensionToolClick(cursorSketchPoint_, {0, segment, -1});
        return;
    }
    const SketchElementSelection selected{0, segment};
    const auto existing = sketchSelections_.indexOf(selected);
    if (existing >= 0) sketchSelections_.removeAt(existing);
    else {
        if (sketchSelections_.size() + selectedPoints_.size() >= 3) { sketchSelections_.clear(); selectedPoints_.clear(); }
        sketchSelections_.append(selected);
    }
    selectedConstraints_.clear();
    refreshDimensionPreview(cursorSketchPoint_);
    selectionChanged();
    showStatus(name + QStringLiteral(": riferimento associativo; scegli il vincolo nella finestra Vincoli."));
    update();
}

bool CadViewport::pickSketchReferencePlaneAxis(const QPoint &position, int &kind, int &index) const {
    double best = 7.0;
    bool found = false;
    const auto consider = [&](const QVector<QVector3D> &corners, int candidateKind, int candidateIndex, bool closed) {
        for (int k = 0; k < corners.size() - (closed ? 0 : 1); ++k) {
            const double d = distanceToSegment(position, projectWorldPoint(corners[k]), projectWorldPoint(corners[(k + 1) % corners.size()]));
            if (d < best) { best = d; kind = candidateKind; index = candidateIndex; found = true; }
        }
    };
    for (int p = 0; p < 3; ++p) if (isPlaneShown(p)) consider(planeCorners(p), 1, p, true);
    for (int b = 0; b < extrusions_.size(); ++b)
        if (isDatumShown(b)) consider(datumCorners(extrusions_.at(b).datumFrame, extrusions_.at(b).datum.size), 8, b, true);
    if (axesVisible_)
        for (int a = 0; a < 3; ++a) {
            QVector3D tip;
            tip[a] = float(axisDisplayLength());
            if (pointDistance(projectWorldPoint(QVector3D()), projectWorldPoint(tip)) >= 2.0)
                consider({QVector3D(), tip}, 2, a, false);
        }
    return found;
}

bool CadViewport::pickSketchReference(const QPoint &position, SketchReferenceHit &hit) const {
    hit = {};
    double best = 8.0;
    for (int b = 0; b < extrusions_.size(); ++b) {
        const ExtrusionObject &body = extrusions_.at(b);
        if (!isBodyDrawn(b, false) || !(ForgeCad::isShapeBody(body) || (ForgeCad::isCurveBody(body) && body.curve))) continue;
        const QVector<QVector<QVector3D>> &edges = body.display.edges;
        for (int e = 0; e < edges.size(); ++e)
            for (int k = 1; k < edges.at(e).size(); ++k) {
                const QPointF a = projectWorldPoint(edges.at(e).at(k - 1)), c = projectWorldPoint(edges.at(e).at(k));
                const double d = distanceToSegment(QPointF(position), a, c);
                if (d >= best) continue;
                best = d;
                hit.body = b;
                hit.polyline = e;
                hit.sketch = hit.entityKind = hit.entity = -1;
                // Un punto interno del tratto (non un estremo: gli estremi della
                // polilinea sono vertici comuni a piu' spigoli, e lo spigolo piu'
                // vicino a un vertice sarebbe uno qualsiasi di quelli).
                const QPointF ac = c - a;
                const double l2 = ac.x() * ac.x() + ac.y() * ac.y();
                double t = l2 > 0.0 ? ((QPointF(position) - a).x() * ac.x() + (QPointF(position) - a).y() * ac.y()) / l2 : 0.5;
                t = qBound(0.2, t, 0.8);
                hit.point = edges.at(e).at(k - 1) + float(t) * (edges.at(e).at(k) - edges.at(e).at(k - 1));
            }
    }
    // Anche le entita' degli altri schizzi visibili sono riferimenti
    // grafici. Si usano le loro coordinate 3D, quindi funziona fra piani
    // diversi e non soltanto nella vista ortogonale allo schizzo attivo.
    const auto consider = [&](int sketchIndex, int kind, int entityIndex, const QVector<QPointF> &points) {
        const SketchObject &source = sketches_.at(sketchIndex);
        for (int k = 1; k < points.size(); ++k) {
            const QVector3D wa = ForgeCad::sketchToDisplay(points.at(k - 1), source);
            const QVector3D wb = ForgeCad::sketchToDisplay(points.at(k), source);
            const double d = distanceToSegment(QPointF(position), projectWorldPoint(wa), projectWorldPoint(wb));
            if (d >= best) continue;
            best = d;
            hit.body = hit.polyline = -1;
            hit.sketch = sketchIndex;
            hit.entityKind = kind;
            hit.entity = entityIndex;
            hit.point = 0.5f * (wa + wb);
        }
    };
    for (int s = 0; s < sketches_.size(); ++s) {
        if (s == activeSketch_ || !isSketchDrawn(s)) continue;
        const SketchObject &source = sketches_.at(s);
        for (int index = 0; index < source.segments.size(); ++index) {
            const SketchSegment &segment = source.segments.at(index);
            consider(s, 0, index, {segment.first, segment.second});
        }
        for (int index = 0; index < source.curves.size(); ++index)
            consider(s, 1, index, source.curves.at(index).samples);
    }
    return hit.body >= 0 || hit.sketch >= 0;
}

QString CadViewport::appendReferenceAt(const QPoint &position, SketchObject &work, bool construction) {
    SketchReferenceHit hit;
    if (!pickSketchReference(position, hit)) return QStringLiteral("Clicca uno spigolo del modello o una curva visibile.");
    QString sourceError;
    const GeometryRef ref = sketchReferenceSourceForHit(hit, sourceError);
    if (ref.kind < 0) return sourceError;
    if (!allowedSketchReference(ref)) return QStringLiteral("Il riferimento deve precedere lo schizzo nella storia (dipendenza circolare).");
    const bool contact = ref.kind == 7 && ForgeCad::Kernel::norm(ForgeCad::Kernel::cross(
        ForgeCad::sketchAxes(work).zDir(), ForgeCad::sketchAxes(sketches_[ref.index]).zDir())) > 1e-10;
    return ForgeCad::appendLinkedSketchReference(work, ref, sketches_, extrusions_, contact, construction, 100.0, nullptr, true);
}

QString CadViewport::convertReferenceAt(const QPoint &position) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (!activeSketchObject()) return QStringLiteral("Entra in modalita' schizzo.");
    const SketchObject before = sketches_.at(activeSketch_);
    SketchObject work = before;
    const QString error = appendReferenceAt(position, work, referencesConstruction_);
    if (!error.isEmpty()) return error;
    recordUndo();
    sketches_[activeSketch_] = std::move(work);
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    sketchEdited();
    return {};
}

bool CadViewport::selectOffsetReferenceAt(const QPoint &position) {
    if(!sketchOffsetOriginal_ || !activeSketchObject()) return false;
    auto work=sketches_.at(activeSketch_);
    const int first=work.curves.size(), firstSegment=work.segments.size();
    if(!appendReferenceAt(position,work,true).isEmpty()
        || (work.curves.size()==first && work.segments.size()==firstSegment)) return false;
    for(int i=firstSegment;i<work.segments.size();++i) {
        if(!work.constructionSegments.contains(i)) work.constructionSegments.append(i);
        sketchSelections_.append({0,i});
    }
    for(int i=first;i<work.curves.size();++i) {
        work.curves[i].construction=true;
        ForgeCad::recalculateCurve(work.curves[i],tessellationQuality_);
        sketchSelections_.append({1,i});
    }
    sketches_[activeSketch_]=work;
    selectionChanged();update();return true;
}

QString CadViewport::addSectionReferences(int *added ) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    ScopedWork progressWork(workCallback_, QStringLiteral("Calcolo delle sezioni sul piano di schizzo..."));
    if (!activeSketchObject()) return QStringLiteral("Entra in modalita' schizzo.");
    const SketchObject before = sketches_.at(activeSketch_);
    SketchObject work = before;
    int cut = 0;
    QString last;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (int index=0;index<extrusions_.size();++index) {
        const auto &body=extrusions_.at(index);
        if (!isBodyDrawn(index, false) || !ForgeCad::isShapeBody(body)) continue;
        SketchObject attempt = work;
        GeometryRef source; source.kind = 11; source.index = index; source.featureId = body.featureId;
        const QString error = allowedSketchReference(source)
            ? ForgeCad::appendLinkedSketchReference(attempt,source,sketches_,extrusions_,true,referencesConstruction_,100.0,nullptr,true)
            : QStringLiteral("Il corpo deve precedere lo schizzo nella storia.");
        if (error.isEmpty()) {
            work = attempt;
            ++cut;
        } else {
            last = body.name + QStringLiteral(": ") + error;
        }
    }
    QApplication::restoreOverrideCursor();
    if (cut == 0) return last.isEmpty() ? QStringLiteral("Nessun solido o superficie visibile.") : last;
    if (added) *added = work.segments.size() + work.curves.size() - before.segments.size() - before.curves.size();
    recordUndo();
    sketches_[activeSketch_] = std::move(work);
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    sketchEdited();
    return {};
}

QString CadViewport::addSketchContactReferences(int *added ) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    ScopedWork progressWork(workCallback_, QStringLiteral("Calcolo dei contatti con gli altri schizzi..."));
    if (!activeSketchObject()) return QStringLiteral("Entra in modalita' schizzo.");
    SketchObject work = sketches_.at(activeSketch_);
    const int before = work.segments.size() + work.curves.size();
    int sources = 0;
    QString last;
    for (int index = 0; index < sketches_.size(); ++index) {
        if (index == activeSketch_ || !isSketchDrawn(index)) continue;
        SketchObject attempt = work;
        const QString error = ForgeCad::appendSketchContactReferences(attempt, sketches_.at(index));
        if (error.isEmpty()) {
            work = std::move(attempt);
            ++sources;
        } else {
            last = sketches_.at(index).name + QStringLiteral(": ") + error;
        }
    }
    if (sources == 0) return last.isEmpty() ? QStringLiteral("Nessun altro schizzo visibile.") : last;
    if (added) *added = work.segments.size() + work.curves.size() - before;
    recordUndo();
    sketches_[activeSketch_] = std::move(work);
    sketchEdited();
    return {};
}

void CadViewport::setReferencesConstruction(bool construction) { referencesConstruction_ = construction; }

QVector<SketchElementSelection> CadViewport::sketchSelection() const { return sketchMode_ ? sketchSelections_ : QVector<SketchElementSelection>(); }

QVector<QPointF> CadViewport::selectedSketchPoints() const {
    QVector<QPointF> points;
    if (!activeSketchObject()) return points;
    for (const SelectedPoint &point : selectedPoints_)
        if (isValidSelectedPoint(point)) points.append(selectedPointPosition(point));
    return points;
}

QVector<ConstraintRef> CadViewport::selectedSketchPointRefs() const {
    QVector<ConstraintRef> refs;
    if (!activeSketchObject()) return refs;
    for (const SelectedPoint &point : selectedPoints_)
        if (isValidSelectedPoint(point)) refs.append({point.kind, point.element, point.kind == 2 ? -1 : point.point});
    return refs;
}

bool CadViewport::activeSegment(int index, SketchSegment &segment) const {
    const SketchObject *sketch = activeSketchObject();
    if (!sketch || index < 0 || index >= sketch->segments.size()) return false;
    segment = sketch->segments.at(index);
    return true;
}

QVector<ForgeCad::SketchEntity> CadViewport::patternEntities(int excluded) const {
    QVector<ForgeCad::SketchEntity> entities;
    for (const SketchElementSelection &element : sketchSelections_)
        if (!(element.kind == 0 && element.index == excluded)) entities.append({element.kind, element.index});
    return entities;
}

QString CadViewport::previewSketchEdit(const SketchEdit &edit) {
    sketchPatternPreview_.clear();
    const SketchObject *active = activeSketchObject();
    if (!active) return QStringLiteral("Entra in modalita' schizzo.");
    SketchObject work = *active;
    QVector<ForgeCad::SketchEntity> created;
    const ForgeCad::SketchEditResult result = edit(work, &created);
    if (result.error.isEmpty()) {
        clearBuildDiagnostic();
        for (const ForgeCad::SketchEntity &entity : created) {
            if (entity.kind == 0) {
                const SketchSegment &segment = work.segments.at(entity.index);
                sketchPatternPreview_.append({segment.first, segment.second});
            } else {
                CurveObject curve = work.curves.at(entity.index);
                ForgeCad::recalculateCurve(curve, tessellationQuality_);
                sketchPatternPreview_.append(curve.samples);
            }
        }
    } else {
        showBuildDiagnostic(result.error, sketchDiagnostic(*active, constraintSelection(), QStringLiteral("Selezione per l'anteprima dello schizzo.")));
    }
    update();
    return result.error;
}

QString CadViewport::applySketchEdit(const SketchEdit &edit) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const auto *active = activeSketchObject();
    if (!active) return QStringLiteral("Entra in modalita' schizzo.");
    const SketchObject before = *active;
    SketchObject work = before;
    QVector<ForgeCad::SketchEntity> created;
    const ForgeCad::SketchEditResult result = edit(work, &created);
    if (!result.error.isEmpty()) {
        showBuildDiagnostic(result.error, sketchDiagnostic(before, constraintSelection(), QStringLiteral("Selezione per la modifica dello schizzo.")));
        return result.error;
    }
    recordUndo();
    for (CurveObject &curve : work.curves)
        if (curve.samples.isEmpty()) ForgeCad::recalculateCurve(curve, tessellationQuality_);
    sketches_[activeSketch_] = work;
    remapSketchReferences(activeSketch_, result.segmentMap, result.curveMap, result.pointMap, &before);
    sketchSelections_.clear();
    for (const ForgeCad::SketchEntity &entity : created) sketchSelections_.append({entity.kind, entity.index});
    sketchPatternPreview_.clear();
    sketchEdited();
    if (!result.warning.isEmpty()) showStatus(result.warning);
    return {};
}

QString CadViewport::previewSketchPattern(const ForgeCad::SketchPattern &pattern, int excluded) {
    return previewSketchEdit([&](SketchObject &work, QVector<ForgeCad::SketchEntity> *created) {
        return ForgeCad::patternSketchEntities(work, patternEntities(excluded), pattern, created);
    });
}

QString CadViewport::applySketchPattern(const ForgeCad::SketchPattern &pattern, int excluded) {
    return applySketchEdit([&](SketchObject &work, QVector<ForgeCad::SketchEntity> *created) {
        return ForgeCad::patternSketchEntities(work, patternEntities(excluded), pattern, created);
    });
}

void CadViewport::setSketchDivisionPreview(const QVector<QPointF> &cuts) {
    sketchDivisionPreview_ = cuts;
    update();
}

void CadViewport::setSketchEditSelectionCallback(std::function<void()> callback, bool offset) {
    if(callback && !sketchEditSelectionCallback_) {
        if (offset) {
            sketchOffsetOriginal_=sketches_.at(activeSketch_);
            sketchOffsetOriginalSelection_=sketchSelections_;
        }
        sketchOffsetViewUnlocked_=sketchViewUnlocked_;
        setSketchViewUnlocked(false);
    } else if(!callback && sketchEditSelectionCallback_) {
        if(sketchOffsetOriginal_) {
            sketches_[activeSketch_]=*sketchOffsetOriginal_;
            sketchSelections_=sketchOffsetOriginalSelection_;
            sketchOffsetOriginal_.reset();
        }
        sketchDivisionPreview_.clear();
        setSketchViewUnlocked(sketchOffsetViewUnlocked_);
    }
    sketchEditSelectionCallback_ = std::move(callback);
    update();
}

QString CadViewport::previewSketchOffset(const ForgeCad::SketchOffset &offset) {
    return previewSketchEdit([&](SketchObject &work, QVector<ForgeCad::SketchEntity> *created) {
        return ForgeCad::offsetSketchEntities(work, patternEntities(-1), offset, created);
    });
}

QString CadViewport::applySketchOffset(const ForgeCad::SketchOffset &offset) {
    if(!activeSketchObject()) return QStringLiteral("Entra in modalita' schizzo.");
    const auto staged=sketches_.at(activeSketch_);
    auto committed=staged;
    auto sources=patternEntities(-1);
    if(sketchOffsetOriginal_) {
        QSet<int> unused;
        for(int i=sketchOffsetOriginal_->curves.size();i<staged.curves.size();++i) {
            bool selected=false;
            for(const auto &e:sources) selected=selected || (e.kind==1 && e.index==i);
            if(!selected) unused.insert(i);
        }
        QSet<int> unusedSegments;
        for(int i=sketchOffsetOriginal_->segments.size();i<staged.segments.size();++i) {
            bool selected=false;
            for(const auto &e:sources) selected=selected || (e.kind==0 && e.index==i);
            if(!selected) unusedSegments.insert(i);
        }
        ForgeCad::removeSketchEntities(committed,unusedSegments,unused);
        for(auto &e:sources) if(e.kind==0) {
            int removed=0;for(int i:unusedSegments) removed+=i<e.index;
            e.index-=removed;
        }
        for(auto &e:sources) if(e.kind==1) {
            int removed=0;for(int i:unused) removed+=i<e.index;
            e.index-=removed;
        }
    }
    // Un solo Undo comprende la copia dei bordi e l'offset. I bordi
    // provvisori non rimangono nel documento quando si annulla.
    if(sketchOffsetOriginal_) sketches_[activeSketch_]=*sketchOffsetOriginal_;
    const auto error=applySketchEdit([&](SketchObject &work, QVector<ForgeCad::SketchEntity> *created) {
        work=committed;
        return ForgeCad::offsetSketchEntities(work, sources, offset, created);
    });
    if(!error.isEmpty()) sketches_[activeSketch_]=staged;
    else sketchOffsetOriginal_.reset();
    return error;
}

QString CadViewport::previewSketchMove(const ForgeCad::SketchMove &move) {
    return previewSketchEdit([&](SketchObject &work, QVector<ForgeCad::SketchEntity> *created) {
        return ForgeCad::moveSketchEntities(work, patternEntities(-1), move, created);
    });
}

QString CadViewport::applySketchMove(const ForgeCad::SketchMove &move) {
    return applySketchEdit([&](SketchObject &work, QVector<ForgeCad::SketchEntity> *created) {
        return ForgeCad::moveSketchEntities(work, patternEntities(-1), move, created);
    });
}

void CadViewport::clearSketchPatternPreview() {
    sketchPatternPreview_.clear();
    clearBuildDiagnostic();
    update();
}

const SketchObject *CadViewport::activeSketchObject() const {
    return sketchMode_ && activeSketch_ >= 0 && activeSketch_ < sketches_.size() ? &sketches_.at(activeSketch_) : nullptr;
}

QVector<ConstraintRef> CadViewport::constraintSelection() const {
    QVector<ConstraintRef> refs;
    for (const SelectedPoint &point : selectedPoints_)
        if (isValidSelectedPoint(point)) refs.append({point.kind, point.element, point.kind == 2 ? -1 : point.point});
    for (const SketchElementSelection &element : sketchSelections_) {
        const auto *sketch=activeSketchObject();
        const bool point=sketch && ((element.kind==1 && sketch->curves.value(element.index).tool==DrawingTool::Point)
            || (element.kind==0 && isLinkedSketchEntity(*sketch, 0, element.index)
                && sketch->segments.value(element.index).first == sketch->segments.value(element.index).second));
        refs.append({element.kind, element.index, point?0:-1});
    }
    return refs;
}

int CadViewport::pierceSourceIndex(const GeometryRef &source) const {
    if (source.featureId) {
        for (int i=0;i<extrusions_.size();++i) if (extrusions_.at(i).featureId==source.featureId) return i;
        return -1;
    }
    return source.index>=0 && source.index<extrusions_.size() ? source.index : -1;
}

QString CadViewport::addSurfacePierce(const ConstraintRef &point, GeometryRef source) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const SketchObject *active=activeSketchObject();
    if (!active || !ForgeCad::applicableConstraints(*active,{point}).contains(ConstraintType::Pierce))
        return QStringLiteral("Seleziona un punto dello schizzo con Ctrl+clic.");
    const auto showPierceFailure = [&](const QString &error) {
        showBuildDiagnostic(error, sketchDiagnostic(*active, {point}, QStringLiteral("Punto dello schizzo scelto per Pierce.")));
        return error;
    };
    ForgeCad::normalizeModelHistory(extrusions_,modelBodies_);
    const int owner=pierceSourceIndex(source);
    if (owner<0 || (source.kind!=5 && source.kind!=9)
        || (source.kind==5 && !extrusions_.at(owner).forgeBody) || (source.kind==9 && !extrusions_.at(owner).curve))
        return showPierceFailure(QStringLiteral("Scegli una curva 3D o una faccia della superficie o del solido."));
    if (!allowedSketchReference(source)) return showPierceFailure(QStringLiteral("La sorgente Pierce deve precedere lo schizzo nella storia."));
    source.index=owner; source.featureId=extrusions_.at(owner).featureId;
    // Un corpo generato da questo schizzo creerebbe un ciclo. Seguire
    // anche le dipendenze Pierce degli schizzi intermedi.
    QSet<int> visited;
    std::function<bool(int)> cyclic=[&](int index) {
        if (index<0 || index>=extrusions_.size() || visited.contains(index)) return false;
        visited.insert(index);
        for (int sketch : ForgeCad::sketchesOf(extrusions_.at(index))) {
            if (sketch==activeSketch_) return true;
            if (sketch<0 || sketch>=sketches_.size()) continue;
            for (const auto &c : sketches_.at(sketch).geometricConstraints)
                if (c.type==ConstraintType::Pierce && c.pierce && cyclic(pierceSourceIndex(c.pierce->surface))) return true;
        }
        for (int operand : ForgeCad::bodyOperands(extrusions_.at(index))) if (cyclic(operand)) return true;
        return false;
    };
    if (cyclic(owner)) return showPierceFailure(QStringLiteral("Pierce creerebbe una dipendenza circolare con lo schizzo."));
    for (int i=0;i<=owner;++i) if (ForgeCad::sketchesOf(extrusions_.at(i)).contains(activeSketch_))
        return showPierceFailure(QStringLiteral("La superficie Pierce deve precedere le funzioni che usano questo schizzo."));
    for (const auto &c : active->geometricConstraints)
        if (c.type==ConstraintType::Pierce && c.first==point && c.pierce
            && c.pierce->surface.kind==source.kind && c.pierce->surface.featureId==source.featureId
            && c.pierce->surface.point.subshape==source.point.subshape && c.pierce->surface.point.name==source.point.name)
            return QStringLiteral("Il vincolo Pierce su questa faccia c'e' gia'.");
    SketchObject work=*active;
    SketchConstraint constraint; constraint.type=ConstraintType::Pierce; constraint.first=point;
    const QString error=source.kind==9 ? ForgeCad::refreshCurvePierce(work,constraint,source,sketches_,extrusions_)
        : ForgeCad::refreshSurfacePierce(work,constraint,*extrusions_.at(owner).forgeBody,source,extrusions_.at(owner).name);
    if (!error.isEmpty()) return showPierceFailure(error);
    work.geometricConstraints.append(constraint);
    const auto solved=ForgeCad::solveSketch(work);
    if (!solved.ok) {
        showSketchSolveFailure(work, solved, {}, &constraint);
        return solved.error;
    }
    const SketchObject before = *active;
    recordUndo();
    sketches_[activeSketch_] = std::move(work);
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    selectedConstraints_={int(sketches_.at(activeSketch_).geometricConstraints.size()-1)};
    sketchEdited();
    return {};
}

QString CadViewport::beginSurfacePierce() {
    const auto refs=constraintSelection();
    if (!activeSketchObject() || refs.size()!=1
        || !ForgeCad::applicableConstraints(*activeSketchObject(),refs).contains(ConstraintType::Pierce))
        return QStringLiteral("Seleziona un solo punto dello schizzo con Ctrl+clic, poi Pierce.");
    if (refPicking_ || edgePicking_ || sketchViewUnlocked_)
        return QStringLiteral("Termina prima la scelta corrente.");
    const ConstraintRef point=refs.first();
    const int sketch=activeSketch_;
    setSketchViewUnlocked(true);
    setReferencePickCallback([this,point,sketch](bool picked,GeometryRef ref) {
        setReferencePickCallback(nullptr);
        setSketchViewUnlocked(false);
        if (!picked) {
            clearBuildDiagnostic();
            showStatus(QStringLiteral("Pierce annullato."));
            return;
        }
        if (activeSketch_!=sketch) { showStatus(QStringLiteral("Lo schizzo attivo e' cambiato.")); return; }
        const QString error=addSurfacePierce(point,ref);
        showStatus(error.isEmpty() ? QStringLiteral("Vincolo Pierce sul riferimento aggiunto.") : error);
    });
    const QString error=beginReferencePick(ForgeCad::DatumRoleFace|ForgeCad::DatumRoleCurve,-1);
    if (!error.isEmpty()) { setReferencePickCallback(nullptr); setSketchViewUnlocked(false); return error; }
    showStatus(QStringLiteral("Pierce: scegli una curva 3D o una faccia; trascina per ruotare la vista, Esc annulla."));
    return {};
}

void CadViewport::keepScaledSketchVisible(const SketchObject &sketch) {
    const auto points = sketchGeometryPoints(sketch);
    if (points.isEmpty()) return;
    const QPointF first = projectWorldPoint(points.front());
    double left = first.x(), right = first.x(), top = first.y(), bottom = first.y();
    for (const auto &point : points) {
        const QPointF pixel = projectWorldPoint(point);
        left = qMin(left, pixel.x());
        right = qMax(right, pixel.x());
        top = qMin(top, pixel.y());
        bottom = qMax(bottom, pixel.y());
    }
    if (left < 0 || right > width() || top < 0 || bottom > height() || qMax(right - left, bottom - top) < 30) {
        sceneBoundsDirty_ = true; // I limiti dello zoom dipendono dalle dimensioni aggiornate.
        fitView(points);
    }
}

QString CadViewport::solveNewSketchConstraint(SketchConstraint constraint) {
    if (auto error = linkedArcDimension(sketches_.at(activeSketch_), constraint); !error.isEmpty()) return error;
    for (const auto &other : sketches_.at(activeSketch_).geometricConstraints)
        if (other.type == constraint.type
            && ((other.first == constraint.first && other.second == constraint.second)
                || (other.first == constraint.second && other.second == constraint.first)))
            return QStringLiteral("Il vincolo c'e' gia'.");
    const DocumentState snapshot = documentState();
    SketchObject &sketch = sketches_[activeSketch_];
    const SketchObject before = sketch;
    const bool scaled = ForgeCad::scaleSketchForFirstDimension(sketch, constraint, QPointF());
    sketch.geometricConstraints.append(constraint);
    markSymmetryAxis(sketch, constraint);
    QString failure;
    if (!solveActive({}, before, &failure, int(sketch.geometricConstraints.size()) - 1))
        return failure.isEmpty() ? QStringLiteral("Il vincolo e' in conflitto con lo schizzo.") : failure;
    if (scaled) keepScaledSketchVisible(sketch);
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    history_.record(snapshot);
    return {};
}

QString CadViewport::addConstraint(ConstraintType type, double value ) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (type==ConstraintType::Pierce) return beginSurfacePierce();
    const SketchObject *active = activeSketchObject();
    if (!active) return QStringLiteral("Entra in modalita' schizzo.");
    const QVector<ConstraintRef> refs = constraintSelection();
    if (!ForgeCad::applicableConstraints(*active, refs).contains(type))
        return QStringLiteral("Il vincolo %1 non si applica alle entita' scelte.").arg(ForgeCad::constraintName(type));
    SketchConstraint constraint = ForgeCad::makeConstraint(*active, type, refs);
    if (ForgeCad::isDimension(type) && !std::isnan(value)) constraint.value = value;
    if (std::isnan(value) && ForgeCad::isDimension(type) && type != ConstraintType::Angle && type != ConstraintType::Offset
        && std::none_of(active->geometricConstraints.cbegin(), active->geometricConstraints.cend(), [](const SketchConstraint &c) {
            return ForgeCad::isDimension(c.type) && c.type != ConstraintType::Angle;
        }))
        return placeDimension(constraint);
    const QString failure = solveNewSketchConstraint(constraint);
    if (!failure.isEmpty()) return failure;
    const auto &sketch = sketches_.at(activeSketch_);
    selectedConstraints_ = {int(sketch.geometricConstraints.size()) - 1};
    if (type == ConstraintType::AxisRadius || type == ConstraintType::AxisDiameter) {
        dimensionPlacing_ = int(sketch.geometricConstraints.size()) - 1;
        setFocus();
    }
    sketchEdited();
    selectionChanged();
    return {};
}

QString CadViewport::deleteConstraints(QVector<int> indices) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (!activeSketchObject() || indices.isEmpty()) return {};
    recordUndo();
    SketchObject &sketch = sketches_[activeSketch_];
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    dimensionPlacing_ = -1;
    for (int k = indices.size() - 1; k >= 0; --k)
        if (indices.at(k) >= 0 && indices.at(k) < sketch.geometricConstraints.size()) sketch.geometricConstraints.removeAt(indices.at(k));
    selectedConstraints_.clear();
    constraintHover_ = -1;
    sketchEdited();
    selectionChanged();
    return {};
}

QString CadViewport::setConstraintValue(int index, double value, std::optional<ConstraintType> type ) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (!activeSketchObject() || index < 0 || index >= activeSketchObject()->geometricConstraints.size()) return QStringLiteral("Vincolo non valido.");
    if (!ForgeCad::isDimension(activeSketchObject()->geometricConstraints.at(index).type)) return QStringLiteral("Il vincolo non ha un valore.");
    const DocumentState snapshot = documentState();
    SketchObject &sketch = sketches_[activeSketch_];
    const SketchObject before = sketch;
    SketchConstraint &constraint = sketch.geometricConstraints[index];
    const bool axial = constraint.type == ConstraintType::AxisRadius || constraint.type == ConstraintType::AxisDiameter;
    if (type && axial && (*type == ConstraintType::AxisRadius || *type == ConstraintType::AxisDiameter)) constraint.type = *type;
    constraint.value = value;
    QString failure;
    if (!solveActive({}, before, &failure, index)) return failure;
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    history_.record(snapshot);
    // La quota locale lascia invariati storia, indici, appoggi e corpi.
    // Nessuna scorciatoia per riferimenti, rimappature o ricostruzioni pendenti.
    const bool local = sketchMode_ && !assemblyDocument_ && !assemblyBatch_ && !sketchEditSelectionCallback_
        && preview_.key.isEmpty() && insertionSourceSize_ < 0 && insertionSketchSourceSize_ < 0
        && historyPosition_ < 0 && storyPosition_ < 0 && !historyBuildFeedbackPending_
        && sketch.linkedReferences.isEmpty() && sketch.referenceError.isEmpty()
        && !sketch.support && sketch.supportError.isEmpty() && before.referenceError.isEmpty()
        && std::none_of(sketches_.cbegin(), sketches_.cend(), [](const auto &s) { return s.historyRebuildPending; })
        && std::none_of(extrusions_.cbegin(), extrusions_.cend(), [](const auto &body) {
            return body.historyRebuildPending || body.feature == BodyFeature::SpatialSketch;
        });
    if (local) {
        clearBuildFeedback();
        sketchReferenceHoverLabels_.clear();
        sketchReferenceHoverSource_ = {};
        finishSketchEdit(DocumentChange::LocalDimension);
    } else {
        sketchEdited();
        selectionChanged();
    }
    return {};
}

QString CadViewport::setSketchPatternValues(int index, const SketchPatternData &values) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const SketchObject *active = activeSketchObject();
    if (!active || index < 0 || index >= active->geometricConstraints.size() || active->geometricConstraints.at(index).type != ConstraintType::Pattern)
        return QStringLiteral("La ripetizione non esiste piu'.");
    const DocumentState snapshot = documentState();
    const SketchObject before = *active;
    SketchObject work = before;
    const ForgeCad::SketchEditResult result = ForgeCad::editSketchPattern(work, index, values);
    if (!result.error.isEmpty()) {
        const auto &sources = before.geometricConstraints.at(index).pattern.sources;
        showBuildDiagnostic(result.error, sketchDiagnostic(before, sources, QStringLiteral("Entità sorgenti della ripetizione.")));
        return result.error;
    }
    QVector<ForgeCad::PointTarget> targets;
    const auto &previousPattern = before.geometricConstraints.at(index).pattern;
    const bool rebuilt = values.count != previousPattern.count
        || (previousPattern.kind == 0 && std::max(1, values.count2) != previousPattern.count2);
    const auto &data = (rebuilt ? work.geometricConstraints.last() : work.geometricConstraints.at(index)).pattern;
    for (const ConstraintRef &source : data.sources) {
        if (source.kind == 0) {
            targets.append({{0, source.element, 0}, work.segments.at(source.element).first});
            targets.append({{0, source.element, 1}, work.segments.at(source.element).second});
        } else {
            for (int k = 0; k < work.curves.at(source.element).controlPoints.size(); ++k)
                targets.append({{1, source.element, k}, work.curves.at(source.element).controlPoints.at(k)});
        }
    }
    sketches_[activeSketch_] = work;
    QString failure;
    if (!solveActive(targets, work, &failure) && !solveActive({}, work, &failure)) {
        sketches_[activeSketch_] = before;
        for (CurveObject &curve : sketches_[activeSketch_].curves) ForgeCad::recalculateCurve(curve, tessellationQuality_);
        return failure;
    }
    // Anche a parità di indici il nuovo passo può separare il percorso.
    remapSketchReferences(activeSketch_, result.segmentMap, result.curveMap, result.pointMap, &before);
    if (!result.segmentMap.isEmpty() || !result.curveMap.isEmpty()) {
        sketchSelections_.clear();
        selectedPoints_.clear();
        selectedConstraints_.clear();
        sketchHover_ = {};
    }
    history_.record(snapshot);
    sketchEdited();
    selectionChanged();
    return {};
}

void CadViewport::editSketchPatternValues(int index) {
    if(documentReadOnly_)return;
    const SketchObject *active = activeSketchObject();
    if (!active || index < 0 || index >= active->geometricConstraints.size()) return;
    SketchPatternData values = active->geometricConstraints.at(index).pattern;
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Ripetizione"));
    auto *form = new QFormLayout(&dialog);
    form->addRow(wrappedNote(ForgeCad::describeConstraint(*active, active->geometricConstraints.at(index)), &dialog));
    const auto spin = [&dialog](double value, double lo, double hi, const QString &suffix = QString()) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setDecimals(6);
        box->setRange(lo, hi);
        box->setValue(value);
        box->setSuffix(suffix);
        return box;
    };
    auto *count = new QSpinBox(&dialog), *count2 = new QSpinBox(&dialog);
    count->setRange(1, 1000);
    count->setValue(values.count);
    count2->setRange(1, 1000);
    count2->setValue(values.count2);
    QDoubleSpinBox *spacing = spin(values.spacing, -1e6, 1e6), *spacing2 = spin(values.spacing2, -1e6, 1e6);
    QDoubleSpinBox *angle = spin(values.angle, -360.0, 360.0, QStringLiteral(" °"));
    auto *spread = new QCheckBox(QStringLiteral("Angolo totale (360 = giro intero)"), &dialog);
    spread->setChecked(values.spread);
    auto *dimensioned = new QCheckBox(values.kind == 1 ? QStringLiteral("Angolo quotato") : QStringLiteral("Passo quotato"), &dialog);
    dimensioned->setChecked(values.dimensioned);
    auto *dimensioned2 = new QCheckBox(QStringLiteral("Passo 2 quotato"), &dialog);
    dimensioned2->setChecked(values.dimensioned2);
    if (values.kind == 0) {
        form->addRow(QStringLiteral("Istanze:"), count);
        form->addRow(QStringLiteral("Passo:"), spacing);
        form->addRow(QString(), dimensioned);
        form->addRow(QStringLiteral("Istanze 2:"), count2);
        form->addRow(QStringLiteral("Passo 2:"), spacing2);
        form->addRow(QString(), dimensioned2);
    } else if (values.kind == 1) {
        form->addRow(QStringLiteral("Istanze:"), count);
        form->addRow(QStringLiteral("Angolo:"), angle);
        form->addRow(QString(), spread);
        form->addRow(QString(), dimensioned);
    } else {
        form->addRow(wrappedNote(QStringLiteral("Lo specchio non ha parametri: la retta e' quella scelta."), &dialog));
    }
    form->addRow(wrappedNote(QStringLiteral("Un parametro non quotato resta libero: il risolutore lo cambia\n"
                                           "(trascinando una copia) e lo schizzo ha un grado di liberta' in piu'."), &dialog));
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    const bool applied = runUntilApplied(dialog, form, buttons, [&] {
        values.count = count->value();
        values.count2 = count2->value();
        values.spacing = spacing->value();
        values.spacing2 = spacing2->value();
        values.angle = angle->value();
        values.spread = spread->isChecked();
        values.dimensioned = dimensioned->isChecked();
        values.dimensioned2 = dimensioned2->isChecked();
        return setSketchPatternValues(index, values);
    });
    if (!applied) clearBuildDiagnostic();
}

void CadViewport::editConstraintValue(int index) {
    const SketchObject *active = activeSketchObject();
    if (!active || index < 0 || index >= active->geometricConstraints.size()) return;
    const SketchConstraint constraint = active->geometricConstraints.at(index);
    if (constraint.type == ConstraintType::Pattern) {
        editSketchPatternValues(index);
        return;
    }
    if (!ForgeCad::isDimension(constraint.type)) return;
    // Valore (a espressioni); per le quote dall'asse un tasto passa da raggio a diametro e viceversa.
    const bool axial = constraint.type == ConstraintType::AxisRadius || constraint.type == ConstraintType::AxisDiameter;
    ConstraintType type = constraint.type;
    FunctionDialogPanel dialog(this);
    dialog.setWindowTitle(ForgeCad::constraintName(type));
    auto *form = dialog.createCompactForm();
    form->addRow(wrappedNote(ForgeCad::describeConstraint(*active, constraint), &dialog));
    auto *valueBox = new DimensionValueSpinBox(&dialog);
    valueBox->setDecimals(6);
    valueBox->setRange(type == ConstraintType::Angle ? -360.0 : minimumCircularDimension(type) ? 0.0 : 1e-9, 1e6);
    if (type == ConstraintType::Angle) valueBox->setSuffix(QStringLiteral(" °"));
    valueBox->setValue(type == ConstraintType::Angle ? std::fabs(constraint.value) : constraint.value);
    form->addRow(QStringLiteral("Valore:"), valueBox);
    QPushButton *swapButton = nullptr;
    if (axial) {
        swapButton = new QPushButton(&dialog);
        const auto label = [&] {
            swapButton->setText(type == ConstraintType::AxisRadius ? QStringLiteral("Raggio → diametro") : QStringLiteral("Diametro → raggio"));
            dialog.setWindowTitle(ForgeCad::constraintName(type));
        };
        label();
        connect(swapButton, &QPushButton::clicked, &dialog, [&, label] {
            valueBox->interpretText();
            const bool toDiameter = type == ConstraintType::AxisRadius;
            type = toDiameter ? ConstraintType::AxisDiameter : ConstraintType::AxisRadius;
            valueBox->setValue(toDiameter ? 2.0 * valueBox->value() : 0.5 * valueBox->value());
            label();
        });
        form->addRow(QStringLiteral("Tipo:"), swapButton);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    valueBox->setFocus();
    valueBox->selectAll();
    const bool applied = runUntilApplied(dialog, form, buttons, [&] {
        valueBox->interpretText();
        const double value = type == ConstraintType::Angle ? signedAngleInput(valueBox->value(), constraint.value) : valueBox->value();
        return setConstraintValue(index, value, type);
    });
    if (!applied) clearBuildDiagnostic();
}

const ForgeCad::SketchAnalysis &CadViewport::sketchAnalysis() const {
    if (analysisDirty_ || analysisSketch_ != activeSketch_) {
        analysis_ = activeSketchObject() ? ForgeCad::analyzeSketch(*activeSketchObject()) : ForgeCad::SketchAnalysis();
        analysisSketch_ = activeSketch_;
        analysisDirty_ = false;
    }
    return analysis_;
}

QVector<int> CadViewport::selectedConstraints() const { return selectedConstraints_; }

void CadViewport::setSelectedConstraints(const QVector<int> &indices) {
    selectedConstraints_ = indices;
    update();
}

void CadViewport::setConstraintsVisible(bool visible) {
    constraintsVisible_ = visible;
    update();
}

void CadViewport::setSpatialEditHistory(std::function<void()> undo,std::function<void()> redo) {spatialUndo_=std::move(undo);spatialRedo_=std::move(redo);}

void CadViewport::setSpatialDrawing(std::function<void(SpatialPoint)> add, std::function<void()> finish, int owner) {
    spatialAdd_=std::move(add);spatialFinish_=std::move(finish);spatialOwner_=owner;
    spatialPressed_=false;spatialHoverValid_=false;selectionPending_=false;
    if(spatialAdd_){cancelReferencePick();cancelEdgePick(preview_.definition.feature == BodyFeature::SpatialSketch);setCursor(Qt::CrossCursor);}
    else {spatialNodes_.clear();unsetCursor();}
    update();
}

void CadViewport::configureSpatialDrawing(int plane,double depth,const SpatialPoint &anchor,const QVector<SpatialPoint> &nodes,bool snap) {
    spatialPlane_=plane;spatialDepth_=depth;spatialAnchor_=anchor;spatialNodes_=nodes;spatialSnap_=snap;update();
}

bool CadViewport::spatialPointAt(const QPoint &position,SpatialPoint &point,bool allowSnap) const {
    using namespace ForgeCad::Kernel;
    double best=9;bool found=false;
    const auto consider=[&](const Vec3 &q){
        const double d=pointDistance(projectWorldPoint(QVector3D(float(q.x()),float(q.y()),float(q.z()))),QPointF(position));
        if(d<best){best=d;point={q.x(),q.y(),q.z()};found=true;}
    };
    if(allowSnap && spatialSnap_) {
        for(const auto &p:spatialNodes_)consider({p.x,p.y,p.z});
        for(const auto &sketch:sketches_)if(sketch.visible && (spatialOwner_<0 || sketch.datumPlane<spatialOwner_)) {
            for(const auto &s:sketch.segments){consider(ForgeCad::sketchToWorld(s.first,sketch));consider(ForgeCad::sketchToWorld(s.second,sketch));}
            for(const auto &c:sketch.curves)for(const auto &p:c.controlPoints)consider(ForgeCad::sketchToWorld(p,sketch));
        }
        for(int i=0;i<extrusions_.size();++i) {
            const auto &body=extrusions_[i];
            if(!body.visible || body.suppressed || (spatialOwner_>=0 && i>=spatialOwner_))continue;
            if(body.forgeBody)for(auto id:body.forgeBody->vertices())consider(body.forgeBody->vertex(id).point);
            if(body.curve) {
                const auto curves=body.curves.isEmpty()?QVector<ForgeCad::ForgeCurve>{body.curve}:body.curves;
                for(const auto &c:curves)if(c){consider(c->point(c->domain().lo));consider(c->point(c->domain().hi));}
            }
            if(body.feature==BodyFeature::SpatialSketch)
                for(const auto &e:body.spatialSketch.entities)for(const auto &p:e.points)consider({p.x,p.y,p.z});
        }
        if(found)return true;
    }
    QVector3D rayOrigin,rayDirection;viewRay(position,rayOrigin,rayDirection);
    Vec3 origin(rayOrigin.x(),rayOrigin.y(),rayOrigin.z()),direction(rayDirection.x(),rayDirection.y(),rayDirection.z());
    Vec3 normal,anchor(spatialAnchor_.x,spatialAnchor_.y,spatialAnchor_.z);
    if(spatialPlane_==1){normal={0,0,1};anchor={0,0,spatialDepth_};}
    else if(spatialPlane_==2){normal={0,1,0};anchor={0,spatialDepth_,0};}
    else if(spatialPlane_==3){normal={1,0,0};anchor={spatialDepth_,0,0};}
    else {const auto frame=curveTrimView();normal={frame.normal[0],frame.normal[1],frame.normal[2]};anchor=anchor+spatialDepth_*normal;}
    const double denominator=dot(direction,normal);
    if(std::fabs(denominator)<1e-8)return false;
    const Vec3 q=origin+(dot(anchor-origin,normal)/denominator)*direction;
    if(!std::isfinite(norm(q)))return false;
    point={q.x(),q.y(),q.z()};return true;
}

void CadViewport::setConstraintPanelCallback(std::function<void()> callback) { constraintPanelCallback_ = std::move(callback); }

void CadViewport::selectPlane(int plane) { selectObject(SceneObjectKind::Plane, plane); }

int CadViewport::createSketch(int plane, const QString &name) {
    if(documentReadOnly_)return -1;
    if(sketchMode_)endSketchMode();
    recordUndo();
    SketchObject sketch;
    sketch.name = name;
    sketch.plane = plane;
    // Gli assi dello schizzo sono quelli dello schermo nella vista normale al piano.
    sketch.frame = ForgeCad::referenceSketchFrame(plane, camera_.orientation_);
    sketch.customFrame = true;
    sketches_.append(sketch);
    activeSketch_ = sketches_.size() - 1;
    documentChanged();
    newSketchStoryId_ = sketches_.at(activeSketch_).storyId;
    beginSketchMode(plane);
    return activeSketch_;
}

int CadViewport::createFaceSketch(int body, const FaceHit &face, const QString &name) {
    if(documentReadOnly_)return -1;
    if (!face.planar || body < 0 || body >= historyPosition() || body >= extrusions_.size()) return -1;
    if (sketchMode_) endSketchMode();
    if (edgePicking_) cancelEdgePick();
    SketchObject sketch;
    sketch.name = name;
    sketch.plane = kFacePlane;
    sketch.frame = ForgeCad::faceSketchFrame(ForgeCad::Kernel::Vec3(face.point[0], face.point[1], face.point[2]),
                                             normalized(ForgeCad::Kernel::Vec3(face.normal[0], face.normal[1], face.normal[2])),
                                             ForgeCad::Kernel::Vec3(camera_.orientation_.up[0], camera_.orientation_.up[1], camera_.orientation_.up[2]));
    sketch.faceSource = extrusions_.at(body).name;
    if (extrusions_.at(body).forgeBody && face.face >= 0) {
        auto ref = std::make_shared<GeometryRef>();
        ref->kind = 5; ref->index = body; ref->featureId = extrusions_.at(body).featureId;
        ref->point = ForgeCad::faceReference(*extrusions_.at(body).forgeBody, ForgeCad::Kernel::FaceId(face.face),
            ForgeCad::Kernel::Vec3(face.point[0], face.point[1], face.point[2]));
        sketch.support = std::move(ref);
    }
    recordUndo();
    sketches_.append(sketch);
    activeSketch_ = sketches_.size() - 1;
    selection_ = {};
    documentChanged();
    newSketchStoryId_ = sketches_.at(activeSketch_).storyId;
    beginSketchMode(kFacePlane);
    return activeSketch_;
}

QString CadViewport::createSketchOnSelectedFace(const QString &name) {
    if (selectedFace_.body < 0 || selectedFace_.body >= extrusions_.size())
        return QStringLiteral("Seleziona prima una faccia piana di un corpo (clic sulla faccia nella vista).");
    if (!selectedFace_.hit.planar) return QStringLiteral("La faccia selezionata non e' piana.");
    const SelectedFace face = selectedFace_;
    return createFaceSketch(face.body, face.hit, name) >= 0 ? QString() : QStringLiteral("Schizzo sulla faccia non riuscito.");
}

void CadViewport::selectSketch(int index) {
    if(documentReadOnly_)return;
    if (index < 0 || index >= sketches_.size()) return;
    if(sketchMode_&&index!=activeSketch_) {
        const quint64 target = sketches_.at(index).storyId;
        endSketchMode();
        index = -1;
        for(int i=0;i<sketches_.size();++i)if(sketches_.at(i).storyId==target){index=i;break;}
        if(index<0)return;
    }
    index = prepareStoryboardEdit(true, index);
    if (index < 0) return;
    activeSketch_ = index;
    beginSketchMode(sketches_.at(index).plane);
}

void CadViewport::beginSketchMode(int plane) {
    if(documentReadOnly_)return;
    clearSketchRegions();
    clearBuildFeedback();
    activePlane_ = plane;
    selectedPlane_ = plane < 3 ? plane : -1;
    selectedFace_ = {};
    clearFeatureHighlights();
    sketchMode_ = true;
    sketchSessionFeatures_.clear();
    refreshSketchContext();
    raySelectionCache_.clear();projectedEdges_.clear();
    sketchViewUnlocked_ = false;
    sketchViewRotated_ = false;
    sceneBoundsDirty_ = true;
    blendFirst_ = -1;
    trimPreview_.clear();
    sketchCameraLocked_ = true;
    hasPendingPoint_ = false;
    curveControlPoints_.clear();
    sketchSelections_.clear();
    // Le selezioni di punti (e dei vincoli) si riferiscono allo schizzo precedente.
    selectedPoints_.clear();
    selectedConstraints_.clear();
    constraintHover_ = -1;
    hover_ = {};
    sketchHover_ = {};
    // Vista allineata agli assi dello schizzo (X a destra, Y in alto): screenToSketchPoint lo richiede.
    if (activeSketch_ >= 0 && activeSketch_ < sketches_.size()) {
        const ForgeCad::Kernel::Frame3 axes = ForgeCad::sketchAxes(sketches_.at(activeSketch_));
        setViewFrame(QVector3D(float(axes.xDir().x()), float(axes.xDir().y()), float(axes.xDir().z())),
                     QVector3D(float(axes.zDir().x()), float(axes.zDir().y()), float(axes.zDir().z())));
    } else {
        setViewNormal(plane);
    }
    // Lo schizzo in modifica il piu' grande possibile (se e' vuoto, tutta la scena).
    QVector<QVector3D> sketchPoints;
    if (activeSketch_ >= 0 && activeSketch_ < sketches_.size()) sketchPoints = sketchGeometryPoints(sketches_.at(activeSketch_));
    fitView(sketchPoints.isEmpty() ? sceneGeometryPoints() : sketchPoints);
    if (sketchModeCallback_) sketchModeCallback_(true);
    selectionChanged();
    setDrawingTool(DrawingTool::Select);
    update();
}

void CadViewport::endSketchMode() {
    clearBuildDiagnostic();
    clearSketchRegions();
    pruneActiveSketchReferences(false);
    int discard = -1;
    if(sketchMode_ && newSketchStoryId_ && activeSketch_>=0 && activeSketch_<sketches_.size()) {
        const auto &sketch=sketches_.at(activeSketch_);
        if(sketch.storyId==newSketchStoryId_ && sketch.segments.isEmpty() && sketch.curves.isEmpty()
            && sketch.geometricConstraints.isEmpty() && sketch.linkedReferences.isEmpty()) {
            bool used=false;
            for(const auto &body:extrusions_)if(ForgeCad::sketchesOf(body).contains(activeSketch_))used=true;
            for(const auto &other:sketches_)ForgeCad::visitSketchGeometryRefs(other,[&](const GeometryRef &ref,auto,int){
                if(ForgeCad::isSketchRef(ref) && ref.index==activeSketch_)used=true;
            });
            if(!used)discard=activeSketch_;
        }
    }
    newSketchStoryId_=0;
    circleRadiusDrag_=-1;
    dimensionPlacing_ = -1;
    sketchViewUnlocked_ = false;
    sketchViewRotated_ = false;
    sketchMode_ = false;
    offsetDimensionCache_ = {};
    sketchSessionFeatures_.clear();
    refreshSketchContext();
    raySelectionCache_.clear();projectedEdges_.clear();
    sceneBoundsDirty_ = true;
    blendFirst_ = -1;
    trimPreview_.clear();
    sketchCameraLocked_ = false;
    hasPendingPoint_ = false;
    lastSnapKind_ = SnapKind::None;
    sketchSelections_.clear();
    selectedPoints_.clear();
    selectedConstraints_.clear();
    constraintHover_ = -1;
    curveControlPoints_.clear();
    sketchHover_ = {};
    if(discard>=0) {
        const int position=storyboardIndex(true,discard);
        removeSketchAt(discard);
        for(auto &other:sketches_)ForgeCad::visitSketchGeometryRefs(other,[&](GeometryRef &ref,auto,int){
            if(ForgeCad::isSketchRef(ref) && ref.index>discard)--ref.index;
        });
        QSet<int> deferred;
        for(int index:deferredSketches_)if(index!=discard)deferred.insert(index>discard?index-1:index);
        deferredSketches_=deferred;
        if(storyPosition_>=0 && position>=0 && position<storyPosition_)--storyPosition_;
        selection_={};selectedObjects_.clear();hover_={};
        // Nessun passo di eliminazione: Undo deve recuperare l'ultima geometria
        // disegnata, se esiste, senza reintrodurre uno schizzo vuoto appena chiuso.
        documentChanged();
    }
    if(!deferredSketches_.isEmpty()){
        QSet<int> changed;
        for(int index:deferredSketches_)if(index>=0&&index<sketches_.size())changed.insert(index);
        deferredSketches_.clear();
        if(!changed.isEmpty())regenerateFrom(0,QVector<bool>(extrusions_.size(),false),changed);
        documentChanged();
    }
    if (sketchModeCallback_) sketchModeCallback_(false);
    selectionChanged();
    update();
}

bool CadViewport::segmentEndpointAt(const QPointF &point, QPointF &endpoint) const {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return false;
    double best = pickTolerance();
    bool found = false;
    for (int index = 0; index < sketches_[activeSketch_].segments.size(); ++index) {
        if (isLinkedSketchEntity(sketches_[activeSketch_], 0, index)
            || sketches_.at(activeSketch_).isDivisionPart(0, index)) continue;
        const auto &segment = sketches_[activeSketch_].segments[index];
        for (const QPointF &candidate : {segment.first, segment.second})
            if (pointDistance(point, candidate) < best) {
                best = pointDistance(point, candidate);
                endpoint = candidate;
                found = true;
            }
    }
    return found;
}

QPointF CadViewport::dragSnapPoint(const QPointF &raw) {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return raw;
    const SketchObject &sketch = sketches_.at(activeSketch_);
    const double tolerance = ForgeCad::sketchConnectionTolerance();
    QVector<SketchSegment> segments;
    for (const SketchSegment &segment : sketch.segments)
        if (pointDistance(segment.first, pointDragPosition_) > tolerance && pointDistance(segment.second, pointDragPosition_) > tolerance)
            segments.append(segment);
    QVector<QPointF> points;
    for (const QPointF &p : snapCandidates(sketch))
        if (pointDistance(p, pointDragPosition_) > tolerance) points.append(p);
    if (originSnap_ && pointLength(pointDragPosition_) > tolerance) points.append(QPointF(0.0, 0.0));
    lastSnapExternal_ = false; lastSnapNote_.clear(); lastSnapCurve_ = -1;
    const auto &cache = sketchReferenceCache();
    if (geometrySnap_) { segments += cache.segments; points += snapCandidates(cache); }
    auto result = ForgeCad::snapSegments(raw, segments, points, geometrySnap_, gridSnap_, snapSpacing_, pickTolerance(10.0));
    if (geometrySnap_) {
        if (result.kind == SnapKind::None || result.kind == SnapKind::Nearest) {
            QPointF onCurve;
            if (nearestQuadrant(cache, raw, pickTolerance(10.0), onCurve)) result = {SnapKind::Endpoint,onCurve};
            else if (nearestCurvePoint(cache, raw, result.kind==SnapKind::Nearest ? pointDistance(raw,result.point) : pickTolerance(10.0), onCurve) >= 0)
                result = {SnapKind::Nearest,onCurve};
        }
        QVector<ConstraintRef> excluded;
        for (int i = 0; i < sketch.segments.size(); ++i)
            if (pointDistance(sketch.segments[i].first, pointDragPosition_) <= tolerance
                || pointDistance(sketch.segments[i].second, pointDragPosition_) <= tolerance) excluded.append({0,i,-1});
        for (int i = 0; i < sketch.curves.size(); ++i) {
            if (draggingControlPoint_ && i == draggingCurveIndex_) { excluded.append({1,i,-1}); continue; }
            for (const auto &p : sketch.curves[i].controlPoints)
                if (pointDistance(p, pointDragPosition_) <= tolerance) { excluded.append({1,i,-1}); break; }
        }
        const auto intersection = ForgeCad::snapIntersection(raw, sketch, cache, pickTolerance(10.0), excluded);
        if (intersection.found && (result.kind == SnapKind::None || result.kind == SnapKind::Nearest
            || pointDistance(raw, intersection.point) <= pointDistance(raw, result.point) + 1e-9)) {
            result = {SnapKind::Intersection, intersection.point};
            lastSnapExternal_ = intersection.firstExternal || intersection.secondExternal;
            lastSnapNote_ = QStringLiteral("× Intersezione");
        }
        if (result.kind != SnapKind::None) {
            for (const auto &segment : cache.segments)
                if (distanceToSegment(result.point,segment.first,segment.second) <= 1e-9) lastSnapExternal_ = true;
            for (const auto &curve : cache.curves) for (const auto &piece : ForgeCad::curveGeometry(curve))
                if (ForgeCad::Kernel::projectPoint(*piece.curve,{result.point.x(),result.point.y()},piece.range).distance <= 1e-9) lastSnapExternal_ = true;
        }
    }
    updateSnapReferenceNote(result);
    lastSnapKind_ = result.kind;
    lastSnapPoint_ = result.point;
    return result.point;
}

void CadViewport::dragSketchPoint(const QPointF &target) {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const QPointF delta = target - pointDragPosition_;
    if (pointLength(delta) <= 0.0) return;
    SketchObject &sketch = sketches_[activeSketch_];
    const SketchObject before = sketch;
    moveSketchPoint(sketch, -1, pointDragPosition_, delta, QPointF(qQNaN(), qQNaN()));
    // Il punto segue il cursore o la sua componente ammessa dai vincoli.
    const auto targets=targetsAt(sketch,target);
    if (!solveActiveDrag(targets,before)) {
        showStatus(QStringLiteral("Il punto e' bloccato dai vincoli."));
        return;
    }
    if(!targets.isEmpty())ForgeCad::refPoint(sketch,targets.first().point,pointDragPosition_);
    sceneBoundsDirty_ = true;
}

void CadViewport::dragSketchSegment(const QPointF &raw) {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    SketchObject &sketch = sketches_[activeSketch_];
    if (bodyDragSegment_ >= sketch.segments.size() || isLinkedSketchEntity(sketch, 0, bodyDragSegment_)) return;
    QPointF delta = raw - bodyDragLast_;
    if (!bodyDragMoved_ && pointLength(delta) < pickTolerance(3.0)) return;
    bodyDragMoved_ = true;
    const QPointF first = sketch.segments.at(bodyDragSegment_).first, second = sketch.segments.at(bodyDragSegment_).second;
    const QPointF nowhere(qQNaN(), qQNaN());
    const SketchObject before = sketch;
    moveSketchPoints(sketch,bodyDragSegment_,{first,second},delta,nowhere);
    QVector<ForgeCad::PointTarget> targets = targetsAt(sketch, first + delta);
    targets += targetsAt(sketch, second + delta);
    if (!solveActiveDrag(targets, before)) {
        showStatus(QStringLiteral("Il segmento e' bloccato dai vincoli."));
        return;
    }
    bodyDragLast_ = raw;
    sceneBoundsDirty_ = true;
}

bool CadViewport::isEditTool() const {
    return drawingTool_ == DrawingTool::Trim || drawingTool_ == DrawingTool::Extend || drawingTool_ == DrawingTool::Split
        || drawingTool_ == DrawingTool::Fillet || drawingTool_ == DrawingTool::Chamfer;
}

QString CadViewport::editToolLabel() const {
    switch (drawingTool_) {
    case DrawingTool::Trim: return QStringLiteral("✂ Taglia: clic sul tratto da togliere");
    case DrawingTool::Extend: return QStringLiteral("⇥ Estendi: clic vicino all'estremo");
    case DrawingTool::Split: return QStringLiteral("⌿ Spezza: clic nel punto");
    case DrawingTool::Fillet:
        return blendFirst_ >= 0 ? QStringLiteral("◜ Raccordo R = %1: secondo segmento").arg(sketchFilletRadius_)
                                : QStringLiteral("◜ Raccordo R = %1: spigolo o primo segmento").arg(sketchFilletRadius_);
    case DrawingTool::Chamfer:
        return blendFirst_ >= 0 ? QStringLiteral("◸ Smusso D = %1: secondo segmento").arg(sketchChamferDistance_)
                                : QStringLiteral("◸ Smusso D = %1: spigolo o primo segmento").arg(sketchChamferDistance_);
    default: return {};
    }
}

void CadViewport::applyEditTool(const QPointF &point) {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const SketchObject before = sketches_.at(activeSketch_);
    SketchObject edited = before;
    const SketchElementSelection hit = findSketchElement(point);
    if (before.divisionFor(hit.kind, hit.index)) {
        showStatus(QStringLiteral("Usa Dividi in parti uguali per modificare la divisione."));
        return;
    }
    QVector<ConstraintRef> refs;
    ForgeCad::SketchEditResult result;
    if (drawingTool_ == DrawingTool::Fillet || drawingTool_ == DrawingTool::Chamfer) {
        const bool chamfer = drawingTool_ == DrawingTool::Chamfer;
        const double size = chamfer ? sketchChamferDistance_ : sketchFilletRadius_;
        int first = -1, second = -1;
        QPointF pickFirst, pickSecond;
        if (blendFirst_ < 0 && ForgeCad::sketchCornerAt(edited, point, pickTolerance(), first, pickFirst, second, pickSecond)) {
            refs = {{0, first, -1}, {0, second, -1}};
            result = ForgeCad::blendSketchSegments(edited, first, pickFirst, second, pickSecond, size, chamfer);
        } else if (hit.kind != 0) {
            showStatus(hit.kind < 0 ? QString() : QStringLiteral("Raccordo e smusso si fanno tra segmenti."));
            return;
        } else if (blendFirst_ < 0 || blendFirst_ == hit.index) {
            blendFirst_ = blendFirst_ == hit.index ? -1 : hit.index;
            blendFirstPick_ = point;
            update();
            return;
        } else {
            refs = {{0, blendFirst_, -1}, {0, hit.index, -1}};
            result = ForgeCad::blendSketchSegments(edited, blendFirst_, blendFirstPick_, hit.index, point, size, chamfer);
            blendFirst_ = -1;
        }
    } else {
        if (hit.kind < 0) return;
        refs = {{hit.kind, hit.index, -1}};
        if (isLinkedSketchEntity(edited, hit.kind, hit.index)) {
            const QString error = QStringLiteral("Il riferimento associativo si modifica dalla geometria sorgente.");
            showBuildDiagnostic(error, sketchDiagnostic(edited, refs, QStringLiteral("Riferimento associativo scelto.")));
            showStatus(error);
            return;
        }
        const ForgeCad::SketchEntity entity{hit.kind, hit.index};
        if (drawingTool_ == DrawingTool::Trim) result = ForgeCad::trimSketchEntity(edited, entity, point);
        else if (drawingTool_ == DrawingTool::Extend) result = ForgeCad::extendSketchEntity(edited, entity, point);
        else result = ForgeCad::splitSketchEntity(edited, entity, point, pickTolerance());
    }
    if (!result.error.isEmpty()) {
        showBuildDiagnostic(result.error, sketchDiagnostic(sketches_.at(activeSketch_), refs, QStringLiteral("Entità scelte per la modifica.")));
        showStatus(result.error);
        return;
    }
    recordUndo();
    for (CurveObject &curve : edited.curves) ForgeCad::recalculateCurve(curve, tessellationQuality_);
    sketches_[activeSketch_] = edited;
    remapSketchReferences(activeSketch_, result.segmentMap, result.curveMap, result.pointMap, &before);
    sketchSelections_.clear();
    selectedPoints_.clear();
    selectedConstraints_.clear();
    constraintHover_ = -1;
    sketchHover_ = findSketchElement(point);
    trimPreview_.clear();
    showStatus(QString());
    sketchEdited();
    if (!result.warning.isEmpty()) showStatus(result.warning);
}

void CadViewport::showStatus(const QString &message) {
    if (statusCallback_) statusCallback_(message);
}

void CadViewport::remapRevolutionAxes(int sketchIndex, const QVector<int> &segmentMap) {
    for (ExtrusionObject &body : extrusions_) {
        if (body.feature != BodyFeature::Revolution || body.sketchIndex != sketchIndex || body.revolveAxis < 0) continue;
        const int axis = segmentMap.value(body.revolveAxis, -1);
        body.revolveAxis = axis >= 0 ? axis : -3;
    }
}

void CadViewport::remapSketchReferences(int sketchIndex, const QVector<int> &segmentMap, const QVector<int> &curveMap,
                                        const ForgeCad::SketchPointRemap &points, const SketchObject *before) {
    if (!segmentMap.isEmpty()) remapRevolutionAxes(sketchIndex, segmentMap);
    const quint64 storyId = sketchIndex >= 0 && sketchIndex < sketches_.size() ? sketches_.at(sketchIndex).storyId : 0;
    const auto remap = [&](GeometryRef &ref) {
        if (!ForgeCad::isSketchRef(ref) || (ref.featureId ? ref.featureId != storyId : ref.index != sketchIndex)) return;
        ref.index = sketchIndex;
        if (ref.isSketchChain()) return ref.remapChain(segmentMap, curveMap);
        if (ref.element.element < 0 || (ref.element.kind != 0 && ref.element.kind != 1)) return;
        if (points.appliesTo(ref.element)) {
            const ConstraintRef target = points.destination(ref.element.point);
            if (target.element >= 0) ref.element = target;
            else ref.element.element = -1;
            return;
        }
        const auto &map = ref.element.kind == 0 ? segmentMap : curveMap;
        if (!map.isEmpty()) ref.element.element = map.value(ref.element.element, -1);
    };
    // L'ordine o la continuità del percorso intero possono cambiare anche
    // quando gli indici delle entità di schizzo restano validi.
    const bool bridgesOnly = before && segmentMap.isEmpty() && curveMap.isEmpty() && points.source.kind < 0;
    std::optional<ForgeCad::SpatialBridgeSketchPath> previousPath, updatedPath;
    if (!bridgesOnly)
        for (auto &sketch : sketches_)
            ForgeCad::visitSketchGeometryRefs(sketch, [&](GeometryRef &ref, auto, int) { remap(ref); });
    for (qsizetype i = 0; i < extrusions_.size(); ++i) {
        if (bridgesOnly && extrusions_.at(i).feature != BodyFeature::SpatialSketch) continue;
        auto &body = extrusions_[i];
        const auto remapBodyRef = [&](GeometryRef &ref, ForgeCad::GeometryRefFamily family, int slot) {
            if (family == ForgeCad::GeometryRefFamily::SpatialBridgeSources && ForgeCad::isSketchRef(ref)
                && (ref.featureId ? ref.featureId == storyId : ref.index == sketchIndex)) {
                auto &end = (*body.spatialSketch.entities[slot/2].bridge)[slot%2];
                if (before && ref.kind == 7 && ref.element.kind == -1) {
                    if (!previousPath) {
                        previousPath = ForgeCad::spatialBridgeSketchPath(*before);
                        updatedPath = ForgeCad::spatialBridgeSketchPath(sketches_.at(sketchIndex));
                    }
                    ForgeCad::remapWholeSketchBridgeEnd(end, *previousPath, *updatedPath, segmentMap, curveMap, points);
                    ref.index = sketchIndex;
                    return;
                }
                if (points.remapBridgeEnd(end)) {
                    ref.index = sketchIndex;
                    return;
                }
            }
            if (!bridgesOnly) remap(ref);
        };
        if (bridgesOnly) {
            ForgeCad::visitGeometryRefs(body, ForgeCad::GeometryRefFamily::SpatialBridgeSources, remapBodyRef);
            continue;
        }
        ForgeCad::visitGeometryRefs(body, remapBodyRef);
        if (body.pathSketch == sketchIndex) ForgeCad::remapSketchPathIndices(body.pathSegments, body.pathCurves, segmentMap, curveMap);
        for (auto &path : body.loftGuidePaths)
            if (path.sketch == sketchIndex) ForgeCad::remapSketchPathIndices(path.segments, path.curves, segmentMap, curveMap);
        if (body.feature == BodyFeature::Helix && body.helix.source == 0 && body.sketchIndex == sketchIndex
            && !curveMap.isEmpty() && body.helix.curve >= 0) {
            const int curve = curveMap.value(body.helix.curve, -1);
            body.helix.curve = curve >= 0 ? curve : std::numeric_limits<int>::max();
        }
    }
}

int CadViewport::segmentAt(const QPointF &point, int exclude ) const {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return -1;
    const SketchObject &sketch = sketches_.at(activeSketch_);
    for (int index = 0; index < sketch.segments.size(); ++index)
        if (index != exclude && distanceToSegment(point, sketch.segments.at(index).first, sketch.segments.at(index).second) <= 1e-9)
            return index;
    return -1;
}

void CadViewport::updateSnapReferenceNote(const ForgeCad::SnapResult &result) {
    const bool drawing = drawingTool_ != DrawingTool::Select && drawingTool_ != DrawingTool::Dimension;
    if (drawing) sketchReferenceHoverSource_ = {};
    if (!geometrySnap_ || !activeSketchObject() || result.kind==SnapKind::None) return;
    const auto &sketch=*activeSketchObject();const auto &cache=sketchReferenceCache();
    const double tolerance=ForgeCad::sketchConnectionTolerance();
    // Evidenzia la stessa entita' scelta per il vincolo, anche quando
    // il riferimento e' gia' nello schizzo come costruzione nascosta.
    const auto describe=[&](const ConstraintRef &ref,bool external) {
        const auto &geometry = external ? cache : sketch;
        if (drawing && sketchReferenceHoverSource_.kind < 0) {
            for (const auto &link : geometry.linkedReferences) {
                if (!link || link->source.kind < 3) continue;
                if (!std::any_of(link->entities.begin(), link->entities.end(), [&](const ConstraintRef &entity) {
                    return entity.kind == ref.kind && entity.element == ref.element;
                })) continue;
                sketchReferenceHoverKey_.clear(); // Quota ha una proiezione propria
                sketchReferenceHoverSource_ = link->source;
                sketchReferenceHoverGeometry_ = geometry;
                sketchReferenceHoverTarget_ = ref;
                sketchReferenceHoverContact_ = link->contact;
                break;
            }
        }
        return ForgeCad::describeRef(geometry,ref);
    };
    if (result.kind==SnapKind::Intersection) {
        const auto hit=ForgeCad::snapIntersection(result.point,sketch,cache,tolerance);
        if(hit.found) {
            lastSnapExternal_=hit.firstExternal || hit.secondExternal;
            const auto first = describe(hit.first, hit.firstExternal);
            lastSnapNote_=QStringLiteral("× Intersezione · %1 / %2").arg(first,describe(hit.second,hit.secondExternal));
        }
        return;
    }
    const auto a=ForgeCad::pointAttachment(result.point,sketch,cache,tolerance,originSnap_);
    if(a.target.kind<0)return;
    lastSnapExternal_=a.external || isLinkedSketchEntity(sketch,a.target.kind,a.target.element);
    if (a.target.kind==2 && a.target.element==0) {lastSnapExternal_=false;lastSnapNote_=QStringLiteral("✚ Origine");return;}
    const QString prefix=a.type==ConstraintType::Midpoint?QStringLiteral("◐ Punto medio"):
        a.type==ConstraintType::Quadrant?QStringLiteral("◆ Quadrante"):
        a.type==ConstraintType::PointOnCurve?QStringLiteral("∈ Su curva"):QStringLiteral("● Coincidente");
    lastSnapNote_=prefix+QStringLiteral(" · ")+describe(a.target,a.external);
}

QString CadViewport::snapLabelAt(SnapKind kind, const QPointF &point) const {
    if (!lastSnapNote_.isEmpty() && point == lastSnapPoint_ && kind == lastSnapKind_) return lastSnapNote_;
    return snapLabel(kind);
}

QString CadViewport::snapLabel(SnapKind kind) {
    switch (kind) {
    case SnapKind::Endpoint: return QStringLiteral("● Coincidente");
    case SnapKind::Midpoint: return QStringLiteral("◐ Punto medio");
    case SnapKind::Nearest: return QStringLiteral("∈ Su segmento");
    case SnapKind::Intersection: return QStringLiteral("× Intersezione");
    default: return {};
    }
}

CadViewport::LineInference CadViewport::inferLinePoint(const QPointF &raw) {
    LineInference result;
    result.point = snapPoint(raw);
    const SnapKind snap = lastSnapKind_;
    const int snapCurve = lastSnapCurve_;
    if (snap != SnapKind::None) result.labels.append(snapLabelAt(snap, result.point));
    if (snap == SnapKind::Nearest) result.reference = segmentAt(result.point);
    if (!hasPendingPoint_ || activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return result;
    const SketchObject &sketch = sketches_.at(activeSketch_);
    const QPointF start = pendingPoint_;
    auto project = [&](const QPointF &direction) {
        const double t = QPointF::dotProduct(result.point - start, direction);
        return start + t * direction;
    };
    if (constraintMode_ == 1 || constraintMode_ == 2) {
        result.point = constraintMode_ == 1 ? QPointF(result.point.x(), start.y()) : QPointF(start.x(), result.point.y());
        result.constraint = constraintMode_;
        result.labels = QStringList{constraintMode_ == 1 ? QStringLiteral("— Orizzontale") : QStringLiteral("| Verticale")};
    } else if (constraintMode_ == 0) {
        const QPointF delta = result.point - start;
        const double length = pointLength(delta);
        // Su un cerchio o un arco la direzione si combina con la curva
        // (punto comune esatto); su una spline il punto resta quello.
        const bool circleCurve = snap == SnapKind::Nearest && snapCurve >= 0 && snapCurve < sketch.curves.size()
            && (sketch.curves.at(snapCurve).tool == DrawingTool::Circle || sketch.curves.at(snapCurve).tool == DrawingTool::Arc);
        const bool pointSnap = lastSnapExternal_ || snap == SnapKind::Intersection || snap == SnapKind::Endpoint || snap == SnapKind::Midpoint
            || (snap == SnapKind::Nearest && snapCurve >= 0 && !circleCurve);
        if (length > 0.0) {
            // Direzioni candidate con il loro vincolo e segmento di riferimento.
            struct Candidate { QPointF direction; int constraint; int reference; };
            QVector<Candidate> candidates{{QPointF(1, 0), 1, -1}, {QPointF(0, 1), 2, -1}};
            const int attached = startReference_;
            for (int index = 0; index < sketch.segments.size(); ++index) {
                const QPointF d = sketch.segments.at(index).second - sketch.segments.at(index).first;
                const double l = pointLength(d);
                if (l <= ForgeCad::sketchConnectionTolerance()) continue;
                const QPointF u = d / l;
                if (index == attached) candidates.append({QPointF(-u.y(), u.x()), 3, index});
                candidates.append({u, 4, index});
            }
            if (geometrySnap_) {
                const auto &cache = sketchReferenceCache();
                for (int index = 0; index < cache.segments.size(); ++index) {
                    const auto &segment = cache.segments[index]; const QPointF d = segment.second - segment.first;
                    const double l = pointLength(d); if (l <= ForgeCad::sketchConnectionTolerance()) continue;
                    const QPointF u = d / l;
                    if (distanceToSegment(start, segment.first, segment.second) <= 1e-9)
                        candidates.append({QPointF(-u.y(), u.x()), 3, -2-index});
                    candidates.append({u, 4, -2-index});
                }
            }
            const QPointF u = delta / length;
            const double threshold = std::sin(4.0 * M_PI / 180.0);
            int best = -1;
            double bestSine = threshold;
            for (int k = 0; k < candidates.size(); ++k) {
                const double sine = std::abs(u.x() * candidates.at(k).direction.y() - u.y() * candidates.at(k).direction.x());
                // Orizzontale e verticale hanno la precedenza a pari scarto.
                if (sine < bestSine - 1e-12) {
                    bestSine = sine;
                    best = k;
                }
            }
            // Il punto agganciato resta quello: il vincolo di direzione solo se torna esatto.
            if (pointSnap && bestSine > 1e-9) best = -1;
            bool apply = best >= 0;
            QPointF curveTarget;
            if (best >= 0) {
                const Candidate &c = candidates.at(best);
                if (circleCurve) {
                    // Retta start + t d con il cerchio: la radice vicina al punto agganciato.
                    const CurveObject &curve = sketch.curves.at(snapCurve);
                    const QPointF center = curve.controlPoints.at(0);
                    const double r = pointDistance(center, curve.controlPoints.at(1));
                    const QPointF w = start - center;
                    const double b = QPointF::dotProduct(w, c.direction), cc = QPointF::dotProduct(w, w) - r * r;
                    const double disc = b * b - cc, now = QPointF::dotProduct(result.point - start, c.direction);
                    apply = false;
                    if (disc >= 0.0) {
                        const double root = std::sqrt(disc);
                        const double t = std::abs(-b + root - now) < std::abs(-b - root - now) ? -b + root : -b - root;
                        const QPointF p = start + t * c.direction;
                        if (pointDistance(p, result.point) <= pickTolerance(10.0)
                            && (curve.tool != DrawingTool::Arc || onArc(curve, std::atan2(p.y() - center.y(), p.x() - center.x())))) {
                            curveTarget = p;
                            apply = true;
                        }
                    }
                }
            }
            if (apply) {
                const Candidate &c = candidates.at(best);
                QPointF target = circleCurve ? curveTarget : project(c.direction);
                // Su un segmento: il punto comune alla direzione e al segmento.
                if (snap == SnapKind::Nearest && result.reference >= 0) {
                    const SketchSegment &on = sketch.segments.at(result.reference);
                    const QPointF e = on.second - on.first;
                    const double det = c.direction.x() * (-e.y()) - c.direction.y() * (-e.x());
                    if (std::abs(det) > 1e-12) {
                        const QPointF r = on.first - start;
                        const double t = (r.x() * (-e.y()) - r.y() * (-e.x())) / det;
                        const double s = (c.direction.x() * r.y() - c.direction.y() * r.x()) / det;
                        if (s >= 0.0 && s <= 1.0) {
                            target = start + t * c.direction;
                        } else {
                            result.labels.clear();
                            result.reference = -1;
                        }
                    }
                } else if (!pointSnap && !circleCurve) {
                    result.labels.clear();
                    result.reference = -1;
                }
                result.point = target;
                result.constraint = c.constraint;
                if (c.constraint >= 3) result.reference = c.reference;
                static const QStringList names = {QString(), QStringLiteral("— Orizzontale"), QStringLiteral("| Verticale"),
                                                  QStringLiteral("⟂ Perpendicolare"), QStringLiteral("∥ Parallelo")};
                QString label=names.at(c.constraint);
                if(c.reference<=-2) label+=QStringLiteral(" · ")+ForgeCad::describeRef(sketchReferenceCache(),{0,-2-c.reference,-1});
                result.labels.append(label);
            }
        }
    }
    // Quote: angolo e lunghezza fissati.
    const double currentLength = pointDistance(result.point, start);
    const double targetLength = lineLength_ > 0.0 ? lineLength_ : currentLength;
    if (lineAngle_ >= 0.0 && targetLength > 0.0) {
        const double radians = lineAngle_ * M_PI / 180.0;
        result.point = start + QPointF(std::cos(radians) * targetLength, std::sin(radians) * targetLength);
        result.labels = QStringList{QStringLiteral("∠ A = %1°").arg(lineAngle_)};
    }
    if (lineLength_ > 0.0) {
        QPointF direction = result.point - start;
        if (pointLength(direction) <= 0.0) direction = raw - start;
        if (pointLength(direction) > 0.0) result.point = start + direction / pointLength(direction) * lineLength_;
        result.labels.append(QStringLiteral("↔ L = %1").arg(lineLength_));
    }
    return result;
}

void CadViewport::recordCoincidences(SketchObject &sketch, int segment) {
    recordPointCoincidences(sketch, {0, segment, 0}, sketch.segments.at(segment).first);
    recordPointCoincidences(sketch, {0, segment, 1}, sketch.segments.at(segment).second);
}

void CadViewport::recordPointCoincidences(SketchObject &sketch, const ConstraintRef &here, const QPointF &snappedPoint) {
    const QPointF point = snappedPoint; // append dei riferimenti puo' riallocare segments/curves
    const double tolerance = ForgeCad::sketchConnectionTolerance();
    const SketchObject empty;
    const auto &cache=geometrySnap_?sketchReferenceCache():empty;
    auto attachment=ForgeCad::pointAttachment(point,sketch,cache,tolerance,geometrySnap_ && originSnap_,{here});
    if (!geometrySnap_ && attachment.type!=ConstraintType::Coincident) return;
    if (geometrySnap_ && attachment.priority>=3) {
        const auto intersection=ForgeCad::snapIntersection(point,sketch,cache,tolerance,{here});
        if (ForgeCad::constrainIntersection(sketch,here,intersection,cache,sketches_,extrusions_)) return;
    }
    if (attachment.target.kind<0) return;
    const auto target=ForgeCad::resolvePointAttachment(sketch,attachment,cache,sketches_,extrusions_);
    if (target.kind<0) return;
    for (const auto &c:sketch.geometricConstraints)
        if(c.type==attachment.type && ((c.first==here && c.second==target)
            || (c.type==ConstraintType::Coincident && c.first==target && c.second==here))) return;
    auto c=ForgeCad::makeConstraint(sketch,attachment.type,{here,target});
    c.value=attachment.value;
    sketch.geometricConstraints.append(c);
}

bool CadViewport::threePointArc(const QPointF &start, const QPointF &end, const QPointF &through, CurveObject &arc) {
    const QPointF b = end - start, c = through - start;
    const double scale = qMax(pointLength(b), pointLength(c));
    const double cross = b.x() * c.y() - b.y() * c.x();
    if (scale <= ForgeCad::sketchConnectionTolerance() || std::abs(cross) <= 1e-9 * scale * scale) return false;
    const double b2 = b.x() * b.x() + b.y() * b.y(), c2 = c.x() * c.x() + c.y() * c.y();
    const QPointF center = start + QPointF(c.y() * b2 - b.y() * c2, b.x() * c2 - c.x() * b2) / (2.0 * cross);
    arc.tool = DrawingTool::Arc;
    arc.controlPoints = cross < 0.0 ? QVector<QPointF>{center, start, end} : QVector<QPointF>{center, end, start};
    return true;
}

bool CadViewport::tangentArc(const QPointF &start, const QPointF &direction, const QPointF &end, CurveObject &arc, int *startPoint ) {
    const QPointF d = end - start, normal(-direction.y(), direction.x());
    const double length = pointLength(d), across = normal.x() * d.x() + normal.y() * d.y();
    if (length <= ForgeCad::sketchConnectionTolerance() || std::abs(across) <= 1e-9 * length) return false;
    const QPointF center = start + normal * (length * length / (2.0 * across));
    arc.tool = DrawingTool::Arc;
    arc.controlPoints = across > 0.0 ? QVector<QPointF>{center, start, end} : QVector<QPointF>{center, end, start};
    if (startPoint) *startPoint = across > 0.0 ? 1 : 2;
    return true;
}

QVector<CadViewport::TangentStart> CadViewport::tangentStartsAt(const QPointF &point) const {
    QVector<TangentStart> result;
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return result;
    const SketchObject &sketch = sketches_.at(activeSketch_);
    const double tolerance = ForgeCad::sketchConnectionTolerance();
    for (int index = 0; index < sketch.segments.size(); ++index) {
        const SketchSegment &s = sketch.segments.at(index);
        const double length = pointDistance(s.first, s.second);
        if (length <= tolerance) continue;
        if (pointDistance(s.first, point) <= tolerance) result.append({{0, index, -1}, (s.first - s.second) / length});
        else if (pointDistance(s.second, point) <= tolerance) result.append({{0, index, -1}, (s.second - s.first) / length});
    }
    for (int index = 0; index < sketch.curves.size(); ++index) {
        const CurveObject &c = sketch.curves.at(index);
        if (c.tool != DrawingTool::Arc || c.controlPoints.size() < 3) continue;
        const QPointF center = c.controlPoints.at(0);
        const QPointF r0 = c.controlPoints.at(1) - center, r1 = c.controlPoints.at(2) - center;
        const double l0 = pointLength(r0), l1 = pointLength(r1);
        if (l0 <= tolerance || l1 <= tolerance) continue;
        // L'arco gira in senso antiorario: all'inizio prosegue all'indietro (orario).
        if (pointDistance(c.controlPoints.at(1), point) <= tolerance) result.append({{1, index, -1}, QPointF(r0.y(), -r0.x()) / l0});
        else if (pointDistance(c.controlPoints.at(2), point) <= tolerance) result.append({{1, index, -1}, QPointF(-r1.y(), r1.x()) / l1});
    }
    return result;
}

CadViewport::TangentStart CadViewport::tangentStartFor(const QPointF &cursor) const {
    if (tangentStarts_.isEmpty() || curveControlPoints_.isEmpty()) return {};
    const QPointF toward = cursor - curveControlPoints_.first();
    int best = 0;
    double bestScore = -std::numeric_limits<double>::infinity();
    for (int k = 0; k < tangentStarts_.size(); ++k) {
        const QPointF &t = tangentStarts_.at(k).direction;
        const double score = (t.x() * toward.x() + t.y() * toward.y()) / qMax(pointLength(toward), 1e-300);
        if (score > bestScore) {
            bestScore = score;
            best = k;
        }
    }
    return tangentStarts_.at(best);
}

void CadViewport::finalizeDrawnArc() {
    const QVector<QPointF> points = curveControlPoints_;
    const bool tangent = drawingTool_ == DrawingTool::TangentArc;
    const TangentStart start = tangent ? tangentStartFor(points.value(1)) : TangentStart{};
    curveControlPoints_.clear();
    tangentStarts_.clear();
    hasPendingPoint_ = false;
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    CurveObject arc;
    const bool built = tangent ? start.entity.kind >= 0 && tangentArc(points.at(0), start.direction, points.at(1), arc)
                               : threePointArc(points.at(0), points.at(1), points.at(2), arc);
    if (!built) {
        showStatus(tangent ? QStringLiteral("Arco tangente: la fine sta sulla tangente (sarebbe un segmento)")
                           : QStringLiteral("Arco per tre punti: i punti sono allineati"));
        update();
        return;
    }
    ForgeCad::recalculateCurve(arc, tessellationQuality_);
    if (!arc.numericallyValid) {
        update();
        return;
    }
    const SketchObject before = sketches_.at(activeSketch_);
    recordUndo();
    SketchObject &sketch = sketches_[activeSketch_];
    sketch.curves.append(arc);
    const int created = sketch.curves.size() - 1;
    recordPointCoincidences(sketch, {1, created, 1}, arc.controlPoints.at(1));
    recordPointCoincidences(sketch, {1, created, 2}, arc.controlPoints.at(2));
    if (tangent)
        sketch.geometricConstraints.append(ForgeCad::makeConstraint(sketch, ConstraintType::Tangent, {{1, created, -1}, start.entity}));
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    sketchEdited();
    update();
}

void CadViewport::finalizeThreePointCircle() {
    if (!activeSketchObject() || curveControlPoints_.size()!=3) return;
    const auto points=curveControlPoints_;
    CurveObject circle;
    if (!threePointArc(points[0],points[1],points[2],circle)) {
        curveControlPoints_.removeLast();
        showStatus(QStringLiteral("Cerchio per tre punti: i punti devono essere distinti e non allineati"));
        update(); return;
    }
    circle.tool=DrawingTool::Circle;
    circle.controlPoints={circle.controlPoints[0],points[0]};
    ForgeCad::recalculateCurve(circle,tessellationQuality_);
    if (!circle.numericallyValid) return;
    const SketchObject before = sketches_.at(activeSketch_);
    recordUndo();
    auto &sketch=sketches_[activeSketch_];
    const int index=sketch.curves.size(); sketch.curves.append(circle);
    // Il centro e' calcolato: non e' uno dei tre riferimenti scelti dall'utente.
    recordPointCoincidences(sketch,{1,index,1},points[0]);
    // Gli altri punti notevoli scelti restano sulla circonferenza.
    for (int i=1;i<3;++i) {
        auto attachment=ForgeCad::pointAttachment(points[i],sketch,sketchReferenceCache(),
            ForgeCad::sketchConnectionTolerance(),originSnap_,{{1,index,-1}});
        if (!geometrySnap_ || attachment.type!=ConstraintType::Coincident || attachment.target.kind<0) continue;
        const auto target=ForgeCad::resolvePointAttachment(sketch,attachment,sketchReferenceCache(),sketches_,extrusions_);
        if (target.kind<0) continue;
        sketch.geometricConstraints.append(ForgeCad::makeConstraint(sketch,ConstraintType::PointOnCurve,{target,{1,index,-1}}));
    }
    curveControlPoints_.clear();hasPendingPoint_=false;
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    sketchEdited();
    update();
}

bool CadViewport::previewCurve(CurveObject &curve) const {
    if (!sketchMode_ || curveControlPoints_.isEmpty()) return false;
    curve.tool = drawingTool_;
    curve.controlPoints = curveControlPoints_;
    const QPointF cursor = cursorSketchPoint_;
    switch (drawingTool_) {
    case DrawingTool::Slot:
        if(curve.controlPoints.size()==1) {
            curve.tool=DrawingTool::Line;curve.controlPoints.append(cursor);curve.samples=curve.controlPoints;
            return pointDistance(curve.samples[0],cursor)>ForgeCad::sketchConnectionTolerance();
        }
        if(curve.controlPoints.size()!=2)return false;
        curve.controlPoints.append(cursor);break;
    case DrawingTool::Circle:
    case DrawingTool::Polygon:
        if (curve.controlPoints.size() != 1) return false;
        curve.controlPoints.append(cursor);
        curve.sides = polygonSides_;
        break;
    case DrawingTool::Arc:
        // Dopo il centro il cerchio del raggio, dopo l'inizio l'arco fino al cursore.
        if (curve.controlPoints.size() == 1) curve.tool = DrawingTool::Circle;
        else if (curve.controlPoints.size() != 2) return false;
        curve.controlPoints.append(cursor);
        break;
    case DrawingTool::Spline:
    case DrawingTool::Nurbs:
        if (pointDistance(curve.controlPoints.last(), cursor) > ForgeCad::sketchConnectionTolerance()) curve.controlPoints.append(cursor);
        if (curve.tool == DrawingTool::Spline) {
            ForgeCad::initializeTangentHandles(curve);
            ForgeCad::shapeSpline(curve, splineShapeOptions_);
        }
        break;
    case DrawingTool::ThreePointCircle:
    case DrawingTool::ThreePointArc:
    case DrawingTool::TangentArc: {
        // Prima dell'ultimo punto la corda fino al cursore, poi l'arco.
        const QPointF first = curve.controlPoints.first();
        const bool arc = drawingTool_ == DrawingTool::ThreePointArc || drawingTool_ == DrawingTool::ThreePointCircle
            ? curve.controlPoints.size() == 2 && threePointArc(first, curve.controlPoints.at(1), cursor, curve)
            : tangentArc(first, tangentStartFor(cursor).direction, cursor, curve);
        if (!arc) {
            curve.tool = DrawingTool::Line;
            curve.controlPoints = {first, curve.controlPoints.size() == 2 ? curve.controlPoints.at(1) : cursor};
            curve.samples = curve.controlPoints;
            return pointDistance(curve.samples.at(0), curve.samples.at(1)) > ForgeCad::sketchConnectionTolerance();
        }
        if (drawingTool_==DrawingTool::ThreePointCircle) {
            curve.tool=DrawingTool::Circle;
            curve.controlPoints={curve.controlPoints[0],first};
        }
        break;
    }
    case DrawingTool::Rectangle:
    case DrawingTool::CenterRectangle:
        if (curve.controlPoints.size() != 1) return false;
        curve.controlPoints.append(rectangleCorner(curve.controlPoints.first(), cursor));
        break;
    case DrawingTool::EllipseExtremes:
        if (curve.controlPoints.size() == 1) {
            curve.tool = DrawingTool::Line;
            curve.controlPoints.append(cursor);
            curve.samples = curve.controlPoints;
            return pointDistance(curve.samples.at(0), cursor) > ForgeCad::sketchConnectionTolerance();
        }
        if (curve.controlPoints.size() != 2) return false;
        curve = ForgeCad::ellipseFromExtremes(curve.controlPoints.at(0), curve.controlPoints.at(1), cursor);
        break;
    case DrawingTool::Ellipse:
        // Dopo il centro il cerchio del primo semiasse, poi l'ellisse fino al cursore.
        if (curve.controlPoints.size() == 1) {
            curve.tool = DrawingTool::Circle;
            curve.controlPoints.append(cursor);
        } else if (curve.controlPoints.size() == 2) {
            curve.controlPoints.append(ellipseMinorPoint(curve.controlPoints.at(0), curve.controlPoints.at(1), cursor));
        } else {
            return false;
        }
        break;
    default:
        return false;
    }
    ForgeCad::recalculateCurve(curve, tessellationQuality_);
    return curve.samples.size() >= 2;
}

QStringList CadViewport::previewMeasures() const {
    CurveObject curve;
    if (!previewCurve(curve)) return {};
    const QVector<QPointF> &p = curve.controlPoints;
    const auto number = [this](double value) { return ForgeCad::formatLength(value, 4, true, this); };
    switch (curve.tool) {
    case DrawingTool::Slot: {
        const QPointF axis=p[1]-p[0];const double length=pointLength(axis);
        const double width=2*std::abs(QPointF::dotProduct(p[2]-p[0],QPointF(-axis.y(),axis.x())))/length;
        return {QStringLiteral("Interasse = %1   Larghezza = %2   Lunghezza totale = %3")
            .arg(number(length),number(width),number(length+width))};
    }
    case DrawingTool::Circle: {
        const double r = pointDistance(p.at(0), p.at(1));
        return {QStringLiteral("R = %1   Ø = %2").arg(number(r), number(2.0 * r))};
    }
    case DrawingTool::Polygon: {
        const double r = pointDistance(p.at(0), p.at(1));
        return {QStringLiteral("R = %1   lato = %2   %3 lati").arg(number(r), number(2.0 * r * std::sin(M_PI / curve.sides))).arg(curve.sides)};
    }
    case DrawingTool::Rectangle:
    case DrawingTool::CenterRectangle: {
        const QPointF a = curve.tool == DrawingTool::Rectangle ? p.at(0) : 2.0 * p.at(0) - p.at(1);
        return {QStringLiteral("L = %1   H = %2").arg(number(std::abs(p.at(1).x() - a.x())), number(std::abs(p.at(1).y() - a.y()))),
                QStringLiteral("Maiusc: quadrato")};
    }
    case DrawingTool::EllipseExtremes: {
        QPointF center, first, second;
        if (!ForgeCad::ellipseAxes(curve, center, first, second)) return {};
        return {QStringLiteral("Primo asse = %1   Secondo asse = %2").arg(number(2.0 * pointLength(first)), number(2.0 * pointLength(second))),
                QStringLiteral("Quattro estremi quotabili e vincolabili; centro derivato")};
    }
    case DrawingTool::Ellipse: {
        const double angle = std::atan2(p.at(1).y() - p.at(0).y(), p.at(1).x() - p.at(0).x()) * 180.0 / M_PI;
        return {QStringLiteral("a = %1   b = %2   A = %3°").arg(number(pointDistance(p.at(0), p.at(1))), number(pointDistance(p.at(0), p.at(2))),
                                                               QString::number(angle, 'f', 2))};
    }
    case DrawingTool::Line:
        return {QStringLiteral("L = %1").arg(number(pointDistance(p.at(0), p.at(1))))};
    case DrawingTool::Arc: {
        const double r = pointDistance(p.at(0), p.at(1));
        const double a0 = std::atan2(p.at(1).y() - p.at(0).y(), p.at(1).x() - p.at(0).x());
        double a1 = std::atan2(p.at(2).y() - p.at(0).y(), p.at(2).x() - p.at(0).x());
        while (a1 <= a0) a1 += 2.0 * M_PI;
        const double sweep = a1 - a0;
        if (drawingTool_==DrawingTool::ThreePointArc)
            return {QStringLiteral("A = %1°   L = %2").arg(QString::number(sweep*180.0/M_PI,'f',2),number(r*sweep))};
        return {QStringLiteral("R = %1   A = %2°   L = %3").arg(number(r), QString::number(sweep * 180.0 / M_PI, 'f', 2), number(r * sweep))};
    }
    default: {
        double length = 0.0;
        try {
            for (const ForgeCad::Kernel::ProfileSegment &piece : ForgeCad::curveGeometry(curve))
                length += ForgeCad::Kernel::arcLength(*piece.curve, piece.range);
        } catch (const std::exception &) {
            return {};
        }
        QStringList result{QStringLiteral("L = %1   %2 punti").arg(number(length)).arg(curve.controlPoints.size())};
        if (curve.tool == DrawingTool::Nurbs && curve.controlPoints.size() < 4) result.append(QStringLiteral("NURBS: almeno 4 punti"));
        result.append(QStringLiteral("Invio o tasto destro per finire"));
        return result;
    }
    }
}

QString CadViewport::editEllipseDimension(int index) {
    const SketchObject &before = sketches_.at(activeSketch_);
    const CurveObject curve = before.curves.at(index);
    if (curve.controlPoints.size() < 3) return QStringLiteral("Ellisse non valida.");
    const QPointF center = curve.controlPoints.at(0);
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Quota dell'ellisse"));
    auto *form = new QFormLayout(&dialog);
    const auto spin = [&dialog](double value, double minimum, double maximum) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setDecimals(6);
        box->setRange(minimum, maximum);
        box->setValue(value);
        return box;
    };
    auto *first = spin(pointDistance(center, curve.controlPoints.at(1)), 1e-6, 1e6);
    auto *second = spin(pointDistance(center, curve.controlPoints.at(2)), 1e-6, 1e6);
    const QPointF axis = curve.controlPoints.at(1) - center;
    auto *angle = spin(std::atan2(axis.y(), axis.x()) * 180.0 / M_PI, -360.0, 360.0);
    angle->setSuffix(QStringLiteral(" \u00B0"));
    auto *centerX = spin(center.x(), -1e6, 1e6), *centerY = spin(center.y(), -1e6, 1e6);
    form->addRow(QStringLiteral("Primo semiasse:"), first);
    form->addRow(QStringLiteral("Secondo semiasse:"), second);
    form->addRow(QStringLiteral("Angolo del primo semiasse:"), angle);
    form->addRow(QStringLiteral("Centro X:"), centerX);
    form->addRow(QStringLiteral("Centro Y:"), centerY);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) return {};
    const QPointF newCenter(centerX->value(), centerY->value());
    const double radians = angle->value() * M_PI / 180.0;
    const QPointF u(std::cos(radians), std::sin(radians)), perpendicular(-u.y(), u.x());
    CurveObject changed = curve;
    changed.controlPoints[0] = newCenter;
    changed.controlPoints[1] = newCenter + first->value() * u;
    changed.controlPoints[2] = newCenter + second->value() * perpendicular;
    ForgeCad::recalculateCurve(changed, tessellationQuality_);
    if (!changed.numericallyValid) return QStringLiteral("Ellisse non valida.");
    const DocumentState snapshot = documentState();
    SketchObject &sketch = sketches_[activeSketch_];
    const SketchObject beforeEdit = sketch;
    // I punti coincidenti con il centro lo seguono.
    if (pointDistance(center, newCenter) > 0.0) moveSketchPoint(sketch, -1, center, newCenter - center, QPointF(qQNaN(), qQNaN()));
    sketch.curves[index] = changed;
    QString failure;
    if (!solveActive(curveTargets(sketch, index), beforeEdit, &failure)) return failure;
    ForgeCad::SketchPointRemap map;
    const auto firstIsMajor = [](const CurveObject &ellipse) {
        const auto &p = ellipse.controlPoints;
        const QPointF a = p[1] - p[0], b = p[2] - p[0];
        using namespace ForgeCad::Kernel;
        return norm(Vec2(a.x(), a.y())) >= norm(Vec2(b.x(), b.y()));
    };
    if (firstIsMajor(curve) != firstIsMajor(sketch.curves.at(index))) {
        // La parametrizzazione analitica inizia sul semiasse maggiore.
        // Conservare la fase rispetto agli assi scelti nello schizzo.
        const double turn = ForgeCad::Kernel::kTwoPi;
        const double start = firstIsMajor(curve) ? .25 * turn : .75 * turn;
        map.source = {1, index};
        for (int i = 0; i < curve.controlPoints.size(); ++i) map.points.append({1, index, i});
        map.pathEdited = map.sourcePeriodic = true;
        map.sourceKnots = {0., turn};
        map.path.append({map.source, {start, start + turn}, {}, false});
    }
    remapSketchReferences(activeSketch_, {}, {}, map, &beforeEdit);
    history_.record(snapshot);
    sketchEdited();
    return {};
}

QString CadViewport::editCurveDimension(int index) {
    if (activeSketchObject() && isLinkedSketchEntity(*activeSketchObject(), 1, index))
        return QStringLiteral("Modifica la curva nella geometria sorgente del riferimento associativo.");
    if (!sketchMode_ || activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return QStringLiteral("Entra in modalita' schizzo.");
    const SketchObject &before = sketches_.at(activeSketch_);
    if (index < 0 || index >= before.curves.size()) return QStringLiteral("Seleziona prima un cerchio, un arco o un poligono.");
    const CurveObject curve = before.curves.at(index);
    if (curve.tool == DrawingTool::EllipseExtremes) {
        sketchSelections_.clear();
        selectedPoints_.clear();
        beginDimensionTool();
        return QStringLiteral("Ellisse per estremi: scegli uno dei quattro estremi e un riferimento, poi posiziona la quota. "
                              "Per i vincoli: Selezione, Ctrl+clic sugli estremi, poi Vincoli.");
    }
    if (curve.tool == DrawingTool::Ellipse) return editEllipseDimension(index);
    const bool circle = curve.tool == DrawingTool::Circle, arc = curve.tool == DrawingTool::Arc, polygon = curve.tool == DrawingTool::Polygon;
    if (!(circle || arc || polygon) || curve.controlPoints.size() < (arc ? 3 : 2))
        return QStringLiteral("La quota si modifica su segmenti, cerchi, archi e poligoni.");
    const QPointF center = curve.controlPoints.at(0);
    const double radius = pointDistance(center, curve.controlPoints.at(1));
    QDialog dialog(this);
    dialog.setWindowTitle(circle ? QStringLiteral("Quota del cerchio") : arc ? QStringLiteral("Quota dell'arco") : QStringLiteral("Quota del poligono"));
    auto *form = new QFormLayout(&dialog);
    const auto makeBox = [&dialog](double value, double minimum) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setDecimals(6);
        box->setRange(minimum, 100000.0);
        box->setValue(value);
        return box;
    };
    auto *radiusBox = makeBox(radius, 1e-6);
    auto *diameterBox = makeBox(2.0 * radius, 2e-6);
    auto *centerX = makeBox(center.x(), -100000.0), *centerY = makeBox(center.y(), -100000.0);
    // Raggio e diametro legati.
    connect(radiusBox, &QDoubleSpinBox::valueChanged, &dialog, [diameterBox](double value) {
        const QSignalBlocker blocker(diameterBox);
        diameterBox->setValue(2.0 * value);
    });
    connect(diameterBox, &QDoubleSpinBox::valueChanged, &dialog, [radiusBox](double value) {
        const QSignalBlocker blocker(radiusBox);
        radiusBox->setValue(0.5 * value);
    });
    form->addRow(polygon ? QStringLiteral("Raggio (circoscritto):") : QStringLiteral("Raggio:"), radiusBox);
    form->addRow(QStringLiteral("Diametro:"), diameterBox);
    QSpinBox *sidesBox = nullptr;
    if (polygon) {
        sidesBox = new QSpinBox(&dialog);
        sidesBox->setRange(3, 64);
        sidesBox->setValue(curve.sides);
        form->addRow(QStringLiteral("Lati:"), sidesBox);
    }
    form->addRow(QStringLiteral("Centro X:"), centerX);
    form->addRow(QStringLiteral("Centro Y:"), centerY);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) return {};
    const QPointF newCenter(centerX->value(), centerY->value());
    const double newRadius = radiusBox->value();
    const DocumentState snapshot = documentState();
    SketchObject &sketch = sketches_[activeSketch_];
    const SketchObject beforeEdit = sketch;
    const QPointF nowhere(qQNaN(), qQNaN());
    // Prima il centro (con i punti coincidenti), poi i punti sulla curva
    // alla nuova distanza, nella stessa direzione di prima.
    moveSketchPoint(sketch, -1, center, newCenter - center, nowhere);
    for (int k = 1; k < curve.controlPoints.size(); ++k) {
        const QPointF old = curve.controlPoints.at(k);
        const QPointF moved = old + (newCenter - center);  // dove l'ha portato lo spostamento del centro
        const QPointF current = sketch.curves.at(index).controlPoints.at(k);
        const QPointF direction = old - center;
        const double length = pointLength(direction);
        if (length <= 0.0) continue;
        const QPointF target = newCenter + direction * (newRadius / length);
        // Se il punto non e' stato trascinato dal centro, si parte dalla sua posizione.
        const QPointF from = pointDistance(current, moved) <= ForgeCad::sketchConnectionTolerance() ? moved : current;
        moveSketchPoint(sketch, -1, from, target - from, newCenter);
        sketch.curves[index].controlPoints[k] = target;
    }
    if (polygon && sidesBox) sketch.curves[index].sides = sidesBox->value();
    for (CurveObject &c : sketch.curves) ForgeCad::recalculateCurve(c, tessellationQuality_);
    // Le quote del raggio seguono il valore scelto; il resto dello schizzo si adatta.
    syncCurveDimensions(sketch, index);
    QString failure;
    if (!solveActive(curveTargets(sketch, index), beforeEdit, &failure)) return failure;
    remapSketchReferences(activeSketch_, {}, {}, {}, &beforeEdit);
    history_.record(snapshot);
    sketchEdited();
    return {};
}

void CadViewport::showSketchSolveFailure(const SketchObject &sketch, const ForgeCad::SolveResult &result,
                                         const QVector<ForgeCad::PointTarget> &targets, const SketchConstraint *edited) {
    if (!result.diagnosticContext.isEmpty() || !result.diagnosticRefs.isEmpty()) {
        showBuildDiagnostic(result.error, sketchDiagnostic(sketch, result.diagnosticRefs, result.diagnosticContext));
        return;
    }
    if (!targets.isEmpty()) {
        auto diagnostic = sketchDiagnostic(sketch, {}, {}, targets);
        if (!diagnostic.paths.isEmpty())
            diagnostic.context = QStringLiteral("Posizioni richieste per la modifica dello schizzo.");
        showBuildDiagnostic(result.error, diagnostic);
        return;
    }
    if (edited) {
        const QString context = QStringLiteral("Riferimenti del vincolo richiesto (%1).").arg(ForgeCad::constraintName(edited->type));
        showBuildDiagnostic(result.error, sketchDiagnostic(sketch, {edited->first, edited->second, edited->third}, context));
        return;
    }
    showBuildDiagnostic(result.error, {});
}

bool CadViewport::solveActive(const QVector<ForgeCad::PointTarget> &targets, const SketchObject &before, QString *error,
                             int editedConstraint, bool curvesSampled) {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return false;
    SketchObject &sketch = sketches_[activeSketch_];
    ForgeCad::refreshLinkedSketchReferences(sketch, sketches_, extrusions_);
    const ForgeCad::SolveResult result = ForgeCad::solveSketch(sketch, targets);
    analysisDirty_ = true;
    if (!result.ok) {
        const auto *edited = editedConstraint >= 0 && editedConstraint < sketch.geometricConstraints.size()
            ? &sketch.geometricConstraints.at(editedConstraint) : nullptr;
        showSketchSolveFailure(sketch, result, targets, edited);
        sketch = before;
        if (error) *error = result.error;
    } else clearBuildDiagnostic();
    for (int i = 0; i < sketch.curves.size(); ++i) {
        // Il primo solve della quota ha appena campionato la curva. Il
        // secondo conserva la verifica completa anche se non deve spostarla.
        const auto &curve = sketch.curves.at(i);
        if (curvesSampled && i < before.curves.size() && curve.tool == DrawingTool::Circle
            && before.curves.at(i).tool == DrawingTool::Circle
            && curve.controlPoints.size() == before.curves.at(i).controlPoints.size()
            && std::equal(curve.controlPoints.cbegin(), curve.controlPoints.cend(),
                          before.curves.at(i).controlPoints.cbegin(), [](QPointF a, QPointF b) {
                              return a.x() == b.x() && a.y() == b.y();
                          })) continue;
        ForgeCad::recalculateCurve(sketch.curves[i], tessellationQuality_);
    }
    return result.ok;
}

bool CadViewport::solveActiveDrag(const QVector<ForgeCad::PointTarget> &targets,const SketchObject &before,const QVector<ForgeCad::PointTarget> &anchors) {
    auto &sketch=sketches_[activeSketch_];
    ForgeCad::refreshLinkedSketchReferences(sketch, sketches_, extrusions_);
    const auto seed=sketch;auto work=seed;
    auto exact=targets;exact+=anchors;
    const auto requested = ForgeCad::solveSketch(work, exact);
    auto result = requested;
    if (!requested.ok) {
        work = seed;
        result = ForgeCad::solveSketch(work, anchors);
        showSketchSolveFailure(before, result.ok ? requested : result, targets);
    } else clearBuildDiagnostic();
    analysisDirty_=true;
    if(!result.ok){sketch=before;return false;}
    const auto changed=[&]{
        for(int i=0;i<work.segments.size();++i)if(pointDistance(work.segments[i].first,before.segments[i].first)>1e-12||pointDistance(work.segments[i].second,before.segments[i].second)>1e-12)return true;
        for(int i=0;i<work.curves.size();++i){const auto &a=work.curves[i],&b=before.curves[i];if(a.controlPoints.size()!=b.controlPoints.size() || a.tangentHandles.size()!=b.tangentHandles.size())return true;for(int k=0;k<a.controlPoints.size();++k)if(pointDistance(a.controlPoints[k],b.controlPoints[k])>1e-12)return true;for(int k=0;k<a.tangentHandles.size();++k)if(pointDistance(a.tangentHandles[k].first,b.tangentHandles[k].first)>1e-12||pointDistance(a.tangentHandles[k].second,b.tangentHandles[k].second)>1e-12)return true;}
        return false;
    };
    if(changed()){
        if (!dragRecorded_) {
            history_.record(dragSnapshot_);
            // Undo ha acquisito il documento con le cache inutilizzate potate.
            // Per il rilascio serve invece lo schizzo con gli indici vivi del gesto.
            if (activeSketch_ < dragSnapshot_.sketches.size()) dragSnapshot_.sketches[activeSketch_] = before;
            dragRecorded_ = true;
        }
        if(sketchMode_)deferredSketches_.insert(activeSketch_);
    }
    sketch=std::move(work);
    for(auto &curve:sketch.curves)ForgeCad::recalculateCurve(curve,tessellationQuality_);
    sceneBoundsDirty_=true;return true;
}

QVector<ForgeCad::PointTarget> CadViewport::targetsAt(const SketchObject &sketch, const QPointF &position) {
    QVector<ForgeCad::PointTarget> targets;
    const double tolerance = ForgeCad::sketchConnectionTolerance();
    for (int i = 0; i < sketch.segments.size(); ++i) {
        if (sketch.isDivisionPart(0, i)) continue;
        if (pointDistance(sketch.segments.at(i).first, position) <= tolerance) targets.append({{0, i, 0}, position});
        if (pointDistance(sketch.segments.at(i).second, position) <= tolerance) targets.append({{0, i, 1}, position});
    }
    for (int c = 0; c < sketch.curves.size(); ++c) {
        if (sketch.isDivisionPart(1, c)) continue;
        for (int k = 0; k < sketch.curves.at(c).controlPoints.size(); ++k)
            if ((sketch.curves.at(c).tool!=DrawingTool::Circle||k==0)&&pointDistance(sketch.curves.at(c).controlPoints.at(k), position) <= tolerance) targets.append({{1, c, k}, position});
    }
    return targets;
}

QVector<ForgeCad::PointTarget> CadViewport::curveTargets(const SketchObject &sketch, int curve) {
    QVector<ForgeCad::PointTarget> targets;
    for (int k = 0; k < sketch.curves.at(curve).controlPoints.size(); ++k) targets.append({{1, curve, k}, sketch.curves.at(curve).controlPoints.at(k)});
    return targets;
}

void CadViewport::syncCurveDimensions(SketchObject &sketch, int curve) {
    for (SketchConstraint &c : sketch.geometricConstraints)
        if ((c.type == ConstraintType::Radius || c.type == ConstraintType::Diameter) && c.first.kind == 1 && c.first.element == curve)
            c.value = ForgeCad::currentMeasure(sketch, c);
}

QString CadViewport::dimensionText(const SketchConstraint &c) const {
    auto number = [](double v) {
        QString text = QString::number(v, 'f', 3);
        while (text.contains(QLatin1Char('.')) && (text.endsWith(QLatin1Char('0')) || text.endsWith(QLatin1Char('.')))) text.chop(1);
        return text;
    };
    switch (c.type) {
    case ConstraintType::Radius:
    case ConstraintType::AxisRadius: return QStringLiteral("R") + ForgeCad::formatLength(c.value, 3, true, this);
    case ConstraintType::Diameter:
    case ConstraintType::AxisDiameter: return QStringLiteral("\u2300") + ForgeCad::formatLength(c.value, 3, true, this);
    case ConstraintType::Angle: return number(std::fabs(c.value)) + QStringLiteral("\u00B0");
    default: return ForgeCad::formatLength(c.value, 3, true, this);
    }
}

QPolygonF CadViewport::arrowHead(const QPointF &tip, const QPointF &from) {
    const QPointF d = from - tip;
    const double l = pointLength(d);
    if (l <= 0.0) return {};
    const QPointF u = d / l, n(-u.y(), u.x());
    const double length = 9.0, half = 3.0;
    return QPolygonF({tip, tip + length * u + half * n, tip + length * u - half * n});
}

CadViewport::OffsetDimensionMeasurement &CadViewport::offsetDimensionMeasurement(const SketchObject &sketch, int index) const {
    auto &cache = offsetDimensionCache_;
    const double accuracy = ForgeCad::Kernel::linearResolution();
    // Own the implicitly shared vectors so an edit detaches them and the
    // old storage cannot be reused as a cache key.
    if (cache.segments.constData() != sketch.segments.constData()
        || cache.curves.constData() != sketch.curves.constData()
        || cache.constraints.constData() != sketch.geometricConstraints.constData()
        || cache.accuracy != accuracy) {
        cache = {sketch.segments, sketch.curves, sketch.geometricConstraints, {}, accuracy};
    }
    auto found = cache.measurements.find(index);
    if (found == cache.measurements.end()) {
        OffsetDimensionMeasurement measurement;
        const auto &constraint = sketch.geometricConstraints.at(index);
        measurement.hasPoints = ForgeCad::dimensionPoints(sketch, constraint, measurement.source, measurement.result);
        found = cache.measurements.insert(index, measurement);
    }
    return found.value();
}

bool CadViewport::dimensionGraphic(const SketchObject &sketch, int index, DimensionGraphic &g) const {
    const auto &constraint = sketch.geometricConstraints.at(index);
    const auto *offset = constraint.type == ConstraintType::Offset ? &offsetDimensionMeasurement(sketch, index) : nullptr;
    return dimensionGraphic(sketch, constraint, g, offset);
}

bool CadViewport::dimensionGraphic(const SketchObject &sketch, const SketchConstraint &c, DimensionGraphic &g,
                                   const OffsetDimensionMeasurement *offset) const {
    if (!ForgeCad::isDimension(c.type)) return false;
    const double px = double(camera_.zoom_) / double(qMax(1, height()));  // unita' dello schizzo per pixel
    const auto screen = [&](const QPointF &p) { return projectWorldPoint(mapSketchPoint(p, sketch)); };
    const QFontMetricsF metrics(uiFont(9, QFont::DemiBold));
    g.text = dimensionText(c);
    const double textWidth = metrics.horizontalAdvance(g.text), textHeight = metrics.height();
    const auto readable = [](double degrees) {
        while (degrees > 90.0) degrees -= 180.0;
        while (degrees <= -90.0) degrees += 180.0;
        return degrees;
    };
    const auto finishText = [&](const QPointF &center, double degrees) {
        g.textCenter = center;
        g.textAngle = degrees;
        const double a = degrees * M_PI / 180.0;
        const QPointF u(std::cos(a), std::sin(a)), n(-u.y(), u.x());
        const double hw = 0.5 * textWidth + 3.0, hh = 0.5 * textHeight + 1.0;
        g.textBox = QPolygonF({center - hw * u - hh * n, center + hw * u - hh * n, center + hw * u + hh * n, center - hw * u + hh * n});
    };
    using T = ConstraintType;
    const bool horizontal = c.type == T::HorizontalDistance || c.type == T::MaximumHorizontalDistance
        || c.type == T::MinimumHorizontalDistance;
    const bool projected = horizontal || c.type == T::VerticalDistance || c.type == T::MaximumVerticalDistance
        || c.type == T::MinimumVerticalDistance;
    if (circularExtremumDimension(c.type) || c.type == T::Offset || c.type == T::Distance
        || c.type == T::AxisRadius || c.type == T::AxisDiameter || projected) {
        QPointF p, q;
        if (offset) {
            if (!offset->hasPoints) return false;
            p = offset->source;
            q = offset->result;
        } else if (!ForgeCad::dimensionPoints(sketch, c, p, q)) {
            return false;
        }
        // Quote orizzontali e verticali: la linea di misura e' lungo X (o Y)
        // dello schizzo, le linee di riferimento perpendicolari a lei.
        QPointF u, n;
        double length = 0.0;
        if (projected) {
            const double d = horizontal ? q.x() - p.x() : q.y() - p.y();
            length = std::fabs(d);
            const double s = d >= 0.0 ? 1.0 : -1.0;
            u = horizontal ? QPointF(s, 0.0) : QPointF(0.0, s);
        } else {
            length = pointDistance(p, q);
            u = length > 1e-12 ? (q - p) / length : QPointF(1.0, 0.0);
        }
        const bool coincident = length <= 1e-12;
        if (coincident && !minimumCircularDimension(c.type)) return false;
        n = QPointF(-u.y(), u.x());
        const auto along = [](const QPointF &a, const QPointF &b) { return a.x() * b.x() + a.y() * b.y(); };
        // Livello della linea di misura lungo n (dall'origine dello schizzo) e posizione del testo.
        const double lp = along(p, n), lq = along(q, n);
        double level = std::max(lp, lq) + 30.0 * px, slide = 0.5;
        if (!c.placed) {
            // Di default la quota sta fuori: dalla parte opposta al centro dello schizzo.
            QPointF center;
            int count = 0;
            for (const SketchSegment &segment : sketch.segments) center += segment.first + segment.second, count += 2;
            for (const CurveObject &curve : sketch.curves)
                for (const QPointF &point : curve.controlPoints) center += point, ++count;
            if (count > 0) center /= double(count);
            const QPointF away = 0.5 * (p + q) - center;
            if (along(away, n) < 0.0) level = std::min(lp, lq) - 30.0 * px;
        } else {
            level = along(c.placement, n);
            if (!coincident) slide = along(c.placement - p, u) / length;
        }
        const QPointF p2 = p + (level - lp) * n, q2 = q + (level - lq) * n;
        // Linee di riferimento: dal punto (con un piccolo stacco) a poco oltre la linea di misura.
        const auto extensionLine = [&](const QPointF &from, const QPointF &to, double gap) {
            const double side = gap >= 0.0 ? 1.0 : -1.0;
            if (std::fabs(gap) > 3.0 * px) g.lines.moveTo(screen(from + side * 3.0 * px * n));
            else g.lines.moveTo(screen(from));
            g.lines.lineTo(screen(to + side * 6.0 * px * n));
        };
        extensionLine(p, p2, level - lp);
        if (!coincident || pointDistance(p, q) > 1e-12) extensionLine(q, q2, level - lq);
        if (coincident) {
            // Le frecce convergono sullo stesso punto. Il testo resta trascinabile.
            const QPointF tip = screen(p2), direction = screen(p2 + px * u) - tip;
            const QPointF out = direction / std::max(pointLength(direction), 1e-9);
            g.lines.moveTo(tip - 16.0 * out);
            g.lines.lineTo(tip + 16.0 * out);
            g.arrows << arrowHead(tip, tip - out) << arrowHead(tip, tip + out);
            const QPointF text = c.placed ? screen(c.placement) : tip;
            finishText(text + QPointF(0.0, -0.5 * textHeight - 2.0), 0.0);
            return true;
        }
        const QPointF sp = screen(p2), sq = screen(q2);
        const QPointF textAlong = p2 + slide * (q2 - p2);
        const double screenLength = pointDistance(sp, sq);
        // Linea di misura con le frecce dentro; se non c'e' spazio le frecce stanno fuori.
        if (screenLength >= 26.0) {
            g.lines.moveTo(sp);
            g.lines.lineTo(sq);
            g.arrows << arrowHead(sp, sq) << arrowHead(sq, sp);
        } else {
            const QPointF out = (sq - sp) / std::max(screenLength, 1e-9);
            g.lines.moveTo(sp - 16.0 * out);
            g.lines.lineTo(sq + 16.0 * out);
            g.arrows << arrowHead(sp, sp - out) << arrowHead(sq, sq + out);
        }
        // Testo fuori dagli estremi: la linea di misura arriva fino a li'.
        if (slide < 0.0 || slide > 1.0) {
            g.lines.moveTo(slide < 0.0 ? sp : sq);
            g.lines.lineTo(screen(textAlong));
        }
        const QPointF direction = sq - sp;
        const double degrees = readable(std::atan2(direction.y(), direction.x()) * 180.0 / M_PI);
        const double a = degrees * M_PI / 180.0;
        const QPointF up(std::sin(a), -std::cos(a));  // perpendicolare al testo, verso l'alto del testo
        finishText(screen(textAlong) + up * (0.5 * textHeight + 2.0), degrees);
        return true;
    }
    if (c.type == ConstraintType::Radius || c.type == ConstraintType::Diameter) {
        QPointF center;
        double radius;
        if (!ForgeCad::circleOf(sketch, c.first, center, radius) || radius <= 0.0) return false;
        double angle = M_PI / 4.0, reach = radius + 26.0 * px;
        if (c.placed && pointDistance(c.placement, center) > 0.0) {
            angle = std::atan2(c.placement.y() - center.y(), c.placement.x() - center.x());
            reach = std::max(pointDistance(c.placement, center), radius + 10.0 * px);
        } else {
            const CurveObject &curve = sketch.curves.at(c.first.element);
            if (curve.tool == DrawingTool::Arc && curve.controlPoints.size() >= 3) {
                const QPointF a0 = curve.controlPoints.at(1) - center, a1 = curve.controlPoints.at(2) - center;
                double from = std::atan2(a0.y(), a0.x()), to = std::atan2(a1.y(), a1.x());
                while (to <= from) to += 2.0 * M_PI;
                angle = 0.5 * (from + to);
            }
        }
        const QPointF u(std::cos(angle), std::sin(angle));
        const QPointF onCircle = center + radius * u, end = center + reach * u;
        if (c.type == ConstraintType::Radius) {
            g.lines.moveTo(screen(center));
            g.lines.lineTo(screen(end));
            g.arrows << arrowHead(screen(onCircle), screen(center));
        } else {
            const QPointF opposite = center - radius * u;
            g.lines.moveTo(screen(opposite));
            g.lines.lineTo(screen(end));
            g.arrows << arrowHead(screen(onCircle), screen(center)) << arrowHead(screen(opposite), screen(center));
        }
        // Testo in orizzontale dopo il richiamo, dalla parte in cui va la linea.
        const QPointF tail = screen(end), inside = screen(center);
        const double sideX = tail.x() >= inside.x() ? 1.0 : -1.0;
        g.lines.lineTo(tail + QPointF(sideX * (textWidth + 6.0), 0.0));
        finishText(tail + QPointF(sideX * (0.5 * textWidth + 3.0), -(0.5 * textHeight + 1.0)), 0.0);
        return true;
    }
    // Angolo: arco tra le due rette attorno al loro punto comune, dalla prima
    // direzione (nel settore della quota) per il valore del vincolo (con segno).
    QPointF p0, p1, q0, q1, vertex, d1, d2;
    if (!ForgeCad::constraintLines(sketch, c, p0, p1, q0, q1) || !ForgeCad::angleDirections(sketch, c, vertex, d1, d2)) return false;
    const double a1 = std::atan2(d1.y(), d1.x()), sweep = c.value * M_PI / 180.0;
    double radius = 40.0 * px;
    if (c.placed && pointDistance(c.placement, vertex) > 0.0) radius = pointDistance(c.placement, vertex);
    const int steps = 48;
    QPointF previous;
    for (int k = 0; k <= steps; ++k) {
        const double a = a1 + sweep * k / steps;
        const QPointF point = screen(vertex + radius * QPointF(std::cos(a), std::sin(a)));
        if (k == 0) g.lines.moveTo(point);
        else g.lines.lineTo(point);
        previous = point;
    }
    const QPointF start = screen(vertex + radius * QPointF(std::cos(a1), std::sin(a1)));
    const QPointF startNext = screen(vertex + radius * QPointF(std::cos(a1 + sweep / steps), std::sin(a1 + sweep / steps)));
    const QPointF endPrev = screen(vertex + radius * QPointF(std::cos(a1 + sweep * (steps - 1) / steps), std::sin(a1 + sweep * (steps - 1) / steps)));
    g.arrows << arrowHead(start, startNext) << arrowHead(previous, endPrev);
    // Linee di riferimento lungo le rette, dove l'arco va oltre i segmenti.
    const auto extension = [&](const QPointF &a, const QPointF &b, double direction) {
        const QPointF u(std::cos(direction), std::sin(direction));
        const double ta = (a - vertex).x() * u.x() + (a - vertex).y() * u.y(), tb = (b - vertex).x() * u.x() + (b - vertex).y() * u.y();
        // Settore dalla parte opposta al segmento: la linea parte dal vertice.
        const double near = std::max(0.0, std::min(ta, tb)), far = std::max(0.0, std::max(ta, tb));
        if (radius > far) {
            g.lines.moveTo(screen(vertex + (far + 3.0 * px) * u));
            g.lines.lineTo(screen(vertex + (radius + 6.0 * px) * u));
        } else if (radius < near) {
            g.lines.moveTo(screen(vertex + (near - 3.0 * px) * u));
            g.lines.lineTo(screen(vertex + (radius - 6.0 * px) * u));
        }
    };
    if ((c.first.kind == 1 && isHandlePoint(c.first.point)) || (c.second.kind == 1 && isHandlePoint(c.second.point))) {
        for (double angle : {a1, a1 + sweep}) {
            const QPointF direction(std::cos(angle), std::sin(angle));
            g.lines.moveTo(screen(vertex + 3.0 * px * direction));
            g.lines.lineTo(screen(vertex + (radius + 6.0 * px) * direction));
        }
    } else {
        if (c.first.kind != 2) extension(p0, p1, a1);
        if (c.second.kind != 2) extension(q0, q1, a1 + sweep);
    }
    const double middle = a1 + 0.5 * sweep;
    const QPointF mid = screen(vertex + radius * QPointF(std::cos(middle), std::sin(middle)));
    const QPointF outward = mid - screen(vertex);
    const QPointF shift = pointLength(outward) > 0.0 ? outward / pointLength(outward) : QPointF(0.0, -1.0);
    finishText(mid + shift * (0.5 * std::max(textWidth, textHeight) + 4.0), 0.0);
    return true;
}

int CadViewport::dimensionAt(const QPoint &position) const {
    const SketchObject *sketch = activeSketchObject();
    if (!sketch || !constraintsVisible_) return -1;
    for (int index = sketch->geometricConstraints.size() - 1; index >= 0; --index) {
        DimensionGraphic g;
        if (!dimensionGraphic(*sketch, index, g)) continue;
        if (g.textBox.containsPoint(QPointF(position), Qt::OddEvenFill)) return index;
        QPainterPathStroker stroker;
        stroker.setWidth(8.0);
        if (stroker.createStroke(g.lines).contains(QPointF(position))) return index;
    }
    return -1;
}

QVector<CadViewport::ConstraintGlyph> CadViewport::constraintGlyphs() const {
    return constraintGlyphs(nullptr);
}

QVector<CadViewport::ConstraintGlyph> CadViewport::constraintGlyphs(const QVector<bool> *dimensions) const {
    QVector<ConstraintGlyph> glyphs;
    const SketchObject *sketch = activeSketchObject();
    if (!sketch || !constraintsVisible_) return glyphs;
    const QFontMetricsF metrics(uiFont(8, QFont::DemiBold));
    QHash<QString, QSizeF> sizes;
    const auto anchors = ForgeCad::constraintAnchorGroups(*sketch);
    QHash<QPoint, int> stacked;  // quante etichette ci sono gia' accanto allo stesso punto
    for (int index = 0; index < sketch->geometricConstraints.size(); ++index) {
        const SketchConstraint &c = sketch->geometricConstraints.at(index);
        if (dimensions) {
            if (dimensions->value(index)) continue;
        } else if (ForgeCad::isDimension(c.type)) {
            DimensionGraphic dimension;
            if (dimensionGraphic(*sketch, index, dimension)) continue;
        }
        QString text = ForgeCad::constraintSymbol(c.type);
        if (c.type == ConstraintType::Pattern) text += QLatin1Char(' ') + ForgeCad::patternSummary(c.pattern);
        else if (c.type == ConstraintType::Angle) text += QStringLiteral(" %1\u00B0").arg(c.value, 0, 'f', 2);
        else if (ForgeCad::isDimension(c.type)) text += QLatin1Char(' ') + ForgeCad::formatLength(c.value, 3, true, this);
        for (const ForgeCad::ConstraintAnchor &anchor : anchors.at(index)) {
            const QPointF screen = projectWorldPoint(mapSketchPoint(anchor.point, *sketch));
            ConstraintGlyph glyph;
            glyph.constraint = index;
            if (c.type == ConstraintType::Coincident) {
                glyph.dot = true;
                glyph.rect = QRectF(screen - QPointF(4.0, 4.0), QSizeF(8.0, 8.0));
                glyphs.append(glyph);
                continue;
            }
            glyph.text = text;
            auto &size = sizes[text];
            if (!size.isValid()) size = QSizeF(metrics.horizontalAdvance(text) + 8.0, metrics.height() + 2.0);
            QPointF along(1.0, 0.0), side(0.0, -1.0);
            if (!anchor.onPoint && pointLength(anchor.direction) > 0.0) {
                const QPointF ahead = projectWorldPoint(mapSketchPoint(anchor.point + anchor.direction * (1.0 / pointLength(anchor.direction)), *sketch)) - screen;
                if (pointLength(ahead) > 1e-9) {
                    along = ahead / pointLength(ahead);
                    side = QPointF(along.y(), -along.x());
                    if (side.y() > 0.0) side = -side;  // le etichette sopra le entita'
                }
            }
            const QPoint key(qRound(screen.x() / 4.0), qRound(screen.y() / 4.0));
            const int k = stacked[key]++;
            const QPointF center = anchor.onPoint ? screen + QPointF(12.0 + 0.5 * size.width(), -12.0 - k * (size.height() + 2.0))
                                                  : screen + side * (4.0 + 0.5 * size.height()) + along * (k * (size.width() + 4.0));
            glyph.rect = QRectF(center - QPointF(0.5 * size.width(), 0.5 * size.height()), size);
            glyphs.append(glyph);
        }
    }
    return glyphs;
}

int CadViewport::constraintAt(const QPoint &position) const {
    const int dimension = dimensionAt(position);
    if (dimension >= 0) return dimension;
    const QVector<ConstraintGlyph> glyphs = constraintGlyphs();
    for (int k = glyphs.size() - 1; k >= 0; --k)
        if (glyphs.at(k).rect.adjusted(-2.0, -2.0, 2.0, 2.0).contains(QPointF(position))) return glyphs.at(k).constraint;
    return -1;
}

void CadViewport::sketchEdited() {
    pruneActiveSketchReferences(false);
    finishSketchEdit(DocumentChange::General);
}

void CadViewport::finishSketchEdit(DocumentChange change) {
    QString failure;
    ForgeCad::BuildDiagnostic diagnostic;
    // I vincoli dello schizzo restano soddisfatti (se l'ultima modifica li
    // ha rotti il risolutore li rimette a posto, se puo').
    if (activeSketch_ >= 0 && activeSketch_ < sketches_.size()
        && (!sketches_.at(activeSketch_).geometricConstraints.isEmpty() || !sketches_.at(activeSketch_).divisions.isEmpty()
            || !sketches_.at(activeSketch_).supportGroups.isEmpty())) {
        const SketchObject before = sketches_.at(activeSketch_);
        if (!solveActive({}, before, &failure, -1, change == DocumentChange::LocalDimension)) diagnostic = buildDiagnostic_;
    }
    // I vincoli selezionati possono non esserci piu'.
    const int count = activeSketch_ >= 0 && activeSketch_ < sketches_.size() ? sketches_.at(activeSketch_).geometricConstraints.size() : 0;
    for (int k = selectedConstraints_.size() - 1; k >= 0; --k)
        if (selectedConstraints_.at(k) >= count) selectedConstraints_.removeAt(k);
    if (constraintHover_ >= count) constraintHover_ = -1;
    if(sketchMode_&&activeSketch_>=0)deferredSketches_.insert(activeSketch_);
    else regenerateDependents(activeSketch_);
    if (change == DocumentChange::LocalDimension && failure.isEmpty()) {
        sketchReferenceCacheValid_ = false;
        notifyDocumentChange(change, true);
    } else documentChanged();
    if (!failure.isEmpty()) {
        showBuildDiagnostic(failure, diagnostic);
        showStatus(failure);
    }
}

void CadViewport::deleteSketchElements() {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size() || sketchSelections_.isEmpty()) return;
    recordUndo();
    QSet<int> segments, curves;
    for (const SketchElementSelection &element : sketchSelections_) (element.kind == 0 ? segments : curves).insert(element.index);
    const SketchObject before = sketches_.at(activeSketch_);
    QVector<int> curveMap;
    QString warning;
    const auto segmentMap = ForgeCad::removeSketchEntities(sketches_[activeSketch_], segments, curves, &curveMap, &warning);
    remapSketchReferences(activeSketch_, segmentMap, curveMap, {}, &before);
    sketchSelections_.clear();
    selectedPoints_.clear();
    selectedConstraints_.clear();
    constraintHover_ = -1;
    sketchHover_ = {};
    sketchEdited();
    if (!warning.isEmpty()) showStatus(warning);
}

void CadViewport::moveSketchPoint(SketchObject &sketch,int edited,const QPointF &from,const QPointF &delta,const QPointF &fixed) {
    moveSketchPoints(sketch,edited,{from},delta,fixed);
}

void CadViewport::moveSketchPoints(SketchObject &sketch, int edited, const QVector<QPointF> &origins, const QPointF &delta, const QPointF &fixed) {
    const double tolerance = ForgeCad::sketchConnectionTolerance();
    struct Move { QPointF from, delta; };
    QVector<Move> pending;for(const auto &from:origins)pending.append({from,delta});
    QVector<QPointF> done;
    QVector<QPair<QPointF *, QPointF>> updates;
    QMap<int, QVector<QPointF>> ellipseBefore;
    for (int guard = 0; guard < 1000 && !pending.isEmpty(); ++guard) {
        const Move move = pending.takeFirst();
        if (pointLength(move.delta) <= 1e-15) continue;
        if (pointDistance(move.from, fixed) <= tolerance) continue;
        bool seen = false;
        for (const QPointF &p : done) seen = seen || pointDistance(p, move.from) <= tolerance;
        if (seen) continue;
        done.append(move.from);
        for (int index = 0; index < sketch.segments.size(); ++index) {
            if (sketch.isDivisionPart(0, index)) continue;
            SketchSegment &segment = sketch.segments[index];
            for (int end = 0; end < 2; ++end) {
                QPointF &point = end == 0 ? segment.first : segment.second;
                if (pointDistance(point, move.from) > tolerance) continue;
                updates.append({&point, point + move.delta});
                if (index == edited) continue;
                const QPointF other = end == 0 ? segment.second : segment.first;
                const int constraint = index < sketch.constraints.size() ? sketch.constraints.at(index) : -1;
                if (constraint == 1 && std::abs(move.delta.y()) > 1e-15) pending.append({other, QPointF(0.0, move.delta.y())});
                if (constraint == 2 && std::abs(move.delta.x()) > 1e-15) pending.append({other, QPointF(move.delta.x(), 0.0)});
            }
        }
        for (int curve = 0; curve < sketch.curves.size(); ++curve)
            for (int control = 0; control < sketch.curves[curve].controlPoints.size(); ++control) {
                // Le curve derivate sono rigide: chi vi e' collegato si adatta a loro.
                if (sketch.curves.at(curve).tool == DrawingTool::Converted || sketch.isDivisionPart(1, curve)) break;
                if(sketch.curves.at(curve).tool==DrawingTool::Circle&&control>0)continue;
                if (sketch.curves.at(curve).tool == DrawingTool::EllipseExtremes && !ellipseBefore.contains(curve))
                    ellipseBefore.insert(curve, sketch.curves.at(curve).controlPoints);
                QPointF &point = sketch.curves[curve].controlPoints[control];
                if (pointDistance(point, move.from) <= tolerance) {
                    updates.append({&point, point + move.delta});
                    CurveObject &object = sketch.curves[curve];
                    if(object.tool==DrawingTool::Circle&&control==0&&object.controlPoints.size()>1)updates.append({&object.controlPoints[1],object.controlPoints[1]+move.delta});
                    if (object.tool == DrawingTool::Spline && object.tangentHandles.size() == object.controlPoints.size()) {
                        updates.append({&object.tangentHandles[control].first, object.tangentHandles.at(control).first + move.delta});
                        updates.append({&object.tangentHandles[control].second, object.tangentHandles.at(control).second + move.delta});
                    }
                }
            }
    }
    for (const auto &[point, value] : updates) *point = value;
    // Un estremo condiviso con un segmento usa lo stesso gesto del drag
    // diretto. Con piu' estremi mossi e' il solver a ricostruire i due assi.
    for (auto it = ellipseBefore.cbegin(); it != ellipseBefore.cend(); ++it) {
        CurveObject &curve = sketch.curves[it.key()];
        int moved = -1, count = 0;
        for (int k = 0; k < curve.controlPoints.size(); ++k)
            if (curve.controlPoints.at(k) != it.value().at(k)) { moved = k; ++count; }
        if (count == 1) ForgeCad::normalizeEllipseExtremes(curve, moved, it.value().at(moved));
    }
}

QVector<QPointF> CadViewport::curveEditMarkers(const CurveObject &curve,bool hover) {
    if (curve.controlPoints.isEmpty()) return {};
    if (curve.tool == DrawingTool::Arc) return {curve.controlPoints.first()};
    if (curve.tool != DrawingTool::Circle) return curve.controlPoints;
    const auto center=curve.controlPoints[0];QVector<QPointF> result{center};
    if(hover&&curve.controlPoints.size()>1){const double radius=pointDistance(center,curve.controlPoints[1]);result<<center+QPointF(radius,0)<<center+QPointF(0,radius)<<center-QPointF(radius,0)<<center-QPointF(0,radius);}
    return result;
}

bool CadViewport::closedSpline(const CurveObject &curve) {
    return curve.tool==DrawingTool::Spline&&curve.controlPoints.size()>2&&pointDistance(curve.controlPoints.first(),curve.controlPoints.last())<=ForgeCad::sketchConnectionTolerance();
}

void CadViewport::moveSplineHandle(CurveObject &curve,int control,int side,QPointF position) {
    const auto set=[&](int k,int s,QPointF p){
        auto &pair=curve.tangentHandles[k];auto &selected=s?pair.second:pair.first;auto &other=s?pair.first:pair.second;const auto center=curve.controlPoints[k];
        const double otherLength=pointDistance(other,center);selected=p;
        const auto d=p-center;const double length=pointLength(d);
        if(curve.tangentLinked.value(k)&&length>1e-15)other=center-d*(otherLength/length);
    };
    const int last=int(curve.controlPoints.size())-1;
    const bool seam=closedSpline(curve)&&((control==0&&side==1)||(control==last&&side==0))&&curve.tangentLinked.value(0)&&curve.tangentLinked.value(last);
    const int partner=control==0?last:0,partnerSide=1-side;
    const double otherLength=seam?pointDistance(partnerSide?curve.tangentHandles[partner].second:curve.tangentHandles[partner].first,curve.controlPoints[partner]):0;
    set(control,side,position);
    const auto d=position-curve.controlPoints[control];const double length=pointLength(d);
    if(seam&&length>1e-15)set(partner,partnerSide,curve.controlPoints[partner]-d*(otherLength/length));
}

bool CadViewport::visibleSplineHandle(const CurveObject &curve, int control, int side) {
    const int last = int(curve.controlPoints.size()) - 1;
    const bool closed = curve.tool == DrawingTool::Spline && last > 1
        && pointDistance(curve.controlPoints.first(),curve.controlPoints.last()) <= ForgeCad::sketchConnectionTolerance();
    // Alla chiusura partecipano solo l'uscente del primo punto e
    // l'entrante dell'ultimo: le altre due non influenzano la curva.
    return !closed || !((control == 0 && side == 0) || (control == last && side == 1));
}

bool CadViewport::findCurveEditPoint(const QPointF &point, int &curveIndex,
                            int &controlIndex, EditablePointKind &pointKind) const {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return false;
    double nearestDistance = pickTolerance();
    int nearestCurve = -1;
    int nearestControl = -1;
    EditablePointKind nearestKind = EditablePointKind::Control;
    const QVector<CurveObject> &curves = sketches_.at(activeSketch_).curves;
    for (int curve = 0; curve < curves.size(); ++curve) {
        const CurveObject &candidate = curves.at(curve);
        if (candidate.tool == DrawingTool::Converted || isLinkedSketchEntity(sketches_[activeSketch_], 1, curve)
            || sketches_.at(activeSketch_).isDivisionPart(1, curve)) continue;
        const bool hasHandles = candidate.tangentHandles.size() == candidate.controlPoints.size();
        for (int control = 0; control < candidate.controlPoints.size(); ++control) {
            if(!isPickableCurvePoint(candidate,control))continue;
            const QPointF candidates[] = {
                candidate.controlPoints.at(control),
                hasHandles ? candidate.tangentHandles.at(control).first : candidate.controlPoints.at(control),
                hasHandles ? candidate.tangentHandles.at(control).second : candidate.controlPoints.at(control)};
            for (int kind = 0; kind < (hasHandles ? 3 : 1); ++kind) {
                if (kind > 0 && !visibleSplineHandle(candidate,control,kind-1)) continue;
                const double distance = pointDistance(point, candidates[kind]);
                if (distance < nearestDistance) {
                    nearestDistance = distance;
                    nearestCurve = curve;
                    nearestControl = control;
                    nearestKind = static_cast<EditablePointKind>(kind);
                }
            }
        }
    }
    if (nearestCurve < 0) return false;
    curveIndex = nearestCurve;
    controlIndex = nearestControl;
    pointKind = nearestKind;
    return true;
}

int CadViewport::findNearestFreeCurve(const QPointF &point) const {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return -1;
    double nearestDistance = pickTolerance(12.0);
    int nearest = -1;
    const QVector<CurveObject> &curves = sketches_.at(activeSketch_).curves;
    for (int curve = 0; curve < curves.size(); ++curve) {
        if (sketches_.at(activeSketch_).isDivisionPart(1, curve)) continue;
        if (curves.at(curve).tool != DrawingTool::Spline && curves.at(curve).tool != DrawingTool::Nurbs) continue;
        const auto &samples = curves.at(curve).samples;
        for (int sample = 1; sample < samples.size(); ++sample) {
            const double distance = distanceToSegment(point, samples.at(sample - 1), samples.at(sample));
            if (distance < nearestDistance) {
                nearestDistance = distance;
                nearest = curve;
            }
        }
    }
    return nearest;
}

bool CadViewport::canChangeControlPointCount(const CurveObject &curve) {
    return curve.tool != DrawingTool::Nurbs || curve.knots.isEmpty();
}

void CadViewport::addControlPointToCurve(const QPointF &point) {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const int curveIndex = findNearestFreeCurve(point);
    if (curveIndex >= 0) {
        CurveObject curve = sketches_.at(activeSketch_).curves.at(curveIndex);
        if (!canChangeControlPointCount(curve)) {
            showStatus(QStringLiteral("Su una NURBS ritagliata puoi spostare i punti esistenti; aggiunta e rimozione non sono supportate."));
            return;
        }
        QVector<int> origins;
        for (int k = 0; k < curve.controlPoints.size(); ++k) origins.append(k);
        int insertIndex = curve.controlPoints.size();
        double nearestDistance = std::numeric_limits<double>::max();
        for (int index = 1; index < curve.controlPoints.size(); ++index) {
            const double distance = distanceToSegment(point, curve.controlPoints.at(index - 1), curve.controlPoints.at(index));
            if (distance < nearestDistance) {
                nearestDistance = distance;
                insertIndex = index;
            }
        }
        if (curve.tool == DrawingTool::Spline && curve.tangentHandles.size() != curve.controlPoints.size())
            ForgeCad::initializeTangentHandles(curve);
        if (curve.tool == DrawingTool::Spline) curve.tangentLinked.resize(curve.controlPoints.size());
        curve.controlPoints.insert(insertIndex, point);
        origins.insert(insertIndex, -1);
        if (curve.tool == DrawingTool::Nurbs) {
            if (curve.weights.size() != curve.controlPoints.size() - 1) curve.weights.fill(1.0, curve.controlPoints.size() - 1);
            curve.weights.insert(insertIndex, 1.0);
        } else {
            curve.tangentHandles.insert(insertIndex, {point - QPointF(1, 0), point + QPointF(1, 0)});
            curve.tangentLinked.insert(insertIndex, true);
        }
        commitFreeCurveEdit(curveIndex, curve, origins);
    } else {
        curveControlPoints_.append(point);
    }
    update();
}

void CadViewport::commitFreeCurveEdit(int curveIndex, const CurveObject &working, const QVector<int> &origins) {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const SketchObject before = sketches_.at(activeSketch_);
    if (curveIndex < 0 || curveIndex >= before.curves.size()) return;
    const int oldCount = before.curves.at(curveIndex).controlPoints.size();
    CurveObject validated = working;
    ForgeCad::recalculateCurve(validated, tessellationQuality_);
    if (origins.size() != validated.controlPoints.size() || !validated.numericallyValid
        || (!canChangeControlPointCount(before.curves.at(curveIndex)) && oldCount != validated.controlPoints.size())) {
        showStatus(QStringLiteral("Modifica non applicata: la curva risultante non e' valida o cambia i poli di una NURBS ritagliata."));
        return;
    }
    if (before.divisionFor(1, curveIndex)) {
        auto check = before;
        check.curves[curveIndex] = validated;
        const QString failure = ForgeCad::refreshSketchDivisions(check);
        if (!failure.isEmpty()) { showStatus(failure); return; }
    }
    ForgeCad::SketchPointRemap points;
    points.source = {1,curveIndex};
    points.points.resize(oldCount);
    if (before.curves.at(curveIndex).tool == DrawingTool::Spline) points.handles.resize(2*oldCount);
    points.pathEdited = oldCount != origins.size();
    for (int now = 0; now < origins.size(); ++now) {
        const int old = origins.at(now);
        points.pathEdited = points.pathEdited || old != now;
        if (old < 0 || old >= oldCount) continue;
        if (points.points.at(old).element >= 0) {
            showStatus(QStringLiteral("Modifica non applicata: un nodo di partenza è stato usato due volte."));
            return;
        }
        points.points[old] = {1,curveIndex,now};
        if (!points.handles.isEmpty()) {
            points.handles[2*old] = {1,curveIndex,handlePoint(now,0)};
            points.handles[2*old+1] = {1,curveIndex,handlePoint(now,1)};
        }
    }
    if (points.pathEdited && before.curves.at(curveIndex).tool == DrawingTool::Spline && validated.tool == DrawingTool::Spline)
        points.destinationSplineSpans = int(origins.size()) - 1;
    const auto remap = [&](ConstraintRef &ref) {
        if (!points.appliesTo(ref)) return true;
        ref = points.destination(ref.point);
        return ref.element >= 0;
    };
    recordUndo();
    // Acquisire il riferimento scrivibile DOPO lo snapshot: detach del QVector
    // esterno, altrimenti le modifiche alterano anche lo stato di Undo.
    SketchObject &sketch = sketches_[activeSketch_];
    QVector<SketchConstraint> kept;
    for (SketchConstraint constraint : sketch.geometricConstraints) {
        if (!remap(constraint.first) || !remap(constraint.second) || !remap(constraint.third)) continue;
        if (constraint.type == ConstraintType::Pattern
            && (!remap(constraint.pattern.center) || !remap(constraint.pattern.axis)
                || !remap(constraint.pattern.direction) || !remap(constraint.pattern.direction2))) continue;
        kept.append(std::move(constraint));
    }
    sketch.geometricConstraints = std::move(kept);
    QVector<CoincidentConstraint> coincidences;
    for (CoincidentConstraint c : sketch.coincidentConstraints) {
        ConstraintRef a{c.firstKind, c.firstElement, c.firstPoint}, b{c.secondKind, c.secondElement, c.secondPoint};
        if (!remap(a) || !remap(b)) continue;
        c = {a.kind, a.element, a.point, b.kind, b.element, b.point};
        coincidences.append(c);
    }
    sketch.coincidentConstraints = std::move(coincidences);
    sketch.curves[curveIndex] = std::move(validated);
    remapSketchReferences(activeSketch_, {}, {}, points, &before);
    selectedPoints_.clear();
    selectedConstraints_.clear();
    sketchEdited();
}

const QVector<ForgeCad::OverlayVertex> &CadViewport::sketchCurveComb(int index, const CurveObject &curve) {
    return sketchCombCache_.lines(index, curve, sketchCombScale_);
}

void CadViewport::editFreeCurve(int curveIndex, int initialPoint, ForgeCad::SplineShapeOptions shape) {
    if (activeSketchObject() && isLinkedSketchEntity(*activeSketchObject(), 1, curveIndex)) {
        showStatus(QStringLiteral("Modifica la curva nella geometria sorgente del riferimento associativo.")); return;
    }
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const CurveObject &source = sketches_.at(activeSketch_).curves.value(curveIndex);
    if (source.tool != DrawingTool::Spline && source.tool != DrawingTool::Nurbs) return;
    CurveObject work = source;
    if (work.tool == DrawingTool::Spline && work.tangentHandles.size() != work.controlPoints.size())
        ForgeCad::initializeTangentHandles(work);
    work.tangentLinked.resize(work.controlPoints.size());
    QVector<int> origins;
    for (int k = 0; k < work.controlPoints.size(); ++k) origins.append(k);

    QDialog dialog(this);
    dialog.setWindowTitle(work.tool == DrawingTool::Spline ? QStringLiteral("Modifica spline") : QStringLiteral("Modifica NURBS"));
    auto *form = new QFormLayout(&dialog);
    auto *points = new QListWidget(&dialog);
    points->setMinimumHeight(150);
    auto refill = [&] {
        const int row = qBound(0, points->currentRow(), work.controlPoints.size() - 1);
        points->clear();
        for (int k = 0; k < work.controlPoints.size(); ++k)
            points->addItem(QStringLiteral("P%1   (%2, %3)").arg(k + 1)
                .arg(ForgeCad::formatLength(work.controlPoints.at(k).x(), 6, true, this), ForgeCad::formatLength(work.controlPoints.at(k).y(), 6, true, this)));
        if (points->count()) points->setCurrentRow(initialPoint >= 0 ? qBound(0, initialPoint, points->count() - 1) : row);
        initialPoint = -1;
    };
    auto spin = [&](double value) {
        auto *box = new ForgeCad::ExpressionSpinBox(&dialog);
        box->setRange(-1e9, 1e9); box->setDecimals(6); box->setValue(value);
        return box;
    };
    auto *x = spin(0.0), *y = spin(0.0);
    x->setObjectName(QStringLiteral("freeCurveX")); y->setObjectName(QStringLiteral("freeCurveY"));
    auto *linked = new QCheckBox(QStringLiteral("Maniglie collegate (tangenza)"), &dialog);
    auto *inLength = spin(0.0), *outLength = spin(0.0);
    inLength->setRange(0.0, 1e9); outLength->setRange(0.0, 1e9);
    auto *row = new QWidget(&dialog); auto *rowLayout = new QHBoxLayout(row); rowLayout->setContentsMargins(0, 0, 0, 0);
    auto *add = new QPushButton(QStringLiteral("Aggiungi dopo"), row), *remove = new QPushButton(QStringLiteral("Elimina punto"), row);
    add->setObjectName(QStringLiteral("freeCurveAdd"));
    remove->setObjectName(QStringLiteral("freeCurveRemove"));
    add->setEnabled(canChangeControlPointCount(work));
    rowLayout->addWidget(add); rowLayout->addWidget(remove);
    if (!canChangeControlPointCount(work)) {
        auto *note = new QLabel(QStringLiteral("NURBS ritagliata: puoi spostare i punti esistenti. Aggiunta e rimozione dei punti non sono supportate."), &dialog);
        note->setWordWrap(true); form->addRow(note);
    }
    form->addRow(QStringLiteral("Punti di controllo:"), points);
    form->addRow(QString(), row);
    form->addRow(QStringLiteral("X:"), x); form->addRow(QStringLiteral("Y:"), y);
    if (work.tool == DrawingTool::Spline) {
        form->addRow(QString(), linked);
        form->addRow(QStringLiteral("Maniglia entrante:"), inLength);
        form->addRow(QStringLiteral("Maniglia uscente:"), outLength);
    } else {
        auto *note = new QLabel(QStringLiteral("Nelle NURBS la tangenza e' determinata dal poligono dei punti di controllo."), &dialog);
        note->setWordWrap(true); form->addRow(note);
    }
    auto *uniform = new QCheckBox(QStringLiteral("Uniforma la curvatura (C2)"), &dialog);
    auto *relaxed = new QCheckBox(QStringLiteral("Rilassa la curva"), &dialog);
    auto *limited = new QCheckBox(QStringLiteral("Limita le oscillazioni"), &dialog);
    if (work.tool == DrawingTool::Spline) {
        uniform->setChecked(shape.uniform);
        relaxed->setChecked(shape.relaxed);
        limited->setChecked(shape.limitOvershoot);
        form->addRow(uniform); form->addRow(relaxed); form->addRow(limited);
        auto *note = new QLabel(QStringLiteral("Le spunte ricalcolano tutte le maniglie alla conferma, mantenendo i punti di passaggio. "
            "Rilassamento e limitazione mantengono la tangenza, ma non la continuita' C2. "
            "La limitazione evita inversioni di X/Y nei singoli tratti; i flessi necessari restano."), &dialog);
        note->setWordWrap(true); form->addRow(note);
        const auto enableManual = [=] {
            const bool manual = !(uniform->isChecked() || relaxed->isChecked() || limited->isChecked());
            linked->setEnabled(manual); inLength->setEnabled(manual); outLength->setEnabled(manual);
        };
        for (QCheckBox *box : {uniform, relaxed, limited})
            QObject::connect(box, &QCheckBox::toggled, &dialog, enableManual);
        enableManual();
    } else {
        uniform->hide(); relaxed->hide(); limited->hide();
    }
    bool loading = false;
    const auto load = [&] {
        const int k = points->currentRow(); if (k < 0 || k >= work.controlPoints.size()) return;
        loading = true;
        x->setValue(work.controlPoints.at(k).x()); y->setValue(work.controlPoints.at(k).y());
        remove->setEnabled(canChangeControlPointCount(work) && work.controlPoints.size() > (work.tool == DrawingTool::Nurbs ? 4 : 2));
        if (work.tool == DrawingTool::Spline) {
            linked->setChecked(work.tangentLinked.value(k));
            inLength->setValue(pointDistance(work.controlPoints.at(k), work.tangentHandles.at(k).first));
            outLength->setValue(pointDistance(work.controlPoints.at(k), work.tangentHandles.at(k).second));
        }
        loading = false;
    };
    QObject::connect(points, &QListWidget::currentRowChanged, &dialog, [&](int) { load(); });
    const auto updatePoint = [&] {
        if (loading) return;
        const int k = points->currentRow();
        if (k < 0) return;
        const QPointF before = work.controlPoints.at(k), now(x->value(), y->value()), delta = now - before;
        work.controlPoints[k] = now;
        if (work.tool == DrawingTool::Spline) {
            work.tangentHandles[k].first += delta; work.tangentHandles[k].second += delta;
        }
        refill();
    };
    QObject::connect(x, &QDoubleSpinBox::valueChanged, &dialog, [&](double) { updatePoint(); });
    QObject::connect(y, &QDoubleSpinBox::valueChanged, &dialog, [&](double) { updatePoint(); });
    if (work.tool == DrawingTool::Spline) {
        QObject::connect(linked, &QCheckBox::toggled, &dialog, [&](bool on) {
            if (loading) return;
            const int k = points->currentRow();
            if (k < 0) return;
            work.tangentLinked[k] = on;
            if (on) {
                QPointF d = work.controlPoints.at(k) - work.tangentHandles.at(k).first;
                const double l = pointLength(d), out = pointDistance(work.controlPoints.at(k), work.tangentHandles.at(k).second);
                if (l > 0.0) work.tangentHandles[k].second = work.controlPoints.at(k) + d * (out / l);
            }
        });
        const auto lengthChanged = [&](int side, double length) {
            if (loading) return;
            const int k = points->currentRow();
            if (k < 0) return;
            QPointF &handle = side == 0 ? work.tangentHandles[k].first : work.tangentHandles[k].second;
            QPointF d = handle - work.controlPoints.at(k); const double old = pointLength(d);
            if (old <= 1e-12) d = QPointF(side == 0 ? -1.0 : 1.0, 0.0); else d /= old;
            handle = work.controlPoints.at(k) + d * length;
            if (work.tangentLinked.value(k)) {
                QPointF &other = side == 0 ? work.tangentHandles[k].second : work.tangentHandles[k].first;
                const double otherLength = pointDistance(other, work.controlPoints.at(k));
                other = work.controlPoints.at(k) - d * otherLength;
            }
        };
        QObject::connect(inLength, &QDoubleSpinBox::valueChanged, &dialog, [&, lengthChanged](double v) { lengthChanged(0, v); });
        QObject::connect(outLength, &QDoubleSpinBox::valueChanged, &dialog, [&, lengthChanged](double v) { lengthChanged(1, v); });
    }
    QObject::connect(add, &QPushButton::clicked, &dialog, [&] {
        const int at = qMax(0, points->currentRow()) + 1;
        const QPointF a = work.controlPoints.at(at - 1), b = work.controlPoints.value(at, a + QPointF(10.0, 0.0));
        work.controlPoints.insert(at, 0.5 * (a + b)); origins.insert(at, -1);
        if (work.tool == DrawingTool::Nurbs) {
            if (work.weights.size() != work.controlPoints.size() - 1)
                work.weights.fill(1.0, work.controlPoints.size() - 1);
            work.weights.insert(at, 1.0);
        }
        else { work.tangentHandles.insert(at, {work.controlPoints.at(at) - QPointF(1.0, 0.0), work.controlPoints.at(at) + QPointF(1.0, 0.0)}); work.tangentLinked.insert(at, true); }
        initialPoint = at; refill(); load();
    });
    QObject::connect(remove, &QPushButton::clicked, &dialog, [&] {
        const int at = points->currentRow(), minimum = work.tool == DrawingTool::Nurbs ? 4 : 2;
        if (at < 0 || work.controlPoints.size() <= minimum) return;
        work.controlPoints.removeAt(at); origins.removeAt(at);
        if (work.tool == DrawingTool::Nurbs && at < work.weights.size()) work.weights.removeAt(at);
        if (work.tool == DrawingTool::Spline) { work.tangentHandles.removeAt(at); work.tangentLinked.removeAt(at); }
        initialPoint = qMin(at, work.controlPoints.size() - 1); refill(); load();
    });
    auto *comb = new QCheckBox(QStringLiteral("Mostra pettini di curvatura nello schizzo"), &dialog);
    comb->setObjectName(QStringLiteral("sketchCurvatureComb")); comb->setChecked(sketchCombVisible_);
    auto *automatic = new QCheckBox(QStringLiteral("Scala automatica per curva"), &dialog);
    automatic->setObjectName(QStringLiteral("sketchCurvatureAuto")); automatic->setChecked(sketchCombScale_==0);
    auto *gain = new QDoubleSpinBox(&dialog);
    gain->setDecimals(6); gain->setRange(.000001,1e9);
    gain->setValue(sketchCombScale_>0 ? sketchCombScale_ : 100);
    gain->setObjectName(QStringLiteral("sketchCurvatureScale"));
    form->addRow(comb); form->addRow(automatic); form->addRow(QStringLiteral("Scala pettine (mm²):"),gain);
    auto *combNote = new QLabel(QStringLiteral("Denti blu: più lunghi dove la curva piega di più; inviluppo arancio. "
        "Il pettine resta su spline e NURBS dello schizzo attivo, anche dopo la chiusura. "
        "Verde: anteprima delle modifiche; OK le applica, Annulla conserva la curva originale. "
        "Scala automatica indipendente per curva; usa la scala manuale per confrontarle."), &dialog);
    combNote->setWordWrap(true); combNote->setMaximumWidth(520); form->addRow(combNote);
    const auto refreshComb = [&] {
        if (loading) return;
        sketchCombVisible_=comb->isChecked();
        sketchCombScale_=automatic->isChecked()?0:gain->value();
        automatic->setEnabled(sketchCombVisible_); gain->setEnabled(sketchCombVisible_ && !automatic->isChecked());
        sketchCombPreviewIndex_=sketchCombVisible_?curveIndex:-1;
        if (sketchCombVisible_) {
            sketchCombPreview_=work;
            ForgeCad::shapeSpline(sketchCombPreview_,{uniform->isChecked(),relaxed->isChecked(),limited->isChecked()});
            ForgeCad::recalculateCurve(sketchCombPreview_,tessellationQuality_);
        }
        update();
    };
    // Connessioni dopo quelle di modifica: il pettine usa sempre la copia gia' aggiornata.
    for (QCheckBox *box : {comb,automatic,uniform,relaxed,limited,linked})
        QObject::connect(box,&QCheckBox::toggled,&dialog,[&] { refreshComb(); });
    for (QDoubleSpinBox *box : std::array<QDoubleSpinBox *,5>{x,y,inLength,outLength,gain})
        QObject::connect(box,qOverload<double>(&QDoubleSpinBox::valueChanged),&dialog,[&] { refreshComb(); });
    for (QPushButton *button : {add,remove})
        QObject::connect(button,&QPushButton::clicked,&dialog,[&] { refreshComb(); });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons); refill(); load(); refreshComb();
    const bool accepted = dialog.exec() == QDialog::Accepted;
    sketchCombPreviewIndex_=-1;
    sketchCombCache_.clear();
    update();
    if (accepted) {
        ForgeCad::shapeSpline(work, {uniform->isChecked(), relaxed->isChecked(), limited->isChecked()});
        commitFreeCurveEdit(curveIndex, work, origins);
    }
}

void CadViewport::finalizeCurve() {
    if (drawingTool_ != DrawingTool::Spline && drawingTool_ != DrawingTool::Nurbs) return;
    const int minimumPoints = drawingTool_ == DrawingTool::Nurbs ? 4 : 2;
    if (curveControlPoints_.size() < minimumPoints
        || activeSketch_ < 0 || activeSketch_ >= sketches_.size()) {
        return;
    }
    CurveObject curve;
    curve.tool = drawingTool_;
    curve.controlPoints = curveControlPoints_;
    ForgeCad::shapeSpline(curve, splineShapeOptions_);
    ForgeCad::recalculateCurve(curve, tessellationQuality_);
    if (curve.numericallyValid) {
        const SketchObject before = sketches_.at(activeSketch_);
        recordUndo();
        SketchObject &sketch = sketches_[activeSketch_];
        sketch.curves.append(curve);
        // Gli estremi che cadono su punti di altre entita' diventano coincidenti (poi la tangenza si da' nel punto).
        const int index = int(sketch.curves.size()) - 1, last = int(curve.controlPoints.size()) - 1;
        for (int k = 0; k <= last; ++k)
            recordPointCoincidences(sketch, {1, index, k}, curve.controlPoints.at(k));
        if (curve.tool == DrawingTool::Spline && last > 1
            && pointDistance(curve.controlPoints.first(),curve.controlPoints.last()) <= ForgeCad::sketchConnectionTolerance()) {
            SketchConstraint closure;
            closure.type = ConstraintType::Coincident;
            closure.first = {1,index,0};
            closure.second = {1,index,last};
            sketch.geometricConstraints.append(closure);
        }
        remapSketchReferences(activeSketch_, {}, {}, {}, &before);
        sketchEdited();
    }
    curveControlPoints_.clear();
    hasPendingPoint_ = false;
    update();
}

void CadViewport::finalizePrimitive() {
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    CurveObject primitive;
    primitive.tool = drawingTool_;
    primitive.controlPoints = curveControlPoints_;
    if (drawingTool_ == DrawingTool::EllipseExtremes) {
        if (curveControlPoints_.size() != 3) return;
        primitive = ForgeCad::ellipseFromExtremes(curveControlPoints_.at(0), curveControlPoints_.at(1), curveControlPoints_.at(2));
    }
    if (drawingTool_ == DrawingTool::Polygon) primitive.sides = polygonSides_;
    if (drawingTool_ == DrawingTool::Ellipse && primitive.controlPoints.size() >= 3)
        primitive.controlPoints[2] = ellipseMinorPoint(primitive.controlPoints.at(0), primitive.controlPoints.at(1), primitive.controlPoints.at(2));
    ForgeCad::recalculateCurve(primitive, tessellationQuality_);
    if (drawingTool_ == DrawingTool::EllipseExtremes && !primitive.numericallyValid) {
        curveControlPoints_.removeLast();
        showStatus(QStringLiteral("Ellisse per estremi: scegli un estremo del secondo asse fuori dal primo asse"));
        update();
        return;
    }
    if (primitive.numericallyValid) {
        const SketchObject before = sketches_.at(activeSketch_);
        recordUndo();
        SketchObject &sketch = sketches_[activeSketch_];
        sketch.curves.append(primitive);
        const int index = int(sketch.curves.size()) - 1;
        for (int k = 0; k < primitive.controlPoints.size(); ++k)
            recordPointCoincidences(sketch, {1,index,k}, primitive.controlPoints.at(k));
        remapSketchReferences(activeSketch_, {}, {}, {}, &before);
        sketchEdited();
    }
    curveControlPoints_.clear();
    hasPendingPoint_ = false;
    update();
}

void CadViewport::finalizeRectangle() {
    const bool centered = drawingTool_ == DrawingTool::CenterRectangle;
    const QPointF p = curveControlPoints_.value(0), q = curveControlPoints_.value(1);
    curveControlPoints_.clear();
    hasPendingPoint_ = false;
    if (activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const QPointF a = centered ? 2.0 * p - q : p;
    const double tolerance = ForgeCad::sketchConnectionTolerance();
    if (std::abs(q.x() - a.x()) <= tolerance || std::abs(q.y() - a.y()) <= tolerance) {
        update();
        return;
    }
    const QPointF corners[4] = {a, QPointF(q.x(), a.y()), q, QPointF(a.x(), q.y())};
    const SketchObject before = sketches_.at(activeSketch_);
    recordUndo();
    SketchObject &sketch = sketches_[activeSketch_];
    for (int side = 0; side < 4; ++side) {
        sketch.segments.append(qMakePair(corners[side], corners[(side + 1) % 4]));
        sketch.constraints.append(-1);
        sketch.segmentLengths.append(0.0);
        sketch.segmentAngles.append(-1.0);
        SketchConstraint direction;
        direction.type = side % 2 == 0 ? ConstraintType::Horizontal : ConstraintType::Vertical;
        direction.first = {0, int(sketch.segments.size()) - 1, -1};
        sketch.geometricConstraints.append(direction);
        recordCoincidences(sketch, sketch.segments.size() - 1);
    }
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    sketchEdited();
    update();
}

void CadViewport::finalizeSlot() {
    QVector<SketchSegment> lines;QVector<CurveObject> arcs;
    if(!ForgeCad::slotParts(curveControlPoints_,lines,arcs)) {
        if(curveControlPoints_.size()==3)curveControlPoints_.removeLast();
        showStatus(QStringLiteral("Asola: la larghezza deve essere maggiore di zero"));update();return;
    }
    if(!activeSketchObject())return;
    const SketchObject before = sketches_.at(activeSketch_);
    recordUndo();
    auto &sketch = sketches_[activeSketch_];
    const int line=sketch.segments.size(),arc=sketch.curves.size();
    for(const auto &s:lines) {
        sketch.segments.append(s);sketch.constraints.append(-1);
        sketch.segmentLengths.append(0);sketch.segmentAngles.append(-1);
    }
    for(auto &c:arcs){ForgeCad::recalculateCurve(c,tessellationQuality_);sketch.curves.append(c);}
    for(int i=0;i<2;++i) {
        const ConstraintRef side{0,line+i,-1},cap{1,arc+i,-1};
        sketch.geometricConstraints.append(ForgeCad::makeConstraint(sketch,ConstraintType::Coincident,{{0,line+i,1},{1,arc+i,1}}));
        sketch.geometricConstraints.append(ForgeCad::makeConstraint(sketch,ConstraintType::Coincident,{{1,arc+i,2},{0,line+1-i,0}}));
        sketch.geometricConstraints.append(ForgeCad::makeConstraint(sketch,ConstraintType::Tangent,{side,cap}));
        sketch.geometricConstraints.append(ForgeCad::makeConstraint(sketch,ConstraintType::Tangent,{{0,line+1-i,-1},cap}));
    }
    sketch.geometricConstraints.append(ForgeCad::makeConstraint(sketch,ConstraintType::Equal,{{1,arc,-1},{1,arc+1,-1}}));
    recordPointCoincidences(sketch,{1,arc,0},arcs[0].controlPoints[0]);
    recordPointCoincidences(sketch,{1,arc+1,0},arcs[1].controlPoints[0]);
    curveControlPoints_.clear();
    hasPendingPoint_ = false;
    remapSketchReferences(activeSketch_, {}, {}, {}, &before);
    sketchEdited();
    update();
}

QPointF CadViewport::rectangleCorner(const QPointF &anchor, const QPointF &cursor) const {
    if (!(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier)) return cursor;
    const QPointF d = cursor - anchor;
    const double side = std::max(std::abs(d.x()), std::abs(d.y()));
    return anchor + QPointF(d.x() < 0.0 ? -side : side, d.y() < 0.0 ? -side : side);
}

QPointF CadViewport::ellipseMinorPoint(const QPointF &center, const QPointF &major, const QPointF &through) {
    const double a = pointDistance(center, major);
    if (a <= 0.0) return through;
    const QPointF u = (major - center) / a, perpendicular(-u.y(), u.x());
    const QPointF r = through - center;
    return center + std::abs(r.x() * perpendicular.x() + r.y() * perpendicular.y()) * perpendicular;
}

void CadViewport::normalizeEllipse(CurveObject &curve, int moved, const QPointF &previous) {
    if (curve.tool == DrawingTool::EllipseExtremes) {
        ForgeCad::normalizeEllipseExtremes(curve, moved, previous);
        return;
    }
    if (curve.tool != DrawingTool::Ellipse || curve.controlPoints.size() < 3) return;
    QVector<QPointF> &p = curve.controlPoints;
    if (moved == 0) {
        const QPointF delta = p.at(0) - previous;
        p[1] += delta;
        p[2] += delta;
        return;
    }
    const double b = pointDistance(p.at(0), p.at(2));
    const double a = pointDistance(p.at(0), p.at(1));
    if (a <= 0.0) return;
    const QPointF u = (p.at(1) - p.at(0)) / a, perpendicular(-u.y(), u.x());
    if (moved == 2) {
        p[2] = ellipseMinorPoint(p.at(0), p.at(1), p.at(2));
    } else {
        // Il primo semiasse cambia: il secondo resta lungo uguale, perpendicolare
        // e dalla stessa parte di prima.
        const QPointF r = previous - p.at(0);
        const QPointF oldPerpendicular(-r.y(), r.x());
        const QPointF w = p.at(2) - p.at(0);
        const double side = w.x() * oldPerpendicular.x() + w.y() * oldPerpendicular.y() < 0.0 ? -1.0 : 1.0;
        p[2] = p.at(0) + side * b * perpendicular;
    }
}


bool CadViewport::allowedSketchReference(const GeometryRef &ref) const {
    const bool body = ForgeCad::isBodyRef(ref), sourceSketch = ForgeCad::isSketchRef(ref);
    if (!body && !sourceSketch) return true;
    const int source = ForgeCad::sketchReferenceSourceIndex(ref, sketches_, extrusions_);
    if (source < 0 || (sourceSketch && source == activeSketch_)) return false;
    // A derived pattern body shares the parent's story step. Only the
    // ordering check uses the parent; the reference keeps the derived body.
    const int storySource = sourceSketch ? source : ForgeCad::patternSourceIndex(extrusions_, source);
    for (const auto &step : ForgeCad::modelStory(sketches_, extrusions_)) {
        if (step.sketch && step.index == activeSketch_) return false;
        if (step.sketch == sourceSketch && step.index == storySource) return true;
    }
    return false;
}

const SketchObject &CadViewport::sketchReferenceCache() {
    if (sketchReferenceCacheValid_ && sketchReferenceCacheOwner_ == activeSketch_) return sketchReferenceCache_;
    sketchReferenceCache_ = {};
    sketchReferenceCacheOwner_ = activeSketch_;
    sketchReferenceCacheValid_ = true;
    const auto *active = activeSketchObject();
    if (!active) return sketchReferenceCache_;
    auto &cache = sketchReferenceCache_;
    cache.plane = active->plane; cache.frame = active->frame; cache.customFrame = active->customFrame;
    const double extent = std::max(100.0, double(camera_.zoom_) * 4.0);
    const auto add = [&](GeometryRef ref, bool contact = false) {
        if (allowedSketchReference(ref))
            ForgeCad::appendLinkedSketchReference(cache, ref, sketches_, extrusions_, contact, true, extent);
    };
    if (originSnap_) { GeometryRef ref; ref.kind = 0; add(ref); }
    for (int i = 0; i < 3; ++i) {
        GeometryRef ref; ref.index = i;
        if (axesVisible_) { ref.kind = 2; add(ref); }
        if (isPlaneShown(i)) { ref.kind = 1; add(ref); }
    }
    for (int i = 0; i < extrusions_.size(); ++i) {
        if (!isBodyDrawn(i, false)) continue;
        const auto &body = extrusions_[i];
        GeometryRef ref; ref.index = i; ref.featureId = body.featureId;
        if (ForgeCad::isDatumBody(body)) { ref.kind = 8; add(ref); }
        else if (ForgeCad::isCurveBody(body) && body.curve) {
            ref.kind = 9;
            for(int component=0;component<std::max(1,int(body.curves.size()));++component) {
                auto branch=ref;ForgeCad::setCurveReferenceComponent(branch,body,component);
                add(branch,true);add(branch);
            }
        } else if (body.forgeBody) {
            ref.kind = 4;
            if (allowedSketchReference(ref)) ForgeCad::appendBodySketchReferences(cache, i, body);
        }
    }
    for (int i = 0; i < sketches_.size(); ++i) {
        if (i == activeSketch_ || !isSketchDrawn(i)) continue;
        const auto &source = sketches_[i];
        GeometryRef ref; ref.kind = 7; ref.index = i; ref.featureId = source.storyId;
        for (int j = 0; j < source.segments.size(); ++j) {
            if (!isSketchEntityDisplayed(source, 0, j)) continue;
            ref.element = {0, j, -1}; add(ref, true); add(ref);
        }
        for (int j = 0; j < source.curves.size(); ++j) {
            if (!isSketchEntityDisplayed(source, 1, j)) continue;
            ref.element = {1, j, -1};
            if (source.curves[j].tool == DrawingTool::Point) {
                ref.kind = 6; ref.element.point = 0; add(ref); ref.kind = 7;
            } else { add(ref, true); add(ref); }
        }
    }
    return cache;
}


void CadViewport::pruneActiveSketchReferences(bool keepSelection) {
    if (!sketchMode_ || activeSketch_ < 0 || activeSketch_ >= sketches_.size()) return;
    const auto pending = keepSelection ? constraintSelection() : QVector<ConstraintRef>();
    const auto maps = ForgeCad::pruneUnusedSketchReferences(activeSketch_, sketches_, extrusions_, pending);
    if (!maps.changed()) return;
    const auto remap = [&](int kind, int index) {
        const auto &map = kind == 0 ? maps.segments : maps.curves;
        return map.isEmpty() ? index : map.value(index, -1);
    };
    for (int i = sketchSelections_.size() - 1; i >= 0; --i) {
        auto &e = sketchSelections_[i]; e.index = remap(e.kind, e.index);
        if (e.index < 0) sketchSelections_.removeAt(i);
    }
    for (int i = selectedPoints_.size() - 1; i >= 0; --i) {
        auto &p = selectedPoints_[i]; if (p.kind != 0 && p.kind != 1) continue;
        p.element = remap(p.kind, p.element); if (p.element < 0) selectedPoints_.removeAt(i);
    }
    startReference_ = remap(0, startReference_);
    sketchHover_ = {}; dimensionHover_ = {}; dimensionPreviewValid_ = false;
    selectedConstraints_.clear(); constraintHover_ = -1;
    sketchReferenceCacheValid_ = false; sceneBoundsDirty_ = true;
}

namespace {
QVector3D bridgeDisplayPoint(const ForgeCad::Kernel::Vec3 &p) {
    return QVector3D(float(p.x()), float(p.y()), float(p.z()));
}

int bridgeSpanDivisions(double fraction, int divisions) {
    return std::max(4, int(std::ceil(fraction * divisions)));
}

constexpr double bridgeCurvePickRadius = 8.;

// Mantiene campioni nelle campate strette ancora rappresentabili
// nella frazione memorizzata dal selettore.
std::vector<double> bridgeDisplayFractions(const ForgeCad::Kernel::Interval &range,
                                           const std::vector<double> &cuts, int divisions) {
    std::vector<double> fractions{0.};
    for (std::size_t k = 1; k < cuts.size(); ++k) {
        const double first = fractions.back();
        const double last = cuts[k] == range.hi ? 1. : (cuts[k] - range.lo) / range.length();
        if (!(last > first)) continue;
        const int steps = bridgeSpanDivisions(last - first, divisions);
        for (int j = 1; j < steps; ++j)
            fractions.push_back(std::fma(double(j) / steps, last - first, first));
        fractions.push_back(last);
    }
    return fractions;
}
}

// L'indice memorizzato è una cache. Il vertice e il bordo devono usare
// lo stesso proprietario persistente anche dopo un riordino della storia.
static void refreshBridgeBodyIndex(GeometryRef &ref, const QVector<ExtrusionObject> &bodies, int owner) {
    if (!ref.featureId || (ref.kind != 3 && ref.kind != 4 && ref.kind != 9 && ref.kind != 10)) return;
    const int limit = owner < 0 ? int(bodies.size()) : std::min(owner, int(bodies.size()));
    if (ref.index >= 0 && ref.index < limit && bodies.at(ref.index).featureId == ref.featureId) return;
    ref.index = ForgeCad::referenceBody(ref, limit, bodies);
}

void CadViewport::setSpatialBridgeSources(const ForgeCad::SpatialBridgeSources *sources, bool vertexAtEnd,
                                         const std::optional<SpatialBridgeEnd> &vertex, int owner) {
    using namespace ForgeCad;
    spatialBridgePicking_ = sources != nullptr;
    spatialBridgeVertexAtEnd_ = vertexAtEnd;
    spatialBridgeSources_ = sources ? *sources : SpatialBridgeSources{};
    spatialBridgeVertex_.reset();
    if (sources && vertex) {
        // Mantieni la modalità vincolata anche se il primo clic è ormai orfano.
        auto &anchor = spatialBridgeVertex_.emplace();
        anchor.end = *vertex;
        auto &ref = anchor.end.source;
        refreshBridgeBodyIndex(ref, extrusions_, owner);
        std::array<Kernel::Vec3, 3> jet;
        if (!spatialBridgeUsesCurve(anchor.end)
                && spatialBridgeJet(anchor.end, owner, sketches_, extrusions_, *sources, jet)) {
            anchor.point = jet[0];
            if (ref.kind == 3 && ref.index >= 0 && ref.index < extrusions_.size()) {
                const auto &body = extrusions_.at(ref.index).forgeBody;
                if (body) anchor.bodyVertex = resolveVertexReference(*body, ref.point, std::numeric_limits<double>::max());
            }
        }
    }
    update();
}

QVector<QVector3D> CadViewport::spatialBridgeReferenceTrace(const SpatialBridgeEnd &end, int owner,
    const ForgeCad::SpatialBridgeSources &sources) const {
    if (!ForgeCad::spatialBridgeUsesCurve(end)) return {};
    std::vector<ForgeCad::Kernel::PathSegment> path;
    if (!ForgeCad::spatialBridgePath(end, owner, sketches_, extrusions_, sources, path)
        || end.piece < 0 || std::size_t(end.piece) >= path.size()) return {};
    const auto &piece = path[end.piece];
    QVector<QVector3D> points;
    // La traccia può seguire anche una campata i cui nodi coincidono
    // dopo la conversione nella frazione globale dell'aggancio.
    const auto cuts = piece.curve->breakpoints(piece.range);
    points.append(bridgeDisplayPoint(piece.curve->point(piece.range.lo)));
    for (std::size_t k = 1; k < cuts.size(); ++k) {
        const double first = cuts[k - 1], last = cuts[k];
        const int steps = bridgeSpanDivisions((last - first) / piece.range.length(), 64);
        for (int j = 1; j < steps; ++j) {
            const double t = std::fma(double(j) / steps, last - first, first);
            points.append(bridgeDisplayPoint(piece.curve->point(t)));
        }
        points.append(bridgeDisplayPoint(piece.curve->point(last)));
    }
    return points;
}

void CadViewport::setSpatialBridgeReferences(const SpatialBridge *bridge, int owner,
    const ForgeCad::SpatialBridgeSources &sources) {
    for (int i = 0; i < 2; ++i)
        spatialBridgeReferences_[i] = bridge ? spatialBridgeReferenceTrace((*bridge)[i], owner, sources)
                                            : QVector<QVector3D>{};
    update();
}

double CadViewport::spatialBridgeParameter(const ForgeCad::Kernel::PathSegment &piece,
                                            QPointF cursor, double &distance, bool snap) const {
    const auto parameter = [&](double fraction) {
        return fraction == 1. ? piece.range.hi : std::fma(fraction, piece.range.length(), piece.range.lo);
    };
    const auto projectedParameter = [&](double t) {
        return projectWorldPoint(bridgeDisplayPoint(piece.curve->point(t)));
    };
    const auto projected = [&](double fraction) { return projectedParameter(parameter(fraction)); };
    const auto distanceAt = [&](double f) { return QLineF(projected(f), cursor).length(); };
    const auto cuts = piece.curve->breakpoints(piece.range);
    const auto fractions = bridgeDisplayFractions(piece.range, cuts, 32);
    QPointF previous = projected(0.);
    const double atStart = QLineF(previous, cursor).length();
    double position = 0.;
    distance = atStart;
    struct Candidate {
        double distance = std::numeric_limits<double>::infinity();
        std::size_t index = 0;
    };
    // Nei pressi di un incrocio la corda più vicina può appartenere a un
    // altro ramo. Raffinare al massimo tre intervalli limita il costo per hover.
    std::array<Candidate, 3> candidates{};
    for (std::size_t i = 1; i < fractions.size(); ++i) {
        const QPointF next = projected(fractions[i]);
        const double d = QLineF(next, cursor).length();
        if (d < distance) { distance = d; position = fractions[i]; }
        const double segmentDistance = distanceToSegment(cursor, previous, next);
        if (segmentDistance < candidates.back().distance) {
            candidates.back() = {segmentDistance, i};
            for (std::size_t j = candidates.size() - 1; j > 0 && candidates[j].distance < candidates[j - 1].distance; --j)
                std::swap(candidates[j], candidates[j - 1]);
        }
        previous = next;
    }
    const double atEnd = QLineF(previous, cursor).length();
    const double nodeDistance = std::min(atStart, atEnd);
    for (const auto &candidate : candidates) {
        if (!candidate.index || distance < 1e-4) break;
        double lo = fractions[candidate.index - 1], hi = fractions[candidate.index];
        for (int i = 0; i < 18; ++i) {
            const double a = lo + (hi - lo) / 3., b = hi - (hi - lo) / 3.;
            if (distanceAt(a) < distanceAt(b)) hi = b;
            else lo = a;
        }
        const double interior = (lo + hi) / 2.;
        const double d = distanceAt(interior);
        if (d < distance) { distance = d; position = interior; }
    }
    double unavailableDistance = bridgeCurvePickRadius;
    const bool endpointOnly = spatialBridgeVertexAtEnd_ || spatialBridgeVertex_.has_value();
    for (std::size_t k = 1; !endpointOnly && k < cuts.size(); ++k) {
        const double first = cuts[k - 1], last = cuts[k];
        const double fraction = (first - piece.range.lo) / piece.range.length();
        if (fraction != (last - piece.range.lo) / piece.range.length()) continue;
        // Controlla il ritorno al parametro nativo, con lo stesso calcolo del ponte.
        // Anche la frazione coincidente con entrambi i nodi può cadere al loro interno.
        bool reachable = false;
        for (double f : {fraction, std::nextafter(fraction, 0.), std::nextafter(fraction, 1.)}) {
            const double t = parameter(f);
            if (!(t > first && t < last)) continue;
            reachable = true;
            const double d = QLineF(projectedParameter(t), cursor).length();
            if (d < distance) { distance = d; position = f; }
        }
        if (reachable) continue;
        QPointF from = projectedParameter(first);
        const int steps = bridgeSpanDivisions((last - first) / piece.range.length(), 64);
        for (int j = 1; j <= steps; ++j) {
            const double t = j == steps ? last : std::fma(double(j) / steps, last - first, first);
            const QPointF to = projectedParameter(t);
            unavailableDistance = std::min(unavailableDistance, distanceToSegment(cursor, from, to));
            from = to;
        }
    }
    if (snap && nodeDistance < 7. && nodeDistance <= std::min(distance, unavailableDistance) + 4.) {
        distance = nodeDistance;
        return atEnd < atStart || (atEnd == atStart && position > .5) ? 1. : 0.;
    }
    if (unavailableDistance < bridgeCurvePickRadius && unavailableDistance < distance) {
        // Conserva la distanza per scegliere la sorgente, ma non offre un falso attacco.
        distance = unavailableDistance;
        return std::numeric_limits<double>::quiet_NaN();
    }
    return position;
}

bool CadViewport::pickLocalSpatialBridge(const QPoint &position, GeometryRef &ref) const {
    if (!spatialBridgePicking_ || (spatialBridgeVertex_ && !spatialBridgeVertex_->point)) return false;
    const bool nodes = refPickRoles_ & ForgeCad::DatumRolePoint;
    double best = nodes ? 10. : bridgeCurvePickRadius;
    bool found = false;
    const auto offer = [&](double distance, int id, int node) {
        if (!std::isfinite(distance) || distance > best || (distance == best && (!found || id >= ref.index))) return;
        found = true;
        best = distance;
        ref = {};
        ref.index = id;
        ref.element.point = node;
    };
    for (auto it = spatialBridgeSources_.cbegin(); it != spatialBridgeSources_.cend(); ++it) {
        if (nodes) {
            for (int i = 0; i < it->nodes.size(); ++i) {
                const auto &p = it->nodes[i];
                offer(QLineF(projectWorldPoint(QVector3D(float(p.x), float(p.y), float(p.z))), position).length(),
                      it.key(), i);
            }
        } else if (it->curve) {
            double d;
            if (spatialBridgeVertex_) {
                GeometryRef candidate;
                candidate.index = it.key();
                SpatialBridgeEnd end;
                if (!spatialBridgeEndFromPickAt(candidate, refPickOwner_, false, position, end, nullptr, &d)) continue;
            } else {
                spatialBridgeParameter({it->curve, it->curve->domain()}, position, d, false);
            }
            offer(d, it.key(), -1);
        }
    }
    return found;
}

bool CadViewport::spatialBridgeEndFromPick(const GeometryRef &candidate, int owner, bool snap,
                                           SpatialBridgeEnd &end, QString *error) const {
    if (!spatialBridgeEndFromPickAt(candidate, owner, snap, lastMousePosition_, end, error)) return false;
    const auto &ref = end.source;
    if (ref.kind != 4 || ref.index < 0 || ref.index >= extrusions_.size()) return true;
    const auto &picked = extrusions_.at(ref.index);
    if (!picked.forgeBody || picked.featureId != ref.featureId) return true;
    const auto names = ForgeCad::elementNamesOf(*picked.forgeBody);
    constexpr auto kind = ForgeCad::Kernel::EntityKind::Edge;
    const std::string name = ref.point.name.toStdString();
    if (!names || name.rfind("BRepEdge(", 0) != 0 || name.back() != ')') return true;
    const auto matches = names->find(kind, name);
    if (matches.size() != 1) return true;
    const int edge = matches.front();

    const auto *division = &picked;
    auto divisionNames = names;
    int divisionEdge = edge;
    if (picked.feature == BodyFeature::Transform && picked.operation < 0 && picked.move.copy) {
        const auto snapshot = ForgeCad::declaredHistorySnapshot(picked, ref.index, extrusions_);
        if (!snapshot.history || snapshot.operandIndices.size() != 1
            || !snapshot.history->isDeclared(kind, edge)) return true;
        const auto &origins = snapshot.history->origins(kind, edge);
        if (origins.size() != 1 || origins.front().operand != 0 || origins.front().kind != kind
            || origins.front().relation == ForgeCad::Kernel::HistoryRelation::Generated) return true;
        division = &extrusions_.at(snapshot.operandIndices.first());
        divisionEdge = origins.front().index;
        divisionNames = ForgeCad::elementNamesOf(*division->forgeBody);
    }
    if (division->feature != BodyFeature::SheetTrim || !division->trimKeepAll || !divisionNames) return true;

    // Conserva l'alias tratto/faccia sulla divisione e sulla sua copia dichiarata,
    // a condizione che entrambi i nomi identifichino il medesimo bordo in ciascun B-rep.
    const std::string role = division->trimProject ? ":projection" : ":through";
    const std::string ownerPrefix = "BRepEdge(f" + std::to_string(division->featureId) + role;
    if (name.rfind(ownerPrefix + ".S", 0) != 0 || divisionNames->find(kind, name) != std::vector<int>{divisionEdge}) return true;
    const std::string prefix = ownerPrefix + "Face" + name.substr(ownerPrefix.size(), name.size() - ownerPrefix.size() - 1) + '@';
    for (const auto &alias : names->edges.at(std::size_t(edge))) {
        if (alias.rfind(prefix, 0) != 0 || names->find(kind, alias) != matches
            || divisionNames->find(kind, alias) != std::vector<int>{divisionEdge}) continue;
        end.source.point.name = QString::fromStdString(alias);
        break;
    }
    return true;
}

bool CadViewport::spatialBridgeEndFromPickAt(const GeometryRef &candidate, int owner, bool snap, QPointF cursor,
                                             SpatialBridgeEnd &end, QString *error, double *pickDistance) const {
    using namespace ForgeCad;
    if (pickDistance) *pickDistance = std::numeric_limits<double>::infinity();
    const auto &anchor = spatialBridgeVertex_;
    if (anchor && !anchor->point) {
        if (error) *error = QStringLiteral("Il vertice di attacco non è disponibile. Selezionalo di nuovo.");
        return false;
    }
    GeometryRef ref = candidate;
    refreshBridgeBodyIndex(ref, extrusions_, owner);
    if (ref.kind < 0) {
        if (!spatialBridgeSources_.contains(ref.index)) return false;
        end.localCurve = ref.index;
        end.localNode = ref.element.point;
        end.source = {};
    } else {
        end.source = ref;
        end.localCurve = 0;
        end.localNode = -1;
    }
    end.piece = 0;
    end.position = 0.;
    end.tangent = spatialBridgeUsesCurve(end);
    end.curvature = false;
    end.reverse = false;
    if (!end.tangent) return !spatialBridgeVertex_ && validSpatialBridgeEnd(end);
    std::vector<Kernel::PathSegment> path;
    if (!spatialBridgePath(end, owner, sketches_, extrusions_, spatialBridgeSources_, path, error)) return false;
    // A B-rep vertex is incident only to edges of the same body that actually
    // use it. Coincident vertices of unrelated edges must not steal the pick.
    bool topologicalStart = false, topologicalFinish = false;
    if (anchor && anchor->end.source.kind == 3) {
        if (ref.kind != 4 || anchor->end.source.index != ref.index || ref.index < 0 || ref.index >= extrusions_.size()
            || !anchor->bodyVertex.valid()) return false;
        const auto &body = extrusions_.at(ref.index).forgeBody;
        if (!body) return false;
        const auto edge = resolveEdgeReference(*body, ref.point, std::numeric_limits<double>::max());
        if (!edge.valid()) return false;
        topologicalStart = body->edgeStart(edge) == anchor->bodyVertex;
        topologicalFinish = body->edgeEnd(edge) == anchor->bodyVertex;
        if (!topologicalStart && !topologicalFinish) return false;
    }

    // Sulla stessa entità l'identità del nodo prevale sulle coordinate:
    // una polilinea può ritornare su un punto senza chiudersi.
    int node = -1, nodeCount = 0;
    bool closed = false;
    if (anchor && end.localCurve > 0 && anchor->end.localCurve == end.localCurve) {
        const auto source = spatialBridgeSources_.constFind(end.localCurve);
        node = anchor->end.localNode;
        nodeCount = int(source->nodes.size());
        closed = source->closed;
    } else if (anchor && ref.kind == 9 && ref.point.geometry == kSpatialCurveReference) {
        const auto &point = anchor->end.source;
        if (point.kind == 10 && point.index == ref.index && point.point.geometry == kSpatialCurveReference
                && point.point.subshape == ref.point.subshape && ref.index >= 0 && ref.index < extrusions_.size()) {
            for (const auto &entity : extrusions_.at(ref.index).spatialSketch.entities) {
                if (entity.id != ref.point.subshape) continue;
                nodeCount = entity.bridge ? 2 : int(entity.points.size());
                closed = entity.closed;
                node = point.element.element >= 0 ? point.element.element
                    : point.element.point == 1 && !closed ? nodeCount - 1 : 0;
                break;
            }
        }
    }

    double best = std::numeric_limits<double>::infinity();
    bool reachable = false;
    for (int i = 0; i < int(path.size()); ++i) {
        const auto &piece = path[i];
        const auto start = piece.curve->point(piece.range.lo);
        const auto finish = piece.curve->point(piece.range.hi);
        bool atStart = topologicalStart, atFinish = topologicalFinish;
        if (node >= 0) {
            atStart = node == i;
            const int last = closed ? 0 : nodeCount - 1;
            atFinish = node == (i + 1 == int(path.size()) ? last : i + 1);
            if (!atStart && !atFinish) continue;
        } else if (anchor && anchor->end.source.kind != 3) {
            const double tolerance = Kernel::booleanConnectionTolerance();
            atStart = Kernel::distance(start, *anchor->point) <= tolerance;
            atFinish = Kernel::distance(finish, *anchor->point) <= tolerance;
            if (!atStart && !atFinish) continue;
        }
        double d;
        double fraction = spatialBridgeParameter(piece, cursor, d, snap && !spatialBridgeVertexAtEnd_ && !anchor);
        if (d >= best) continue;
        // La stessa cucitura ha due lati parametrizzati. Il tratto sotto
        // il cursore indica quale dei due usare per la derivata unilaterale.
        if (anchor) fraction = atFinish && (!atStart || fraction > .5) ? 1. : 0.;
        else if (spatialBridgeVertexAtEnd_) {
            const double a = QLineF(projectWorldPoint(bridgeDisplayPoint(start)), cursor).length();
            const double b = QLineF(projectWorldPoint(bridgeDisplayPoint(finish)), cursor).length();
            fraction = b < a || (b == a && fraction > .5) ? 1. : 0.;
        }
        best = d;
        end.piece = i;
        reachable = std::isfinite(fraction);
        end.position = reachable ? fraction : 0.;
    }
    if (pickDistance) *pickDistance = best;
    if (reachable) return true;
    if (error) *error = std::isfinite(best)
        ? QStringLiteral("Il tratto indicato non è raggiungibile con il parametro di attacco della curva.")
        : QStringLiteral("Scegli un bordo che termina sul vertice selezionato.");
    return false;
}

void CadViewport::setSpatialBridgeHandles(const std::optional<std::array<ForgeCad::SpatialBridgeHandle, 2>> &handles,
    const std::array<double, 2> &influences, std::function<void(int, double, bool)> changed) {
    spatialBridgeHandles_ = handles;
    spatialBridgeInfluences_ = influences;
    spatialBridgeChanged_ = std::move(changed);
    if (!handles && spatialBridgeDrag_ >= 0) {
        spatialBridgeDrag_ = -1;
        unsetCursor();
    }
    update();
}

bool CadViewport::beginSpatialBridgeDrag(QPointF position) {
    if (!spatialBridgeHandles_ || !spatialBridgeChanged_ || refPicking_) return false;
    double best = 10.;
    for (int i = 0; i < 2; ++i) {
        const auto &h = (*spatialBridgeHandles_)[i];
        const QPointF tip = projectWorldPoint(bridgeDisplayPoint(h.tip));
        const QPointF axis = tip - projectWorldPoint(bridgeDisplayPoint(h.base));
        const double d = QLineF(tip, position).length();
        if (d >= best || QPointF::dotProduct(axis, axis) < 4.) continue;
        spatialBridgeDrag_ = i;
        spatialBridgeDragAxis_ = axis;
        best = d;
    }
    if (spatialBridgeDrag_ < 0) return false;
    spatialBridgeDragStart_ = position;
    spatialBridgeDragInfluence_ = spatialBridgeInfluences_[spatialBridgeDrag_];
    setCursor(Qt::ClosedHandCursor);
    return true;
}

void CadViewport::dragSpatialBridgeHandle(QPointF position, bool finished) {
    const int side = spatialBridgeDrag_;
    if (side < 0) return;
    const double delta = QPointF::dotProduct(position - spatialBridgeDragStart_, spatialBridgeDragAxis_)
                       / QPointF::dotProduct(spatialBridgeDragAxis_, spatialBridgeDragAxis_);
    const double influence = std::clamp(spatialBridgeDragInfluence_ * (1. + delta), .005, 4.);
    if (finished) {
        spatialBridgeDrag_ = -1;
        unsetCursor();
    }
    const auto callback = spatialBridgeChanged_;
    if (callback) callback(side, influence, finished);
}

void CadViewport::drawSpatialBridgeControls(QPainter &painter) const {
    using namespace ForgeCad;
    if (!spatialBridgeHandles_ && spatialBridgeReferences_[0].isEmpty() && spatialBridgeReferences_[1].isEmpty()
        && !spatialBridgePicking_) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor outline(14, 22, 27);
    const QColor reference(255, 218, 76);
    const auto drawReference = [&](const QVector<QVector3D> &trace, bool hover) {
        if (trace.size() < 2) return;
        QPolygonF points;
        points.reserve(trace.size());
        for (const auto &p : trace) points.append(projectWorldPoint(p));
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(outline, hover ? 8. : 6., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(points);
        painter.setPen(QPen(reference, hover ? 4. : 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(points);
    };
    for (const auto &trace : spatialBridgeReferences_) drawReference(trace, false);
    const auto drawVertex = [&](const Kernel::Vec3 &point, bool locked) {
        painter.setPen(QPen(outline, 3.));
        painter.setBrush(locked ? QColor(247, 251, 255) : reference);
        const double radius = locked ? 6.5 : 5.5;
        painter.drawEllipse(projectWorldPoint(bridgeDisplayPoint(point)), radius, radius);
    };
    if (spatialBridgePicking_ && refHoverValid_) {
        SpatialBridgeEnd end;
        std::array<Kernel::Vec3, 3> jet;
        if (spatialBridgeEndFromPickAt(refHover_, refPickOwner_, spatialSnap_, lastMousePosition_, end, nullptr)
            && spatialBridgeJet(end, refPickOwner_, sketches_, extrusions_, spatialBridgeSources_, jet)) {
            drawReference(spatialBridgeReferenceTrace(end, refPickOwner_, spatialBridgeSources_), true);
            drawVertex(jet[0], false);
        }
    }
    if (spatialBridgeVertex_ && spatialBridgeVertex_->point) drawVertex(*spatialBridgeVertex_->point, true);
    if (spatialBridgeHandles_) for (int i = 0; i < 2; ++i) {
        const auto &handle = (*spatialBridgeHandles_)[i];
        const QPointF base = projectWorldPoint(bridgeDisplayPoint(handle.base));
        const QPointF tip = projectWorldPoint(bridgeDisplayPoint(handle.tip));
        const QColor color = i == 0 ? QColor(91, 210, 255) : QColor(255, 180, 84);
        painter.setPen(QPen(QColor(16, 34, 46), 4., Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(base, tip);
        painter.setPen(QPen(color, 2., Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(base, tip);
        painter.setBrush(QColor(16, 34, 46));
        painter.drawEllipse(base, 4.5, 4.5);
        const auto head = arrowHead(tip, base);
        painter.setPen(QPen(outline, 3., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(color);
        painter.drawPolygon(head);
        painter.setPen(Qt::NoPen);
        painter.drawPolygon(head);
    }
    painter.restore();
}

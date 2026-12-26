#include "cad_loft_correspondence_editor.h"
#include "cad_datum.h"
#include "cad_forge.h"
#include "cad_kernel.h"
#include "fk_loft_sections.h"
#include "cad_loft_diagnostics.h"
#include "forgeCad2026_viewport.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSet>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
namespace ForgeCad {
using namespace Kernel;

namespace {
constexpr double kVertexSnapPixels = 10.0;

// Costruisci i bersagli una volta alla presa del punto. Il movimento
// successivo usa solo le proiezioni a schermo dei contatti sulla sezione.
std::vector<PathSegment> loftSnapTargets(const CadViewport &view, int owner) {
    std::vector<PathSegment> targets;
    const auto &bodies = view.extrusions();
    for (int i = 0; i < bodies.size() && (owner < 0 || i < owner); ++i) {
        const auto &body = bodies[i].forgeBody;
        if (!body || !view.isBodyDrawn(i)) continue;
        for (auto id : body->edges()) {
            const auto &edge = body->edge(id);
            if (edge.curve) targets.push_back({edge.curve, edge.range});
        }
    }
    const auto &sketches = view.sketches();
    const auto steps = view.storyboard();
    QSet<int> later;
    for (int p = view.storyboardPosition(); p < steps.size(); ++p)
        if (steps[p].sketch) later.insert(steps[p].index);
    for (int i = 0; i < sketches.size(); ++i) {
        const auto &sketch = sketches[i];
        if (!sketch.visible || sketch.historyRebuildPending || later.contains(i)) continue;
        for (int j = 0; j < sketch.segments.size(); ++j) {
            if (!isSketchEntityVisible(sketch, 0, j, view.sketchConstructionVisible())) continue;
            const auto &line = sketch.segments[j];
            const auto a = sketchToWorld(line.first, sketch), b = sketchToWorld(line.second, sketch);
            const double length = distance(a, b);
            if (length > linearResolution())
                targets.push_back({std::make_shared<Line<3>>(a, b - a), {0., length}});
        }
    }
    return targets;
}

std::vector<Vec3> sectionSnapVertices(const std::vector<PathSegment> &path) {
    std::vector<Vec3> vertices;
    if (path.empty()) return vertices;
    for (const auto &piece : path) {
        const auto &curve = *piece.curve;
        const bool fullPeriod = path.size() == 1 && curve.isPeriodic() && piece.range.length() >= curve.period() - 1e-12;
        if (!fullPeriod) vertices.push_back(curve.point(piece.range.lo));
        // Una curva estratta può contenere tutti i lati del profilo. I nodi
        // interni contano come vertici soltanto dove cambia la tangente.
        for (double t : curve.breakpoints(piece.range)) {
            if (!(t > piece.range.lo && t < piece.range.hi)) continue;
            Vec3 left[2], right[2];
            curve.evaluateLeft(t, 1, left);
            curve.evaluate(t, 1, right);
            const double a = norm(left[1]), b = norm(right[1]);
            if (a > 0.0 && b > 0.0 && dot(left[1] / a, right[1] / b) < 1.0 - 1e-10)
                vertices.push_back(curve.point(t));
        }
    }
    const auto &last = path.back();
    const Vec3 end = last.curve->point(last.range.hi);
    if (!vertices.empty() && distance(end, path.front().curve->point(path.front().range.lo)) > linearResolution())
        vertices.push_back(end);
    return vertices;
}
} // namespace

void LoftCorrespondenceEditor::drawOverlay(QPainter &p) const {
    if (stopped_ || points_.empty()) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const auto &rows = points_;
    for (int c = 0; c < int(rows.front().size()); ++c) {
        const QColor color = QColor::fromHsv((c * 83 + 45) % 360, 170, 255);
        p.setPen(QPen(color, 1.6, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        QPainterPath line;
        for (int r = 0; r < int(rows.size()); ++r) {
            const auto point = screen(rows[r][c]);
            if (r == 0)
                line.moveTo(point);
            else
                line.lineTo(point);
        }
        p.drawPath(line);
        for (int r = 0; r < int(rows.size()); ++r) {
            const auto point = screen(rows[r][c]);
            const bool selected =
                r == section_->currentIndex() && c == connector_->currentIndex();
            p.setPen(QPen(selected ? Qt::white : Qt::black, selected ? 2 : 1));
            p.setBrush(color);
            p.drawEllipse(point, selected ? 7 : 5, selected ? 7 : 5);
            p.setPen(Qt::white);
            p.drawText(point + QPointF(9, -8), QStringLiteral("S%1 · C%2").arg(r + 1).arg(c + 1));
        }
    }
    if (snappedVertex_) {
        const auto point = screen(*snappedVertex_);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::black, 3));
        p.drawRect(QRectF(point - QPointF(10, 10), QSizeF(20, 20)));
        p.setPen(QPen(Qt::white, 1.5));
        p.drawRect(QRectF(point - QPointF(10, 10), QSizeF(20, 20)));
    }
    p.restore();
}

LoftCorrespondenceEditor::LoftCorrespondenceEditor(CadViewport *viewport, int owner, QWidget *parent)
    : QWidget(parent), viewport_(viewport), owner_(owner) {
    setObjectName(QStringLiteral("loftCorrespondences"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    enabled_ = new QCheckBox(QStringLiteral("Modifica corrispondenze fra sezioni"), this);
    enabled_->setObjectName(QStringLiteral("loftCorrespondenceEnabled"));
    layout->addWidget(enabled_);
    auto *row = new QHBoxLayout;
    section_ = new QComboBox(this);
    connector_ = new QComboBox(this);
    section_->setObjectName(QStringLiteral("loftCorrespondenceSection"));
    connector_->setObjectName(QStringLiteral("loftCorrespondenceConnector"));
    row->addWidget(section_, 1);
    row->addWidget(connector_, 1);
    layout->addLayout(row);
    auto *positions = new QHBoxLayout;
    position_ = new QDoubleSpinBox(this);
    position_->setRange(0, 100);
    position_->setDecimals(5);
    position_->setSuffix(QStringLiteral(" %"));
    position_->setObjectName(QStringLiteral("loftCorrespondencePosition"));
    position_->setKeyboardTracking(false);
    position_->setToolTip(
        QStringLiteral("Posizione lungo la sezione originale; trascina anche il punto nel viewport."));
    reverse_ = new QPushButton(QStringLiteral("Inverti verso sezione"), this);
    reverse_->setCheckable(true);
    reverse_->setObjectName(QStringLiteral("loftCorrespondenceReverse"));
    positions->addWidget(position_);
    positions->addWidget(reverse_);
    layout->addLayout(positions);
    auto *buttons = new QHBoxLayout;
    add_ = new QPushButton(QStringLiteral("Aggiungi collegamento"), this);
    remove_ = new QPushButton(QStringLiteral("Rimuovi collegamento"), this);
    auto *reset = new QPushButton(QStringLiteral("Automatico"), this);
    add_->setObjectName(QStringLiteral("loftCorrespondenceAdd"));
    remove_->setObjectName(QStringLiteral("loftCorrespondenceRemove"));
    reset->setObjectName(QStringLiteral("loftCorrespondenceReset"));
    buttons->addWidget(add_);
    buttons->addWidget(remove_);
    layout->addLayout(buttons);
    layout->addWidget(reset,0,Qt::AlignLeft);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    viewport_->setLoftCorrespondenceOverlay([this](QPainter &painter) { drawOverlay(painter); });
    viewport_->installEventFilter(this);
    connect(enabled_, &QCheckBox::toggled, this, [this](bool on) {
        if (updating_)
            return;
        if (on)
            viewport_->cancelReferencePick();
        rebuild();
        notifyChange();
    });
    connect(section_, &QComboBox::currentIndexChanged, this, [this] {
        if (!updating_)
            updateWidgets();
    });
    connect(connector_, &QComboBox::currentIndexChanged, this, [this] {
        if (!updating_)
            updateWidgets();
    });
    connect(position_, &QDoubleSpinBox::valueChanged, this, [this](double p) {
        if (!updating_) {
            setPosition(p / 100);
            notifyChange();
        }
    });
    connect(reverse_, &QPushButton::clicked, this, [this] {
        const int r = section_->currentIndex();
        if (r < 0 || r >= keys_.size())
            return;
        auto &value = values_[keys_[r]];
        value.reverse = !value.reverse;
        // La cucitura resta sullo stesso punto; gli altri collegamenti seguono il verso scelto.
        std::reverse(value.positions.begin() + (closed_ ? 1 : 0), value.positions.end());
        rebuild();
        notifyChange();
    });
    connect(add_, &QPushButton::clicked, this, [this] {
        int column = connector_->currentIndex();
        if (column < 0 || keys_.isEmpty())
            return;
        const int count = values_[keys_.front()].positions.size();
        if (count >= 64)
            return;
        if (!closed_ && column == count - 1)
            --column;
        for (int r = 0; r < keys_.size(); ++r) {
            auto &positions = values_[keys_[r]].positions;
            const double a = positions[column], b = positions[(column + 1) % count];
            double span = b - a;
            if (closed_) {
                if (directions_[r]) {
                    if (span >= 0)
                        span -= 1;
                } else if (span <= 0)
                    span += 1;
            }
            double point = a + span * 0.5;
            if (point < 0)
                point += 1;
            if (point >= 1)
                point -= 1;
            positions.insert(column + 1, point);
        }
        rebuild();
        connector_->setCurrentIndex(column + 1);
        notifyChange();
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        const int c = connector_->currentIndex();
        if (!canRemoveColumn(c))
            return;
        for (int key : keys_)
            values_[key].positions.removeAt(c);
        rebuild();
        notifyChange();
    });
    connect(reset, &QPushButton::clicked, this, [this] {
        values_.clear();
        enabled_->setChecked(false);
        rebuild();
        notifyChange();
    });
    updateWidgets();
}
LoftCorrespondenceEditor::~LoftCorrespondenceEditor() {
    stop();
}
void LoftCorrespondenceEditor::stop() {
    if (stopped_)
        return;
    stopped_ = true;
    if (dragging_)
        viewport_->releaseMouse();
    dragging_ = false;
    snappedVertex_.reset();
    viewport_->removeEventFilter(this);
    viewport_->setLoftCorrespondenceOverlay({});
}
void LoftCorrespondenceEditor::initialize(const QVector<int> &keys, const QVector<LoftSectionCorrespondence> &rows) {
    if (keys.size() != rows.size())
        return;
    for (int i = 0; i < keys.size(); ++i)
        values_[keys[i]] = rows[i];
    const QSignalBlocker blocker(enabled_);
    enabled_->setChecked(!rows.isEmpty());
}
void LoftCorrespondenceEditor::copyTo(ExtrusionObject &d, const QVector<int> &keys) const {
    d.loftCorrespondences.clear();
    if (!enabled_->isChecked())
        return;
    for (int key : keys) {
        if (!values_.contains(key)) {
            d.loftCorrespondences.clear();
            return;
        }
        d.loftCorrespondences.append(values_[key]);
    }
}
void LoftCorrespondenceEditor::synchronize(const ExtrusionObject &d, const QVector<int> &keys) {
    if (updating_ || stopped_)
        return;
    definition_ = d;
    keys_ = keys;
    rebuild();
}
QPointF LoftCorrespondenceEditor::screen(const Vec3 &p) const {
    return viewport_->loftControlScreen(QVector3D(p.x(), p.y(), p.z()));
}
void LoftCorrespondenceEditor::rebuild() {
    updating_ = true;
    points_.clear();
    sections_.clear();
    paths_.clear();
    snapVertices_.clear();
    snappedVertex_.reset();
    directions_.clear();
    const int selected = section_->currentIndex(), column = connector_->currentIndex();
    section_->clear();
    connector_->clear();
    try {
        if (enabled_->isChecked() && keys_.size() >= 2) {
            sections_ = resolveLoftSections(definition_, owner_, viewport_->sketches(), viewport_->extrusions());
            for (const auto &s : sections_) {
                paths_.push_back(s.point ? std::vector<PathSegment>{} : loftSectionPath(s));
                snapVertices_.push_back(sectionSnapVertices(paths_.back()));
            }
            const auto first=std::find_if(paths_.begin(),paths_.end(),[](const auto &path){return !path.empty();});
            if(first==paths_.end())throw std::domain_error("Serve almeno una sezione curva.");
            closed_ = distance(first->front().curve->point(first->front().range.lo),
                               first->back().curve->point(first->back().range.hi)) < 1e-6;
            LoftOptions options;
            for (int i = 0; i < loftGuideSequence(definition_).size(); ++i) {
                const auto paths =
                    loftDiagnosticPaths({i, -1}, definition_, owner_, viewport_->sketches(), viewport_->extrusions());
                if (!paths.isEmpty())
                    options.guides.push_back(paths.front().path);
            }
            bool missing = false;
            for (int key : keys_)
                if (!values_.contains(key) || values_[key].positions.size() != values_[keys_.front()].positions.size())
                    missing = true;
            if (missing) {
                const auto defaults = loftCorrespondenceDefaults(sections_, options);
                values_.clear();
                for (int r = 0; r < keys_.size(); ++r) {
                    LoftSectionCorrespondence row;
                    for (const auto &point : defaults[r])
                        row.positions.append(loftSectionFraction(sections_[r], point));
                    values_[keys_[r]] = row;
                }
            }
            // Le direzioni sono quelle automatiche, prima della cucitura manuale.
            for (int key : keys_)
                options.reverseSections.push_back(values_[key].reverse);
            loftCorrespondenceDefaults(sections_, options, &directions_);
            for (int i = 0; i < keys_.size(); ++i) {
                const auto ref = definition_.loftSections.value(i);
                section_->addItem(QStringLiteral("S%1 — %2")
                                      .arg(i + 1)
                                      .arg(geometryRefText(ref, viewport_->sketches(), viewport_->extrusions())));
            }
            for (int i = 0; i < values_[keys_.front()].positions.size(); ++i)
                connector_->addItem(QStringLiteral("Collegamento %1").arg(i + 1));
            section_->setCurrentIndex(qBound(0, selected, section_->count() - 1));
            connector_->setCurrentIndex(qBound(0, column, connector_->count() - 1));
            updatePoints();
            status_->setText(QStringLiteral(
                "Trascina i punti S · C lungo la sezione. Aggancio a vertici, bordi dei corpi e segmenti "
                "degli schizzi. Alt sospende gli agganci. Esc annulla. Sulle sezioni aperte il primo e "
                "l’ultimo punto delimitano il tratto usato dalla Loft."));
        } else
            status_->setText(
                QStringLiteral("Attiva i collegamenti per correggere cucitura, verso e corrispondenza dei profili."));
    } catch (const std::exception &e) {
        status_->setText(QString::fromUtf8(e.what()));
        points_.clear();
    }
    updating_ = false;
    updateWidgets();

}
void LoftCorrespondenceEditor::updatePoints() {
    points_.clear();
    for (int i = 0; i < int(sections_.size()); ++i) {
        std::vector<Vec3> row;
        for (double value : values_[keys_[i]].positions)
            row.push_back(loftSectionPoint(sections_[i], value));
        points_.push_back(std::move(row));
    }
    viewport_->update();
}
bool LoftCorrespondenceEditor::fixedSection(int r) const {
    return r < 0 || r >= int(sections_.size()) || sections_[r].point.has_value();
}
bool LoftCorrespondenceEditor::canRemoveColumn(int c) const {
    const int count = connector_->count();
    // Sui profili aperti i limiti si spostano, ma una colonna di bordo
    // deve esistere da entrambi i lati anche con collegamenti interni.
    return !keys_.isEmpty() && c >= 0 && c < count
        && (closed_ ? count > 1 : c > 0 && c + 1 < count);
}
void LoftCorrespondenceEditor::updateWidgets() {
    const int r = section_->currentIndex(), c = connector_->currentIndex();
    const bool valid = !points_.empty() && r >= 0 && r < keys_.size() && c >= 0;
    const QSignalBlocker block(position_), blockReverse(reverse_);
    section_->setEnabled(valid);
    connector_->setEnabled(valid);
    position_->setEnabled(valid && !fixedSection(r));
    reverse_->setEnabled(valid && !sections_[r].point);
    add_->setEnabled(valid && connector_->count() < 64);
    remove_->setEnabled(valid && canRemoveColumn(c));
    if (valid) {
        position_->setValue(100 * values_[keys_[r]].positions[c]);
        reverse_->setChecked(values_[keys_[r]].reverse);
    }
    viewport_->update();
}
void LoftCorrespondenceEditor::setPosition(double value) {
    const int r = section_->currentIndex(), c = connector_->currentIndex();
    if (r < 0 || c < 0 || r >= keys_.size() || fixedSection(r))
        return;
    auto &positions = values_[keys_[r]].positions;
    if (c >= positions.size()) return;
    if (!closed_) {
        // La percentuale si riferisce sempre al profilo sorgente, anche
        // quando l'orientamento della riga va dal 100% allo 0%.
        const bool reversed = positions.first() > positions.last();
        const auto before = [reversed](double a, double b) { return reversed ? a > b : a < b; };
        if ((c > 0 && !before(positions[c - 1], value))
            || (c + 1 < positions.size() && !before(value, positions[c + 1]))) {
            snappedVertex_.reset();
            updateWidgets();
            return;
        }
    }
    positions[c] = value;
    try {
        updatePoints();
        updateWidgets();
    } catch (const std::exception &e) {
        status_->setText(QString::fromUtf8(e.what()));
    }
}
void LoftCorrespondenceEditor::notifyChange() {
    if (changed && !updating_ && !stopped_)
        changed();
}
bool LoftCorrespondenceEditor::eventFilter(QObject *object, QEvent *event) {
    if (object != viewport_ || stopped_)
        return false;
    if (event->type() == QEvent::KeyPress && dragging_ && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        values_[keys_[dragSection_]].positions[dragColumn_] = dragOriginal_;
        dragging_ = false;
        snappedVertex_.reset();
        viewport_->releaseMouse();
        updatePoints();
        updateWidgets();
        return true;
    }
    if (event->type() == QEvent::MouseButtonPress && enabled_->isChecked() && !dragging_) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton)
            return false;
        double best = 12 * 12;
        int section = -1, column = -1;
        for (int r = 0; r < int(points_.size()); ++r)
            for (int c = 0; c < int(points_[r].size()); ++c) {
                const auto delta = screen(points_[r][c]) - mouse->position();
                const double score = QPointF::dotProduct(delta, delta);
                if (fixedSection(r)) continue;
                const bool selected = r == section_->currentIndex() && c == connector_->currentIndex();
                if (score < best || (section >= 0 && selected && score == best)) {
                    best = score;
                    section = r;
                    column = c;
                }
            }
        if (section < 0)
            return false;
        section_->setCurrentIndex(section);
        connector_->setCurrentIndex(column);
        // Il pannello riattiva il picking dopo ogni sezione o guida.
        // Solo una maniglia mobile ha precedenza, altrove il picking continua.
        viewport_->setFocus(Qt::MouseFocusReason);
        dragging_ = true;
        bypassSnap_ = mouse->modifiers().testFlag(Qt::AltModifier);
        snappedVertex_.reset();
        dragSection_ = section;
        dragColumn_ = column;
        dragOriginal_ = values_[keys_[section]].positions[column];
        dragSnaps_ = snapVertices_[section];
        if (!bypassSnap_) {
            try {
                const auto hits = detail::loftSnapPoints(paths_[section], loftSnapTargets(*viewport_, owner_));
                dragSnaps_.insert(dragSnaps_.end(), hits.begin(), hits.end());
            } catch (const std::domain_error &e) {
                status_->setText(QString::fromUtf8(e.what()));
            }
        }
        viewport_->grabMouse();
        return true;
    }
    if (event->type() == QEvent::MouseMove && dragging_) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const auto target = mouse->position();
        snappedVertex_.reset();
        try {
            if (!bypassSnap_ && !mouse->modifiers().testFlag(Qt::AltModifier)) {
                double best = kVertexSnapPixels * kVertexSnapPixels;
                for (const Vec3 &vertex : dragSnaps_) {
                    const auto delta = screen(vertex) - target;
                    const double score = QPointF::dotProduct(delta, delta);
                    if (score < best) {
                        best = score;
                        snappedVertex_ = vertex;
                    }
                }
                if (snappedVertex_) {
                    setPosition(loftSectionFraction(sections_[dragSection_], *snappedVertex_));
                    return true;
                }
            }
            double best = 1e300;
            Vec3 point;
            for (const auto &piece : paths_[dragSection_]) {
                const auto score = [&](double t) {
                    auto d = screen(piece.curve->point(t)) - target;
                    return QPointF::dotProduct(d, d);
                };
                int sample = 0;
                double local = 1e300;
                constexpr int samples = 96;
                for (int i = 0; i <= samples; ++i) {
                    double v = score(piece.range.lo + piece.range.length() * i / samples);
                    if (v < local) {
                        local = v;
                        sample = i;
                    }
                }
                double lo = piece.range.lo + piece.range.length() * std::max(0, sample - 1) / samples;
                double hi = piece.range.lo + piece.range.length() * std::min(samples, sample + 1) / samples;
                for (int i = 0; i < 48; ++i) {
                    double a = lo + (hi - lo) * 0.38196601125, b = hi - (hi - lo) * 0.38196601125;
                    if (score(a) < score(b))
                        hi = b;
                    else
                        lo = a;
                }
                for (double t : {piece.range.lo, (lo + hi) / 2, piece.range.hi}) {
                    double v = score(t);
                    if (v < best) {
                        best = v;
                        point = piece.curve->point(t);
                    }
                }
            }
            // Campioni solo per il picking; il dato persistito viene dalla curva esatta.
            setPosition(loftSectionFraction(sections_[dragSection_], point));
        } catch (const std::exception &e) {
            status_->setText(QString::fromUtf8(e.what()));
        }
        return true;
    }
    if (event->type() == QEvent::MouseButtonRelease && dragging_
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        dragging_ = false;
        snappedVertex_.reset();
        viewport_->releaseMouse();
        viewport_->update();
        notifyChange();
        return true;
    }
    return false;
}
} // namespace ForgeCad

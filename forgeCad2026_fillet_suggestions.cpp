#include "forgeCad2026_fillet_suggestions.h"
#include "forgeCad2026_viewport.h"
#include "fk_precision.h"
#include <QApplication>
#include <QVBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QThreadPool>
#include <QToolButton>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace ForgeCad::Gui {
namespace {
constexpr int cardWidth = 144, imageHeight = 56, cardPadding = 6, cardGap = 4;
constexpr int scale = 2, w = cardWidth * scale, h = imageHeight * scale;

// Ogni gruppo inquadra il bordo attivo e le sole aggiunte. Un bordo
// già selezionato altrove non deve ridurre lo zoom dell'ultima scelta.
struct Detail {
    QVector<int> edges;
    QVector3D center;
    float span = 0;
    QImage image{w, h, QImage::Format_ARGB32_Premultiplied};
    QVector<float> depth = QVector<float>(w * h, -std::numeric_limits<float>::infinity());

    QVector3D screen(QVector3D p) const {
        return (p - center) / span + QVector3D(w * .5f, h * .5f, 0);
    }
};

QVector<QImage> thumbnails(const BodyDisplay &display, const AxesOrientation &view,
                           const QVector<FilletEdgeSuggestion> &choices, int active, std::weak_ptr<int> request) {
    if (choices.isEmpty() || display.vertices.isEmpty())
        return {};
    const auto axis = [](const double *a) { return QVector3D(float(a[0]), float(a[1]), float(a[2])); };
    const auto right = axis(view.right), up = axis(view.up), toward = axis(view.toward);
    const auto project = [&](QVector3D p) {
        return QVector3D(QVector3D::dotProduct(p, right), -QVector3D::dotProduct(p, up),
                         QVector3D::dotProduct(p, toward));
    };
    QHash<int, int> indices;
    for (int i = 0; i < display.edgeIds.size(); ++i)
        indices.insert(display.edgeIds[i], i);
    const int seedIndex = indices.value(active, -1);
    std::vector<Detail> details(choices.size());
    for (qsizetype i = 0; i < choices.size(); ++i) {
        if (request.expired()) return {};
        const auto &choice = choices.at(i);
        auto &detail = details[i];
        QVector3D lo, hi;
        bool found = false;
        for (const auto &ref : choice.preview) {
            const int index = indices.value(ref.subshape, -1);
            if (index >= 0 && index < display.edges.size())
                detail.edges.append(index);
        }
        if (seedIndex >= 0 && seedIndex < display.edges.size())
            detail.edges.append(seedIndex);
        for (int index : std::as_const(detail.edges)) {
            for (const auto &v : display.edges.at(index)) {
                const auto p = project(v);
                if (!found) lo = hi = p;
                found = true;
                for (int j = 0; j < 3; ++j) {
                    lo[j] = std::min(lo[j], p[j]);
                    hi[j] = std::max(hi[j], p[j]);
                }
            }
        }
        // Un bordo visto di punta conserva un po' di contesto attorno al punto.
        detail.center = (lo + hi) * .5f;
        const auto size = hi - lo;
        detail.span = std::max({size.x() / (w - 24 * scale), size.y() / (h - 12 * scale),
                                size.z() / (4 * h)});
        if (!(detail.span > 0) || !std::isfinite(detail.span))
            return {};
        detail.image.fill(QColor(21, 34, 48));
    }
    // Proiezione e illuminazione una sola volta per triangolo, anche con
    // molte proposte. Ogni dettaglio mantiene la propria profondità.
    const auto light = QVector3D(-.38f, -.64f, .67f).normalized();
    for (qsizetype i = 0; i + 2 < display.vertices.size(); i += 3) {
        if (i % 3072 == 0 && request.expired())
            return {};
        const auto a = project(display.vertices[i]), b = project(display.vertices[i + 1]),
                   c = project(display.vertices[i + 2]);
        const auto u = b - a, v = c - a;
        const auto n = QVector3D::crossProduct(u, v);
        if (!std::isfinite(n.z()) || n.z() == 0)
            continue;
        const auto normal = (n.z() > 0 ? n : -n).normalized();
        const float shade = std::clamp(.45f + .55f * QVector3D::dotProduct(light, normal), .13f, 1.f);
        const QRgb color = qRgb(39 + 90 * shade, 71 + 119 * shade, 94 + 137 * shade);
        const float left = std::min({a.x(), b.x(), c.x()}), rightmost = std::max({a.x(), b.x(), c.x()});
        const float top = std::min({a.y(), b.y(), c.y()}), bottom = std::max({a.y(), b.y(), c.y()});
        for (auto &detail : details) {
            const float dx = detail.span * (w * .5f), dy = detail.span * (h * .5f);
            const float x = detail.center.x(), y = detail.center.y();
            if (left > x + dx || rightmost < x - dx || top > y + dy || bottom < y - dy) continue;
            const auto origin = detail.screen(a);
            const int x0 = int(std::clamp((left - x) / detail.span + w * .5f, 0.f, float(w)));
            const int y0 = int(std::clamp((top - y) / detail.span + h * .5f, 0.f, float(h)));
            const int x1 = int(std::clamp((rightmost - x) / detail.span + w * .5f, 0.f, float(w - 1)));
            const int y1 = int(std::clamp((bottom - y) / detail.span + h * .5f, 0.f, float(h - 1)));
            for (int py = y0; py <= y1; ++py) {
                auto *pixels = reinterpret_cast<QRgb *>(detail.image.scanLine(py));
                for (int px = x0; px <= x1; ++px) {
                    const float rx = (px + .5f - origin.x()) * detail.span;
                    const float ry = (py + .5f - origin.y()) * detail.span;
                    const float s = (rx * v.y() - ry * v.x()) / n.z(), t = (ry * u.x() - rx * u.y()) / n.z();
                    if (s < 0 || t < 0 || s + t > 1)
                        continue;
                    const float z = a.z() + s * u.z() + t * v.z();
                    auto &depth = detail.depth[py * w + px];
                    if (z > depth) {
                        depth = z;
                        pixels[px] = color;
                    }
                }
            }
        }
    }
    QVector<QImage> images;
    for (auto &detail : details) {
        if (request.expired()) return {};
        auto &image = detail.image;
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        // Prima le proposte, poi la selezione iniziale: negli intagli
        // stretti il colore del bordo cliccato deve restare riconoscibile.
        for (int index : std::as_const(detail.edges)) {
            const bool seed = index == seedIndex;
            QPolygonF line;
            for (const auto &v : display.edges.at(index))
                line.append(detail.screen(project(v)).toPointF());
            if (line.isEmpty()) continue;
            const auto color = seed ? QColor(87, 231, 255) : QColor(255, 178, 48);
            const auto bounds = line.boundingRect();
            const auto outline = QColor(10, 21, 32, 220);
            if (qMax(bounds.width(), bounds.height()) < 3 * scale) {
                // In vista quasi assiale la proiezione può ridursi a un punto.
                painter.setPen(QPen(outline, 1.2));
                painter.setBrush(color);
                painter.drawEllipse(bounds.center(), 2.1 * scale, 2.1 * scale);
            } else {
                for (const auto &pen : {QPen(outline, 5), QPen(color, 3)}) {
                    painter.setPen(pen);
                    painter.drawPolyline(line);
                }
            }
        }
        painter.end();
        image.setDevicePixelRatio(scale);
        images.append(std::move(image));
    }
    return images;
}
class GroupList final : public QScrollArea {
  public:
    using QScrollArea::QScrollArea;
    QSize sizeHint() const override {
        if (!widget())
            return {};
        const auto size = widget()->sizeHint();
        constexpr int maxHeight = 5 * (imageHeight + cardPadding) + 4 * cardGap;
        const int extra = size.height() > maxHeight ? verticalScrollBar()->sizeHint().width() : 0;
        return {size.width() + extra, qMin(size.height(), maxHeight)};
    }
};
} // namespace

FilletSuggestionMenu::FilletSuggestionMenu(CadViewport *viewport, QWidget *owner)
    : viewport_(viewport), owner_(owner) {}

// Nessun pannello ausiliario finché non arrivano le prime proposte.
// In modifica resta disponibile solo la chiusura della funzione principale.
void FilletSuggestionMenu::createPanel() {
    menu_ = std::make_unique<FunctionDialogPanel>(viewport_, false);
    scroll_ = new GroupList(menu_.get());
    menu_->setWindowTitle(tr("Gruppi di bordi"));
    menu_->setProperty("auxiliaryPanel", true);
    menu_->setFocusPolicy(Qt::NoFocus);
    scroll_->setObjectName("functionDialogScroll");
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setFocusPolicy(Qt::NoFocus);
    scroll_->setWidgetResizable(true);
    scroll_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    menu_->createCompactForm()->addRow(scroll_);
    menu_->layout()->setContentsMargins(8, 7, 8, 8);
    connect(menu_.get(), &QDialog::rejected, this, &FilletSuggestionMenu::dismiss);
}

void FilletSuggestionMenu::dismiss() {
    if (request_)
        qApp->removeEventFilter(this);
    request_.reset();
    if (!menu_)
        return;
    if (highlighting_)
        highlight(-1, {});
    menu_->hide();
    choices_.clear();
    body_ = -1;
    if (auto *old = scroll_->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
}

void FilletSuggestionMenu::highlight(int body, const QVector<EdgePoint> &edges) {
    QVector<GeometryRef> marks;
    for (const auto &point : edges) {
        GeometryRef ref;
        ref.kind = 4;
        ref.index = body;
        ref.point = point;
        marks.append(ref);
    }
    highlighting_ = !marks.isEmpty();
    viewport_->setReferenceMarks(marks);
}

void FilletSuggestionMenu::suggest(int body, const QVector<EdgePoint> &edges, int row, bool automatic) {
    dismiss();
    if (body < 0 || body >= viewport_->extrusions().size() || edges.isEmpty())
        return;
    const auto &source = viewport_->extrusions().at(body);
    const auto anchor = viewport_->mapFromGlobal(QCursor::pos());
    // Il picker resta attivo. Un secondo clic invalida anche risultati già in coda.
    request_ = std::make_shared<int>(body);
    // Intercetta anche azioni fuori dalla vista mentre il worker è in corso.
    qApp->installEventFilter(this);
    const std::weak_ptr<int> request = request_;
    QPointer<FilletSuggestionMenu> menu(this);
    QThreadPool::globalInstance()->start(
        [menu, request, body, edges, row, automatic, anchor, shape = source.forgeBody, display = source.display,
         view = viewport_->orientationFromCurrentView(), accuracy = viewport_->calculationAccuracy()] {
            if (request.expired())
                return;
            Kernel::PrecisionScope precision(accuracy);
            QString message;
            const auto choices = filletEdgeSuggestions(shape, edges, row, &message);
            if (request.expired())
                return;
            const auto &seed = edges.at(row >= 0 && row < edges.size() ? row : edges.size() - 1);
            const int active = seed.role == kEdgePointEdge ? seed.subshape : -1;
            const auto images = thumbnails(display, view, choices, active, request);
            if (request.expired())
                return;
            QMetaObject::invokeMethod(
                qApp,
                [menu, request, body, choices, images, message, anchor, automatic] {
                    if (!menu || request.expired()) return;
                    if (!menu->owner_->isVisible() || (automatic && choices.isEmpty()))
                        menu->dismiss();
                    else
                        menu->present(body, choices, images, message, anchor);
                },
                Qt::QueuedConnection);
        });
}

void FilletSuggestionMenu::present(int body, const QVector<FilletEdgeSuggestion> &choices,
                                   const QVector<QImage> &images, const QString &message, QPoint anchor) {
    if (!menu_)
        createPanel();
    body_ = body;
    choices_ = choices;
    auto *page = new QWidget;
    page->setObjectName("filletGroupList");
    auto *rows = new QVBoxLayout(page);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(cardGap);
    if (choices.isEmpty()) {
        auto *label = new QLabel(message.isEmpty() ? tr("Nessun altro bordo da aggiungere") : message, page);
        label->setWordWrap(true);
        label->setMinimumWidth(222);
        rows->addWidget(label);
    }
    for (int i = 0; i < choices.size(); ++i) {
        const auto &choice = choices.at(i);
        auto *card = new QToolButton(page);
        card->setObjectName(QStringLiteral("filletGroup%1").arg(i));
        card->setProperty("groupIndex", i);
        card->setFocusPolicy(Qt::NoFocus);
        card->setCursor(Qt::PointingHandCursor);
        if (i < images.size()) {
            card->setToolButtonStyle(Qt::ToolButtonIconOnly);
            card->setFixedSize(cardWidth + cardPadding, imageHeight + cardPadding);
            card->setIcon(QIcon(QPixmap::fromImage(images.at(i))));
            card->setIconSize(QSize(cardWidth, imageHeight));
        } else {
            // Una mesh non ancora disponibile non deve lasciare pulsanti vuoti.
            card->setText(choice.caption);
            card->setToolButtonStyle(Qt::ToolButtonTextOnly);
            card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            card->setStyleSheet(QStringLiteral("QToolButton {padding: 4px 10px;}"));
        }
        card->setToolTip(choice.label);
        card->setAccessibleName(choice.label);
        connect(card, &QToolButton::clicked, this, [this, i] {
            if (menu_->isHidden() || i >= choices_.size())
                return;
            if (apply)
                apply(choices_.at(i).selection);
        });
        rows->addWidget(card, 0, i < images.size() ? Qt::AlignHCenter : Qt::Alignment());
    }
    scroll_->setWidget(page);
    page->setAutoFillBackground(false);
    scroll_->verticalScrollBar()->setValue(0);
    scroll_->updateGeometry();
    menu_->show();
    // Sceglie il lato del clic che lascia visibili sia il bordo che Raccordo.
    // Il pannello compatto gestisce poi trascinamento, limiti e cambio di dimensioni.
    const QRect owner(viewport_->mapFromGlobal(owner_->mapToGlobal(QPoint())), owner_->size());
    const int gap = 18;
    const auto available = viewport_->rect().adjusted(8, 0, -8, 0);
    const auto right = anchor.x() + gap;
    const auto left = anchor.x() - gap - menu_->width();
    int x = right;
    const int y = anchor.y() - 34;
    for (int candidate : {right, left, owner.left() - gap - menu_->width(), owner.right() + gap}) {
        QRect target(QPoint(candidate, y), menu_->size());
        if (target.left() >= available.left() && target.right() <= available.right()
            && !target.intersects(owner) && !target.contains(anchor)) {
            x = candidate;
            break;
        }
    }
    menu_->move(x, y);
    menu_->raise();
}

bool FilletSuggestionMenu::eventFilter(QObject *watched, QEvent *event) {
    const auto type = event->type();
    if ((type == QEvent::Hide && (watched == owner_ || watched == viewport_))
        || (type == QEvent::WindowDeactivate && watched == viewport_->window())) {
        dismiss();
        return false;
    }
    if (!watched->isWidgetType()) return false;
    auto *widget = static_cast<QWidget *>(watched);
    switch (type) {
    case QEvent::KeyPress:
        if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape && menu_ && !menu_->isHidden()) {
            dismiss();
            return true;
        }
        dismiss();
        break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
    case QEvent::TabletPress:
    case QEvent::NativeGesture:
        // Lascia funzionare il drag del titolo, lo scorrimento e la scelta.
        // Fuori dal menu l'azione prosegue sul destinatario, senza un clic extra.
        if (!menu_ || (widget != menu_.get() && !menu_->isAncestorOf(widget)))
            dismiss();
        break;
    case QEvent::Enter:
    case QEvent::Leave:
        if (menu_ && !menu_->isHidden() && menu_->isAncestorOf(widget)) {
            const auto group = widget->property("groupIndex");
            if (!group.isValid()) break;
            const int i = group.toInt();
            if (type == QEvent::Enter && i >= 0 && i < choices_.size())
                highlight(body_, choices_[i].preview);
            else if (type == QEvent::Leave && highlighting_)
                highlight(-1, {});
        }
        break;
    default:
        break;
    }
    return false;
}
} // namespace ForgeCad::Gui

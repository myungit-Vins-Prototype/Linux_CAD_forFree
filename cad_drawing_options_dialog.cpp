#include "cad_drawing_options_dialog.h"
#include "cad_drawing_text_layout.h"
#include "cad_numeric_input.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace ForgeCad {
void showDrawingOptionsDialog(QWidget *parent, DrawingStyle initial,
                              const std::function<QString(const DrawingStyle &)> &apply) {
    QDialog dialog(parent);
    dialog.setObjectName("drawingOptionsDialog");
    dialog.setWindowTitle(QStringLiteral("Opzioni tavola 2D"));
    auto *layout = new QVBoxLayout(&dialog);
    auto *tabs = new QTabWidget(&dialog);
    tabs->setObjectName("drawingOptionsTabs");
    layout->addWidget(tabs);
    const auto tab = [&](const QString &name) {
        auto *page = new QWidget(tabs);
        auto *form = new QFormLayout(page);
        tabs->addTab(page, name);
        return form;
    };
    auto *texts = tab(QStringLiteral("Testi"));
    auto *font = new QFontComboBox(&dialog);
    font->setObjectName("drawingStyleFont");
    font->setCurrentFont(drawingFont(initial));
    texts->addRow(QStringLiteral("Carattere:"), font);
    const auto size = [&](const char *name, double value, double minimum, double maximum) {
        auto *spin = new NumericInput(&dialog);
        spin->setObjectName(name);
        spin->setDecimals(2);
        spin->setRange(minimum, maximum);
        spin->setSingleStep(.25);
        spin->setSuffix(QStringLiteral(" mm sul foglio"));
        spin->setValue(value);
        return spin;
    };
    auto *dimension = size("drawingStyleDimensionHeight", initial.dimensionHeight, .5, 20),
         *title = size("drawingStyleTitleHeight", initial.viewTitleHeight, .5, 20);
    texts->addRow(QStringLiteral("Altezza nominale quote:"), dimension);
    texts->addRow(QStringLiteral("Altezza nominale nomi vista:"), title);
    auto *scope = new QLabel(
        QStringLiteral("Il carattere si applica a quote, nomi vista e annotazioni. Le note conservano la "
                       "propria altezza; cartiglio e tabella revisioni mantengono l'impaginazione dedicata."),
        &dialog);
    scope->setWordWrap(true);
    texts->addRow(scope);
    auto *arrows = tab(QStringLiteral("Quote e frecce"));
    auto *arrow = new QComboBox(&dialog);
    arrow->setObjectName("drawingStyleArrow");
    arrow->addItems({"Aperta", "Triangolo pieno", "Triangolo vuoto", "Tratto obliquo"});
    arrow->setCurrentIndex(int(initial.arrow));
    auto *length = size("drawingStyleArrowLength", initial.arrowLength, .5, 20),
         *width = size("drawingStyleArrowWidth", initial.arrowBaseWidth(), .1, 20);
    const double displayedArrowHeight = length->value(), displayedArrowWidth = width->value();
    auto *shapeControls = new QWidget(&dialog);
    auto *shapeRow = new QHBoxLayout(shapeControls);
    shapeRow->setContentsMargins(0, 0, 0, 0);
    auto *shapeForm = new QFormLayout;
    shapeForm->addRow(QStringLiteral("Altezza H (punta–base):"), length);
    shapeForm->addRow(QStringLiteral("Base B (larghezza):"), width);
    shapeRow->addLayout(shapeForm);
    auto *diagram = new QLabel(&dialog);
    diagram->setObjectName("drawingArrowDiagram");
    diagram->setMinimumSize(225, 125);
    shapeRow->addWidget(diagram);
    arrows->addRow(QStringLiteral("Frecce di quote e richiami:"), arrow);
    arrows->addRow(shapeControls);
    auto *extensionGap = size("drawingStyleExtensionGap", initial.extensionGap, 0, 100),
         *dimensionOffset = size("drawingStyleDimensionOffset", initial.dimensionOffset, 0, 100);
    arrows->addRow(QStringLiteral("Distacco riferimenti dal modello:"), extensionGap);
    arrows->addRow(QStringLiteral("Distanza minima iniziale della quota:"), dimensionOffset);
    auto *textOrientation = new QComboBox(&dialog);
    textOrientation->setObjectName("drawingStyleTextOrientation");
    textOrientation->addItems(
        {"Orizzontale", "Allineato alla linea di quota (perpendicolare alle estensioni)"});
    textOrientation->setCurrentIndex(int(initial.dimensionTextOrientation));
    arrows->addRow(QStringLiteral("Orientamento valore:"), textOrientation);
    auto *textPosition = new QComboBox(&dialog);
    textPosition->setObjectName("drawingStyleTextPosition");
    textPosition->addItems({"Al centro della linea", "Sopra la linea", "Sotto la linea"});
    textPosition->setCurrentIndex(int(initial.dimensionTextPosition));
    arrows->addRow(QStringLiteral("Posizione valore:"), textPosition);
    auto *textGap = size("drawingStyleTextGap", initial.dimensionTextGap, 0, 20);
    arrows->addRow(QStringLiteral("Distanza testo dalla linea:"), textGap);
    auto *textHint =
        new QLabel(QStringLiteral("Quote esistenti e nuove: sopra/sotto seguono il verso di lettura.\nAl "
                                  "centro, la linea si interrompe sotto il valore."),
                   &dialog);
    textHint->setWordWrap(false);
    textHint->setMinimumHeight(textHint->fontMetrics().lineSpacing() * 2 + 8);
    arrows->addRow(textHint);
    auto *spacingHint =
        new QLabel(QStringLiteral("Distanze sul foglio, indipendenti dalla scala.\nLa distanza iniziale vale "
                                  "all’inserimento; il testo resta trascinabile."),
                   &dialog);
    spacingHint->setWordWrap(false);
    spacingHint->setMinimumHeight(spacingHint->fontMetrics().lineSpacing() * 2 + 8);
    arrows->addRow(spacingHint);
    auto *views = tab(QStringLiteral("Viste"));
    auto *gap = size("drawingStyleTitleGap", initial.titleGap, 0, 100);
    views->addRow(QStringLiteral("Distanza snap del nome:"), gap);
    auto *snaps = new QCheckBox(QStringLiteral("Snap del nome negli otto punti intorno alla vista"), &dialog);
    snaps->setObjectName("drawingStyleTitleSnaps");
    snaps->setChecked(initial.titleSnaps);
    views->addRow(snaps);
    auto *hint =
        new QLabel(QStringLiteral("Trascina la geometria per spostare la vista con anteprima. Trascina il "
                                  "nome per spostarlo separatamente; Alt esclude gli snap. Il comando "
                                  "Ripristina posizione nome torna alla posizione automatica."),
                   &dialog);
    hint->setWordWrap(true);
    views->addRow(hint);
    auto *preview = new QGraphicsView(&dialog);
    preview->setObjectName("drawingStylePreview");
    preview->setMinimumHeight(125);
    preview->setBackgroundBrush(Qt::white);
    preview->setRenderHint(QPainter::Antialiasing);
    QGraphicsScene previewScene;
    preview->setScene(&previewScene);
    layout->addWidget(preview);
    const auto candidate = [&] {
        const double height = length->value() == displayedArrowHeight ? initial.arrowLength : length->value(),
                     base = width->value() == displayedArrowWidth ? initial.arrowBaseWidth() : width->value();
        return DrawingStyle{
            font->currentFont().family(),
            dimension->value(),
            title->value(),
            height,
            gap->value(),
            DrawingArrowStyle(arrow->currentIndex()),
            snaps->isChecked(),
            extensionGap->value(),
            dimensionOffset->value(),
            DrawingTextOrientation(textOrientation->currentIndex()),
            DrawingTextPosition(textPosition->currentIndex()),
            textGap->value(),
            std::abs(base - (arrow->currentIndex() == int(DrawingArrowStyle::Tick) ? height : .65 * height)) <
                    1e-9
                ? 0
                : base};
    };
    const auto refresh = [&] {
        const auto style = candidate();
        previewScene.clear();
        QPixmap image(450, 250);
        image.fill(Qt::transparent);
        QPainter sketch(&image);
        sketch.setRenderHint(QPainter::Antialiasing);
        sketch.setPen(QPen(QColor("#27445e"), 3));
        const double factor = std::min(240 / style.arrowLength, 135 / style.arrowBaseWidth());
        const double h = style.arrowLength * factor, b = style.arrowBaseWidth() * factor;
        const QPointF tip(65, 100), upper(65 + h, 100 - b / 2), lower(65 + h, 100 + b / 2);
        QPainterPath triangle;
        triangle.moveTo(upper);
        triangle.lineTo(tip);
        triangle.lineTo(lower);
        if (style.arrow != DrawingArrowStyle::Open)
            triangle.closeSubpath();
        sketch.setBrush(style.arrow == DrawingArrowStyle::Filled ? QBrush(QColor("#27445e"))
                                                                 : QBrush(Qt::NoBrush));
        sketch.drawPath(triangle);
        sketch.setBrush(Qt::NoBrush);
        sketch.setPen(QPen(QColor("#1677bd"), 2));
        sketch.drawLine(QPointF(65, 195), QPointF(65 + h, 195));
        for (double x : {65., 65 + h})
            sketch.drawLine(QPointF(x, 180), QPointF(x, 205));
        sketch.drawLine(QPointF(65 + h + 35, upper.y()), QPointF(65 + h + 35, lower.y()));
        for (double y : {upper.y(), lower.y()})
            sketch.drawLine(QPointF(65 + h + 25, y), QPointF(65 + h + 45, y));
        QFont font = dialog.font();
        font.setPixelSize(22);
        sketch.setFont(font);
        sketch.drawText(QRectF(30, 210, 350, 35), Qt::AlignCenter,
                        QStringLiteral("H = %1 mm").arg(style.arrowLength));
        sketch.drawText(QRectF(65 + h + 46, 82, 110, 40), Qt::AlignLeft | Qt::AlignVCenter,
                        QStringLiteral("B %1").arg(style.arrowBaseWidth()));
        sketch.end();
        diagram->setPixmap(image.scaled(225, 125, Qt::KeepAspectRatio, Qt::SmoothTransformation));

        const auto demo = [&](QPointF a, QPointF b, QPointF shift, const QString &value) {
            const auto p = a + shift, q = b + shift;
            const auto anchor = (p + q) / 2;
            previewScene.addLine(QLineF(a, b), QPen(Qt::black, .5));
            for (auto pair : {qMakePair(a, p), qMakePair(b, q)}) {
                const auto d = pair.second - pair.first;
                const double length = std::hypot(d.x(), d.y());
                if (length > style.extensionGap)
                    previewScene.addLine(QLineF(pair.first + d * (style.extensionGap / length), pair.second),
                                         QPen(Qt::black, .22));
            }
            QPainterPath dimensionPath;
            dimensionPath.moveTo(p);
            dimensionPath.lineTo(q);
            for (auto point : {p, q})
                previewScene.addPath(drawingArrowPath(style, point, anchor), QPen(Qt::black, .22),
                                     style.arrow == DrawingArrowStyle::Filled ? QBrush(Qt::black)
                                                                              : QBrush(Qt::NoBrush));
            auto *label = previewScene.addSimpleText(value);
            label->setFont(drawingFont(style));
            label->setScale(style.dimensionHeight / 12);
            placeDrawingDimensionText(label, style, anchor, q - p);
            label->setZValue(2);
            auto *mask = previewScene.addPath(drawingDimensionTextMask(label), QPen(Qt::NoPen), Qt::NoBrush);
            mask->setZValue(1);
            previewScene.addPath(drawingDimensionStroke(dimensionPath, drawingDimensionTextMask(label)),
                                 QPen(Qt::black, .22));
        };
        const double lineY = std::max(8., style.dimensionOffset);
        demo({0, 0}, {45, 0}, {0, lineY},
             QLocale().toString(20., 'f', 0) + QStringLiteral(" ±") + QLocale().toString(.1, 'f', 2) +
                 QStringLiteral(" mm"));
        demo({65, 0}, {65, 25}, {12, 0}, QStringLiteral("25 mm"));
        auto *name = previewScene.addSimpleText(QStringLiteral("Vista A (1:1)"));
        name->setFont(drawingFont(style));
        name->setScale(style.viewTitleHeight / 12);
        name->setPos(8, std::max(lineY, 25.) + 8);
        previewScene.setSceneRect(previewScene.itemsBoundingRect().adjusted(-3, -3, 3, 3));
        preview->fitInView(previewScene.sceneRect(), Qt::KeepAspectRatio);
    };
    for (auto *spin : {dimension, title, length, width, gap, extensionGap, dimensionOffset, textGap})
        QObject::connect(spin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
                         [&](double) { refresh(); });
    QObject::connect(textOrientation, qOverload<int>(&QComboBox::currentIndexChanged), &dialog,
                     [&](int) { refresh(); });
    QObject::connect(textPosition, qOverload<int>(&QComboBox::currentIndexChanged), &dialog,
                     [&](int) { refresh(); });
    QObject::connect(font, &QFontComboBox::currentFontChanged, &dialog, [&](const QFont &) { refresh(); });
    QObject::connect(arrow, qOverload<int>(&QComboBox::currentIndexChanged), &dialog,
                     [&](int) { refresh(); });
    auto *error = new QLabel(&dialog);
    error->setObjectName("drawingOptionsError");
    error->setWordWrap(true);
    layout->addWidget(error);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, &dialog);
    layout->addWidget(buttons);
    buttons->button(QDialogButtonBox::RestoreDefaults)->setText(QStringLiteral("Ripristina predefiniti"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Annulla"));
    QObject::connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog, [&] {
        const DrawingStyle d;
        font->setCurrentFont(drawingFont(d));
        dimension->setValue(d.dimensionHeight);
        title->setValue(d.viewTitleHeight);
        length->setValue(d.arrowLength);
        width->setValue(d.arrowBaseWidth());
        gap->setValue(d.titleGap);
        arrow->setCurrentIndex(int(d.arrow));
        snaps->setChecked(d.titleSnaps);
        extensionGap->setValue(d.extensionGap);
        dimensionOffset->setValue(d.dimensionOffset);
        textOrientation->setCurrentIndex(int(d.dimensionTextOrientation));
        textPosition->setCurrentIndex(int(d.dimensionTextPosition));
        textGap->setValue(d.dimensionTextGap);
        refresh();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const auto result = apply(candidate());
        error->setText(result);
        if (result.isEmpty())
            dialog.accept();
    });
    dialog.resize(780, 650);
    QTimer::singleShot(0, &dialog, refresh);
    dialog.exec();
}
} // namespace ForgeCad

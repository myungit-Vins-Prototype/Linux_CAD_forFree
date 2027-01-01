#include "forgeCad2026_dialogs_common.h"
#include "cad_icons.h"
#include "cad_shape_analysis.h"
#include <QElapsedTimer>

void addPreviewInspection(CadViewport *viewport, QDialog &dialog, QFormLayout *form,
                          const std::function<QString(ForgeCad::Kernel::FairingPlane)> &addPlane) {
    if (!viewport) return;
    using Lines = ForgeCad::PreviewInspectionOptions::Lines;
    struct Comparison {
        ForgeCad::SectionTracePtr current, saved;
    };
    auto comparison = std::make_shared<Comparison>();
    auto *tabs = dialog.findChild<QTabWidget *>("functionPanelTabs");
    auto *box = new QWidget(&dialog);
    box->setObjectName("previewInspection");
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(2, 12, 4, 8);
    layout->setSpacing(9);
    if (tabs) {
        auto *page = new QScrollArea(tabs);
        page->setObjectName("previewInspectionPage");
        page->setWidgetResizable(true);
        page->setFrameShape(QFrame::NoFrame);
        page->viewport()->setAutoFillBackground(false);
        page->setWidget(box);
        box->setAutoFillBackground(false);
        tabs->addTab(page, ForgeCad::commandIcon("shapeAnalysis"), QStringLiteral("Analisi"));
    } else {
        form->addRow(box);
    }
    const auto note = [&](const QString &text) {
        auto *label = new QLabel(text, box);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        layout->addWidget(label);
        return label;
    };
    const auto heading = [&](const QString &text) {
        auto *label = note(text);
        auto font = label->font();
        font.setBold(true);
        label->setFont(font);
    };
    const auto rule = [&] {
        auto *line = new QFrame(box);
        line->setFrameShape(QFrame::HLine);
        line->setFrameShadow(QFrame::Sunken);
        layout->addWidget(line);
    };
    const auto slider = [&](const char *name, const QString &caption, int lo, int hi, int value) {
        auto *container = new QWidget(box);
        auto *row = new QHBoxLayout(container);
        row->setContentsMargins(0,0,0,0);
        auto *label = new QLabel(caption,box);
        auto *bar = new QSlider(Qt::Horizontal,box);
        auto *spin = new QSpinBox(box);
        spin->setObjectName(name);
        spin->setAccessibleName(caption);
        bar->setAccessibleName(caption);
        label->setBuddy(spin);
        spin->setRange(lo,hi);
        bar->setRange(lo,hi);
        spin->setValue(value);
        bar->setValue(value);
        QObject::connect(bar,&QSlider::valueChanged,spin,&QSpinBox::setValue);
        QObject::connect(spin,&QSpinBox::valueChanged,bar,&QSlider::setValue);
        label->setMinimumWidth(label->fontMetrics().horizontalAdvance(QStringLiteral("Direzione"))+6);
        spin->setMinimumWidth(spin->fontMetrics().horizontalAdvance(QStringLiteral("−180°"))+34);
        row->addWidget(label);
        row->addWidget(bar,1);
        row->addWidget(spin);
        layout->addWidget(container);
        return spin;
    };
    heading(QStringLiteral("Riflessi"));
    auto *zebra = new QCheckBox(QStringLiteral("Zebra"), box);
    zebra->setObjectName("previewZebra");
    auto *animate = new QCheckBox(QStringLiteral("Anima riflessi"), box);
    animate->setObjectName("previewAnimateZebra");
    animate->setToolTip(QStringLiteral("Ruota le strisce. Disattiva per fermarle all’angolo corrente."));
    auto *reflections = new QHBoxLayout;
    reflections->addWidget(zebra);
    reflections->addWidget(animate);
    layout->addLayout(reflections);
    auto *angle = slider("previewZebraAngle",QStringLiteral("Direzione"),-180,180,0);
    angle->setSuffix(QStringLiteral("°"));
    angle->setSingleStep(5);
    auto *frequency = slider("previewZebraFrequency",QStringLiteral("Densità"),1,80,12);
    auto *timer = new QTimer(box);
    timer->setInterval(33);
    timer->setTimerType(Qt::PreciseTimer);
    QObject::connect(&dialog, &QDialog::finished, timer, &QTimer::stop);
    // Il tempo reale evita di rallentare la rotazione sui modelli più pesanti.
    auto elapsed = std::make_shared<QElapsedTimer>();
    QObject::connect(timer, &QTimer::timeout, box, [angle, elapsed, fraction = 0.]() mutable {
        fraction += .030 * double(elapsed->restart() % 12000); // 30°/s, un giro ogni 12 s
        const int step = int(fraction);
        fraction -= step;
        angle->setValue((angle->value()+180+step)%360-180);
    });
    QObject::connect(animate, &QCheckBox::toggled, box, [=](bool run) {
        if (run) { zebra->setChecked(true); elapsed->start(); timer->start(); }
        else timer->stop();
    });
    QObject::connect(zebra, &QCheckBox::toggled, box, [=](bool on) {
        if (!on) animate->setChecked(false);
    });
    rule();
    heading(QStringLiteral("Curvatura"));
    auto *lines = new QComboBox(box);
    lines->setObjectName("previewCurvature");
    lines->setAccessibleName(QStringLiteral("Curvatura in anteprima"));
    lines->addItems({QStringLiteral("Senza linee"), QStringLiteral("Linee di curvatura"), QStringLiteral("Pettini U/V"),
                     QStringLiteral("Sezione X · piano YZ"), QStringLiteral("Sezione Y · piano XZ"),
                     QStringLiteral("Sezione Z · piano XY"), QStringLiteral("Giunzioni tra facce"),
                     QStringLiteral("Sezione obliqua")});
    layout->addWidget(lines);
    const auto orientation=[&](const char *name,const QString &label,double limit,double initial) {
        auto *spin=new QDoubleSpinBox(box);
        spin->setObjectName(name);
        spin->setPrefix(label);
        spin->setSuffix(QStringLiteral("°"));
        spin->setRange(-limit,limit);
        spin->setDecimals(4);
        spin->setKeyboardTracking(false);
        spin->setValue(initial);
        layout->addWidget(spin);
        return spin;
    };
    auto *azimuth=orientation("previewSectionAzimuth",QStringLiteral("Azimut  "),180,30);
    auto *elevation=orientation("previewSectionElevation",QStringLiteral("Elevazione  "),90,45);
    auto *angles=note(QStringLiteral("Normale al piano. Azimut da X verso Y, elevazione dal piano XY verso Z. La quota è misurata lungo la normale dall’origine."));

    auto *density = slider("previewLineDensity",QStringLiteral("Densità"),1,16,5);
    auto *position = slider("previewSectionPercent",QStringLiteral("Posizione"),1,99,50);
    position->setToolTip(QStringLiteral("Posizione indicativa nell’ingombro delle facce visibili. Il rapporto indica la quota effettiva."));
    position->setSuffix(QStringLiteral(" %"));
    auto *fixed = new QCheckBox(QStringLiteral("Quota fissa nel modello"), box);
    fixed->setObjectName("previewSectionFixed");
    layout->addWidget(fixed);
    auto *coordinate = new QDoubleSpinBox(box);
    coordinate->setObjectName("previewSectionCoordinate");
    coordinate->setRange(-1e9,1e9);
    coordinate->setDecimals(8);
    coordinate->setSuffix(QStringLiteral(" mm"));
    coordinate->setKeyboardTracking(false);
    layout->addWidget(coordinate);
    auto *scale = new QDoubleSpinBox(box);
    scale->setObjectName("previewCombScale");
    scale->setRange(0, 1e9);
    scale->setDecimals(2);
    scale->setPrefix(QStringLiteral("Scala  "));
    scale->setSuffix(QStringLiteral(" mm²"));
    scale->setSpecialValueText(QStringLiteral("Scala automatica"));
    scale->setKeyboardTracking(false);
    scale->setToolTip(QStringLiteral("Lunghezza dei denti = scala per curvatura. Zero per la scala automatica."));
    layout->addWidget(scale);
    auto *peaks = new QCheckBox(QStringLiteral("Verifica massimi NURBS tra i campioni"),box);
    peaks->setObjectName("previewSectionPeaks");
    peaks->setToolTip(QStringLiteral("Calcola un intervallo per il massimo di |κ| sulla sezione di ogni supporto NURBS attraversato. Include le parti esterne ai rifili. Il controllo può richiedere alcuni secondi."));
    layout->addWidget(peaks);
    auto *inflections = new QCheckBox(QStringLiteral("Verifica flessi NURBS tra i campioni"),box);
    inflections->setObjectName("previewSectionInflections");
    inflections->setToolTip(QStringLiteral("Isola i cambi di segno della curvatura anche fra due denti. Le crocette magenta indicano i flessi interni alla faccia. Un contatto con lo zero senza cambio di segno non viene contato."));
    layout->addWidget(inflections);
    auto *through = new QCheckBox(QStringLiteral("Mostra anche le linee nascoste"), box);
    through->setObjectName("previewLinesThrough");
    layout->addWidget(through);
    auto *legend = note({});
    auto *info = note({});
    info->setObjectName("previewInspectionInfo");
    info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *hold = new QCheckBox(QStringLiteral("Confronta con questa sezione"),box);
    hold->setObjectName("previewSectionHold");
    hold->setToolTip(QStringLiteral("Blocca piano, densità e scala. Modifica i parametri per vedere il profilo precedente in verde."));
    hold->setEnabled(false);
    layout->addWidget(hold);
    QPushButton *use=nullptr;
    QLabel *feedback=nullptr;
    if (addPlane) {
        use=new QPushButton(QStringLiteral("Usa questo piano per regolarizzare"),box);
        use->setObjectName("previewSectionGuide");
        use->setAutoDefault(false);
        use->setEnabled(false);
        layout->addWidget(use);
        feedback=note({});
        feedback->hide();
        QObject::connect(use,&QPushButton::clicked,box,[=] {
            auto trace=comparison->current;
            if (!trace) return;
            ForgeCad::Kernel::FairingPlane cut;
            if (lines->currentIndex()==int(Lines::Oblique))
                cut={3,trace->coordinate,azimuth->value(),elevation->value()};
            else cut={lines->currentIndex()-int(Lines::SectionX),trace->coordinate};
            if (!cut.valid()) return;
            feedback->setText(addPlane(cut));
            feedback->show();
        });
    }
    auto *reference = note({});
    reference->setObjectName("previewSectionReference");
    reference->setTextInteractionFlags(Qt::TextSelectableByMouse);
    reference->setVisible(false);
    QObject::connect(hold,&QCheckBox::toggled,box,[=](bool on) {
        comparison->saved = on ? comparison->current : nullptr;
        reference->setText(on ? QStringLiteral("Prima, in verde · ")+info->text() : QString());
        reference->setVisible(on);
        hold->setEnabled(on || bool(comparison->current));
        for (auto *row : {position->parentWidget(),density->parentWidget()}) row->setEnabled(!on);
        fixed->setEnabled(!on);
        coordinate->setEnabled(!on);
        azimuth->setEnabled(!on);
        elevation->setEnabled(!on);
        scale->setEnabled(!on);
    });
    rule();
    auto *reset = new QPushButton(QStringLiteral("Disattiva analisi"), box);
    reset->setObjectName("previewInspectionReset");
    reset->setAutoDefault(false);
    layout->addWidget(reset);
    note(QStringLiteral("L’analisi rimane visibile mentre modifichi i parametri e si chiude con il pannello."));
    layout->addStretch();
    const auto showOptions = [=] {
        const int mode = lines->currentIndex();
        const bool oblique=mode==int(Lines::Oblique);
        const bool section=oblique || (mode>=int(Lines::SectionX) && mode<=int(Lines::SectionZ));
        azimuth->setVisible(oblique);
        elevation->setVisible(oblique);
        angles->setVisible(oblique);
        const bool joints = mode == int(Lines::Joints);
        position->parentWidget()->setVisible(section && !fixed->isChecked());
        fixed->setVisible(section);
        coordinate->setVisible(section && fixed->isChecked());
        density->parentWidget()->setVisible(mode != 0 && !joints);
        density->setToolTip(section ? QStringLiteral("Intervalli per tratto di sezione = densità × 20")
                                    : QStringLiteral("Densità delle linee per ogni famiglia"));
        scale->setVisible(mode == int(Lines::Combs) || section);
        peaks->setVisible(section);
        inflections->setVisible(section);
        hold->setVisible(section);
        if (use) use->setVisible(section);
        through->setEnabled(mode != 0);
        info->setVisible(mode != 0);
        legend->setVisible(mode != 0);
        legend->setText(joints
            ? QStringLiteral("Giunti fra facce. Rosso oltre 0,00001 mm o 0,1°, arancio oltre 0,001 mm⁻¹, verde entro soglia, grigio se incerto.")
            : section
            ? QStringLiteral("Pettine nel piano di taglio. Estremi in arancio, cambi di segno in magenta. Valori campionati.")
            : mode == 1
            ? QStringLiteral("Ciano e magenta seguono le due direzioni principali sulla superficie.")
            : QStringLiteral("I pettini mostrano la curvatura normale a U costante in ciano e a V costante in magenta."));
        reset->setEnabled(zebra->isChecked() || mode != 0);
    };
    showOptions();
    QObject::connect(reset, &QPushButton::clicked, box, [=] {
        zebra->setChecked(false);
        lines->setCurrentIndex(0);
    });
    const auto change = [=] {
        // Il viewport invalida la traccia solo per un ricalcolo effettivo.
        // Bloccare il confronto e animare la zebra conservano il taglio.
        if (feedback) feedback->hide();
        ForgeCad::PreviewInspectionOptions options;
        options.zebra = zebra->isChecked();
        options.angle = float(angle->value() * (3.14159265358979323846 / 180.0));
        options.frequency = float(frequency->value());
        options.lines = ForgeCad::PreviewInspectionOptions::Lines(lines->currentIndex());
        options.density = density->value();
        options.through = through->isChecked();
        if (options.section()) {
            options.verifySectionPeak=peaks->isChecked();
            options.verifySectionInflections=inflections->isChecked();
            options.reference = comparison->saved;
            if (options.lines==Lines::Oblique) {
                options.azimuth=azimuth->value();
                options.elevation=elevation->value();
            }
            if (fixed->isChecked()) options.sectionCoordinate = coordinate->value();
            else options.sectionPercent = position->value();
        }
        if (options.section() || options.lines == Lines::Combs) options.scale = scale->value();
        viewport->setPreviewInspection(options, [comparison, pin = QPointer<QPushButton>(use), label = QPointer<QLabel>(info), keep = QPointer<QCheckBox>(hold)]
                                         (const QString &message, ForgeCad::SectionTracePtr trace) {
            comparison->current = std::move(trace);
            if (label) {
                label->setText(message);
                // Il rapporto asincrono può sostituire una sola riga di attesa.
                label->parentWidget()->layout()->activate();
            }
            if (pin) pin->setEnabled(bool(comparison->current));
            if (keep) keep->setEnabled(keep->isChecked() || bool(comparison->current));
        });
    };
    QObject::connect(zebra, &QCheckBox::toggled, box, showOptions);
    QObject::connect(zebra, &QCheckBox::toggled, box, change);
    QObject::connect(lines, &QComboBox::currentIndexChanged, box, [=] {
        hold->setChecked(false);
        showOptions();
        change();
    });
    QObject::connect(hold, &QCheckBox::toggled, box, change);
    QObject::connect(fixed, &QCheckBox::toggled, box, showOptions);
    QObject::connect(peaks, &QCheckBox::toggled, box, change);
    QObject::connect(inflections, &QCheckBox::toggled, box, change);
    QObject::connect(through, &QCheckBox::toggled, box, change);
    QObject::connect(fixed, &QCheckBox::toggled, box, change);
    for (auto *spin:{coordinate,azimuth,elevation})
        QObject::connect(spin,&QDoubleSpinBox::valueChanged,box,change);
    for (auto *spin : {angle, frequency, density, position}) QObject::connect(spin, &QSpinBox::valueChanged, box, change);
    QObject::connect(scale, &QDoubleSpinBox::valueChanged, box, change);
}

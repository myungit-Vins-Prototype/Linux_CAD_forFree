#include "cad_datum.h"
#include "cad_expression.h"
#include "cad_fillet_paths.h"
#include "cad_icons.h"
#include "cad_topology_ref.h"
#include "fk_blend.h"
#include "forgeCad2026_dialogs.h"
#include "fk_precision.h"
#include <QHeaderView>
#include "forgeCad2026_fillet_suggestions.h"
#include <QScrollArea>
#include <QTabWidget>
#include <QTableWidget>
#include <algorithm>
#include <cmath>

namespace {
const QColor cyan(99, 211, 255), amber(255, 192, 104), green(124, 222, 185),
    pink(218, 161, 255);
QIcon modeIcon(int mode, bool chamfer) {
  QPixmap px(40, 40);
  px.fill(Qt::transparent);
  QPainter p(&px);
  p.setRenderHint(QPainter::Antialiasing);
  const QColor c[] = {cyan, pink, green, amber};
  p.setPen(QPen(c[mode], 2.5, Qt::SolidLine, Qt::RoundCap));
  if (mode == 0) {
    p.drawLine(7, 32, 7, 20);
    p.drawLine(20, 7, 32, 7);
    if (chamfer) p.drawLine(7, 20, 20, 7);
    else p.drawArc(QRectF(7, 7, 26, 26), 90 * 16, 90 * 16);
  }
  if (mode == 1 && chamfer) {
    QPainterPath a;
    a.moveTo(5, 28);
    a.quadTo(20, 2, 35, 28);
    p.drawPath(a);
    p.drawLine(5, 33, 35, 33);
  } else if (mode == 1) {
    for (int i = 0; i < 3; ++i) {
      QPainterPath a;
      a.moveTo(7, 32);
      a.cubicTo(7, 12 + i * 5, 12 + i * 5, 7, 32, 7);
      p.drawPath(a);
    }
  }
  if (mode == 2) {
    QPainterPath a;
    a.moveTo(5, 30);
    a.cubicTo(14, 2, 27, 2, 35, 30);
    p.drawPath(a);
    for (auto v : {QPointF(5, 30), QPointF(20, 9), QPointF(35, 30)}) {
      p.setBrush(c[mode]);
      p.drawEllipse(v, 2.5, 2.5);
    }
  }
  if (mode == 3) {
    p.setBrush(QColor(255, 192, 104, 40));
    p.drawPolygon(QPolygonF{{5, 28}, {5, 10}, {18, 6}, {18, 24}});
    p.setBrush(QColor(99, 211, 255, 50));
    p.drawPolygon(QPolygonF{{22, 24}, {22, 6}, {35, 10}, {35, 28}});
    if (chamfer) p.drawLine(12, 20, 28, 16);
    else p.drawArc(QRectF(12, 16, 16, 12), 0, 180 * 16);
  }
  return QIcon(px);
}

QIcon mixedVertexIcon() {
  QPixmap px(96, 96);
  px.fill(Qt::transparent);
  QPainter p(&px);
  p.setRenderHint(QPainter::Antialiasing);
  p.scale(2.4, 2.4);
  const QPointF center(20, 19);
  const QPointF ends[] = {{2, 11}, {26, 3}, {38, 25}, {14, 35}};
  const QColor faces[] = {{70, 126, 160}, {35, 68, 96}, {53, 99, 135}, {40, 78, 111}};
  for (int i = 0; i < 4; ++i) {
    p.setPen(QPen(QColor(23, 51, 75), 1));
    p.setBrush(faces[i]);
    p.drawPolygon(QPolygonF{center, ends[i], ends[(i + 1) % 4]});
  }
  p.setPen(Qt::NoPen);
  for (int i = 0; i < 4; ++i) {
    const auto d = ends[i] - center;
    const QPointF w(-d.y() * .13, d.x() * .13);
    p.setBrush(i % 2 ? green : cyan);
    p.drawPolygon(QPolygonF{center, ends[i] - w, ends[i] + w});
  }
  p.setPen(QPen(QColor(70, 48, 16), 1.2));
  p.setBrush(amber);
  p.drawEllipse(center, 3.2, 3.2);
  return QIcon(px);
}

class BlendDiagram final : public QWidget {
public:
  int mode;
  int count = 5;
  bool chamfer = false;
  bool showMixed = false;
  bool completeVertex = false;
  double rho = .4, endDistance = 1., centerDistance = 1.5;
  explicit BlendDiagram(int m, QWidget *parent = nullptr)
      : QWidget(parent), mode(m) {
    setFixedHeight(mode == 0 || mode == 2 ? 172 : 211);
  }
  QPointF project(double x, double y, double z) const {
    return {118 + 34 * x - 18 * y, 166 - 25 * z - 9 * y};
  }
  double radius(double x) const {
    if (chamfer && mode == 1) {
      const auto d = ForgeCad::Kernel::chamferConicDistance(x / 8., endDistance, centerDistance, rho / (1. - rho));
      return 1.45 * d.first / std::max(endDistance, centerDistance);
    }
    return mode == 2 ? .35 + .92 * std::pow(std::sin(M_PI * x / 8), 2) : .95;
  }
  QPointF crossPoint(double x, double v) const {
    if (chamfer)
      return project(x, radius(x) * v, 3 - radius(x) * (1 - v));
    const double r = radius(x), w = mode == 1 ? rho / (1 - rho) : std::sqrt(.5);
    const double d = (1 - v) * (1 - v) + 2 * w * v * (1 - v) + v * v;
    const double y = r * v * v / d, z = (3 - r) * (1 - v) * (1 - v) / d +
                                        3 * (2 * w * v * (1 - v) + v * v) / d;
    return project(x, y, z);
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    const bool light = palette().color(QPalette::Window).lightness() >= 128;
    const QColor ink = light ? QColor(64, 84, 102) : QColor(157, 176, 196);
    const QColor cyan = light ? QColor(0, 112, 155) : ::cyan;
    const QColor green = light ? QColor(12, 119, 81) : ::green;
    const QColor pink = light ? QColor(125, 57, 165) : ::pink;
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(0, 0);
    p.scale(width() / 510., 1.);
    p.setPen(Qt::NoPen);
    p.setBrush(light ? QColor(Qt::white) : QColor(21, 29, 40));
    p.drawRoundedRect(QRectF(0, 0, 510, height()), 9, 9);
    if (chamfer && mode == 1) p.scale(1., height() / 211.);
    p.setPen(ink);
    p.setFont(QFont("Sans", 8));
    if (showMixed) {
      // Quattro fasce rastremate, in vista obliqua, su fianchi alternati.
      p.setFont(QFont("Sans", 10, QFont::DemiBold));
      p.drawText(QRectF(15, 8, 480, 20), completeVertex
          ? (chamfer ? QStringLiteral("DISTANZA A ZERO   ·   VERTICE SELEZIONATO") : QStringLiteral("RAGGIO A ZERO   ·   VERTICE SELEZIONATO"))
          : QStringLiteral("SELEZIONA TUTTI I RAMI DI UN VERTICE (ALMENO 4)"));
      const QPointF center(190, 97);
      const QPointF tips[] = {{39,64},{243,40},{339,123},{135,156}};
      const QColor sides[] = {QColor(82,141,177), QColor(37,71,99),
                              QColor(54,101,135), QColor(43,83,115)};
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(23,51,75));
      p.drawPolygon(QPolygonF{tips[0], tips[3], tips[2], tips[2]+QPointF(0,14),
                              tips[3]+QPointF(0,14), tips[0]+QPointF(0,14)});
      for (int i=0; i<4; ++i) {
        p.setPen(QPen(sides[i],1));
        p.setBrush(sides[i]);
        p.drawPolygon(QPolygonF{center,tips[i],tips[(i+1)%4]});
      }
      for (int i=0; i<4; ++i) {
        const QPointF d = tips[i]-center;
        const QPointF offset(-d.y()*.064,d.x()*.064);
        const QColor color = i%2 ? ::green : ::cyan;
        QLinearGradient g(tips[i]-offset,tips[i]+offset);
        g.setColorAt(0,color.darker(165));
        g.setColorAt(i%2 ? .72 : .28,color.lighter(135));
        g.setColorAt(1,color.darker(125));
        QPainterPath strip(center);
        strip.cubicTo(center+.42*d, tips[i]-.35*d-offset, tips[i]-offset);
        strip.lineTo(tips[i]+offset);
        strip.cubicTo(tips[i]-.35*d+offset,center+.42*d,center);
        p.fillPath(strip,g);
      }
      const QColor highlight = light ? QColor(155,76,0) : amber;
      p.setPen(QPen(highlight,1.8));
      p.drawLine(center,QPointF(370,97));
      p.setBrush(amber);
      p.drawEllipse(center,5,5);
      p.setFont(QFont("Sans",12,QFont::Bold));
      p.drawText(QRectF(382,82,110,30),Qt::AlignVCenter,chamfer ? QStringLiteral("D = 0") : QStringLiteral("R = 0"));
      p.setFont(QFont("Sans",10,QFont::DemiBold));
      p.setPen(cyan);
      p.drawText(QRectF(369,44,135,25),Qt::AlignVCenter,chamfer ? QStringLiteral("Distanza") : QStringLiteral("Raggio"));
      p.setPen(green);
      p.drawText(QRectF(369,126,135,25),Qt::AlignVCenter,QStringLiteral("in punta"));
      return;
    }
    const QString titles[] = {
        "SEZIONE CIRCOLARE COSTANTE", "FORMA DELLA SEZIONE CONICA",
        "RAGGI AI PUNTI EQUIDISTANTI", "RACCORDO TRA DUE FACCE"};
    const QString bevelTitles[] = {"SMUSSO A DISTANZA COSTANTE", "DISTANZA CONICA LUNGO IL BORDO",
                                  "DISTANZE AI PUNTI EQUIDISTANTI", "SMUSSO TRA DUE FACCE"};
    p.drawText(QRectF(14, 10, 480, 20), chamfer ? bevelTitles[mode] : titles[mode]);
    const auto face = [&](const QPolygonF &poly, QColor color) {
      p.setPen(QPen(QColor(79, 132, 168), 1));
      p.setBrush(color);
      p.drawPolygon(poly);
    };
    QPolygonF front, top;
    front << project(0, 0, 0) << project(8, 0, 0);
    for (int i = 32; i >= 0; --i) {
      double x = i / 4.;
      front << project(x, 0, 3 - radius(x));
    }
    top << project(0, 3, 3) << project(8, 3, 3);
    for (int i = 32; i >= 0; --i) {
      double x = i / 4.;
      top << project(x, radius(x), 3);
    }
    face(front, mode == 3 ? QColor(124, 88, 48) : QColor(36, 79, 114));
    face(top, QColor(48, 108, 143));
    QPainterPath ribbon;
    ribbon.moveTo(crossPoint(0, 0));
    for (int k = 1; k <= 64; ++k)
      ribbon.lineTo(crossPoint(k / 8., 0));
    for (int k = 1; k <= 32; ++k)
      ribbon.lineTo(crossPoint(8, k / 32.));
    for (int k = 63; k >= 0; --k)
      ribbon.lineTo(crossPoint(k / 8., 1));
    for (int k = 31; k >= 0; --k)
      ribbon.lineTo(crossPoint(0, k / 32.));
    ribbon.closeSubpath();
    QLinearGradient glow(crossPoint(4, 0), crossPoint(4, 1));
    glow.setColorAt(0, mode == 3 ? QColor(49, 128, 112) : QColor(38, 126, 176));
    glow.setColorAt(.55,
                    mode == 3 ? QColor(120, 224, 184) : QColor(100, 215, 250));
    glow.setColorAt(1, mode == 3 ? QColor(54, 160, 126) : QColor(42, 157, 204));
    p.fillPath(ribbon, glow);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(mode == 3 ? green : cyan, 1.8));
    for (double v : {0., 1.}) {
      QPainterPath line;
      line.moveTo(crossPoint(0, v));
      for (int k = 1; k <= 64; ++k)
        line.lineTo(crossPoint(k / 8., v));
      p.drawPath(line);
    }
    for (double x : {0., 8.}) {
      QPainterPath line;
      line.moveTo(crossPoint(x, 0));
      for (int i = 1; i <= 32; ++i)
        line.lineTo(crossPoint(x, i / 32.));
      p.drawPath(line);
    }
    const auto note = [&](QPointF at, QString text, QColor c) {
      p.setFont(QFont("Sans", 9, QFont::DemiBold));
      p.setPen(c);
      p.drawText(QRectF(at.x(), at.y(), 130, 19), text);
    };
    if (mode == 0) {
      QPointF a = crossPoint(5, .55);
      p.setPen(QPen(amber, 1.4));
      p.drawLine(a, a + QPointF(31, -31));
      p.setBrush(amber);
      p.drawEllipse(a, 2.3, 2.3);
      note(a + QPointF(31, -47), chamfer ? "D costante" : "R costante", light ? QColor(145, 68, 0) : amber);
    }
    if (mode == 1 && chamfer) {
      for (double x : {0., 4., 8.}) {
        const QColor color = x == 4. ? pink : cyan;
        p.setPen(QPen(color, 2.));
        p.drawLine(crossPoint(x, 0), crossPoint(x, 1));
        const auto at = crossPoint(x, .5);
        p.setBrush(color);
        p.drawEllipse(at, 3., 3.);
        p.drawLine(at, QPointF(at.x(), 44));
        note({at.x() - 34, 24}, x == 4. ? "D centro" : "D estremi", color);
      }
      p.setPen(ink);
      p.drawText(QRectF(8, 177, 494, 22), Qt::AlignCenter, QStringLiteral("Taglio rettilineo in ogni sezione"));
    } else if (mode == 1) {
      note({338, 39}, QStringLiteral("ρ = %1").arg(rho, 0, 'g', 4), pink);
      p.setFont(QFont("Sans", 8));
      const QColor cs[] = {cyan, green, pink};
      const QString names[] = {"Ellisse", "Parabola", "Iperbole"};
      for (int i = 0; i < 3; ++i) {
        p.setPen(QPen(cs[i], 2));
        QPainterPath path;
        path.moveTo(31 + i * 151, 190);
        path.cubicTo(31 + i * 151, 168 + i * 4, 48 + i * 151, 166, 66 + i * 151,
                     166);
        p.drawPath(path);
        p.drawText(QRectF(75 + i * 151, 174, 92, 20), names[i]);
      }
    } else if (mode == 2) {
      for (int i = 0; i < count; ++i) {
        double x = 8. * i / (count - 1);
        const auto at = crossPoint(x, .52);
        p.setBrush(amber);
        p.setPen(QPen(QColor(28, 36, 47), 1.4));
        p.drawEllipse(at, 4.1, 4.1);
        p.setPen(QPen(amber, 1));
        p.drawLine(at, at + QPointF(0, -22));
        p.setFont(QFont("Sans", 8));
        p.drawText(QRectF(at.x() - 14, at.y() - 41, 35, 18), Qt::AlignCenter,
                   (chamfer ? QStringLiteral("D%1") : QStringLiteral("R%1")).arg(i + 1));
      }

    } else if (mode == 3) {
      note({137, 58}, "Faccia 2", ::cyan);
      note({242, 132}, "Faccia 1", amber);
      p.setPen(QPen(green, 1.4));
      p.drawLine(crossPoint(5, .5), {419, 97});
      note({420, 83}, chamfer ? "D" : "R", green);
      p.setFont(QFont("Sans", 8));
      p.setPen(light ? QColor(64, 84, 102) : QColor(166, 185, 202));
      p.drawText(QRectF(15, 184, 480, 19), Qt::AlignCenter,
                 chamfer ? "Due facce adiacenti · smusso sul bordo comune" : "Due facce selezionate · superficie di raccordo tangente");
    }
  }
};

} // namespace

BlendDialogResult filletDialog(
    QWidget *parent, CadViewport *viewport, const QString &title, int base,
    int hidden, const QVector<EdgePoint> &initialEdges, double size,
    const ChamferSpec &initialSpec,
    const std::function<QString(int, const QVector<EdgePoint> &, double, bool,
                                const ChamferSpec &)> &apply) {
  return blendDialog(parent, viewport, title, base, hidden, initialEdges, size,
                     false, false, initialSpec, apply);
}

BlendDialogResult blendDialog(
    QWidget *parent, CadViewport *viewport, const QString &title, int base,
    int hidden, const QVector<EdgePoint> &initialEdges, double size,
    bool chamfer, bool allowKindChange, const ChamferSpec &initialSpec,
    const std::function<QString(int, const QVector<EdgePoint> &, double, bool,
                                const ChamferSpec &)> &apply, bool /*pickInView*/) {
  // Il pannello mantiene il picker attivo sia in creazione sia in modifica.
  BlendDialogResult result;
  if (!viewport)
    return result;
  FunctionDialogPanel dialog(parent);
  dialog.setSizeIdentity(chamfer ? QStringLiteral("chamfer") : QStringLiteral("fillet"));
  dialog.setWindowTitle(title);
  ForgeCad::setDisplayLengthUnit(viewport->lengthUnit(), &dialog);
  dialog.setMinimumSize(350, 300);
  dialog.setProperty("functionPanelPreferredWidth", 430);
  auto *root = new QVBoxLayout(&dialog);
  root->setContentsMargins(12, 0, 12, 12);
  root->setSpacing(7);
  auto *tabs = new QTabWidget(&dialog);
  tabs->setObjectName(chamfer ? "chamferTabs" : "filletTabs");
  tabs->setDocumentMode(true);
  tabs->setIconSize({17, 17});
  root->addWidget(tabs, 1);
  int body = base;
  FilletSpec values = initialSpec.fillet;
  QVector<FilletPathSpec> variablePaths = values.paths;
  QVector<ForgeCad::FilletPathGeometry> variableGeometry;
  QVector<EdgePoint> pathReferences = initialEdges;
  QString pathError, handleKey;
  QVector<FilletRadiusHandle> cachedHandles;
  int activePath = 0, pathBody = base;
  bool loadingPath = false;
  FilletPathSpec draft;
  draft.radii = values.radii;
  draft.smooth = values.smooth;
  draft.reverse = values.reverse;
  std::function<void(int)> loadPath;
  std::function<void()> synchronizePaths, updateHandles;
  const auto activeParameters = [&]() -> FilletPathSpec & {
    return activePath >= 0 && activePath < variablePaths.size()
               ? variablePaths[activePath]
               : draft;
  };
  QVector<EdgePoint> edges =
      values.mode == 3 ? QVector<EdgePoint>() : initialEdges;
  QVector<EdgePoint> faces =
      values.mode == 3 ? initialEdges : QVector<EdgePoint>();
  bool haveFace[2] = {
      faces.size() == 2 && faces[0].role == kEdgePointFaceBoundary &&
          faces[1].role == kEdgePointFaceBoundary,
      faces.size() == 2 && faces[0].role == kEdgePointFaceBoundary &&
          faces[1].role == kEdgePointFaceBoundary};
  if (faces.size() != 2)
    faces.resize(2);
  bool synchronizing = false, initialized = false,
       ordinaryPropagation = values.propagate;
  std::function<void(bool)> refresh;
  GeometryReferenceList *edgeLists[3] = {}, *faceLists[2] = {};
  BlendDiagram *diagrams[4] = {};
  QCheckBox *saddles[4] = {};
  QFormLayout *forms[4] = {};
  QDoubleSpinBox *radiiBoxes[3] = {};
  QComboBox *type = nullptr, *control = nullptr, *interpolation = nullptr;
  QDoubleSpinBox *rho = nullptr, *conicRadius = nullptr, *middleDistance = nullptr;
  QSpinBox *number = nullptr;
  QTableWidget *table = nullptr;
  QLabel *pointInfo = nullptr;
  QPushButton *extendEdges[3] = {}, *clearEdges[3] = {}, *removeEdges[3] = {};
  QCheckBox *reverse = nullptr;
  QComboBox *distanceMode = nullptr;
  ForgeCad::ExpressionSpinBox *second = nullptr;
  QCheckBox *flip = nullptr;
  QLabel *distanceLabel = nullptr, *secondLabel = nullptr, *faceHint = nullptr, *sectionLabel = nullptr;
  double secondDistance = initialSpec.mode == 1 ? initialSpec.second : size;
  double angle = initialSpec.mode == 2 ? initialSpec.second : 45.;
  int shownMode = -1;
  const auto measure = [&](double value, QWidget *owner) {
    auto *spin = new ForgeCad::ExpressionSpinBox(owner);
    spin->setDecimals(6);
    spin->setRange(0.000001, 100000);
    spin->setValue(value);
    spin->setMinimumWidth(140);
    spin->setKeyboardTracking(false);
    // Invio convalida la misura, senza attivare il pulsante Conferma.
    // valueChanged aggiorna anche le stazioni e le modifiche con Tab.
    spin->onReturn = [&] { refresh(false); };
    return spin;
  };
  const auto startEdges = [&] {
    const int mode = tabs->currentIndex();
    if (mode >= 0 && mode < 3) dialog.setActiveStep(edgeLists[mode], QStringLiteral("Spigoli"));
    viewport->cancelReferencePick();
    viewport->setReferencePickCallback(nullptr);
    synchronizing = true;
    if (body >= 0)
      viewport->resumeEdgePick(body, edges, chamfer, true);
    else
      viewport->beginEdgePick(chamfer, true);
    synchronizing = false;
    if (refresh)
      refresh(false);
  };
  const auto pickFace = [&](int which) {
    viewport->endEdgePick(true);
    const QString error =
        viewport->beginReferencePick(ForgeCad::DatumRoleFace, hidden);
    if (!error.isEmpty())
      return;
    dialog.setActiveStep(faceLists[which], which ? QStringLiteral("Seconda faccia") : QStringLiteral("Prima faccia"));
    viewport->setReferencePickCallback([&, which](bool picked,
                                                  GeometryRef ref) {
      viewport->cancelReferencePick();
      dialog.setActiveStep(nullptr);
      if (!picked || ref.kind != 5)
        return;
      const auto candidates = viewport->resultBodiesBefore(hidden);
      const int selected = resultBodyForPick(viewport, candidates, ref.index);
      if (selected < 0 || (hidden >= 0 && selected != base) ||
          selected != ref.index)
        return;
      if (body != selected) {
        body = selected;
        edges.clear();
        haveFace[0] = haveFace[1] = false;
      }
      faces[which] = ref.point;
      faces[which].role = kEdgePointFaceBoundary;
      haveFace[which] = true;
      if (refresh)
        refresh(false);
    });
  };
  const QString names[] = {QStringLiteral("Costante"), QStringLiteral("Conico"),
                           QStringLiteral("Variabile"),
                           QStringLiteral("Tra facce")};
  for (int mode = 0; mode < 4; ++mode) {
    auto *page = new QWidget(tabs);
    auto *pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 7, 0, 0);
    auto *scroll = new QScrollArea(page);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setObjectName("functionDialogScroll");
    pageLayout->addWidget(scroll);
    auto *content = new QWidget(scroll);
    content->setObjectName("functionDialogContents");
    auto *column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 4, 0);
    column->setSpacing(7);
    diagrams[mode] = new BlendDiagram(mode, content);
    diagrams[mode]->setObjectName(
        QStringLiteral("filletIllustration%1").arg(mode));
    column->addWidget(diagrams[mode]);
    if (mode == 0 || mode == 2) {
      // La riga occupa lo spazio della precedente didascalia (172 + 7 + 32).
      auto *saddle = new QCheckBox(QStringLiteral("Raggio a zero ai vertici"), content);
      saddles[mode] = saddle;
      saddle->setObjectName("filletSaddleRunout");
      saddle->setIcon(mixedVertexIcon());
      saddle->setIconSize(QSize(30, 30));
      saddle->setFixedHeight(32);
      saddle->setToolTip(QStringLiteral("Seleziona tutti gli spigoli di un vertice con almeno quattro rami, "
                                       "anche tutti convessi o tutti concavi. La punta originale viene conservata."));
      saddle->setChecked(values.saddleRunout);
      diagrams[mode]->showMixed = saddle->isChecked();
      column->addWidget(saddle);
    }
    auto *form = new QFormLayout;
    forms[mode] = form;
    form->setSpacing(6);
    form->setFormAlignment(Qt::AlignTop);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    column->addLayout(form);
    column->addStretch();
    scroll->setWidget(content);
    if (mode < 3) {
      edgeLists[mode] = new GeometryReferenceList(
          dialog, viewport, QStringLiteral("filletEdges%1").arg(mode));
      edgeLists[mode]->setFixedHeight(67);
      auto *list = edgeLists[mode];
      list->setSelectionMode(QAbstractItemView::ExtendedSelection);
      auto *edgeRow = new QHBoxLayout;
      edgeRow->setSpacing(8);
      auto *label = new QLabel(QStringLiteral("Bordi"),content);
      label->setBuddy(list);
      label->setObjectName(QStringLiteral("filletEdgeLabel%1").arg(mode));
      edgeRow->addWidget(label,0,Qt::AlignTop);
      edgeRow->addWidget(list,1);
      form->addRow(edgeRow);
      auto *actions = new QHBoxLayout;
      actions->setSpacing(4);
      const auto button = [&](const QString &text, const QString &name, const QString &hint) {
        auto *item = new QPushButton(text, content);
        item->setObjectName(name.arg(mode));
        item->setToolTip(hint);
        actions->addWidget(item);
        return item;
      };
      auto *pick = button(QStringLiteral("Dalla vista"), QStringLiteral("filletPickEdges%1"),
                          QStringLiteral("Seleziona bordi o facce nella vista."));
      extendEdges[mode] = button(QStringLiteral("Estendi"), QStringLiteral("filletExtendEdges%1"),
          QStringLiteral("Usa la riga attiva o l’ultimo bordo. Passa sulle proposte per vederle in ambra."));
      removeEdges[mode] = button(QStringLiteral("Rimuovi"), QStringLiteral("filletRemoveEdges%1"),
          QStringLiteral("Rimuovi le righe selezionate (Canc)."));
      clearEdges[mode] = button(QStringLiteral("Svuota"), QStringLiteral("filletClearEdges%1"),
          QStringLiteral("Deseleziona tutti i bordi e le facce dell’elenco."));
      form->addRow(actions);
      QObject::connect(pick, &QPushButton::clicked, &dialog, startEdges);
    }
    if (mode == 0) {
      radiiBoxes[0] = measure(size, content);
      distanceLabel = new QLabel(content);
      form->addRow(distanceLabel, radiiBoxes[0]);
      if (chamfer || allowKindChange) {
        distanceMode = new QComboBox(content);
        distanceMode->setObjectName("chamferMode");
        distanceMode->addItems({QStringLiteral("Distanza uguale sulle due facce"),
                                QStringLiteral("Due distanze"), QStringLiteral("Distanza e angolo")});
        distanceMode->setCurrentIndex(qBound(0, initialSpec.mode, 2));
        form->addRow(QStringLiteral("Smusso"), distanceMode);
        second = measure(size, content);
        second->setObjectName("chamferSecond");
        secondLabel = new QLabel(content);
        form->addRow(secondLabel, second);
        flip = new QCheckBox(QStringLiteral("Inverti i lati"), content);
        flip->setObjectName("chamferFlip");
        flip->setChecked(initialSpec.flip);
        flip->setToolTip(QStringLiteral("La prima distanza si misura sulla faccia con normale più verso +Z, poi +X, poi +Y. Inverti per usare l’altra faccia."));
        form->addRow(flip);
      }
      sectionLabel = new QLabel(QStringLiteral("Circolare"), content);
      form->addRow(QStringLiteral("Sezione"), sectionLabel);
    }
    if (mode == 1) {
      type = new QComboBox(content);
      type->setObjectName("filletConicType");
      type->addItems({QStringLiteral("Ellittica"), QStringLiteral("Parabolica"),
                      QStringLiteral("Iperbolica")});
      type->setCurrentIndex(qBound(0, values.conicType, 2));
      form->addRow(QStringLiteral("Tipo di conica"), type);
      control = new QComboBox(content);
      control->setObjectName("filletConicControl");
      control->addItems({QStringLiteral("Coefficiente ρ"),
                         QStringLiteral("Raggio al centro della sezione")});
      control->setCurrentIndex(values.conicControl);
      form->addRow(QStringLiteral("Controllo forma"), control);
      radiiBoxes[1] = measure(size, content);
      radiiBoxes[1]->setObjectName("filletReferenceRadius");
      form->addRow(QStringLiteral("Raggio di riferimento"), radiiBoxes[1]);
      middleDistance = measure(chamfer && values.mode == 1 ? initialSpec.second : size * 1.5, content);
      middleDistance->setObjectName("chamferMiddleDistance");
      form->addRow(QStringLiteral("Distanza al centro"), middleDistance);
      rho = new QDoubleSpinBox(content);
      rho->setObjectName("filletRho");
      rho->setRange(.001, .999);
      rho->setDecimals(4);
      rho->setSingleStep(.01);
      rho->setValue(values.rho);
      form->addRow(QStringLiteral("Coefficiente ρ"), rho);
      conicRadius =
          measure(values.mode == 1 ? values.conicRadius : size, content);
      conicRadius->setObjectName("filletConicRadius");
      conicRadius->setDecimals(9);
      conicRadius->setValue(values.mode == 1 ? values.conicRadius : size);
      form->addRow(QStringLiteral("Raggio al centro"), conicRadius);
      auto *hint =
          new QLabel(QStringLiteral("Ellittica: 0 < ρ < 0,5 · Parabolica: ρ = "
                                    "0,5 · Iperbolica: 0,5 < ρ < 1"),
                     content);
      hint->setWordWrap(true);
      hint->setProperty("functionHint", true);
      form->addRow(hint);
    }
    if (mode == 2) {
      number = new QSpinBox(content);
      number->setObjectName("filletPointCount");
      number->setRange(2, 64);
      number->setMinimumWidth(75);
      number->setValue(
          values.radii.isEmpty() ? 5 : qBound(2, int(values.radii.size()), 64));
      form->addRow(QStringLiteral("Numero di punti"), number);
      pointInfo = new QLabel(content);
      pointInfo->setProperty("functionHint", true);
      pointInfo->setWordWrap(true);
      form->addRow(pointInfo);
      table = new QTableWidget(content);
      table->setObjectName("filletRadiusTable");
      table->setColumnCount(3);
      table->setHorizontalHeaderLabels({QStringLiteral("Punto"),
                                        QStringLiteral("Posizione"),
                                        QStringLiteral("Raggio")});
      table->verticalHeader()->hide();
      table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
      table->setAlternatingRowColors(true);
      table->horizontalHeader()->setFixedHeight(30);
      table->setFixedHeight(162);
      form->addRow(table);
      interpolation = new QComboBox(content);
      interpolation->setObjectName("filletInterpolation");
      interpolation->addItems(
          {QStringLiteral("Variazione morbida"), QStringLiteral("Lineare")});
      interpolation->setCurrentIndex(values.smooth ? 0 : 1);
      form->addRow(QStringLiteral("Tra i punti"), interpolation);
      reverse =
          new QCheckBox(QStringLiteral("Inverti direzione del bordo"), content);
      reverse->setChecked(values.reverse);
      form->addRow(reverse);
    }
    if (mode == 3) {
      for (int k = 0; k < 2; ++k) {
        auto *row = new QWidget(content);
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        faceLists[k] = new GeometryReferenceList(
            dialog, viewport, QStringLiteral("filletFace%1").arg(k));
        faceLists[k]->setFixedHeight(38);
        line->addWidget(faceLists[k], 1);
        auto *pick = new QPushButton(QStringLiteral("Seleziona…"), row);
        pick->setObjectName(QStringLiteral("filletPickFace%1").arg(k));
        line->addWidget(pick);
        QObject::connect(pick, &QPushButton::clicked, &dialog,
                         [&, k] { pickFace(k); });
        form->addRow(QStringLiteral("Faccia %1").arg(k + 1), row);
      }
      radiiBoxes[2] = measure(size, content);
      radiiBoxes[2]->setObjectName("filletFaceRadius");
      form->addRow(QStringLiteral("Raggio"), radiiBoxes[2]);
      faceHint = new QLabel(
          QStringLiteral(
              "Clicca i lati da tenere sullo stesso corpo. Sui rami esterni di una "
              "spline intrecciata il primo clic decide il verso."),
          content);
      faceHint->setWordWrap(true);
      faceHint->setProperty("functionHint", true);
      form->addRow(faceHint);
    }
    tabs->addTab(page, names[mode]);
  }
  auto *kind = new QCheckBox(QStringLiteral("Smusso anziché raccordo"), &dialog);
  kind->setChecked(chamfer);
  kind->setObjectName("blendChamfer");
  if (allowKindChange) root->addWidget(kind);
  else kind->hide();
  auto *divider = new QFrame(&dialog);
  divider->setFrameShape(QFrame::HLine);
  root->addWidget(divider);
  auto *propagate =
      new QCheckBox(QStringLiteral("Propaga lungo i bordi tangenti"), &dialog);
  propagate->setObjectName(chamfer ? "chamferPropagate" : "filletPropagate");
  propagate->setChecked(values.propagate);
  root->addWidget(propagate);
  auto *runout = new QCheckBox(QStringLiteral("Chiusura tangente alle estremità"), &dialog);
  runout->setObjectName(chamfer ? "chamferTangentRunout" : "filletTangentRunout");
  runout->setChecked(initialSpec.tangentRunout);
  root->addWidget(runout);
  const auto syncRunout = [&] {
    runout->setVisible(tabs->currentIndex() == 0);
    runout->setEnabled(!propagate->isChecked());
  };
  syncRunout();
  auto *previewRow = new QHBoxLayout;
  auto *automatic =
      new QCheckBox(QStringLiteral("Anteprima automatica"), &dialog);
  automatic->setChecked(true);
  automatic->setObjectName(chamfer ? "chamferAutomaticPreview" : "filletAutomaticPreview");
  previewRow->addWidget(automatic);
  previewRow->addStretch();
  auto *calculate = new QPushButton(QStringLiteral("Calcola"), &dialog);
  calculate->setObjectName("blendCalculate");
  previewRow->addWidget(calculate);
  root->addLayout(previewRow);
  auto *status = new FunctionMessage(&dialog);
  status->setMaximumHeight(42);
  status->setObjectName("functionPreviewMessage");
  root->addWidget(status);
  auto *validationForm = new QFormLayout;
  root->addLayout(validationForm);
  auto *buttons = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  validationForm->addRow(buttons);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                   &QDialog::reject);
  const auto showDistances = [&] {
    const int mode = chamfer ? distanceMode->currentIndex() : 0;
    distanceLabel->setText(!chamfer ? QStringLiteral("Raggio") :
                           mode == 0 ? QStringLiteral("Distanza") : QStringLiteral("Prima distanza"));
    radiiBoxes[0]->setAccessibleName(distanceLabel->text());
    forms[0]->setRowVisible(sectionLabel, !chamfer);
    if (!second) return;
    if (shownMode != mode) {
      if (shownMode == 1) secondDistance = second->value();
      if (shownMode == 2) angle = second->value();
      const QSignalBlocker guard(second);
      if (mode == 2) {
        secondLabel->setText(QStringLiteral("Angolo"));
        second->setSuffix(QStringLiteral(" °"));
        second->setRange(.01, 179.99);
        second->setValue(angle);
      } else {
        secondLabel->setText(QStringLiteral("Seconda distanza"));
        second->setLengthMeasurement(true);
        second->setRange(.000001, 100000);
        second->setValue(secondDistance);
      }
      shownMode = mode;
    }
    second->setAccessibleName(secondLabel->text());
    forms[0]->setRowVisible(distanceMode, chamfer);
    forms[0]->setRowVisible(second, mode != 0);
    forms[0]->setRowVisible(flip, mode != 0);
    saddles[0]->setEnabled(mode == 0);
    if (mode != 0) saddles[0]->setChecked(false);
  };
  const auto filletHint = faceHint->text();
  const auto showKind = [&] {
    for (int i = 0; i < 4; ++i) {
      diagrams[i]->chamfer = chamfer;
      diagrams[i]->update();
      tabs->setTabIcon(i, modeIcon(i, chamfer));
      if (saddles[i]) saddles[i]->setText(chamfer ? QStringLiteral("Distanza a zero ai vertici")
                                                 : QStringLiteral("Raggio a zero ai vertici"));
    }
    radiiBoxes[0]->setObjectName(chamfer ? "chamferDistance" : "filletConstantRadius");
    qobject_cast<QLabel *>(forms[1]->labelForField(radiiBoxes[1]))->setText(
        chamfer ? QStringLiteral("Distanza agli estremi") : QStringLiteral("Raggio di riferimento"));
    diagrams[1]->setFixedHeight(chamfer ? 165 : 211);
    forms[1]->setRowVisible(middleDistance, chamfer);
    control->setItemText(1, chamfer ? QStringLiteral("Curvatura lungo il bordo")
                                    : QStringLiteral("Raggio al centro della sezione"));
    conicRadius->setToolTip(chamfer ? QStringLiteral("Raggio di curvatura del grafico della distanza a metà percorso.") : QString());
    const QString unit = chamfer ? QStringLiteral("Distanza") : QStringLiteral("Raggio");
    radiiBoxes[1]->setAccessibleName(chamfer ? QStringLiteral("Distanza agli estremi") : QStringLiteral("Raggio di riferimento"));
    middleDistance->setAccessibleName(QStringLiteral("Distanza al centro"));
    radiiBoxes[2]->setAccessibleName(unit);
    conicRadius->setAccessibleName(QStringLiteral("Raggio al centro"));
    rho->setAccessibleName(QStringLiteral("Coefficiente ρ"));
    type->setAccessibleName(QStringLiteral("Tipo di conica"));
    control->setAccessibleName(QStringLiteral("Controllo forma"));
    table->horizontalHeaderItem(2)->setText(unit);
    qobject_cast<QLabel *>(forms[3]->labelForField(radiiBoxes[2]))->setText(unit);
    faceHint->setText(chamfer ? QStringLiteral("Scegli due facce dello stesso corpo. Su lamine che si incrociano, indica i lati da tenere.")
                              : filletHint);
    runout->setToolTip(chamfer ? QStringLiteral("Con la propagazione disattivata, riduce la distanza a zero sui bordi tangenti adiacenti.")
                               : QStringLiteral("Con la propagazione disattivata, riduce il raggio a zero sui bordi tangenti adiacenti."));
    showDistances();
  };
  showKind();
  const auto currentSpec = [&] {
    ChamferSpec spec = initialSpec;
    auto &f = spec.fillet;
    f.mode = tabs->currentIndex();
    f.conicType = type->currentIndex();
    f.conicControl = control->currentIndex();
    f.rho = rho->value();
    f.conicRadius = conicRadius->value();
    f.saddleRunout = (f.mode == 0 || f.mode == 2) && saddles[f.mode]->isChecked();
    f.paths = f.mode == 2 ? variablePaths : QVector<FilletPathSpec>();
    const auto &legacy =
        variablePaths.isEmpty() ? draft : variablePaths.first();
    f.radii = legacy.radii;
    f.smooth = legacy.smooth;
    f.reverse = legacy.reverse;
    f.propagate = f.mode == 2 ? false : propagate->isChecked();
    spec.tangentRunout = f.mode == 0 && !f.propagate && runout->isChecked();
    if (chamfer) {
      spec.mode = f.mode == 0 ? distanceMode->currentIndex() : 0;
      spec.flip = spec.mode != 0 && flip->isChecked();
      spec.second = f.mode == 1 ? middleDistance->value() : spec.mode != 0 ? second->value() : 1.;
      if (f.mode != 2) f.radii.clear();
    }
    return spec;
  };
  const auto currentEdges = [&] {
    return tabs->currentIndex() == 3
               ? (haveFace[0] && haveFace[1] ? faces : QVector<EdgePoint>())
               : edges;
  };
  const auto currentRadius = [&] {
    const int mode = tabs->currentIndex();
    if (mode != 2)
      return radiiBoxes[mode == 0 ? 0 : mode == 1 ? 1 : 2]->value();
    double radius = 0.000001;
    for (const auto &path : variablePaths)
      for (double value : path.radii)
        radius = qMax(radius, value);
    if (variablePaths.isEmpty())
      for (double value : draft.radii)
        radius = qMax(radius, value);
    return radius;
  };
  const auto selectionError = [&]() -> QString {
    const int mode = tabs->currentIndex();
    if (body < 0)
      return QStringLiteral("Seleziona la geometria nella vista.");
    if (mode == 3 && (!haveFace[0] || !haveFace[1]))
      return QStringLiteral("Seleziona le due facce nella vista.");
    if (mode != 3 && edges.isEmpty())
      return QStringLiteral("Seleziona almeno un bordo nella vista.");
    if (mode == 2 && !pathError.isEmpty())
      return pathError;
    if (mode == 2 && variablePaths.isEmpty())
      return QStringLiteral(
          "Seleziona uno o più bordi per definire i percorsi.");
    return {};
  };
  const auto conicLength = [&]() -> double {
    if (body < 0 || body >= viewport->extrusions().size() || edges.isEmpty()) return 0.;
    const auto paths = ForgeCad::filletPathGeometry(viewport->extrusions()[body].forgeBody, edges);
    return paths.isEmpty() ? 0. : paths.first().path.length;
  };
  refresh = [&](bool force) {
    if (!initialized)
      return;
    status->setToolTip(QString());
    const int mode = tabs->currentIndex();
    if (chamfer && mode == 1) {
      auto *diagram = diagrams[1];
      diagram->endDistance = radiiBoxes[1]->value();
      diagram->centerDistance = middleDistance->value();
      diagram->rho = rho->value();
      if (control->currentIndex() == 1) {
        const double length = conicLength();
        const double delta = std::abs(diagram->endDistance - diagram->centerDistance);
        if (length > 0. && delta > 0.) {
          const double derived = 1. - 4. * delta * conicRadius->value() / (length * length);
          if (derived > 0. && derived < 1.) diagram->rho = derived;
        }
      }
      diagram->update();
    }
    if (mode >= 0 && saddles[mode] && saddles[mode]->isChecked()) {
      bool complete = false;
      if (edges.size() >= 4 && body >= 0 && body < viewport->extrusions().size()) {
        const auto source = viewport->extrusions()[body].forgeBody;
        if (source) try {
          std::vector<ForgeCad::Kernel::EdgeId> selected;
          for (const auto &ref : edges)
            if (ref.role == kEdgePointEdge)
              selected.push_back(ForgeCad::resolveEdgeReference(*source, ref, 1e-4));
          complete = ForgeCad::Kernel::hasBlendZeroVertex(*source, selected);
        } catch (const std::domain_error &) {
          // L'anteprima riporta l'eventuale errore geometrico.
        }
      }
      diagrams[mode]->completeVertex = complete;
      diagrams[mode]->update();
    }
    for (int i = 0; i < 3; ++i) {
      edgeLists[i]->setEdges(body, edges);
      extendEdges[i]->setEnabled(!edges.isEmpty());
      clearEdges[i]->setEnabled(!edges.isEmpty());
      removeEdges[i]->setEnabled(!edgeLists[i]->selectedItems().isEmpty());
    }
    QVector<GeometryRef> marks;
    for (int k = 0; k < 2; ++k) {
      faceLists[k]->setEdges(body, haveFace[k] ? QVector<EdgePoint>{faces[k]}
                                               : QVector<EdgePoint>());
      if (tabs->currentIndex() == 3 && haveFace[k]) {
        GeometryRef ref;
        ref.kind = 5;
        ref.index = body;
        ref.point = faces[k];
        marks.append(ref);
      }
    }
    viewport->setReferenceMarks(marks);
    for (int k = 0; k < 2; ++k)
      if (haveFace[k] && faceLists[k]->count())
        faceLists[k]->item(0)->setText(
            faceLists[k]->item(0)->text() +
            QStringLiteral(" — F%1").arg(faces[k].subshape));
    if (edgeLists[2])
      for (int i = 0; i < edgeLists[2]->count(); ++i) {
        auto *item = edgeLists[2]->item(i);
        const QString full = item->text();
        item->setToolTip(full);
        for (int k = 0; k < variablePaths.size(); ++k)
          if (variablePaths[k].edges.contains(i))
            item->setText(QStringLiteral("P%1 · %2").arg(k + 1).arg(full));
      }
    if (updateHandles)
      updateHandles();
    const QString error = selectionError();
    if (!error.isEmpty()) {
      viewport->clearBlendPreview();
      status->setText(error);
      return;
    }
    if (!force && !automatic->isChecked()) {
      viewport->clearBlendPreview();
      status->setText(
          QStringLiteral("Premi Calcola per aggiornare l’anteprima."));
      return;
    }
    status->setText(QStringLiteral("in calcolo..."));
    viewport->requestBlendPreview(body, currentEdges(), currentRadius(), chamfer,
                                  hidden, currentSpec());
  };
  ForgeCad::Gui::FilletSuggestionMenu groups(viewport, &dialog);
  const auto replaceEdges = [&](QVector<EdgePoint> selection) {
    groups.dismiss();
    edges = std::move(selection);
    viewport->setReferenceMarks({});
    if (tabs->currentIndex() == 2) synchronizePaths();
    startEdges();
  };
  groups.apply = replaceEdges;
  for (int mode = 0; mode < 3; ++mode) {
    auto *list = edgeLists[mode];
    QObject::connect(clearEdges[mode], &QPushButton::clicked, &dialog, [&] { replaceEdges({}); });
    QObject::connect(list, &QListWidget::itemSelectionChanged, &dialog, [&, mode, list] {
      removeEdges[mode]->setEnabled(!list->selectedItems().isEmpty());
    });
    QObject::connect(removeEdges[mode], &QPushButton::clicked, &dialog, [&, list] {
      auto kept = edges;
      for (int i = list->count() - 1; i >= 0; --i)
        if (list->item(i)->isSelected()) kept.removeAt(i);
      replaceEdges(std::move(kept));
    });
    auto *remove = new QAction(list);
    remove->setShortcut(QKeySequence::Delete);
    remove->setShortcutContext(Qt::WidgetShortcut);
    list->addAction(remove);
    QObject::connect(remove, &QAction::triggered, removeEdges[mode], &QPushButton::click);
    QObject::connect(extendEdges[mode], &QPushButton::clicked, &dialog, [&, list] {
      groups.suggest(body, edges, list->currentRow());
    });
  }
  const auto changeRadius = [&](int pathIndex, int station, double radius) {
    auto &path = pathIndex >= 0 && pathIndex < variablePaths.size()
                     ? variablePaths[pathIndex]
                     : draft;
    if (station < 0 || station >= path.radii.size())
      return;
    const bool closed = pathIndex >= 0 && pathIndex < variableGeometry.size() &&
                        variableGeometry[pathIndex].path.closed;
    const bool endpoint = station == 0 || station + 1 == path.radii.size();
    radius = qMax(!closed && endpoint ? 0.0 : 0.000001, radius);
    path.radii[station] = radius;
    if (pathIndex >= 0 && pathIndex < variableGeometry.size() &&
        variableGeometry[pathIndex].path.closed &&
        (station == 0 || station + 1 == path.radii.size())) {
      path.radii[station == 0 ? path.radii.size() - 1 : 0] = radius;
    }
    if (pathIndex == activePath)
      for (int i = 0; i < path.radii.size(); ++i)
        if (auto *spin =
                qobject_cast<QDoubleSpinBox *>(table->cellWidget(i, 2))) {
          const QSignalBlocker blocker(spin);
          spin->setValue(path.radii[i]);
        }
    refresh(false);
  };
  const auto populate = [&](int count) {
    auto &path = activeParameters();
    const QVector<double> previous = path.radii;
    path.radii.resize(count);
    for (int i = 0; i < count; ++i) {
      if (previous.isEmpty())
        path.radii[i] = size;
      else {
        const double at = double(i) * (previous.size() - 1) / (count - 1);
        const int lo = qMin(int(at), int(previous.size()) - 1),
                  hi = qMin(lo + 1, int(previous.size()) - 1);
        path.radii[i] =
            previous[lo] + (at - lo) * (previous[hi] - previous[lo]);
      }
    }
    if (activePath < variableGeometry.size() &&
        variableGeometry[activePath].path.closed)
      path.radii.back() = path.radii.front();
    table->setRowCount(count);
    const int pathIndex = activePath;
    for (int i = 0; i < count; ++i) {
      auto *index = new QTableWidgetItem(QString::number(i + 1));
      auto *position = new QTableWidgetItem(
          QString::number(100. * i / (count - 1), 'f', count > 5 ? 1 : 0) +
          QStringLiteral(" %"));
      index->setFlags(Qt::ItemIsEnabled);
      position->setFlags(Qt::ItemIsEnabled);
      index->setTextAlignment(Qt::AlignCenter);
      position->setTextAlignment(Qt::AlignCenter);
      table->setItem(i, 0, index);
      table->setItem(i, 1, position);
      auto *value = measure(path.radii[i], table);
      const bool closed = activePath >= 0 && activePath < variableGeometry.size() &&
                          variableGeometry[activePath].path.closed;
      value->setMinimum(!closed && (i == 0 || i + 1 == count) ? 0.0 : 0.000001);
      value->setValue(path.radii[i]);
      value->setToolTip(QStringLiteral("Agli estremi di un percorso aperto la misura può essere zero."));
      value->setObjectName(QStringLiteral("filletStationRadius%1").arg(i));
      value->setMinimumWidth(0);
      value->setFrame(false);
      value->setStyleSheet(
          "border:none;background:transparent;min-height:24px;");
      table->setCellWidget(i, 2, value);
      table->setRowHeight(i, 26);
      QObject::connect(value, qOverload<double>(&QDoubleSpinBox::valueChanged),
                       &dialog, [&, pathIndex, i](double radius) {
                         changeRadius(pathIndex, i, radius);
                       });
    }
    const QString info =
        QStringLiteral("%1 punti · %2 tratti di uguale lunghezza")
            .arg(count)
            .arg(count - 1);
    pointInfo->setText(
        variablePaths.isEmpty()
            ? info
            : QStringLiteral("Percorso %1 di %2 · %3%4\n%5")
                  .arg(activePath + 1)
                  .arg(variablePaths.size())
                  .arg(path.edges.size() == 1
                           ? QStringLiteral("1 bordo")
                           : QStringLiteral("%1 bordi").arg(path.edges.size()))
                  .arg(activePath < variableGeometry.size() &&
                               variableGeometry[activePath].path.closed
                           ? QStringLiteral(" · chiuso")
                           : QString())
                  .arg(info));
    pointInfo->setToolTip(QStringLiteral(
        "Seleziona un bordo nell’elenco per modificare la tabella del suo "
        "percorso. Trascina i punti nella vista per cambiare le misure."));
    diagrams[2]->count = count;
    diagrams[2]->update();
    handleKey.clear();
    // Cambiare la tabella visibile non cambia la geometria e conserva
    // anche un'anteprima calcolata manualmente.
    if (loadingPath) {
      if (updateHandles)
        updateHandles();
    } else
      refresh(false);
  };
  loadPath = [&](int index) {
    if (loadingPath)
      return;
    loadingPath = true;
    activePath = qBound(0, index, qMax(0, int(variablePaths.size()) - 1));
    auto &path = activeParameters();
    if (path.radii.size() < 2)
      path.radii = QVector<double>(5, size);
    const QSignalBlocker n(number), s(interpolation), r(reverse);
    number->setValue(path.radii.size());
    interpolation->setCurrentIndex(path.smooth ? 0 : 1);
    reverse->setChecked(path.reverse);
    populate(path.radii.size());
    loadingPath = false;
  };
  synchronizePaths = [&] {
    const auto previous = variablePaths;
    const auto previousRefs = pathReferences;
    const bool sameBody = pathBody == body;
    QString error;
    const auto geometry =
        body >= 0 && body < viewport->extrusions().size()
            ? ForgeCad::filletPathGeometry(
                  viewport->extrusions()[body].forgeBody, edges, &error)
            : QVector<ForgeCad::FilletPathGeometry>();
    variableGeometry = geometry;
    variablePaths.clear();
    pathError = error;
    const auto sameRef = [](const EdgePoint &a, const EdgePoint &b) {
      return !a.name.isEmpty() && !b.name.isEmpty()
                 ? a.name == b.name
                 : a.subshape == b.subshape && a.geometry == b.geometry &&
                       a.role == b.role && a.x == b.x && a.y == b.y &&
                       a.z == b.z;
    };
    int activeEdge = edgeLists[2]->currentRow();
    if ((activeEdge < 0 || activeEdge >= previousRefs.size()) &&
        activePath >= 0 && activePath < previous.size() &&
        !previous[activePath].edges.isEmpty())
      activeEdge = previous[activePath].edges.first();
    int nextPath = -1, nextShared = 0;
    bool anchorFound = false;
    for (const auto &group : geometry) {
      FilletPathSpec parameters = draft;
      int best = -1, score = 0;
      if (sameBody)
        for (int k = 0; k < previous.size(); ++k) {
          int shared = 0;
          for (int i : group.edges)
            for (int j : previous[k].edges)
              if (j >= 0 && j < previousRefs.size() &&
                  sameRef(edges[i], previousRefs[j]))
                ++shared;
          if (k == activePath && !anchorFound && shared > nextShared) {
            nextShared = shared;
            nextPath = variablePaths.size();
          }
          if (shared > score) {
            score = shared;
            best = k;
          }
        }
      if (sameBody && activeEdge >= 0 && activeEdge < previousRefs.size())
        for (int i : group.edges)
          if (sameRef(edges[i], previousRefs[activeEdge])) {
            nextPath = variablePaths.size();
            anchorFound = true;
            break;
          }
      if (best >= 0)
        parameters = previous[best];
      else if (previous.isEmpty() && !values.radii.isEmpty()) {
        parameters.radii = values.radii;
        parameters.smooth = values.smooth;
        parameters.reverse = values.reverse;
      }
      parameters.edges = group.edges;
      if (parameters.radii.size() < 2)
        parameters.radii = QVector<double>(number->value(), size);
      if (group.path.closed)
        parameters.radii.back() = parameters.radii.front();
      variablePaths.append(parameters);
    }
    pathReferences = edges;
    pathBody = body;
    handleKey.clear();
    // Conserva il percorso del bordo evidenziato anche quando l'elenco
    // cambia ordine o una catena viene unita/divisa.
    loadPath(nextPath >= 0
                 ? nextPath
                 : qMin(activePath, int(variablePaths.size()) - 1));
  };
  updateHandles = [&] {
    if (tabs->currentIndex() != 2 || activePath < 0 ||
        activePath >= variableGeometry.size() || body < 0 ||
        body >= viewport->extrusions().size()) {
      viewport->clearFilletRadiusHandles();
      return;
    }
    const auto source = viewport->extrusions()[body].forgeBody;
    const auto &path = variablePaths[activePath];
    QString key = QStringLiteral("%1/%2/%3/%4")
                      .arg(quintptr(source.get()))
                      .arg(activePath)
                      .arg(path.radii.size())
                      .arg(path.reverse);
    for (int edge : path.edges)
      key += QStringLiteral("/%1").arg(edge);
    if (key != handleKey) {
      try {
        cachedHandles = ForgeCad::filletStations(
            source, variableGeometry[activePath], path, activePath);
      } catch (const std::exception &) {
        cachedHandles.clear();
      }
      handleKey = key;
    }
    auto handles = cachedHandles;
    for (auto &handle : handles)
      handle.radius = path.radii[handle.station];
    viewport->setFilletRadiusHandles(
        handles, [&](int pathIndex, int station, double radius, bool finished) {
          changeRadius(pathIndex, station, radius);
          if (finished && automatic->isChecked())
            refresh(true);
        });
  };
  populate(number->value());
  const auto conicControls = [&](bool familyChanged) {
    const int family = type->currentIndex();
    const QSignalBlocker block(rho);
    const double lo = family == 0   ? .001
                      : family == 1 ? .5
                                    : .5001,
                 hi = family == 0   ? .4999
                      : family == 1 ? .5
                                    : .999;
    const double value = rho->value();
    rho->setRange(lo, hi);
    if (value < lo || value > hi)
      rho->setValue(family == 0 ? .4 : family == 1 ? .5 : .65);
    rho->setEnabled(family != 1);
    forms[1]->setRowVisible(rho, control->currentIndex() == 0);
    forms[1]->setRowVisible(conicRadius, control->currentIndex() == 1);
    if (familyChanged && control->currentIndex() == 1) {
      const QSignalBlocker blockRadius(conicRadius);
      if (chamfer) {
        const double length = conicLength();
        const double delta = std::abs(radiiBoxes[1]->value() - middleDistance->value());
        if (length > 0. && delta > 0.)
          conicRadius->setValue(.25 * length * length * (1. - rho->value()) / delta);
      } else {
        conicRadius->setValue(radiiBoxes[1]->value() * std::sqrt(.5) *
                              (1 - rho->value()) / rho->value());
      }
    }
    diagrams[1]->rho = rho->value();
    diagrams[1]->update();
    refresh(false);
  };
  conicControls(false);
  QObject::connect(type, &QComboBox::currentIndexChanged, &dialog,
                   [&] { conicControls(true); });
  QObject::connect(control, &QComboBox::currentIndexChanged, &dialog,
                   [&] { conicControls(true); });
  QObject::connect(rho, qOverload<double>(&QDoubleSpinBox::valueChanged),
                   &dialog, [&] {
                     diagrams[1]->rho = rho->value();
                     diagrams[1]->update();
                     refresh(false);
                   });
  QObject::connect(middleDistance, &QDoubleSpinBox::valueChanged, &dialog, [&] { refresh(false); });
  QObject::connect(conicRadius,
                   qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
                   [&] { refresh(false); });
  for (auto *spin : radiiBoxes)
    QObject::connect(spin, qOverload<double>(&QDoubleSpinBox::valueChanged),
                     &dialog, [&] { refresh(false); });
  QObject::connect(number, qOverload<int>(&QSpinBox::valueChanged), &dialog,
                   populate);
  QObject::connect(
      interpolation, &QComboBox::currentIndexChanged, &dialog, [&] {
        activeParameters().smooth = interpolation->currentIndex() == 0;
        refresh(false);
      });
  QObject::connect(reverse, &QCheckBox::toggled, &dialog, [&] {
    activeParameters().reverse = reverse->isChecked();
    handleKey.clear();
    refresh(false);
  });
  QObject::connect(edgeLists[2], &QListWidget::currentRowChanged, &dialog,
                   [&](int row) {
                     if (loadingPath || tabs->currentIndex() != 2 || row < 0)
                       return;
                     for (int i = 0; i < variablePaths.size(); ++i)
                       if (variablePaths[i].edges.contains(row)) {
                         if (i != activePath)
                           loadPath(i);
                         break;
                       }
                   });
  if (second) {
    QObject::connect(second, &QDoubleSpinBox::valueChanged, &dialog, [&] { refresh(false); });
    QObject::connect(flip, &QCheckBox::toggled, &dialog, [&] { refresh(false); });
    QObject::connect(distanceMode, &QComboBox::currentIndexChanged, &dialog, [&] {
      showDistances();
      refresh(false);
    });
    QObject::connect(kind, &QCheckBox::toggled, &dialog, [&](bool checked) {
      groups.dismiss();
      chamfer = checked;
      showKind();
      if (tabs->currentIndex() == 3) refresh(false);
      else startEdges();
    });
  }
  QObject::connect(propagate, &QCheckBox::toggled, &dialog, [&] {
    syncRunout();
    refresh(false);
  });
  for (int mode : {0,2}) {
    QObject::connect(saddles[mode], &QCheckBox::toggled, &dialog, [&,mode](bool checked) {
      const QSignalBlocker block(runout);
      if (checked && mode == 0) runout->setChecked(false);
      diagrams[mode]->showMixed = checked;
      diagrams[mode]->update();
      refresh(false);
    });
  }
  QObject::connect(runout, &QCheckBox::toggled, &dialog, [&](bool checked) {
    const QSignalBlocker block(saddles[0]);
    if (checked) saddles[0]->setChecked(false);
    diagrams[0]->showMixed = saddles[0]->isChecked();
    diagrams[0]->update();
    refresh(false);
  });
  QObject::connect(automatic, &QCheckBox::toggled, &dialog,
                   [&] { refresh(false); });
  QObject::connect(calculate, &QPushButton::clicked, &dialog,
                   [&] { refresh(true); });
  QObject::connect(tabs, &QTabWidget::currentChanged, &dialog, [&](int mode) {
    groups.dismiss();
    if (mode == 2) {
      ordinaryPropagation = propagate->isChecked();
      const QSignalBlocker b(propagate);
      propagate->setChecked(false);
      if (synchronizePaths)
        synchronizePaths();
    } else if (!propagate->isEnabled()) {
      const QSignalBlocker b(propagate);
      propagate->setChecked(ordinaryPropagation);
    }
    propagate->setEnabled(mode != 2);
    syncRunout();
    propagate->setToolTip(
        mode == 2 ? QStringLiteral("I percorsi variabili usano solo i bordi "
                                   "selezionati, unendo quelli tangenti.")
                  : QString());
    if (mode == 3) {
      dialog.setActiveStep(nullptr);
      viewport->endEdgePick(true);
      refresh(false);
    } else
      startEdges();
  });
  const QPointer<FunctionMessage> guardedStatus(status);
  viewport->setPreviewCallback([guardedStatus](const QString &error) {
    if (guardedStatus)
      setFunctionPreviewResult(guardedStatus, error);
  });
  viewport->setEdgePickChangedCallback(
      [&](int selected, QVector<EdgePoint> changed) {
        if (synchronizing || tabs->currentIndex() == 3)
          return;
        if (hidden >= 0 && selected != base) {
          groups.dismiss();
          startEdges();
          return;
        }
        // Il picker accoda l'ultimo bordo cliccato. Un clic nel vuoto
        // richiama anch'esso la callback, ma non deve riaprire i gruppi.
        const bool different = body != selected || !std::equal(edges.begin(), edges.end(),
            changed.begin(), changed.end(), [](const EdgePoint &a, const EdgePoint &b) {
              return a.role == b.role && a.subshape == b.subshape;
            });
        groups.dismiss();
        body = selected;
        edges = std::move(changed);
        if (different && !edges.isEmpty())
          groups.suggest(body, edges, int(edges.size()) - 1, true);
        if (tabs->currentIndex() == 2)
          synchronizePaths();
        refresh(false);
      });
  viewport->setEdgePickPanelKeyCallbacks(
      [buttons] { buttons->button(QDialogButtonBox::Ok)->click(); },
      [&dialog] { dialog.reject(); });
  QObject::connect(&dialog, &QDialog::finished, viewport, [viewport] {
    viewport->clearBlendPreview();
    viewport->clearFilletRadiusHandles();
  });
  if (hidden >= 0)
    viewport->setPanelEditContext(hidden, viewport->sketchesBefore(hidden));
  synchronizePaths();
  initialized = true;
  tabs->setCurrentIndex(qBound(0, values.mode, 3));
  if (tabs->currentIndex() != 3)
    startEdges();
  else
    refresh(false);
  const auto commit = [&]() -> QString {
    const QString error = selectionError();
    if (!error.isEmpty())
      return error;
    return apply(body, currentEdges(), currentRadius(), chamfer, currentSpec());
  };
  result.applied = runFunctionPanel(qobject_cast<QMainWindow *>(parent), viewport, dialog,
                                    validationForm, buttons, commit);
  groups.dismiss();
  result.size = currentRadius();
  result.chamfer = chamfer;
  result.spec = currentSpec();
  viewport->clearFilletRadiusHandles();
  viewport->setPreviewCallback({});
  viewport->setReferencePickCallback(nullptr);
  viewport->cancelReferencePick();
  viewport->setReferenceMarks({});
  viewport->setEdgePickChangedCallback({});
  viewport->setEdgePickPanelKeyCallbacks({}, {});
  viewport->endEdgePick(true);
  viewport->clearBlendPreview();
  if (hidden >= 0)
    viewport->setPanelEditContext(-1);
  return result;
}

#pragma once

class QMenu;
class QByteArray;
class QString;
class CadViewport;

namespace ForgeCad::Gui {

struct MaterialPreviewOptions {
    bool reflections = true;
    bool shadows = true;
    bool floor = true;
};

void installMaterialPreviewAction(QMenu *menu, CadViewport *viewport);
QString validateRenderImage(const QByteArray &bytes, bool environment);
using RenderImageValidator = QString (*)(const QByteArray &, bool);
QMenu *installCadRenderActions(QMenu *menu, CadViewport *viewport, RenderImageValidator validate);

} // namespace ForgeCad::Gui

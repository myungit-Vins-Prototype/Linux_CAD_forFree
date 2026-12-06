#pragma once

#include <QColor>
#include <QSizeF>
#include <QVector3D>
#include <array>

class QMainWindow;
class QSettings;
class CadViewport;

namespace ForgeCad {

struct SceneLight {
    QVector3D offset;                 // assi della vista, in raggi della scena
    QColor color;
    float intensity = 1.0f;
    bool enabled = true;
    QSizeF size{0, 0};                // larghezza e altezza dei pannelli, in raggi
};

using SceneLights = std::array<SceneLight, 2>;

SceneLights defaultSceneLights(int preset);
SceneLights loadSceneLights(QSettings &settings, int preset);
void saveSceneLights(QSettings &settings, int preset, const SceneLights &lights);
void editSceneLights(QMainWindow *window, CadViewport *viewport);

} // namespace ForgeCad

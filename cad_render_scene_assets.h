#pragma once

#include <QByteArray>
#include <QColor>
#include <QString>

namespace ForgeCad {

struct RenderSceneAssets {
    static constexpr qsizetype maxAssetBytes = 64 * 1024 * 1024;
    QByteArray background;
    QByteArray environment;
    QString backgroundName;
    QString environmentName;
    QColor floorColor{132, 136, 141};
    bool reflections = true;
    bool floor = true;

    bool operator==(const RenderSceneAssets &other) const {
        return background == other.background && environment == other.environment
            && backgroundName == other.backgroundName && environmentName == other.environmentName
            && floorColor == other.floorColor && reflections == other.reflections && floor == other.floor;
    }
    bool valid() const {
        return background.size() <= maxAssetBytes && environment.size() <= maxAssetBytes
            && backgroundName.size() <= 1024 && environmentName.size() <= 1024 && floorColor.isValid();
    }
};

} // namespace ForgeCad

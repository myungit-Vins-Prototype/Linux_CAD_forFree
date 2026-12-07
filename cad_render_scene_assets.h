#pragma once

#include <QByteArray>
#include <QColor>
#include <QString>
#include <QQuaternion>
#include <QVector3D>
#include <cmath>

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
    QVector3D floorOffset;
    QVector3D floorRotation;

    bool operator==(const RenderSceneAssets &other) const {
        return background == other.background && environment == other.environment
            && backgroundName == other.backgroundName && environmentName == other.environmentName
            && floorColor == other.floorColor && reflections == other.reflections && floor == other.floor
            && floorOffset == other.floorOffset && floorRotation == other.floorRotation;
    }
    bool hasFloorPose() const { return !floorOffset.isNull() || !floorRotation.isNull(); }
    bool valid() const {
        const auto finite = [](QVector3D v) {
            return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z());
        };
        return finite(floorOffset) && finite(floorRotation) && background.size() <= maxAssetBytes && environment.size() <= maxAssetBytes
            && backgroundName.size() <= 1024 && environmentName.size() <= 1024 && floorColor.isValid();
    }
};

struct RenderTexture {
    QByteArray image;
    QString name;
    float repeat = 1.f;
    static constexpr float maxDisplacement = 10000.f; // millimetri CAD
    float displacement = 0.f;

    bool displaces() const { return displacement > 0.f && !image.isEmpty(); }

    bool operator==(const RenderTexture &other) const {
        return image == other.image && name == other.name && repeat == other.repeat
            && displacement == other.displacement;
    }
    bool valid() const {
        return image.size() <= RenderSceneAssets::maxAssetBytes && name.size() <= 1024
            && repeat >= .01f && repeat <= 100.f && displacement >= 0.f
            && displacement <= maxDisplacement;
    }
};

struct RenderFloorPose {
    QVector3D origin;
    QQuaternion rotation;
};

inline RenderFloorPose renderFloorPose(const RenderSceneAssets &assets, QVector3D minimum, QVector3D maximum, float gap) {
    const auto center = (minimum + maximum) * .5f;
    if (!assets.hasFloorPose()) return {{center.x(), center.y(), minimum.z() - gap}, {}};
    const auto rotation = QQuaternion::fromEulerAngles(assets.floorRotation);
    const auto normal = rotation.rotatedVector({0, 0, 1});
    const QVector3D axisWeights(std::abs(normal.x()), std::abs(normal.y()), std::abs(normal.z()));
    const float extent = QVector3D::dotProduct((maximum - minimum) * .5f, axisWeights);
    return {center - (extent + gap) * normal + assets.floorOffset, rotation};
}

} // namespace ForgeCad

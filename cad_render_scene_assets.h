#pragma once

#include <QByteArray>
#include <QColor>
#include <QString>
#include <QQuaternion>
#include <QVector3D>
#include <QVector2D>
#include <QVector>
#include <algorithm>
#include <optional>
#include <cmath>

namespace ForgeCad {

struct RenderSceneLight {
    QString name;
    QVector3D position;
    QQuaternion orientation;
    QColor color{Qt::white};
    float intensity = 1.f;
    bool enabled = true;
    QVector2D size; // dimensioni intere del pannello in millimetri, zero per luce puntiforme

    static constexpr float maxIntensity = 1000.f;
    bool operator==(const RenderSceneLight &other) const {
        return name == other.name && position == other.position && orientation == other.orientation
            && color == other.color && intensity == other.intensity && enabled == other.enabled && size == other.size;
    }
    bool isArea() const { return size.x() > 0.f && size.y() > 0.f; }
    QVector3D radiance() const {
        const auto linear = [](float channel) {
            return channel <= .04045f ? channel / 12.92f : std::pow((channel + .055f) / 1.055f, 2.4f);
        };
        return enabled ? QVector3D(linear(color.redF()), linear(color.greenF()), linear(color.blueF())) * intensity
                       : QVector3D();
    }
    bool valid() const {
        return name.size() <= 1024 && color.isValid() && intensity >= 0.f && intensity <= maxIntensity
            && std::isfinite(position.x()) && std::isfinite(position.y()) && std::isfinite(position.z())
            && std::abs(orientation.lengthSquared() - 1.f) < .001f
            && ((size.x() == 0.f && size.y() == 0.f)
                || (isArea() && std::isfinite(size.x()) && std::isfinite(size.y())));
    }
};

inline constexpr qsizetype maxRenderAssetBytes = 64 * 1024 * 1024;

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
        return image.size() <= maxRenderAssetBytes && name.size() <= 1024
            && repeat >= .01f && repeat <= 100.f && displacement >= 0.f
            && displacement <= maxDisplacement;
    }
};

} // namespace ForgeCad

// Aspetto persistente di corpi e pavimento. Il colore non impostato
// sui corpi eredita il colore delle facce CAD. L’indice di rifrazione è relativo all’aria.
struct RenderMaterial {
    enum Preset : quint8 { Custom, PolishedSteel, SatinAluminum, Plastic, Transparent };
    QColor color;
    double metallic = 0.0;
    double roughness = 0.42;
    double opacity = 1.0;
    Preset preset = Custom;
    ForgeCad::RenderTexture texture{};
    static constexpr double defaultIor = 1.5, minIor = 1.0, maxIor = 3.0;
    double ior = defaultIor;

    bool operator==(const RenderMaterial &other) const {
        return color == other.color && metallic == other.metallic && roughness == other.roughness
            && opacity == other.opacity && ior == other.ior && preset == other.preset && texture == other.texture;
    }
    bool valid() const {
        const auto unit = [](double value) { return value >= 0.0 && value <= 1.0; };
        return preset <= Transparent && unit(metallic) && unit(roughness) && unit(opacity)
            && ior >= minIor && ior <= maxIor && texture.valid();
    }
};

namespace ForgeCad {

struct RenderSceneAssets {
    static constexpr qsizetype maxAssetBytes = maxRenderAssetBytes;
    static constexpr float maxEnvironmentIntensity = 4.f;
    QByteArray background;
    QByteArray environment;
    QString backgroundName;
    QString environmentName;
    QString environmentLink; // percorso esterno. Se presente, environment è solo la copia in RAM.
    RenderMaterial floorMaterial{QColor(132, 136, 141), 0., .82, 1.};
    bool floorShadowsOnPhoto = true;
    bool reflections = true;
    bool floor = true;
    QVector3D floorOffset;
    QVector3D floorRotation;
    float environmentIntensity = 1.f;

    // Quattro RGBA32F per lampada. Limita la memoria del blocco a un MiB.
    static constexpr qsizetype maxLights = (1024 * 1024) / (16 * sizeof(float));
    // Una lista vuota è una scelta persistente. nullopt indica un documento da inizializzare.
    std::optional<QVector<RenderSceneLight>> lights;

    bool operator==(const RenderSceneAssets &other) const {
        return lights == other.lights && sameAppearance(other);
    }
    bool sameAppearance(const RenderSceneAssets &other) const {
        return background == other.background && environment == other.environment
            && backgroundName == other.backgroundName && environmentName == other.environmentName && environmentLink == other.environmentLink
            && floorMaterial == other.floorMaterial && floorShadowsOnPhoto == other.floorShadowsOnPhoto
            && reflections == other.reflections && floor == other.floor
            && floorOffset == other.floorOffset && floorRotation == other.floorRotation
            && environmentIntensity == other.environmentIntensity;
    }
    bool hasFloorPose() const { return !floorOffset.isNull() || !floorRotation.isNull(); }
    bool valid() const {
        const auto finite = [](QVector3D v) {
            return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z());
        };
        return finite(floorOffset) && finite(floorRotation) && background.size() <= maxAssetBytes && environment.size() <= maxAssetBytes
            && environmentIntensity >= 0.f && environmentIntensity <= maxEnvironmentIntensity
            && backgroundName.size() <= 1024 && environmentName.size() <= 1024 && environmentLink.size() <= 4096 && floorMaterial.color.isValid()
            && floorMaterial.valid()
            && (!lights || (lights->size() <= maxLights && std::all_of(lights->cbegin(), lights->cend(),
                                                                    [](const auto &light) { return light.valid(); })));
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

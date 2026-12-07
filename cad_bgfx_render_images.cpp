#include "cad_bgfx_render_images.h"
#include "cad_render_material_preview.h"

#include <QBuffer>
#include <QHash>
#include <QImageReader>
#include <QVector4D>
#include <QtCore/qfloat16.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace ForgeCad::Gui {
namespace {
constexpr qint64 maxPixels = 32 * 1024 * 1024;
// Foto e HDRI con mipmap possono essere aggiornati nello stesso frame.
// La somma resta sotto i 24 MiB disponibili nello staging Vulkan.
constexpr int backdropWidth = 2048, backdropHeight = 1536, environmentSide = 1024;

QImage decodeBackground(const QByteArray &bytes) {
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&buffer);
    const auto format = reader.format().toLower();
    if (format != "png" && format != "jpeg" && format != "jpg" && format != "webp" && format != "bmp") return {};
    const QSize size = reader.size();
    if (size.isEmpty() || qint64(size.width()) * size.height() > maxPixels) return {};
    reader.setAutoTransform(true);
    if (size.width() > backdropWidth || size.height() > backdropHeight)
        reader.setScaledSize(size.scaled(backdropWidth, backdropHeight, Qt::KeepAspectRatio));
    auto image = reader.read();
    if (image.width() > backdropWidth || image.height() > backdropHeight)
        image = image.scaled(backdropWidth, backdropHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image.convertToFormat(QImage::Format_RGBA8888);
}

using HdrImage = std::unique_ptr<bimg::ImageContainer, decltype(&bimg::imageFree)>;

HdrImage decodeEnvironment(const QByteArray &bytes, bx::AllocatorI &allocator) {
    HdrImage result(nullptr, bimg::imageFree);
    if (!bytes.startsWith("#?RADIANCE") && !bytes.startsWith("#?RGBE")
        && !bytes.startsWith("\x76\x2f\x31\x01")) return result;
    bimg::ImageContainer info{};
    const auto length = uint32_t(bytes.size());
    if (!bimg::imageParseInfo(&allocator, info, bytes.constData(), length)
        || !info.m_width || !info.m_height || info.m_width > 16384 || info.m_height > 16384
        || uint64_t(info.m_width) * info.m_height > uint64_t(maxPixels)) return result;
    result.reset(bimg::imageParse(&allocator, bytes.constData(), length, bimg::TextureFormat::RGBA32F));
    if (result && (result->m_format != bimg::TextureFormat::RGBA32F || result->m_depth > 1 || result->m_numLayers > 1
        || !result->m_data || uint64_t(result->m_width) * result->m_height * 4 * sizeof(float) > result->m_size)) result.reset();
    return result;
}

std::vector<QVector4D> reduceImage(const std::vector<QVector4D> &source, QSize from, QSize to) {
    std::vector<QVector4D> output(size_t(to.width()) * to.height());
    for (int y = 0; y < to.height(); ++y) {
        const int y0 = y * from.height() / to.height(), y1 = (y + 1) * from.height() / to.height();
        for (int x = 0; x < to.width(); ++x) {
            const int x0 = x * from.width() / to.width(), x1 = (x + 1) * from.width() / to.width();
            QVector4D sum;
            for (int row = y0; row < y1; ++row)
                for (int col = x0; col < x1; ++col) sum += source[size_t(row) * from.width() + col];
            output[size_t(y) * to.width() + x] = sum / float((y1 - y0) * (x1 - x0));
        }
    }
    return output;
}

bgfx::TextureHandle uploadEnvironment(const QByteArray &bytes, float &maxLod, PathTraceTextureSnapshot *snapshot) {
    bx::DefaultAllocator allocator;
    const auto image = decodeEnvironment(bytes, allocator);
    if (!image) return BGFX_INVALID_HANDLE;
    const auto *pixels = static_cast<const float *>(image->m_data);
    const int limit = int(std::min<uint32_t>(environmentSide, bgfx::getCaps()->limits.maxTextureSize));
    const QSize original(int(image->m_width), int(image->m_height));
    const QSize base = original.width() > limit || original.height() > limit
        ? original.scaled(limit, limit, Qt::KeepAspectRatio).expandedTo({1, 1}) : original;
    std::vector<QVector4D> level(size_t(base.width()) * base.height());
    const auto channel = [](float value) { return std::isfinite(value) ? std::clamp(value, 0.f, 65504.f) : 0.f; };
    for (int y = 0; y < base.height(); ++y) {
        const int y0 = y * original.height() / base.height(), y1 = (y + 1) * original.height() / base.height();
        for (int x = 0; x < base.width(); ++x) {
            const int x0 = x * original.width() / base.width(), x1 = (x + 1) * original.width() / base.width();
            QVector4D sum;
            for (int row = y0; row < y1; ++row) {
                for (int col = x0; col < x1; ++col) {
                    const float *pixel = pixels + 4 * (size_t(row) * original.width() + col);
                    sum += QVector4D(channel(pixel[0]), channel(pixel[1]), channel(pixel[2]), 1);
                }
            }
            level[size_t(y) * base.width() + x] = sum / float((y1 - y0) * (x1 - x0));
        }
    }
    if (snapshot) {
        snapshot->environmentSize = base;
        snapshot->environment.reserve(level.size());
        for (const auto &pixel : level) snapshot->environment.emplace_back(
            float(qfloat16(pixel.x())), float(qfloat16(pixel.y())), float(qfloat16(pixel.z())), 1.f);
    }
    std::vector<qfloat16> data;
    data.reserve(level.size() * 6);
    maxLod = 0;
    QSize size = base;
    for (;;) {
        for (const auto &pixel : level) {
            data.emplace_back(pixel.x()); data.emplace_back(pixel.y());
            data.emplace_back(pixel.z()); data.emplace_back(1.f);
        }
        if (size == QSize(1, 1)) break;
        const QSize next(std::max(1, size.width() / 2), std::max(1, size.height() / 2));
        level = reduceImage(level, size, next);
        size = next;
        ++maxLod;
    }
    if (!bgfx::isTextureValid(0, false, 1, bgfx::TextureFormat::RGBA16F, BGFX_SAMPLER_V_CLAMP))
        return BGFX_INVALID_HANDLE;
    return bgfx::createTexture2D(uint16_t(base.width()), uint16_t(base.height()), maxLod > 0, 1,
        bgfx::TextureFormat::RGBA16F, BGFX_SAMPLER_V_CLAMP,
        bgfx::copy(data.data(), uint32_t(data.size() * sizeof(qfloat16))));
}

void destroyTexture(bgfx::TextureHandle &texture) {
    if (bgfx::isValid(texture)) bgfx::destroy(texture);
    texture = BGFX_INVALID_HANDLE;
}
} // namespace

QImage decodeRenderColorTexture(const QByteArray &bytes) {
    return decodeBackground(bytes);
}

QString validateRenderImage(const QByteArray &bytes, bool environment) {
    if (bytes.isEmpty() || bytes.size() > RenderSceneAssets::maxAssetBytes)
        return QStringLiteral("Il file deve contenere un’immagine di massimo 64 MiB.");
    if (environment) {
        bx::DefaultAllocator allocator;
        if (!decodeEnvironment(bytes, allocator)) return QStringLiteral("HDRI non leggibile. Usa un panorama Radiance HDR o OpenEXR.");
    } else if (decodeBackground(bytes).isNull()) {
        return QStringLiteral("Immagine non leggibile. Usa PNG, JPEG, WebP o BMP.");
    }
    return {};
}

bool BgfxRenderImages::needsUpload(const RenderSceneAssets &assets) const {
    return (!assets.background.isEmpty() && assets.background != backgroundData_)
        || (!assets.environment.isEmpty() && assets.environment != environmentData_);
}

void BgfxRenderImages::update(const RenderSceneAssets &assets, PathTraceTextureSnapshot *snapshot) {
    if (assets.background != backgroundData_) {
        destroyTexture(background_);
        backgroundData_ = assets.background;
        backgroundSize_ = {};
        if (!backgroundData_.isEmpty()) {
            auto image = decodeBackground(backgroundData_);
            if (!image.isNull()) {
                const int limit = int(bgfx::getCaps()->limits.maxTextureSize);
                if (image.width() > limit || image.height() > limit)
                    image = image.scaled(limit, limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                backgroundSize_ = image.size();
                if (snapshot) snapshot->background = image;
                background_ = bgfx::createTexture2D(uint16_t(image.width()), uint16_t(image.height()), false, 1,
                    bgfx::TextureFormat::RGBA8, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
                    bgfx::copy(image.constBits(), uint32_t(image.sizeInBytes())));
            }
        }
    }
    if (assets.environment != environmentData_) {
        destroyTexture(environment_);
        environmentData_ = assets.environment;
        environmentMaxLod_ = 0;
        if (!environmentData_.isEmpty()) environment_ = uploadEnvironment(environmentData_, environmentMaxLod_, snapshot);
    }
}

void BgfxRenderImages::release() {
    destroyTexture(background_);
    destroyTexture(environment_);
    backgroundData_.clear();
    environmentData_.clear();
}
bool BgfxBodyTextures::update(const QList<QByteArray> &sources, QImage *snapshot) {
    if (sources == sources_) return valid_;
    release();
    sources_ = sources;
    rects_.resize(sources.size());
    QHash<QByteArray, int> indices;
    QList<QByteArray> unique;
    for (const auto &bytes : sources) {
        if (bytes.isEmpty() || indices.contains(bytes)) continue;
        indices.insert(bytes, int(unique.size()));
        unique.append(bytes);
    }
    if (unique.isEmpty()) return true;
    const int columns = int(std::ceil(std::sqrt(double(unique.size()))));
    const int rows = (int(unique.size()) + columns - 1) / columns;
    const int maxSide = int(std::min(2048u, bgfx::getCaps()->limits.maxTextureSize));
    const int content = std::min(512, maxSide / std::max(columns, rows) - 2);
    valid_ = false;
    if (content < 8) return false;
    const int tile = content + 2;
    QImage atlas(columns * tile, rows * tile, QImage::Format_RGBA8888);
    if (atlas.isNull()) return false;
    atlas.fill(Qt::black);
    for (int i = 0; i < unique.size(); ++i) {
        const auto image = decodeBackground(unique.at(i));
        if (image.isNull()) return false;
        const auto scaled = image.scaled(content, content, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
            .convertToFormat(QImage::Format_RGBA8888);
        if (scaled.isNull()) return false;
        const int x0 = (i % columns) * tile;
        const int y0 = (i / columns) * tile;
        // Repeat the opposite edge in the gutter for bilinear filtering at the seam.
        for (int y = 0; y < tile; ++y) {
            const auto *source = scaled.constScanLine((y + content - 1) % content);
            auto *target = atlas.scanLine(y0 + y) + 4 * x0;
            std::memcpy(target, source + 4 * (content - 1), 4);
            std::memcpy(target + 4, source, size_t(content) * 4);
            std::memcpy(target + 4 * (content + 1), source, 4);
        }
    }
    if (snapshot) *snapshot = atlas;
    constexpr uint64_t sampler = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
    const auto *pixels = bgfx::copy(atlas.constBits(), uint32_t(atlas.sizeInBytes()));
    texture_ = bgfx::createTexture2D(uint16_t(atlas.width()), uint16_t(atlas.height()), false, 1,
                                    bgfx::TextureFormat::RGBA8, sampler, pixels);
    if (!bgfx::isValid(texture_)) return false;
    for (qsizetype i = 0; i < sources.size(); ++i) {
        if (sources.at(i).isEmpty()) continue;
        const int index = indices.value(sources.at(i));
        rects_[i] = QVector4D(float((index % columns) * tile + 1) / atlas.width(),
                              float((index / columns) * tile + 1) / atlas.height(),
                              float(content) / atlas.width(), float(content) / atlas.height());
    }
    valid_ = true;
    return true;
}

void BgfxBodyTextures::release() {
    destroyTexture(texture_);
    sources_.clear();
    rects_.clear();
    valid_ = true;
}

} // namespace ForgeCad::Gui

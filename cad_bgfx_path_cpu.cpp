#include "cad_bgfx_path_cpu.h"
#include "cad_path_trace_dialog.h"
#include "kernel/fk_parallel.h"

#include <QElapsedTimer>
#include <QThread>
#include <QThreadPool>
#include <cmath>
#include <cstdint>
#include <limits>

namespace ForgeCad::Gui {
namespace {

// CPU equivalents for the compute shader's float vectors and math.
struct vec2 {
    float x{}, y{};
    vec2() = default;
    vec2(float value) : x(value), y(value) {}
    vec2(float x, float y) : x(x), y(y) {}
};

struct vec3 {
    float x{}, y{}, z{};
    vec3() = default;
    vec3(float value) : x(value), y(value), z(value) {}
    vec3(float x, float y, float z) : x(x), y(y), z(z) {}
    vec2 xy() const { return {x, y}; }
    vec2 yx() const { return {y, x}; }
};

struct vec4 {
    float x{}, y{}, z{}, w{};
    vec4() = default;
    vec4(float value) : x(value), y(value), z(value), w(value) {}
    vec4(float x, float y, float z, float w) : x(x), y(y), z(z), w(w) {}
    vec4(vec3 v, float w) : vec4(v.x, v.y, v.z, w) {}
    vec4(vec2 v, float z, float w) : vec4(v.x, v.y, z, w) {}
    explicit vec4(const QVector4D &v) : vec4(v.x(), v.y(), v.z(), v.w()) {}
    vec2 xy() const { return {x, y}; }
    vec2 zw() const { return {z, w}; }
    vec3 xyz() const { return {x, y, z}; }
    PathTraceHdrPixel pixel() const { return {x, y, z, w}; }
};

#define PT_ARITHMETIC(op) \
    vec2 operator op(vec2 a, vec2 b) { return {a.x op b.x, a.y op b.y}; } \
    vec3 operator op(vec3 a, vec3 b) { return {a.x op b.x, a.y op b.y, a.z op b.z}; }
PT_ARITHMETIC(+)
PT_ARITHMETIC(-)
PT_ARITHMETIC(*)
PT_ARITHMETIC(/)
#undef PT_ARITHMETIC

vec3 operator-(vec3 v) { return {-v.x, -v.y, -v.z}; }
vec3 &operator+=(vec3 &a, vec3 b) { return a = a + b; }
vec3 &operator*=(vec3 &a, vec3 b) { return a = a * b; }
vec3 &operator/=(vec3 &a, vec3 b) { return a = a / b; }
vec4 &operator+=(vec4 &a, vec4 b) {
    return a = vec4(a.xyz() + b.xyz(), a.w + b.w);
}
float min(float a, float b) { return std::min(a, b); }
float max(float a, float b) { return std::max(a, b); }
vec3 min(vec3 a, vec3 b) { return {min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)}; }
vec3 max(vec3 a, vec3 b) { return {max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)}; }
float clamp(float v, float a, float b) { return std::clamp(v, a, b); }
vec3 clamp(vec3 v, vec3 a, vec3 b) { return min(max(v, a), b); }
float abs(float v) { return std::abs(v); }
vec2 abs(vec2 v) { return {abs(v.x), abs(v.y)}; }
vec3 abs(vec3 v) { return {abs(v.x), abs(v.y), abs(v.z)}; }
float sqrt(float v) { return std::sqrt(v); }
vec3 sqrt(vec3 v) { return {sqrt(v.x), sqrt(v.y), sqrt(v.z)}; }
vec3 pow(vec3 a, vec3 b) { return {std::pow(a.x, b.x), std::pow(a.y, b.y), std::pow(a.z, b.z)}; }
float sin(float v) { return std::sin(v); }
float cos(float v) { return std::cos(v); }
float acos(float v) { return std::acos(v); }
float atan2(float y, float x) { return std::atan2(y, x); }
float step(float edge, float v) { return v < edge ? 0.f : 1.f; }
vec2 step(vec2 edge, vec2 v) { return {step(edge.x, v.x), step(edge.y, v.y)}; }
vec3 step(vec3 edge, vec3 v) { return {step(edge.x, v.x), step(edge.y, v.y), step(edge.z, v.z)}; }
float mix(float a, float b, float t) { return a + (b - a) * t; }
vec3 mix(vec3 a, vec3 b, vec3 t) { return a + (b - a) * t; }
float smoothstep(float a, float b, float v) {
    const float t = clamp((v - a) / (b - a), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
vec2 smoothstep(vec2 a, vec2 b, vec2 v) { return {smoothstep(a.x, b.x, v.x), smoothstep(a.y, b.y, v.y)}; }
float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
vec3 cross(vec3 a, vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float length(vec3 v) { return sqrt(dot(v, v)); }
vec3 normalize(vec3 v) {
    const float magnitude = length(v);
    return magnitude > 0.f ? v / magnitude : vec3(0.f);
}
vec3 reflect(vec3 ray, vec3 n) { return ray - 2.f * dot(n, ray) * n; }
vec3 refract(vec3 ray, vec3 n, float eta) {
    const float incidence = dot(n, ray);
    const float k = 1.f - eta * eta * (1.f - incidence * incidence);
    return k < 0.f ? vec3(0.f) : eta * ray - (eta * incidence + sqrt(k)) * n;
}
vec3 vec3_splat(float v) { return vec3(v); }
vec2 vec2_splat(float v) { return vec2(v); }
vec4 vec4_splat(float v) { return vec4(v); }

#include "shaders/bgfx_path_color.sh"

template<class Fetch>
vec4 bilinear(QSize size, vec2 uv, bool wrapX, Fetch fetch) {
    const float x = uv.x * size.width() - .5f, y = uv.y * size.height() - .5f;
    const int left = int(std::floor(x)), top = int(std::floor(y));
    const auto column = [&](int v) {
        return wrapX ? (v + size.width()) % size.width() : std::clamp(v, 0, size.width() - 1);
    };
    const int x0 = column(left), x1 = column(left + 1);
    const int y0 = std::clamp(top, 0, size.height() - 1), y1 = std::clamp(top + 1, 0, size.height() - 1);
    return vec4(mix(mix(fetch(x0, y0), fetch(x1, y0), x - left),
                    mix(fetch(x0, y1), fetch(x1, y1), x - left), y - top), 1.f);
}
vec4 sampleImage(const QImage &image, vec2 uv) {
    return bilinear(image.size(), uv, false, [&](int x, int y) {
        const auto *color = image.constScanLine(y) + x * 4;
        return vec3(color[0], color[1], color[2]) / 255.f;
    });
}

class Integrator {
public:
    explicit Integrator(const PathTraceCpuScene &scene) : scene(scene) {
        std::transform(scene.uniforms.begin(), scene.uniforms.end(), u_path.begin(),
                       [](const QVector4D &uniform) { return vec4(uniform); });
    }

    struct Pixel { vec4 beauty, albedo, normal; };
    Pixel pixel(int x, int y, int samples, PathTraceDenoiser denoiser, const std::atomic_bool &canceled) {
        const bool guided = isPathTraceOidn(denoiser);
        const bool native = denoiser == PathTraceDenoiser::Bgfx;
        Pixel sum;
        const vec2 position(x, y), size = u_path[15].xy();
        if (native) sum.albedo = surfaceGuide((position + .5f) / size);
        for (int i = 0; i < samples; ++i) {
            if ((i % 16) == 0 && canceled.load(std::memory_order_relaxed)) break;
            uint state = uint(x) + 4099u * uint(y) + 16785407u * uint(i + 1);
            const float dx = random(state), dy = random(state);
            vec3 albedo, normal;
            const vec3 radiance = integrate((position + vec2(dx, dy)) / size, state, albedo, normal);
            const float lum = native ? pathLuminance(radiance) : 0.f;
            sum.beauty += vec4(radiance, lum * lum);
            if (guided) {
                sum.albedo += vec4(albedo, 0.f);
                sum.normal += vec4(normal, 0.f);
            }
        }
        return sum;
    }

private:
    using uint = std::uint32_t;
    const PathTraceCpuScene &scene;
    std::array<vec4, PathTraceCpuScene::uniformCount> u_path;
    vec4 entry(int index) const { return vec4(scene.packed[size_t(index)]); }

    vec4 sampleEnvironment(vec2 uv) const {
        const auto &textures = scene.textures;
        return bilinear(textures.environmentSize, uv, true, [&](int x, int y) {
            return vec4(textures.environment[size_t(y) * textures.environmentSize.width() + x]).xyz();
        });
    }
    vec3 renderTextureColor(vec3 position, vec3 normal, vec4 rect, float repeat) const {
        const vec3 uvw = position * (.5f * repeat) + .5f;
        vec3 weight = abs(normal);
        weight *= weight;
        weight *= weight;
        weight /= max(weight.x + weight.y + weight.z, 1e-8f);
        const auto sample = [&](float u, float v) {
            const vec2 fract(u - std::floor(u), v - std::floor(v));
            const vec3 rgb = sampleImage(scene.textures.bodies, rect.xy() + fract * rect.zw()).xyz();
            return mix(rgb / 12.92f, pow((rgb + .055f) / 1.055f, vec3(2.4f)), step(vec3(.04045f), rgb));
        };
        return sample(uvw.y, uvw.z) * weight.x + sample(uvw.x, uvw.z) * weight.y + sample(uvw.x, uvw.y) * weight.z;
    }

#define FORGECAD_TRACE_OIDN 1
#define PT_XYZ(v) ((v).xyz())
#define PT_XY(v) ((v).xy())
#define PT_ZW(v) ((v).zw())
#define PT_YX(v) ((v).yx())
#define PT_INOUT(type) type &
#define PT_OUT(type) type &
#define PT_ENVIRONMENT(uv) sampleEnvironment(uv)
#define PT_BACKGROUND(uv) sampleImage(scene.textures.background, uv)
#include "shaders/bgfx_path_integrator.sh"
#undef PT_BACKGROUND
#undef PT_ENVIRONMENT
#undef PT_OUT
#undef PT_INOUT
#undef PT_YX
#undef PT_ZW
#undef PT_XY
#undef PT_XYZ
#undef FORGECAD_TRACE_OIDN
};

unsigned cpuWorkers() {
    return unsigned(std::clamp(QThread::idealThreadCount() - 1, 1, 12));
}

uchar displayByte(float value) {
    return std::isfinite(value) ? uchar(std::lround(255.f * std::clamp(value, 0.f, 1.f))) : 0;
}

} // namespace

std::shared_ptr<PathTraceCpuProbe> startPathTraceCpuProbe(std::shared_ptr<const PathTraceCpuScene> scene,
    PathTraceBand band, int samples, PathTraceDenoiser denoiser) {
    auto probe = std::make_shared<PathTraceCpuProbe>();
    QThreadPool::globalInstance()->start([probe, scene = std::move(scene), band, samples, denoiser] {
        try {
            const int width = scene->size.width();
            std::vector<PathTraceHdrPixel> measured(size_t(width) * band.rows);
            const auto render = [&](int tile) {
                Kernel::parallelFor(size_t((band.rows + tile - 1) / tile), cpuWorkers(), [&](size_t i) {
                    Integrator integrator(*scene);
                    const int start = int(i) * tile;
                    for (int y = start; y < std::min(start + tile, band.rows); ++y) {
                        if (probe->canceled.load(std::memory_order_relaxed)) return;
                        for (int x = 0; x < width; ++x) {
                            const auto pixel = integrator.pixel(x, band.firstRow + y, samples, denoiser, probe->canceled);
                            measured[size_t(y) * width + x] = pixel.beauty.pixel();
                        }
                    }
                });
            };
            render(4);
            probe->elapsedNs = std::numeric_limits<qint64>::max();
            for (const int tile : {1, 4, 8}) {
                if (probe->canceled.load(std::memory_order_relaxed)) break;
                QElapsedTimer timer;
                timer.start();
                render(tile);
                const qint64 elapsed = timer.nsecsElapsed();
                if (elapsed < probe->elapsedNs) {
                    probe->elapsedNs = elapsed;
                    probe->tileRows = tile;
                }
            }
        } catch (const std::exception &error) {
            probe->error = QStringLiteral("Calibrazione del tracciatore CPU non riuscita (%1).").arg(QString::fromUtf8(error.what()));
        }
        probe->ready.store(true, std::memory_order_release);
    });
    return probe;
}

std::shared_ptr<PathTraceCpuJob> startPathTraceCpuJob(std::shared_ptr<const PathTraceCpuScene> scene,
    const std::vector<PathTraceBand> &bands, int tileRows, int samples, PathTraceDenoiser denoiser) {
    auto job = std::make_shared<PathTraceCpuJob>();
    int totalRows = 0;
    for (const auto &band : bands) {
        for (int y = 0; y < band.rows; y += tileRows) {
            const int rows = std::min(tileRows, band.rows - y);
            job->tiles.push_back({band.firstRow + y, rows, totalRows});
            totalRows += rows;
        }
    }
    job->completedTiles = std::make_unique<std::atomic_bool[]>(job->tiles.size());
    const int width = scene->size.width();
    job->display = QImage(width, totalRows, QImage::Format_RGBA8888);
    if (job->display.isNull()) throw std::bad_alloc();
    const int layers = isPathTraceOidn(denoiser) ? 3 : denoiser == PathTraceDenoiser::Bgfx ? 2 : 0;
    for (int i = 0; i < layers; ++i)
        job->layers[size_t(i)].resize(size_t(width) * totalRows);
    auto *display = job->display.bits();
    const auto stride = job->display.bytesPerLine();
    QThreadPool::globalInstance()->start([job, scene = std::move(scene), samples, denoiser, layers, width, display, stride] {
        try {
            Kernel::parallelFor(job->tiles.size(), cpuWorkers(), [&](size_t i) {
                const auto &tile = job->tiles[i];
                Integrator integrator(*scene);
                for (int y = 0; y < tile.rows; ++y) {
                    const int row = tile.offsetRows + y;
                    auto *target = display + qsizetype(row) * stride;
                    for (int x = 0; x < width; ++x) {
                        if (job->canceled.load(std::memory_order_relaxed)) return;
                        const auto pixel = integrator.pixel(x, tile.firstRow + y, samples, denoiser, job->canceled);
                        const vec3 mapped = pathDisplayColor(pixel.beauty.xyz() / float(samples));
                        target[4 * x] = displayByte(mapped.x);
                        target[4 * x + 1] = displayByte(mapped.y);
                        target[4 * x + 2] = displayByte(mapped.z);
                        target[4 * x + 3] = 255;
                        if (layers > 0) {
                            const size_t index = size_t(row) * width + x;
                            job->layers[0][index] = pixel.beauty.pixel();
                            job->layers[1][index] = pixel.albedo.pixel();
                            if (layers == 3) job->layers[2][index] = pixel.normal.pixel();
                        }
                    }
                }
                job->completedTiles[i].store(true, std::memory_order_release);
                job->completedRows.fetch_add(tile.rows, std::memory_order_relaxed);
            });
        } catch (const std::exception &error) {
            job->error = QStringLiteral("Tracciamento CPU non riuscito (%1).").arg(QString::fromUtf8(error.what()));
        }
        job->ready.store(true, std::memory_order_release);
    });
    return job;
}

} // namespace ForgeCad::Gui

#include "cad_bgfx_path_cpu.h"
#include "cad_path_trace_dialog.h"
#include "kernel/fk_parallel.h"

#include <QElapsedTimer>
#include <QThread>
#include <QThreadPool>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>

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

int causticCell(int x, int y, int z, int side) {
    return x % side + side * (y % side + side * (z % side));
}

struct Photon {
    vec3 position, power;
    int receiver = -1;
    float radius2 = 0.f;
    int level = 0;

    bool valid() const {
        const auto d = abs(position);
        return receiver != -1 && d.x <= 48.f && d.y <= 48.f && d.z <= 48.f;
    }
};

// Un albero per ricevitore. Stima la densità dalle emissioni indipendenti:
// sette bande dello stesso raggio non equivalgono a sette lampade campionate.
class PhotonNeighborhood {
    struct Point {
        vec3 position;
        int axis = 0;
    };
    std::vector<Point> points_;
    static constexpr int neighbors = 12;
    static float coordinate(vec3 p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

    void split(int begin, int end) {
        if (end - begin <= 12) return;
        auto lo = points_[begin].position, hi = lo;
        for (int i = begin + 1; i < end; ++i) {
            lo = min(lo, points_[i].position);
            hi = max(hi, points_[i].position);
        }
        const auto size = hi - lo;
        const int axis = size.z > max(size.x, size.y) ? 2 : size.y > size.x ? 1 : 0;
        const int mid = (begin + end) / 2;
        std::nth_element(points_.begin() + begin, points_.begin() + mid, points_.begin() + end,
            [axis](const Point &a, const Point &b) { return coordinate(a.position, axis) < coordinate(b.position, axis); });
        points_[mid].axis = axis;
        split(begin, mid);
        split(mid + 1, end);
    }

    struct Search {
        vec3 position;
        float minimum;
        std::array<float, neighbors> distances;
        void consider(vec3 p) {
            const auto v = p - position;
            const float d2 = dot(v, v);
            if (d2 >= distances.front()) return;
            std::pop_heap(distances.begin(), distances.end());
            distances.back() = d2;
            std::push_heap(distances.begin(), distances.end());
        }
    };
    void nearest(int begin, int end, Search &s) const {
        if (s.distances.front() <= s.minimum) return;
        if (end - begin <= 12) {
            for (int i = begin; i < end; ++i) s.consider(points_[i].position);
            return;
        }
        const int mid = (begin + end) / 2;
        const auto &p = points_[mid];
        const float delta = coordinate(s.position, p.axis) - coordinate(p.position, p.axis);
        s.consider(p.position);
        if (delta < 0.f) nearest(begin, mid, s);
        else nearest(mid + 1, end, s);
        if (delta * delta < s.distances.front()) {
            if (delta < 0.f) nearest(mid + 1, end, s);
            else nearest(begin, mid, s);
        }
    }

public:
    void add(vec3 position) { points_.push_back({position}); }
    void build() { split(0, int(points_.size())); }
    float radius2(vec3 position, float minimum, float maximum) const {
        Search s{position, minimum, {}};
        s.distances.fill(maximum);
        nearest(0, int(points_.size()), s);
        return max(minimum, s.distances.front());
    }
};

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
    vec3 floorTextureColor(vec2 position, vec4 rect, float repeat) const {
        const vec2 uv = position * (.5f * repeat) + .5f;
        const vec2 fract(uv.x - std::floor(uv.x), uv.y - std::floor(uv.y));
        const vec3 rgb = sampleImage(scene.textures.bodies, rect.xy() + fract * rect.zw()).xyz();
        return mix(rgb / 12.92f, pow((rgb + .055f) / 1.055f, vec3(2.4f)), step(vec3(.04045f), rgb));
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
#define PT_CONST(declaration) static constexpr declaration
#define PT_CLASSIC (u_path[10].z > 0.5f)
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
#undef PT_CLASSIC
#undef PT_CONST
#undef FORGECAD_TRACE_OIDN

public:
    // Stesso punto e stessa sequenza casuale nei due metodi. Esclude
    // fondale, vetro e caustiche dalla misura della luce di base.
    vec3 meter(vec2 uv, uint seed, int samples) {
        u_path[11].y = 0.f;
        u_path[12] = vec4(0.f, 1.f, 1.f, 1.f);
        const Hit hit = trace(rayOrigin(uv), u_path[4].xyz(), 1.e10f, u_path[6].z > .5f);
        if (hit.material == -1 || (hit.material == -2 && u_path[14].x > .5f && u_path[18].w < .5f)) return {};
        if (entry(materialBase(hit.material) + 1).y < 1.f) return {};
        vec2 result;
        for (int i = 0; i < samples; ++i) {
            uint state = seed + 16785407u * uint(i + 1);
            auto paired = state;
            vec3 albedo, normal;
            u_path[10].z = 0.f;
            result.x += pathLuminance(integrate(uv, state, albedo, normal));
            u_path[10].z = 1.f;
            result.y += pathLuminance(integrate(uv, paired, albedo, normal));
        }
        const int group = hit.material == -2 ? 2 : entry(int(u_path[5].z) + hit.material * 3).w >= .5f ? 1 : 0;
        return vec3(result.x / samples, result.y / samples, float(group));
    }

    vec3 bandWeight(int band) { return spectralWeight(band); }

    struct Emission {
        vec3 origin, direction, power;
        uint state;
        Hit primary;
    };

    Emission emitPhoton(uint index, int light, uint ordinal, uint count) {
        uint state = 16785407u * (index + 1u);
        const int base = int(u_path[10].x) + 4 * light;
        const auto lamp = entry(base + 1);
        vec3 origin = sampleLamp(base, lamp.w, state);
        // Il modello normalizzato è contenuto nella sfera unitaria. Campionare
        // il suo angolo solido evita di perdere i raggi delle lampade lontane.
        const float distance = length(origin);
        const vec3 axis = distance > epsilon ? -origin / distance : vec3(0, 0, 1);
        const float aperture = distance > 1.f
            ? 1.f / (distance * distance * (1.f + sqrt(1.f - 1.f / (distance * distance)))) : 2.f;
        // Spirale di Fibonacci sul cono: stessa copertura nelle sette bande,
        // anche quando solo pochi raggi entrano in una fessura.
        const float cosine = 1.f - aperture * ((float(ordinal) + .5f) / count);
        const double turn = ordinal * .6180339887498948482;
        vec3 direction = hemisphere(axis, cosine, 2.f * pi * float(turn - std::floor(turn)));
        vec3 power = lamp.xyz() * (2.f * pi * aperture / count);
        return {origin, direction, power, state, trace(origin, direction, 1e10f, u_path[6].z > .5f)};
    }

    Photon photon(const Emission &emission, int band, bool &dispersive) {
        auto [origin, direction, power, state, primary] = emission;
        bool redirected = false;
        int reflections = 0;
        for (int step = 0; step <= 8 + int(u_path[15].z); ++step) {
            const Hit hit = step == 0 ? primary : trace(origin, direction, 1e10f, u_path[6].z > .5f);
            if (hit.material == -1) break;
            const vec3 position = origin + hit.distance * direction;
            const int material = materialBase(hit.material);
            const auto appearance = entry(material);
            const auto properties = entry(material + 1);
            const float transmission = surfaceTransmission(properties);
            const float metal = clamp(appearance.w, 0.f, 1.f);
            if (redirected && (1.f - transmission) * (1.f - metal) > .05f)
                return {position, power, hit.material};

            const bool front = dot(direction, hit.geometric) < 0.f;
            const vec3 geometric = front ? hit.geometric : -hit.geometric;
            vec3 n = front ? hit.normal : -hit.normal;
            if (dot(n, -direction) <= epsilon) n = geometric;
            const float ior = abs(properties.z);
            const bool solid = properties.z > 0.f;
            dispersive |= solid && transmission > 0.f && ior > 1.f && u_path[12].x > 0.f;
            const float indexOfRefraction = solid && transmission > 0.f ? spectralIor(ior, band) : ior;
            const float eta = !solid || front ? 1.f / indexOfRefraction : indexOfRefraction;
            vec3 through = solid ? refract(direction, n, eta) : direction;
            if (dot(through, geometric) > 0.f) {
                n = geometric;
                through = refract(direction, n, eta);
            }
            const float nv = clamp(dot(n, -direction), 0.f, 1.f);
            const float f = dot(through, through) < .01f ? 1.f : dielectricFresnel(nv, eta);
            const float contrast = (ior - 1.f) / (ior + 1.f);
            const auto color = clamp(appearance.xyz(), vec3(0), vec3(1));
            const auto f0 = mix(vec3(contrast * contrast), color, metal);
            // Le superfici opache ruvide disperdono la luce senza concentrarla.
            const float gloss = 1.f - smoothstep(.1f, .5f, properties.x);
            const vec3 reflected = transmission * f + (1.f - transmission) * gloss * fresnel(f0, nv);
            const float r = greatest(reflected);
            const float t = transmission * (1.f - f);
            if (r + t <= 0.f) break;
            if (random(state) * (r + t) < r || t == 0.f) {
                if (++reflections > int(u_path[15].z)) break;
                direction = reflect(direction, n);
                if (dot(direction, geometric) <= 0.f) direction = reflect(direction, geometric);
                power *= reflected * ((r + t) / r);
                redirected = true;
            } else {
                const vec3 tint = mix(vec3(1), color, .75f);
                power *= (solid ? sqrt(tint) : tint) * (r + t);
                redirected |= solid && abs(ior - 1.f) > 1e-6f;
                direction = through;
            }
            origin = position + geometric * (dot(direction, geometric) >= 0.f ? 2.f * epsilon : -2.f * epsilon);
        }
        return {};
    }
};

unsigned cpuWorkers() {
    return unsigned(std::clamp(QThread::idealThreadCount() - 1, 1, 12));
}

uchar displayByte(float value) {
    return std::isfinite(value) ? uchar(std::lround(255.f * std::clamp(value, 0.f, 1.f))) : 0;
}

} // namespace

TraceExposure measureTraceLighting(const PathTraceCpuScene &scene) {
    // Misura logaritmica sui mezzitoni. Taglia i decili estremi del
    // rapporto per non esporre tutta la scena su una singola luce o ombra.
    constexpr int columns = 24, rows = 18;
    const int lamps = int(scene.uniforms[10].y());
    const int samples = std::clamp(128 / std::max(1, lamps), 1, 16);
    if (lamps > 256) return {};
    std::array<vec3, columns * rows> readings;
    Kernel::parallelFor(rows, cpuWorkers(), [&](size_t y) {
        Integrator meter(scene);
        for (int x = 0; x < columns; ++x) {
            const vec2 uv((x + .5f) / columns, (y + .5f) / rows);
            readings[y * columns + x] = meter.meter(uv, uint32_t(x + y * 4099), samples);
        }
    });
    TraceExposure result{};
    for (size_t group = 0; group < result.size(); ++group) {
        std::vector<vec3> valid;
        for (auto v : readings) {
            if (v.z == float(group) && std::isfinite(v.x) && std::isfinite(v.y) && v.x >= 1e-5f && v.y >= 1e-5f)
                valid.push_back(v);
        }
        const int count = int(valid.size());
        if (count < 8) continue;
        std::sort(valid.begin(), valid.end(), [](vec3 a, vec3 b) { return a.x / a.y < b.x / b.y; });
        const int trim = count / 10;
        double path = 0., ray = 0.;
        for (int i = trim; i < count - trim; ++i) {
            path += std::log(double(valid[i].x));
            ray += std::log(double(valid[i].y));
        }
        auto &meter = result[group];
        meter.points = count - 2 * trim;
        meter.path = float(std::exp(path / meter.points));
        meter.ray = float(std::exp(ray / meter.points));
        meter.gain = std::clamp(meter.path / meter.ray, .125f, 32.f);
    }
    return result;
}

// Il pavimento analitico ha coordinate 2D esatte. Accumula una sola volta
// tutti i contributi: il render legge la luce già filtrata anche nei riflessi.
// Ogni livello raddoppia il passo e copre una zona più ampia del piano.
static int packFloorLight(PathTraceCpuScene &scene, std::vector<Photon> &photons, float scale, int side) {
    if (scene.uniforms[6].z() != 1.f) return 0;
    const auto xAxis = vec4(scene.uniforms[18]).xyz();
    const auto yAxis = cross(vec4(scene.uniforms[16]).xyz(), xAxis);
    constexpr int strip = 8, maxLayers = 7;
    const int strips = side / strip;
    struct Spot { float x, y, radius, inverse; vec3 peak; };
    std::vector<std::vector<Spot>> bins(maxLayers * strips);
    int layers = 0;
    for (auto &p : photons) {
        if (p.receiver != -2 || p.radius2 <= 0.f) continue;
        float x = dot(p.position, xAxis) * scale, y = dot(p.position, yAxis) * scale;
        float radius = sqrt(p.radius2) * scale;
        int level = 0;
        while (level + 1 < maxLayers && (radius >= 5.f || max(abs(x), abs(y)) + max(radius, 2.f) >= side / 2 - 2)) {
            ++level;
            x *= .5f;
            y *= .5f;
            radius *= .5f;
        }
        // Almeno due texel di raggio anche sul bordo lontano. Compensa
        // l'area in unità di scena per mantenere il flusso del fotone.
        const float pixels = max(radius, 2.f);
        const float factor = scale / (float(1 << level) * pixels);
        x += side / 2;
        y += side / 2;
        const Spot spot{x, y, pixels, 1.f / (pixels * pixels), p.power * (.95492965855f * factor * factor)};
        if (!(x >= pixels && x + pixels < side && y >= pixels && y + pixels < side)) continue;
        const int first = int(y - pixels) / strip, last = int(y + pixels) / strip;
        for (int row = first; row <= last; ++row) bins[level * strips + row].push_back(spot);
        layers = std::max(layers, level + 1);
        p.radius2 = 0.f; // già incluso nella mappa piana
    }
    const size_t base = scene.packed.size();
    scene.packed.resize(base + size_t(layers * side * side));
    Kernel::parallelFor(size_t(layers * strips), cpuWorkers(), [&](size_t row) {
        const int first = int(row % strips) * strip;
        for (const auto &spot : bins[row]) {
            const int low = std::max(first, int(spot.y - spot.radius));
            const int high = std::min(first + strip - 1, int(spot.y + spot.radius));
            for (int y = low; y <= high; ++y) {
                auto *line = scene.packed.data() + base + (row * strip + size_t(y - first)) * side;
                const float dy = y - spot.y;
                for (int x = int(spot.x - spot.radius); x <= int(spot.x + spot.radius); ++x) {
                    const float dx = x - spot.x;
                    const float t = max(0.f, 1.f - (dx * dx + dy * dy) * spot.inverse);
                    const auto value = spot.peak * (t * t);
                    line[x] += QVector4D(value.x, value.y, value.z, 0.f);
                }
            }
        }
    });
    return layers;
}

void buildCausticMap(PathTraceCpuScene &scene, int intensity, bool preview) {
    std::vector<int> active;
    const auto lamps = scene.uniforms[10];
    for (int i = 0; i < int(lamps.y()); ++i)
        if (!scene.packed[int(lamps.x()) + 4 * i + 1].toVector3D().isNull()) active.push_back(i);
    if (active.empty()) return;

    // Un indice per raggio mantiene stabile anche l'ordine delle somme.
    const size_t budget = preview && active.size() <= 16384 ? 16384 : 65536;
    const bool spectral = scene.uniforms[12].x() > 0.f;
    const size_t bands = spectral ? 7 : 1;
    std::vector<Photon> photons(budget * bands);
    Kernel::parallelFor(budget / 256, cpuWorkers(), [&](size_t block) {
        Integrator tracer(scene);
        for (size_t i = block * 256; i < (block + 1) * 256; ++i) {
            const size_t lamp = i % active.size();
            const size_t count = 1 + (budget - 1 - lamp) / active.size();
            const auto emission = tracer.emitPhoton(uint32_t(i), active[lamp], uint32_t(i / active.size()),
                                                    uint32_t(count));
            bool dispersive = false;
            for (size_t band = 0; band < bands; ++band) {
                auto &photon = photons[i * bands + band];
                photon = tracer.photon(emission, int(band), dispersive);
                if (!dispersive) break;
                photon.power *= tracer.bandWeight(int(band));
            }
        }
    });
    // Per ogni emissione scegliamo una banda arrivata a destinazione, alternando
    // il colore per non privilegiare il centro o un estremo dello spettro.
    std::unordered_map<int, PhotonNeighborhood> receivers;
    for (size_t i = 0; i < budget; ++i) {
        for (size_t j = 0; j < bands; ++j) {
            const auto &p = photons[i * bands + (i / active.size() + j) % bands];
            if (!p.valid()) continue;
            receivers[p.receiver].add(p.position);
            break;
        }
    }
    if (receivers.empty()) return;
    for (auto &item : receivers) item.second.build();

    // Ogni fotone occupa otto celle di un solo livello. Il raggio varia in
    // modo continuo, il livello serve solo a circoscrivere le letture.
    constexpr int fineCells = 64 * 64 * 64, coarseCells = 32 * 32 * 32;
    constexpr int maxLevel = 5, maxSamples = 128;
    const float frequency = preview ? 12.f : 20.f;
    const float minimum = .25f / (frequency * frequency);
    const auto &trees = receivers;
    Kernel::parallelFor(photons.size() / 256, cpuWorkers(), [&](size_t block) {
        for (size_t i = block * 256; i < (block + 1) * 256; ++i) {
            auto &p = photons[i];
            if (!p.valid()) continue;
            // Solo il piano analitico si estende lontano oltre i limiti del modello.
            const int limit = p.receiver == -2 && scene.uniforms[6].z() == 1.f ? maxLevel : 2;
            const float maximum = minimum * float(1 << (2 * limit));
            const auto tree = trees.find(p.receiver);
            p.radius2 = tree == trees.end() ? maximum : tree->second.radius2(p.position, minimum, maximum);
            while (p.level < limit && p.radius2 > minimum * float(1 << (2 * p.level))) ++p.level;
        }
    });
    const size_t header = scene.packed.size();
    scene.packed.emplace_back();
    constexpr int side = 320;
    const float scale = 5.f * frequency;
    const int layers = packFloorLight(scene, photons, scale, side);
    const size_t start = scene.packed.size();
    scene.packed[header] = {float(layers), float(side), scale, float(start)};
    int lastLevel = -1;
    for (const auto &p : photons)
        if (p.radius2 > 0.f) lastLevel = std::max(lastLevel, p.level);
    scene.uniforms[11] = QVector4D(float(header), intensity * .01f, frequency, float(lastLevel));
    if (lastLevel < 0) return;
    const int cells = fineCells + lastLevel * coarseCells;
    struct Cell {
        int count = 0, offset = 0, seen = 0, selected = 0;
    };
    std::vector<Cell> grid(cells);
    const auto visit = [&](const Photon &photon, auto emitCell) {
        if (photon.radius2 <= 0.f) return;
        const int level = photon.level;
        const int side = level ? 32 : 64;
        const int offset = level ? fineCells + (level - 1) * coarseCells : 0;
        const auto p = photon.position * (frequency / float(1 << level)) + 1023.5f;
        for (int dz = 0; dz < 2; ++dz) for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx)
            emitCell(offset + causticCell(int(p.x) + dx, int(p.y) + dy, int(p.z) + dz, side));
    };
    for (const auto &photon : photons) visit(photon, [&](int cell) { ++grid[cell].count; });
    size_t cursor = start + cells;
    for (auto &cell : grid) {
        cell.offset = int(cursor);
        cursor += 2 * std::min(cell.count, maxSamples);
    }
    if (cursor == start + cells) return;
    scene.packed.resize(cursor);
    for (int i = 0; i < cells; ++i) {
        const auto &cell = grid[i];
        if (cell.count)
            scene.packed[start + i] = QVector4D(float(cell.offset), float(cell.count),
                                               float(std::min(cell.count, maxSamples)), 0);
    }
    // Seleziona una volta gli stessi punti medi che il filtro leggerebbe
    // a ogni rimbalzo. Il conteggio completo resta disponibile per il flusso.
    for (const auto &photon : photons) visit(photon, [&](int index) {
        auto &cell = grid[index];
        if (cell.count > maxSamples && cell.seen++ != (cell.selected * cell.count + cell.count / 2) / maxSamples)
            return;
        int at = cell.offset + 2 * cell.selected++;
        const auto &p = photon.position;
        const auto &w = photon.power;
        scene.packed[at++] = QVector4D(p.x, p.y, p.z, float(photon.receiver));
        scene.packed[at++] = QVector4D(w.x, w.y, w.z, 1.f / photon.radius2);
    });
}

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

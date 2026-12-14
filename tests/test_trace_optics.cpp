#include "cad_bgfx_path_cpu.h"
#include "cad_path_trace_dialog.h"
#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>
#include <cmath>
#include <cstdio>
using namespace ForgeCad::Gui;
namespace {
// Fixture nello stesso spazio normalizzato della BVH del renderer.
// Il prisma triangolare chiuso ha otto triangoli divisi tra due foglie.
using V = QVector3D;
using W = QVector4D;
PathTraceCpuScene makeScene(float intensity, bool prism, bool relief = false) {
    PathTraceCpuScene scene;
    scene.size = {80, 48};
    auto &u = scene.uniforms;
    u[1] = {0, 0, 3, 0};
    u[2] = {1.5, 0, 0, 0};
    u[3] = {0, .9, 0, 0};
    u[4] = {0, 0, -1, 0};
    u[6] = {1, 0, 1, 1};
    u[7] = {.4, .4, .4, 0};
    u[8] = {1, 0, 0, 0};
    u[9] = {0, 1, 0, 0};
    u[12] = {0, 1, 1, 1};
    u[14] = {0, -1, 1, 1};
    u[15] = {80, 48, 6, 0};
    u[16] = {0, 0, 1, -1.85};
    u[17] = {0, 0, -1.85, 0};
    u[18] = {1, 0, 0, 0};
    auto &g = scene.packed;
    if (prism) {
        const W low(-1, -1, -1, 4), hi(1, 1, 1, 1);
        g = {low, hi, {-1, -1, -1, 36}, {1, 1, 1, 2}};
        if (relief) {
            g.emplace_back(-48, -48, -1.851, 66);
            g.emplace_back(48, 48, -1.849, 3);
            u[6].setZ(2.f);
        }
        V a(-.2, -.4, -.48), b(.2, -.4, -.48), c(-.2, -.4, .48), dy(0, .8, 0);
        auto triangle = [&](V x, V y, V z) {
            auto n = V::crossProduct(y - x, z - x).normalized();
            for (auto v : {x, y - x, z - x, n, n, n})
                g.emplace_back(v, 0.f);
        };
        triangle(a, b, c);
        triangle(a + dy, c + dy, b + dy);
        auto side = [&](V x, V y) {
            triangle(x, x + dy, y);
            triangle(y, x + dy, y + dy);
        };
        side(a, b);
        side(b, c);
        side(c, a);
        if (relief) {
            for (float sign : {-1.f, 1.f}) {
                g.emplace_back(-48 * sign, -48 * sign, -1.85f, -2);
                g.emplace_back(96 * sign, 0, 0, 0);
                g.emplace_back(0, 96 * sign, 0, 0);
                for (int k = 0; k < 3; ++k) g.emplace_back(0, 0, 1, 0);
            }
        }
        u[5] = {relief ? 3.f : 2.f, relief ? 6.f : 4.f, float(g.size()), 2048};
        g.emplace_back(1, 1, 1, 0);
        g.emplace_back(.05, 0, 1.5, 0);
        g.emplace_back();
    }
    u[7].setW(float(g.size()));
    g.emplace_back(.4, .4, .4, 0);
    g.emplace_back(.82, 1, -1.5, 0);
    g.emplace_back();
    u[10] = {float(g.size()), 1, 1, 0};
    g.push_back(prism ? W(-8, 0, 1.2, 0) : W(-1.3, -1, 1.4, 0));
    g.emplace_back(intensity, intensity, intensity, 0);
    g.emplace_back(1, 0, 0, 0);
    g.emplace_back(0, 1, 0, 0);
    return scene;
}
// Due triangoli adiacenti attraversano la soglia della riflessione totale.
// A parità di vertici la transizione deve seguire le normali della superficie.
// Con uno spigolo vero (normali separate) il salto di luce deve restare.
bool glassShadow(bool smooth) {
    auto scene = makeScene(1, false);
    auto &u = scene.uniforms;
    u[1] = {0, 0, -.5f, 0};
    u[2] = {.05f, 0, 0, 0};
    u[3] = {0, .05f, 0, 0};
    u[5] = {1, 2, 14, 2048};
    u[6].setW(0);
    u[7].setW(17);
    u[10] = {20, 1, 0, 0};
    u[15].setZ(1);
    const W up(0, 0, 1, 0), tilted(.8f, 0, .6f, 0);
    const W shared = (up + tilted).normalized();
    const auto left = smooth ? shared : up, right = smooth ? shared : tilted;
    scene.packed = {
        {-.6f, -1, -.801f, 2}, {.6f, 1, .001f, 1},
        {0, -1, 0, 0}, {0, 2, 0, 0}, {-.6f, 1, 0, 0}, left, left, up,
        {0, 1, 0, 0}, {0, -2, 0, 0}, {.6f, -1, -.8f, 0}, right, right, tilted,
        {1, 1, 1, 0}, {.12f, 0, 1.5f, 0}, {},
        {.4f, .4f, .4f, 0}, {.82f, 1, -1.5f, 0}, {},
        {0, 0, 2, 0}, {1, 1, 1, 0}, {1, 0, 0, 0}, {0, 1, 0, 0}
    };
    auto job = startPathTraceCpuJob(std::make_shared<PathTraceCpuScene>(std::move(scene)),
                                    {{0, 48}}, 8, 1, PathTraceDenoiser::Oidn);
    while (!job->ready.load()) QThread::msleep(1);
    if (!job->error.isEmpty()) return false;
    const auto &pixels = job->layers[0];
    const float a = pixels[24 * 80 + 39][0], b = pixels[24 * 80 + 40][0];
    printf("Ombra vetro %s, HDR adiacenti %.7f %.7f\n", smooth ? "liscio" : "spigolo", a, b);
    return a > 0.f && (smooth ? std::abs(a - b) < .01f * a : b < .01f * a);
}

// Uno specchio piano rimanda la luce di una sorgente puntiforme su un
// ricevitore distante. L'irradianza attesa è quella della sorgente virtuale
// dietro lo specchio. Un raggio di ricostruzione fisso lascia buchi fra i raggi.
bool mirrorCoverage(bool preview) {
    auto scene = makeScene(1, false);
    auto &u = scene.uniforms;
    constexpr int width = 128;
    constexpr float height = 16.f, distance = height + 2.f;
    scene.size = {width, width};
    u[1] = {0, 0, height + 1.f, 0};
    u[2] = {1, 0, 0, 0};
    u[3] = {0, 1, 0, 0};
    u[5] = {1, 2, 14, 2048};
    u[6].setW(0);
    u[7] = {1, 1, 1, 17};
    u[10] = {20, 1, 0, 0};
    u[15] = {width, width, 1, 0};
    u[16] = {0, 0, 1, height};
    u[17] = {0, 0, height, 0};
    const W up(0, 0, 1, 0);
    scene.packed = {
        {-.6f, -.6f, -.001f, 2}, {.6f, .6f, .001f, 1},
        {-.6f, -.6f, 0, 0}, {1.2f, 0, 0, 0}, {0, 1.2f, 0, 0}, up, up, up,
        {.6f, .6f, 0, 0}, {-1.2f, 0, 0, 0}, {0, -1.2f, 0, 0}, up, up, up,
        {1, 1, 1, 1}, {.05f, 1, -1.5f, 0}, {},
        {1, 1, 1, 0}, {.82f, 1, -1, 0}, {},
        {0, 0, 2, 0}, {1, 1, 1, 0}, {1, 0, 0, 0}, {0, 1, 0, 0}
    };
    buildCausticMap(scene, 100, preview);
    auto job = startPathTraceCpuJob(std::make_shared<PathTraceCpuScene>(std::move(scene)),
                                    {{0, width}}, 8, 1, PathTraceDenoiser::Oidn);
    while (!job->ready.load()) QThread::msleep(1);
    if (!job->error.isEmpty()) return false;
    double sum = 0, squared = 0;
    int holes = 0;
    for (int y = 0; y < width; ++y) for (int x = 0; x < width; ++x) {
        const double px = (x + .5) * 2. / width - 1., py = (y + .5) * 2. / width - 1.;
        const double expected = distance / (3.14159265359 * std::pow(distance * distance + px * px + py * py, 1.5));
        const double ratio = job->layers[0][y * width + x][0] / expected;
        sum += ratio;
        squared += (ratio - 1.) * (ratio - 1.);
        holes += ratio < .1;
    }
    const double mean = sum / (width * width), error = std::sqrt(squared / (width * width));
    printf("Specchio %s, flusso relativo %.5f, errore RMS %.5f, buchi %d/%d\n",
           preview ? "anteprima" : "finale", mean, error, holes, width * width);
    return holes == 0 && std::abs(mean - 1.) < .03 && error < .12;
}

double luminance(PathTraceCpuScene scene, float method, float gain) {
    scene.uniforms[10].setZ(method);
    scene.uniforms[12].setW(gain);
    int samples = 128;
    auto job = startPathTraceCpuJob(std::make_shared<PathTraceCpuScene>(std::move(scene)), {{0, 48}}, 8, samples,
                                    PathTraceDenoiser::Oidn);
    while (!job->ready.load())
        QThread::msleep(1);
    if (!job->error.isEmpty()) return 0.;
    double sum = 0;
    int count = 0;
    for (auto &p : job->layers[0]) {
        double y = (p[0] * .2126 + p[1] * .7152 + p[2] * .0722) / samples;
        if (y > 0) {
            sum += std::log(y);
            ++count;
        }
    }
    return count == 80 * 48 ? std::exp(sum / count) : 0.;
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    for (float i : {1.f, 4.f, 16.f}) {
        auto s = makeScene(i, false);
        auto meter = measureTraceLighting(s)[2];
        auto ref = luminance(s, 0, 1), before = luminance(s, 1, 1), after = luminance(s, 1, meter.gain);
        if (!(meter.points > 100 && ref > before && std::abs(after / ref - 1.) < .03)) return 1;
        printf("Luce %.1f, %d punti, PT %.6f RT %.6f fattore %.6f | 80x48 128 spp PT %.6f RT %.6f corretto %.6f scarto "
               "%.2f%%\n",
               i, meter.points, meter.path, meter.ray, meter.gain, ref, before, after, 100 * (after / ref - 1));
    }
    auto background = makeScene(1, false);
    background.uniforms[6].setZ(0);
    if (measureTraceLighting(background)[2].gain != 1.f) return 2;
    if (!glassShadow(true) || !glassShadow(false)) return 11;
    if (!mirrorCoverage(false) || !mirrorCoverage(true)) return 10;
    for (bool relief : {false, true}) {
        double previous = 0;
        for (float abbe : {0.f, 50.f, 20.f}) {
            auto s = makeScene(1, true, relief);
            s.uniforms[12].setX(abbe ? 1.f / abbe : 0);
            const size_t header = s.packed.size();
            buildCausticMap(s, 100, false);
            if (s.packed.size() <= header) return 6;
            const auto info = s.packed[header];
            const size_t start = size_t(info.w());
            const int last = int(s.uniforms[11].w());
            const size_t end = last < 0 ? start : start + 64 * 64 * 64 + size_t(last) * 32 * 32 * 32;
            if (s.packed.size() < end || (info.x() > 0) == relief) return 6;
            double total[3] = {}, x[3] = {};
            const int side = int(info.y());
            for (int layer = 0; layer < int(info.x()); ++layer) {
                const double step = double(1 << layer) / info.z();
                for (int j = 0; j < side * side; ++j) {
                    const double px = (j % side - side / 2) * step;
                    if (px < 1 || px > 14) continue;
                    auto light = s.packed.at(header + 1 + layer * side * side + j);
                    for (int c = 0; c < 3; ++c) {
                        const double flux = light[c] * step * step;
                        total[c] += flux;
                        x[c] += px * flux;
                    }
                }
            }
            size_t cursor = end;
            bool compacted = false;
            for (size_t cell = start; cell < end; ++cell) {
                auto span = s.packed[cell];
                int count = int(span.y()), samples = int(span.z());
                if (samples != std::min(128, count)) return 7;
                if (!samples) continue;
                if (size_t(span.x()) != cursor || cursor + 2 * samples > s.packed.size()) return 8;
                compacted |= count > samples;
                for (int i = 0; i < samples; ++i, cursor += 2) {
                    auto p = s.packed[cursor], f = s.packed[cursor + 1];
                    if (p.w() != -2 || p.x() < 1 || p.x() > 14) continue;
                    for (int c = 0; c < 3; c++) {
                        const double flux = double(f[c]) * count / (8 * samples);
                        x[c] += p.x() * flux;
                        total[c] += flux;
                    }
                }
            }
            if (cursor != s.packed.size() || (relief && abbe > 0 && !compacted)) return 9;
            // Il baricentro sul ricevitore
            // deve spostarsi verso il prisma al diminuire della lunghezza d'onda.
            for (int channel = 0; channel < 3; ++channel)
                if (!(total[channel] > 0.)) return 3;
            const double red = x[0] / total[0], green = x[1] / total[1], blue = x[2] / total[2];
            if (abbe == 0 && (red != green || green != blue)) return 4;
            if (abbe > 0 && !(red > green && green > blue && red - blue > previous)) return 5;
            previous = red - blue;
            printf("Prisma %s Abbe %.0f RGB x %.6f %.6f %.6f flusso %.6f %.6f %.6f\n", relief ? "mesh" : "piano", abbe, x[0] / total[0], x[1] / total[1],
                   x[2] / total[2], total[0], total[1], total[2]);
        }
    }
    QThreadPool::globalInstance()->waitForDone();
    return 0;
}

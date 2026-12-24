#pragma once
#include "fk_surface_mapping.h"
#include <exception>
#include <memory>
#include <vector>
namespace ForgeCad::Kernel {
// Corrispondenza comune piano/quilt basata sulle lunghezze delle isocurve.
// Un carrier o due facce tangenti con giunzione isoparametrica U; nessuna
// proiezione per raggi. La mappa non promette isometria su doppia curvatura.
// I corpi destinazione devono restare immutabili e vivi quanto questa mappa.
struct SurfaceFlattenStats {
    double minimumStretch = 1, maximumStretch = 1;
    double minimumAreaRatio = 1, maximumAreaRatio = 1;
    double boundaryDeviation = 0;
    int samples = 0;
};
// Origine deterministica: punto interno di una faccia o centro del bordo
// topologico comune. Non riassocia geometrie per prossimita'.
Vec2 surfaceQuiltAnchor(const std::vector<SurfaceTargetFace> &targets);
struct SurfaceBendResult {
    Body body;
    BodyHistory history;
    double deviation = 0;
    std::exception_ptr error;
};
namespace detail { struct MappingWork; }
class SurfaceQuiltMap {
public:
    SurfaceQuiltMap(const std::vector<SurfaceTargetFace> &targets, const Vec2 &anchor);
    Vec2 flatten(std::size_t patch, const Vec2 &uv) const;
    // Quota lungo la normale orientata, in millimetri. carrierOnly consente
    // la continuazione del carrier per il fit fuori dal materiale sorgente.
    Vec3 fold(const Vec3 &flat, bool carrierOnly = false) const;
    // Appiattimento non isometrico, con bordo comune condiviso e genealogia.
    // Su una sola Plane i contorni Line/NURBS conservano i coefficienti
    // originali con limite continuo di arrotondamento; altre famiglie
    // mantengono il fit campionato. Il gap dei vertici e' misurato sui
    // punti valutati, non certifica la valutazione esatta degli estremi.
    // Gli estremi delle variazioni metriche sono misure campionate interne
    // al trim, non limiti globali certificati.
    Body flattenSheet(const Frame3 &plane, double tolerance, SurfaceFlattenStats *stats = nullptr,
        BodyHistory *history = nullptr) const;
    Body bend(const Body &source, const SurfaceWrapOptions &options, BodyHistory *history = nullptr,
        double *deviation = nullptr) const;
    // Piega piu' corpi con la stessa mappa, dividendo i core prima fra i corpi e
    // poi dentro quelli ancora in corso. Ogni risultato e' identico a bend sullo
    // stesso corpo; un errore resta nel suo posto e ferma i corpi seguenti non
    // iniziati (body vuoto, senza error). L'annullamento si propaga subito.
    std::vector<SurfaceBendResult> bendAll(const std::vector<const Body *> &sources, const SurfaceWrapOptions &options) const;

private:
    Body bendOne(const Body &source, const SurfaceWrapOptions &options, BodyHistory &history, double &deviation,
        const detail::MappingWork &work, std::size_t memory) const;
    struct Data;
    std::shared_ptr<const Data> data_;
};
}

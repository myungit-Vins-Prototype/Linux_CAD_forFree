#pragma once

#include "cad_forge.h"

namespace ForgeCad {

inline constexpr int kThreadCenterRole = 1 << 11;

// Come negli altri riferimenti di schizzo, kind 7 senza elemento indica
// l'intero schizzo. La definizione conserva un'unica sorgente, anche a zero fori.
inline bool wholeThreadSketch(const ThreadParameters &p) {
    return p.centers.size() == 1 && p.centers.first().source.kind == 7
        && p.centers.first().source.element.kind == -1;
}

int threadSketchPointCount(const SketchObject &sketch);
bool threadSketchFace(const Kernel::Body &body, const SketchObject &sketch,
                      const QVector<ThreadCenter> &centers, EdgePoint &face);

struct ThreadPilot {
    double diameter = 0;
    double minimum = 0, maximum = 0;
};

ThreadPilot threadPilot(double nominal, double pitch, int pilotClass);

struct ThreadBottom {
    double angle = 0;  // gradi inclusi, zero se manca la punta conica
    bool first = false; // fondo all'inizio dell'asse naturale del cilindro
};

ThreadBottom threadBottom(const Kernel::Body &body, const ThreadFaceInfo &face);

// Espande la selezione su una copia prima di anteprima e ricostruzione.
// Restituisce il primo errore.
QString resolveThreadCenters(ThreadParameters &parameters, int owner, const QVector<SketchObject> &sketches,
                             const QVector<ExtrusionObject> &bodies);
bool threadPlaneInfo(const Kernel::Body &body, const EdgePoint &point, ThreadFaceInfo &info, HelixBase &base);
ForgeBody drillThread(const ForgeBody &body, const ThreadFaceInfo &info, HelixBase base, const ThreadParameters &p,
                      const SketchObject *pointSketch, QString *notice = nullptr);
bool curvedThreadBase(const Kernel::Body &body, const ThreadParameters &parameters, ThreadFaceInfo &info,
                      HelixBase &base, QString *error, int owner, const QVector<SketchObject> &sketches,
                      const QVector<ExtrusionObject> &bodies);
ForgeBody forgeThread(const ForgeBody &base, const ThreadParameters &parameters, QString *error, const SketchObject *pointSketch,
                      QString *notice = nullptr, int owner = -1, const QVector<SketchObject> &sketches = {},
                      const QVector<ExtrusionObject> &bodies = {});

// Restituisce nullptr se non e' dimostrata la separazione dal resto del pezzo.
ForgeBody directThread(const ForgeBody &body, const ThreadFaceInfo &face, const HelixBase &base,
                       const ThreadParameters &parameters, double length, double depth, double halfWidth, QString *notice = nullptr);
}

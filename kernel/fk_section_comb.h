#pragma once
#include "fk_boolean.h"

namespace ForgeCad::Kernel {
struct SurfaceCurvature {
    Vec3 normal;
    double minimum = 0, maximum = 0;
    double tensor[3][3] = {};
};
// Forma di curvatura in coordinate mondo; false nei punti singolari.
bool surfaceCurvature(const Surface &, double u, double v, SurfaceCurvature &);

struct SectionTooth {
    Vec3 point, direction;
    double curvature = 0;
    Vec2 uv{};
    bool extremum = false, inflection = false;
};

bool sectionTooth(const Surface &surface, const Vec3 &point, const Vec3 &axis,
                  double tolerance, SectionTooth &sample);
std::vector<double> sectionStations(const BodySectionCurve &piece, int count);
bool markSectionChanges(std::vector<SectionTooth> &path, int &turns, int &flips);
} // namespace ForgeCad::Kernel

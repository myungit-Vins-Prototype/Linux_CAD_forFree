#pragma once
#include "fk_bspline_surface.h"
#include "fk_precision.h"
#include "fk_topology.h"
namespace ForgeCad::Kernel::detail {
// blendSurface rappresenta anche un raccordo fra piano e cilindro con
// sezioni razionali quadratiche. La normale parametrica può essere opposta
// alla normale uscente. Verifichiamo la sezione su ogni tratto della guida,
// compresi entrambi gli estremi, senza dedurre il raggio dalla freccia 3D.
inline double circularBlendRadius(const Body &solid, const Face &face, double thickness) {
    const auto *s = dynamic_cast<const BSplineSurface *>(face.surface.get());
    if (!s || !s->isRational() || s->vDegree() != 2 || s->vPoleCount() != 3 || face.loops.size() != 1 ||
        solid.loopFins(face.loops.front()).size() != 4)
        return 0.;
    const auto &knots = s->uKnots();
    const auto domain = s->vDomain();
    const double tol = linearResolution();
    double radius = 0.;
    for (int i = s->uDegree(); i < s->uPoleCount(); ++i) {
        if (knots[i] == knots[i + 1])
            continue;
        for (int j = 0; j <= 2 * s->uDegree(); ++j) {
            const double u = knots[i] + (knots[i + 1] - knots[i]) * j / (2 * s->uDegree());
            const auto arc = s->uIsoCurve(u);
            const auto &p = arc.poles();
            const double w2 = arc.weight(1) * arc.weight(1) / (arc.weight(0) * arc.weight(2));
            if (!(w2 > 0. && w2 < 1.))
                return 0.;
            // Per l'arco minore w=cos(apertura/2). Calcolo locale per
            // conservare la precisione anche dopo traslazione del pezzo.
            const Vec3 a = p[0] - p[1], b = p[2] - p[1], center = (a + b) / (2. * (1. - w2));
            const Vec3 x = a - center, y = b - center;
            const double r = norm(x);
            if (!(r > tol && r <= thickness + tol) || std::abs(norm(y) - r) > tol ||
                std::abs(dot(x, a)) > tol * norm(a) || std::abs(dot(y, b)) > tol * norm(b))
                return 0.;
            if (radius == 0.)
                radius = r;
            if (std::abs(radius - r) > tol)
                return 0.;
            const double sign = face.sense ? 1. : -1.;
            if (dot(x, s->normal(u, domain.lo)) * sign <= 0. || dot(y, s->normal(u, domain.hi)) * sign <= 0.)
                return 0.;
        }
    }
    return radius;
}

} // namespace ForgeCad::Kernel::detail

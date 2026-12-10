#pragma once

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>

namespace ForgeCad {

// Gli estremi del tratto e i punti stazionari bastano per la distanza da
// un punto. Per il minimo proiettato conta anche l'intersezione con la
// retta di distanza zero, indicata dalla proiezione firmata sul versore.
template<class Point, class OnArc, class Distance>
Point circularDistanceExtremum(const Point &center, double radius, Point first, Point last,
                               Point direction, OnArc onArc, Distance distance, bool minimum,
                               std::optional<double> targetProjection = std::nullopt) {
    Point best = (minimum ? distance(first) <= distance(last) : distance(first) >= distance(last)) ? first : last;
    const double length = std::hypot(direction.x(), direction.y());
    if (length == 0.0) return best;
    const Point radial = direction * (radius / length);
    const auto consider = [&](const Point &candidate) {
        if (!onArc(candidate)) return;
        const double value = distance(candidate), previous = distance(best);
        if (minimum ? value < previous : value > previous) best = candidate;
    };
    for (const Point &candidate : {center + radial, center - radial}) consider(candidate);
    if (minimum && targetProjection && radius > 0.0 && std::abs(*targetProjection) <= radius) {
        const Point axis(direction.x() / length, direction.y() / length);
        const double component = *targetProjection / radius;
        const double height = radius * std::sqrt(std::max(0.0, (1.0 - component) * (1.0 + component)));
        const Point base = center + axis * *targetProjection;
        const Point lateral = Point(-axis.y(), axis.x()) * height;
        for (const Point &candidate : {base + lateral, base - lateral}) consider(candidate);
    }
    return best;
}
}

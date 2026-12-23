#include "fk_bspline_isoline.h"

#include "fk_bspline_basis.h"
#include "fk_cancel.h"

namespace ForgeCad::Kernel::detail {

BSplineUIsoline::BSplineUIsoline(const BSplineSurface &surface, double u, const Interval &vRange)
    : placed_(surface), source_(surface.basis() ? *surface.basis() : surface), u_(u), range_(vRange) {
    if (!std::isfinite(u) || !vRange.isFinite() || vRange.hi < vRange.lo)
        throw std::invalid_argument("BSplineUIsoline: parametri non validi");
    const int p = source_.uDegree();
    const int su = findSpan(source_.uKnots(), p, source_.uPoleCount(), u);
    ScratchBuffer<double> basis(2 * (p + 1));
    basisFunctionDerivatives(source_.uKnots(), su, u, p, std::min(1, p), basis.data());
    const int q = source_.vDegree();
    first_ = findSpan(source_.vKnots(), q, source_.vPoleCount(), vRange.lo) - q;
    const int last = findSpan(source_.vKnots(), q, source_.vPoleCount(), vRange.hi);
    columns_.resize(last - first_ + 1);
    const bool rational = source_.isRational();
    // Attraversa le righe contigue della rete, mantenendo la somma
    // in ordine crescente di i per ciascuna colonna della isolinea.
    for (int j = first_; j <= last; ++j) columns_[j - first_].origin = source_.pole(su - p, j);
    for (int i = 0; i <= p; ++i) {
        cancellationPoint();
        const double a = basis[i], b = basis[p + 1 + i];
        for (int j = first_; j <= last; ++j) {
            auto &column = columns_[j - first_];
            const Vec3 delta = source_.pole(su - p + i, j) - column.origin;
            if (rational) {
                const double weight = source_.weight(su - p + i, j);
                column.value += (a * weight) * delta;
                column.du += (b * weight) * delta;
                column.weight += a * weight;
                column.duWeight += b * weight;
            } else {
                column.value += a * delta;
                column.du += b * delta;
                column.weight = 1.;
            }
        }
    }
}

void BSplineUIsoline::evaluate(double v, Vec3 *out) const {
    if (!std::isfinite(v)) throw std::invalid_argument("BSplineUIsoline: parametro v non valido");
    if (v < range_.lo || v > range_.hi) {
        placed_.evaluate(u_, v, 1, out);
        return;
    }
    const int q = source_.vDegree();
    const int sv = findSpan(source_.vKnots(), q, source_.vPoleCount(), v);
    ScratchBuffer<double> basis(2 * (q + 1));
    basisFunctionDerivatives(source_.vKnots(), sv, v, q, std::min(1, q), basis.data());
    combine(sv, basis.data(), out);
}

void BSplineUIsoline::combine(int sv, const double *basis, Vec3 *out) const {
    const int q = source_.vDegree();
    const Vec3 origin = columns_[sv - q - first_].origin;
    Vec3 a, au, av;
    double w = 0.0, wu = 0.0, wv = 0.0;
    for (int j = 0; j <= q; ++j) {
        const auto &column = columns_[sv - q + j - first_];
        const Vec3 delta = column.origin - origin;
        const Vec3 point = column.value + column.weight * delta;
        const Vec3 du = column.du + column.duWeight * delta;
        a += basis[j] * point;
        au += basis[j] * du;
        av += basis[q + 1 + j] * point;
        w += basis[j] * column.weight;
        wu += basis[j] * column.duWeight;
        wv += basis[q + 1 + j] * column.weight;
    }
    out[0] = source_.isRational() ? a / w : a;
    out[2] = source_.isRational() ? (au - wu * out[0]) / w : au;
    out[1] = source_.isRational() ? (av - wv * out[0]) / w : av;
    out[0] += origin;
    out[3] = Vec3();
    if (placed_.basis()) {
        out[0] = placed_.placement().applyToPoint(out[0]);
        out[1] = placed_.placement().applyToVector(out[1]);
        out[2] = placed_.placement().applyToVector(out[2]);
    }
}

void BSplineUIsoline::evaluate(double v, Vec3 *out, BasisSample &sample) const {
    const int q = source_.vDegree();
    if (q > 5 || !(v >= range_.lo && v <= range_.hi)) {
        evaluate(v, out);
        return;
    }
    cancellationPoint();
    if (sample.source != &source_ || sample.parameter != v) {
        const int span = findSpan(source_.vKnots(), q, source_.vPoleCount(), v);
        basisFunctionDerivatives(source_.vKnots(), span, v, q, 1, sample.basis);
        sample.span = span;
        sample.parameter = v;
        sample.source = &source_;
    }
    if (q != 3 || source_.isRational()) {
        combine(sample.span, sample.basis, out);
        return;
    }
    // Nel caso cubico polinomiale i pesi di colonna sono esattamente
    // uno e le derivate dei pesi zero.
    const Column *columns = columns_.data() + (sample.span - 3 - first_);
    const Vec3 origin = columns[0].origin;
    Vec3 a, au, av;
    for (int j = 0; j < 4; ++j) {
        const Vec3 point = columns[j].value + (columns[j].origin - origin);
        a += sample.basis[j] * point;
        au += sample.basis[j] * columns[j].du;
        av += sample.basis[4 + j] * point;
    }
    out[0] = a + origin;
    out[1] = av;
    out[2] = au;
    out[3] = Vec3();
    if (placed_.basis()) {
        out[0] = placed_.placement().applyToPoint(out[0]);
        out[1] = placed_.placement().applyToVector(out[1]);
        out[2] = placed_.placement().applyToVector(out[2]);
    }
}

}

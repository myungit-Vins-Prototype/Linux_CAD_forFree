#ifndef FORGECAD_FK_QUADRATURE_H
#define FORGECAD_FK_QUADRATURE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <vector>

#include "fk_cancel.h"

// Quadratura adattiva di Gauss-Kronrod 7-15 (nodi e pesi di QUADPACK), per
// integrali lungo le curve (lunghezze, aree, numeri di avvolgimento) e,
// annidata, sulle facce (proprieta' di massa).
namespace ForgeCad::Kernel::detail {

inline constexpr double kKronrodNodes[8] = {
    0.991455371120812639206854697526329, 0.949107912342758524526189684047851,
    0.864864423359769072789712788640926, 0.741531185599394439863864773280788,
    0.586087235467691130294144845693013, 0.405845151377397166906606412076961,
    0.207784955007898467600689403773245, 0.0};
inline constexpr double kKronrodWeights[8] = {
    0.022935322010529224963732008058970, 0.063092092629978553290700663189204,
    0.104790010322250183839876322541518, 0.140653259715525918745189590510238,
    0.169004726639267902826583426598550, 0.190350578064785409913256402421014,
    0.204432940075298892414161999234649, 0.209482141084727828012999174891714};
inline constexpr double kGaussWeights[4] = {
    0.129484966168869693270611432679082, 0.279705391489276667901467771423780,
    0.381830050505118944950369775488975, 0.417959183673469387755102040816327};

// Il percorso ordinario conserva le formule; solo gli overflow usano
// mezze coordinate, senza sommare o sottrarre prima gli estremi grandi.
inline double quadratureMiddle(double a, double b) {
    if (!std::isfinite(a) || !std::isfinite(b)) throw std::domain_error("quadratura: estremi non finiti");
    const double sum = a + b;
    return std::isfinite(sum) ? 0.5 * sum : 0.5 * a + 0.5 * b;
}
inline double quadratureHalf(double a, double b) {
    const double difference = b - a;
    const double half = std::isfinite(difference) ? 0.5 * difference : 0.5 * b - 0.5 * a;
    if (half == 0.0 && a != b) throw std::domain_error("quadratura: semiampiezza non rappresentabile");
    return half;
}
inline double quadratureNode(double a, double b, double node, double parameter, bool roundedHalf) {
    const double lo = std::min(a, b), hi = std::max(a, b);
    if (!roundedHalf && parameter >= lo && parameter <= hi) return parameter;
    // Il centro arrotondato può spostare un nodo oltre un estremo.
    // Ricalcola solo in quel caso o quando la semiampiezza era inesatta.
    const double fraction = 0.5 * (1.0 + node), width = b - a;
    const double mapped = std::isfinite(width) ? std::fma(width, fraction, a)
                                              : std::fma(fraction, b, (1.0 - fraction) * a);
    return std::clamp(mapped, lo, hi);
}

inline double quadratureProduct(double scale, double half, double sum, int exponentShift = 0) {
    if (!std::isfinite(scale) || !std::isfinite(half) || !std::isfinite(sum))
        throw std::domain_error("quadratura: fattore non finito");
    int es, eh, ev;
    const double ms = std::frexp(scale, &es), mh = std::frexp(half, &eh), mv = std::frexp(sum, &ev);
    const double value = std::scalbn((ms * mh) * mv, es + eh + ev + exponentShift);
    if (!std::isfinite(value)) throw std::domain_error("quadratura: prodotto non rappresentabile");
    return value;
}
// Pannello senza parametri interni rappresentabili. Usa la media degli
// estremi come stima e conserva la variazione per la decisione adattiva.
inline bool quadratureAdjacent(double a, double b, double center) {
    return a != b && (center == a || center == b);
}

inline double quadratureEndpointIntegral(double left, double right, double width) {
    const double sum = left + right;
    if (std::isfinite(sum)) return quadratureProduct(0.5, width, sum);
    return quadratureProduct(1.0, width, 0.5 * left + 0.5 * right);
}

inline double quadratureEndpointVariation(double left, double right, double width) {
    const double difference = left - right;
    if (std::isfinite(difference)) return std::fabs(quadratureProduct(1.0, width, difference));
    return std::fabs(quadratureProduct(2.0, width, 0.5 * left - 0.5 * right));
}

// Un prodotto pesato subnormale perde precisione prima che l'ampiezza
// possa riportarlo a una grandezza normale. Controllare tutti i termini,
// anche quelli piccoli accanto a campioni ordinari, senza cambiare le somme.
inline bool quadratureWeightedUnderflow(const std::array<double, 15> &samples) {
    const auto small = [](double value, double weight) {
        return value != 0.0 && std::fabs(value) < std::numeric_limits<double>::min() / weight;
    };
    if (small(samples[0], kKronrodWeights[7]) || small(samples[0], kGaussWeights[3])) return true;
    for (int j = 0; j < 7; ++j) {
        const double left = samples[1 + 2 * j], right = samples[2 + 2 * j], sum = left + right;
        if (small(sum, kKronrodWeights[j])
            || small(std::fabs(left) + std::fabs(right), kKronrodWeights[j])
            || (j % 2 == 1 && small(sum, kGaussWeights[j / 2]))) return true;
    }
    return false;
}

// Il ripiego usa soltanto i 15 campioni memorizzati: nessuna callback
// ripetuta. I termini subnormali non possono nascondere cancellazioni
// quando tutti i campioni hanno lo stesso segno.
struct QuadratureSums { double kronrod, gauss, absolute; };
inline QuadratureSums quadratureScaledSums(const std::array<double, 15> &samples, double &scale) {
    scale = 0.0;
    bool positive = false, negative = false;
    for (double value : samples) {
        scale = std::max(scale, std::fabs(value));
        positive = positive || value > 0.0;
        negative = negative || value < 0.0;
    }
    if (scale == 0.0) return {0.0, 0.0, 0.0};
    // Una scala binaria conserva le differenze tra valori quasi opposti.
    // Dividere per il picco può alterarle prima dell'integrazione.
    scale = std::scalbn(1.0, std::ilogb(scale));
    // Con un solo segno, il campione massimo contribuisce almeno il
    // peso minimo di Kronrod. I termini subnormali della somma scalata
    // restano sotto il suo arrotondamento anche dopo il riscalamento.
    const bool canCancel = positive && negative;
    std::array<double, 15> scaled;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        scaled[i] = samples[i] / scale;
        if (canCancel && samples[i] != 0.0 && scaled[i] == 0.0)
            throw std::domain_error("quadratura: campione perso nel riscalamento");
    }
    if (canCancel && quadratureWeightedUnderflow(scaled))
        throw std::domain_error("quadratura: prodotti pesati persi nel riscalamento");
    QuadratureSums result{scaled[0] * kKronrodWeights[7], scaled[0] * kGaussWeights[3],
                          std::fabs(scaled[0]) * kKronrodWeights[7]};
    for (int j = 0; j < 7; ++j) {
        const double left = scaled[1 + 2 * j], right = scaled[2 + 2 * j], sum = left + right;
        result.kronrod += kKronrodWeights[j] * sum;
        result.absolute += kKronrodWeights[j] * (std::fabs(left) + std::fabs(right));
        if (j % 2 == 1) result.gauss += kGaussWeights[j / 2] * sum;
    }
    return result;
}

// Regola 7-15 su [a, b]: restituisce l'integrale, `error` = |K15 - G7| e
// `absolute` = integrale di |f| (serve a stimare l'errore di arrotondamento).
template <class F>
double gaussKronrod(const F &f, double a, double b, double &error, double &absolute) {
    cancellationPoint();
    const double center = quadratureMiddle(a, b);
    if (a == b) {
        error = absolute = 0.;
        return 0.;
    }
    std::array<double, 15> samples;
    const auto checked = [&f](double t) {
        if (!std::isfinite(t)) throw std::domain_error("quadratura: parametro non finito");
        const double value = f(t);
        if (!std::isfinite(value)) throw std::domain_error("quadratura: campione non finito");
        return value;
    };
    if (quadratureAdjacent(a, b, center)) {
        const double left = checked(a), right = checked(b), width = b - a;
        error = quadratureEndpointVariation(left, right, width);
        absolute = quadratureEndpointIntegral(std::fabs(left), std::fabs(right), std::fabs(width));
        return quadratureEndpointIntegral(left, right, width);
    }
    const double half = quadratureHalf(a, b);
    // Una semiampiezza subnormale può avere già arrotondato la larghezza.
    // Per il prodotto della regola usa il tratto intero e dimezza in esponente.
    const bool roundedHalf = std::fpclassify(half) == FP_SUBNORMAL && 2.0 * half != b - a;
    const double width = roundedHalf ? b - a : half;
    const int exponentShift = roundedHalf ? -1 : 0;
    const double fc = samples[0] = checked(center);
    double kronrod = fc * kKronrodWeights[7];
    double gauss = fc * kGaussWeights[3];
    absolute = std::fabs(fc) * kKronrodWeights[7];
    for (int j = 0; j < 7; ++j) {
        const double dx = half * kKronrodNodes[j];
        const double leftParameter = quadratureNode(a, b, -kKronrodNodes[j], center - dx, roundedHalf);
        const double rightParameter = quadratureNode(a, b, kKronrodNodes[j], center + dx, roundedHalf);
        const double left = samples[1 + 2 * j] = checked(leftParameter), right = samples[2 + 2 * j] = checked(rightParameter);
        const double sum = left + right;
        kronrod += kKronrodWeights[j] * sum;
        absolute += kKronrodWeights[j] * (std::fabs(left) + std::fabs(right));
        if (j % 2 == 1) gauss += kGaussWeights[j / 2] * sum;
    }
    const bool recover = roundedHalf || !std::isfinite(kronrod) || !std::isfinite(gauss) || !std::isfinite(absolute)
        || quadratureWeightedUnderflow(samples);
    error = std::fabs((kronrod - gauss) * half);
    absolute *= std::fabs(half);
    double value = kronrod * half;
    if (recover || !std::isfinite(value) || !std::isfinite(error) || !std::isfinite(absolute)) {
        double scale;
        const auto sums = quadratureScaledSums(samples, scale);
        value = quadratureProduct(scale, width, sums.kronrod, exponentShift);
        error = std::fabs(quadratureProduct(scale, width, sums.kronrod - sums.gauss, exponentShift));
        absolute = quadratureProduct(scale, std::fabs(width), sums.absolute, exponentShift);
    }
    return value;
}

// Un figlio già entro metà budget cede il residuo all'altro. Se
// entrambi richiedono raffinamento, ripartisci in base agli errori stimati.
// La somma delle quote resta la tolleranza del pannello padre.
struct PanelTolerance {
    double left, right;
};

inline PanelTolerance splitQuadratureTolerance(double tolerance, double leftError, double rightError) {
    const double half = 0.5 * tolerance;
    if (leftError <= half) return {leftError, tolerance - leftError};
    if (rightError <= half) return {tolerance - rightError, rightError};
    if (half > 0.0) {
        const bool leftLarger = leftError >= rightError;
        const double ratio = leftLarger ? rightError / leftError : leftError / rightError;
        const double smaller = tolerance * (ratio / (1.0 + ratio));
        return leftLarger ? PanelTolerance{tolerance - smaller, smaller}
                          : PanelTolerance{smaller, tolerance - smaller};
    }
    return {half, tolerance - half};
}

struct ScalarPanel {
    double value, error, absolute;
};

template <class F>
ScalarPanel scalarPanel(const F &f, double a, double b) {
    ScalarPanel p;
    p.value = gaussKronrod(f, a, b, p.error, p.absolute);
    return p;
}

// È ammesso anche l'errore di arrotondamento dei double (50 eps volte
// l'integrale di |f|, come in QUADPACK).
template <class F>
double adaptiveScalarPanel(const F &f, double a, double b, const ScalarPanel &p, double tolerance, int depth) {
    cancellationPoint();
    if (p.error <= tolerance || p.error <= 50.0 * 2.220446049250313e-16 * p.absolute) return p.value;
    if (depth >= 30) throw std::domain_error("quadratura: profondita massima prima della convergenza");
    const double middle = quadratureMiddle(a, b);
    if (middle == a || middle == b) throw std::domain_error("quadratura: suddivisione non rappresentabile");
    const auto left = scalarPanel(f, a, middle), right = scalarPanel(f, middle, b);
    const auto budget = splitQuadratureTolerance(tolerance, left.error, right.error);
    const double result = adaptiveScalarPanel(f, a, middle, left, budget.left, depth + 1)
                        + adaptiveScalarPanel(f, middle, b, right, budget.right, depth + 1);
    if (!std::isfinite(result)) throw std::domain_error("quadratura: somma non rappresentabile");
    return result;
}

template <class F>
double adaptiveIntegral(const F &f, double a, double b, double tolerance, int depth) {
    if (!std::isfinite(tolerance))
        throw std::domain_error("quadratura: tolleranza assoluta non finita");
    return adaptiveScalarPanel(f, a, b, scalarPanel(f, a, b), tolerance, depth);
}

// Integrale di f su [a, b] con errore assoluto stimato <= tolerance.
template <class F>
double integrate(const F &f, double a, double b, double tolerance) {
    return adaptiveIntegral(f, a, b, tolerance, 0);
}

// --- Versione vettoriale: N integrali calcolati sugli stessi nodi ---

template <std::size_t N>
using Values = std::array<double, N>;

// Valori dell'integrando e loro "grandezza": una stima di quanto sono grandi
// i termini da cui nascono, che fissa l'errore di arrotondamento (per esempio
// |x| |n| per x.n, che puo' essere nullo per cancellazione).
template <std::size_t N>
struct Evaluation {
    Values<N> value{};
    Values<N> magnitude{};
};

template <std::size_t N, class F>
void gaussKronrod(const F &f, double a, double b, Evaluation<N> &integral, Values<N> &error, Values<N> &absolute) {
    cancellationPoint();
    const double center = quadratureMiddle(a, b);
    if (a == b) {
        integral = {};
        error = absolute = {};
        return;
    }
    Values<N> kronrod, gauss;
    std::array<Evaluation<N>, 15> samples;
    // Se tutti i campioni non nulli sono >= 2^-950 sono multipli
    // di 2^-1002 anche in caso di cancellazione. Ogni peso supera
    // 2^-7. La regola scalata serve ancora per campioni più piccoli.
    bool tiny = false;
    const auto checked = [&f, &tiny](double t) {
        if (!std::isfinite(t)) throw std::domain_error("quadratura: parametro non finito");
        const auto value = f(t);
        for (std::size_t k = 0; k < N; ++k) {
            tiny |= (std::fabs(value.value[k]) < 0x1p-950 && value.value[k] != 0.0)
                 || (value.magnitude[k] < 0x1p-950 && value.magnitude[k] != 0.0);
            if (!std::isfinite(value.value[k]) || !std::isfinite(value.magnitude[k]) || value.magnitude[k] < 0.0)
                throw std::domain_error("quadratura: campione vettoriale non valido");
        }
        return value;
    };
    if (quadratureAdjacent(a, b, center)) {
        const auto left = checked(a), right = checked(b);
        const double width = b - a;
        for (std::size_t k = 0; k < N; ++k) {
            const double l = left.value[k], r = right.value[k];
            integral.value[k] = quadratureEndpointIntegral(l, r, width);
            integral.magnitude[k] = quadratureEndpointIntegral(left.magnitude[k], right.magnitude[k], std::fabs(width));
            error[k] = quadratureEndpointVariation(l, r, width);
            absolute[k] = quadratureEndpointIntegral(std::fabs(l), std::fabs(r), std::fabs(width));
        }
        return;
    }
    const double half = quadratureHalf(a, b);
    // Una semiampiezza subnormale può avere già arrotondato la larghezza.
    // Per il prodotto della regola usa il tratto intero e dimezza in esponente.
    const bool roundedHalf = std::fpclassify(half) == FP_SUBNORMAL && 2.0 * half != b - a;
    const double width = roundedHalf ? b - a : half;
    const int exponentShift = roundedHalf ? -1 : 0;
    const Evaluation<N> &fc = samples[0] = checked(center);
    for (std::size_t k = 0; k < N; ++k) {
        kronrod[k] = fc.value[k] * kKronrodWeights[7];
        gauss[k] = fc.value[k] * kGaussWeights[3];
        absolute[k] = std::fabs(fc.value[k]) * kKronrodWeights[7];
        integral.magnitude[k] = fc.magnitude[k] * kKronrodWeights[7];
    }
    for (int j = 0; j < 7; ++j) {
        const double dx = half * kKronrodNodes[j];
        const double leftParameter = quadratureNode(a, b, -kKronrodNodes[j], center - dx, roundedHalf);
        const double rightParameter = quadratureNode(a, b, kKronrodNodes[j], center + dx, roundedHalf);
        const Evaluation<N> &left = samples[1 + 2 * j] = checked(leftParameter),
                            &right = samples[2 + 2 * j] = checked(rightParameter);
        for (std::size_t k = 0; k < N; ++k) {
            const double sum = left.value[k] + right.value[k];
            kronrod[k] += kKronrodWeights[j] * sum;
            absolute[k] += kKronrodWeights[j] * (std::fabs(left.value[k]) + std::fabs(right.value[k]));
            integral.magnitude[k] += kKronrodWeights[j] * (left.magnitude[k] + right.magnitude[k]);
            if (j % 2 == 1) gauss[k] += kGaussWeights[j / 2] * sum;
        }
    }
    for (std::size_t k = 0; k < N; ++k) {
        bool recover = roundedHalf || !std::isfinite(kronrod[k]) || !std::isfinite(gauss[k]) || !std::isfinite(absolute[k]);
        bool recoverMagnitude = roundedHalf || !std::isfinite(integral.magnitude[k]);
        const auto component = [&](bool magnitude) {
            std::array<double, 15> values;
            for (std::size_t i = 0; i < samples.size(); ++i)
                values[i] = magnitude ? samples[i].magnitude[k] : samples[i].value[k];
            return values;
        };
        if (tiny) {
            recover |= quadratureWeightedUnderflow(component(false));
            recoverMagnitude |= quadratureWeightedUnderflow(component(true));
        }
        integral.value[k] = kronrod[k] * half;
        integral.magnitude[k] *= std::fabs(half);
        error[k] = std::fabs((kronrod[k] - gauss[k]) * half);
        absolute[k] *= std::fabs(half);
        if (recover || !std::isfinite(integral.value[k]) || !std::isfinite(error[k]) || !std::isfinite(absolute[k])) {
            double scale;
            const auto sums = quadratureScaledSums(component(false), scale);
            integral.value[k] = quadratureProduct(scale, width, sums.kronrod, exponentShift);
            error[k] = std::fabs(quadratureProduct(scale, width, sums.kronrod - sums.gauss, exponentShift));
            absolute[k] = quadratureProduct(scale, std::fabs(width), sums.absolute, exponentShift);
        }
        if (recoverMagnitude || !std::isfinite(integral.magnitude[k])) {
            double scale;
            const auto sums = quadratureScaledSums(component(true), scale);
            integral.magnitude[k] = quadratureProduct(scale, std::fabs(width), sums.kronrod, exponentShift);
        }
    }
}

struct QuadratureResolutionError : std::domain_error {
    using std::domain_error::domain_error;
};
inline constexpr int kVectorQuadratureMaxDepth = 30;

// Regola 7-15 su un intervallo, con il suo errore.
template <std::size_t N>
struct Panel {
    double a = 0.0, b = 0.0;
    Evaluation<N> integral;
    Values<N> error{};
};

template <std::size_t N, class F>
Panel<N> panel(const F &f, double a, double b) {
    Panel<N> p;
    p.a = a;
    p.b = b;
    Values<N> absolute;
    gaussKronrod<N>(f, a, b, p.integral, p.error, absolute);
    return p;
}

// Accettato se per ogni componente l'errore stimato e' sotto la tolleranza
// o sotto l'arrotondamento (`roundoff` volte l'integrale della grandezza).
// Solo le prime `controlled` componenti guidano il raffinamento; tutte
// restano valutate e devono essere finite. Per default sono controllate tutte.
// Se la bisezione non riduce l'errore (i due figli insieme ne hanno almeno 3/4,
// mentre su un integrando liscio cala di ordini di grandezza) e l'errore e'
// gia' vicino all'arrotondamento, l'intervallo e' dominato dal rumore
// dell'integrando: si prendono i figli. Il rumore puo' superare la stima
// della grandezza, per esempio sulle B-spline con nodi molto fitti (le
// derivate hanno l'arrotondamento dei poli diviso per il passo dei nodi), e
// senza questo controllo la bisezione percorrerebbe l'albero intero fino alla
// profondita' massima (2^30 intervalli).
template <std::size_t N, class F>
Evaluation<N> adaptivePanel(const F &f, const Panel<N> &p, const Values<N> &tolerance, double roundoff, int depth,
                            std::size_t controlled = N) {
    cancellationPoint();
    if (controlled > N) throw std::domain_error("quadratura: numero di componenti controllate non valido");
    if (!std::isfinite(p.a) || !std::isfinite(p.b)) throw std::domain_error("quadratura: estremi non finiti");
    for (std::size_t k = 0; k < N; ++k)
        if (!std::isfinite(p.integral.value[k]) || !std::isfinite(p.integral.magnitude[k])
            || p.integral.magnitude[k] < 0.0 || !std::isfinite(p.error[k]) || p.error[k] < 0.0)
            throw std::domain_error("quadratura: pannello non finito o non valido");
    bool accepted = true, nearRoundoff = true;
    for (std::size_t k = 0; k < controlled; ++k) {
        const double floor = roundoff * p.integral.magnitude[k];
        if (p.error[k] <= tolerance[k] || p.error[k] <= floor) continue;
        accepted = false;
        nearRoundoff = nearRoundoff && p.error[k] <= 1e4 * floor;
    }
    if (accepted) return p.integral;
    if (depth >= kVectorQuadratureMaxDepth) throw QuadratureResolutionError("quadratura: profondita massima prima della convergenza");
    const double middle = quadratureMiddle(p.a, p.b);
    if (middle == p.a || middle == p.b) throw QuadratureResolutionError("quadratura: suddivisione non rappresentabile");
    const Panel<N> left = panel<N>(f, p.a, middle), right = panel<N>(f, middle, p.b);
    bool noise = nearRoundoff;
    for (std::size_t k = 0; k < controlled && noise; ++k) {
        const double combinedError = left.error[k] + right.error[k];
        const double magnitude = left.integral.magnitude[k] + right.integral.magnitude[k];
        if (!std::isfinite(combinedError) || !std::isfinite(magnitude)) {
            noise = false;
            break;
        }
        const double floor = roundoff * magnitude;
        if (combinedError <= tolerance[k] || combinedError <= floor) continue;
        // Check every controlled component again: the children can reveal
        // a feature missed by the parent, even in a previously quiet component.
        const bool parentNeededRefinement = p.error[k] > tolerance[k]
            && p.error[k] > roundoff * p.integral.magnitude[k];
        noise = parentNeededRefinement && combinedError <= 1e4 * floor && combinedError >= 0.75 * p.error[k];
    }
    Evaluation<N> result;
    if (noise) {
        result = left.integral;
        for (std::size_t k = 0; k < N; ++k) {
            result.value[k] += right.integral.value[k];
            result.magnitude[k] += right.integral.magnitude[k];
            if (!std::isfinite(result.value[k]) || !std::isfinite(result.magnitude[k]))
                throw std::domain_error("quadratura: somma vettoriale non rappresentabile");
        }
        return result;
    }
    Values<N> leftTolerance{}, rightTolerance{};
    for (std::size_t k = 0; k < controlled; ++k) {
        const auto budget = splitQuadratureTolerance(tolerance[k], left.error[k], right.error[k]);
        leftTolerance[k] = budget.left;
        rightTolerance[k] = budget.right;
    }
    result = adaptivePanel<N>(f, left, leftTolerance, roundoff, depth + 1, controlled);
    const Evaluation<N> second = adaptivePanel<N>(f, right, rightTolerance, roundoff, depth + 1, controlled);
    for (std::size_t k = 0; k < N; ++k) {
        result.value[k] += second.value[k];
        result.magnitude[k] += second.magnitude[k];
        if (!std::isfinite(result.value[k]) || !std::isfinite(result.magnitude[k]))
            throw std::domain_error("quadratura: somma vettoriale non rappresentabile");
    }
    return result;
}

inline void validateVectorRoundoff(double roundoff) {
    if (!std::isfinite(roundoff) || roundoff < 0.)
        throw std::domain_error("quadratura: coefficiente di arrotondamento non valido");
}

template <std::size_t N, class F>
Evaluation<N> adaptiveIntegral(const F &f, double a, double b, const Values<N> &tolerance, double roundoff, int depth) {
    validateVectorRoundoff(roundoff);
    for (double value : tolerance)
        if (!std::isfinite(value) || value < 0.)
            throw std::domain_error("quadratura: tolleranza assoluta non valida");
    return adaptivePanel<N>(f, panel<N>(f, a, b), tolerance, roundoff, depth);
}

// N integrali su [a, b]: errore relativo `relativeTolerance` rispetto
// all'integrale di |f_k| (stimato con una prima regola 7-15), che e' la
// misura giusta anche quando i contributi si cancellano, oppure errore sotto
// `roundoff` volte l'integrale della grandezza. Restituisce anche
// l'integrale delle grandezze. `controlled` limita soltanto le componenti
// che guidano l'adattamento, non i controlli di finitezza.
template <std::size_t N, class F>
Evaluation<N> integrateVector(const F &f, double a, double b, double relativeTolerance, double roundoff,
                              std::size_t controlled = N) {
    if (controlled > N) throw std::domain_error("quadratura: numero di componenti controllate non valido");
    if (!std::isfinite(relativeTolerance) || relativeTolerance < 0.)
        throw std::domain_error("quadratura: tolleranza relativa non valida");
    validateVectorRoundoff(roundoff);
    Panel<N> first;
    first.a = a;
    first.b = b;
    Values<N> absolute, tolerance{};
    gaussKronrod<N>(f, a, b, first.integral, first.error, absolute);
    for (std::size_t k = 0; k < controlled; ++k) {
        tolerance[k] = relativeTolerance * absolute[k];
        if (!std::isfinite(tolerance[k])) throw std::domain_error("quadratura: tolleranza non rappresentabile");
    }
    return adaptivePanel<N>(f, first, tolerance, roundoff, 0, controlled);
}

// Budget relativo dell'intero tratto suddiviso, distribuito in quote uguali.
// Serve quando un pannello non e' ulteriormente divisibile: si accetta solo
// se la sua stima d'errore rispetta la quota o il limite di arrotondamento.
template <std::size_t N, class F, class PrepareSpan>
Evaluation<N> integrateVectorPartition(const F &f, const std::vector<double> &breaks,
                                       double relativeTolerance, double roundoff, std::size_t controlled,
                                       const PrepareSpan &prepareSpan) {
    if (controlled > N) throw std::domain_error("quadratura: numero di componenti controllate non valido");
    if (!std::isfinite(relativeTolerance) || relativeTolerance < 0.)
        throw std::domain_error("quadratura: tolleranza relativa non valida");
    validateVectorRoundoff(roundoff);
    cancellationPoint();
    std::size_t spans = 0;
    for (std::size_t i = 0; i < breaks.size(); ++i) {
        cancellationPoint();
        if (!std::isfinite(breaks[i])) throw std::domain_error("quadratura: estremo della partizione non finito");
        if (i && breaks[i - 1] != breaks[i]) ++spans;
    }
    if (!spans) return {};
    const double fraction = relativeTolerance / double(spans);
    std::vector<Panel<N>> panels;
    panels.reserve(spans);
    Values<N> tolerance{};
    for (std::size_t i = 1; i < breaks.size(); ++i) {
        cancellationPoint();
        if (breaks[i - 1] == breaks[i]) continue;
        Panel<N> initial;
        initial.a = breaks[i - 1];
        initial.b = breaks[i];
        prepareSpan(initial.a, initial.b);
        Values<N> absolute;
        gaussKronrod<N>(f, initial.a, initial.b, initial.integral, initial.error, absolute);
        panels.push_back(initial);
        for (std::size_t k = 0; k < controlled; ++k) {
            tolerance[k] += fraction * absolute[k];
            if (!std::isfinite(tolerance[k])) throw std::domain_error("quadratura: tolleranza non rappresentabile");
        }
    }
    Evaluation<N> total;
    for (const auto &initial : panels) {
        cancellationPoint();
        prepareSpan(initial.a, initial.b);
        const auto piece = adaptivePanel<N>(f, initial, tolerance, roundoff, 0, controlled);
        for (std::size_t k = 0; k < N; ++k) {
            total.value[k] += piece.value[k];
            total.magnitude[k] += piece.magnitude[k];
            if (!std::isfinite(total.value[k]) || !std::isfinite(total.magnitude[k]))
                throw std::domain_error("quadratura: somma vettoriale non rappresentabile");
        }
    }
    return total;
}

template <std::size_t N, class F>
Evaluation<N> integrateVectorPartition(const F &f, const std::vector<double> &breaks,
                                       double relativeTolerance, double roundoff) {
    return integrateVectorPartition<N>(f, breaks, relativeTolerance, roundoff, N, [](double, double) {});
}


}

#endif

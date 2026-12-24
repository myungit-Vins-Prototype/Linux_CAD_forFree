#ifndef FORGECAD_FK_BSPLINE_H
#define FORGECAD_FK_BSPLINE_H

#include <algorithm>
#include <memory>

#include "fk_curve.h"
#include "fk_published_cache.h"

// Curve B-spline e NURBS non periodiche. Riferimento per gli algoritmi:
// Piegl & Tiller, "The NURBS Book" (2a ed.), citati come A2.1, A2.3, ...
namespace ForgeCad::Kernel {

// Gerarchia implicita di box: il livello 0 ha un box per tratto, ogni livello
// seguente uno per gruppo di otto. Coordinate affiancate per confrontare gli
// otto figli insieme. I box contengono i poli, quindi (pesi positivi) i tratti.
template <int N>
class BSplineCurve;
template <int N>
struct SegmentBoxTree {
    static constexpr std::size_t kWidth = 8;
    struct Block {
        double lo[N][kWidth], hi[N][kWidth];
    };
    std::vector<std::vector<Block>> levels;  // l'ultimo ha un solo blocco
    std::shared_ptr<const std::vector<BSplineCurve<N>>> segments;
    std::size_t count = 0;                   // tratti
    double minWeight = 1.0, maxWeight = 1.0;

    // Visita in ordine di indice i tratti [first, last) non esclusi.
    // keep(blocco, esito) scrive per ciascuno degli otto box se va aperto:
    // deve accettare ogni box che ne contiene uno accettato.
    // visit(indice) restituisce false per fermare la visita.
    template <class Keep, class Visit>
    void forEach(std::size_t first, std::size_t last, const Keep &keep, const Visit &visit) const {
        last = std::min(last, count);
        if (first < last) descend(levels.size() - 1, 0, first, last, keep, visit);
    }

private:
    template <class Keep, class Visit>
    bool descend(std::size_t level, std::size_t block, std::size_t first, std::size_t last,
                 const Keep &keep, const Visit &visit) const {
        std::size_t span = 1;
        for (std::size_t k = 0; k < level; ++k) span *= kWidth;
        bool open[kWidth];
        keep(levels[level][block], open);
        for (std::size_t child = 0; child < kWidth; ++child) {
            const std::size_t index = block * kWidth + child, begin = index * span;
            if (begin >= last) break;
            if (!open[child] || begin + span <= first) continue;
            if (level == 0 ? !visit(index) : !descend(level - 1, index, first, last, keep, visit)) return false;
        }
        return true;
    }
};

// Vettore dei nodi "espanso": ogni nodo ripetuto quante volte vale la sua
// molteplicita' (formato del NURBS Book e di IGES/STEP). OCCT invece separa
// nodi distinti e molteplicita': vedi expandKnots().
template <int N>
class BSplineCurve final : public Curve<N> {
public:
    // knots.size() == poles.size() + degree + 1; weights vuoto = polinomiale.
    // Dominio [knots[degree], knots[poles.size()]]; molteplicita' interne <= degree.
    BSplineCurve(int degree, std::vector<double> knots, std::vector<Vec<N>> poles, std::vector<double> weights = {});

    // La copia puo' concorrere con le letture e la costruzione delle cache
    // della sorgente immutabile. Assegnazione, move e distruzione richiedono
    // accesso esclusivo all'oggetto modificato (anche alla sorgente del move).
    BSplineCurve(const BSplineCurve &other);
    BSplineCurve &operator=(const BSplineCurve &other);
    BSplineCurve(BSplineCurve &&other) noexcept = default;
    BSplineCurve &operator=(BSplineCurve &&other) noexcept = default;

    CurveType type() const override { return CurveType::BSpline; }
    Interval domain() const override;
    // Fuori dal dominio prolunga il polinomio del primo/ultimo tratto.
    void evaluate(double t, int order, Vec<N> *out) const override;
    void evaluateLeft(double t, int order, Vec<N> *out) const override;
    std::vector<double> breakpoints(const Interval &range) const override;

    int degree() const { return degree_; }
    int poleCount() const { return int(poles_.size()); }
    const std::vector<double> &knots() const { return knots_; }
    const std::vector<Vec<N>> &poles() const { return poles_; }
    const std::vector<double> &weights() const { return weights_; }
    bool isRational() const { return !weights_.empty(); }
    double weight(int index) const { return weights_.empty() ? 1.0 : weights_[index]; }
    // Nodi di estremita' con molteplicita' degree + 1 (la curva interpola i poli estremi).
    bool isClamped() const;

    // Indice i del tratto con knots[i] <= t < knots[i+1] (A2.1), limitato al dominio.
    int findSpan(double t) const;
    // Come findSpan ma con knots[i] < t <= knots[i+1]: il tratto a sinistra di un nodo.
    int findSpanLeft(double t) const;
    // Numero di nodi uguali (esattamente) a u.
    int multiplicity(double u) const;

    // Inserimento del nodo u (nel dominio, estremi compresi) `times` volte,
    // senza superare la molteplicita' degree (A5.1). La curva non cambia.
    BSplineCurve insertKnot(double u, int times = 1) const;
    // Stessa curva sullo stesso dominio con nodi di estremita' di
    // molteplicita' degree + 1 (si scartano i poli che agiscono solo fuori).
    BSplineCurve clamped() const;
    // Decomposizione nei tratti di Bezier, uno per intervallo tra nodi distinti.
    std::vector<BSplineCurve> bezierSegments() const;
    // La stessa, calcolata una volta per curva e conservata (le curve sono
    // immutabili; la cache si legge e si scrive in modo atomico).
    std::shared_ptr<const std::vector<BSplineCurve>> cachedBezierSegments() const;
    // Box dei poli dei tratti di Bezier, in ordine di parametro, raccolti in
    // una gerarchia a otto rami. Calcolata una volta come la decomposizione;
    // chi la usa scende solo nei box utili invece di guardare ogni tratto.
    // Il riferimento vale quanto la curva.
    const SegmentBoxTree<N> &segmentBoxes() const;
    // La stessa gerarchia, soltanto se qualcuno l'ha gia' richiesta.
    const SegmentBoxTree<N> *readySegmentBoxes() const { return boxCache_.get(); }

private:
    void validate() const;
    void evaluateSpan(int span, double t, int order, Vec<N> *out) const;

    int degree_;
    std::vector<double> knots_;
    std::vector<Vec<N>> poles_;
    std::vector<double> weights_;
    mutable std::shared_ptr<const std::vector<BSplineCurve>> bezierCache_;
    detail::PublishedCache<SegmentBoxTree<N>> boxCache_;
};

template <int N>
using BSplineCurvePtr = std::shared_ptr<const BSplineCurve<N>>;

// Da nodi distinti + molteplicita' (formato OCCT) al vettore espanso.
std::vector<double> expandKnots(const std::vector<double> &distinctKnots, const std::vector<int> &multiplicities);

// Arco di conica P(t) = center + cos t A + sin t B, t in [first, last], come
// NURBS razionale quadratica esatta (A7.1): un tratto ogni al piu' 90 gradi.
// La curva coincide esattamente con la conica ma il parametro NURBS non e'
// l'angolo; solo i nodi (estremi dei tratti) cadono sugli stessi angoli.
template <int N>
BSplineCurve<N> conicArcToBSpline(const Vec<N> &center, const Vec<N> &a, const Vec<N> &b, double first, double last);
template <int N>
BSplineCurve<N> toBSpline(const Circle<N> &circle, double first, double last);
template <int N>
BSplineCurve<N> toBSpline(const Ellipse<N> &ellipse, double first, double last);

extern template class BSplineCurve<2>;
extern template class BSplineCurve<3>;

}

#endif

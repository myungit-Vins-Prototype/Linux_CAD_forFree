#include "fk_mass.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>

#include "fk_bspline.h"
#include "fk_bspline_isoline.h"
#include "fk_intersect.h"
#include "fk_precision.h"
#include "fk_parallel.h"
#include "fk_quadrature.h"
#include "fk_surface_algo.h"
#include "fk_surface_curve_bounds.h"

namespace ForgeCad::Kernel {
namespace {

using detail::Values;

// Integrandi di una faccia: |N| (area), x.N / 3 (volume), x_i (x.N) / 4,
// x_i x_j (x.N) / 5 con ij = xx, yy, zz, xy, xz, yz. N = Su x Sv, x relativo
// al punto di riferimento (vicino al body, per non perdere cifre).
constexpr std::size_t kFaceValues = 11;
// Lungo i loop, oltre a -G du: du, v du e dv (avvolgimenti e quota media).
constexpr std::size_t kLoopValues = 14;
using FaceValues = Values<kFaceValues>;
using LoopValues = Values<kLoopValues>;
using FaceEvaluation = detail::Evaluation<kFaceValues>;
using LoopEvaluation = detail::Evaluation<kLoopValues>;

// Arrotondamento ammesso, relativo alle grandezze: sulla quadratura interna
// quello dei double; lungo i loop anche il rumore dell'inversione (u, v).
constexpr double kInnerRoundoff = 50.0 * 2.220446049250313e-16;
constexpr double kLoopRoundoff = 1000.0 * 2.220446049250313e-16;
// SP-curve approssimate usate come bordo del dominio (u, v) al posto
// dell'inversione: lo scarto e' sotto quello che conta nelle proprieta' di massa.
constexpr double kMassPCurveTolerance = 1e-8;

struct Sample {
    double t;
    Vec2 uv;
};

// Superficie con i parametri scambiati: S'(u, v) = S(v, u). Serve ai loop
// avvolti nella direzione v del toro, che diventano avvolti in u (il caso
// gestito dalle fasce). Scambiare i parametri inverte la normale Su x Sv.
class SwappedSurface final : public Surface {
public:
    explicit SwappedSurface(SurfacePtr base) : base_(std::move(base)) {}
    SurfaceType type() const override { return base_->type(); }
    Interval uDomain() const override { return base_->vDomain(); }
    Interval vDomain() const override { return base_->uDomain(); }
    bool isUPeriodic() const override { return base_->isVPeriodic(); }
    bool isVPeriodic() const override { return base_->isUPeriodic(); }
    double uPeriod() const override { return base_->vPeriod(); }
    double vPeriod() const override { return base_->uPeriod(); }
    void evaluate(double u, double v, int order, Vec3 *out) const override {
        std::vector<Vec3> swapped(std::size_t((order + 1) * (order + 1)));
        base_->evaluate(v, u, order, swapped.data());
        for (int k = 0; k <= order; ++k)
            for (int l = 0; l <= order; ++l) out[derivativeIndex(k, l, order)] = swapped[std::size_t(derivativeIndex(l, k, order))];
    }
    std::vector<double> uBreakpoints(const Interval &range) const override { return base_->vBreakpoints(range); }
    std::vector<double> vBreakpoints(const Interval &range) const override { return base_->uBreakpoints(range); }

private:
    SurfacePtr base_;
};

// SP-curve con le coordinate scambiate (per SwappedSurface).
class SwappedCurve final : public Curve<2> {
public:
    explicit SwappedCurve(CurvePtr<2> base) : base_(std::move(base)) {}
    CurveType type() const override { return base_->type(); }
    Interval domain() const override { return base_->domain(); }
    bool isPeriodic() const override { return base_->isPeriodic(); }
    double period() const override { return base_->period(); }
    void evaluate(double t, int order, Vec2 *out) const override {
        base_->evaluate(t, order, out);
        for (int k = 0; k <= order; ++k) out[k] = Vec2(out[k][1], out[k][0]);
    }
    void evaluateLeft(double t, int order, Vec2 *out) const override {
        base_->evaluateLeft(t, order, out);
        for (int k = 0; k <= order; ++k) out[k] = Vec2(out[k][1], out[k][0]);
    }
    std::vector<double> breakpoints(const Interval &range) const override { return base_->breakpoints(range); }

private:
    CurvePtr<2> base_;
};

// I loop della faccia avanzano di un periodo in v ma non in u (su una
// superficie periodica in entrambe le direzioni)?
bool wrapsOnlyInV(const Body &body, const Face &face) {
    const Surface &surface = *face.surface;
    if (!surface.isVPeriodic()) return false;
    bool inV = false;
    for (LoopId l : face.loops) {
        Vec2 travelled;
        for (FinId f : body.loopFins(l)) {
            const Fin &fin = body.fin(f);
            if (!fin.pcurve) return false;
            const Edge &edge = body.edge(fin.edge);
            const Vec2 a = fin.pcurve->point(fin.sense ? edge.range.lo : edge.range.hi);
            const Vec2 b = fin.pcurve->point(fin.sense ? edge.range.hi : edge.range.lo);
            travelled += b - a;
        }
        if (surface.isUPeriodic() && std::fabs(travelled[0]) > 0.5 * surface.uPeriod()) return false;
        inV = inV || std::fabs(travelled[1]) > 0.5 * surface.vPeriod();
    }
    return inV;
}

// Una fin con la sua immagine nello spazio (u, v), con i parametri periodici
// "srotolati" in modo continuo lungo il loop: l'SP-curve esatta della fin
// traslata di `shift` (periodi interi) o, se manca, campioni ottenuti
// invertendo la superficie.
struct FinTrack {
    CurvePtr<3> curve;
    Interval range;
    bool sense = true;
    CurvePtr<2> pcurve;
    Vec2 shift;
    double acceptance = 0.0;      // distanza ammessa tra edge e superficie
    std::vector<Sample> samples;  // t crescente
};

class FaceIntegrator {
public:
    FaceIntegrator(const Body &body, FaceId face, const Vec3 &reference, double scale, double tolerance, double trimBudget = 0.0);

    // Integrali nello spazio dei parametri, sul dominio della faccia con
    // l'orientamento di (u, v): \iint_D f du dv per gli 11 integrandi.
    FaceValues domainIntegrals();

private:
    FaceEvaluation integrand(double u, double v) const;
    FaceEvaluation integrand(const Vec3 *jet) const;
    FaceEvaluation inner(double u, double v) const;  // G(u, v)
    FaceValues band(double vEnd) const;          // \int_{periodo} G(u, vEnd) du
    LoopValues finIntegral(const FinTrack &track) const;

    Vec2 invert(const Vec3 &p, const Vec2 &guess, double acceptance) const;
    Vec2 invertAt(const FinTrack &track, double t, const Vec3 &p) const;
    void unwrap(Vec2 &uv, const Vec2 &guess) const;
    bool bigJump(const Vec2 &a, const Vec2 &b) const;
    void refine(const FinTrack &track, const Sample &a, const Sample &b, int depth, std::vector<Sample> &out) const;
    bool degenerateAt(double v) const;

    const Surface *surface_;
    SurfacePtr swapped_;  // superficie con i parametri scambiati, se serve
    const Surface *base_ = nullptr;  // la superficie vera (per proiezione e inversione)
    bool sense_;
    Vec3 reference_;
    double scale_, tolerance_;
    double v0_ = 0.0;
    std::vector<std::vector<FinTrack>> loops_;
    // Cammini lungo la linea di un polo tra due fin del loop (u da `from` a `to`).
    struct Walk {
        double v, from, to;
    };
    std::vector<std::vector<Walk>> walks_;
};

FaceIntegrator::FaceIntegrator(const Body &body, FaceId faceId, const Vec3 &reference, double scale, double tolerance,
                               double trimBudget)
    : reference_(reference), scale_(scale), tolerance_(tolerance) {
    const Face &face = body.face(faceId);
    if (!face.surface) throw std::invalid_argument("massProperties: faccia senza superficie");
    surface_ = face.surface.get();
    base_ = surface_;
    sense_ = face.sense;
    const bool swap = wrapsOnlyInV(body, face);
    if (swap) {
        // Nel piano (u', v') scambiato i loop girano al contrario: il verso
        // del dominio si inverte; la normale fisica resta quella di S (vedi integrand).
        swapped_ = std::make_shared<SwappedSurface>(face.surface);
        surface_ = swapped_.get();
        sense_ = !sense_;
    }

    bool first = true;
    Vec2 previous;  // ultimo campione: i loop successivi si srotolano vicino a questo
    // Poli: u non e' definito e il loop che vi passa cammina lungo la linea del
    // polo (nel verso che lascia il dominio a sinistra) fino alla fin successiva.
    const std::vector<SurfacePole> poles = swap ? std::vector<SurfacePole>() : surfacePoles(*base_);
    const double uPeriod = surface_->isUPeriodic() ? surface_->uPeriod() : 0.0;
    for (LoopId l : face.loops) {
        const std::vector<FinId> fins = body.loopFins(l);
        if (fins.empty()) continue;  // vertice isolato
        std::vector<FinTrack> tracks;
        std::vector<Walk> walks;
        const auto walkCollapsed=[&](const Vec2 &from,const Vec2 &to) {
            if(surface_->type()!=SurfaceType::BSpline || from.x()==to.x() || from.y()!=to.y())return;
            const auto iso=surface_->vIso(from.y());
            const auto *curve=dynamic_cast<const BSplineCurve<3> *>(iso.get());
            if(!curve || curve->poles().empty())return;
            const Vec3 point=curve->poles().front();
            for(const auto &pole:curve->poles())if(distance(pole,point)>linearResolution())return;
            // Un lato NURBS collassato non ha edge 3D, ma completa il
            // contorno UV nell'integrale di Green (come un polo periodico).
            walks.push_back({from.y(),from.x(),to.x()});
        };
        int previousPole = -1, loopStartPole = -1;
        bool previousTop = false;
        Vec2 loopStart;
        double previousNear = 0.0, loopStartNear = 0.0;  // u dei punti delle fin vicini agli estremi
        for (FinId f : fins) {
            const Fin &fin = body.fin(f);
            const Edge &edge = body.edge(fin.edge);
            if (!edge.curve) throw std::invalid_argument("massProperties: edge senza curva");
            FinTrack track;
            track.curve = edge.curve;
            track.range = edge.range;
            track.sense = fin.sense;
            track.acceptance = 10.0 * std::max(edge.tolerance, linearResolution()) + 1e-9 * scale_;

            const CurvePtr<2> pcurve = fin.pcurve && swap ? std::make_shared<SwappedCurve>(fin.pcurve) : fin.pcurve;
            const bool useMassPCurve = pcurve && fin.pcurveTolerance <= kMassPCurveTolerance;
            bool certifiedTrim = false;
            if (pcurve && !useMassPCurve && fin.pcurveTolerance <= trimBudget) {
                const auto proof = detail::surfaceCurveResidualBound(
                    edge.curve, face.surface, fin.pcurve, edge.range, trimBudget);
                certifiedTrim = proof.status == detail::SurfaceCurveBoundStatus::Certified;
            }
            if (useMassPCurve || certifiedTrim) {
                // SP-curve esatta, o approssimata molto da vicino (curve
                // d'intersezione tracciate): niente inversione, solo lo
                // srotolamento. Un edge che sta sulla superficie solo entro la
                // sua approssimazione darebbe all'inversione un rumore di quel
                // livello, e la quadratura non convergerebbe.
                const double tStart = fin.sense ? edge.range.lo : edge.range.hi;
                const double tEnd = fin.sense ? edge.range.hi : edge.range.lo;
                const Vec2 startUV = pcurve->point(tStart);
                const double startNear = pcurve->point(tStart + (tEnd - tStart) * 0.02)[0];
                const int startPole = poleIndex(poles, edge.curve->point(tStart), track.acceptance);
                track.pcurve = pcurve;
                if (first) {
                    v0_ = startUV[1];
                    first = false;
                } else {
                    Vec2 shifted = startUV;
                    unwrap(shifted, previous);
                    if (tracks.size() > 0 && startPole >= 0 && startPole == previousPole && uPeriod > 0.0) {
                        shifted[0] = poleWalk(previous[0], startUV[0], uPeriod, previousTop, sense_, previousNear, startNear);
                        walks.push_back({poles[startPole].v, previous[0], shifted[0]});
                    } else if(!tracks.empty()) walkCollapsed(previous,shifted);
                    track.shift = shifted - startUV;
                }
                if (tracks.empty()) {
                    loopStart = startUV + track.shift;
                    loopStartNear = startNear + track.shift[0];
                    loopStartPole = startPole;
                }
                previous = pcurve->point(tEnd) + track.shift;
                previousNear = pcurve->point(tEnd + (tStart - tEnd) * 0.02)[0] + track.shift[0];
                previousPole = poleIndex(poles, edge.curve->point(tEnd), track.acceptance);
                if (previousPole >= 0) previousTop = pcurve->point(tEnd + (tStart - tEnd) * 1e-3)[1] < poles[previousPole].v;
                tracks.push_back(std::move(track));
                continue;
            }

            // Campioni nel verso della fin: nodi della curva, 4 per tratto.
            std::vector<double> ts;
            const std::vector<double> breaks = edge.curve->breakpoints(edge.range);
            for (std::size_t i = 0; i + 1 < breaks.size(); ++i)
                for (int j = 0; j < 4; ++j) ts.push_back(breaks[i] + (breaks[i + 1] - breaks[i]) * j / 4.0);
            ts.push_back(breaks.back());
            if (!fin.sense) std::reverse(ts.begin(), ts.end());

            std::vector<Sample> samples;
            // Fine della fin precedente: `previous` segue i campioni di questa,
            // ma il cammino lungo il polo parte da li'.
            const Vec2 previousEnd = previous;
            for (double t : ts) {
                const Vec3 p = edge.curve->point(t);
                Sample sample{t, Vec2()};
                if (first) {
                    if (pcurve) {
                        // Una SP-curve approssimata conserva comunque il ramo
                        // della fin su una cucitura; rifinire da quel parametro.
                        sample.uv = invert(p, pcurve->point(t), track.acceptance);
                    } else {
                        const SurfaceProjection projection = projectPoint(*base_, p);
                        sample.uv = swapped_ ? Vec2(projection.v, projection.u) : Vec2(projection.u, projection.v);
                    }
                    v0_ = sample.uv[1];
                    first = false;
                } else {
                    Vec2 guess = pcurve ? pcurve->point(t) : previous;
                    unwrap(guess, previous);
                    sample.uv = invert(p, guess, track.acceptance);
                }
                if (!samples.empty()) refine(track, samples.back(), sample, 0, samples);
                samples.push_back(sample);
                previous = sample.uv;
            }
            // Estremi nei poli: u e' il limite lungo la fin; tra la fin
            // precedente e questa il loop cammina lungo il polo.
            const int startPole = poleIndex(poles, edge.curve->point(ts.front()), track.acceptance);
            const int endPole = poleIndex(poles, edge.curve->point(ts.back()), track.acceptance);
            if (samples.size() >= 3) {
                if (startPole >= 0) samples.front().uv = Vec2(2.0 * samples[1].uv[0] - samples[2].uv[0], poles[startPole].v);
                const std::size_t n = samples.size();
                if (endPole >= 0) samples.back().uv = Vec2(2.0 * samples[n - 2].uv[0] - samples[n - 3].uv[0], poles[endPole].v);
            }
            const double startNear = samples.size() >= 2 ? samples[1].uv[0] : samples.front().uv[0];
            if (!tracks.empty()) {
                double target = samples.front().uv[0];
                if (startPole >= 0 && startPole == previousPole && uPeriod > 0.0) {
                    target = poleWalk(previousEnd[0], target, uPeriod, previousTop, sense_, previousNear, startNear);
                    walks.push_back({poles[startPole].v, previousEnd[0], target});
                } else walkCollapsed(previousEnd,samples.front().uv);
                const double delta = target - samples.front().uv[0];
                if (delta != 0.0)
                    for (Sample &sample : samples) sample.uv[0] += delta;
            }
            if (tracks.empty()) {
                loopStart = samples.front().uv;
                loopStartNear = samples.size() >= 2 ? samples[1].uv[0] : loopStart[0];
                loopStartPole = startPole;
            }
            previous = samples.back().uv;
            previousNear = samples.size() >= 2 ? samples[samples.size() - 2].uv[0] : previous[0];
            previousPole = endPole;
            if (endPole >= 0 && samples.size() >= 2) previousTop = samples[samples.size() - 2].uv[1] < poles[endPole].v;
            if (!fin.sense) std::reverse(samples.begin(), samples.end());
            track.samples = std::move(samples);
            tracks.push_back(std::move(track));
        }
        // Chiusura del loop in un polo.
        if (loopStartPole >= 0 && loopStartPole == previousPole && uPeriod > 0.0)
            walks.push_back({poles[loopStartPole].v, previous[0], poleWalk(previous[0], loopStart[0], uPeriod, previousTop, sense_, previousNear, loopStartNear)});
        if(!(loopStartPole>=0 && loopStartPole==previousPole && uPeriod>0.0))walkCollapsed(previous,loopStart);
        loops_.push_back(std::move(tracks));
        walks_.push_back(std::move(walks));
    }
    if (first) {
        const Interval v = surface_->vDomain();
        v0_ = v.isFinite() ? v.lo : 0.0;
    }
}

FaceEvaluation FaceIntegrator::integrand(double u, double v) const {
    Vec3 d[4];
    surface_->evaluate(u, v, 1, d);
    return integrand(d);
}

FaceEvaluation FaceIntegrator::integrand(const Vec3 *d) const {
    const Vec3 &su = d[Surface::derivativeIndex(1, 0, 1)], &sv = d[Surface::derivativeIndex(0, 1, 1)];
    // Con i parametri scambiati Su' x Sv' = -N: si usa la normale di S.
    const Vec3 n = swapped_ ? cross(sv, su) : cross(su, sv);
    const Vec3 x = d[0] - reference_;
    const double w = dot(x, n);
    // Grandezza di N: anche l'arrotondamento delle derivate (dell'ordine delle
    // coordinate): vicino a un polo Su nasce da una cancellazione (il raggio del
    // cono vicino al vertice) e N ha un rumore ben piu' grande di |N|.
    const double area = norm(n), r = norm(x);
    const double size = area + (norm(d[0]) + scale_) * std::max(norm(su), norm(sv));
    const double m1 = r * size, m2 = r * m1, m3 = r * m2;
    return {{area, w / 3.0,
             x[0] * w / 4.0, x[1] * w / 4.0, x[2] * w / 4.0,
             x[0] * x[0] * w / 5.0, x[1] * x[1] * w / 5.0, x[2] * x[2] * w / 5.0,
             x[0] * x[1] * w / 5.0, x[0] * x[2] * w / 5.0, x[1] * x[2] * w / 5.0},
            {size, m1, m2, m2, m2, m3, m3, m3, m3, m3, m3}};
}

static bool hasIndivisibleSpan(const std::vector<double> &breaks) {
    return std::adjacent_find(breaks.begin(), breaks.end(), [](double lo, double hi) {
        return detail::quadratureAdjacent(lo, hi, detail::quadratureMiddle(lo, hi));
    }) != breaks.end();
}

FaceEvaluation FaceIntegrator::inner(double u, double v) const {
    FaceEvaluation total;
    if (v == v0_) return total;
    const Interval range{std::min(v0_, v), std::max(v0_, v)};
    const std::vector<double> breaks = surface_->vBreakpoints(range);
    // La quadratura tiene u fisso lungo molte campate V. Riutilizzare la
    // contrazione U evita migliaia di rivalutazioni del prodotto tensoriale.
    // Su poche campate il percorso diretto evita il costo di preparazione.
    std::optional<detail::BSplineUIsoline> isoline;
    if (breaks.size() > 4)
        if (const auto *spline = dynamic_cast<const BSplineSurface *>(surface_)) isoline.emplace(*spline, u, range);
    const auto at = [&](double v) {
        if (!isoline) return integrand(u, v);
        Vec3 jet[4];
        isoline->evaluate(v, jet);
        return integrand(jet);
    };
    if (hasIndivisibleSpan(breaks)) {
        total = detail::integrateVectorPartition<kFaceValues>(at, breaks, tolerance_, kInnerRoundoff);
    } else {
        for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
            const FaceEvaluation piece = detail::integrateVector<kFaceValues>(
                at, breaks[i], breaks[i + 1], tolerance_, kInnerRoundoff);
            for (std::size_t k = 0; k < kFaceValues; ++k) {
                total.value[k] += piece.value[k];
                total.magnitude[k] += piece.magnitude[k];
            }
        }
    }
    if (v < v0_)
        for (double &value : total.value) value = -value;
    return total;
}

FaceValues FaceIntegrator::band(double vEnd) const {
    const double u0 = surface_->uDomain().lo;
    const std::vector<double> breaks = surface_->uBreakpoints({u0, u0 + surface_->uPeriod()});
    FaceValues total{};
    for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
        const FaceEvaluation piece = detail::integrateVector<kFaceValues>(
            [&](double u) { return inner(u, vEnd); }, breaks[i], breaks[i + 1], tolerance_, kInnerRoundoff);
        for (std::size_t k = 0; k < kFaceValues; ++k) total[k] += piece.value[k];
    }
    return total;
}

void FaceIntegrator::unwrap(Vec2 &uv, const Vec2 &guess) const {
    if (surface_->isUPeriodic()) {
        const double period = surface_->uPeriod();
        uv[0] += period * std::round((guess[0] - uv[0]) / period);
    }
    if (surface_->isVPeriodic()) {
        const double period = surface_->vPeriod();
        uv[1] += period * std::round((guess[1] - uv[1]) / period);
    }
}

Vec2 FaceIntegrator::invert(const Vec3 &p, const Vec2 &guess, double acceptance) const {
    // Proiezione e inversione sulla superficie vera (i parametri scambiati si rigirano).
    Vec2 uv = swapped_ ? Vec2(guess[1], guess[0]) : guess;
    if (!invertPoint(*base_, p, uv, std::max(acceptance, 1e-4 * scale_), scale_))
        throw std::domain_error("massProperties: un edge non sta sulla superficie della sua faccia");
    if (swapped_) uv = Vec2(uv[1], uv[0]);
    unwrap(uv, guess);
    return uv;
}

Vec2 FaceIntegrator::invertAt(const FinTrack &track, double t, const Vec3 &p) const {
    const std::vector<Sample> &s = track.samples;
    auto after = std::upper_bound(s.begin(), s.end(), t, [](double value, const Sample &sample) { return value < sample.t; });
    std::size_t j = std::size_t(after - s.begin());
    j = std::clamp<std::size_t>(j, 1, s.size() - 1);
    const Sample &a = s[j - 1], &b = s[j];
    const double w = b.t > a.t ? (t - a.t) / (b.t - a.t) : 0.0;
    return invert(p, a.uv + (b.uv - a.uv) * w, track.acceptance);
}

bool FaceIntegrator::bigJump(const Vec2 &a, const Vec2 &b) const {
    return (surface_->isUPeriodic() && std::fabs(a[0] - b[0]) > 0.1 * surface_->uPeriod())
        || (surface_->isVPeriodic() && std::fabs(a[1] - b[1]) > 0.1 * surface_->vPeriod());
}

// Infittisce i campioni finche' i parametri periodici avanzano poco tra uno e
// l'altro: cosi' lo srotolamento non salta di un periodo.
void FaceIntegrator::refine(const FinTrack &track, const Sample &a, const Sample &b, int depth, std::vector<Sample> &out) const {
    if (depth >= 12 || !bigJump(a.uv, b.uv)) return;
    Sample middle{0.5 * (a.t + b.t), Vec2()};
    middle.uv = invert(track.curve->point(middle.t), a.uv + (b.uv - a.uv) * 0.5, track.acceptance);
    refine(track, a, middle, depth + 1, out);
    out.push_back(middle);
    refine(track, middle, b, depth + 1, out);
}

LoopValues FaceIntegrator::finIntegral(const FinTrack &track) const {
    // Fin a u costante (SP-curve rettilinea verticale): du = 0, il termine -G du e'
    // nullo; resta solo l'avanzamento in v per contare gli avvolgimenti. Senza
    // questa scorciatoia G si calcolerebbe in ogni nodo della quadratura lungo
    // l'edge, per niente (costo quadratico sulle superfici con molti nodi in v).
    if (track.pcurve) {
        // Il tipo si controlla sulla classe vera: le SP-curve con i parametri
        // scambiati (SwappedCurve) riportano il tipo della curva di base.
        bool vertical = false;
        if (const auto *line = dynamic_cast<const Line<2> *>(track.pcurve.get())) {
            vertical = line->direction().x() == 0.0;
        } else if (const auto *spline = dynamic_cast<const BSplineCurve<2> *>(track.pcurve.get())) {
            // U e' identicamente costante quando lo sono tutti i poli,
            // anche per spline di grado superiore o razionali.
            vertical = true;
            for (const Vec2 &pole : spline->poles()) vertical = vertical && pole.x() == spline->poles().front().x();
        }
        if (vertical) {
            LoopValues total{};
            total[13] = track.pcurve->point(track.range.hi).y() - track.pcurve->point(track.range.lo).y();
            if (!track.sense)
                for (double &value : total) value = -value;
            return total;
        }
    }
    double spanWidth = 1.0;  // tratto liscio corrente (vedi sotto)
    auto f = [&](double t) {
        Vec3 c[2];
        track.curve->evaluate(t, 1, c);
        Vec2 uv;
        Vec2 p[2];
        if (track.pcurve) {
            track.pcurve->evaluate(t, 1, p);
            uv = p[0] + track.shift;
        } else {
            uv = invertAt(track, t, c[0]);
        }
        Vec3 d[4];
        surface_->evaluate(uv[0], uv[1], 1, d);
        const Vec3 &su = d[Surface::derivativeIndex(1, 0, 1)], &sv = d[Surface::derivativeIndex(0, 1, 1)];
        // C' = Su u' + Sv v' (minimi quadrati se l'edge e' solo vicino alla superficie).
        const double a = dot(su, su), b = dot(su, sv), cc = dot(sv, sv), det = a * cc - b * b;
        double du = 0.0, dv = 0.0, duMagnitude = 0.0;
        if (track.pcurve) {
            du = p[1][0];
            dv = p[1][1];
            // La derivata di una B-spline su un tratto corto ha l'arrotondamento
            // dei poli diviso per la lunghezza del tratto.
            duMagnitude = std::fabs(du) + norm(p[1]) + 0.03 * (norm(uv) + 1.0) / spanWidth;
        } else if (det > 1e-24 * a * cc && a > 0.0) {
            const double ru = dot(su, c[1]), rv = dot(sv, c[1]);
            du = (cc * ru - b * rv) / det;
            dv = (a * rv - b * ru) / det;
            // u' vale ~ |C'| / |Su| anche quando si annulla (edge lungo v).
            duMagnitude = std::fabs(du) + norm(c[1]) / std::sqrt(a);
            if (surface_->type() == SurfaceType::BSpline) {
                // L'inversione perturba u e v di alcuni ulp. Su una campata
                // stretta il Jacobiano varia anche per uno spostamento così
                // piccolo: stima l'effetto su u' con le derivate del carrier.
                Vec3 second[9];
                surface_->evaluate(uv[0], uv[1], 2, second);
                const Vec3 &suu = second[Surface::derivativeIndex(2, 0, 2)];
                const Vec3 &suv = second[Surface::derivativeIndex(1, 1, 2)];
                const Vec3 &svv = second[Surface::derivativeIndex(0, 2, 2)];
                const Vec3 inverseU = (cc * su - b * sv) / det;
                const Vec3 inverseV = (a * sv - b * su) / det;
                const double positionMagnitude = norm(c[0]) + scale_;
                const double uMagnitude = std::fabs(uv[0]) + positionMagnitude * norm(inverseU);
                const double vMagnitude = std::fabs(uv[1]) + positionMagnitude * norm(inverseV);
                duMagnitude += std::fabs(dot(inverseU, du * suu + dv * suv)) * uMagnitude
                             + std::fabs(dot(inverseU, du * suv + dv * svv)) * vMagnitude;
            }
        }
        const FaceEvaluation g = inner(uv[0], uv[1]);
        // v e' noto a meno dell'arrotondamento delle coordinate: G ha quindi
        // un'incertezza f(u, v) dv, con dv ~ (|P| + dimensione) eps / |Sv|.
        const FaceEvaluation local = integrand(uv[0], uv[1]);
        const double vExtent = (norm(c[0]) + scale_) / std::max(std::sqrt(cc), 1e-300);
        LoopEvaluation out;
        for (std::size_t k = 0; k < kFaceValues; ++k) {
            out.value[k] = -g.value[k] * du;
            out.magnitude[k] = (g.magnitude[k] + local.magnitude[k] * vExtent) * duMagnitude;
        }
        // Servono solo a contare gli avvolgimenti: non guidano la quadratura.
        // La grandezza resta zero; il chiamante limita le componenti controllate.
        out.value[11] = du;
        out.value[12] = uv[1] * du;
        out.value[13] = dv;
        return out;
    };
    LoopValues total{};
    auto breaks = track.curve->breakpoints(track.range);
    if (track.pcurve) {
        const auto knots = track.pcurve->breakpoints(track.range);
        breaks.insert(breaks.end(), knots.begin(), knots.end());
        const auto *spline = dynamic_cast<const BSplineCurve<2> *>(track.pcurve.get());
        const bool affineSpans = dynamic_cast<const Line<2> *>(track.pcurve.get())
            || (spline && spline->degree() == 1 && spline->weights().empty());
        if (affineSpans && dynamic_cast<const BSplineSurface *>(surface_)) {
            // La primitiva di Green dipende dai jet del supporto. Per le
            // campate affini si calcolano anche i passaggi sui nodi U e V.
            for (std::size_t i = 0; i + 1 < knots.size(); ++i) {
                cancellationPoint();
                const double t0 = knots[i], t1 = knots[i + 1];
                if (!(t1 > t0)) continue;
                const Vec2 from = track.pcurve->point(t0) + track.shift;
                Vec2 end[1];
                track.pcurve->evaluateLeft(t1, 0, end);
                const Vec2 to = end[0] + track.shift;
                for (int axis = 0; axis < 2; ++axis) {
                    const Interval range{std::min(from[axis], to[axis]), std::max(from[axis], to[axis])};
                    if (!(range.hi > range.lo)) continue;
                    const auto cuts = axis == 0 ? surface_->uBreakpoints(range) : surface_->vBreakpoints(range);
                    for (double coordinate : cuts) {
                        if (!(coordinate > range.lo && coordinate < range.hi)) continue;
                        const double fraction = (coordinate - from[axis]) / (to[axis] - from[axis]);
                        const double t = t0 + fraction * (t1 - t0);
                        if (t > t0 && t < t1) breaks.push_back(t);
                    }
                }
            }
        }
        std::sort(breaks.begin(), breaks.end());
        breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
    }
    if (hasIndivisibleSpan(breaks)) {
        // A cut parameter rounded next to a knot can leave a one-ULP
        // panel. Its error must fit the budget of the complete fin, not
        // a relative tolerance based on this panel's vanishing integral.
        total = detail::integrateVectorPartition<kLoopValues>(f, breaks, tolerance_, kLoopRoundoff, kFaceValues,
            [&](double lo, double hi) { spanWidth = hi - lo; }).value;
    } else {
        for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
            spanWidth = breaks[i + 1] - breaks[i];
            const LoopEvaluation piece = detail::integrateVector<kLoopValues>(
                f, breaks[i], breaks[i + 1], tolerance_, kLoopRoundoff, kFaceValues);
            for (std::size_t k = 0; k < kLoopValues; ++k) total[k] += piece.value[k];
        }
    }
    if (!track.sense)
        for (double &value : total) value = -value;
    return total;
}

bool FaceIntegrator::degenerateAt(double v) const {
    const double period = surface_->uPeriod(), u0 = surface_->uDomain().lo;
    const Vec3 a = surface_->point(u0, v), b = surface_->point(u0 + period / 3.0, v), c = surface_->point(u0 + 2.0 * period / 3.0, v);
    const double limit = 1e-9 * scale_;
    return distance(a, b) <= limit && distance(a, c) <= limit;
}

FaceValues FaceIntegrator::domainIntegrals() {
    const double s = sense_ ? 1.0 : -1.0;
    std::vector<LoopValues> loopValues;
    FaceValues result{};
    for (std::size_t l = 0; l < loops_.size(); ++l) {
        LoopValues sum{};
        for (const FinTrack &track : loops_[l]) {
            const LoopValues piece = finIntegral(track);
            for (std::size_t k = 0; k < kLoopValues; ++k) sum[k] += piece[k];
        }
        for (const Walk &walk : walks_[l]) {
            // -\int G(u, v_polo) du lungo la linea del polo.
            if (walk.to == walk.from) continue;
            const double lo = std::min(walk.from, walk.to), hi = std::max(walk.from, walk.to);
            const std::vector<double> breaks = surface_->uBreakpoints({lo, hi});
            for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
                const FaceEvaluation piece = detail::integrateVector<kFaceValues>(
                    [&](double u) { return inner(u, walk.v); }, breaks[i], breaks[i + 1], tolerance_, kInnerRoundoff);
                for (std::size_t k = 0; k < kFaceValues; ++k) sum[k] -= (walk.to > walk.from ? 1.0 : -1.0) * piece.value[k];
            }
            sum[11] += walk.to - walk.from;
            sum[12] += walk.v * (walk.to - walk.from);
        }
        for (std::size_t k = 0; k < kFaceValues; ++k) result[k] += s * sum[k];
        loopValues.push_back(sum);
    }
    if (!surface_->isUPeriodic()) {
        if (loops_.empty()) throw std::domain_error("massProperties: faccia senza bordo su una superficie aperta");
        return result;
    }

    // Superficie periodica in u: avvolgimenti dei loop e fasce mancanti.
    // Nell'orientamento del dominio (s = verso della faccia) un loop che
    // avanza in u ha il dominio sopra di se' (v maggiori), uno che arretra sotto.
    const double uPeriod = surface_->uPeriod();
    struct Wrapping {
        int direction;  // +1: dominio sopra, -1: dominio sotto
        double meanV;
    };
    std::vector<Wrapping> wrapping;
    bool enclosing = false;  // un loop non avvolto che racchiude il dominio
    for (const LoopValues &values : loopValues) {
        if (surface_->isVPeriodic() && std::lround(values[13] / surface_->vPeriod()) != 0)
            throw std::domain_error("massProperties: loop avvolto nella direzione v (non gestito)");
        const long turns = std::lround(values[11] / uPeriod);
        if (turns == 0) {
            enclosing = enclosing || s * -values[12] > 0.0;  // area con segno in (u, v)
        } else {
            if (std::labs(turns) > 1) throw std::domain_error("massProperties: loop avvolto piu' volte");
            wrapping.push_back({int(s * double(turns)), values[12] / values[11]});
        }
    }
    auto add = [&](const FaceValues &values, double factor) {
        for (std::size_t k = 0; k < kFaceValues; ++k) result[k] += factor * values[k];
    };

    if (surface_->isVPeriodic()) {
        // Toro: il dominio vive sul rivestimento [u] x [v0, v0 + periodo].
        const double vPeriod = surface_->vPeriod();
        if (wrapping.empty()) {
            if (!enclosing) add(band(v0_ + vPeriod), 1.0);  // tutto il toro meno i fori
        } else if (wrapping.size() == 2 && wrapping[0].direction != wrapping[1].direction) {
            // Fascia: il loop "superiore" va portato sopra quello inferiore,
            // entro un periodo; spostarlo di k periodi aggiunge k tori interi.
            const Wrapping &lower = wrapping[0].direction > 0 ? wrapping[0] : wrapping[1];
            const Wrapping &upper = wrapping[0].direction > 0 ? wrapping[1] : wrapping[0];
            const double k = std::ceil((lower.meanV - upper.meanV) / vPeriod);
            if (k != 0.0) add(band(v0_ + vPeriod), k);
        } else {
            throw std::domain_error("massProperties: loop avvolti in modo non gestito su una superficie doppiamente periodica");
        }
        return result;
    }

    bool topIn, bottomIn;
    if (wrapping.empty()) {
        topIn = bottomIn = !enclosing;
    } else {
        std::sort(wrapping.begin(), wrapping.end(), [](const Wrapping &a, const Wrapping &b) { return a.meanV < b.meanV; });
        topIn = wrapping.back().direction > 0;
        bottomIn = wrapping.front().direction < 0;
    }
    if (!topIn && !bottomIn) return result;

    // Estremi in v: poli della sfera, vertice del cono, estremi del meridiano.
    double top = surface_->vDomain().hi, bottom = surface_->vDomain().lo;
    if (surface_->type() == SurfaceType::Cone) {
        const auto *cone = static_cast<const ConicalSurface *>(surface_);
        const double apex = -cone->referenceRadius() / std::sin(cone->semiAngle());
        if (v0_ > apex) bottom = apex;
        else top = apex;
    }
    auto checkPole = [&](double v) {
        if (!std::isfinite(v) || !degenerateAt(v)) throw std::domain_error("massProperties: faccia aperta o illimitata");
    };
    if (topIn) {
        checkPole(top);
        add(band(top), 1.0);
    }
    if (bottomIn) {
        checkPole(bottom);
        add(band(bottom), -1.0);
    }
    return result;
}

// I punti medi danno una scala locale anche ai bordi chiusi con vertici coincidenti.
void addEdgeMidpoint(Box &box, const Edge &edge) {
    if (edge.curve && edge.range.isFinite())
        box.add(edge.curve->point(0.5 * (edge.range.lo + edge.range.hi)));
}

void referenceFrame(const Body &body, Vec3 &reference, double &scale) {
    Box box;
    for (VertexId v : body.vertices()) box.add(body.vertex(v).point);
    for (EdgeId e : body.edges()) addEdgeMidpoint(box, body.edge(e));
    reference = box.isEmpty() ? Vec3() : 0.5 * (box.lo + box.hi);
    scale = box.isEmpty() ? 1.0 : std::max(box.diagonal(), 1e-3);
}

// Quadrature indipendenti; riduzione e primo errore nell'ordine topologico.
template<class Integrate, class Accumulate>
void orderedFaceIntegrals(const std::vector<FaceId> &faces, const Integrate &integrateFace,
                          const Accumulate &accumulate) {
    if (faces.size() >= 8 && parallelDepth == 0 && threadCount(0) > 1) {
        std::vector<FaceValues> values(faces.size());
        std::vector<std::exception_ptr> failures(faces.size());
        parallelFor(faces.size(), threadCount(0), [&](std::size_t i) {
            try { values[i] = integrateFace(faces[i]); }
            catch (const OperationCancelled &) { throw; }
            catch (...) { failures[i] = std::current_exception(); }
        });
        for (std::size_t i = 0; i < faces.size(); ++i) {
            // Anche in caso di piu' facce invalide si conserva il primo errore
            // secondo l'ordine originale, dopo aver raggiunto tutti i worker.
            cancellationPoint();
            if (failures[i]) std::rethrow_exception(failures[i]);
            accumulate(faces[i], values[i]);
        }
    } else {
        for (FaceId f : faces) {
            cancellationPoint();
            accumulate(f, integrateFace(f));
        }
    }

}

FaceValues bodyIntegrals(const Body &body, double relativeTolerance, Vec3 &reference) {
    if (body.isSheet()) throw std::domain_error("massProperties: una lamina non ha volume (usare faceArea)");
    double scale;
    referenceFrame(body, reference, scale);
    FaceValues flux{};
    const auto faces = body.faces();
    const auto integrateFace = [&](FaceId f) {
        return FaceIntegrator(body, f, reference, scale, relativeTolerance).domainIntegrals();
    };
    const auto accumulate = [&](FaceId f, const FaceValues &values) {
        const double s = body.face(f).sense ? 1.0 : -1.0;
        flux[0] += values[0];
        if (!body.region(body.shell(body.face(f).shell).region).solid) return;
        for (std::size_t k = 1; k < kFaceValues; ++k) flux[k] += s * values[k];
    };
    orderedFaceIntegrals(faces, integrateFace, accumulate);

    return flux;
}

}

double detail::shellSignedVolume(const Body &body, ShellId shell, double sewingTolerance) {
    const auto &faces = body.shell(shell).faces;
    Box box;
    for (FaceId id : faces) {
        const Face &face = body.face(id);
        for (LoopId loop : face.loops) {
            const VertexId vertex = body.loop(loop).isolatedVertex;
            if (vertex.valid()) box.add(body.vertex(vertex).point);
            for (FinId fin : body.loopFins(loop)) {
                const Fin &data = body.fin(fin);
                box.add(body.vertex(data.vertex).point);
                const Edge &edge = body.edge(data.edge);
                if (sewingTolerance > 0.0 && edge.curve && edge.range.isFinite()) {
                    const Box bounds = curveBox(*edge.curve, edge.range);
                    box.add(bounds.lo);
                    box.add(bounds.hi);
                } else {
                    addEdgeMidpoint(box, edge);
                }
            }
        }
        if (face.loops.empty() && face.surface) {
            const Interval u = face.surface->uDomain(), v = face.surface->vDomain();
            if (u.isFinite() && v.isFinite()) {
                box.add(face.surface->point(u.lo, 0.5 * (v.lo + v.hi)));
                box.add(face.surface->point(0.5 * (u.lo + u.hi), 0.5 * (v.lo + v.hi)));
            }
        }
    }
    if (box.isEmpty()) throw std::domain_error("shellSignedVolume: shell senza riferimento geometrico");
    const Vec3 reference = 0.5 * (box.lo + box.hi);
    const double scale = std::max(box.diagonal(), 1e-3);
    const auto integrate = [&](double tolerance, double trimBudget) {
        long double volume = 0.0L, magnitude = 0.0L;
        orderedFaceIntegrals(faces, [&](FaceId id) {
            return FaceIntegrator(body, id, reference, scale, tolerance, trimBudget).domainIntegrals();
        }, [&](FaceId id, const FaceValues &values) {
            const double flux = values[1];
            volume += body.face(id).sense ? flux : -flux;
            magnitude += std::abs(flux);
        });
        return std::isfinite(volume) && std::abs(volume) > tolerance * magnitude ? double(volume) : 0.0;
    };
    const double trimBudget = sewingTolerance > 0.0 ? std::min(sewingTolerance, 1e-5 * box.diagonal()) : 0.0;
    double volume = integrate(1e-5, trimBudget);
    // Un volume sottile rispetto al guscio puo' risentire di cancellazioni
    // anche dentro la quadratura di una singola faccia.
    const double fallbackScale = sewingTolerance > 0.0 ? box.diagonal() : scale;
    if (!std::isfinite(volume) || !std::isfinite(fallbackScale)
        || std::abs(volume) <= 1e-3L * fallbackScale * fallbackScale * fallbackScale)
        volume = integrate(1e-12, 0.0);
    if (!std::isfinite(volume) || volume == 0.0)
        throw std::domain_error("shellSignedVolume: orientamento della shell indeterminato");
    return volume;
}

MassProperties massProperties(const Body &body, double relativeTolerance) {
    if (!std::isfinite(relativeTolerance) || relativeTolerance < 0.)
        throw std::domain_error("massProperties: tolleranza relativa non valida");
    Vec3 reference;
    const FaceValues flux = bodyIntegrals(body, relativeTolerance, reference);
    MassProperties result;
    result.volume = flux[1];
    result.area = flux[0];
    if (!(std::fabs(result.volume) > 0.0)) return result;
    const Vec3 d(flux[2] / result.volume, flux[3] / result.volume, flux[4] / result.volume);
    result.centroid = reference + d;
    // Momenti secondi rispetto al baricentro: M = S2 - V d d^T.
    const double m[3][3] = {{flux[5], flux[8], flux[9]}, {flux[8], flux[6], flux[10]}, {flux[9], flux[10], flux[7]}};
    double c[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) c[i][j] = m[i][j] - result.volume * d[i] * d[j];
    const double trace = c[0][0] + c[1][1] + c[2][2];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) result.inertia[i][j] = (i == j ? trace : 0.0) - c[i][j];
    return result;
}

double faceArea(const Body &body, FaceId face, double relativeTolerance) {
    if (!std::isfinite(relativeTolerance) || relativeTolerance < 0.)
        throw std::domain_error("faceArea: tolleranza relativa non valida");
    Vec3 reference;
    double scale;
    referenceFrame(body, reference, scale);
    return FaceIntegrator(body, face, reference, scale, relativeTolerance).domainIntegrals()[0];
}

}

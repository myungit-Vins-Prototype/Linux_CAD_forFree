#include "fk_exchange.h"

#include <charconv>
#include <array>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <unordered_map>

#include <algorithm>
#include <optional>
#include <cmath>
#include <exception>
#include <map>
#include <numeric>
#include <limits>
#include <set>
#include <stdexcept>

#if !FORGEKERNEL_HAS_FLOAT_FROM_CHARS
#include <cerrno>
#include <cstdlib>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#endif

#include "fk_body_check.h"
#include "fk_bspline_basis.h"
#include "fk_bspline_surface.h"
#include "fk_nurbs.h"
#include "fk_curve_algo.h"
#include "fk_curve_ops.h"
#include "fk_parallel.h"
#include "fk_pcurve.h"
#include "fk_pcurve_checks.h"
#include "fk_parallel_ranges.h"
#include "fk_offset.h"
#include "fk_curve_fit_bounds.h"
#include "fk_surface_algo.h"
#include "fk_surface_distance.h"
#include "fk_surface_curve_bounds.h"
#include "fk_timing.h"

namespace ForgeCad::Kernel::detail {

std::string formatLocalTimestamp(const char *format) {
    const std::time_t now = std::time(nullptr);
    if (now == std::time_t(-1)) throw std::runtime_error("STEP/IGES: ora corrente non disponibile");
    std::tm local{};
#if defined(_WIN32)
    const bool converted = ::localtime_s(&local, &now) == 0;
#else
    const bool converted = ::localtime_r(&now, &local) != nullptr;
#endif
    if (!converted) throw std::runtime_error("STEP/IGES: ora locale non disponibile");
    char buffer[32];
    const std::size_t length = std::strftime(buffer, sizeof buffer, format, &local);
    if (length == 0) throw std::runtime_error("STEP/IGES: timestamp non rappresentabile");
    return std::string(buffer, length);
}

std::string formatReal(double x) {
    if (x == 0.0) return "0.";
    char buffer[40];
    const std::to_chars_result r = std::to_chars(buffer, buffer + sizeof buffer, x, std::chars_format::general, 17);
    std::string s(buffer, r.ptr);
    for (char &c : s)
        if (c == 'e') c = 'E';
    const std::size_t e = s.find('E');
    std::string mantissa = e == std::string::npos ? s : s.substr(0, e), exponent = e == std::string::npos ? "" : s.substr(e);
    if (mantissa.find('.') == std::string::npos) mantissa += '.';
    // Esponente senza '+' e senza zeri iniziali superflui ("E+05" -> "E5").
    if (!exponent.empty()) {
        std::string digits = exponent.substr(1);
        const bool negative = !digits.empty() && digits[0] == '-';
        if (!digits.empty() && (digits[0] == '+' || digits[0] == '-')) digits.erase(0, 1);
        while (digits.size() > 1 && digits[0] == '0') digits.erase(0, 1);
        exponent = std::string("E") + (negative ? "-" : "") + digits;
    }
    return mantissa + exponent;
}

std::size_t parseReal(const char *begin, const char *end, double &value) {
    const char *p = begin;
    if (p < end && *p == '+') ++p;
    // La grammatica decimale dei file ("1.", ".5", "2.E-07").
#if FORGEKERNEL_HAS_FLOAT_FROM_CHARS
    // La libc++ di macOS modifica il risultato anche fuori intervallo.
    double parsed = 0.0;
    const std::from_chars_result r = std::from_chars(p, end, parsed, std::chars_format::general);
    if (r.ec != std::errc() || r.ptr == p) return 0;
    value = parsed;
    return std::size_t(r.ptr - begin);
#else
    // Alcune libc++ Apple non hanno ancora from_chars(double). Isolare il
    // token prima di strtod_l: il buffer ricevuto non deve essere terminato
    // da NUL e il locale dell'applicazione non va cambiato, neppure tra thread.
    const char *numberEnd = p;
    if (numberEnd < end && *numberEnd == '-') ++numberEnd;
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    bool hasDigits = false;
    while (numberEnd < end && digit(*numberEnd)) ++numberEnd, hasDigits = true;
    if (numberEnd < end && *numberEnd == '.') {
        ++numberEnd;
        while (numberEnd < end && digit(*numberEnd)) ++numberEnd, hasDigits = true;
    }
    if (!hasDigits) return 0;
    if (numberEnd < end && (*numberEnd == 'e' || *numberEnd == 'E')) {
        const char *exponent = numberEnd + 1;
        if (exponent < end && (*exponent == '+' || *exponent == '-')) ++exponent;
        const char *digits = exponent;
        while (exponent < end && digit(*exponent)) ++exponent;
        if (exponent != digits) numberEnd = exponent;
    }
    struct NumericLocale {
        locale_t handle = newlocale(LC_NUMERIC_MASK, "C", nullptr);
        ~NumericLocale() { if (handle) freelocale(handle); }
    };
    static const NumericLocale numericLocale;
    if (!numericLocale.handle) throw std::runtime_error("Locale C non disponibile per STEP/IGES");
    const std::string token(p, numberEnd);
    char *parsedEnd = nullptr;
    errno = 0;
    const double parsed = strtod_l(token.c_str(), &parsedEnd, numericLocale.handle);
    if (parsedEnd != token.c_str() + token.size() ||
        (errno == ERANGE && (parsed == 0.0 || !std::isfinite(parsed)))) return 0;
    value = parsed;
    return std::size_t(numberEnd - begin);
#endif
}
namespace {

// La cucitura della faccia (edge usato due volte) si toglie se la superficie e'
// periodica nella direzione in cui l'edge la attraversa (u costante: periodica in u).
bool dropsSeam(const Surface &surface, const RawEdge &edge, const Interval &range) {
    if (!surface.isUPeriodic() && !surface.isVPeriodic()) return false;
    Vec2 uv[3];
    for (int k = 0; k < 3; ++k) {
        const SurfaceProjection p = projectPoint(surface, edge.curve->point(range.lo + range.length() * (0.2 + 0.3 * k)));
        uv[k] = Vec2(p.u, p.v);
    }
    const double du = std::fabs(uv[2].x() - uv[0].x()) + std::fabs(uv[1].x() - uv[0].x());
    const double dv = std::fabs(uv[2].y() - uv[0].y()) + std::fabs(uv[1].y() - uv[0].y());
    if (du <= dv) return surface.isUPeriodic();  // u costante lungo l'edge
    return surface.isVPeriodic();
}

}  // namespace

// Una sfera si puo' parametrizzare con qualsiasi asse per il centro. Nei file
// l'asse e' arbitrario: un edge che passa vicino a un polo senza toccarlo (un
// cerchio massimo inclinato di pochi millesimi su un meridiano, L407-P3.STEP)
// ha nello spazio (u, v) una curva che gira di quasi mezzo giro in un tratto
// minuscolo, e l'SP-curve non si approssima. Le sfere delle facce con fin
// senza SP-curve prendono l'asse con i poli piu' lontani da tutti gli edge
// delle loro facce (la geometria non cambia, solo i parametri); le SP-curve di
// quelle facce si rifanno. Vero se qualche sfera e' cambiata.
static bool reorientSpheres(Body &body) {
    std::map<const SphericalSurface *, std::vector<FaceId>> spheres;
    std::set<const SphericalSurface *> failing;
    for (FaceId f : body.faces()) {
        const auto *sphere = dynamic_cast<const SphericalSurface *>(body.face(f).surface.get());
        if (!sphere) continue;
        spheres[sphere].push_back(f);
        for (LoopId l : body.face(f).loops)
            for (FinId fin : body.loopFins(l))
                if (!body.fin(fin).pcurve) failing.insert(sphere);
    }
    bool changed = false;
    for (const SphericalSurface *sphere : failing) {
        const std::vector<FaceId> &faces = spheres[sphere];
        const Vec3 center = sphere->frame().origin();
        std::vector<Vec3> directions;  // dal centro ai punti degli edge
        std::vector<Vec3> candidates{sphere->frame().zDir(), sphere->frame().xDir(), sphere->frame().yDir(),
                                     Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1)};
        for (FaceId f : faces)
            for (LoopId l : body.face(f).loops)
                for (FinId fin : body.loopFins(l)) {
                    const Edge &edge = body.edge(body.fin(fin).edge);
                    if (!edge.curve || !edge.range.isFinite()) continue;
                    if (const auto *circle = dynamic_cast<const Circle<3> *>(edge.curve.get()))
                        candidates.push_back(cross(circle->xAxis(), circle->yAxis()));
                    for (int k = 0; k <= 32; ++k) {
                        const Vec3 d = edge.curve->point(edge.range.lo + edge.range.length() * k / 32.0) - center;
                        if (norm(d) > 0.0) directions.push_back(d / norm(d));
                    }
                }
        // Direzioni sparse in modo uniforme (spirale di Fibonacci).
        for (int k = 0; k < 400; ++k) {
            const double z = 1.0 - (k + 0.5) / 200.0, r = std::sqrt(std::max(0.0, 1.0 - z * z)), a = 2.399963229728653 * k;
            candidates.push_back(Vec3(r * std::cos(a), r * std::sin(a), z));
        }
        // Punteggio: il seno dell'angolo piu' piccolo tra un punto e l'asse (i due poli).
        const auto score = [&](const Vec3 &axis) {
            double worst = 1.0;
            for (const Vec3 &d : directions) worst = std::min(worst, norm(cross(d, axis)));
            return worst;
        };
        const double before = score(sphere->frame().zDir());
        Vec3 best = sphere->frame().zDir();
        double bestScore = before;
        for (Vec3 axis : candidates) {
            if (!(norm(axis) > 0.0)) continue;
            axis = axis / norm(axis);
            const double value = score(axis);
            if (value > bestScore) bestScore = value, best = axis;
        }
        if (!(bestScore > before + 1e-3)) continue;
        // Asse X qualsiasi normale al nuovo asse; il sistema resta destrorso e
        // la normale uscente, quindi il verso delle facce non cambia.
        Vec3 x = std::fabs(best[0]) < 0.9 ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
        x = x - dot(x, best) * best;
        const SurfacePtr replacement = std::make_shared<SphericalSurface>(Frame3(center, best, x / norm(x)), sphere->radius());
        for (FaceId f : faces) {
            body.face(f).surface = replacement;
            for (LoopId l : body.face(f).loops)
                for (FinId fin : body.loopFins(l)) {
                    body.fin(fin).pcurve = nullptr;
                    body.fin(fin).pcurveTolerance = 0.0;
                }
        }
        changed = true;
    }
    return changed;
}

// Un bordo sulla chiusura di una B-spline ha due immagini parametriche.
// Scegli quella che chiude il loop con le fin adiacenti, prima di dedurne
// il verso o di integrare/triangolare il dominio della faccia.
static int alignClosedSplineSeams(Body &body) {
    int changed = 0;
    for (FaceId id : body.faces()) {
        const Face &face = body.face(id);
        if (face.surface->type() != SurfaceType::BSpline) continue;
        const Surface &surface = *face.surface;
        for (LoopId loop : face.loops) {
            const auto fins = body.loopFins(loop);
            if (fins.size() < 2) continue;
            const auto endPoint = [&](FinId id, bool start) {
                const Fin &fin = body.fin(id);
                const Edge &edge = body.edge(fin.edge);
                return fin.pcurve->point(start == fin.sense ? edge.range.lo : edge.range.hi);
            };
            for (std::size_t i = 0; i < fins.size(); ++i) {
                Fin &fin = body.fin(fins[i]);
                const Edge &edge = body.edge(fin.edge);
                const Vec2 previous = endPoint(fins[(i + fins.size() - 1) % fins.size()], false);
                const Vec2 next = endPoint(fins[(i + 1) % fins.size()], true);
                for (int axis = 0; axis < 2; ++axis) {
                    const Interval domain = axis == 0 ? surface.uDomain() : surface.vDomain();
                    const Vec2 a = endPoint(fins[i], true), b = endPoint(fins[i], false);
                    const double middle = fin.pcurve->point(0.5 * (edge.range.lo + edge.range.hi))[axis];
                    const bool low = std::fabs(middle - domain.lo) < std::fabs(middle - domain.hi);
                    const double boundary = low ? domain.lo : domain.hi;
                    if (std::max({std::fabs(a[axis] - boundary), std::fabs(b[axis] - boundary),
                                  std::fabs(middle - boundary)}) > 1e-6 * domain.length()) continue;
                    Vec2 lowUV = fin.pcurve->point(0.5 * (edge.range.lo + edge.range.hi)), highUV = lowUV;
                    lowUV[axis] = domain.lo;
                    highUV[axis] = domain.hi;
                    const Vec3 lowPoint = surface.point(lowUV[0], lowUV[1]), highPoint = surface.point(highUV[0], highUV[1]);
                    if (distance(lowPoint, highPoint) > 1e-12 * std::max({1.0, norm(lowPoint), norm(highPoint)})) continue;
                    Vec2 shift;
                    shift[axis] = low ? domain.length() : -domain.length();
                    const double before = std::fabs(a[axis] - previous[axis]) + std::fabs(b[axis] - next[axis]);
                    const double after = std::fabs(a[axis] + shift[axis] - previous[axis]) +
                                         std::fabs(b[axis] + shift[axis] - next[axis]);
                    if (before - after < domain.length()) continue;
                    const auto candidate = translatedCurve(fin.pcurve, shift);
                    const double deviation = pcurveDeviation(surface, *edge.curve, *candidate, edge.range, 32);
                    if (!(deviation <= std::max({pCurveTolerance(), edge.tolerance, fin.pcurveTolerance}))) continue;
                    fin.pcurve = candidate;
                    fin.pcurveTolerance = std::max(fin.pcurveTolerance, deviation);
                    ++changed;
                }
            }
        }
    }
    return changed;
}

// Verso delle facce su superfici non periodiche: la faccia sta a sinistra dei
// suoi loop rispetto alla sua normale, quindi nello spazio (u, v) l'area con
// segno dei loop e' positiva se la normale della faccia e' quella della
// superficie (sense) e negativa altrimenti. I loop vengono dalla topologia, che
// e' coerente con le facce vicine (ogni edge e' percorso nei due versi); il
// flag same_sense del file puo' essere sbagliato (L407-P3.STEP di SolidWorks:
// due raccordi B-spline con la normale opposta alle facce tangenti accanto).
// Si corregge il flag; le superfici periodiche (loop avvolti) non si toccano.
// Restituisce le facce corrette.
static int repairFaceSenses(Body &body) {
    int flipped = 0;
    for (FaceId f : body.faces()) {
        Face &face = body.face(f);
        if (!face.surface || face.surface->isUPeriodic() || face.surface->isVPeriodic()) continue;
        double area = 0.0, size = 0.0;
        bool complete = true;
        for (LoopId l : face.loops) {
            std::vector<Vec2> polygon;
            for (FinId finId : body.loopFins(l)) {
                const Fin &fin = body.fin(finId);
                const Edge &edge = body.edge(fin.edge);
                if (!fin.pcurve || !edge.range.isFinite()) {
                    complete = false;
                    break;
                }
                std::vector<double> breaks = edge.curve->breakpoints(edge.range);
                if (breaks.size() < 2 || breaks.size() > 64) breaks = {edge.range.lo, edge.range.hi};
                std::vector<double> ts;
                for (std::size_t b = 0; b + 1 < breaks.size(); ++b)
                    for (int k = 0; k < 16; ++k) ts.push_back(breaks[b] + (breaks[b + 1] - breaks[b]) * k / 16.0);
                if (!fin.sense) {
                    for (double &t : ts) t = edge.range.lo + edge.range.hi - t;
                }
                for (double t : ts) polygon.push_back(fin.pcurve->point(t));
            }
            if (!complete) break;
            for (std::size_t i = 0; i < polygon.size(); ++i) {
                const Vec2 &a = polygon[i], &b = polygon[(i + 1) % polygon.size()];
                area += 0.5 * (a[0] * b[1] - b[0] * a[1]);
                size += 0.5 * std::fabs(a[0] * b[1] - b[0] * a[1]);
            }
        }
        if (!complete || face.loops.empty()) continue;
        // Solo se il segno e' netto (loop degeneri o quasi a area nulla restano come sono).
        if (!(std::fabs(area) > 1e-6 * size)) continue;
        if ((area > 0.0) != face.sense) {
            face.sense = !face.sense;
            ++flipped;
        }
    }
    return flipped;
}

namespace {
// Limita la spline al tratto effettivamente usato, mediante inserimento
// esatto dei nodi: conserva parametro, pesi e continuita' dei nodi interni.
template<int N>
BSplineCurve<N> restrictExchangeSpline(const BSplineCurve<N> &spline, const Interval &range) {
    const Interval domain = spline.domain();
    if (!range.isFinite() || !(range.hi > range.lo) || range.lo < domain.lo || range.hi > domain.hi
        || (range.lo == domain.lo && range.hi == domain.hi)) return spline;
    const int p = spline.degree();
    const auto refined = spline.insertKnot(range.lo, p).insertKnot(range.hi, p);
    const auto &knots = refined.knots();
    const int first = int(std::lower_bound(knots.begin(), knots.end(), range.lo) - knots.begin());
    const int last = int(std::upper_bound(knots.begin(), knots.end(), range.hi) - knots.begin());
    const int missingFirst = p + 1 - refined.multiplicity(range.lo);
    const int missingLast = p + 1 - refined.multiplicity(range.hi);
    std::vector<double> boundedKnots(missingFirst, range.lo);
    boundedKnots.insert(boundedKnots.end(), knots.begin() + first, knots.begin() + last);
    boundedKnots.insert(boundedKnots.end(), missingLast, range.hi);
    const int start = first - missingFirst;
    const int count = int(boundedKnots.size()) - p - 1;
    std::vector<Vec<N>> poles(refined.poles().begin() + start, refined.poles().begin() + start + count);
    std::vector<double> weights;
    if (refined.isRational()) weights.assign(refined.weights().begin() + start, refined.weights().begin() + start + count);
    return BSplineCurve<N>(p, std::move(boundedKnots), std::move(poles), std::move(weights));
}
}

BSplineCurve<3> boundedExchangeSpline(const BSplineCurve<3> &spline, const Interval &range) {
    return restrictExchangeSpline(spline, range);
}
BSplineCurve<2> boundedExchangeSpline(const BSplineCurve<2> &spline, const Interval &range) {
    return restrictExchangeSpline(spline, range);
}

namespace {
void requireSewnPCurves(const RawModel &model,const Body &body,const AssemblyMap &map) {
    using Key=std::pair<int,int>;
    using Budgets=std::vector<std::pair<double,double>>;
    // Shared pcurve object identity is explicit fin provenance through assembly.
    // Unmigrated representative fins may share this face/edge with a remapped
    // fin; their distinct pcurve objects do not acquire a certificate by proxy.
    std::map<Key,std::map<const Curve<2> *,Budgets>> groups;
    for(std::size_t face=0;face<model.faces.size();++face)for(const auto &loop:model.faces[face].loops)for(const auto &fin:loop) {
        cancellationPoint();
        if(fin.certifiedPCurve) {
            if(!fin.pcurve)throw std::domain_error("cucitura: SP-curve certificata assente");
            groups[{int(face),fin.edge}][fin.pcurve.get()].push_back({fin.pcurveTolerance,fin.certifiedPCurveBudget});
        }
    }
    for(auto &[key,identities]:groups) {
        cancellationPoint();const auto [rawFace,rawEdge]=key;
        if(rawFace<0 || rawEdge<0 || std::size_t(rawFace)>=map.faces.size() || std::size_t(rawEdge)>=map.edges.size()
            || std::size_t(rawEdge)>=model.edges.size() || !map.faces[rawFace].valid() || !map.edges[rawEdge].valid()
            || !body.contains(map.faces[rawFace]) || !body.contains(map.edges[rawEdge]))
            throw std::domain_error("cucitura: provenienza SP-curve certificata persa");
        const auto &face=body.face(map.faces[rawFace]);const auto &edge=body.edge(map.edges[rawEdge]);
        if(edge.range.lo!=model.edges[rawEdge].range.lo || edge.range.hi!=model.edges[rawEdge].range.hi)
            throw std::domain_error("cucitura: parametro SP-curve certificata modificato");
        std::map<const Curve<2> *,std::vector<double>>actualBudgets;
        for(auto loop:face.loops)for(auto id:body.loopFins(loop)) {
            cancellationPoint();const auto &fin=body.fin(id);if(fin.edge!=map.edges[rawEdge])continue;
            auto identity=identities.find(fin.pcurve.get());if(identity==identities.end())continue;
            if (model.faces[rawFace].surface->type() == SurfaceType::Plane) {
                requirePCurveOnPlane(edge.curve,face.surface,fin.pcurve,edge.range,fin.pcurveTolerance);
            } else {
                const auto proof = surfaceCurveResidualBound(edge.curve, face.surface, fin.pcurve,
                                                             edge.range, fin.pcurveTolerance,
                                                             SurfaceCurveEdgeDegree::Sewing);
                if (proof.status != SurfaceCurveBoundStatus::Certified)
                    throw std::domain_error("cucitura: SP-curve NURBS emessa fuori dal budget continuo");
            }
            actualBudgets[identity->first].push_back(fin.pcurveTolerance);
        }
        for(const auto &[identity,expected]:identities) {
            std::vector<double>expectedBudgets;
            for(const auto &[budget,cap]:expected) {
                cancellationPoint();
                if(!std::isfinite(budget) || budget<0 || !std::isfinite(cap) || cap<budget)
                    throw std::domain_error("cucitura: budget SP-curve certificata non valido");
                expectedBudgets.push_back(budget);
            }
            auto found=actualBudgets.find(identity);
            if(expectedBudgets.empty() || found==actualBudgets.end() || found->second.empty())
                throw std::domain_error("cucitura: identita' della fin certificata persa");
            std::sort(found->second.begin(),found->second.end());std::sort(expectedBudgets.begin(),expectedBudgets.end());
            if(found->second!=expectedBudgets)throw std::domain_error("cucitura: fin o budget certificati modificati");
        }
    }
}
}
Body assembleBody(const RawModel &input, bool solid, std::vector<std::string> *notes, AssemblyMap *map) {
    if(map)*map={};
    RawModel model = input;
    const auto note = [&](const std::string &text) {
        if (notes) notes->push_back(text);
    };
    // Tratti degli edge dalle proiezioni dei vertici.
    std::vector<bool> flipped(model.edges.size(), false);
    for (std::size_t k = 0; k < model.edges.size(); ++k) {
        RawEdge &e = model.edges[k];
        if (!e.curve) throw std::domain_error("edge senza curva");
        if (e.start < 0 || e.end < 0 || e.start >= int(model.points.size()) || e.end >= int(model.points.size())) throw std::domain_error("edge senza vertici");
        if (e.hasRange) continue;
        const Curve<3> &curve = *e.curve;
        const Interval domain = curve.domain();
        double ts = projectPoint(curve, model.points[std::size_t(e.start)]).parameter;
        double te = projectPoint(curve, model.points[std::size_t(e.end)]).parameter;
        if (curve.isPeriodic()) {
            const double period = curve.period();
            if (e.start == e.end) {
                te = ts + period;
            } else {
                while (te <= ts + 1e-12 * period) te += period;
                while (te - ts > period) te -= period;
            }
        } else if (e.start == e.end) {
            if (!domain.isFinite()) throw std::domain_error("edge chiuso su una curva illimitata");
            ts = domain.lo, te = domain.hi;
        } else if (te == ts && domain.isFinite() && dynamic_cast<const BSplineCurve<3> *>(&curve)
                   && distance(model.points[e.start], model.points[e.end]) == 0.0) {
            // Un lobo esportato come spline limitata può chiudersi su
            // due vertici distinti nello stesso punto. Entrambe le
            // proiezioni scelgono allora lo stesso estremo. Recupera
            // il dominio solo se è un giro chiuso e non degenere.
            const Vec3 &point = model.points[e.start];
            if (distance(curve.point(domain.lo), point) <= linearResolution()
                && distance(curve.point(domain.hi), point) <= linearResolution()
                && distance(curve.point(0.5 * (domain.lo + domain.hi)), point) > linearResolution()) {
                ts = domain.lo;
                te = domain.hi;
            }
        } else if (te < ts && domain.isFinite()
                   && distance(curve.point(domain.lo), curve.point(domain.hi)) <= linearResolution()) {
            // Una B-spline chiusa non e' necessariamente periodica: la
            // proiezione del vertice sulla chiusura puo' scegliere l'altro
            // estremo del dominio. Conserva il tratto nel verso dell'edge,
            // prima di decidere se la curva e' davvero percorsa al contrario.
            const Vec3 &start = model.points[std::size_t(e.start)], &end = model.points[std::size_t(e.end)];
            if (distance(curve.point(domain.hi), end) <= linearResolution()) te = domain.hi;
            else if (distance(curve.point(domain.lo), start) <= linearResolution()) ts = domain.lo;
        }
        if (te < ts) {
            // La curva va dall'altra parte: si gira l'edge (e le sue fin).
            std::swap(e.start, e.end);
            std::swap(ts, te);
            flipped[k] = true;
        }
        if (!(te > ts)) throw std::domain_error("edge di lunghezza nulla");
        e.range = {ts, te};
        e.hasRange = true;
    }
    for (RawFace &face : model.faces)
        for (auto &loop : face.loops)
            for (RawFin &fin : loop)
                if (flipped[std::size_t(fin.edge)]) fin.sense = !fin.sense;

    // Cuciture e loop.
    std::vector<Body::BuildFace> faces;
    std::vector<int> pointIndex(model.points.size(), -1), edgeIndex(model.edges.size(), -1);
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    struct Seam {
        std::size_t face;
        int edge;
    };
    std::vector<Seam> seams;
    const auto pointOf = [&](int p) {
        if (pointIndex[std::size_t(p)] < 0) {
            pointIndex[std::size_t(p)] = int(points.size());
            points.push_back(model.points[std::size_t(p)]);
        }
        return pointIndex[std::size_t(p)];
    };
    const auto edgeOf = [&](int e) {
        if (edgeIndex[std::size_t(e)] < 0) {
            const RawEdge &raw = model.edges[std::size_t(e)];
            Body::BuildEdge edge;
            edge.start = pointOf(raw.start);
            edge.end = pointOf(raw.end);
            edge.curve = raw.curve;
            edge.range = raw.range;
            edgeIndex[std::size_t(e)] = int(edges.size());
            edges.push_back(edge);
        }
        return edgeIndex[std::size_t(e)];
    };
    int droppedSeams = 0;
    for (const RawFace &raw : model.faces) {
        if (!raw.surface) throw std::domain_error("faccia senza superficie");
        std::map<int, int> uses;
        for (const auto &loop : raw.loops)
            for (const RawFin &fin : loop) ++uses[fin.edge];
        Body::BuildFace face;
        face.surface = raw.surface;
        face.sense = raw.sense;
        for (const auto &loop : raw.loops) {
            std::vector<RawFin> kept;
            for (const RawFin &fin : loop) {
                if (uses[fin.edge] == 2 && dropsSeam(*raw.surface, model.edges[std::size_t(fin.edge)], model.edges[std::size_t(fin.edge)].range)) {
                    ++droppedSeams;
                    continue;
                }
                kept.push_back(fin);
            }
            if (kept.empty()) continue;
            const auto startOf = [&](const RawFin &f) { return f.sense ? model.edges[std::size_t(f.edge)].start : model.edges[std::size_t(f.edge)].end; };
            const auto endOf = [&](const RawFin &f) { return f.sense ? model.edges[std::size_t(f.edge)].end : model.edges[std::size_t(f.edge)].start; };
            const std::size_t n = kept.size();
            std::size_t begin = 0;
            for (std::size_t i = 0; i < n; ++i)
                if (endOf(kept[(i + n - 1) % n]) != startOf(kept[i])) {
                    begin = i;
                    break;
                }
            std::vector<Body::BuildFin> current;
            int currentStart = -1, currentEnd = -1;
            const auto close = [&] {
                if (currentEnd != currentStart) throw std::domain_error("loop aperto");
                face.loops.push_back(current);
                current.clear();
            };
            for (std::size_t k = 0; k < n; ++k) {
                const RawFin &fin = kept[(begin + k) % n];
                if (!current.empty() && currentEnd != startOf(fin)) close();
                if (current.empty()) currentStart = startOf(fin);
                current.push_back({edgeOf(fin.edge), fin.sense, fin.pcurve, fin.pcurve ? fin.pcurveTolerance : 0.0});
                currentEnd = endOf(fin);
            }
            close();
        }
        for (const auto &[edge, count] : uses)
            if (count == 2 && edgeIndex[std::size_t(edge)] >= 0) {
                bool inFace = false;
                for (const auto &loop : face.loops)
                    for (const Body::BuildFin &fin : loop) inFace = inFace || fin.edge == edgeIndex[std::size_t(edge)];
                if (inFace) seams.push_back({faces.size(), edgeIndex[std::size_t(edge)]});
            }
        faces.push_back(std::move(face));
    }
    if (droppedSeams > 0) note(std::to_string(droppedSeams / 2) + " cuciture di superfici periodiche tolte");

    // SP-curve delle cuciture che restano: i due bordi del dominio, dal verso delle fin.
    for (const Seam &seam : seams) {
        Body::BuildFace &face = faces[seam.face];
        const Surface &surface = *face.surface;
        const Body::BuildEdge &edge = edges[std::size_t(seam.edge)];
        double deviation = 0.0;
        const CurvePtr<2> base = fitPCurve(surface, edge.curve, edge.range, std::max(1e-7, edge.tolerance), &deviation);
        if (!base) throw std::domain_error("SP-curve di una cucitura non calcolabile");
        const Interval ud = surface.uDomain(), vd = surface.vDomain();
        const Vec2 a = base->point(edge.range.lo), b = base->point(edge.range.hi), m = base->point(0.5 * (edge.range.lo + edge.range.hi));
        const bool alongV = std::fabs(b.x() - a.x()) < std::fabs(b.y() - a.y());  // u costante: la cucitura divide in u
        CurvePtr<2> low, high;
        if (alongV) {
            const double L = ud.length();
            const bool atLow = std::fabs(m.x() - ud.lo) < std::fabs(m.x() - ud.hi);
            low = atLow ? base : translatedCurve(base, Vec2(-L, 0.0));
            high = atLow ? translatedCurve(base, Vec2(L, 0.0)) : base;
        } else {
            const double L = vd.length();
            const bool atLow = std::fabs(m.y() - vd.lo) < std::fabs(m.y() - vd.hi);
            low = atLow ? base : translatedCurve(base, Vec2(0.0, -L));
            high = atLow ? translatedCurve(base, Vec2(0.0, L)) : base;
        }
        const double speed = alongV ? b.y() - a.y() : b.x() - a.x();
        for (auto &loop : face.loops)
            for (Body::BuildFin &fin : loop) {
                if (fin.edge != seam.edge) continue;
                const double direction = fin.sense ? speed : -speed;
                // Loop antiorario (faccia nel verso della superficie): sul bordo sinistro (u basso) si scende in v, sul
                // destro si sale; sul bordo in basso (v basso) si va verso u crescenti, in alto al contrario.
                const bool lowSide = alongV ? ((direction < 0.0) == face.sense) : ((direction > 0.0) == face.sense);
                fin.pcurve = lowSide ? low : high;
                fin.pcurveTolerance = std::max(deviation, std::numeric_limits<double>::min());
            }
    }

    Body body;
    try {
        body = solid ? Body::build(points, edges, faces) : Body::buildSheet(points, edges, faces);
    } catch (const std::invalid_argument &failure) {
        throw std::domain_error(failure.what());
    }
    // Tolleranze: vertici dagli estremi delle curve, edge dalle facce.
    // Gli scarti degli edge dalle facce (proiezioni sulle superfici: la parte
    // lunga dei file grandi) si misurano in parallelo, poi si applicano in ordine.
    std::vector<EdgeId> edgeIds;
    for (EdgeId e : body.edges()) edgeIds.push_back(e);
    std::vector<double> deviations(edgeIds.size(), 0.0);
    std::vector<std::exception_ptr> failures(edgeIds.size());
    const Body &measured = body;
    auto *gaps = RebuildScope::gaps();
    const auto gap64 = [&](const SurfacePtr &surface, const Edge &edge, const CurvePtr<2> &trim,
                           RangeTeam *team, std::size_t owner) {
        const auto *curve = dynamic_cast<const BSplineCurve<3> *>(edge.curve.get());
        const auto *uv = dynamic_cast<const BSplineCurve<2> *>(trim.get());
        const bool cache = gaps && curve && uv && (curve->poleCount() >= 256 || uv->poleCount() >= 256)
            && dynamic_cast<const BSplineSurface *>(surface.get());
        if (cache) {
            if (const auto gap = gaps->measured64(surface, edge, trim)) return *gap;
        }
        const double gap = measurePCurve(*surface, *edge.curve, *trim, edge.range, 64, team, owner);
        if (cache && std::isfinite(gap)) {
            std::lock_guard<std::mutex> guard(gaps->mutex);
            if (gaps->entries.size() < 4096)
                gaps->entries[trim.get()] = {surface, edge.curve, trim, edge.range, gap};
        }
        return gap;
    };
    const auto measure = [&](std::size_t i, RangeTeam *team, std::size_t owner) {
        const Edge &edge = measured.edge(edgeIds[i]);
        double deviation = 0.0;
        for (FinId fin : {edge.forward, edge.backward}) {
            if (!fin.valid()) continue;
            const auto &support = measured.face(measured.finFace(fin)).surface;
            const Surface &surface = *support;
            // SP-curve data: lo scarto e' |S(p(t)) - C(t)|, senza proiezioni.
            if (const CurvePtr<2> &pcurve = measured.fin(fin).pcurve) {
                deviation = std::max(deviation, gap64(support, edge, pcurve, team, owner));
                continue;
            }
            // Campioni fitti: lo scarto di una B-spline da una superficie libera cambia tra un nodo e l'altro.
            std::vector<double> breaks = edge.curve->breakpoints(edge.range);
            if (breaks.size() < 2 || breaks.size() > 64) breaks = {edge.range.lo, edge.range.hi};
            Vec2 hint(std::numeric_limits<double>::quiet_NaN(), 0.0);
            for (std::size_t b = 0; b + 1 < breaks.size(); ++b)
                for (int k = 0; k <= 16; ++k)
                    deviation = std::max(deviation, surfaceDeviationAboveTolerance(surface,
                        edge.curve->point(breaks[b] + (breaks[b + 1] - breaks[b]) * k / 16.0), 1e-7, &hint));
        }
        deviations[i] = deviation;
    };
    std::optional<detail::PhaseTimer> measureTimer;
    measureTimer.emplace("assemblaggio: scarti degli edge");
    const unsigned threads = edgeIds.size() >= 8 ? std::min(threadCount(0), RangeTeam::maxWorkers) : 1u;
    RangeTeam::run(edgeIds.size(), threads, threads, [&](std::size_t i, RangeTeam *team, std::size_t owner) {
        try {
            measure(i, team, owner);
        } catch (...) {
            failures[i] = std::current_exception();  // si rilancia dopo, come in sequenza
        }
    }, RebuildScope::reserved());
    for (const std::exception_ptr &failure : failures)
        if (failure) std::rethrow_exception(failure);
    double worst = 0.0;
    for (std::size_t i = 0; i < edgeIds.size(); ++i) {
        const EdgeId e = edgeIds[i];
        Edge &edge = body.edge(e);
        for (const auto &[v, t] : {std::pair<VertexId, double>{body.edgeStart(e), edge.range.lo}, {body.edgeEnd(e), edge.range.hi}}) {
            const double d = distance(body.vertex(v).point, edge.curve->point(t));
            if (d > 1e-7) body.vertex(v).tolerance = std::max(body.vertex(v).tolerance, 1.01 * d);
        }
        const double deviation = deviations[i];
        if (deviation > 1e-7) {
            edge.tolerance = std::max(edge.tolerance, 1.5 * deviation);
            worst = std::max(worst, deviation);
        }
    }
    for (EdgeId e : body.edges())
        for (VertexId v : {body.edgeStart(e), body.edgeEnd(e)})
            if (body.edge(e).tolerance > 0.0) body.vertex(v).tolerance = std::max(body.vertex(v).tolerance, body.edge(e).tolerance);
    if (worst > 1e-6) note("edge tolleranti fino a " + std::to_string(worst) + " (precisione del file)");
    measureTimer.reset();
    std::optional<detail::PhaseTimer> pcurveTimer;
    pcurveTimer.emplace("assemblaggio: SP-curve");
    int missing = 0;
    {
        const detail::PhaseTimer timer("assemblaggio: SP-curve, primo calcolo");
        missing = computePCurves(body);
    }
    // Gli edge con piu' di 64 tratti si misurano sopra con pochi campioni, che
    // possono cadere tutti nei punti esatti (i nodi di una curva tracciata) e
    // non vedere lo scarto tra l'uno e l'altro: l'SP-curve si cerca allora
    // entro la risoluzione e non si trova. Per gli edge senza SP-curve lo
    // scarto si rimisura con campioni in ogni tratto e si riprova.
    if (missing > 0) {
        const detail::PhaseTimer timer("assemblaggio: SP-curve, ripieghi");
        bool raised = false;
        std::vector<EdgeId> failed;
        for (FinId f : body.fins())
            if (!body.fin(f).pcurve && std::find(failed.begin(), failed.end(), body.fin(f).edge) == failed.end()) failed.push_back(body.fin(f).edge);
        for (EdgeId e : failed) {
            Edge &edge = body.edge(e);
            std::vector<double> breaks = edge.curve->breakpoints(edge.range);
            if (breaks.size() < 2) breaks = {edge.range.lo, edge.range.hi};
            const std::size_t spans = breaks.size() - 1;
            const int perSpan = int(std::max<std::size_t>(2, std::min<std::size_t>(16, 4096 / spans)));
            double deviation = 0.0;
            for (FinId fin : {edge.forward, edge.backward}) {
                if (!fin.valid()) continue;
                const Surface &surface = *body.face(body.finFace(fin)).surface;
                // Anche nei nodi della curva: lo scarto puo' essere un picco proprio li'.
                Vec2 hint(std::numeric_limits<double>::quiet_NaN(), 0.0);
                for (std::size_t b = 0; b < spans; ++b)
                    for (int k = 0; k <= perSpan; ++k)
                        deviation = std::max(deviation, surfaceDeviationAboveTolerance(surface,
                            edge.curve->point(breaks[b] + (breaks[b + 1] - breaks[b]) * k / perSpan), 1e-7, &hint));
            }
            if (deviation > 1e-7 && 1.5 * deviation > edge.tolerance) {
                edge.tolerance = 1.5 * deviation;
                for (VertexId v : {body.edgeStart(e), body.edgeEnd(e)}) body.vertex(v).tolerance = std::max(body.vertex(v).tolerance, edge.tolerance);
                worst = std::max(worst, deviation);
                raised = true;
            }
        }
        if (raised) missing = computePCurves(body);
        // Curve che stanno sulla superficie ma la cui SP-curve non scende alla
        // risoluzione (inversioni al limite dell'arrotondamento su superfici
        // con centinaia di tratti): edge tollerante 1e-6 e un ultimo tentativo.
        if (missing > 0) {
            bool loosened = false;
            for (FinId f : body.fins())
                if (!body.fin(f).pcurve) {
                    Edge &edge = body.edge(body.fin(f).edge);
                    if (edge.tolerance < 1e-6) {
                        edge.tolerance = 1e-6;
                        loosened = true;
                    }
                }
            if (loosened) missing = computePCurves(body);
        }
    }
    if (missing > 0 && reorientSpheres(body)) missing = computePCurves(body);
    pcurveTimer.reset();
    if (missing > 0) throw std::domain_error(std::to_string(missing) + " SP-curve non calcolabili");
    if (const int aligned = alignClosedSplineSeams(body))
        note(std::to_string(aligned) + " SP-curve sulla chiusura delle B-spline allineate ai loop");
    if (const int flipped = repairFaceSenses(body))
        note(std::to_string(flipped) + " facce con il verso (same_sense) opposto ai loop: corretto");
 std::vector<CheckIssue> issues;
    {
        const detail::PhaseTimer timer("assemblaggio: controllo del corpo");
        issues = checkBody(body);
    }
    if (!issues.empty()) throw std::domain_error("corpo non valido: " + describe(issues.front().code) + " (" + issues.front().message + ")");
    bool hasCertifiedPCurve=false;
    for(const auto &face:input.faces)for(const auto &loop:face.loops)for(const auto &fin:loop) {
        cancellationPoint();hasCertifiedPCurve=hasCertifiedPCurve||fin.certifiedPCurve;
    }
    if(map || hasCertifiedPCurve) {
        AssemblyMap emitted;emitted.points.resize(input.points.size());emitted.edges.resize(input.edges.size());
        const auto vs=body.vertices();const auto es=body.edges();
        for(std::size_t i=0;i<pointIndex.size();++i)if(pointIndex[i]>=0)emitted.points[i]=vs.at(std::size_t(pointIndex[i]));
        for(std::size_t i=0;i<edgeIndex.size();++i)if(edgeIndex[i]>=0)emitted.edges[i]=es.at(std::size_t(edgeIndex[i]));
        emitted.faces=body.faces();
        if(hasCertifiedPCurve)requireSewnPCurves(input,body,emitted);
        if(map)*map=std::move(emitted);
    }
    return body;
}

namespace {

// Una SP-curve affine identifica tutto il segmento UV ereditato.
bool hasAffineUVTrace(const Curve<2> &pcurve, const Interval &range) {
    if (dynamic_cast<const Line<2> *>(&pcurve)) return true;
    const auto *spline = dynamic_cast<const BSplineCurve<2> *>(&pcurve);
    return spline && spline->degree() == 1 && spline->poleCount() == 2 && !spline->isRational()
        && range.lo >= spline->domain().lo && range.hi <= spline->domain().hi;
}

CurvePtr<2> chordIsoPCurve(const BSplineCurve<3> &spline, const BSplineSurface &carrier,
                           const Vec2 &a, const Vec2 &b, int varying) {
    const Vec3 start = carrier.point(a[0], a[1]);
    const Vec3 chord = carrier.point(b[0], b[1]) - start;
    const double squaredLength = dot(chord, chord);
    if (!(squaredLength > 0) || !std::isfinite(squaredLength)) return nullptr;
    // La proiezione dei poli sulla corda propone il parametro della
    // generatrice rettilinea con grado, pesi e nodi del bordo.
    std::vector<Vec2> poles;
    poles.reserve(spline.poles().size());
    double previousFraction = 0.0;
    for (const Vec3 &pole : spline.poles()) {
        cancellationPoint();
        const double fraction = dot(pole - start, chord) / squaredLength;
        if (!(fraction >= previousFraction && fraction <= 1.0)) return nullptr;
        previousFraction = fraction;
        Vec2 uv = a;
        uv[varying] += fraction * (b[varying] - a[varying]);
        if (!isFinite(uv)) return nullptr;
        poles.push_back(uv);
    }
    return std::make_shared<BSplineCurve<2>>(spline.degree(), spline.knots(),
                                             std::move(poles), spline.weights());
}

std::array<Vec3, 4> seamEndpointJet(const RawEdge &edge, bool reverse, bool terminal, int order) {
    const bool upper = reverse != terminal;
    std::array<Vec3, 4> jet;
    if (upper)
        edge.curve->evaluateLeft(edge.range.hi, order, jet.data());
    else
        edge.curve->evaluate(edge.range.lo, order, jet.data());
    const double step = reverse ? -edge.range.length() : edge.range.length();
    jet[1] *= step;
    if (order >= 2) jet[2] = (jet[2] * step) * step;
    if (order == 3) jet[3] = ((jet[3] * step) * step) * step;
    return jet;
}

double seamInitialSpeedRatio(const RawEdge &source, const RawEdge &target, bool reverse) {
    const double sourceSpeed = norm(seamEndpointJet(source, reverse, false, 1)[1]);
    if (!(sourceSpeed > 0.) || !std::isfinite(sourceSpeed)) return 0.;
    return norm(seamEndpointJet(target, false, false, 1)[1]) / sourceSpeed;
}

CurvePtr<2> projectiveTracePCurve(const RawEdge &source, const RawEdge &target,
                                std::vector<Vec2> poles, bool reverse) {
    // q(x) = k x / (1 - x + k x), con k proposto dal rapporto
    // delle velocita' 3D. I poli Bernstein restano invariati: ogni
    // peso riceve il fattore k^i, a meno di una scala comune.
    const double scale = seamInitialSpeedRatio(source, target, reverse);
    if (!(scale > 0) || !std::isfinite(scale)) return nullptr;
    const double first = scale > 1 ? 1 / scale : 1;
    const double last = scale > 1 ? 1 : scale;
    std::vector<double> weights{first, last};
    if (!(weights.front() > 0 && weights.back() > 0)) return nullptr;
    std::vector<double> knots{target.range.lo, target.range.lo, target.range.hi, target.range.hi};
    return std::make_shared<BSplineCurve<2>>(1, std::move(knots),
                                             std::move(poles), std::move(weights));
}

CurvePtr<2> projectiveQuadraticTracePCurve(const RawEdge &source, const RawEdge &target,
                                         const Curve<2> &pcurve, bool reverse) {
    const auto *spline = dynamic_cast<const BSplineCurve<2> *>(&pcurve);
    if (!spline || spline->degree() != 2 || !spline->isClamped()
        || source.range.lo < spline->domain().lo || source.range.hi > spline->domain().hi
        || !std::isfinite(source.range.length()) || !std::isfinite(target.range.length())) return nullptr;

    const double scale = seamInitialSpeedRatio(source, target, reverse);
    if (!(scale > 0) || !std::isfinite(scale)) return nullptr;
    const double first = scale > 1 ? 1 / scale : 1;
    const double last = scale > 1 ? 1 : scale;
    // Prima del cambio di parametro si conserva solo il tratto ereditato.
    const auto piece = restrictExchangeSpline(*spline, source.range);
    const auto &sourceKnots = piece.knots();
    std::vector<double> knots, homogeneousFactors;
    knots.reserve(sourceKnots.size());
    homogeneousFactors.reserve(sourceKnots.size());
    double previousKnot = sourceKnots[reverse ? sourceKnots.size() - 1 : 0];
    for (std::size_t i = 0; i < sourceKnots.size(); ++i) {
        cancellationPoint();
        const double knot = sourceKnots[reverse ? sourceKnots.size() - 1 - i : i];
        const double fromStart = (reverse ? source.range.hi - knot : knot - source.range.lo)
                                 / source.range.length();
        const double toEnd = (reverse ? knot - source.range.lo : source.range.hi - knot)
                             / source.range.length();
        const double inverseDenominator = first * fromStart + last * toEnd;
        if (!(inverseDenominator > 0)) return nullptr;
        const double fraction = first * fromStart / inverseDenominator;
        double mapped = target.range.lo + fraction * target.range.length();
        if (fromStart == 0) mapped = target.range.lo;
        if (toEnd == 0) mapped = target.range.hi;
        if (!std::isfinite(mapped) || (!knots.empty() && knot != previousKnot && mapped <= knots.back()))
            return nullptr;
        knots.push_back(mapped);
        homogeneousFactors.push_back(first * last / inverseDenominator);
        previousKnot = knot;
    }

    // Il blossom omogeneo moltiplica ciascun polo per il denominatore
    // proiettivo valutato nei due nodi interni del relativo supporto.
    auto poles = piece.poles();
    if (reverse) std::reverse(poles.begin(), poles.end());
    std::vector<double> weights;
    weights.reserve(poles.size());
    for (int i = 0; i < piece.poleCount(); ++i) {
        cancellationPoint();
        const double weight = piece.weight(reverse ? piece.poleCount() - 1 - i : i)
                              * homogeneousFactors[i + 1] * homogeneousFactors[i + 2];
        if (!(weight > 0) || !std::isfinite(weight) || !isFinite(poles[i])) return nullptr;
        weights.push_back(weight);
    }
    return std::make_shared<BSplineCurve<2>>(2, std::move(knots), std::move(poles), std::move(weights));
}

constexpr int maxSeamMapDegree = 6;

double seamMapBlossom(const std::vector<double> &controls, double first, double last, int lastCount) {
    std::array<double, maxSeamMapDegree + 1> work{};
    std::copy(controls.begin(), controls.end(), work.begin());
    for (int remaining = int(controls.size()) - 1; remaining > 0; --remaining) {
        const double t = remaining <= lastCount ? last : first;
        for (int j = 0; j < remaining; ++j)
            work[j] = (1. - t) * work[j] + t * work[j + 1];
    }
    return work[0];
}

CurvePtr<2> polynomialCurvedTracePCurve(const RawEdge &source, const RawEdge &target,
                                         const Curve<2> &pcurve, bool reverse, const std::vector<double> &map) {
    const auto *spline = dynamic_cast<const BSplineCurve<2> *>(&pcurve);
    if (!spline || spline->degree() != 2 || !spline->isClamped()
        || source.range.lo < spline->domain().lo || source.range.hi > spline->domain().hi
        || !std::isfinite(source.range.length()) || !std::isfinite(target.range.length())
        || map.size() < 3 || map.size() > maxSeamMapDegree + 1 || map.front() != 0. || map.back() != 1.
        || !std::all_of(map.begin(), map.end(), [](double x) { return std::isfinite(x); })
        || !std::is_sorted(map.begin(), map.end())) return nullptr;

    const int mapDegree = int(map.size()) - 1;
    const int degree = 2 * mapDegree;
    const auto cuts = spline->breakpoints(source.range);
    // The physical residual proof caps the number of poles at 100000.
    if (cuts.size() < 2 || cuts.size() - 1 > std::size_t((100000 - 1) / degree)) return nullptr;
    std::vector<BSplineCurve<2>> spans;
    double weightScale = 1.;
    const bool rational = spline->isRational();
    try {
        const auto piece = restrictExchangeSpline(*spline, source.range);
        if (rational) weightScale = *std::max_element(piece.weights().begin(), piece.weights().end());
        spans = piece.bezierSegments();
    } catch (const std::invalid_argument &) {
        return nullptr; // This candidate may be unrepresentable after knot insertion.
    }
    if (spans.size() != cuts.size() - 1) return nullptr;
    if (reverse) std::reverse(spans.begin(), spans.end());
    std::vector<double> mappedKnots(degree + 1, target.range.lo);
    std::vector<Vec2> poles;
    std::vector<double> weights;
    poles.reserve(degree * spans.size() + 1);
    if (rational) weights.reserve(poles.capacity());

    // Constant factors in the derivative cancel when normalizing each span.
    std::vector<double> differences;
    for (int i = 0; i < mapDegree; ++i) differences.push_back(map[i + 1] - map[i]);
    double start = 0.;
    for (std::size_t index = 0; index < spans.size(); ++index) {
        cancellationPoint();
        const auto &span = spans[index];
        const bool last = index + 1 == spans.size();
        double end = 1., mappedEnd = target.range.hi;
        if (!last) {
            const double offset = reverse ? source.range.hi - span.domain().lo : span.domain().hi - source.range.lo;
            const double fraction = offset / source.range.length();
            double lo = start, hi = 1.;
            for (int i = 0; i < 64; ++i) {
                const double middle = lo + .5 * (hi - lo);
                if (!(lo < middle && middle < hi)) break;
                if (seamMapBlossom(map, middle, middle, 0) < fraction) lo = middle;
                else hi = middle;
            }
            end = lo + .5 * (hi - lo);
            mappedEnd = std::fma(end, target.range.length(), target.range.lo);
            if (!(mappedEnd < target.range.hi)) return nullptr;
        }
        if (!(start < end && mappedKnots.back() < mappedEnd)) return nullptr;
        mappedKnots.insert(mappedKnots.end(), degree + int(last), mappedEnd);

        // Restrict q' by its blossom, then integrate and normalize its
        // Bernstein coefficients. This avoids subtracting nearly equal q values.
        std::array<double, maxSeamMapDegree + 1> local{};
        for (int i = 0; i < mapDegree; ++i)
            local[i + 1] = local[i] + seamMapBlossom(differences, start, end, i);
        if (!(local[mapDegree] > 0.)) return nullptr;
        for (int i = 1; i < mapDegree; ++i) local[i] /= local[mapDegree];
        local[mapDegree] = 1.;
        start = end;

        std::array<Vec3, 3> h;
        for (int i = 0; i < 3; ++i) {
            const int j = reverse ? 2 - i : i;
            const double w = span.weight(j) / weightScale;
            const auto &p = span.poles()[j];
            if (!(w > 0.) || !isFinite(p)) return nullptr;
            h[i] = Vec3(w * p.x(), w * p.y(), w);
        }
        // Combine the quadratic blossom with pairs of map controls in
        // each Bernstein product coefficient. Adjacent pieces share a pole
        // and a homogeneous weight, with a full interior knot multiplicity.
        for (int k = index ? 1 : 0; k <= degree; ++k) {
            Vec3 value;
            for (int i = std::max(0, k - mapDegree); i <= std::min(k, mapDegree); ++i) {
                const int j = k - i;
                const Vec3 a = (1. - local[i]) * h[0] + local[i] * h[1];
                const Vec3 b = (1. - local[i]) * h[1] + local[i] * h[2];
                const double factor = binomial(mapDegree, i) * binomial(mapDegree, j) / binomial(degree, k);
                value += factor * ((1. - local[j]) * a + local[j] * b);
            }
            if (!(value.z() > 0.) || !isFinite(value)) return nullptr;
            const Vec2 uv(value.x() / value.z(), value.y() / value.z());
            if (!isFinite(uv)) return nullptr;
            poles.push_back(uv);
            if (rational) weights.push_back(value.z());
        }
    }
    return std::make_shared<BSplineCurve<2>>(degree, std::move(mappedKnots), std::move(poles), std::move(weights));
}

CurvePtr<2> quadraticCurvedTracePCurve(const RawEdge &source, const RawEdge &target,
                                       const Curve<2> &pcurve, bool reverse) {
    const double middle = seamInitialSpeedRatio(source, target, reverse) / 2.;
    if (!(middle > 0.)) return nullptr;
    return polynomialCurvedTracePCurve(source, target, pcurve, reverse, {0., middle, 1.});
}

CurvePtr<2> quadraticTracePCurve(const RawEdge &source, const RawEdge &target,
                              const Vec2 &a, const Vec2 &b, bool reverse) {
    // Per la mappa di Bernstein (0, c, 1), q'(0) = 2c.
    const double middle = seamInitialSpeedRatio(source, target, reverse) / 2;
    if (!(middle > 0 && middle <= 1)) return nullptr;
    const Vec2 middlePole = a + middle * (b - a);
    if (!isFinite(middlePole)) return nullptr;
    return std::make_shared<BSplineCurve<2>>(2,
        std::vector<double>{target.range.lo, target.range.lo, target.range.lo,
                            target.range.hi, target.range.hi, target.range.hi},
        std::vector<Vec2>{a, middlePole, b});
}

std::vector<double> higherDegreeSeamMap(const RawEdge &source, const RawEdge &target,
                                        bool reverse, int degree) {
    const int startOrder = degree == 6 ? 3 : degree >= 4 ? 2 : 1;
    const int endOrder = degree >= 5 ? 2 : 1;
    const auto sourceStart = seamEndpointJet(source, reverse, false, startOrder);
    const auto targetStart = seamEndpointJet(target, false, false, startOrder);
    const auto sourceEnd = seamEndpointJet(source, reverse, true, endOrder);
    const auto targetEnd = seamEndpointJet(target, false, true, endOrder);
    const double sourceSpeed = norm(sourceStart[1]);
    const double sourceEndSpeed = norm(sourceEnd[1]);
    if (!(sourceSpeed > 0.) || !std::isfinite(sourceSpeed) ||
        !(sourceEndSpeed > 0.) || !std::isfinite(sourceEndSpeed)) return {};

    // The endpoint derivatives fix the first and last interior controls.
    const double initial = norm(targetStart[1]) / sourceSpeed;
    const double terminal = norm(targetEnd[1]) / sourceEndSpeed;
    const double first = initial / degree, last = 1. - terminal / degree;
    if (!(0. < first && first <= last && last < 1.)) return {};
    if (degree == 3) return {0., first, last, 1.};

    // T'' = S'' q'^2 + S' q''. Project onto the oriented source tangent to
    // propose q''. The whole-range physical residual checks the result.
    const auto acceleration = [](const auto &sourceJet, const auto &targetJet, double speed, double slope) {
        return dot((targetJet[2] - (sourceJet[2] * slope) * slope) / speed, sourceJet[1] / speed);
    };
    const double derivativeFactor = degree * (degree - 1);
    const double initialAcceleration = acceleration(sourceStart, targetStart, sourceSpeed, initial);
    const double second = 2. * first + initialAcceleration / derivativeFactor;
    if (!(first <= second && second <= last)) return {};
    if (degree == 4) return {0., first, second, last, 1.};

    // At x=1 the second difference is 1 - 2*c[n-1] + c[n-2].
    const double penultimate = 2. * last - 1. +
        acceleration(sourceEnd, targetEnd, sourceEndSpeed, terminal) / derivativeFactor;
    if (!(second <= penultimate && penultimate <= last)) return {};
    if (degree == 5) return {0., first, second, penultimate, last, 1.};

    // The third-order chain rule and the forward difference at zero
    // fix the central sextic control.
    const Vec3 thirdResidual = targetStart[3] - ((sourceStart[3] * initial) * initial) * initial
                              - ((3. * sourceStart[2]) * initial) * initialAcceleration;
    const double thirdDerivative = dot(thirdResidual / sourceSpeed, sourceStart[1] / sourceSpeed);
    const double middle = 3. * (second - first) + thirdDerivative / (derivativeFactor * (degree - 2));
    if (!(second <= middle && middle <= penultimate)) return {};
    return {0., first, second, middle, penultimate, last, 1.};
}

CurvePtr<2> certifiedSewnTracePCurve(const RawEdge &source, const RawEdge &target,
                                  const RawFace &face, RawFin &fin, bool reverse, double budget) {
    const auto *spline = dynamic_cast<const BSplineCurve<3> *>(target.curve.get());
    const auto *carrier = dynamic_cast<const BSplineSurface *>(face.surface.get());
    if (!spline || (spline->degree() != 3 && spline->degree() != 4 && spline->degree() != 6 &&
                    spline->degree() != 8 && spline->degree() != 10 && spline->degree() != 2 * maxSeamMapDegree)
        || !carrier || carrier->isUPeriodic() || carrier->isVPeriodic()
        || (carrier->uDegree() != 2 && carrier->uDegree() != 3)
        || (carrier->vDegree() != 2 && carrier->vDegree() != 3)) return nullptr;
    const auto certify = [&](const CurvePtr<2> &candidate) {
        if (!candidate) return false;
        const auto proof = surfaceCurveResidualBound(target.curve, face.surface, candidate,
                                                     target.range, budget, SurfaceCurveEdgeDegree::Sewing);
        if (proof.status != SurfaceCurveBoundStatus::Certified) return false;
        fin.pcurveTolerance = std::max(proof.upperBound, std::numeric_limits<double>::min());
        fin.certifiedPCurve = true;
        fin.certifiedPCurveBudget = budget;
        return true;
    };
    if (spline->degree() >= 6) {
        const auto map = higherDegreeSeamMap(source, target, reverse, spline->degree() / 2);
        if (map.empty()) return nullptr;
        const auto candidate = polynomialCurvedTracePCurve(source, target, *fin.pcurve, reverse, map);
        return certify(candidate) ? candidate : nullptr;
    }
    if (!hasAffineUVTrace(*fin.pcurve, source.range)) {
        const auto candidate = spline->degree() == 3
            ? projectiveQuadraticTracePCurve(source, target, *fin.pcurve, reverse)
            : quadraticCurvedTracePCurve(source, target, *fin.pcurve, reverse);
        return certify(candidate) ? candidate : nullptr;
    }
    const Vec2 a = fin.pcurve->point(reverse ? source.range.hi : source.range.lo);
    const Vec2 b = fin.pcurve->point(reverse ? source.range.lo : source.range.hi);
    if (!isFinite(a) || !isFinite(b) || (a[0] == b[0] && a[1] == b[1])) return nullptr;
    if (spline->degree() == 4) {
        const auto candidate = quadraticTracePCurve(source, target, a, b, reverse);
        return certify(candidate) ? candidate : nullptr;
    }
    // La proiezione sulla corda rimane una proposta per le isoparametriche.
    if (a[0] == b[0] || a[1] == b[1]) {
        const int varying = a[0] == b[0] ? 1 : 0;
        if (const auto candidate = chordIsoPCurve(*spline, *carrier, a, b, varying); certify(candidate))
            return candidate;
    }
    if (const auto candidate = projectiveTracePCurve(source, target, {a, b}, reverse); certify(candidate))
        return candidate;
    return nullptr;
}

// La fin deve usare il parametro della curva rappresentativa dopo l'unione.
// Conservare il ramo UV originale evita una nuova inversione della superficie.
CurvePtr<2> sewnPCurve(const RawEdge &source, const RawEdge &target,
                       const RawFace &face, RawFin &fin, bool reverse, double tolerance) {
    if (!fin.pcurve) return nullptr;
    if (!source.hasRange || !target.hasRange || !source.range.isFinite() || !target.range.isFinite()
        || !(source.range.length()>0) || !(target.range.length()>0)) return nullptr;
    const double original = pcurveDeviation(*face.surface, *source.curve, *fin.pcurve, source.range, 16);
    if (!std::isfinite(original)) throw std::domain_error("cucitura: SP-curve sorgente non valida");
    const double budget = original + std::max(1e-7, 10.0 * tolerance);
    if(face.surface && face.surface->type()==SurfaceType::Plane) {
        double deviation=0;
        auto pcurve=fitPCurveOnPlane(target.curve,face.surface,target.range,1e-8,budget,&deviation);
        if(pcurve) {
            // New representation, bounded by the already fixed legacy cap.
            // Neither sampled original residual nor this cap is a certificate
            // for the source fin; the proof concerns the actual target/Plane.
            fin.pcurveTolerance=deviation;
            fin.certifiedPCurve=true;
            fin.certifiedPCurveBudget=budget;
            return pcurve;
        }
    }
    if (source.curve == target.curve && !reverse) return fin.pcurve;
    const auto acceptable = [&](const CurvePtr<2> &curve) {
        const double error = pcurveDeviation(*face.surface, *target.curve, *curve, target.range, 16);
        return std::isfinite(error) && error <= budget;
    };
    // Stesso parametro, anche per copie geometricamente equivalenti.
    if (!reverse && source.range.lo == target.range.lo && source.range.hi == target.range.hi
        && acceptable(fin.pcurve)) return fin.pcurve;
    const double first = reverse ? source.range.hi : source.range.lo;
    const double slope = (reverse ? -1 : 1) * source.range.length() / target.range.length();
    CurvePtr<2> affine;
    if (const auto *spline = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get())) {
        auto knots = spline->knots(); auto poles = spline->poles(); auto weights = spline->weights();
        for (double &t : knots) t = target.range.lo + (t - first) / slope;
        if (slope < 0) {
            std::reverse(knots.begin(), knots.end()); std::reverse(poles.begin(), poles.end());
            std::reverse(weights.begin(), weights.end());
        }
        affine = std::make_shared<BSplineCurve<2>>(spline->degree(), std::move(knots), std::move(poles), std::move(weights));
    } else if (fin.pcurve->type() == CurveType::Line) {
        affine = std::make_shared<BSplineCurve<2>>(1,
            std::vector<double>{target.range.lo,target.range.lo,target.range.hi,target.range.hi},
            std::vector<Vec2>{fin.pcurve->point(first),fin.pcurve->point(first+slope*target.range.length())});
    }
    if (affine && acceptable(affine)) return affine;
    if (auto remapped = certifiedSewnTracePCurve(source, target, face, fin, reverse, budget)) return remapped;

    // Parametrizzazioni non affini: proiezione sulla curva 3D sorgente,
    // composizione con la sua SP-curve, poi verifica indipendente in 3D.
    const auto parameter = [&](double t) {
        if (t == target.range.lo) return first;
        if (t == target.range.hi) return first+slope*target.range.length();
        const Vec3 point = target.curve->point(t);
        // Per superare il controllo serve best <= limit; tutti i rami che
        // possono vincere hanno distanza <= best+1e-10 <= limit+1e-10.
        const double limit = std::max(1e-7, 10.0 * tolerance);
        const auto candidates = projectPointCandidatesWithin(*source.curve, point, source.range, limit + 1e-10);
        double best = std::numeric_limits<double>::infinity(), chosen = first;
        for (const auto &q : candidates) best = std::min(best, q.distance);
        if (best>std::max(1e-7,10.0*tolerance))
            throw std::domain_error("cucitura: bordi uniti non coincidenti nella rimappatura");
        const double expected = first+slope*(t-target.range.lo);
        double near = std::numeric_limits<double>::infinity();
        for (const auto &q : candidates)
            if (q.distance <= best+1e-10 && std::fabs(q.parameter-expected)<near) {
                chosen=q.parameter; near=std::fabs(q.parameter-expected);
            }
        if (!std::isfinite(near)) throw std::domain_error("cucitura: parametro sorgente non determinabile");
        return chosen;
    };
    auto breaks = target.curve->breakpoints(target.range);
    auto nodes = source.curve->breakpoints(source.range);
    const auto uvNodes = fin.pcurve->breakpoints(source.range);
    nodes.insert(nodes.end(),uvNodes.begin(),uvNodes.end());
    for (double t : nodes) {
        const auto q = projectPoint(*target.curve, source.curve->point(t), target.range);
        if (q.parameter>target.range.lo && q.parameter<target.range.hi) breaks.push_back(q.parameter);
    }
    std::sort(breaks.begin(),breaks.end());
    breaks.erase(std::unique(breaks.begin(),breaks.end()),breaks.end());
    double speed=1.0;
    for(int i=0;i<=16;++i) {
        const Vec2 uv=fin.pcurve->point(first+slope*target.range.length()*i/16.0);
        Vec3 d[4];face.surface->evaluate(uv.x(),uv.y(),1,d);
        speed=std::max({speed,norm(d[Surface::derivativeIndex(1,0,1)]),norm(d[Surface::derivativeIndex(0,1,1)])});
    }
    // Il fitting torna sugli stessi parametri per campioni e derivate.
    // Riusare il risultato evita nuove proiezioni globali, senza cambiare
    // parametro scelto, campionamento, tolleranza o verifica finale in 3D.
    // Cache solo di questa rimappatura, limitata e svuotabile: nessun dato
    // trattenuto nel body. Chiavi bit per bit, distinguendo anche +0 e -0.
    std::unordered_map<std::uint64_t, Vec3> samples;
    constexpr std::size_t maxSamples = 4096;
    std::size_t requests = 0, hits = 0, peak = 0;
    const auto fitted=fitCurve([&](double t) {
        cancellationPoint();
        ++requests;
        std::uint64_t key;
        static_assert(sizeof(key)==sizeof(t));
        std::memcpy(&key,&t,sizeof(key));
        const auto found=samples.find(key);
        if(found!=samples.end()){++hits;return found->second;}
        const Vec2 uv=fin.pcurve->point(parameter(t));
        const Vec3 value(uv.x(),uv.y(),0);
        if(samples.size()>=maxSamples)samples.clear();
        samples.emplace(key,value);
        peak=std::max(peak,samples.size());
        return value;
    },target.range,breaks,1e-8/speed);
    if(timingEnabled())
        std::fprintf(stderr,"[cucitura] campioni UV: %zu richieste, %zu riusi, picco %zu voci\n",requests,hits,peak);
    std::vector<Vec2> poles;for(const Vec3 &p:fitted->poles())poles.emplace_back(p.x(),p.y());
    auto result=std::make_shared<BSplineCurve<2>>(fitted->degree(),fitted->knots(),std::move(poles),fitted->weights());
    if(!acceptable(result))throw std::domain_error("cucitura: rimappatura SP-curve fuori tolleranza");
    return result;
}

} // namespace

namespace {
void mergeNearbyPoints(const RawModel &model, double tolerance, std::vector<int> &target) {
    const std::size_t n = model.points.size();
    std::vector<int> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return model.points[std::size_t(a)].x() < model.points[std::size_t(b)].x(); });
    // Celle 3D: evita la scansione quadratica dei punti con la stessa x.
    // Mantieni ordine e rappresentanti della precedente fusione greedy.
    using Cell = std::array<std::int64_t, 3>;
    struct CellHash {
        std::size_t operator()(const Cell &cell) const {
            std::size_t h = 0;
            for (std::int64_t c : cell) h ^= std::hash<std::int64_t>{}(c) + std::size_t(0x9e3779b9) + (h << 6) + (h >> 2);
            return h;
        }
    };
    std::vector<Cell> cells(n);
    bool spatial = tolerance > 0.0 && std::isfinite(tolerance);
    for (std::size_t i = 0; spatial && i < n; ++i) {
        for (int axis = 0; axis < 3; ++axis) {
            // Celle larghe 2*tolleranza lasciano margine agli arrotondamenti.
            const long double c = std::floor(static_cast<long double>(model.points[i][axis]) / (2.0L * tolerance));
            if (!std::isfinite(c) || std::fabs(c) > 0x1p50L) { spatial = false; break; }
            cells[i][std::size_t(axis)] = static_cast<std::int64_t>(c);
        }
    }
    if (spatial) {
        std::unordered_map<Cell, std::vector<int>, CellHash> buckets;
        buckets.reserve(n);
        for (std::size_t i = 0; i < n; ++i) buckets[cells[i]].push_back(int(i));
        for (int a : order) {
            if (target[std::size_t(a)] != a) continue;
            const Cell &cell = cells[std::size_t(a)];
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dz = -1; dz <= 1; ++dz) {
                        const auto found = buckets.find({cell[0] + dx, cell[1] + dy, cell[2] + dz});
                        if (found == buckets.end()) continue;
                        for (int b : found->second)
                            if (target[std::size_t(b)] == b && distance(model.points[std::size_t(a)], model.points[std::size_t(b)]) <= tolerance)
                                target[std::size_t(b)] = a;
                    }
        }
    } else {
        // Coordinate estreme o tolleranza non positiva: nessuna conversione
        // fuori intervallo, stesso percorso precedente.
        for (std::size_t i = 0; i < n; ++i) {
            const int a = order[i];
            if (target[std::size_t(a)] != a) continue;
            for (std::size_t j = i + 1; j < n; ++j) {
                const int b = order[j];
                if (model.points[std::size_t(b)].x() - model.points[std::size_t(a)].x() > tolerance) break;
                if (target[std::size_t(b)] == b && distance(model.points[std::size_t(a)], model.points[std::size_t(b)]) <= tolerance) target[std::size_t(b)] = a;
            }
        }
    }
}
} // namespace

bool sewModel(RawModel &model, double tolerance) {
    return sewModel(model, tolerance, {});
}

bool sewModel(RawModel &model, double tolerance, const std::vector<std::pair<int, int>> &pairs) {
    std::vector<int> target(model.points.size());
    std::iota(target.begin(), target.end(), 0);
    std::map<int, int> mates;
    if (!pairs.empty()) {
        const auto root = [&](int i) {
            while (target[std::size_t(i)] != i) {
                target[std::size_t(i)] = target[std::size_t(target[std::size_t(i)])];
                i = target[std::size_t(i)];
            }
            return i;
        };
        const auto join = [&](int a, int b) {
            a = root(a);
            b = root(b);
            if (distance(model.points[a], model.points[b]) > tolerance)
                throw std::domain_error("cucitura: estremi dei bordi indicati fuori tolleranza");
            target[std::size_t(std::max(a, b))] = std::min(a, b);
        };
        const auto near = [&](int a, int b) { return distance(model.points[a], model.points[b]) <= tolerance; };
        for (const auto &[first, second] : pairs) {
            cancellationPoint();
            if (first == second || !mates.emplace(first, second).second || !mates.emplace(second, first).second)
                throw std::domain_error("cucitura: coppia di bordi ambigua");
            const auto &a = model.edges.at(first), &b = model.edges.at(second);
            const bool direct = near(a.start, b.start) && near(a.end, b.end);
            const bool reverse = near(a.start, b.end) && near(a.end, b.start);
            if (direct == reverse)
                throw std::domain_error("cucitura: corrispondenza ambigua fra gli estremi dei bordi indicati");
            join(a.start, direct ? b.start : b.end);
            join(a.end, direct ? b.end : b.start);
        }
        for (int &i : target) i = root(i);
        for (std::size_t i = 0; i < target.size(); ++i)
            if (distance(model.points[i], model.points[target[i]]) > tolerance)
                throw std::domain_error("cucitura: gruppo di estremi dei bordi indicati fuori tolleranza");
    } else {
        mergeNearbyPoints(model, tolerance, target);
    }
    for (RawEdge &e : model.edges) {
        e.start = target[std::size_t(e.start)];
        e.end = target[std::size_t(e.end)];
    }
    // I lati NURBS collassati rappresentano un vertice singolare, non un
    // giunto fra facce. Fonderli (18 spicchi alla stessa punta, per esempio)
    // crea un edge con piu' di due fin. Si tolgono solo curve costanti entro
    // l'arrotondamento double: non si usa la tolleranza di cucitura per
    // cancellare bordi piccoli ma geometricamente distinti. I salti UV al
    // polo sono gia' ricostruiti da tessellazione e integrali di massa.
    std::vector<bool> collapsed(model.edges.size(), false);
    for (std::size_t k = 0; k < model.edges.size(); ++k) {
        const RawEdge &edge = model.edges[k];
        if (edge.start != edge.end || !edge.hasRange || !edge.range.isFinite()) continue;
        try {
            const auto pieces = rationalBezierPieces(*edge.curve, edge.range);
            const Vec3 point = model.points[std::size_t(edge.start)];
            const double roundoff = 32 * kMachineEpsilon * std::max(1.0, norm(point));
            bool constant = !pieces.empty();
            for (const auto &piece : pieces) for (const auto &pole : piece.poles())
                constant = constant && distance(pole, point) <= roundoff;
            collapsed[k] = constant;
        } catch (const std::domain_error &) { /* Nessuna prova sui poli: conserva il bordo. */ }
    }
    for (RawFace &face : model.faces) for (auto &loop : face.loops) {
        const auto nonCollapsed = std::count_if(loop.begin(), loop.end(), [&](const RawFin &fin) { return !collapsed[std::size_t(fin.edge)]; });
        if (nonCollapsed >= 2) loop.erase(std::remove_if(loop.begin(), loop.end(), [&](const RawFin &fin) {
            return collapsed[std::size_t(fin.edge)];
        }), loop.end());
    }
    // Edge uguali: stessi estremi e punto medio sull'altro.
    std::map<std::pair<int, int>, std::vector<int>> byEnds;
    for (std::size_t k = 0; k < model.edges.size(); ++k) {
        const RawEdge &e = model.edges[k];
        if (collapsed[k]) continue;
        byEnds[{std::min(e.start, e.end), std::max(e.start, e.end)}].push_back(int(k));
    }
    std::vector<int> edgeTarget(model.edges.size());
    std::vector<bool> reversed(model.edges.size(), false);
    for (std::size_t k = 0; k < edgeTarget.size(); ++k) edgeTarget[k] = int(k);
    // Il confronto e' geometrico: la stessa frazione di parametro puo'
    // individuare punti diversi su curve coincidenti.
    const auto rangeOf = [&](const RawEdge &e) {
        if (e.hasRange) return e.range;
        double a=projectPoint(*e.curve,model.points[std::size_t(e.start)]).parameter;
        double b=projectPoint(*e.curve,model.points[std::size_t(e.end)]).parameter;
        if(e.curve->isPeriodic() && b<=a)b+=e.curve->period();
        else if(e.start==e.end && e.curve->domain().isFinite())return e.curve->domain();
        return Interval{std::min(a,b),std::max(a,b)};
    };
    const auto matching = [&](const RawEdge &a,const Interval &ra,const RawEdge &b,const Interval &rb) {
        if(!ra.isFinite() || !rb.isFinite() || !(ra.length()>0) || !(rb.length()>0))return false;
        const double limit=10.0*tolerance;
        if(projectPoint(*b.curve,a.curve->point((ra.lo+ra.hi)/2),rb).distance>limit)return false;
        for(const auto pair : {std::pair<const RawEdge*,Interval>{&a,ra},{&b,rb}}) {
            const RawEdge &other=pair.first==&a?b:a;
            const Interval otherRange=pair.first==&a?rb:ra;
            const auto nodes=pair.first->curve->breakpoints(pair.second);
            const auto near = [&](double t) {
                const double gap=projectPoint(*other.curve,pair.first->curve->point(t),otherRange).distance;
                return std::isfinite(gap) && gap<=limit;
            };
            // Campioni uniformi aggiuntivi per campate analitiche o di grado alto.
            for(int sample=0;sample<=16;++sample)
                if(!near(pair.second.lo+pair.second.length()*sample/16.0))return false;
            for(std::size_t k=1;k<nodes.size();++k)
                for(double f : {0.0,0.25,0.5,0.75,1.0}) {
                    cancellationPoint();
                    if(!near(nodes[k-1]+f*(nodes[k]-nodes[k-1])))return false;
                }
        }
        return true;
    };
    const auto closedReversed = [&](const RawEdge &a,const Interval &ra,const RawEdge &b,const Interval &rb) {
        const auto nodes=a.curve->breakpoints(ra);
        for(std::size_t k=1;k<nodes.size();++k)for(double f : {0.17,0.37,0.71}) {
            const double t=nodes[k-1]+f*(nodes[k]-nodes[k-1]);
            const Vec3 tangent=a.curve->derivative(t);
            const auto q=projectPoint(*b.curve,a.curve->point(t),rb);
            const Vec3 other=b.curve->derivative(q.parameter);
            if(norm(tangent)>0 && norm(other)>0) {
                const double agree=dot(normalized(tangent),normalized(other));
                if(std::fabs(agree)>0.5)return agree<0;
            }
        }
        throw std::domain_error("cucitura: verso del bordo chiuso non determinabile");
    };
    // Conserva il parametro del bordo che richiederebbe la rimappatura
    // piu' costosa. Le SP-curve dense gia' valide restano inalterate;
    // si rimappano quelle piu' semplici degli altri bordi coincidenti.
    std::vector<std::size_t> remapCost(model.edges.size(), 0);
    for (const RawFace &face : model.faces)
        for (const auto &loop : face.loops)
            for (const RawFin &fin : loop)
                if (fin.pcurve) {
                    const auto *spline = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
                    remapCost[std::size_t(fin.edge)] += spline ? spline->poles().size() : 2;
                }
    for (auto &[ends, list] : byEnds)
        std::stable_sort(list.begin(), list.end(), [&](int a, int b) {
            return remapCost[std::size_t(a)] > remapCost[std::size_t(b)];
        });
    for (const auto &[ends, list] : byEnds)
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (edgeTarget[std::size_t(list[i])] != list[i]) continue;
            const RawEdge &a = model.edges[std::size_t(list[i])];
            const Interval ra=rangeOf(a);
            for (std::size_t j = i + 1; j < list.size(); ++j) {
                if (edgeTarget[std::size_t(list[j])] != list[j]) continue;
                const auto mate = mates.find(list[i]);
                if (!mates.empty() && (mate == mates.end() || mate->second != list[j])) continue;
                const RawEdge &b = model.edges[std::size_t(list[j])];
                const Interval rb=rangeOf(b);
                if (!matching(a,ra,b,rb)) continue;
                edgeTarget[std::size_t(list[j])] = list[i];
                reversed[std::size_t(list[j])] = a.start!=a.end ? a.start!=b.start : closedReversed(a,ra,b,rb);
            }
        }
    for (const auto &[first, second] : pairs)
        if (edgeTarget[std::size_t(first)] != edgeTarget[std::size_t(second)])
            throw std::domain_error("cucitura: i bordi indicati non coincidono");
    for (RawFace &face : model.faces)
        for (auto &loop : face.loops)
            for (RawFin &fin : loop) {
                const int oldEdge = fin.edge, newEdge = edgeTarget[std::size_t(oldEdge)];
                if (oldEdge != newEdge && fin.pcurve)
                    fin.pcurve = sewnPCurve(model.edges[std::size_t(oldEdge)], model.edges[std::size_t(newEdge)],
                                            face, fin, reversed[std::size_t(oldEdge)], tolerance);
                if (reversed[std::size_t(oldEdge)]) fin.sense = !fin.sense;
                fin.edge = newEdge;
            }
    // Versi coerenti: le due facce di un edge lo percorrono in versi opposti.
    std::map<int, std::vector<std::pair<std::size_t, bool>>> finsOf;  // edge -> (faccia, verso)
    for (std::size_t f = 0; f < model.faces.size(); ++f)
        for (const auto &loop : model.faces[f].loops)
            for (const RawFin &fin : loop) finsOf[fin.edge].push_back({f, fin.sense});
    std::vector<int> state(model.faces.size(), 0);  // 0 da vedere, 1 com'e', -1 da girare
    for (std::size_t seed = 0; seed < model.faces.size(); ++seed) {
        if (state[seed]) continue;
        state[seed] = 1;
        std::vector<std::size_t> queue{seed};
        while (!queue.empty()) {
            const std::size_t f = queue.back();
            queue.pop_back();
            for (const auto &loop : model.faces[f].loops)
                for (const RawFin &fin : loop) {
                    const auto &list = finsOf[fin.edge];
                    if (list.size() != 2) continue;
                    const auto &other = list[0].first == f && list[0].second == fin.sense ? list[1] : list[0];
                    if (other.first == f) continue;
                    // Stesso verso effettivo: l'altra faccia va girata rispetto a questa.
                    const bool mine = (state[f] > 0) == fin.sense, theirs = other.second;
                    const int wanted = mine == theirs ? -1 : 1;
                    if (!state[other.first]) {
                        state[other.first] = wanted;
                        queue.push_back(other.first);
                    }
                }
        }
    }
    for (std::size_t f = 0; f < model.faces.size(); ++f) {
        if (state[f] >= 0) continue;
        RawFace &face = model.faces[f];
        face.sense = !face.sense;
        for (auto &loop : face.loops) {
            std::reverse(loop.begin(), loop.end());
            for (RawFin &fin : loop) fin.sense = !fin.sense;
        }
    }
    bool closed = true;
    for (const auto &[edge, list] : finsOf) closed = closed && list.size() == 2;
    return closed;
}

}

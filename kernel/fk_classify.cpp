#include "fk_cap_offset.h"
#include "fk_classify.h"
#include "fk_bezier_range.h"
#include "fk_classify_uv.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include "fk_cancel.h"

#include "fk_curve_algo.h"
#include "fk_curve_ops.h"
#include "fk_curve_surface.h"
#include "fk_nurbs.h"
#include "fk_pcurve.h"
#include "fk_profile.h"
#include "fk_surface_algo.h"

namespace ForgeCad::Kernel {

double distanceToFaceBoundary(const Body &body, FaceId face, const Vec3 &point) {
    double best = 1e300;
    for (LoopId l : body.face(face).loops)
        for (FinId f : body.finCycle(l)) {
            const Edge &edge = body.edge(body.fin(f).edge);
            best = std::min(best, projectPoint(*edge.curve, point, edge.range).distance);
        }
    return best;
}

namespace {
bool degenerateAt(const Surface &surface, double v);
}

namespace {
bool conservativeBoundary(const Curve<3> &curve, const Interval &range) {
    switch(curve.type()) {
    case CurveType::Line: case CurveType::Circle: case CurveType::Ellipse:return true;
    case CurveType::BSpline:return range.lo>=curve.domain().lo && range.hi<=curve.domain().hi;
    case CurveType::Trimmed:return conservativeBoundary(*static_cast<const TrimmedCurve<3> &>(curve).basis(),range);
    case CurveType::Transformed:return conservativeBoundary(*static_cast<const TransformedCurve &>(curve).basis(),range);
    default:return false;
    }
}
bool conservativeBoundary(const Curve<2> &curve, const Interval &range) {
    switch (curve.type()) {
    case CurveType::Line: case CurveType::Circle: case CurveType::Ellipse: return true;
    case CurveType::BSpline: return range.lo >= curve.domain().lo && range.hi <= curve.domain().hi;
    case CurveType::Trimmed:
        return conservativeBoundary(*static_cast<const TrimmedCurve<2> &>(curve).basis(), range);
    default: return false;
    }
}
// Al medesimo vertice topologico le due SP-curve possono avere immagini
// distinte, anche a cavallo della cucitura. Una semiretta fra le due perde
// un attraversamento o lo conta due volte. Escludi solo l'intervallo
// effettivo, su ogni tentativo, senza modificare il contorno.
struct VertexInterval {
    int axis;
    double start, width;
};
using VertexIntervals = std::pmr::vector<VertexInterval>;
void collectIntervals(const Body &body, LoopId loop, const Surface &surface,
                      const std::vector<LoopPoleWalk> &walks, VertexIntervals &out) {
    if (!surface.isUPeriodic() && !surface.isVPeriodic()) return;
    // Il cilindro finito richiede già entrambi gli attraversamenti.
    // Conserva quel criterio anche se tutte le semirette disponibili
    // passano fra gli estremi di un bordo tollerante.
    if (surface.type() == SurfaceType::Cylinder) return;
    std::size_t i = 0;
    for (FinId id : body.finCycle(loop)) {
        const auto &fin = body.fin(id), &prev = body.fin(fin.previous);
        const auto index = i++;
        if (!fin.pcurve || !prev.pcurve) continue;
        // Ai poli il salto in U rappresenta un cammino intenzionale.
        if (std::any_of(walks.begin(), walks.end(), [index](const LoopPoleWalk &w) {
                return w.nextFin == index;
            })) continue;
        const auto &a = body.edge(prev.edge).range, &b = body.edge(fin.edge).range;
        const Vec2 p = prev.pcurve->point(prev.sense ? a.hi : a.lo);
        const Vec2 q = fin.pcurve->point(fin.sense ? b.lo : b.hi);
        for (int axis : {0, 1}) {
            if (!(axis ? surface.isVPeriodic() : surface.isUPeriodic())) continue;
            const double period = axis ? surface.vPeriod() : surface.uPeriod();
            const double delta = std::remainder(q[axis] - p[axis], period);
            if (delta != 0.) out.push_back({axis, delta > 0. ? p[axis] : q[axis], std::abs(delta)});
        }
    }
}

struct PreparedFace {
    VertexIntervals intervals;
    std::pmr::vector<FinId> fins;
    std::pmr::vector<LoopPoleWalk> walks;
    std::pmr::vector<std::pair<EdgeId, Box>> boundaries;
    // Stesso ordine di fins, indipendente dagli ID e dagli slot cancellati.
    // Nessuna voce limits sui supporti aperti. Gli inviluppi esistono solo
    // per le spline e sono visitati in ordine con un cursore locale al raggio.
    std::pmr::vector<std::pair<Vec2, Vec2>> limits;
    struct SplineHull {
        std::size_t position;
        Vec2 lo{1e300, 1e300}, hi{-1e300, -1e300};
        double weightRatio = 1;
    };
    std::pmr::vector<SplineHull> splineHulls;

    PreparedFace(const Body &body, FaceId face, double tolerance,
                 std::pmr::memory_resource *memory = std::pmr::new_delete_resource())
        : intervals(memory), fins(memory), walks(memory), boundaries(memory), limits(memory), splineHulls(memory) {
        const auto &surface = body.face(face).surface;
        const bool periodic = surface && (surface->isUPeriodic() || surface->isVPeriodic());
        std::size_t splineCount = 0;
        for (auto loop : body.face(face).loops) {
            const auto more = loopPoleWalks(body, loop, tolerance);
            if (periodic) collectIntervals(body, loop, *surface, more, intervals);
            walks.insert(walks.end(), more.begin(), more.end());
            for (auto id : body.finCycle(loop)) {
                cancellationPoint();
                fins.push_back(id);
                const auto &curve = body.fin(id).pcurve;
                if (curve && curve->type() == CurveType::BSpline) ++splineCount;
            }
        }
        boundaries.reserve(fins.size());
        if (periodic) limits.resize(fins.size());
        splineHulls.reserve(splineCount);
        for (std::size_t pos = 0; pos < fins.size(); ++pos) {
            cancellationPoint();
            const auto &fin = body.fin(fins[pos]);
            const auto &edge = body.edge(fin.edge);
            Box box{{-1e300,-1e300,-1e300},{1e300,1e300,1e300}};
            if (conservativeBoundary(*edge.curve, edge.range)) {
                box = curveBox(*edge.curve, edge.range);
                const double magnitude = std::max({1., norm(box.lo), norm(box.hi)});
                box = box.padded(tolerance + 64 * std::numeric_limits<double>::epsilon() * magnitude);
            } // Curve generiche: nessuna esclusione da un box solo campionato.
            boundaries.emplace_back(fin.edge, box);
            if (!fin.pcurve) continue; // il controllo resta nella classificazione
            // Le copie traslate servono solo sulle superfici periodiche.
            if (periodic) {
                Vec2 lo(1e300, 1e300), hi(-1e300, -1e300);
                for (int i = 0; i <= 32; ++i) {
                    const auto point = fin.pcurve->point(edge.range.lo + edge.range.length() * i / 32.0);
                    for (int axis = 0; axis < 2; ++axis) {
                        lo[axis] = std::min(lo[axis], point[axis]);
                        hi[axis] = std::max(hi[axis], point[axis]);
                    }
                }
                limits[pos] = {lo, hi};
            }
            if (fin.pcurve->type() == CurveType::BSpline) {
                const auto &spline = static_cast<const BSplineCurve<2> &>(*fin.pcurve);
                SplineHull hull{pos};
                double minWeight = 1e300, maxWeight = 0;
                for (int i = 0; i < spline.poleCount(); ++i) {
                    for (int axis = 0; axis < 2; ++axis) {
                        hull.lo[axis] = std::min(hull.lo[axis], spline.poles()[i][axis]);
                        hull.hi[axis] = std::max(hull.hi[axis], spline.poles()[i][axis]);
                    }
                    minWeight = std::min(minWeight, spline.weight(i));
                    maxWeight = std::max(maxWeight, spline.weight(i));
                }
                hull.weightRatio = maxWeight / minWeight;
                splineHulls.push_back(hull);
            }
        }
    }
};
PointLocation classifyFacePoint(const Body &body, FaceId faceId, const Vec3 &point, double tolerance, const PreparedFace *prepared, const Vec2 *knownParameters = nullptr) {
    const Face &face = body.face(faceId);
    const Surface &surface = *face.surface;
    if (prepared) {
        for (const auto &boundary : prepared->boundaries) {
            // Il box e' conservativo: evita soltanto proiezioni sicuramente
            // lontane. Sui candidati rimane la stessa curva esatta e tolleranza.
            const auto &box = boundary.second;
            if (point.x()<box.lo.x() || point.x()>box.hi.x() || point.y()<box.lo.y() || point.y()>box.hi.y() || point.z()<box.lo.z() || point.z()>box.hi.z()) continue;
            const auto &edge = body.edge(boundary.first);
            if (curveWithin(*edge.curve, point, edge.range, tolerance)) return PointLocation::Boundary;
        }
    } else if (distanceToFaceBoundary(body, faceId, point) <= tolerance) return PointLocation::Boundary;

    // Le SP-curve approssimate possono superare di poco il dominio del
    // carrier pur descrivendo un punto sul bordo entro il budget fisico.
    // Il controllo del bordo precede quindi quello dei parametri: la sola
    // uscita da [uMin,uMax] non rende esterno un contatto valido.
    if (knownParameters && ((!surface.isUPeriodic() && !surface.uDomain().contains(knownParameters->x()))
        || (!surface.isVPeriodic() && !surface.vDomain().contains(knownParameters->y()))))
        return PointLocation::Outside;

    std::pmr::vector<FinId> localFins(std::pmr::new_delete_resource());
    if (!prepared) for (LoopId l : face.loops)
        for (FinId f : body.finCycle(l)) localFins.push_back(f);
    const auto &fins = prepared ? prepared->fins : localFins;
    if (fins.empty()) return PointLocation::Inside;  // faccia senza bordo

    const SurfaceProjection projection = knownParameters ? SurfaceProjection{knownParameters->x(), knownParameters->y(), point, 0.0} : projectPoint(surface, point);
    const double periods[2] = {surface.isUPeriodic() ? surface.uPeriod() : 0.0, surface.isVPeriodic() ? surface.vPeriod() : 0.0};
    // Cammini dei loop lungo le linee dei poli (tratti orizzontali in (u, v)).
    std::pmr::vector<LoopPoleWalk> localWalks(std::pmr::new_delete_resource());
    VertexIntervals localIntervals(std::pmr::new_delete_resource());
    if (!prepared) for (LoopId l : face.loops) {
        const std::vector<LoopPoleWalk> more = loopPoleWalks(body, l, tolerance);
        collectIntervals(body, l, surface, more, localIntervals);
        localWalks.insert(localWalks.end(), more.begin(), more.end());
    }
    const auto &walks = prepared ? prepared->walks : localWalks;
    // Vertice del cono: la faccia sta su una falda sola (dalla parte dei suoi
    // loop); un punto sull'altra falda e' fuori.
    if (surface.type() == SurfaceType::Cone) {
        const double apex = surfacePoles(surface).front().v;
        double side = 0.0;
        for (FinId f : fins) {
            const Edge &edge = body.edge(body.fin(f).edge);
            if (!body.fin(f).pcurve) continue;
            const double v = body.fin(f).pcurve->point(0.5 * (edge.range.lo + edge.range.hi))[1];
            if (std::fabs(v - apex) > std::fabs(side)) side = v - apex;
        }
        if (side * (projection.v - apex) < 0.0) return PointLocation::Outside;
    }
    Vec3 d[4];
    surface.evaluate(projection.u, projection.v, 1, d);
    const double steps[2] = {0.1 * tolerance / std::max(norm(d[Surface::derivativeIndex(1, 0, 1)]), 1e-300),
                             0.1 * tolerance / std::max(norm(d[Surface::derivativeIndex(0, 1, 1)]), 1e-300)};
    const double faceSign = face.sense ? 1.0 : -1.0;
    const bool planarTrim = surface.type() == SurfaceType::Plane;

    // Semiretta lungo la coordinata `along` (1: verticale, v varia; 0:
    // orizzontale) dal punto (spostato di poco nell'altra coordinata se passa
    // per un vertice o e' tangente a una SP-curve). Nelle direzioni
    // periodiche fa il giro. Risultato: 1 dentro, 0 fuori, -1 nessun
    // attraversamento, -2 configurazione degenere.
    auto cast = [&](int along, int attempt) {
        const int across = 1 - along;
        Vec2 uv(projection.u, projection.v);
        uv[across] += steps[across] * (attempt % 2 ? -1.0 : 1.0) * ((attempt + 1) / 2);
        const double c = uv[across], position = uv[along];
        const double period = periods[across], periodAlong = periods[along];
        if (period > 0.) {
            for (const auto &span : prepared ? prepared->intervals : localIntervals) {
                if (span.axis != across) continue;
                const double t = std::remainder(c - span.start, period);
                if (t >= 0. && t <= span.width) return -2;
            }
        }
        double above = 1e300, below = -1e300;
        int aboveOrientation = 0, belowOrientation = 0;
        bool insidePlanarTrim = false;
        Vec2 normal;
        normal[across] = 1.0;
        std::size_t nextHull = 0;
        for (std::size_t pos = 0; pos < fins.size(); ++pos) {
            const FinId f = fins[pos];
            const Fin &fin = body.fin(f);
            const Edge &edge = body.edge(fin.edge);
            if (!fin.pcurve) throw std::logic_error("classifyPointOnFace: fin senza SP-curve");
            const Curve<2> &pcurve = *fin.pcurve;
            const Curve<2> *basis = &pcurve;
            while (const auto *trimmed = dynamic_cast<const TrimmedCurve<2> *>(basis))
                basis = trimmed->basis().get();
            const auto *spline = dynamic_cast<const BSplineCurve<2> *>(basis);
            int kLo = 0, kHi = 0;
            if (period > 0.0) {
                double lo = 1e300, hi = -1e300;
                if (prepared) {
                    const auto &limits = prepared->limits[pos];
                    lo = limits.first[across]; hi = limits.second[across];
                } else for (int i = 0; i <= 32; ++i) {
                    const double value = pcurve.point(edge.range.lo + edge.range.length() * i / 32.0)[across];
                    lo = std::min(lo, value);
                    hi = std::max(hi, value);
                }
                kLo = int(std::floor((lo - c) / period)) - 1;
                kHi = int(std::ceil((hi - c) / period)) + 1;
            }
            const PreparedFace::SplineHull *hull = nullptr;
            if (prepared && nextHull < prepared->splineHulls.size() && prepared->splineHulls[nextHull].position == pos)
                hull = &prepared->splineHulls[nextHull++];
            for (int k = kLo; k <= kHi; ++k) {
                const double offset = c + k * period, tol = 1e-14 * (1.0 + std::fabs(c));
                if (hull) {
                    // Stesso filtro iniziale di planeRoots, con la proiezione
                    // dei poli gia' preparata sui due assi UV.
                    const double magnitude = std::max({std::fabs(offset), std::fabs(hull->lo[across]), std::fabs(hull->hi[across])});
                    const double margin = std::max(tol, .1 * tol * hull->weightRatio) + 64 * std::numeric_limits<double>::epsilon() * magnitude;
                    if (hull->lo[across] - offset > margin || hull->hi[across] - offset < -margin) continue;
                }
                // In due carte periodiche lo stesso vertice può differire di
                // qualche ulp. Evita che il raggio passi tra le due immagini
                // senza toccare nessun estremo. Usa il passo già previsto.
                if (period > 0. && attempt == 0 &&
                    (std::abs(pcurve.point(edge.range.lo)[across]-offset) < steps[across] ||
                     std::abs(pcurve.point(edge.range.hi)[across]-offset) < steps[across])) return -2;
                const PlaneRoots<2> roots = planeRoots<2>(pcurve, edge.range, normal, offset, tol);
                if (!roots.coincident.empty()) return -2;
                for (double t : roots.parameters) {
                    const double margin = 1e-11 * std::max(1.0, edge.range.length());
                    if (t - edge.range.lo <= margin || edge.range.hi - t <= margin) return -2;
                    Vec2 p[2];
                    pcurve.evaluate(t, 1, p);
                    if (std::fabs(p[1][across]) <= 1e-9 * norm(p[1])) return -2;
                    const int direction = p[1][across] > 0.0 ? 1 : -1;
                    if (spline && std::binary_search(spline->knots().begin(), spline->knots().end(), t)) {
                        // Un nodo C0 puo' toccare il raggio con due derivate
                        // non nulle. Come ai vertici del loop, si riprova
                        // quando manca un attraversamento trasversale.
                        Vec2 left[2];
                        spline->evaluateLeft(t, 1, left);
                        if (!(direction * left[1][across] > 1e-9 * norm(left[1]))) return -2;
                    }
                    const double value = p[0][along];
                    if (planarTrim) {
                        // Nel piano il ritaglio è limitato. Mantieni entrambi gli
                        // attraversamenti quando due bordi tangenti si arrotondano
                        // alla stessa quota dopo lo spostamento della semiretta.
                        if (value > position) insidePlanarTrim = !insidePlanarTrim;
                        continue;
                    }
                    // +1: il dominio sta dalla parte delle quote maggiori lungo la semiretta.
                    const int orientation = direction * (fin.sense ? 1 : -1) * int(faceSign) * (along == 1 ? 1 : -1);
                    if (periodAlong > 0.0) {
                        double up = value + periodAlong * std::ceil((position - value) / periodAlong);
                        if (up <= position) up += periodAlong;
                        if (up < above) {
                            above = up;
                            aboveOrientation = orientation;
                        }
                        if (up - periodAlong > below) {
                            below = up - periodAlong;
                            belowOrientation = orientation;
                        }
                    } else if (value > position && value < above) {
                        above = value;
                        aboveOrientation = orientation;
                    } else if (value <= position && value > below) {
                        below = value;
                        belowOrientation = orientation;
                    }
                }
            }
        }
        if (planarTrim) return insidePlanarTrim ? 1 : 0;
        // Cammini lungo i poli: tratti a v costante, solo per la semiretta verticale.
        if (along == 1)
            for (const LoopPoleWalk &walk : walks) {
                if (walk.from == walk.to) continue;
                const double lo = std::min(walk.from, walk.to), hi = std::max(walk.from, walk.to);
                for (int k = int(std::floor((lo - c) / period)) - 1; period > 0.0 && k <= int(std::ceil((hi - c) / period)) + 1; ++k) {
                    const double at = c + k * period;
                    if (std::fabs(at - lo) <= 1e-12 || std::fabs(at - hi) <= 1e-12) return -2;
                    if (!(at > lo && at < hi)) continue;
                    const int orientation = (walk.to > walk.from ? 1 : -1) * int(faceSign);
                    if (walk.v > position && walk.v < above) {
                        above = walk.v;
                        aboveOrientation = orientation;
                    } else if (walk.v <= position && walk.v > below) {
                        below = walk.v;
                        belowOrientation = orientation;
                    }
                }
            }
        // Una pezza cilindrica finita non ha poli. Per ogni generatrice
        // interna devono esserci un ingresso e un'uscita dal dominio.
        if (surface.type() == SurfaceType::Cylinder && (!aboveOrientation || !belowOrientation)) return 0;
        if (aboveOrientation != 0) return aboveOrientation < 0 ? 1 : 0;
        if (belowOrientation != 0) return belowOrientation > 0 ? 1 : 0;
        return -1;
    };
    bool degenerate = false;
    for (int along : {1, 0}) {
        // La semiretta orizzontale serve solo sul toro (loop avvolti in v).
        if (along == 0 && !surface.isVPeriodic()) break;
        degenerate = false;
        for (int attempt = 0; attempt < 12; ++attempt) {
            const int result = cast(along, attempt);
            if (result == -2) {
                degenerate = true;
                continue;
            }
            if (result >= 0) return result == 1 ? PointLocation::Inside : PointLocation::Outside;
            degenerate = false;
            break;  // nessun attraversamento: si prova l'altra direzione
        }
    }
    if (degenerate) throw std::domain_error("classifyPointOnFace: configurazione degenere");
    // Nessun loop incontrato: su una superficie chiusa (sfera, toro) la
    // faccia e' "tutto meno i fori" se i suoi loop sono fori (area negativa
    // nel verso della faccia), altrimenti il punto e' fuori.
    const Interval vDomain = surface.vDomain();
    const bool closed = surface.isUPeriodic() && (surface.isVPeriodic() || (vDomain.isFinite() && degenerateAt(surface, vDomain.lo) && degenerateAt(surface, vDomain.hi)));
    if (!closed) return PointLocation::Outside;
    // Le SP-curve di un loop possono stare in periodi diversi (ognuna parte
    // nel dominio di base): si attacca ogni fin alla precedente spostandola di
    // periodi interi. Un loop che cosi' si chiude ha l'area del poligono; uno
    // avvolto (non si chiude) somma i suoi tratti come sono.
    double area = 0.0;
    for (LoopId l : face.loops) {
        std::vector<Vec2> polygon;
        double open = 0.0;
        for (FinId f : body.finCycle(l)) {
            const Fin &fin = body.fin(f);
            const Edge &edge = body.edge(fin.edge);
            std::vector<Vec2> points;
            for (int i = 0; i <= 16; ++i) {
                const double fraction = double(fin.sense ? i : 16 - i) / 16.0;
                points.push_back(fin.pcurve->point(edge.range.lo + edge.range.length() * fraction));
            }
            for (std::size_t i = 0; i + 1 < points.size(); ++i) open += cross(points[i], points[i + 1]);
            Vec2 shift;
            if (!polygon.empty())
                for (int k = 0; k < 2; ++k)
                    if (periods[k] > 0.0) shift[k] = periods[k] * std::round((polygon.back()[k] - points.front()[k]) / periods[k]);
            for (std::size_t i = polygon.empty() ? 0 : 1; i < points.size(); ++i) polygon.push_back(points[i] + shift);
        }
        if (polygon.size() < 2) continue;
        bool closes = true;
        for (int k = 0; k < 2; ++k)
            closes = closes && !(periods[k] > 0.0 && std::fabs(polygon.back()[k] - polygon.front()[k]) > 0.5 * periods[k]);
        if (!closes) {
            area += open;
            continue;
        }
        for (std::size_t i = 0; i < polygon.size(); ++i) area += cross(polygon[i], polygon[(i + 1) % polygon.size()]);
    }
    return area * faceSign < 0.0 ? PointLocation::Inside : PointLocation::Outside;
}

} // namespace

PointLocation classifyPointOnFace(const Body &body, FaceId face, const Vec3 &point, double tolerance) {
    return classifyFacePoint(body, face, point, tolerance, nullptr);
}

struct FaceClassifier::Data {
    const Body &body;
    FaceId face;
    double tolerance;
    PreparedFace prepared;
    Data(const Body &b, FaceId f, double t, std::pmr::memory_resource *memory = std::pmr::new_delete_resource())
        : body(b), face(f), tolerance(t), prepared(b, f, t, memory) {}
};
FaceClassifier::FaceClassifier(const Body &body, FaceId face, double tolerance)
    :data_(std::make_shared<const Data>(body,face,tolerance)){}
FaceClassifier::FaceClassifier(const Body &body, FaceId face, double tolerance, std::pmr::memory_resource &memory)
    : data_(std::allocate_shared<Data>(std::pmr::polymorphic_allocator<Data>(&memory), body, face, tolerance, &memory)) {}
PointLocation FaceClassifier::classify(const Vec3 &point) const {
    return classifyFacePoint(data_->body,data_->face,point,data_->tolerance,&data_->prepared);
}

struct FaceParameterClassifier::Data {
    const Body &body;FaceId face;double tolerance;PreparedFace prepared;
    Data(const Body &b,FaceId f,double t):body(b),face(f),tolerance(t),prepared(b,f,t){}
};
FaceParameterClassifier::FaceParameterClassifier(const Body &body,FaceId face,double tolerance)
    :data_(std::make_shared<const Data>(body,face,tolerance)){}
PointLocation FaceParameterClassifier::classify(const Vec2 &uv) const {
    const auto &surface=*data_->body.face(data_->face).surface;
    if (!isFinite(uv)) return PointLocation::Outside;
    const Vec3 point = surface.point(uv.x(), uv.y());
    if (!isFinite(point)) return PointLocation::Outside;
    return classifyFacePoint(data_->body,data_->face,point,data_->tolerance,&data_->prepared,&uv);
}

namespace {

bool degenerateAt(const Surface &surface, double v) {
    try {
        for (double u : {0.3, 2.1, 4.4}) {
            Vec3 d[4];
            surface.evaluate(u, v, 1, d);
            if (norm(d[Surface::derivativeIndex(1, 0, 1)]) > 1e-9 * (1.0 + norm(d[0]))) return false;
        }
        return true;
    } catch (const std::exception &) {
        return false;
    }
}

}

namespace {
Box splineWindowBox(const BSplineSurface &surface,const Interval &u,const Interval &v) {
    // Se la finestra tocca tutte le campate di una grande superficie,
    // basta l'inviluppo dei poli originali (pesi positivi). Non costruire
    // centinaia di migliaia di pezze per ottenere un box conservativo.
    const int nu = surface.uPoleCount(), nv = surface.vPoleCount();
    if (std::size_t(nu) * nv >= 16384 && !surface.isUPeriodic() && !surface.isVPeriodic()
        && u.lo < surface.uKnots()[surface.uDegree() + 1] && u.hi > surface.uKnots()[nu - 1]
        && v.lo < surface.vKnots()[surface.vDegree() + 1] && v.hi > surface.vKnots()[nv - 1]) {
        Box hull;
        for (int i = 0; i < nu; ++i) {
            cancellationPoint();
            for (int j = 0; j < nv; ++j) hull.add(surface.pole(i, j));
        }
        return hull.padded(512 * kMachineEpsilon * std::max({1., norm(hull.lo), norm(hull.hi)}));
    }
    cancellationPoint();
    const auto tree = surface.cachedPatchTree();
    // L'albero appartiene alla decomposizione immutabile. Un supporto
    // sostituito ha un altro albero anche se rioccupa lo stesso indirizzo.
    // Nessun arrotondamento della finestra e nessuna B-Rep trattenuta.
    struct Window {
        std::weak_ptr<const BSplineSurface::PatchTree> tree;
        Interval u, v;
        Box box;
    };
    static thread_local std::array<Window, 64> recent;
    static thread_local unsigned next = 0;
    for (const auto &w : recent)
        if (w.u.lo == u.lo && w.u.hi == u.hi && w.v.lo == v.lo && w.v.hi == v.hi && w.tree.lock() == tree)
            return w.box;
    const auto patches = surface.cachedBezierPatches();
    Box result;
    const auto overlaps=[&](const Interval &a,const Interval &b){
        const double roundoff=64*kMachineEpsilon*std::max({1.,std::fabs(a.lo),std::fabs(a.hi),std::fabs(b.lo),std::fabs(b.hi)});
        return a.hi+roundoff>=b.lo&&b.hi+roundoff>=a.lo;
    };
    const auto contains=[&](const Interval &a,const Interval &b){return a.lo<=b.lo&&a.hi>=b.hi;};
    std::function<void(const BSplineSurface &,int)> clip=[&](const BSplineSurface &patch,int depth) {
        cancellationPoint();const auto pu=patch.uDomain(),pv=patch.vDomain();
        if(!overlaps(pu,u)||!overlaps(pv,v))return;
        const bool cutU=!contains(u,pu),cutV=!contains(v,pv);
        if((!cutU&&!cutV)||depth>=12){result.add(patchBox(patch));return;}
        const bool alongU=cutU&&(!cutV||pu.length()/std::max(u.length(),1e-15)>=pv.length()/std::max(v.length(),1e-15));
        const auto halves=splitPatch(patch,alongU);clip(halves.first,depth+1);clip(halves.second,depth+1);
    };
    std::vector<int> pending;if(!tree->nodes.empty())pending.push_back(0);
    while(!pending.empty()) {
        cancellationPoint();const auto &node=tree->nodes[std::size_t(pending.back())];pending.pop_back();
        if(!overlaps(node.u,u)||!overlaps(node.v,v))continue;
        if(contains(u,node.u)&&contains(v,node.v)){result.add(Box{node.lo,node.hi});continue;}
        if(node.leaf>=0)clip((*patches)[std::size_t(node.leaf)],0);
        else {pending.push_back(node.first);pending.push_back(node.second);}
    }
    if (!result.isEmpty()) {
        result = result.padded(512*kMachineEpsilon*std::max({1.,norm(result.lo),norm(result.hi)}));
        recent[next++ % recent.size()] = {tree, u, v, result};
    }
    return result;
}
}
Vec3 shellBoundaryPoint(const Body &body, ShellId shell) {
    for (FaceId f : body.shell(shell).faces) {
        const Face &face = body.face(f);
        for (LoopId l : face.loops) {
            const Loop &loop = body.loop(l);
            if (loop.isolatedVertex.valid()) return body.vertex(loop.isolatedVertex).point;
            if (loop.first.valid()) return body.vertex(body.fin(loop.first).vertex).point;
        }
        if (face.loops.empty()) {
            const Interval u = face.surface->uDomain(), v = face.surface->vDomain();
            if (u.isFinite() && v.isFinite())
                return face.surface->point(u.lo + 0.5 * u.length(), v.lo + 0.5 * v.length());
        }
    }
    throw std::domain_error("shell senza punto di riferimento finito");
}

std::optional<Box> conservativePCurveBox(const CurvePtr<2> &curve, const Interval &range) {
    if (!curve || !range.isFinite() || !conservativeBoundary(*curve, range)) return std::nullopt;
    try {
        // Il piano XY ha coordinate identiche alla curva UV. Conserva la
        // decomposizione della spline sorgente anche nei rifili successivi.
        const Curve<2> *base = curve.get();
        while (base->type() == CurveType::Trimmed)
            base = static_cast<const TrimmedCurve<2> &>(*base).basis().get();
        Box box;
        if (base->type() == CurveType::BSpline && range.lo < range.hi) {
            const auto &spline = static_cast<const BSplineCurve<2> &>(*base);
            const auto add = [&](const BSplineCurve<2> &part) {
                for (const auto &p : part.poles()) box.add(Vec3(p.x(), p.y(), 0.));
            };
            const auto domain = spline.domain();
            if (range.lo == domain.lo && range.hi == domain.hi) add(spline);
            else detail::visitBezierRange(spline, range, add);
        } else {
            box = curveBox(*embedCurve(curve, Frame3()), range);
        }
        if (!box.isEmpty() && isFinite(box.lo) && isFinite(box.hi)) return box;
    } catch (const std::logic_error &) {
        // Un inviluppo non disponibile non permette di scartare la curva.
    }
    return std::nullopt;
}

Box faceBox(const Body &body, FaceId face) {
    Box box;
    const Surface &surface = *body.face(face).surface;
    if (surface.type() == SurfaceType::CapOffset) {
        const auto &cap = static_cast<const CapOffsetSurface &>(surface);
        for (int i=0;i<cap.basis()->uPoleCount();++i)
            for (int j=0;j<cap.basis()->vPoleCount();++j) box.add(cap.basis()->pole(i,j));
        return box.padded(std::abs(cap.offset()));
    }
    if (surface.type() == SurfaceType::Sphere) {
        const auto &sphere = static_cast<const SphericalSurface &>(surface);
        return Box{sphere.frame().origin(), sphere.frame().origin()}.padded(sphere.radius());
    }
    for (LoopId l : body.face(face).loops) {
        for (FinId f : body.finCycle(l)) {
            const Edge &edge = body.edge(body.fin(f).edge);
            box.add(curveBox(*edge.curve, edge.range));
        }
        if (body.loop(l).isolatedVertex.valid()) box.add(body.vertex(body.loop(l).isolatedVertex).point);
    }
    const SurfaceType type = surface.type();
    if (type == SurfaceType::Plane || type == SurfaceType::Cylinder || type == SurfaceType::Extrusion) return box;
    // Coni, tori, rivoluzioni, B-spline: la faccia puo' uscire dal box dei
    // suoi edge (e senza edge non ne ha). Box dei poli della forma NURBS
    // sulla finestra dei parametri della faccia: il periodo intero nelle
    // direzioni periodiche, altrimenti i valori delle SP-curve allargati ai
    // poli e al vertice del cono se la faccia ha un solo loop avvolto (una calotta).
    Interval u = surface.uDomain(), v = surface.vDomain();
    Interval pu{1e300, -1e300}, pv{1e300, -1e300};
    int wrapping = 0;
    bool any = false, boundedUV = true;
    double boundaryTolerance = 0.;
    for (LoopId l : body.face(face).loops) {
        double start = 0.0, travelled = 0.0;
        bool first = true;
        for (FinId f : body.finCycle(l)) {
            const Fin &fin = body.fin(f);
            if (!fin.pcurve) { boundedUV = false; continue; }
            const Edge &edge = body.edge(fin.edge);
            boundaryTolerance = std::max({boundaryTolerance,fin.pcurveTolerance,edge.tolerance});
            const auto uvBox = conservativePCurveBox(fin.pcurve, edge.range);
            if (!uvBox) {
                boundedUV = false;
                continue;
            }
            pu = {std::min(pu.lo, uvBox->lo.x()), std::max(pu.hi, uvBox->hi.x())};
            pv = {std::min(pv.lo, uvBox->lo.y()), std::max(pv.hi, uvBox->hi.y())};
            any = true;
            const double a = fin.pcurve->point(fin.sense ? edge.range.lo : edge.range.hi)[0];
            const double b = fin.pcurve->point(fin.sense ? edge.range.hi : edge.range.lo)[0];
            if (first) start = a;
            first = false;
            travelled += b - a;
        }
        (void)start;
        if (surface.isUPeriodic() && std::fabs(travelled) > 0.5 * surface.uPeriod()) ++wrapping;
    }
    // Senza un inviluppo UV certificato conserva il dominio del carrier.
    any = any && boundedUV;
    // Un contorno locale orientato verso il materiale delimita una pezza
    // nel rivestimento UV, anche quando attraversa il seam. Senza questo
    // controllo le copie ruotate sembrano tutte sovrapposte. Le fasce
    // avvolte, le calotte e il carrier con fori mantengono il periodo intero.
    bool localPeriodic = any && body.face(face).loops.size() == 1
        && (surface.isUPeriodic() || surface.isVPeriodic());
    if (localPeriodic) {
        ProfileLoop boundary;
        Interval localU{1e300,-1e300}, localV{1e300,-1e300};
        const double periods[]{surface.isUPeriodic() ? surface.uPeriod() : 0.,
                               surface.isVPeriodic() ? surface.vPeriod() : 0.};
        for (FinId id : body.finCycle(body.face(face).loops.front())) {
            const auto &fin = body.fin(id);
            ProfileSegment segment{fin.pcurve, body.edge(fin.edge).range};
            if (!fin.sense) segment = reversed(segment);
            Vec2 shift;
            if (!boundary.segments.empty()) {
                const Vec2 delta = boundary.segments.back().end() - segment.start();
                for (int k=0;k<2;++k) if (periods[k]>0.)
                    shift[k] = periods[k] * std::round(delta[k]/periods[k]);
            }
            if (squaredNorm(shift) > 0.) segment.curve = translatedCurve(segment.curve,shift);
            const auto bounds = curveBox(*embedCurve(segment.curve,Frame3()),segment.range);
            localU = {std::min(localU.lo,bounds.lo.x()),std::max(localU.hi,bounds.hi.x())};
            localV = {std::min(localV.lo,bounds.lo.y()),std::max(localV.hi,bounds.hi.y())};
            boundary.segments.push_back(segment);
        }
        localPeriodic = (!periods[0] || localU.length()<0.5*periods[0])
            && (!periods[1] || localV.length()<0.5*periods[1]);
        if (localPeriodic) {
            // I raccordi fra estremi UV coprono il piccolo scarto delle
            // SP-curve tolleranti e sono inclusi nel loro inviluppo.
            std::optional<double> orientedArea;
            try {
                orientedArea = signedArea(boundary);
            } catch (const std::domain_error &) {
                // Il restringimento è facoltativo. Senza orientamento
                // affidabile, il box deve coprire il periodo completo.
            }
            localPeriodic = orientedArea.has_value();
            if (orientedArea) {
                double twiceArea = 2.0 * *orientedArea;
                for (std::size_t i=0;i<boundary.segments.size();++i)
                    twiceArea += cross(boundary.segments[i].end(),
                                       boundary.segments[(i+1)%boundary.segments.size()].start());
                const double magnitude = std::max({1.,std::fabs(localU.lo),std::fabs(localU.hi),std::fabs(localV.lo),std::fabs(localV.hi)});
                localPeriodic = (body.face(face).sense ? twiceArea : -twiceArea)
                    > 512.0*kMachineEpsilon*magnitude*magnitude;
                if (localPeriodic) { pu=localU; pv=localV; }
            }
        }
    }
    if (surface.isUPeriodic()) u = localPeriodic ? pu : Interval{u.lo, u.lo + surface.uPeriod()};
    else if (any) u = pu;
    if (surface.isVPeriodic()) {
        v = localPeriodic ? pv : Interval{v.lo, v.lo + surface.vPeriod()};
    } else if (any) {
        Interval w = pv;
        if (v.isFinite()) {
            if (degenerateAt(surface, v.lo)) w.lo = v.lo;
            if (degenerateAt(surface, v.hi)) w.hi = v.hi;
        }
        if (type == SurfaceType::Cone && wrapping == 1) {
            const auto &cone = static_cast<const ConicalSurface &>(surface);
            const double apex = -cone.referenceRadius() / std::sin(cone.semiAngle());
            w = {std::min(w.lo, apex), std::max(w.hi, apex)};
        }
        v = w;
    }
    if (!u.isFinite() || !v.isFinite()) return box;
    Box result;
    if(type==SurfaceType::BSpline) {
        result=splineWindowBox(static_cast<const BSplineSurface &>(surface),u,v);
        result.add(box);return result;
    }
    const BSplineSurface nurbs = toBSplineSurface(surface, u, v);
    for (int i = 0; i < nurbs.uPoleCount(); ++i)
        for (int j = 0; j < nurbs.vPoleCount(); ++j) result.add(nurbs.pole(i, j));
    if (localPeriodic) result=result.padded(boundaryTolerance+512*kMachineEpsilon*std::max({1.,norm(result.lo),norm(result.hi)}));
    return result;
}

SolidClassifier::SolidClassifier(const Body &body, double tolerance, bool prepareFaces)
    : SolidClassifier(body, ShellId(), tolerance, prepareFaces) {}

SolidClassifier::SolidClassifier(const Body &body, ShellId shell, double tolerance, bool prepareFaces)
    : body_(body), tolerance_(tolerance), faces_(shell.valid() ? body.shell(shell).faces : body.faces()) {
    for (FaceId f : faces_) {
        boxes_.push_back(faceBox(body, f).padded(tolerance));
        if (prepareFaces) preparedFaces_.emplace_back(f, FaceClassifier(body,f,tolerance));
    }
}

namespace {

bool rayHitsBox(const Vec3 &origin, const Vec3 &direction, const Box &box) {
    double lo = 0.0, hi = 1e300;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(direction[i]) < 1e-300) {
            if (origin[i] < box.lo[i] || origin[i] > box.hi[i]) return false;
            continue;
        }
        double a = (box.lo[i] - origin[i]) / direction[i], b = (box.hi[i] - origin[i]) / direction[i];
        if (a > b) std::swap(a, b);
        lo = std::max(lo, a);
        hi = std::min(hi, b);
    }
    return lo <= hi;
}

}

RayFaceIndex::RayFaceIndex(const Body &body) {
    const auto ids = body.faceIds();
    faces.reserve(ids.size());
    for (FaceId f : ids) {
        cancellationPoint();
        const Box box = faceBox(body, f);
        faces.emplace_back(f, box);
        bounds.add(box);
    }
}

PointLocation SolidClassifier::classifyFace(FaceId face, const Vec3 &point) const {
    for (const auto &prepared : preparedFaces_) if (prepared.first==face) return prepared.second.classify(point);
    return classifyPointOnFace(body_,face,point,tolerance_);
}

PointLocation SolidClassifier::classify(const Vec3 &point) const {
    static const Vec3 directions[] = {
        Vec3(0.5773502691896258, 0.5773502691896258, 0.5773502691896258), Vec3(0.2672612419124244, -0.5345224838248488, 0.8017837257372732),
        Vec3(-0.7071067811865475, 0.1, 0.7), Vec3(0.3, 0.9, -0.316227766), Vec3(-0.41, -0.62, -0.668),
        Vec3(0.83, -0.21, 0.516), Vec3(-0.12, 0.77, 0.626), Vec3(0.6, -0.7, -0.387)};
    for (const Vec3 &raw : directions) {
        const Vec3 direction = normalized(raw);
        int crossings = 0;
        bool reliable = true;
        for (std::size_t i = 0; i < faces_.size() && reliable; ++i) {
            if (!rayHitsBox(point, direction, boxes_[i])) continue;
            const Face &face = body_.face(faces_[i]);
            bool grazing = false;
            const std::vector<double> hits = intersectLineSurface(point, direction, *face.surface, grazing, tolerance_);
            double previousCrossing = -std::numeric_limits<double>::infinity();
            for (double t : hits) {
                if (t < -tolerance_) continue;
                const Vec3 x = point + t * direction;
                const PointLocation location = preparedFaces_.empty() ? classifyPointOnFace(body_, faces_[i], x, tolerance_) : preparedFaces_[i].second.classify(x);
                if (t <= tolerance_) {
                    if (location != PointLocation::Outside) return PointLocation::Boundary;
                    continue;
                }
                if (location == PointLocation::Boundary) {
                    reliable = false;
                    break;
                }
                if (location == PointLocation::Inside) {
                    // Due radici sulla stessa faccia con intervalli di
                    // incertezza sovrapposti rendono ambigua la parità.
                    // Un altro raggio evita sia il doppio conteggio sia
                    // la fusione di due attraversamenti reali e ravvicinati.
                    if (std::abs(t - previousCrossing) <= 2.0 * tolerance_) {
                        reliable = false;
                        break;
                    }
                    previousCrossing = t;
                    ++crossings;
                }
            }
            if (grazing) {
                // Raggio tangente o sulla superficie: conta solo se tocca la faccia.
                reliable = false;
            }
        }
        if (reliable) return crossings % 2 ? PointLocation::Inside : PointLocation::Outside;
    }
    throw std::domain_error("SolidClassifier: nessun raggio affidabile");
}

}

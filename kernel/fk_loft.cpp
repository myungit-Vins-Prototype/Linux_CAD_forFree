#include "fk_loft.h"
#include "fk_loft_knots.h"
#include "fk_loft_guide_constraints.h"
#include "fk_loft_profiles.h"
#include "fk_loft_merge.h"
#include "fk_loft_sections.h"

#include "fk_cancel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <limits>
#include <iterator>
#include <stdexcept>

#include "fk_body_check.h"
#include "fk_bspline_basis.h"
#include "fk_bspline_surface.h"
#include "fk_curve_algo.h"
#include "fk_curve_length_cache.h"
#include "fk_curve_ops.h"
#include "fk_helix.h"
#include "fk_hermite.h"
#include "fk_intersect.h"
#include "fk_nurbs.h"
#include "fk_pcurve.h"
#include "fk_pcurve_checks.h"
#include "fk_precision.h"
#include "fk_surface_algo.h"
#include "fk_unify.h"
#include "fk_history_tools.h"
#include "fk_sketch_projection.h"

namespace ForgeCad::Kernel {
namespace {

using LengthCache = detail::CurveLengthCache;

struct Piece {
    CurvePtr<3> curve;
    Interval range;
    int source = -1;
};

struct Section {
    std::vector<Piece> pieces;
    Vec3 centroid, normal;
    Frame3 frame;
    bool spatial = false;
    std::optional<Vec3> point;
};

struct GuideHit {
    Vec3 point;
    double progress = 0.0;
    Vec3 tangent;
    Vec3 curvature;
    std::size_t segment = 0;
    double parameter = 0.0;
};

// Certifica il piano sui poli razionali della sezione, non sui campioni
// usati per il display o per il baricentro. Il piano passa per tre poli;
// ogni altro polo deve appartenergli entro il solo arrotondamento double.
// Una sezione rettilinea e' invece contenuta in due piani indipendenti.
bool rationalSectionPlane(const Section &section, Frame3 &plane, Vec3 &secondNormal, double tolerance) {
    std::vector<Vec3> poles;
    try {
        for (const Piece &piece : section.pieces) {
            cancellationPoint();
            for (const auto &bezier : rationalBezierPieces(*piece.curve,piece.range))
                poles.insert(poles.end(),bezier.poles().begin(),bezier.poles().end());
        }
    } catch (const std::domain_error &) { return false; }
    if (poles.size()<2) return false;
    const Vec3 origin=poles.front();Vec3 direction;
    for (const Vec3 &pole : poles) {
        cancellationPoint();
        if (norm(pole-origin)>norm(direction)) direction=pole-origin;
    }
    const double length=norm(direction);
    const double roundoff=128*std::numeric_limits<double>::epsilon()*std::max({1.0,norm(origin),length});
    // Non certificare se l'incertezza aritmetica supera il budget locale.
    if (roundoff>std::min(tolerance,linearResolution()) || !(length>roundoff)) return false;
    Vec3 normal;
    for (const Vec3 &pole : poles) {
        cancellationPoint();
        if (norm(cross(direction,pole-origin))>norm(normal)) normal=cross(direction,pole-origin);
    }
    if (norm(normal)<=roundoff*length) {
        const auto frame=normalFrame(direction,origin);
        plane=Frame3(origin,frame.xDir(),direction);secondNormal=frame.yDir();return true;
    }
    normal=normalized(normal);
    for (const Vec3 &pole : poles) {
        cancellationPoint();
        if (std::fabs(dot(normal,pole-origin))>roundoff) return false;
    }
    plane=Frame3(origin,normal,direction);secondNormal=Vec3();return true;
}

std::vector<double> spatialGuideParameters(const PathSegment &guide, const Section &section, double tolerance,
                                           bool lineTarget = false) {
    std::vector<double> result;
    const auto add = [&](double t) {
        const Vec3 p = guide.curve->point(t);
        double nearest = 1e300;
        for (const Piece &piece : section.pieces)
            nearest = std::min(nearest, projectPoint(*piece.curve, p, piece.range).distance);
        if (nearest <= tolerance) result.push_back(t);
    };
    add(guide.range.lo); add(guide.range.hi);
    // Per lo snap a un segmento, interseca i due piani della retta. Nelle
    // sole viste coordinate una circonferenza vista di taglio può degenerare
    // mentre nella vista di pianta lo spigolo verticale è un punto.
    if (lineTarget || isImplicitSketchProjection(*guide.curve)) {
        Frame3 plane;Vec3 secondNormal;
        if (!rationalSectionPlane(section,plane,secondNormal,tolerance))
            throw std::domain_error("loft: una guida implicita richiede sezioni piane certificabili dai poli esatti");
        const auto roots=planeRoots<3>(*guide.curve,guide.range,plane.zDir(),dot(plane.zDir(),plane.origin()),tolerance);
        for (double t : roots.parameters) add(t);
        for (const auto &range : roots.coincident) {
            if (norm(secondNormal)==0.0)
                throw std::domain_error("loft: una curva guida giace nel piano di una sezione");
            const auto other=planeRoots<3>(*guide.curve,range,secondNormal,dot(secondNormal,plane.origin()),tolerance);
            if (!other.coincident.empty()) throw std::domain_error("loft: una curva guida si sovrappone a una sezione");
            for (double t : other.parameters) add(t);
        }
        return result;
    }
    // Ogni intersezione spaziale compare nelle immagini piane; la verifica
    // 3D scarta le intersezioni apparenti. Tre direzioni evitano immagini
    // degeneri o sovrapposte. Nessuna discretizzazione della curva finale.
    for (const Piece &piece : section.pieces) {
        cancellationPoint();
        bool isolated = false;
        for (const Vec3 &normal : {Vec3(0,0,1), Vec3(0,1,0), Vec3(1,0,0)}) {
            cancellationPoint();
            const Frame3 frame = normalFrame(normal, Vec3());
            const auto a = planarImage(*guide.curve, guide.range, frame);
            const auto b = planarImage(*piece.curve, piece.range, frame);
            if (!a.curve || !b.curve) continue;
            const auto hits = intersectCurves(*a.curve, a.range, *b.curve, b.range, tolerance, true);
            if (hits.overlap) continue;
            isolated = true;
            for (const auto &hit : hits.points) {
                const double t = a.toCurve(hit.s), u = b.toCurve(hit.t);
                if (distance(guide.curve->point(t), piece.curve->point(u)) <= tolerance) add(t);
            }
            break;
        }
        if (!isolated) {
            // Una guida sovrapposta al profilo non determina un attraversamento.
            int matching = 0;
            for (int k=0; k<=8; ++k)
                if (projectPoint(*piece.curve, guide.curve->point(guide.range.lo+guide.range.length()*k/8.0), piece.range).distance <= tolerance) ++matching;
            if (matching > 2) throw std::domain_error("loft: una curva guida si sovrappone a una sezione");
            // Casi degeneri delle immagini: estremi della sezione sul tratto guida.
            for (double u : {piece.range.lo, piece.range.hi}) {
                const auto q = projectPoint(*guide.curve, piece.curve->point(u), guide.range);
                if (q.distance <= tolerance) add(q.parameter);
            }
        }
    }
    return result;
}

GuideHit guideHit(const std::vector<PathSegment> &guide, const Section &section, double tolerance) {
    std::vector<GuideHit> hits;
    double before = 0.0, total = 0.0;
    std::vector<double> lengths;
    for (const PathSegment &segment : guide) {
        cancellationPoint();
        if (!segment.curve) throw std::domain_error("loft: curva guida non valida");
        lengths.push_back(arcLength(*segment.curve, segment.range, 1e-11));
        total += lengths.back();
    }
    if (!(total > tolerance)) throw std::domain_error("loft: curva guida troppo corta");
    for (std::size_t segmentIndex = 0; segmentIndex < guide.size(); ++segmentIndex) {
        cancellationPoint();
        const PathSegment &segment = guide[segmentIndex];
        const PlaneRoots<3> roots = (section.spatial || section.point) ? PlaneRoots<3>{} : planeRoots<3>(*segment.curve, segment.range, section.normal,
                                                   dot(section.normal, section.frame.origin()), tolerance);
        if (!roots.coincident.empty()) throw std::domain_error("loft: una curva guida giace nel piano di una sezione");
        std::vector<double> parameters;
        if(section.point) {
            const auto hit=projectPoint(*segment.curve,*section.point,segment.range);
            if(hit.distance<=tolerance)parameters.push_back(hit.parameter);
        } else parameters=section.spatial ? spatialGuideParameters(segment, section, tolerance) : roots.parameters;
        // Una guida termina spesso sulla sezione. Il residuo di un estremo
        // puo' essere positivo di pochi ulp senza attraversare lo zero: in
        // quel caso il cercatore di radici non restituisce l'estremo.
        for (double t : {segment.range.lo, segment.range.hi})
            if (!section.point && !section.spatial && std::fabs(dot(section.normal, segment.curve->point(t) - section.frame.origin())) <= tolerance)
                parameters.push_back(t);
        for (double t : parameters) {
            cancellationPoint();
            const Vec3 p = segment.curve->point(t);
            double nearest = section.point ? distance(p,*section.point) : 1e300;
            for (const Piece &piece : section.pieces)
                nearest = std::min(nearest, projectPoint(*piece.curve, p, piece.range).distance);
            if (nearest > tolerance) continue;
            bool duplicate = false;
            for (const GuideHit &q : hits) duplicate = duplicate || distance(p, q.point) <= tolerance;
            if (!duplicate) {
                const Vec3 d1 = segment.curve->derivative(t), d2 = segment.curve->derivative(t, 2);
                const double speed = norm(d1);
                if (!(speed > 1e-12)) throw std::domain_error("loft: tangente nulla su una curva guida");
                const Vec3 tangent = d1 / speed;
                const Vec3 curvature = (d2 - dot(d2, tangent) * tangent) / (speed * speed);
                hits.push_back({p, (before + arcLength(*segment.curve, {segment.range.lo, t}, 1e-12)) / total, tangent, curvature, segmentIndex, t});
            }
        }
        before += lengths[segmentIndex];
    }
    if (hits.empty()) throw std::domain_error("loft: una curva guida non incontra una sezione");
    if (hits.size() != 1) throw std::domain_error("loft: una curva guida incontra piu' volte la stessa sezione");
    return hits.front();
}

void startAtGuide(Section &section, const Vec3 &hit, double tolerance, bool periodicSeam = false) {
    std::size_t bestPiece = 0;
    CurveProjection<3> best;
    best.distance = 1e300;
    for (std::size_t k = 0; k < section.pieces.size(); ++k) {
        cancellationPoint();
        const CurveProjection<3> q = projectPoint(*section.pieces[k].curve, hit, section.pieces[k].range);
        if (q.distance < best.distance) best = q, bestPiece = k;
    }
    if (best.distance > tolerance) throw std::domain_error("loft: l'intersezione della guida non appartiene al contorno della sezione");
    const Piece selected = section.pieces[bestPiece];
    // Una cucitura manuale su un periodo completo non introduce un vertice
    // artificiale alla vecchia cucitura (neppure quando le due sono vicine).
    if (periodicSeam && section.pieces.size() == 1 && selected.curve->isPeriodic()
        && std::fabs(selected.range.length()-selected.curve->period()) <=
            64*std::numeric_limits<double>::epsilon()*selected.curve->period()) {
        section.pieces = {{selected.curve,{best.parameter,best.parameter+selected.range.length()},selected.source}};
        return;
    }

    const double epsilon = 1e-9 * std::max(1.0, selected.range.length());
    if (periodicSeam && section.pieces.size() == 1 && !selected.curve->isPeriodic()
        && best.parameter > selected.range.lo + epsilon && best.parameter < selected.range.hi - epsilon) {
        const Vec3 first = selected.curve->point(selected.range.lo), last = selected.curve->point(selected.range.hi);
        if (distance(first,last) <= 32*std::numeric_limits<double>::epsilon()*std::max({1.0,norm(first),norm(last)})) {
            // Anche una NURBS chiusa non periodica puo' cambiare cucitura
            // senza un nuovo vertice B-rep alla vecchia giunzione. Concatenazione
            // algebrica esatta: i pesi di ogni pezzo sono scalati uniformemente.
            auto pieces = rationalBezierPieces(*selected.curve,{best.parameter,selected.range.hi});
            const auto before = rationalBezierPieces(*selected.curve,{selected.range.lo,best.parameter});
            pieces.insert(pieces.end(),before.begin(),before.end());
            std::vector<double> breaks{0.0};
            double previousWeight = pieces.front().weight(0);
            for (auto &piece : pieces) {
                const double factor = previousWeight/piece.weight(0);
                std::vector<double> weights;
                for (int j=0;j<piece.poleCount();++j) weights.push_back(piece.weight(j)*factor);
                previousWeight = weights.back();
                breaks.push_back(breaks.back()+piece.domain().length());
                piece = BSplineCurve<3>(piece.degree(),piece.knots(),piece.poles(),weights);
            }
            auto curve = std::make_shared<BSplineCurve<3>>(joinBezierPieces(pieces,breaks));
            section.pieces = {{curve,curve->domain(),selected.source}};
            return;
        }
    }

    std::vector<Piece> ordered;
    if (best.parameter > selected.range.lo + epsilon && best.parameter < selected.range.hi - epsilon) {
        ordered.push_back({selected.curve, {best.parameter, selected.range.hi}, selected.source});
        for (std::size_t offset = 1; offset < section.pieces.size(); ++offset)
            ordered.push_back(section.pieces[(bestPiece + offset) % section.pieces.size()]);
        ordered.push_back({selected.curve, {selected.range.lo, best.parameter}, selected.source});
    } else {
        if (best.parameter >= selected.range.hi - epsilon) bestPiece = (bestPiece + 1) % section.pieces.size();
        for (std::size_t offset = 0; offset < section.pieces.size(); ++offset)
            ordered.push_back(section.pieces[(bestPiece + offset) % section.pieces.size()]);
    }
    section.pieces = std::move(ordered);
}

// Ascissa curvilinea normalizzata del punto sul contorno, dopo che la prima
// guida ne ha fissato la cucitura. Serve a trasformare anche le altre guide in
// vere linee longitudinali della superficie, anziche' usarle soltanto per il
// parametro tra le sezioni.
double sectionProgress(const Section &section, const Vec3 &point, double tolerance, bool closed, LengthCache &lengthCache) {
    std::size_t bestPiece = 0;
    CurveProjection<3> best;
    best.distance = 1e300;
    std::vector<double> lengths;
    double total = 0.0;
    for (std::size_t k = 0; k < section.pieces.size(); ++k) {
        cancellationPoint();
        const Piece &piece = section.pieces[k];
        const CurveProjection<3> projection = projectPoint(*piece.curve, point, piece.range);
        if (projection.distance < best.distance) best = projection, bestPiece = k;
        lengths.push_back(lengthCache.get(*piece.curve, piece.range, 1e-13));
        total += lengths.back();
    }
    if (best.distance > tolerance || !(total > tolerance))
        throw std::domain_error("loft: l'intersezione della guida non appartiene al contorno della sezione");
    double before = 0.0;
    for (std::size_t k = 0; k < bestPiece; ++k) before += lengths[k];
    double progress = (before + lengthCache.get(*section.pieces[bestPiece].curve,
                                          {section.pieces[bestPiece].range.lo, best.parameter}, 1e-13)) / total;
    if (closed && progress >= 1.0 - 1e-9) progress = 0.0;
    return progress;
}

Vec3 sectionCentroid(const std::vector<Piece> &pieces) {
    Vec3 sum;
    double weight = 0.0;
    for (const Piece &p : pieces)
        for (int i = 0; i < 32; ++i) {
            cancellationPoint();
            const double t0 = p.range.lo + p.range.length() * i / 32.0, t1 = p.range.lo + p.range.length() * (i + 1) / 32.0;
            const Vec3 a = p.curve->point(t0), b = p.curve->point(t1);
            const double w = distance(a, b);
            sum += (0.5 * w) * (a + b);
            weight += w;
        }
    return sum / weight;
}

// Parametro del tratto a cui l'ascissa curvilinea dall'inizio vale `target`.
double parameterAtLength(const Piece &p, double target, LengthCache &lengthCache) {
    const double total = lengthCache.get(*p.curve, p.range, 1e-13);
    const double lengthTolerance = 1e-13 * std::max(1.0, total);
    double lo = p.range.lo, hi = p.range.hi, t = p.range.lo + p.range.length() * target / total;
    for (int iteration = 0; iteration < 100; ++iteration) {
        cancellationPoint();
        const double s = lengthCache.get(*p.curve, {p.range.lo, t}, 1e-14) - target;
        if (std::fabs(s) <= lengthTolerance) break;
        if (s > 0.0) hi = t;
        else lo = t;
        const double speed = norm(p.curve->derivative(t));
        double next = speed > 0.0 ? t - s / speed : 0.5 * (lo + hi);
        if (!(next > lo && next < hi)) next = 0.5 * (lo + hi);
        t = next;
    }
    // L'inversione della lunghezza ha gia' questo budget. Se il taglio
    // coincide con un nodo esistente entro tale budget, usa il nodo esatto
    // per non produrre una campata artificiale di pochi ulp.
    for (double knot : p.curve->breakpoints(p.range)) {
        if (knot <= p.range.lo || knot >= p.range.hi || knot == t) continue;
        if (distance(p.curve->point(t), p.curve->point(knot)) > linearResolution()) continue;
        const double gap = lengthCache.get(*p.curve, {std::min(t, knot), std::max(t, knot)}, 1e-14);
        const double residual = lengthCache.get(*p.curve, {p.range.lo, knot}, 1e-14) - target;
        if (gap <= lengthTolerance && std::fabs(residual) <= lengthTolerance) return knot;
    }

    return t;
}

// Soluzione di A X = B (n x n densa, pivot parziale) per piu' termini noti.
void solveDense(std::vector<std::vector<double>> a, std::vector<std::vector<double>> &b) {
    const std::size_t n = a.size();
    for (std::size_t c = 0; c < n; ++c) {
        cancellationPoint();
        std::size_t pivot = c;
        for (std::size_t r = c + 1; r < n; ++r)
            if (std::fabs(a[r][c]) > std::fabs(a[pivot][c])) pivot = r;
        if (!(std::fabs(a[pivot][c]) > 1e-300)) throw std::domain_error("loft: sistema d'interpolazione singolare");
        std::swap(a[c], a[pivot]);
        std::swap(b[c], b[pivot]);
        for (std::size_t r = c + 1; r < n; ++r) {
            cancellationPoint();
            const double f = a[r][c] / a[c][c];
            if (f == 0.0) continue;
            for (std::size_t k = c; k < n; ++k) a[r][k] -= f * a[c][k];
            for (std::size_t k = 0; k < b[r].size(); ++k) b[r][k] -= f * b[c][k];
        }
    }
    for (std::size_t c = n; c-- > 0;) {
        cancellationPoint();
        for (std::size_t r = c + 1; r < n; ++r)
            for (std::size_t k = 0; k < b[c].size(); ++k) b[c][k] -= a[c][r] * b[r][k];
        for (std::size_t k = 0; k < b[c].size(); ++k) b[c][k] /= a[c][c];
    }
}

using Homogeneous = std::array<double, 4>;

Homogeneous add(const Homogeneous &a, const Homogeneous &b, double factor = 1.0) {
    Homogeneous result;
    for (int k = 0; k < 4; ++k) result[k] = a[k] + factor * b[k];
    return result;
}
Homogeneous scaled(const Homogeneous &a, double factor) {
    Homogeneous result;
    for (int k = 0; k < 4; ++k) result[k] = factor * a[k];
    return result;
}

Vec3 contactNormal(const std::vector<LoftContact> &contacts, const Vec3 &point, double tolerance) {
    Vec3 normal;
    bool found = false;
    for (const LoftContact &contact : contacts) {
        cancellationPoint();
        if (contact.plane) {
            const Vec3 candidate=contact.plane->zDir();
            if (std::fabs(dot(point-contact.plane->origin(),candidate))>tolerance)
                throw std::domain_error("loft: la sezione non appartiene al piano tangente scelto");
            if(found && norm(cross(normal,candidate))>1e-4)
                throw std::domain_error("loft: piani tangenti incompatibili");
            normal=candidate;found=true;continue;
        }
        if (!contact.body || !contact.face.valid()) throw std::domain_error("loft: faccia adiacente non valida");
        const Face &face = contact.body->face(contact.face);
        double nearest = 1e300;
        for (LoopId loop : face.loops)
            for (FinId fin : contact.body->loopFins(loop)) {
                const Edge &edge = contact.body->edge(contact.body->fin(fin).edge);
                nearest = std::min(nearest, projectPoint(*edge.curve, point, edge.range).distance);
            }
        if (nearest > tolerance) continue;
        const auto uv = projectPoint(*face.surface, point);
        if (uv.distance > tolerance) continue;
        const Vec3 candidate = normalAt(*face.surface, uv.u, uv.v);
        if (!(norm(candidate) > 1e-12)) throw std::domain_error("loft: normale nulla sulla faccia adiacente");
        if (found && norm(cross(normal, candidate)) > 1e-4)
            throw std::domain_error("loft: facce adiacenti con tangenti incompatibili sullo stesso bordo");
        normal = normalized(candidate);
        found = true;
    }
    if (!found) throw std::domain_error("loft: il profilo deve coincidere con il bordo delle facce adiacenti scelte");
    return normal;
}

LoftGuideCondition guideCondition(const LoftOptions &options, std::size_t index) {
    return options.guideConditions.empty() ? LoftGuideCondition{options.guideContinuity, options.guideInfluence}
                                          : options.guideConditions.at(index);
}

bool activeGuide(const LoftOptions &options, std::size_t index) {
    const auto condition = guideCondition(options, index);
    return condition.continuity > 0 && condition.influence > 0.0;
}

bool anyActiveGuide(const LoftOptions &options) {
    for (std::size_t i = 0; i < options.guides.size(); ++i) if (activeGuide(options, i)) return true;
    return false;
}

Vec3 contactDirection(const Vec3 &natural, const Vec3 &normal, const Vec3 &tangent) {
    Vec3 direction = natural - dot(natural, normal) * normal;
    if (!(norm(cross(direction, tangent)) > 1e-10 * std::max(1.0, norm(natural) * norm(tangent)))) {
        direction = cross(normal, tangent);
        if (dot(direction, natural) < 0.0) direction = -direction;
    }
    return direction;
}

// Interpola la derivata trasversale nello stesso spazio B-spline del bordo,
// mantenendo esatte posizione e pesi del profilo. La tangenza e' verificata
// anche fra i punti di collocazione: non si accetta una faccia incompatibile.
std::vector<Homogeneous> contactDerivatives(const std::vector<BSplineCurve<3>> &curves,
                                          const std::vector<LoftContact> &contacts, bool atEnd,
                                          double span, double influence, double scale,
                                          const std::vector<std::vector<GuideHit>> &guides, const LoftOptions &options, bool pointBoundary) {
    if (contacts.empty() || influence <= 0.0) return {};
    const auto &boundary = atEnd ? curves.back() : curves.front();
    const auto &neighbor = atEnd ? curves[curves.size() - 2] : curves[1];
    const int count = boundary.poleCount(), degree = boundary.degree();
    if(pointBoundary) {
        // Al polo singolare si impone il piano sul ventaglio delle derivate,
        // non sulla tangente (nulla) della sezione collassata.
        const Vec3 p=boundary.poles().front(), normal=contactNormal(contacts,p,1e-6*scale);
        std::vector<Homogeneous> result;
        for(int j=0;j<count;++j) {
            const double w=boundary.weight(j),dw=(atEnd?-1:1)*(neighbor.weight(j)-w)/span;
            Vec3 d=(atEnd?-1:1)*(neighbor.poles()[j]-p)/span;
            d=influence*(d-dot(d,normal)*normal);
            const Vec3 h=w*d+dw*p;result.push_back({h.x(),h.y(),h.z(),dw});
        }
        return result;
    }
    // Le guide agiscono su un campo continuo, non soltanto nelle ascisse
    // di collocazione vicine al loro punto: quelle correzioni isolate
    // creavano creste e oscillazioni della derivata di contatto.
    struct LocalGuide { double first; GuideHit second; double influence; };
    std::vector<LocalGuide> localGuides;
    for (std::size_t i = 0; i < guides.size(); ++i) {
        cancellationPoint();
            if (!activeGuide(options, i)) continue;
            const auto &guide = guides[i];
            const auto &hit=atEnd?guide.back():guide.front();
            const auto projected=projectPoint(boundary,hit.point,boundary.domain());
            if(projected.distance<=1e-6*scale)
                localGuides.push_back({(projected.parameter-boundary.domain().lo)/boundary.domain().length(),hit,guideCondition(options, i).influence});
        }
    std::sort(localGuides.begin(),localGuides.end(),[](const auto &a,const auto &b){return a.first<b.first;});
    std::array<bool, 2> collapsedEndpoints{false, false};
    std::vector<std::vector<double>> matrix(count, std::vector<double>(count));
    std::vector<std::vector<double>> rhs(count, std::vector<double>(4));
    for (int j = 0; j < count; ++j) {
        cancellationPoint();
        // Ascissa di Greville come offset dal primo nodo: su Apple ARM
        // long double ha la precisione di double. Non ricomporre anchor+offset
        // prima di valutare le basi: una campata di un ulp perderebbe le
        // ascisse interne. Anche le distanze dai nodi restano coordinate locali.
        const double anchor = boundary.knots()[j + 1];
        double offset = 0.0;
        for (int k = 1; k <= degree; ++k) offset += (boundary.knots()[j + k] - anchor) / degree;
        const double t = anchor + offset;
        int knotSpan = degree;
        while (knotSpan + 1 < count && boundary.knots()[knotSpan + 1] - anchor <= offset) ++knotSpan;
        std::vector<double> basis(degree + 1), derivativeBasis(degree + 1), left(degree + 1), right(degree + 1);
        basis[0] = 1.0;
        for (int level = 1; level <= degree; ++level) {
            left[level] = offset - (boundary.knots()[knotSpan + 1 - level] - anchor);
            right[level] = (boundary.knots()[knotSpan + level] - anchor) - offset;
            double saved = 0.0, savedDerivative = 0.0;
            for (int r = 0; r < level; ++r) {
                const double denominator = right[r + 1] + left[level - r];
                const double term = denominator != 0.0 ? basis[r] / denominator : 0.0;
                const double derivative = denominator != 0.0 ? derivativeBasis[r] / denominator : 0.0;
                basis[r] = saved + right[r + 1] * term;
                derivativeBasis[r] = savedDerivative - term + right[r + 1] * derivative;
                saved = left[level - r] * term;
                savedDerivative = term + left[level - r] * derivative;
            }
            basis[level] = saved;
            derivativeBasis[level] = savedDerivative;
        }
        Vec3 homogeneousPoint, homogeneousNeighbor;
        double w = 0.0, wn = 0.0;
        for (int k = 0; k <= degree; ++k) {
            cancellationPoint();
            const int pole = knotSpan - degree + k;
            matrix[j][pole] = basis[k];
            w += basis[k] * boundary.weight(pole);
            wn += basis[k] * neighbor.weight(pole);
            homogeneousPoint += basis[k] * boundary.weight(pole) * boundary.poles()[pole];
            homogeneousNeighbor += basis[k] * neighbor.weight(pole) * neighbor.poles()[pole];
        }
        // Posizione e tangente devono usare la stessa ascissa non arrotondata
        // della matrice; point(t) ricadrebbe sugli estremi della campata stretta.
        const Vec3 p = homogeneousPoint / w, normal = contactNormal(contacts, p, 1e-6 * scale);
        Vec3 tangent;
        for (int k = 0; k <= degree; ++k) {
            const int pole = knotSpan - degree + k;
            tangent += derivativeBasis[k] * boundary.weight(pole) * (boundary.poles()[pole] - p) / w;
        }
        const double sign = atEnd ? -1.0 : 1.0;
        const double dw = sign * (wn - w) / span;
        Vec3 natural = (sign * (homogeneousNeighbor - homogeneousPoint) / span - dw * p) / w;
        const double speed = norm(natural);
        for (const auto &entry:localGuides) {
            cancellationPoint();
            const auto &hit=entry.second;
            if(distance(p,hit.point)<=1e-6*scale && std::fabs(dot(normal,hit.tangent))>1e-4)
                throw std::domain_error("loft: tangente della guida incompatibile con la faccia adiacente");
        }
        if(!localGuides.empty()) {
            const double u=std::clamp((t-boundary.domain().lo)/boundary.domain().length(),0.0,1.0);
            const double right=u*u*(3-2*u);
            const Vec3 original=natural;
            for(const auto &entry:localGuides) {
                Vec3 tangent=entry.second.tangent;
                if(dot(tangent,original)<0) tangent=-tangent;
                const double weight=entry.first<0.5?1-right:right;
                natural+=entry.influence*weight*(speed*tangent-original);
            }
        }
        const Vec3 direction = contactDirection(natural, normal, tangent);
        const bool endpoint = j == 0 || j + 1 == count;
        const bool collapsed = endpoint && speed <= 1e-12
            && distance(p, neighbor.point(t)) <= 1e-12 * scale;
        if (!(norm(direction) > 1e-12) || (!(norm(natural) > 1e-12) && !collapsed))
            throw std::domain_error("loft: derivata trasversale non determinabile sul bordo");
        if (collapsed) collapsedEndpoints[j == 0 ? 0 : 1] = true;
        // Un vertice comune ai due profili ha derivata trasversale nulla:
        // la tangenza geometrica si verifica tramite il limite sul bordo.
        const Vec3 derivative = collapsed ? Vec3() : influence * speed * normalized(direction);
        const Vec3 h = w * derivative + dw * p;
        rhs[j] = {h.x(), h.y(), h.z(), dw};
    }
    solveDense(matrix, rhs);
    std::vector<Homogeneous> result;
    for (const auto &r : rhs) result.push_back({r[0], r[1], r[2], r[3]});
    const auto verifyTangent = [&](double t) {
        const int knotSpan = detail::findSpan(boundary.knots(), degree, count, t);
        std::vector<double> basis(degree + 1);
        detail::basisFunctionDerivatives(boundary.knots(), knotSpan, t, degree, 0, basis.data());
        Homogeneous h{};
        for (int k = 0; k <= degree; ++k) h = add(h, result[knotSpan - degree + k], basis[k]);
        const Vec3 p = boundary.point(t), normal = contactNormal(contacts, p, 1e-6 * scale);
        const Vec3 d(h[0] - h[3] * p.x(), h[1] - h[3] * p.y(), h[2] - h[3] * p.z());
        const Vec3 faceNormal = cross(boundary.derivative(t), d);
        if (!(norm(faceNormal) > 1e-12) || norm(cross(normalized(faceNormal), normal)) > 1e-4)
            throw std::domain_error("loft: tangenza alla faccia non risolta entro la tolleranza angolare");
    };
    for (int sample = 0; sample <= 128; ++sample) {
        cancellationPoint();
        if ((sample == 0 && collapsedEndpoints[0]) || (sample == 128 && collapsedEndpoints[1])) continue;
        verifyTangent(boundary.domain().lo + boundary.domain().length() * sample / 128.0);
    }
    // Non saltare semplicemente il vertice singolare: controllare il limite
    // da dentro la prima/ultima campata, con la stessa tolleranza angolare.
    for (int end = 0; end < 2; ++end) {
        cancellationPoint();
        if (!collapsedEndpoints[end]) continue;
        const double t = end == 0 ? boundary.domain().lo : boundary.domain().hi;
        double adjacent = end == 0 ? boundary.domain().hi : boundary.domain().lo;
        for (double knot : boundary.knots()) {
            cancellationPoint();
            if (end == 0 && knot > t) adjacent = std::min(adjacent, knot);
            if (end == 1 && knot < t) adjacent = std::max(adjacent, knot);
        }
        for (double fraction : {1e-2, 1e-3, 1e-4, 1e-5, 1e-6})
            verifyTangent(t + fraction * (adjacent - t));
    }
    return result;
}

// Quintiche di Hermite per campata: valori, prima e seconda derivata sono
// condivisi nei nodi, quindi la geometria e' C2. G1 forza la direzione di
// uscita normale al piano della sezione; G2 forza anche curvatura nulla nella
// direzione longitudinale. L'influenza miscela la condizione con la forma
// libera stimata dalle sezioni vicine.
std::vector<Homogeneous> hermiteRow(const std::vector<Homogeneous> &value, const std::vector<double> &v,
                                    const Vec3 &startDirection, const Vec3 &endDirection, int startContinuity,
                                    int endContinuity, double startInfluence, double endInfluence,
                                    const std::vector<GuideHit> *guide = nullptr, double guideInfluence = 0.0,
                                    int guideContinuity = 1, const Homogeneous *startDerivative = nullptr,
                                    const Homogeneous *endDerivative = nullptr,
                                    const std::vector<double> *commonSpeed = nullptr) {
    const std::size_t n = value.size();
    std::vector<Homogeneous> first(n), second(n);
    for (std::size_t i = 0; i < n; ++i) {
        cancellationPoint();
        if (i == 0) first[i] = scaled(add(value[1], value[0], -1.0), 1.0 / (v[1] - v[0]));
        else if (i + 1 == n) first[i] = scaled(add(value[i], value[i - 1], -1.0), 1.0 / (v[i] - v[i - 1]));
        else first[i] = scaled(add(value[i + 1], value[i - 1], -1.0), 1.0 / (v[i + 1] - v[i - 1]));
    }
    if (n > 2) {
        for (std::size_t i = 1; i + 1 < n; ++i) {
            cancellationPoint();
            const double before = v[i] - v[i - 1], after = v[i + 1] - v[i];
            second[i] = scaled(add(scaled(add(value[i + 1], value[i], -1.0), 1.0 / after),
                                   scaled(add(value[i], value[i - 1], -1.0), 1.0 / before), -1.0),
                               2.0 / (before + after));
        }
        second.front() = second[1];
        second.back() = second[n - 2];
    }
    if (guide && guide->size() == n && guideInfluence > 0.0) {
        for (std::size_t i = 0; i < n; ++i) {
            cancellationPoint();
            const double w = value[i][3], dw = first[i][3], ddw = second[i][3];
            const Vec3 p(value[i][0] / w, value[i][1] / w, value[i][2] / w);
            Vec3 dp((first[i][0] - dw * p.x()) / w, (first[i][1] - dw * p.y()) / w, (first[i][2] - dw * p.z()) / w);
            Vec3 tangent = (*guide)[i].tangent;
            // guideHit ha gia' orientato la tangente nell'ordine delle sezioni.
            // La corda dp puo' essere opposta nei percorsi che tornano indietro.
            const double speed = norm(dp);
            const Vec3 wantedFirst = (commonSpeed ? (*commonSpeed)[i] : norm(dp)) * tangent;
            Vec3 ddp((second[i][0] - ddw * p.x() - 2.0 * dw * dp.x()) / w,
                     (second[i][1] - ddw * p.y() - 2.0 * dw * dp.y()) / w,
                     (second[i][2] - ddw * p.z() - 2.0 * dw * dp.z()) / w);
            const Vec3 wantedSecond = speed * speed * (*guide)[i].curvature + dot(ddp, tangent) * tangent;
            if (guideContinuity >= 1) dp = (1.0 - guideInfluence) * dp + guideInfluence * wantedFirst;
            if (guideContinuity >= 2) ddp = (1.0 - guideInfluence) * ddp + guideInfluence * wantedSecond;
            first[i][0] = w * dp.x() + dw * p.x();
            first[i][1] = w * dp.y() + dw * p.y();
            first[i][2] = w * dp.z() + dw * p.z();
            second[i][0] = w * ddp.x() + 2.0 * dw * dp.x() + ddw * p.x();
            second[i][1] = w * ddp.y() + 2.0 * dw * dp.y() + ddw * p.y();
            second[i][2] = w * ddp.z() + 2.0 * dw * dp.z() + ddw * p.z();
        }
    }
    const auto constrain = [&](std::size_t i, const Vec3 &direction, int continuity, double influence) {
        if (continuity == 0 || influence <= 0.0) return;
        const double w = value[i][3], dw = first[i][3], ddw = second[i][3];
        const Vec3 p(value[i][0] / w, value[i][1] / w, value[i][2] / w);
        Vec3 dp((first[i][0] - dw * p.x()) / w, (first[i][1] - dw * p.y()) / w, (first[i][2] - dw * p.z()) / w);
        Vec3 axis = normalized(direction);
        if (!commonSpeed && dot(dp, axis) < 0.0)
            axis = -axis;
        const Vec3 wanted = (commonSpeed ? (*commonSpeed)[i] : norm(dp)) * axis;
        dp = (1.0 - influence) * dp + influence * wanted;
        first[i][0] = w * dp.x() + dw * p.x();
        first[i][1] = w * dp.y() + dw * p.y();
        first[i][2] = w * dp.z() + dw * p.z();
        if (continuity < 2) return;
        Vec3 ddp((second[i][0] - ddw * p.x() - 2.0 * dw * dp.x()) / w,
                 (second[i][1] - ddw * p.y() - 2.0 * dw * dp.y()) / w,
                 (second[i][2] - ddw * p.z() - 2.0 * dw * dp.z()) / w);
        ddp *= 1.0 - influence;
        second[i][0] = w * ddp.x() + 2.0 * dw * dp.x() + ddw * p.x();
        second[i][1] = w * ddp.y() + 2.0 * dw * dp.y() + ddw * p.y();
        second[i][2] = w * ddp.z() + 2.0 * dw * dp.z() + ddw * p.z();
    };
    constrain(0, startDirection, startContinuity, startInfluence);
    constrain(n - 1, endDirection, endContinuity, endInfluence);
    if (startDerivative) first.front() = *startDerivative;
    if (endDerivative) first.back() = *endDerivative;
    std::vector<Homogeneous> poles;
    poles.push_back(value.front());
    for (std::size_t i = 0; i + 1 < n; ++i) {
        cancellationPoint();
        const double h = v[i + 1] - v[i];
        poles.push_back(add(value[i], first[i], h / 5.0));
        poles.push_back(add(add(value[i], first[i], 2.0 * h / 5.0), second[i], h * h / 20.0));
        poles.push_back(add(add(value[i + 1], first[i + 1], -2.0 * h / 5.0), second[i + 1], h * h / 20.0));
        poles.push_back(add(value[i + 1], first[i + 1], -h / 5.0));
        poles.push_back(value[i + 1]);
    }
    return poles;
}

// Segue l'intera guida entro la precisione del kernel, conservando il jet
// tangente del loft nei punti di sezione. Il parametro della guida viene
// rimappato con quintiche; i suoi nodi sono sempre punti di suddivisione.
BSplineCurve<3> followingGuide(const std::vector<PathSegment> &path, const std::vector<GuideHit> &hits,
                              const std::vector<double> &v, const BSplineCurve<3> &base, double influence, double tolerance,
                              double connectionTolerance) {
    // La coordinata guida e' la lunghezza, non il parametro arbitrario dei
    // tratti. Valori e jet sono sempre valutati sulla curva sorgente esatta.
    LengthCache arcLengths;
    std::vector<PathSegment> arcPieces;
    std::vector<double> offsets{0.0};
    for (const auto &piece : path) {
        auto nodes = piece.curve->breakpoints(piece.range);
        nodes.push_back(piece.range.lo);
        nodes.push_back(piece.range.hi);
        std::sort(nodes.begin(), nodes.end());
        nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());
        for (std::size_t k = 1; k < nodes.size(); ++k) {
            if (nodes[k] <= piece.range.lo || nodes[k - 1] >= piece.range.hi)
                continue;
            const Interval range{std::max(nodes[k - 1], piece.range.lo), std::min(nodes[k], piece.range.hi)};
            const double length = arcLengths.get(*piece.curve, range, 1e-13);
            if (!(length > 0))
                throw std::domain_error("loft: tratto nullo lungo una guida");
            arcPieces.push_back({piece.curve, range});
            offsets.push_back(offsets.back() + length);
        }
    }
    const auto coordinate = [&](const GuideHit &hit) {
        double before = 0;
        for (std::size_t k = 0; k < hit.segment; ++k)
            before += arcLengths.get(*path[k].curve, path[k].range, 1e-13);
        return before + arcLengths.get(*path[hit.segment].curve, {path[hit.segment].range.lo, hit.parameter}, 1e-13);
    };
    const auto evaluate = [&](double t, bool left, Vec3 *out) {
        std::size_t k = 0;
        const double eps = 64 * std::numeric_limits<double>::epsilon() * std::max(1.0, offsets.back());
        for (double node : offsets)
            if (std::fabs(t - node) <= eps) {
                t = node;
                break;
            }
        while (k + 1 < arcPieces.size() && (t > offsets[k + 1] || (!left && t == offsets[k + 1])))
            ++k;
        const auto &piece = arcPieces[k];
        const double target = std::clamp(t - offsets[k], 0.0, offsets[k + 1] - offsets[k]);
        const double u = target == 0 ? piece.range.lo
                         : target == offsets[k + 1] - offsets[k]
                             ? piece.range.hi
                             : parameterAtLength({piece.curve, piece.range, -1}, target, arcLengths);
        if (left && u > piece.range.lo)
            piece.curve->evaluateLeft(u, 2, out);
        else
            piece.curve->evaluate(u, 2, out);
        const double speed = norm(out[1]);
        if (!(speed > 1e-12))
            throw std::domain_error("loft: tangente nulla lungo una guida");
        out[1] /= speed;
        out[2] = (out[2] - dot(out[2], out[1]) * out[1]) / (speed * speed);
    };
    std::vector<BSplineCurve<3>> maps;
    std::vector<double> breaks = v;
    for (std::size_t i = 0; i + 1 < hits.size(); ++i) {
        cancellationPoint();
        const double a = coordinate(hits[i]), b = coordinate(hits[i + 1]), h = v[i + 1] - v[i];
        Vec3 source[3], target[3];
        double speed[2], acceleration[2];
        for (int end = 0; end < 2; ++end) {
            cancellationPoint();
            const double t = end ? b : a;
            evaluate(t, (b > a) == bool(end), source);
            if (end) base.evaluateLeft(v[i + 1], 2, target);
            else base.evaluate(v[i], 2, target);
            const double square = dot(source[1], source[1]);
            if (!(square > 1e-24)) throw std::domain_error("loft: tangente nulla lungo una guida");
            speed[end] = dot(target[1], source[1]) / square;
            acceleration[end] = dot(target[2] - speed[end] * speed[end] * source[2], source[1]) / square;
        }
        const auto mapPiece=[&](double lo,double hi,double t0,double t1,double d0,double d1,double dd0,double dd1) {
            const double span=hi-lo;
            std::vector<Vec3> poles{{t0,0,0},{t0+span*d0/5,0,0},
                {t0+2*span*d0/5+span*span*dd0/20,0,0},
                {t1-2*span*d1/5+span*span*dd1/20,0,0},{t1-span*d1/5,0,0},{t1,0,0}};
            std::vector<double> knots(6,lo);knots.insert(knots.end(),6,hi);
            return BSplineCurve<3>(5,knots,poles);
        };
        const auto monotone=[&](const BSplineCurve<3> &curve) {
            for(int j=1;j<curve.poleCount();++j)
                if((curve.poles()[j].x()-curve.poles()[j-1].x())*(b-a)<0) return false;
            return true;
        };
        auto map=mapPiece(v[i],v[i+1],a,b,speed[0],speed[1],acceleration[0],acceleration[1]);
        if(!monotone(map)) {
            // Jet molto diversi possono richiedere transizioni piu' corte.
            // Accorciare la zona di raccordo conserva velocita'/accelerazione
            // negli estremi senza lasciare tornare indietro il parametro.
            const double slope=(b-a)/h;
            bool done=false;
            for(double delta=h/4;delta>1e-8*h;delta*=0.5) {
                const double c=a+delta*(speed[0]+slope)/2;
                const double d=b-delta*(speed[1]+slope)/2;
                const auto first=mapPiece(v[i],v[i]+delta,a,c,speed[0],slope,acceleration[0],0);
                const auto middle=mapPiece(v[i]+delta,v[i+1]-delta,c,d,slope,slope,0,0);
                const auto last=mapPiece(v[i+1]-delta,v[i+1],d,b,slope,speed[1],0,acceleration[1]);
                if(!monotone(first)||!monotone(middle)||!monotone(last))continue;
                map=joinBezierPieces({first,middle,last},{v[i],v[i]+delta,v[i+1]-delta,v[i+1]});done=true;break;
            }
            if(!done)throw std::domain_error("loft: parametrizzazione della guida incompatibile con le sezioni");
        }
        for(double knot:map.knots()) if(knot>v[i] && knot<v[i+1]) breaks.push_back(knot);
        maps.push_back(std::move(map));
        for (double t : offsets) {
            if (!(t > std::min(a, b) && t < std::max(a, b)))
                continue;
            double lo = v[i], hi = v[i + 1];
            for (int step = 0; step < 60; ++step) {
                const double mid = (lo + hi) / 2, at = maps.back().point(mid).x();
                if ((at < t) == (b > a))
                    lo = mid;
                else
                    hi = mid;
            }
            const double at = (lo + hi) / 2;
            if (at > v[i] && at < v[i + 1])
                breaks.push_back(at);
        }
    }
    // L'inversione del parametro guida puo' lasciare nodi a pochi ulp dalla
    // sezione, destabilizzando le derivate della superficie raffinata.
    // Conservare le sezioni esatte e verificare i dettagli eliminati sotto.
    auto originalBreaks = breaks;
    std::sort(originalBreaks.begin(),originalBreaks.end());
    originalBreaks.erase(std::unique(originalBreaks.begin(),originalBreaks.end()),originalBreaks.end());
    const double parameterTolerance = std::max(1e-12 * (v.back()-v.front()),
        64*std::numeric_limits<double>::epsilon()*std::max(std::fabs(v.front()),std::fabs(v.back())));
    for(double &knot : breaks)
        for(double section : v)
            if(std::fabs(knot-section)<=parameterTolerance) { knot=section; break; }
    std::sort(breaks.begin(),breaks.end());
    std::vector<double> stableBreaks;
    for(double knot : breaks) {
        const bool anchor = std::find(v.begin(),v.end(),knot)!=v.end();
        if(stableBreaks.empty() || knot-stableBreaks.back()>parameterTolerance)
            stableBreaks.push_back(knot);
        else if(knot!=stableBreaks.back() && anchor) {
            if(std::find(v.begin(),v.end(),stableBreaks.back())!=v.end())
                stableBreaks.push_back(knot); // Non eliminare mai una sezione distinta.
            else stableBreaks.back()=knot;
        }
    }
    breaks=std::move(stableBreaks);
    // Le intersezioni sono ammesse entro il budget di connessione, mentre
    // il fit ha un budget distinto e piu' stretto. Forzare solo il valore
    // nelle sezioni rendeva discontinua la funzione da approssimare.
    // Raccordare i residui con una quintica C2: lo spostamento resta nella
    // combinazione convessa dei residui ammessi, con jet nulli agli incontri.
    // Le curve sorgenti e le sezioni rimangono immutate.
    std::vector<Vec3> residuals;
    for (std::size_t i = 0; i < hits.size(); ++i) {
        Vec3 source[3];
        evaluate(coordinate(hits[i]), false, source);
        const Vec3 residual = base.point(v[i]) - source[0];
        if (norm(residual) > connectionTolerance)
            throw std::domain_error("loft: incontro guida/sezione fuori dal budget di connessione");
        residuals.push_back(residual);
    }
    const auto sample = [&](double at, bool left, Vec3 *out) {
        std::size_t i=0;
        while(i+1<maps.size() && (at>v[i+1] || (!left && at==v[i+1]))) ++i;
        Vec3 map[3],source[3],original[3];
        maps[i].evaluate(at,2,map);
        const bool increasing=coordinate(hits[i+1])>coordinate(hits[i]);
        evaluate(map[0].x(), left==increasing, source);
        if(left) base.evaluateLeft(at,2,original); else base.evaluate(at,2,original);
        const Vec3 d1=source[1]*map[1].x();
        const Vec3 d2=source[2]*map[1].x()*map[1].x()+source[1]*map[2].x();
        const double h = v[i + 1] - v[i], t = (at - v[i]) / h;
        const double f = t * t * t * (10.0 + t * (-15.0 + 6.0 * t));
        const double df = 30.0 * t * t * (1.0 - t) * (1.0 - t) / h;
        const double ddf = 60.0 * t * (1.0 - t) * (1.0 - 2.0 * t) / (h * h);
        const Vec3 delta = residuals[i + 1] - residuals[i];
        source[0] += residuals[i] + f * delta;
        out[0]=original[0]+influence*(source[0]-original[0]);
        out[1]=original[1]+influence*(d1+df*delta-original[1]);
        out[2]=original[2]+influence*(d2+ddf*delta-original[2]);
        // I profili di sezione restano esatti anche se l'incontro guida /
        // sezione e' stato accettato con una tolleranza numerica.
        if(std::find(v.begin(),v.end(),at)!=v.end()) out[0]=original[0];
    };
    const auto fit=detail::fitQuinticRows(sample,1,breaks,tolerance,(v.back()-v.front())/16);
    if(fit.error>tolerance) throw std::domain_error("loft: approssimazione della guida fuori tolleranza");
    auto result=detail::rowCurve(fit,0);
    // Controllo indipendente dai punti usati dalla suddivisione adattiva.
    for(std::size_t i=0;i+1<fit.parameters.size();++i)
        for(double fraction:{0.07,0.23,0.43,0.61,0.79,0.93}) {
            const double at=fit.parameters[i]+fraction*(fit.parameters[i+1]-fit.parameters[i]);
            Vec3 exact[3];sample(at,false,exact);
            if(distance(result.point(at),exact[0])>4*tolerance)
                throw std::domain_error("loft: verifica della guida fuori tolleranza");
        }
    // Un piccolo intervallo parametrico puo' contenere dettagli geometrici
    // significativi. Verificare entrambi i lati dei nodi originali.
    const auto verifyDetail = [&](double at,bool left) {
        Vec3 exact[3];sample(at,left,exact);
        if(distance(result.point(at),exact[0])>4*tolerance)
            throw std::domain_error("loft: dettaglio della guida non rappresentabile alla precisione numerica");
    };
    for(double at : originalBreaks) for(bool left : {false,true}) verifyDetail(at,left);
    for(std::size_t i=1;i<originalBreaks.size();++i)
        for(double fraction : {0.25,0.5,0.75})
            verifyDetail(originalBreaks[i-1]+fraction*(originalBreaks[i]-originalBreaks[i-1]),false);
    return result;
}

// Una campata quintica per coppia di sezioni, con nodo di
// molteplicita' cinque ai giunti. Ogni inserimento modifica solo
// la campata corrente. Non usare questo percorso per altri raccordi
// fra campate o se l'unione non conserva esattamente i nodi iniziali.
bool hermiteSpans(const BSplineCurve<3> &curve, const std::vector<double> &knots) {
    constexpr int p = 5;
    if (curve.degree() != p || !curve.isClamped() || !curve.isRational() ||
        knots.size() <= 24 || knots.front() != curve.domain().lo || knots.back() != curve.domain().hi ||
        knots[p+1] <= knots.front() || knots[knots.size()-p-2] >= knots.back()) return false;
    const auto &source = curve.knots();
    if (curve.poleCount() == p+1) return true;
    if ((curve.poleCount()-1) % p != 0) return false;
    for (int i = p+1; i < curve.poleCount(); i += p)
        if (source[i] != source[i+p-1] || source[i] == source[i-1]) return false;
    return std::includes(knots.begin(),knots.end(),source.begin(),source.end());
}

BSplineCurve<3> refineHermiteRow(const BSplineCurve<3> &curve, const std::vector<double> &knots) {
    constexpr int p = 5;
    const auto end = knots.size() - (p + 1);
    std::vector<Vec3> poles(end);
    std::vector<double> weights(end);
    std::copy_n(curve.poles().begin(), p + 1, poles.begin());
    std::copy_n(curve.weights().begin(), p + 1, weights.begin());
    std::size_t source = 0;
    double hi = curve.knots()[p+1];
    // insertKnot riconverte anche i poli esterni alla campata. Ripeti
    // le stesse operazioni wP/w fino al punto fisso, senza modificare
    // gli arrotondamenti delle righe razionali.
    const auto convert = [&](std::size_t i, std::size_t times) {
        Vec3 &point = poles[i];
        const double weight = weights[i];
        for (std::size_t j = 0; j < times; ++j) {
            const Vec3 next = (point * weight) / weight;
            if (next.x() == point.x() && next.y() == point.y() && next.z() == point.z()) break;
            point = next;
        }
    };
    std::size_t groups = 0, inserted = 0;
    for (std::size_t i = p + 1; i < end; ++i)
        if (knots[i] != knots[i - 1]) ++groups;
    groups -= (curve.poleCount()-1)/p - 1; // i giunti esistenti non vengono inseriti
    for (std::size_t base = 0; base + p + 1 < end;) {
        cancellationPoint();
        const double t = knots[base + p + 1];
        int r = 1;
        while (base + p + 1 + r < end && knots[base + p + 1 + r] == t) ++r;
        if (r > p) throw std::invalid_argument("loft: molteplicita' interna della guida non valida");
        if (t == hi) {
            // L'ultimo polo e' gia' il primo della campata successiva.
            for (int i = 0; i < p; ++i) convert(base+i,groups);
            base += p;
            source += p;
            hi = curve.knots()[source+p+1];
            for (int i = 1; i <= p; ++i) {
                poles[base+i] = curve.poles()[source+i];
                weights[base+i] = curve.weights()[source+i];
                convert(base+i,inserted);
            }
            continue;
        }
        Vec3 a[p + 1];
        double w[p + 1];
        for (int i = 0; i <= p; ++i) {
            w[i] = weights[base + i];
            a[i] = poles[base + i] * w[i];
        }
        const auto emit = [&](int i, int j) {
            weights[base + i] = w[j];
            poles[base + i] = a[j] / w[j];
        };
        emit(0, 0);
        emit(p + r, p);
        for (int j = 1; j <= r; ++j) {
            for (int i = 0; i <= p - j; ++i) {
                const double lo = knots[base + i + j];
                const double alpha = (t - lo) / (hi - lo);
                a[i] = alpha * a[i + 1] + (1. - alpha) * a[i];
                w[i] = alpha * w[i + 1] + (1. - alpha) * w[i];
            }
            emit(j, 0);
            emit(p + r - j, p - j);
        }
        for (int i = r + 1; i < p; ++i) emit(i, i - r);
        --groups;
        ++inserted;
        for (int i = 0; i < r; ++i) convert(base+i,groups);
        base += r;
    }
    return BSplineCurve<3>(p, knots, std::move(poles), std::move(weights));
}

BSplineCurve<3> refineLoftRow(BSplineCurve<3> curve, const std::vector<double> &knots) {
    // L'unione contiene i nodi delle sezioni e delle guide, ordinati.
    if (hermiteSpans(curve,knots))
        return refineHermiteRow(curve, knots);
    // Vettore espanso: l'unione conserva la massima molteplicita' richiesta,
    // senza trasformare in giunti C0 i nodi C2 del fit adattivo.
    for (auto first = knots.begin(); first != knots.end();) {
        cancellationPoint();
        const double knot = *first;
        const auto last = std::upper_bound(first, knots.end(), knot);
        const int wanted = int(last - first);
        first = last;
        if (knot <= curve.domain().lo || knot >= curve.domain().hi) continue;
        const int have = curve.multiplicity(knot);
        if (have < wanted) curve = curve.insertKnot(knot, wanted - have);
    }
    return curve;
}


Body loftCore(const std::vector<Section> &sections, const LoftOptions &options, bool closed, const std::vector<Frame3> &capPlanes,
              double scale, const std::vector<std::vector<double>> &guideParameters, const std::vector<std::vector<GuideHit>> &guideHits, FaceAliases *labels);

// Se i due profili piani hanno la stessa sequenza ciclica di svolte,
// una rotazione automatica deve abbinare punte a punte e gole a gole.
// Per sezioni diverse o prive di concavità resta il criterio angolare.
std::vector<bool> compatibleStarts(const Section &from, const Section &to) {
    const std::size_t n = from.pieces.size();
    if (n < 4 || n != to.pieces.size() || from.spatial || to.spatial || from.point || to.point) return {};
    const auto turns = [n](const Section &section) {
        std::vector<int> result;
        result.reserve(n);
        bool positive = false, negative = false;
        for (std::size_t i = 0; i < n; ++i) {
            cancellationPoint();
            const auto &before = section.pieces[(i + n - 1) % n], &after = section.pieces[i];
            Vec3 d[2];
            before.curve->evaluateLeft(before.range.hi, 1, d);
            const Vec3 out = after.curve->derivative(after.range.lo);
            const double scale = norm(d[1]) * norm(out);
            if (!(scale > 0.)) return std::vector<int>{};
            const double sine = dot(cross(d[1], out), section.normal) / scale;
            const int turn = sine > angularResolution() ? 1 : sine < -angularResolution() ? -1 : 0;
            positive |= turn > 0;
            negative |= turn < 0;
            result.push_back(turn);
        }
        if (!positive || !negative) result.clear();
        return result;
    };
    const auto pattern = turns(from);
    if (pattern.empty()) return {};
    const auto loop = turns(to);
    if (loop.empty()) return {};
    // KMP sul secondo ciclo ripetuto, senza provare n rotazioni di n lati.
    std::vector<std::size_t> prefix(n);
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        while (j && pattern[i] != pattern[j]) j = prefix[j - 1];
        if (pattern[i] == pattern[j]) ++j;
        prefix[i] = j;
    }
    std::vector<bool> matches(n, false);
    bool found = false;
    for (std::size_t i = 0, j = 0; i < 2 * n - 1; ++i) {
        cancellationPoint();
        const int turn = loop[i % n];
        while (j && turn != pattern[j]) j = prefix[j - 1];
        if (turn == pattern[j]) ++j;
        if (j == n) {
            matches[i + 1 - n] = true;
            found = true;
            j = prefix[j - 1];
        }
    }
    if (!found) matches.clear();
    return matches;
}

// Loft di sezioni piane: corrispondenza (verso, partenza, guide), poi loftCore.
// `closed`: loop chiusi; `caps`: con le facce di testa (solido), altrimenti
// lamina (tubo aperto alle estremita' se i loop sono chiusi).
// Partenza di un loop chiuso allineata a `reference` (direzione dal
// baricentro della partenza della sezione precedente), proiettata sul piano
// del loop: il vertice compatibile con il coseno massimo (il loop ruota, senza dividere
// tratti) o, su un loop di una curva sola, il suo punto con il coseno massimo.
void alignStart(Section &s, const Vec3 &reference, const Section *previous = nullptr) {
    const auto planar = [&](const Vec3 &v) {
        const Vec3 w = v - dot(v, s.normal) * s.normal;
        return norm(w) > 0.0 ? w / norm(w) : w;
    };
    const Vec3 want = planar(reference);
    if (s.pieces.size() == 1) {
        const Piece p = s.pieces.front();
        double bestT = p.range.lo, best = -2.0;
        for (int k = 0; k < 720; ++k) {
            cancellationPoint();
            const double t = p.range.lo + p.range.length() * k / 720.0;
            const double c = dot(planar(p.curve->point(t) - s.centroid), want);
            if (c > best) best = c, bestT = t;
        }
        // Raffinamento: massimo del coseno con la bisezione aurea attorno al campione.
        double a = bestT - p.range.length() / 720.0, b = bestT + p.range.length() / 720.0;
        for (int k = 0; k < 80; ++k) {
            cancellationPoint();
            const double m1 = a + 0.381966 * (b - a), m2 = a + 0.618034 * (b - a);
            if (dot(planar(p.curve->point(m1) - s.centroid), want) > dot(planar(p.curve->point(m2) - s.centroid), want)) b = m2;
            else a = m1;
        }
        double t = 0.5 * (a + b);
        if (p.curve->isPeriodic()) {
            s.pieces = {{p.curve, {t, t + p.range.length()}, p.source}};
        } else {
            t = std::clamp(t, p.range.lo, p.range.hi);
            if (t - p.range.lo > 1e-9 * p.range.length() && p.range.hi - t > 1e-9 * p.range.length())
                s.pieces = {{p.curve, {t, p.range.hi}, p.source}, {p.curve, {p.range.lo, t}, p.source}};
        }
    } else {
        const auto compatible = previous ? compatibleStarts(*previous, s) : std::vector<bool>{};
        std::size_t bestIndex = 0;
        double best = -2.0;
        for (std::size_t k = 0; k < s.pieces.size(); ++k) {
            cancellationPoint();
            if (!compatible.empty() && !compatible[k]) continue;
            const double c = dot(planar(s.pieces[k].curve->point(s.pieces[k].range.lo) - s.centroid), want);
            if (c > best) best = c, bestIndex = k;
        }
        std::rotate(s.pieces.begin(), s.pieces.begin() + std::ptrdiff_t(bestIndex), s.pieces.end());
    }
}

std::vector<Piece> chainPieces(const std::vector<PathSegment> &chain, double tolerance);
Vec3 newellNormal(const std::vector<Piece> &pieces, const Vec3 &centroid);

struct PreparedLoft {
    std::vector<Section> sections;
    std::vector<Frame3> capPlanes;
    double scale = 1.0;
    std::vector<std::vector<double>> guideParameters;
    std::vector<std::vector<GuideHit>> guideHits;
};
void reverseChain(std::vector<Piece> &pieces);

// Il primo e l'ultimo collegamento delimitano la parte di profilo
// aperto usata dalla loft. Opera sulla catena già orientata, senza
// tagliare le curve sorgenti né modificare il verso dopo il taglio.
void limitOpenSection(Section &section, const std::vector<Vec3> &points, std::size_t row) {
    if (section.point || points.size() < 2) return;
    auto &pieces = section.pieces;
    const auto atStart = distance(points.front(), pieces.front().curve->point(pieces.front().range.lo)) <= linearResolution();
    const auto atEnd = distance(points.back(), pieces.back().curve->point(pieces.back().range.hi)) <= linearResolution();
    if (atStart && atEnd) return;
    const auto locate = [&](const Vec3 &point) {
        std::pair<std::size_t, double> result{};
        double best = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            cancellationPoint();
            const auto &p = pieces[i];
            const auto hit = projectPoint(*p.curve, point, p.range);
            if (hit.distance < best) {
                best = hit.distance;
                result = {i, hit.parameter};
            }
        }
        return result;
    };
    auto [first, lo] = locate(points.front());
    auto [last, hi] = locate(points.back());
    // Un vertice di catena appartiene a due tratti. Scegli il lato
    // conservato evitando un segmento nullo all'inizio o alla fine.
    if (first < last && distance(points.front(), pieces[first].curve->point(pieces[first].range.hi)) <= linearResolution())
        lo = pieces[++first].range.lo;
    if (first < last && distance(points.back(), pieces[last].curve->point(pieces[last].range.lo)) <= linearResolution())
        hi = pieces[--last].range.hi;
    if (first > last || (first == last && !(lo < hi)) || distance(points.front(), points.back()) <= linearResolution())
        throw std::domain_error("loft: estremi sovrapposti o invertiti [[loft-section=" + std::to_string(row) + "]]");
    pieces[first].range.lo = lo;
    pieces[last].range.hi = hi;
    pieces.resize(last + 1);
    pieces.erase(pieces.begin(), pieces.begin() + std::ptrdiff_t(first));
    section.centroid = sectionCentroid(pieces);
}

PreparedLoft prepareLoft(const std::vector<LoftSection> &rawInput, const LoftOptions &options, bool closed, bool caps) {
    auto input=rawInput;
    const std::size_t n = input.size();
    // Il punto eredita soltanto la parametrizzazione del profilo vicino;
    // tutti i suoi poli vengono collassati esattamente prima dell'interpolazione.
    for(std::size_t i=0;i<n;++i) if(input[i].point) {
        if(i!=0 && i+1!=n) throw std::domain_error("loft: un punto puo' essere solo la prima o l'ultima sezione [[loft-section="+std::to_string(i)+"]]");
        const std::size_t other=i==0?1:n-2;
        if(n<2 || input[other].point) throw std::domain_error("loft: serve almeno una sezione curva fra i punti");
        const auto point=input[i].point;
        if(!std::isfinite(norm(*point))) throw std::domain_error("loft: punto non finito");
        input[i]=input[other];input[i].point=point;
    }
    if (n < 2) throw std::domain_error("loft: servono almeno due sezioni");
    std::vector<Section> sections(n);
    // Sezioni nello spazio, baricentri.
    for (std::size_t i = 0; i < n; ++i) {
        cancellationPoint();
        const LoftSection &s = input[i];
        if (s.loop.segments.empty() && s.path.empty()) throw std::domain_error("loft: sezione vuota");
        if (!s.path.empty()) {
            sections[i].pieces = chainPieces(s.path, 1e-6);
            sections[i].spatial = true;
        } else for (const ProfileSegment &segment : s.loop.segments) sections[i].pieces.push_back({embedCurve(segment.curve, s.frame), segment.range, segment.source<0?int(sections[i].pieces.size()):segment.source});
        sections[i].point=s.point;
        sections[i].centroid = s.point ? *s.point : sectionCentroid(sections[i].pieces);
        sections[i].frame = s.frame;
    }
    double size = 0.0;
    for (std::size_t i = 1; i < n; ++i) size = std::max(size, distance(sections[i].centroid, sections[0].centroid));
    for (const Section &s : sections)
        for (const Piece &p : s.pieces) size = std::max(size, distance(p.curve->point(p.range.lo), s.centroid));
    const double scale = std::max(1.0, size);
    for (std::size_t i = 0; i + 1 < n; ++i)
        if (distance(sections[i].centroid, sections[i + 1].centroid) <= 1e-9 * scale)
            throw std::domain_error("loft: due sezioni consecutive hanno lo stesso baricentro");
    if (options.startContinuity < 0 || options.startContinuity > 2 || options.endContinuity < 0 || options.endContinuity > 2
        || options.guideContinuity < 0 || options.guideContinuity > 2
        || options.guideInfluence < 0.0 || options.guideInfluence > 1.0 || options.startInfluence < 0.0 || options.startInfluence > 1.0
        || options.endInfluence < 0.0 || options.endInfluence > 1.0)
        throw std::domain_error("loft: opzioni di continuita' non valide");

    if (!options.guideConditions.empty() && options.guideConditions.size() != options.guides.size())
        throw std::domain_error("loft: numero di condizioni diverso dal numero di guide");
    for (const auto &condition : options.guideConditions)
        if (condition.crossMode < 0 || condition.crossMode > 2
            || (condition.crossMode == 1 && (!std::isfinite(norm(condition.profileNormal)) || norm(condition.profileNormal) <= 1e-12))
            || (condition.crossMode == 2 && condition.faces.empty())
            || (condition.crossMode && (options.ruled || condition.continuity == 0 || condition.influence <= 0))
            || condition.continuity < 0 || condition.continuity > 2 || !std::isfinite(condition.influence)
            || condition.influence < 0.0 || condition.influence > 1.0)
            throw std::domain_error("loft: condizione di una guida non valida");

    if ((!options.reverseSections.empty() && options.reverseSections.size() != n)
        || (!options.correspondencePoints.empty() && options.correspondencePoints.size() != n))
        throw std::domain_error("loft: numero dei controlli di corrispondenza diverso dalle sezioni");
    if (!options.correspondencePoints.empty()) {
        const auto count = options.correspondencePoints.front().size();
        if (count == 0 || count > 64) throw std::domain_error("loft: numero di collegamenti non valido");
        LengthCache lengths;
        for (std::size_t i = 0; i < n; ++i) {
            if (options.correspondencePoints[i].size() != count)
                throw std::domain_error("loft: manca un punto di corrispondenza [[loft-section=" + std::to_string(i) + "]]");
            for (const auto &point : options.correspondencePoints[i]) {
                if (!std::isfinite(norm(point))) throw std::domain_error("loft: punto di corrispondenza non finito");
                try {
                    if(sections[i].point) {if(distance(point,*sections[i].point)>1e-6*scale)throw std::domain_error("punto diverso");}
                    else sectionProgress(sections[i], point, 1e-6 * scale, closed, lengths);
                }
                catch (const std::domain_error &) {
                    throw std::domain_error("loft: un punto di corrispondenza non appartiene alla sezione [[loft-section=" + std::to_string(i) + "]]");
                }
            }
        }
    }

    // Le intersezioni non dipendono dal verso del profilo. Calcolarle prima
    // dell'orientamento permette di seguire anche percorsi che tornano indietro.
    for (std::size_t i = 0; i < n; ++i)
        sections[i].normal = input[i].frame.zDir();
    // Le guide devono attraversare ogni sezione esattamente una volta. La
    // prima fissa la cucitura, anche quando cade nel mezzo di una curva.
    std::vector<std::vector<double>> guideParameters;
    std::vector<std::vector<GuideHit>> guideHits;
    if (!options.guides.empty()) {
        for (std::size_t guideIndex = 0; guideIndex < options.guides.size(); ++guideIndex) {
            cancellationPoint();
            const std::vector<PathSegment> &guide = options.guides[guideIndex];
            if (guide.empty()) throw std::domain_error("loft: curva guida vuota [[loft-guide=" + std::to_string(guideIndex) + "]]");
            std::vector<double> parameters;
            std::vector<GuideHit> hits;
            for (std::size_t sectionIndex = 0; sectionIndex < sections.size(); ++sectionIndex) {
                try {
                    hits.push_back(guideHit(guide, sections[sectionIndex], 1e-6 * scale));
                } catch (const std::domain_error &failure) {
                    throw std::domain_error(std::string(failure.what()) + " [[loft-section=" + std::to_string(sectionIndex)
                                            + "]] [[loft-guide=" + std::to_string(guideIndex) + "]]");
                }
                parameters.push_back(hits.back().progress);
            }
            const bool increasing = parameters.back() > parameters.front();
            for (std::size_t i = 1; i < parameters.size(); ++i)
                if ((increasing && parameters[i] <= parameters[i - 1] + 1e-9) || (!increasing && parameters[i] >= parameters[i - 1] - 1e-9))
                    throw std::domain_error("loft: una curva guida non attraversa le sezioni nel loro ordine [[loft-guide="
                        + std::to_string(guideIndex) + "]] [[loft-section=" + std::to_string(i) + "]]");
            if (!increasing) {
                for (double &parameter : parameters) parameter = 1.0 - parameter;
                for (GuideHit &hit : hits) hit.tangent = -hit.tangent;
            }
            const double first = parameters.front(), span = parameters.back() - first;
            for (double &parameter : parameters) parameter = (parameter - first) / span;
            parameters.front() = 0.0;
            parameters.back() = 1.0;
            guideParameters.push_back(std::move(parameters));
            guideHits.push_back(std::move(hits));
        }
    }

    // Una guida seguita esattamente deve entrare nel piano tangente della
    // faccia di contatto: controllare una volta e identificare i riferimenti.
    for (std::size_t g=0;g<guideHits.size();++g) if(activeGuide(options,g))
        for(bool end : {false,true}) {
            const auto &contacts=end?options.endFaces:options.startFaces;
            if(contacts.empty())continue;
            const auto &hit=end?guideHits[g].back():guideHits[g].front();
            const double sine=std::fabs(dot(contactNormal(contacts,hit.point,1e-6*scale),hit.tangent));
            if(sine>1e-4) {
                const double angle=std::asin(std::clamp(sine,0.0,1.0))*180.0/kPi;
                throw std::domain_error("loft: tangente della guida incompatibile con la faccia adiacente (angolo rispetto al piano tangente: "
                    +std::to_string(angle)+" gradi). Modificare la guida per imporre G1. [[loft-guide="+std::to_string(g)
                    +"]] [[loft-section="+std::to_string(end?n-1:0)+"]]");
            }
        }

    // Verso dei loop: attorno alla direzione del loft. Catene: inizio dalla stessa parte.
    for (std::size_t i = 0; i < n; ++i) {
        cancellationPoint();
        Vec3 direction = i + 1 < n ? sections[i + 1].centroid - sections[i].centroid : sections[i].centroid - sections[i - 1].centroid;
        Section &s = sections[i];
        Vec3 z = input[i].frame.zDir();
        if (s.spatial) {
            z = newellNormal(s.pieces, s.centroid);
            if (norm(z) <= 1e-12 * scale * scale) z = direction;
            z = normalized(z);
            s.frame = normalFrame(z, s.centroid);
        }
        // La corda fra baricentri puo' puntare contro il percorso locale
        // (gancio/U). Le tangenti sono gia' orientate nell'ordine delle sezioni.
        Vec3 guidedDirection;
        for (const auto &hits : guideHits) guidedDirection += hits[i].tangent;
        if (norm(guidedDirection) > 1e-12 && std::fabs(dot(normalized(guidedDirection), z)) > 1e-6)
            direction = guidedDirection;
        s.normal = dot(direction, z) >= 0.0 ? z : -z;
        if (s.point) continue;
        if (closed) {
            if (!s.spatial && std::fabs(dot(normalized(direction), z)) < 1e-6) throw std::domain_error("loft: il piano di una sezione contiene la direzione del loft");
            s.normal = dot(direction, z) > 0.0 ? z : -z;
            const bool counterclockwise = s.spatial ? dot(newellNormal(s.pieces, s.centroid), s.normal) > 0.0
                : (signedArea(input[i].loop) > 0.0) == (dot(s.normal, z) > 0.0);
            if (!counterclockwise) {
                std::vector<Piece> reversedPieces;
                for (auto it = s.pieces.rbegin(); it != s.pieces.rend(); ++it)
                    reversedPieces.push_back({reversedCurve(it->curve), {-it->range.hi, -it->range.lo}, it->source});
                s.pieces = std::move(reversedPieces);
            }
        } else if (i > 0) {
            const Section &previous = sections[i - 1];
            const Vec3 a = s.pieces.front().curve->point(s.pieces.front().range.lo), b = s.pieces.back().curve->point(s.pieces.back().range.hi);
            const Vec3 pa = previous.pieces.front().curve->point(previous.pieces.front().range.lo),
                       pb = previous.pieces.back().curve->point(previous.pieces.back().range.hi);
            if (distance(a - s.centroid, pa - previous.centroid) + distance(b - s.centroid, pb - previous.centroid)
                > distance(a - s.centroid, pb - previous.centroid) + distance(b - s.centroid, pa - previous.centroid)) {
                std::vector<Piece> reversedPieces;
                for (auto it = s.pieces.rbegin(); it != s.pieces.rend(); ++it)
                    reversedPieces.push_back({reversedCurve(it->curve), {-it->range.hi, -it->range.lo}, it->source});
                s.pieces = std::move(reversedPieces);
            }
        }
    }
    for (std::size_t i = 0; i < options.reverseSections.size(); ++i)
        if (options.reverseSections[i]) reverseChain(sections[i].pieces);

    if (!options.guides.empty()) {
        if (closed && options.correspondencePoints.empty())
            for (std::size_t i = 0; i < sections.size(); ++i)
                if(!sections[i].point) startAtGuide(sections[i], guideHits.front()[i].point, 1e-6 * scale);
    }
    // Senza guida, punto di partenza dei loop: il più vicino fra quelli compatibili (in direzione
    // dal baricentro) alla partenza della sezione precedente.
    if (closed && options.guides.empty() && options.correspondencePoints.empty())
        for (std::size_t i = 1; i < n; ++i) {
            cancellationPoint();
            const Section &previous = sections[i - 1];
            const bool manual = !options.reverseSections.empty() && (options.reverseSections[i-1] || options.reverseSections[i]);
            alignStart(sections[i], previous.pieces.front().curve->point(previous.pieces.front().range.lo) - previous.centroid,
                       manual ? nullptr : &previous);
        }

    if (closed && !options.correspondencePoints.empty())
        for (std::size_t i = 0; i < n; ++i)
            if(!sections[i].point) startAtGuide(sections[i], options.correspondencePoints[i].front(), 1e-6 * scale, true);

    if (!closed && !options.correspondencePoints.empty())
        for (std::size_t i = 0; i < n; ++i)
            limitOpenSection(sections[i], options.correspondencePoints[i], i);

    for(std::size_t i=0;i<n;++i) if(sections[i].point)
        sections[i].pieces=sections[i==0?1:n-2].pieces;
    std::vector<Frame3> capPlanes;
    if (closed && caps)
        for (std::size_t i : {std::size_t(0), n - 1})
        {
            const Frame3 frame = sections[i].frame;
            if (sections[i].spatial)
                for (const Piece &piece : sections[i].pieces)
                    for (const auto &bezier : rationalBezierPieces(*piece.curve,piece.range))
                        for(const Vec3 &pole : bezier.poles())
                            if (std::fabs(dot(sections[i].normal,pole-frame.origin())) > 1e-6*scale)
                                throw std::domain_error("loft: una sezione di testa non e' piana; scegli Solo superficie");
            capPlanes.push_back(Frame3(frame.origin(), sections[i].normal, frame.xDir()));
        }
    return {std::move(sections), std::move(capPlanes), scale, std::move(guideParameters), std::move(guideHits)};
}

Body loft(const std::vector<LoftSection> &input, const LoftOptions &options, bool closed, bool caps, FaceAliases *labels) {
    const auto prepared = prepareLoft(input, options, closed, caps);
    return loftCore(prepared.sections, options, closed, prepared.capPlanes, prepared.scale,
                    prepared.guideParameters, prepared.guideHits, labels);
}

// Mappa comune dei tratti per la costruzione e per il verso trasversale
// sui contatti, anche fra profili con numeri diversi di spigoli.
struct LoftSplit {
    std::vector<std::vector<Piece>> pieces;
    std::vector<double> cuts;
};

LoftSplit splitLoftSections(const std::vector<Section> &sections, const LoftOptions &options, bool closed,
                            double scale, const std::vector<std::vector<GuideHit>> &guideHits) {
    const std::size_t n = sections.size();
    LengthCache lengthCache;
    // Sezioni con lo stesso numero di tratti (piu' di uno): tratto con tratto,
    // cosi' gli spigoli vivi (i vertici di due poligoni) si corrispondono. Altrimenti
    // si dividono alle stesse ascisse curvilinee normalizzate.
    bool sameCount = sections.front().pieces.size() > 1;
    for (const auto &section : sections) sameCount = sameCount && section.pieces.size() == sections.front().pieces.size();
    std::vector<std::vector<double>> fractions(n);
    std::vector<double> all;
    for (std::size_t i = 0; i < n; ++i) {
        cancellationPoint();
        double total = 0.0;
        std::vector<double> lengths;
        for (const Piece &p : sections[i].pieces) lengths.push_back(lengthCache.get(*p.curve, p.range, 1e-13)), total += lengths.back();
        double cumulative = 0.0;
        for (double l : lengths) {
            cancellationPoint();
            fractions[i].push_back(cumulative / total);
            cumulative += l;
        }
        fractions[i].push_back(1.0);
        all.insert(all.end(), fractions[i].begin(), fractions[i].end());
    }
    // Con piu' guide la loro posizione relativa sul perimetro puo' cambiare
    // tra una sezione e l'altra. Si riparametrizza quindi ogni contorno a
    // tratti: la stessa guida riceve la stessa ascissa comune in tutte le
    // sezioni. In questo modo diventa davvero una riga longitudinale anche su
    // profili di forma o dimensione diversa.
    std::vector<std::vector<double>> localGuidePosition;
    std::vector<std::size_t> guideOrder;
    std::vector<double> commonGuidePosition;
    // Guide reali e collegamenti manuali fissano la stessa mappa di ascisse,
    // ma solo le guide reali governano tangenti, influenza e traiettoria 3D.
    localGuidePosition.assign(guideHits.size(), std::vector<double>(n));
    for (std::size_t guide = 0; guide < guideHits.size(); ++guide)
        for (std::size_t i = 0; i < n; ++i)
            {
                const auto at=sections[i].point?(i==0?1:n-2):i;
                localGuidePosition[guide][i] = sectionProgress(sections[at], guideHits[guide][at].point, 1e-6 * scale, closed, lengthCache);
            }
    bool interiorControl = false;
    if (!options.correspondencePoints.empty()) {
        for (std::size_t column = 0; column < options.correspondencePoints.front().size(); ++column) {
            std::vector<double> values(n);
            for (std::size_t i = 0; i < n; ++i) {
                const auto at=sections[i].point?(i==0?1:n-2):i;
                values[i] = sectionProgress(sections[at], options.correspondencePoints[at][column], 1e-6 * scale, closed, lengthCache);
                interiorControl = interiorControl || (values[i] > 1e-7 && values[i] < 1.0-1e-7);
            }
            localGuidePosition.push_back(std::move(values));
        }
    }
    const bool guidedSplit = (!guideHits.empty() && (!closed || guideHits.size() > 1 || !options.correspondencePoints.empty())) || interiorControl;
    std::vector<std::vector<double>> guideAnchors(n);
    if (guidedSplit || !options.correspondencePoints.empty()) {
        for (std::size_t guide = 0; guide < localGuidePosition.size(); ++guide) guideOrder.push_back(guide);
        std::sort(guideOrder.begin(), guideOrder.end(), [&](std::size_t a, std::size_t b) {
            return localGuidePosition[a][0] < localGuidePosition[b][0];
        });
        // Un controllo puo' coincidere con una guida, ma deve farlo su tutte
        // le sezioni: altrimenti impone due corrispondenze incompatibili.
        std::vector<std::size_t> unique;
        bool hasReal = false, hasManual = false;
        for (auto index : guideOrder) {
            const bool real = index < guideHits.size();
            if (!unique.empty() && std::fabs(localGuidePosition[index][0]-localGuidePosition[unique.back()][0]) <= 1e-7) {
                if ((real && hasReal) || (!real && hasManual))
                    throw std::domain_error("loft: guide o collegamenti duplicati [[loft-section=0]]");
                hasReal = hasReal || real; hasManual = hasManual || !real;
                for (std::size_t i = 1; i < n; ++i)
                    if (std::fabs(localGuidePosition[index][i]-localGuidePosition[unique.back()][i]) > 1e-7)
                        throw std::domain_error("loft: una corrispondenza contraddice un altro collegamento o una guida [[loft-section=" + std::to_string(i) + "]]");
                continue;
            }
            unique.push_back(index);
            hasReal = real; hasManual = !real;
        }
        guideOrder = std::move(unique);
        for (std::size_t i = 0; i < n; ++i) {
            cancellationPoint();
            double previous = -1.0;
            for (std::size_t guide : guideOrder) {
                const double value = localGuidePosition[guide][i];
                if (value <= previous + 1e-7)
                    throw std::domain_error("loft: le guide o le corrispondenze si incrociano lungo la sezione [[loft-section=" + std::to_string(i) + "]]");
                previous = value;
                // Una guida di bordo deve restare sullo stesso bordo in tutte le sezioni.
                for (double endpoint : {0.0, 1.0})
                    if ((std::fabs(localGuidePosition[guide][0] - endpoint) < 1e-7)
                        != (std::fabs(value - endpoint) < 1e-7))
                        throw std::domain_error("loft: una guida o corrispondenza passa dal bordo all'interno della sezione [[loft-section=" + std::to_string(i) + "]]");
            }
        }
        for (auto &anchors : guideAnchors) anchors.push_back(0.0);
        commonGuidePosition.push_back(0.0);
        for (std::size_t guide : guideOrder) {
            cancellationPoint();
            if (localGuidePosition[guide][0] < 1e-7 || localGuidePosition[guide][0] > 1.0 - 1e-7) continue;
            double average = 0.0;
            for (std::size_t i = 0; i < n; ++i) {
                guideAnchors[i].push_back(localGuidePosition[guide][i]);
                average += localGuidePosition[guide][i];
            }
            commonGuidePosition.push_back(average / double(n));
        }
        for (auto &anchors : guideAnchors) anchors.push_back(1.0);
        commonGuidePosition.push_back(1.0);
        if (guidedSplit) {
            sameCount = false;
            all.clear();
            const auto remap = [](double value, const std::vector<double> &from, const std::vector<double> &to) {
                std::size_t interval = 0;
                while (interval + 2 < from.size() && value > from[interval + 1] + 1e-12) ++interval;
                const double ratio = (value - from[interval]) / (from[interval + 1] - from[interval]);
                return to[interval] + std::clamp(ratio, 0.0, 1.0) * (to[interval + 1] - to[interval]);
            };
            for (std::size_t i = 0; i < n; ++i)
                for (double position : fractions[i]) all.push_back(remap(position, guideAnchors[i], commonGuidePosition));
            all.insert(all.end(), commonGuidePosition.begin(), commonGuidePosition.end());
        }
    }
    std::sort(all.begin(), all.end());
    std::vector<double> cuts;
    for (double f : all)
        if (cuts.empty() || f - cuts.back() > 1e-7) cuts.push_back(f);
    cuts.back() = 1.0;
    // Un loop di un solo tratto si divide a meta' (facce aperte, senza cucitura).
    if (closed && cuts.size() == 2) cuts = {0.0, 0.5, 1.0};
    const std::size_t M = sameCount ? sections.front().pieces.size() : cuts.size() - 1;  // tratti per sezione
    std::vector<std::vector<Piece>> split(n);
    for (std::size_t i = 0; i < n && sameCount; ++i) split[i] = sections[i].pieces;
    for (std::size_t i = 0; i < n && !sameCount; ++i) {
        cancellationPoint();
        const std::vector<Piece> &pieces = sections[i].pieces;
        const std::vector<double> &f = fractions[i];
        std::vector<double> localCuts = cuts;
        if (guidedSplit) {
            const std::vector<double> &local = guideAnchors[i];
            const auto inverse = [&](double value) {
                std::size_t interval = 0;
                while (interval + 2 < commonGuidePosition.size() && value > commonGuidePosition[interval + 1] + 1e-12) ++interval;
                const double span = commonGuidePosition[interval + 1] - commonGuidePosition[interval];
                const double ratio = span > 0.0 ? (value - commonGuidePosition[interval]) / span : 0.0;
                return local[interval] + std::clamp(ratio, 0.0, 1.0) * (local[interval + 1] - local[interval]);
            };
            for (double &cut : localCuts) cut = inverse(cut);
            localCuts.front() = 0.0;
            localCuts.back() = 1.0;
        }
        double total = 0.0;
        std::vector<double> lengths;
        for (const Piece &p : pieces) lengths.push_back(lengthCache.get(*p.curve, p.range, 1e-13)), total += lengths.back();
        // Per ogni taglio: tratto e parametro.
        std::vector<std::pair<std::size_t, double>> at;
        for (double c : localCuts) {
            cancellationPoint();
            std::size_t k = 0;
            while (k + 1 < pieces.size() && f[k + 1] <= c + 1e-7) ++k;
            if (c >= 1.0 - 1e-12) at.push_back({pieces.size() - 1, pieces.back().range.hi});
            else if (std::fabs(c - f[k]) <= 1e-7) at.push_back({k, pieces[k].range.lo});
            else at.push_back({k, parameterAtLength(pieces[k], (c - f[k]) * total, lengthCache)});
        }
        for (std::size_t m = 0; m < M; ++m) {
            cancellationPoint();
            const auto [k0, t0] = at[m];
            const auto [k1, t1] = at[m + 1];
            if (k0 == k1) split[i].push_back({pieces[k0].curve, {t0, t1}, pieces[k0].source});
            else if (k1 == k0 + 1 && t1 == pieces[k1].range.lo) split[i].push_back({pieces[k0].curve, {t0, pieces[k0].range.hi}, pieces[k0].source});
            else throw std::logic_error("loft: divisione delle sezioni non riuscita");
        }
    }

    return {std::move(split), std::move(cuts)};
}

// Due profili aperti complanari con uscite contrapposte formano una volta.
// Un modulo uniforme alza anche il lato corto quanto il lungo e può far
// incrociare le nervature in prossimità del bordo più piccolo. Interpola
// le due lunghezze terminali sulla proiezione della corda più lunga.
// La legge affine, col denominatore comune, commuta con l'inserimento
// dei nodi e conserva la tangente lungo un eventuale piano di simmetria.
struct LoftChordSpeed {
    Vec3 gradient;
    double offset;
    double operator()(const Vec3 &chord) const { return offset + dot(gradient, chord); }
};

std::optional<LoftChordSpeed> coplanarLoftSpeed(const std::vector<Section> &sections, const LoftOptions &options,
        bool closed, const std::vector<std::vector<BSplineCurve<3>>> &patches) {
    if (closed || sections.size() != 2 || options.ruled || !options.guides.empty()
        || sections[0].point || sections[1].point || !options.startFaces.empty() || !options.endFaces.empty()
        || options.startContinuity != 1 || options.endContinuity != 1
        || options.startInfluence <= 0 || options.endInfluence <= 0) return {};
    const Vec3 normal = options.startReverse ? -sections[0].normal : sections[0].normal;
    const Vec3 end = options.endReverse ? -sections[1].normal : sections[1].normal;
    if (norm(normal + end) > kAngularResolution) return {};
    const auto &first = patches.front(), &last = patches.back();
    const auto origin = first[0].poles().front();
    Vec3 a = first[1].poles().front() - origin;
    Vec3 b = last[1].poles().back() - last[0].poles().back();
    if (norm(a) > norm(b)) std::swap(a, b);
    const double small = norm(a), large = norm(b);
    if (small <= linearResolution() || large - small <= linearResolution()) return {};
    const Vec3 axis = b / large;
    const double slope = (large - small) / (large - dot(axis, a));
    const LoftChordSpeed law{axis * slope, large * (1.0 - slope)};
    for (const auto &patch : patches) {
        for (int j = 0; j < patch[0].poleCount(); ++j) {
            const auto &p = patch[0].poles()[j], &q = patch[1].poles()[j];
            if (std::abs(dot(normal, p - origin)) > linearResolution()
                || std::abs(dot(normal, q - origin)) > linearResolution()
                || law(q - p) <= linearResolution()) return {};
        }
    }
    return law;
}

// Parte comune del loft e della superficie rigata: sezioni gia' nello spazio,
// orientate e con la partenza scelta (pieces 3D qualsiasi: `normal` e
// `centroid` servono solo al loft liscio). Divisione nelle frazioni comuni,
// NURBS compatibili, superfici tra le righe dei poli, topologia. `capPlanes`
// vuoto: lamina; altrimenti i piani delle facce di testa della prima e
// dell'ultima sezione (solido, solo con `closed`).
Body loftCore(const std::vector<Section> &sections, const LoftOptions &options, bool closed, const std::vector<Frame3> &capPlanes,
              double scale, const std::vector<std::vector<double>> &guideParameters, const std::vector<std::vector<GuideHit>> &guideHits, FaceAliases *labels) {
    const bool ruled = options.ruled && options.startContinuity == 0 && options.endContinuity == 0;
    const std::size_t n = sections.size();
    const auto mapping = splitLoftSections(sections, options, closed, scale, guideHits);
    const auto &split = mapping.pieces;
    const auto &cuts = mapping.cuts;
    const auto M = split.front().size();

    FaceAliases emitted;
    const auto sideLabels=[&](std::size_t m,std::size_t first,std::size_t last) {
        if(!labels)return;
        std::vector<std::string> aliases;
        for(std::size_t i=first;i<=last;++i)aliases.push_back("side.S"+std::to_string(i)+".P"+std::to_string(split[i][m].source));
        emitted.push_back(std::move(aliases));
    };

    // Vertici (inizio di ogni tratto; le catene anche la fine) e loro poli.
    const std::size_t V = closed ? M : M + 1;
    std::vector<std::vector<Vec3>> vertexPoint(n, std::vector<Vec3>(V));
    for (std::size_t i = 0; i < n; ++i) {
        cancellationPoint();
        for (std::size_t m = 0; m < M; ++m) vertexPoint[i][m] = split[i][m].curve->point(split[i][m].range.lo);
        if (!closed) vertexPoint[i][M] = split[i][M - 1].curve->point(split[i][M - 1].range.hi);
    }
    const auto nextVertex = [&](std::size_t m) { return closed ? (m + 1) % M : m + 1; };

    for(std::size_t i=0;i<n;++i)if(sections[i].point)
        std::fill(vertexPoint[i].begin(),vertexPoint[i].end(),*sections[i].point);

    // Associa ogni guida alla riga longitudinale che attraversa davvero i
    // suoi punti sulle sezioni. Questo comprende le guide aggiuntive; prima
    // soltanto la guida usata come cucitura riceveva le condizioni G1/G2.
    std::vector<const std::vector<GuideHit> *> vertexGuide(V, nullptr);
    for (std::size_t guide = 0; guide < guideHits.size(); ++guide) {
        cancellationPoint();
        std::size_t bestVertex = 0;
        double bestError = 1e300;
        for (std::size_t m = 0; m < V; ++m) {
            cancellationPoint();
            double error = 0.0;
            for (std::size_t i = 0; i < n; ++i)
                error = std::max(error, distance(vertexPoint[i][m], guideHits[guide][i].point));
            if (error < bestError) bestError = error, bestVertex = m;
        }
        if (bestError <= 2e-6 * scale) vertexGuide[bestVertex] = &guideHits[guide];
        else if (activeGuide(options, guide))
            throw std::domain_error("loft: la posizione relativa di una curva guida cambia tra le sezioni; impossibile applicarne la tangenza");
    }

    // Una sola coordinata di deformazione fra guide reali: i tagli del
    // profilo non devono azzerarne la derivata e creare pieghe artificiali.
    struct GuideSpan { int left=-1, right=-1; double first=0, last=1; };
    std::vector<GuideSpan> guideSpans(M);
    std::vector<std::size_t> activeVertices;
    for(std::size_t m=0;m<V;++m)
        if(vertexGuide[m] && activeGuide(options,std::size_t(vertexGuide[m]-guideHits.data()))) activeVertices.push_back(m);
    if(activeVertices.size()>=2) for(std::size_t m=0;m<M;++m) {
        auto right=std::upper_bound(activeVertices.begin(),activeVertices.end(),m);
        if(!closed && (right==activeVertices.begin() || right==activeVertices.end()))continue;
        const auto r=right==activeVertices.end()?activeVertices.front():*right;
        const auto l=right==activeVertices.begin()?activeVertices.back():*(right-1);
        const double a=cuts[l],b=cuts[r]+(r<l?1.0:0.0),offset=m<l?1.0:0.0;
        guideSpans[m]={int(l),int(r),(cuts[m]+offset-a)/(b-a),(cuts[m+1]+offset-a)/(b-a)};
    }

    // NURBS compatibili per ogni tratto m: stesso grado, stessi nodi.
    // nurbs[m][i]
    std::vector<std::vector<BSplineCurve<3>>> nurbs(M);
    std::vector<std::vector<double>> leftBlend(M), rightBlend(M);
    for (std::size_t m = 0; m < M; ++m) {
        cancellationPoint();
        const bool spreadGuides=anyActiveGuide(options);
        int degree = options.startFaces.empty() && options.endFaces.empty() && !spreadGuides ? 1 : 3;
        for (std::size_t i = 0; i < n; ++i)
            for (const BSplineCurve<3> &b : rationalBezierPieces(*split[i][m].curve, split[i][m].range)) degree = std::max(degree, b.degree());
        std::vector<std::vector<BSplineCurve<3>>> bezier(n);
        std::vector<std::vector<double>> breaks(n);
        for (std::size_t i = 0; i < n; ++i) {
            cancellationPoint();
            bezier[i] = ruled ? standardBezierPieces(*split[i][m].curve, split[i][m].range, degree)
                              : detail::loftParameterPieces(*split[i][m].curve, split[i][m].range, degree);
            // Il taglio nel punto di una guida puo' lasciare una pezza di
            // pochi ulp con tutti i poli coincidenti alla precisione macchina.
            // Non e' una campata geometrica: rende nulla la tangente al bordo.
            // Elimina solo residui terminali minuscoli sia in parametro sia
            // in coordinate; conserva campate strette con geometria distinta.
            const double originalSpan = bezier[i].back().domain().hi - bezier[i].front().domain().lo;
            const auto roundoffPiece = [&](const BSplineCurve<3> &piece) {
                const double eps = std::numeric_limits<double>::epsilon();
                if (piece.domain().length() > 128*eps*originalSpan) return false;
                const Vec3 first = piece.poles().front();
                const double tolerance = 8*eps*std::max(1.0,norm(first));
                for (const Vec3 &pole : piece.poles()) if (distance(pole,first) > tolerance) return false;
                return true;
            };
            while (bezier[i].size()>1 && roundoffPiece(bezier[i].front())) bezier[i].erase(bezier[i].begin());
            while (bezier[i].size()>1 && roundoffPiece(bezier[i].back())) bezier[i].pop_back();

            // Conserva il parametro delle sezioni: ripartire i nodi secondo
            // la lunghezza delle pezze cambia le velocita' ai loro confini.
            // Su cerchi/ellissi cio' crea salti di normale nel loft anche
            // quando ogni sezione e' geometricamente liscia.
            const double start = bezier[i].front().domain().lo;
            const double span = bezier[i].back().domain().hi - start;
            breaks[i].push_back(0.0);
            for (std::size_t k = 0; k < bezier[i].size(); ++k)
                breaks[i].push_back(k + 1 == bezier[i].size() ? 1.0 :
                    (bezier[i][k].domain().hi - start) / span);
            // La normalizzazione puo' arrotondare un nodo interno su 0/1
            // o su quello adiacente. Mantieni campate strettamente positive,
            // muovendo soltanto il parametro normalizzato di pochi ulp;
            // i poli/pesi delle pezze, e quindi la geometria, restano esatti.
            for (std::size_t k=1;k+1<breaks[i].size();++k)
                breaks[i][k]=std::max(breaks[i][k],std::nextafter(breaks[i][k-1],1.0));
            for (std::size_t k=breaks[i].size()-2;k>0;--k)
                breaks[i][k]=std::min(breaks[i][k],std::nextafter(breaks[i][k+1],0.0));
        }
        if (!ruled)
            degree = detail::normalizeLoftParameterJoins(bezier, breaks);
        // Allinea gli arrotondamenti fra sezioni diverse, senza mai
        // accorpare due nodi distinti appartenenti alla stessa sezione.
        // L'unione di nodi quasi uguali senza allineamento introdurrebbe
        // campate spurie e salti di normale sui profili conici lisci.
        struct Break { double value; std::size_t section, index; };
        std::vector<Break> entries;
        for(std::size_t i=0;i<n;++i)
            for(std::size_t k=1;k+1<breaks[i].size();++k) entries.push_back({breaks[i][k],i,k});
        std::sort(entries.begin(),entries.end(),[](const Break &a,const Break &b) {
            if(a.value!=b.value) return a.value<b.value;
            return a.section<b.section;
        });
        std::vector<double> knots;
        std::vector<bool> used(n,false);
        for(const auto &entry:entries) {
            if(knots.empty() || entry.value-knots.back()>1e-9 || used[entry.section]) {
                if(knots.empty() || entry.value!=knots.back()) {
                    knots.push_back(entry.value); std::fill(used.begin(),used.end(),false);
                }
            }
            breaks[entry.section][entry.index]=knots.back();
            used[entry.section]=true;
        }
        for (std::size_t i = 0; i < n; ++i) {
            cancellationPoint();
            BSplineCurve<3> curve = joinBezierPieces(bezier[i], breaks[i]);
            for (double k : knots)
                if (curve.multiplicity(k) < degree) curve = curve.insertKnot(k, degree - curve.multiplicity(k));
            if (!options.startFaces.empty() || !options.endFaces.empty())
                for (int sample = 1; sample < 16; ++sample) {
                    const double knot = sample / 16.0;
                    // Sono ascisse aggiunte per la collocazione, non nodi
                    // geometrici: non creare una campata di pochi ulp accanto
                    // a un nodo sorgente. Quelli sorgenti restano tutti distinti.
                    const bool nearby = std::any_of(curve.knots().begin(), curve.knots().end(), [&](double at) {
                        return std::fabs(at - knot) <= 128 * std::numeric_limits<double>::epsilon();
                    });
                    if (!nearby)
                        curve = curve.insertKnot(knot);
                }
            nurbs[m].push_back(std::move(curve));
        }
        if (!ruled)
            detail::commonLoftDenominator(nurbs[m], anyActiveGuide(options), leftBlend[m], rightBlend[m],
                                          guideSpans[m].first, guideSpans[m].last);
        for (std::size_t i = 1; i < n; ++i)
            if (nurbs[m][i].knots() != nurbs[m][0].knots()) throw std::logic_error("loft: nodi delle sezioni non compatibili");
    }

    for(auto &row:nurbs) for(std::size_t i=0;i<n;++i) if(sections[i].point) {
        const auto &c=row[i];
        row[i]=BSplineCurve<3>(c.degree(),c.knots(),std::vector<Vec3>(c.poleCount(),*sections[i].point),c.weights());
    }

    // Parametri delle sezioni lungo il loft (distanze tra i baricentri).
    std::vector<double> v(n, 0.0);
    for (std::size_t i = 1; i < n; ++i) v[i] = v[i - 1] + distance(sections[i].centroid, sections[i - 1].centroid);
    if (v.back() > 0.0) {
        for (double &value : v) value /= v.back();
        v.back() = 1.0;
    } else if (!ruled) {
        throw std::domain_error("loft: due sezioni consecutive hanno lo stesso baricentro");
    }
    if (!guideParameters.empty()) {
        // La riparametrizzazione eredita esattamente il comportamento storico
        // con condizioni uniformi, ma pesa ogni guida con la propria influenza.
        double total = 0.0;
        for (std::size_t g = 0; g < guideParameters.size(); ++g) total += guideCondition(options, g).influence;
        const double blend = total / double(guideParameters.size());
        if (total > 0.0) for (std::size_t i = 1; i + 1 < n; ++i) {
            double guided = 0.0;
            for (std::size_t g = 0; g < guideParameters.size(); ++g) guided += guideCondition(options, g).influence * guideParameters[g][i];
            v[i] = (1.0 - blend) * v[i] + blend * guided / total;
        }
        for (std::size_t i = 1; i < n; ++i)
            if (v[i] <= v[i - 1] + 1e-8) throw std::domain_error("loft: l'influenza delle guide comprime due sezioni nello stesso parametro");
    }

    // Vertici: in tutte le sezioni se rigato, nella prima e nell'ultima se liscio.
    std::vector<Vec3> vertices;
    for (std::size_t i = 0; i < n; ++i)
        if (ruled || i == 0 || i + 1 == n)
            for (std::size_t m = 0; m < V; ++m) vertices.push_back(vertexPoint[i][m]);
    const auto vertexIndex = [&](std::size_t i, std::size_t m) { return int((ruled ? i : (i == 0 ? 0 : 1)) * V + m); };
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    // Spigoli trasversali: le curve delle sezioni (tutte se rigato, prima e ultima se liscio).
    std::map<std::pair<std::size_t, std::size_t>, int> sectionEdge;
    for (std::size_t i = 0; i < n; ++i) {
        cancellationPoint();
        if (!ruled && i != 0 && i + 1 != n) continue;
        for (std::size_t m = 0; m < M; ++m) {
            cancellationPoint();
            Body::BuildEdge edge;
            edge.start = vertexIndex(i, m);
            edge.end = vertexIndex(i, nextVertex(m));
            edge.curve = split[i][m].curve;
            edge.range = split[i][m].range;
            const double gap = distance(edge.curve->point(edge.range.hi), vertexPoint[i][nextVertex(m)]);
            if (gap > linearResolution()) edge.tolerance = 1.01 * gap;
            sectionEdge[{i, m}] = int(edges.size());
            edges.push_back(edge);
        }
    }
    // Poli (omogenei) del tratto m nella sezione i; gli estremi sono i vertici.
    const auto homogeneous = [&](std::size_t m, std::size_t i, int j, Vec3 &p, double &w) {
        const BSplineCurve<3> &c = nurbs[m][i];
        w = c.weight(j);
        p = c.poles()[std::size_t(j)];
        if (j == 0) {
            p = vertexPoint[i][m];
            if (ruled)
                w = 1.0;
        }
        if (j + 1 == c.poleCount()) {
            p = vertexPoint[i][nextVertex(m)];
            if (ruled)
                w = 1.0;
        }
    };
    if (ruled) {
        // Spigoli longitudinali rettilinei, una faccia per campata e tratto.
        std::vector<std::vector<int>> longitudinal(n - 1, std::vector<int>(V));
        for (std::size_t i = 0; i + 1 < n; ++i)
            for (std::size_t m = 0; m < V; ++m) {
                const Vec3 a = vertexPoint[i][m], b = vertexPoint[i + 1][m];
                if (distance(a, b) <= 1e-9 * scale) throw std::domain_error("loft: due sezioni si toccano");
                Body::BuildEdge edge;
                edge.start = vertexIndex(i, m);
                edge.end = vertexIndex(i + 1, m);
                edge.curve = std::make_shared<Line<3>>(a, normalized(b - a));
                edge.range = {0.0, distance(a, b)};
                longitudinal[i][m] = int(edges.size());
                edges.push_back(edge);
            }
        for (std::size_t i = 0; i + 1 < n; ++i)
            for (std::size_t m = 0; m < M; ++m) {
                const BSplineCurve<3> &c = nurbs[m][i];
                const int uCount = c.poleCount();
                std::vector<Vec3> poles(std::size_t(2 * uCount));
                std::vector<double> weights(poles.size());
                bool rational = false;
                for (int j = 0; j < uCount; ++j)
                    for (int s = 0; s < 2; ++s) {
                        homogeneous(m, i + std::size_t(s), j, poles[std::size_t(2 * j + s)], weights[std::size_t(2 * j + s)]);
                        rational = rational || std::fabs(weights[std::size_t(2 * j + s)] - 1.0) > 1e-15;
                    }
                Body::BuildFace face;
                face.surface = std::make_shared<BSplineSurface>(c.degree(), 1, c.knots(), std::vector<double>{0, 0, 1, 1}, uCount, 2, poles,
                                                                rational ? weights : std::vector<double>{});
                // Pezze piane (lati di tronchi di piramide): il piano esatto.
                if (SurfacePtr plane = planarEquivalent(*face.surface)) face.surface = plane;
                face.sense = true;
                face.loops.push_back({{sectionEdge.at({i, m}), true, nullptr, 0.0}, {longitudinal[i][nextVertex(m)], true, nullptr, 0.0},
                                      {sectionEdge.at({i + 1, m}), false, nullptr, 0.0}, {longitudinal[i][m], false, nullptr, 0.0}});
                sideLabels(m,i,i+1);
            faces.push_back(std::move(face));
            }
    } else {
        // G0 usa la normale interpolazione del loft. Attivare qui le quintiche
        // anche senza alcun vincolo di derivata era la causa dei rientri vicino
        // alla cucitura mostrati dai loft guidati.
        const bool endpointControlled = options.startContinuity != 0 || options.endContinuity != 0
                                     || anyActiveGuide(options);
        if (endpointControlled) {
            constexpr int q = 5;
            std::vector<double> vKnots(6, 0.0);
            for (std::size_t i = 1; i + 1 < n; ++i)
                vKnots.insert(vKnots.end(), 5, v[i]);
            vKnots.insert(vKnots.end(), 6, 1.0);
            int vCount = int(5 * (n - 1) + 1);
            const std::vector<double> originalVKnots = vKnots;
            std::vector<std::vector<Homogeneous>> startDerivatives(M), endDerivatives(M);
            for (std::size_t m = 0; m < M; ++m) {
                if (options.startContinuity == 1)
                    startDerivatives[m] = contactDerivatives(nurbs[m], options.startFaces, false, v[1] - v[0], options.startInfluence, scale,
                                                            guideHits, options, bool(sections.front().point));
                if (options.endContinuity == 1)
                    endDerivatives[m] = contactDerivatives(nurbs[m], options.endFaces, true, v[n - 1] - v[n - 2], options.endInfluence, scale,
                                                          guideHits, options, bool(sections.back().point));
            }
            // Un solo modulo per sezione: orientare ogni polo secondo il
            // proprio modulo e' nonlineare e cambia forma inserendo nodi.
            std::vector<double> commonSpeed(n);
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t first = i ? i - 1 : i, last = i + 1 < n ? i + 1 : i;
                commonSpeed[i] = distance(sections[last].centroid, sections[first].centroid) / (v[last] - v[first]);
            }
            const auto chordSpeed = coplanarLoftSpeed(sections, options, closed, nurbs);
            const auto interpolate = [&](std::size_t m, int j, std::vector<Vec3> &poles, std::vector<double> &weights, bool useGuide=true) {
                std::vector<Homogeneous> values(n);
                for (std::size_t i = 0; i < n; ++i) {
                    Vec3 p;
                    double w;
                    homogeneous(m, i, j, p, w);
                    values[i] = {w * p.x(), w * p.y(), w * p.z(), w};
                }
                if (chordSpeed) {
                    const Vec3 chord = nurbs[m][1].poles()[j] - nurbs[m][0].poles()[j];
                    commonSpeed[0] = commonSpeed[1] = (*chordSpeed)(chord);
                }
                const bool lastPole = j + 1 == nurbs[m][0].poleCount();
                const auto *guide = j == 0 ? vertexGuide[m] : lastPole ? vertexGuide[nextVertex(m)] : nullptr;
                // Il campo base e' indipendente dal numero di guide. Le
                // correzioni geometriche sono distribuite dopo l'inseguimento,
                // mantenendo la stessa definizione passando da una a piu' guide.
                if (!closed)
                    guide = nullptr;
                if(!useGuide) guide=nullptr;
                const auto condition = guide ? guideCondition(options, std::size_t(guide - guideHits.data())) : LoftGuideCondition{0, 0.0};
                const std::vector<Homogeneous> row =
                    hermiteRow(values, v, options.startReverse ? -sections.front().normal : sections.front().normal,
                               options.endReverse ? -sections.back().normal : sections.back().normal,
                               options.startFaces.empty() ? options.startContinuity : 0,
                               options.endFaces.empty() ? options.endContinuity : 0, options.startInfluence,
                               options.endInfluence, guide, condition.influence, condition.continuity,
                               startDerivatives[m].empty() ? nullptr : &startDerivatives[m][j],
                               endDerivatives[m].empty() ? nullptr : &endDerivatives[m][j], &commonSpeed);
                poles.clear();
                weights.clear();
                for (const Homogeneous &h : row) {
                    if (!(h[3] > 1e-12)) throw std::domain_error("loft: pesi non positivi con le condizioni alle estremita'");
                    poles.push_back(Vec3(h[0], h[1], h[2]) / h[3]);
                    weights.push_back(h[3]);
                }
                if(vKnots!=originalVKnots) {
                    const auto refined=refineLoftRow(BSplineCurve<3>(q,originalVKnots,poles,weights),vKnots);
                    poles=refined.poles();weights=refined.weights();
                }
            };
            std::vector<std::vector<Vec3>> vertexRows(V);
            std::vector<std::vector<double>> vertexWeights(V);
            std::vector<BSplineCurvePtr<3>> followed(V);
            for (std::size_t m=0;m<V;++m) if (vertexGuide[m] && activeGuide(options, std::size_t(vertexGuide[m] - guideHits.data()))) {
                std::vector<Vec3> row;std::vector<double> weights;
                if(m<M) interpolate(m,0,row,weights);
                else interpolate(M-1,nurbs[M-1][0].poleCount()-1,row,weights);
                const BSplineCurve<3> base(q,originalVKnots,row,weights);
                const std::size_t guide=std::size_t(vertexGuide[m]-guideHits.data());
                auto curve=followingGuide(options.guides[guide],guideHits[guide],v,base,guideCondition(options, guide).influence,scaledAccuracy(1e-9),scaledAccuracy(1e-6)*scale);
                followed[m]=std::make_shared<BSplineCurve<3>>(std::move(curve));
            }
            vKnots = detail::harmonizeLoftGuideKnots(followed,originalVKnots);
            vCount = int(vKnots.size()) - q - 1;
            for (auto &curve : followed)
                if (curve) curve = std::make_shared<BSplineCurve<3>>(refineLoftRow(*curve, vKnots));
            // Il campo guida attraversa anche i vertici geometrici intermedi:
            // non deve interrompersi dopo la prima pezza adiacente alla guida.
            std::vector<std::vector<Vec3>> guideDelta(V);
            std::vector<std::size_t> driven;
            for (std::size_t m = 0; m < V; ++m) if (followed[m]) {
                std::vector<Vec3> base; std::vector<double> weights;
                if (m < M) interpolate(m, 0, base, weights, false);
                else interpolate(M - 1, nurbs[M - 1][0].poleCount() - 1, base, weights, false);
                guideDelta[m].resize(vCount);
                for (int i=0;i<vCount;++i) guideDelta[m][i]=followed[m]->poles()[i]-base[i];
                driven.push_back(m);
            }
            std::vector<int> longitudinal(V);
            for (std::size_t m = 0; m < V; ++m) {
                if (m < M) interpolate(m, 0, vertexRows[m], vertexWeights[m]);
                else interpolate(M - 1, nurbs[M - 1][0].poleCount() - 1, vertexRows[m], vertexWeights[m]);
                if (!followed[m] && driven.size() >= 2) {
                    auto right=std::upper_bound(driven.begin(),driven.end(),m);
                    const std::size_t r=right==driven.end()?driven.front():*right;
                    const std::size_t l=right==driven.begin()?driven.back():*(right-1);
                    // Nei profili aperti propagare soltanto fra due guide.
                    if (closed || (right!=driven.begin() && right!=driven.end())) {
                        const double a=cuts[l],b=cuts[r]+(r<l?1.0:0.0);
                        const double at=cuts[m]+(m<l?1.0:0.0);
                        const double t=(at-a)/(b-a), blend=t*t*(3-2*t);
                        for(int i=0;i<vCount;++i)
                            vertexRows[m][i]+=(1-blend)*guideDelta[l][i]+blend*guideDelta[r][i];
                    }
                }
                if(followed[m]) {
                    vertexRows[m]=followed[m]->poles();
                    vertexWeights[m].assign(vertexRows[m].size(),1.0);
                }
                bool rational = false;
                for (double weight : vertexWeights[m]) rational = rational || std::fabs(weight - 1.0) > 1e-15;
                Body::BuildEdge edge;
                edge.start = vertexIndex(0, m);
                edge.end = vertexIndex(n - 1, m);
                edge.curve = std::make_shared<BSplineCurve<3>>(q, vKnots, vertexRows[m], rational ? vertexWeights[m] : std::vector<double>{});
                edge.range = {0.0, 1.0};
                longitudinal[m] = int(edges.size());
                edges.push_back(edge);
            }
            for (std::size_t m = 0; m < M; ++m) {
                const BSplineCurve<3> &c = nurbs[m][0];
                const int uCount = c.poleCount();
                const bool spreadGuides=anyActiveGuide(options)
                    && (guideHits.size()>1 || followed[m] || followed[nextVertex(m)]);
                const bool originalSpread = true;
                std::vector<Vec3> baseLeft,baseRight;std::vector<double> weightLeft,weightRight;
                if(spreadGuides) {
                    interpolate(m,0,baseLeft,weightLeft,!originalSpread);
                    interpolate(m,uCount-1,baseRight,weightRight,!originalSpread);
                }
                std::vector<Vec3> poles(std::size_t(uCount * vCount));
                std::vector<double> weights(poles.size());
                bool rational = false;
                for (int j = 0; j < uCount; ++j) {
                    std::vector<Vec3> row;
                    std::vector<double> rowWeights;
                    if (j == 0) row = vertexRows[m], rowWeights = vertexWeights[m];
                    else if (j + 1 == uCount) row = vertexRows[nextVertex(m)], rowWeights = vertexWeights[nextVertex(m)];
                    else {
                        interpolate(m,j,row,rowWeights,!originalSpread);
                        if(spreadGuides) {
                            // Prodotti Bernstein esatti W(u)*(1-H(u)), W(u)*H(u),
                            // H(t)=3t^2-2t^3 nel dominio fra guide reali: nessun
                            // azzeramento della derivata sui tagli intermedi;
                            // la correzione euclidea non dipende dai pesi del profilo.
                            const double leftCoefficient = leftBlend[m][j], rightCoefficient = rightBlend[m][j];
                            for(int i=0;i<vCount;++i) {
                                const auto &span=guideSpans[m];
                                const Vec3 left=span.left>=0?guideDelta[span.left][i]:vertexWeights[m][i]*vertexRows[m][i]-weightLeft[i]*baseLeft[i];
                                const Vec3 delta=span.right>=0?guideDelta[span.right][i]:vertexWeights[nextVertex(m)][i]*vertexRows[nextVertex(m)][i]-weightRight[i]*baseRight[i];
                                row[i] += (leftCoefficient * left + rightCoefficient * delta) / rowWeights[i];
                            }
                        }
                    }
                    for (int i = 0; i < vCount; ++i) {
                        poles[std::size_t(j * vCount + i)] = row[std::size_t(i)];
                        weights[std::size_t(j * vCount + i)] = rowWeights[std::size_t(i)];
                        rational = rational || std::fabs(rowWeights[std::size_t(i)] - 1.0) > 1e-15;
                    }
                }
                Body::BuildFace face;
                face.surface = std::make_shared<BSplineSurface>(c.degree(), q, c.knots(), vKnots, uCount, vCount, poles,
                                                                rational ? weights : std::vector<double>{});
                LoftGuideCondition boundaryConditions[2];
                for (int side=0;side<2;++side) {
                    const auto *hit=vertexGuide[side?nextVertex(m):m];
                    if(hit) {
                        boundaryConditions[side]=guideCondition(options,std::size_t(hit-guideHits.data()));
                        boundaryConditions[side].sourceIndex=int(hit-guideHits.data());
                    }
                }
                try {
                    face.surface=detail::constrainLoftGuides(std::static_pointer_cast<const BSplineSurface>(face.surface),
                        &boundaryConditions[0],&boundaryConditions[1],v,scale,
                        !options.startFaces.empty()?1:options.startContinuity,
                        !options.endFaces.empty()?1:options.endContinuity);
                } catch(const std::exception &failure) {
                    const int side=boundaryConditions[0].crossMode?0:1;
                    const auto *hit=vertexGuide[side?nextVertex(m):m];
                    const std::string message=failure.what();
                    throw std::domain_error(std::string("loft: ")+message+(message.find("[[loft-guide=")==std::string::npos
                        ?" [[loft-guide="+std::to_string(std::size_t(hit-guideHits.data()))+"]]":""));
                }
                // Verificare la superficie assemblata: inseguimento e
                // raffinamento delle guide possono alterare la G1 iniziale.
                for(bool end : {false,true}) {
                    const auto &contacts=end?options.endFaces:options.startFaces;
                    if(contacts.empty())continue;
                    const double at=end?v.back():v.front();
                    for(int sample=0;sample<=128;++sample) {
                        const double u=c.domain().lo+c.domain().length()*sample/128.0;
                        Vec3 d[9];face.surface->evaluate(u,at,2,d);
                        const bool apex=bool(sections[end?n-1:0].point);
                        const Vec3 normal=cross(d[Surface::derivativeIndex(1,apex?1:0,2)],d[Surface::derivativeIndex(0,1,2)]);
                        // Ai vertici collassati il piano tangente e' un
                        // limite; si verificano i campioni regolari vicini.
                        if(norm(normal)<=1e-12 && (sample==0 || sample==128))continue;
                        const Vec3 target=contactNormal(contacts,d[0],1e-6*scale);
                        if(!(norm(normal)>1e-12) || norm(cross(normalized(normal),target))>1e-4)
                            throw std::domain_error("loft: tangenza alla faccia non conservata dopo l'inseguimento delle guide");
                    }
                }
                if (SurfacePtr plane = planarEquivalent(*face.surface)) face.surface = plane;
                face.sense = true;
                // Le righe longitudinali condividono il parametro v della
                // superficie: conservarlo evita una riproiezione ambigua su
                // bordi che ripiegano o hanno una tangente quasi nulla.
                const bool splineSurface = face.surface->type() == SurfaceType::BSpline;
                const CurvePtr<2> right = splineSurface ? std::make_shared<Line<2>>(Vec2(1, 0), Vec2(0, 1)) : nullptr;
                const CurvePtr<2> left = splineSurface ? std::make_shared<Line<2>>(Vec2(0, 0), Vec2(0, 1)) : nullptr;
                face.loops.push_back({{sectionEdge.at({0, m}), true, nullptr, 0.0}, {longitudinal[nextVertex(m)], true, right, 0.0},
                                          {sectionEdge.at({n - 1, m}), false, nullptr, 0.0}, {longitudinal[m], false, left, 0.0}});
                sideLabels(m,0,n-1);
            faces.push_back(std::move(face));
            }
        } else {
        // Interpolazione di grado q con i nodi per media (NURBS Book, A9.1), in coordinate omogenee.
        const int q = std::min<int>(3, int(n) - 1);
        std::vector<double> vKnots(std::size_t(q + 1), 0.0);
        for (std::size_t j = 1; j + q < n; ++j) {
            cancellationPoint();
            double sum = 0.0;
            for (std::size_t k = j; k < j + std::size_t(q); ++k) sum += v[k];
            vKnots.push_back(sum / q);
        }
        vKnots.insert(vKnots.end(), std::size_t(q + 1), 1.0);
        std::vector<std::vector<double>> basis(n, std::vector<double>(n, 0.0));
        std::vector<double> ders(std::size_t(q + 1));
        for (std::size_t k = 0; k < n; ++k) {
            cancellationPoint();
            const int span = detail::findSpan(vKnots, q, int(n), v[k]);
            detail::basisFunctionDerivatives(vKnots, span, v[k], q, 0, ders.data());
            for (int j = 0; j <= q; ++j) basis[k][std::size_t(span - q + j)] = ders[std::size_t(j)];
        }
        const auto interpolate = [&](std::size_t m, int j, std::vector<Vec3> &poles, std::vector<double> &weights) {
            std::vector<std::vector<double>> rhs(n, std::vector<double>(4));
            for (std::size_t i = 0; i < n; ++i) {
                Vec3 p;
                double w;
                homogeneous(m, i, j, p, w);
                rhs[i] = {w * p.x(), w * p.y(), w * p.z(), w};
            }
            solveDense(basis, rhs);
            poles.clear();
            weights.clear();
            for (std::size_t i = 0; i < n; ++i) {
                if (!(rhs[i][3] > 1e-12)) throw std::domain_error("loft: pesi non positivi tra le sezioni (sezioni troppo diverse)");
                poles.push_back(Vec3(rhs[i][0], rhs[i][1], rhs[i][2]) / rhs[i][3]);
                weights.push_back(rhs[i][3]);
            }
        };
        // Righe dei vertici (una sola volta: condivise dai due tratti vicini).
        std::vector<std::vector<Vec3>> vertexRows(V);
        std::vector<int> longitudinal(V);
        for (std::size_t m = 0; m < V; ++m) {
            cancellationPoint();
            std::vector<double> weights;
            if (m < M) interpolate(m, 0, vertexRows[m], weights);
            else interpolate(M - 1, nurbs[M - 1][0].poleCount() - 1, vertexRows[m], weights);
            Body::BuildEdge edge;
            edge.start = vertexIndex(0, m);
            edge.end = vertexIndex(n - 1, m);
            edge.curve = std::make_shared<BSplineCurve<3>>(q, vKnots, vertexRows[m]);
            edge.range = {0.0, 1.0};
            longitudinal[m] = int(edges.size());
            edges.push_back(edge);
        }
        for (std::size_t m = 0; m < M; ++m) {
            cancellationPoint();
            const BSplineCurve<3> &c = nurbs[m][0];
            const int uCount = c.poleCount();
            std::vector<Vec3> poles(std::size_t(uCount) * n);
            std::vector<double> weights(poles.size());
            bool rational = false;
            for (int j = 0; j < uCount; ++j) {
                std::vector<Vec3> row;
                std::vector<double> rowWeights;
                if (j == 0) row = vertexRows[m], rowWeights.assign(n, 1.0);
                else if (j + 1 == uCount) row = vertexRows[nextVertex(m)], rowWeights.assign(n, 1.0);
                else interpolate(m, j, row, rowWeights);
                for (std::size_t i = 0; i < n; ++i) {
                    poles[std::size_t(j) * n + i] = row[i];
                    weights[std::size_t(j) * n + i] = rowWeights[i];
                    rational = rational || std::fabs(rowWeights[i] - 1.0) > 1e-15;
                }
            }
            Body::BuildFace face;
            face.surface = std::make_shared<BSplineSurface>(c.degree(), q, c.knots(), vKnots, uCount, int(n), poles, rational ? weights : std::vector<double>{});
            if (SurfacePtr plane = planarEquivalent(*face.surface)) face.surface = plane;
            face.sense = true;
            // Le righe longitudinali condividono il parametro v della
            // superficie: conservarlo evita una riproiezione ambigua su
            // bordi che ripiegano o hanno una tangente quasi nulla.
            const bool splineSurface = face.surface->type() == SurfaceType::BSpline;
            const CurvePtr<2> right = splineSurface ? std::make_shared<Line<2>>(Vec2(1, 0), Vec2(0, 1)) : nullptr;
            const CurvePtr<2> left = splineSurface ? std::make_shared<Line<2>>(Vec2(0, 0), Vec2(0, 1)) : nullptr;
            face.loops.push_back({{sectionEdge.at({0, m}), true, nullptr, 0.0}, {longitudinal[nextVertex(m)], true, right, 0.0},
                                  {sectionEdge.at({n - 1, m}), false, nullptr, 0.0}, {longitudinal[m], false, left, 0.0}});
            sideLabels(m,0,n-1);
            faces.push_back(std::move(face));
        }
        }
    }
    // Facce di testa: uscenti verso -n nella prima sezione, +n nell'ultima (i loop girano attorno a n).
    if (closed && capPlanes.size() == 2) {
        for (int cap = 0; cap < 2; ++cap) {
            cancellationPoint();
            const std::size_t i = cap == 0 ? 0 : n - 1;
            if(sections[i].point)continue;
            Body::BuildFace face;
            face.surface = std::make_shared<Plane>(capPlanes[std::size_t(cap)]);
            face.sense = cap == 1;
            std::vector<Body::BuildFin> fins;
            if (cap == 1)
                for (std::size_t m = 0; m < M; ++m) fins.push_back({sectionEdge.at({i, m}), true, nullptr, 0.0});
            else
                for (std::size_t m = M; m-- > 0;) fins.push_back({sectionEdge.at({i, m}), false, nullptr, 0.0});
            face.loops.push_back(std::move(fins));
            if(labels)emitted.push_back({cap==0?"cap.start":"cap.end"});
            faces.push_back(std::move(face));
        }
    }
    std::vector<bool> removed(edges.size(),false);
    for(std::size_t i=0;i<n;++i) if(sections[i].point) {
        const int apex=vertexIndex(i,0);
        for(std::size_t m=0;m<M;++m)removed[sectionEdge.at({i,m})]=true;
        for(auto &e:edges) for(int *v : {&e.start,&e.end})
            if(*v>=vertexIndex(i,0) && *v<=vertexIndex(i,V-1))*v=apex;
    }
    if(std::any_of(removed.begin(),removed.end(),[](bool v){return v;})) {
        std::vector<int> mapping(edges.size(),-1);std::vector<Body::BuildEdge> kept;
        for(std::size_t i=0;i<edges.size();++i)if(!removed[i]){mapping[i]=int(kept.size());kept.push_back(edges[i]);}
        edges=std::move(kept);
        for(auto &face:faces)for(auto &loop:face.loops) {
            loop.erase(std::remove_if(loop.begin(),loop.end(),[&](const auto &fin){return removed[fin.edge];}),loop.end());
            for(auto &fin:loop)fin.edge=mapping[fin.edge];
        }
        std::vector<int> vm(vertices.size(),-1);std::vector<Vec3> keptVertices;
        for(auto &e:edges)for(int *v : {&e.start,&e.end}) {
            if(vm[*v]<0){vm[*v]=int(keptVertices.size());keptVertices.push_back(vertices[*v]);}
            *v=vm[*v];
        }
        vertices=std::move(keptVertices);
    }
    if (options.mergeTangentFaces) detail::mergeLoftTangentFaces(vertices, edges, faces, labels ? &emitted : nullptr);
    Body body = closed && capPlanes.size() == 2 ? Body::build(vertices, edges, faces) : Body::buildSheet(vertices, edges, faces);
    detail::PCurveChecks fitted;
    detail::PCurveChecks::compute(body, pCurveTolerance(), &fitted);
    const auto issues = fitted.check(body, {});
    if (!issues.empty()) throw std::domain_error("loft: risultato non valido (" + describe(issues.front().code) + ": " + issues.front().message + ")");
    // Pezze sulla stessa superficie (i lati piani di un loft rigato divisi dalle
    // frazioni di lunghezza delle altre sezioni) e spigoli allineati: una faccia e
    // un edge (come dopo le booleane).
    // Una NURBS chiusa ma non periodica conserva una cucitura di parametro.
    // UnifySameDomain la cancellerebbe lasciando loop non triangolabili.
    if (options.mergeTangentFaces) for (const auto id : body.edges()) {
        const auto &edge=body.edge(id);
        if (edge.forward.valid() && edge.backward.valid() && body.finFace(edge.forward)==body.finFace(edge.backward)) {
            if(labels)*labels=std::move(emitted);
            return body;
        }
    }
    BodyHistory unified;
    Body result=unifySameDomain(body,1e-6,labels?&unified:nullptr);
    if(labels)*labels=detail::transportLabels(emitted,unified);
    return result;
}


// Chiusura delle sezioni: budget di connessione in mm, indipendente
// dall'origine del modello e del frame della sezione.
bool sectionClosed(const LoftSection &s) {
    const double connectionTolerance = scaledAccuracy(1e-6);
    if (!s.path.empty()) {
        const auto pieces = chainPieces(s.path, connectionTolerance);
        const Vec3 a = pieces.front().curve->point(pieces.front().range.lo), b = pieces.back().curve->point(pieces.back().range.hi);
        return distance(a,b) <= connectionTolerance;
    }
    if (s.loop.segments.empty()) throw std::domain_error("loft: sezione vuota");
    const ProfileSegment &a = s.loop.segments.front(), &b = s.loop.segments.back();
    return distance(a.start(), b.end()) <= connectionTolerance;
}

Piece reversedPiece(const Piece &p) { return {reversedCurve(p.curve), {-p.range.hi, -p.range.lo}, p.source}; }

void reverseChain(std::vector<Piece> &pieces) {
    std::vector<Piece> result;
    for (auto it = pieces.rbegin(); it != pieces.rend(); ++it) result.push_back(reversedPiece(*it));
    pieces = std::move(result);
}

Vec3 chainStart(const std::vector<Piece> &pieces) { return pieces.front().curve->point(pieces.front().range.lo); }
Vec3 chainEnd(const std::vector<Piece> &pieces) { return pieces.back().curve->point(pieces.back().range.hi); }

// Tratti di una catena 3D, nell'ordine dato e girati in modo che ognuno
// cominci dove finisce il precedente (estremi entro `tolerance`). Le eliche
// esatte (non tipi di edge) diventano la loro B-spline entro 1e-9.
std::vector<Piece> chainPieces(const std::vector<PathSegment> &chain, double tolerance) {
    if (chain.empty()) throw std::domain_error("superficie rigata: catena vuota");
    std::vector<Piece> pieces;
    for (const PathSegment &segment : chain) {
        cancellationPoint();
        if (!segment.curve || !(segment.range.length() > 0.0)) throw std::domain_error("superficie rigata: tratto non valido");
        CurvePtr<3> curve = segment.curve;
        if (curve->type() == CurveType::Other) {
            const auto *helix = dynamic_cast<const HelixCurve *>(curve.get());
            if (!helix) throw std::domain_error("superficie rigata: tipo di curva non gestito");
            curve = std::make_shared<BSplineCurve<3>>(helixBSpline(*helix, 1e-9));
        }
        pieces.push_back({curve, segment.range, int(pieces.size())});
    }
    const auto start = [](const Piece &p) { return p.curve->point(p.range.lo); };
    const auto end = [](const Piece &p) { return p.curve->point(p.range.hi); };
    if (pieces.size() > 1) {
        const Piece &second = pieces[1];
        const double keep = std::min(distance(end(pieces[0]), start(second)), distance(end(pieces[0]), end(second)));
        const double flip = std::min(distance(start(pieces[0]), start(second)), distance(start(pieces[0]), end(second)));
        if (flip < keep) pieces[0] = reversedPiece(pieces[0]);
    }
    for (std::size_t k = 1; k < pieces.size(); ++k) {
        cancellationPoint();
        const Vec3 previous = end(pieces[k - 1]);
        if (distance(previous, start(pieces[k])) <= tolerance) continue;
        if (distance(previous, end(pieces[k])) <= tolerance) pieces[k] = reversedPiece(pieces[k]);
        else throw std::domain_error("superficie rigata: i tratti di una catena non sono consecutivi");
    }
    return pieces;
}

// Normale di Newell del loop campionato (meta' dell'area vettoriale).
Vec3 newellNormal(const std::vector<Piece> &pieces, const Vec3 &centroid) {
    std::vector<Vec3> samples;
    for (const Piece &p : pieces)
        for (int k = 0; k < 64; ++k) samples.push_back(p.curve->point(p.range.lo + p.range.length() * k / 64.0) - centroid);
    Vec3 sum;
    for (std::size_t k = 0; k < samples.size(); ++k) sum += cross(samples[k], samples[(k + 1) % samples.size()]);
    return 0.5 * sum;
}


}

std::vector<PathSegment> loftSectionPath(const LoftSection &section) {
    std::vector<PathSegment> result;
    if (!section.path.empty()) {
        for (const auto &piece : chainPieces(section.path, 1e-6)) result.push_back({piece.curve, piece.range});
    } else for (const auto &piece : section.loop.segments)
        result.push_back({embedCurve(piece.curve, section.frame), piece.range});
    if (result.empty()) throw std::domain_error("loft: sezione vuota");
    return result;
}

std::vector<Vec3> detail::loftSnapPoints(const std::vector<PathSegment> &profile,
                                          const std::vector<PathSegment> &targets) {
    std::vector<Vec3> points;
    if (targets.empty()) return points;
    const double tolerance = linearResolution();
    Box bounds;
    std::vector<Box> boxes;
    for (const auto &piece : profile) {
        boxes.push_back(curveBox(*piece.curve, piece.range).padded(tolerance));
        bounds.add(boxes.back());
    }
    for (const auto &target : targets) {
        cancellationPoint();
        if (!target.curve) continue;
        try {
            const auto box = curveBox(*target.curve, target.range);
            if (!bounds.overlaps(box)) continue;
            for (std::size_t i = 0; i < profile.size(); ++i) {
                if (!boxes[i].overlaps(box)) continue;
                const auto &piece = profile[i];
                // Anche lungo un bordo coincidente rimangono agganciabili i vertici.
                for (double t : {target.range.lo, target.range.hi}) {
                    const auto q = projectPoint(*piece.curve, target.curve->point(t), piece.range);
                    if (q.distance <= tolerance) points.push_back(q.point);
                }
                // Il parametro cercato appartiene alla sezione, anche per un
                // bordo 3D trasversale. Usa la stessa verifica 3D delle guide.
                Section other;
                other.pieces.push_back({target.curve, target.range});
                try {
                    const bool line = target.curve->type() == CurveType::Line;
                    for (double t : spatialGuideParameters(piece, other, tolerance, line))
                        points.push_back(piece.curve->point(t));
                } catch (const std::domain_error &) {
                    // Una sovrapposizione non determina un'intersezione isolata.
                }
            }
        } catch (const std::domain_error &) {
            // Un bordo esterno non valutabile non deve impedire il trascinamento.
        }
    }
    return points;
}

Vec3 loftSectionPoint(const LoftSection &section, double fraction) {
    if (!std::isfinite(fraction) || fraction < 0.0 || fraction > 1.0)
        throw std::domain_error("loft: posizione di corrispondenza non valida");
    if(section.point)return *section.point;
    const auto path = loftSectionPath(section);
    LengthCache cache;
    std::vector<double> lengths; double total = 0.0;
    for (const auto &p : path) { lengths.push_back(cache.get(*p.curve, p.range, 1e-13)); total += lengths.back(); }
    if (!(total > 1e-9)) throw std::domain_error("loft: sezione di lunghezza nulla");
    double target = fraction * total;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (target <= lengths[i] || i+1 == path.size()) {
            const auto &p = path[i];
            return p.curve->point(parameterAtLength({p.curve,p.range,-1}, std::clamp(target,0.0,lengths[i]), cache));
        }
        target -= lengths[i];
    }
    throw std::logic_error("loft: ascissa non trovata");
}

double loftSectionFraction(const LoftSection &section, const Vec3 &point) {
    if(section.point) {
        if(distance(*section.point,point)>linearResolution())throw std::domain_error("loft: punto diverso dalla sezione");
        return 0.0;
    }
    Section s;
    for (const auto &p : loftSectionPath(section)) s.pieces.push_back({p.curve,p.range,-1});
    LengthCache cache;
    return sectionProgress(s, point, 1e-6, sectionClosed(section), cache);
}

std::vector<std::vector<Vec3>> loftCorrespondenceDefaults(const std::vector<LoftSection> &input, const LoftOptions &options, std::vector<bool> *canonicalReverse) {
    const auto sections = detail::prepareLoftSections(input);
    if (sections.size() < 2) throw std::domain_error("loft: servono almeno due sezioni");
    const auto first=std::find_if(sections.begin(),sections.end(),[](const auto &s){return !s.point;});
    if(first==sections.end())throw std::domain_error("loft: serve almeno una sezione curva");
    const bool closed = sectionClosed(*first);
    for (const auto &s : sections) if (!s.point && sectionClosed(s) != closed)
        throw std::domain_error("loft: sezioni aperte e chiuse non compatibili");
    const auto prepared = prepareLoft(sections, options, closed, false);
    std::vector<std::vector<Vec3>> result;
    if (canonicalReverse) canonicalReverse->clear();
    for (const auto &s : prepared.sections) {
        if(s.point){result.push_back(std::vector<Vec3>(closed?1:2,*s.point));if(canonicalReverse)canonicalReverse->push_back(false);continue;}
        if (canonicalReverse) {
            const auto path = loftSectionPath(sections[result.size()]);
            const auto &piece = s.pieces.front();
            const double t = piece.range.lo + piece.range.length() * 1e-5;
            const auto point = piece.curve->point(t);
            double best = 1e300; Vec3 tangent;
            for (const auto &p : path) {
                const auto hit = projectPoint(*p.curve, point, p.range);
                if (hit.distance < best) { best = hit.distance; tangent = p.curve->derivative(hit.parameter); }
            }
            canonicalReverse->push_back(dot(tangent, piece.curve->derivative(t)) < 0);
        }
        result.push_back({s.pieces.front().curve->point(s.pieces.front().range.lo)});
        if (!closed) result.back().push_back(s.pieces.back().curve->point(s.pieces.back().range.hi));
    }
    return result;
}

Body loftSolid(const std::vector<LoftSection> &sections, bool ruled, FaceAliases *labels) {
    if(labels)labels->clear();
    LoftOptions options;
    options.ruled = ruled;
    return loftSolid(sections, options, labels);
}

Body loftSolid(const std::vector<LoftSection> &input, const LoftOptions &options, FaceAliases *labels) {
    if(labels)labels->clear();
    const auto sections = detail::prepareLoftSections(input);
    for (const LoftSection &s : sections) {
        cancellationPoint();
        if (!s.point && !sectionClosed(s)) throw std::domain_error("loft: una sezione non e' un contorno chiuso");
    }
    return loft(sections, options, true, true, labels);
}

Body loftSheet(const std::vector<LoftSection> &sections, bool ruled, FaceAliases *labels) {
    if(labels)labels->clear();
    LoftOptions options;
    options.ruled = ruled;
    return loftSheet(sections, options, labels);
}

Body loftSheet(const std::vector<LoftSection> &input, const LoftOptions &options, FaceAliases *labels) {
    if(labels)labels->clear();
    const auto sections = detail::prepareLoftSections(input);
    if (sections.empty()) throw std::domain_error("loft: servono almeno due sezioni");
    const auto first=std::find_if(sections.begin(),sections.end(),[](const auto &s){return !s.point;});
    if(first==sections.end())throw std::domain_error("loft: serve almeno una sezione curva");
    const bool closed = sectionClosed(*first);
    for (const LoftSection &s : sections)
        if (!s.point && sectionClosed(s) != closed)
            throw std::domain_error("loft: le sezioni di una lamina devono essere tutte chiuse (tubo) o tutte aperte");
    return loft(sections, options, closed, false, labels);
}

Body ruledSurface(const std::vector<PathSegment> &first, const std::vector<PathSegment> &second, FaceAliases *labels) {
    if(labels)labels->clear();
    LoftOptions options;
    options.ruled = true;
    return ruledSurface(first, second, options, labels);
}

namespace {
PreparedLoft prepareRuled(const std::vector<PathSegment> &first, const std::vector<PathSegment> &second,
                          const LoftOptions &inputOptions, bool &closed) {
    if (!inputOptions.correspondencePoints.empty() || !inputOptions.reverseSections.empty())
        throw std::domain_error("superficie rigata: usare loftSheet per corrispondenze manuali");
    // Scala dai campioni delle due catene (prima di concatenarle: serve alla tolleranza).
    Vec3 lo(1e300, 1e300, 1e300), hi(-1e300, -1e300, -1e300);
    for (const std::vector<PathSegment> *chain : {&first, &second})
        for (const PathSegment &segment : *chain) {
            cancellationPoint();
            if (!segment.curve) throw std::domain_error("superficie rigata: tratto non valido");
            for (int k = 0; k <= 16; ++k) {
                const Vec3 p = segment.curve->point(segment.range.lo + segment.range.length() * k / 16.0);
                lo = Vec3(std::min(lo.x(), p.x()), std::min(lo.y(), p.y()), std::min(lo.z(), p.z()));
                hi = Vec3(std::max(hi.x(), p.x()), std::max(hi.y(), p.y()), std::max(hi.z(), p.z()));
            }
        }
    const double scale = std::max(1.0, distance(lo, hi));
    const double tolerance = 1e-6 * scale;
    std::vector<Section> sections(2);
    sections[0].pieces = chainPieces(first, tolerance);
    sections[1].pieces = chainPieces(second, tolerance);
    closed = distance(chainStart(sections[0].pieces), chainEnd(sections[0].pieces)) <= tolerance;
    if (closed != (distance(chainStart(sections[1].pieces), chainEnd(sections[1].pieces)) <= tolerance))
        throw std::domain_error("superficie rigata: le due catene devono essere entrambe aperte o entrambe chiuse");
    for (Section &s : sections) s.centroid = sectionCentroid(s.pieces);
    if (closed) {
        // Stesso verso di rotazione (normali di Newell), partenza della seconda
        // nel punto piu' vicino alla partenza della prima.
        const Vec3 a = newellNormal(sections[0].pieces, sections[0].centroid), b = newellNormal(sections[1].pieces, sections[1].centroid);
        if (!(norm(a) > 1e-12 * scale * scale) || !(norm(b) > 1e-12 * scale * scale))
            throw std::domain_error("superficie rigata: verso di rotazione di una catena chiusa non determinabile");
        if (dot(a, b) < 0.0) reverseChain(sections[1].pieces);
        sections[0].normal = normalized(a);
        sections[1].normal = normalized(dot(a, b) < 0.0 ? -b : b);
        // Partenza come nel loft rigato: il vertice della seconda nella
        // direzione (dal baricentro) della partenza della prima; il punto piu'
        // vicino in 3D cadeva a meta' di un lato con sezioni di misura diversa
        // o spostate, e la superficie si torceva.
        alignStart(sections[1], chainStart(sections[0].pieces) - sections[0].centroid);
    } else {
        // L'inizio della seconda dalla parte dell'inizio della prima.
        const Vec3 a0 = chainStart(sections[0].pieces), a1 = chainEnd(sections[0].pieces);
        const Vec3 b0 = chainStart(sections[1].pieces), b1 = chainEnd(sections[1].pieces);
        if (distance(a0, b0) + distance(a1, b1) > distance(a0, b1) + distance(a1, b0)) reverseChain(sections[1].pieces);
    }
    for (std::size_t i = 0; i < 2; ++i) {
        cancellationPoint();
        const int continuity = i == 0 ? inputOptions.startContinuity : inputOptions.endContinuity;
        const auto &contacts = i == 0 ? inputOptions.startFaces : inputOptions.endFaces;
        if (continuity == 0 || !contacts.empty()) continue;
        Vec3 normal = newellNormal(sections[i].pieces, sections[i].centroid);
        if (!(norm(normal) > 1e-12 * scale * scale)) normal = sections[1].centroid - sections[0].centroid;
        if (!(norm(normal) > 1e-12 * scale)) throw std::domain_error("superficie rigata: direzione tra i profili non determinabile");
        if (dot(normal, sections[1].centroid - sections[0].centroid) < 0.0) normal = -normal;
        sections[i].normal = normalized(normal);
    }
    return {std::move(sections), {}, scale, {}, {}};
}

SurfaceTangencies profileTangencies(const PreparedLoft &prepared, const LoftOptions &options, bool closed) {
    SurfaceTangencies result;
    const auto &sections = prepared.sections;
    LoftSplit split;
    if (!options.startFaces.empty() || !options.endFaces.empty())
        split = splitLoftSections(sections, options, closed, prepared.scale, prepared.guideHits);
    for (bool end : {false, true}) {
        const int order = end ? options.endContinuity : options.startContinuity;
        if (!order || (end ? options.endInfluence : options.startInfluence) <= 0) continue;
        const auto &section = end ? sections.back() : sections.front();
        const auto &neighbor = sections[end ? sections.size() - 2 : 1];
        const auto &faces = end ? options.endFaces : options.startFaces;
        const bool reverse = end ? options.endReverse : options.startReverse;
        // La derivata V cresce dalla prima all'ultima sezione. La maniglia
        // all'ultima sezione parte dal bordo e rientra nella pezza.
        const Vec3 axis = end != reverse ? -section.normal : section.normal;
        const auto &pieces = faces.empty() ? section.pieces : (end ? split.pieces.back() : split.pieces.front());
        const std::size_t count = std::min<std::size_t>(pieces.size(), 12);
        for (std::size_t k = 0; k < count; ++k) {
            const auto index = k * pieces.size() / count;
            const auto &piece = pieces[index];
            const int samples = pieces.size() == 1 && !section.point ? 3 : 1;
            for (int i = 0; i < samples; ++i) {
                const double fraction = (i + 0.5) / samples;
                const double t = piece.range.lo + fraction * piece.range.length();
                const Vec3 p = section.point ? *section.point : piece.curve->point(t);
                Vec3 direction = axis;
                if (!faces.empty()) {
                    // Direzione di contatto nel piano locale, prima del fit.
                    const auto &other = split.pieces[end ? sections.size() - 2 : 1][index];
                    const Vec3 next = neighbor.point ? *neighbor.point :
                        other.curve->point(other.range.lo + fraction * other.range.length());
                    const Vec3 natural = next - p;
                    const Vec3 normal = contactNormal(faces, p, 1e-6 * prepared.scale);
                    direction = section.point ? natural - dot(natural, normal) * normal
                                              : contactDirection(natural, normal, piece.curve->derivative(t));
                }
                if (norm(direction) > 1e-12) result.push_back({p, normalized(direction), order});
            }
            if (section.point && faces.empty()) break;
        }
    }
    return result;
}
}

Body ruledSurface(const std::vector<PathSegment> &first, const std::vector<PathSegment> &second, const LoftOptions &inputOptions, FaceAliases *labels) {
    if (labels) labels->clear();
    bool closed;
    const auto prepared = prepareRuled(first, second, inputOptions, closed);
    LoftOptions options = inputOptions;
    options.ruled = true;
    return loftCore(prepared.sections, options, closed, {}, prepared.scale, {}, {}, labels);
}

SurfaceTangencies ruledTangencies(const std::vector<PathSegment> &first, const std::vector<PathSegment> &second,
                                  const LoftOptions &options) {
    bool closed;
    const auto prepared = prepareRuled(first, second, options, closed);
    return profileTangencies(prepared, options, closed);
}

SurfaceTangencies loftTangencies(const std::vector<LoftSection> &input, const LoftOptions &options) {
    const auto sections = detail::prepareLoftSections(input);
    const auto first = std::find_if(sections.begin(), sections.end(), [](const auto &s) { return !s.point; });
    if (first == sections.end() || sections.size() < 2) return {};
    const bool closed = sectionClosed(*first);
    for (const auto &section : sections)
        if (!section.point && sectionClosed(section) != closed) return {};
    const auto prepared = prepareLoft(sections, options, closed, false);
    auto result = profileTangencies(prepared, options, closed);
    if (options.ruled && !options.startContinuity && !options.endContinuity) return result;
    for (std::size_t g = 0; g < prepared.guideHits.size(); ++g) {
        if (!activeGuide(options, g)) continue;
        const auto condition = guideCondition(options, g);
        const auto &hits = prepared.guideHits[g];
        // Solo il tratto compreso fra le sezioni, anche se la guida e' inversa.
        const bool increasing = hits.front().progress < hits.back().progress;
        const auto &a = increasing ? hits.front() : hits.back();
        const auto &b = increasing ? hits.back() : hits.front();
        const auto index = (a.segment + b.segment) / 2;
        const auto &piece = options.guides[g][index];
        const double lo = index == a.segment ? a.parameter : piece.range.lo;
        const double hi = index == b.segment ? b.parameter : piece.range.hi;
        const double t = (lo + hi) / 2;
        const Vec3 p = piece.curve->point(t);
        const Vec3 tangent = piece.curve->derivative(t);
        if (norm(tangent) > 1e-12)
            result.push_back({p, normalized(increasing ? tangent : -tangent), condition.continuity});
        if (condition.crossMode == 1)
            result.push_back({p, normalized(condition.reverse ? -condition.profileNormal : condition.profileNormal), 1});
        if (condition.crossMode == 2) {
            const Vec3 normal = contactNormal(condition.faces, p, 1e-6 * prepared.scale);
            const auto &profile = prepared.sections.front().pieces;
            const bool right = distance(chainEnd(profile), hits.front().point) < distance(chainStart(profile), hits.front().point);
            const auto &edge = right ? profile.back() : profile.front();
            const Vec3 du = edge.curve->derivative(right ? edge.range.hi : edge.range.lo);
            Vec3 transverse = cross(tangent, normal);
            if (dot(transverse, du) < 0) transverse = -transverse;
            if (norm(transverse) > 1e-12) result.push_back({p, normalized(transverse), 1});
        }
    }
    return result;
}

}

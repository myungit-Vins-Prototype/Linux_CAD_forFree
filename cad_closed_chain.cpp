#include "cad_closed_chain.h"
#include "cad_datum.h"
#include "fk_precision.h"
#include <QSet>
#include <algorithm>
#include <cmath>

namespace ForgeCad {
using namespace Kernel;

QString solveClosedChain(const AssemblyMate &chain, int owner, const QVector<SketchObject> &sketches,
                         const QVector<ExtrusionObject> &bodies, ClosedChainSolution &result) {
    result = {};
    const int count = int(chain.chainAngles.size()) + 2;
    if (chain.kind != MateKind::ClosedChain || count < 3 || count > 12 || chain.refs.size() != 2*(count+1)
        || chain.chainPlane < 0 || chain.chainPlane > 2)
        return QStringLiteral("Definizione della catena incompleta.");
    const Vec3 normal = chain.chainPlane == 0 ? Vec3(0,0,1) : chain.chainPlane == 1 ? Vec3(0,-1,0) : Vec3(1,0,0);
    const auto project = [&](Vec3 p) { return p - dot(p,normal)*normal; };
    const double tol = linearResolution();
    ClosedChainSolution solution;
    QVector<Vec3> points;
    QVector<double> lengths;
    QSet<int> seen;
    QSet<quint64> identities;
    for (int i = 0; i < chain.refs.size(); ++i) {
        const auto &ref = chain.refs[i];
        if ((ref.kind != 3 && ref.kind != 5) || ref.index < 0 || ref.index >= owner || ref.index >= bodies.size())
            return QStringLiteral("Perno %1 mancante. Scegli un vertice o una faccia cilindrica.").arg(i+1);
        const auto &source = bodies[ref.index];
        if (!source.forgeBody || !source.solid || (ref.featureId && ref.featureId != source.featureId))
            return QStringLiteral("Il solido del perno %1 non è disponibile.").arg(i+1);
        if (i%2 == 0) {
            if (seen.contains(ref.index) || (source.modelBodyId && identities.contains(source.modelBodyId)))
                return QStringLiteral("Telaio e aste devono essere componenti distinti.");
            seen.insert(ref.index);
            identities.insert(source.modelBodyId);
            if (i > 0) solution.links.append(ref.index);
        } else if (chain.refs[i-1].index != ref.index) return QStringLiteral("I due perni devono appartenere allo stesso solido.");
        ResolvedRef resolved;
        QString error;
        if (!resolveGeometryRef(ref,owner,sketches,bodies,resolved,&error,GeometryRefTopology::RequireName))
            return QStringLiteral("Perno %1 · %2").arg(i+1).arg(error);
        if (!resolved.hasPoint && (!resolved.hasLine || norm(cross(resolved.direction,normal)) > angularResolution()))
            return QStringLiteral("Perno %1 · serve un vertice o un asse normale al piano scelto.").arg(i+1);
        const auto p = project(resolved.point);
        if (!isFinite(p)) return QStringLiteral("Posizione del perno non valida.");
        if (i%2) {
            const double length = distance(p,points.last());
            if (length <= tol) return QStringLiteral("I due perni coincidono nel piano.");
            lengths.append(length);
        }
        points.append(p);
    }
    const auto start = points[0], end = points[1];
    const Vec3 x = (end-start)/lengths[0], y = cross(normal,x);
    solution.pins.append(start);
    for (int i = 0; i < count-2; ++i) {
        if (!std::isfinite(chain.chainAngles[i])) return QStringLiteral("Angolo motore non valido.");
        const double a = std::remainder(chain.chainAngles[i],360.)*(M_PI/180.);
        solution.pins.append(solution.pins.last() + lengths[i+1]*(std::cos(a)*x + std::sin(a)*y));
    }
    // Chiusura analitica con le ultime due aste. La forma fattorizzata
    // dell'altezza evita cancellazioni vicino al punto morto.
    const Vec3 last = solution.pins.last();
    const double d = distance(last,end), a = lengths[count-1], b = lengths[count];
    if (d <= tol) return QStringLiteral("Ultimi perni sovrapposti. La chiusura è indeterminata o impossibile.");
    if (d > a+b+tol || d < std::abs(a-b)-tol)
        return QStringLiteral("Catena aperta · distanza %1 mm, intervallo ammesso %2–%3 mm.")
            .arg(d,0,'g',8).arg(std::abs(a-b),0,'g',8).arg(a+b,0,'g',8);
    const Vec3 dir = (end-last)/d;
    const double along = .5*(d + (a-b)*(a+b)/d);
    const double h = .5*std::sqrt(std::max(0.,(a+b-d)*(a+b+d)*(d-std::abs(a-b))*(d+std::abs(a-b))))/d;
    solution.tangent = h <= tol;
    solution.pins.append(last + along*dir + (chain.reverse ? -h : h)*cross(normal,dir));
    solution.pins.append(end);
    for (int i = 0; i < count; ++i) {
        const auto p = points[2*i+2], q = points[2*i+3];
        const Vec3 u = q-p, v = solution.pins[i+1]-solution.pins[i];
        const double angle = std::atan2(dot(normal,cross(u,v)),dot(u,v));
        const auto pose = Transform3::translation(solution.pins[i]-p)*Transform3::rotation(p,normal,angle);
        const auto other = pose.applyToPoint(q);
        if (!isFinite(other) || distance(other,solution.pins[i+1]) > tol || norm(other) > kSizeBox)
            return QStringLiteral("Fermata la chiusura · perno fuori tolleranza o fuori modello.");
        solution.poses.append(pose);
    }
    result = std::move(solution);
    return {};
}
}

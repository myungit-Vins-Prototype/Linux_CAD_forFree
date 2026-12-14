#include "cad_assembly.h"
#include "cad_closed_chain.h"
#include "fk_precision.h"
#include <algorithm>
#include <cmath>

namespace ForgeCad {
using namespace Kernel;

const MateMode &mateMode(MateKind kind) {
    static const QVector<MateMode> modes{
        {},
        {"Facce e piani", {"Faccia mobile", "Piano fisso"}, {DatumRolePlane, DatumRolePlane},
         "Allinea le normali. La distanza è misurata lungo la normale fissa. Usa zero per la coincidenza."},
        {"Punti coincidenti", {"Vertice mobile", "Punto fisso"}, {DatumRolePoint, DatumRolePoint},
         "Porta il vertice sul punto senza ruotare il corpo."},
        {"Punto su piano", {"Vertice mobile", "Piano fisso"}, {DatumRolePoint, DatumRolePlane},
         "Proietta il vertice sul piano con la distanza indicata."},
        {"Coassiale", {"Asse mobile", "Asse fisso"}, {DatumRoleLine, DatumRoleLine},
         "Scegli facce cilindriche o spigoli rettilinei. Conserva la posizione longitudinale."},
        {"Vite e madrevite", {"Asse vite", "Asse fisso"}, {DatumRoleLine, DatumRoleLine},
         "Allinea gli assi. Un giro avanza di un passo lungo l’asse fisso. Passo negativo per filetto sinistro."},
        {"Asola rettilinea", {"Vertice mobile", "Inizio", "Fine"}, {DatumRolePoint, DatumRolePoint, DatumRolePoint},
         "Indica gli estremi della corsa del perno. 0% corrisponde all’inizio e 100% alla fine."},
        {"Camma eccentrica", {"Punta mobile", "Asse camma", "Punto sulla guida"}, {DatumRolePoint, DatumRoleLine, DatumRolePoint},
         "Punteria puntiforme su guida radiale. Il punto definisce direzione e quota. A 0° la corsa è massima."},
        {"Catena chiusa", {}, {}, "Cerniere piane su telaio fisso."},
        {"Facce coincidenti", {"Faccia mobile", "Faccia di appoggio"}, {DatumRolePlane, DatumRolePlane},
         "Seleziona due facce planari su componenti diversi. Distanza zero per la coincidenza, altrimenti specifica lo scostamento."},
        {"Fisso", {}, {}, "Blocca le tre traslazioni e le tre rotazioni nella posa corrente."}
    };
    return modes.at(int(kind));
}

QVector<AssemblyMate> suggestedMates(const GeometryRef &first,const GeometryRef &second,
                                     const QVector<SketchObject> &sketches,const QVector<ExtrusionObject> &bodies) {
    QVector<AssemblyMate> result;
    if (first.index==second.index) return result;
    const auto roles=[&](const GeometryRef &ref) -> int {
        if (ref.kind<3 || ref.kind>5 || ref.index<0 || ref.index>=bodies.size()) return 0;
        const auto &body=bodies.at(ref.index);
        if (!body.forgeBody || (ref.featureId && ref.featureId!=body.featureId)) return 0;
        ResolvedRef r;
        if (!resolveGeometryRef(ref,bodies.size(),sketches,bodies,r,nullptr,GeometryRefTopology::RequireName)) return 0;
        return (r.hasPoint ? DatumRolePoint : 0) | (r.hasLine ? DatumRoleLine : 0) | (r.hasPlane ? DatumRolePlane : 0);
    };
    const int a=roles(first),b=roles(second);
    if (!a || !b) return result;
    const auto &left=bodies.at(first.index),&right=bodies.at(second.index);
    if (left.modelBodyId && left.modelBodyId==right.modelBodyId) return result;
    const auto movable=[](const ExtrusionObject &body) {
        return body.suppressed || (body.move.mate.kind!=MateKind::Fixed && body.move.mate.kind!=MateKind::ClosedChain);
    };
    for (auto kind:{MateKind::Coincident,MateKind::Points,MateKind::PointPlane,
                   MateKind::Coaxial,MateKind::Screw,MateKind::Slot,MateKind::Cam}) {
        const auto &required=mateMode(kind).roles;
        AssemblyMate mate;
        mate.kind=kind;
        if (movable(left) && (a&required[0]) && (b&required[1])) mate.refs={first,second};
        else if (movable(right) && (b&required[0]) && (a&required[1])) mate.refs={second,first};
        else continue;
        mate.reverse=kind==MateKind::Coincident || kind==MateKind::Planes;
        if (kind==MateKind::Slot) mate.offset=50;
        if (kind==MateKind::Cam) mate.offset=10;
        result.append(mate);
    }
    return result;
}

// Rotazione minima intorno al riferimento mobile. Per normali opposte
// scegli un asse ortogonale deterministico anche quando il prodotto è nullo.
static Transform3 alignDirection(const ResolvedRef &source, const Vec3 &target) {
    const auto &u = source.direction;
    Vec3 axis = cross(u, target);
    const double sine = norm(axis), cosine = dot(u, target);
    if (sine <= angularResolution()) {
        if (cosine >= 0) return {};
        axis = cross(u, std::abs(u.x()) < 0.8 ? Vec3(1,0,0) : Vec3(0,1,0));
    }
    return Transform3::rotation(source.point, normalized(axis), std::atan2(sine, cosine));
}

static bool directPlacement(const AssemblyMate &mate, int mobile, int owner, const QVector<SketchObject> &sketches,
                       const QVector<ExtrusionObject> &bodies, Transform3 &pose, QString *error, ResolvedRef (&refs)[3]) {
    const auto fail = [&](QString message) {
        if (error) *error = message;
        return false;
    };
    if (mate.kind <= MateKind::None || mate.kind > MateKind::Cam || mobile < 0 || mobile >= owner || mobile >= bodies.size()
        || !std::isfinite(mate.angle) || !std::isfinite(mate.offset) || !std::isfinite(mate.lead))
        return fail("Parametri del vincolo non validi.");
    const auto &mode = mateMode(mate.kind);
    if (mate.refs.size() != mode.roles.size()) return fail("Riferimenti incompleti.");
    for (int i = 0; i < mate.refs.size(); ++i) {
        const auto &ref = mate.refs[i];
        const bool shape = ref.kind >= 3 && ref.kind <= 5;
        if (shape && (ref.index < 0 || ref.index >= bodies.size()
            || (ref.featureId && bodies[ref.index].featureId != ref.featureId)))
            return fail("Componente del riferimento mancante.");
        if (!i && (!shape || ref.index != mobile)) return fail("Scegli il primo riferimento sul componente mobile.");
        if (i && shape && ref.index == mobile) return fail("Il riferimento fisso deve essere esterno al componente mobile.");
        QString why;
        auto &r = refs[i];
        if (!resolveGeometryRef(ref, owner, sketches, bodies, r, &why, GeometryRefTopology::RequireName))
            return fail(mode.labels[i] + " — " + why);
        if ((mode.roles[i] == DatumRolePoint && !r.hasPoint) || (mode.roles[i] == DatumRoleLine && !r.hasLine)
            || (mode.roles[i] == DatumRolePlane && !r.hasPlane) || !std::isfinite(norm(r.point)))
            return fail(mode.labels[i] + " — geometria incompatibile.");
    }
    const auto &a = refs[0], &b = refs[1];
    const Vec3 n = b.direction;
    const Vec3 delta = b.point - a.point;
    const double angle = mate.angle * (M_PI / 180.);
    Transform3 rotation;
    Vec3 shift;
    switch (mate.kind) {
    case MateKind::Planes:
        rotation = alignDirection(a, mate.reverse ? -n : n);
        [[fallthrough]];
    case MateKind::PointPlane:
        shift = (dot(delta, n) + mate.offset) * n;
        break;
    case MateKind::Points:
        shift = delta;
        break;
    case MateKind::Coaxial:
    case MateKind::Screw:
        rotation = alignDirection(a, mate.reverse ? -n : n);
        shift = delta - dot(delta, n) * n;
        if (mate.kind == MateKind::Screw) {
            if (std::abs(mate.lead) <= linearResolution()) return fail("Il passo della vite deve essere diverso da zero.");
            rotation = Transform3::rotation(a.point, n, angle) * rotation;
            shift += (mate.offset + mate.lead * (mate.angle / 360.)) * n;
        }
        break;
    case MateKind::Slot:
        if (mate.offset < 0 || mate.offset > 100 || distance(b.point, refs[2].point) <= linearResolution())
            return fail("Servono estremi distinti e posizione fra 0 e 100%.");
        shift = delta + (mate.offset / 100.) * (refs[2].point - b.point);
        break;
    case MateKind::Cam: {
        const Vec3 center = b.point + dot(refs[2].point - b.point, n) * n;
        const Vec3 radial = refs[2].point - center;
        if (norm(radial) <= linearResolution()) return fail("Scegli un punto della guida fuori dall’asse.");
        if (mate.lead < 0 || mate.offset - mate.lead <= linearResolution())
            return fail("Il raggio deve superare l’eccentricità, che deve essere non negativa.");
        // Intersezione esterna della semiretta con il cerchio eccentrico.
        const double lateral = mate.lead * std::sin(angle);
        const double reach = mate.lead * std::cos(angle) + std::sqrt((mate.offset - lateral) * (mate.offset + lateral));
        shift = center + reach * normalized(radial) - a.point;
        break;
    }
    default: return fail("Tipo di vincolo non valido.");
    }
    if (!std::isfinite(norm(shift)) || norm(shift) > kSizeBox) return fail("Spostamento fuori dai limiti del modello.");
    pose = Transform3::translation(shift) * rotation;
    return true;
}

QString AssemblyFreedom::text() const {
    QString text = QStringLiteral("%1 GDL · %2 traslazioni, %3 rotazioni")
        .arg(translations + rotations).arg(translations).arg(rotations);
    if (!translations && !rotations) text += QStringLiteral(" · posa bloccata");
    if (redundant) text += QStringLiteral(" · %1 condizioni ridondanti").arg(redundant);
    return text;
}

namespace {
struct Condition {
    MateKind kind;
    Vec3 point, target, direction, normal;
    Transform3 lock; // posa imposta dalla vite, compresa la fase
    bool pinned() const {
        return kind == MateKind::Points || kind == MateKind::Cam || kind == MateKind::Slot;
    }
    void advance(const Transform3 &pose) {
        point = pose.applyToPoint(point);
        direction = pose.applyToVector(direction);
        if (kind == MateKind::Screw) lock = Transform3();
    }
};

using Conditions = std::vector<Condition>;
using Vector6 = std::array<double, 6>;
const Vec3 axes[] = {{1,0,0}, {0,1,0}, {0,0,1}};

struct Equations {
    std::vector<Vector6> rows;
    std::vector<double> errors;
    double cost = 0;
    bool satisfied = true;
    void add(Vec3 linear, Vec3 angular, double residual, double tolerance) {
        rows.push_back({linear.x(),linear.y(),linear.z(),angular.x(),angular.y(),angular.z()});
        errors.push_back(residual);
        cost += residual * residual;
        satisfied &= std::abs(residual) <= tolerance;
    }
};

// Derivate di p rispetto al moto infinitesimo (v,w) intorno a pivot:
// dp = v + w × (p - pivot). Per una direzione manca il termine v.
Equations equations(const Conditions &conditions, const Transform3 &pose, Vec3 pivot, double scale) {
    Equations eq;
    for (const auto &c : conditions) {
        const Vec3 point = pose.applyToPoint(c.point);
        const Vec3 delta = point - c.target;
        const auto position = [&](Vec3 n) {
            eq.add(n, cross(point - pivot, n) / scale, dot(n,delta), linearResolution() / 4);
        };
        const auto direction = [&](Vec3 source, Vec3 target) {
            const auto v = pose.applyToVector(source);
            for (const auto &axis : axes)
                eq.add({}, cross(v,axis), scale * dot(v - target,axis), scale * angularResolution() / 4);
        };
        if (c.kind == MateKind::Planes || c.kind == MateKind::Coaxial)
            direction(c.direction, c.normal);
        if (c.kind == MateKind::Planes || c.kind == MateKind::PointPlane) position(c.normal);
        else if (c.kind == MateKind::Coaxial) {
            for (const auto &axis : axes) position(axis - dot(axis,c.normal) * c.normal);
        } else {
            for (const auto &axis : axes) position(axis);
            if (c.kind == MateKind::Screw)
                for (const auto &axis : axes) direction(axis, c.lock.applyToVector(axis));
        }
    }
    return eq;
}

// QR a sei colonne con pivot all'interno di ciascun blocco. Prima si
// eliminano le traslazioni, poi si misurano le rotazioni ancora possibili.
struct Factor {
    Vector6 upper[6]{};
    Vector6 rhs{};
    double threshold = 0;
    explicit Factor(const Equations &eq) {
        auto rows = eq.rows;
        auto d = eq.errors;
        size_t used = 0;
        for (const auto &row : rows)
            for (double v : row) threshold = std::max(threshold, std::abs(v)*1e-10);
        for (int block : {0,3}) {
            for (int k = block; k < block+3 && used < rows.size(); ++k) {
                int pivot = -1;
                double best = threshold;
                for (int j = block; j < block+3; ++j) {
                    double length = 0;
                    for (size_t i = used; i < rows.size(); ++i) length += rows[i][j]*rows[i][j];
                    if (std::sqrt(length) > best) best = std::sqrt(length), pivot = j;
                }
                if (pivot < 0) break;
                for (size_t i = used+1; i < rows.size(); ++i) {
                    if (rows[i][pivot] == 0) continue;
                    const double r = std::hypot(rows[used][pivot],rows[i][pivot]);
                    const double cs = rows[used][pivot]/r, sn = rows[i][pivot]/r;
                    const auto rotate = [&](double &x, double &y) {
                        const double a = cs*x + sn*y;
                        y = cs*y - sn*x;
                        x = a;
                    };
                    for (int j = block; j < 6; ++j) rotate(rows[used][j],rows[i][j]);
                    rows[i][pivot] = 0;
                    rotate(d[used],d[i]);
                }
                upper[k] = rows[used];
                rhs[k] = -d[used++];
            }
        }
    }
    // Base ortonormale delle righe, con termine noto trasformato allo stesso modo.
    struct Basis {
        Vec3 vectors[3]{};
        double values[3]{};
        int rank = 0;
        Vec3 project(Vec3 input) const {
            for (int i = 0; i < rank; ++i) input += (values[i] - dot(vectors[i],input)) * vectors[i];
            return input;
        }
    };
    Basis basis(int offset, Vec3 w = {}, bool homogeneous = false) const {
        Basis b;
        for (int i = offset; i < offset+3; ++i) {
            const auto &r = upper[i];
            Vec3 v(r[offset],r[offset+1],r[offset+2]);
            double d = homogeneous ? 0 : rhs[i] - dot(w,Vec3(r[3],r[4],r[5]));
            for (int j = 0; j < b.rank; ++j) {
                double prod = dot(v,b.vectors[j]);
                v -= prod*b.vectors[j];
                d -= prod*b.values[j];
            }
            const double length = norm(v);
            if (length <= threshold) continue;
            b.vectors[b.rank] = v/length;
            b.values[b.rank++] = d/length;
        }
        return b;
    }
};

Transform3 turn(Vec3 pivot, Vec3 w) {
    const double angle = norm(w);
    return angle > angularResolution() / 16 ? Transform3::rotation(pivot,w/angle,angle) : Transform3();
}

bool refine(const Conditions &conditions, Vec3 pivot, double scale, Transform3 &pose, AssemblyFreedom &freedom) {
    auto eq = equations(conditions,pose,pivot,scale);
    for (int iteration = 0; iteration < 50 && std::isfinite(eq.cost); ++iteration) {
        const Factor factor(eq);
        if (eq.satisfied) {
            freedom.translations = 3 - factor.basis(0).rank;
            freedom.rotations = 3 - factor.basis(3).rank;
            return true;
        }
        const Vec3 w = factor.basis(3).project({});
        const Vec3 v = factor.basis(0,w).project({});
        bool accepted = false;
        for (double t = std::min(1., scale/std::max(scale,norm(w))); t > 1e-9; t *= .5) {
            const auto trial = Transform3::translation(t*v) * turn(pivot,t*w/scale) * pose;
            auto next = equations(conditions,trial,pivot,scale);
            if (!next.satisfied && next.cost >= eq.cost) continue;
            pose = trial;
            eq = std::move(next);
            accepted = true;
            break;
        }
        if (!accepted) return false;
    }
    return false;
}

Transform3 preferred(const AssemblyMate &mate, Vec3 center) {
    const auto &q = mate.spin;
    Vec3 axis(q[1],q[2],q[3]);
    const double s = norm(axis);
    auto pose = Transform3::translation({mate.slide[0],mate.slide[1],mate.slide[2]});
    if (s > 0) pose = pose * Transform3::rotation(center,axis/s,2*std::atan2(s,q[0]));
    return pose;
}

void rotatePreference(AssemblyMate &mate, Vec3 w) {
    const double angle = norm(w);
    if (angle <= angularResolution()) return;
    const auto &q = mate.spin;
    const Vec3 a = (std::sin(angle/2)/angle)*w, b(q[1],q[2],q[3]);
    const double c = std::cos(angle/2);
    const Vec3 v = c*b + q[0]*a + cross(a,b);
    const double real = c*q[0] - dot(a,b);
    const double length = std::hypot(real,norm(v));
    mate.spin = {real/length,v.x()/length,v.y()/length,v.z()/length};
}

// Una coppia di direzioni indipendenti determina l'orientamento. La seconda
// viene allineata ruotando intorno alla prima, anche per un mezzo giro.
// In questo modo il minimo quadratico non parte da un massimo stazionario.
static Transform3 orient(const Conditions &conditions, Vec3 pivot, Transform3 pose) {
    const Condition *anchor = nullptr;
    Vec3 axis;
    int fixed = 0;
    for (const auto &c : conditions) {
        if (c.kind == MateKind::Screw) return c.lock;
        if (fixed == 2) continue;
        Vec3 u, v;
        if (c.pinned()) {
            if (!anchor) {
                anchor = &c;
                continue;
            }
            u = c.point - anchor->point;
            v = c.target - anchor->target;
            if (norm(u) <= linearResolution() || norm(v) <= linearResolution()) continue;
        } else if (c.kind == MateKind::Planes || c.kind == MateKind::Coaxial) {
            u = c.direction;
            v = c.normal;
        } else continue;
        u = normalized(pose.applyToVector(u));
        v = normalized(v);
        if (!fixed) {
            ResolvedRef line;
            line.point = pivot;
            line.direction = u;
            pose = alignDirection(line,v) * pose;
            axis = v;
            ++fixed;
        } else {
            u -= dot(u,axis) * axis;
            v -= dot(v,axis) * axis;
            if (norm(u) <= angularResolution() || norm(v) <= angularResolution()) continue;
            const double angle = std::atan2(dot(axis,cross(u,v)),dot(u,v));
            pose = Transform3::rotation(pivot,axis,angle) * pose;
            ++fixed;
        }
    }
    return pose;
}

int dimension(MateKind kind) {
    if (kind == MateKind::PointPlane) return 1;
    if (kind == MateKind::Coaxial) return 4;
    if (kind == MateKind::Screw) return 6;
    return 3;
}
} // namespace

bool solveAssembly(AssemblyMate &mate, int mobile, int owner, const QVector<SketchObject> &sketches,
                   const QVector<ExtrusionObject> &bodies, Transform3 &pose, QString *error,
                   AssemblyFreedom &freedom, const AssemblyMotion *motion) {
    if (error) error->clear();
    freedom = {};
    if (mate.kind==MateKind::Fixed) {
        if (mobile<0 || mobile>=owner || mobile>=bodies.size() || !bodies.at(mobile).forgeBody || !mate.refs.isEmpty()) {
            if (error) *error="Componente da fissare non disponibile.";
            return false;
        }
        // La posa è relativa allo stadio già risolto, inclusi i vincoli precedenti.
        pose=Transform3{};
        freedom.count=1;
        freedom.translations=freedom.rotations=0;
        return true;
    }
    if (mobile>=0 && mobile<bodies.size() && !bodies.at(mobile).suppressed &&
        bodies.at(mobile).move.mate.kind==MateKind::Fixed) {
        if (error) *error="Componente fisso. Sbloccalo prima di spostarlo.";
        return false;
    }
    if (mate.kind == MateKind::ClosedChain) {
        ClosedChainSolution solution;
        QString why = solveClosedChain(mate,owner,sketches,bodies,solution);
        const int link = int(solution.links.indexOf(mobile));
        if (why.isEmpty() && link < 0) why = QStringLiteral("Asta assente dalla catena.");
        if (!why.isEmpty()) {
            if (error) *error = why;
            return false;
        }
        freedom.count = int(solution.links.size())+1;
        freedom.translations = 0;
        freedom.rotations = int(mate.chainAngles.size());
        pose = solution.poses[link];
        return true;
    }
    // Percorri soltanto la catena del corpo mobile. Ogni riferimento viene
    // risolto nello stadio nativo e trasportato dalle pose già accettate.
    QVector<int> stages;
    if (!mate.legacyDirect) {
        for (int i = mobile; i >= 0 && i < bodies.size() && i < owner;) {
            const auto &body = bodies[i];
            if (body.operation >= 0 || body.feature != BodyFeature::Transform || body.move.copy
                || body.move.mate.kind == MateKind::None) break;
            if (body.move.mate.kind == MateKind::ClosedChain) {
                if (error) *error = "L’asta è già governata da una catena chiusa. Modifica i suoi angoli.";
                return false;
            }
            if (!body.suppressed) {
                stages.prepend(i);
                if (body.move.mate.legacyDirect) break;
            }
            if (body.firstBody >= i) {
                if (error) *error = "Dipendenza circolare nei vincoli di assieme.";
                return false;
            }
            i = body.firstBody;
        }
    }
    const auto fail = [&](QString message) {
        if (error) *error = message;
        return false;
    };
    Conditions conditions;
    int total = 0;
    for (int step = 0; step <= stages.size(); ++step) {
        const bool last = step == stages.size();
        const int index = last ? owner : stages[step];
        const int base = last ? mobile : bodies[index].firstBody;
        AssemblyMate current = last ? mate : bodies[index].move.mate;
        // La coincidenza condivide il sistema di equazioni dei piani,
        // mantenendo il proprio tipo nella storia e nelle pose flessibili.
        const bool coincident=current.kind==MateKind::Coincident;
        if (coincident) {
            current.kind=MateKind::Planes;
            if (current.refs.size()!=2 || current.refs[0].kind!=5 || current.refs[1].kind!=5)
                return fail("Seleziona due facce planari.");
            const int a=current.refs[0].index,b=current.refs[1].index;
            if (a<0 || b<0 || a>=bodies.size() || b>=bodies.size() || a==b ||
                (bodies.at(a).modelBodyId && bodies.at(a).modelBodyId==bodies.at(b).modelBodyId))
                return fail("Seleziona le facce di due componenti diversi.");
        }
        ResolvedRef refs[3];
        Transform3 nominal;
        if (!directPlacement(current,base,index,sketches,bodies,nominal,error,refs)) return false;
        const auto kind = current.kind;
        if (last && motion) {
            if (kind == MateKind::Slot) {
                const Vec3 line = refs[2].point - refs[1].point;
                current.offset = std::clamp(current.offset + 100*dot(motion->translation,line)/squaredNorm(line),0.,100.);
            } else if (kind == MateKind::Screw || (kind == MateKind::Cam && norm(motion->rotation) == 0)) {
                current.angle = std::clamp(current.angle + motion->driverDegrees,-1e6,1e6);
            }
            if ((kind == MateKind::Slot || kind == MateKind::Screw || kind == MateKind::Cam)
                && !directPlacement(current,base,index,sketches,bodies,nominal,error,refs)) return false;
        }
        const Vec3 target = nominal.applyToPoint(refs[0].point);
        conditions.push_back({kind,refs[0].point,target,refs[0].direction,
                              current.reverse && kind != MateKind::PointPlane ? -refs[1].direction : refs[1].direction,nominal});
        total += dimension(kind);
        // Il primo punto vincolato è il centro naturale delle rotazioni.
        Vec3 pivot = target;
        for (const auto &c : conditions) if (c.pinned()) { pivot = c.target; break; }
        double scale = 1;
        for (const auto &c : conditions)
            scale = std::max(scale,distance(c.target,pivot));
        if (!std::isfinite(scale)) return fail("Riferimento fuori dal modello.");
        pose = preferred(current,pivot) * nominal;
        pose = orient(conditions,pivot,pose);
        if (!refine(conditions,pivot,scale,pose,freedom))
            return fail(QStringLiteral("Vincoli incompatibili o soluzione non convergente al vincolo %1 (%2).")
                        .arg(step+1).arg(mateMode(kind).name));
        if (last && motion && kind != MateKind::Screw) {
            const Factor factor(equations(conditions,pose,pivot,scale));
            // La traslazione non deve indurre una rotazione. La rotazione
            // invece può richiedere di ricentrare il componente.
            const Vec3 shift = factor.basis(0,{},true).project(motion->translation);
            const auto angular = factor.basis(3,{},true);
            Vec3 w = angular.project(motion->rotation);
            if (angular.rank == 2 && norm(motion->rotation) > 0) {
                // Il solo asse libero deve essere azionabile anche se visto di taglio.
                Vec3 axis = cross(angular.vectors[0], angular.vectors[1]);
                int major = std::abs(axis.x()) > std::abs(axis.y()) ? 0 : 1;
                if (std::abs(axis.z()) > std::abs(axis[major])) major = 2;
                if (axis[major] < 0) axis = -axis;
                if (motion->driverDegrees != 0) w = (motion->driverDegrees*M_PI/180.) * axis;
            }
            if (norm(shift) > linearResolution() || norm(w) > angularResolution()) {
                for (int i = 0; i < 3; ++i) current.slide[i] += shift[i];
                rotatePreference(current,w);
                if (coincident) current.kind=MateKind::Coincident;
                // Ricalcola dalla stessa definizione che andrà in storia.
                // Evita divergenze tra il trascinamento e la riapertura.
                if (!solveAssembly(current,mobile,owner,sketches,bodies,pose,error,freedom)) return false;
                mate = current;
                return true;
            }
        }
        if (!isFinite(pose.applyToPoint(pivot)) || distance(pose.applyToPoint(pivot),pivot) > kSizeBox)
            return fail("Posa fuori dai limiti del modello.");
        if (last) {
            freedom.count = step+1;
            freedom.redundant = std::max(0,total - (6-freedom.translations-freedom.rotations));
            if (coincident) current.kind=MateKind::Coincident;
            if (motion) mate = current;
        } else {
            for (auto &c : conditions) c.advance(pose);
        }
    }
    return true;
}

bool assemblyPlacement(const AssemblyMate &mate, int mobile, int owner, const QVector<SketchObject> &sketches,
                       const QVector<ExtrusionObject> &bodies, Transform3 &pose, QString *error) {
    auto copy = mate;
    AssemblyFreedom freedom;
    return solveAssembly(copy,mobile,owner,sketches,bodies,pose,error,freedom);
}
}

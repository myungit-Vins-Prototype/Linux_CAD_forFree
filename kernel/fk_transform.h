#ifndef FORGECAD_FK_TRANSFORM_H
#define FORGECAD_FK_TRANSFORM_H

#include "fk_topology.h"

// Trasformazioni rigide e scale uniformi dei body, esatte: ogni curva e ogni
// superficie resta del suo tipo (un cilindro scalato e' un cilindro di raggio
// s R, una B-spline ha i poli trasformati), le curve e le superfici condivise
// restano condivise. Nella simmetria si conservano le SP-curve delle
// superfici B-spline se il parametro dell'edge resta invariato; le altre
// si ricalcolano. Anche le pose dirette conservano le SP-curve NURBS
// quando il parametro degli edge resta invariato, inclusi i lati collassati.
namespace ForgeCad::Kernel {
class BodyHistory;

namespace detail {
// Cambio di coordinate temporaneo, senza conservare riferimenti al modello.
Body workingBody(const Body &base, const Transform3 &pose, const Body *source=nullptr, const Body *target=nullptr);

// Per isometrie dirette gli ID locali e globali coincidono. Nessuna cache
// di risultati: ogni operazione viene ricalcolata sulla definizione B-rep.
struct RigidModel {
    std::shared_ptr<const Body> local;
    Transform3 pose;
    static const RigidModel *of(const Body &body);
    static void attach(Body &world, const Body &input, const Transform3 &pose);
    bool samePose(const RigidModel &other) const;
    Vec3 localVector(const Vec3 &v) const;
    Body place(const Body &input, const Body &result, BodyHistory *history,
               BodyHistory &raw, const Body *tool = nullptr) const;
};
}


// `transform` deve essere una similitudine (rotazione, traslazione, scala
// uniforme positiva, anche con una simmetria): altrimenti std::domain_error.
// Con una simmetria (determinante negativo) le superfici analitiche hanno il
// sistema speculare reso destrorso (stesso insieme di punti, u al contrario),
// i loop si percorrono al contrario e il verso delle facce viene dalla
// normale trasformata.
Body transformBody(const Body &body, const Transform3 &transform, BodyHistory *history = nullptr);

// Immagine speculare rispetto al piano per `point` normale a `normal`.
Body mirrorBody(const Body &body, const Vec3 &point, const Vec3 &normal, BodyHistory *history = nullptr);

// Scala uniforme di fattore `factor` > 0 attorno a `center`.
Body scaleBody(const Body &body, const Vec3 &center, double factor, BodyHistory *history = nullptr);

// Curva e superficie trasformate, dello stesso tipo. Il parametro della
// curva trasformata e' k t (`parameterScale` = k: le rette hanno la direzione
// unitaria, quindi k e' la scala; per le altre curve k = 1).
CurvePtr<3> transformCurve(const CurvePtr<3> &curve, const Transform3 &transform, double *parameterScale = nullptr);
SurfacePtr transformSurface(const SurfacePtr &surface, const Transform3 &transform);

}

#endif

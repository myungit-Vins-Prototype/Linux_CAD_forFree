#include "fk_loft.h"
#include "fk_boolean.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_bspline.h"
#include "fk_extrude.h"
#include "fk_primitives.h"
#include "fk_mass.h"
#include "fk_history.h"
#include "fk_step.h"
#include "fk_tessellate.h"
#include "fk_transform.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace ForgeCad::Kernel;
namespace {
void require(bool value, const char *message) {
    if (!value) throw std::runtime_error(message);
}
void checked(const Body &body, double volume) {
    require(checkBody(body, {true, true}).empty(), "B-rep o loop non validi");
    require(std::fabs(massProperties(body, 1e-10).volume - volume) < 1e-6, "volume analitico errato");
    TessellationOptions mesh;
    mesh.deflection = 0.1;
    require(tessellate(body, mesh).failedFaces == 0, "tassellazione incompleta");
}
void checkSeam(const Body &body) {
    bool found = false;
    for (EdgeId id : body.edges()) {
        const Edge &edge = body.edge(id);
        if (!edge.forward.valid() || !edge.backward.valid()
            || body.finFace(edge.forward) != body.finFace(edge.backward)) continue;
        found = true;
        const auto &a = body.fin(edge.forward), &b = body.fin(edge.backward);
        require(a.pcurve && b.pcurve, "parametrizzazione della cucitura persa");
        const double t = (edge.range.lo + edge.range.hi) * 0.5;
        require(distance(a.pcurve->point(t), b.pcurve->point(t)) > 0.5, "i due lati UV della cucitura sono confusi");
    }
    require(found, "la prova deve conservare una cucitura esplicita");
}

void checkCoincidentJoint() {
    const auto section = [](std::vector<Vec3> points) {
        LoftSection value;
        auto curve = std::make_shared<BSplineCurve<3>>(1, std::vector<double>{0,0,1,2,3,4,4}, std::move(points));
        value.path = {{curve, curve->domain()}};
        return value;
    };
    const double inner = std::nextafter(2.5, 0.0), outer = std::nextafter(2.5, 3.0);
    const auto left = section({{-15,-inner,7.5},{-15,-outer,-7.5},{-15,inner,-7.5},
                               {-15,outer,7.5},{-15,-inner,7.5}});
    const auto right = section({{15,7.5,2.5},{15,-7.5,2.5},{15,-7.5,-2.5},
                                {15,7.5,-2.5},{15,7.5,2.5}});
    LoftOptions loft;
    loft.startContinuity = loft.endContinuity = 1;
    // La cucitura del loft e il vertice della testa distano poco piu' di una
    // tolleranza lungo lo stesso contorno. I due profili occupano la stessa area.
    loft.correspondencePoints = {{{-15,-inner,7.5}},{{15,-7.5,2.5 - 1.3112934365e-6}}};
    const Body center = loftSolid({left, right}, loft);
    ProfileRegion halfDisk;
    halfDisk.outer.segments = {
        {std::make_shared<Line<2>>(Vec2(-15,-7.5), Vec2(0,1)), {0,15}},
        {std::make_shared<Circle<2>>(Vec2(-15,0), Vec2(-1,0), Vec2(0,-1), 7.5), {-kPi/2,kPi/2}}
    };
    const Frame3 frame(Vec3(0,0,2.5), Vec3(0,0,-1), Vec3(1,0,0));
    const Body cap = mirrorBody(makeExtrusion(frame, halfDisk, 5), Vec3(), Vec3(1,0,0));
    require(checkBody(center, {true, true}).empty() && checkBody(cap, {true, true}).empty(),
            "operandi del giunto complanare non validi");
    const double volume = massProperties(center).volume + massProperties(cap).volume;
    for (bool reverse : {false, true}) {
        const Body &a = reverse ? cap : center, &b = reverse ? center : cap;
        BooleanOptions options;
        options.threads = 1;
        BodyHistory history;
        const Body result = booleanOperation(a, b, BooleanOperation::Unite, options, &history);
        require(result.shells().size() == 1 && !result.isSheet(), "il giunto deve produrre un solido unico");
        require(checkBody(result, {true, true}).empty(), "il giunto deve essere chiuso e geometricamente valido");
        // Il budget volumetrico e' l'area del rettangolo di contatto per la tolleranza lineare.
        require(std::fabs(massProperties(result).volume - volume) < 75.0 * options.tolerance,
                "il giunto altera il volume oltre la tolleranza");
        for (FaceId face : result.faces())
            require(history.isDeclared(EntityKind::Face, face.index), "origine persa dopo il recupero del giunto");
        options.threads = 4;
        require(writeBodyBinary(result) == writeBodyBinary(booleanOperation(a, b, BooleanOperation::Unite, options)),
                "recupero del giunto dipendente dal parallelismo");
    }

    // Più corrispondenze quasi agli angoli inducono una campata UV corta
    // con riparametrizzazione non affine. Il corpo unito deve essere misurabile
    // con la precisione usuale anche se la fin richiede un'inversione.
    loft.correspondencePoints = {{}, {}};
    for (double t : {0.0, 0.49999997317756534, 0.37500031888491109, 0.87500002086156436})
        loft.correspondencePoints[0].push_back(loftSectionPoint(left, t));
    for (double t : {0.37500003278233585, 0.87500002682183575, 0.50000002980153191, 0.0016657173631426491})
        loft.correspondencePoints[1].push_back(loftSectionPoint(right, t));
    const Body narrow = loftSolid({left, right}, loft);
    const Body united = booleanOperation(narrow, cap, BooleanOperation::Unite);
    require(united.shells().size() == 1 && checkBody(united, {true, true}).empty(),
            "solido non valido nella prova di massa sul giunto");
    const auto strict = massProperties(united);
    const auto reference = massProperties(united, 1e-8);
    require(std::fabs(strict.volume - reference.volume) < 1e-7 && std::fabs(strict.area - reference.area) < 1e-7,
            "massa instabile sul giunto con campata UV stretta");

    // Allineando le corrispondenze ai nodi esatti, un bordo termina su
    // una campata con tangente destra nulla. La booleana deve leggere
    // la derivata dal lato interno del tratto rifilato.
    loft.correspondencePoints = {{}, {}};
    for (double t : {0.0, 0.5, 0.375, 0.875})
        loft.correspondencePoints[0].push_back(loftSectionPoint(left, t));
    for (double t : {0.375, 0.875, 0.5, 0.0})
        loft.correspondencePoints[1].push_back(loftSectionPoint(right, t));
    const Body aligned = loftSolid({left, right}, loft);
    const double alignedVolume = massProperties(aligned).volume + massProperties(cap).volume;
    for (bool reverse : {false, true}) {
        const Body &a = reverse ? cap : aligned, &b = reverse ? aligned : cap;
        const auto result = booleanOperation(a, b, BooleanOperation::Unite);
        require(result.shells().size() == 1 && !result.isSheet(),
                "giunto sui nodi esatti non chiuso in un unico solido");
        checked(result, alignedVolume);
    }
}
}
int main() {
    try {
        LoftSection bottom, top;
        bottom.loop.segments = {{std::make_shared<Circle<2>>(Vec2(), Vec2(1,0), Vec2(0,1), 5), {0, kTwoPi}}};
        top = bottom;
        top.frame = Frame3(Vec3(0,0,10), Vec3(0,0,1), Vec3(1,0,0));
        LoftOptions loft;
        loft.mergeTangentFaces = true;
        const Body base = loftSolid({bottom, top}, loft);
        checkSeam(base);
        checked(base, 250 * kPi);
        const Body pin = makeCylinder(Frame3(Vec3(0,0,8), Vec3(0,0,1), Vec3(1,0,0)), 2, 6);
        for (bool reverse : {false, true}) {
            const Body &a = reverse ? pin : base, &b = reverse ? base : pin;
            for (BooleanOperation op : {BooleanOperation::Unite, BooleanOperation::Intersect, BooleanOperation::Subtract}) {
                BooleanOptions options;
                options.threads = 1;
                BodyHistory history;
                const Body result = booleanOperation(a, b, op, options, &history);
                const double volume = op == BooleanOperation::Unite ? 266 : op == BooleanOperation::Intersect ? 8 : reverse ? 16 : 242;
                checked(result, volume * kPi);
                for (FaceId face : result.faces())
                    require(history.isDeclared(EntityKind::Face, face.index), "origine della faccia persa");
                if (op == BooleanOperation::Unite || (op == BooleanOperation::Subtract && !reverse)) checkSeam(result);
                options.threads = 4;
                require(writeBodyBinary(result) == writeBodyBinary(booleanOperation(a, b, op, options)), "esito dipendente dal parallelismo");
                if (op == BooleanOperation::Unite && !reverse) {
                    ExchangeBody exported; exported.name = "closed-loft-and-pin"; exported.body = result;
                    const auto imported = readStep(writeStep({exported}));
                    require(imported.bodies.size() == 1, "STEP con numero di corpi errato");
                    checked(imported.bodies.front().body, volume * kPi);
                }
            }
        }
        checkCoincidentJoint();
        std::cout << "PASS giunto complanare e cucitura loft: unione/intersezione/differenza, ordini, UV, volumi, genealogia, mesh, STEP e parallelismo\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

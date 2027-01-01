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

#include <algorithm>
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

// Impronte complanari sul piano z=0. L'intersezione regolarizzata è vuota,
// indipendentemente da quanto sporge il disco oltre il bordo della base.
// Cilindri internamente tangenti. Il taglio si attraversa in un punto:
// lì le due spalle dell'intersezione incontrano il mantello opposto.
// Su una differenza i due settori devono invece avere vertici distinti.
void checkCrossedCylinders() {
    const Body upright = makeCylinder(Frame3({0,0,-20}, {0,0,1}, {1,0,0}), 10, 40);
    // Volume comune ad assi ortogonali, integrale per 0 <= y <= 10
    // di 4 (10-y) sqrt(y (10+y)). Per assi inclinati cambia il Jacobiano.
    const double common = 500.0 * (11.0 / 6.0 * std::sqrt(8.0) - 1.5 * std::acosh(3.0));
    for (double tilt : {0., .48}) {
        const double x = std::cos(tilt), z = std::sin(tilt);
        const Vec3 axis{x,0,z};
        const Body tool = makeCylinder(Frame3(Vec3{0,5,0} - 20 * axis, axis, {0,1,0}), 5, 40);
        for (bool reverse : {false,true}) {
            const Body &a = reverse ? tool : upright, &b = reverse ? upright : tool;
            for (auto op : {BooleanOperation::Unite, BooleanOperation::Intersect, BooleanOperation::Subtract}) {
                BooleanOptions options;
                options.threads = reverse ? 4 : 1;
                options.unifySameDomain = !reverse;
                const Body result = booleanOperation(a,b,op,options);
                const double overlap = common / x;
                const double expected = op == BooleanOperation::Intersect ? overlap :
                    (op == BooleanOperation::Unite ? 5000. : reverse ? 1000. : 4000.) * kPi - overlap;
                const Body copy = readBodyBinary(writeBodyBinary(result));
                require(checkBody(copy, {true,true,true}).empty(), "incrocio dei contorni al nodo dei cilindri");
                int visits = 0;
                for (VertexId v : copy.vertices())
                    if (distance(copy.vertex(v).point, {0,10,0}) <= linearResolution()) ++visits;
                require(visits == (op == BooleanOperation::Subtract ? 2 : 1), "ventagli errati al nodo dei cilindri");
                checked(copy, expected);
                if (op != BooleanOperation::Subtract) continue;
                // STEP può restituire un corpo per ogni guscio solido.
                ExchangeBody entry;
                entry.name = "crossed-cylinders";
                entry.body = copy;
                const auto imported = readStep(writeStep({entry}));
                require(imported.notes.empty() && imported.bodies.size() == (reverse ? 2u : 1u),
                        "STEP ha perso una parte nella sottrazione");
                double volume = 0.;
                for (const auto &part : imported.bodies) {
                    require(checkBody(part.body, {true,true,true}).empty(), "contorni non validi dopo STEP");
                    volume += massProperties(part.body).volume;
                }
                require(std::abs(volume - expected) < 1.e-6, "volume STEP dei cilindri errato");
            }
        }
    }
}


void checkTangentJoint() {
    enum EdgeKind { Line, Internal, External };
    const auto at = [](double x, double y, double z) { return Frame3({x,y,z}, {0,0,1}, {1,0,0}); };
    // Integrale da 0 a x della semicirconferenza superiore.
    const auto segment = [](double x, double r) {
        return .5 * (x * std::sqrt(r*r - x*x) + r*r * std::asin(x/r));
    };
    const auto reread = [](const Body &b) { return readBodyBinary(writeBodyBinary(b)); };
    const auto rotation = Transform3::rotation({12,-23,7}, {1,2,.3}, .42);
    BooleanOptions options;
    options.threads = 1;
    for (EdgeKind kind : {Line, Internal, External})
    for (double s : {-5e-6, -1.01e-6, -.99e-6, -1.01e-7, -.99e-7, 0., .99e-7, 1.01e-7,
                     .2e-6, .5e-6, .99e-6, 1e-6, 1.01e-6, 1.1e-6, 1.5e-6, 2e-6, 3e-6, 4e-6, 5e-6, 1e-5})
    for (bool rotated : {false, true}) {
        const auto pose = [&](const Body &b) { return rotated ? reread(transformBody(b, rotation)) : b; };
        const auto run = [&](const Body &a, const Body &b, BooleanOperation op, double expected, bool both) {
            BodyHistory history;
            Body result = booleanOperation(a, b, op, options, &history);
            require(history.operandCount() == 2, "genealogia incompleta");
            const Body *inputs[] = {&a, &b};
            unsigned sources = 0;
            for (FaceId face : result.faces()) {
                const auto &links = history.origins(EntityKind::Face, face.index);
                require(history.isDeclared(EntityKind::Face, face.index) && !links.empty(), "faccia senza origine");
                for (const auto &link : links) {
                    require(link.operand >= 0 && link.operand < 2 && link.kind == EntityKind::Face &&
                            inputs[link.operand]->contains(FaceId{link.index}), "origine della faccia non valida");
                    sources |= 1u << link.operand;
                }
            }
            if (op == BooleanOperation::Intersect) {
                require(result.faces().empty() && result.edges().empty() && result.vertices().empty(),
                        "intersezione di solo contatto non vuota");
                for (int i : {0, 1}) for (FaceId f : inputs[i]->faces())
                    require(history.deleted(EntityKind::Face, i, f.index), "faccia di contatto non eliminata");
            } else {
                require(both ? sources == 3 : (sources & 1u) != 0, "operando perso");
                const auto check = [&](const Body &out) {
                    require(!out.isSheet() && out.shells().size() == 1, "giunto non solido o disconnesso");
                    require(checkBody(out, {true,true,true}).empty(), "contorni del giunto non validi");
                    require(std::fabs(massProperties(out, 1e-9).volume - expected) <= 1e-7, "volume del giunto errato");
                };
                check(result);
                if (rotated) {
                    result = reread(result);
                    check(result);
                }
            }
            return result;
        };
        options.unifySameDomain = true;
        bool reverse = false;
        try {
            const double diskVolume = 3*kPi*40*40;
            const double baseVolume = kind == Line ? 500*(90-s) : kind == Internal ? 5*kPi*70*70 :
                                      5*(120*(178-s) - 2*segment(60,108));
            const Body base = kind == Line ? pose(makeBox(at(-50,-50,-5), 90-s,100,5)) :
                kind == Internal ? pose(makeCylinder(at(0,0,-5),70,5)) :
                run(pose(makeBox(at(-30,-60,-5),100,120,5)), pose(makeCylinder(at(148-s,0,-10),108,20)),
                    BooleanOperation::Subtract, baseVolume, true);
            const Body disk = pose(makeCylinder(at(kind == Internal ? 30+s : 0,0,0),40,3));
            const Body cutter = pose(makeBox(at(32,-24,-40),3,4,60));
            // Nella base il taglio è intero. Nel disco non traslato termina a y=-20.
            const double x = std::sqrt(1200.);
            const double removed = 5*12 + 3*(kind == Internal ? 12 : segment(x,40) - segment(32,40) - 20*(x-32));
            for (bool unify : {true,false}) for (bool swap : {false, true}) {
                options.unifySameDomain = unify;
                reverse = swap;
                const Body &a = reverse ? disk : base, &b = reverse ? base : disk;
                run(a, b, BooleanOperation::Intersect, 0, false);
                run(a, b, BooleanOperation::Subtract, reverse ? diskVolume : baseVolume, false);
                const Body joined = run(a, b, BooleanOperation::Unite, baseVolume + diskVolume, true);
                if (kind == External && s >= .2e-6 && s <= 4e-6)
                    for (auto e : joined.edges())
                        require(joined.edge(e).tolerance <= linearResolution(), "lente sostituita da una cucitura tollerante");
                run(joined, cutter, BooleanOperation::Subtract, baseVolume + diskVolume - removed, true);
            }
        } catch (const std::exception &) {
            std::cerr << "Giunto " << kind << ", s=" << s << ", rotazione=" << rotated << ", BA=" << reverse << '\n';
            throw;
        }
    }
}

// Il vertice (32,-24) del blocco cade sul cerchio di raggio 40.
// Poco sopra, un contatto distinto genera un nuovo lato molto corto.
void checkShortCut() {
    const auto pose = Transform3::translation({145,-500,320}) * Transform3::rotation({}, {1,2,-3}, .628);
    for (double delta : {-1.2e-6, -.5e-6, -.1e-6, -.05e-6, 0., .05e-6, .1e-6, .15e-6, .25e-6,
                         .5e-6, .9e-6, 1.02536e-6, 1.99e-6, 2.01e-6})
    for (bool rotated : {false,true}) for (bool unify : {false,true}) {
        const double r = 40 + delta;
        const auto place = [&](const Body &b) {
            return rotated ? readBodyBinary(writeBodyBinary(transformBody(b,pose))) : b;
        };
        const Body disk = place(makeCylinder(Frame3({0,0,-23},{0,0,1},{1,0,0}), r, 2));
        const Body tool = place(makeBox(Frame3({32,-24,-40},{0,0,1},{1,0,0}), 3, 4, 60));
        const auto section = [r](double y) {
            return .5 * (y*std::sqrt(r*r-y*y) + r*r*std::asin(y/r)) - 32*y;
        };
        const double low = std::max(-24., -std::sqrt(r*r-32*32.));
        const double volume = 2 * (kPi*r*r - (section(-20) - section(low)));
        BooleanOptions options;
        options.unifySameDomain = unify;
        BodyHistory history;
        const auto cut = booleanOperation(disk, tool, BooleanOperation::Subtract, options, &history);
        for (auto f : cut.faces())
            require(!history.origins(EntityKind::Face,f.index).empty(), "faccia del taglio senza origine");
        const auto copy = readBodyBinary(writeBodyBinary(cut));
        require(checkBody(copy, {true,true,true}).empty(), "contorno non valido nel taglio radente");
        require(std::abs(massProperties(copy, 1e-9).volume - volume) < 1e-7, "volume del taglio radente errato");
    }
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
        checkTangentJoint();
        checkCrossedCylinders();
        checkShortCut();
        std::cout << "PASS giunto complanare e cucitura loft: unione/intersezione/differenza, ordini, UV, volumi, genealogia, mesh, STEP e parallelismo\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

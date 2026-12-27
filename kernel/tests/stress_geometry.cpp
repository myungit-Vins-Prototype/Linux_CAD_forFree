// Un caso per processo. Le metriche provengono dal B-rep, mai dalla mesh.
#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_boolean.h"
#include "fk_draft.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_shell.h"
#include "fk_transform.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace ForgeCad::Kernel;

namespace {
void require(bool ok, const std::string &message) {
    if (!ok) throw std::runtime_error(message);
}

MassProperties validate(const Body &body) {
    require(!body.isSheet() && !body.faces().empty(), "risultato vuoto o lamina");
    for (const auto &issue : checkBody(body, {true, true, true}))
        throw std::runtime_error(describe(issue.code) + " " + issue.message);
    const auto mass = massProperties(body);
    require(mass.volume > 0 && std::isfinite(mass.volume) && mass.area > 0 && std::isfinite(mass.area),
            "volume o area non validi");
    for (double x : {mass.centroid.x(), mass.centroid.y(), mass.centroid.z()})
        require(std::isfinite(x), "baricentro non finito");
    return mass;
}

void expectVolume(double actual, double expected) {
    // Solo confronto fra integrali e formula analitica, nessuna tolleranza del kernel modificata.
    if (std::abs(actual - expected) <= 1e-8 * std::abs(expected)) return;
    std::ostringstream error;
    error << std::setprecision(17) << "volume " << actual << " atteso " << expected;
    throw std::runtime_error(error.str());
}

FaceId opening(const Body &body, double height, const Vec3 &origin, const Vec3 &up) {
    FaceId top;
    for (FaceId f : body.faces()) {
        const auto *plane = dynamic_cast<const Plane *>(body.face(f).surface.get());
        if (plane && std::abs(dot(plane->frame().zDir(),up)) > 1 - angularResolution()
                  && std::abs(dot(plane->frame().origin()-origin,up) - height) < linearResolution()) {
            require(!top.valid(), "apertura ambigua");
            top = f;
        }
    }
    require(top.valid(), "apertura assente");
    return top;
}

EdgeId corner(const Body &body, double height, const Vec3 &origin, const Vec3 &up) {
    EdgeId selected;
    for (EdgeId e : body.edgeIds()) {
        Vec3 a = body.vertex(body.edgeStart(e)).point, b = body.vertex(body.edgeEnd(e)).point;
        if (dot(a-b,up) > 0.) std::swap(a, b);
        if (distance(a, origin) < linearResolution() && std::abs(dot(b-origin,up) - height) < linearResolution()) {
            require(!selected.valid(), "spigolo ambiguo");
            selected = e;
        }
    }
    require(selected.valid(), "spigolo assente");
    return selected;
}

// Fra i due fianchi piani e il raccordo sformato devono restare due
// generatrici tangenti, anche quando il cono termina prima della bocca.
void checkDraftContacts(const Body &body, const Vec3 &up) {
    int rails = 0;
    for (auto id : body.edgeIds()) {
        const auto &edge = body.edge(id);
        auto a = edge.forward, b = edge.backward;
        if (body.face(body.finFace(a)).surface->type() == SurfaceType::Plane) std::swap(a,b);
        const auto &cone = body.face(body.finFace(a)), &plane = body.face(body.finFace(b));
        if (!cone.sense) continue;
        if (cone.surface->type() != SurfaceType::Cone || plane.surface->type() != SurfaceType::Plane) continue;
        const Vec3 n = plane.surface->normal(0.,0.) * (plane.sense ? 1. : -1.);
        if (norm(cross(n, up)) <= angularResolution()) continue;
        ++rails;
        const auto &pc = body.fin(a).pcurve;
        require(bool(pc), "raccordo conico privo di curva UV");
        for (double fraction : {.25, .5, .75}) {
            const auto uv = pc->point(edge.range.lo + fraction * edge.range.length());
            const Vec3 m = cone.surface->normal(uv.x(),uv.y()) * (cone.sense ? 1. : -1.);
            require(norm(n-m) <= 1e-8, "tangenza persa sul raccordo conico");
        }
    }
    require(rails == 2, "contatti del raccordo conico incompleti");
}

int run(const std::string &seq, double s, double angle, double radius, double wall, const std::string &placement, bool reread) {
    require(!seq.empty() && seq.find_first_not_of("DRSBUI") == std::string::npos &&
            s > 0 && wall > 0 && radius > 0 && std::isfinite(angle) &&
            std::isfinite(s) && std::isfinite(wall) && std::isfinite(radius), "parametri non validi");
    const double x = 30*s, y = 22*s, h = 12*s, drill = 2*s, t = std::tan(angle);
    Body part = makeBox(Frame3(), x, y, h);
    const bool rotated = !placement.empty();
    const auto pose = [&] {
        if (!rotated || placement == "standard") return Transform3::rotation(Vec3(12,-23,7), Vec3(1,2,.3), .42);
        if (placement == "far") return Transform3::rotation(Vec3(-310,95,41), Vec3(-.7,.4,1), 2.13);
        if (placement == "x45") return Transform3::rotation(Vec3(0,19,-37), Vec3(1,0,0), kPi/4);
        if (placement == "x90") return Transform3::rotation(Vec3(0,-11,53), Vec3(1,0,0), kPi/2);
        throw std::invalid_argument("posa sconosciuta");
    }();
    const auto origin = rotated ? pose.applyToPoint(Vec3()) : Vec3();
    const auto up = rotated ? pose.applyToVector(Vec3(0,0,1)) : Vec3(0,0,1);
    const auto placed = [&](const Body &source) {
        auto world = transformBody(source, pose);
        return reread ? readBodyBinary(writeBodyBinary(world)) : std::move(world);
    };
    if (rotated) part = placed(part);
    const auto local = rotated ? pose.inverted() : Transform3();
    double volume = validate(part).volume;
    std::string done;
    for (char op : seq) {
        std::cout << "stage " << op << std::endl;
        const bool boolean = op == 'B' || op == 'U' || op == 'I';
        const Frame3 axis(Vec3(x/2, y/2, -2*s), Vec3(0,0,1), Vec3(1,0,0));
        Body tool;
        if (op == 'I') tool = makeBox(Frame3(Vec3(-s,-4*s,-s), Vec3(0,0,1), Vec3(1,0,0)), 25*s, 30*s, 15*s);
        if (op == 'U' || op == 'B') tool = makeCylinder(axis, drill, op == 'U' ? 3*s : 16*s);
        if (rotated && boolean) tool = placed(tool);
        const auto original = writeBodyBinary(part);
        const auto toolBytes = boolean ? writeBodyBinary(tool) : std::string();
        auto unchanged = [&] {
            require(original == writeBodyBinary(part), "operando modificato");
            require(!boolean || toolBytes == writeBodyBinary(tool), "strumento modificato");
        };
        Body out;
        try {
            switch (op) {
            case 'D': out = draftFaces(part, draftSideFaces(part, up), origin, up, angle); break;
            case 'R': out = blendEdges(part, {corner(part,h,origin,up)}, radius, false); break;
            case 'S': out = shellBody(part, {opening(part,h,origin,up)}, wall); break;
            case 'B': case 'I': case 'U':
                out = booleanOperation(part, tool, op == 'B' ? BooleanOperation::Subtract :
                                                  op == 'I' ? BooleanOperation::Intersect : BooleanOperation::Unite);
                break;
            default: throw std::runtime_error("operazione sconosciuta");
            }
        } catch (const std::domain_error &error) {
            unchanged();
            std::cerr << "rejected " << error.what() << '\n';
            return 2;
        } catch (...) {
            unchanged();
            throw;
        }
        unchanged();
        const auto mass = validate(out);
        const double next = mass.volume;
        if ((op == 'D' || op == 'S') && (seq == "RIDS" || seq == "IRDS" || seq == "RUDS" || seq == "URDS"))
            checkDraftContacts(out, up);
        // Un piano superiore conservato alla quota massima deve delimitare
        // il solido dall'alto anche dopo lo sformo delle pareti interne.
        if (op == 'D' && done.find('S') != std::string::npos) {
            for (FaceId id : out.faces()) {
                const auto &face = out.face(id);
                const auto *plane = dynamic_cast<const Plane *>(face.surface.get());
                if (plane && std::abs(dot(plane->frame().origin()-origin,up) - h) < linearResolution())
                    require((face.sense ? 1 : -1)*dot(plane->frame().zDir(),up) > -1 + angularResolution(),
                            "apertura superiore invertita");
            }
        }
        if (op == 'S' || op == 'R' || op == 'B' || op == 'I') require(next < volume, "volume non ridotto");
        if (op == 'U') require(next > volume, "volume non aumentato");
        if (op == 'D' && (done.empty() || done == "S")) {
            // Integrale di (a - 2 z tan(alpha)) (b - 2 z tan(alpha)).
            // Le pareti della cavità avanzano nel verso opposto.
            const auto prism = [](double a, double b, double z, double slope) {
                return a*b*z - (a+b)*z*z*slope + 4*z*z*z*slope*slope/3;
            };
            double expected = prism(x,y,h,t);
            if (done == "S") {
                require(wall > 2*h*t, "pareti compenetrate alla bocca");
                expected -= prism(x-2*wall,y-2*wall,h,-t) - prism(x-2*wall,y-2*wall,wall,-t);
            }
            expectVolume(next, expected);
        }
        if (op == 'R' && done.empty()) expectVolume(next, volume - (1-kPi/4)*radius*radius*h);
        if (op == 'S' && done.empty()) expectVolume(next, volume - (x-2*wall)*(y-2*wall)*(h-wall));
        if (op == 'B') expectVolume(next, volume - kPi*drill*drill*(done.find('S') == std::string::npos ? h : wall));
        if (op == 'U') expectVolume(next, volume + kPi*drill*drill*(done.find('S') == std::string::npos ? 2*s : 3*s-std::min(wall,s)));
        if (op == 'I' && done.empty()) expectVolume(next, 24*s*y*h);
        // Confronto nel riferimento del pezzo senza ritrasformare il B-rep.
        const Vec3 center = local.applyToPoint(mass.centroid);
        std::cout << "metrics " << op << ' ' << std::setprecision(17) << mass.area << ' '
                  << center.x() << ' ' << center.y() << ' ' << center.z() << ' '
                  << out.vertices().size() << ' ' << out.edgeIds().size() << ' ' << out.shells().size() << '\n';
        std::cout << "ok " << op << ' ' << std::setprecision(17) << next << ' ' << out.faces().size() << std::endl;
        part = std::move(out);
        volume = next;
        done += op;
    }
    return 0;
}
} // namespace

int main(int argc, char **argv) {
    try {
        const bool reread = argc >= 7 && std::string(argv[6]) == "--rotated-reread";
        const bool rotated = reread || (argc >= 7 && std::string(argv[6]) == "--rotated");
        require(argc == 6 || (rotated && argc <= 8 && (argc != 8 || *argv[7])), "uso: forgekernel_stress sequenza scala gradi raggio_mm parete_mm [--rotated|--rotated-reread [standard|far|x45|x90]]");
        return run(argv[1], std::stod(argv[2]), std::stod(argv[3])*kPi/180, std::stod(argv[4]), std::stod(argv[5]), rotated ? (argc == 8 ? argv[7] : "standard") : "", reread);
    } catch (const std::exception &error) {
        std::cerr << "error " << error.what() << '\n';
        return 1;
    }
}

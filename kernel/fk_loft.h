#ifndef FORGECAD_FK_LOFT_H
#define FORGECAD_FK_LOFT_H

#include <vector>
#include <optional>

#include "fk_surface_tangency.h"
#include "fk_profile.h"
#include "fk_sweep.h"
#include "fk_topology.h"

// Loft: superficie (o solido) che passa per una successione di sezioni piane
// (come BRepOffsetAPI_ThruSections di OCCT).
//
// Ogni sezione e' un loop chiuso (solido, con le facce di testa piane nella
// prima e nell'ultima sezione) o una catena aperta (lamina), nel piano XY del
// suo sistema. Corrispondenza tra le sezioni:
//  - verso: i loop girano tutti attorno alla direzione del loft (dal
//    baricentro di una sezione a quello della successiva), le catene hanno
//    l'inizio dalla stessa parte;
//  - punto di partenza di ogni loop: il vertice (o, su una curva chiusa sola,
//    il punto) piu' vicino alla partenza della sezione precedente, rispetto ai
//    baricentri;
//  - le sezioni si dividono agli stessi valori dell'ascissa curvilinea
//    normalizzata (l'unione di quelli dei vertici di tutte), cosi' hanno lo
//    stesso numero di tratti (un cerchio verso un quadrato: quattro archi).
// Per sezioni razionali ogni tratto diventa una NURBS esatta (tratti di Bezier in forma standard,
// grado comune, nodi comuni); la superficie tra i tratti corrispondenti ha
// righe (poli omogenei) che interpolano quelli delle sezioni:
//  - rigata: lineare tra sezioni consecutive (una faccia per campata);
//  - liscia: B-spline di grado min(3, sezioni - 1) che interpola tutte le
//    sezioni (parametri dalle distanze tra i baricentri, nodi per media).
// Le sezioni sono isoparametriche esatte della superficie; gli spigoli
// trasversali sono le curve delle sezioni (esatte, dello stesso tipo), quelli
// longitudinali le righe dei vertici. La geometria tra le sezioni e' una
// scelta di definizione (come in ogni CAD): quella rigata coincide con OCCT
// quando la corrispondenza e' la stessa (tronchi di cono e di piramide).
// Le sezioni implicite da proiezione schizzo/schizzo (anche estratte, tagliate
// o riferite in uno schizzo) usano una copia NURBS di costruzione verificata
// entro 1e-9 mm. Le curve sorgenti restano esatte e associative: in questo caso
// le isoparametriche della loft rispettano quel budget, non un'identita' algebrica.
namespace ForgeCad::Kernel {

struct LoftSection {
    Frame3 frame;
    ProfileLoop loop;  // chiuso (solidi) o catena aperta (lamine)
    // Alternativa esatta 3D, senza proiezione sul piano del frame.
    std::vector<PathSegment> path;
    std::optional<Vec3> point; // sezione puntuale, ammessa solo alle estremita
};

// Facce da continuare lungo il bordo della prima/ultima sezione.
struct LoftContact {
    std::shared_ptr<const Body> body;
    FaceId face;
    std::optional<Frame3> plane; // piano di riferimento esatto, senza bordo topologico
};

// Una guida e' una catena 3D che deve attraversare una volta ogni sezione.
// La prima guida fissa la cucitura/corrispondenza dei contorni chiusi; le
// altre fissano ulteriori righe longitudinali. Il loft liscio con G1/G2 e
// influenza 1 segue tutta la guida entro 1e-9 mm (quintiche adattive),
// conservando i profili di sezione e verificando lo scarto. Influenze
// intermedie miscelano il percorso guidato con quello libero; G0 mantiene
// il solo attraversamento delle sezioni.
struct LoftGuideCondition {
    LoftGuideCondition() = default;
    LoftGuideCondition(int c, double i) : continuity(c), influence(i) {}
    int continuity = 1;
    double influence = 1.0;
    int sourceIndex = -1;  // solo diagnostica, indice nell’ordine delle guide
    int crossMode = 0;  // 0 libero, 1 normale al piano della guida, 2 G1 alle facce
    bool reverse = false;
    Vec3 profileNormal;
    std::vector<LoftContact> faces;
};

struct LoftOptions {
    // Punti corrispondenti sui profili: una riga per sezione, stesse colonne.
    // Vuoto conserva il comportamento automatico. Nessuna curva guida fittizia.
    std::vector<std::vector<Vec3>> correspondencePoints;
    std::vector<bool> reverseSections; // inversione rispetto al verso automatico
    bool ruled = false;
    bool mergeTangentFaces = false; // unione esatta delle pezze compatibili G1
    std::vector<std::vector<PathSegment>> guides;
    // Un elemento per guides; vuoto eredita guideContinuity/guideInfluence.
    std::vector<LoftGuideCondition> guideConditions;
    int startContinuity = 0;  // 0 G0, 1 G1, 2 G2
    int endContinuity = 0;
    // Inverte la direzione normale dopo l’orientamento automatico delle sezioni.
    bool startReverse = false, endReverse = false;
    int guideContinuity = 1;  // G0 solo attraversamento, G1 tangente, G2 anche curvatura
    double guideInfluence = 1.0;
    double startInfluence = 1.0;
    double endInfluence = 1.0;
    std::vector<LoftContact> startFaces, endFaces;
};

// Versi di uscita dai profili e tangenti delle guide nell'ordine delle sezioni.
SurfaceTangencies loftTangencies(const std::vector<LoftSection> &input, const LoftOptions &options);
SurfaceTangencies ruledTangencies(const std::vector<PathSegment> &first, const std::vector<PathSegment> &second,
                                  const LoftOptions &options);

// Percorso canonico della sezione originale e coordinate curvilinee esatte.
std::vector<PathSegment> loftSectionPath(const LoftSection &section);
Vec3 loftSectionPoint(const LoftSection &section, double fraction);
double loftSectionFraction(const LoftSection &section, const Vec3 &point);
// Punti iniziali del collegamento automatico (cucitura dei chiusi, estremi
// degli aperti), con la stessa preparazione usata dalla costruzione.
std::vector<std::vector<Vec3>> loftCorrespondenceDefaults(const std::vector<LoftSection> &sections,
                                                        const LoftOptions &options = {}, std::vector<bool> *canonicalReverse = nullptr);

// Solido: tutte le sezioni chiuse, facce di testa piane.
Body loftSolid(const std::vector<LoftSection> &sections, bool ruled = false, FaceAliases *labels = nullptr);
Body loftSolid(const std::vector<LoftSection> &sections, const LoftOptions &options, FaceAliases *labels = nullptr);

// Lamina (Body::buildSheet). Sezioni tutte aperte: superficie tra le catene.
// Sezioni tutte chiuse: tubo senza coperchi, con la stessa corrispondenza dei
// loop del solido (verso, partenza, guide, continuita' G0/G1/G2); le sue facce
// laterali coincidono con quelle di loftSolid sulle stesse sezioni. Sezioni
// miste (chiuse e aperte): std::domain_error.
Body loftSheet(const std::vector<LoftSection> &sections, bool ruled = false, FaceAliases *labels = nullptr);
Body loftSheet(const std::vector<LoftSection> &sections, const LoftOptions &options, FaceAliases *labels = nullptr);

// Superficie rigata tra due catene 3D qualsiasi (spigoli, curve di schizzi su
// piani diversi, eliche: le HelixCurve si usano come la loro B-spline entro
// 1e-9), non necessariamente piane. I tratti di ogni catena sono consecutivi
// ma in verso qualsiasi: si concatenano per estremi entro 1e-6 della scala.
// Le due catene sono entrambe aperte o entrambe chiuse (altrimenti
// std::domain_error). Corrispondenza come il loft rigato: stesso numero di
// tratti -> tratto con tratto, altrimenti divisione nell'unione delle frazioni
// di ascissa curvilinea dei vertici. Verso: catene aperte con l'inizio della
// seconda dalla parte dell'inizio della prima (minimo di |A0-B0| + |A1-B1|);
// catene chiuse con lo stesso verso di rotazione (normali di Newell) e la
// partenza della seconda nel punto piu' vicino alla partenza della prima.
// Superficie esatta: lineare in v tra le righe dei poli omogenei dei tratti
// (piano esatto dove le pezze sono piane). Lamina: spigoli = le due curve
// (stesso tipo) e le rette nei vertici corrispondenti.
Body ruledSurface(const std::vector<PathSegment> &first, const std::vector<PathSegment> &second, FaceAliases *labels = nullptr);
// Con condizioni alle estremita' costruisce una superficie raccordata:
// i profili restano esatti, i collegamenti possono diventare curvi.
Body ruledSurface(const std::vector<PathSegment> &first, const std::vector<PathSegment> &second, const LoftOptions &options, FaceAliases *labels = nullptr);

}

#endif

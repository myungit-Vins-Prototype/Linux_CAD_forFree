#ifndef FORGECAD_ELEMENT_NAMES_H
#define FORGECAD_ELEMENT_NAMES_H

#include <QString>
#include <QStringList>
#include <memory>
#include <utility>
#include <vector>

#include "cad_types.h"
#include "fk_history.h"

// Genealogia delle feature nell'applicazione: ogni B-rep costruito da una
// feature viene registrato con i B-rep degli operandi e il tag della feature
// (il suo ID persistente). La genealogia (fk_history) e i nomi topologici si
// calcolano solo quando servono (scelta o risoluzione di un riferimento) e
// una volta per B-rep; i B-rep sono immutabili e condivisi, per questo la
// registrazione segue la loro vita (una voce scade con il B-rep).
// I ruoli di spigoli e vertici delle lamine estruse accompagnano la
// genealogia dichiarata e la cache, insieme ai nomi storici. Ricostruisce
// gli alias della sola feature sul B-rep dello snapshot verificato.
namespace ForgeCad {

// Registra il risultato `body.forgeBody` della feature `index`. Gli operandi
// sono gli stadi precedenti consumati o modificati (base dei raccordi e delle
// altre feature dello stesso corpo, operandi delle booleane, corpi fusi). Le
// estrusioni e le primitive danno alle loro facce nuove etichette
// semantiche (coperchi, fianco per entita' dello schizzo, direzione).
// Un B-rep gia' registrato (feature soppressa: lo stesso della base) resta.
void registerFeatureGenealogy(const ExtrusionObject &body, int index, const QVector<SketchObject> &sketches,
                              const QVector<ExtrusionObject> &bodies);

struct DeclaredAliases {
    Kernel::FaceAliases faces, edges, vertices;

    DeclaredAliases(Kernel::FaceAliases faceLabels = {}) : faces(std::move(faceLabels)) {}
    bool empty() const { return faces.empty() && edges.empty() && vertices.empty(); }
    const Kernel::FaceAliases &table(Kernel::EntityKind kind) const;
    Kernel::FaceAliases &table(Kernel::EntityKind kind);
};

// Provenienza emessa dal kernel durante la costruzione, prima della
// registrazione della feature. Si usa solo se risultato e operandi sono gli
// stessi B-rep: anteprime scartate e indirizzi riutilizzati non la ereditano.
// Non calcola nomi e non registra da sola una feature. Le dichiarazioni
// vengono anche ripristinate dalla cache del documento prima della feature.
void registerDeclaredHistory(const ForgeBody &result, const std::vector<ForgeBody> &operands, Kernel::BodyHistory history,
                             DeclaredAliases labels = {});

// Alias dichiarati per le facce di uno strumento interno, anche dopo la cucitura.
Kernel::FaceAliases constructionFaceAliases(const ForgeBody &body);

// Entita' del documento importato: nessun genitore B-rep locale, nomi F<indice> storici.
void registerImportedHistory(const ForgeBody &body);

// Operandi validi della definizione corrente, nell'ordine usato dal kernel.
QVector<int> featureGenealogyOperandIndices(const ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies);

struct DeclaredHistorySnapshot {
    std::shared_ptr<const Kernel::BodyHistory> history;
    std::shared_ptr<const DeclaredAliases> labels;
    QVector<int> operandIndices;
    std::shared_ptr<const Kernel::ElementNames> names; // schema 4, origini anche inferite

};
// Solo le dichiarazioni gia' emesse, senza calcolare nomi o inferenza.
// Vuoto se il risultato o gli operandi non coincidono con i B-rep correnti.
DeclaredHistorySnapshot declaredHistorySnapshot(const ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies);

// Confine fra un risultato salvato e gli operandi disponibili solo su richiesta.
void registerResolvedHistory(const ExtrusionObject &body, const QVector<ExtrusionObject> &bodies,
                             const DeclaredHistorySnapshot &snapshot);

// Gli operandi effettivi della genealogia, nell'ordine dei legami del kernel.
// I puntatori deboli non prolungano la vita dei risultati precedenti.
struct GenealogyOperand {
    int index = -1;
    quint64 featureId = 0;
    QString name;
    std::weak_ptr<const Kernel::Body> body;
};
QVector<GenealogyOperand> genealogyOperandsOf(const Kernel::Body &body);
// Appoggi storici iN:ruolo o fN:Fk e discendenti dichiarati non generati.
std::vector<int> historicalSupportFaces(const Kernel::Body &body, const QString &role);
QString entityEvolutionText(const Kernel::Body &body, Kernel::EntityKind kind, int index);
QString featureEvolutionText(const Kernel::Body &body);

// Nomi delle entita' del B-rep (nullptr se non e' registrato).
std::shared_ptr<const Kernel::ElementNames> elementNamesOf(const Kernel::Body &body);
// Compatibilita delle vecchie tavole aperte direttamente dallo snapshot:
// riproduce i nomi della sola feature senza i nomi degli operandi. Usare
// soltanto sul B-rep salvato, per migrare gli agganci ai nomi completi.
std::shared_ptr<const Kernel::ElementNames> legacyDrawingElementNames(const Kernel::Body &body);
// Nomi della sola feature ricostruiti sul B-rep letto da una cache verificata.
std::shared_ptr<const Kernel::ElementNames> cachedLegacyElementNames(const Kernel::Body &body);
// Genealogia rispetto agli operandi registrati (nullptr se non registrato).
std::shared_ptr<const Kernel::BodyHistory> featureHistoryOf(const Kernel::Body &body);
// Nome principale dell'entita' (vuoto se non c'e').
QString elementName(const Kernel::Body &body, Kernel::EntityKind kind, int index);

// Avvisi della risoluzione dei riferimenti nel thread corrente (riferimenti
// ambigui o ritrovati solo per geometria): buildGeometry li raccoglie
// nell'esito della feature.
void clearReferenceWarnings();
void addReferenceWarning(const QString &warning);
QStringList takeReferenceWarnings();

}

#endif

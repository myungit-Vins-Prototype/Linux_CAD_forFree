#ifndef FORGECAD_DOCUMENT_IO_H
#define FORGECAD_DOCUMENT_IO_H

#include <QString>
#include <QLockFile>
#include <memory>

#include "cad_types.h"

// File di ForgeCAD (.prt): la sola definizione parametrica del documento
// (schizzi con i parametri esatti delle curve, funzioni con i loro
// parametri), in binario compresso. La definizione basta sempre a rigenerare
// tutto. Dal formato 14 c'e' anche uno snapshot dei corpi calcolati (B-rep
// esatti); le cache nuove comprendono inoltre la tassellazione pronta per il
// viewport. La cache 5 condivide senza perdita i blocchi B-rep fra gli stadi
// e salva i vettori float della mesh a 32 bit. Le mesh delle cache precedenti
// si rigenerano per eliminare eventuali artefatti del vecchio upload CUDA.
// La cache 26 distingue stadi a richiesta e risultati esatti. Al confine
// conserva nomi risolti e provenienza senza richiedere i B-rep degli operandi.
// Il formato 101 aggiunge il collegamento esterno opzionale all'HDRI.
// La cache 6 aggiunge le origini dichiarate dagli algoritmi, con gli operandi
// identificati da indice e ID della feature; la definizione resta formato 49.
// La cache 7 conserva anche le etichette delle facce emesse dalla costruzione
// (coperchi e tratti dello schizzo), leggendo ancora le cache precedenti.
// Le cache 8/9 aggiornano la semantica di loft/raccordi senza cambiare il
// formato della definizione: gli snapshot precedenti delle copie di lavoro interessate si
// rigenerano insieme ai derivati. I check-in conservano la geometria storica.
// La cache 14 rigenera pose/ripetizioni e cuciture delle copie di lavoro:
// conserva i trim NURBS singolari e normalizza i bordi collassati della cucitura.
// La cache 15 rigenera loft guidati e relativi derivati delle copie di lavoro:
// nodi comuni senza microcampate da arrotondamento e cuciture quasi tangenti stabili.
// I check-in mantengono i loro snapshot immutabili.
// La cache 16 rigenera le ripetizioni/specchi di una funzione e i derivati
// delle vecchie copie di lavoro: dichiarazioni dei nomi coerenti con la build.
// Gli stadi indipendenti e i check-in mantengono i propri snapshot.
// Il formato 50 aggiunge identita' del documento, check-in e base della
// copia di lavoro; la cache geometrica resta 7. Legge i formati precedenti.
// Il formato 54 conserva anche i nomi topologici degli appoggi degli schizzi
// e delle superfici dei vincoli Pierce; i formati 1–53 restano leggibili.
// Il formato 55 conserva occorrenze escluse e componenti delle ripetizioni.
// Il formato 56 usa Zstandard con checksum per definizione e cache; legge
// ancora i documenti zlib precedenti. Geometria e mesh restano senza perdita.
// Il formato 83 conserva la genealogia dei fianchi anche senza cache B-rep.
// Il formato 102 aggiunge le aree dello schizzo scelte per estrusione e rivoluzione.
// Fanno eccezione i
// corpi importati, che non
// hanno una definizione: il loro body e' in `importData` come testo STEP del
// kernel (dal formato 9; nel formato 8 era un B-rep OpenCASCADE, che non si
// legge piu': quei corpi vanno importati di nuovo).
//
// Formato: "FCAD" (4 byte), versione (quint16, big endian), metodo di
// compressione (quint8: 1 = zlib, 2 = Zstandard), poi un blocco (lunghezza
// originale su 4 byte + dati compressi al livello 9) del contenuto scritto con
// QDataStream (Qt_6_0, double a 64 bit): i valori sono esatti, bit per bit.
// Dal formato 14 la lunghezza del blocco (quint32) lo precede e dopo c'e' un
// secondo blocco compresso con lo snapshot calcolato (fk_body_io e mesh). Se
// appartiene alla stessa definizione, all'apertura non si ricalcola; appena si
// modifica o rigenera la storia viene sostituito dal risultato del kernel.
namespace ForgeCad {

inline constexpr const char *kAssemblySuffix = "asm";
inline constexpr const char *kDocumentSuffix = "prt";
// Il formato 103 conserva classe e diametro del preforo e la costruzione storica.
// Il formato 104 conserva i centri multipli e le sorgenti della filettatura.
// Formato 106: divisioni associative delle curve di schizzo.
// Formato 107: taglio di più corpi con un solo strumento e parti per corpo.
// Formato 108: parti selezionate per eliminazione in Taglia superficie.
// Formato 109: un gruppo finale per le parti dello strumento comune rifilato.
// Formato 110: ripristino dei raccordi a raggio costante dopo lo sformo.
// Formato 111: supporti condivisi dai segmenti e dagli archi di schizzo.
// Formato 112: sezioni Loft composte da più entità di uno schizzo.
// Formato 113: profili, distanze variabili e vertici a zero anche per gli smussi.
// Formato 114: direzione associativa della foratura passante da superficie curva.
inline constexpr quint16 kDocumentFormatVersion = 114;

// Budget in byte, indipendenti dal numero di feature. I chiamanti che devono
// aprire documenti piu' grandi possono passarne di espliciti agli overload.
// Una cache fuori budget viene ignorata: la definizione resta leggibile e
// la geometria si rigenera. cacheBytes limita anche l'espansione dei chunk.
struct DocumentReadLimits {
    qsizetype fileBytes = qsizetype(1024) * 1024 * 1024;
    qsizetype definitionBytes = qsizetype(256) * 1024 * 1024;
    qsizetype cacheBytes = qsizetype(1024) * 1024 * 1024;
    bool migrateLegacySketchSupports = false;  // solo apertura per modifica
};

// Budget dell'apertura interattiva: preferenza utente, al massimo 1/8 della
// RAM disponibile e 4 GiB. I lettori/codec generici mantengono i limiti fissi.
DocumentReadLimits documentOpenReadLimits();
DocumentReadLimits documentOpenReadLimits(quint64 availableBytes,int requestedMiB);

// Conserva o ripristina il risultato preciso delle funzioni con operandi
// B-rep espliciti. Un'applicazione incompatibile ricade sul kernel.
void rememberSuppressedBody(ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies, double accuracy);
void reuseSuppressedBody(ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies, double accuracy);

// Codec senza accesso al filesystem, usato anche dall'archivio revisioni.
// La codifica puo' rappresentare uno snapshot archiviato; il normale Salva
// su file richiede invece una copia di lavoro.
QString encodeDocument(const DocumentState &state, QByteArray &bytes, bool bodies = true, int compressionLevel = 9);
// Solo confronto delle impronte storiche delle tavole: riproduce la definizione
// 53 senza cache. Rifiuta i nuovi nomi degli schizzi per non scartarne semantica.
// Non usare per salvataggi o pubblicazioni di nuovi documenti.
// Firma storica 60: rifiuta inversioni G1/G2 che quel formato non rappresenta.
// Firma storica 61: rifiuta condizioni trasversali alle guide.
// Firma storica 69: conserva precisione e riferimenti, rifiuta EllipseExtremes.
// Usa il formato più vecchio delle impronte correnti che rappresenta la chiusura tangente.
QString encodeDocumentDefinitionForDrawing(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition70ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition69ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition66ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition65ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition64ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition63ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition62ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition61ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition60ForHash(const DocumentState &state, QByteArray &bytes);
QString encodeDocumentDefinition53ForHash(const DocumentState &state, QByteArray &bytes);
QString decodeDocument(const QByteArray &bytes, DocumentState &state, bool previewCache = false);
QString decodeDocument(const QByteArray &bytes, DocumentState &state, const DocumentReadLimits &limits,
                       bool previewCache = false);
// Copia indipendente: stessi parametri/geometria, nuova identita' e nessuna base.
void forkDocumentIdentity(DocumentState &state);

// Il lock vive accanto al documento, anche su una condivisione di rete.
// Non scade per anzianita': una sessione di modifica puo' durare indefinitamente.
QString canonicalDocumentPath(const QString &path);
// Impronta della copia su disco, per non riapplicare modifiche locali a una
// copia cambiata mentre la finestra non possedeva l'esclusiva di scrittura.
QString documentFileFingerprint(const QString &path, QByteArray &fingerprint);
class DocumentFileLock final {
public:
    explicit DocumentFileLock(const QString &path);
    QString acquire();
    bool owns(const QString &path) const;
    QString path() const { return path_; }
private:
    QString path_;
    QLockFile lock_;
    QByteArray identity_;
};

// Restituisce l'errore (vuoto se riuscito). Il salvataggio e' atomico (QSaveFile).
// Con `bodies` si salva anche la copia dei corpi calcolati.
// Senza lock del documento aperto, acquisisce un lock per tutta la scrittura.
QString saveDocumentFile(const QString &path, const DocumentState &state, bool bodies = true,
                         const DocumentFileLock *lock = nullptr);
// `previewCache` e' conservato per compatibilita' con il chiamante: gli
// snapshot moderni e storici della stessa definizione sono validi anche dopo
// un aggiornamento del kernel e vengono ricalcolati alla prima modifica.
QString loadDocumentFile(const QString &path, DocumentState &state, bool previewCache = false);
QString loadDocumentFile(const QString &path, DocumentState &state, const DocumentReadLimits &limits,
                         bool previewCache = false);

}

#endif

# ForgeCAD — CAD parametrico 3D per Linux, macOS e Windows

**Lingua:** [English](README.md) · Italiano

[![CI Linux / macOS](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/workflows/ci.yml/badge.svg)](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/workflows/ci.yml)

Costruisci solidi parametrici e superfici a forma libera, modifica la storia delle operazioni e crea tavole tecniche 2D. ForgeCAD è un CAD gratuito e open source per Linux, macOS e Windows, con un kernel geometrico B-rep proprio.

**[Scarica ForgeCAD 0.1.1 Alpha](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/releases/tag/v0.1.1-alpha)**

**[Compila su Linux](#installazione-su-linux) · [Compila su macOS](#installazione-su-macos) · [Compila su Windows](#compilazione-su-windows) · [Crea il primo modello](#primo-modello-e-comandi) · [Segnala un problema](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/issues)**

[![Modello di un mouse in ForgeCAD, con superfici, storyboard parametrico e pannello revisioni](docs/images/forgecad-3d.png)](docs/images/forgecad-3d.png)

*Modellazione di superfici, storia parametrica e revisioni nell’interfaccia di ForgeCAD.*

- **Disegna e vincola:** schizzi 2D, quote, vincoli geometrici e curve 3D.
- **Modella solidi e superfici:** estrusione, rivoluzione, Sweep, Loft, cucitura di superfici e modifica dei poli NURBS.
- **Rivedi il modello:** modifica i parametri delle funzioni e rigenera attraverso lo storyboard parametrico.
- **Crea tavole:** viste proiettate, sezioni, dettagli e quote.
- **Scambia geometria:** importa/esporta STEP e IGES; esporta STL e OBJ.

**Stato del progetto:** in sviluppo attivo, con interfaccia dell’applicazione in italiano. Il progetto è sviluppato con l’aiuto dell’intelligenza artificiale. Leggi i [limiti](#limiti-e-licenza) prima di affidarti al programma per un particolare flusso di lavoro.

Lo sviluppo è unificato su `main`. CUDA e Metal restano backend opzionali negli stessi sorgenti; gli esperimenti usano rami brevi e richiedono misure sui casi interessati prima dell’integrazione.

Stato delle funzioni e prossimi incrementi: [roadmap generale](docs/roadmap.md).

## Da dove iniziare

1. Installa le [dipendenze](#requisiti), quindi segui le istruzioni di compilazione dai sorgenti per [Linux](#installazione-su-linux) o [macOS](#installazione-su-macos).
2. Segui [Primo modello e comandi](#primo-modello-e-comandi) per disegnare uno schizzo vincolato ed estruderlo in un solido.
3. Salva il modello parametrico come documento ForgeCAD `.prt` oppure scegli un [formato di scambio](#formati-supportati) per altre applicazioni.

## Indice

- [Da dove iniziare](#da-dove-iniziare)
- [Galleria](#galleria)
- [Funzionalità](#funzionalità)
- [Formati supportati](#formati-supportati)
- [Requisiti](#requisiti)
- [Renderer del viewport](#renderer-del-viewport)
- [Render finale e riduzione grana](#render-finale)
- [Scaricare i sorgenti](#scaricare-i-sorgenti)
- [Installazione su Linux](#installazione-su-linux)
  - [bgfx e Vulkan su Linux](#bgfx-e-vulkan-su-linux)
- [Installazione su macOS](#installazione-su-macos)
  - [bgfx e Metal su macOS](#bgfx-e-metal-su-macos)
- [CUDA facoltativa](#cuda-facoltativa)
- [Primo modello e comandi](#primo-modello-e-comandi)
- [Esempi](#esempi)
- [Test e sviluppo](#test-e-sviluppo)
- [Risoluzione dei problemi](#risoluzione-dei-problemi)
- [Limiti e licenza](#limiti-e-licenza)

## Galleria

Schermate reali dell’applicazione. Fare clic sulle immagini per aprirle a piena risoluzione.

| Modellazione solida | Anteprima di una funzione |
|---|---|
| [![Modello solido di un mouse con storia delle feature e piani di riferimento](docs/images/forgecad-solid-modeling.png)](docs/images/forgecad-solid-modeling.png) | [![Anteprima dello svuotamento di un corpo con pareti e aperture](docs/images/forgecad-function-preview.png)](docs/images/forgecad-function-preview.png) |
| Costruzione del corpo con operazioni parametriche. | Controllo del risultato dello svuotamento prima della conferma. |

| Costruzione di superfici | Modifica dei poli NURBS |
|---|---|
| [![Superficie generata da una rete di curve U e V, con pannello dei parametri e anteprima](docs/images/forgecad-surface-network.png)](docs/images/forgecad-surface-network.png) | [![Gabbia dei poli NURBS con un punto selezionato e il manipolatore degli assi](docs/images/forgecad-nurbs-poles.png)](docs/images/forgecad-nurbs-poles.png) |
| Due famiglie di curve U/V definiscono la superficie. | Gabbia di controllo e spostamento dei poli lungo gli assi. |

[![Tavola 2D del mouse con viste proiettate, sezione, dettaglio quotato e vista isometrica](docs/images/forgecad-2d.png)](docs/images/forgecad-2d.png)

Tavola 2D con viste proiettate, sezione, dettaglio quotato e vista isometrica.

### Rendering con ray tracing e path tracing

[![Corpo cavo trasparente verde con riflessi sulle pareti curve e ombra sul piano](docs/images/forgecad-render.png)](docs/images/forgecad-render.png)

Nel render da 2144 × 1080 pixel, osserva come il bordo dell’apertura si vede attraverso la parete verde e come le luci si riflettono lungo il tubo. Per ottenere un effetto simile, assegna un materiale trasparente al corpo, imposta l’indice di rifrazione e orienta le luci di scena. Apri **Rendering → Render finale** con Metal, Vulkan o Direct3D 11 attivo.

| Scelta | Quando usarla |
| --- | --- |
| **Ray tracing** | Per controllare riflessi, rifrazione attraverso le pareti e ombre delle lampade. |
| **Path tracing** | Per vedere anche la luce indiretta che rimbalza tra oggetto e pavimento. Aumenta i campioni per pixel per ridurre la grana. |
| **CPU + GPU (automatico)** | In **Dispositivi di calcolo**, seleziona questa modalità per entrambi i metodi. ForgeCAD misura la velocità dei dispositivi sulla stessa zona e distribuisce fra loro tasselli distinti dell’immagine. |

**OIDN è incluso nella 0.1.1 Alpha.** In **Rendering → Render finale → Riduzione grana**, scegli **Open Image Denoise (CPU)** su Windows, Linux e macOS oppure **Open Image Denoise (Metal)** sui Mac compatibili. Il filtro riceve l’immagine HDR completa, il colore di base e le normali delle superfici. Funziona anche con **CPU + GPU (automatico)**. Puoi scegliere in alternativa **bgfx (GPU)**. Le [istruzioni per l’SDK](#installare-open-image-denoise) servono solo per compilare dai sorgenti.

[Impostazioni del render e salvataggio PNG](#render-finale)

## Funzionalità

### Schizzi 2D e curve 3D

- Schizzi sui piani XY, XZ e YZ, su piani di costruzione e sulle facce piane dei corpi.
- Linee, polilinee, linee di costruzione, cerchi, ellissi e poligoni con numero di lati configurabile.
- Rettangoli per due angoli o dal centro, con possibilità di disegnare quadrati.
- Asola rettilinea: due centri e larghezza, con segmenti e archi tangenti vincolati; punti autonomi selezionabili, trascinabili e quotabili, esclusi dai profili. Vedi [strumenti dello schizzo](docs/sketch-tools.md).
- Archi da centro e estremi, per tre punti e tangenti a segmenti o archi.
- Spline per punti e NURBS; modifica di punti e maniglie, inserimento e rimozione dei punti di controllo.
- Opzioni per uniformare la curvatura delle spline, rilassare la curva e limitare le oscillazioni.
- Taglio, estensione, divisione, raccordo e smusso delle entità dello schizzo.
- Offset delle entità e delle catene; spostamento, rotazione e copia.
- Ripetizioni lineari e circolari e specchio delle entità dello schizzo.
- Snap alla geometria, alla griglia e all'origine; punti medi, quadranti e **Intersezione** fra curve esatte. L'intersezione resta associata a entrambe le sorgenti e viene seguita dal risolutore. I prolungamenti e le sovrapposizioni senza un incrocio isolato non creano uno snap.
- Riferimenti esterni ad assi, piani, spigoli, schizzi e curve, incluse quelle proiettate o estratte; conversione degli spigoli e sezioni dei corpi nel piano dello schizzo. Clic e passaggi del mouse restano temporanei: i riferimenti automatici sono salvati solo se usati, e ripuliti quando viene eliminato l'ultimo utilizzo, conservando vincoli, conversioni esplicite e Undo/Redo.
- **Visualizza → Mostra linee di costruzione** permette di mostrarle anche fuori dalla modifica dello schizzo; l'opzione viene conservata. Le linee di costruzione non entrano nei profili di modellazione.
- Uno schizzo nuovo chiuso senza entità completate viene scartato; punti e geometria di costruzione sono contenuti validi. Gli schizzi esistenti o usati da altre funzioni vengono conservati.
- **Schizzi 3D** con polilinee e spline definite da punti XYZ nello spazio.
- Estrazione associativa di bordi 3D, taglio delle curve 3D e proiezione di curve sulle superfici.
- Eliche e spirali utilizzabili come percorsi di modellazione.

### Quote e vincoli

- Quote di lunghezza, distanza orizzontale/verticale, angolo, raggio e diametro, anche rispetto a un asse.
- Coincidenza, orizzontalità, verticalità, parallelismo, perpendicolarità e collinearità.
- Tangenza, uguaglianza, concentricità, simmetria, punto medio, quadrante, punto sull'entità, *pierce* su superficie e geometria fissa.
- Vincoli associati a offset e ripetizioni.
- Pannello dei vincoli, gradi di libertà e indicazione dello stato completamente definito dello schizzo.
- Modifica delle quote tramite doppio clic e posizionamento grafico delle annotazioni.
- Campi numerici con espressioni: `25/2`, `3*(4+1.5)`, `sqrt(2)*10`, `360/7`. Sono disponibili operatori `+ - * / ^`, parentesi, `pi`, `sqrt`, `abs`, funzioni trigonometriche in gradi, `exp`, `ln` e `log`. Il separatore decimale può essere punto o virgola.
- Unità del documento: millimetri, centimetri, metri, pollici e piedi.

### Modellazione solida

| Operazione | Descrizione |
|---|---|
| Primitive | Parallelepipedo, cilindro, sfera, cono e toro |
| Estrusione | Costruzione da schizzo, estrusione in un verso, simmetrica o in due versi, fino al prossimo corpo e taglio del corpo |
| Rivoluzione | Geometria ottenuta ruotando un profilo attorno a un asse |
| Booleane | Unione, intersezione e differenza A − B |
| Sweep | Profilo lungo un percorso, con riferimenti a schizzi e curve/bordi 3D |
| Loft | Collegamento di sezioni con guide e controllo delle condizioni ai profili |
| Raccordo e smusso | Lavorazione degli spigoli, anche scegliendo i bordi di una faccia |
| Sformo | Inclinazione di facce di solidi e superfici, anche con spline, NURBS e profili misti |
| Svuotamento | Creazione di un corpo cavo |
| Filettatura automatica | Catalogo ISO metrico M1–M68, passi grossi e fini comuni; passo manuale, lunghezza, mano e inversione |
| Ripetizioni e specchio | Copie lineari, circolari, speculari e riempimento automatico; variazioni dei parametri delle funzioni |
| Trasformazioni | Spostamento, rotazione e scala dei corpi |
| Piani di costruzione | Riferimenti per nuovi schizzi e operazioni |

In **Sformo**, scegli il piano neutro e poi le facce oppure **Tutti i fianchi**. Su estrusioni con archi, spline e NURBS puoi inclinare il piano rispetto alla base. Controlla in anteprima che siano selezionati solo i fianchi desiderati. La selezione si propaga ai fianchi tangenti, anche tra spline, NURBS, archi e segmenti, e si ferma agli spigoli netti. L'anteprima mostra il risultato della propagazione.

- Una lamina NURBS singola può avere contorni obliqui, curvi e fori. Se è periodica in U o in V, la traccia neutra deve chiudersi lungo quella direzione. Scegli un piano che attraversi una sola volta ogni linea del supporto in una delle due direzioni parametriche, con quote ordinate. Anche su un solido con basi piane parallele la traccia neutra può attraversare le linee parametriche di una parete NURBS bombata. Il calcolo conserva i rifili nel dominio UV e ricostruisce i bordi nello spazio con approssimazione adattiva.
- Nei poliedri convessi uno smusso può terminare prima della base o scomparire. Con estrazione assiale un raccordo circolare convesso tra due piani tangenti può chiudersi in un vertice. Oltre quella quota i piani si incontrano lungo uno spigolo. Su un raccordo a raggio variabile con sezione circolare, la quota di chiusura dipende dal raggio sul piano neutro. Con una sezione conica non circolare fra due piani tangenti, lo sformo conserva la sezione neutra. Se gli estremi della conica si ripiegano, può rifilarli contro i piani adiacenti finché resta un tratto centrale regolare. Su una conica simmetrica fra due piani tangenti, il ripiegamento può iniziare anche al centro. Su una conica asimmetrica il ramo corto può terminare prima di quello lungo. Quando il raccordo si esaurisce, i due piani proseguono lungo uno spigolo. Con raggio zero a una o entrambe le estremità, controlla il verso in anteprima. Se il piano neutro passa per la punta, il raccordo può scomparire o aprirsi a cono. Nei profili misti estrusi lo smusso può scomparire anche con piano neutro inclinato quando il poligono delle corde è convesso e le pareti curve conservano le proprie adiacenze.
- Per sformare una lamina ad arco estrusa o NURBS con più tracce neutre scegli il piano che le attraversa e controlla la cresta in anteprima. Le pareti adiacenti si estendono fino al loro incontro. La cresta può quindi cambiare quota rispetto all’arco originale. Se divergono, inverti il segno dell’angolo. La faccia deve essere non periodica e le generatrici devono incontrarsi a coppie. Con due bordi di testa isoparametrici e due bordi laterali monotoni, anche obliqui o curvi, una traccia può entrare o uscire dal rifilo. Sul supporto esteso le tracce devono restare distinte e trasversali.
- Nei prismi concavi, anche con fori poligonali, puoi usare anche un piano neutro esterno. Se un collegamento scompare prima della prima base, il comando crea solidi selezionabili separatamente. Il comando segue il restringimento dei tratti piani, anche quando si chiude un collegamento e la base finale si divide in più regioni. Un fianco curvo può dividersi in fasce a queste quote se conserva le due pareti adiacenti.
- Quando una parete piana avanza verso l’interno può aprire un foro o tagliare una parete curva estrusa fissa, anche da una NURBS. Il piano iniziale deve sostenere l’intero profilo e può tagliare una parete curva adiacente non tangente quando supera il vertice successivo. Per questo caso scegli il piano neutro sulla base da mantenere fissa.
- Per mantenere cilindrico un foro passante, seleziona solo le pareti esterne. Con **Tutti i fianchi** anche i fori si inclinano. Nei prismi a contorno poligonale due fori circolari possono unirsi e un foro conico può aprirsi verso l’esterno. Il risultato deve mantenere entrambe le basi.
- Su una lamina spline o una calotta fra fianchi paralleli al tiro, mantieni le tracce neutre circolari all’interno del contorno. I cerchi possono essere separati, secanti o tangenti, anche senza un cerchio esterno comune. Se la rete attraversa giunzioni fra pezze NURBS compatibili, seleziona tutte le pezze del supporto. Per lo sformo il kernel può uniformare gradi e nodi lungo la giunzione anche in presenza di uno spigolo.
- Su una calotta a proiezione affine puoi usare anche ellissi annidate con centri e assi diversi. Ogni ellisse interna deve racchiudere la cresta mediale della precedente. Controlla in anteprima il numero di isole quando la gola attraversa una base piana perpendicolare al tiro. Regola l’angolo se lo spessore si annulla in un solo punto.
- In modifica, a parametri invariati, Sformo riutilizza il risultato e la mesh disponibile alla qualità corrente. L’anteprima mostra le facce semitrasparenti e aggiunge le curve UV. Le curve restano nell’anteprima.
- Sono supportati anche ovali asimmetrici a larghezza polinomiale o razionale e coppie di ellissi secanti congruenti con centro comune e rapporto fra gli assi inferiore a 2. Gli assi maggiori possono essere obliqui. Vedi [casi verificati e limiti](docs/sformo-verifiche.md).
- La calotta può tagliare una base piana, una porzione cilindrica o una base spline. Una gola che attraversa la base può separare il pezzo in più solidi. Controlla in anteprima il numero di componenti.
- Un piano di appoggio inclinato dallo sformo può tagliare un raccordo conico anche dopo la scomparsa della parete intermedia. Controlla in anteprima che entrambe le basi conservino area.
- Due catene di fianchi spline o NURBS estrusi possono chiudere più colli insieme. Se una cresta attraversa una giunzione tangente, i fianchi consecutivi possono diventare una sola faccia. Se invece i due fianchi formano uno spigolo, selezionali entrambi. Nel taglio contro un terzo fianco lo spigolo può terminare sulla cresta. Se il prolungamento naturale delle spline si ripiega, Sformo può regolarlo oltre gli estremi senza spostare i poli del profilo. Fianchi curvi separati da tratti rettilinei possono convergere in un vertice interno oppure formare più vertici collegati da creste. Su una base divisa, controlla in anteprima quali fori restano chiusi in ciascuna regione. Quando il taglio raggiunge più fori passanti, il kernel sottrae i loro volumi dopo aver propagato lo sformo lungo i raccordi tangenti. Un contatto puntuale può unire due contorni sul piano. Anche un prisma concavo con fianchi piani può avere più raccordi a punta sul piano neutro. Seleziona tutti i fianchi interessati e verifica in anteprima la separazione delle regioni sulla base. Al primo contatto sulla base il comando crea un vertice comune. Se entrambi i fianchi si intersecano sulle due basi, il pezzo può separarsi in più solidi. I fori che rimangono interamente in una regione seguono quella regione. Se un fianco attraversa un foro passante, il comando può aprire il foro sulla parete curva, anche per profili interni misti.
- Per le estrusioni da spline e le rivoluzioni complete o parziali puoi inclinare il piano neutro. Sui fianchi di rivoluzione il piano inclinato può tagliare ogni meridiano più volte. Se una traccia esce dal bordo, Sformo può prolungare il meridiano spline, NURBS o ad arco e rifilare il risultato sulle basi originali. Le tracce sul piano restano fisse. La cresta tra due fasce può cambiare quota lungo il giro. Se le fasce divergono, prova a invertire il segno dell’angolo.
- Su una lamina NURBS a paraboloide di rivoluzione, una sezione circolare può essere interamente interna al contorno. Il risultato è un cono rifilato che conserva il cerchio neutro. Controlla in anteprima la quota dei bordi e la posizione del vertice.
- Su una lamina rigata, il calcolo può prolungare le generatrici rettilinee per seguire una traccia neutra che cambia direzione. Con un rifilo rettangolare in UV e una proiezione regolare, il comando può conservare anche tracce rettilinee tangenti, reti di tracce isoparametriche e incroci tra più rette oblique. Crea facce piane che si incontrano lungo le bisettrici. La quota dei bordi può cambiare. Verifica il risultato in anteprima.

[Esempi numerici e verifiche dello sformo](docs/sformo-verifiche.md)

In **Estrusione**, la fine **Fino al prossimo corpo** arresta il profilo sulle prime superfici esatte incontrate nel verso **Positivo** o **Invertito**, anche quando appartengono a più corpi. Richiede contorni chiusi solidi e un solo verso. Considera i solidi precedenti attivi e non consumati, anche nascosti manualmente; i corpi limite restano disponibili e si aggiornano con la storia. Se manca la copertura del profilo o la geometria presenta sottosquadri, ostacoli interni o superfici non certificabili, il comando segnala un errore. Non è disponibile con simmetrica, due versi o sola superficie.

La fine **Fino a una faccia o a un piano** accetta anche riferimenti a facce libere valide. Il risultato può usare la booleana di unione dell'estrusione quando geometricamente valida. Il caso Schizzo 3 / Corpo 1 di `Superfici.prt`, incluse entrambe le modalità e il verso Invertito, è documentato nel [rapporto di correzione](docs/superfici-estrusione-2026-11-02.md).

Le **Loft** solide e di superficie offrono elenchi ordinabili e riferimenti associativi:

- Sezioni e guide da schizzi, singole entità, bordi esatti e curve 3D proiettate o estratte. Le sezioni da schizzo intero escludono la costruzione. La scelta funziona nella vista e nella storyboard, anche per schizzi nascosti.
- Sezioni puntuali da entità Punto o vertici, solo al primo o all'ultimo profilo e con almeno una sezione curva. Uno schizzo con un solo punto può essere scelto interamente.
- Condizioni G0/G1/G2 ai profili, influenza e **Inverti normale** indipendente ai due estremi. **G1 — tangente a un piano** accetta piani principali, di costruzione o facce piane che contengano la sezione; le guide devono essere compatibili con la condizione.
- **Condizione trasversale** delle guide: libera, G1 normale al piano del profilo con inversione, oppure G1 tangente a una o più facce adiacenti. Le curve spaziali richiedono un piano esplicito per la modalità normale; gli appoggi devono essere incidenti e compatibili. Questi controlli sono distinti da G0/G1/G2 lungo la guida e non si applicano alla loft rigata.
- **Modifica corrispondenze fra sezioni**: punti trascinabili sui profili e posizioni percentuali lungo le curve per controllare cuciture e torsioni; aggiunta/rimozione dei collegamenti, inversione di una sezione e ripristino **Automatico**. Le corrispondenze incoerenti vengono segnalate.
- **Unisci facce tangenti** elimina i bordi fra le pezze compatibili che il kernel può concatenare senza nuovo fit. Non fonde qualsiasi coppia di facce G1; le cuciture necessarie alle superfici chiuse restano nel B-rep.
- Gli errori di attraversamento indicano guida e sezione con nome, freccia ed etichetta: guida rossa, sezione arancione.

Uso e limiti: [corrispondenze](docs/loft-corrispondenze-2026-11-04.md), [condizioni delle guide](docs/loft-controlli-guide-2026-11-04.md), [punti e piani](docs/loft-punti-piani-2026-11-05.md), [unione delle pezze](docs/loft-hook-2026-11-04.md#unione-delle-facce-tangenti).

Il catalogo della filettatura comprende 40 misure ISO a passo grosso e 22 combinazioni a passo fine. Il diametro geometrico resta quello della faccia scelta; il catalogo propone i parametri nominali.

Nei pannelli **Unione**, **Intersezione** e **Differenza**, la selezione degli strumenti parte già attiva usando il corpo A mostrato nel pannello: trascina un rettangolo per aggiungere più corpi alle spunte esistenti. Da sinistra a destra selezioni i corpi interamente inclusi; da destra a sinistra anche quelli attraversati. Un clic aggiunge/toglie un corpo; **Esc** o **Termina selezione** interrompe la selezione; **Strumenti dalla vista** la riattiva. Puoi cambiare A con il relativo selettore. I corpi scelti sono evidenziati.

**Taglia superfici → Taglia entrambi** permette di scegliere le porzioni da conservare di ciascun corpo e ricucirle in un nuovo risultato. Una lamina chiusa non viene promossa automaticamente a solido; per un volume usare la cucitura quando valida. Le booleane e i tagli lavorano sulle superfici esatte, anche NURBS, nei casi supportati dal kernel. [Esempi e limiti verificati](docs/knifehandle-taglio-reciproco-2026-11-05.md).

**Funzioni → Superfici → Taglia superficie… → Con più superfici** permette di spuntare più strumenti e scegliere una o più regioni del corpo sorgente. Con **Rifila tutti i corpi**, ogni partecipante viene diviso dalle altre superfici e ha il proprio elenco di regioni. Seleziona le parti nella vista o nell’elenco. L’anteprima mostra il risultato in ambra e i contorni delle altre regioni selezionabili. Le scelte vengono memorizzate nel documento.

Il comando **Raggio** comprende quattro schede con illustrazioni: **Costante**, **Conico**, **Variabile** e **Tra facce**. I conici offrono sezioni ellittiche (ρ < 0,5), paraboliche (ρ = 0,5) e iperboliche (ρ > 0,5), controllabili tramite ρ oppure raggio di curvatura al centro della sezione. Il raggio variabile accetta più bordi: quelli tangenti formano un percorso unico con 2–64 punti equidistanti lungo la lunghezza totale. I percorsi disgiunti hanno tabelle indipendenti, visibili selezionando un bordo nell’elenco; ogni percorso ha interpolazione morbida o lineare e inversione del verso. I punti con etichetta R si trascinano nella vista 3D per cambiare i raggi e aggiornare l’anteprima; sui percorsi chiusi i raggi iniziale e finale restano uguali. Il raccordo tra facce richiede due facce adiacenti dello stesso corpo e raccorda i loro bordi condivisi. La propagazione tangente è disattivabile; nel modo variabile resta disattivata. Il pannello si può chiudere anche durante il calcolo dell'anteprima. Il supporto è stato introdotto nel formato nativo 59, mantenendo la lettura dei documenti precedenti.

Su un **poliedro convesso**, in **Raggio → Costante**, si possono selezionare insieme anche quattro o più spigoli che convergono nella stessa punta. Su una piramide scegli tutti gli spigoli inclinati per fermarti sul piano di base, oppure includi il perimetro per arrotondare anche la base. Il raccordo può consumare uno smusso corto. Su un parallelepipedo con tutti gli spigoli selezionati, un raggio pari a metà della dimensione minore può produrre una piastra a bordo tondo, una capsula o una sfera. [Esempi e limiti geometrici](docs/raggio-poliedri.md).

Su un solido puoi anche scegliere tutti gli spigoli che convergono sul fondo o sul bordo di una tasca, comprese le pareti curve. In **Raggio → Variabile** imposta una tabella per percorso. Se i rami sono tutti concavi o tutti convessi, la calotta comune usa il raggio terminale minore e gli altri rami ritrovano gradualmente la propria legge. Nei vertici misti a tre rami puoi usare tabelle variabili. Su solidi e superfici aperte, con tutti i rami selezionati a un vertice interno di almeno quattro spigoli, **Raggio a zero ai vertici** nelle schede Costante e Variabile riduce localmente i raggi e conserva il vertice originale. L’opzione è disattivata inizialmente. [Giunzioni e limiti](docs/raggio-poliedri.md#giunzioni-multiple-su-solidi).

I pannelli hanno un'intestazione compatta e un menu **⋮** per l'aggancio a sinistra/destra e **Usa tutta l'altezza disponibile**; restano sotto il ribbon. OK e Annulla deselezionano il comando. Nei piani di costruzione ogni riferimento, anche già definito, si rimuove con **×**. Le preferenze vengono conservate; trascinare il pannello permette di sganciarlo e riagganciarlo.

Durante una funzione, il riquadro sinistro del ribbon offre **Conferma/Annulla** o **Chiudi**; durante uno schizzo offre **Termina**. Uscendo da Estrusione o Rivoluzione mentre lo schizzo resta in modifica, il ribbon torna alla scheda **Schizzo**. Il pannello Loft parte da 440 px, con etichette vicine agli elenchi e frecce **↑/↓** compatte; rispetta le dimensioni salvate dall'utente. Le illustrazioni usano uno sfondo bianco nel tema chiaro. [Uso dei nuovi controlli](docs/ui-ribbon-loft-filettature-2026-11-05.md).

### Curva 3D da due schizzi

In **Curva proiettata** scegliere **Schizzo su schizzo (curva 3D)**, i due schizzi su piani non paralleli e le singole curve da usare. Gli elenchi e il pulsante **Scegli curva nella vista** permettono di escludere le altre entità. L’anteprima mostra la curva spaziale ottenuta dall’intersezione delle due proiezioni normali; la feature dipende da entrambi gli schizzi e si rigenera dopo le modifiche.

Il risultato usa NURBS esatte quando possibile e una curva implicita esatta negli altri casi, conservata tramite gli input nel documento nativo. Anche i rami impliciti si possono usare come riferimenti associativi in altri schizzi con **Converti spigoli**, snap, quote, PointOnCurve e Pierce, oppure come sezioni e guide di loft; sweep, conversione libera in NURBS e STEP/IGES restano indisponibili per questi rami; piani paralleli e degenerazioni non risolvibili danno errore. [Uso, geometria e verifiche](docs/curva-proiettata-due-schizzi-2026-11-02.md).

### Ripetizioni di funzione e riempimento automatico

Nelle ripetizioni lineari e circolari puoi variare più quote o parametri con incrementi costanti `q(i) = q(0) + i * incremento`. Usa **Il corpo intero** per ripetere il risultato della funzione sorgente, anche se crea un corpo autonomo. Usa **Una funzione** per ripetere il materiale aggiunto o sottratto al corpo di base. Le quote degli schizzi diretti si selezionano nella viewport. Le esclusioni conservano l’indice delle istanze. [Uso delle variazioni](docs/ripetizioni-variabili-2026-11-04.md).

**Funzioni → Ripetizione → Riempimento automatico…** dispone corpi o strumenti di funzioni additive/sottrattive dentro uno schizzo chiuso o una faccia piana:

- Schemi **rettangolare, sfalsato, esagonale e concentrico**, con icone di anteprima, passi e rotazione della disposizione.
- Esclusione dei fori e delle copie il cui ingombro rettangolare conservativo esce dal contorno; le copie mantengono l'orientamento della sorgente. La disposizione esagonale non cambia la forma del corpo ripetuto.
- Massimo 500 copie. Questa modalità non usa variazioni di quota o esclusioni numerate; le funzioni booleane con più strumenti non sono ammesse come sorgenti.

I risultati mantengono corpi e dipendenze nella storyboard, con modifica, rigenerazione e Undo/Redo. [Riempimento: dettagli e verifiche](docs/riempimento-sviluppo-adattamento-2026-11-05.md#riempimento-automatico).

### Modellazione di superfici

- Estrusione di profili aperti, Loft di superfici e Sweep di superfici.
- Superfici planari, rigate, tra curve e di riempimento.
- Selezione di bordi e curve per definire contorni, sezioni e guide. Attiva il campo di scelta del pannello, poi scegli nella vista o nella storyboard: clic sullo schizzo per il contorno intero, espansione per singole entità e bordi dei corpi. Si possono scegliere anche schizzi nascosti, senza mostrarli nel documento.
- Copia e rimozione di facce.
- Offset, estensione e taglio delle superfici.
- **Estendi superficie** apre subito il pannello: i bordi si aggiungono o rimuovono nella vista, con distanza, tipo, contorno completo e anteprima nello stesso pannello.
- **Estendi fino a riferimento**: un bordo libero prosegue fino a un piano o a una faccia, anche curva, entro una distanza massima di ricerca.
- **Superficie da rete di curve**: due famiglie ordinate U/V, con un solo incrocio 3D per coppia, generano celle di Coons cucite con continuità interna G0.
- Riempimenti con continuità **G0/G1/G2 per singola faccia adiacente**, ereditabile dall'impostazione comune; influenza e guida della forma restano associate alla faccia.
- **Modifica poli NURBS**: gabbia selezionabile e trascinabile nella vista, tabella XYZ e pesi; modifiche parametriche relative alla sorgente.
- Cucitura di più superfici; creazione di un solido quando chiudono un volume valido.
- Aggiunta di spessore per trasformare superfici in solidi.
- Ripetizione lineare, circolare e specchio delle superfici.

I comandi di superficie sono nel menu **Funzioni → Superfici**. Le reti accettano 2–16 curve aperte per famiglia; riordinare le curve con Su/Giù quando gli incroci non sono monotoni. Non è una superficie globale Gordon con G1/G2 fra le celle. L'estensione richiede che il riferimento attraversi tutto il prolungamento senza tagliare la superficie iniziale; aumentare la distanza di ricerca se necessario.

L'editor dei poli lavora su una o più facce NURBS dello stesso corpo, anche cucito o solido. Seleziona le facce nella lista o con **Scegli facce nella vista**: un secondo clic toglie la faccia. Le gabbie compaiono insieme; la colonna **Faccia** distingue i poli e consente spostamenti di gruppo tra griglie. Trascina sullo sfondo per ruotare, anche con più poli selezionati. Per il riquadro usa **Alt + trascinamento** oppure attiva **Selezione rettangolare**; Maiusc aggiunge, Ctrl/Cmd alterna ed Esc annulla il riquadro. Il rilascio fuori vista o la perdita di cattura chiudono il trascinamento; il cambio di approssimazione annulla l’interazione prima di ricostruire la griglia. Le facce escluse restano nel corpo. Nella modalità originale conserva gradi, nodi e rifilature UV, inclusi i fori. Con i vincoli automatici disattivati, i giunti condivisi devono restare coincidenti: sposta insieme i poli corrispondenti; una modifica che apre il giunto viene rifiutata. Il trascinamento avviene sul piano dello schermo; per il terzo asse usare la tabella o ruotare la vista. La tabella virtuale consente griglie grandi, con una gabbia di display alleggerita. **Semplifica la griglia** abilita spinner U/V comuni alle facce selezionate (4–256 poli per direzione): aggiornano automaticamente la superficie bicubica e mostrano lo scostamento campionato iniziale per faccia e il massimo delle facce selezionate. **Adatta i poli allo scostamento** aumenta automaticamente U/V in background; parte anche quando si attiva l’approssimazione o si cambia lo scostamento, se necessario. La conferma richiede il rispetto del limite scelto; cambiare U/V azzera gli spostamenti. Restano rifilature UV e fori; i bordi 3D seguono la superficie approssimata. Pesi positivi, fino a 4096 poli modificati per funzione. [Esempio Hook e limiti](docs/poli-nurbs-griglia-2026-11-09.md). Se la struttura della griglia cambia a monte, ricaricare la griglia e riselezionare i poli. I controlli di regolarità sono campionati e non certificano l'assenza globale di auto-intersezioni. Le nuove funzioni partecipano a rigenerazione, Undo/Redo, salvataggio e revisioni; il formato nativo 54 conserva i nomi topologici degli appoggi degli schizzi e dei vincoli Pierce e legge i formati precedenti.

Le **facce analitiche** (piani, cilindri, coni, sfere e tori) vengono convertite automaticamente in NURBS esatte prima della modifica. Un piano parte da una griglia 4×4; gli spinner consentono di cambiarne la densità. Restano i bordi, le rifilature e i fori, mentre il corpo sorgente rimane invariato. [Conversione e verifiche](docs/poli-nurbs-analitiche-2026-11-09.md).

**Trascina anche i poli vicini** distribuisce il trascinamento nella stessa griglia, con raggi U/V regolabili e vicini verdi. G1 conserva i giunti tangenti tra facce; su una faccia isolata non distribuisce da solo lo spostamento. Le coordinate in tabella agiscono sul singolo polo. [Uso e prove](docs/poli-nurbs-trascinamento-morbido-2026-11-10.md).


**Continuità opzionale dei poli:** attiva **Mantieni i bordi connessi (G0)** per propagare il movimento sui giunti; **Mantieni la tangenza esistente (G1)** include anche i poli della fascia tangente. Le facce NURBS adiacenti vengono incluse e i poli automatici sono verdi. **Verifica continuità** mostra apertura e scarto angolare campionati; gli spigoli netti vengono conservati. I giunti con griglie incompatibili sono protetti e segnalati. Si salvano la griglia risolta e le opzioni; i vincoli vengono ricalcolati a ogni nuovo gesto, anche sui poli già modificati. Esc ripristina la forma precedente e la riapertura conserva la stessa griglia. [Uso e limiti](docs/poli-nurbs-continuita-2026-11-09.md).

Il contorno può essere uno schizzo oppure più facce piane complanari. In **Scegli contorno nella vista** aggiungi le facce con clic successivi, poi **Termina selezione**; **Rimuovi** toglie le righe evidenziate. Le facce adiacenti formano un’area comune e le copie possono attraversare il bordo interno; fori e contorno esterno restano esclusi.

#### Taglio di solidi tra due superfici

**Funzioni → Superfici → Taglia superficie…**, con **Tipo di taglio → Tra due superfici (solidi)**, conserva tutti i volumi del corpo sorgente compresi tra due facce. Funziona anche con un corpo che contiene più solidi separati. Scegli il corpo e le due facce nella vista o nella storyboard; puoi invertire separatamente il lato mantenuto per ciascun limite. I tagli vengono richiusi sulle superfici esatte. Le facce finite devono attraversare completamente i volumi; estendile prima se necessario. La funzione conserva riferimenti associativi, modifica, anteprima e Undo/Redo (schema estensioni superficie9).

#### Distensione e appiattimento su un piano

**Funzioni → Superfici → Distendi superficie…** accetta più facce e un piano di destinazione principale o di costruzione. Scegliere le facce nella vista o nella storyboard; un secondo clic le rimuove, **Termina selezione** o **Esc** avvia l'anteprima. Posizione e rotazione sono modificabili.

Lo sviluppo mantiene lunghezze e forma intrinseca per i piani, i cilindri e i coni supportati; i coni richiedono contorni isoparametrici e le cuciture periodiche complesse possono richiedere una divisione preventiva. Le facce multiple diventano isole piane separate da 1 mm: non un unico sviluppo cucito. Le superfici a doppia curvatura vengono rifiutate; il comando non riconosce qualsiasi NURBS sviluppabile. La sorgente tridimensionale viene conservata.

In **Metodo → Appiattisci insieme di superfici** puoi appiattire anche una superficie a doppia curvatura oppure due facce tangenti dello stesso corpo con bordo comune U isoparametrico. Le facce formano una lamina piana collegata: il bordo comune resta condiviso. **Centra origine sulle superfici** suggerisce l'ancoraggio, modificabile con U/V; piano, posizione e rotazione restano selezionabili. **Esito** mostra variazioni locali campionate delle lunghezze e dell'area e lo scarto dei contorni. Questo metodo ammette deformazione e non sostituisce lo sviluppo esatto. Le superfici periodiche devono essere prima aperte. La nuova definizione richiede lo schema7; riferimenti, modifica, Undo/Redo e rigenerazione rimangono associativi.

#### Deformazione di corpi sulle superfici

**Funzioni → Superfici → Deforma corpo su superficie…** accetta più corpi solidi e/o singole facce. I corpi restano solidi separati e le facce diventano lamine; non vengono fusi automaticamente. Impostare piano sorgente, punto U/V sulla destinazione, posizione, rotazione e distanza normale. La conservazione dei corpi sorgenti è opzionale.

Per un riempimento, evidenziare uno dei risultati nell'elenco e premere **Copie**; scegliere la faccia destinazione e **Centra e allinea dalla sorgente**. Il comando recupera il piano dello schizzo quando disponibile e orienta la disposizione sulla faccia, lasciando modificabili i valori. Sul file KnifeHandle attuale sono state verificate 155 copie rigide su B15:F5 e B15:F6, con salvataggio, rigenerazione e Undo/Redo.

**Scegli superfici nella vista** consente di aggiungere più destinazioni: formano un unico appoggio e il corpo può attraversare giunzioni tangenti compatibili. Con più facce, il calcolo segue la normale all'appoggio della prima faccia e segnala vuoti, sovrapposizioni e giunzioni incompatibili; non è un avvolgimento universale di superfici ripiegate. Con una destinazione singola la mappa segue il carrier UV, senza ritaglio automatico al bordo della faccia. L'altezza locale segue la normale; può verificarsi stiramento tangenziale. Fit e controlli usano curve/superfici B-rep, senza mesh di calcolo.

Nel selettore **Metodo**, **Posiziona senza deformare** dispone ogni sorgente come corpo rigido: il centro della sua impronta si appoggia alla destinazione e l'asse normale segue la normale locale. Forma e dimensioni rimangono invariate; una base piana resta piana. **Centra e allinea dalla sorgente** usa la giunzione topologica comune quando si scelgono più facce dello stesso corpo. Il centraggio multifaccia verifica anche una piccola traslazione della disposizione, riportata nei campi X/Y; dimensioni e spaziatura delle copie restano invariate. I corpi spuntati e il piano di centraggio sono evidenziati nel viewport.

Il metodo **Piega da superfici appiattite** costruisce una corrispondenza comune fra piano e insieme di superfici, basata sulle lunghezze delle isocurve, e ne applica l'inversa alle sorgenti. Le basi vengono piegate sul carrier e lo spessore segue le normali locali. Supporta una faccia oppure due facce tangenti dello stesso corpo con giunzione U isoparametrica. Per nuove operazioni e' il metodo iniziale; le operazioni gia' salvate mantengono il precedente. Usa **Copie**, scegli le destinazioni e premi **Centra e allinea dalla sorgente**. La definizione associativa e' salvata nello schema6; il lettore aggiornato e' necessario. Non promette isometria sulle superfici a doppia curvatura. Lo sviluppo esatto resta un comando distinto. L'aderenza non implica proporzioni invariate: su KnifeHandle i bordi variano circa da -20,5% a +14,3%. Vedi il [rapporto della mappa piano/superfici](docs/confronto-flatten-quilt-creo-2026-11-06.md).

Se il riempimento usa il contorno di una funzione **Appiattisci insieme di superfici**, **Copie** riconosce la sua mappa. In **Piano / mappa sorgente** compare **Mappa di …**: piano, ordine delle facce, origine U/V, rotazione e spostamenti derivano dall’inversa dell’appiattimento e non vengono ricentrati. Vale anche per appiattimenti ruotati di 90° o traslati. Il collegamento è associativo e richiede lo schema8 delle estensioni superficie; i piani liberi e i metodi precedenti restano disponibili.

Queste operazioni conservano riferimenti associativi, modifica, anteprima, Undo/Redo e salvataggio nativo. [Uso, precisione e limiti](docs/riempimento-sviluppo-adattamento-2026-11-05.md).

### Storia parametrica e documenti

- Storyboard con schizzi, feature e corpi; selezione sincronizzata con la vista 3D.
- Modifica dei parametri delle operazioni e rigenerazione del modello.
- Spostamento delle feature nella storia nel rispetto delle dipendenze.
- Soppressione e riattivazione delle feature; cursore per lavorare in una posizione della storia.
- Selezione multipla, rinomina, visibilità e cancellazione di oggetti e feature.
- Evidenziazione delle facce di una feature o di un intero corpo.
- Annulla/ripeti per le modifiche al documento.
- Grafo delle dipendenze tramite **Visualizza → Debug history / storyboard**.
- Salvataggio delle definizioni parametriche e, facoltativamente, dei corpi già calcolati per accelerare la riapertura.
- Blocco esclusivo dei documenti aperti e salvataggio tramite file temporaneo per proteggere la scrittura.

### Tavole 2D

Viste proiettate, sezioni, dettagli e ausiliarie; viste interrotte orizzontali o verticali con anteprima e quote del modello completo. Vedi [viste interrotte](docs/drawing-breaks.md) per uso e limiti. I dettagli circolari, rettangolari o a polilinea possono essere collegati alla vista madre con una linea che segue gli spostamenti.

**Inserisci → Rugosità superficiale** aggiunge specifiche Ra/Rz in micrometri, con asportazione richiesta/vietata e processo opzionale. Simboli e richiami sono associati alla geometria e vettoriali nel PDF; proprietà, Undo e file `.drw` conservano i campi. [Uso e limiti](docs/drawing-revisions-study.md#rugosità-superficiale-strutturata--30-ottobre-2026).

Durante il primo posizionamento e il trascinamento delle quote, guide lampeggianti agganciano il centro del testo alla quota più vicina nel verso del movimento, in orizzontale e verticale. Vicino alle frecce ha priorità lo snap fra punte coincidenti, anche tra una quota angolare e una lineare con lato comune: un cerchio lampeggiante indica il punto condiviso. Alt esclude gli agganci, Esc annulla; il rilascio crea un solo Undo. [Allineamento grafico](docs/drawing-revisions-study.md#allineamento-grafico-delle-quote--30-ottobre-2026).

### Visualizzazione e analisi

ForgeCAD è scritto in **C++17** con **Qt 6** e una viewport **bgfx** su Metal, Vulkan e Direct3D 11, con ripiego **OpenGL 3.3 Core**. L’interfaccia usa lo stile comune Fusion e due palette dell’app, chiara e scura. In **Visualizza → Tema** si può scegliere **Chiaro**, **Scuro** oppure **Segui il desktop** (predefinito). La scelta viene salvata e aggiorna anche le finestre e i pannelli già aperti, mantenendo lo stesso disegno dei controlli tra le piattaforme. Il riconoscimento dello schema usa Qt 6.5+; sui backend precedenti dipende dalle notifiche della palette di sistema.

- Rotazione, pan, zoom e inquadratura della scena.
- Modalità filo di ferro, ombreggiata e ombreggiata con bordi.
- Visualizzazione e selezione dei bordi nascosti; identificativi topologici di facce e bordi.
- In **Visualizza → Vista in sezione**, trascina gli anelli per inclinare il piano e la freccia per spostarlo lungo la normale. Modifica **Inclinazione** nel pannello per impostare l’angolo in gradi. Tieni premuto **Shift** durante il trascinamento della freccia per agganciarti a vertici, spigoli e facce visibili. **Parametri della sezione → Ripristina orientamento** riporta il piano a 0°.
- Griglia, piani e assi configurabili, anche in primo piano.
- Qualità della tassellazione bassa, media o alta; antialiasing MSAA.
- Illuminazione Studio, Morbida e Ispezione con sfondo, luce ambiente e colori personalizzabili.
  In **Ispezione** lo sfondo illumina le superfici e solo i due pannelli producono riflessi.
  In **Visualizza → Luci scena → Modifica luci…** scegli il pannello e imposta **Rotazione pannello**.
  L’angolo positivo ruota la luce in senso antiorario attorno al suo centro nel piano della vista.
  Le configurazioni salvano separatamente i due angoli.
- Trasparenza dei corpi nello schizzo e personalizzazione dei pannelli delle funzioni.
- Misura della geometria selezionata.
- Proprietà geometriche e di massa: volume, area, lunghezza, baricentro, tensore d'inerzia e momenti principali, secondo il tipo di geometria.
- Analisi di curvatura, zebra, continuità delle giunzioni e pettini di curvatura di curve e superfici.
- **Analisi → Analisi di sformo**: scegli il corpo risultante e un asse X/Y/Z, un vettore o la normale di una faccia piana. Imposta lo sformo minimo e la tolleranza attorno a 0°, poi premi **Aggiorna analisi**. La mappa distingue i due segni, le zone neutre, gli angoli insufficienti e i possibili sottosquadri. Il rapporto mostra gli intervalli campionati per faccia. Sui solidi la ricerca dei sottosquadri verifica l’accesso delle due metà dello stampo lungo l’asse scelto sul singolo corpo. Sulle superfici aperte si valutano gli angoli. Il risultato dipende dal campionamento delle facce.
- Analisi delle micro-geometrie.
- Tassellazione con CUDA quando compilata e disponibile; percorso CPU in assenza di CUDA.

## Formati supportati

| Formato | Apertura / importazione | Salvataggio / esportazione |
|---|---|---|
| `.prt` di ForgeCAD | Documento nativo con storia parametrica | Documento nativo |
| STEP (`.step`, `.stp`) | Importazione della geometria | AP242, AP214 e AP203 |
| IGES (`.igs`, `.iges`) | Importazione della geometria | IGES 5.3: solidi (186) e superfici (144) |
| STL | — | Mesh triangolare |
| OBJ | — | Mesh quadrangolare, per esempio per Blender |

Il formato nativo corrente è **66**: comprende variazioni dei parametri, corrispondenze delle loft, unione delle facce e condizioni G1 ai piani. Riempimento e mappature conservano definizioni e riferimenti associativi; le destinazioni multiple richiedono un lettore aggiornato. Dal formato 56 i salvataggi usano Zstandard con checksum separati per definizione e cache, senza perdere precisione geometrica o mesh. I file precedenti, inclusi quelli zlib (1–55), restano leggibili.

La cache dei corpi evita di ricostruire la storia all'apertura. In **Opzioni → Memoria per la cache all'apertura** il budget automatico usa al massimo un ottavo della RAM disponibile, fino a 4 GiB; si può scegliere un limite più basso. Una cache oltre il budget viene ignorata e i corpi vengono ricalcolati. **Nuova tavola 2D** riusa i corpi del modello aperto dopo il salvataggio, verificando che il file non sia cambiato; non ricostruisce la storia per creare il foglio vuoto.

I documenti `.prt` di ForgeCAD hanno una firma interna `FCAD`: l'estensione non indica compatibilità con i documenti di altri CAD. STEP e IGES trasferiscono la geometria senza ricreare lo storyboard parametrico originale. Le esportazioni STEP/IGES usano i corpi visibili.

## Requisiti

| Componente | Requisito |
|---|---|
| Sistema | Linux con sessione grafica, macOS o Windows x64 |
| Compilatore | C++17, GCC o Clang (ClangCL su Windows), C++20 per bgfx; su macOS anche Objective-C++ e AppKit |
| CMake | 3.21 o successivo |
| Qt | Qt 6 con Widgets, OpenGL e OpenGLWidgets, inclusi i file di sviluppo |
| Grafica | Driver e contesto desktop OpenGL 3.3 Core |
| OpenCASCADE / OCCT | Facoltativo: serve solo a compilare `forgekernel_tests`, che confronta il kernel con OCCT; non serve all'applicazione |
| CUDA | Facoltativa, per la tassellazione su GPU NVIDIA |

L'applicazione e il kernel proprio non usano mai OpenCASCADE: l'eseguibile `forgecad` non lo collega e OCCT non viene distribuito con ForgeCAD. Serve solo come riferimento indipendente nei test di confronto del kernel (`kernel/occt_tests`). Se OCCT non è installato, CMake salta questi test con un avviso; per escluderli esplicitamente configurare con `-DFORGECAD_BUILD_OCCT_TESTS=OFF`.

Le istruzioni seguenti descrivono una compilazione dai sorgenti. Usare una cartella di build nuova su ogni macchina, evitando cache CMake e binari provenienti da un altro sistema.

## Renderer del viewport

ForgeCAD prova **bgfx/Metal su macOS** e **bgfx/Vulkan su Linux con GPU NVIDIA**
quando il backend è incluso nella build. Prima di aprire la finestra principale,
un processo separato disegna un fotogramma di prova con il dispositivo e gli
shader configurati. Se il controllo fallisce, ForgeCAD usa **OpenGL 3.3 Core**.
La barra di stato mostra il backend e la GPU in uso. L’impostazione vale per
tutte le schede del processo.
[Controlli all’avvio e prove sulle piattaforme](docs/viewport-performance.md#avvio-automatico-bgfx-su-macos-e-linux-nvidia).

Con `-DFORGECAD_ENABLE_BGFX=AUTO` (predefinito) CMake abilita bgfx quando
trova l’SDK **1.173.9671**, il compilatore di shader **shaderc** e i moduli Qt
richiesti. `ON` richiede quelle dipendenze e `OFF` compila senza bgfx.
[Compilazione su Linux](#bgfx-e-vulkan-su-linux) · [Compilazione su macOS](#bgfx-e-metal-su-macos).

Imposta `FORGECAD_RENDERER=opengl` prima di avviare ForgeCAD per usare OpenGL
in quella sessione. Le richieste esplicite `bgfx-vulkan` e `bgfx-metal`
eseguono comunque il controllo all’avvio. Le schede 3D e l’anteprima di
**Apri** condividono la sessione bgfx con Vulkan o Metal. Con il ripiego
OpenGL, il dialogo usa una superficie OpenGL propria.

Su **Windows x64**, estrai tutto lo ZIP in una cartella nuova e avvia **forgecad.exe** con un doppio clic. ForgeCAD prova **Direct3D 11** prima sulla GPU NVIDIA, poi sull’adattatore predefinito. In caso di errore usa OpenGL. Se hai configurato in precedenza `FORGECAD_RENDERER`, rimuovi la variabile per tornare alla selezione automatica.

Il pacchetto Windows include CUDA 12.9 con codice per Maxwell 5.2 (Quadro M2200) e successive architetture compatibili. I pacchetti Linux usano CUDA 13.5 da Turing 7.5. Serve un driver NVIDIA compatibile. Controlla **Opzioni → Tassellazione con CUDA** e la barra di stato. La tassellazione può restare sulla CPU mentre la vista e il rendering usano la GPU. Su Apple Silicon si usa Metal.
[Compilazione e prove su Direct3D 11](docs/viewport-performance.md#bgfxdirect3d-11-su-windows).

### Render finale

| Calcolo precedente | Caustiche nella 0.1 alpha |
| --- | --- |
| ![Calcolo precedente](docs/images/forgecad-caustiche-prima.png) | ![Caustiche nella 0.1 alpha](docs/images/forgecad-caustiche-dopo.png) |

Le due sfere concentrano la luce sul piano. Il confronto mostra come il nuovo calcolo delle caustiche attenua la puntinatura mantenendo i punti più luminosi. Ray tracing, IOR 1,5, Abbe 50, caustiche al 100%, 32 campioni per pixel e sei rimbalzi, senza filtro.

Con un viewport bgfx attivo, apri **Rendering → Render finale (ray tracing e path tracing)…**
per usare l’inquadratura corrente e i corpi o le superfici visibili. Imposta
risoluzione (fino a 4096 pixel per lato e 8,4 megapixel complessivi, entro il
limite della GPU), campioni per pixel (1–4096) e rimbalzi luce (1–16). Premi
**Avvia render** e usa **Salva PNG…** per esportare l’immagine completata.
La GPU deve supportare gli shader compute e la lettura del risultato.

Nel campo **Metodo** scegli **Ray tracing** per luce diretta, ombre,
riflessi a specchio e rifrazione. La rugosità attenua i riflessi. Aumenta
i campioni per migliorare i bordi e le ombre delle luci estese. **Path tracing**
(predefinito) calcola anche i rimbalzi diffusi della luce. Il pannello ricorda
la scelta indipendentemente dall’anteprima. Entrambi i metodi usano gli shader
compute di bgfx e non richiedono unità hardware dedicate al ray tracing.

Il ray tracing regola automaticamente la luminosità rispetto al path tracing
senza modificare le lampade. Confronta la luminanza HDR dei due metodi sulla
stessa griglia di 24 × 18 punti, prima del filtro e della conversione in PNG.
Misura separatamente pavimento, metalli e altri corpi opachi.
Esclude il fondale e le caustiche e scarta i decili
estremi dei rapporti. Il fattore è la media geometrica dei rapporti rimanenti,
limitata fra 0,125 e 32. Con meno di 8 misure utili o più di 256 lampade il
fattore resta 1. La correzione avvicina i mezzitoni. Ombre e riflessi dipendono
dal metodo. Per leggere le misure di una scena usa `FORGECAD_TRACE_METER=1`.

**Dispersione · Numero di Abbe** separa la luce nei solidi trasparenti.
Il valore iniziale è 50. Un valore basso, per esempio 20, enfatizza i colori.
A zero l’indice resta uguale per tutti i colori. Per un prisma usa una sezione
triangolare estrusa, IOR 1,5, trasparenza 100%, una lampada puntiforme e una
fessura per restringere il fascio. Attiva le caustiche per vedere lo spettro
proiettato. Il motore usa sette bande e una curva di Cauchy a due termini
ricavata dall’IOR e dal [numero di Abbe](https://www.edmundoptics.com/knowledge-center/application-notes/optics/understanding-optical-windows).
È un’approssimazione per il rendering. La dispersione vale per tutti i solidi
trasparenti del render ed è salvata nelle preferenze.

**Caustiche** regola la luce concentrata dal vetro e dalle superfici lucide
sui corpi e sul pavimento. Parti da **100%** con una lampada puntiforme,
un solido trasparente con IOR 1,5 e un pavimento chiaro. Puoi arrivare
al 400% per enfatizzare l’effetto. A **0%** (predefinito) il calcolo è disattivato.
Il valore si applica al render e si richiama quando attivi un’anteprima.

La CPU traccia i fotoni delle lampade della scena e prepara una mappa
tridimensionale condivisa con la GPU. Il contributo è additivo e approssimato.
Le immagini HDRI non emettono fotoni. Il filtro adatta il raggio alla densità
dei raggi arrivati sulla stessa superficie. Questo riduce i punti isolati
nelle zone poco illuminate e conserva i dettagli dove i raggi convergono.
L’anteprima usa meno fotoni e un raggio minimo più ampio del render finale. La preparazione può richiedere tempo nelle scene
complesse anche quando si sceglie la sola GPU.

In **Dispositivi di calcolo** puoi scegliere **GPU (bgfx)** oppure
**CPU + GPU (automatico)**. La modalità ibrida misura la velocità dei due
dispositivi sulla stessa zona dell’immagine e assegna tasselli distinti a CPU
e GPU. Il filtro riceve l’immagine completa. Con **Tiling GPU → Automatico**,
il render confronta tre altezze di tassello per la GPU. Con **Fisso** puoi
impostare da 8 a 256 righe per tassello GPU. La CPU seleziona la propria
altezza in automatico. Il pannello mostra la ripartizione del lavoro e le
altezze utilizzate e salva i valori nelle preferenze utente alla chiusura.

**Riduzione grana** seleziona il filtro indipendentemente dai dispositivi
che calcolano i campioni. **Nessuno** disattiva il filtro e **bgfx (GPU)** usa
gli shader integrati ed è la scelta predefinita. **Open Image Denoise (CPU)**
usa la libreria opzionale OIDN. ForgeCAD fornisce a OIDN l’immagine HDR
lineare, l’albedo e le normali prima del tone mapping.
**Open Image Denoise (Metal)** è disponibile con bgfx/Metal, OIDN 2.2 o
successivo e una GPU Apple riconosciuta da OIDN. Il dispositivo Metal di
OIDN richiede macOS Ventura o successivo.
[Supporto Metal in OIDN](https://github.com/RenderKit/oidn/releases/tag/v2.2.0).

#### Installare Open Image Denoise

Installa o estrai un **SDK Open Image Denoise 2.x** per il sistema e
l’architettura in uso. Con bgfx attivo, CMake cerca OIDN automaticamente.
Se l’SDK è fuori dai percorsi di ricerca predefiniti, aggiungi
`-DOpenImageDenoise_DIR="/percorso/della/cartella/con/OpenImageDenoiseConfig.cmake"`
al comando di configurazione della piattaforma e ricompila il target `forgecad`.
[Pacchetti SDK di OIDN](https://github.com/RenderKit/oidn/releases).

Verifica che CMake riporti `Open Image Denoise: enabled for the bgfx final render`.
Se la build usa librerie OIDN condivise, mantieni disponibili le librerie
dell’SDK anche all’avvio. In assenza dell’SDK o con
`-DFORGECAD_ENABLE_OIDN=OFF`, rimane disponibile **bgfx (GPU)**.
[Licenze e note di distribuzione](LICENSES/README.md#open-image-denoise).

#### Anteprima e impostazioni della scena

In **Rendering → Sfondo e HDRI…**, **Intensità HDRI** regola i riflessi e la luce
indiretta dell’immagine HDRI. Lo sfondo visibile conserva la sua luminosità.
L’intensità è salvata nel .prt e parte da 100% nei documenti esistenti.

Attiva **Rendering → Anteprima ray tracing** o **Anteprima path tracing**.
Puoi passare direttamente da una all’altra. Seleziona di nuovo la voce attiva
per tornare alla vista raster. **Maiusc + R** attiva o disattiva l’anteprima
path tracing con il viewport attivo. Ogni anteprima usa il metodo corrispondente
e accumula fino a 48 campioni per pixel a risoluzione ridotta sulla GPU, con
riduzione grana disattivata. Quando cambi la scena o l’inquadratura, mostra
la vista raster durante l’interazione e riparte quando la vista si ferma.

In **Vista rendering**, usa le frecce per ruotare l’inquadratura prima del render.
Su macOS puoi usare anche **I** (su), **J** (sinistra), **K** (giù) e **L** (destra).
In **Rendering → Luci di scena…** imposta colore e intensità di ciascuna
lampada e trascina il suo indicatore nel viewport per spostarla. Le luci si
salvano nel `.prt` e sono usate dalla **Vista rendering** e da entrambi i metodi di render.
**Schermo intero** apre il render a 1:1. Usa la rotella o **−** e **+** per lo zoom,
**1:1** per tornare alle dimensioni originali e il trascinamento per scorrere.

In **Rendering → Pavimento…** puoi mostrare o nascondere il piano, spostarlo
e ruotarlo, anche con **Y verso l’alto**. Lo stesso pannello dei materiali dei
corpi permette di scegliere un preset, il colore, la metallicità, la rugosità,
la trasparenza e l’indice di rifrazione. Il pavimento è una superficie sottile.
Con **Texture colore → Carica…** scegli l’immagine e regola le ripetizioni e il
**Displacement**. La texture segue la posizione e la rotazione del piano.
Per conservare i colori originali della texture, scegli il bianco come tinta.
Con una foto di sfondo, modificare il materiale rende visibile il pavimento.
Per tornare alla sola proiezione delle ombre, riattiva **Solo ombre sulla foto di sfondo**.
Conferma per salvare posa e materiale insieme nel documento `.prt` o `.asm`.

In **Rendering → Materiali dei corpi…** regola **Trasparenza** e **Indice di
rifrazione (IOR)** per corpo. L’IOR va da 1 a 3 e parte da 1,5, tipico del vetro
comune. Entrambi i metodi deviano i raggi attraverso i solidi e calcolano i riflessi
alle interfacce. La vista raster usa la fusione col fondale e una stima del
riflesso. Trasparenza e IOR si salvano nel `.prt`.

Puoi anche incorporare una texture colore per corpo e
regolarne le ripetizioni. **Displacement** usa la luminosità della texture per
affinare e deformare la mesh di rendering, con il rilievo che sfuma verso i bordi
aperti e gli spigoli vivi. Il grigio medio è neutro e il
valore zero disattiva il rilievo. Posa, texture e ampiezza sono salvate nel file `.prt`.

## Scaricare i sorgenti

Da GitHub usare **Code → Download ZIP** ed estrarre il progetto, oppure clonare il repository. I comandi seguenti creano una directory locale chiamata `Linux_CAD_forFree`:

```sh
git clone https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree.git Linux_CAD_forFree
cd Linux_CAD_forFree
```

Se il repository viene rinominato o trasferito, usare l'URL del pulsante **Code** sulla sua pagina GitHub.

## Compilazione su Windows

I comandi seguenti compilano la versione base senza CUDA. Per riprodurre i pacchetti con CUDA e OIDN, usa il [workflow di distribuzione](.github/workflows/packages.yml) e le [versioni degli SDK](.github/package_sdks.py).

Installa Visual Studio 2022 con **Sviluppo di applicazioni desktop con C++**, Windows SDK, strumenti Clang per Windows e supporto MSBuild per LLVM (ClangCL). Servono anche CMake 3.21 o successivo, Qt 6.8.3 **MSVC 2022 x64** e [vcpkg](https://github.com/microsoft/vcpkg). Per inizializzare vcpkg esegui `bootstrap-vcpkg.bat` nella sua cartella.

Apri PowerShell nella radice di ForgeCAD. Adatta i primi due percorsi. I comandi scaricano e verificano l’SDK bgfx e compilano l’applicazione x64 con Direct3D 11 e OpenGL.

```powershell
$qt = 'C:\Qt\6.8.3\msvc2022_64'
$vcpkg = 'C:\src\vcpkg'
$env:Path = "$qt\bin;$vcpkg\installed\x64-windows\bin;$env:Path"
& "$vcpkg\vcpkg.exe" install zlib:x64-windows zstd:x64-windows
$version = 'v1.173.9671-623'
$url = "https://github.com/bkaradzic/bgfx.cmake/releases/download/$version"
New-Item -ItemType Directory -Force build-windows | Out-Null
Invoke-WebRequest "$url/bgfx.cmake.binary.windows.$version.tar.gz" -OutFile build-windows\sdk.tar.gz
if ((Get-FileHash build-windows\sdk.tar.gz).Hash -ne '1ea6fe848be2abb10f67b1010b54e5e05c57d20328902be676233af2acd960a5') {
    throw 'bgfx SHA-256'
}
tar -xzf build-windows\sdk.tar.gz -C build-windows
cmake -S . -B build-windows -G "Visual Studio 17 2022" -A x64 -T ClangCL `
  "-DCMAKE_TOOLCHAIN_FILE=$vcpkg/scripts/buildsystems/vcpkg.cmake" `
  "-DCMAKE_PREFIX_PATH=$qt" "-Dbgfx_DIR=$PWD/build-windows/bgfx.cmake/lib/cmake/bgfx" `
  -DFORGECAD_ENABLE_BGFX=ON -DFORGECAD_ENABLE_CUDA=OFF -DFORGECAD_BUILD_OCCT_TESTS=OFF
cmake --build build-windows --config Release --target forgecad --parallel 3
.\build-windows\Release\forgecad.exe
```

Per usare OpenGL esegui `$env:FORGECAD_RENDERER = 'opengl'` prima di riavviare l’applicazione. Le modifiche a `Path` valgono per la sessione corrente. Per avviare l’eseguibile fuori da PowerShell usa `windeployqt --release build-windows\Release\forgecad.exe` e verifica che le DLL di zlib e zstd siano accanto all’eseguibile.

## Installazione su Linux

### 1. Dipendenze

**Ubuntu / Debian**, con Qt 6 disponibile nei repository:

```sh
sudo apt update
sudo apt install build-essential cmake git qt6-base-dev libqt6opengl6-dev zlib1g-dev libzstd-dev \
  libgl1-mesa-dev libwayland-dev libegl-dev libvulkan-dev
# Facoltativo, solo per i test di confronto con OCCT (forgekernel_tests):
sudo apt install libocct-foundation-dev libocct-modeling-data-dev \
  libocct-modeling-algorithms-dev libocct-data-exchange-dev \
  libocct-visualization-dev
```

Su Ubuntu alcuni pacchetti si trovano nel repository **Universe**. Su Wayland aggiungere `qt6-wayland`, se disponibile per la distribuzione.

**Arch Linux / distribuzioni compatibili con pacman:**

```sh
sudo pacman -S --needed base-devel cmake git qt6-base mesa zlib zstd
# Facoltativo, solo per i test di confronto con OCCT:
sudo pacman -S --needed opencascade
```

Su Wayland aggiungere `qt6-wayland`. Per altre distribuzioni installare gli equivalenti di compilatore C++, CMake, Qt 6, OpenGL, zlib, Zstandard con i file di sviluppo (OCCT solo per i test di confronto). zlib serve alla decompressione incrementale dei documenti con controlli sui limiti di memoria.

Riferimenti: [Qt/OpenGL su Ubuntu](https://packages.ubuntu.com/jammy/libqt6opengl6-dev), [OCCT su Ubuntu](https://packages.ubuntu.com/search?keywords=libocct-data-exchange-dev&suite=noble), [Qt su Arch](https://archlinux.org/packages/extra/x86_64/qt6-base/) e [OCCT su Arch](https://archlinux.org/packages/extra/x86_64/opencascade/).

### 2. Compilazione e avvio

Dalla directory dei sorgenti:

```sh
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --target forgecad --parallel 2
./build-linux/forgecad
```

`--parallel 2` limita il consumo di memoria; aumentare il numero su macchine con risorse sufficienti. Per aprire un documento esistente, sostituire il percorso seguente con quello del proprio file:

```sh
./build-linux/forgecad "/percorso/del/proprio/modello.prt"
```

#### bgfx e Vulkan su Linux

Oltre alle dipendenze di base installa un compilatore C++20, il driver
Vulkan della GPU e i file di sviluppo di Vulkan, EGL e OpenGL. Servono
anche il plugin Qt della sessione grafica e le dipendenze di X11 o Wayland.

Estrai lo SDK Linux di **bgfx.cmake v1.173.9671-623** per la tua
architettura, con Vulkan abilitato e `bin/shaderc`. bgfx gestisce il
dispositivo Vulkan. Qt compone il fotogramma nei widget dopo la lettura
della texture. [Release di bgfx.cmake](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).

Dalla directory dei sorgenti di ForgeCAD, indica i percorsi dello SDK
e di Qt. Puoi omettere il prefisso se CMake trova già Qt.

```sh
BGFX_SDK="/percorso/sdk-bgfx-estratto"
QT_PREFIX="/percorso/di/qt"

cmake -S . -B build-linux-vulkan -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" -DFORGECAD_ENABLE_BGFX=ON \
  -Dbgfx_DIR="$BGFX_SDK/lib/cmake/bgfx"
cmake --build build-linux-vulkan --target forgecad --parallel 2
```

Avvia `./build-linux-vulkan/forgecad` e cerca **bgfx Vulkan** nella barra
di stato. L’avvio automatico richiede un adattatore Vulkan NVIDIA funzionante.
Sui sistemi ibridi, ForgeCAD rispetta la selezione dei driver già impostata
nell’ambiente. L’integrazione desktop può usare `build-linux-vulkan/forgecad`.

Per richiedere Vulkan esplicitamente, usa il comando per la tua sessione.
Su un desktop Wayland, `xcb` passa da XWayland.

```sh
QT_QPA_PLATFORM=wayland FORGECAD_RENDERER=bgfx-vulkan ./build-linux-vulkan/forgecad
QT_QPA_PLATFORM=xcb FORGECAD_RENDERER=bgfx-vulkan ./build-linux-vulkan/forgecad
```

Per verificare il backend, esegui il comando seguente nella sessione grafica.
Se la prova riesce, stampa il backend e la GPU. Puoi usare `QT_QPA_PLATFORM=xcb`
anche per provare X11/XWayland. La sonda usa la selezione dei driver
dell’ambiente corrente. Per avviare l’applicazione con OpenGL usa
`FORGECAD_RENDERER=opengl ./build-linux-vulkan/forgecad`.

```sh
./build-linux-vulkan/forgecad --probe-bgfx-renderer bgfx-vulkan
```

### 3. Integrazione desktop o installazione di sistema

Lo script incluso aggiunge per l'utente corrente la voce del menu, le icone e l'associazione dei documenti ForgeCAD `.prt`, senza root:

```sh
sh packaging/linux/install-desktop-integration.sh "$PWD/build-linux/forgecad"
```

Il collegamento punta al binario compilato: dopo aver spostato la cartella ripetere l'integrazione con il nuovo percorso. Le utility `xdg-mime`, `update-mime-database` e `update-desktop-database` aggiornano le associazioni; installare i pacchetti corrispondenti della distribuzione se necessario.

In alternativa, installare binario e integrazione desktop a livello di sistema:

```sh
sudo cmake --install build-linux --prefix /usr/local
forgecad
```

Disinstallazione dell'integrazione dell'utente:

```sh
sh packaging/linux/uninstall-desktop-integration.sh
```

Disinstallazione dell'installazione di sistema con il prefisso precedente:

```sh
sudo sh packaging/linux/uninstall-desktop-integration.sh --system /usr/local
```

Ulteriori dettagli in [packaging/linux/README.md](packaging/linux/README.md).

## Installazione su macOS

### 1. Strumenti e dipendenze

Installare gli strumenti da riga di comando Apple:

```sh
xcode-select --install
```

Installare [Homebrew](https://brew.sh/) seguendo le istruzioni ufficiali, quindi:

```sh
brew install cmake qt zstd
# Facoltativo, solo per i test di confronto con OCCT:
brew install opencascade
```

Le formule ufficiali sono [Qt](https://formulae.brew.sh/formula/qt) e [OpenCASCADE](https://formulae.brew.sh/formula/opencascade). Usare compilatore e librerie della stessa architettura: arm64 su Apple Silicon oppure x86_64 su Intel.

CMake richiede anche zlib, disponibile nell'SDK installato con i Command Line Tools di Xcode.

### 2. Compilazione e avvio

Dalla directory dei sorgenti:

```sh
cmake -S . -B build-macos \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix zstd)"
cmake --build build-macos --target forgecad --parallel 2
./build-macos/forgecad
```

`brew --prefix` risolve i percorsi delle dipendenze per Homebrew. La build macOS include l'integrazione nativa dei menu tramite AppKit. Metal accelera la valutazione B-spline/NURBS nei lotti di almeno 8.192 punti; rifilatura e triangolazione restano CPU. L’opzione «Tassellazione con Metal» abilita il percorso, con ritorno automatico alla CPU per lotti piccoli, GPU assente o dati mal condizionati.

Se hai installato OpenCASCADE per i test di confronto, puoi aggiungere il
suo prefisso Homebrew a `CMAKE_PREFIX_PATH` oppure impostare `OpenCASCADE_DIR`.

Per aprire un documento esistente, sostituire il percorso seguente con quello del proprio file:

```sh
./build-macos/forgecad "/percorso/del/proprio/modello.prt"
```

La configurazione attuale genera un **eseguibile da avviare dal Terminale**. Non crea un bundle `.app` autonomo né un installer `.dmg`; le librerie Homebrew devono rimanere installate. Gli script di integrazione desktop della sezione Linux sono destinati a Linux.

#### bgfx e Metal su macOS

Usa Apple Clang con supporto C++20 e Qt 6. Estrai l’SDK macOS di
**bgfx.cmake v1.173.9671-623**
con la stessa architettura di Qt, del compilatore e delle librerie Homebrew.
Per Metal usa lo SDK ufficiale. ForgeCAD copia `shaderc` nella directory di
build, rende la copia eseguibile e incorpora gli shader Metal compilati.
[Release di bgfx.cmake](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).

Dalla directory dei sorgenti, imposta `BGFX_SDK` al percorso dello SDK
estratto contenente `lib/cmake/bgfx` e `bin/shaderc`.

```sh
BGFX_SDK="/percorso/sdk-bgfx-estratto"

cmake -S . -B build-macos-metal -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix zstd)" \
  -DFORGECAD_ENABLE_BGFX=ON -Dbgfx_DIR="$BGFX_SDK/lib/cmake/bgfx"
cmake --build build-macos-metal --target forgecad --parallel 2
./build-macos-metal/forgecad
```

Cerca **bgfx Metal** nella barra di stato. Usa la sonda per verificare
che il backend disegni un fotogramma. Imposta `FORGECAD_RENDERER=bgfx-metal`
per richiederlo esplicitamente oppure `FORGECAD_RENDERER=opengl` per usare
OpenGL.

```sh
./build-macos-metal/forgecad --probe-bgfx-renderer bgfx-metal
```

Se il Dock punta a un bundle `MacOsCad.app` esistente, avvia l’eseguibile
contenuto nel bundle. Prova la nuova build dal terminale prima di
aggiornare la copia nel bundle. Su quel Mac devono rimanere disponibili
le librerie Qt e quelle opzionali di OIDN.
[Prove su Apple Silicon e avvio dal Dock](docs/viewport-performance.md#avvio-di-macoscad-dal-dock).

## CUDA facoltativa

Su Linux CMake cerca automaticamente un compilatore CUDA e controlla anche `/opt/cuda/bin/nvcc`. Se lo trova compila il supporto CUDA, altrimenti usa il percorso CPU.

Servono un toolkit compatibile con il compilatore C++, il driver NVIDIA e una GPU supportata. L'opzione è in **Opzioni → Tassellazione con CUDA**. CUDA accelera la valutazione/tassellazione delle superfici, senza sostituire l'intera modellazione geometrica sulla CPU.

Su una macchina senza compilatore CUDA, i normali comandi producono una build CPU. Per escludere esplicitamente CUDA anche quando il toolkit è installato, configurare con `-DFORGECAD_ENABLE_CUDA=OFF`. Il valore predefinito `ON` rileva automaticamente il toolkit; disattivare CUDA nell’interfaccia cambia solo il percorso a runtime. Su macOS il backend Metal rimane disponibile indipendentemente da CUDA.

## Primo modello e comandi

1. Avviare ForgeCAD e scegliere **File → Nuovo**.
2. Impostare le unità da **Opzioni → Unità di misura del documento**.
3. Creare uno schizzo da **Schizzo → Nuovo schizzo**, scegliendo un piano.
4. Disegnare un rettangolo o un altro profilo chiuso, aggiungendo quote e vincoli.
5. Terminare la modalità schizzo e scegliere **Funzioni → Estrusione**.
6. Impostare la lunghezza e confermare: corpo e feature compaiono nello storyboard.
7. Riaprire lo schizzo o i parametri della feature per modificare il modello. Usare **Modifica → Rigenera tutto** quando necessario.
8. Salvare in `.prt` oppure esportare la geometria per altri programmi.

### Interazione e scorciatoie

- Clic per selezionare; `Ctrl` o `Maiusc` per aggiungere/togliere elementi alla selezione.
- Pulsante centrale trascinato, oppure `Spazio` + trascinamento sinistro, per il pan. Il tasto è personalizzabile in **Opzioni → Tasto per il pan**.
- Rotella per lo zoom; `+` e `−` per aumentarlo o ridurlo; `0` per inquadrare la scena.
- Doppio clic sullo schizzo per modificarlo; menu contestuale su feature e corpi per parametri e visibilità.
- `F2` per rinominare nell'albero, `Canc` per eliminare, `Esc` per interrompere lo strumento o chiudere il pannello attivo.

| Azione | Scorciatoia su Linux |
|---|---|
| Nuovo / Apri / Salva | `Ctrl+N` / `Ctrl+O` / `Ctrl+S` |
| Annulla / Ripeti | `Ctrl+Z` / `Ctrl+Shift+Z` oppure `Ctrl+Y` |
| Importa STEP/IGES | `Ctrl+I` |
| Rigenera tutto | `Ctrl+B` |
| Estrusione / Rivoluzione | `Ctrl+E` / `Ctrl+R` |
| Piano di costruzione | `Ctrl+Shift+P` |
| Proprietà di massa / Misura | `Ctrl+M` / `Ctrl+Shift+M` |
| Mostra tutti gli oggetti | `Ctrl+Shift+H` |
| Vista in sezione | `Ctrl+Shift+X` |
| Quota nello schizzo | `D` |
| Taglia / Estendi / Spezza nello schizzo | `T` / `E` / `S` |
| Raccordo / Smusso nello schizzo | `R` / `M` |

Su macOS le scorciatoie standard seguono le convenzioni di Qt e del sistema. Consultare le combinazioni mostrate nei menu per ciascun comando.

## Esempi

Le schermate sopra mostrano modelli creati in ForgeCAD. I documenti CAD di esempio non sono inclusi nei sorgenti. Per provare l’applicazione senza file esterni, seguire [Primo modello e comandi](#primo-modello-e-comandi).

Se si dispone di una raccolta locale di modelli, aprire un documento con **File → Apri** e usare **Salva con nome** per sperimentare su una copia. I test che richiedono documenti reali possono usare una directory di esempi esterna; vedi [Test e sviluppo](#test-e-sviluppo).

## Test e sviluppo

La [CI GitHub Actions](docs/ci.md) compila l'applicazione completa ed esegue le
suite CTest autosufficienti su Ubuntu 26.04 e macOS 15 sulle pull request e sui push a `main`.
I test viewport con documenti esterni e le prove GPU/rendering nativo restano
separati; il badge mostra il risultato complessivo del workflow.

Il target `forgecad` produce l'applicazione. Per compilare anche i test configurati ed eseguirli:

```sh
cmake --build build-linux --parallel 2
ctest --test-dir build-linux --output-on-failure
```

Su macOS sostituire `build-linux` con `build-macos`. Per aggiungere le prove delle interazioni del viewport:

```sh
cmake -S . -B build-linux -DFORGECAD_BUILD_VIEW_TESTS=ON
cmake --build build-linux --parallel 2
ctest --test-dir build-linux --output-on-failure
```

La stessa opzione può essere aggiunta alla configurazione macOS mantenendo i parametri Homebrew. I test del viewport registrati in CTest usano Qt offscreen; le verifiche OpenGL richiedono un ambiente grafico adatto. I test CUDA sono configurati solo quando è disponibile il compilatore CUDA.

Le prove su documenti reali richiedono i file di esempio. Se sono conservati fuori dal checkout, configurare `-DFORGECAD_EXAMPLE_DIR=/percorso/degli/esempi`: CTest usa questo percorso anche se la variabile d'ambiente omonima è diversa. Nei lanci diretti del runner si può invece impostare la variabile d'ambiente `FORGECAD_EXAMPLE_DIR`. I test salvano le copie nelle cartelle temporanee e conservano gli originali.

La mappa architetturale interattiva (`docs/architecture/index.html`, generata localmente), consultabile offline, raggruppa i file per responsabilità e mostra chiamate C++, include e riferimenti a funzione in entrambi i versi. [Guida a generazione e copertura](docs/architecture/README.md). Avviare `python3 tools/open_architecture.py` per **aggiornare la mappa a ogni apertura o ricaricamento** e consultarla nel browser. La build CMake esporta `compile_commands.json`, ma non avvia l’analisi della mappa; Python 3 e i binding libclang servono soltanto per aggiornarla. Rivedere le descrizioni curate dopo modifiche strutturali e verificare con `python3 tools/generate_architecture.py --check`, come richiesto in `AGENTS.md`.

| Percorso | Contenuto |
|---|---|
| `forgeCad2026.cpp` | Avvio e configurazione OpenGL |
| `forgeCad2026_gui.h/.cpp` | Finestra principale; sette fasi di inizializzazione per scena, menu, comandi, opzioni e toolbar |
| `forgeCad2026_viewport.h/.cpp`, `forgeCad2026_viewport_*.cpp` | Coordinatore GUI privato, con implementazioni per documento, interazione, selezione, sketch, anteprime, rendering e scena |
| `forgeCad2026_feature_preview.h/.cpp` | Chiave e calcolo anteprime su snapshot; ciclo asincrono GUI nel viewport |
| `forgeCad2026_sketch_curvature.h/.cpp` | Cache dei pettini di curvatura con stato e invalidazione propri |
| `forgeCad2026_camera.h/.cpp` | Stato camera e calcoli di vista, proiezione, raggi e orbita senza dipendenze dal widget |
| `forgeCad2026_glass_compositor.h/.cpp` | Compositore OpenGL dei fondali sfocati dei pannelli, con shader e framebuffer propri |
| `forgeCad2026_gpu_picker.h/.cpp` | Buffer del picking GPU: cache per frame, lettura degli identificativi e risorse proprie |
| `forgeCad2026_scene_renderer.h/.cpp` | Passata della scena OpenGL: fondale, framebuffer MSAA, risoluzione, opacita', linee di analisi, assi/griglia/piani di riferimento e passata datum, sezioni 3D, anteprime, corpi ed evidenziazioni di selezione/topologia |
| `cad_display_cache.h/.cpp` | Cache GPU e disegno di facce, spigoli e contorni dei display, comprese le istanze |
| `forgeCad2026_gui_common.h/.cpp` | Helper grafici condivisi da finestra e viewport |
| `forgeCad2026_storyboard.h/.cpp` | Albero storyboard, badge e cursore della storia |
| `forgeCad2026_dialogs.h`, `forgeCad2026_dialogs_*.cpp` | Dialoghi raggruppati per solidi, superfici, schizzi/curve e analisi |
| `forgeCad2026_dialogs_common.h/.cpp` | Pannelli, anteprime e selettori di riferimenti condivisi |
| `cad_*.cpp`, `cad_*.h` | Schizzi, vincoli, feature, storia, documenti, analisi e scambio file |
| `cad_fill_pattern.*`, `cad_surface_mapping.*`, `forgeCad2026_dialogs_mapping.cpp` | Riempimento, sviluppo esatto e deformazione associativa, con i relativi pannelli |
| `kernel/fk_surface_mapping.*`, `kernel/fk_body_collection.cpp` | Mappe B-rep e collezioni di solidi/lamine con genealogia esplicita |
| `kernel/` | Kernel geometrico, B-rep, curve/superfici e test numerici |
| `tests/` | Test dell'applicazione e delle interazioni |
| `packaging/` | Integrazione Linux e metadati macOS |
| `icons/` | Icone e risorse |
| `docs/` | Note tecniche e documentazione delle prestazioni |
| Directory di esempi esterna | Modelli CAD locali, non inclusi nel repository |

Le regressioni di riempimento e mappatura si eseguono con `ctest --test-dir build-linux --output-on-failure -R surface_mapping` (su macOS usare `build-macos`); il test applicativo richiede `FORGECAD_BUILD_VIEW_TESTS=ON`. Il [rapporto delle funzionalità](docs/riempimento-sviluppo-adattamento-2026-11-05.md) distingue le prove automatiche da quelle native Wayland sui documenti reali.

La [politica delle tolleranze](docs/tolerance-policy.md) definisce risoluzione, budget di connessione e approssimazione, tolleranze locali e controlli di validita'.

## Risoluzione dei problemi

**CMake non trova Qt 6 o OpenCASCADE.** Installare i pacchetti di sviluppo. Per percorsi personalizzati passare `-DCMAKE_PREFIX_PATH="/prefisso/qt;/prefisso/occt"`, oppure `Qt6_DIR` e `OpenCASCADE_DIR` con le directory contenenti i rispettivi `*Config.cmake`. Su macOS usare la configurazione Homebrew sopra.

**Cache CMake di un'altra macchina o compilatore.** Configurare una nuova cartella di build.

**Memoria insufficiente durante la compilazione.** Ridurre il parallelismo a `--parallel 1`.

**CUDA rilevata, ma configurazione o compilazione falliscono.** Verificare la compatibilità tra toolkit, compilatore e GPU; se necessario specificare un'architettura supportata con `-DCMAKE_CUDA_ARCHITECTURES=...`. Il percorso CPU viene selezionato automaticamente su una macchina senza compilatore CUDA; leggere la sezione CUDA per il comportamento del rilevamento attuale.

**Problemi grafici su Wayland.** Verificare il plugin Qt Wayland e i driver. Con XWayland disponibile, provare come diagnostica:

```sh
QT_QPA_PLATFORM=xcb ./build-linux/forgecad
```

**Grafica ibrida su Linux.** L’avvio automatico bgfx/Vulkan verifica che l’adattatore Vulkan di Qt sia NVIDIA. La sessione grafica seleziona il driver OpenGL indipendentemente da CUDA. Per la diagnostica controlla il backend e la GPU nella barra di stato. [Verifica di Vulkan su Linux](#bgfx-e-vulkan-su-linux).

**Nuovi comandi assenti dal ribbon personalizzato.** Aprirli dal menu **Funzioni → Ripetizione** o **Funzioni → Superfici**, oppure aggiungerli al proprio layout. Riaprire l'app dopo aver aggiornato l'eseguibile.

**Modello diverso dopo un aggiornamento.** Usare **Modifica → Rigenera tutto**. I documenti possono contenere corpi e mesh già calcolati; la rigenerazione aiuta a diagnosticare riferimenti mancanti e feature non valide.

**Documento già aperto.** ForgeCAD usa un file `.lock` per evitare scritture concorrenti. Chiudere l'altra istanza che lo sta usando prima di modificarlo.

Per segnalare un problema su GitHub indicare sistema operativo, architettura, versioni di Qt/CMake/OCCT, GPU, errore e passaggi per riprodurlo. Allegare un modello minimo condivisibile quando possibile.

## Limiti e licenza

Le operazioni geometriche e lo scambio STEP/IGES dipendono dalle entità supportate dal kernel proprio; non è garantita la compatibilità con ogni file o configurazione geometrica. Le istruzioni di installazione sono ricavate dalla configurazione del progetto e non certificano il funzionamento su tutte le versioni di Linux e macOS.

Il progetto è distribuito con licenza **GNU General Public License v3 (GPLv3)**. Il testo completo è nel file [LICENSE](LICENSE), identico a quello del branch `main`. Le dipendenze mantengono le rispettive licenze. OpenCASCADE Technology (OCCT), usato solo dai test di confronto del kernel e non collegato né distribuito con l'applicazione, è rilasciato con licenza GNU LGPL 2.1 con la Open CASCADE Exception.

Il viewport e il path tracing usano **bgfx (BSD-2-Clause)**. Il filtro opzionale
del render finale usa **Intel Open Image Denoise (Apache-2.0)**. L’indice raccoglie
i testi delle licenze e gli avvisi da includere nella distribuzione dei binari.
[Licenza bgfx](LICENSES/README.md#bgfx) · [Licenza OIDN](LICENSES/README.md#open-image-denoise).

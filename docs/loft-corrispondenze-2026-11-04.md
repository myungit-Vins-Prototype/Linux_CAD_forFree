# Loft: punti di corrispondenza fra sezioni — 4 novembre 2026

L’utente ha precisato che i controlli richiesti sono i punti di corrispondenza dei profili per correggere le torsioni, non i poli NURBS della superficie.

## Uso e comportamento

Nel pannello Loft, sotto le sezioni, attivare **Modifica corrispondenze fra sezioni**. I punti `S · C` e le linee colorate rappresentano sezioni e collegamenti. Trascinare un punto sul proprio profilo oppure selezionare sezione e collegamento nei due elenchi e modificare la posizione percentuale. La percentuale si riferisce alla lunghezza della sezione originale, prima dell’orientamento automatico.

- I contorni chiusi iniziano con un collegamento di cucitura. Sulle sezioni aperte puoi trascinare anche il primo e l’ultimo punto. Delimitano il tratto usato dalla Loft e non si possono eliminare. I collegamenti mantengono il proprio ordine. La curva sorgente rimane intera.
- **Aggiungi collegamento** aggiunge un punto su ogni sezione, tra il collegamento selezionato e il successivo. **Rimuovi collegamento** rimuove l’intera colonna, conservando almeno una cucitura o i due estremi.
- **Inverti verso sezione** cambia il verso rispetto all’orientamento automatico. Conserva la cucitura chiusa e inverte l’ordine degli altri collegamenti; sui profili aperti scambia anche gli estremi.
- Durante il trascinamento si aggiornano i punti; al rilascio si ricalcola l’anteprima. **Esc** ripristina la posizione precedente al trascinamento. **Automatico** elimina i controlli manuali; **Annulla** non modifica il documento.
- Il riordino della lista conserva i dati associati a ciascuna sezione. Aggiungere una sezione priva di controlli reinizializza la tabella in modo coerente. Un clic su un punto mobile ha precedenza anche durante la scelta delle sezioni e delle guide. Fuori dai punti il comando di selezione continua a funzionare.
- Il punto scorre sul suo profilo. Un quadrato indica lo snap ai vertici o ai contatti con bordi dei corpi e segmenti di schizzo visibili. Il contatto deve esistere in 3D. Una sovrapposizione apparente sullo schermo non basta.
- Tieni premuto **Alt** alla presa per trascinare senza agganci per tutto il gesto. Durante un trascinamento normale puoi sospendere gli agganci tenendo premuto **Alt**. Il collegamento salva la posizione lungo il profilo senza creare un vincolo con il corpo o lo schizzo usato per lo snap.

## Spostare S1 · C1 su una sezione aperta

In **Modifica loft** attiva **Modifica corrispondenze fra sezioni**. Su una
sezione invertita come **Curva estratta 3D 1**, **S1 · C1** parte dal 100%.
Trascina il pallino lungo la curva verso l’interno, oltre il raggio di
aggancio, oppure scegli **S1** e **Collegamento 1** e inserisci ad esempio
**90%**. Questa percentuale indica la posizione lungo il profilo e resta
indipendente dalle influenze di tangenza. Premi **Conferma**.

Il vecchio controllo disattivava sia la rimozione sia lo spostamento dei
due estremi. Ora solo le sezioni puntiformi restano fisse. Il kernel limita
gli intervalli della catena orientata ai due estremi scelti. Le colonne
interne devono restare fra quei limiti. I dati della corrispondenza sono
già presenti nel formato del documento.

### Prova sul modello con sette operazioni

In Qt fuori schermo il trascinamento dal 100% al 90% con gli snap attivi,
la conferma e la riapertura in memoria hanno conservato il 90%. Lo scarto
fra il vertice B-rep e la posizione richiesta era di 7,1 × 10⁻¹⁵ mm.
La sequenza 100 → 90 → 100 → 95 → 100% ha superato conferma, riapertura
e rigenerazione a ogni passaggio. I 59 CTest selezionati su Linux Release
sono passati (45 app e 14 kernel). Il file originale è rimasto invariato.
La rigenerazione completa è riuscita al 100, 99, 98, 95, 90, 80, 75 e 60%.
Al 100 e al 90% il controllo B-rep delle due lamine è passato. Su griglie
321 × 321 per ciascuna delle tre facce non sono emersi incroci tra celle
non adiacenti della stessa faccia. Questa prova discreta non certifica
l’assenza di tutte le intersezioni.

Al 50, 45 e 25% il tratto conservato escludeva il punto usato per
riconoscere il bordo iniziale del ponte. Il 26 dicembre è stato risolto
anche questo caso, descritto nella sezione seguente.

In **Superficie tra curve 1** il vecchio fit cubico dei lati richiedeva
1048 × 868 poli al 100% e superava il milione già al 99%. Se ogni lato è
un solo tratto Bézier polinomiale e tutti hanno lo stesso grado 4 o 5,
`fk_boundary.cpp` usa i poli dei tratti orientati nel calcolo di Coons.
La superficie qui richiede 6 × 6 poli. `fk_curve_fit_bounds.cpp` verifica
il residuo continuo dei bordi assemblati contro le sorgenti originali.
Tolleranza e limite dei poli rimangono invariati. Gli altri casi conservano
il percorso precedente.

## Ponte associativo e tangenza della chiusura · 26 dicembre 2026

Il ponte di **Schizzo 3D 1** segue l’estremo mobile della Loft. Per muoverlo
modifica **S1 · C1** in **Loft 1**. Per regolare la chiusura usa **Modifica**
su **Superficie tra curve 1**. È il passaggio che chiude il contorno fra il
bordo della Loft e il ponte. La superficie a nervature rimane la Loft.

1. Scegli **Contatto (G0)** per mantenere la costruzione di Coons del file
   esistente. **Tangenza (G1)** prosegue il piano tangente del supporto.
   **Curvatura (G2)** richiede anche la continuità della curvatura.
2. Scegliendo G1 o G2 su un contorno esistente senza supporti il pannello
   cerca le facce adiacenti. Puoi usare **Rileva** o **Scegli le facce**.
   La condizione comune vale sui bordi delle facce adiacenti.
3. Per variare il valore comune, seleziona una faccia nell’elenco e imposta
   la sua continuità e la sua influenza. Il valore naturale è **1**.
   Per tornare al valore comune seleziona **Eredita continuità comune**.
4. Per il ponte seleziona **Schizzo 3D 1** nell’elenco **Contorno**.
   Imposta **Curva selezionata** su **Tangenza G1** e regola
   **Influenza curva**. Il valore **1** equivale al 100%. Ogni riga ha
   impostazioni proprie, modificabili riaprendo la funzione. **Contatto G0**
   disattiva la tangenza su quella curva. **Eredita dalla faccia**
   ripristina la condizione del supporto, oppure G0 in assenza di supporto.
5. Con **Direzione G1** automatica il bordo segue la faccia associata.
   Per una curva libera piana la tangente alla curva e la normale al suo
   piano definiscono il piano tangente della superficie. Sul ponte di
   conchiglia la direzione è Z. Per una retta o una curva sghemba viene
   usata la direzione verso l’interno al punto medio. Si può scegliere
   esplicitamente X, Y o Z come direzione trasversale. Un asse parallelo
   alla tangente non determina un piano valido.
   Verifica l’esito dell’anteprima e conferma.

### Riconoscimento e costruzione

Il punto salvato per riconoscere lo spigolo poteva cadere fuori dal tratto
rimasto dopo il taglio. In `cad_spatial_sketch`, `cad_datum` e
`cad_topology_ref` solo i ponti alle posizioni 0 o 1 possono recuperare
l’estremo tramite l’unica curva di supporto omonima e compatibile contenente
quel punto. L’attacco e le derivate sono ricalcolati sul tratto attuale.
Una posizione interna ambigua resta irrisolta. Nel contorno a due curve
`cad_feature_build` riconosce l’unico bordo omonimo con entrambi i vertici
del ponte e la relativa faccia libera. I riferimenti originali restano salvati.

Il pannello di `forgeCad2026_dialogs_surfaces` condivide con Riempimento i
controlli delle facce. `cad_history_graph` conserva la dipendenza,
`cad_loft_diagnostics` costruisce le frecce e `cad_surface_tools` rilegge le
continuità individuali. L’estensione superfici usa lo schema 17 solo in
presenza di parametri per curva. Ogni riferimento trasmette i valori ai
suoi tratti, mantenendo l’associazione anche durante la concatenazione
in ordine diverso. Il pannello conserva le impostazioni delle righe
rimaste dopo la rimozione di un’altra curva. In assenza di modifiche
locali il formato e le condizioni precedenti restano invariati.

Per due curve Bézier con estremi comuni e un unico bordo isoparametrico
B-spline completo, `cad_forge` prova la continuazione di `fk_boundary`.
Il bordo e il ponte devono essere polinomiali di grado al massimo 5. I pesi
del supporto devono essere costanti lungo ciascuna riga impiegata. Il
fattore 4t(1−t) porta a zero la larghezza ai vertici. G1 prolunga la
derivata trasversale, G2 conserva anche la componente normale della seconda
derivata tenendo conto dei pesi e delle distanze fra i nodi.
La G1 sul ponte imposta anche la penultima riga di poli lungo la direzione
trasversale, con influenza indipendente e lo stesso fattore di chiusura.
Il piano automatico è ricavato dai poli delle campate NURBS. È possibile
vincolare anche due curve libere senza costruire facce di appoggio.
`fk_curve_fit_bounds` verifica il residuo continuo dei bordi fino al grado 9.
Il controllo dell’orientamento interno è discreto. Ai due vertici la
parametrizzazione collassa. Le verifiche differenziali riguardano il bordo
aperto. Nei casi esclusi interviene il calcolo di Riempimento con gli
scarti nell’esito. Può essere approssimato. Un supporto senza contatto
non soddisfa la richiesta di raccordo.

### Prove

Qt fuori schermo, file letto senza scritture. Sulla revisione a nove
operazioni ho confermato nel pannello G1 sull’arco di Cucitura 4 con
influenza 1 e sul ponte con influenza 0,8. La modifica di S1 C1 al 50%,
25% e 100% ha rigenerato le operazioni successive senza errori.
Altre 15 riaperture in memoria combinano S1 C1 al 100%, 90%, 50%, 45%
e 25% con G1 sul ponte e G0, G1 o G2 sull’altro lato. Per ogni prova
sono stati controllati i tre B-rep e la tessellazione della chiusura,
di Cucitura 8 e di Cucitura 9. Su 199 parametri interni per prova
lo scarto dal ponte è inferiore a 3,2 × 10⁻¹⁴ mm e il seno dell’angolo
fra la trasversale e Z è inferiore a 1,2 × 10⁻¹⁵.

Nella revisione a otto
operazioni il pannello ha rilevato una faccia sulla cucitura. Con G1
confermato, S1 · C1 è stato trascinato dal 100 al 50, al 25 e di nuovo al 100%.
A ogni conferma lo scarto fra l’estremo e il ponte è rimasto sotto 2 × 10⁻¹⁴ mm.
Prove di rigenerazione a 100, 90, 50, 45 e 25% per G0, G1 e G2, con
riapertura in memoria delle condizioni locali. Quindici combinazioni senza
errori né ambiguità. Scarto ponte-estremo entro 8 × 10⁻¹⁵ mm. Verifiche B-rep
della chiusura e di Cucitura 8 superate, tre facce cucite e nessuna faccia
mancante in visualizzazione. A 199 parametri interni per raccordo, scarto
di posizione sotto 4 × 10⁻¹⁴ mm, norma del prodotto vettoriale delle normali
unitarie sotto 3 × 10⁻¹³ e differenza di curvatura normale trasversale
in G2 sotto 9 × 10⁻¹² mm⁻¹.

Linux Release, app e runner ricompilati. Superati 48 CTest applicativi
e 10 del kernel, inclusi il riconoscimento del supporto, il pannello a
quattro facce, il codec e le derivate su un supporto razionale con ponte
invertito. Le prove non includono il desktop fisico, Windows o macOS.

## Riflessi a triangoli sulla Loft · 26 dicembre 2026

Nella revisione a nove operazioni di `conchiglia.prt` gli artefatti sono
misurabili già sulla Loft. Le normali dei vertici seguono il verso della
superficie. Fra vertici anche vicini, la normale della NURBS può variare
più rapidamente della sua interpolazione lineare. Il riflesso speculare
amplifica lo scarto. In Media si osservavano anche triangoli con orientamento
opposto alla somma delle normali dei vertici. In Alta l’effetto persisteva
anche senza queste inversioni.

In Media e Alta `cad_forge.cpp` attiva `normalInterpolationAngle` in
`fk_tessellate`. Il controllo al punto medio nel parametro usa la frazione
proiettata sulla corda fisica per interpolare le normali. L’obiettivo locale
è il 5% dell’angolo della qualità. I bordi topologici ricevono i punti
aggiuntivi richiesti da entrambe le facce. L’interno e i bordi delle celle
parametriche vengono raffinati localmente. La CPU usa le stesse derivate per
punto e normale. Restano attive le verifiche di freccia e angolo. Il controllo
aggiuntivo ha limiti di lunghezza, profondità e campioni. Non è una garanzia
sull’intero triangolo. Nessun cambiamento a B-rep, esportazione o Bassa.

### Confronto sulla faccia principale di Cucitura 9

Calcolo CPU in double. Per ogni triangolo non degenere ho confrontato la
normale interpolata nel baricentro con la normale analitica presso il punto
proiettato sulla superficie, partendo dal baricentro UV e facendo fino a
tre passi locali. La quota di area è stimata pesando l’errore al baricentro
con l’area del triangolo. Le inversioni sono misurate separatamente.

| Qualità | Triangoli prima → dopo | Inversioni | 99° percentile angolare | Area stimata oltre 1° |
| --- | ---: | ---: | ---: | ---: |
| Media | 30 112 → 61 131 | 11 → 0 | 6,38° → 0,81° | 57,29% → 0,17% |
| Alta | 215 136 → 262 900 | 0 → 0 | 1,03° → 0,22° | 16,07% → 0,0041% |

Le punte residue nella misura al baricentro raggiungono 7,46° in Media e
2,46° in Alta. Il costo cresce con il numero di triangoli. In Qt fuori
schermo, `tessellateGeometry` ha prodotto 123 134 triangoli in Media e
529 050 in Alta per l’intera Cucitura 9, senza facce mancanti né inversioni
significative. Le verifiche numeriche non misurano il risultato sul monitor
o su tutte le GPU. Il test `TessellateInterpolatedNormalsOnSpline` verifica
il caso di un bordo rettilineo con normale variabile e il miglioramento
all’interno dei triangoli.

## Verifica su conchiglia.prt del 25 dicembre 2026

Il ripiegamento nasceva già in **Loft 1**. Sulla NURBS originaria al 65% e 100%,
quattro coppie di parametri distinti a v = 0,775 davano lo stesso punto a
meno di 4 × 10⁻¹⁴ mm. La prima coppia era vicino a u = 0,0855 e u = 0,4013.
Anche al 100% su entrambi i lati comparivano incroci. Specchio e Cucitura li
riportavano sulla seconda metà. Il solo controllo topologico passava già
prima della correzione.

In questa Loft la distanza tra le due estremità corrispondenti varia da circa
26 a 105 mm. Il vecchio modulo delle tangenti, ricavato dai baricentri, imponeva
lo stesso sollevamento longitudinale a tutte le nervature. La superficie
si avvolgeva su se stessa vicino all’arco piccolo.

In `kernel/fk_loft.cpp` la correzione riguarda due profili aperti complanari con
uscite normali G1 opposte, influenze positive, senza guide o facce di appoggio.
La proiezione della corda locale sulla direzione della corda terminale più lunga
interpola i due moduli estremi con una legge affine. Il denominatore razionale
comune conserva questa legge durante l’inserimento di nodi. Se le corde
terminali hanno uguale lunghezza o la positività del modulo non è garantita
sui poli, resta il criterio precedente.

Per ricalcolare un modello esistente, aprilo con la versione aggiornata
e premi **Ctrl+B**. Nelle prove Linux Qt fuori schermo le cinque operazioni
si sono rigenerate senza errori al 65% e 100% e al 100% su entrambi i lati.
Sulle due facce della cucitura la verifica su griglie 321 × 321 ha trovato
zero intersezioni fra celle non adiacenti. Le coordinate dei profili campionate
prima e dopo coincidono. Le altezze massime campionate sono rispettivamente
27,55 e 32,81 mm. Il controllo discreto riguarda questo modello e non certifica
l’assenza di autointersezioni per qualunque Loft.

`kernel/tests/test_loft_shape.cpp` copre le due influenze, il modulo alle due
estremità, la regolarità interna, la tangente sulla mezzeria e l’invarianza
all’inserimento di un nodo. I test delle corrispondenze verificano inoltre
il trascinamento con scelta delle sezioni attiva, gli agganci 3D e l’esclusione
di bersagli nascosti e incroci apparenti.

## Implementazione

`cad_loft_correspondence.*` risolve i profili con la stessa geometria esatta impiegata dalla costruzione: schizzi interi senza costruzione, catene, bordi e curve 3D. `cad_loft_correspondence_editor.*` gestisce stato temporaneo, campi, overlay e trascinamento. Il kernel fornisce la preparazione automatica condivisa e le conversioni fra ascissa curvilinea e punto esatto.

Il picking usa campioni solo per trovare un intervallo sullo schermo, poi minimizza sulla curva esatta. Le coordinate float del viewport non diventano geometria: il dato persistito è un’ascissa double sul profilo. Non vengono creati riferimenti associativi nascosti né curve guida fittizie.

Il kernel combina gli ancoraggi manuali e le intersezioni delle guide in una mappa comune delle sezioni. Le guide reali continuano a governare traiettoria, G1/G2 e condizioni trasversali. Corrispondenze incrociate o contraddittorie vengono rifiutate con indice della sezione. Una cucitura manuale su una curva periodica completa trasla il dominio di un periodo, senza lasciare un piccolo segmento alla vecchia cucitura. Questo corregge il fallimento riprodotto con tre cerchi e una cucitura a circa `4,88623e-9` della lunghezza del terzo profilo. Anche una NURBS chiusa non periodica cambia cucitura tramite concatenazione algebrica dei tratti; i pesi sono scalati uniformemente per preservare la curva razionale. Il profilo risultante è verificato entro `1e-9 mm`. Questa gestione è limitata alle corrispondenze manuali, senza cambiare l’allineamento dei documenti precedenti.

I controlli appartengono alla feature e seguono le sue sezioni. Non aggiungono nuovi oggetti al grafo delle dipendenze. Le corrispondenze sono state introdotte nel formato `.prt` **64**; i file precedenti conservano l’allineamento automatico. Le impronte delle tavole possono riprodurre anche il formato63, ma rifiutano quel formato se ci sono corrispondenze manuali, senza perderle silenziosamente. Chiave dell’anteprima, salvataggio e Undo comprendono verso e posizioni.

## Verifiche e limiti

- **Build Release completa dell’app e del runner ufficiale: PASS**, Linux/Qt6. L’eseguibile aggiornato è `forgecad-release/forgecad`; un’app già aperta deve essere riavviata.
- **CTest finale: 26/26 PASS**, nessuno skip, circa 11 secondi: corrispondenze, loft da bordi, tangenza aperta, forma, guide/sezioni proiettate, complessità, condizioni trasversali, lettura documenti, revisioni native, tavole collegate, ripetizioni variabili e regressioni degli schizzi/snap Intersezione.
- Il nuovo test kernel comprende **7 casi PASS**: punti interni su sezioni curve, cucitura con guida reale, verso e ascisse spaziali, cucitura periodica vicina all’originale, guide duplicate, NURBS chiuse e direzione degli estremi. Controlli B-rep e profili entro `1e-9 mm`; corrispondenze incoerenti rifiutate.
- Test app: tabella, riordino, verso, invalidazione anteprima, codec64/lettura63, dati non finiti, Undo/Redo, trascinamento esatto, Esc, riapertura e Annulla PASS.
- **Wayland/OpenGL: PASS** sullo stesso flusso, con immagine del viewport e del pannello reale ispezionate. I controlli sono sotto le sezioni nella zona scorrevole. Il test usa fixture sintetiche, senza documenti originali. Nessuna verifica macOS o CI effettuata in questo intervento.
- **Mappa: 592 file / 8218 relazioni / 284 unità AST / zero diagnostiche**; freschezza PASS, 7 confini verificati e collegamenti entranti/uscenti distinti per call/include/reference. Rendering dell’overview e di 5 dettagli HTML PASS; dettaglio dell’editor ispezionato.
- `git diff --check`: PASS. Log, immagini e controlli della mappa in `forgecad-release/loft-correspondence-2026-11-04-qa/` (ignorati da Git).

I collegamenti permettono di correggere la corrispondenza; non garantiscono l’assenza globale di auto-intersezioni per qualsiasi insieme di profili. Non impongono continuità aggiuntiva fra le facce della loft. Nessuna tolleranza globale aumentata, nessun CAD originale modificato, nessun push effettuato per questo intervento. La correzione della divisione delle facce con tratti coincidenti resta separata e rinviata.

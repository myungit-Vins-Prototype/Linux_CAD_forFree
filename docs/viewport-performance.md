# Viewport: assi, piani, selezione e GPU

## Uso

- Gli assi XYZ mantengono una lunghezza proporzionale all'altezza della finestra quando cambia lo zoom. **Visualizza → Assi → Dimensione degli assi** ne regola la scala (2 = standard). Le lettere, la selezione e l'evidenziazione usano la stessa lunghezza.
- I tre piani standard sono quadrati e hanno sempre la stessa dimensione. La coordinata della geometria più lontana dall'origine determina la misura comune, con un margine del 20% e arrotondamento a un valore leggibile.
- Selezionare un piano standard o un datum, nella scena o nell'albero, e trascinare una delle quattro maniglie quadrate agli angoli. **Esc** annulla il trascinamento. Cambia soltanto la dimensione rappresentata, non il piano geometrico. Ridimensionare un piano standard aggiorna insieme tutti e tre e salva il fattore relativo condiviso in `view/planeScale`; i datum restano indipendenti, sono annullabili e vengono salvati nel `.prt`.
- Durante uno schizzo, selezionare un piano nell'albero o cliccarne il bordo nella scena. Cliccare un asse nella scena oppure usare **Schizzo → Riferimenti esterni → Assi del modello**. Viene selezionata una linea di costruzione fissa, utilizzabile insieme alle entità dello schizzo per quote e vincoli (parallelismo, perpendicolarità, coincidenza, simmetria...). Il riferimento viene aggiunto alla selezione esistente. Un riferimento già presente sulla stessa retta viene riutilizzato.
- I piani danno la loro **intersezione** con il piano dello schizzo; gli assi la loro **proiezione ortogonale**. Un piano parallelo/coincidente non determina una retta unica; un asse normale allo schizzo si proietta in un punto. Questi casi mostrano un messaggio senza creare una linea arbitraria.
- Questi riferimenti sono copie fisse, come gli altri riferimenti esterni già presenti: **non seguono successive modifiche del datum**. Sono salvati come normali segmenti di costruzione con vincolo Fisso, senza cambiare il formato del documento.

## Origine dei ritardi e modifiche

La selezione richiamava `firstRayHit` a ogni movimento e ricostruiva i box esatti di tutte le facce, inclusi quelli delle superfici B-spline. La ricerca dei bordi di una faccia confrontava i suoi punti con tutte le polilinee. Inoltre, per ogni punto proiettato venivano ricostruite le matrici della vista; selezione ed evidenziazione ridisegnavano ripetutamente vertici e normali con `glBegin/glEnd`.

Questi percorsi occupano il thread dell'interfaccia. Un singolo thread occupato per decine di millisecondi può interrompere la risposta al mouse senza portare in alto l'utilizzo complessivo di una CPU multicore; la GPU può intanto restare in attesa.

Ora:

- `RayFaceIndex` prepara una volta i box esatti durante la tassellazione del corpo. La selezione scarta i box non colpiti e visita le facce candidate per distanza. Intersezione e classificazione restano sulla B-rep esatta.
- Il risultato dell'ultimo raggio per corpo viene riusato tra selezione dell'oggetto e della faccia.
- La tassellazione mantiene gli identificatori degli edge, così i bordi della faccia si ricavano direttamente dalla topologia.
- Matrice di proiezione e polilinee degli spigoli proiettate vengono riusate; i box a schermo scartano gli spigoli lontani dal cursore. Camera e geometria invalidano le cache.
- `cad_display_cache` carica vertici, normali e polilinee in **VBO OpenGL**. Disegno normale, contorni di selezione e facce delle anteprime riusano i buffer. I dati sono condivisi finché immutati; quelli non usati vengono rilasciati con il contesto GL corrente.

Misura locale su `APP_errore.stp`, corpo `D241121_REV0`, 4.089 facce: **25 raggi, 545,458 ms senza cache dei box contro 19,0872 ms con cache**, 7 raggi colpiti in entrambi i casi (circa 28,6× sul solo percorso misurato). Preparazione dell'indice e importazione escluse dal tempo: avvengono prima della selezione. Non è una misura del framerate né dell'intera anteprima.

## Calcoli CPU e GPU

La GPU esegue trasformazioni, illuminazione, rasterizzazione, profondità, stencil e antialiasing OpenGL. I corpi usano shader GLSL 3.30, VAO e VBO persistenti; le polilinee degli spigoli sono riunite in un buffer indicizzato con primitive restart e inviate con una sola draw call per corpo. Un secondo renderer GLSL 3.30 con VBO dinamico disegna sfondo, griglia, assi, piani, datum, punti di snap, sketch, anteprime, contorni e sezione. Anche sfocatura e compositing dei pannelli usano attributi espliciti e buffer, senza immediate mode nel viewport. Il contesto Core richiede questo percorso e non mantiene un fallback fixed-function.

L'hover dei corpi usa un framebuffer GPU di identificatori RGB con profondità: viene rigenerato una volta per fotogramma della scena e il movimento del mouse legge un solo pixel. Il clic continua a interrogare la B-rep esatta. Se è attiva una sezione o un'anteprima, il picking torna automaticamente al ray test CPU. Le ripetizioni di corpi con bounding box sicuramente disgiunte condividono inoltre la mesh della base e sono disegnate con draw call instanziate anche nel pass di picking; copie che si toccano o si sovrappongono conservano la tassellazione del risultato booleano. I segmenti rettilinei degli schizzi, incluse le copie delle ripetizioni di schizzo, usano una linea base e trasformazioni instanziate raggruppate per stile, in lotti fino a 64 istanze.

Anche la sfocatura dei pannelli usa GLSL 3.30 e il blit tra framebuffer. La scena viene copiata una volta per fotogramma, sfocata con due passaggi separabili al 75% della risoluzione del viewport e ricomposta soltanto nelle aree arrotondate dei pannelli. Il 75% riduce la pixelatura rispetto alla precedente metà risoluzione, con 2,25 volte i frammenti del filtro ma ancora meno lavoro del formato pieno. Questo elimina la lettura sincrona del framebuffer e i filtri d'immagine sul thread dell'interfaccia. Se il percorso shader non è disponibile, rimane attivo il precedente fallback CPU condiviso e limitato a circa 15 aggiornamenti al secondo. Questa accelerazione non dipende da CUDA.

**CUDA valuta ora le superfici B-spline/NURBS della tassellazione di display.** Il raffinamento di `fk_tessellate` raccoglie a ogni giro i punti medi dei lati da provare e li valuta in un lotto: con un acceleratore (`SurfaceBatchEvaluator`, nell'app `cad_cuda_tessellation` + `cuda_support.cu`) i lotti di almeno 512 punti su una `BSplineSurface` vanno alla GPU (un thread per punto, in double, stessi algoritmi del kernel: scarto dalla CPU 7e-16 relativo sui punti, 3e-14 sulle normali, verificato da `forgecad_cuda_tests`), gli altri alla CPU. Il guadagno misurato e' piccolo, perche' dopo le ottimizzazioni la valutazione e' circa il 15% del tempo: su AP0730-REV00.STEP a qualita' alta la tassellazione passa da 1,9 s a 0,24 s per il lavoro sulla CPU (facce in parallelo, decisioni sui lati prese una volta, tabelle dei lati a indirizzamento aperto, punto valutato riusato come vertice) e a 0,20 s con CUDA; con un thread solo la GPU non conviene (latenza di circa 60 microsecondi per lotto, con la scheda in P8 a batteria). Booleane, misure, raccordi e la geometria esatta restano sulla CPU; si spegne con *Opzioni → Tassellazione con CUDA*.

Roadmap GPU: mantenere sempre il backend CPU e aggiungere CUDA come acceleratore opzionale, scelto a runtime. I primi candidati sono operazioni in grandi batch con dati regolari: valutazione/tassellazione di curve e superfici, classificazione preliminare di raggi e coppie di facce, analisi di mesh e anteprime. La topologia B-rep esatta, le booleane e la costruzione dei raccordi restano inizialmente sulla CPU: hanno molte diramazioni, strutture dinamiche e casi degeneri, quindi trasferirle per prime aumenterebbe la complessità senza garantire un guadagno. Risultati CUDA e CPU dovranno avere gli stessi controlli di tolleranza e il fallback CPU dovrà funzionare anche quando il progetto è compilato senza `nvcc`.

Gli impieghi GPU più promettenti per ForgeCAD sono la tassellazione di molte facce, il campionamento in parallelo di curve e superfici, la selezione preliminare tramite un buffer di identificatori e l'istanziazione grafica delle ripetizioni. La GPU può anche preparare coppie candidate di facce o box per intersezioni, lasciando al kernel CPU la verifica esatta. Le booleane B-rep finali, la modifica della topologia e gran parte del risolutore dei vincoli hanno molti rami, strutture dinamiche e dipendenze sequenziali; inoltre usano `double`. Sulla Quadro RTX 3000 il vantaggio CUDA in doppia precisione è molto inferiore a quello in `float`, quindi trasferirli integralmente rischierebbe di aumentare latenza e complessità senza un guadagno stabile.

Un ulteriore affinamento possibile è rendere asincrona la lettura del pixel del picking tramite PBO e ampliare il percorso GPU alle singole facce, continuando a verificare i clic sulla geometria esatta. Per anticipare il risultato delle operazioni geometriche servirebbe invece profilare singolarmente i moduli del kernel: spostare il calcolo esatto su CUDA è un intervento distinto, da validare numericamente.

## Migrazione OpenGL 3

Il contesto richiesto è OpenGL 3.3 Core. Corpi, spigoli, picking, ripetizioni e
overlay passano da shader, VAO e buffer; non rimangono chiamate immediate né
client-array. Proiezione, model-view, colori, illuminazione e materiali sono
stato esplicito degli shader. Il piano di sezione usa una uniform comune e
`gl_ClipDistance`; i tratteggi di linee e superfici sono prodotti nel fragment
shader, quindi non dipendono più dagli stati rimossi dal profilo Core.

Nei modelli dominati da molte chiamate di disegno, contorni e hover il guadagno
puo' andare da circa **2x a oltre 10x** nel solo percorso di rendering. Eliche e
spirali richiedono prima di tutto una cache delle loro polilinee e un indice di
selezione, per evitare proiezioni e test CPU a ogni movimento del mouse; senza
questo intervento OpenGL 3 lascerebbe intatto il principale collo di bottiglia.
Raccordi, booleane, sweep e loft appartengono invece al kernel B-rep CPU: OpenGL
3 non ne cambia robustezza o tempo di costruzione. Per questi servono profili
per fase, broad phase tra box, riuso delle intersezioni, tolleranze coerenti e
una strategia esplicita per casi degeneri e facce tagliate.

## Verifiche riproducibili

```sh
cmake -S . -B forgecad-cuda-build -DFORGECAD_BUILD_VIEW_TESTS=ON
cmake --build forgecad-cuda-build -j4
QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME= QT_STYLE_OVERRIDE=Fusion ./forgecad-cuda-build/forgecad_view_tests
./forgecad-cuda-build/kernel/forgekernel_tests Tessellate
./forgecad-cuda-build/forgecad_selection_benchmark APP_errore.stp
```

Per confrontare una ricostruzione parametrica completa con l'apertura dello
snapshot B-rep + mesh salvato nel documento:

```bash
QT_QPA_PLATFORM=offscreen ./forgecad-cuda-build/forgecad_view_tests --bench-load File_Esempio/AP0730.prt 5
```

In una sessione grafica con OpenGL desktop, `forgecad_view_tests --gl` verifica anche il disegno dei buffer e confronta pixel per pixel il rendering VBO e quello immediato dello stesso corpo. Le impostazioni dei test sono temporanee. Il test comprende ridimensionamento, annullamento, Undo/Redo, vincoli sui riferimenti fissi, salvataggio e riapertura del documento, e invalidazione della cache durante il pan.


## Zoom comune a vista 3D e tavole (22 ottobre 2026)

Il modulo `forgeCad2026_zoom.h/.cpp` separa la normalizzazione degli eventi
Qt dal controller temporale e dagli adattatori della camera 3D/QGraphicsView.
Entrambi usano incrementi del logaritmo dell'ingrandimento: con sensibilità
100%, uno scatto angolare di120unità produce `exp(.03)` di ingrandimento
(la camera3D, espressa come estensione visibile, varia di `exp(-.03)`).
Le frazioni di scatto restano proporzionali;12eventi da10equivalgono a120.
Il percorso pixel usa un guadagno distinto di `.0015` per pixel. Non si
sommano angolo e pixel dello stesso evento e non si moltiplica per il DPR.
La direzione ricevuta segue le preferenze del sistema, senza doppia inversione.

In **Visualizza → Zoom → Impostazioni zoom…** si scelgono:

- **Automatico**: fallback animato per input incerti. Su X11/xcb si preferisce
  l'angolo perché Qt dichiara i pixel dipendenti dal driver e inaffidabili.
  Negli altri backend, tipoTouchPad, pixel e fasi di gesto congiunti possono
  selezionare la risposta diretta. Un primo evento quantizzato120 con almeno8pixel
  resta animato anche se dichiaratoTouchPad; questa è ancora un'euristica,
  non un riconoscimento universale dell'hardware.
- **Rotella animata**: ogni evento di scorrimento usa la durata scelta.
- **Touchpad diretto**: ogni evento di scorrimento viene applicato subito,
  preferendo i pixel quando presenti. È anche l'override per dispositivi
  che il backend non identifica correttamente.

Il percorso automatico resta stabile nella sequenza: viene riaperta dopo
180ms di inattività, cambio dispositivo o fine/inizio esplicito del gesto.
Un inizio/fine a delta nullo non genera zoom. Il pinch nativo è separato:
segue direttamente il fattore incrementaleQt `1 + value`, senza aggiungere
un'altra animazione; gli altri gesti nativi non vengono convertiti in zoom.

**Sensibilità** (5–1000%) e **Durata transizione** (0–10secondi) sono indipendenti.
Il default della durata è `.250` secondi, pari al sorgente presente all'inizio
di questa implementazione; per riprovare3secondi basta impostare `3.000 s`
nel dialogo. Zero applica immediatamente. Le chiaviQSettings condivise sono
`view/zoomMode`, `view/zoomSensitivity`, `view/zoomDuration`. La conferma aggiorna
anche i controller delle finestre già aperte e annulla gli eventuali residui.
Le tavole offrono lo stesso dialogo tramite **Impostazioni zoom…** nella barra.

Il residuo si distribuisce uniformemente nel logaritmo della scala, senza
easing. Eventi concordi si sommano; l'inversione scarta il residuo opposto.
Il timer preciso16ms usa il tempo effettivamente trascorso, anche dopo uno
stallo dell'UI. Clamp prima dell'esponenziale e limiti della singola vista
impediscono overflow o accumulo ai fine corsa. Gli adattatori mantengono
l'ancora al cursore; nelle tavole resta l'arrotondamento delle scrollbar intere.
Clic/pan, perdita focus e inquadramento eliminano il residuo; il3D mantiene
anche le interruzioni su cambio vista e disabilitazione della rotella.

Il test `forgecad_smooth_zoom_tests` comprende profiliQt sintetici per fallback
X11/pixel nativi, fasi, frazioni, mouse con pixel e mouse dichiaratoTouchPad,
più durata3secondi, sensibilità, override, pinch, dialogo e persistenza.
Il casoTouchPad con angolo-120/pixel-15 riproduce i dati fisici registrati
nella prova precedente dell'utente. `forgecad_drawing_view_edit_tests` verifica
anche animazione/ancora nelle tavole e interruzione su pan/Adatta foglio.
Questi test non sostituiscono un collaudo fisico su Windows, macOS e Wayland.
In sessione grafica `forgecad_view_tests --smooth-zoom --gl` verifica i
fotogrammi effettivamente presentati nel viewport vuoto.

Per registrare gli eventi senza modificare documenti:

```sh
FORGECAD_ZOOM_TRACE=1 QT_FORCE_STDERR_LOGGING=1 ./forgecad-release/forgecad 2>zoom-input.log
```

Le righe `ZOOM {…}` contengono JSON con backend, dispositivo/tipo, timestamp,
angolo, pixel, fase, inversione, incremento normalizzato, percorso e preferenze.
La diagnostica resta silenziosa quando la variabile non è impostata.

Riferimenti: [Qt QWheelEvent](https://doc.qt.io/qt-6/qwheelevent.html),
[Qt QNativeGestureEvent](https://doc.qt.io/qt-6/qnativegestureevent.html).
Il confronto iniziale con [SolidCraft v0.19.0](https://github.com/tangency-labs/solidcraft/blob/v0.19.0/crates/ui-egui/src/navigation.rs)
ha guidato lo studio della normalizzazione. Passo e avanzamento uniforme
attuali sono una taraturaForgeCAD, non una replica del filtroegui.

## Contesto durante la modifica di uno schizzo

In modifica schizzo la vista recupera gli stadi costruiti prima della prima feature che usa quel profilo nella storyboard, limitandosi anche al cursore di inserimento corrente. Uno schizzo nuovo o non ancora usato mostra il modello al cursore. La visibilità temporanea rispetta i corpi nascosti e i consumi delle booleane precedenti, senza modificare il documento, il cursore o la cronologia undo. Rendering, inquadratura e selezione dei riferimenti usano lo stesso contesto; uscendo torna la vista ordinaria.

Per il contesto trasparente un passaggio di sola profondità individua la superficie più vicina fra tutti i corpi, comprese le istanze. Il colore viene miscelato una sola volta su quella superficie: facce posteriori sovrapposte non aumentano l'opacità. Gli spigoli posteriori seguono l'opzione dedicata; lo schizzo rimane sovrapposto e leggibile. Questo è un contesto grafico per disegnare, senza simulazione fisica della trasmissione attraverso tutti gli strati.

Verifica nativa: `forgecad_view_tests --sketch-ghost-render` controlla opacità al35%,25strati,25istanze e corpi sovrapposti. `--render-sketch-context documento.prt indice immagine.png` permette una cattura su un documento senza salvarlo.


## Rilascio memoria dopo il cambio di qualità (26 ottobre 2026)

La cache CPU/VBO elimina a fine frame le risorse non usate, senza attendere
altri ridisegni della scena statica. Dopo grandi riduzioni delle mesh, il
viewport rilascia la cache e richiede la restituzione delle pagine libere
glibc; Undo e dati vivi restano invariati. [Backport main e verifiche](mesh-memory-main-2026-10-26.md).
## Esperimento solver, mesh e GPU — branch solver-mesh-gpu

Il branch sperimentale conserva la geometria B-rep in double. Il solver usa
derivate analitiche per coincidenza, orizzontalità/verticalità, concentricità,
punto medio e target; gli altri residui conservano le differenze centrali.
Jacobiano e analisi dei gradi di libertà sfruttano le componenti indipendenti;
ogni componente del solve usa Cholesky locale con lo stesso parametro di
regolarizzazione globale del percorso precedente. Una componente grande e
connessa mantiene ancora una fattorizzazione densa: non è un solver sparso
generale con fattorizzazione simbolica riutilizzata.

La rigenerazione prepara i B-rep degli stadi intermedi senza tassellarli.
Scena, rollback, contesto schizzo e picker materializzano le mesh richieste;
le istantanee Undo conservano le proprie cache. Il cambio qualità riguarda
gli stadi visibili, gli altri vengono aggiornati quando richiesti.
Nei grandi gruppi di corpi indipendenti, i worker costruiscono anche la mesh
quando il corpo è già richiesto dalla scena, senza aspettare che termini la
geometria di tutti gli altri. Gli stadi nascosti restano differiti; le ripetizioni
passano dalla coda delle mesh per preparare prima le basi delle istanze.
Le richieste multiple vengono deduplicate e distribuite sui core disponibili;
con pochi corpi rimane il parallelismo interno sulle facce. Il calcolo usa copie
separate e pubblica le cache sul thread GUI. Le mesh nuove usano una coda
continua; quando si sostituiscono cache esistenti, gruppi di al massimo quattro
risultati per core limitano la sovrapposizione tra vecchi e nuovi buffer. Questo
non impone un tetto in byte: la memoria delle mesh finali dipende dal modello. Le basi delle
ripetizioni vengono preparate anche se nascoste e pubblicate prima delle istanze.
Un paint durante il worker conserva la scena precedente; cambio qualità o
geometria rendono inutilizzabili i risultati superati.

Anche l'editor di una feature nascosta richiede una mesh: il builder delle
anteprime riusa il B-rep, ma prepara sul worker la visualizzazione se manca
o ha una qualità diversa. Una cache valida continua a essere condivisa. Dal 13 novembre 2026,
la modifica invariata adotta subito la visualizzazione pronta, senza worker,
ritassellazione o estrazione di patch/U/V; le ripetizioni riusano i buffer di
ogni risultato. Solo mesh mancanti o di qualità diversa richiedono preparazione
grafica dal B-rep esistente. [Verifiche](anteprime-modifica-riuso-scena-2026-11-13.md).
Il risultato completo sostituisce anche gli stadi precedenti dello stesso
corpo logico: raccordo e base non vengono disegnati insieme. Durante la scelta
dei bordi la base resta interrogabile dal picker, mentre il renderer mostra
il risultato riusato. [Verifiche](raccordo-anteprima-comandi-2026-11-13.md).
Regressioni per estrusione/rivoluzione con cache assente, obsoleta e valida
sono incluse in `forgecad_preview_performance_tests`. Corretto il caso reale
«Rivoluzione 1» del flacone che mostrava soltanto le U/V: prima zero vertici,
dopo 4.086 vertici alla qualità 1, con lo stesso B-rep e 28 curve U/V.

Conferma Linux del 26 ottobre 2026: integrato il fix Mac `07738e9` e
ricompilati applicazione, runner e test export in `forgecad-linux-solver`.
Superati 25 CTest mirati, compresi export CPU, CUDA generico e specializzato;
QA nativa XCB/OpenGL dell'anteprima superata e superficie verificata
nell'immagine del flacone locale. L'originale Linux è rimasto invariato
(SHA256 `eb0dde7213f8ffdcfbf4a8146bcbb8c45f327877466f461784c8500e688ffc15`)
ed è diverso dal flacone Mac descritto sopra: i 4.086 vertici si riferiscono
alla sola prova Mac. Log e immagini locali in
`forgecad-linux-solver/benchmarks/linux-preview-fix-2026-10-26`.

La conversione della mesh in float scarta ora faccette non finite, ripetute
o collineari nella scena e nelle anteprime locali, mantenendo coerenti
vertici/normali/FaceId e le etichette delle facce rappresentabili. Nessuna
soglia elimina facce sottili valide; il picking esatto e il B-rep restano
invariati. Su mouse2 rimossi i 574 degeneri già individuati, senza cambiare
i triangoli validi: [verifica CPU/CUDA](viewport-degenerate-mesh-2026-10-26.md).

Il ciclo bassa→massima→bassa sul grande assieme ha evidenziato pagine libere
trattenute da glibc e vecchie mesh CPU/VBO conservate fino ad altri frame.
La cache elimina ora le risorse non usate a fine frame; dopo una riduzione
di oltre64MiB di vertici/normali il viewport rilascia la cache e richiede il
ritorno delle pagine libere glibc. Nessuna modifica a Undo o oggetti vivi.
[Diagnosi RAM e limiti della verifica](mesh-memory-cycle-2026-10-26.md):
ciclo completo CPU 7,692→0,547–0,562GiB al ritorno basso; confronto nativo
su64feature, prova grafica completa interrotta per la riserva di memoria.

Il nuovo filtro GPU delle booleane usa Metal su macOS e CUDA su Linux/NVIDIA.
Sul Mac il [pool Metal verificato](metal-box-pool-2026-10-26.md) riusa i buffer
e ammette fino a quattro richieste indipendenti, con limiti di 128 MiB attivi
e 64 MiB inattivi. Il mutex non copre l'attesa GPU; oltre i limiti resta il BVH
CPU. Questi budget riguardano le lunghezze dei buffer, non la memoria totale
del processo, e non modificano il backend CUDA.
I box double già espansi della tolleranza vengono convertiti in intervalli
float arrotondati verso l'esterno; il filtro non costruisce geometria e può
solo conservare candidati in eccesso. Tutti i candidati passano dal confronto
double prima delle intersezioni esatte. Errori, dati fuori campo o oltre il
budget di16MiB della maschera riportano al BVH CPU. Il filtro sperimentale
lavora su prodotti fra65.536e16.777.216coppie; il costo è quadratico, quindi
non sostituisce in generale il BVH e non è abilitato per default.

Avvio della build del branch, senza cambiare le preferenze salvate:

```sh
python3 tools/run_solver_mesh_gpu.py
python3 tools/run_solver_mesh_gpu.py --baseline
python3 tools/run_solver_mesh_gpu.py --gpu --profile
```

È possibile aggiungere il percorso di un documento. Per confrontare calcoli
effettivi, modificare uno schizzo o usare **Rigenera tutto**: le cache già
salvate possono evitare il ricalcolo alla sola apertura. L'opzione baseline
seleziona `FORGECAD_SOLVER_DENSE=1`, `FORGECAD_EAGER_MESH=1` e disabilita il
filtro GPU. `--gpu` abilita `FORGECAD_GPU_BROAD_PHASE=1`; la tassellazione CUDA
già esistente conserva il proprio interruttore separato.

Verifiche riproducibili: `forgecad_view_tests --solver-partition` confronta
soluzioni e DOF con il percorso denso; `--lazy-mesh` verifica volume analitico,
rollback, qualità e snapshot. `forgecad_gpu_broad_phase_tests --cpu-fallback`
controlla errori e cancellazione; `--require-gpu` richiede l'esecuzione reale.
Senza GPU il test CTest usa lo stato SKIP77, non un falso PASS.
Il modulo CUDA richiede una verifica separata su Linux/NVIDIA: la compilazione
del solo backend Metal non la sostituisce. Questo primo percorso non migra
intersezioni, raccordi, misure o topologia alla GPU.

Misure finali isolate del 25 ottobre, macOS arm64 Release: 100 vincoli orizzontali
indipendenti 2,75342 → 0,215334 ms (12,79×); 400 vincoli 205,498 → 0,849625 ms;
800 vincoli 1716,02 → 1,66217 ms. I valori sono **mediane di 5 chiamate alternate**
per versione nello stesso processo, con copie ripristinate dell'input.
Storia sintetica di 20 stadi di scala della sfera: 49,7512 → 2,96721 ms (16,77×),
mediana di 3 caricamenti alternati, 20 mesh contro 1. Non sono benchmark generali.
Sul controllo booleano dei prismi a 256 lati, una singola validazione Metal finale
misura 68,1387 ms CPU e 69,4297 ms GPU: nessun vantaggio dimostrato del filtro,
che resta opt-in. Non sommare questi fattori e non estenderli a ogni documento.

Confronto reale del25ottobre su `2550_ASSIEME-ST5674-COMPLETO.prt`,
AppleM1/16GiB, qualità standard,3processi nuovi per variante in ordine ruotato:
lettura+ricostruzione 42.265s con mesh differite seriali contro
29.247s con la nuova pipeline/coda parallela (30.80% di tempo
in meno, 1.45×). Riferimento eager nello stesso confronto:
29.923s; gli intervalli si sovrappongono, quindi il risultato pratico è il
recupero della regressione, senza un vantaggio netto dimostrato sul riferimento.
Stessi1196B-rep fra stadi e11.746.351triangoli visibili; stessi4record importati
vuoti in tutte le modalità. PiccoRSS nuovo 1775.2MiB,
seriale 1822.0MiB. La cache originale supera1GiB
e viene ignorata: è una misura di apertura con ricostruzione, non con cache
utilizzabile, né di framerate/GPU. Protocollo e campioni sono versionati in
[mesh-parallel-2026-10-25.json](benchmarks/mesh-parallel-2026-10-25.json);
nessuna estrapolazione ad altri modelli o aLinux/NVIDIA.

Per ripetere il benchmark solver usare `forgecad_view_tests --solver-partition --benchmark`
in ambiente Qt offscreen; senza `--benchmark` esegue soltanto le
regressioni. Protocollo, dati e limiti sono conservati in
[solver-mesh-gpu-2026-10-25.json](benchmarks/solver-mesh-gpu-2026-10-25.json).

### Verifica Linux/NVIDIA del 25 ottobre 2026

Build Release e 16 regressioni superate su Xeon W-10885M/Quadro RTX 3000.
Sul documento Linux da 1204 feature: mediana ricostruzione 24,523 → 23,744 s;
apertura con cache 7,081 → 5,932 s. Tre campioni per modalità, intervalli
sovrapposti; risultati geometrici e mesh visibili identici. Nessuna coppia GPU
esercitata dal documento; CUDA verificato separatamente nei test dedicati.
Protocollo, limiti e riproduzione nel [rapporto Linux](linux-solver-mesh-2026-10-25.md).

## Lettura cache e prosecuzione CUDA (26 ottobre 2026)

Il [confronto del lettore a blocchi](cache-read-optimization-2026-10-25.md) misura separatamente l'apertura con cache. Non attribuire questi risultati al solver o alla GPU. Il pool CUDA limita la cache inattiva a64MiB complessivi host/device. Il [budget dei buffer di lavoro attivi](cuda-active-budget-2026-10-26.md) aggiunge128MiB e al massimo4richieste, con prenotazione prima delle allocazioni e ritorno temporaneo alla CPU sotto pressione. Superfici caricate, contesto/driver e altri backend restano esclusi. `forgecad_cuda_trim_idle()` libera gli slot disponibili senza toccare quelli in uso; worker attivi possono successivamente ripopolare la cache.

Avanzamento, limiti e passi ancora aperti: [roadmap verificata su mouse2 e CUDA](solver-cuda-roadmap-2026-10-26.md). Specializzazioni CUDA opt-in con `FORGECAD_CUDA_SPECIALIZED=1`; il generico rimane predefinito.

[Export B-spline e trascinamenti ammissibili](solver-cuda-export-drag-2026-10-26.md): regressioni permanenti CPU/CUDA degli scrittori STL/OBJ, correzioni sulla geometria realmente serializzata e confronto isolato su7schizzi di mouse2.

[Confronto numerico reale mouse2](mouse2-mesh-cpu-cuda-2026-10-26.md): vertici CPU/CUDA identici, firma diversa limitata a 23 normali; 574 triangoli degeneri comuni del viewport individuati, ancora da filtrare. Nessun benchmark di velocità in questa verifica.

## Anteprime storiche e contesto OpenGL (26 ottobre 2026)

La preparazione delle mesh differite avviene prima delle passate GL: l'event loop responsivo può rendere corrente il contesto del compositore Qt. Ripristino di contesto/FBO e viewport prima del rendering e protezione del paint rientrante evitano di conservare risorse grafiche create nel contesto sbagliato. [Correzione e regressione mouse2](history-preview-mouse2-2026-10-26.md): prima anteprima e tre riaperture identiche al riferimento con cache ricreata, anche dopo rigenerazione completa; 32 CTest e QA nativa PASS.

## Ripresa Vulkan dopo inattività

Prove del 1 dicembre 2026 su una copia di `Ciotola.prt` con Qt 6.12.1, Wayland
e viewport di 2298 × 1293 pixel. Il banco di prova invia eventi Qt di mouse
e rotella. Per ogni combinazione misura i primi cinque fotogrammi consegnati
a Qt in tre riprese dopo cinque secondi di inattività. La mediana aggrega
i quattro intervalli successivi al primo fotogramma di ogni ripresa.

| Quadro RTX 3000, MSAA 8×, senza overlay | Primo frame, rotazione | Primo frame, zoom | Intervalli, rotazione | Intervalli, zoom |
| --- | ---: | ---: | ---: | ---: |
| OpenGL, pannello aperto con sfocatura a 35 px | 2,6 ms | 17,0 ms | 33,4 ms | 33,4 ms |
| Vulkan FIFO, pannello chiuso | 20,2 ms | 30,1 ms | 33,5 ms | 33,4 ms |
| Vulkan FIFO, pannello aperto con sfocatura a 35 px | 18,8 ms | 33,3 ms | 33,4 ms | 33,6 ms |
| Vulkan Mailbox, pannello aperto con sfocatura a 35 px | 21,3 ms | 31,7 ms | 26,6 ms | 26,9 ms |

Nella rotazione continua NVIDIA la mediana era circa 16,7 ms sia a pannello
chiuso sia con il vetro aperto. Alla ripresa, il contatore QRhi ha rilevato
gli stessi due buffer statici e zero caricamenti in 98 fotogrammi misurati
con MangoHud. Nei campioni NVIDIA senza overlay, la GPU scendeva a P8 e
300 MHz durante la pausa. La VRAM restava a circa 491 MiB alla ripresa.
Il cambio di frequenza coincide con gli scatti. Su Vulkan la registrazione
dei comandi è durata circa 0,05 ms in mediana. Un profilo separato ha
misurato meno di 1 ms dentro il primo paint QRhi alla ripresa. Questi tempi
lasciano parte della latenza nella pianificazione e consegna del fotogramma.
Le misure sono prese ai segnali Qt di fine invio del frame.

La modalità opzionale `FORGECAD_VULKAN_LOW_LATENCY=1` richiede a Qt un
intervallo di swap pari a zero quando ForgeCAD è avviato con Vulkan o Auto
su Linux. Nell’eseguibile release con la Quadro, Qt ha creato la swapchain
FIFO con l’impostazione predefinita e Mailbox con l’opzione. Il miglioramento
misurato su questo sistema riduce gli intervalli dopo la pausa e lascia
un residuo rispetto alla rotazione continua. La qualità di MSAA resta
quella selezionata. Con MangoHud a schermo gli intervalli si sono ridotti
da 35,4 a 29,6 ms in rotazione e da 33,9 a 28,4 ms in zoom nel confronto
ripetuto, con una prima risposta più lenta. Forzando la modalità da
MangoHud con il CSV in registrazione, il miglioramento è stato variabile.
[Selezione della modalità in Qt](https://raw.githubusercontent.com/qt/qtbase/dev/src/gui/rhi/qrhivulkan.cpp)

Vetro QRhi verificato in precedenza su 80 aggiornamenti consecutivi con
zoom, rotazione e pannello in movimento, MSAA 8×, mediana 17 ms su NVIDIA e
33 ms su Intel. La prova in OpenGL ha misurato 32 ms. Il cambio di intensità
dal menu e la scala UI al 150% sono stati verificati.

### Presentazione misurata dal compositore Wayland

Il banco di prova ha chiesto un riscontro `wp_presentation` prima del
disegno di ogni fotogramma, sulla superficie principale della finestra.
L’origine dei tempi è l’invio dell’evento Qt al viewport. OpenGL e Vulkan
sono stati misurati sulla stessa Quadro RTX 3000 con `Ciotola.prt`, MSAA 8×,
viewport 2298 × 1293 e pannello incorporato aperto. Ogni riga riporta sei
riprese per gesto, dopo cinque secondi di inattività. Display a circa
60 Hz e overlay MangoHud disattivato. [Protocollo di presentazione](https://raw.githubusercontent.com/wayland-mirror/wayland-protocols/main/stable/presentation-time/presentation-time.xml)

| Configurazione | Primo frame, rotazione (mediana / p95) | Primo frame, zoom (mediana / p95) |
| --- | ---: | ---: |
| OpenGL completo | 50,5 / 60,4 ms | 63,0 / 72,5 ms |
| Vulkan FIFO completo | 75,4 / 88,4 ms | 84,4 / 97,0 ms |
| Vulkan FIFO con annotazioni nascoste | 64,1 / 68,9 ms | 77,3 / 96,4 ms |
| Vulkan FIFO con sfocatura di pannello e ribbon a zero | 80,1 / 94,0 ms | 96,6 / 102,2 ms |

L’inizio del paint in rotazione è arrivato a 6,8 ms mediani in Vulkan
completo e a 2,0 ms con le annotazioni nascoste. La sfocatura a zero
non ha prodotto un vantaggio in questa misura. I tempi Wayland confermano
una differenza all’apparizione della scena dopo il primo input e includono
l’attesa dopo i segnali Qt usati nelle misure precedenti.

#### Ridisegno parziale e prova a swapchain diretta

La prova con i limiti indicati da `QPicture` ha lasciato alcune etichette
nella posizione precedente. Il motore Qt registra il testo ma omette i
glifi ordinari dal rettangolo riportato. La seconda prova ha incluso
esplicitamente i limiti del testo con un dispositivo di misura. I pixel
del backing store osservati dopo rotazione, visibilità, chiusura del
pannello e ridimensionamento coincidevano con la release in tutte le
dieci acquisizioni a 100% e 150%. La latenza è però salita a 80,7 ms
in rotazione e 99,2 ms in zoom, in mediana. Le due varianti sono state
scartate. [Motore QPicture di Qt](https://raw.githubusercontent.com/qt/qtbase/dev/src/gui/image/qpaintengine_pic.cpp)

Il prototipo `QRhi + QWindow` riusa la scena di Ciotola e le passate
geometriche con MSAA 8×, su una finestra di prova della stessa dimensione.
La swapchain appartiene alla finestra nativa. Il confronto esclude
annotazioni e sfocatura e tiene chiuso il pannello nel controllo Qt
Widgets. Sei riprese per gesto con lo stesso riscontro Wayland.

| Presentazione della scena Vulkan | Primo frame, rotazione (mediana / p95) | Primo frame, zoom (mediana / p95) |
| --- | ---: | ---: |
| `QRhiWidget`, senza annotazioni e sfocatura | 86,5 / 184,2 ms | 93,6 / 97,6 ms |
| `QWindow` a swapchain diretta | 46,9 / 56,9 ms | 63,1 / 69,4 ms |

La prima versione del banco con due dispositivi Vulkan nello stesso
processo si è arrestata in chiusura nel driver NVIDIA. La ripetizione
completata e chiusa correttamente ha preparato le mesh con la finestra
CAD OpenGL e usato Vulkan nella sola finestra di prova. Il prototipo
misura la scena, mentre il ribbon e i pannelli richiedono un progetto
di composizione. Qt documenta che una finestra nativa incorporata si
sovrappone alla gerarchia dei widget come un riquadro opaco.
[Incorporazione di QWindow](https://doc.qt.io/qt-6/qwidget.html#createWindowContainer)

#### Finestra ForgeCAD con presentazione diretta

`FORGECAD_RENDERER=vulkan-direct` abilita la superficie Vulkan nativa sotto
la finestra Qt su Wayland. La passata finale QRhi presenta la scena con
MSAA risolto e il vetro della scena. Wayland compone sopra la superficie
i widget Qt e le annotazioni, con i controlli gestiti dalla finestra
principale. Le finestre Vulkan delle schede nascoste vengono rilasciate e
ricreate quando tornano visibili. Il renderer e le passate di sfocatura
QRhi sono condivisi con il percorso `QRhiWidget`. Lo shader della
sfocatura è stato verificato nei pacchetti SPIR-V e MSL. Il percorso
nativo di presentazione richiede ancora un’integrazione su macOS.

La release ha aperto una copia di `Ciotola.prt` con MSAA 8×. In KWin
Wayland con output virtuale, a scala 100% e 150%, la prova ha verificato
il click sul pannello, i controlli del ribbon, il ritorno alla scheda di
Ciotola e il ridimensionamento. Variando separatamente la sfocatura di
ribbon e pannello, i pixel sono cambiati nelle aree previste e sono
rimasti identici nell’area di controllo esterna. Il runner QRhi a finestra
nativa ha superato le regressioni Vulkan su NVIDIA e Intel.

Il confronto è stato ripetuto nella sessione KWin con output virtuale a
60 Hz, con Quadro RTX 3000, viewport da 2298 × 1265 pixel, pannello
incorporato aperto, sfocatura 35 px, MSAA 8× e overlay MangoHud disattivato.
Sei rotazioni e sei zoom per configurazione, ciascuno dopo cinque secondi
di inattività. `wp_presentation` misura il primo fotogramma dall’invio
all’applicazione dell’evento Qt. In `vulkan-direct` il riscontro è quello
della sottosuperficie che presenta la scena. Negli altri casi è quello
della finestra principale.

| Presentazione, output virtuale | Primo frame, rotazione (mediana / p95) | Primo frame, zoom (mediana / p95) |
| --- | ---: | ---: |
| OpenGL | 34,0 / 44,7 ms | 56,9 / 61,8 ms |
| Vulkan con `QRhiWidget` | 36,2 / 45,2 ms | 53,8 / 61,4 ms |
| Vulkan diretto | 55,5 / 58,1 ms | 66,8 / 73,9 ms |

Gli intervalli mediani dei fotogrammi successivi erano 33,3 ms per tutti
i casi. In questa sessione il percorso diretto ha aumentato la latenza
al primo fotogramma. Il display fisico era bloccato durante il confronto,
quindi questi tempi descrivono il solo output virtuale KWin.

#### Scene con molti solidi

Nella prova interattiva sul display fisico l’utente riferisce un
miglioramento con Vulkan diretto rispetto al precedente percorso Vulkan,
con zoom e rotazione ancora meno fluidi di OpenGL. Il confronto con
Ciotola non isola la scalabilità al crescere dei solidi visibili.

Il controllo del codice conferma il riuso dei buffer statici in QRhi.
OpenGL usa anche mesh istanziate per le ripetizioni disgiunte. Le passate
QRhi usano la tessellazione completa del risultato per queste copie e
inviano le mesh dei singoli corpi separatamente. Durante l’hover OpenGL
può inoltre usare il buffer degli identificatori GPU, mentre QRhi passa
alla ricerca geometrica su CPU. L’hover e l’orbita vanno misurati
separatamente. Queste differenze sono verificate nel codice, mentre la
loro incidenza sulla fluidità di un documento con molti solidi resta da
misurare a parità di pannello, MSAA e inquadratura sullo stesso display.

#### Verifica su 2550_ASSIEME-ST5674-COMPLETO.prt del 1 dicembre 2026

Copia dell’originale, 1.200 record, 1.196 corpi logici, 1.191 solidi
visibili e 11.685.567 triangoli nel preset di prova. L’istanza dell’utente
indicava la Quadro RTX 3000 con `vulkan-direct`. NVIDIA attribuiva allo
stesso PID 2.110 MiB, inclusa la memoria del processo associata a CUDA.
L’RSS campionato era 2.372.080 KiB. Il PID aveva aperto anche il nodo Intel
`renderD128`, il cui contatore `drm-engine-render` era a zero nel campione.
Il nodo NVIDIA era `renderD129`.

La selezione usa i box già calcolati per scartare corpi prima di
scorrere triangoli o proiettare polilinee. In QRhi il picking normale
considera il solido opaco davanti. Bordi confermati e hover del singolo
bordo sono disegnati opachi sopra la base e la patch dell’anteprima. I
bordi candidati della faccia rispettano la profondità. La prova pixel
QRhi è passata su NVIDIA e Intel. Nel pannello Raccordo sono stati
verificati hover, selezione e patch ambra su un cubo e su un bordo del
corpo al record 1198 dell’assieme, con raggio 0,35 e 2.244 vertici di
anteprima.

In KWin con output virtuale sulla Quadro, viewport 2298 × 1293, MSAA 8×,
pannello aperto con sfocatura 35 px, sono stati registrati i segnali di
fine invio del frame durante 3,6 s di movimento per gesto. Gli intervalli
sono calcolati dopo i primi 350 ms. Il confronto esclude l’apertura del
documento e include una ripetizione per configurazione.

| Configurazione | Rotazione, mediana / p95 | Zoom, mediana / p95 |
| --- | ---: | ---: |
| OpenGL | 17,5 / 19,8 ms | 17,5 / 19,0 ms |
| Vulkan diretto, prima dell’indice per i colori | 30,9 / 45,7 ms | 29,3 / 43,9 ms |
| Vulkan diretto, indice per i colori della scena corrente | 31,5 / 40,2 ms | 22,7 / 35,1 ms |

Il divario con OpenGL resta visibile in questa prova. Il primo tentativo
di avviare Vulkan con la finestra già mostrata non ha consegnato nuovi
frame dopo il caricamento nel banco Wayland virtuale. Il benchmark valido
apre il documento prima di mostrare la finestra. Un tentativo di prova
dell’anteprima si è interrotto per lo stesso sintomo e il successivo ha
completato il flusso. Il collaudo del pannello riguarda Raccordo.

Per attribuire il divario con OpenGL, misurare separatamente preparazione
CPU, tempo GPU con timestamp QRhi e consegna sul display. Per gli assiemi,
le ottimizzazioni candidate sono culling per inquadratura, mesh indicizzate
e istanziazione delle parti effettivamente identiche. Qt 6.12 espone anche
il raggruppamento dei comandi indiretti quando l’adattatore lo supporta.
La prova su 2550 ha verificato l’indice dei colori e il picking.
[Comandi QRhi](https://doc.qt.io/qt-6/qrhicommandbuffer.html)

#### Profilo CPU, GPU e presentazione del 2550 sul display fisico

1 dicembre 2026. Quadro RTX 3000 con driver 620.73.04, Qt 6.12.1 e KWin
Wayland, output fisico di circa 60 Hz. Stessa copia del PRT, 1.196 corpi
logici e 11.685.567 triangoli nel preset di prova. Viewport 2298 × 1293,
MSAA 8×, pannello incorporato aperto, sfocatura 35 px, MangoHud disattivato.
Una sessione per modalità, con circa 4,4 s per gesto. Scartati i primi
350 ms delle serie continue e misurate anche tre riprese per gesto dopo
cinque secondi di inattività. La strumentazione è stata compilata in una
copia temporanea usando i sorgenti e gli altri oggetti della release.

Il tempo CPU in Direct esclude acquisizione e invio e include preparazione,
creazione dei pacchetti di scena e registrazione. In `QRhiWidget` è il
tempo del callback di rendering. In OpenGL è il tempo trascorso nella
funzione di paint e include possibili attese interne del driver. Le query
GPU sono asincrone. Il valore Vulkan riguarda l’ultimo frame completato,
mentre la query OpenGL racchiude il paint del viewport, prima della
composizione della finestra Qt. Il tempo dopo il ritorno di `endFrame`
fino alla conferma Wayland può includere la coda GPU e la presentazione.
Le durate si sovrappongono e vanno interpretate nei rispettivi confini.
[Timestamp QRhi](https://doc.qt.io/qt-6/qrhicommandbuffer.html#lastCompletedGpuTime)

| Modalità | CPU zoom mediana / p95 | GPU zoom mediana / p95 | Inizio frame → display, zoom mediana / p95 | Intervallo display, rotazione mediana / p95 | Intervallo display, zoom mediana / p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| OpenGL | 16,22 / 17,46 ms | 15,36 / 16,72 ms | 44,13 / 51,80 ms | 16,68 / 16,69 ms | 16,68 / 16,69 ms |
| Vulkan con `QRhiWidget` | 1,73 / 2,40 ms | — | 42,09 / 51,45 ms | 16,68 / 33,35 ms | 16,68 / 33,36 ms |
| Vulkan diretto FIFO | 2,08 / 3,09 ms | 10,73 / 12,28 ms | 42,43 / 48,40 ms | 33,36 / 50,04 ms | 33,36 / 33,37 ms |
| Vulkan diretto Mailbox | 2,10 / 2,75 ms | 10,04 / 12,42 ms | 43,38 / 52,29 ms | 33,36 / 33,37 ms | 33,36 / 33,37 ms |

Le presentazioni associate in zoom sono 249, 225, 127 e 130 nell’ordine
in tabella. Il riscontro `wp_presentation` proviene dalla sottosuperficie
Vulkan nel percorso diretto e dalla finestra principale per gli altri
renderer. `endFrame` in Vulkan diretto impiega in mediana circa 0,8 ms;
il riscontro Wayland arriva in mediana 39,6 ms dopo il suo ritorno in
FIFO e 40,6 ms in Mailbox. Il log Qt ha confermato Mailbox con
`FORGECAD_VULKAN_LOW_LATENCY=1`. La modalità ha ridotto il p95 in
rotazione, con la stessa cadenza mediana di circa 30 frame al secondo.

La cadenza continua e il ritardo dopo inattività sono fenomeni distinti.
OpenGL ha ricevuto riscontro per tutte le riprese, con mediane del primo
frame di 148 ms in rotazione e 163 ms in zoom. `QRhiWidget` ha ricevuto
riscontro per tutte le riprese e ha impiegato circa 287 e 366 ms. Per
ciascuna modalità diretta c’è un solo riscontro su sei nella finestra di
osservazione di circa 450 ms. Il campione è insufficiente per stimare
una latenza di ripresa nel percorso diretto.

**Decisione.** Tenere Qt Widgets e il renderer QRhi condiviso. Con lo
stesso file, geometria e shader, `QRhiWidget` raggiunge sul display la
cadenza mediana di OpenGL durante il movimento continuo. Il divario della
superficie Vulkan diretta in questa configurazione è quindi attribuibile
al percorso di presentazione. OpenGL resta il riferimento pratico su
Linux finché la ripresa Vulkan e il p95 sono peggiori. La presentazione
va valutata per ciascun sistema operativo.

| Sistema | Backend obiettivo | Stato ForgeCAD |
| --- | --- | --- |
| Linux | Vulkan con QRhi e fallback OpenGL | Provati sulla Quadro. Superficie diretta sperimentale Wayland. |
| macOS | Metal con QRhi | Backend previsto dal codice. Prestazioni e presentazione nativa da verificare su Mac. |
| Windows | Direct3D 11 con QRhi, Direct3D 12 da confrontare | Il CMake limita il target QRhi a Linux/macOS, esclude HLSL e la CI copre Linux/macOS. Servono build, selezione del backend e collaudo Windows. |

Sulla macchina Linux, `qsb` ha generato pacchetti di prova con SPIR-V,
HLSL 50 e MSL 12 per tutti e cinque gli shader del viewport. La prova
verifica la traduzione degli shader. Compilazione e rendering Direct3D
restano da verificare su Windows. BGFX copre Vulkan, Metal e Direct3D
sui tre sistemi e richiederebbe una nuova integrazione con le finestre
Qt. I tempi osservati non motivano quella sostituzione.
[Backend Qt](https://doc.qt.io/qt-6/qrhiwidget.html)
[Shader Qt](https://doc.qt.io/qt-6/qt-add-shaders.html)
[Piattaforme BGFX](https://bkaradzic.github.io/bgfx/overview.html)

#### Prototipo Qt Quick sul display fisico

1 dicembre 2026. Un `QQuickRhiItem` disegna i frame reali di ForgeCAD in
una `QQuickWindow` Vulkan con ciclo di rendering su thread dedicato.
Il target del CAD usa MSAA 8×, risolto su una texture. La finestra Qt Quick
usa un singolo dispositivo QRhi per la scena e l’interfaccia. Riusa la
camera, i buffer, la profondità e il compositore della sfocatura di
ForgeCAD. Ribbon, annotazioni e pannello sono una UI QML semplificata
per la prova. I controlli delle viste comandano la camera reale e il
pannello modifica la sfocatura. Il prototipo è una build temporanea
separata dall’applicazione. [QQuickRhiItem](https://doc.qt.io/qt-6/qquickrhiitem.html)

Prove su copie di `Ciotola.prt` e `2550_ASSIEME-ST5674-COMPLETO.prt`.
Verificati pulsante del ribbon, rotella e trascinamento con eventi
consegnati alla finestra Qt Quick. Sul 2550 il confronto delle immagini
con sfocatura a 35 e a 0 px cambia 67.296 pixel nell’area del ribbon e
20.643 nel pannello. I pixel della zona di controllo esterna coincidono.
Il collaudo va ripetuto con il ribbon completo e i pannelli reali, oltre
che su macOS e Windows.

Test sul display fisico a circa 60 Hz, Quadro RTX 3000 e Qt 6.12.1 su
KWin/Wayland. Viewport 2298 × 1293, pannello 400 × 1136 aperto, blur 35 px,
MSAA 8×. L’assieme ha 1.196 corpi logici e 11.685.567 triangoli nel
preset di prova. Il benchmark ripete lo stesso profilo di input viewport
per circa 4,4 s per gesto e misura la presentazione con `wp_presentation`.
Sono esclusi i primi 350 ms del movimento continuo. Per la ripresa ci
sono tre campioni per gesto dopo cinque secondi di inattività. Il dato
OpenGL viene dal profilo fisico precedente, con lo stesso assieme e le
stesse condizioni. `QRhiWidget` è stato riprovato nella sessione attuale.

| Presentazione | Rotazione continua, mediana / p95 | Zoom continuo, mediana / p95 | Primo frame dopo pausa, rotazione / zoom, mediane |
| --- | ---: | ---: | ---: |
| OpenGL con Qt Widgets | 16,68 / 16,69 ms | 16,68 / 16,69 ms | 148 / 163 ms |
| Vulkan con `QRhiWidget` | 16,68 / 33,36 ms | 16,68 / 33,36 ms | 276 / 350 ms |
| Vulkan con `QQuickWindow` | 16,68 / 16,69 ms | 16,68 / 16,69 ms | 161 / 197 ms |

Per Qt Quick sono state associate 234 presentazioni in rotazione e 239
in zoom. In zoom la GPU impiega 10,82 ms mediani per il frame, inclusa
l’interfaccia. La preparazione dei pacchetti durante la sincronizzazione
impiega 1,97 ms e la registrazione delle passate CAD 0,70 ms. La durata
delle due fasi CPU ha confini distinti dal timestamp GPU. Il primo frame
dopo la pausa si è presentato in tutte e sei le prove Qt Quick.

Il prototipo riproduce la regolarità di OpenGL durante il movimento
continuo e riduce il ritardo dopo la pausa rispetto a `QRhiWidget`.
OpenGL resta il riferimento per la ripresa. La prova dimostra l’effetto
sulla cadenza con questa UI QML semplificata. Il confronto con l’intera
interfaccia sulla stessa scena resta il criterio per un eventuale porting.

#### Memoria sul 2550

Profilo aggiuntivo del 1 dicembre 2026 con lo stesso eseguibile di prova e
una copia identica del 2550, una esecuzione per modalità in sequenza sul
monitor fisico. Quadro RTX 3000, 2298 × 1293, scala 1, MSAA 8×, pannello
400 × 1136 aperto con sfocatura di 35 px. L'interfaccia QML del prototipo
è più piccola dell'interfaccia Qt Widgets. Tutte le esecuzioni hanno
terminato il profilo di entrambi i gesti e delle sei riprese dopo pausa.

La tabella usa la mediana dei campioni raccolti da 1 a 4 secondi dopo lo
zoom per la scena ferma. RSS e PSS sono letti da `smaps_rollup`, il picco
RAM dell'intera esecuzione dal contatore `VmHWM`, la VRAM per PID da
`nvidia-smi`. Il dato NVIDIA include le allocazioni CUDA attribuite al
processo. I picchi VRAM sono massimi campionati ogni circa 0,6 secondi.

| Presentazione | RSS in pausa | PSS in pausa | Picco RAM | VRAM in pausa | Picco VRAM campionato |
| --- | ---: | ---: | ---: | ---: | ---: |
| OpenGL | 2,61 GiB | 2,56 GiB | 2,82 GiB | 1,20 GiB | 1,21 GiB |
| Vulkan con `QRhiWidget` | 3,25 GiB | 3,20 GiB | 6,87 GiB | 2,10 GiB | 2,10 GiB |
| Vulkan con `QQuickWindow` | 3,42 GiB | 3,36 GiB | 7,01 GiB | 2,11 GiB | 2,11 GiB |

La VRAM resta stabile durante i gesti e nelle pause in questa prova.
Entrambe le presentazioni Vulkan raggiungono il picco RAM prima della
rotazione automatizzata, mentre vengono preparati i primi frame del
modello caricato. Il picco ricade nella fase del primo caricamento dei
buffer statici e richiede una misura per allocazione prima di attribuirlo
alle singole copie. Il renderer mette gli stream appena impacchettati in
un unico batch tramite l'overload che copia i dati. Qt 6.10 e successive
accettano anche il trasferimento di proprietà di un `QByteArray`. Sono
candidati da misurare la riduzione del formato e un limite sui byte degli
upload in volo. [API upload QRhi](https://doc.qt.io/qt-6/qrhiresourceupdatebatch.html#uploadStaticBuffer-1)

Nel prototipo interattivo già aperto era stato osservato un campione di
3,27 GiB RSS, 6,95 GiB di picco RAM e 2.160 MiB di VRAM sullo stesso
assieme. I risultati della tabella provengono dal profilo automatizzato.
Log e CSV del profilo in `/tmp/forgecad-qquick-mem.1ur1yhaj`.

Il codice spiega una parte plausibile del divario in VRAM. QRhi carica
le facce come triangoli non indicizzati e ogni vertice contiene 48 byte
fra posizione, normale, RGBA, flag di clipping e materiale. Il percorso
OpenGL carica posizione e normale con 24 byte per vertice e passa il
colore tramite uniform. Se tutti gli 11.685.567 triangoli contati sono
caricati una volta, i flussi delle sole facce valgono rispettivamente
1,57 e 0,78 GiB. La stima esclude bordi, MSAA, sfocatura, swapchain,
allocazioni di staging e memoria CUDA. La quota effettiva di ogni voce
richiede contatori di allocazione GPU per categoria.

SolidCraft prepara il viewport con un renderer proprio e lo disegna
tramite il callback `egui-wgpu`, usando il render pass che egui gli passa.
`wgpu` fornisce i backend Vulkan, Metal e D3D12. Il progetto ha inoltre
adottato istanze della stessa mesh, vertici indicizzati e scarto delle
istanze fuori dalla vista. Il report SolidCraft su Linux per un assieme
STEP da 1.163 corpi documenta rallentamenti di navigazione e le correzioni
proposte. L'instancing si applica ai corpi che condividono la geometria.
[Callback SolidCraft](https://github.com/tangency-labs/solidcraft/blob/main/crates/viewport-egui/src/lib.rs)
[Confronto sulle mesh condivise](https://github.com/tangency-labs/solidcraft/pull/4647)
[Segnalazione su 1.163 corpi](https://github.com/tangency-labs/solidcraft/issues/3720)
[Backend wgpu](https://wgpu.rs/doc/wgpu/struct.Backends.html)

La decisione proposta per ForgeCAD è mantenere OpenGL come riferimento
operativo, ridurre i dati statici duplicati in QRhi e misurare il nuovo
layout su tutte le modalità. Qt Quick permette anche di registrare disegni
QRhi nella passata della scena, come il callback di SolidCraft. Vale la
pena provarlo per misurare il costo del passaggio intermedio del
`QQuickRhiItem`, mantenendo la sfocatura come parte della prova. Un renderer
C++ basato su `wgpu-native` darebbe indipendenza da QRhi e richiederebbe una
nuova integrazione di composizione, shader e passate CAD. QQuick, Metal e
D3D12 richiedono un collaudo con l'interfaccia completa su ogni piattaforma.
[Esempio Qt RHI sotto QML](https://doc.qt.io/qt-6/qtquick-scenegraph-rhiunderqml-example.html)
[API C wgpu-native](https://github.com/gfx-rs/wgpu-native)

#### Viewport Qt Quick con pannelli Qt Widgets

Valutazione del 1 dicembre 2026. `PdfWindow::initializeSceneAndTree`
installa già il viewport come widget centrale e lo `StoryboardTree` in
un `QDockWidget` separato. Per la prossima prova si propone una
`QQuickWindow` nativa nella zona centrale tramite
`QWidget::createWindowContainer`. Candidati al riuso sono le schede, le
azioni del ribbon, i pannelli Qt Widgets e i collegamenti C++ con il
modello, la selezione e le anteprime. Ribbon disposto sopra il viewport
e pannelli a lato possono occupare regioni separate del layout.

La superficie nativa si presenta come un rettangolo opaco sopra la
gerarchia dei widget. Annotazioni, maniglie e altri elementi interni al
viewport si compongono in Qt Quick. Un pannello che sfoca il CAD dietro
di sé richiede composizione nella stessa superficie o un'integrazione
specifica. Nel layout laterale il pannello usa lo sfondo del proprio tema
e lo spazio disponibile al disegno si riduce quando viene aperto.
`QQuickWidget` permette l'integrazione come widget ordinario, al costo di
una passata offscreen aggiuntiva e della disattivazione del ciclo di
rendering su thread dedicato.
[Contenitore nativo Qt](https://doc.qt.io/qt-6/qwidget.html#createWindowContainer)
[Prestazioni di QQuickWidget](https://doc.qt.io/qt-6/qquickwidget.html#performance-considerations)

L'assetto è proposto. Le misure precedenti appartengono alla finestra
Qt Quick autonoma. Per valutare il contenitore nel layout reale,
misurare cadenza, ripresa e memoria sul 2550 nella stessa area di disegno,
con MSAA 8×, e collaudare cambio scheda, focus e aggancio pannelli. Su
Ciotola verificare selezione dallo storyboard, picking, anteprima e
sezione. L'integrazione del contenitore e i backend Metal e Direct3D
richiedono prove rispettivamente su macOS e Windows.

#### Ribbon e pannelli reali nella finestra Qt Quick

Prototipo separato del 1 dicembre 2026. La finestra principale, il dock
con `StoryboardTree` e le schede usano Qt Widgets. Sopra l'area centrale,
`QWidget::createWindowContainer` ospita una `QQuickWindow` Vulkan con la
scena CAD QRhi, le etichette di piani e assi e la composizione di ribbon
e pannelli. La vista usa il renderer `ViewportRhiRenderer` già esistente.

Il prototipo conserva una sola istanza per controllo. Riusa la rasterizzazione
Qt Widgets del `RibbonPreview` reale e delle istanze embedded di
`FunctionDialogPanel`, compresi maschera, titoli e comandi contestuali.
Una variazione aggiorna la relativa texture del scene graph. Le regioni
registrate dai widget vanno direttamente al compositore QRhi che sfoca
il frame corrente. I clic vengono accodati ai widget originali così una
QAction può avviare un loop modale senza rientrare nel dispatcher dei
puntatori di Qt Quick. La prima versione sincrona poteva saltare durante
la restituzione al dispatcher dopo la chiusura del pannello Raccordo.
[Texture Qt Quick](https://doc.qt.io/qt-6/qquickwindow.html#createTextureFromImage)

Su `Ciotola.prt` la prova invia eventi alla `QQuickWindow` e ai widget
nativi. Verifica selezione di un piano dallo storyboard, schede Analisi,
Vista e Modello del ribbon, rotella, rotazione, apertura di Raccordo,
checkbox dell'anteprima, scelta di un bordo e chiusura del pannello.
Le catture confrontano il ribbon visibile e nascosto e la sfocatura di
Raccordo attiva e a zero. La prova copre il picking e i controlli del
dialogo. La conferma della feature e il calcolo dell'anteprima del
raccordo sulla geometria di Ciotola restano da collaudare.

Tre esecuzioni consecutive sulla build finale sono terminate con codice 0.
Il confronto visivo cambia 303.494 pixel nella regione del ribbon e
118.674 nella zona interna del pannello Raccordo. Le preferenze sono
isolate e i file PRT usati sono copie.

Sul display fisico a circa 60 Hz, Quadro RTX 3000, KWin/Wayland, Qt 6.12.1,
2550 da 1.196 corpi e 11.685.567 triangoli, viewport 2298 × 1293 e MSAA 8×.
Confronto con il profilo precedente nello stesso preset, con pannello
standard di prova 400 × 1136 aperto e sfocatura di 35 px. L'input di
benchmark passa per il controller della vista, le presentazioni fisiche
sono registrate da `wp_presentation` sulla superficie figlia Qt Quick.

| Presentazione | Intervallo frame continuo, mediana / p95 | Primo frame dopo 5 s, rotazione / zoom, mediane | RSS a riposo | Picco RAM | VRAM a riposo |
| --- | ---: | ---: | ---: | ---: | ---: |
| QQuickWindow autonoma, UI semplificata | 16,68 / 16,69 ms | 161 / 197 ms | 3,42 GiB | 7,01 GiB | 2,11 GiB |
| QQuickWindow incorporata, ribbon e pannello Qt Widgets | 16,68 / 16,69 ms | 192 / 198 ms | 3,34 GiB | 7,00 GiB | 2,08 GiB |

Nel prototipo ibrido sono state associate 249 presentazioni in rotazione
continua e 242 in zoom. L'intervallo in tabella vale per entrambi i gesti.
Il contatore delle acquisizioni e degli upload di ribbon e pannello resta
a zero dall'inizio degli input fino alla fine del profilo. La scena e la
sfocatura cambiano con la camera mentre la texture dei controlli è riusata.
Le misure sono un campione sullo stesso sistema e non stabiliscono un
calo di memoria dovuto al nuovo layout.

Launcher, sorgenti del ponte temporaneo, copie dei modelli, cattura e log
sono in `/tmp/forgecad-qquick-hybrid.25tjpZ`. La build è collegata agli
oggetti Release esistenti di ForgeCAD. La verifica riguarda una scheda in
Linux/Wayland con Vulkan. Menu popup, cambi fra documenti, anteprime delle
funzioni e backend Metal/D3D richiedono altre prove.

#### Riapertura delle anteprime e GPU indicata nel footer

Il prototipo Qt Quick notificava al footer il contesto iniziale OpenGL/Mesa
Intel creato dai widget prima di attivare la superficie ibrida. La scena
usava già Vulkan sulla Quadro RTX 3000. Il footer della vista ibrida ora
riceve API e nome dell'adattatore dal renderer attivo e aggiorna Qt Widgets
sul thread GUI. L'indicazione CUDA resta riferita alla tessellazione.

La riapertura di una feature invariata conserva il B-rep del risultato.
Raccordi, smussi, estrusioni e rivoluzioni combinate riusano anche lo stile
dell'anteprima locale. Unione e raccordo mostrano la base con la patch.
La sottrazione mostra le facce conservate e la patch nel corpo rifilato.
Il worker estrae la presentazione dal B-rep esistente alla prima necessità.
Nel raccordo può estrarre i triangoli già disponibili per ID topologico,
o tassellare la sola patch quando mancano. Cache a 16 MiB con riferimenti
deboli alle basi e al risultato, chiave verificata anche su qualità e
precisione. Un cambio effettivo di parametri segue il calcolo normale.

Raccordo 47 su copie di `Ciotola.prt`, profilo normale OpenGL Mesa Intel
P630 e profilo ibrido Vulkan Quadro RTX 3000, Wayland. In ciascuna prova
stesso B-rep e base visibile, 8.562 triangoli nella patch e 24 curve U/V.
La prima apertura ha richiesto un worker di visualizzazione, la seconda
ha condiviso gli stessi buffer di patch e griglia senza avviare un worker.
Il confronto con la griglia temporaneamente esclusa cambia 19.177 pixel
in OpenGL e 20.524 in Vulkan. In OpenGL le due coppie di prove si sono
concluse correttamente dopo aver rinviato la preparazione delle mesh fuori
dal paint, come in QRhi. In un tentativo precedente il runner OpenGL era
andato in crash durante il test di acquisizione a freddo.

Regressione `editPreviewReuse` eseguita sul display fisico in un runner
mirato collegato agli oggetti Release. Verificate anche rivoluzione in
unione e in sottrazione, incluse facce conservate, variazioni effettive e
riuso degli altri risultati previsti. App Release standard ricompilata e
verificata in avvio con OpenGL e una copia del modello. Il runner generale
CTest non è stato ricompilato interamente. Sorgenti e prove del prototipo
in `/tmp/forgecad-qquick-hybrid.25tjpZ/riuso-dopo-opengl`.

#### Scelta del renderer di produzione

Valutazione del 1 dicembre 2026. Per il rilascio Linux è preferibile
mantenere OpenGL 3.3 Core. I profili del 2550 sul display a 60 Hz,
con MSAA 8× e pannello sfocato, danno lo stesso p95 di 16,69 ms
durante zoom e rotazione per OpenGL e QQuickWindow ibrida. Dopo cinque
secondi di pausa il primo frame dello zoom arriva in mediana a 163 ms
in OpenGL e 198 ms nell'ibrido. I profili di memoria riportano 1,20 GiB
e 2,08 GiB di VRAM rispettivamente. Le misure riguardano il viewport
sullo stesso sistema e descrivono il comportamento delle implementazioni
provate. Il kernel continua a calcolare le feature C++ per entrambi i
renderer. Il riuso del B-rep e la preparazione delle anteprime hanno
un percorso condiviso.

La motivazione concreta per QRhi è provare Metal su macOS, dove Apple
mantiene OpenGL per compatibilità e ne raccomanda la migrazione. Qt offre
anche Direct3D, con integrazione e collaudo di ForgeCAD su Windows ancora
aperti. Qt Quick è una scelta per finestra e composizione, valutabile
indipendentemente dal backend. La prossima decisione sul renderer si
basa sulla parità delle funzioni e su misure di reattività, memoria e
stabilità sui sistemi interessati. [OpenGL su macOS](https://developer.apple.com/documentation/apple-silicon/porting-your-macos-apps-to-apple-silicon)
[Backend QRhi](https://doc.qt.io/qt-6/qrhi.html)

#### Toolkit e interfaccia nei CAD desktop

Valutazione del 1 dicembre 2026. SOLIDWORKS espone la finestra principale
come handle Windows e documenta l'integrazione con MFC nel FeatureManager.
Il CommandManager e le pagine PropertyManager sono componenti specifici
del CAD. Quella documentazione descrive gli elementi esposti dall'API.
[API finestra principale](https://help.solidworks.com/2024/english/api/sldworksapi/solidworks.interop.sldworks~solidworks.interop.sldworks.iframe~gethwnd.html)
[FeatureManager](https://help.solidworks.com/2024/english/api/sldworksapi/SolidWorks.Interop.sldworks~SolidWorks.Interop.sldworks.IFeatMgrView~GetFeatMgrViewWnd.html)

Gli sviluppatori di Unigraphics documentano il passaggio da Motif su Unix
a uno strato comune per le interfacce native Motif e Windows con V16 nel
2000. Per NX, Siemens documenta il proprio Block Styler per la costruzione
di dialoghi NX, usato anche internamente. PTC espone per Creo Parametric le
User Interface Foundation Classes, una libreria di componenti per dialoghi
con l'aspetto e le convenzioni di Creo. Le fonti distinguono i componenti
del CAD e le interfacce di estensione. Il toolkit interno completo delle
versioni attuali resta indeterminato.
[Storia di Unigraphics](https://doi.org/10.1109/MAHC.2024.3457235)
[Block Styler](https://www.plm.automation.siemens.com/en_gb/Images/4988_tcm642-4564.pdf#page=4)
[Creo UIFC](https://support.ptc.com/help/creo_toolkit/otk_cpp_pma/r13/usascii/creo_toolkit/user_guide/Introduction1.html)

Per ForgeCAD conviene mantenere Qt Widgets come base per finestre,
menu, dock e controlli. Il ribbon, lo storyboard e i pannelli possono
evolvere come componenti propri, indipendenti dalla scelta del renderer
3D. FreeCAD mostra un assetto desktop disponibile su Linux, macOS e
Windows, con Qt per l'interfaccia e Coin3D per la scena.
[Qt Widgets](https://doc.qt.io/qt-6/topics-ui.html)
[Architettura di FreeCAD](https://github.com/FreeCAD/FreeCAD/blob/main/README.md#overview)

#### Proposta per il flusso di modifica

Il redesign riguarda la coerenza tra ribbon, storyboard e pannello di
modifica. ForgeCAD ha già il comando attivo nel ribbon, il cursore della
storia, i comandi di conferma e annullamento e le anteprime riusabili.
La proposta è conservare posizioni prevedibili per gli strumenti più
usati, mostrare la feature in modifica e i riferimenti coinvolti nello
storyboard, e uniformare la posizione dei controlli, lo stato della
selezione, l'anteprima e gli errori nei pannelli delle diverse funzioni.
Il cursore Inserisci qui rappresenta il punto della storia e resta
riconoscibile accanto alla riga della feature in modifica.

Caso guida su Ciotola. Un clic seleziona Raccordo 47 e ne mostra la
geometria. Il doppio clic apre i parametri e sincronizza il comando nel
ribbon. Stato della preview, riferimenti da correggere, Conferma e
Annulla hanno posizioni comuni a Raccordo, Estrusione e Loft. La modifica
di un valore avvia il lavoro necessario e mantiene visibile lo stato
corrente. Questa è una proposta di usabilità da verificare su un flusso
concreto con i controlli Qt Widgets e il viewport già disponibili.

#### Conferma di Raccordo nel viewport OpenGL

Lo sviluppo Vulkan è in pausa. Il primo intervento sul flusso di modifica
agisce sul percorso condiviso di conferma delle feature. Se l'anteprima
è pronta, viene promosso il suo B-rep. Se è ancora accodata, Conferma
avvia il job subito. La sola pubblicazione di una mesh nella vista
conserva il contesto dell'anteprima. Dopo un'anteprima locale la mesh
completa viene preparata per gli stadi visibili dopo la rigenerazione.
Il messaggio di avanzamento indica quali lavorazioni vengono aggiornate.

Prova del 1 dicembre 2026 con build Release, Qt Widgets e OpenGL Mesa
Intel P630 su Wayland. Il runner ha aperto una copia di `Ciotola.prt` nel
flusso normale del documento, modificato Raccordo 47 da 2,00 a 2,05 mm e
cliccato Conferma con l'anteprima pronta. Tempi dal clic, con un campione
per versione.

| Evento | Prima | Dopo |
| --- | ---: | ---: |
| Pannello di modifica nascosto | 1 ms | 0 ms |
| Visibile l'avanzamento della rigenerazione | 611 ms | 212 ms |
| Modello aggiornato disegnato | 15,82 s | 15,62 s |
| Triangoli della mesh intermedia di Raccordo 47 | 81.016 | 0 |
| Triangoli della mesh finale | 183.880 | 183.880 |

Il B-rep dell'anteprima di Raccordo 47 è stato riusato in entrambe le
misure. La maggior parte del tempo è la rigenerazione dei raccordi 48–52,
con circa 10,7 s nel solo Raccordo 51 e circa 0,8 s per preparare la mesh
finale. Il clic immediato ha avviato il job d'anteprima in 2 ms, rispetto
ai 117 ms del caso con il ritardo attivo. Confermare a raggio invariato
ha chiuso il pannello al clic e conservato il modello esistente.

Verificati in OpenGL il riuso della stessa geometria anche se la mesh
viene pubblicata mentre Conferma attende il worker, l'errore geometrico
che riapre il pannello, Undo/Redo, il rollback e la mesh solo dello stadio
visibile. Passano anche i 138 controlli di modifica Smusso e il percorso
di riapertura delle anteprime, comprese unione e sottrazione.

#### Profilo del Raccordo 51 e riscontro storico

Prova del 1 dicembre su copia di `Ciotola.prt` con la storia tutta
attiva. La variazione di Raccordo 47 da 2,00 a 2,05 mm rigenera in
sequenza i raccordi 48–52. Raccordo 51 ha raggio 1,00 mm e lavora su
24 spigoli B-spline, tutti fra la stessa faccia piana e un fianco B-spline.
Nel log del viewport OpenGL la sua costruzione passa da 10,55 s prima
della correzione della conferma a 10,72 s dopo, con 0 ms di tassellazione
attribuita a questo stadio. Nella riproduzione senza viewport la singola
costruzione dura 10,57 s dopo il cambio del Raccordo 47 e 10,99 s se si
forza sul corpo originale di Raccordo 50 letto dalla cache del documento.

Il campionamento dello stack durante la costruzione senza viewport ha
raccolto 1.310 campioni del thread chiamante. Il 70,9% cade nella
costruzione delle curve dei giunti d'angolo tra i tratti del raccordo.
Quando un intervallo ha già raggiunto la dimensione minima e la
continuazione locale fallisce o la cubica supera lo scarto di fit,
il kernel proietta tre punti su entrambe le superfici. La ricerca
globale visita e suddivide le celle B-spline. I contatori, aggiunti
in una copia temporanea, misurano 24 giunti, 21.397 intervalli di questo
tipo e **128.382 proiezioni**. Le proiezioni da sole occupano 6,86 s
nella prova isolata del kernel attuale.
[Tracciamento delle mitre](../kernel/fk_blend_mitre.cpp#L395)
e [proiezione B-spline](../kernel/fk_surface_algo.cpp#L488).

Nella revisione `7de866c` del 26 novembre, precedente al viewport
Vulkan, coincidono il corpo del ramo di conferma che innesca la
rigenerazione, la propagazione delle dipendenze e il calcolo dei gruppi
di lavorazioni. Le proiezioni del ripiego sono nel sorgente dall'8
novembre (`a388270`).

Confronto fra i due kernel Release isolati. Ogni coppia riceve lo stesso
B-rep serializzato di Raccordo 50, gli stessi ID degli spigoli, il raggio
di 1 mm e la precisione del documento di 1e-7 mm. La misura parte dopo la
lettura del B-rep e rileva un campione per configurazione. Il confronto
tra revisioni riguarda il solo kernel con le cache geometriche fredde.

| Ingresso di Raccordo 51 | Kernel 26/11 | Kernel attuale |
| --- | ---: | ---: |
| Raccordo 50 dopo il cambio di 47 | 13,13 s | 12,95 s |
| Raccordo 50 letto dal documento originale | 13,31 s | 13,23 s |

Entrambi i kernel terminano con 110 facce, 255 spigoli e 157 vertici nei
due casi. Con l'ingresso modificato, i contatori danno lo stesso numero
di proiezioni in ciascuno dei 24 giunti sulle due revisioni. Nel kernel
storico le proiezioni costano 7,07 s nella prova strumentata.
La ricostruzione e il suo costo principale precedevano le modifiche
recenti alla conferma. La build completa del 26 novembre è stata
confrontata a sorgente per la storyboard, mentre la misura storica
esegue il kernel isolato.

#### Flusso comune dei pannelli di lavorazione

I pannelli di modellazione e schizzo condividono il percorso di conferma,
anche quando il comando parte dalla storyboard. Il footer resta accessibile
mentre scorrono i parametri. Stato dell'anteprima, errore e azioni sono
vicini, con spazio dedicato agli errori lunghi. Gli strumenti di selezione
e le verifiche di geometria restano propri di ciascun comando.

Conferma dal pannello o dal ribbon chiama la stessa funzione. Durante
l'applicazione il pannello si nasconde, il documento resta protetto da
altri comandi e il ribbon indica «In corso…». Se la funzione fallisce
si riaprono gli stessi controlli con l'errore nel footer e si può riprovare.
La chiusura definitiva termina l'anteprima e rilascia il contesto.
Il dialogo modale di Smusso senza selezione nella vista passa dallo
stesso gestore di validazione ed errori e conserva il ciclo modale Qt.

La verifica su Wayland e OpenGL copre Estrusione e Loft, conferma sia dal
pannello sia dal ribbon, conservazione dell'anteprima, riapertura con errore,
blocco della doppia conferma, Annulla e Undo. Passano anche la riapertura
delle anteprime e le regressioni di selezione, diagnostica e Raccordo.
La prova di Smusso con valori scritti e tasto Tab passa 138 controlli in Qt
offscreen. Le simulazioni nella finestra modale indipendente riproducono gli
stessi fallimenti nelle build precedente e aggiornata su Wayland e X11.

Su una copia di `Ciotola.prt`, il Raccordo 47 passa da 2,00 a 2,05 mm
riusando il B-rep dell'anteprima. Il risultato finale ha 183.880 triangoli
e un framebuffer OpenGL acquisito correttamente. In questa sessione il
runner ha dovuto acquisire esplicitamente il framebuffer. L'attesa di un
aggiornamento spontaneo aveva raggiunto il timeout anche con la build
precedente.

#### Proiezioni dei giunti in parallelo

Il tracciamento dei giunti conserva la continuazione di Newton, gli stessi
intervalli e gli stessi tre campioni sulle due superfici. Le proiezioni di
ripiego, indipendenti fra loro, vengono eseguite in lotti da 32 campioni da
un massimo di otto worker. Il massimo degli scarti viene ridotto dopo il
calcolo. Il gestore dei worker conserva precisione e cancellazione e
l'esecuzione rimane seriale all'interno di un lavoro già parallelo.
I budget geometrici e il percorso di certificazione ISO sono invariati.

Prova su copia di `Ciotola.prt` con Qt Widgets e OpenGL su Wayland e CPU
Intel Xeon W-10885M. La storia è tutta attiva e si porta il Raccordo 47
da 2,00 a 2,05 mm. Un campione per build con anteprima già pronta.

| Misura | Prima | Dopo |
| --- | ---: | ---: |
| Costruzione del Raccordo 51 | 10,14 s | 4,37 s |
| Da Conferma all'accettazione del pannello | 14,86 s | 9,08 s |

I B-rep serializzati dei raccordi 51 e 52 coincidono byte per byte.
Il risultato visibile conserva 183.880 triangoli. Nel confronto isolato
in cui si parte dallo stesso Raccordo 50 modificato, a cache fredde, la
costruzione passa da 12,80 s a circa 7,02 s con otto worker. Usando il
Raccordo 50 originale salvato nel documento, il kernel Release passa da
12,68 s a 6,96 s e anche in questo caso il B-rep serializzato coincide.
Passano le otto suite CTest mirate, compresa la nuova prova che confronta
curva e scarto nel percorso parallelo e in quello seriale annidato.

#### Verifica dei bordi del Raccordo 52

Su una copia di `Ciotola.prt`, con Qt Widgets e OpenGL su Wayland e CPU
Intel Xeon W-10885M, si modifica il Raccordo 47 da 2,00 a 2,05 mm e si
conferma con l’anteprima già pronta. Le due build Release differiscono
solo per il calcolo parallelo degli scarti dei bordi. Tre esecuzioni
intercalate per build, con mediana indipendente per riga.

| Passaggio dopo Conferma | Prima | Dopo |
| --- | ---: | ---: |
| Raccordo 48 | 0,46 s | 0,27 s |
| Raccordo 49 | 1,02 s | 1,02 s |
| Raccordo 50 | 0,95 s | 0,64 s |
| Raccordo 51 | 4,54 s | 3,95 s |
| Raccordo 52 | 1,59 s | 1,03 s |
| Tassellazione finale | 0,82 s | 0,82 s |
| Altro tempo residuo | 8 ms | 8 ms |
| Da Conferma all’accettazione del pannello | 9,35 s | 7,75 s |

Isolando il Raccordo 52, 76 campioni su 186 dello stack del thread
chiamante cadono nelle proiezioni usate per misurare lo scarto fra bordi
e superfici. Il kernel esegue le stesse proiezioni su un corpo in sola
lettura, una verifica per bordo e fino a otto thread a partire da 64
bordi da verificare. Applica poi gli scarti in sequenza prima di
completare le SP-curve. Restano gli stessi campioni, limiti geometrici
ed esclusioni dei bordi già certificati.

I B-rep serializzati dei raccordi 51 e 52 coincidono byte per byte nel
confronto accoppiato. Tutte le conferme riusano l’anteprima del Raccordo
47 e mostrano un risultato da 183.880 triangoli. L’intervallo osservato
per la conferma passa da 9,33–9,56 s a 7,71–8,31 s.
Build Release aggiornata, otto suite CTest mirate passate e mappa
architetturale rigenerata e verificata.

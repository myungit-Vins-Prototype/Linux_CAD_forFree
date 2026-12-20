# Proiezioni e primo impatto adattivi

Intervento del 20 dicembre 2026 su ForgeCAD a partire da `5fba53e`. Riferimenti nel pacchetto di studio del 19 dicembre, `ForgeCAD_studio_rappresentazioni_adattive.md`, `ForgeCAD_prove/Proiezioni_AB.cpp`, `ForgeCAD_selettore_BVH/LEGGIMI.md` e la variante successiva `kit/selettore/Misura_leggero.cpp`.

## Rappresentazione durante la proiezione

La B-rep e la genealogia restano uniche. La scelta riguarda i dati temporanei che permettono di trovare la prima faccia incontrata. Si applica il criterio delle rappresentazioni compatte di Redis in tre punti.

- Il singolo raggio mantiene fino a otto candidati locali. Dal nono usa un vettore privato. La chiave composta da distanza di ingresso e posizione originale nell’indice conserva il precedente ordine stabile, anche per facce coincidenti.
- `projectCurves` e `projectedProfileCut` condividono un solo `RayFaceIndex` per corpo e per operazione, anche tra worker. `projectCurve` costruisce un indice locale. L’indice riserva il numero di facce effettivo. Il corpo e l’indice devono vivere immutati fino al termine dei worker.
- `RayBatch` può affiancare un BVH all’indice. Le due rappresentazioni alimentano la stessa intersezione e classificazione esatta in `fk_ray_batch.cpp`. Chi usa `firstRayHit` direttamente continua con una scansione. Non viene conservata una cache tra operazioni, modifiche del corpo o Undo.

## Criterio di scelta

`ProjectionOptions::rays.filter` accetta `RayFilter::Linear`, `RayFilter::Bvh` e `RayFilter::Automatic` (predefinito). La modalità BVH forzata rispetta comunque il budget. Il selettore leggero conta i candidati durante il filtro già eseguito. Evita la doppia scansione di calibrazione del primo prototipo.

1. Il preventivo conta almeno 17 raggi per curva, calcolati dal campionamento delle ancore. Per meno di 64 facce o 35 raggi previsti il percorso automatico resta lineare.
2. I raggi fuori dal box globale o dalla finestra non alimentano i punteggi. Dopo tre raggi utili con meno del 20% di candidati, il raggio utile successivo può costruire l’albero se restano almeno 32 richieste previste, inclusa quella corrente.
3. Per ciascuno dei dodici gruppi dati da asse dominante, verso e presenza della finestra, il punteggio è limitato tra −2 e +2. Sotto il 20% sale, sopra il 25% scende. Con albero pronto, un punteggio non negativo usa il BVH. Altrimenti si scansiona l’indice. L’ordine di apprendimento può dipendere dalla pianificazione dei thread.
4. Un solo worker pubblica l’albero immutabile. Gli altri nel frattempo possono procedere in lineare. La classificazione finale, le tolleranze e gli identificatori sono indipendenti dal filtro. I contatori di diagnostica si attivano con `collectStatistics` e sono leggibili con `statistics()`.

## Memoria e limiti

Il limite dell’albero è 16 MiB per operazione, configurabile con `maxTreeBytes`. Zero disabilita l’albero. Il totale prenotato per gli alberi attivi è limitato a 64 MiB. Quando l’applicazione fornisce `availableMemoryBytes`, una nuova prenotazione limita il totale anche a 1/64 della RAM disponibile stimata alla costruzione. Una stima nulla indica dato indisponibile. Questi limiti iniziali sono parametri prudenziali da rivalutare con altri carichi.

L’albero dispone di due array, box e posizioni a 32 bit. Se necessario dimezza le foglie finché la capacità passa da 8 a un massimo di 64 facce per foglia. Se lo spazio è insufficiente, i box non sono validi o l’allocazione opzionale fallisce, resta la scansione. L’annullamento propaga l’eccezione e libera la prenotazione. Gli alberi già pubblicati vivono fino alla fine del lotto.

Il conteggio riguarda solo i due array opzionali. Sono esclusi indice lineare, candidati, allocatore, stack, geometria e grafica. Non è un limite RSS di processo. La prima fase lasciava separati contorni delle facce e riuso del classificatore. L’estensione descritta in fondo aggiunge entrambi con un budget distinto per i classificatori.

## Riproduzione

Dalla radice con una configurazione Release e test abilitati si può eseguire il gruppo indipendente.

```sh
cmake --build forgecad-release --target forgekernel_ray_batch_tests
ctest --test-dir forgecad-release --output-on-failure -R '^forgekernel_ray_batch_tests$'
```

Le prove in memoria coprono lotti brevi, cambi di direzione, finestre, parità, indici invertiti, 9.600 facce con limiti diversi, prenotazioni sovrapposte, annullamento, pubblicazione concorrente e proiezione su griglia e cilindri. La suite estesa richiede anche il target `forgecad_ribbon_preview`, escluso dalla build predefinita. Il controllo OpenGL richiede una piattaforma Qt in grado di creare il contesto.

## Verifica della prima fase Linux Release del 20 dicembre

Le tre ottimizzazioni indipendenti riguardano il filtro di corde UV in `fk_tessellate.cpp`, l’accesso diretto ai poli e pesi e la molteplicità dei nodi via `equal_range` in `fk_bspline_surface.cpp`. Le otto combinazioni delle patch sono applicabili e reversibili a partire da `5fba53e`. La Release finale conserva le firme su Piastra e girante rigenerate e coincide con la base su 108.800 valutazioni B-spline e 256 liste di linee di nodo.

Dopo l’integrazione del selettore, CTest ha superato 276 prove su 277. L’unico skip offscreen, `forgecad_overlay_uniform_tests`, è passato separatamente su Wayland. Il runner generale del kernel ha eseguito 615/615 controlli. Dopo avere esplicitato il puntatore a `availableMemoryBytes` per la mappa, gli oggetti compilati di `cad_forge.cpp` sono identici e l’impronta dei sorgenti incorporata negli eseguibili è cambiata. Ripetuti 145/145 test degli eseguibili ricollegati. I test dei poli ora cercano `functionCommitButtons`, quello della riparazione termina la scelta dei bordi prima di verificare l’anteprima. Le sei prove del selettore sono passate anche in 32 ripetizioni e con ASan, UBSan e LeakSanitizer sui moduli interessati.

Il campione esterno `Applicatore.prt` è cambiato durante le prove. La copia iniziale (13 lavorazioni, SHA-256 `d4f85a89…`) fallisce nel runner generale all’indice 10, Raccordo 8, anche sulla base. La versione successiva (11 lavorazioni, `5c070d74…`) passa su entrambe. Per ogni versione coincidono le firme di corpi e mesh tra base e Release. La suite finale usa la seconda versione. Il difetto della prima rimane aperto.

Misure indicative con i programmi dello studio adattati al kernel. Su AP0730-REV00, primo corpo STEP con 336 facce, 32 curve e un thread, mediane di nove rotazioni di `projectCurves` pari a 172,16 ms per un indice a curva, 17,80 ms per l’indice condiviso lineare e 17,84 ms in automatico. Sullo stesso corpo di prova sintetico a pila da 384 facce la direzione Z resta lineare e X passa al BVH. Su 5.964 raggi in dodici scenari stesso esito e, per ogni impatto, stesso ID e parametro bit per bit rispetto a `firstRayHit` di riferimento.

Su 9.600 facce, 128 curve e quattro thread, la mediana dei picchi RSS di tre processi per variante scende da 88,79 MiB a 23,66 MiB. Il merito principale è dell’indice condiviso. Con limite di 96 KiB la sonda sullo stesso corpo passa da 234.960 a 87.504 byte di albero. In dieci prove di dodici lotti contemporanei, 35 MiB simulati di memoria disponibile consentono 560 KiB totali. Due alberi normali, uno compatto e nove scansioni occupano complessivamente 557.424 byte di alberi con rilascio integrale. I tempi dipendono dal carico, le curve singole e i lotti corti possono peggiorare. Queste misure non stimano la memoria totale di una sessione CAD.

## Estensione ai contorni permanenti e ai classificatori

La base di confronto di questo intervento è il checkout del 20 dicembre con le tre ottimizzazioni e il primo selettore già attivi. Il riferimento sperimentale è nelle sezioni 3, 4 e 6 di `ForgeCAD_studio_rappresentazioni_adattive.md` e nelle prove `LocalLoops` e `Reuse` di `ForgeCAD_prove/ForgeCAD_adattivo.cpp`.

### Contorni della faccia

`Face::loops` usa ora `FaceLoops`. Zero o un ID non richiedono memoria esterna. Al secondo inserimento si passa a un array contiguo di tutti gli ID. La capacità cresce geometricamente. Con un solo contorno residuo si torna al record locale. Le copie ricreano gli ID in ordine in memoria indipendente e condividono la geometria come prima. L’uguaglianza confronta posizione e valore degli ID, anche per la verifica di incidenza degli assiemi. Le entità cancellate conservano gli indici nelle tabelle del corpo.

Il tipo C++ della lista e la dimensione di `Face` cambiano. Tutti i moduli che usano il kernel devono essere ricompilati insieme. Il flusso di `fk_body_io.cpp` conserva la quantità e gli ID ordinati. Nessun campo di capacità o puntatore finisce nel file. La verifica del proprietario in `fk_body_check.cpp` usa l’intervallo di ID senza conversioni a vettore.

### Riuso all’interno dell’operazione

`RayBatch::classify` è il percorso comune per il primo impatto di un lotto e le continuazioni delle proiezioni. L’API libera `firstRayHit` resta un riferimento diretto. La cache appartiene a un’operazione sul corpo immutabile. È valida per la coppia tolleranza e precisione del primo utilizzo. Altri profili usano la classificazione diretta. La fine del lotto distrugge la cache, senza condivisione fra revisioni o tra corpi.

Il prototipo dello studio preparava una faccia al terzo utilizzo. Registrare ogni ID al primo incontro penalizzava i raggi dispersi nelle prove multithread. La versione integrata usa 61 contatori atomici con ID e frequenza. Una collisione può ritardare la promozione. La ricerca del classificatore usa sempre l’ID completo. La soglia ordinaria è tre, elevata a sei per i piani con un contorno quando il lotto prevede meno di due raggi per faccia. Questa è una scelta empirica. Prima della soglia non si inseriscono voci in tabella.

Un solo worker prepara la faccia fuori dalla sezione critica. Gli altri procedono in diretta mentre il classificatore è in costruzione. Una volta pubblicato rimane immutabile. Geometria non preparabile e indisponibilità di memoria attivano il percorso diretto. L’annullamento viene propagato. La cache conserva il classificatore e i dati dei bordi, mai gli esiti di punti precedenti.

### Memoria dei classificatori

`RayBatchOptions::maxClassifierBytes` vale 4 MiB per operazione. Zero disattiva il riuso e lascia invariata la scelta del BVH. La risorsa C++17 PMR prenota prima dell’allocazione i byte dei nodi di tabella, del blocco condiviso di ogni classificatore e dei contenitori di `PreparedFace`. Impone anche un massimo di 32 MiB complessivi, ulteriormente limitato a 1/128 della RAM disponibile quando stimabile. La stima viene acquisita una volta per lotto, insieme al BVH. Se una prenotazione fallisce resta valido il calcolo diretto. Gli alberi mantengono il proprio budget separato.

Le statistiche aggiunte sono `classifiers`, `classifierHits` e `classifierBytes`. Il conteggio dei riusi richiede `collectStatistics` e non comprende la chiamata che costruisce il classificatore. `reservedClassifierBytes()` espone il totale PMR attivo. I limiti escludono il gestore e la tabella fissa dei contatori, i temporanei di geometria, il costo interno dell’allocatore e gli altri dati di ForgeCAD.

Il gruppo indipendente `forgekernel_adaptive_faces_tests` copre mutazioni contro un vettore di riferimento, confronto ordinato, trasferimento e copia, operatori di Eulero, snapshot, I/O, soglie, tolleranza, precisione, budget, concorrenza e annullamento. Le prove `forgekernel_ray_batch_tests` confrontano anche le proiezioni con e senza riuso.

### Misure e verifiche dopo l’estensione

Linux Release, tre rotazioni in processi distinti con nove serie temporali per caso. Controllo sul primo corpo STEP AP0730 da 336 facce e 346 contorni. `sizeof(Face)` da 56 a 48 byte, sei liste esterne invece di 336, copia dell’intero corpo da 345 a 15 allocazioni e da 178.564 a 174.556 byte. Il tempo di copia e distruzione scende da 54,83 a 44,48 µs. Con 223 copie vive il picco RSS mediano passa da 50,73 a 48,19 MiB.

Con la piastra sintetica da 256 fori, 165,46 → 74,22 µs per raggio a un thread e 45,47 → 21,67 µs a quattro. Nel secondo caso il picco RSS sale da 9,00 a 9,62 MiB. Il classificatore usa 397.824 byte PMR complessivi sul lotto. La griglia da 384 facce a un thread peggiora del 6,8% e non crea classificatori. Cambiare l’organizzazione degli indici non garantisce guadagni su carichi dispersi.

I 14 corpi generati prima e dopo sono identici bit per bit. Tutte le 28 serie di raggi a uno e quattro thread conservano esito, faccia e parametro. Nella lettura incrociata vecchio e nuovo lettore generano riscritture identiche tra loro. Sul solo STEP entrambi differiscono dall’ingresso in 13 byte, comportamento già presente sulla base. Le 20 rigenerazioni CPU di Piastra.prt e girante.prt danno le stesse firme di corpi e mesh. Le mediane dell’apertura cambiano rispettivamente di +1,1% e −2,3%, con circa −2,5 MiB e +1 MiB di picco RSS mediano.

Le sette nuove prove sono state ripetute 32 volte. Le 13 dei due gruppi sono passate anche con ASan, UBSan e LeakSanitizer sui moduli interessati. Il resto della libreria era in Release.

La compilazione completa Linux Release di ForgeCAD, dei test e della ribbon preview è riuscita. CTest ha completato la sessione in 732,02 secondi con 277 prove superate, zero errori e una prova OpenGL saltata in modalità offscreen. La stessa prova è passata su Wayland senza errori GL. Il gruppo generale del kernel ha superato 615 prove interne su 615. Questi controlli comprendono le regressioni di viewport, Undo/Redo, assiemi e persistenza. Le impronte dei tre modelli esterni controllati sono rimaste invariate.

# Stabilità del kernel e ottimizzazioni adattive

23 dicembre 2026. Prima della revisione è stato pubblicato `14a0db6` su `origin/main`. Il confronto usa anche `5fba53e`, precedente a `bda227c`. Con “Redis” si intende qui il modello adattivo interno di rappresentazioni e cache, senza un servizio Redis esterno.

## Punto di partenza

23/12 [Bottle2](bottle2-deformazione.md) R5 e [Spessore](bottle2-spessore.md) 23,812→1,816 s. Deforma F0 49 solidi ±lamina, conteggio per regione, fit periodico, piano differito. App e runner Linux, Undo/Redo 31CT/638 kernel OK. Altri due SIGABRT R1 su 32 facce+4 bordi. Quadratura riprodotta anche prima del modello Redis con kernel 5fba53e su stessa B-rep. fk_profile parametro locale, fk_classify box conservativo, test_curve_algo. R1 36/49 con riapertura OK, variante con lamina rifiutata. Release 639/639. 16CT+1 timeout sotto carico passato solo 33,15 s. Indice e generate_architecture, mappa 979/14663 e diff OK.

## Verifica del 24 dicembre 2026

Confronto fra `5fba53e` e `14a0db6` con AddressSanitizer, UndefinedBehaviorSanitizer e ThreadSanitizer su macOS arm64. ThreadSanitizer, su una prova dedicata al copy-on-write e nove suite, non ha segnalato corse. Non sono emersi errori introdotti dal modello adattivo.

### Lettura oltre l'ultimo polo

`Fitter::refine` in `fk_pcurve.cpp` può ricevere due nodi con lo stesso parametro quando gli originali distano un ulp. L'Hermite sul tratto nullo vale 0/0 e il parametro NaN fa restituire a `findSpan` un indice oltre l'ultimo polo. AddressSanitizer lo mostra nel raccordo R3 di `BlendRegeneratedLoftOffsetCaps`. Il difetto è presente anche in `5fba53e`.

- Il tratto nullo viene accettato senza valutarlo. Il doppione era già eliminato alla fine del fit. B-rep identica al bit a R1 e R3 nella prova su copia.
- `findSpan` e `findSpanLeft` restituiscono un tratto valido anche per NaN. Curve e superfici producono quindi un risultato NaN, che i controlli esistenti riconoscono. Nessuna tolleranza è cambiata.

La lettura errata può causare un arresto casuale, ma non è collegata ai SIGABRT osservati su Linux.

### Errori durante la preparazione delle mesh

Un'eccezione della tassellazione usciva da `ensureBodyDisplays` e, da un evento Qt, chiudeva l'applicazione. `tessellateForScene` la registra ora in `BodyDisplay::failure`. Gli altri corpi vengono pubblicati, il B-rep e lo stato della lavorazione restano invariati. Se il corpo aveva già una mesh a un'altra qualità, quella resta in vista. L'annullamento continua a propagarsi. Le anteprime mantengono la propria gestione.

Le facce non triangolate sono contate in `BodyDisplay::failedFaces`. Mesh mancanti o incomplete producono un avviso nella vista e un segnale sul corpo nell'albero. Non vengono salvate nella cache del PRT, quindi si ricalcolano alla riapertura.

`ForgeCad::Application::notify` intercetta le altre eccezioni che escono da un evento. **Limite:** con Qt 6.12 di Homebrew un'eccezione non può attraversare i frame di Qt e `notify` non la riceve. Il test lo rileva e risulta saltato. L'efficacia su Linux e Windows va verificata.

### Lettura dei numeri STEP

La libc++ di macOS modifica il valore di `std::from_chars` anche fuori intervallo. `parseReal` scrive il risultato soltanto dopo il successo.

### Prove

Release macOS arm64 con Qt 6.12, build dell'app e dei runner riuscita.

- `forgekernel_tests` 639/639, compreso `StepNumbersRespectBufferAndRange`, prima fallito su Mac.
- Altri 279 CTest: 273 superati, 3 saltati (CUDA, uniform OpenGL, `notify`), 3 falliti. `forgecad_view_tests` e `forgecad_mouse_snapshot_tests` richiedono documenti di esempio assenti su questo Mac. `forgecad_drawing_multisheet_tests` si ferma sulla migrazione della cache alla versione 15. I tre falliscono allo stesso punto anche compilando `a5d56af`.
- `forgekernel_blend_profile_tests` ha superato il limite di tempo una volta, con mappa e compilazione attive. Da solo passa tre volte su tre in 22 s.
- ASan e UBSan con arresto alla prima segnalazione: 713/713 processi del kernel.
- Nuovi test: `forgekernel_parameter_validation_tests` (i tre casi falliscono sul codice precedente), `forgecad_display_failure_tests` (errore, timer, raffinamento, annullamento, faccia mancante), `forgecad_application_guard_tests`.
- `forgecad_lazy_mesh_tests` richiedeva la propagazione dell'errore di una mesh. Ora verifica che resti sul corpo. L'attesa sull'annullamento è invariata.
- `forgecad_drawing_templates_tests` su Mac passava solo alla prima esecuzione, perché conservava un predefinito in una cartella di preferenze. Ora parte pulito.

Non provati Linux, Windows, Bottle2 e l'interfaccia su schermo reale.

## Seconda analisi del 24 dicembre 2026, Linux

Punto di partenza `c8c16cb`. Lettura del codice, AddressSanitizer e UndefinedBehaviorSanitizer su kernel e app con clang, e dati alterati a caso in memoria per STEP, IGES, B-rep binario e `.prt`. Nessun file di esempio aggiunto.

### Mesh con bordi corrotti

Un B-rep letto da file può avere SP-curve, raggi o poli fuori scala. La tassellazione non terminava o esauriva la RAM, e una mesh bloccata ferma l'apertura del documento.

- `cutRing` e `crossingChords` visitavano ogni periodo attraversato, anche a miliardi, con indici oltre gli `int`. Un tratto che supera 64 periodi viene rifiutato. La faccia risulta mancante e segnalata, le altre restano.
- `separateCrossingChords` poteva raddoppiare i campioni per dodici giri. In un caso 42.374 campioni portavano a oltre 19 GB. Ora i campioni aggiunti e le coppie confrontate hanno un tetto.
- La divisione dei contorni che si toccano era ricorsiva e teneva viva una copia del poligono per ogni contatto. Usa una pila esplicita, nello stesso ordine. Lo stesso caso termina in 3,7 s con 42 MB.
- Un bordo oltre 2^18 campioni viene campionato con al massimo 2^12 corde per tratto, solo per la mesh. `sampleCurve`, usata dalle tavole, restituisce un errore come già faceva il chiamante oltre 200.000 campioni.
- `quadrantBreakpoints` rifiuta intervalli di oltre un milione di quarti di giro, prima allocati per intero.

Le tolleranze non cambiano. Mesh identiche al bit rispetto a `c8c16cb` su 21 combinazioni di corpo e finezza e su 191 corpi alterati che la versione precedente completava.

La ricerca dei contatti confrontava tutte le coppie di punti del contorno. Ora ordina i punti. Facce piane con circa 8.000 punti per contorno: 344→245, 313→256 e 894→659 ms. Le mesh ordinarie non cambiano tempo in modo misurabile.

### STEP e IGES

- Spigoli dei `POLY_LOOP` indicizzati con `primo*100003+secondo` in un `int`: con numeri di istanza alti due spigoli diversi potevano coincidere e la topologia risultava errata. Ora la chiave è la coppia.
- Rappresentazioni collegate nei due versi, assiemi e mappe ciclici: visita esponenziale o infinita. Ogni istanza si visita una volta. Sparisce anche il suffisso " (1)" aggiunto senza motivo ai nomi.
- Unità STEP scritte come istanza complessa lette correttamente. Etichette mal codificate e colori errati non impediscono più la lettura del corpo.
- IGES: lunghezze Hollerith limitate ai dati, limite alle curve composte ricorsive, indici di vertici e bordi controllati. Le unità indicate per nome (flag 3) mantengono la scala del modello.

### App e documenti

- `FunctionDialogPanel::event` leggeva `compact_` prima della sua inizializzazione, perché il timer membro invia già un evento al padre. Il membro è ora dichiarato prima. Era l'unica segnalazione nel codice dell'app sui 201 test eseguiti con i sanitizer.
- Il tipo dei colori letti da un documento viene controllato prima della conversione in `QColor::Spec`.
- 18.253 documenti alterati letti e riscritti e altri 1.859 anche ricostruiti: nessun blocco e nessun errore di memoria.

### Test e CI

- `tools/run_sanitizer_tests.py` esegue i casi in parallelo, ma quattro test STEP usavano lo stesso file temporaneo. Ora il nome è unico.
- LeakSanitizer, attivo solo su Linux, segnalava 8 byte di OpenCASCADE. Soppressione limitata a quella funzione in `cmake/lsan-suppressions.txt`.
- L'allocatore del runner non definiva la variante `nothrow`.
- `forgecad_drawing_multisheet_tests`, già fallito su Mac, non rivelava un errore della lettura. La fixture v15 cambiava solo il numero di versione di una cache 26, che contiene stadi differiti. Ora scrive record completi e la migrazione selettiva è verificata. Anche `forgecad_mouse_snapshot_tests` ammette gli stadi differiti e controlla geometria e mesh di quelli residenti.
- Nove nuovi test in memoria per STEP, IGES, SP-curve illimitate e bordi fuori scala, più il controllo sui colori dei documenti.

### Prove

- Release Linux di app e runner compilata. 279 di 282 CTest al primo passaggio, compresa l'intera `forgekernel_tests`. Un test saltato e due falliti per attese superate. Corretti, entrambi passano.
- Kernel sotto sanitizer: 713 di 715 processi, con i due casi OpenCASCADE descritti sopra, ora superati.
- App sotto sanitizer: 201 test. Dopo la correzione, i 49 che erano falliti sono stati ripetuti e 48 passano senza segnalazioni. `forgecad_view_tests` richiede in quella build documenti di esempio non presenti. In Release passa.
- Dati alterati: 12 processi da 50–55 s prima e 7 dopo le correzioni. Due casi superano 30 s solo sotto sanitizer e durano meno di 2 s in Release.
- clang-tidy su kernel, `cad_*` e vista. Le segnalazioni di memoria, puntatori nulli e uso dopo spostamento sono state controllate e risultano false.
- `Application::notify` intercetta le eccezioni su Linux con Qt 6.12, limite aperto su Mac.

Non provati: Windows, macOS, ThreadSanitizer sulle modifiche, interfaccia su schermo reale e CI remota.

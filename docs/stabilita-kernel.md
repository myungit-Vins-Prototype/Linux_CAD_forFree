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

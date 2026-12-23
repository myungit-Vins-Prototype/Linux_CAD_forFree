# Ricostruzione di exhaustMainfold.prt

Il riferimento del 22 dicembre 2026 include già gli interventi sulle [sweep](velocita-sweep.md) e sui [raccordi 38 e 39](velocita-raccordi.md). La misura forza la rigenerazione in memoria di tutta la storia. Il documento originale resta invariato.

Le quattro funzioni più lente erano il Raccordo 43, il Raccordo 37, la Filettatura 1 e il Raccordo 45. La mesh visibile finale richiedeva circa 0,14 secondi. Il profilo ha individuato costi comuni alle booleane e alla ricostruzione della genealogia.

## Metodo

La misura precedente di 18,118 s comprendeva 0,261 s di lettura della versione con cache. La versione disponibile in questa prova pesa 10.591 byte, con 54 lavorazioni e 20 schizzi, senza cache dei corpi o della mesh. Il confronto usa una copia identica per i due eseguibili Release x86-64 dello stesso computer, con CPU Xeon W-10885M. L’impronta SHA-256 della copia è `0c09da13833bf7a404e5bebd756abc35aa88e70c2d8d3baa6bcac843e4ae4f90`.

```sh
QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1 \
  forgecad-release/forgecad_view_tests --document-mesh-benchmark "$FILE" --rebuild
```

Il runner legge, rigenera e prepara la mesh visibile. I dati per funzione indicano il solo tempo di costruzione. Con lavorazioni indipendenti in parallelo i tempi per funzione possono sovrapporsi. Le prove misurano il ricalcolo completo, senza valutare la fluidità della vista o l’apertura con cache.

## Risultati Release

Tre ricostruzioni per versione, in sequenza A–B–B–A–A–B, con A precedente e B aggiornata. Le sei esecuzioni hanno prodotto gli stessi 54 record del benchmark di riferimento, comprese le impronte SHA-256 delle 38 B-Rep e della mesh visibile di 73.926 triangoli.

| Versione | Prova 1 (s) | Prova 2 (s) | Prova 3 (s) | Mediana (s) |
|---|---:|---:|---:|---:|
| A | 19,298 | 18,136 | 18,171 | 18,171 |
| B | 9,780 | 10,173 | 9,635 | 9,780 |

La riduzione è di 8,391 s, pari al 46,2%. Il tempo cumulato delle prime quattro lavorazioni scende da 6,945 a 2,803 s. Tutti i raccordi insieme passano da 9,858 a 4,342 s e le otto sweep da 3,082 a 2,649 s. I totali sono le mediane delle somme per prova. Le mediane per singola lavorazione non sono additive.

La tabella comprende le lavorazioni con almeno 90 ms di tempo mediano in una delle due versioni, ordinate per costo iniziale.

| Lavorazione | Prima (ms) | Dopo (ms) | Accelerazione |
|---|---:|---:|---:|
| Raccordo 43 | 2392 | 569 | 4,20× |
| Raccordo 37 | 2126 | 881 | 2,41× |
| Filettatura 1 | 1372 | 859 | 1,60× |
| Raccordo 45 | 1087 | 502 | 2,17× |
| Raccordo 39 (3 mm) | 778 | 603 | 1,29× |
| Smusso 56 | 705 | 330 | 2,14× |
| Raccordo 44 | 696 | 285 | 2,44× |
| Raccordo 49 | 687 | 249 | 2,76× |
| Estrusione 46 | 663 | 115 | 5,77× |
| Sweep 34 | 564 | 467 | 1,21× |
| Sweep 32 SvuotamentoPipe | 486 | 417 | 1,17× |
| Sweep 27 | 426 | 349 | 1,22× |
| Sweep 30 | 409 | 359 | 1,14× |
| Ripetizione 53 | 407 | 328 | 1,24× |
| Raccordo 30 | 398 | 179 | 2,22× |
| Sweep 31-SvuotamentoPipe | 394 | 302 | 1,30× |
| Raccordo 38 | 381 | 283 | 1,35× |
| Sweep 33 SvuotamentoPipe | 371 | 324 | 1,15× |
| Raccordo 39 (2,3 mm) | 304 | 206 | 1,48× |
| Estrusione 52 | 285 | 209 | 1,36× |
| Raccordo 41 | 282 | 160 | 1,76× |
| Raccordo 40 | 264 | 160 | 1,65× |
| Raccordo 35 | 251 | 135 | 1,86× |
| Sweep 8 | 249 | 217 | 1,15× |
| Unione 19 | 243 | 221 | 1,10× |
| Specchio 48 | 207 | 130 | 1,59× |
| Sweep 12 | 206 | 194 | 1,06× |
| Raccordo 42 | 201 | 152 | 1,32× |
| Estrusione 50 | 183 | 107 | 1,71× |

Dopo le modifiche le due lavorazioni più costose sono il Raccordo 37 e la Filettatura 1. Sui documenti di controllo, una prova per versione ha confermato le medesime impronte di corpi e mesh per `Piastra.prt` (7 corpi, 33.546 triangoli) e `girante.prt` (10 corpi, 37.647 triangoli).

## Come cambia il calcolo

- **Raccordo 43 e altri raccordi con più utensili**. `fk_blend.cpp` apre un contesto limitato alla sequenza di tagli. `fk_check_reuse.h`, `fk_boolean.cpp` e `fk_body_check.cpp` conservano le distanze già misurate e i parametri UV calcolati per la stessa geometria immutabile. Per le distanze si verificano le identità della curva 3D, della curva parametrica, della superficie e dell’intervallo. Si riapplicano sempre le tolleranze correnti. Per le inversioni devono coincidere anche verso, numero di campioni, scala e soglia. Restano da eseguire le operazioni specifiche di ciascun ciclo, inclusi poli e cuciture periodiche. Si conservano solo gli scarti dell’ultimo controllo e fino a 1.024 tracce con al massimo 256 intervalli ciascuna. Le strutture si rilasciano al termine del raccordo.
- **Raccordo 37**. Nel profilo iniziale la ricerca della finestra di estensione ha richiesto 168 tentativi su 12 estremità. `fk_blend_section_curve.cpp` separa la preparazione dalla modifica del corpo. Se fallisce la finestra intera, una previsione all’estremo permette di elaborare più prove indipendenti, fino a otto worker. L’ordine delle decisioni resta quello del dimezzamento e delle dodici bisezioni iniziali. Ogni decisione usa la costruzione completa e le sue verifiche. Se la previsione sbaglia, il kernel continua dal bivio corretto. Applica al modello solo l’esito finale.
- **Raccordo 45**. `fk_blend_surface.cpp` calcola i flessi degli spigoli distinti sullo stesso corpo prima dei tagli. I tagli avvengono nell’ordine della selezione. Se uno spigolo ricorre più volte si conserva il calcolo sequenziale.
- **Filettatura e sweep**. `fk_marching.cpp` riconosce i punti di partenza già coperti prima di proiettarli su entrambi i supporti. `fk_sweep_surface_validation.cpp` riusa il limite calcolato con aritmetica intervallare per la stessa coppia di celle intere, lo stesso lato e la stessa direzione nella medesima validazione. Le porzioni rifilate sono ricalcolate.
- **Limiti e proiezioni**. `fk_bezier_range.h`, `fk_nurbs.cpp`, `fk_intersect.cpp` e `fk_classify.cpp` visitano le campate di Bézier interessate e tagliano solo quelle parziali. Gli inviluppi UV si calcolano in due dimensioni. `fk_surface_algo.cpp` evita copie dei poli nella coda di ricerca e calcola l’asse di taglio solo sulle pezze visitate. In `fk_history.cpp` la coincidenza della stessa curva sullo stesso intervallo è immediata. Gli altri controlli di appartenenza cercano le proiezioni entro la distanza richiesta.
- **Estrusione 46**. In `forgeCad2026_viewport_document.cpp`, quando in un gruppo indipendente c’è una sola lavorazione oltre ai piani di riferimento, si lascia al kernel il parallelismo interno. Rimangono invariati l’ordine delle dipendenze e il calcolo della mesh.
- I parametri di precisione, le soglie di rifiuto e il formato del documento restano invariati. Le ottimizzazioni non consultano il nome del modello, il numero dello stadio o il raggio. Il guadagno dipende dal tipo di geometria e dai core disponibili. Le prove speculative possono impegnare più CPU e memoria temporanea.

## Verifiche geometriche

Un eseguibile di verifica separato, collegato agli oggetti Release dell’applicazione, ha ripetuto le proiezioni globali su ogni lato degli spigoli con supporto B-spline, 17 campioni per lato. I controlli comprendono la topologia con verifica degli incroci tra contorni, la presenza delle curve parametriche e la tassellazione di tutte le facce.

| Risultato | Campioni | Fuori tolleranza |
|---|---:|---:|
| Raccordo 37 | 2.312 | 0 |
| Raccordo 43 | 8.568 | 0 |
| Raccordo 45 | 9.384 | 0 |
| Estrusione 46 | 9.384 | 0 |
| Filettatura 1 | 13.328 | 0 |
| Smusso 56, risultato finale | 13.872 | 0 |

Su 56.848 proiezioni, il massimo scarto è 2,209 × 10⁻⁷ mm e il massimo rapporto fra scarto e tolleranza locale è 0,9901. Nessuna curva mancante, errore topologico o faccia non tassellabile. Le sei B-Rep hanno la stessa impronta del riferimento della precedente prova con cache.

Le prove in memoria di `kernel/tests/test_trimmed_face_bounds.cpp` verificano i limiti UV su campate razionali, il cambio di supporto e la modifica della tolleranza a geometria invariata. In `kernel/tests/test_blend_boundary_validation.cpp` un rilievo intermedio invisibile agli estremi verifica che nessuna previsione possa autorizzare il prolungamento oltre la zona certificata.

La build Release comprende l’applicazione e il runner `forgecad_view_tests`. Superati 37 gruppi CTest, tra cui genealogia, riferimenti, proiezioni, sweep, booleane e filettature. I test Qt sono stati eseguiti fuori schermo. Un eseguibile separato collegato al kernel Release ha superato i 102 casi di `test_blend.cpp`, `test_marching.cpp`, `test_boolean.cpp`, `test_intersect.cpp` e `test_project.cpp`, inclusi i confronti con OpenCASCADE. L’applicazione conserva il proprio kernel senza dipendenza da OpenCASCADE.

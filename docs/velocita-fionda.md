# Apertura di Fionda e ricostruzione del collettore

**Aggiornamento del 29 dicembre.** [Confronto fra i tempi di apertura, ricostruzione e massa](raccordo-39.md) con le copie aggiornate dei due documenti.

22 dicembre 2026 · ForgeCAD Release, Linux x86-64, Xeon W-10885M, 16 processori logici.

## Misure

Il confronto parte dalla [versione che ha già ottimizzato la storia del collettore](velocita-collettore.md). Ho usato due eseguibili Release sullo stesso computer, su copie identiche dei file locali. Ogni prova avvia un processo nuovo. Le tre coppie alternano l'ordine prima/dopo, dopo/prima, prima/dopo. La tabella riporta le mediane. Il tempo di apertura comprende lettura, costruzione e preparazione delle mesh visibili. Il runner Qt opera fuori schermo, quindi il tempo fino al primo fotogramma della finestra non è misurato.

| Prova | Prima (s) | Dopo (s) | Riduzione |
|---|---:|---:|---:|
| Fionda, apertura | 14,613 | 7,163 | 51,0% |
| exhaustMainfold, ricostruzione completa | 9,603 | 8,888 | 7,4% |

I documenti provati contengono la storia, senza cache dei corpi o delle mesh. Il conteggio degli stadi differiti è zero. Non ho salvato nuovamente i modelli.

- `Fionda.prt` · 4.217 byte, 21 voci, 6 schizzi. SHA-256 `202d67b1206f53422f0ad669a6f6f7ad61944fe751a4c3a92da7998ce2758365`.
- `exhaustMainfold.prt` · 10.591 byte, 54 voci, 20 schizzi. SHA-256 `0c09da13833bf7a404e5bebd756abc35aa88e70c2d8d3baa6bcac843e4ae4f90`.

### Fionda

Riempimento 1 e Svuota 1 rappresentavano insieme il 97,0% dell’apertura. La loro costruzione è scesa da 14,170 a 6,638 s. La lettura è passata da 0,75 a 0,72 ms, la preparazione della mesh da 87 a 85 ms.

| Ordine | Lavorazione | Prima (ms) | Dopo (ms) | Quota dell’apertura iniziale |
|---:|---|---:|---:|---:|
| 1 | Piano 1 | <1 | <1 | <0,01% |
| 2 | Loft 2 | 3 | 3 | 0,02% |
| 3 | Piano 2 | <1 | <1 | <0,01% |
| 4 | Piano 3 | <1 | <1 | <0,01% |
| 5 | Curva estratta 3D 1 | <1 | <1 | <0,01% |
| 6 | Curva estratta 3D 2 | <1 | <1 | <0,01% |
| 7 | Loft 7 | 6 | 7 | 0,04% |
| 8 | Specchio 8 | 9 | 8 | 0,06% |
| 9 | Specchio 8 — corpo 2 | <1 | <1 | <0,01% |
| 10 | Estrusione 10 | <1 | <1 | <0,01% |
| 11 | Riempimento 1 | 5360 | 1960 | 36,68% |
| 12 | Cucitura 12 | 5 | 5 | 0,03% |
| 13 | Specchio 13 | 42 | 45 | 0,29% |
| 14 | Specchio 13 — corpo 2 | <1 | <1 | <0,01% |
| 15 | Cucitura 15 | 33 | 33 | 0,23% |
| 16 | Superficie planare 1 | 12 | 13 | 0,08% |
| 17 | Superficie planare 2 | 12 | 13 | 0,08% |
| 18 | Superficie planare 3 | 12 | 13 | 0,08% |
| 19 | Solido cucito 19 | 28 | 24 | 0,19% |
| 20 | Svuota 1 | 8810 | 4678 | 60,29% |
| 21 | Raccordo 21 | 253 | 259 | 1,73% |

La numerazione segue la storia a partire da 1. I tempi delle singole funzioni misurano la costruzione. Meno di 1 ms indica che il contatore in millisecondi interi ha restituito zero. Alcune lavorazioni possono sovrapporsi e le mediane non sono additive.

### exhaustMainfold

| Lavorazione | Prima (ms) | Dopo (ms) | Riduzione |
|---|---:|---:|---:|
| Raccordo 37 | 831 | 614 | 26,1% |
| Filettatura 1 | 825 | 528 | 36,0% |

## Interventi

- **Raccordo 37**. Durante la ricerca dell’estensione di un bordo, `fk_blend_section_curve.cpp` confronta grado, nodi, pesi e coordinate dei poli sui tratti isolati da nodi di molteplicità pari al grado. La coincidenza dei coefficienti prova la coincidenza della curva per l’intero intervallo. Restano le certificazioni numeriche sui tratti terminali rifilati e sull’intera curva se il confronto fallisce. Bisezione, verifiche sulle superfici e tolleranze restano invariate.
- **Filettatura 1**. La parte più costosa è l’intersezione booleana dell’utensile elicoidale. In `fk_marching.cpp` si possono scartare le pezze i cui poli sono tutti interni al cilindro o separati da un piano tangente, con margine per la tolleranza. Nella ricerca preliminare di tangenze con piani e cilindri, su ogni pezza polinomiale candidata si confrontano i prodotti vettoriali delle differenze di poli con una direzione tangente alla superficie analitica. Una componente concorde con margine per ogni coppia prova la trasversalità grazie alla positività delle basi di Bernstein. Entrambe le proiezioni restano nel tracciamento. Pesi variabili, pezze degeneri o dubbie e contatti radenti conservano la ricerca completa.
- **Riempimento 1**. In `fk_fill.cpp` Cholesky opera su colonne contigue della matrice a banda. Ogni coefficiente riceve le sottrazioni nello stesso ordine. Le coordinate indipendenti condividono la fattorizzazione in sola lettura e possono usare fino a tre worker. Restano gli 80 passi dei vincoli, i due raffinamenti iterativi e le verifiche di scarto.
- **Svuota 1**. In `fk_offset.cpp` la ricerca lineare riusa il punto e le derivate già calcolati per il passo accettato. Il fit mantiene localmente gli ultimi 16 campioni e li riusa soltanto per lo stesso parametro. In `fk_shell.cpp` e `fk_mass.cpp` il confronto preliminare dei gusci calcola il flusso di volume, evitando area, baricentro e inerzia. I casi quasi degeneri o dubbi tornano al controllo completo.
- **Quadratura**. Su una campata polinomiale di grado q in V il flusso (S−R)·(Su×Sv)/3 ha grado al massimo 3q−1. Per q ≤ 3 la regola di Gauss a cinque punti è esatta in aritmetica reale fino al grado 9. È usata solo nel controllo preliminare del volume. Campate razionali, periodiche, mal condizionate o con forte cancellazione conservano la quadratura adattiva. Il calcolo pubblico delle proprietà di massa resta invariato.
- **Superfici**. `fk_bspline_surface.cpp` calcola punto e prime derivate polinomiali direttamente dalla rete locale mantenendo l’ordine delle somme e i riferimenti di centratura. La valutazione razionale conserva la ricorrenza omogenea.

## Verifiche

Ho confrontato le impronte SHA-256 delle B-Rep serializzate e delle mesh visibili per ognuna delle sei ricostruzioni di ciascun documento. I 16 corpi di Fionda e i 38 del collettore coincidono. Le mesh visibili contano rispettivamente 35.978 e 73.926 triangoli. Nessun errore di costruzione.

Su quattro risultati isolati ho eseguito `checkBody` con entrambi i controlli stretti, verificato le curve parametriche di ogni bordo e tassellato i corpi. Ho anche riproiettato sulle superfici B-spline 17 punti per uso del bordo, estremi inclusi, confrontando le distanze con il massimo tra risoluzione lineare e tolleranza del bordo. Le distanze massime e i rapporti sono gli stessi nelle due versioni. Il campionamento è un controllo supplementare, la verifica dell’intera rappresentazione proviene dal confronto binario.

| Stadio | Proiezioni | Scarto massimo (mm) | Massimo rapporto scarto/limite |
|---|---:|---:|---:|
| Raccordo 37 | 2.312 | 2,2089 × 10⁻⁷ | 0,990099 |
| Filettatura 1 | 13.328 | 2,2089 × 10⁻⁷ | 0,990099 |
| Riempimento 1 | 102 | 9,74163 × 10⁻⁷ | 0,55051 |
| Svuota 1 | 1.224 | 9,74163 × 10⁻⁷ | 0,6468 |

Nessuna delle 16.966 proiezioni oltre il limite, nessun errore topologico, curva parametrica mancante o faccia non tassellabile.

La build Release di ForgeCAD e del runner è stata aggiornata. Sono passati 52 gruppi CTest e 182 casi selezionati del kernel, inclusi confronti con OpenCASCADE. Le due serie hanno prove in comune. I nuovi controlli riguardano il volume di una calotta cubica su più campate, l’identità binaria del riempimento seriale e parallelo e il contatto isolato cilindro/paraboloide nei due ordini. La prova del volume confronta sia il controllo preliminare sia il calcolo completo con l’integrale analitico delle basi.

## Tempi delle singole prove

| Misura | Prima | Dopo |
|---|---|---|
| Fionda (s) | 14,273 · 14,886 · 14,613 | 7,163 · 6,864 · 7,315 |
| exhaustMainfold (s) | 9,603 · 9,414 · 9,667 | 8,880 · 9,050 · 8,888 |
| Raccordo 37 (ms) | 888 · 806 · 831 | 617 · 611 · 614 |
| Filettatura 1 (ms) | 781 · 825 · 898 | 525 · 533 · 528 |

Su Fionda il costo dominante resta Svuota 1, circa il 65% del tempo finale. Raccordo 21 è passato da 253 a 259 ms. Le variazioni delle altre singole lavorazioni sono entro 4 ms.

## Ripetizione

```sh
export QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion
export FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$DIR/Fionda.prt"
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$DIR/exhaustMainfold.prt" --rebuild
```

I risultati valgono per queste copie e per la macchina indicata. Non misurano il caricamento da cache o il salvataggio.

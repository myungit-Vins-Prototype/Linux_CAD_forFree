# SurfaceModellingExample219

22 dicembre 2026. L'obiettivo è ridurre il costo della ricostruzione delle superfici, dei raccordi, dello svuotamento e del solido cucito, conservando geometria e tolleranze del documento.

## Metodo

Linux x86-64, Intel Xeon W-10885M, 16 processori logici, CMake Release. File principale copiato da `Documenti/Cad_Example/SurfaceModellingExample219.prt`, 176.177 byte, SHA-256 `9c245711884cc92c0d42b65eec3e80af1306fd42ad2bb4b15163b1ae91b8670b`. Il riferimento è l'eseguibile Release salvato prima delle modifiche di questo intervento, comprensivo delle ottimizzazioni precedenti per Fionda e il collettore.

```sh
export QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion
export FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$COPIA" --rebuild
```

`COPIA` è il percorso di una copia di prova. Il comando esegue la storia completa, con processi nuovi e senza riutilizzare i corpi o le mesh del file. Il tempo totale è `open_seconds`, incluse lettura e preparazione delle mesh visibili. Le durate di costruzione nel profilo possono sovrapporsi quando le lavorazioni sono indipendenti. La somma delle righe non è il tempo totale. I risultati riguardano il percorso CPU del runner, senza il rendering interattivo.

## Misure

Mediane di tre ricostruzioni per versione. Prima 54,959 s, 58,265 s, 57,673 s. Dopo 45,670 s, 38,623 s, 38,104 s. Le righe riportano la mediana delle singole lavorazioni che nel riferimento superano 100 ms.

| Lavorazione | Prima (s) | Dopo (s) | Variazione |
|---|---:|---:|---:|
| Ricostruzione completa | 57,673 | 38,623 | −33,0% |
| Loft 11 | 0,125 | 0,123 | −1,6% |
| Loft 13 | 1,437 | 0,380 | −73,6% |
| Loft 15 | 1,963 | 0,953 | −51,5% |
| Cucitura 16 | 0,153 | 0,146 | −4,6% |
| Specchio 16 | 0,364 | 0,157 | −56,9% |
| Cucitura 18 | 0,144 | 0,125 | −13,2% |
| Solido cucito 22 | 0,393 | 0,369 | −6,1% |
| Estrusione 23 | 0,114 | 0,111 | −2,6% |
| Raccordo 24 | 0,553 | 0,538 | −2,7% |
| Raccordo 25 | 0,611 | 0,566 | −7,4% |
| Svuota 1 | 16,146 | 10,691 | −33,8% |
| Raccordo 27 | 5,014 | 3,283 | −34,5% |
| Estrusione 28 | 0,368 | 0,363 | −1,4% |
| Ripetizione 29 | 0,710 | 0,746 | +5,1% |
| Copia facce 30 | 0,301 | 0,096 | −68,1% |
| Taglio 31 | 0,555 | 0,486 | −12,4% |
| Taglio 32 | 3,868 | 2,626 | −32,1% |
| Offset 33 | 1,707 | 1,416 | −17,0% |
| Curva tagliata 3D 9 | 0,168 | 0,180 | +7,1% |
| Loft 36 | 4,468 | 2,503 | −44,0% |
| Riempimento 1 | 2,926 | 2,931 | +0,2% |
| Cucitura 38 | 0,896 | 0,889 | −0,8% |
| Cucitura 39 | 2,808 | 1,884 | −32,9% |
| Solido cucito 40 | 13,960 | 8,950 | −35,9% |

Tempi delle singole prove per le tre lavorazioni che nel riferimento richiedono più tempo, nell’ordine di esecuzione per versione.

| Lavorazione | Prima (s) | Dopo (s) |
|---|---:|---:|
| Svuota 1 | 15,453 · 16,335 · 16,146 | 16,081 · 10,691 · 10,234 |
| Solido cucito 40 | 12,617 · 14,532 · 13,960 | 9,069 · 8,950 · 8,899 |
| Raccordo 27 | 5,014 · 4,931 · 5,248 | 3,429 · 3,283 · 3,207 |

Il risparmio mediano è di 19,050 s. Svuota 1 e Solido cucito 40 restano le due lavorazioni più costose. Nella prima prova ottimizzata lo svuotamento è rientrato nell'intervallo della versione iniziale, nelle successive ha risparmiato oltre cinque secondi. Raccordo 27 migliora in tutte le prove. Le differenze su Raccordo 24 e 25 sono piccole rispetto alla variabilità. Riempimento 1 e Cucitura 38 restano pressoché invariati. Ripetizione 29 e Curva tagliata 3D 9 aumentano rispettivamente di 36 e 12 ms in mediana. Con tre prove non si può attribuire con certezza una variazione così piccola alle modifiche.

## Interventi

- `kernel/fk_loft.cpp` aggiorna la campata attiva delle righe quintiche di Hermite fra due sezioni, conservando le conversioni omogenee anche sui poli già emessi finché sono stabili. Le altre righe restano sul percorso generale. Il controllo finale può usare il massimo del fit già effettuato sullo stesso bordo.
- `kernel/fk_bspline.cpp` estrae i tratti di Bézier direttamente sui poli locali. `kernel/fk_bspline_basis.cpp` separa le divisioni con denominatore comune nei tratti di grado elevato. `kernel/fk_bspline_surface.cpp` crea solo le isocurve richieste e coordina la pubblicazione concorrente delle grandi reti e dei loro alberi di ricerca.
- `kernel/fk_nurbs_join.cpp` confronta i bordi compatibili a pari grado prima della trasposizione e materializza solo la carta da elevare. Il controllo completo G1 resta attivo. Questo riduce la preparazione degli appoggi dei raccordi.
- `kernel/fk_offset.cpp` estende la tabulazione delle basi del primo jet alla verifica C2 su reti dense e di grado alto. Oltre i limiti di memoria, di grado o sui supporti periodici resta la valutazione diretta. `kernel/fk_surface_algo.cpp` usa le distanze da generatrici reali per escludere tratti lontani nelle estrusioni spline illimitate. Rimangono la ricerca delle radici sui tratti candidati e la verifica dei bordi.
- `kernel/fk_pcurve.cpp`, `kernel/fk_pcurve_checks.h`, `kernel/fk_exchange.cpp` e `forgeCad2026_viewport_document.cpp` distribuiscono le verifiche di scarto delle curve dense per blocchi di campate. La quota per ogni lavorazione dipende dai core liberi nel livello. La tabella di scarti a 64 suddivisioni vive nella singola ricostruzione e conserva riferimenti deboli. Si riusa solo il massimo misurato sugli stessi oggetti spline vivi e sullo stesso intervallo. Restano i controlli di validità e i budget correnti.
- `kernel/fk_surface_bound_math.h` e `kernel/fk_surface_curve_bounds.cpp` riusano fattori di Bernstein, elevano i gradi in loco e accumulano i coefficienti dello stesso grado senza copie. Restano gli arrotondamenti intervallari verso l'esterno.
- `kernel/fk_bspline_isoline.cpp` legge la rete per righe, mantenendo l'ordine delle somme per ogni colonna. In `kernel/fk_mass.cpp` la quadratura preliminare per il verso dei gusci può trasporre temporaneamente le reti non periodiche molto più lunghe in V. Le inversioni e le prove dei bordi restano sulla superficie di origine. La quadratura di precisione delle proprietà di massa e il percorso di ripiego per i volumi sottili mantengono gli assi originali.

## Verifiche e limiti

Quattro nuove regressioni in `kernel/tests/test_bspline.cpp`, `test_surface_algo.cpp`, `test_pcurve_deviation_validation.cpp` e `test_mass.cpp` coprono estrazione e derivate, proiezioni su estrusioni dense, massimo sul confine dei blocchi, ritaglio, annullamento e volume di una calotta allungata. Il primo test della calotta ha rilevato la perdita dei passaggi sui nodi dopo lo scambio degli assi. La versione corretta riconosce le campate affini della curva di origine e calcola i passaggi nei parametri trasposti. Se manca una curva UV utilizzabile torna agli assi di origine. La prova passa con e senza curve UV, con pesi unitari e con pesi espliciti.

Due sonde locali hanno confrontato con gli algoritmi di inserimento precedenti 18.072 tratti di Bézier e 800 righe quintiche di loft con pesi e nodi variabili. Nodi, pesi e poli corrispondono bit per bit. Queste sonde sono esterne al repository.

Su tutte e sei le ricostruzioni coincidono gli SHA-256 dei 28 B-Rep e delle due mesh visibili (54.674 triangoli). Tutte le 41 voci della storia sono state elaborate senza errori, con zero stadi rinviati. Il confronto con i rispettivi riferimenti è passato anche per Fionda (16 corpi), exhaustMainfold (38) e la copia storica del 219 (25).

Ricompilati in Release l'applicazione e il programma di prova. Superati 66 gruppi CTest selezionati. La prima esecuzione integrale del programma autonomo del kernel ha superato 627 test su 628, con il solo errore della nuova calotta. Dopo la correzione sono stati ripetuti con successo 130 test distinti, inclusa la calotta, con i filtri Mass, Preliminary, BSpline, ProjectOn, Loft, Shell e Offset. La serie integrale di 628 prove non è stata rieseguita. Aggiornate le descrizioni in `tools/generate_architecture.py` e la vista architetturale locale. Controllo superato su 977 file e 14.530 relazioni.

Nella misura strumentata di controllo il flusso preliminare del guscio da 91 facce è passato da 39.366,01302098 a 39.366,01301609 mm³. Sul guscio da 33 facce il valore di 514.006,68128574 mm³ è rimasto identico. Lo scarto relativo massimo è inferiore a 1,3 × 10⁻¹⁰ rispetto alla soglia preliminare di 10⁻⁵. Cambiare l'asse di quadratura può quindi cambiare le ultime cifre del controllo di orientamento. Il verso e i corpi prodotti sono invariati sul modello misurato.

La copia storica acquisita dal Desktop, SHA-256 `4e81ed72c6677b007aa2d8786f0df598f85d02d52e33475210feca8dd887565f`, è distinta. Ha già nel riferimento un vincolo coincidente irrisolto nello Schizzo 15 su Curva tagliata 3D 8, ID 44. Saltano Loft 36, Cucitura 39 e Solido cucito 40. Questa copia è esclusa dai tempi principali. Nessuna modifica ai riferimenti o ai documenti sorgente.

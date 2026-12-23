# Applicatore4 · ricalcolo della storia

Ricalcolo completo con preparazione vista, mediana di tre prove Release CPU. Documenti passa da **5,067 a 4,166 s (−17,8%)**, Desktop da **56,536 a 23,507 s (−58,4%)**. Il solo reticolo sul Desktop passa da 50,404 a 18,094 s (−64,1%).

Prove del 22 dicembre 2026 su copie di due documenti diversi. Il file più recente è quello di Documenti. Solo la versione Desktop contiene il reticolo a parete curva.

| Copia | Data del file | Dimensione (byte) | Voci | B-Rep presenti alla lettura | Corpi rigenerati |
|---|---|---:|---:|---:|---:|
| Documenti/File_Esempio/Applicatore4.prt | 20 dicembre | 11.594 | 20 | 0 | 17 |
| Desktop/Applicatori 3D_Studio_ForgeCad/Applicatore4.prt | 24 novembre | 20.621.098 | 19 | 10 | 16 |

Le tre voci senza corpo in ciascuna storia sono i due piani e l’elica. Il benchmark azzera le geometrie salvate, le mesh e i flag di calcolo differito prima del caricamento in vista. I dieci corpi della copia Desktop pesano sulla lettura del documento ma vengono ricostruiti.

## Dove si risparmia

- **Intersezioni e reticolo**. Nel primo passaggio di `fk_marching.cpp` si cercavano punti di tangenza anche fra superfici che si incrociano trasversalmente. Per ogni pezza Bézier polinomiale di grado fino a cinque si limitano le possibili direzioni delle normali con i prodotti vettoriali delle differenze dei poli. I coefficienti della loro combinazione sono non negativi. Se tutte le direzioni appartengono a una calotta più piccola di un emisfero, anche la combinazione normalizzata vi appartiene.
- Per due pezze, il seno fra gli assi delle calotte può ridursi al più della somma dei raggi misurati come corde. Il filtro richiede un margine residuo superiore a 0,01 contro una soglia di ricerca di 0,001. Se necessario divide la pezza in 16 sottoparti solo per la prova. Controlla tutti i rami vicini al seme e conserva fino a 512 voci per lato e coppia. Le pezze razionali, i casi degeneri e le direzioni incerte restano al percorso generale. Con cono, sfera e toro si usa anche la normale della proiezione analitica. Il passaggio di tracciamento conserva i semi, la correzione e il fit originali.
- **Rifilo TPMS**. In `fk_sheet_gyroid.cpp` il limite di worker della sottrazione dei canali passa da 6 a 12, entro le risorse disponibili. Su CPU con pochi core il beneficio atteso deriva soprattutto dalle proiezioni evitate.
- **Differenze e altri controlli di distanza**. In `fk_surface_distance.cpp` i vertici suggeriscono un piano obliquo. Per escludere una pezza candidata dopo la ricerca nei box occorre che tutti i poli, inclusi quelli interni, siano oltre la soglia dallo stesso lato, con un margine addizionale per gli arrotondamenti. Vale anche per pesi razionali positivi. Il risultato è solo un’esclusione anticipata.
- **Sweep**. In `fk_sweep_surface_validation.cpp` il taglio di una rete calcola i limiti delle derivate solo per le metà richieste. Se entrambi i pesi di interpolazione sono non negativi, il segno dei coefficienti determina gli estremi dei prodotti. Si mantiene l’arrotondamento verso l’esterno dopo ciascun prodotto e dopo la somma. Negli altri casi si usano gli operatori generali.
- **Raccordi ed estrusioni successive**. In `fk_body_check.cpp` e `fk_pcurve_checks.h` la misura dello scarto su otto suddivisioni è riutilizzabile solo con la stessa superficie, la stessa curva 3D, lo stesso trim e lo stesso intervallo. La cache dura una rigenerazione, usa riferimenti deboli e accetta fino a 4.096 voci per trim spline lunghi su piani, cilindri, coni o spline. Il confronto con le tolleranze viene ripetuto a ogni controllo. La misura resta separata da quella a 64 suddivisioni e dai limiti continui.

Le modifiche valgono per qualsiasi modello che segua questi percorsi del kernel. Nessuna selezione dipende dal nome del file o dalla posizione della lavorazione. La velocità dipende da quanto sono complesse le superfici, dalla quantità di geometria conservata tra uno stadio e il successivo e dalla CPU.

## Metodo

Release su Intel Xeon W-10885M, 8 core e 16 thread logici. Un processo alla volta, tre coppie prima/dopo in ordine alternato. Il confronto usa il runner Release salvato prima delle modifiche e la sua ricompilazione dopo gli interventi. L’opzione di ricalcolo esclude il riuso della storia salvata. I tempi comprendono la creazione della mesh visibile, senza interazione con la finestra. Si distingue la sola fase in vista dalla somma con la lettura del PRT. I tempi delle singole funzioni sono registrati in millisecondi interi e possono sovrapporsi. La loro somma non rappresenta il totale. Sotto 10 ms di mediana iniziale si omette la variazione percentuale.

```sh
QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion \
FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1 \
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$copia" --rebuild
```

## Controlli

- Il confronto differenziale temporaneo sulla suddivisione intervallare ha usato 2.000 reti generate con gradi da 1 a 5, segni misti e pesi unitari o variabili. I 933.598 valori double confrontati, fra coefficienti, pesi, denominatori e limiti delle derivate, coincidono bit per bit.
- Le regressioni permanenti sono in `kernel/tests/test_marching.cpp`, `test_surface_algo.cpp`, `test_sweep_validation.cpp` e `test_nurbs_supports.cpp`. Coprono tangenze isolate nei due ordini, poli interni sporgenti, una sweep razionale trasposta e la distinzione tra misure a 8 e 64 suddivisioni.
- Aggiornati i dettagli in `tools/generate_architecture.py`. Rigenerazione e verifica locale completate su 977 file e 14.563 relazioni. Controllati anche i collegamenti di chiamata nei due versi e le inclusioni interessate.
- App, runner e kernel Release ricompilati. Superati 634/634 test del kernel e 82/82 test CTest selezionati. Ricostruzioni di controllo anche su Fionda, exhaustMainfold e SurfaceModellingExample219 con B-Rep e mesh visibili invariate rispetto alle rispettive impronte precedenti, su 16, 38 e 28 corpi validi. Queste prove aggiuntive si sono svolte sotto carico e servono alla verifica della geometria.

- Le dodici prove di Applicatore4 hanno restituito le stesse impronte SHA-256 per tutte le B-Rep serializzate e per la mesh visibile di ciascuna storia, inclusi vertici, normali e riferimenti topologici. Documenti ha 109.752 triangoli, Desktop 89.252. Nessuna lavorazione con errore o rinviata. La serializzazione di confronto è successiva al tempo misurato.
- Impronta del PRT in Documenti `6045d8ee94c11ca98fb387d0fd26fbe0e2b6effc089e1108359e5bf7522174ea`. Impronta del PRT sul Desktop `7a6445c2dece5b4bc783fce97ac4a4541656c35a09e714efafe16b0ec4eb8b08`.

## Interpretazione

Nel file più recente il calo maggiore è su Differenza 6. Sweep 4 rimane la voce più lunga. Raccordo 20 migliora, mentre i tempi di Raccordo 22 e 23 e Rivoluzione 19 sono vicini ai precedenti. Alcune lavorazioni brevi sono salite di pochi millisecondi, come Estrusione 11. Le tre misure non consentono di attribuire con certezza variazioni così piccole al codice.

Nel documento Desktop la portata del guadagno dipende soprattutto dal reticolo. Il TPMS con rifilo spline resta sperimentale ed è ancora la voce più lenta. Seguono Unione 20 e Rivoluzione 19. Il risparmio misurato sul reticolo comprende sia i filtri geometrici sia la variazione del parallelismo. Le prove non isolano la quota dovuta a ciascun intervento.

## Documenti

| Lavorazione o misura | Prima, tre prove (s) | Dopo, tre prove (s) | Mediana prima (s) | Mediana dopo (s) | Variazione |
|---|---:|---:|---:|---:|---:|
| Lettura e ricalcolo | 5,009 · 5,073 · 5,068 | 4,619 · 4,167 · 4,158 | 5,068 | 4,167 | −17,8% |
| Ricalcolo e preparazione vista | 5,008 · 5,072 · 5,067 | 4,618 · 4,166 · 4,158 | 5,067 | 4,166 | −17,8% |
| Sweep 4 | 1,248 · 1,237 · 1,244 | 1,060 · 1,049 · 1,035 | 1,244 | 1,049 | −15,7% |
| Differenza 6 | 0,939 · 0,934 · 0,936 | 0,571 · 0,590 · 0,565 | 0,936 | 0,571 | −39,0% |
| Raccordo 22 | 0,566 · 0,574 · 0,575 | 0,560 · 0,526 · 0,569 | 0,574 | 0,560 | −2,4% |
| Rivoluzione 19 | 0,466 · 0,484 · 0,492 | 0,529 · 0,490 · 0,473 | 0,484 | 0,490 | +1,2% |
| Raccordo 20 | 0,392 · 0,409 · 0,376 | 0,342 · 0,251 · 0,248 | 0,392 | 0,251 | −36,0% |
| Raccordo 23 | 0,307 · 0,312 · 0,314 | 0,318 · 0,311 · 0,311 | 0,312 | 0,311 | −0,3% |
| Raccordo 17 | 0,165 · 0,167 · 0,177 | 0,181 · 0,142 · 0,142 | 0,167 | 0,142 | −15,0% |
| Raccordo 14 | 0,158 · 0,163 · 0,165 | 0,189 · 0,133 · 0,140 | 0,163 | 0,140 | −14,1% |
| Raccordo 15 | 0,128 · 0,133 · 0,133 | 0,138 · 0,103 · 0,100 | 0,133 | 0,103 | −22,6% |
| Raccordo 13 | 0,128 · 0,129 · 0,128 | 0,141 · 0,103 · 0,107 | 0,128 | 0,107 | −16,4% |
| Raccordo 16 | 0,114 · 0,112 · 0,115 | 0,115 · 0,086 · 0,086 | 0,114 | 0,086 | −24,6% |
| Rivoluzione 9 | 0,103 · 0,101 · 0,106 | 0,101 · 0,080 · 0,078 | 0,103 | 0,080 | −22,3% |
| Estrusione 16 | 0,093 · 0,092 · 0,092 | 0,122 · 0,093 · 0,093 | 0,092 | 0,093 | +1,1% |
| Estrusione 11 | 0,065 · 0,066 · 0,072 | 0,087 · 0,068 · 0,071 | 0,066 | 0,071 | +7,6% |
| Ripetizione 5 | 0,017 · 0,017 · 0,018 | 0,018 · 0,018 · 0,017 | 0,017 | 0,018 | +5,9% |
| Raccordo 24 | 0,015 · 0,015 · 0,015 | 0,015 · 0,015 · 0,015 | 0,015 | 0,015 | +0,0% |
| Lettura | 0,001 · 0,001 · 0,001 | 0,001 · 0,001 · 0,001 | 0,001 | 0,001 | — |
| Rivoluzione 1 | 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 3 | 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Elica 2 | 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 1 | 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |

## Desktop

| Lavorazione o misura | Prima, tre prove (s) | Dopo, tre prove (s) | Mediana prima (s) | Mediana dopo (s) | Variazione |
|---|---:|---:|---:|---:|---:|
| Lettura e ricalcolo | 57,372 · 56,573 · 56,820 | 23,779 · 24,070 · 23,801 | 56,820 | 23,801 | −58,1% |
| Ricalcolo e preparazione vista | 57,085 · 56,289 · 56,536 | 23,479 · 23,771 · 23,507 | 56,536 | 23,507 | −58,4% |
| TPMS con rifilo spline (sperimentale) | 51,111 · 50,404 · 50,284 | 18,094 · 18,031 · 18,145 | 50,404 | 18,094 | −64,1% |
| Unione 20 | 2,418 · 2,385 · 2,411 | 2,351 · 2,363 · 2,347 | 2,411 | 2,351 | −2,5% |
| Rivoluzione 19 | 1,343 · 1,321 · 1,350 | 1,294 · 1,274 · 1,258 | 1,343 | 1,274 | −5,1% |
| Sweep 4 | 1,180 · 1,198 · 1,404 | 0,986 · 1,235 · 1,001 | 1,198 | 1,001 | −16,4% |
| Differenza 6 | 0,579 · 0,523 · 0,632 | 0,306 · 0,428 · 0,316 | 0,579 | 0,316 | −45,4% |
| Lettura | 0,287 · 0,284 · 0,285 | 0,299 · 0,299 · 0,294 | 0,285 | 0,299 | +5,1% |
| Raccordo 17 | 0,044 · 0,047 · 0,049 | 0,049 · 0,044 · 0,045 | 0,047 | 0,045 | −4,3% |
| Raccordo 16 | 0,042 · 0,042 · 0,041 | 0,041 · 0,040 · 0,040 | 0,042 | 0,040 | −4,8% |
| Raccordo 14 | 0,038 · 0,037 · 0,040 | 0,040 · 0,039 · 0,040 | 0,038 | 0,040 | +5,3% |
| Raccordo 15 | 0,029 · 0,029 · 0,029 | 0,029 · 0,029 · 0,029 | 0,029 | 0,029 | +0,0% |
| Ripetizione 5 | 0,016 · 0,016 · 0,022 | 0,016 · 0,020 · 0,016 | 0,016 | 0,016 | +0,0% |
| Raccordo 24 | 0,007 · 0,007 · 0,007 | 0,007 · 0,007 · 0,007 | 0,007 | 0,007 | — |
| Rivoluzione 1 | 0,005 · 0,005 · 0,005 | 0,005 · 0,005 · 0,005 | 0,005 | 0,005 | — |
| Raccordo 13 | 0,002 · 0,002 · 0,002 | 0,002 · 0,002 · 0,002 | 0,002 | 0,002 | — |
| Estrusione 11 | 0,001 · 0,001 · 0,001 | 0,001 · 0,001 · 0,001 | 0,001 | 0,001 | — |
| Piano 3 | 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Elica 2 | 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 1 | 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Rivoluzione 9 | 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Estrusione 16 | 0,000 · 0,000 · 0,001 | 0,001 · 0,001 · 0,000 | 0,000 | 0,001 | — |

# ForgeCAD · 9C · Quando costruire gli indici

21 dicembre 2026 · Linux Release x86-64 · riferimento locale [9B](contesa-classificatori.md) su bda227c

**Il guadagno dipende dal numero di richieste ancora da eseguire e dai thread disponibili.** Le soglie più basse aiutano soprattutto i lotti brevi e selettivi a un thread. I tempi riguardano il lavoro del kernel. Le misure su documenti completi sono separate.

## Riferimento e scelta

L’indice terminava alla 9B. Il punto 3 della sezione 6 dell’[analisi dei costi](costo-decisioni.md) propone di stimare il lavoro residuo prima di costruire un indice. Lo studio nello ZIP, *ForgeCAD · Quando cambiare rappresentazione nel kernel* (§§ 1, 4 e 6), indica la frequenza e la selettività delle richieste, i byte da riservare e il costo di preparazione come criteri. Nella prova dello studio sulla griglia 8 × 8 il costo dell’albero si ripagava dopo circa dieci raggi simili. Gli stessi valori assoluti non sono trasferibili a tutte le topologie.

### Raggi

In `kernel/fk_ray_batch.cpp` il percorso automatico richiedeva tre raggi selettivi e almeno 32 raggi previsti ancora da risolvere, incluso il corrente. Con 34 raggi restava lineare anche in presenza di filtri molto efficaci. Le prove con scansione e BVH forzati mostrano che la convenienza dipende anche dalle dimensioni della tabella.

| Facce dell’indice | Raggi residui minimi con campione iniziale selettivo | Lotto minimo se i primi tre sono selettivi |
|---|---:|---:|
| Meno di 64 | Scansione | — |
| 64–512 | 12 | 15 |
| 513–2.048 | 20 | 23 |
| 2.049–8.192 | 28 | 31 |
| Oltre 8.192 | 32 | 35 |

Il margine ridotto vale entro i primi quattro raggi osservati al di fuori dei cicli paralleli del kernel. Dentro un worker di `parallelFor` si mantengono 32 raggi residui perché gli altri worker possono finire il lotto mentre uno costruisce. La verifica usa il livello di parallelismo già disponibile nel kernel. Non individua thread creati autonomamente da chiamanti esterni. Servono ancora tre scansioni che inoltrino meno del 20% delle facce. I raggi esclusi dal box globale consumano lavoro previsto e non contano come campioni favorevoli. Se l’evidenza arriva tardi restano necessari 32 raggi residui. In parallelo avanzano anche gli altri worker, quindi il superamento delle soglie non garantisce la costruzione. Dopo la pubblicazione resta attiva la selezione per direzione e finestra.

Sono soglie operative conservative per classi di costo, senza cronometrare ogni raggio. Non sono un modello esatto della distribuzione futura. Nessun campo aggiunto al lotto. Invariati il tetto di memoria, il passaggio a foglie più ampie, la scansione di riserva, l’ordine originale nelle parità e le modalità esplicite.

### Adiacenze dei raccordi

La genealogia del risultato in `kernel/fk_blend_surface.cpp` filtra in ordine la lista dei vertici già materializzata. Le dichiarazioni successive riguardano vertici distinti. Si può conoscere esattamente il numero di richieste senza una seconda lista. In `kernel/fk_vertex_edges.h` e `.cpp` la modalità `Distinct` distingue questa situazione dalle catene di cui non si conosce la lunghezza.

* Fino a quattro richieste note si scansionano gli spigoli. Da cinque in poi la prima visita misura le incidenze e la successiva richiesta non riusabile può costruire l’indice in due passate. Prima la misura avveniva alla quarta scansione e la costruzione alla quinta.
* Nelle sequenze aperte rimane la politica della 9B. Sono preservati anche il riuso dell’ultima risposta piccola, il controllo degli ID dispersi, il minimo di 64 incidenze, il limite locale di 4 MiB e il budget di processo. In caso di rifiuto si continua con la visita diretta.

## Lotti di raggi e adiacenze

Tempi CPU in µs per lotto a un thread, comprese costruzione, consultazioni e distruzione. L’indice lineare di partenza è già presente. I byte della colonna finale sono la capacità impegnata dal BVH aggiuntivo. Le percentuali sono mediane degli scostamenti abbinati, perciò possono differire dal rapporto fra le mediane.

| 34 raggi | 9B | 9C | Variazione | BVH in byte, 9B → 9C |
|---|---:|---:|---:|---:|
| Griglia 96 facce | 61,43 | 33,54 | −45,87% | 0 → 1.872 |
| Griglia 384 facce | 169,04 | 78,82 | −52,55% | 0 → 7.632 |
| Griglia 384, direzioni miste e oblique | 280,37 | 142,01 | −51,03% | 0 → 7.632 |
| Griglia 1.536 facce | 610,31 | 368,05 | −40,23% | 0 → 30.672 |
| Griglia 6.144 facce | 2.449,74 | 1.611,82 | −33,77% | 0 → 122.832 |
| Pila lungo X | 256,23 | 70,83 | −70,14% | 0 → 7.632 |
| Pila lungo Z | 271,64 | 264,80 | +0,26% | 0 |
| Pila alternata | 264,63 | 269,99 | −0,84% | 0 |
| Piastra 64 fori | 1.006,33 | 960,64 | −4,63% | 0 → 7.144 |
| STEP AP0730 | 8.867,69 | 8.591,07 | −3,32% | 0 → 7.440 |

Sulla griglia a 384 facce il 50% centrale delle variazioni a 34 raggi va da −55,61% a −47,62%. A 16 raggi la variazione è −12,35%. Per la piastra a 16 raggi si misura −0,72%. Lo STEP a 34 raggi registra −3,32%. Il campione di 34 raggi è appena sotto la soglia precedente e non rappresenta una media su tutte le operazioni CAD.

Su 156 casi di raggi, la scelta di costruire cambia in 54. Si osservano anche rallentamenti a scelta invariata. Sulla griglia a 384 facce, 48 raggi misti passano da 153,75 a 159,90 µs (+6,73%, intervallo interquartile da +3,86% a +10,47%) con 7.632 byte di albero in entrambe le versioni. Per quattro raggi sulla pila lungo Z si passa da 31,93 a 33,67 µs (+4,87%) senza BVH. Le misure non isolano la causa di queste differenze.

| 8 vertici distinti | 9B, µs | 9C, µs | Variazione | Byte invariati |
|---|---:|---:|---:|---:|
| Griglia 1.536 facce | 191,86 | 91,01 | −52,31% | 32.772 |
| Piastra 64 fori | 50,81 | 24,31 | −51,38% | 8.324 |
| STEP AP0730 | 51,81 | 24,74 | −52,21% | 8.188 |

## Costo in memoria

Su 14 coppie il picco RSS mediano del processo che percorre l’intero banco passa da 25.322 a 25.198 KiB (24,73 → 24,61 MiB). L’intervallo interquartile della variazione va da −0,39% a +0,27%. La RSS comprende modelli e allocatore. **Un picco complessivo simile può nascondere memoria temporanea in più nei singoli lotti.**

Una prova separata mantiene vivi 32 lotti da 32 raggi sulla griglia a 6.144 facce, distribuiti fra otto thread. Indice lineare condiviso, classificatori disattivati per isolare il BVH. Sono stati provati tre budget effettivi delle cache in sequenza, in otto processi per versione.

| Budget | 9B | 9C | Byte BVH, 9C |
|---|---|---|---:|
| 128 MiB | 32 scansioni lineari | 32 alberi | 3.930.624 |
| 1 MiB | 32 scansioni lineari | 9 alberi, di cui uno compatto, 23 lotti lineari | 1.031.760 |
| Zero | 32 scansioni lineari | 32 lotti lineari | 0 |

Con budget ampio la crescita mediana di RSS nella prima fase passa da 380 a 4.256 KiB. Ogni processo rilascia tutte le prenotazioni dopo ogni fase. Il ritorno a zero del contatore non implica che l’allocatore restituisca subito le pagine al sistema. Dopo la prima fase la RSS mediana è ancora 20.300 KiB nella 9C contro 16.484 nella 9B. I limiti sono simulati tramite l’API delle cache, senza esaurire la RAM fisica.

## Metodo

Linux x86-64, GCC, C++17, O2 e contrazione delle operazioni in virgola mobile disabilitata. Per i test isolati 14 coppie di processi alternate sul core logico 4, 156 combinazioni di raggi da 4 a 64 e 56 combinazioni di adiacenze da 1 a 64 per processo. Prima delle serie è stata eseguita una prova esplorativa anche con le modalità forzate. Il confronto verifica per ciascun raggio esistenza dell’impatto, identità della faccia e parametro bit per bit rispetto alla scansione diretta. Si verifica l’ordine completo degli spigoli per ciascun vertice. Le statistiche dettagliate del BVH sono rilevate fuori dalla sezione cronometrata. Le prove includono il controllo del risultato, uguale per entrambe le versioni.

## Proiezioni complete

Dodici coppie alternate di processi per campagna con affinità ai core 0–7. Tre serie per processo e caso, con riscaldamento. Per ogni chiamata a `projectCurves` si verificano separatamente facce, parametri, estremi, scarti, flag, presenza del certificato, gradi, nodi, poli e pesi rispetto alla scansione diretta a un thread. Confronti bit per bit sui double. I tempi comprendono la creazione dell’indice lineare e la gestione dei worker.

Nel primo esperimento anche i worker potevano anticipare la costruzione. Per una curva sulla griglia a 384 facce con quattro thread la durata è aumentata del 10,69%, per due curve del 6,15%. La versione finale mantiene il margine di 32 raggi nei cicli paralleli. La colonna del primo esperimento è riferita alla sua coppia di controllo. I valori assoluti sono quelli della campagna finale.

| Modello | Curve | Thread | Prima variante, variazione | 9B, µs | 9C finale, µs | Variazione finale |
|---|---:|---:|---:|---:|---:|---:|
| 384 facce | 1 | 1 | −4,38% | 265,43 | 257,64 | −1,43% |
| 384 facce | 1 | 4 | +10,69% | 225,44 | 219,01 | −2,55% |
| 384 facce | 1 | 8 | +3,72% | 307,99 | 302,07 | −1,24% |
| 384 facce | 2 | 1 | −20,14% | 465,96 | 370,97 | −20,58% |
| 384 facce | 2 | 4 | +6,15% | 291,31 | 293,93 | −0,27% |
| 384 facce | 2 | 8 | +2,19% | 345,21 | 340,54 | −2,34% |
| 1.536 facce | 1 | 1 | +2,09% | 700,81 | 710,34 | +1,21% |
| 1.536 facce | 1 | 4 | −0,18% | 478,43 | 478,20 | −0,30% |
| 1.536 facce | 1 | 8 | −1,71% | 533,97 | 532,37 | −0,75% |
| 1.536 facce | 2 | 1 | −28,91% | 1.183,45 | 857,64 | −27,60% |
| 1.536 facce | 2 | 4 | −1,35% | 622,36 | 618,94 | −0,13% |
| 1.536 facce | 2 | 8 | −0,56% | 615,53 | 615,01 | −0,56% |
| STEP AP0730 | 1 | 1 | +2,39% | 5.471,55 | 5.498,56 | +0,11% |
| STEP AP0730 | 1 | 4 | −0,14% | 5.817,97 | 5.717,64 | −1,93% |
| STEP AP0730 | 1 | 8 | −0,37% | 5.706,82 | 5.759,00 | +1,17% |
| STEP AP0730 | 2 | 1 | +3,48% | 5.852,90 | 5.934,94 | +0,69% |
| STEP AP0730 | 2 | 4 | +0,82% | 5.949,18 | 5.800,00 | −2,33% |
| STEP AP0730 | 2 | 8 | 0,00% | 5.759,37 | 5.818,97 | +0,62% |

Con due curve a un thread la riduzione del tempo trascorso è del 20,58% sulla griglia a 384 facce e del 27,60% su quella a 1.536. Sulla griglia a 384 facce, a quattro thread il rallentamento della prima variante non si riproduce. Il picco RSS dell’intera serie di proiezioni è 22.680 → 22.604 KiB. Per una curva sulla griglia a 384 facce con quattro thread il 50% centrale delle variazioni finali va da −4,67% a +0,51%.

## Raccordi su documenti completi

Dieci coppie di ricostruzioni forzate per documento, ordine alternato. Stesso runner applicativo collegato alle librerie Release 9B e 9C. Controllate anche le firme B-rep e la corrispondenza con i risultati di riferimento. Piastra ha 7 corpi e 33.546 triangoli visibili, girante 10 corpi e 37.647 triangoli. La durata dei raccordi è la somma dei tempi delle quattro e sette lavorazioni, rilevati dall’applicazione in millisecondi.

| Modello | Metrica | 9B | 9C | Variazione | 50% centrale |
|---|---|---:|---:|---:|---|
| Piastra | Apertura e ricostruzione, ms | 192,21 | 189,79 | +0,03% | da −2,68% a +0,96% |
| Piastra | Raccordi, ms | 129,50 | 129,00 | −3,01% | da −3,12% a +0,23% |
| Piastra | Picco RSS, KiB | 100.606,00 | 99.790,00 | −1,47% | da −3,95% a +0,73% |
| girante | Apertura e ricostruzione, ms | 3.092,69 | 3.081,56 | −0,47% | da −0,90% a −0,03% |
| girante | Raccordi, ms | 2.370,50 | 2.367,50 | −0,36% | da −1,33% a +0,52% |
| girante | Picco RSS, KiB | 264.736,00 | 262.760,00 | +0,07% | da −2,17% a +0,68% |

In tutte le 40 ricostruzioni le firme e i conteggi sono risultati identici. Per i raccordi e per la RAM dei due documenti gli intervalli attraversano lo zero. Il filtro dei vertici noti interessa solo una fase della genealogia. Il risparmio sulle adiacenze isolate non indica da solo un guadagno analogo sulla ricostruzione completa.

## Ricompilazione e verifiche

- Linux Release, ricompilati ForgeCAD, l’anteprima ribbon e i runner. Superate tutte le 279 prove registrate, di cui 204 applicative, 74 suite indipendenti del kernel e una suite OCCT con 615 verifiche interne. L’overlay saltato nel contesto CTest è stato eseguito separatamente su Wayland e ha superato la prova. Confermati i test nativi OpenGL e Vulkan.
- In `kernel/tests/test_ray_batch.cpp` sono stati provati i confini 14/15, 22/23, 30/31 e 34/35 raggi, il campionamento tardivo, il budget negato e il conteggio delle letture. In `kernel/tests/test_adaptive_faces.cpp` sono state confrontate le visite su 1, 4, 5, 8 e 64 vertici distinti con e senza spazio per l’indice.
- ThreadSanitizer ha eseguito 7 prove sui raggi e 4 sulle adiacenze. AddressSanitizer, UndefinedBehaviorSanitizer e LeakSanitizer hanno eseguito le 36 prove dei due runner. Strumentate le unità dei raggi, delle adiacenze, del budget e dei test. Il resto del kernel, compresa la costruzione dei raccordi, è in Release.
- Modello 2550 su Quadro RTX 3000 con Vulkan. Bassa → Alta → Bassa completato in 116,49 secondi con picco RSS di 4.683.648 KiB. Geometria e mesh iniziali conservate, zero byte di pagine dedicate attive al ritorno. Esecuzione di regressione in parallelo alle altre suite, esclusa dai confronti dei tempi.
- MinGW-w64 ha compilato in oggetti Windows x64 le tre unità di produzione modificate e le due dei test. Nessun collegamento o test nativo Windows. macOS non è stato verificato. Il codice resta C++17 nel kernel condiviso.
- Mappa rigenerata e verificata. Generati 969 file, 14407 relazioni, 0 unità con diagnostica.

# SurfaceModellingExample219 · Raccordo 27, Riempimento 1, Taglio 32 e Loft 36

22 dicembre 2026. Il riferimento è la build Release successiva al [lavoro su Svuota 1 e Solido cucito 40](velocita-219-gusci.md). L'obiettivo di questa serie è la ricostruzione delle lavorazioni, compresa la produzione delle curve UV che descrivono i bordi sulle facce.

## Tempi

| Documento e misura | Prima, tre prove (s) | Dopo, tre prove (s) | Mediana prima (s) | Mediana dopo (s) | Variazione |
|---|---:|---:|---:|---:|---:|
| 219 · Raccordo 27 | 3,483 · 3,073 · 3,031 | 0,619 · 0,620 · 0,588 | 3,073 | 0,619 | −79,9% |
| 219 · Riempimento 1 | 3,572 · 2,829 · 2,827 | 1,263 · 1,165 · 1,090 | 2,829 | 1,165 | −58,8% |
| 219 · Taglio 32 | 4,695 · 2,419 · 2,420 | 0,824 · 0,764 · 1,021 | 2,420 | 0,824 | −66,0% |
| 219 · Loft 36 | 3,103 · 2,295 · 2,322 | 1,019 · 0,976 · 0,936 | 2,322 | 0,976 | −58,0% |
| 219 · ricostruzione | 46,226 · 31,638 · 31,339 | 26,732 · 25,571 · 24,923 | 31,638 | 25,571 | −19,2% |
| Fionda · Riempimento 1 | 0,890 · 0,975 · 0,899 | 0,876 · 0,875 · 0,892 | 0,899 | 0,876 | −2,6% |
| Fionda · ricostruzione | 2,516 · 2,759 · 2,672 | 2,435 · 2,727 · 2,626 | 2,672 | 2,626 | −1,7% |
| exhaustMainfold · ricostruzione | 8,211 · 8,072 · 8,515 | 8,196 · 7,795 · 7,760 | 8,211 | 7,795 | −5,1% |

La mediana di SurfaceModellingExample219 scende di 6,067 s (−19,2%). Su ciascuna delle quattro lavorazioni la peggiore delle tre misure aggiornate è inferiore alla migliore delle tre iniziali. La prima esecuzione di riferimento risente di una forte oscillazione, visibile anche su Solido cucito 40 (13,379 s contro 6,479 e 6,345 s). È inclusa nella tabella e nel calcolo della mediana. Confrontando i due tempi migliori della ricostruzione, uno per versione, il guadagno è di 6,416 s.

La durata della ricostruzione completa è quella misurata dal programma. Loft 36 e Riempimento 1 vengono elaborati contemporaneamente. Sommare i risparmi delle quattro righe sovrastimerebbe il beneficio per chi aspetta il completamento della storia.

## Interventi

- **Raccordo 27** — Nella traccia iniziale l'unione degli appoggi NURBS generava una faccia con il contorno UV già invertito. Sei tentativi di raccordo fallivano su quella faccia e il calcolo riusciva sugli appoggi originali. Ora `fk_unify.cpp` e `fk_unify.h` permettono al raccordo di preparare la topologia e le relazioni di provenienza prima dei trim. In `fk_blend.cpp`, se il corpo di partenza ha i trim completi, si controllano prima le facce unite interessate dalla selezione. Con un contorno invertito o incompleto si provano prima gli appoggi originali. In caso di insuccesso resta disponibile la costruzione sulle carte unite, che potrebbe consumare la parte difettosa. La scelta può cambiare l'ordine dei tentativi anche su altri modelli. Entrambe le vie conservano i controlli finali. La funzione pubblica di unione continua a calcolare i trim.
- **Riempimento 1** — In `fk_fill.cpp` le proiezioni di contatto indipendenti sono ripartite fra i thread disponibili. I vincoli entrano nel sistema nello stesso ordine di prima. Il contorno UV è diviso in gruppi di 16 segmenti. Per il numero di avvolgimenti si escludono solo gruppi esterni alla riga. Per la distanza minima si escludono i gruppi che non possono migliorare il minimo corrente, includendo nel rettangolo anche l'estremo calcolato come `a + (b - a)`. In `fk_curve_algo.cpp` un heap restituisce i tratti Bézier in ordine di distanza dal loro rettangolo, con lo stesso spareggio per indice. Non occorre più ordinare l'intera lista, né riesaminare tutti i candidati precedenti a ogni tratto.
- **Taglio 32** — In `fk_boolean.cpp`, `fk_parallel_ranges.h`, `fk_exchange.cpp` e `fk_body_check.cpp` le coppie di facce, i pezzi della lamina e le verifiche di bordo usano i thread riservati alla lavorazione anche quando la storia procede in parallelo. La griglia a 64 suddivisioni dell'assemblaggio contiene anche quella a otto. Se il massimo già calcolato rientra da solo nella tolleranza corrente dello spigolo, basta per quel controllo. La misura deve provenire dalla stessa rigenerazione, con identici supporto, curva 3D, curva UV e intervallo. Altrimenti si esegue il controllo ordinario. La misura resta un massimo campionato, distinto dai limiti continui di Bernstein.
- **Loft 36** — Nella traccia iniziale una singola pezza richiedeva il calcolo in sequenza di quattro curve UV, ciascuna con oltre 52 mila intervalli di verifica. In `fk_pcurve.cpp` e `fk_pcurve_checks.h` anche quattro lati su supporti spline possono usare la quota parallela. I metodi di Hermite e lineare condividono la stessa inversione iniziale. Si interrompe il controllo preliminare di un tratto appena lo scarto impone già la suddivisione. Al livello terminale del fit lineare e nella misura finale restano tutti i campioni. La pubblicazione dei risultati e delle eccezioni avviene nell'ordine originario delle fin.

## Metodo e limiti

Linux x86-64, Intel Xeon W-10885M, 16 processori logici, Release. Una copia da 176.177 byte di SurfaceModellingExample219, SHA-256 `9c245711884cc92c0d42b65eec3e80af1306fd42ad2bb4b15163b1ae91b8670b`. Per ogni modello tre coppie di processi separati in sequenza prima/dopo, dopo/prima, prima/dopo. La misura per lavorazione è il campo `costruzione` del profilo. Il totale è `open_seconds` in ricostruzione forzata e comprende la preparazione delle mesh visibili. Il tempo di avvio e quello del primo fotogramma interattivo restano fuori dalla misura.

```sh
export QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion
export FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$COPIA" --rebuild
```

Compilati ForgeCAD e il programma di prova Release per Linux. Il kernel ha superato 632 test su 632 e gli 80 gruppi CTest selezionati sono passati. La mappa architetturale è stata rigenerata e verificata. I test in memoria includono il completamento selettivo dei trim con confronto binario e discendenza delle facce, il cambio di supporto e di intervallo nelle misure, i gruppi di lavoro con quota riservata, le proiezioni equidistanti e il riempimento con quote diverse.

Una verifica esterna al repository ha confrontato il contorno indicizzato con le due scansioni complete precedenti. Su 245.760 interrogazioni, incluse coordinate di scala diversa, segmenti orizzontali, lati di lunghezza nulla, vertici e ordinate adiacenti ai vertici, il numero di avvolgimenti è identico e la distanza coincide bit per bit.

Le sei prove del 219 hanno ricostruito tutte le 41 voci della storia, senza errori, recuperi dalla cache o stadi differiti. Le impronte SHA-256 della serializzazione binaria coincidono per tutti i 28 B-Rep, compresi quelli intermedi, e per le due mesh visibili con 54.674 triangoli complessivi. Anche i risultati di Fionda (16 B-Rep) ed exhaustMainfold (38 B-Rep) coincidono prima e dopo. I controlli riguardano il contenuto serializzato dei corpi e i dati di visualizzazione. Non sono una dimostrazione per tutte le geometrie possibili.

I benefici più probabili su altri modelli riguardano appoggi uniti con contorni problematici, riempimenti con molti vincoli di contatto, tagli di lamine con numerose facce e loft con rifili fitti. Per una lavorazione piccola o una macchina con pochi core disponibili il guadagno può essere trascurabile. Le prove non misurano il caricamento da cache, il salvataggio, lo zoom o la rotazione.

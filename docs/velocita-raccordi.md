# Raccordi 38 e 39 di exhaustMainfold.prt

22 dicembre 2026 · Linux x86-64, Xeon W-10885M, build Release CPU. La base di confronto comprende già le [ottimizzazioni delle sweep](velocita-sweep.md).

## Tempi sul collettore

Il riferimento è la ricostruzione Release da 35,88 s riportata nella prova delle sweep. Dopo la modifica ho eseguito tre ricostruzioni senza altre compilazioni in parallelo. Ogni riga riporta la mediana delle tre misure del valore indicato, con i totali calcolati per singola esecuzione prima di prendere la mediana.

| Operazione | Prima (s) | Dopo (s) | Accelerazione |
|---|---:|---:|---:|
| Raccordo 38, raggio 12 mm | 9,666 | 0,362 | 26,7× |
| Raccordo 39, raggio 3 mm | 8,377 | 0,737 | 11,4× |
| **Somma dei due raccordi lenti** | **18,043** | **1,090** | **16,6×** |
| Altro Raccordo 39, raggio 2,3 mm | 0,383 | 0,288 | 1,3× |
| Tutti i raccordi, tempo cumulato | 27,173 | 9,617 | 2,8× |
| Intero documento, tempo trascorso | 35,882 | 18,118 | 1,98× |

Per i due raccordi lenti ho misurato 1,086, 1,121 e 1,090 s complessivi, con una riduzione mediana del 94,0%. La ricostruzione completa è rimasta fra 17,809 e 18,152 s. In tutte e tre le prove i 54 record del benchmark coincidono con il riferimento, incluse le impronte SHA-256 delle 38 B-Rep e della mesh visibile di 73.926 triangoli.

## Diagnosi

Nel documento ci sono due funzioni chiamate Raccordo 39. Il secondo raccordo lento è quello di raggio 3 mm con 18 spigoli selezionati all'indice 41, contando da zero. Quello di raggio 2,3 mm all'indice 38 è una lavorazione distinta.

Le sonde temporanee sui corpi di ingresso hanno isolato un costo ripetuto. Il kernel componeva le superfici NURBS tangenti e le loro cuciture G1. Nella nuova parametrizzazione mancavano otto curve di rifilo per il Raccordo 38 e cinque per il 39. Le varianti della costruzione con appoggi composti ripetevano sia il calcolo delle curve sia le proiezioni usate per diagnosticare i contorni incompleti. Il 38 eseguiva sei tentativi e il 39 otto, prima di riuscire sugli appoggi originali.

## Intervento

- In `kernel/fk_blend.cpp`, quando la composizione ha perso curve di rifilo presenti sul corpo originale, il kernel prova per primo il corpo originale. Se fallisce, può ancora usare i supporti composti. Il raccordo potrebbe infatti consumare proprio gli spigoli che mancano della curva. Quando entrambe le rappresentazioni hanno tutte le curve di rifilo, la priorità esistente rimane invariata. Restano distinti i due percorsi di genealogia. Il criterio non dipende da nomi, indici, raggi o dimensioni del documento.
- In `kernel/fk_blend_surface.cpp` ciascuno dei 17 campioni di ogni lato controllato resta nella verifica. Per una superficie B-spline, se la curva di rifilo fornisce coordinate U/V finite nel dominio, il kernel valuta il punto corrispondente in 3D. La distanza da questo punto è un limite superiore alla distanza minima dal supporto. Se è entro metà della soglia che farebbe aumentare la tolleranza o respingere un arco, il campione non può cambiare la decisione. Negli altri casi si esegue la proiezione globale originale. Le tolleranze registrate, le condizioni di rifiuto e le verifiche di validità a valle restano in vigore.
- Non sono stati aggiunti dati al file. La verifica delle curve disponibili decide l'ordine dei tentativi, senza sostituire i controlli finali. Su altri modelli in cui entrambi i percorsi riescono, la scelta della rappresentazione può influire sulla suddivisione delle facce.

## Verifiche geometriche

- Sui risultati reali dei due raccordi, una sonda separata ha ripetuto le proiezioni globali per tutte le fin su B-spline. Sul 38 sono rientrati nei limiti 2.448 campioni su 2.448, sul 39 altri 8.568 su 8.568. Lo scarto massimo misurato è di 2,209 × 10⁻⁷ mm con rapporto massimo 0,9901 rispetto alla tolleranza applicabile a ciascuno spigolo. Nessun errore topologico, nessuna curva parametrica mancante e nessuna faccia non tassellabile.
- `kernel/tests/test_nurbs_supports.cpp` ripete il controllo indipendente con proiezione globale sulle superfici B-spline della prova con sweep tangente e tre raggi. Il test continua a verificare anche la circolarità delle sezioni e la genealogia delle facce.
- Superati tutti i 46 casi di `kernel/tests/test_blend.cpp`, compilati con il kernel Release e OpenCASCADE per le prove di confronto. Il kernel dell'applicazione resta indipendente da OpenCASCADE.
- Per controllare le regressioni fuori dal collettore, due runner separati hanno eseguito la rigenerazione completa con i due moduli dei raccordi precedenti e con quelli aggiornati. Su `Piastra.prt` (7 corpi, 33.546 triangoli) e `girante.prt` (10 corpi, 37.647 triangoli) coincidono i record delle lavorazioni, comprese le impronte delle B-Rep e delle mesh visibili.
- Il test di migrazione dei raccordi riordinati in `tests/test_fillet_selection_review.h` ora scrive esplicitamente le B-Rep complete previste dalla cache 20. Cambiare solo la versione di una cache compatta generava un file incoerente anche con il kernel precedente. Sono rimasti gli stessi controlli sugli stadi da riusare o rigenerare. Nessuna modifica al lettore o al salvataggio.
- Superati 20 gruppi CTest su 20 in Release, inclusi raccordi, smussi, controlli delle distanze, storia, riapertura, sweep e anteprime. I test Qt sono stati eseguiti fuori schermo.
- Per la vista architetturale, le descrizioni delle funzioni di raccordo e delle prove NURBS sono in `tools/generate_architecture.py`.

## Riproduzione

```sh
QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1 \
  forgecad-release/forgecad_view_tests --document-mesh-benchmark "$FILE" --rebuild
```

Il runner legge il file, scarta le cache geometriche in memoria e rigenera l'intera storia. I tempi delle lavorazioni escludono la tassellazione. Il totale include lettura, ricostruzione e preparazione della mesh visibile. I tempi non sono una misura della normale apertura con cache.

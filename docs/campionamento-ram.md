# ForgeCAD · 9A · Campionamento della RAM nelle proiezioni

21 dicembre 2026 · Linux Release · riferimento bda227c e misure della priorità 8

**Il costo di una proiezione ripetuta di una curva scende del 18,62% sul cubo e del 7,85% sulla griglia a 384 facce.** Il vantaggio riguarda il percorso di proiezione del kernel chiamato con il criterio di ForgeCAD. Sullo STEP AP0730 e nelle funzioni applicative complete il beneficio rimane incerto. Non emerge una variazione sistematica del picco di RAM.

## Decisione implementata

Lo studio sulle rappresentazioni adattive e il confronto con decisioni preregistrate della [priorità 8](costo-decisioni.md) hanno motivato il riuso della misura più costosa nei carichi brevi. Il prototipo usava un valore per thread per 100 ms. La versione integrata usa un solo campione condiviso nel processo, senza un timer aggiuntivo né interrogazioni in assenza di lavoro.

Il percorso di `forgeProjectedCurves` usa il numero di tratti da proiettare. Per `forgeProjectedCut` si contano i segmenti dello schizzo in ingresso. Il numero di facce viene ricavato dalla lista già richiesta per la direzione. La funzione scelta viene passata a `RayBatch`, che la chiama al massimo una volta nel lotto se occorre una struttura facoltativa. Il kernel resta indipendente dal sistema operativo.

| Condizione | Comportamento |
|---|---|
| 1–8 curve o segmenti e 1–2.048 facce, almeno 4 GiB disponibili | Riuso fino a 100 ms |
| Stesso lotto, da 2 GiB a meno di 4 GiB | Riuso fino a 16 ms |
| Meno di 2 GiB | Lettura a ogni richiesta del lotto |
| Campione assente nel percorso adattivo | Un byte convenzionale, quindi nessun margine per i due acceleratori facoltativi. Nuova lettura alla richiesta successiva |
| Lotto più grande o conteggi nulli | Lettura diretta come prima |
| Apertura, controllo delle pagine, aggiornamento generale delle cache e GPU unificata | Conservano le letture dirette e le proprie scadenze |

Sono soglie operative iniziali. Le prove coprono direttamente 8 e 9 curve e i limiti di 2.048 e 2.049 facce. Le misure di rendimento includono griglie con 1.536 e 2.400 facce. Non si presume che queste soglie siano ottime per ogni macchina.

**Invalidazione.** Ogni lettura diretta, anche se fallita, invalida il campione delle proiezioni. Lo stesso avviene quando fallisce una richiesta di pagine dedicate o quando si accumulano almeno 8 MiB di nuove mappature delle mesh. L’invalidazione incrementa una generazione atomica senza prendere il mutex del campionatore. Una lettura già in corso può completarsi per il proprio chiamante. Il valore della vecchia generazione non viene riusato. Il tempo si conta dall’inizio della misura su orologio monotono.

**Limite.** Senza un segnale interno, una riduzione della memoria provocata da un processo esterno può rimanere invisibile per il tempo residuo del campione, fino a 100 ms. Le operazioni già avviate mantengono le proprie prenotazioni. Restano attivi i massimali per cache, famiglia e lotto e il ripiego su calcolo diretto. Geometria, tolleranze, formati dei documenti e protezione GPU non sono stati modificati.

## Proiezioni prima e dopo

Xeon W-10885M, Linux x86-64, GCC 16.2.1, Qt 6.12.1. Stessa libreria Release del kernel e due implementazioni del lettore RAM, quella precedente e quella finale. Le misure usano processi con affinità ai core 2–5. Tre processi con 16 serie abbinate per caso in ordine alternato. Ogni serie parte con un campione invalidato. I risultati seguenti provengono dalla ripetizione dopo la fine della compilazione e delle regressioni. I CSV comprendono anche una campagna preliminare con attività concorrente.

| Caso | Curve | CPU prima, µs | CPU dopo, µs | Differenza appaiata | 50% centrale | Letture OS per serie |
|---|---:|---:|---:|---:|---:|---:|
| Cubo | 1 | 114,58 | 92,55 | −18,62% | −19,84 a −17,68% | 64 → 1 |
| Cubo | 8 | 754,11 | 728,87 | −3,68% | −4,43 a −2,18% | 64 → 1 |
| Griglia 384 facce | 1 | 256,77 | 237,08 | −7,85% | −9,63 a −6,07% | 24 → 1 |
| Griglia 384 facce | 8 | 937,34 | 912,00 | −2,48% | −4,47 a −0,91% | 24 → 1 |
| Griglia 1.536 facce | 1 | 688,51 | 667,87 | −3,24% | −4,76 a −2,30% | 24 → 1 |
| Griglia 2.400 facce | 1 | 999,10 | 994,21 | −0,51% | −2,48 a +2,18% | 6 → 6 |
| STEP AP0730 | 1 | 5.075,64 | 5.016,88 | −1,43% | −3,06 a +0,08% | 4 → 1 |
| STEP AP0730 | 8 | 6.794,17 | 6.777,03 | +0,09% | −1,96 a +0,97% | 4 → 1 |

La differenza è la mediana delle variazioni fra coppie. Per questo può essere diversa dal rapporto fra le mediane riportate. Il 50% centrale è l’intervallo interquartile empirico, non un intervallo di confidenza. Le chiamate al sistema operativo sono contate con una compilazione strumentata distinta. I controlli a nove curve mantengono cinque letture per cinque lotti. I 17 scenari includono due casi a quattro thread misurati in tempo trascorso. La campagna finale comprende 26.784 chiamate cronometrate. Il confronto verifica facce, intervalli, estremi, indicatori dei bordi, scarti, presenza dei certificati, gradi, nodi, poli e pesi.

**Memoria.** Su quattro coppie di processi dedicati, picco RSS mediano da 23,17 a 23,21 MiB. L’intervallo delle letture si sovrappone. La struttura di campionamento è fissa e indipendente dal numero di facce, thread o documenti.

## Funzioni applicative

Prova separata con 32 coppie di processi e gli oggetti della build del viewport. I due programmi richiamano direttamente le funzioni applicative sullo stesso parallelepipedo 20 × 10 × 5, incluso il lavoro di preparazione del profilo. Restano esclusi l’interazione con i widget e il rendering. Una chiamata di riscaldamento e 80, 32 o 10 ripetizioni per processo. Per le curve sono confrontati riepilogo e 33 punti per ogni curva. Per il taglio si confrontano riepilogo e serializzazione binaria dell’intero corpo. Tutte le firme sono risultate identiche.

| Operazione | Tempo trascorso prima → dopo, µs | Variazione appaiata | 50% centrale |
|---|---:|---:|---:|
| Proiezione di una linea | 575,99 → 568,58 | −1,37% | −3,92 a +0,29% |
| Proiezione di un rettangolo | 763,15 → 754,56 | −1,53% | −7,15 a +1,94% |
| Taglio con lo stesso rettangolo | 1.044,70 → 1.036,45 | −1,70% | −7,38 a +1,46% |

Il picco RSS mediano passa da 28,71 a 28,46 MiB. Le differenze di tempo sono piccole rispetto alla variabilità. Queste prove non permettono di promettere un’accelerazione percepibile dell’intera applicazione.

## Verifiche

* La prova permanente in `tests/test_native_memory.cpp` verifica soglie, scadenze esatte senza attese reali, otto thread, lettura lenta, dati mancanti, eccezioni e invalidazione durante una lettura.
* Una sonda esterna sostituisce solo il lettore nativo e forza diverse disponibilità. Verificati 200 lotti con 20.000 confronti rispetto alla scansione diretta, inclusi caduta del margine, errore di allocazione simulato, invalidazione dopo otto blocchi da 1 MiB e recupero. Ulteriori 92.800 richieste in 100 alternanze con otto thread.
* Linux Release, ForgeCAD e anteprima ribbon ricompilati. Passate le 204 prove applicative, le 74 del kernel e il confronto OCCT con 615 verifiche interne. L’overlay saltato nel contesto CTest è stato eseguito con esito positivo su Wayland. Superate le prove native OpenGL e Vulkan, i controlli ASan, UBSan, LeakSanitizer e ThreadSanitizer sul test di memoria.
* 2550 completo su Quadro RTX 3000 con Vulkan. Bassa → Alta → Bassa in 91,32 s, 11 MiB di occupazione iniziale della scheda. Firma iniziale della mesh ripristinata, corpi invariati e nessuna pagina dedicata ancora attiva. Prova di regressione singola, senza conclusioni sul rendimento.
* Su Windows 11 eseguiti il test nativo della memoria compilato con MinGW-w64 e la prova WARP. Cartella temporanea rimossa. Non è stata eseguita la build completa Windows. La logica è condivisa anche con macOS. Il canale SSH del Mac era chiuso, perciò la 9A non è stata verificata nativamente su macOS.
* Mappa rigenerata e verificata su 470 unità, 969 file e 14.406 relazioni. La nuova intestazione collega la selezione in `cad_forge.cpp` alle due funzioni di lettura in `cad_memory.cpp`.

Il passo successivo suggerito è la 9B, misurare e ridurre la contesa sulle cache condivise, mantenendo sotto controllo la memoria duplicata.

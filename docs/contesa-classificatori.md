# ForgeCAD · 9B · Concorrenza nelle proiezioni

21 dicembre 2026 · Linux x86-64 Release · confronto con la 9A sul ramo principale a partire da bda227c

**A otto thread la proiezione di 32 curve impiega il 26,25% in meno sul cubo e il 24,33% in meno sulla griglia.** La cache aggiunge 88 byte per lotto attivo nella build misurata. Sulla piastra forata e sullo STEP il risultato dipende dal carico. Le misure riguardano il kernel.

## Scelta e limiti

Nello ZIP, lo studio *ForgeCAD · Quando cambiare rappresentazione nel kernel* (§§ 1, 2, 4 e 6) propone un classificatore per operazione o per worker, attivato dal riuso e soggetto a un budget. Il prototipo seriale della piastra forata richiedeva di misurare la concorrenza. La [priorità 8](costo-decisioni.md) aveva rilevato un costo elevato anche quando il dato era già pronto. La [9A](campionamento-ram.md) aveva ridotto il costo della lettura della RAM. Qui resta attiva in entrambe le versioni.

In `kernel/fk_ray_batch.cpp`, prima di ogni riuso si acquisiva il mutex della mappa del lotto. Adesso, dopo la consueta soglia di tre o sei usi, il lettore controlla una delle 11 posizioni condivise. Il numero 11 distribuisce anche facce a distanza di sei identificatori, come le facce corrispondenti di cubi consecutivi. È una scelta iniziale. La distribuzione effettiva dipende dalla topologia.

* Ogni posizione contiene un puntatore atomico a un nodo già completo. Il costruttore lo pubblica con ordine release. Il lettore usa acquire e confronta l’intero identificatore. Restano i controlli esterni sulla precisione e sulla tolleranza.
* Se la posizione è vuota o appartiene a un’altra faccia, si consulta la mappa sotto mutex. La preparazione avviene fuori dal mutex. Se il dato è in costruzione o la memoria manca, si classifica direttamente. Le collisioni possono aumentare le ricerche.
* La mappa mantiene stabili i nodi fino alla fine del lotto e i classificatori pubblicati sono immutabili. Tutti i worker terminano prima della distruzione. Una futura rimozione di nodi durante il lavoro richiederebbe di riprogettare la durata dei puntatori.
* La B-rep, il calcolo in double, i criteri di classificazione, le tolleranze e gli archivi restano invariati. Nessun puntatore sopravvive al lotto.

## Risultati principali

Tempi trascorsi mediani in ms per chiamata completa a `projectCurves`, inclusi indice, preparazione e rilascio del lotto. Le percentuali sono mediane degli scostamenti tra prove abbinate e possono differire dal rapporto fra le mediane.

| Modello e curve | 1 thread | 4 thread | 8 thread | Variazione a 8 thread |
|---|---:|---:|---:|---:|
| Cubo, 32 | 3,126 → 3,184 | 1,147 → 1,028 | 1,024 → 0,753 | −26,25% |
| Griglia 8 × 8, 384 facce, 32 | 3,466 → 3,497 | 1,381 → 1,258 | 1,265 → 0,956 | −24,33% |
| Piastra a 16 fori, 8 | 6,315 → 6,626 | 1,901 → 1,966 | 1,232 → 1,259 | +1,73% |
| STEP AP0730, primo corpo, 8 | 7,057 → 7,054 | 6,008 → 5,959 | 5,831 → 5,783 | −1,07% |

Il 50% centrale delle variazioni a otto thread va da −28,59% a −24,01% sul cubo e da −26,81% a −23,79% sulla griglia. La CPU cumulata su questi due casi scende del 29,97% e del 28,17%. A quattro thread la durata scende del 9,98% e dell’8,22%. A un thread i due casi restano entro la variabilità. Sullo STEP e sulla piastra a otto thread gli intervalli attraversano lo zero. La piastra a un thread rallenta del 5,64% nella prima campagna.

## Dove si risparmia

Una sonda separata conta le ricerche nella mappa protetta dal mutex, escludendo il blocco per la pubblicazione finale. Mediane per proiezione a otto thread.

| Modello | Ricerche prima | Ricerche dopo | Prenotazioni prima e dopo |
|---|---:|---:|---:|
| Cubo | 4.126 | 4 | 6 |
| Griglia | 3.968 | 274 | 193 |
| Piastra | 1.030 | 1 | 12 |
| STEP | 1.027 | 1,5 | 6 |

Nessuna chiamata a `cacheUsage()` all’interno delle proiezioni misurate. Ogni prenotazione è stata rilasciata. Il budget globale mantiene il controllo congiunto dei limiti per famiglia e per processo. Nel test sintetico a otto thread la lettura del budget costa 478 → 472 ns di CPU, la coppia prenotazione/rilascio 1.271 → 1.262 ns. Le differenze rientrano nella dispersione.

Dopo il riscaldamento, sul cubo a otto thread la CPU per classificazione scende da 1.122 a 460 ns e per raggio da 1.111 a 670 ns. Il tempo trascorso per raggio scende da 153 a 86 ns. Sulla piastra a **256 fori**, distinta dalla piastra delle proiezioni, la CPU per raggio passa da 89,19 a 90,91 µs. Qui prevale il calcolo sulla geometria.

## RAM e pressione

Il picco RSS mediano del processo che esegue le proiezioni passa da **23.792 a 23.730 KiB** (23,23 → 23,17 MiB). L’intervallo interquartile della variazione abbinata va da −0,37% a +0,31%. Nessun risparmio sistematico. Nelle prove elementari il picco passa da 7.314 a 7.318 KiB.

La parte fissa di `ClassifierCache` passa da 656 a 744 byte, inclusi gli 11 puntatori atomici. Questo costo è esterno alle prenotazioni PMR, per ogni lotto che crea la cache. I byte dei nodi e dei dati preparati restano identici. Per un classificatore si misurano 512 byte sul cubo e 66.032 sulla piastra a 256 fori.

A otto thread la piastra richiede 66.032 byte PMR con un lotto condiviso e 528.256 con otto lotti privati, in entrambe le versioni. L’incremento mediano della memoria residente, letto in `/proc/self/statm` dagli stessi processi dopo l’avvio dei thread e dopo il riscaldamento, è rispettivamente 248 e 652 KiB. La prova privata serve come termine di confronto. La 9A condivideva già i dati.

In 64 processi separati si è azzerato il budget mentre i classificatori erano vivi. Le risposte sono rimaste corrette per punti nel materiale e nei fori. Le nuove prenotazioni erano impedite, l’uso è tornato a zero dopo il rilascio, la preparazione ha ripreso con il ripristino del budget.

## Metodo

Due eseguibili compilati con le stesse opzioni C++17, O2 e contrazione in virgola mobile disabilitata. Stessi sorgenti della 9A per tutto tranne `fk_ray_batch.cpp`. Sedici coppie alternate di processi, tre serie per processo e caso, mediana delle tre serie prima del confronto abbinato. Affinità ai core fisici 0–7. I thread dei test elementari sono fissati ciascuno a un core. Per le proiezioni lo scheduler sceglie fra questi core. L'intervallo interquartile descrive la dispersione delle prove.

Le 6.912 proiezioni cronometrate della prima campagna sono confrontate fuori dal tempo con la versione diretta a un thread, senza BVH e senza preparazione. Si verificano facce, intervalli, estremi, indicatori dei bordi, scarti, presenza dei certificati, gradi, nodi, poli e pesi. I confronti sui double sono bit per bit. Si controlla il rilascio del budget dopo ogni chiamata. Nel test di raggi il riscaldamento è escluso.

## Seconda campagna di controllo

La prima coppia di eseguibili collocava anche funzioni invariate a indirizzi diversi. Per verificare la sensibilità del risultato al collegamento, GNU ld ha riservato una sezione fissa a `fk_ray_batch.cpp`. Le funzioni `projectCurves`, `classifyPointOnFace` e `FaceClassifier::classify` hanno ora gli stessi indirizzi relativi nei due eseguibili. Altre 16 coppie alternate, invertendo la variante eseguita per prima, dopo il completamento delle suite e della mappa.

| Proiezioni | Variazione a 1 thread | A 4 thread | A 8 thread |
|---|---:|---:|---:|
| Cubo | −2,33% | −10,13% | −25,73% |
| Griglia | −2,80% | −9,43% | −25,74% |
| Piastra a 16 fori | −1,76% | −0,72% | −2,50% |
| STEP AP0730 | 0,00% | +0,58% | +0,14% |

Il rallentamento della piastra a un thread non si ripete. Il 50% centrale della variazione va da −2,44% a +0,29%. Le campagne differiscono anche per il momento di esecuzione. Non si può attribuire con certezza la differenza al solo posizionamento del codice. Sulla piastra a 256 fori, a otto thread il tempo per raggio cambia del −0,42%. Il picco RSS mediano delle proiezioni passa da 23.694 a 23.720 KiB. I due confronti confermano il beneficio parallelo su cubo e griglia e la stabilità del consumo di RAM.

## Verifiche

* Linux Release. Ricompilati ForgeCAD, l’anteprima ribbon e i runner. Superate 74 suite indipendenti del kernel, 204 prove applicative e la suite OCCT con 615 verifiche interne. Totale 279 prove registrate, includendo il test overlay saltato sotto CTest e superato separatamente su Wayland. Superate anche le prove native OpenGL e Vulkan.
* Il nuovo test in `kernel/tests/test_adaptive_faces.cpp` forza la contesa su 11 posizioni con le facce superiori di 12 cubi disgiunti, verificando punti interni ed esterni. Otto thread, 8.192 riusi, nessuna duplicazione dei dati e rilascio integrale. Restano attive le verifiche di precisione, soglie, allocazioni negate e annullamento.
* ThreadSanitizer ha eseguito le sei prove dei classificatori, AddressSanitizer, UndefinedBehaviorSanitizer e LeakSanitizer tutte le 28 del runner delle facce adattive. Strumentate le unità dei raggi, dei classificatori, del budget e del test. Il resto del kernel è in Release. La verifica delle perdite è stata ripetuta fuori dalla sandbox perché il primo tentativo non poteva ispezionare i thread.
* Modello 2550, Quadro RTX 3000 con Vulkan. Bassa → Alta → Bassa completato in 109,59 s con picco RSS di 4.660.476 KiB. Geometria e firma iniziale della mesh conservate, zero byte di pagine dedicate attive al ritorno. Esecuzione singola in parallelo alle regressioni, adatta a verificare la correttezza.
* I due sorgenti C++ della modifica sono stati compilati anche in formato oggetto Windows x64 con MinGW-w64. VM Windows spenta e canale SSH macOS assente. Mancano build e prove native su questi due sistemi.
* Mappa rigenerata e verificata su 470 unità, 969 file e 14.406 relazioni, zero unità con diagnostica. Controllati i collegamenti in ingresso da proiezioni e test e quelli in uscita verso classificazione e budget.

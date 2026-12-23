# ForgeCAD · 9D sui grandi assiemi

21 dicembre 2026 · Linux x86-64 · Release · Intel Xeon W-10885M, 8 core e 16 thread, 31 GiB di RAM · GCC 16.2.1.

## Risultato sul 2550

Con la 9D la preparazione di Alta scende da 55,34 a 38,95 s (−29,6%). Il risparmio mediano è **16,39 secondi**. Il ciclo completo passa da 68,86 a 52,22 s. Il picco RSS mediano scende di **100,1 MiB**. La CPU cumulata del processo varia del +1,0%. Il vantaggio nel tempo di attesa dipende anche dalla maggiore sovrapposizione del lavoro sui core.

Nelle tre prove finali la coda in salita passa da 19 gruppi di massimo 64 corpi a sette lotti di 178, 189, 168, 209, 231, 175 e 41 corpi. Il massimo resta 16 worker. L’RSS al ritorno a Bassa varia fra 485,4–515,1 MiB nella 9C e 491,9–602,9 MiB nella 9D. Le pagine dedicate sono tutte rilasciate a questo stadio. Il processo può conservare altre allocazioni e porzioni di heap libere.

| Mediana di tre processi per versione | 9C | 9D | Variazione |
|---|---:|---:|---:|
| Preparazione di Alta | 55,337 s | 38,947 s | −29,62% |
| Ritorno a Bassa | 1,540 s | 1,390 s | −9,74% |
| Intero processo | 68,86 s | 52,22 s | −24,16% |
| CPU utente e sistema | 586,48 s | 592,57 s | +1,04% |
| Picco RSS | 4.082,7 MiB | 3.982,6 MiB | −2,45% |
| RSS dopo apertura in Bassa | 500,4 MiB | 501,6 MiB | +0,25% |
| RSS dopo Alta | 3.428,2 MiB | 3.397,3 MiB | −0,90% |
| RSS dopo ritorno a Bassa | 509,4 MiB | 506,3 MiB | −0,62% |

### Tutte le ripetizioni, in ordine di esecuzione

| Versione | Alta, s | Bassa, s | Totale, s | CPU, s | Picco RSS, MiB |
|---|---:|---:|---:|---:|---:|
| 9C · 1 | 55,811 | 1,511 | 69,26 | 576,63 | 4.082,7 |
| 9D · 1 | 39,792 | 1,462 | 53,27 | 597,76 | 3.982,6 |
| 9D · 2 | 38,947 | 1,390 | 52,22 | 592,57 | 3.953,1 |
| 9C · 2 | 55,137 | 1,556 | 68,86 | 587,29 | 4.140,1 |
| 9C · 3 | 55,337 | 1,540 | 68,66 | 586,48 | 4.059,7 |
| 9D · 3 | 38,567 | 1,346 | 51,74 | 589,41 | 4.012,6 |

Ho usato una copia del 2550 identificata dal digest SHA-256 `5b3d658321f460e826ff1e3c1415054f003ebc03325aa9e69da2a346be227791`. Il confronto riguarda la 9C locale, comprese le modifiche già presenti su main a partire da bda227c, e la 9D con le sole modifiche di questo intervento. Prima di intervenire ho conservato il runner Release ed eseguito il ciclo di riferimento. Dopo la ricompilazione e le regressioni ho alternato i due runner per tre coppie, con configurazioni Qt separate. I tempi comprendono la normale variabilità di macchina e allocatore. Tre ripetizioni descrivono questo carico e non bastano per stabilire una soglia ottimale universale.

I tempi Alta e Bassa provengono dal cronometro di preparazione dei 1.191 corpi richiesti. Il tempo totale di GNU time comprende avvio, caricamento, ciclo completo, controlli e chiusura. La CPU è cumulata fra i thread. La RAM è l’RSS del processo, compreso il picco di GNU time. I campioni per stadio provengono dal banco `--mesh-memory-benchmark`. Le prove comparative sono fuori schermo, senza rendering. Il ciclo grafico è verificato separatamente.

## Cosa determina il costo

Ho seguito l’indicazione dello studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP, sezioni 1, 4 e 6, e il punto 4 della [misura del costo decisionale](costo-decisioni.md). La geometria B-rep continua a essere calcolata in doppia precisione. La scelta adattiva riguarda i dati temporanei e il modo di distribuire il lavoro. Nessuna modifica ai formati, alle tolleranze, ai criteri di accettazione o alla qualità richiesta.

Per distinguere le due modifiche ho strumentato il kernel in due eseguibili esterni, mantenendo la distribuzione 9C in entrambi. Queste prove singole servono per la diagnosi. Le misure principali provengono dagli eseguibili Release senza sonde per corpo.

| Alta con distribuzione 9C | 9C | Solo kernel 9D |
|---|---:|---:|
| Tempo reale della preparazione | 50,798 s | 43,718 s |
| CPU cumulata del tassellatore | 407,687 s | 353,301 s |
| Di cui raffinamento | 388,319 s | 333,713 s |
| Picco RSS del processo | 4.069,2 MiB | 4.106,8 MiB |
| Mediana dei massimi per corpo del registro dei lati già visitati | 288 KiB | 64 KiB |
| Massimo del registro su un singolo corpo | 2,25 MiB | 1,00 MiB |

Il raffinamento pesa il 95,25% del tempo CPU misurato nel kernel in Alta. Le 30.456 chiamate percorrono 204.705 giri, con 1.330.575.395 occorrenze in coda e 312.394.365 lati distinti da elaborare sommando i singoli giri. Il nuovo codice marca ogni lato con un byte sulla posizione della tabella di adiacenza, immutabile durante la visita. Al giro successivo cambia il valore della marca. Il limite di 60 giri esclude il riavvolgimento del contatore. Il kernel riusa lo spazio della coda e cerca la posizione di inserimento nella stessa scansione in cui verifica l’esistenza della chiave. Supera le celle cancellate prima di decidere se inserire.

Il solo kernel riduce il tempo CPU del raffinamento del 14,1%. Ridurre il registro dei lati non garantisce un RSS inferiore. La capacità della coda riusata resta disponibile per i giri successivi e più corpi possono trovarsi contemporaneamente nelle fasi costose.

### Quanta memoria serve a un corpo

In Alta le mesh intermedie in doppia precisione sommano 7.610.998.376 byte di capacità su 1.191 risultati. È un volume cumulato. La mediana per corpo è 2,92 MiB, il percentile 90 è 15,56 MiB, il percentile 99 è 66,50 MiB e il massimo è 134,52 MiB. Il campione massimo degli altri contenitori di lavoro durante il raffinamento di una singola faccia scende da 73,03 a 72,29 MiB. Quest’ultima sonda conta le capacità dei principali vettori e indici prima della divisione dei triangoli. Esclude le altre fasi, i metadati dell’allocatore e i picchi fra campioni. Non si può sommare questo massimo a quello della mesh per ottenere il picco del processo.

Nel campione 9C la correlazione lineare fra triangoli grezzi in Bassa e capacità della mesh intermedia in Alta è 0,91. Usando il numero di facce è 0,46. Da qui la scelta di usare il numero di triangoli della visualizzazione esistente, già disponibile senza interrogare la B-rep. Le due quantità sono correlate ma distinte. Prima della conversione per lo schermo il kernel produce 114.360.897 triangoli in Alta.

## Scelta dei lotti

- Per almeno 32 lavori pendenti con sostituzione di mesh in salita di qualità, `cad_mesh_batch.h` stima almeno 128 KiB per corpo. Usa 512 byte per triangolo visualizzato per un salto di un livello e 4.096 per due livelli, con saturazione in caso di overflow. Sono stime tarate sul 2550. Il modello di costo ipotizza circa 64 byte per triangolo intermedio e fattori di crescita 8 e 64. La validazione principale copre il salto Bassa–Alta.
- A ogni lotto il pianificatore rilegge la RAM disponibile. Il budget indicativo è un sesto della RAM libera, al massimo 1.536 MiB. Per ogni 256 MiB disponibili può usare un worker, fino ai thread logici e ai lavori presenti. Con lettura sconosciuta usa 128 MiB e al massimo quattro worker. Con un budget insufficiente fa avanzare almeno un corpo, evitando il parallelismo annidato sulla via seriale.
- Ogni lotto ordinario si ferma al budget o a 16 lavori per worker. Partono prima i corpi stimati più costosi, con ordine originale a parità di costo. La pubblicazione conserva l’ordine delle dipendenze. I documenti di assieme mantengono i confini storici dei gruppi per conservare i prototipi FBR4 delle copie traslate. In questo caso il prefisso che rientra nel budget regola i worker e il gruppo può superare la stima. Il 2550 provato è un documento multicorpo `.prt`.
- Apertura, diminuzione di qualità e gruppi piccoli conservano la distribuzione precedente. Le ottimizzazioni interne al raffinamento valgono anche per questi percorsi. La soglia limita il lavoro pianificato e non garantisce un tetto alla memoria del processo o alla VRAM.

### Taratura esplorativa

Un ciclo per configurazione, con il nuovo kernel. La macchina ha 16 thread logici. Il limite sui worker è quello del pianificatore.

| Tetto stimato | Worker massimi | Alta | Ciclo intero | Picco RSS |
|---:|---:|---:|---:|---:|
| 1.024 MiB | 16 | 36,461 s | 49,17 s | 4.008,2 MiB |
| 1.536 MiB | 16 | 34,077 s | 46,87 s | 4.035,9 MiB |
| 2.048 MiB | 12 | 34,307 s | 46,86 s | 4.034,6 MiB |
| 2.048 MiB | 16 | 30,752 s | 43,31 s | 4.270,5 MiB |

Ho scelto 1.536 MiB per contenere il picco senza imporre a tutte le macchine un limite fisso di 12 worker. La configurazione più veloce ha richiesto circa 235 MiB in più rispetto a quella scelta in queste prove singole. Per valutare la stabilità del risultato valgono le ripetizioni riportate in apertura.

### Costo della decisione e pressione di memoria

Un piccolo banco esterno riproduce i 1.191 conteggi di triangoli grezzi della prima Bassa in ordine di inizio elaborazione. Su 1.001 ripetizioni la mediana della stima, suddivisione e ordinamento è 28 µs con RAM costante e 147 µs con sette letture reali della RAM. Il percentile 95 con le letture è 159 µs. Sono esclusi creazione dei thread, tessellazione, copie delle strutture del documento e pubblicazione. Il banco verifica anche 100.000 combinazioni deterministiche di costi, capienza e parallelismo.

Una sonda esterna ha simulato esclusivamente la disponibilità letta dal pianificatore sul 2550. Ha indicato un byte, poi RAM sconosciuta, 1 GiB, 2 GiB e infine il valore reale. I 19 lotti sono passati da un solo worker a un massimo di 4, poi 8 e infine 16. Nessun corpo saltato. La prova verifica il recupero del parallelismo senza provocare un esaurimento fisico della RAM. I tempi di questa prova concorrente con CTest sono esclusi dalle mediane.

## Controlli finali

- Il runner in Bassa verifica il ritorno alla geometria e alla mesh iniziali. In tutti i cicli comparativi risultano 2.416.629 triangoli e 72.417.318 byte di mesh in Bassa, 114.164.773 triangoli e 3.029.585.200 byte in Alta.
- Per 9C, solo kernel 9D, 9D completa e pressione simulata ho confrontato i multinsiemi di 3.573 impronte a 64 bit per ciclo, includendo livello, numero di facce e triangoli. Corrispondono in tutti i casi. Le impronte percorrono in ordine punti, normali, UV, connettività dei triangoli e polilinee dei bordi del kernel. Questo controllo rileva variazioni di contenuto indipendentemente dall’ordine di completamento dei worker. Non è un confronto esaustivo di ogni possibile modello.
- Ricompilati ForgeCAD, runner e anteprima ribbon. Su Linux CTest ha eseguito 278 prove e saltato quella degli uniform OpenGL nel contesto fuori schermo. La stessa prova è passata su Wayland. Totale 279 su 279, con 615 verifiche su 615 nella suite di confronto OpenCASCADE. Superati anche cache OpenGL, anteprime materiali e spazio di lavoro Vulkan. Nel ciclo grafico separato sul 2550 con Quadro RTX 3000 i byte delle pagine dedicate alle mesh passano da 2.509.272.174 in Alta a zero al ritorno in Bassa. Sono pagine RAM, non un contatore VRAM.
- Le dodici prove mirate del tassellatore passano sia con AddressSanitizer, LeakSanitizer e UndefinedBehaviorSanitizer sia con ThreadSanitizer. Il controllo di memoria nativa passa con i primi tre. Le prove permanenti includono un toro e il confronto delle coordinate UV, il lotto vuoto, budget e stime al limite, costi eccessivi e lettura RAM sconosciuta.
- Mappa rigenerata e verificata su 470 unità, 970 file e 14.412 relazioni. Controllati i collegamenti del viewport e dei test a `estimate` e `plan`, e le chiamate al tassellatore.
- MinGW-w64 ha compilato per Windows x64 il tassellatore e i test di memoria con il pianificatore. Restano da verificare la GUI e l’esecuzione native su Windows e macOS, altri assiemi con distribuzioni diverse dal 2550 e il comportamento sotto pressione fisica prolungata.

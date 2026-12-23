# ForgeCAD · Quanto costa scegliere una rappresentazione

21 dicembre 2026 · Priorità 8 · Linux Release · codice di riferimento `bda227c`

**La prima opportunità di risparmio è la lettura della RAM nei piccoli lotti ripetuti.** La seconda è la sincronizzazione fra thread nelle richieste molto economiche. Nel test a un thread, decidere se attraversare il BVH o preparare una faccia richiede normalmente pochi nanosecondi. Una strategia scelta troppo presto o troppo tardi può costare molto di più.

## Che cosa abbiamo misurato

Il riferimento è lo studio `ForgeCAD_studio_rappresentazioni_adattive.md` con `kit/selettore/Misura_leggero.cpp` di `ForgeCAD_contesto_chat.zip`. Le sonde esterne usano i sorgenti correnti e la libreria Release del kernel. Nessuna modifica alle strategie di produzione. Le cifre valgono per la macchina e i casi misurati.

1. **Decisione pura.** Si registrano i dati osservati e la scelta già presa. Si confrontano il selettore eseguito sui dati e la lettura della scelta registrata senza svolgere nuovamente la geometria. Il risultato è una stima del costo incrementale in condizioni favorevoli alla cache della CPU.
2. **Percorso completo.** Si sostituisce una decisione per volta o entrambe con la registrazione. Si mantengono lo stesso istante di costruzione dell’albero, le stesse preparazioni delle facce, le ricerche, le intersezioni e le classificazioni. Un’altra coppia separa il costo del campionamento della memoria. Le modalità fisse misurano il costo di scegliere la strategia sbagliata.
3. **Costo operativo.** Si cronometrano anche la rappresentazione selezionata, la costruzione degli indici, la sincronizzazione, l’allocazione, il rilascio, l’accesso al sistema operativo e al driver. Nei test isolati si usa il tempo CPU del thread. Nelle prove parallele si distinguono CPU cumulata e durata trascorsa.

## 1 · Selettore dei raggi e riuso delle facce

Venti scenari con 6.173 raggi e 4.751 consultazioni del criterio di promozione per passaggio completo. Tre processi con 24 rotazioni ciascuno, otto modalità, un core. Il controllo della geometria usa la scansione diretta come riferimento e verifica presenza dell’impatto, ID e parametro bit per bit. La prova verifica anche dimensione dell’albero, classificatori, riusi e rilascio delle prenotazioni. Nella ripetizione isolata tutte le scelte sono state riprodotte, comprese le mancate intersezioni.

| Caso | Scelta filtro, ns/raggio | Promozione, ns/consultazione | CPU totale automatica, µs/raggio | Quota stimata delle due decisioni |
|---|---:|---:|---:|---:|
| Pila lungo X | 5,11 | 5,95 | 0,866 | 0,97% |
| Pila lungo Z | 9,52 | 1,42 | 6,474 | 0,16% |
| Pila a direzioni alterne | 5,03 | 2,73 | 3,676 | 0,19% |
| Griglia mista da 384 facce | 6,28 | 5,50 | 1,782 | 0,58% |
| Griglia da 6.144 facce | 6,10 | 5,55 | 6,782 | 0,15% |
| Piastra a 256 fori | 5,83 | 1,66 | 92,058 | 0,01% |
| STEP AP0730 | 7,36 | 4,01 | 420,809 | <0,01% |

La quota pesa la promozione per il numero effettivo di consultazioni. Il denominatore include il lavoro geometrico sul lotto con la stima di RAM già disponibile e l’indice lineare già costruito. La prova isolata del selettore usa i candidati registrati e simula l’esito positivo della costruzione nel punto previsto. Non cronometra la costruzione stessa. La misura integrale invece la include.

Su tutto il percorso, la mediana delle differenze percentuali appaiate fra automatico e ripetizione varia da −1,60% a +1,78% nei venti casi. In tutti e venti l’intervallo fra primo e terzo quartile comprende zero. Le differenze di codice macchina, l’accesso alle registrazioni e il rumore impediscono una stima precisa per sottrazione. La quota isolata sotto l’1% osservata qui non è un limite garantito.

### Il prezzo di una decisione sfavorevole

| Caso | Lineare | BVH forzato | Automatico |
|---|---:|---:|---:|
| Pila lungo Z | 6,27 | 8,73 | 6,47 |
| Pila lungo X | 6,79 | 0,81 | 0,87 |
| Pila alternata | 6,59 | 4,74 | 3,68 |
| Griglia, 1 raggio | 8,51 | 29,45 | 8,57 |
| Griglia, 34 raggi | 8,30 | 3,24 | 8,39 |
| Griglia, 35 raggi | 8,32 | 3,14 | 3,87 |

Tempi CPU in µs per raggio. I lotti da 34 e 35 usano la stessa sequenza iniziale. Il minimo di 35 richieste previste protegge i lotti cortissimi, ma su questa griglia da 384 facce ritarda una scelta vantaggiosa. Sulla pila lungo Z l’albero penalizza anche i lotti lunghi. Va considerata insieme la selettività, oltre alla numerosità.

## 2 · Memoria disponibile e proiezioni complete

`RayBatch::memoryLimit` legge il dato al massimo una volta per lotto quando il chiamante fornisce la funzione del sistema operativo. La prima classificazione idonea può richiederlo prima di sapere se una faccia sarà riutilizzata. Sulle pagine delle mesh esiste già un intervallo di campionamento di 500 ms. Sono percorsi diversi.

La lettura Linux isolata impiega 14,79 µs di CPU, la sola lettura della memoria residente del processo 7,08 µs. Per verificare l’impatto su `projectCurves` sono stati misurati 16 scenari in cinque modalità su uno e quattro thread. Sono stati controllati facce, intervalli, estremi, indicatori dei bordi, scarti, presenza dei certificati, gradi, nodi, poli e pesi. In un secondo esperimento a un thread, ogni serie parte a freddo e ripete la proiezione. La variante esterna mantiene per al massimo 100 ms il campione di RAM nello stesso thread.

| Proiezione | CPU corrente | Di cui lettura RAM | Quota mediana | Con riuso a 100 ms | Variazione appaiata |
|---|---:|---:|---:|---:|---:|
| Cubo, 1 curva | 118,09 µs | 18,80 µs | 15,95% | 97,10 µs | −18,29% |
| Cubo, 8 curve | 770,97 µs | 22,74 µs | 2,91% | 745,02 µs | −3,21% |
| Griglia da 384 facce, 1 curva | 291,34 µs | 23,91 µs | 8,11% | 253,28 µs | −11,76% |
| Griglia da 1.536 facce, 1 curva | 733,81 µs | 23,68 µs | 3,25% | 701,28 µs | −3,59% |
| AP0730, 1 curva | 5.439,02 µs | 49,08 µs | 0,91% | 5.475,15 µs | +0,52% |
| AP0730, 8 curve | 7.161,55 µs | 50,47 µs | 0,70% | 7.108,44 µs | −0,88% |

32 coppie per caso. Mediane di 64 proiezioni per serie sul cubo, 24 sulle griglie e 4 sullo STEP. Le variazioni sono mediane dei rapporti appaiati. I rapporti fra mediane possono dare percentuali diverse. Sul cubo con una curva il 50% centrale delle variazioni è fra −20,79% e −16,28%. Su AP0730 con una curva è fra −1,77% e +2,07%. Il riuso va validato sotto pressione, con memoria in rapida diminuzione e più operazioni simultanee. Non è stato attivato in ForgeCAD.

## 3 · Contenitori, topologia e adiacenze

Tempi mediani di CPU per operazione su un core. Le righe di costruzione comprendono riempimento e distruzione. I numeri delle copie includono il lavoro dovuto alla rappresentazione scelta.

| Prova | Percorso adattivo | Confronto |
|---|---:|---:|
| Un contorno | 2,34 ns | 8,71 ns con vettore |
| Due contorni | 14,72 ns | 17,63 ns con vettore |
| Quattro contorni | 31,78 ns | 29,23 ns con vettore |
| Sedici contorni | 74,22 ns | 66,29 ns con vettore |
| Decisione di condivisione delle sette tabelle a 8 KiB | 4,39 ns | 1,26 ns per leggere la decisione registrata |
| Copia di una piastra pubblicata con 256 fori | 29,80 ns | 168,66 µs per copia privata completa |
| Copia pubblicata e modifica di un vertice | 1,75 µs | La tabella dei vertici viene duplicata |
| Visita degli ID degli spigoli della stessa piastra | 3,28 µs | 6,95 µs con vettore di ID |

La prova di pubblicazione applica la formula del kernel a 32 insiemi di tabelle sintetiche, sia locali sia condivise. Il costo incrementale mediano è di circa 3 ns. La copia alla scrittura rinvia il costo al primo accesso mutabile. Il confronto non rappresenta una rigenerazione completa. La prova dei contorni conferma che il vantaggio si concentra nelle facce semplici.

### Quando si ripaga l’indice vertice–spigoli

Piastra a 256 fori. CPU in µs per sequenza, incluse preparazione e distruzione. La ripetizione usa dimensioni note in anticipo e costruisce lo stesso indice alla stessa richiesta. Il percorso solo scansione mantiene il riuso dell’ultima risposta. Verificati firma, ordine e byte dell’indice.

| Richieste | Automatico | Dimensioni preregistrate | Scansione |
|---:|---:|---:|---:|
| 5 | 255,97 | 215,63 | 176,01 |
| 6 | 209,03 | 234,98 | 203,17 |
| 8 | 202,09 | 197,82 | 267,54 |
| 16 | 205,67 | 206,96 | 575,92 |
| 128 | 201,19 | 200,72 | 4.341,38 |

A cinque richieste la costruzione al quinto accesso è prematura. A otto è già utile. Il costo della sola raccolta delle dimensioni è più incerto. A cinque richieste la differenza relativa appaiata ha mediana +2,75% con quartili −0,02% e +10,03%. Una previsione del numero di richieste residue sarebbe più utile di un aumento generalizzato della soglia.

## 4 · Cache, allocazioni e concorrenza

| Componente isolato | CPU mediana | Cosa comprende |
|---|---:|---|
| Formato di una mesh | 1,87 ns | Scelta fra canali diretti e indici a 16 o 32 bit su conteggi già noti |
| Soglia delle pagine | 0,45–1,60 ns | Sola regola a 64, 128 o 256 KiB nel ciclo sintetico |
| Soglia completa | 28,74 ns | Chiamata, orologio, mutex, contatori, quasi sempre con campione disponibile |
| Prenotazione e rilascio del budget | 29,09 ns | Prenotazione di 64 KiB senza prenotare pagine fisiche |
| Aggiornamento del tetto | 14,60 ns | Memoria disponibile già fornita |
| Scelta anteprima da espellere | 19 ns con 4 voci, 2,32 µs con 256 | Simulazione della formula e della scansione su mappa sintetica, esclusi lock e rilascio dei dati |
| Creazione e rilascio di 256 KiB | 1,29 µs | Mappatura senza scrivere nelle pagine |
| Stesso blocco con un byte scritto ogni 4 KiB | 49,50 µs | Include il primo accesso fisico alle pagine |

I valori prossimi a un nanosecondo risentono dell’ottimizzazione del compilatore e della disposizione dei dati. Il ciclo vuoto trattenendo il risultato costa circa 0,25 ns. La selezione di un formato richiede anche il conteggio dei punti e dei riferimenti, misurato separatamente sul 2550.

### Contesa indotta

21 rotazioni per scenario, thread fissati su core fisici distinti. Si eseguono chiamate consecutive alla stessa risorsa senza pause applicative. La CPU per operazione è la somma dei tempi dei thread divisa per il numero totale di chiamate. Il tempo trascorso per operazione, disponibile nei CSV, misura invece la capacità complessiva di elaborazione.

| CPU per operazione | 1 thread | 4 thread | 8 thread |
|---|---:|---:|---:|
| Lettura del budget condiviso | 16 ns | 222 ns | 492 ns |
| Prenotazione e rilascio | 33 ns | 454 ns | 1.287 ns |
| Soglia completa delle pagine | 32 ns | 336 ns | 1.095 ns |
| Lettura della RAM dal sistema | 16,80 µs | 21,14 µs | 24,09 µs |
| Raggio sul cubo, lotto condiviso | 0,73 µs | 0,88 µs | 1,31 µs |
| Raggio sul cubo, lotto per thread | 0,71 µs | 0,74 µs | 0,72 µs |

A otto thread sul cubo il tempo trascorso per raggio è di 204 ns con lotto condiviso, 186 ns con classificazione diretta e 119 ns con lotti privati. Sulla piastra a 256 fori, in 18 rotazioni, diventa rispettivamente 18,80, 29,22 e 17,97 µs. I test interrogano ripetutamente la stessa faccia dopo il riscaldamento. La preparazione dei classificatori e la RAM duplicata dai lotti privati sono escluse dal tratto cronometrato. Il risultato suggerisce di ridurre il costo del percorso condiviso per le facce semplici. Non giustifica duplicare sistematicamente le cache.

## 5 · Il 2550 completo su Vulkan

Quadro RTX 3000, documento da 1.200 elementi, 1.196 corpi validi nelle misure di riferimento. Quattro cicli Bassa → Alta → Bassa con 13 MiB inizialmente occupati sulla scheda. Due esecuzioni misurano il tempo trascorso con orologio monotono. Altre due misurano la sola CPU del thread che esegue ciascuna chiamata. Le durate delle funzioni sono sommate su tutti i thread. Ogni ciclo ha riprodotto la firma della mesh iniziale e conservato le identità geometriche. Al ritorno le pagine dedicate attive erano zero.

| Voce | Trascorso 1 / 2, ms | CPU 1 / 2, ms |
|---|---:|---:|
| Conteggio punti e riferimenti, scelta e verifica del formato e idoneità alle pagine | 1,55 / 1,70 | 11,03 / 11,21 |
| 3.241 decisioni sulle pagine, tolta la lettura RAM annidata | 1,37 / 1,95 | 4,32 / 4,21 |
| Tutte le letture di RAM disponibile nel processo, incluse quelle delle pagine | 19,32 / 21,10 | 13,90 / 14,19 |
| 7.038 prenotazioni GPU, incluse 35 interrogazioni del driver | 0,29 / 0,34 | 2,74 / 2,52 |
| **Totale delle voci sopra** | **22,53 / 25,09** | **31,99 / 32,12** |
| 3.107 mappature effettive | 31,11 / 37,32 | 30,44 / 28,99 |
| 3.107 rilasci effettivi | 84,87 / 104,83 | 84,98 / 84,61 |
| 203 avanzamenti per i trasferimenti grafici | 189,74 / 159,19 | 2,41 / 1,85 |

Le ultime tre righe sono lavoro eseguito dopo la decisione. La somma evita di contare due volte le letture RAM della soglia. Anche le prenotazioni GPU includono il costo di consultazione del driver. Mancano nella somma le altre decisioni del kernel e il lavoro della GPU. L’orologio CPU è più costoso di quello monotono. In un milione di intervalli vuoti sono stati rilevati circa 195 ns per intervallo CPU. I dati lordi comprendono l’effetto delle sonde, particolarmente visibile per le operazioni molto brevi. Non si può ricavare l’attesa sottraendo colonne di esecuzioni diverse.

Durata dei quattro processi 74,67, 80,01, 71,44 e 72,11 s. Nelle ultime due prove il tempo CPU complessivo utente più sistema è 609,74 e 626,53 s. Le voci strumentate totalizzano rispettivamente lo 0,00525% e lo 0,00513% della CPU. È un ordine di grandezza relativo a quelle voci sul 2550. Il risultato non rappresenta una percentuale globale di tutte le politiche di ForgeCAD né un guadagno ottenibile disattivandole.

**Prova distinta sotto pressione reale.** Una prima esecuzione è partita con 1.534 MiB già occupati sulla GPU. La protezione ha rifiutato Alta. Le cinque riprove hanno richiesto 8,20 ms trascorsi su 8,41 ms complessivi di prenotazione. Il tentativo interrotto è escluso dalle quattro esecuzioni complete. Nessuna soglia di sicurezza modificata.

## 6 · Interventi che meritano un confronto separato

1. **Campionamento della RAM nei piccoli lotti.** Valutare un campione condiviso di breve durata, invalidazione immediata sotto pressione e nuove letture per grandi prenotazioni. Controllare il comportamento con campioni mancanti e più lotti simultanei. I 100 ms della sonda sono un valore sperimentale.
2. **Concorrenza.** Verificare su proiezioni reali la contesa del budget e l’accesso ai classificatori già pubblicati. Confrontare lotti condivisi e informazioni locali di sola lettura tenendo anche il conto della memoria duplicata.
3. **Costo di costruzione.** Confrontare soglie diverse per griglie, pile, raggi obliqui e lotti da 4 a 64 richieste. Stimare il lavoro residuo prima di costruire un indice di adiacenza o BVH.
4. **Grandi assiemi.** Conservare per ora le scelte di formato e di memoria. Misurare separatamente raffinamento geometrico, byte temporanei per corpo e numero di worker, dove è più probabile recuperare tempo e memoria.

## Riproducibilità e confini

Linux x86-64, Xeon W-10885M, GCC 16.2.1, Qt 6.12.1, profilo CPU powersave. Il kernel è compilato con ottimizzazione O2 e contrazione delle operazioni in virgola mobile disabilitata. Le prove a un core sono fissate alla CPU logica 4. Le proiezioni complete usano l’affinità 2–5. I test sintetici concorrenti usano i primi 1, 4 e 8 core fisici. Le serie alternate ruotano l’ordine delle varianti. I microbenchmark dei contenitori sono letture separate e risentono della frequenza variabile. Il computer non era riservato in esclusiva. Durante parte della prima prova grafica riuscita è stata verificata anche una sonda esterna.

Misure nuove su Linux. Non sono stati rieseguiti i benchmark nativi macOS e Windows, la suite CTest integrale o un confronto con altri CAD. Il percorso grafico misurato è Vulkan. Le formule di espulsione delle anteprime e il controllo del budget unificato sono simulazioni CPU. Il benchmark del corpo copia le tabelle nella memoria del kernel e non simula un’intera operazione Undo. Le prove di raggi usano l’indice di base già pronto. Le proiezioni complete includono la costruzione dell’indice. Il pacchetto contiene script e dati per controllare i risultati. Non include modelli, eseguibili o copie della libreria.

- AP0730-REV00.STEP · SHA-256 `1f5d2c4474a841d10376a8292b1222e4594395b5b65e111ecb60eb0c3b5dbbbc`
- 2550_ASSIEME-ST5674-COMPLETO.prt · SHA-256 `5b3d658321f460e826ff1e3c1415054f003ebc03325aa9e69da2a346be227791`

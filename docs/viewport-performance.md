# Viewport: assi, piani, selezione e GPU

## Quote, pannello vincoli e cronologia del 19 dicembre 2026

Il riferimento è la versione già ottimizzata per scena, annotazioni e gradi
di libertà descritta sotto. Le due versioni sono state rimisurate sulla
stessa macchina, con la stessa scena e la stessa scala per ciascuna coppia.
Il pannello dei vincoli resta aperto nella finestra completa.

### Cadenza nella finestra completa

| Gesto | Mac FPS prima | Mac FPS dopo | Mac p95 ms dopo | Linux FPS prima | Linux FPS dopo | Linux p95 ms dopo |
|---|---:|---:|---:|---:|---:|---:|
| Pan | 92,78 | 99,98 | 10,97 | 119,87 | 118,56 | 12,23 |
| Zoom diretto | 91,81 | 99,91 | 10,91 | 123,79 | 121,06 | 10,77 |
| Trascinamento | 59,87 | 61,71 | 18,59 | 61,56 | 65,25 | 16,82 |
| Quota | 16,19 | 59,37 | 19,86 | 20,42 | 66,98 | 17,35 |
| Zoom diretto variabile | 60,13 | 62,79 | 22,56 | 118,03 | 115,47 | 15,13 |
| Trascinamento variabile | 61,30 | 65,52 | 17,48 | 70,37 | 76,40 | 14,94 |

Nelle due serie dopo la modifica le quote misurano 59,30 e 59,43 FPS sul Mac,
65,40 e 68,55 su Linux. Gli intervalli oltre 25 ms nelle due serie
di quote passano da 64 a 0 sul Mac e da 80 a 0 su Linux.
Per mantenere 60 FPS ogni intervallo dovrebbe restare entro 16,67 ms.
Il p95 indica il tempo entro cui si completa il 95% degli intervalli.
In questa prova il Mac si ferma a 59,37 FPS di media sulle quote e Linux
arriva a 66,98. Entrambi superano il budget di tempo al p95. Su Linux
pan e zoom diretto perdono rispettivamente circa l'1% e il 2% di FPS.
Con due serie per versione è difficile distinguere variazioni così piccole
dalle normali oscillazioni fra le prove.
[Serie e conteggi](history/schizzo-quote-cadenza-2026-12-19.csv).

La sonda Release conta una volta la fine della pittura Qt delle annotazioni
dopo il segnale di invio della scena. Questi FPS applicativi possono superare
la frequenza del monitor. Sono escluse composizione del desktop e scansione
fisica. Più eventi possono confluire in uno stesso fotogramma. Si alternano
due valori tramite `setConstraintValue`, senza aprire la finestra di input
a ogni modifica. Il costo comprende l'aggiornamento della cronologia e
del pannello, con la normale rigenerazione dei dipendenti a fine schizzo
esclusa dal tempo del gesto.

Il timer Qt richiede un evento ogni 8 ms per 2,3 s. Scartati i primi
300 ms, si dividono gli intervalli per la durata complessiva. Le prime
quattro righe sono medie delle due frequenze e dei due p95 per versione
nell'ordine prima, dopo, dopo, prima. Le due traiettorie variabili sono
quelle della prova precedente, una serie per versione.

- MacBook Air M1, Metal, Retina 2×, alimentazione da rete, risparmio
  disattivato e swap a zero. Vista nella finestra di 784×755 punti.
- Linux, Quadro RTX 3000 con Vulkan, alimentazione da rete, scala 1×.
  Il blocco dello schermo interrompeva i fotogrammi della sessione fisica.
  Entrambe le versioni girano sotto KWin Wayland virtuale con GPU reale,
  vista di 792×800 punti. Il confronto vale all'interno di questa coppia.
- MSAA 4× su entrambi. Piastra e 16 cilindri al 50% di opacità, 17.556
  triangoli su Mac e 17.558 su Linux. I 25 profili combinano coincidenze,
  parallelismi, perpendicolarità, uguaglianze, punti medi e diametri.
  Ci sono 600 variabili, 373 vincoli e due gradi liberi. La quota aggiunge
  il 374° vincolo e lascia un grado libero.

### Tempi per singolo evento

Mediane in millisecondi dall'input alla fine del disegno Qt. I primi
otto eventi di ogni gesto sono esclusi. Le viste isolate di 1280×720
punti usano 16 eventi misurati per serie, la finestra completa 12.
I 16 profili partono da 384 variabili e 238 vincoli. Per 25 profili
isolati si fa la media di due mediane per versione in ordine prima,
dopo, dopo, prima. Gli altri casi hanno una serie per versione.
La scena comprende il tempo tra fine input e segnale di invio,
inclusa l'attesa della GUI. Analisi e risoluzione sono interne al gesto.
Le mediane delle fasi non si sommano.
[960 eventi, 64 aggregati](history/schizzo-quote-2026-12-19.csv).

| Profili | Misura | Mac prima | Mac dopo | Δ Mac | Linux prima | Linux dopo | Δ Linux |
|---|---|---:|---:|---:|---:|---:|---:|
| 16 | Pan | 13,17 | 12,84 | -2,5% | 3,20 | 3,26 | +1,9% |
| 16 | Zoom diretto | 12,74 | 13,00 | +2,0% | 3,34 | 3,09 | -7,5% |
| 16 | Trascinamento | 15,80 | 15,77 | -0,2% | 6,46 | 6,54 | +1,2% |
| 16 | Quota | 15,72 | 15,42 | -1,9% | 7,17 | 6,55 | -8,6% |
| 25 | Pan | 13,22 | 13,68 | +3,4% | 4,35 | 4,04 | -7,0% |
| 25 | Zoom diretto | 13,48 | 13,34 | -1,0% | 4,49 | 4,42 | -1,7% |
| 25 | Trascinamento | 17,93 | 17,30 | -3,5% | 10,21 | 9,06 | -11,2% |
| 25 | Quota | 18,71 | 17,29 | -7,6% | 11,75 | 10,32 | -12,1% |
| 25, finestra completa | Pan | 13,44 | 13,09 | -2,6% | 5,06 | 4,73 | -6,5% |
| 25, finestra completa | Zoom diretto | 13,34 | 13,23 | -0,8% | 5,02 | 4,53 | -9,8% |
| 25, finestra completa | Trascinamento | 17,22 | 16,62 | -3,5% | 10,58 | 9,68 | -8,5% |
| 25, finestra completa | Quota | 35,50 | 18,92 | -46,7% | 26,48 | 9,31 | -64,8% |
| 25, finestra completa | Input quota | 8,89 | 3,86 | -56,6% | 11,14 | 4,58 | -58,9% |
| 25, finestra completa | Scena quota | 22,78 | 10,96 | -51,9% | 12,88 | 2,61 | -79,7% |
| 25, finestra completa | Paint quota | 3,83 | 3,84 | +0,3% | 2,16 | 2,08 | -3,7% |
| 25, finestra completa | Analisi durante il trascinamento | 1,12 | 0,62 | -45,0% | 1,21 | 0,68 | -44,1% |
| 25, finestra completa | Analisi durante la quota | 1,12 | 0,61 | -45,3% | 1,25 | 0,67 | -46,8% |
| 25, finestra completa | Risoluzione durante la quota | 2,27 | 2,13 | -6,3% | 2,66 | 2,55 | -4,3% |

### Cosa cambia e cosa è stato verificato

- Il pannello aggiorna le righe in posizione e conserva pulsanti e misure
  del testo. Rilegge le descrizioni con riferimenti esterni, curve,
  ripetizioni o Pierce. Calcola i residui in gruppo e mantiene aggiornati
  selezione, filtri, errori e suggerimenti. Le quote e i simboli condividono
  le informazioni sulle annotazioni dello stesso fotogramma.
- Una quota locale conserva l'albero quando le sue voci e il cursore
  restano invariati. Ogni modifica riuscita mantiene la propria voce
  nella cronologia. Appoggi, riferimenti esterni e ricostruzioni pendenti
  seguono il percorso completo. Rimangono entrambe le risoluzioni e le
  stesse tolleranze. La QR evita operazioni sulle colonne inattive.
- Confronto prima/dopo per sistema su coordinate in formato esadecimale,
  rango e stato di ogni segmento e cerchio, incluso il riscaldamento.
  Nessuna differenza. Residuo massimo nelle prove singole
  6.75e-12. Su ciascun sistema 3.000 matrici di confronto
  con la QR precedente, con proiezioni e classificazioni identiche.
- Dodici acquisizioni per sistema, tre per gesto, confrontate pixel per
  pixel nella vista isolata. Nessuna differenza sui 496 marcatori né nel
  resto delle immagini, a 2560×1440 su Mac e 1280×720 su Linux.
- In finestra completa, 20 quote successive, 20 annullamenti, 20 ripristini
  e una nuova modifica dopo Annulla. Verificati i 17 solidi, il conteggio
  delle righe, la quota visualizzata, il rango 599 e le 600 coordinate.
  Il test di regressione in `tests/test_sketch_build_diagnostic.h` copre anche
  selezione, indici filtrati, errori e interruzione dei riferimenti.
  AddressSanitizer sul Mac ha rilevato un accesso alla cache durante la
  distruzione della lista. La disconnessione preventiva dei segnali del
  modello ha superato la ripetizione del test. Su Linux, dopo aver
  ricompilato la GUI per includere il controllo sui riferimenti esterni,
  sono passati tutti i 40 test selezionati su schizzi, algebra e cronologia.

## Scena, annotazioni e gradi di libertà del 19 dicembre 2026

Nella finestra completa con 17 solidi e 373 vincoli il trascinamento
passa da 20,11 a 60,00 fotogrammi/s sul Mac e da 22,51 a 61,71 su Linux.
La media raggiunge 60 su entrambi, ma il 95° percentile degli intervalli
tra fotogrammi resta sopra 16,67 ms. Le modifiche di quota con il
pannello aperto restano il caso più lento.

### Frequenza durante il movimento continuo

Le colonne FPS contano i fotogrammi completati dall’applicazione.
Le colonne p95 riportano in millisecondi il 95° percentile degli
intervalli dopo le modifiche. Un intervallo più basso è migliore.

| Gesto | Mac FPS prima | Mac FPS dopo | Mac p95 ms | Linux FPS prima | Linux FPS dopo | Linux p95 ms |
|---|---:|---:|---:|---:|---:|---:|
| Pan | 33,17 | 94,20 | 11,65 | 49,58 | 121,77 | 11,11 |
| Zoom diretto | 32,14 | 93,77 | 11,64 | 45,44 | 120,86 | 11,40 |
| Trascinamento | 20,11 | 60,00 | 18,95 | 22,51 | 61,71 | 17,66 |
| Quota | 8,78 | 16,16 | 66,29 | 10,56 | 19,99 | 51,93 |
| Zoom diretto variabile | 32,79 | 60,39 | 23,12 | 56,98 | 117,98 | 16,50 |
| Trascinamento variabile | 19,93 | 61,91 | 17,43 | 23,64 | 71,99 | 16,34 |

Per ogni fotogramma la sonda aspetta il segnale di invio della scena e
conta una sola volta la fine della pittura Qt delle annotazioni. Pertanto
i valori possono superare la frequenza fisica dello schermo. La misura
esclude il tempo del compositore di sistema e la scansione del pannello.
Un evento può arrivare mentre la GPU sta ancora elaborando la scena
precedente. La frequenza a regime e la latenza del singolo gesto
rispondono quindi a domande diverse.

- Timer Qt preciso con periodo richiesto di 8 ms per 2,3 s a gesto.
  Si escludono i primi 300 ms e si divide il numero di intervalli
  successivi per la loro durata totale. I conteggi di eventi includono
  il riscaldamento. La cadenza effettiva dipende dalla disponibilità
  del thread della GUI. Più eventi possono convergere in un solo frame.
- Quattro serie in ordine prima, dopo, dopo, prima. La tabella usa la
  media delle due frequenze e la media dei due p95 per versione.
  Il trascinamento dopo le modifiche misura 60,06 e 59,94 sul Mac,
  61,78 e 61,64 su Linux. Le prime prove alternano due spostamenti di
  trascinamento, due versi dello zoom diretto e due valori di quota.
- Nelle due righe aggiuntive, una serie per versione, lo zoom cambia
  verso ogni 20 eventi e il trascinamento segue due onde triangolari
  di periodo 48 e 32 eventi, ampiezza 12 e 8 pixel logici. Il costo dei
  simboli dipende anche da quante posizioni frazionarie si possono
  riusare. Sul Mac lo zoom variabile supera 60 FPS di poco, con p95
  a 23,12 ms. [Dati delle prove continue](history/schizzo-cadenza-2026-12-19.csv).

### Tempi dei singoli eventi

Stessa sonda Release usata nella prova precedente, con il riferimento
già ottimizzato per Cholesky e simboli diretti. Entrambi i portatili
erano collegati alla rete elettrica. Le misure iniziali sono state
ripetute, perché Linux era a batteria nella prova precedente.
MacBook Air M1 con Metal, risparmio disattivato, swap a zero e Retina 2×.
Linux Wayland con Quadro RTX 3000, Vulkan e scala 1×. MSAA 4× su entrambi.
Le misure sono confrontabili prima e dopo per lo stesso sistema.

La piastra e 16 cilindri al 50% di opacità comprendono 17.556 triangoli
sul Mac e 17.558 su Linux. I profili collegati hanno 238 o 373 vincoli,
384 o 600 variabili e due gradi di libertà. La modifica di quota aggiunge
un vincolo e lascia un grado libero. La vista isolata misura 1280×720
punti logici. Nella finestra completa con pannello vincoli la vista
misura 784×755 sul Mac e 776×798 su Linux.

Mediane in millisecondi dall’evento alla fine del disegno Qt, dopo
otto eventi di riscaldamento. Si raccolgono 16 eventi nella vista
isolata e 12 in finestra completa. Per 25 profili isolati si usa la
media delle mediane di due serie per versione in ordine prima, dopo,
dopo, prima. Gli altri casi hanno una serie per versione. Le righe di
analisi, risoluzione e pittura sono misure interne allo stesso evento.
Le mediane non sono additive. Sono esclusi il tempo di visualizzazione
fisica e la rigenerazione delle lavorazioni successive.

| Profili | Operazione | Mac prima | Mac dopo | Δ Mac | Linux prima | Linux dopo | Δ Linux |
|---|---|---:|---:|---:|---:|---:|---:|
| 16 | Pan | 22,06 | 12,72 | -42,3% | 9,50 | 3,17 | -66,6% |
| 16 | Zoom diretto | 22,42 | 12,80 | -42,9% | 9,39 | 3,33 | -64,5% |
| 16 | Trascinamento | 29,00 | 15,23 | -47,5% | 17,47 | 6,25 | -64,2% |
| 16 | Quota | 29,70 | 15,85 | -46,6% | 21,85 | 8,48 | -61,2% |
| 16 | Analisi durante il trascinamento | 4,49 | 0,54 | -88,0% | 4,60 | 0,59 | -87,2% |
| 16 | Analisi durante la quota | 4,58 | 0,53 | -88,5% | 4,96 | 0,58 | -88,2% |
| 16 | Risoluzione durante il trascinamento | 1,46 | 1,46 | +0,3% | 1,64 | 1,68 | +2,6% |
| 16 | Risoluzione durante la quota | 1,22 | 1,22 | +0,1% | 1,39 | 1,41 | +1,8% |
| 16 | Paint Qt durante il pan | 6,86 | 1,17 | -82,9% | 3,32 | 0,86 | -74,1% |
| 16 | Paint Qt durante il trascinamento | 7,10 | 1,17 | -83,5% | 3,40 | 0,86 | -74,7% |
| 25 | Pan | 28,02 | 13,36 | -52,3% | 12,80 | 4,08 | -68,1% |
| 25 | Zoom diretto | 28,45 | 13,48 | -52,6% | 12,93 | 4,37 | -66,2% |
| 25 | Trascinamento | 48,51 | 17,88 | -63,1% | 37,62 | 9,93 | -73,6% |
| 25 | Quota | 48,64 | 18,62 | -61,7% | 40,00 | 11,05 | -72,4% |
| 25 | Analisi durante il trascinamento | 16,91 | 1,12 | -93,4% | 17,57 | 1,23 | -93,0% |
| 25 | Analisi durante la quota | 16,46 | 1,10 | -93,3% | 18,06 | 1,20 | -93,3% |
| 25 | Risoluzione durante il trascinamento | 2,81 | 2,80 | -0,2% | 3,29 | 3,38 | +2,8% |
| 25 | Risoluzione durante la quota | 2,27 | 2,26 | -0,4% | 2,66 | 2,71 | +1,9% |
| 25 | Paint Qt durante il pan | 10,93 | 1,69 | -84,6% | 5,05 | 1,22 | -75,9% |
| 25 | Paint Qt durante il trascinamento | 10,98 | 1,70 | -84,5% | 4,91 | 1,29 | -73,7% |
| 25, finestra completa | Pan | 27,41 | 12,79 | -53,3% | 13,99 | 4,94 | -64,7% |
| 25, finestra completa | Zoom diretto | 27,85 | 12,94 | -53,5% | 13,81 | 4,75 | -65,6% |
| 25, finestra completa | Trascinamento | 45,96 | 17,35 | -62,2% | 35,80 | 10,65 | -70,3% |
| 25, finestra completa | Quota | 73,47 | 35,84 | -51,2% | 57,08 | 28,91 | -49,4% |
| 25, finestra completa | Analisi durante il trascinamento | 14,44 | 1,12 | -92,2% | 17,64 | 1,24 | -93,0% |
| 25, finestra completa | Analisi durante la quota | 17,27 | 1,12 | -93,5% | 17,63 | 1,27 | -92,8% |
| 25, finestra completa | Risoluzione durante il trascinamento | 2,81 | 2,79 | -0,7% | 3,29 | 3,36 | +2,3% |
| 25, finestra completa | Risoluzione durante la quota | 2,28 | 2,29 | +0,3% | 2,68 | 3,01 | +12,4% |
| 25, finestra completa | Paint Qt durante il pan | 11,74 | 2,49 | -78,8% | 6,41 | 2,05 | -68,0% |
| 25, finestra completa | Paint Qt durante il trascinamento | 12,12 | 2,50 | -79,4% | 6,19 | 2,02 | -67,4% |

[Dettaglio dei 960 eventi per serie](history/schizzo-60fps-2026-12-19.csv).
Il trascinamento in finestra completa sul Mac richiede ancora 17,35 ms
per evento isolato, pur raggiungendo 60 FPS medi a regime. La quota
invia due risoluzioni per modifica e conserva la cronologia e gli
aggiornamenti del documento. In finestra completa su Linux il tempo
di risoluzione della quota è aumentato da 2,68 a 3,01 ms mentre
il tempo totale è sceso da 57,08 a 28,91 ms. La sonda non isola
tutto il lavoro dei pannelli dal resto della GUI.

### Implementazione e verifiche

- In `cad_bgfx_viewport.cpp` Metal e Vulkan usano il thread di rendering
  bgfx. Quando ci sono facce traslucide in schizzo, Qt prepara le
  annotazioni dopo l’invio GPU, nello stesso giro della GUI. Resta una
  sola lettura pendente per vista. I primi due avanzamenti della
  lettura non aggiungono un ritardo fisso. In `forgeCad2026_viewport_frame.cpp`
  i segmenti consecutivi condividono la proiezione dell’estremo comune.
- `cad_constraints` e `forgeCad2026_viewport_sketch.cpp` calcolano le
  ancore di tutti i simboli con una sola parametrizzazione. In
  `forgeCad2026_viewport_render.cpp` il motore raster riusa i simboli
  a partire da 64 elementi. La cache da 16 MiB per thread tiene conto
  di font, DPI, scala, opzioni di disegno, testo, dimensione e posizione
  frazionaria a 1/256 di pixel fisico. Selezione e hover mantengono il
  disegno diretto. Nessuna modifica alle coordinate di selezione.
- In `kernel/fk_constraint_linear.h` una QR con rotazioni di Givens
  ricostruisce solo le direzioni libere delle componenti grandi quasi
  determinate. Gram-Schmidt a due passate resta il riferimento per
  dipendenze, rischio di malcondizionamento, proiezioni vicine alla
  soglia o troppe rotazioni. Restano invariati soluzione geometrica
  in double, tolleranze e criteri di classificazione.
- Confronto di rango, stati dei segmenti e dei cerchi, estremi e punti
  di controllo in formato esadecimale a ogni passo di trascinamento
  e quota, incluso il riscaldamento. Risultati identici tra versioni
  sullo stesso sistema, propagazione fino all’ultimo profilo,
  residuo massimo 6,75 × 10⁻¹². Su ciascun sistema altre 3.000 matrici
  con 404.994 coordinate hanno dato rango e classificazione identici,
  scarto massimo delle proiezioni 1,56 × 10⁻¹⁵.
- Confronto a parte di 12 immagini per sistema, tre per gesto con 25
  profili. In ciascuna ci sono 496 simboli di vincolo. Nessuna differenza
  fuori dai riquadri dei simboli estesi di due punti logici. Scarto
  massimo fra immagini, calcolato come somma delle differenze assolute
  RGBA divisa per la somma dei canali originali, inferiore a 0,0061%
  sul Mac a 2560×1440 e a 0,034% su Linux a 1280×720. Nessun pixel con
  differenza di canale superiore a 12 su 255 sul Mac. Su Linux fino a
  560 pixel su 921.600 superano 12, tutti nelle aree dei simboli.
  Il test permanente confronta anche i simboli col disegno vettoriale
  a 1×, 1,5× e 2×.
- Copia Mac separata `forgecad-release/MacOsCad-Retina-Scena.app`
  con firma locale verificata, prova Metal, ancore e pixel, anteprime
  di estrusione e rivoluzione, cambio scheda e anteprima file riusciti.
  Il bundle è costruito dalla Release del Mac con le unità modificate
  ricompilate. I sorgenti del Mac e l’applicazione installata rimangono
  intatti.
- Release Linux ricompilata, prova Vulkan e 27 CTest su algebra,
  schizzo e vincoli superati. Test algebrico superato anche con
  ASan, LSan e UBSan. Anteprime, cambio scheda e apertura file
  verificati su Vulkan. Verifiche aggiuntive dei materiali superate
  su Vulkan e su Metal. Nella sonda temporanea Mac è stato necessario
  aspettare la visibilità del dialogo prima di eseguire il controllo.
- Prova di ray tracing e path tracing superata su Metal. Su Vulkan al
  primo avvio il confronto esatto dell’immagine dopo una modifica
  delle luci CAD è fallito. Lo stesso test è passato usando il renderer
  precedente e per tre esecuzioni consecutive sulla nuova Release,
  anche ripetendo la sequenza iniziale. La causa resta da identificare.
  Il test è separato dalle misure dello schizzo.
- Mappa aggiornata e verificata su 951 file e 14.153 relazioni, senza
  diagnostica di analisi. Controllati i collegamenti in ingresso e in
  uscita. Il passaggio delle annotazioni tramite callback è stato
  verificato nel sorgente, poiché la mappa non ne risolve la destinazione.

## Risolutore dei vincoli e composizione Qt del 19 dicembre 2026

Nella finestra completa con 17 solidi e 373 vincoli il trascinamento
passa da 78,16 a 45,97 ms sul Mac e da 123,14 a 66,62 ms su Linux.
Il tempo del solo risolutore scende rispettivamente da 26,25 a 2,80 ms
e da 51,46 a 6,05 ms. Il gesto resta sopra i 16,67 ms disponibili per
un aggiornamento a 60 Hz.

### Che cosa cambia

- In `kernel/fk_constraint_linear.h` la fattorizzazione di Cholesky
  delle componenti di almeno 32 righe lavora per colonne. Ogni coefficiente
  aggiorna una porzione contigua della riga di lavoro. Si saltano soltanto
  i contributi di coefficienti esattamente nulli. La sostituzione in avanti
  viene eseguita durante la fattorizzazione. L’ordine delle sottrazioni,
  il riordino per la banda stretta, la regolarizzazione globale, i controlli
  sui pivot e la precisione `double` rimangono invariati. Il percorso per
  righe resta disponibile per le componenti piccole, per il ripiego dalla
  banda e per il confronto numerico.
- In `forgeCad2026_viewport_sketch.cpp` le dimensioni dei testi uguali
  si calcolano una sola volta per elenco di simboli. La pila di simboli
  vicini usa una chiave a coordinate intere al posto di una stringa.
- In `cad_sketch_markers.h` e nei moduli di disegno e superficie della
  vista, gli schizzi con almeno 64 marcatori visibili conservano nel
  fotogramma Qt posizioni e testi dei vincoli, font, selezione ed elemento
  sotto il puntatore. Il disegno vettoriale diretto evita di serializzare
  e rileggere i simboli in QPicture. Le quote precedono i simboli, poi
  vengono le evidenziazioni. Le coordinate e la selezione del fotogramma
  restano stabili durante la lettura asincrona dalla GPU. Nessuna riduzione
  dei marcatori, della risoluzione o dell’antialiasing.

### Prove e limiti

Il riferimento è la versione con i gradi di libertà già ottimizzati.
Le due sonde Release ripetono lo stesso scenario in memoria della sezione
successiva, con gli stessi eventi e la stessa strumentazione. Le prove
preliminari in cui la sonda includeva ancora il vecchio risolutore sono
escluse. Le serie finali comprendono 960 eventi misurati. La piastra e
i 16 cilindri sono visibili al 50%. I 16 e i 25 profili hanno 238 e 373
vincoli rispettivamente. La modifica della quota ne aggiunge uno.

- MacBook Air M1 su rete, risparmio energetico disattivato, swap a zero,
  Metal e Retina 2×. Linux con Quadro RTX 3000 su batteria, Vulkan e
  Wayland 1×. MSAA 4× su entrambi. La vista isolata misura 1280×720
  punti logici, quella nella finestra completa con pannello vincoli
  misura 784×755 sul Mac e 776×798 su Linux.
- Mediane in ms su 16 eventi nella vista isolata e 12 nella finestra
  completa dopo 8 di riscaldamento. Con 25 profili nella vista isolata
  si riporta la media delle mediane di due serie per versione, in ordine
  prima, dopo, dopo, prima. Gli altri casi hanno una serie per versione.
  Le percentuali sono calcolate prima dell’arrotondamento.
- Tempi dall’evento sintetico o dalla modifica di quota fino al termine
  del disegno Qt. Le righe di analisi, risoluzione e paint sono misure
  interne allo stesso evento. Il paint Qt misura il solo disegno delle
  annotazioni. Le mediane non sono additive. Sono esclusi la presentazione
  fisica a monitor e la rigenerazione delle lavorazioni successive.
- Il pan nella finestra completa Linux include 6,27 ms di gestione
  dell’input prima e 0,04 ms dopo. Il guadagno complessivo del pan non
  è quindi attribuibile interamente al disegno. Nella vista isolata a
  25 profili il paint del pan diminuisce del 15,9% sul Mac e del 30,5%
  su Linux. Durante pan e zoom i contatori del risolutore sono a zero.
- I confronti prima e dopo su ciascuna piattaforma hanno dato lo stesso
  rango, lo stesso stato per ogni segmento e cerchio e le stesse coordinate
  di tutti gli estremi e punti di controllo a ogni passo di trascinamento
  e di quota, incluso il riscaldamento. La modifica raggiunge l’ultimo
  profilo e il residuo massimo osservato è 6,75 × 10⁻¹².
- Una prova differenziale su 3.000 matrici per sistema ha confrontato
  l’intero vettore del passo prima e dopo con uguaglianza esatta, anche
  con righe ridondanti, banda riordinata e matrici piene. I campioni
  generati localmente comprendono 206.695 valori sul Mac e 207.450 su
  Linux. I test permanenti confrontano anche il percorso per righe e la
  composizione dei simboli dopo una modifica di camera e selezione.
- App e test Linux Release ricompilati, 27 CTest superati. Il test di
  algebra passa anche con AddressSanitizer, LeakSanitizer e UBSan. Sul
  Mac passano il test di algebra e le prove Metal con cambio scheda e
  anteprime. I test grafici controllano i marcatori e confrontano i
  simboli con il disegno vettoriale diretto a 1×, 1,5× e 2×.
  I due eseguibili superano la verifica del renderer. Sul Mac la copia
  firmata localmente è `forgecad-release/MacOsCad-Retina-Solver.app`.
  La versione installata resta invariata.

### Tempi prima e dopo

| Profili | Voce | Mac prima | Mac dopo | Δ Mac | Linux prima | Linux dopo | Δ Linux |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 16 | Pan | 26,38 | 22,30 | -15,5% | 27,37 | 16,25 | -40,6% |
| 16 | Zoom diretto | 26,82 | 22,51 | -16,1% | 26,60 | 20,87 | -21,5% |
| 16 | Trascinamento | 38,60 | 29,23 | -24,3% | 52,93 | 32,38 | -38,8% |
| 16 | Quota | 37,31 | 29,72 | -20,3% | 47,43 | 33,18 | -30,0% |
| 16 | Analisi durante il trascinamento | 4,50 | 4,50 | +0,1% | 8,88 | 8,66 | -2,4% |
| 16 | Analisi durante la quota | 4,59 | 4,60 | +0,0% | 8,88 | 8,84 | -0,5% |
| 16 | Risoluzione durante il trascinamento | 6,86 | 1,45 | -78,9% | 15,58 | 3,23 | -79,2% |
| 16 | Risoluzione durante la quota | 4,56 | 1,22 | -73,3% | 9,93 | 2,67 | -73,1% |
| 16 | Paint Qt durante il pan | 8,19 | 6,91 | -15,6% | 9,02 | 6,50 | -27,9% |
| 16 | Paint Qt durante il trascinamento | 8,38 | 7,10 | -15,3% | 9,33 | 6,38 | -31,6% |
| 25 | Pan | 34,45 | 28,10 | -18,4% | 39,11 | 22,71 | -41,9% |
| 25 | Zoom diretto | 34,73 | 28,46 | -18,0% | 37,54 | 23,58 | -37,2% |
| 25 | Trascinamento | 79,13 | 48,73 | -38,4% | 135,40 | 67,55 | -50,1% |
| 25 | Quota | 70,41 | 48,68 | -30,9% | 113,17 | 67,76 | -40,1% |
| 25 | Analisi durante il trascinamento | 16,76 | 16,80 | +0,2% | 32,59 | 33,58 | +3,0% |
| 25 | Analisi durante la quota | 16,45 | 16,42 | -0,2% | 33,39 | 33,40 | +0,0% |
| 25 | Risoluzione durante il trascinamento | 26,91 | 2,81 | -89,6% | 60,66 | 6,41 | -89,4% |
| 25 | Risoluzione durante la quota | 17,41 | 2,26 | -87,0% | 37,97 | 5,04 | -86,7% |
| 25 | Paint Qt durante il pan | 13,00 | 10,93 | -15,9% | 14,08 | 9,79 | -30,5% |
| 25 | Paint Qt durante il trascinamento | 13,06 | 10,95 | -16,2% | 13,59 | 9,67 | -28,8% |
| 25, finestra completa | Pan | 33,98 | 27,57 | -18,9% | 40,56 | 24,74 | -39,0% |
| 25, finestra completa | Zoom diretto | 34,37 | 27,83 | -19,0% | 36,18 | 23,25 | -35,7% |
| 25, finestra completa | Trascinamento | 78,16 | 45,97 | -41,2% | 123,14 | 66,62 | -45,9% |
| 25, finestra completa | Quota | 94,60 | 73,98 | -21,8% | 164,59 | 101,09 | -38,6% |
| 25, finestra completa | Analisi durante il trascinamento | 14,43 | 14,42 | -0,1% | 32,20 | 32,30 | +0,3% |
| 25, finestra completa | Analisi durante la quota | 17,21 | 17,27 | +0,4% | 34,52 | 33,28 | -3,6% |
| 25, finestra completa | Risoluzione durante il trascinamento | 26,25 | 2,80 | -89,3% | 51,46 | 6,05 | -88,2% |
| 25, finestra completa | Risoluzione durante la quota | 16,67 | 2,27 | -86,4% | 38,85 | 5,03 | -87,1% |
| 25, finestra completa | Paint Qt durante il pan | 13,79 | 11,86 | -14,0% | 14,81 | 12,19 | -17,7% |
| 25, finestra completa | Paint Qt durante il trascinamento | 14,01 | 12,13 | -13,4% | 14,34 | 11,70 | -18,4% |
[Dati delle singole serie e tempi delle fasi interne](history/schizzo-solver-2026-12-19.csv).
Nel CSV `full` indica la finestra completa, `touch` lo zoom diretto e
`drag` il trascinamento. Con il metodo del rango intero superiore il
95° percentile di 12 o 16 campioni coincide con il massimo.

## Ottimizzazione dei gradi di libertà del 19 dicembre 2026

**Il trascinamento con 17 solidi e 373 vincoli nella finestra completa
passa da 215 a 76 ms su Mac e da 316 a 119 ms su Linux.**
Il risparmio viene soprattutto dal calcolo del rango e dello stato delle
entità. Il gesto resta sopra i 16,67 ms disponibili per un aggiornamento a
60 Hz. La risoluzione dei vincoli e il ridisegno continuano a incidere.

### Modifica e precisione

In `kernel/fk_constraint_linear.h`, `rowSpace` conserva per ogni vettore
della base solo l’intervallo compreso tra il primo e l’ultimo valore
diversi da zero. Calcola i prodotti scalari nella parte comune e aggiorna
l’intero intervallo del vettore di base quando il coefficiente è diverso
da zero. Il vettore di lavoro può quindi estendersi in entrambe le direzioni
durante ciascuna passata. L’accumulo delle proiezioni avviene quando si
accetta il vettore.

Il calcolo continua a usare `double`, due passate di Gram-Schmidt modificato,
lo stesso ordine e le stesse soglie. Anche valori piccolissimi diversi da
zero partecipano al calcolo. Ogni modifica ricalcola l’analisi. Restano
invariati il Jacobiano, il passo del risolutore, la geometria, lo snap e
la grafica. Entrambe le versioni includono la cache dei marcatori.

- `tests/test_constraint_linear.cpp` confronta il risultato con un
  riferimento denso su componenti separate, catene, righe ridondanti,
  riempimento e casi vicini alle soglie di rango e di definizione.
- Una prova differenziale temporanea su 3.000 matrici per sistema ha
  restituito gli stessi ranghi e le stesse 122.658 proiezioni per sistema,
  identiche a quelle della versione precedente in un confronto esatto.
- Le prove grafiche hanno confrontato per ciascun sistema il rango, lo
  stato di ogni segmento e cerchio e tutti i valori delle coordinate di
  estremi e punti di controllo, serializzati in esadecimale a ogni passo
  di trascinamento e modifica della quota. Tutti i confronti coincidono,
  inclusi i passi di riscaldamento. La modifica si propaga fino all’ultimo
  profilo. Il residuo massimo osservato è 6,75 × 10⁻¹².
- Marcatori verificati in sequenza al 100%, 150%, 200%, 200% e 100%.
  La copia di prova Mac è `forgecad-release/MacOsCad-Retina-GDL.app`,
  firmata localmente. La versione installata resta invariata.
- Build Release Linux di app e test, 27 CTest superati. Il test di algebra
  è passato anche con AddressSanitizer, LeakSanitizer e UBSan. Sul Mac
  sono passati il test di algebra e la verifica grafica Metal con anteprime
  e cambio scheda. Entrambi gli eseguibili hanno superato la verifica
  del renderer, Metal sul Mac e Vulkan su Linux.

### Confronto prima e dopo

Si riprende la scena descritta nella sezione successiva. Le due serie
di prove sono distinte. Qui il confronto isola la modifica a `rowSpace`
con due sonde Release identiche per il resto. La piastra e i 16 cilindri
restano visibili al 50%. I 16 profili partono da 238 vincoli e i 25 da 373.
La quota di larghezza aggiunge un vincolo e porta i gradi di libertà da
due a uno. La vista isolata misura 1280×720 punti logici. Con il pannello
dei vincoli aperto nella finestra completa la vista misura 784×755 sul
Mac e 776×798 su Linux.

MacBook Air M1 con Metal, Retina 2×, alimentazione da rete, risparmio
energetico disattivato e swap a zero. Linux con Quadro RTX 3000, Vulkan,
Wayland 1× e alimentazione a batteria. MSAA 4× su entrambi. Le misure
interrotte dal blocco dello schermo o dalla finestra di recupero sono
state escluse e ripetute. Per la ripetizione nella finestra completa sul
Mac ogni processo ha usato una cartella di recupero temporanea distinta.

Tempi in ms, dall’invio sintetico dell’evento o della modifica della quota
alla fine del paint Qt delle annotazioni. Sono esclusi il ritardo fisico
di mouse e monitor e la rigenerazione di lavorazioni successive. La sonda
misura anche il tempo cumulativo di analisi e risoluzione nello stesso
evento. Le mediane dei singoli tempi non sono additive.

Si scartano otto passi iniziali per gesto, poi si misura la mediana su
16 eventi nella vista isolata e su 12 nella finestra completa. Nella
vista isolata con 25 profili si riporta la media delle mediane di due
serie per versione in ordine prima, dopo, dopo, prima. Gli altri casi
hanno una serie per versione. Percentuali calcolate prima di arrotondare.

| Profili | Voce | Mac prima | Mac dopo | Δ Mac | Linux prima | Linux dopo | Δ Linux |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 16 | Pan | 26,48 | 26,64 | +0,6% | 21,55 | 21,53 | -0,1% |
| 16 | Zoom diretto | 26,72 | 26,68 | -0,1% | 30,36 | 21,87 | -28,0% |
| 16 | Trascinamento | 74,44 | 38,42 | -48,4% | 117,87 | 52,08 | -55,8% |
| 16 | Quota | 73,11 | 37,12 | -49,2% | 115,21 | 49,86 | -56,7% |
| 16 | Analisi durante il trascinamento | 40,34 | 4,48 | -88,9% | 73,89 | 8,86 | -88,0% |
| 16 | Analisi durante la quota | 40,57 | 4,58 | -88,7% | 74,67 | 9,10 | -87,8% |
| 16 | Risoluzione durante il trascinamento | 6,82 | 6,85 | +0,5% | 15,01 | 15,23 | +1,4% |
| 16 | Risoluzione durante la quota | 4,56 | 4,55 | -0,2% | 10,21 | 10,16 | -0,5% |
| 25 | Pan | 34,45 | 34,49 | +0,1% | 31,75 | 30,45 | -4,1% |
| 25 | Zoom diretto | 34,67 | 34,73 | +0,2% | 37,76 | 37,25 | -1,4% |
| 25 | Trascinamento | 216,26 | 79,97 | -63,0% | 323,63 | 127,47 | -60,6% |
| 25 | Quota | 208,08 | 70,42 | -66,2% | 303,32 | 110,76 | -63,5% |
| 25 | Analisi durante il trascinamento | 153,61 | 16,89 | -89,0% | 236,85 | 31,46 | -86,7% |
| 25 | Analisi durante la quota | 154,20 | 16,48 | -89,3% | 237,99 | 32,83 | -86,2% |
| 25 | Risoluzione durante il trascinamento | 27,06 | 26,90 | -0,6% | 51,31 | 57,61 | +12,3% |
| 25 | Risoluzione durante la quota | 17,38 | 17,42 | +0,2% | 31,33 | 37,07 | +18,3% |
| 25, finestra completa | Pan | 33,92 | 33,96 | +0,1% | 38,30 | 39,07 | +2,0% |
| 25, finestra completa | Zoom diretto | 34,34 | 34,15 | -0,6% | 38,77 | 39,22 | +1,2% |
| 25, finestra completa | Trascinamento | 215,15 | 75,57 | -64,9% | 315,64 | 118,81 | -62,4% |
| 25, finestra completa | Quota | 222,93 | 94,80 | -57,5% | 323,21 | 139,81 | -56,7% |
| 25, finestra completa | Analisi durante il trascinamento | 153,54 | 14,41 | -90,6% | 236,37 | 30,84 | -87,0% |
| 25, finestra completa | Analisi durante la quota | 154,17 | 17,23 | -88,8% | 238,30 | 31,81 | -86,7% |
| 25, finestra completa | Risoluzione durante il trascinamento | 26,16 | 26,11 | -0,2% | 43,94 | 49,71 | +13,1% |
| 25, finestra completa | Risoluzione durante la quota | 16,66 | 16,68 | +0,1% | 30,59 | 35,69 | +16,7% |
Il pan e lo zoom diretto sono controlli. Nei campioni di questi gesti
i contatori di analisi e risoluzione sono entrambi a zero. Le differenze
osservate, incluso il calo dello zoom con 16 profili su Linux, non si
possono attribuire al nuovo calcolo. Nella vista isolata con 25 profili
la sola risoluzione su Linux risulta più lenta del 12,3% durante il
trascinamento e del 18,3% durante la quota. Il costo totale di entrambi
i gesti scende di oltre il 60%. La causa della variazione dei tempi del
risolutore resta da isolare.

[Dati delle singole serie con percentili e massimi](history/schizzo-gdl-2026-12-19.csv).
Nel CSV `full` indica la finestra completa, `touch` lo zoom diretto e
`drag` il trascinamento. Il 95° percentile con 12 o 16 campioni coincide
con il massimo usando il rango intero superiore.

## Schizzo con solidi e vincoli collegati, 19 dicembre 2026

**Il calcolo dei gradi di libertà è la fase più costosa del trascinamento.**
In questa prova il tempo per spostare un vertice rimane elevato anche
togliendo tutti i solidi. La cache dei marcatori riduce parte del tempo
di disegno, ma lascia invariati i calcoli geometrici.

### Scene e verifiche

- Modello temporaneo in memoria con una piastra e 16 cilindri distinti.
  Tutti i 17 corpi hanno una B-rep e una mesh attiva in vista, con 17.556
  triangoli su Metal e 17.558 su Vulkan. Opacità dei solidi al 50%.
- Ogni profilo comprende quattro lati, una diagonale di costruzione e
  un cerchio quotato sul punto medio. Coincidenze, punti fissi, orizzontalità,
  perpendicolarità e parallelismo determinano la forma. Vincoli di
  uguaglianza collegano la larghezza e l’altezza di ciascun profilo al primo.
  La griglia 4×4 parte da 238 vincoli e 384 variabili, la 5×5 da 373 vincoli e
  600 variabili. Entrambe partono con due gradi di libertà.
- Si trascina il vertice del primo profilo alternando due posizioni
  distanti 6 pixel logici in X e 4 in Y, con gli agganci disattivati durante
  il trascinamento per isolare il movimento. Si aggiunge poi una quota di
  larghezza e si varia il valore di ±0,2 mm tramite `setConstraintValue`.
  La quota porta il totale a 239 o 374 vincoli. Per la polilinea si
  riattivano gli agganci. Tutti i marcatori restano visibili e MSAA resta a 4×.
- A ogni passo si verifica che anche l’ultimo profilo si muova, che abbia
  le stesse dimensioni del primo e che la quota richiesta sia rispettata.
  Massimo residuo assoluto restituito da `constraintError` inferiore a
  7 × 10⁻¹² nelle serie riportate.
- Misure Release nella vista a 1280×720 logici. MacBook Air M1 a 2× su
  rete, risparmio energetico disattivato, swap usato e contatori di swap
  a zero. Linux a 1× su batteria con Quadro RTX 3000 e Wayland.
  La scena misura la modifica dello schizzo sopra solidi esistenti.
  Restano fuori la rigenerazione delle lavorazioni successive, i vincoli
  esterni sulle facce e gli assiemi.

### Confronto della cache con 17 solidi

Millisecondi dall’invio dell’evento alla fine del paint Qt delle annotazioni.
Per la quota si parte dalla chiamata di modifica del valore. Anche un
risultato superiore a 16,67 ms può produrre un fotogramma, ma supera
il budget per un aggiornamento a 60 Hz. Questi tempi escludono la
presentazione fisica sul monitor.

Ogni serie ha 8 passi di riscaldamento e 20 misurati per gesto.
Per 16 profili si riporta la mediana della serie. Per 25 si usa la media
delle due mediane per versione. Sul Mac il secondo giro inverte
l’ordine delle versioni. Su Linux è stato ripetuto il giro prima e dopo
per evitare la sovrapposizione con altre prove.
Le piccole differenze tra versioni vanno lette alla luce della variabilità
tra le serie, in particolare su Linux.

| Profili | Gesto | Mac prima | Mac dopo | Linux prima | Linux dopo |
| ---: | --- | ---: | ---: | ---: | ---: |
| 16 | Puntatore | 31,04 | 30,18 | 26,68 | 26,44 |
| 16 | Pan | 28,91 | 26,37 | 29,52 | 28,36 |
| 16 | Zoom diretto | 29,76 | 26,63 | 32,01 | 31,34 |
| 16 | Zoom animato | 29,45 | 28,64 | 32,49 | 31,70 |
| 16 | Trascinamento | 79,02 | 78,66 | 117,03 | 119,70 |
| 16 | Quota | 76,98 | 76,88 | 116,34 | 109,64 |
| 16 | Polilinea | 28,62 | 28,18 | 39,28 | 30,32 |
| 25 | Puntatore | 44,34 | 40,28 | 45,01 | 44,19 |
| 25 | Pan | 38,61 | 36,62 | 41,13 | 38,39 |
| 25 | Zoom diretto | 38,87 | 36,94 | 40,82 | 39,98 |
| 25 | Zoom animato | 38,54 | 36,86 | 42,12 | 40,54 |
| 25 | Trascinamento | 228,06 | 227,90 | 339,26 | 352,44 |
| 25 | Quota | 219,38 | 218,35 | 329,55 | 330,48 |
| 25 | Polilinea | 38,98 | 36,22 | 41,30 | 41,02 |
Con 25 profili il pan scende del 5,2% sul Mac e del 6,7% su Linux.
Il trascinamento resta intorno a 228 ms sul Mac. Su Linux peggiora
in media del 3,9%, con scarti diversi nei due giri (+24,88 e +1,48 ms).
Queste misure non permettono di attribuire lo scarto alla sola cache.

### Controllo senza solidi

Mediane in ms della prima serie con la cache attiva e del controllo con
lo stesso schizzo senza corpi. Lo zoom animato senza solidi non ha
prodotto un campione valido ed è escluso dal confronto.

| Profili | Gesto | Mac senza | Mac con | Linux senza | Linux con |
| ---: | --- | ---: | ---: | ---: | ---: |
| 16 | Pan | 20,10 | 26,37 | 26,69 | 28,36 |
| 16 | Trascinamento | 75,51 | 78,66 | 116,09 | 119,70 |
| 16 | Quota | 74,22 | 76,88 | 114,32 | 109,64 |
| 25 | Pan | 32,46 | 36,31 | 38,55 | 38,47 |
| 25 | Trascinamento | 228,15 | 224,11 | 364,69 | 371,90 |
| 25 | Quota | 209,53 | 218,67 | 334,47 | 333,14 |
### Tempi interni nella versione ottimizzata

Una seconda sonda temporanea misura all’interno degli stessi eventi
il tempo cumulativo di `analyzeSketch` e `solveSketch` sul thread
dell’interfaccia. Mediane in ms su 15 passi nella vista isolata e 12
nella finestra completa con il pannello dei vincoli aperto. Nella
finestra completa la vista misura 784×755 punti sul Mac e 776×798
su Linux. Le mediane dei singoli tempi non sono additive.

| Sistema | Profili | Finestra | Gesto | Totale | Analisi dei GDL | Risoluzione |
| --- | ---: | --- | --- | ---: | ---: | ---: |
| Mac | 16 | Vista | Trascinamento | 78,84 | 40,88 | 7,05 |
| Mac | 16 | Vista | Quota | 79,32 | 41,69 | 5,03 |
| Mac | 25 | Vista | Trascinamento | 232,01 | 162,70 | 30,18 |
| Mac | 25 | Vista | Quota | 219,91 | 163,11 | 20,23 |
| Mac | 25 | Completa | Trascinamento | 230,41 | 163,57 | 28,02 |
| Mac | 25 | Completa | Quota | 239,29 | 163,37 | 17,68 |
| Linux | 16 | Vista | Trascinamento | 117,60 | 74,39 | 15,62 |
| Linux | 16 | Vista | Quota | 112,14 | 72,50 | 10,49 |
| Linux | 25 | Vista | Trascinamento | 349,62 | 257,19 | 56,89 |
| Linux | 25 | Vista | Quota | 325,15 | 249,56 | 38,91 |
| Linux | 25 | Completa | Trascinamento | 331,37 | 248,11 | 46,82 |
| Linux | 25 | Completa | Quota | 331,58 | 241,51 | 32,84 |
Nella finestra completa il rapporto tra le mediane di analisi e
trascinamento raggiunge il 71% sul Mac e il 75% su Linux.
Per ogni trascinamento si registrano una risoluzione e un’analisi.
La quota richiede due chiamate al risolutore e un’analisi per passo.
Durante il pan entrambe le funzioni restano inattive.
`solveActiveDrag` invalida l’analisi. Alla richiesta successiva
`sketchAnalysis` ricostruisce il rango e determina quali entità sono
completamente vincolate. Il prossimo punto da profilare è il costo
del Jacobiano e di `rowSpace` dentro `analyzeSketch`. Qualunque
ottimizzazione deve conservare il rango e lo stato di ciascuna entità
anche nelle configurazioni singolari.

[Dati per serie, percentili, massimi e chiamate](history/schizzo-solidi-2026-12-19.csv).
Nel CSV `before` e `after` distinguono le versioni, `control` indica
la versione con cache senza corpi, `timed` e `full` le misure interne
con 17 corpi. Le prove Linux senza aggiornamenti durante il blocco
della sessione e il tentativo su desktop virtuale sono stati scartati.
Le serie riportate sono state misurate sul desktop attivo.

## Ottimizzazione dei marcatori del 19 dicembre 2026

Il confronto prima e dopo è stato ripetuto **con risparmio energetico
disattivato sul Mac** in entrambe le versioni. Il primo studio più sotto
usava il risparmio energetico. I suoi numeri non entrano nelle tabelle
di questa sezione. Il MacBook Air M1 è rimasto collegato alla corrente,
con zero swap. Linux è rimasto a batteria. Le prove misurano il cambiamento
su ciascuna macchina, con i rispettivi hardware e driver.

### Modifica e qualità

A partire da 64 marcatori visibili, la superficie bgfx su QWidget conserva
le posizioni proiettate e i colori nello stesso fotogramma dei tratti.
Le guide rimangono dietro i punti, le frecce e le annotazioni in primo piano.
La cache delle immagini di Qt ha un limite di 12 MiB di dati pixel per thread
e viene invalidata al cambio di scala. Ogni disco usa la stessa penna tonda
antialias da 7 punti logici del disegno vettoriale. Il centro è quantizzato
a 1/64 di pixel fisico, con errore massimo di 1/128 per coordinata.
La geometria, il rilevamento dei punti e lo snap mantengono le coordinate
originali. Per pochi punti, trasformazioni non uniformi, scale fuori
dall'intervallo 1×–4× e disegno OpenGL resta il percorso vettoriale.

### Metodo

Sonde temporanee collegate agli oggetti Release. Su Mac è stata usata una
copia dei sorgenti di `27527e7` con le sole modifiche pertinenti, su Linux
la copia di lavoro corrente, comprese le modifiche locali precedenti.
Per ogni sistema e versione le prove usano gli stessi eventi sintetici
in memoria e MSAA 4×. Il Mac usa Metal con Qt 6.12.0 e scala 2×, Linux
Vulkan su Quadro RTX 3000 con Qt 6.12.1, Wayland e scala 1×. I tratti
obliqui sono disposti su righe di 40. Il rettangolo ha quattro lati.

- **Evento singolo.** Vista isolata di 1280 × 720 punti logici. Mediana
  di 40 eventi dopo 8 di riscaldamento. Dal movimento all'ultima operazione
  di paint Qt delle annotazioni del fotogramma. Meno tempo è meglio.
- **Movimento continuo.** Finestra completa, Vincoli aperto, traiettoria
  nella zona libera della vista. Timer a 8 ms per 2,3 s con i primi 300 ms
  esclusi. Frequenza degli aggiornamenti della superficie Qt calcolata dagli
  intervalli tra segnali `frameSwapped`. Più aggiornamenti sono meglio.
  Il segnale precede il termine del paint delle annotazioni e la presentazione
  sul monitor. Lo schermo del Mac arriva a 60 Hz.
- A 800 segmenti si riporta la media dei risultati di due serie per versione
  in ordine prima, dopo, dopo, prima. Su Linux a 4 e 100 segmenti si è
  ripetuto lo stesso confronto in ordine inverso. Per gli altri casi una serie per
  versione. Le percentuali sono calcolate prima dell'arrotondamento.
  Nel caso di 4 segmenti entrambi i programmi disegnano i punti con la
  stessa penna vettoriale. Le differenze su questo caso di controllo
  richiedono quindi una valutazione separata.
- [Dati per serie, con 95° percentile e massimo](history/schizzo-retina-2026-12-19.csv).
  Per il movimento continuo il percentile si riferisce all'intervallo
  tra aggiornamenti. I tempi non includono il ritardo fisico di mouse,
  compositore e monitor. Le scene non hanno corpi né vincoli.

### Tempo per evento in millisecondi

| Segmenti | Gesto | Mac prima | Mac dopo | Δ Mac | Linux prima | Linux dopo | Δ Linux |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | Puntatore | 10,22 | 10,17 | -0,5% | 7,05 | 7,22 | +2,4% |
| 4 | Pan | 7,01 | 6,96 | -0,7% | 6,60 | 5,56 | -15,8% |
| 4 | Zoom diretto | 10,14 | 10,23 | +0,9% | 5,21 | 7,37 | +41,4% |
| 4 | Zoom animato | 7,16 | 7,21 | +0,7% | 5,68 | 6,04 | +6,3% |
| 4 | Polilinea | 10,41 | 10,30 | -1,1% | 10,05 | 10,04 | -0,1% |
| 100 | Puntatore | 11,62 | 10,03 | -13,7% | 7,17 | 5,68 | -20,8% |
| 100 | Pan | 8,71 | 7,21 | -17,2% | 7,30 | 6,04 | -17,3% |
| 100 | Zoom diretto | 11,74 | 10,27 | -12,5% | 8,81 | 7,70 | -12,6% |
| 100 | Zoom animato | 9,26 | 7,54 | -18,6% | 7,11 | 5,99 | -15,8% |
| 100 | Polilinea | 11,74 | 10,45 | -11,0% | 13,56 | 10,58 | -22,0% |
| 300 | Puntatore | 14,63 | 10,23 | -30,1% | 8,04 | 5,49 | -31,7% |
| 300 | Pan | 12,29 | 7,58 | -38,3% | 10,03 | 7,01 | -30,1% |
| 300 | Zoom diretto | 15,01 | 10,44 | -30,4% | 19,36 | 6,72 | -65,3% |
| 300 | Zoom animato | 12,59 | 7,69 | -38,9% | 10,30 | 7,45 | -27,7% |
| 300 | Polilinea | 14,87 | 10,54 | -29,1% | 21,46 | 11,90 | -44,5% |
| 800 | Puntatore | 23,49 | 12,12 | -48,4% | 13,56 | 8,41 | -38,0% |
| 800 | Pan | 21,14 | 9,34 | -55,8% | 17,25 | 9,94 | -42,4% |
| 800 | Zoom diretto | 23,35 | 11,22 | -52,0% | 20,61 | 6,11 | -70,4% |
| 800 | Zoom animato | 21,85 | 9,95 | -54,5% | 17,69 | 10,71 | -39,5% |
| 800 | Polilinea | 23,27 | 11,33 | -51,3% | 28,87 | 12,52 | -56,6% |

### Aggiornamenti al secondo nella finestra completa

| Segmenti | Gesto | Mac prima | Mac dopo | Δ Mac | Linux prima | Linux dopo | Δ Linux |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | Puntatore | 80,08 | 80,06 | 0,0% | 52,08 | 51,92 | -0,3% |
| 4 | Pan | 91,24 | 95,12 | +4,3% | 92,27 | 76,51 | -17,1% |
| 4 | Zoom diretto | 79,97 | 81,72 | +2,2% | 52,89 | 48,01 | -9,2% |
| 4 | Zoom animato | 89,86 | 98,43 | +9,5% | 88,00 | 97,57 | +10,9% |
| 4 | Polilinea | 80,14 | 80,19 | +0,1% | 47,16 | 46,81 | -0,7% |
| 800 | Puntatore | 40,19 | 72,12 | +79,5% | 56,47 | 77,67 | +37,5% |
| 800 | Pan | 42,14 | 74,65 | +77,2% | 47,45 | 65,88 | +38,8% |
| 800 | Zoom diretto | 40,49 | 71,14 | +75,7% | 28,17 | 39,76 | +41,1% |
| 800 | Zoom animato | 40,99 | 72,00 | +75,7% | 45,79 | 66,22 | +44,6% |
| 800 | Polilinea | 39,97 | 71,11 | +77,9% | 28,08 | 35,95 | +28,0% |

### Verifiche e limiti

Il 95° percentile dell'intervallo tra aggiornamenti continui su Mac con
800 tratti è inferiore a 16 ms nei cinque gesti, in entrambe le ripetizioni.
Nella misura a eventi isolati il puntatore in Selezione mostra ancora un
95° percentile di 20,93–22,98 ms. Sono prove a caldo. L'inserimento iniziale
dei dischi nella cache e l'invalidazione al cambio di schermo non sono
cronometrati separatamente.

Per controllare che il guadagno non dipenda dalla disposizione regolare
dei punti, sul Mac sono stati anche perturbati entrambi gli estremi di
ciascuno degli 800 tratti con scarti sinusoidali diversi. Mediane di 40
eventi singoli, stesso protocollo. Pan da 23,10 a 10,23 ms, zoom diretto
da 24,24 a 11,48 ms, polilinea da 24,37 a 11,49 ms.

La regressione sui marcatori controlla il colore di tutti i 240 centri
di un profilo di 80 tratti, lo scarto massimo di alpha di 12/255 e la
somma delle differenze assolute sotto lo 0,5% della copertura vettoriale.
Controlla anche che la camera successiva non cambi i punti del fotogramma
precedente. Superata su Mac e Linux alle scale 100%, 150%, 200%, 200% e
100%. La prova nativa con due schede controlla l'allineamento dei punti
medi sia con il percorso vettoriale sia con la cache, durante pan e zoom
e al ritorno alla scena GPU. Passata su Metal a tre scale e Vulkan al
100%. Su Linux superati 17 CTest mirati.

Su Linux ricompilati app e runner Release. Sul Mac ricompilate le unità
grafiche interessate e ricollegata l'app con gli altri oggetti Release,
con runner mirato separato. Copia di prova `forgecad-release/MacOsCad-Retina.app`
firmata localmente, verifica della firma e sonda Metal superate.
L'app già presente in Applicazioni è rimasta invariata e non supera la
verifica della firma delle risorse.

Su Linux lo zoom diretto sul rettangolo è salito da 5,21 a 7,37 ms
per evento in due serie, anche se la soglia per la cache non viene raggiunta.
La causa della differenza resta aperta. Nel pan continuo sul rettangolo la
nuova versione ha dato 98,21 e 54,81 aggiornamenti/s, con un intervallo
massimo di 115,74 ms nella seconda serie. Anche a 100 tratti in Selezione
si è verificato un evento isolato di 138,55 ms. Le medie su schizzi densi
non garantiscono l'assenza di scatti su tutti i modelli.

Sul desktop Linux al 150% una verifica di occlusione fallisce anche sulla
versione precedente. A 696 × 593 il pixel esterno da controllare ha ascissa
407,3 e cade nel pannello Vincoli, che inizia a 360. Con un display
Wayland virtuale di 3200 × 2100, lo stesso test al 150% dà ascissa 517,5
e inizio pannello 546, con campione leggibile su entrambe le versioni.
Le prove virtuali a 100%, 150% e 200% hanno superato la parte di schizzo
e poi fallito sul dialogo Apri durante la prima campagna. Ripetute al
termine degli altri carichi, passano integralmente alle tre scale.
Nessuna modifica alle asserzioni di occlusione o di anteprima.

## Schizzo su Mac e Linux del 19 dicembre 2026

Sul MacBook Air M1 da 16 GiB con macOS 27.3, schermo Retina a 60 Hz
e Metal, il risparmio energetico era attivo anche su alimentatore.
Su Linux, Xeon W-10885M e Quadro RTX 3000 con Vulkan su Wayland,
il portatile era a batteria. Nessun cambio di profilo. Le due copie
erano su `27527e7`, con modifiche locali preesistenti su Linux.
Sonde temporanee collegate agli oggetti Release dell'app del 18 dicembre,
Qt 6.12.0 su Mac e 6.12.1 su Linux. Non è un confronto fra sistemi
operativi a parità di hardware o un test dei pacchetti distribuiti.

### Tempo per un evento isolato

Vista di 1280 × 720 punti logici, MSAA 4×. Il Mac disegna 2560 × 1440
pixel, Linux 1280 × 720. Schizzi in memoria senza solidi e senza vincoli,
con un rettangolo o 800 tratti obliqui disposti su 20 righe.
Tempi in ms dal singolo evento sintetico al termine del paint Qt delle
annotazioni dopo `frameSwapped`. Mediana di 40 eventi sul rettangolo
e 30 sugli 800 tratti, esclusi 8 di riscaldamento per gesto.
Lo zoom diretto usa delta in pixel, per la rotella animata il controller
avanza di 125 ms senza attesa. La polilinea segue il primo clic.

| Gesto | Mac 4 tratti | Linux 4 tratti | Mac 800 tratti | Linux 800 tratti |
| --- | ---: | ---: | ---: | ---: |
| Puntatore in Selezione | 11,67 | 7,38 | 37,31 | 13,26 |
| Pan | 8,87 | 6,20 | 32,98 | 17,02 |
| Zoom diretto | 11,62 | 5,14 | 33,82 | 20,04 |
| Zoom animato | 9,46 | 5,58 | 33,25 | 17,64 |
| Polilinea | 11,51 | 11,32 | 33,68 | 17,58 |

### Peso della scala e dei marcatori

Seconda serie sulla stessa vista, 30 eventi per gesto. Ogni coppia
indica la mediana Mac / Linux in ms. Nella colonna finale solo la sonda
sul Mac ha usato `QT_SCALE_FACTOR=0.5` per ottenere la scala effettiva 1×,
verificata con `devicePixelRatioF()`. I valori Linux sono quelli della
colonna precedente. Il percorso del puntatore della seconda serie torna
indietro alle estremità invece di ripartire da sinistra.

| Gesto | 100 tratti | 300 tratti | 800 tratti | 800 tratti a 1× su entrambi |
| --- | ---: | ---: | ---: | ---: |
| Puntatore | 13,94 / 6,13 | 19,43 / 8,49 | 33,90 / 13,68 | 13,48 / 13,68 |
| Pan | 11,78 / 7,40 | 17,62 / 10,04 | 32,98 / 17,36 | 13,52 / 17,36 |
| Zoom diretto | 14,07 / 6,11 | 19,77 / 8,62 | 33,96 / 22,28 | 13,52 / 22,28 |
| Zoom animato | 12,21 / 7,20 | 18,15 / 12,02 | 33,24 / 17,62 | 13,68 / 17,62 |
| Polilinea | 13,82 / 14,36 | 19,73 / 11,78 | 33,57 / 28,41 | 13,48 / 28,41 |

Su Mac a 2× con 100 tratti ciascuno dei 150 eventi resta sotto 16,67 ms,
con 300 tratti tutti li superano. Il limite dipende dalla scena. La polilinea
su Linux con 800 tratti è variata da 17,58 a 28,41 ms tra serie.
Anche portando Linux al 200% si osserva il costo della maggiore densità.
A 896 × 504 logici e scala 2× su entrambi, pan su 800 tratti in 29,53 ms
su Mac e 40,01 ms su Linux. Non emerge un vantaggio generale di un sistema.

Con 800 tratti sono visibili 1.600 estremi e 800 punti medi.
Sul Mac a 2×, in Selezione, la gestione dell'evento richiede circa 0,05 ms
e il paint delle annotazioni circa 20 ms. In una copia temporanea
di `forgeCad2026_viewport_render.cpp` è stato escluso solo il comando
`drawPoints` di `CadViewport::drawSketchEditMarkers`, mantenendo proiezione
e snap. A 1280 × 720 logici il pan passa da 32,98 a 12,42 ms, la polilinea
da 33,57 a 12,58 ms. Questa esclusione è diagnostica. Per mantenere la
qualità conviene sperimentare il riuso della rasterizzazione dei punti
con prove su colori, posizioni subpixel e sincronizzazione con la scena.

### Movimento continuo nella finestra completa

Finestra richiesta di 1360 × 885, vista effettiva di 784 × 755 logici su Mac
e 776 × 798 su Linux. Pannello Vincoli aperto. Movimento sintetico con timer
a 8 ms per 2,3 s per gesto, esclusi i primi 300 ms. La prima traiettoria
attraversava il pannello che intercettava gli eventi. Scartata e ripetuta
nell'area libera. La tabella riporta gli aggiornamenti al secondo dal segnale
`frameSwapped` della vista bgfx su QWidget. Il segnale precede il termine
del paint delle annotazioni. I valori possono superare gli Hz dello schermo.

| Gesto | Mac 4 tratti | Linux 4 tratti | Mac 800 tratti | Linux 800 tratti | Mac 800 senza punti, solo sonda |
| --- | ---: | ---: | ---: | ---: | ---: |
| Puntatore | 67,2 | 47,6 | 27,7 | 52,3 | 59,8 |
| Pan | 67,4 | 95,7 | 27,1 | 46,8 | 55,3 |
| Zoom diretto | 66,1 | 46,0 | 27,7 | 27,4 | 60,0 |
| Zoom animato | 64,6 | 92,8 | 26,3 | 44,2 | 52,8 |
| Polilinea | 66,8 | 43,2 | 27,7 | 27,6 | 60,0 |

Sul Mac durante il pan il 95° percentile dell'intervallo tra aggiornamenti
passa da 16,71 ms sul rettangolo a 37,78 ms su 800 tratti.
`sysctl vm.swapusage` ha registrato 0 MiB usati e `vm_stat` zero
ingressi e uscite di swap prima e dopo le prove. Nessuna modifica alle app
installate o alle preferenze. Restano da provare un documento reale con
vincoli e corpi, l'effetto del risparmio energetico e il ritardo fisico
tra dispositivo di input e schermo.

## Bordi delle mesh del 14 dicembre 2026

In **Mesh + linee esterne** il viewport sceglie il colore dei bordi di ogni
corpo dalla luminosità del colore assegnato alla mesh. Con luma Rec. 709
almeno 150 su 255 usa grigio scuro (#2D3238), altrimenti azzurro chiaro
(#D1E8F5). La scelta resta stabile mentre si ruota il modello e cambia
quando si ricolora il corpo. In **Solo linee esterne** rimane la tinta
chiara. Selezione, passaggio del mouse, schizzi e curve mantengono le
proprie evidenziazioni.

Prima bgfx applicava a bordi e schizzi lo stesso scostamento di 0,55 pixel.
La mesh poteva coprire una corda del bordo. Ora `cad_mesh_edges.h` condivide
con `cad_forge.cpp` la freccia nominale usata per la triangolazione. La stima
usa la diagonale del corpo e la qualità della mesh. Il margine di profondità
dei bordi è la somma del semispessore e della stima limitata a 0,75–2,5 pixel
logici. Senza indice spaziale o qualità nota si usa un pixel per la stima.
Il calcolo agisce solo sul disegno e lascia invariati i dati geometrici e
la selezione. Pareti più sottili del margine, viste radenti e triangolazioni
molto grossolane possono ancora produrre imprecisioni.

In `forgeCad2026_viewport_frame.cpp`, `cad_viewport_frame.h` e
`cad_bgfx_viewport.cpp` il margine segue la camera senza invalidare i buffer
dei vertici. I gruppi statici di assieme usano il massimo fra i membri del
gruppo. Gli schizzi mantengono il proprio scostamento. In OpenGL
`forgeCad2026_viewport_render.cpp` sposta la proiezione dei soli bordi
durante la passata, `forgeCad2026_scene_renderer` applica la tinta anche
ai profili filettati.

La prova nativa `forgecad_view_tests --mesh-edge-review`
(`tests/test_viewport.cpp`, `tests/test_bgfx_workspace.h`) controlla
bianco, nero, giallo e blu a due zoom. Confronta una corda arretrata fino
a un pixel e una linea coperta a otto pixel. Prova visiva Linux XCB su
tre cilindri con MSAA 4× e 126, 980 e 4150 triangoli per corpo, Vulkan
e OpenGL. In prossimità delle tangenti il tratto può assottigliarsi.
Build Release Linux verificata con entrambi i backend. Superati i controlli
sui pixel, le prove di schizzo e filettatura e 11 CTest di regressione.
Metal e D3D11 non provati in questo intervento.

## Rotazione della vista CAD 3D del 16 dicembre 2026

Il contorno giallo del piano, le lettere degli assi e il manipolatore di
sezione venivano proiettati usando la camera corrente, anche quando il
widget mostrava ancora l'immagine GPU della camera precedente. Prima della
correzione bastava cambiare orientamento e ridisegnare le annotazioni prima
del nuovo fotogramma per riprodurre lo scarto.

In `forgeCad2026_viewport_surface.cpp` la registrazione delle annotazioni
ora copre anche la vista CAD 3D. `cad_bgfx_viewport.h/.cpp` associa il disegno
Qt e le dimensioni logiche alla lettura GPU corrispondente. Durante la
rotazione le due parti restano insieme anche se un altro movimento arriva
prima della pubblicazione. Il disegno diretto senza lettura GPU rimane
riservato alla navigazione dello schizzo piano. Il render materiali e le
indicazioni progressive mantengono il proprio aggiornamento. OpenGL ed EGL
conservano la composizione precedente. I widget di modifica dei valori
sono separati dagli elementi disegnati e non sono oggetto di questa prova.

### Verifiche Linux Release

- In `tests/test_bgfx_workspace.h`, `bgfxRotationAnnotations` confronta il
  livello Qt prima e dopo il cambio di camera. Controlla i pixel del contorno
  giallo, della X e del centro bianco del gizmo a 25°, −35° e 50° con sezione
  aperta. La sonda isolata falliva prima della modifica. Dopo la correzione
  passa su Quadro RTX 3000 con Vulkan. La prova del pan simulato esclude
  i movimenti fisici del puntatore durante le acquisizioni. In precedenza
  potevano spostare insieme segmento e punto rispetto al campione atteso.
- Sonda temporanea asincrona con nove viste di riferimento, finestra fissa
  e input del mouse escluso. Una seconda rotazione è richiesta dopo 1 ms.
  Le impronte delle due immagini corrispondono alla stessa vista in 45 prove
  per configurazione, 135 in totale su Wayland 100% e 150% e XWayland 100%.
  Nelle prime prove a finestra e input liberi alcune immagini differivano
  dai riferimenti. Il confronto controllato misura la coerenza dei livelli
  e non stabilisce il tempo fra input e monitor.
- Suite grafica su due schede con `--bgfx-workspace-review Vulkan`, Wayland
  100% e 150% e XWayland 150%. 21 CTest mirati su selezione, sezione, assiemi,
  illuminazione, anteprime e schizzi. Direct3D 11 da verificare.

### Verifica macOS su Apple M1 con Metal

La Release ufficiale con composizione Qt ha superato i 21 CTest mirati,
la prova dei bordi a due zoom e `--bgfx-workspace-review Metal` su Cocoa
al 100%, 150% e 200%. Il contorno giallo del piano, la X e il centro del
gizmo di sezione hanno superato i controlli alle tre angolazioni.
La sonda temporanea sulle nove viste ha confermato 45 coppie coerenti
per scala, 135 su 135. La latenza fisica dal mouse allo schermo resta
da misurare.

Il 16 dicembre 2026 è stata aggiornata `/Applications/MacOsCad.app`.
Verificati UUID della Release, firma locale ad hoc con
`codesign --verify --deep --strict` e avvio Metal tramite LaunchServices.
Copia precedente verificata con confronto ricorsivo in
`~/Library/Application Support/ForgeCAD/Backups/viewport-20261216-120758.synpLj/MacOsCad.app`.

## Latenza dello schizzo del 16 dicembre 2026

Il widget delle annotazioni ripeteva il fotogramma precedente prima di
ricevere quello nuovo. In modalità schizzo con bgfx su QWidget ora lo
ridisegna la pubblicazione della scena. OpenGL ed EGL conservano il loro
aggiornamento. In `forgeCad2026_viewport_render.cpp` i punti di ciascun
colore usano una penna tonda da 7 pixel logici in luogo del percorso unico
di ellissi. Su 800 segmenti il solo disegno dei marcatori su QImage
richiedeva 41–51 ms prima della modifica.

In `forgeCad2026_viewport_surface.cpp` il disegno diretto del pan piano
comprende anche i passi animati della rotella. Raggruppa segmenti consecutivi
dello stesso colore e conserva durante il gesto una sola immagine RGB32 dello
sfondo per vista (4 byte per pixel fisico). Dimensioni, scala e gradiente
invalidano la cache. La scena completa torna alla GPU a fine animazione.
Restano sul percorso GPU i solidi, lo zoom istantaneo e le viste sbloccate.

### Confronto locale

Linux Release, Vulkan, Quadro RTX 3000, Wayland 1500×850 al 100%, MSAA 8×.
Sonda temporanea su CadViewport isolato. Confronto con i due sorgenti
del viewport di `06c47c3`, stesso resto della build. Ordine nuova, precedente,
precedente, nuova. Per ogni prova 6 passi di riscaldamento e 30 misure.
Tempi dal movimento del mouse con tasto centrale o dall'evento rotella
fino al termine del paint Qt delle annotazioni dopo frameSwapped.
Per lo zoom il test avanza il controller a metà animazione senza attese reali.
Gli intervalli riportano le due mediane in ms.

| Scena | Operazione | Prima | Dopo |
| --- | --- | ---: | ---: |
| Rettangolo | Pan | 10,94–11,81 | 6,02–6,66 |
| Rettangolo | Zoom | 6,37–6,76 | 5,90–8,08 |
| Rettangolo e solido | Pan | 6,44–6,78 | 5,20–5,71 |
| Rettangolo e solido | Zoom | 5,97–6,06 | 5,30–5,88 |
| 800 segmenti | Pan | 103,30–103,76 | 14,01–14,13 |
| 800 segmenti | Zoom | 102,65–105,10 | 13,26–14,21 |
| Rettangolo quotato | Pan | 9,90–10,11 | 5,44–5,76 |
| Rettangolo quotato | Zoom | 7,10–7,17 | 5,18–5,30 |

Il rettangolo quotato aggiuntivo è di 150 × 75 mm con due quote, quattro
coincidenze e quattro vincoli orizzontali/verticali. Ordine precedente,
nuova, nuova, precedente. Stesse condizioni delle altre prove.

In ogni serie i paint delle annotazioni sono scesi da 60 a 30. Nello zoom
del solo rettangolo il vantaggio è incostante. Su 800 segmenti il P95
arriva ancora a 17,98 ms nel pan e 20,48 ms nello zoom. Il confronto esclude
compositore e monitor. I profili sono sintetici.
Il tempo di risposta fisico al mouse e le prestazioni con molti vincoli
restano da misurare.

`tests/test_bgfx_workspace.h` verifica il punto medio e la linea anche a
metà zoom e al ritorno alla GPU. Controllo manualmente avviabile con
`FORGECAD_RENDERER=bgfx-vulkan ./forgecad-release/forgecad_view_tests --bgfx-workspace-review Vulkan`.
Passati Wayland 100% e 150%, XWayland 150% e 12 CTest mirati. Su Metal M1
il controllo di pan e zoom passa alle tre scale indicate sopra.
Direct3D 11 resta da verificare.

## Pan dello schizzo del 14 dicembre 2026

Nel WebM a 2,500 s il bordo era circa 145 pixel dietro il vertice indicato
dalla quota. Il backend della registrazione non è noto. Nel percorso bgfx
su QWidget le annotazioni Qt usavano la camera corrente mentre la scena
poteva essere ancora quella precedente.

In `cad_bgfx_viewport` e `forgeCad2026_viewport_surface.cpp` la lettura
pendente e il fotogramma presentato hanno ciascuno la propria registrazione
QPicture con quote, vincoli e marcatori. L'adattamento alla finestra segue
quello dell'immagine. Nel pan a camera bloccata senza estrusioni, sezioni,
anteprime o passate 3D, Qt traccia direttamente sfondo, guide e segmenti
dai vertici della scena. Il vetro dei pannelli mantiene lo sfondo precedente.
Al rilascio o alla perdita del focus `forgeCad2026_viewport_interaction.cpp`
richiede il fotogramma completo. Solidi, catture esplicite e viste sbloccate
conservano il disegno GPU. OpenGL ed EGL restano sul percorso precedente.

Release Linux, Quadro RTX 3000, Vulkan. In `tests/test_bgfx_workspace.h`
la prima prova al 150% è risultata intermittente. Dopo la correzione della
scala e l'attesa della prima scena della dimensione corretta, sei esecuzioni
Wayland (100% e 150%) e una XWayland (150%) superate. Due schede per prova,
12 posizioni per scheda, verifica del colore di punto medio e segmento
entro due pixel verticali, anche prima e dopo il pan. 163–181 ms al 100%
e 274–301 ms al 150% per dodici passi inclusa l'acquisizione Qt. Questi tempi
non misurano la latenza mouse-schermo. Nessun confronto cronometrico prima/dopo.
Dieci CTest di regressione superati. Metal e D3D11 da provare.

## Renderer attuali

ForgeCAD usa bgfx/Vulkan e bgfx/Metal dove disponibili, con OpenGL come
ripiego. L’anteprima di **Apri** condivide il dispositivo bgfx e ha
framebuffer e cache propri. Il prototipo QRhi
autonomo e Vulkan diretto sono stati rimossi. Le sezioni che descrivono
i relativi comandi e misure documentano le versioni precedenti.

bgfx possiede il dispositivo Vulkan, Metal o Direct3D 11. La GPU
disegna la scena e compone il vetro in un framebuffer fuori schermo.
Una lettura alla volta trasferisce il fotogramma in un’immagine, che
Qt disegna nei widget. La vista usa l’ultimo fotogramma disponibile
mentre termina il successivo. Durante il render finale conserva
l’ultimo fotogramma e sospende gli invii della vista. Lo SDK ufficiale
e `shaderc` sono sufficienti per questa build.

Sulla Quadro RTX 3000, 50 prove per risoluzione di azzeramento e
lettura del framebuffer hanno dato una mediana di 1,80 ms a
1920×1080 e 3,20 ms a 2560×1440. Su una copia .prt con sei record,
viewport 1319×927 e MSAA 8×, la mediana e il 95º percentile fra le
presentazioni in movimento sono stati 18,3 e 21,7 ms in rotazione,
17,4 e 24,5 ms nello zoom.

Release Linux ricompilata e 27 suite Qt offscreen passate. Su Wayland
sono passate le prove di passaggio fra schede e Apri, delle anteprime
U/V, dei materiali e del path tracing progressivo e finale.
Le U/V sono state verificate anche con fattore Qt 1,5. ForgeCAD
avvia Vulkan con lo SDK ufficiale sia su Wayland sia su XWayland.
Mappa architetturale rigenerata e verificata. Le prove grafiche
riguardano Linux.

### Apertura del dialogo Apri

Il dialogo modale è associato alla finestra principale come transiente.
La sua gerarchia di widget è indipendente, così l’inizializzazione
dell’anteprima OpenGL di ripiego lascia intatta la superficie principale.
Su Linux/Wayland con Quadro RTX 3000, i tempi dal comando al primo
evento di visualizzazione del dialogo, su tre aperture, sono scesi da
489, 104 e 141 ms a 82, 36 e 37 ms con la sessione bgfx/Vulkan condivisa.
La sonda ha registrato hide e distruzione della superficie principale
alla prima apertura precedente. Dopo la correzione la finestra è rimasta
esposta durante tutte e tre le aperture, anche con OpenGL forzato.
Il test nativo ha presentato la geometria dell’anteprima su Vulkan e
verificato il ritorno alle schede. Apertura e annullamento su una copia
PRT passati con Vulkan e OpenGL. Nove suite Qt sono passate in offscreen.
L’anteprima condivisa su Metal resta da verificare su macOS.

### Trasparenza e indice di rifrazione

In **Rendering → Materiali dei corpi…** ogni corpo ha trasparenza e IOR.
Il formato PRT94 conserva l’indice da 1 a 3. I documenti precedenti si aprono
con IOR 1,5. Al 100% il solido resta nel render. Il path tracing calcola
trasmissione, rifrazione di Snell, riflesso Fresnel e riflessione interna
totale con interfacce aria/materiale sui solidi. Le lamine trasmettono in
linea retta. Il percorso della camera può attraversare più interfacce anche
con un solo rimbalzo. La vista raster miscela il fondale e stima il riflesso.

Con bgfx/Vulkan su Wayland e Quadro RTX 3000, due sfere con IOR 1 davanti
alla stessa foto hanno prodotto un valore medio del verde di 2,1, 95,4 e
143 su 255 (8.072 pixel), rispettivamente a 0%, 50% e 100% di trasparenza
con un rimbalzo. A IOR 1,85 l’immagine è cambiata e il confronto CPU + GPU
è passato. Verificati anche 0%, 50%, 100% nel raster, aggiornamento
dell’anteprima progressiva al cambio IOR, editor dei materiali e riapertura
dei PRT93/94. App e runner Release compilati, 14 suite Qt passate.

## Prestazioni di Abbe e caustiche

### Continuità della luce e delle ombre sul vetro

Prova del 13 dicembre 2026 in ray tracing con due sfere di vetro, IOR 1,5,
Abbe 50 e caustiche al 100%. I PNG sono render a 720×480, con 32 campioni
per pixel, sei rimbalzi e riduzione della grana disattivata.

| Prima | Dopo |
| --- | --- |
| ![Punti di luce e bordi a denti](images/forgecad-caustiche-prima.png) | ![Luce ricostruita e bordo continuo](images/forgecad-caustiche-dopo.png) |

Il raggio fisso lasciava visibili le impronte dei fotoni nelle zone rade.
La CPU stima il raggio dalla distanza del dodicesimo vicino sullo stesso
ricevitore. Per stimare la densità usa un solo arrivo per emissione anche
con dispersione attiva. Le sette bande partecipano al calcolo del flusso.
Il filtro biquadratico ha integrale unitario sul piano. Sul pavimento piano
la CPU accumula i contributi su griglie 2D a più scale. Sui corpi e sul
pavimento con rilievo usa celle 3D con un massimo di 128 contributi per cella.

Il bordo a denti si vedeva anche con caustiche disattivate. Il calcolo
della trasmissione diretta usava l’angolo del singolo triangolo per Fresnel.
Ora la normale geometrica distingue ingresso e uscita, mentre l’angolo
segue le normali interpolate della superficie. I vertici con normali
distinte conservano gli spigoli. La trasmissione diretta lungo un raggio
d’ombra e la mappa additiva restano approssimazioni.

Il test ottico confronta un riquadro di 128×128 pixel illuminato tramite
specchio piano con la sorgente virtuale corrispondente. Sul render finale
i campioni sotto il 10% della luce prevista scendono da 8.888 a zero.
Il flusso medio raggiunge il 99,98% del riferimento e lo scarto quadratico
medio relativo è dell’1,16%. In anteprima i campioni sotto soglia passano
da 11.103 a zero. Il test copre anche il prisma su piano e mesh con Abbe
disattivato, a 50 e a 20, e le ombre attraverso vetro liscio e a spigolo.

Con la Quadro RTX 3000 libera, stesso protocollo a 360×240 e 12 campioni
descritto sotto, Abbe 50 e caustiche al 100%, la mediana di cinque render
passa da 611 a 576 ms in ray tracing e da 245 a 247 ms in path tracing.
Il confronto usa il filtro precedente ricompilato con lo stesso runner.
I tempi variano con la scena e il carico della macchina.

Per ripetere l’esportazione dei PNG con e senza caustiche, impostare
`FORGECAD_CAUSTICS_SCREENSHOT=/tmp/prova` prima di avviare
`forgecad-release/forgecad_view_tests --bgfx-path-trace` con il renderer bgfx.
Il comando scrive `/tmp/prova.caustiche-0.png` e `/tmp/prova.caustiche-100.png`.

### Misure precedenti con raggio fisso

Il 13 dicembre 2026 abbiamo confrontato la build Release Linux prima e dopo
le ottimizzazioni sullo stesso sistema Wayland con Quadro RTX 3000 e Vulkan.
La scena contiene due sfere trasparenti con indice di rifrazione 1,5, una
lampada e un pavimento. Ogni prova usa 360×240 pixel, quattro rimbalzi,
tasselli da 120 righe, sola GPU per il render e nessun filtro di riduzione
del rumore. La preparazione dei fotoni sulla CPU è inclusa.

I tempi in millisecondi vanno dall'avvio del calcolo nel dialogo al risultato
pronto, escluso il salvataggio. La tabella riporta la mediana prima e dopo,
su cinque prove a 12 campioni per pixel e tre a 48, scartando un render
iniziale per metodo. Il confronto usa un runner temporaneo con la stessa
scena e le stesse impostazioni del test riproducibile qui sotto.

| Abbe | Caustiche | Path 12 | Ray 12 | Path 48 | Ray 48 |
| --- | --- | ---: | ---: | ---: | ---: |
| 0 | 0% | 93 → 70 | 166 → 110 | 284 → 193 | 614 → 377 |
| 50 | 0% | 394 → 198 | 991 → 529 | 1564 → 758 | 3804 → 2101 |
| 0 | 100% | 103 → 83 | 182 → 125 | 311 → 205 | 649 → 396 |
| 50 | 100% | 466 → 242 | 1103 → 612 | 1653 → 843 | 4192 → 2344 |

Con questi materiali il costo maggiore viene dalla dispersione. Dopo la
prima rifrazione le sette bande possono seguire traiettorie diverse.
La prima intersezione è comune, sia per i raggi di camera sia per i fotoni
della lampada. La GPU legge nodi, triangoli e fotoni con coordinate intere.
Nelle celle dense la CPU memorizza solo i campioni già scelti dal filtro
(fino a 128), mantenendo il conteggio iniziale per normalizzare il flusso.
Sul prisma del test ottico ad Abbe 50, le voci dei fotoni passano da
871.512 a 465.534, esclusa la griglia. Il numero di raggi emessi è invariato.
Le impronte SHA-256 dei conteggi e della sequenza dei campioni letti dal
filtro coincidono prima e dopo la compattazione per il prisma con Abbe
0, 50 e 20, sia in anteprima sia nel render finale.

Il confronto del primo PNG misurato per combinazione ha dato 15 coppie
identiche su 16. In path tracing a 48 campioni con entrambi gli effetti,
un pixel su 86.400 differiva di un livello su 255 nel verde. Le misure
dipendono dal dispositivo, dal vetro inquadrato, dalle luci e dai rimbalzi.

Per ripetere la misura sulla build corrente con una sessione grafica attiva,
eseguire entrambi i comandi separatamente. Il test stampa il tempo di ogni
prova e l'impronta SHA-256 dei pixel RGBA. Lasciare vuota la variabile
`FORGECAD_OIDN_BENCHMARK_MODEL` per usare le due sfere.

```sh
FORGECAD_RENDERER=bgfx-vulkan FORGECAD_OPTICS_BENCHMARK=12 ./forgecad-release/forgecad_view_tests --bgfx-path-trace
FORGECAD_RENDERER=bgfx-vulkan FORGECAD_OPTICS_BENCHMARK=48 ./forgecad-release/forgecad_view_tests --bgfx-path-trace
```

## Uso

- Gli assi XYZ mantengono una lunghezza proporzionale all'altezza della finestra quando cambia lo zoom. **Visualizza → Assi → Dimensione degli assi** ne regola la scala (2 = standard). Le lettere, la selezione e l'evidenziazione usano la stessa lunghezza.
- I tre piani standard sono quadrati e hanno sempre la stessa dimensione. La coordinata della geometria più lontana dall'origine determina la misura comune, con un margine del 20% e arrotondamento a un valore leggibile.
- Selezionare un piano standard o un datum, nella scena o nell'albero, e trascinare una delle quattro maniglie quadrate agli angoli. **Esc** annulla il trascinamento. Cambia soltanto la dimensione rappresentata, non il piano geometrico. Ridimensionare un piano standard aggiorna insieme tutti e tre e salva il fattore relativo condiviso in `view/planeScale`; i datum restano indipendenti, sono annullabili e vengono salvati nel `.prt`.
- Durante uno schizzo, selezionare un piano nell'albero o cliccarne il bordo nella scena. Cliccare un asse nella scena oppure usare **Schizzo → Riferimenti esterni → Assi del modello**. Viene selezionata una linea di costruzione fissa, utilizzabile insieme alle entità dello schizzo per quote e vincoli (parallelismo, perpendicolarità, coincidenza, simmetria...). Il riferimento viene aggiunto alla selezione esistente. Un riferimento già presente sulla stessa retta viene riutilizzato.
- I piani danno la loro **intersezione** con il piano dello schizzo; gli assi la loro **proiezione ortogonale**. Un piano parallelo/coincidente non determina una retta unica; un asse normale allo schizzo si proietta in un punto. Questi casi mostrano un messaggio senza creare una linea arbitraria.
- Questi riferimenti sono copie fisse, come gli altri riferimenti esterni già presenti: **non seguono successive modifiche del datum**. Sono salvati come normali segmenti di costruzione con vincolo Fisso, senza cambiare il formato del documento.

## Origine dei ritardi e modifiche

La selezione richiamava `firstRayHit` a ogni movimento e ricostruiva i box esatti di tutte le facce, inclusi quelli delle superfici B-spline. La ricerca dei bordi di una faccia confrontava i suoi punti con tutte le polilinee. Inoltre, per ogni punto proiettato venivano ricostruite le matrici della vista; selezione ed evidenziazione ridisegnavano ripetutamente vertici e normali con `glBegin/glEnd`.

Questi percorsi occupano il thread dell'interfaccia. Un singolo thread occupato per decine di millisecondi può interrompere la risposta al mouse senza portare in alto l'utilizzo complessivo di una CPU multicore; la GPU può intanto restare in attesa.

Ora:

- `RayFaceIndex` prepara una volta i box esatti durante la tassellazione del corpo. La selezione scarta i box non colpiti e visita le facce candidate per distanza. Intersezione e classificazione restano sulla B-rep esatta.
- Il risultato dell'ultimo raggio per corpo viene riusato tra selezione dell'oggetto e della faccia.
- La tassellazione mantiene gli identificatori degli edge, così i bordi della faccia si ricavano direttamente dalla topologia.
- Matrice di proiezione e polilinee degli spigoli proiettate vengono riusate; i box a schermo scartano gli spigoli lontani dal cursore. Camera e geometria invalidano le cache.
- `cad_display_cache` carica vertici, normali e polilinee in **VBO OpenGL**. Disegno normale, contorni di selezione e facce delle anteprime riusano i buffer. I dati sono condivisi finché immutati; quelli non usati vengono rilasciati con il contesto GL corrente.

Misura locale su `APP_errore.stp`, corpo `D241121_REV0`, 4.089 facce: **25 raggi, 545,458 ms senza cache dei box contro 19,0872 ms con cache**, 7 raggi colpiti in entrambi i casi (circa 28,6× sul solo percorso misurato). Preparazione dell'indice e importazione escluse dal tempo: avvengono prima della selezione. Non è una misura del framerate né dell'intera anteprima.

## Calcoli CPU e GPU

La GPU esegue trasformazioni, illuminazione, rasterizzazione, profondità, stencil e antialiasing OpenGL. I corpi usano shader GLSL 3.30, VAO e VBO persistenti; le polilinee degli spigoli sono riunite in un buffer indicizzato con primitive restart e inviate con una sola draw call per corpo. Un secondo renderer GLSL 3.30 con VBO dinamico disegna sfondo, griglia, assi, piani, datum, punti di snap, sketch, anteprime, contorni e sezione. Anche sfocatura e compositing dei pannelli usano attributi espliciti e buffer, senza immediate mode nel viewport. Il contesto Core richiede questo percorso e non mantiene un fallback fixed-function.

L'hover dei corpi usa un framebuffer GPU di identificatori RGB con profondità: viene rigenerato una volta per fotogramma della scena e il movimento del mouse legge un solo pixel. Il clic continua a interrogare la B-rep esatta. Se è attiva una sezione o un'anteprima, il picking torna automaticamente al ray test CPU. Le ripetizioni di corpi con bounding box sicuramente disgiunte condividono inoltre la mesh della base e sono disegnate con draw call instanziate anche nel pass di picking; copie che si toccano o si sovrappongono conservano la tassellazione del risultato booleano. I segmenti rettilinei degli schizzi, incluse le copie delle ripetizioni di schizzo, usano una linea base e trasformazioni instanziate raggruppate per stile, in lotti fino a 64 istanze.

Anche la sfocatura dei pannelli usa GLSL 3.30 e il blit tra framebuffer. La scena viene copiata una volta per fotogramma, sfocata con due passaggi separabili al 75% della risoluzione del viewport e ricomposta soltanto nelle aree arrotondate dei pannelli. Il 75% riduce la pixelatura rispetto alla precedente metà risoluzione, con 2,25 volte i frammenti del filtro ma ancora meno lavoro del formato pieno. Questo elimina la lettura sincrona del framebuffer e i filtri d'immagine sul thread dell'interfaccia. Se il percorso shader non è disponibile, rimane attivo il precedente fallback CPU condiviso e limitato a circa 15 aggiornamenti al secondo. Questa accelerazione non dipende da CUDA.

**CUDA valuta ora le superfici B-spline/NURBS della tassellazione di display.** Il raffinamento di `fk_tessellate` raccoglie a ogni giro i punti medi dei lati da provare e li valuta in un lotto: con un acceleratore (`SurfaceBatchEvaluator`, nell'app `cad_cuda_tessellation` + `cuda_support.cu`) i lotti di almeno 512 punti su una `BSplineSurface` vanno alla GPU (un thread per punto, in double, stessi algoritmi del kernel: scarto dalla CPU 7e-16 relativo sui punti, 3e-14 sulle normali, verificato da `forgecad_cuda_tests`), gli altri alla CPU. Il guadagno misurato e' piccolo, perche' dopo le ottimizzazioni la valutazione e' circa il 15% del tempo: su AP0730-REV00.STEP a qualita' alta la tassellazione passa da 1,9 s a 0,24 s per il lavoro sulla CPU (facce in parallelo, decisioni sui lati prese una volta, tabelle dei lati a indirizzamento aperto, punto valutato riusato come vertice) e a 0,20 s con CUDA; con un thread solo la GPU non conviene (latenza di circa 60 microsecondi per lotto, con la scheda in P8 a batteria). Booleane, misure, raccordi e la geometria esatta restano sulla CPU; si spegne con *Opzioni → Tassellazione con CUDA*.

Roadmap GPU: mantenere sempre il backend CPU e aggiungere CUDA come acceleratore opzionale, scelto a runtime. I primi candidati sono operazioni in grandi batch con dati regolari: valutazione/tassellazione di curve e superfici, classificazione preliminare di raggi e coppie di facce, analisi di mesh e anteprime. La topologia B-rep esatta, le booleane e la costruzione dei raccordi restano inizialmente sulla CPU: hanno molte diramazioni, strutture dinamiche e casi degeneri, quindi trasferirle per prime aumenterebbe la complessità senza garantire un guadagno. Risultati CUDA e CPU dovranno avere gli stessi controlli di tolleranza e il fallback CPU dovrà funzionare anche quando il progetto è compilato senza `nvcc`.

Gli impieghi GPU più promettenti per ForgeCAD sono la tassellazione di molte facce, il campionamento in parallelo di curve e superfici, la selezione preliminare tramite un buffer di identificatori e l'istanziazione grafica delle ripetizioni. La GPU può anche preparare coppie candidate di facce o box per intersezioni, lasciando al kernel CPU la verifica esatta. Le booleane B-rep finali, la modifica della topologia e gran parte del risolutore dei vincoli hanno molti rami, strutture dinamiche e dipendenze sequenziali; inoltre usano `double`. Sulla Quadro RTX 3000 il vantaggio CUDA in doppia precisione è molto inferiore a quello in `float`, quindi trasferirli integralmente rischierebbe di aumentare latenza e complessità senza un guadagno stabile.

Un ulteriore affinamento possibile è rendere asincrona la lettura del pixel del picking tramite PBO e ampliare il percorso GPU alle singole facce, continuando a verificare i clic sulla geometria esatta. Per anticipare il risultato delle operazioni geometriche servirebbe invece profilare singolarmente i moduli del kernel: spostare il calcolo esatto su CUDA è un intervento distinto, da validare numericamente.

## Migrazione OpenGL 3

Il contesto richiesto è OpenGL 3.3 Core. Corpi, spigoli, picking, ripetizioni e
overlay passano da shader, VAO e buffer; non rimangono chiamate immediate né
client-array. Proiezione, model-view, colori, illuminazione e materiali sono
stato esplicito degli shader. Il piano di sezione usa una uniform comune e
`gl_ClipDistance`; i tratteggi di linee e superfici sono prodotti nel fragment
shader, quindi non dipendono più dagli stati rimossi dal profilo Core.

Nei modelli dominati da molte chiamate di disegno, contorni e hover il guadagno
puo' andare da circa **2x a oltre 10x** nel solo percorso di rendering. Eliche e
spirali richiedono prima di tutto una cache delle loro polilinee e un indice di
selezione, per evitare proiezioni e test CPU a ogni movimento del mouse; senza
questo intervento OpenGL 3 lascerebbe intatto il principale collo di bottiglia.
Raccordi, booleane, sweep e loft appartengono invece al kernel B-rep CPU: OpenGL
3 non ne cambia robustezza o tempo di costruzione. Per questi servono profili
per fase, broad phase tra box, riuso delle intersezioni, tolleranze coerenti e
una strategia esplicita per casi degeneri e facce tagliate.

## Verifiche riproducibili

```sh
cmake -S . -B forgecad-cuda-build -DFORGECAD_BUILD_VIEW_TESTS=ON
cmake --build forgecad-cuda-build -j4
QT_QPA_PLATFORM=offscreen QT_QPA_PLATFORMTHEME= QT_STYLE_OVERRIDE=Fusion ./forgecad-cuda-build/forgecad_view_tests
./forgecad-cuda-build/kernel/forgekernel_tests Tessellate
./forgecad-cuda-build/forgecad_selection_benchmark APP_errore.stp
```

Per confrontare una ricostruzione parametrica completa con l'apertura dello
snapshot B-rep + mesh salvato nel documento:

```bash
QT_QPA_PLATFORM=offscreen ./forgecad-cuda-build/forgecad_view_tests --bench-load File_Esempio/AP0730.prt 5
```

In una sessione grafica con OpenGL desktop, `forgecad_view_tests --gl` verifica anche il disegno dei buffer e confronta pixel per pixel il rendering VBO e quello immediato dello stesso corpo. Le impostazioni dei test sono temporanee. Il test comprende ridimensionamento, annullamento, Undo/Redo, vincoli sui riferimenti fissi, salvataggio e riapertura del documento, e invalidazione della cache durante il pan.


## Zoom comune a vista 3D e tavole (22 ottobre 2026)

Il modulo `forgeCad2026_zoom.h/.cpp` separa la normalizzazione degli eventi
Qt dal controller temporale e dagli adattatori della camera 3D/QGraphicsView.
Entrambi usano incrementi del logaritmo dell'ingrandimento: con sensibilità
100%, uno scatto angolare di120unità produce `exp(.03)` di ingrandimento
(la camera3D, espressa come estensione visibile, varia di `exp(-.03)`).
Le frazioni di scatto restano proporzionali;12eventi da10equivalgono a120.
Il percorso pixel usa un guadagno distinto di `.0015` per pixel. Non si
sommano angolo e pixel dello stesso evento e non si moltiplica per il DPR.
La direzione ricevuta segue le preferenze del sistema, senza doppia inversione.

In **Visualizza → Zoom → Impostazioni zoom…** si scelgono:

- **Automatico**: fallback animato per input incerti. Su X11/xcb si preferisce
  l'angolo perché Qt dichiara i pixel dipendenti dal driver e inaffidabili.
  Negli altri backend, tipoTouchPad, pixel e fasi di gesto congiunti possono
  selezionare la risposta diretta. Un primo evento quantizzato120 con almeno8pixel
  resta animato anche se dichiaratoTouchPad; questa è ancora un'euristica,
  non un riconoscimento universale dell'hardware.
- **Rotella animata**: ogni evento di scorrimento usa la durata scelta.
- **Touchpad diretto**: ogni evento di scorrimento viene applicato subito,
  preferendo i pixel quando presenti. È anche l'override per dispositivi
  che il backend non identifica correttamente.

Il percorso automatico resta stabile nella sequenza: viene riaperta dopo
180ms di inattività, cambio dispositivo o fine/inizio esplicito del gesto.
Un inizio/fine a delta nullo non genera zoom. Il pinch nativo è separato:
segue direttamente il fattore incrementaleQt `1 + value`, senza aggiungere
un'altra animazione; gli altri gesti nativi non vengono convertiti in zoom.

**Sensibilità** (5–1000%) e **Durata transizione** (0–10secondi) sono indipendenti.
Il default della durata è `.250` secondi, pari al sorgente presente all'inizio
di questa implementazione; per riprovare3secondi basta impostare `3.000 s`
nel dialogo. Zero applica immediatamente. Le chiaviQSettings condivise sono
`view/zoomMode`, `view/zoomSensitivity`, `view/zoomDuration`. La conferma aggiorna
anche i controller delle finestre già aperte e annulla gli eventuali residui.
Le tavole offrono lo stesso dialogo tramite **Impostazioni zoom…** nella barra.

Il residuo si distribuisce uniformemente nel logaritmo della scala, senza
easing. Eventi concordi si sommano; l'inversione scarta il residuo opposto.
Il timer preciso16ms usa il tempo effettivamente trascorso, anche dopo uno
stallo dell'UI. Clamp prima dell'esponenziale e limiti della singola vista
impediscono overflow o accumulo ai fine corsa. Gli adattatori mantengono
l'ancora al cursore; nelle tavole resta l'arrotondamento delle scrollbar intere.
Clic/pan, perdita focus e inquadramento eliminano il residuo; il3D mantiene
anche le interruzioni su cambio vista e disabilitazione della rotella.

Il test `forgecad_smooth_zoom_tests` comprende profiliQt sintetici per fallback
X11/pixel nativi, fasi, frazioni, mouse con pixel e mouse dichiaratoTouchPad,
più durata3secondi, sensibilità, override, pinch, dialogo e persistenza.
Il casoTouchPad con angolo-120/pixel-15 riproduce i dati fisici registrati
nella prova precedente dell'utente. `forgecad_drawing_view_edit_tests` verifica
anche animazione/ancora nelle tavole e interruzione su pan/Adatta foglio.
Questi test non sostituiscono un collaudo fisico su Windows, macOS e Wayland.
In sessione grafica `forgecad_view_tests --smooth-zoom --gl` verifica i
fotogrammi effettivamente presentati nel viewport vuoto.

Per registrare gli eventi senza modificare documenti:

```sh
FORGECAD_ZOOM_TRACE=1 QT_FORCE_STDERR_LOGGING=1 ./forgecad-release/forgecad 2>zoom-input.log
```

Le righe `ZOOM {…}` contengono JSON con backend, dispositivo/tipo, timestamp,
angolo, pixel, fase, inversione, incremento normalizzato, percorso e preferenze.
La diagnostica resta silenziosa quando la variabile non è impostata.

Riferimenti: [Qt QWheelEvent](https://doc.qt.io/qt-6/qwheelevent.html),
[Qt QNativeGestureEvent](https://doc.qt.io/qt-6/qnativegestureevent.html).
Il confronto iniziale con [SolidCraft v0.19.0](https://github.com/tangency-labs/solidcraft/blob/v0.19.0/crates/ui-egui/src/navigation.rs)
ha guidato lo studio della normalizzazione. Passo e avanzamento uniforme
attuali sono una taraturaForgeCAD, non una replica del filtroegui.

## Contesto durante la modifica di uno schizzo

In modifica schizzo la vista recupera gli stadi costruiti prima della prima feature che usa quel profilo nella storyboard, limitandosi anche al cursore di inserimento corrente. Uno schizzo nuovo o non ancora usato mostra il modello al cursore. La visibilità temporanea rispetta i corpi nascosti e i consumi delle booleane precedenti, senza modificare il documento, il cursore o la cronologia undo. Rendering, inquadratura e selezione dei riferimenti usano lo stesso contesto; uscendo torna la vista ordinaria.

Per il contesto trasparente un passaggio di sola profondità individua la superficie più vicina fra tutti i corpi, comprese le istanze. Il colore viene miscelato una sola volta su quella superficie: facce posteriori sovrapposte non aumentano l'opacità. Gli spigoli posteriori seguono l'opzione dedicata; lo schizzo rimane sovrapposto e leggibile. Questo è un contesto grafico per disegnare, senza simulazione fisica della trasmissione attraverso tutti gli strati.

Verifica nativa: `forgecad_view_tests --sketch-ghost-render` controlla opacità al35%,25strati,25istanze e corpi sovrapposti. `--render-sketch-context documento.prt indice immagine.png` permette una cattura su un documento senza salvarlo.


## Rilascio memoria dopo il cambio di qualità (26 ottobre 2026)

La cache CPU/VBO elimina a fine frame le risorse non usate, senza attendere
altri ridisegni della scena statica. Dopo grandi riduzioni delle mesh, il
viewport rilascia la cache e richiede la restituzione delle pagine libere
glibc; Undo e dati vivi restano invariati. [Backport main e verifiche](mesh-memory-main-2026-10-26.md).
## Esperimento solver, mesh e GPU — branch solver-mesh-gpu

Il branch sperimentale conserva la geometria B-rep in double. Il solver usa
derivate analitiche per coincidenza, orizzontalità/verticalità, concentricità,
punto medio e target; gli altri residui conservano le differenze centrali.
Jacobiano e analisi dei gradi di libertà sfruttano le componenti indipendenti;
ogni componente del solve usa Cholesky locale con lo stesso parametro di
regolarizzazione globale del percorso precedente. Una componente grande e
connessa mantiene ancora una fattorizzazione densa: non è un solver sparso
generale con fattorizzazione simbolica riutilizzata.

La rigenerazione prepara i B-rep degli stadi intermedi senza tassellarli.
Scena, rollback, contesto schizzo e picker materializzano le mesh richieste;
le istantanee Undo conservano le proprie cache. Il cambio qualità riguarda
gli stadi visibili, gli altri vengono aggiornati quando richiesti.
Nei grandi gruppi di corpi indipendenti, i worker costruiscono anche la mesh
quando il corpo è già richiesto dalla scena, senza aspettare che termini la
geometria di tutti gli altri. Gli stadi nascosti restano differiti; le ripetizioni
passano dalla coda delle mesh per preparare prima le basi delle istanze.
Le richieste multiple vengono deduplicate e distribuite sui core disponibili;
con pochi corpi rimane il parallelismo interno sulle facce. Il calcolo usa copie
separate e pubblica le cache sul thread GUI. Le mesh nuove usano una coda
continua; quando si sostituiscono cache esistenti, gruppi di al massimo quattro
risultati per core limitano la sovrapposizione tra vecchi e nuovi buffer. Questo
non impone un tetto in byte: la memoria delle mesh finali dipende dal modello. Le basi delle
ripetizioni vengono preparate anche se nascoste e pubblicate prima delle istanze.
Un paint durante il worker conserva la scena precedente; cambio qualità o
geometria rendono inutilizzabili i risultati superati.

Anche l'editor di una feature nascosta richiede una mesh: il builder delle
anteprime riusa il B-rep, ma prepara sul worker la visualizzazione se manca
o ha una qualità diversa. Una cache valida continua a essere condivisa. Dal 13 novembre 2026,
la modifica invariata adotta subito la visualizzazione pronta, senza worker,
ritassellazione o estrazione di patch/U/V; le ripetizioni riusano i buffer di
ogni risultato. Solo mesh mancanti o di qualità diversa richiedono preparazione
grafica dal B-rep esistente. [Verifiche](anteprime-modifica-riuso-scena-2026-11-13.md).
Il risultato completo sostituisce anche gli stadi precedenti dello stesso
corpo logico: raccordo e base non vengono disegnati insieme. Durante la scelta
dei bordi la base resta interrogabile dal picker, mentre il renderer mostra
il risultato riusato. [Verifiche](raccordo-anteprima-comandi-2026-11-13.md).
Regressioni per estrusione/rivoluzione con cache assente, obsoleta e valida
sono incluse in `forgecad_preview_performance_tests`. Corretto il caso reale
«Rivoluzione 1» del flacone che mostrava soltanto le U/V: prima zero vertici,
dopo 4.086 vertici alla qualità 1, con lo stesso B-rep e 28 curve U/V.

Conferma Linux del 26 ottobre 2026: integrato il fix Mac `07738e9` e
ricompilati applicazione, runner e test export in `forgecad-linux-solver`.
Superati 25 CTest mirati, compresi export CPU, CUDA generico e specializzato;
QA nativa XCB/OpenGL dell'anteprima superata e superficie verificata
nell'immagine del flacone locale. L'originale Linux è rimasto invariato
(SHA256 `eb0dde7213f8ffdcfbf4a8146bcbb8c45f327877466f461784c8500e688ffc15`)
ed è diverso dal flacone Mac descritto sopra: i 4.086 vertici si riferiscono
alla sola prova Mac. Log e immagini locali in
`forgecad-linux-solver/benchmarks/linux-preview-fix-2026-10-26`.

La conversione della mesh in float scarta ora faccette non finite, ripetute
o collineari nella scena e nelle anteprime locali, mantenendo coerenti
vertici/normali/FaceId e le etichette delle facce rappresentabili. Nessuna
soglia elimina facce sottili valide; il picking esatto e il B-rep restano
invariati. Su mouse2 rimossi i 574 degeneri già individuati, senza cambiare
i triangoli validi: [verifica CPU/CUDA](viewport-degenerate-mesh-2026-10-26.md).

Il ciclo bassa→massima→bassa sul grande assieme ha evidenziato pagine libere
trattenute da glibc e vecchie mesh CPU/VBO conservate fino ad altri frame.
La cache elimina ora le risorse non usate a fine frame; dopo una riduzione
di oltre64MiB di vertici/normali il viewport rilascia la cache e richiede il
ritorno delle pagine libere glibc. Nessuna modifica a Undo o oggetti vivi.
[Diagnosi RAM e limiti della verifica](mesh-memory-cycle-2026-10-26.md):
ciclo completo CPU 7,692→0,547–0,562GiB al ritorno basso; confronto nativo
su64feature, prova grafica completa interrotta per la riserva di memoria.

Il nuovo filtro GPU delle booleane usa Metal su macOS e CUDA su Linux/NVIDIA.
Sul Mac il [pool Metal verificato](metal-box-pool-2026-10-26.md) riusa i buffer
e ammette fino a quattro richieste indipendenti, con limiti di 128 MiB attivi
e 64 MiB inattivi. Il mutex non copre l'attesa GPU; oltre i limiti resta il BVH
CPU. Questi budget riguardano le lunghezze dei buffer, non la memoria totale
del processo, e non modificano il backend CUDA.
I box double già espansi della tolleranza vengono convertiti in intervalli
float arrotondati verso l'esterno; il filtro non costruisce geometria e può
solo conservare candidati in eccesso. Tutti i candidati passano dal confronto
double prima delle intersezioni esatte. Errori, dati fuori campo o oltre il
budget di16MiB della maschera riportano al BVH CPU. Il filtro sperimentale
lavora su prodotti fra65.536e16.777.216coppie; il costo è quadratico, quindi
non sostituisce in generale il BVH e non è abilitato per default.

Avvio della build del branch, senza cambiare le preferenze salvate:

```sh
python3 tools/run_solver_mesh_gpu.py
python3 tools/run_solver_mesh_gpu.py --baseline
python3 tools/run_solver_mesh_gpu.py --gpu --profile
```

È possibile aggiungere il percorso di un documento. Per confrontare calcoli
effettivi, modificare uno schizzo o usare **Rigenera tutto**: le cache già
salvate possono evitare il ricalcolo alla sola apertura. L'opzione baseline
seleziona `FORGECAD_SOLVER_DENSE=1`, `FORGECAD_EAGER_MESH=1` e disabilita il
filtro GPU. `--gpu` abilita `FORGECAD_GPU_BROAD_PHASE=1`; la tassellazione CUDA
già esistente conserva il proprio interruttore separato.

Verifiche riproducibili: `forgecad_view_tests --solver-partition` confronta
soluzioni e DOF con il percorso denso; `--lazy-mesh` verifica volume analitico,
rollback, qualità e snapshot. `forgecad_gpu_broad_phase_tests --cpu-fallback`
controlla errori e cancellazione; `--require-gpu` richiede l'esecuzione reale.
Senza GPU il test CTest usa lo stato SKIP77, non un falso PASS.
Il modulo CUDA richiede una verifica separata su Linux/NVIDIA: la compilazione
del solo backend Metal non la sostituisce. Questo primo percorso non migra
intersezioni, raccordi, misure o topologia alla GPU.

Misure finali isolate del 25 ottobre, macOS arm64 Release: 100 vincoli orizzontali
indipendenti 2,75342 → 0,215334 ms (12,79×); 400 vincoli 205,498 → 0,849625 ms;
800 vincoli 1716,02 → 1,66217 ms. I valori sono **mediane di 5 chiamate alternate**
per versione nello stesso processo, con copie ripristinate dell'input.
Storia sintetica di 20 stadi di scala della sfera: 49,7512 → 2,96721 ms (16,77×),
mediana di 3 caricamenti alternati, 20 mesh contro 1. Non sono benchmark generali.
Sul controllo booleano dei prismi a 256 lati, una singola validazione Metal finale
misura 68,1387 ms CPU e 69,4297 ms GPU: nessun vantaggio dimostrato del filtro,
che resta opt-in. Non sommare questi fattori e non estenderli a ogni documento.

Confronto reale del25ottobre su `2550_ASSIEME-ST5674-COMPLETO.prt`,
AppleM1/16GiB, qualità standard,3processi nuovi per variante in ordine ruotato:
lettura+ricostruzione 42.265s con mesh differite seriali contro
29.247s con la nuova pipeline/coda parallela (30.80% di tempo
in meno, 1.45×). Riferimento eager nello stesso confronto:
29.923s; gli intervalli si sovrappongono, quindi il risultato pratico è il
recupero della regressione, senza un vantaggio netto dimostrato sul riferimento.
Stessi1196B-rep fra stadi e11.746.351triangoli visibili; stessi4record importati
vuoti in tutte le modalità. PiccoRSS nuovo 1775.2MiB,
seriale 1822.0MiB. La cache originale supera1GiB
e viene ignorata: è una misura di apertura con ricostruzione, non con cache
utilizzabile, né di framerate/GPU. Protocollo e campioni sono versionati in
[mesh-parallel-2026-10-25.json](benchmarks/mesh-parallel-2026-10-25.json);
nessuna estrapolazione ad altri modelli o aLinux/NVIDIA.

Per ripetere il benchmark solver usare `forgecad_view_tests --solver-partition --benchmark`
in ambiente Qt offscreen; senza `--benchmark` esegue soltanto le
regressioni. Protocollo, dati e limiti sono conservati in
[solver-mesh-gpu-2026-10-25.json](benchmarks/solver-mesh-gpu-2026-10-25.json).

### Verifica Linux/NVIDIA del 25 ottobre 2026

Build Release e 16 regressioni superate su Xeon W-10885M/Quadro RTX 3000.
Sul documento Linux da 1204 feature: mediana ricostruzione 24,523 → 23,744 s;
apertura con cache 7,081 → 5,932 s. Tre campioni per modalità, intervalli
sovrapposti; risultati geometrici e mesh visibili identici. Nessuna coppia GPU
esercitata dal documento; CUDA verificato separatamente nei test dedicati.
Protocollo, limiti e riproduzione nel [rapporto Linux](linux-solver-mesh-2026-10-25.md).

## Lettura cache e prosecuzione CUDA (26 ottobre 2026)

Il [confronto del lettore a blocchi](cache-read-optimization-2026-10-25.md) misura separatamente l'apertura con cache. Non attribuire questi risultati al solver o alla GPU. Il pool CUDA limita la cache inattiva a64MiB complessivi host/device. Il [budget dei buffer di lavoro attivi](cuda-active-budget-2026-10-26.md) aggiunge128MiB e al massimo4richieste, con prenotazione prima delle allocazioni e ritorno temporaneo alla CPU sotto pressione. Superfici caricate, contesto/driver e altri backend restano esclusi. `forgecad_cuda_trim_idle()` libera gli slot disponibili senza toccare quelli in uso; worker attivi possono successivamente ripopolare la cache.

Avanzamento, limiti e passi ancora aperti: [roadmap verificata su mouse2 e CUDA](solver-cuda-roadmap-2026-10-26.md). Specializzazioni CUDA opt-in con `FORGECAD_CUDA_SPECIALIZED=1`; il generico rimane predefinito.

[Export B-spline e trascinamenti ammissibili](solver-cuda-export-drag-2026-10-26.md): regressioni permanenti CPU/CUDA degli scrittori STL/OBJ, correzioni sulla geometria realmente serializzata e confronto isolato su7schizzi di mouse2.

[Confronto numerico reale mouse2](mouse2-mesh-cpu-cuda-2026-10-26.md): vertici CPU/CUDA identici, firma diversa limitata a 23 normali; 574 triangoli degeneri comuni del viewport individuati, ancora da filtrare. Nessun benchmark di velocità in questa verifica.

## Anteprime storiche e contesto OpenGL (26 ottobre 2026)

La preparazione delle mesh differite avviene prima delle passate GL: l'event loop responsivo può rendere corrente il contesto del compositore Qt. Ripristino di contesto/FBO e viewport prima del rendering e protezione del paint rientrante evitano di conservare risorse grafiche create nel contesto sbagliato. [Correzione e regressione mouse2](history-preview-mouse2-2026-10-26.md): prima anteprima e tre riaperture identiche al riferimento con cache ricreata, anche dopo rigenerazione completa; 32 CTest e QA nativa PASS.

## Ripresa Vulkan dopo inattività

Prove del 1 dicembre 2026 su una copia di `Ciotola.prt` con Qt 6.12.1, Wayland
e viewport di 2298 × 1293 pixel. Il banco di prova invia eventi Qt di mouse
e rotella. Per ogni combinazione misura i primi cinque fotogrammi consegnati
a Qt in tre riprese dopo cinque secondi di inattività. La mediana aggrega
i quattro intervalli successivi al primo fotogramma di ogni ripresa.

| Quadro RTX 3000, MSAA 8×, senza overlay | Primo frame, rotazione | Primo frame, zoom | Intervalli, rotazione | Intervalli, zoom |
| --- | ---: | ---: | ---: | ---: |
| OpenGL, pannello aperto con sfocatura a 35 px | 2,6 ms | 17,0 ms | 33,4 ms | 33,4 ms |
| Vulkan FIFO, pannello chiuso | 20,2 ms | 30,1 ms | 33,5 ms | 33,4 ms |
| Vulkan FIFO, pannello aperto con sfocatura a 35 px | 18,8 ms | 33,3 ms | 33,4 ms | 33,6 ms |
| Vulkan Mailbox, pannello aperto con sfocatura a 35 px | 21,3 ms | 31,7 ms | 26,6 ms | 26,9 ms |

Nella rotazione continua NVIDIA la mediana era circa 16,7 ms sia a pannello
chiuso sia con il vetro aperto. Alla ripresa, il contatore QRhi ha rilevato
gli stessi due buffer statici e zero caricamenti in 98 fotogrammi misurati
con MangoHud. Nei campioni NVIDIA senza overlay, la GPU scendeva a P8 e
300 MHz durante la pausa. La VRAM restava a circa 491 MiB alla ripresa.
Il cambio di frequenza coincide con gli scatti. Su Vulkan la registrazione
dei comandi è durata circa 0,05 ms in mediana. Un profilo separato ha
misurato meno di 1 ms dentro il primo paint QRhi alla ripresa. Questi tempi
lasciano parte della latenza nella pianificazione e consegna del fotogramma.
Le misure sono prese ai segnali Qt di fine invio del frame.

La modalità opzionale `FORGECAD_VULKAN_LOW_LATENCY=1` richiede a Qt un
intervallo di swap pari a zero quando ForgeCAD è avviato con Vulkan o Auto
su Linux. Nell’eseguibile release con la Quadro, Qt ha creato la swapchain
FIFO con l’impostazione predefinita e Mailbox con l’opzione. Il miglioramento
misurato su questo sistema riduce gli intervalli dopo la pausa e lascia
un residuo rispetto alla rotazione continua. La qualità di MSAA resta
quella selezionata. Con MangoHud a schermo gli intervalli si sono ridotti
da 35,4 a 29,6 ms in rotazione e da 33,9 a 28,4 ms in zoom nel confronto
ripetuto, con una prima risposta più lenta. Forzando la modalità da
MangoHud con il CSV in registrazione, il miglioramento è stato variabile.
[Selezione della modalità in Qt](https://raw.githubusercontent.com/qt/qtbase/dev/src/gui/rhi/qrhivulkan.cpp)

Vetro QRhi verificato in precedenza su 80 aggiornamenti consecutivi con
zoom, rotazione e pannello in movimento, MSAA 8×, mediana 17 ms su NVIDIA e
33 ms su Intel. La prova in OpenGL ha misurato 32 ms. Il cambio di intensità
dal menu e la scala UI al 150% sono stati verificati.

### Presentazione misurata dal compositore Wayland

Il banco di prova ha chiesto un riscontro `wp_presentation` prima del
disegno di ogni fotogramma, sulla superficie principale della finestra.
L’origine dei tempi è l’invio dell’evento Qt al viewport. OpenGL e Vulkan
sono stati misurati sulla stessa Quadro RTX 3000 con `Ciotola.prt`, MSAA 8×,
viewport 2298 × 1293 e pannello incorporato aperto. Ogni riga riporta sei
riprese per gesto, dopo cinque secondi di inattività. Display a circa
60 Hz e overlay MangoHud disattivato. [Protocollo di presentazione](https://raw.githubusercontent.com/wayland-mirror/wayland-protocols/main/stable/presentation-time/presentation-time.xml)

| Configurazione | Primo frame, rotazione (mediana / p95) | Primo frame, zoom (mediana / p95) |
| --- | ---: | ---: |
| OpenGL completo | 50,5 / 60,4 ms | 63,0 / 72,5 ms |
| Vulkan FIFO completo | 75,4 / 88,4 ms | 84,4 / 97,0 ms |
| Vulkan FIFO con annotazioni nascoste | 64,1 / 68,9 ms | 77,3 / 96,4 ms |
| Vulkan FIFO con sfocatura di pannello e ribbon a zero | 80,1 / 94,0 ms | 96,6 / 102,2 ms |

L’inizio del paint in rotazione è arrivato a 6,8 ms mediani in Vulkan
completo e a 2,0 ms con le annotazioni nascoste. La sfocatura a zero
non ha prodotto un vantaggio in questa misura. I tempi Wayland confermano
una differenza all’apparizione della scena dopo il primo input e includono
l’attesa dopo i segnali Qt usati nelle misure precedenti.

#### Ridisegno parziale e prova a swapchain diretta

La prova con i limiti indicati da `QPicture` ha lasciato alcune etichette
nella posizione precedente. Il motore Qt registra il testo ma omette i
glifi ordinari dal rettangolo riportato. La seconda prova ha incluso
esplicitamente i limiti del testo con un dispositivo di misura. I pixel
del backing store osservati dopo rotazione, visibilità, chiusura del
pannello e ridimensionamento coincidevano con la release in tutte le
dieci acquisizioni a 100% e 150%. La latenza è però salita a 80,7 ms
in rotazione e 99,2 ms in zoom, in mediana. Le due varianti sono state
scartate. [Motore QPicture di Qt](https://raw.githubusercontent.com/qt/qtbase/dev/src/gui/image/qpaintengine_pic.cpp)

Il prototipo `QRhi + QWindow` riusa la scena di Ciotola e le passate
geometriche con MSAA 8×, su una finestra di prova della stessa dimensione.
La swapchain appartiene alla finestra nativa. Il confronto esclude
annotazioni e sfocatura e tiene chiuso il pannello nel controllo Qt
Widgets. Sei riprese per gesto con lo stesso riscontro Wayland.

| Presentazione della scena Vulkan | Primo frame, rotazione (mediana / p95) | Primo frame, zoom (mediana / p95) |
| --- | ---: | ---: |
| `QRhiWidget`, senza annotazioni e sfocatura | 86,5 / 184,2 ms | 93,6 / 97,6 ms |
| `QWindow` a swapchain diretta | 46,9 / 56,9 ms | 63,1 / 69,4 ms |

La prima versione del banco con due dispositivi Vulkan nello stesso
processo si è arrestata in chiusura nel driver NVIDIA. La ripetizione
completata e chiusa correttamente ha preparato le mesh con la finestra
CAD OpenGL e usato Vulkan nella sola finestra di prova. Il prototipo
misura la scena, mentre il ribbon e i pannelli richiedono un progetto
di composizione. Qt documenta che una finestra nativa incorporata si
sovrappone alla gerarchia dei widget come un riquadro opaco.
[Incorporazione di QWindow](https://doc.qt.io/qt-6/qwidget.html#createWindowContainer)

#### Finestra ForgeCAD con presentazione diretta

`FORGECAD_RENDERER=vulkan-direct` abilita la superficie Vulkan nativa sotto
la finestra Qt su Wayland. La passata finale QRhi presenta la scena con
MSAA risolto e il vetro della scena. Wayland compone sopra la superficie
i widget Qt e le annotazioni, con i controlli gestiti dalla finestra
principale. Le finestre Vulkan delle schede nascoste vengono rilasciate e
ricreate quando tornano visibili. Il renderer e le passate di sfocatura
QRhi sono condivisi con il percorso `QRhiWidget`. Lo shader della
sfocatura è stato verificato nei pacchetti SPIR-V e MSL. Il percorso
nativo di presentazione richiede ancora un’integrazione su macOS.

La release ha aperto una copia di `Ciotola.prt` con MSAA 8×. In KWin
Wayland con output virtuale, a scala 100% e 150%, la prova ha verificato
il click sul pannello, i controlli del ribbon, il ritorno alla scheda di
Ciotola e il ridimensionamento. Variando separatamente la sfocatura di
ribbon e pannello, i pixel sono cambiati nelle aree previste e sono
rimasti identici nell’area di controllo esterna. Il runner QRhi a finestra
nativa ha superato le regressioni Vulkan su NVIDIA e Intel.

Il confronto è stato ripetuto nella sessione KWin con output virtuale a
60 Hz, con Quadro RTX 3000, viewport da 2298 × 1265 pixel, pannello
incorporato aperto, sfocatura 35 px, MSAA 8× e overlay MangoHud disattivato.
Sei rotazioni e sei zoom per configurazione, ciascuno dopo cinque secondi
di inattività. `wp_presentation` misura il primo fotogramma dall’invio
all’applicazione dell’evento Qt. In `vulkan-direct` il riscontro è quello
della sottosuperficie che presenta la scena. Negli altri casi è quello
della finestra principale.

| Presentazione, output virtuale | Primo frame, rotazione (mediana / p95) | Primo frame, zoom (mediana / p95) |
| --- | ---: | ---: |
| OpenGL | 34,0 / 44,7 ms | 56,9 / 61,8 ms |
| Vulkan con `QRhiWidget` | 36,2 / 45,2 ms | 53,8 / 61,4 ms |
| Vulkan diretto | 55,5 / 58,1 ms | 66,8 / 73,9 ms |

Gli intervalli mediani dei fotogrammi successivi erano 33,3 ms per tutti
i casi. In questa sessione il percorso diretto ha aumentato la latenza
al primo fotogramma. Il display fisico era bloccato durante il confronto,
quindi questi tempi descrivono il solo output virtuale KWin.

#### Scene con molti solidi

Nella prova interattiva sul display fisico l’utente riferisce un
miglioramento con Vulkan diretto rispetto al precedente percorso Vulkan,
con zoom e rotazione ancora meno fluidi di OpenGL. Il confronto con
Ciotola non isola la scalabilità al crescere dei solidi visibili.

Il controllo del codice conferma il riuso dei buffer statici in QRhi.
OpenGL usa anche mesh istanziate per le ripetizioni disgiunte. Le passate
QRhi usano la tessellazione completa del risultato per queste copie e
inviano le mesh dei singoli corpi separatamente. Durante l’hover OpenGL
può inoltre usare il buffer degli identificatori GPU, mentre QRhi passa
alla ricerca geometrica su CPU. L’hover e l’orbita vanno misurati
separatamente. Queste differenze sono verificate nel codice, mentre la
loro incidenza sulla fluidità di un documento con molti solidi resta da
misurare a parità di pannello, MSAA e inquadratura sullo stesso display.

#### Verifica su 2550_ASSIEME-ST5674-COMPLETO.prt del 1 dicembre 2026

Copia dell’originale, 1.200 record, 1.196 corpi logici, 1.191 solidi
visibili e 11.685.567 triangoli nel preset di prova. L’istanza dell’utente
indicava la Quadro RTX 3000 con `vulkan-direct`. NVIDIA attribuiva allo
stesso PID 2.110 MiB, inclusa la memoria del processo associata a CUDA.
L’RSS campionato era 2.372.080 KiB. Il PID aveva aperto anche il nodo Intel
`renderD128`, il cui contatore `drm-engine-render` era a zero nel campione.
Il nodo NVIDIA era `renderD129`.

La selezione usa i box già calcolati per scartare corpi prima di
scorrere triangoli o proiettare polilinee. In QRhi il picking normale
considera il solido opaco davanti. Bordi confermati e hover del singolo
bordo sono disegnati opachi sopra la base e la patch dell’anteprima. I
bordi candidati della faccia rispettano la profondità. La prova pixel
QRhi è passata su NVIDIA e Intel. Nel pannello Raccordo sono stati
verificati hover, selezione e patch ambra su un cubo e su un bordo del
corpo al record 1198 dell’assieme, con raggio 0,35 e 2.244 vertici di
anteprima.

In KWin con output virtuale sulla Quadro, viewport 2298 × 1293, MSAA 8×,
pannello aperto con sfocatura 35 px, sono stati registrati i segnali di
fine invio del frame durante 3,6 s di movimento per gesto. Gli intervalli
sono calcolati dopo i primi 350 ms. Il confronto esclude l’apertura del
documento e include una ripetizione per configurazione.

| Configurazione | Rotazione, mediana / p95 | Zoom, mediana / p95 |
| --- | ---: | ---: |
| OpenGL | 17,5 / 19,8 ms | 17,5 / 19,0 ms |
| Vulkan diretto, prima dell’indice per i colori | 30,9 / 45,7 ms | 29,3 / 43,9 ms |
| Vulkan diretto, indice per i colori della scena corrente | 31,5 / 40,2 ms | 22,7 / 35,1 ms |

Il divario con OpenGL resta visibile in questa prova. Il primo tentativo
di avviare Vulkan con la finestra già mostrata non ha consegnato nuovi
frame dopo il caricamento nel banco Wayland virtuale. Il benchmark valido
apre il documento prima di mostrare la finestra. Un tentativo di prova
dell’anteprima si è interrotto per lo stesso sintomo e il successivo ha
completato il flusso. Il collaudo del pannello riguarda Raccordo.

Per attribuire il divario con OpenGL, misurare separatamente preparazione
CPU, tempo GPU con timestamp QRhi e consegna sul display. Per gli assiemi,
le ottimizzazioni candidate sono culling per inquadratura, mesh indicizzate
e istanziazione delle parti effettivamente identiche. Qt 6.12 espone anche
il raggruppamento dei comandi indiretti quando l’adattatore lo supporta.
La prova su 2550 ha verificato l’indice dei colori e il picking.
[Comandi QRhi](https://doc.qt.io/qt-6/qrhicommandbuffer.html)

#### Profilo CPU, GPU e presentazione del 2550 sul display fisico

1 dicembre 2026. Quadro RTX 3000 con driver 620.73.04, Qt 6.12.1 e KWin
Wayland, output fisico di circa 60 Hz. Stessa copia del PRT, 1.196 corpi
logici e 11.685.567 triangoli nel preset di prova. Viewport 2298 × 1293,
MSAA 8×, pannello incorporato aperto, sfocatura 35 px, MangoHud disattivato.
Una sessione per modalità, con circa 4,4 s per gesto. Scartati i primi
350 ms delle serie continue e misurate anche tre riprese per gesto dopo
cinque secondi di inattività. La strumentazione è stata compilata in una
copia temporanea usando i sorgenti e gli altri oggetti della release.

Il tempo CPU in Direct esclude acquisizione e invio e include preparazione,
creazione dei pacchetti di scena e registrazione. In `QRhiWidget` è il
tempo del callback di rendering. In OpenGL è il tempo trascorso nella
funzione di paint e include possibili attese interne del driver. Le query
GPU sono asincrone. Il valore Vulkan riguarda l’ultimo frame completato,
mentre la query OpenGL racchiude il paint del viewport, prima della
composizione della finestra Qt. Il tempo dopo il ritorno di `endFrame`
fino alla conferma Wayland può includere la coda GPU e la presentazione.
Le durate si sovrappongono e vanno interpretate nei rispettivi confini.
[Timestamp QRhi](https://doc.qt.io/qt-6/qrhicommandbuffer.html#lastCompletedGpuTime)

| Modalità | CPU zoom mediana / p95 | GPU zoom mediana / p95 | Inizio frame → display, zoom mediana / p95 | Intervallo display, rotazione mediana / p95 | Intervallo display, zoom mediana / p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| OpenGL | 16,22 / 17,46 ms | 15,36 / 16,72 ms | 44,13 / 51,80 ms | 16,68 / 16,69 ms | 16,68 / 16,69 ms |
| Vulkan con `QRhiWidget` | 1,73 / 2,40 ms | — | 42,09 / 51,45 ms | 16,68 / 33,35 ms | 16,68 / 33,36 ms |
| Vulkan diretto FIFO | 2,08 / 3,09 ms | 10,73 / 12,28 ms | 42,43 / 48,40 ms | 33,36 / 50,04 ms | 33,36 / 33,37 ms |
| Vulkan diretto Mailbox | 2,10 / 2,75 ms | 10,04 / 12,42 ms | 43,38 / 52,29 ms | 33,36 / 33,37 ms | 33,36 / 33,37 ms |

Le presentazioni associate in zoom sono 249, 225, 127 e 130 nell’ordine
in tabella. Il riscontro `wp_presentation` proviene dalla sottosuperficie
Vulkan nel percorso diretto e dalla finestra principale per gli altri
renderer. `endFrame` in Vulkan diretto impiega in mediana circa 0,8 ms;
il riscontro Wayland arriva in mediana 39,6 ms dopo il suo ritorno in
FIFO e 40,6 ms in Mailbox. Il log Qt ha confermato Mailbox con
`FORGECAD_VULKAN_LOW_LATENCY=1`. La modalità ha ridotto il p95 in
rotazione, con la stessa cadenza mediana di circa 30 frame al secondo.

La cadenza continua e il ritardo dopo inattività sono fenomeni distinti.
OpenGL ha ricevuto riscontro per tutte le riprese, con mediane del primo
frame di 148 ms in rotazione e 163 ms in zoom. `QRhiWidget` ha ricevuto
riscontro per tutte le riprese e ha impiegato circa 287 e 366 ms. Per
ciascuna modalità diretta c’è un solo riscontro su sei nella finestra di
osservazione di circa 450 ms. Il campione è insufficiente per stimare
una latenza di ripresa nel percorso diretto.

**Decisione.** Tenere Qt Widgets e il renderer QRhi condiviso. Con lo
stesso file, geometria e shader, `QRhiWidget` raggiunge sul display la
cadenza mediana di OpenGL durante il movimento continuo. Il divario della
superficie Vulkan diretta in questa configurazione è quindi attribuibile
al percorso di presentazione. OpenGL resta il riferimento pratico su
Linux finché la ripresa Vulkan e il p95 sono peggiori. La presentazione
va valutata per ciascun sistema operativo.

| Sistema | Backend obiettivo | Stato ForgeCAD |
| --- | --- | --- |
| Linux | Vulkan con QRhi e fallback OpenGL | Provati sulla Quadro. Superficie diretta sperimentale Wayland. |
| macOS | Metal con QRhi | Backend previsto dal codice. Prestazioni e presentazione nativa da verificare su Mac. |
| Windows | Direct3D 11 con QRhi, Direct3D 12 da confrontare | Il CMake limita il target QRhi a Linux/macOS, esclude HLSL e la CI copre Linux/macOS. Servono build, selezione del backend e collaudo Windows. |

Sulla macchina Linux, `qsb` ha generato pacchetti di prova con SPIR-V,
HLSL 50 e MSL 12 per tutti e cinque gli shader del viewport. La prova
verifica la traduzione degli shader. Compilazione e rendering Direct3D
restano da verificare su Windows. BGFX copre Vulkan, Metal e Direct3D
sui tre sistemi e richiederebbe una nuova integrazione con le finestre
Qt. I tempi osservati non motivano quella sostituzione.
[Backend Qt](https://doc.qt.io/qt-6/qrhiwidget.html)
[Shader Qt](https://doc.qt.io/qt-6/qt-add-shaders.html)
[Piattaforme BGFX](https://bkaradzic.github.io/bgfx/overview.html)

#### Prototipo Qt Quick sul display fisico

1 dicembre 2026. Un `QQuickRhiItem` disegna i frame reali di ForgeCAD in
una `QQuickWindow` Vulkan con ciclo di rendering su thread dedicato.
Il target del CAD usa MSAA 8×, risolto su una texture. La finestra Qt Quick
usa un singolo dispositivo QRhi per la scena e l’interfaccia. Riusa la
camera, i buffer, la profondità e il compositore della sfocatura di
ForgeCAD. Ribbon, annotazioni e pannello sono una UI QML semplificata
per la prova. I controlli delle viste comandano la camera reale e il
pannello modifica la sfocatura. Il prototipo è una build temporanea
separata dall’applicazione. [QQuickRhiItem](https://doc.qt.io/qt-6/qquickrhiitem.html)

Prove su copie di `Ciotola.prt` e `2550_ASSIEME-ST5674-COMPLETO.prt`.
Verificati pulsante del ribbon, rotella e trascinamento con eventi
consegnati alla finestra Qt Quick. Sul 2550 il confronto delle immagini
con sfocatura a 35 e a 0 px cambia 67.296 pixel nell’area del ribbon e
20.643 nel pannello. I pixel della zona di controllo esterna coincidono.
Il collaudo va ripetuto con il ribbon completo e i pannelli reali, oltre
che su macOS e Windows.

Test sul display fisico a circa 60 Hz, Quadro RTX 3000 e Qt 6.12.1 su
KWin/Wayland. Viewport 2298 × 1293, pannello 400 × 1136 aperto, blur 35 px,
MSAA 8×. L’assieme ha 1.196 corpi logici e 11.685.567 triangoli nel
preset di prova. Il benchmark ripete lo stesso profilo di input viewport
per circa 4,4 s per gesto e misura la presentazione con `wp_presentation`.
Sono esclusi i primi 350 ms del movimento continuo. Per la ripresa ci
sono tre campioni per gesto dopo cinque secondi di inattività. Il dato
OpenGL viene dal profilo fisico precedente, con lo stesso assieme e le
stesse condizioni. `QRhiWidget` è stato riprovato nella sessione attuale.

| Presentazione | Rotazione continua, mediana / p95 | Zoom continuo, mediana / p95 | Primo frame dopo pausa, rotazione / zoom, mediane |
| --- | ---: | ---: | ---: |
| OpenGL con Qt Widgets | 16,68 / 16,69 ms | 16,68 / 16,69 ms | 148 / 163 ms |
| Vulkan con `QRhiWidget` | 16,68 / 33,36 ms | 16,68 / 33,36 ms | 276 / 350 ms |
| Vulkan con `QQuickWindow` | 16,68 / 16,69 ms | 16,68 / 16,69 ms | 161 / 197 ms |

Per Qt Quick sono state associate 234 presentazioni in rotazione e 239
in zoom. In zoom la GPU impiega 10,82 ms mediani per il frame, inclusa
l’interfaccia. La preparazione dei pacchetti durante la sincronizzazione
impiega 1,97 ms e la registrazione delle passate CAD 0,70 ms. La durata
delle due fasi CPU ha confini distinti dal timestamp GPU. Il primo frame
dopo la pausa si è presentato in tutte e sei le prove Qt Quick.

Il prototipo riproduce la regolarità di OpenGL durante il movimento
continuo e riduce il ritardo dopo la pausa rispetto a `QRhiWidget`.
OpenGL resta il riferimento per la ripresa. La prova dimostra l’effetto
sulla cadenza con questa UI QML semplificata. Il confronto con l’intera
interfaccia sulla stessa scena resta il criterio per un eventuale porting.

#### Memoria sul 2550

Profilo aggiuntivo del 1 dicembre 2026 con lo stesso eseguibile di prova e
una copia identica del 2550, una esecuzione per modalità in sequenza sul
monitor fisico. Quadro RTX 3000, 2298 × 1293, scala 1, MSAA 8×, pannello
400 × 1136 aperto con sfocatura di 35 px. L'interfaccia QML del prototipo
è più piccola dell'interfaccia Qt Widgets. Tutte le esecuzioni hanno
terminato il profilo di entrambi i gesti e delle sei riprese dopo pausa.

La tabella usa la mediana dei campioni raccolti da 1 a 4 secondi dopo lo
zoom per la scena ferma. RSS e PSS sono letti da `smaps_rollup`, il picco
RAM dell'intera esecuzione dal contatore `VmHWM`, la VRAM per PID da
`nvidia-smi`. Il dato NVIDIA include le allocazioni CUDA attribuite al
processo. I picchi VRAM sono massimi campionati ogni circa 0,6 secondi.

| Presentazione | RSS in pausa | PSS in pausa | Picco RAM | VRAM in pausa | Picco VRAM campionato |
| --- | ---: | ---: | ---: | ---: | ---: |
| OpenGL | 2,61 GiB | 2,56 GiB | 2,82 GiB | 1,20 GiB | 1,21 GiB |
| Vulkan con `QRhiWidget` | 3,25 GiB | 3,20 GiB | 6,87 GiB | 2,10 GiB | 2,10 GiB |
| Vulkan con `QQuickWindow` | 3,42 GiB | 3,36 GiB | 7,01 GiB | 2,11 GiB | 2,11 GiB |

La VRAM resta stabile durante i gesti e nelle pause in questa prova.
Entrambe le presentazioni Vulkan raggiungono il picco RAM prima della
rotazione automatizzata, mentre vengono preparati i primi frame del
modello caricato. Il picco ricade nella fase del primo caricamento dei
buffer statici e richiede una misura per allocazione prima di attribuirlo
alle singole copie. Il renderer mette gli stream appena impacchettati in
un unico batch tramite l'overload che copia i dati. Qt 6.10 e successive
accettano anche il trasferimento di proprietà di un `QByteArray`. Sono
candidati da misurare la riduzione del formato e un limite sui byte degli
upload in volo. [API upload QRhi](https://doc.qt.io/qt-6/qrhiresourceupdatebatch.html#uploadStaticBuffer-1)

Nel prototipo interattivo già aperto era stato osservato un campione di
3,27 GiB RSS, 6,95 GiB di picco RAM e 2.160 MiB di VRAM sullo stesso
assieme. I risultati della tabella provengono dal profilo automatizzato.
Log e CSV del profilo in `/tmp/forgecad-qquick-mem.1ur1yhaj`.

Il codice spiega una parte plausibile del divario in VRAM. QRhi carica
le facce come triangoli non indicizzati e ogni vertice contiene 48 byte
fra posizione, normale, RGBA, flag di clipping e materiale. Il percorso
OpenGL carica posizione e normale con 24 byte per vertice e passa il
colore tramite uniform. Se tutti gli 11.685.567 triangoli contati sono
caricati una volta, i flussi delle sole facce valgono rispettivamente
1,57 e 0,78 GiB. La stima esclude bordi, MSAA, sfocatura, swapchain,
allocazioni di staging e memoria CUDA. La quota effettiva di ogni voce
richiede contatori di allocazione GPU per categoria.

SolidCraft prepara il viewport con un renderer proprio e lo disegna
tramite il callback `egui-wgpu`, usando il render pass che egui gli passa.
`wgpu` fornisce i backend Vulkan, Metal e D3D12. Il progetto ha inoltre
adottato istanze della stessa mesh, vertici indicizzati e scarto delle
istanze fuori dalla vista. Il report SolidCraft su Linux per un assieme
STEP da 1.163 corpi documenta rallentamenti di navigazione e le correzioni
proposte. L'instancing si applica ai corpi che condividono la geometria.
[Callback SolidCraft](https://github.com/tangency-labs/solidcraft/blob/main/crates/viewport-egui/src/lib.rs)
[Confronto sulle mesh condivise](https://github.com/tangency-labs/solidcraft/pull/4647)
[Segnalazione su 1.163 corpi](https://github.com/tangency-labs/solidcraft/issues/3720)
[Backend wgpu](https://wgpu.rs/doc/wgpu/struct.Backends.html)

La decisione proposta per ForgeCAD è mantenere OpenGL come riferimento
operativo, ridurre i dati statici duplicati in QRhi e misurare il nuovo
layout su tutte le modalità. Qt Quick permette anche di registrare disegni
QRhi nella passata della scena, come il callback di SolidCraft. Vale la
pena provarlo per misurare il costo del passaggio intermedio del
`QQuickRhiItem`, mantenendo la sfocatura come parte della prova. Un renderer
C++ basato su `wgpu-native` darebbe indipendenza da QRhi e richiederebbe una
nuova integrazione di composizione, shader e passate CAD. QQuick, Metal e
D3D12 richiedono un collaudo con l'interfaccia completa su ogni piattaforma.
[Esempio Qt RHI sotto QML](https://doc.qt.io/qt-6/qtquick-scenegraph-rhiunderqml-example.html)
[API C wgpu-native](https://github.com/gfx-rs/wgpu-native)

#### Viewport Qt Quick con pannelli Qt Widgets

Valutazione del 1 dicembre 2026. `PdfWindow::initializeSceneAndTree`
installa già il viewport come widget centrale e lo `StoryboardTree` in
un `QDockWidget` separato. Per la prossima prova si propone una
`QQuickWindow` nativa nella zona centrale tramite
`QWidget::createWindowContainer`. Candidati al riuso sono le schede, le
azioni del ribbon, i pannelli Qt Widgets e i collegamenti C++ con il
modello, la selezione e le anteprime. Ribbon disposto sopra il viewport
e pannelli a lato possono occupare regioni separate del layout.

La superficie nativa si presenta come un rettangolo opaco sopra la
gerarchia dei widget. Annotazioni, maniglie e altri elementi interni al
viewport si compongono in Qt Quick. Un pannello che sfoca il CAD dietro
di sé richiede composizione nella stessa superficie o un'integrazione
specifica. Nel layout laterale il pannello usa lo sfondo del proprio tema
e lo spazio disponibile al disegno si riduce quando viene aperto.
`QQuickWidget` permette l'integrazione come widget ordinario, al costo di
una passata offscreen aggiuntiva e della disattivazione del ciclo di
rendering su thread dedicato.
[Contenitore nativo Qt](https://doc.qt.io/qt-6/qwidget.html#createWindowContainer)
[Prestazioni di QQuickWidget](https://doc.qt.io/qt-6/qquickwidget.html#performance-considerations)

L'assetto è proposto. Le misure precedenti appartengono alla finestra
Qt Quick autonoma. Per valutare il contenitore nel layout reale,
misurare cadenza, ripresa e memoria sul 2550 nella stessa area di disegno,
con MSAA 8×, e collaudare cambio scheda, focus e aggancio pannelli. Su
Ciotola verificare selezione dallo storyboard, picking, anteprima e
sezione. L'integrazione del contenitore e i backend Metal e Direct3D
richiedono prove rispettivamente su macOS e Windows.

#### Ribbon e pannelli reali nella finestra Qt Quick

Prototipo separato del 1 dicembre 2026. La finestra principale, il dock
con `StoryboardTree` e le schede usano Qt Widgets. Sopra l'area centrale,
`QWidget::createWindowContainer` ospita una `QQuickWindow` Vulkan con la
scena CAD QRhi, le etichette di piani e assi e la composizione di ribbon
e pannelli. La vista usa il renderer `ViewportRhiRenderer` già esistente.

Il prototipo conserva una sola istanza per controllo. Riusa la rasterizzazione
Qt Widgets del `RibbonPreview` reale e delle istanze embedded di
`FunctionDialogPanel`, compresi maschera, titoli e comandi contestuali.
Una variazione aggiorna la relativa texture del scene graph. Le regioni
registrate dai widget vanno direttamente al compositore QRhi che sfoca
il frame corrente. I clic vengono accodati ai widget originali così una
QAction può avviare un loop modale senza rientrare nel dispatcher dei
puntatori di Qt Quick. La prima versione sincrona poteva saltare durante
la restituzione al dispatcher dopo la chiusura del pannello Raccordo.
[Texture Qt Quick](https://doc.qt.io/qt-6/qquickwindow.html#createTextureFromImage)

Su `Ciotola.prt` la prova invia eventi alla `QQuickWindow` e ai widget
nativi. Verifica selezione di un piano dallo storyboard, schede Analisi,
Vista e Modello del ribbon, rotella, rotazione, apertura di Raccordo,
checkbox dell'anteprima, scelta di un bordo e chiusura del pannello.
Le catture confrontano il ribbon visibile e nascosto e la sfocatura di
Raccordo attiva e a zero. La prova copre il picking e i controlli del
dialogo. La conferma della feature e il calcolo dell'anteprima del
raccordo sulla geometria di Ciotola restano da collaudare.

Tre esecuzioni consecutive sulla build finale sono terminate con codice 0.
Il confronto visivo cambia 303.494 pixel nella regione del ribbon e
118.674 nella zona interna del pannello Raccordo. Le preferenze sono
isolate e i file PRT usati sono copie.

Sul display fisico a circa 60 Hz, Quadro RTX 3000, KWin/Wayland, Qt 6.12.1,
2550 da 1.196 corpi e 11.685.567 triangoli, viewport 2298 × 1293 e MSAA 8×.
Confronto con il profilo precedente nello stesso preset, con pannello
standard di prova 400 × 1136 aperto e sfocatura di 35 px. L'input di
benchmark passa per il controller della vista, le presentazioni fisiche
sono registrate da `wp_presentation` sulla superficie figlia Qt Quick.

| Presentazione | Intervallo frame continuo, mediana / p95 | Primo frame dopo 5 s, rotazione / zoom, mediane | RSS a riposo | Picco RAM | VRAM a riposo |
| --- | ---: | ---: | ---: | ---: | ---: |
| QQuickWindow autonoma, UI semplificata | 16,68 / 16,69 ms | 161 / 197 ms | 3,42 GiB | 7,01 GiB | 2,11 GiB |
| QQuickWindow incorporata, ribbon e pannello Qt Widgets | 16,68 / 16,69 ms | 192 / 198 ms | 3,34 GiB | 7,00 GiB | 2,08 GiB |

Nel prototipo ibrido sono state associate 249 presentazioni in rotazione
continua e 242 in zoom. L'intervallo in tabella vale per entrambi i gesti.
Il contatore delle acquisizioni e degli upload di ribbon e pannello resta
a zero dall'inizio degli input fino alla fine del profilo. La scena e la
sfocatura cambiano con la camera mentre la texture dei controlli è riusata.
Le misure sono un campione sullo stesso sistema e non stabiliscono un
calo di memoria dovuto al nuovo layout.

Launcher, sorgenti del ponte temporaneo, copie dei modelli, cattura e log
sono in `/tmp/forgecad-qquick-hybrid.25tjpZ`. La build è collegata agli
oggetti Release esistenti di ForgeCAD. La verifica riguarda una scheda in
Linux/Wayland con Vulkan. Menu popup, cambi fra documenti, anteprime delle
funzioni e backend Metal/D3D richiedono altre prove.

#### Riapertura delle anteprime e GPU indicata nel footer

Il prototipo Qt Quick notificava al footer il contesto iniziale OpenGL/Mesa
Intel creato dai widget prima di attivare la superficie ibrida. La scena
usava già Vulkan sulla Quadro RTX 3000. Il footer della vista ibrida ora
riceve API e nome dell'adattatore dal renderer attivo e aggiorna Qt Widgets
sul thread GUI. L'indicazione CUDA resta riferita alla tessellazione.

La riapertura di una feature invariata conserva il B-rep del risultato.
Raccordi, smussi, estrusioni e rivoluzioni combinate riusano anche lo stile
dell'anteprima locale. Unione e raccordo mostrano la base con la patch.
La sottrazione mostra le facce conservate e la patch nel corpo rifilato.
Il worker estrae la presentazione dal B-rep esistente alla prima necessità.
Nel raccordo può estrarre i triangoli già disponibili per ID topologico,
o tassellare la sola patch quando mancano. Cache a 16 MiB con riferimenti
deboli alle basi e al risultato, chiave verificata anche su qualità e
precisione. Un cambio effettivo di parametri segue il calcolo normale.

L’11 dicembre 2026 la verifica ha riprodotto la perdita delle
isoparametriche riaprendo Estrusione e Rivoluzione con la mesh già pronta.
In Modifica, Estrusione, Rivoluzione e Loft preparano le U/V mancanti
sul B-rep esistente. Per il risultato completo la cache conserva soltanto
la griglia, mentre il viewport condivide i buffer della scena.
I renderer disegnano la griglia anche sulle anteprime opache.

La regressione confronta creazione e modifica dopo la riapertura di
copie .prt con e senza cache. Controlla il riuso della griglia e
l’invalidazione al cambio di qualità. Release Linux e runner compilati,
26 suite Qt offscreen passate. Il confronto dei framebuffer su Wayland
è passato con OpenGL su Intel P630, QRhi Vulkan su Intel P630 e Quadro RTX 3000,
e bgfx Vulkan su Quadro RTX 3000.
[Prova di regressione](../tests/test_edit_preview_reuse.h).

Raccordo 47 su copie di `Ciotola.prt`, profilo normale OpenGL Mesa Intel
P630 e profilo ibrido Vulkan Quadro RTX 3000, Wayland. In ciascuna prova
stesso B-rep e base visibile, 8.562 triangoli nella patch e 24 curve U/V.
La prima apertura ha richiesto un worker di visualizzazione, la seconda
ha condiviso gli stessi buffer di patch e griglia senza avviare un worker.
Il confronto con la griglia temporaneamente esclusa cambia 19.177 pixel
in OpenGL e 20.524 in Vulkan. In OpenGL le due coppie di prove si sono
concluse correttamente dopo aver rinviato la preparazione delle mesh fuori
dal paint, come in QRhi. In un tentativo precedente il runner OpenGL era
andato in crash durante il test di acquisizione a freddo.

Regressione `editPreviewReuse` eseguita sul display fisico in un runner
mirato collegato agli oggetti Release. Verificate anche rivoluzione in
unione e in sottrazione, incluse facce conservate, variazioni effettive e
riuso degli altri risultati previsti. App Release standard ricompilata e
verificata in avvio con OpenGL e una copia del modello. Il runner generale
CTest non è stato ricompilato interamente. Sorgenti e prove del prototipo
in `/tmp/forgecad-qquick-hybrid.25tjpZ/riuso-dopo-opengl`.

#### Scelta del renderer di produzione

Valutazione del 1 dicembre 2026. Per il rilascio Linux è preferibile
mantenere OpenGL 3.3 Core. I profili del 2550 sul display a 60 Hz,
con MSAA 8× e pannello sfocato, danno lo stesso p95 di 16,69 ms
durante zoom e rotazione per OpenGL e QQuickWindow ibrida. Dopo cinque
secondi di pausa il primo frame dello zoom arriva in mediana a 163 ms
in OpenGL e 198 ms nell'ibrido. I profili di memoria riportano 1,20 GiB
e 2,08 GiB di VRAM rispettivamente. Le misure riguardano il viewport
sullo stesso sistema e descrivono il comportamento delle implementazioni
provate. Il kernel continua a calcolare le feature C++ per entrambi i
renderer. Il riuso del B-rep e la preparazione delle anteprime hanno
un percorso condiviso.

La motivazione concreta per QRhi è provare Metal su macOS, dove Apple
mantiene OpenGL per compatibilità e ne raccomanda la migrazione. Qt offre
anche Direct3D, con integrazione e collaudo di ForgeCAD su Windows ancora
aperti. Qt Quick è una scelta per finestra e composizione, valutabile
indipendentemente dal backend. La prossima decisione sul renderer si
basa sulla parità delle funzioni e su misure di reattività, memoria e
stabilità sui sistemi interessati. [OpenGL su macOS](https://developer.apple.com/documentation/apple-silicon/porting-your-macos-apps-to-apple-silicon)
[Backend QRhi](https://doc.qt.io/qt-6/qrhi.html)

#### Toolkit e interfaccia nei CAD desktop

Valutazione del 1 dicembre 2026. SOLIDWORKS espone la finestra principale
come handle Windows e documenta l'integrazione con MFC nel FeatureManager.
Il CommandManager e le pagine PropertyManager sono componenti specifici
del CAD. Quella documentazione descrive gli elementi esposti dall'API.
[API finestra principale](https://help.solidworks.com/2024/english/api/sldworksapi/solidworks.interop.sldworks~solidworks.interop.sldworks.iframe~gethwnd.html)
[FeatureManager](https://help.solidworks.com/2024/english/api/sldworksapi/SolidWorks.Interop.sldworks~SolidWorks.Interop.sldworks.IFeatMgrView~GetFeatMgrViewWnd.html)

Gli sviluppatori di Unigraphics documentano il passaggio da Motif su Unix
a uno strato comune per le interfacce native Motif e Windows con V16 nel
2000. Per NX, Siemens documenta il proprio Block Styler per la costruzione
di dialoghi NX, usato anche internamente. PTC espone per Creo Parametric le
User Interface Foundation Classes, una libreria di componenti per dialoghi
con l'aspetto e le convenzioni di Creo. Le fonti distinguono i componenti
del CAD e le interfacce di estensione. Il toolkit interno completo delle
versioni attuali resta indeterminato.
[Storia di Unigraphics](https://doi.org/10.1109/MAHC.2024.3457235)
[Block Styler](https://www.plm.automation.siemens.com/en_gb/Images/4988_tcm642-4564.pdf#page=4)
[Creo UIFC](https://support.ptc.com/help/creo_toolkit/otk_cpp_pma/r13/usascii/creo_toolkit/user_guide/Introduction1.html)

Per ForgeCAD conviene mantenere Qt Widgets come base per finestre,
menu, dock e controlli. Il ribbon, lo storyboard e i pannelli possono
evolvere come componenti propri, indipendenti dalla scelta del renderer
3D. FreeCAD mostra un assetto desktop disponibile su Linux, macOS e
Windows, con Qt per l'interfaccia e Coin3D per la scena.
[Qt Widgets](https://doc.qt.io/qt-6/topics-ui.html)
[Architettura di FreeCAD](https://github.com/FreeCAD/FreeCAD/blob/main/README.md#overview)

#### Proposta per il flusso di modifica

Il redesign riguarda la coerenza tra ribbon, storyboard e pannello di
modifica. ForgeCAD ha già il comando attivo nel ribbon, il cursore della
storia, i comandi di conferma e annullamento e le anteprime riusabili.
La proposta è conservare posizioni prevedibili per gli strumenti più
usati, mostrare la feature in modifica e i riferimenti coinvolti nello
storyboard, e uniformare la posizione dei controlli, lo stato della
selezione, l'anteprima e gli errori nei pannelli delle diverse funzioni.
Il cursore Inserisci qui rappresenta il punto della storia e resta
riconoscibile accanto alla riga della feature in modifica.

Caso guida su Ciotola. Un clic seleziona Raccordo 47 e ne mostra la
geometria. Il doppio clic apre i parametri e sincronizza il comando nel
ribbon. Stato della preview, riferimenti da correggere, Conferma e
Annulla hanno posizioni comuni a Raccordo, Estrusione e Loft. La modifica
di un valore avvia il lavoro necessario e mantiene visibile lo stato
corrente. Questa è una proposta di usabilità da verificare su un flusso
concreto con i controlli Qt Widgets e il viewport già disponibili.

#### Conferma di Raccordo nel viewport OpenGL

Lo sviluppo Vulkan è in pausa. Il primo intervento sul flusso di modifica
agisce sul percorso condiviso di conferma delle feature. Se l'anteprima
è pronta, viene promosso il suo B-rep. Se è ancora accodata, Conferma
avvia il job subito. La sola pubblicazione di una mesh nella vista
conserva il contesto dell'anteprima. Dopo un'anteprima locale la mesh
completa viene preparata per gli stadi visibili dopo la rigenerazione.
Il messaggio di avanzamento indica quali lavorazioni vengono aggiornate.

Prova del 1 dicembre 2026 con build Release, Qt Widgets e OpenGL Mesa
Intel P630 su Wayland. Il runner ha aperto una copia di `Ciotola.prt` nel
flusso normale del documento, modificato Raccordo 47 da 2,00 a 2,05 mm e
cliccato Conferma con l'anteprima pronta. Tempi dal clic, con un campione
per versione.

| Evento | Prima | Dopo |
| --- | ---: | ---: |
| Pannello di modifica nascosto | 1 ms | 0 ms |
| Visibile l'avanzamento della rigenerazione | 611 ms | 212 ms |
| Modello aggiornato disegnato | 15,82 s | 15,62 s |
| Triangoli della mesh intermedia di Raccordo 47 | 81.016 | 0 |
| Triangoli della mesh finale | 183.880 | 183.880 |

Il B-rep dell'anteprima di Raccordo 47 è stato riusato in entrambe le
misure. La maggior parte del tempo è la rigenerazione dei raccordi 48–52,
con circa 10,7 s nel solo Raccordo 51 e circa 0,8 s per preparare la mesh
finale. Il clic immediato ha avviato il job d'anteprima in 2 ms, rispetto
ai 117 ms del caso con il ritardo attivo. Confermare a raggio invariato
ha chiuso il pannello al clic e conservato il modello esistente.

Verificati in OpenGL il riuso della stessa geometria anche se la mesh
viene pubblicata mentre Conferma attende il worker, l'errore geometrico
che riapre il pannello, Undo/Redo, il rollback e la mesh solo dello stadio
visibile. Passano anche i 138 controlli di modifica Smusso e il percorso
di riapertura delle anteprime, comprese unione e sottrazione.

#### Profilo del Raccordo 51 e riscontro storico

Prova del 1 dicembre su copia di `Ciotola.prt` con la storia tutta
attiva. La variazione di Raccordo 47 da 2,00 a 2,05 mm rigenera in
sequenza i raccordi 48–52. Raccordo 51 ha raggio 1,00 mm e lavora su
24 spigoli B-spline, tutti fra la stessa faccia piana e un fianco B-spline.
Nel log del viewport OpenGL la sua costruzione passa da 10,55 s prima
della correzione della conferma a 10,72 s dopo, con 0 ms di tassellazione
attribuita a questo stadio. Nella riproduzione senza viewport la singola
costruzione dura 10,57 s dopo il cambio del Raccordo 47 e 10,99 s se si
forza sul corpo originale di Raccordo 50 letto dalla cache del documento.

Il campionamento dello stack durante la costruzione senza viewport ha
raccolto 1.310 campioni del thread chiamante. Il 70,9% cade nella
costruzione delle curve dei giunti d'angolo tra i tratti del raccordo.
Quando un intervallo ha già raggiunto la dimensione minima e la
continuazione locale fallisce o la cubica supera lo scarto di fit,
il kernel proietta tre punti su entrambe le superfici. La ricerca
globale visita e suddivide le celle B-spline. I contatori, aggiunti
in una copia temporanea, misurano 24 giunti, 21.397 intervalli di questo
tipo e **128.382 proiezioni**. Le proiezioni da sole occupano 6,86 s
nella prova isolata del kernel attuale.
[Tracciamento delle mitre](../kernel/fk_blend_mitre.cpp#L395)
e [proiezione B-spline](../kernel/fk_surface_algo.cpp#L488).

Nella revisione `7de866c` del 26 novembre, precedente al viewport
Vulkan, coincidono il corpo del ramo di conferma che innesca la
rigenerazione, la propagazione delle dipendenze e il calcolo dei gruppi
di lavorazioni. Le proiezioni del ripiego sono nel sorgente dall'8
novembre (`a388270`).

Confronto fra i due kernel Release isolati. Ogni coppia riceve lo stesso
B-rep serializzato di Raccordo 50, gli stessi ID degli spigoli, il raggio
di 1 mm e la precisione del documento di 1e-7 mm. La misura parte dopo la
lettura del B-rep e rileva un campione per configurazione. Il confronto
tra revisioni riguarda il solo kernel con le cache geometriche fredde.

| Ingresso di Raccordo 51 | Kernel 26/11 | Kernel attuale |
| --- | ---: | ---: |
| Raccordo 50 dopo il cambio di 47 | 13,13 s | 12,95 s |
| Raccordo 50 letto dal documento originale | 13,31 s | 13,23 s |

Entrambi i kernel terminano con 110 facce, 255 spigoli e 157 vertici nei
due casi. Con l'ingresso modificato, i contatori danno lo stesso numero
di proiezioni in ciascuno dei 24 giunti sulle due revisioni. Nel kernel
storico le proiezioni costano 7,07 s nella prova strumentata.
La ricostruzione e il suo costo principale precedevano le modifiche
recenti alla conferma. La build completa del 26 novembre è stata
confrontata a sorgente per la storyboard, mentre la misura storica
esegue il kernel isolato.

#### Flusso comune dei pannelli di lavorazione

I pannelli di modellazione e schizzo condividono il percorso di conferma,
anche quando il comando parte dalla storyboard. Il footer resta accessibile
mentre scorrono i parametri. Stato dell'anteprima, errore e azioni sono
vicini, con spazio dedicato agli errori lunghi. Gli strumenti di selezione
e le verifiche di geometria restano propri di ciascun comando.

Conferma dal pannello o dal ribbon chiama la stessa funzione. Durante
l'applicazione il pannello si nasconde, il documento resta protetto da
altri comandi e il ribbon indica «In corso…». Se la funzione fallisce
si riaprono gli stessi controlli con l'errore nel footer e si può riprovare.
La chiusura definitiva termina l'anteprima e rilascia il contesto.
Il dialogo modale di Smusso senza selezione nella vista passa dallo
stesso gestore di validazione ed errori e conserva il ciclo modale Qt.

La verifica su Wayland e OpenGL copre Estrusione e Loft, conferma sia dal
pannello sia dal ribbon, conservazione dell'anteprima, riapertura con errore,
blocco della doppia conferma, Annulla e Undo. Passano anche la riapertura
delle anteprime e le regressioni di selezione, diagnostica e Raccordo.
La prova di Smusso con valori scritti e tasto Tab passa 138 controlli in Qt
offscreen. Le simulazioni nella finestra modale indipendente riproducono gli
stessi fallimenti nelle build precedente e aggiornata su Wayland e X11.

Su una copia di `Ciotola.prt`, il Raccordo 47 passa da 2,00 a 2,05 mm
riusando il B-rep dell'anteprima. Il risultato finale ha 183.880 triangoli
e un framebuffer OpenGL acquisito correttamente. In questa sessione il
runner ha dovuto acquisire esplicitamente il framebuffer. L'attesa di un
aggiornamento spontaneo aveva raggiunto il timeout anche con la build
precedente.

#### Proiezioni dei giunti in parallelo

Il tracciamento dei giunti conserva la continuazione di Newton, gli stessi
intervalli e gli stessi tre campioni sulle due superfici. Le proiezioni di
ripiego, indipendenti fra loro, vengono eseguite in lotti da 32 campioni da
un massimo di otto worker. Il massimo degli scarti viene ridotto dopo il
calcolo. Il gestore dei worker conserva precisione e cancellazione e
l'esecuzione rimane seriale all'interno di un lavoro già parallelo.
I budget geometrici e il percorso di certificazione ISO sono invariati.

Prova su copia di `Ciotola.prt` con Qt Widgets e OpenGL su Wayland e CPU
Intel Xeon W-10885M. La storia è tutta attiva e si porta il Raccordo 47
da 2,00 a 2,05 mm. Un campione per build con anteprima già pronta.

| Misura | Prima | Dopo |
| --- | ---: | ---: |
| Costruzione del Raccordo 51 | 10,14 s | 4,37 s |
| Da Conferma all'accettazione del pannello | 14,86 s | 9,08 s |

I B-rep serializzati dei raccordi 51 e 52 coincidono byte per byte.
Il risultato visibile conserva 183.880 triangoli. Nel confronto isolato
in cui si parte dallo stesso Raccordo 50 modificato, a cache fredde, la
costruzione passa da 12,80 s a circa 7,02 s con otto worker. Usando il
Raccordo 50 originale salvato nel documento, il kernel Release passa da
12,68 s a 6,96 s e anche in questo caso il B-rep serializzato coincide.
Passano le otto suite CTest mirate, compresa la nuova prova che confronta
curva e scarto nel percorso parallelo e in quello seriale annidato.

#### Verifica dei bordi del Raccordo 52

Su una copia di `Ciotola.prt`, con Qt Widgets e OpenGL su Wayland e CPU
Intel Xeon W-10885M, si modifica il Raccordo 47 da 2,00 a 2,05 mm e si
conferma con l’anteprima già pronta. Le due build Release differiscono
solo per il calcolo parallelo degli scarti dei bordi. Tre esecuzioni
intercalate per build, con mediana indipendente per riga.

| Passaggio dopo Conferma | Prima | Dopo |
| --- | ---: | ---: |
| Raccordo 48 | 0,46 s | 0,27 s |
| Raccordo 49 | 1,02 s | 1,02 s |
| Raccordo 50 | 0,95 s | 0,64 s |
| Raccordo 51 | 4,54 s | 3,95 s |
| Raccordo 52 | 1,59 s | 1,03 s |
| Tassellazione finale | 0,82 s | 0,82 s |
| Altro tempo residuo | 8 ms | 8 ms |
| Da Conferma all’accettazione del pannello | 9,35 s | 7,75 s |

Isolando il Raccordo 52, 76 campioni su 186 dello stack del thread
chiamante cadono nelle proiezioni usate per misurare lo scarto fra bordi
e superfici. Il kernel esegue le stesse proiezioni su un corpo in sola
lettura, una verifica per bordo e fino a otto thread a partire da 64
bordi da verificare. Applica poi gli scarti in sequenza prima di
completare le SP-curve. Restano gli stessi campioni, limiti geometrici
ed esclusioni dei bordi già certificati.

I B-rep serializzati dei raccordi 51 e 52 coincidono byte per byte nel
confronto accoppiato. Tutte le conferme riusano l’anteprima del Raccordo
47 e mostrano un risultato da 183.880 triangoli. L’intervallo osservato
per la conferma passa da 9,33–9,56 s a 7,71–8,31 s.
Build Release aggiornata, otto suite CTest mirate passate e mappa
architetturale rigenerata e verificata.

## Performance Inspector e ripresa del renderer

### Flusso effettivo

| Stadio | Percorso e punto di misura |
| --- | --- |
| Geometria e display | `buildGeometry` pubblica un B-rep. `CadViewport::prepareDisplayFrame` e `ensureBodyDisplays` richiedono le mesh mancanti o di qualità diversa. `tessellateGeometry` chiama `forgeTessellate` o `forgeTessellateFacetedSolid`. Il contatore globale registra gli avvii di questi due percorsi. |
| Compute | `makeTessellationAccelerator` in `cad_cuda_tessellation.cpp` delega la valutazione parametrica a CUDA/Linux o Metal/macOS, con fallback CPU. CUDA copia UV alla GPU e punti/normali alla CPU, poi sincronizza lo stream. Metal usa buffer condivisi e attende il comando. I risultati alimentano le mesh CPU. |
| OpenGL | `CadViewport::paintGL` e `SceneRenderer` usano `DisplayCache::get` per VBO/IBO persistenti. `OverlayRenderer` aggiorna i buffer delle guide e del vetro secondo il frame. `QOpenGLWidget::frameSwapped` marca la consegna segnalata da Qt. |
| QRhiWidget | `CadViewport::buildRhiFrame` costruisce passate di scena e chiavi di geometria. `ViewportRhiRenderer::render` riusa i buffer statici e aggiorna i lotti dinamici. `RhiGlassCompositor` compone il vetro e `QRhiWidget::frameSubmitted` marca l’invio in Qt. |
| Vulkan diretto | `ViewportDirectSurface::RenderWindow::render` misura `beginFrame` e `endFrame` della swapchain Wayland. Riusa la preparazione, il renderer QRhi e il compositore vetro. Il segnale corrisponde al ritorno positivo di `endFrame`. |

Le cache OpenGL e QRhi contano per fotogrammi. Un intervallo senza paint
non incrementa le loro generazioni. Questo spiega perché un rilascio
basato sul solo tempo idle non emerge dal codice. I log distinguono i
byte delle mesh dai normali aggiornamenti dei vertici dinamici. I
contatori descrivono le operazioni tracciate durante la scena, senza
includere i widget Qt o la memoria gestita dal driver. I triangoli sono
quelli inviati nelle passate di superficie e il numero di record del
documento può includere feature nascoste.

La tassellazione accelerata e il rendering sono dispositivi distinti.
Il percorso corrente attraversa un risultato sulla CPU prima dei VBO o
dei buffer QRhi. L'audit non ha trovato interop CUDA/OpenGL o CUDA/QRhi.
Il confronto fra GPU di rendering va quindi fatto usando il nome del
dispositivo effettivo indicato dal backend.

### Acquisizione

Aprire **Visualizza → Performance Inspector** nella vista 3D. Il pannello
parte flottante e si può agganciare. Mostra cadenza e tempi dei frame,
riuso delle mesh e riprese da almeno due secondi di inattività. Si può
mettere in pausa ed esportare il CSV. Il pannello aggiorna a 4 Hz. La
ring conserva fino a 4.096 fotogrammi, con indicazione delle righe
sovrascritte. Chiudendo il pannello si ferma la raccolta.

Il tempo CPU è il wall time del paint OpenGL, del callback QRhiWidget
oppure del ciclo Vulkan diretto, inclusi in quest'ultimo i tempi separati
di acquisizione e invio. La latenza misurata termina al segnale del
backend. Un confronto input-to-photon richiede eventi del compositore o
misurazione esterna. Il valore GPU opzionale riguarda l'ultimo lavoro
completato recuperato senza attesa, su OpenGL e Vulkan diretto con
`FORGECAD_PERFORMANCE_GPU=1`. I campi senza misura sono `-1` nel CSV.

### Banco ripetibile e risultati del 4 dicembre 2026

Il comando lancia la normale finestra di ForgeCAD sulla copia di un
documento. Ripete rotazione e zoom continui e le riprese dopo pause
programmate da 2 e 5 secondi. Il CSV della sessione contiene contatori e
tempi per frame. Il file aggiuntivo `.signals.csv` registra i segnali
del backend anche in modalità `off`. Le modalità sono `off`,
`light` con finestra diagnostica chiusa e `inspector` con finestra
flottante. L’ultimo argomento è il numero di riprese per gesto e pausa.

```sh
FORGECAD_RENDERER=opengl ./forgecad-release/forgecad --benchmark-renderer modello.prt /tmp/opengl.csv light 2
FORGECAD_RENDERER=vulkan ./forgecad-release/forgecad --benchmark-renderer modello.prt /tmp/qrhi-vulkan.csv light 2
```

Copia del 2550 da 1.196 corpi logici e 1.200 record, con 11.685.567
triangoli di superficie inviati per frame in entrambe le sessioni.
Quadro RTX 3000 con driver 620.85.02, Qt 6.12.1, KWin/Wayland, viewport
1959 × 1293, MSAA 8×, pannelli funzione chiusi e MangoHud spento.
Una sessione per backend, due riprese per gesto a ogni pausa. Si usa il
segnale del backend, con un confine diverso fra OpenGL e QRhiWidget.
Il profilo OpenGL include query GPU asincrone. Il profilo QRhiWidget
riporta il tempo CPU del callback e il tempo fino a `frameSubmitted`.

| Renderer | Frame acquisiti | P99 intervalli in moto, rotazione / zoom | Primo frame dopo 2 s, rotazione / zoom | Primo frame dopo 5 s, rotazione / zoom |
| --- | ---: | ---: | ---: | ---: |
| OpenGL | 472 | 107,28 / 107,20 ms | 66,12 / 103,45 ms | 67,77 / 70,25 ms |
| QRhiWidget/Vulkan | 494 | 49,73 / 49,02 ms | 40,43 / 49,36 ms | 45,57 / 60,85 ms |

I primi frame sono mediane. Il P99 usa gli intervalli del moto continuo
dopo 350 ms iniziali. In entrambe le sessioni sono a zero tassellazioni,
creazioni e upload di buffer delle mesh statiche nei frame osservati.
QRhi registra 5,35 ms mediani nel callback e 19,18 ms dal termine del
callback al segnale. Negli otto campioni dopo inattività i rispettivi
tempi sono 5,48 e 24,86 ms. La prova delimita il ritardo dopo la
registrazione e non misura il momento in cui il pixel appare sul
display. Per confrontare i renderer a quel confine serve il riscontro
di presentazione del compositore.

[Traccia OpenGL](benchmarks/renderer-2026-12-04/2550-opengl.csv) ·
[Segnali OpenGL](benchmarks/renderer-2026-12-04/2550-opengl.signals.csv) ·
[Traccia QRhi/Vulkan](benchmarks/renderer-2026-12-04/2550-qrhi-vulkan.csv) ·
[Segnali QRhi/Vulkan](benchmarks/renderer-2026-12-04/2550-qrhi-vulkan.signals.csv).

Con Vulkan diretto, `Ciotola.prt` ha registrato 330 frame senza timestamp GPU
e 313 con i timestamp. Nel profilo con timestamp si misurano 0,10 ms
mediani in acquisizione e 0,45 ms in `endFrame`. Il tempo GPU
mediano registrato su frame già completati è 7,84 ms. Sul 2550, Vulkan
diretto ha prodotto il primo frame all’avvio. Il banco non ha ricevuto
segnali associabili ai gesti in entrambe le sessioni, con e senza
timestamp GPU. Il percorso diretto resta un caso aperto su questo
modello. [Traccia Ciotola](benchmarks/renderer-2026-12-04/ciotola-vulkan-diretto.csv) ·
[Segnali Ciotola](benchmarks/renderer-2026-12-04/ciotola-vulkan-diretto.signals.csv).

Su una copia di `Ciotola.prt` si ripetono due sessioni per stato in ordine
off, light, inspector, inspector, light, off, tutto in OpenGL NVIDIA,
MSAA 8× e senza query GPU. La mediana dei frame in movimento è circa
16,7 ms in tutti e tre gli stati. I P95 sottostanti sono gli intervalli
osservati nei due campioni di ciascuno stato.

| Acquisizione | P95 rotazione | P95 zoom |
| --- | ---: | ---: |
| Off | 17,18–17,34 ms | 17,39–18,33 ms |
| Light, finestra chiusa | 17,68–17,69 ms | 17,29–17,37 ms |
| Inspector visibile | 21,49–26,34 ms | 17,94–25,28 ms |

La finestra flottante rende più variabile la cadenza. La modalità
light permette di raccogliere contatori senza aggiornare il pannello.
Passano il test della ring, la cache display, il test OpenGL nativo
XCB e il test QRhi nativo Wayland. Compilazione Release aggiornata e
mappa architetturale verificata.

L’OpenGL esistente è il riferimento di progetto. Il prototipo bgfx
resta da provare con i pacchetti di scena e le mesh del 2550 sulla
stessa GPU. La configurazione desktop documentata da bgfx usa
OpenGL 4.3 come minimo predefinito.
[Configurazione OpenGL di bgfx](https://bkaradzic.github.io/bgfx/internals.html).

## Prototipo bgfx/OpenGL su Linux

La build sperimentale richiede l’SDK Linux bgfx.cmake **v1.173.9671-623**
con shaderc. Alla configurazione passare `bgfx_DIR` con la directory
`lib/cmake/bgfx` del pacchetto. Il percorso di produzione resta
OpenGL 3.3 Core e l’opzione CMake del prototipo è spenta di default.
La distribuzione upstream usa OpenGL 4.3 come minimo per il backend
desktop. [SDK Linux e sorgenti fissati](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).

```sh
cmake -S . -B forgecad-release -DFORGECAD_ENABLE_BGFX=ON -Dbgfx_DIR=/percorso/sdk/lib/cmake/bgfx
cmake --build forgecad-release --parallel 2 --target forgecad
QT_QPA_PLATFORM=wayland FORGECAD_RENDERER=bgfx ./forgecad-release/forgecad modello.prt
```

Il prototipo usa una sola superficie nativa. La configurazione provata è
Qt Wayland con `Qt6WaylandClientPrivate` della stessa versione di Qt.
La prova XCB/EGL sulla Quadro non esponeva un drawable utilizzabile.
Su X11 ForgeCAD seleziona il renderer di produzione. Qt gestisce il
contesto EGL, lo swap e il controller della vista. La scena riusa i
pacchetti di QRhi con geometria, camera, luci e chiavi di cache. bgfx
conserva i buffer statici e applica MSAA sulla swapchain. Il ribbon
sovrapposto, le annotazioni raster e il vetro dei pannelli richiedono
ancora l’integrazione con la superficie nativa.

Il confronto usa una copia identica del 2550, Qt Wayland per
entrambi i renderer e le stesse preferenze, con ribbon e pannelli
chiusi. La modalità Light registra i tempi e rifiuta backend di
ripiego, MSAA diverso da 8× o una GPU diversa da quella impostata in
`FORGECAD_BENCH_RENDER_DEVICE`. Le pause si misurano dall’ultimo
segnale della vista, per escludere i frame residui della rotella.

```sh
QT_QPA_PLATFORM=wayland FORGECAD_BENCH_RENDER_DEVICE="Quadro RTX 3000" \
  __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json \
  FORGECAD_RENDERER=opengl prime-run ./forgecad-release/forgecad \
  --benchmark-renderer copia-2550.prt /tmp/2550-opengl.csv light 2
QT_QPA_PLATFORM=wayland FORGECAD_BENCH_RENDER_DEVICE="Quadro RTX 3000" \
  __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json \
  FORGECAD_RENDERER=bgfx prime-run ./forgecad-release/forgecad \
  --benchmark-renderer copia-2550.prt /tmp/2550-bgfx.csv light 2
```

Il primo frame è misurato dal comando al segnale della vista.
OpenGL segnala la fine della composizione Qt, bgfx il ritorno dal
frame con swap Qt/EGL inline. Si tratta di tempi del percorso completo
fino al rispettivo segnale. La presentazione fisica e il costo
isolato delle chiamate OpenGL richiedono misure dedicate.

Controllo visivo su Ciotola completato a 1959×1293 con colore, geometria e
MSAA 8× sulla Quadro RTX 3000. Il buffer EGL predefinito richiedeva
l’abilitazione esplicita di `GL_BACK` per la risoluzione e la cattura.

### Confronto sul 2550 con MSAA 8×

Il 4 dicembre 2026 sono state eseguite in serie una sessione bgfx e una
sessione OpenGL 3.3, su Qt 6.12.1, KWin/Wayland, Quadro RTX 3000 con driver
620.85.02 e viewport 1959×1293. MangoHud e timestamp GPU erano spenti.
La copia `2550_ASSIEME-ST5674-COMPLETO.prt` aveva 1.196 corpi logici e
1.200 record. SHA-256 `5b3d658321f460e826ff1e3c1415054f003ebc03325aa9e69da2a346be227791`.

| Misura | OpenGL 3.3 | bgfx/OpenGL |
| --- | ---: | ---: |
| Intervallo in rotazione, mediana / P95 | 65,94 / 71,32 ms | 18,06 / 33,84 ms |
| Intervallo in zoom, mediana / P95 | 19,52 / 68,00 ms | 17,74 / 33,76 ms |
| Primo frame in rotazione dopo 2 s | 65,63–66,15 ms | 13,18–14,00 ms |
| Primo frame in rotazione dopo 5 s | 65,53–67,69 ms | 13,41–14,24 ms |
| Primo frame in zoom dopo 2 s | 81,57–92,21 ms | 30,85–31,18 ms |
| Primo frame in zoom dopo 5 s | 89,77–90,72 ms | 30,07–31,15 ms |

Gli intervalli continui escludono i primi 350 ms. Le righe di ripresa
riportano i valori minimo e massimo delle due ripetizioni. Entrambi
hanno inviato 11.685.567 triangoli di superficie per frame, con 2.350
chiamate di disegno in OpenGL e 2.349 in bgfx. Nei 497 frame registrati
con OpenGL e nei 504 con bgfx, incluse le riprese, sono rimaste a zero
le tessellazioni, i miss e gli upload delle mesh statiche. Le misure
comprendono due diversi percorsi di composizione. Il banco invia i
medesimi gesti nel ciclo eventi Qt: i tempi effettivi tra input
dipendono dal tempo di elaborazione dei frame. La ripresa misura
il primo comando isolato dopo la pausa. Il vantaggio osservato è
specifico al viewport, al driver e al profilo di prova.

[Traccia OpenGL 3.3](benchmarks/renderer-2026-12-04/2550-opengl-riferimento-bgfx.csv) ·
[Segnali OpenGL 3.3](benchmarks/renderer-2026-12-04/2550-opengl-riferimento-bgfx.signals.csv) ·
[Traccia bgfx/OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-opengl.csv) ·
[Segnali bgfx/OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-opengl.signals.csv).

[Cattura OpenGL 3.3](benchmarks/renderer-2026-12-04/2550-opengl-riferimento-bgfx.png) ·
[Cattura bgfx/OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-opengl.png).

Build Release finale verificata su Ciotola con MSAA 8× e Quadro RTX 3000.
Passano i test di telemetria e cache, QRhi con finestra Wayland sulla
Quadro e il test degli overlay OpenGL con XWayland/GLX. Mappa
architetturale rigenerata e controllata con `--check`.

### Ribbon e Misura con sfocatura GPU

Il percorso precedente catturava il framebuffer per sfocarlo sulla CPU
in differita. La sottosuperficie bgfx è sotto il backing store Qt, con
ribbon, annotazioni e pannelli nei widget esistenti. Il compositore risolve
MSAA e sfoca sulla GPU le aree registrate del frame corrente. A ogni frame
riparte dalla scena nitida, poi applica soltanto le regioni ancora attive.

`FORGECAD_BENCH_RENDER_PANEL=measure` usa il vero pannello Misura. Verifica
il fondale a camera ferma prima, durante e dopo l’apertura. Su Ciotola e
sul 2550 il fondale bgfx dopo la chiusura è identico pixel per pixel alla
cattura di partenza. Anche OpenGL 3.3 sul 2550 dà lo stesso esito. Durante
l’apertura, entrambi modificano pixel esclusivamente nella regione del
pannello, con 92.255 pixel modificati in bgfx e 93.219 in OpenGL.

Il confronto è su una copia congelata del 2550, Qt 6.12.1, Linux Wayland,
Quadro RTX 3000 con driver 620.85.02, viewport 1319×933 e MSAA 8×.
Entrambi mostrano il ribbon e Misura a (778,252), dimensioni 400×324 px
logici, opacità 68% e raggio di sfocatura 12 px. Questa sessione ha una
risoluzione diversa dalla prova precedente con ribbon e pannello chiusi.

| Misura | OpenGL 3.3 | bgfx/OpenGL |
| --- | ---: | ---: |
| Intervallo in rotazione, mediana / P95 | 24,27 / 27,10 ms | 30,17 / 35,33 ms |
| Intervallo in zoom, mediana / P95 | 24,56 / 27,82 ms | 30,44 / 35,24 ms |
| Primo frame in rotazione dopo 2 s | 36,17–67,10 ms | 31,70–32,53 ms |
| Primo frame in rotazione dopo 5 s | 65,11–66,95 ms | 30,99–33,17 ms |
| Primo frame in zoom dopo 2 s | 80,29–82,00 ms | 47,39–47,43 ms |
| Primo frame in zoom dopo 5 s | 80,38–83,17 ms | 30,51–47,26 ms |
| Picco RSS del processo durante l’intera prova | 2,73 GiB | 3,53 GiB |
| `VmSwap` massimo campionato ogni secondo | 0 KiB | 0 KiB |

I P95 escludono i primi 350 ms dei gesti continui. Le riprese riportano le
due misure del primo comando. Nei frame successivi alla ripresa della
rotazione dopo 5 s si osserva in bgfx un intervallo isolato di 272 ms,
con 248 ms dentro la chiamata combinata di invio bgfx e swap Qt/EGL.
In entrambi i renderer si inviano 11.685.567 triangoli per frame.
Tessellazioni, miss e upload di mesh statiche restano a zero nelle
tracce, comprese le riprese. La latenza termina al segnale del backend.

[OpenGL, frame](benchmarks/renderer-2026-12-04/2550-opengl-misura.csv) ·
[OpenGL, segnali](benchmarks/renderer-2026-12-04/2550-opengl-misura.csv.signals.csv) ·
[OpenGL, memoria](benchmarks/renderer-2026-12-04/2550-opengl-misura.memory.csv) ·
[bgfx, frame](benchmarks/renderer-2026-12-04/2550-bgfx-misura.csv) ·
[bgfx, segnali](benchmarks/renderer-2026-12-04/2550-bgfx-misura.csv.signals.csv) ·
[bgfx, memoria](benchmarks/renderer-2026-12-04/2550-bgfx-misura.memory.csv).

[bgfx, fondale con Misura](benchmarks/renderer-2026-12-04/2550-bgfx-misura.png) ·
[bgfx, fondale dopo la chiusura](benchmarks/renderer-2026-12-04/2550-bgfx-misura.png.closed.png).

Le copie congelate e il runner sono conservati localmente in
`forgecad-release/bgfx-panel-bench/`.

```sh
cmake --build forgecad-release -j 4 --target forgecad
python3 forgecad-release/bgfx-panel-bench/run.py bgfx ciotola-misura-bgfx 1 Ciotola.prt
python3 forgecad-release/bgfx-panel-bench/run.py opengl 2550-opengl-misura 2
python3 forgecad-release/bgfx-panel-bench/run.py bgfx 2550-bgfx-misura 2
```

### Diagnosi dello swap bgfx

Una seconda sessione con Misura ha separato `bgfx::frame()` dal ritorno
via `QOpenGLContext::swapBuffers()`. Nella ripresa di rotazione dopo 5 s,
il frame più lento della serie ha registrato 8,02 ms nell’invio bgfx e
256,56 ms tra la fine della preparazione e il segnale successivo allo
swap. Il primo frame di quella ripresa era arrivato in 30,22 ms. Non si
è osservato swap di memoria del processo. [Traccia separata](benchmarks/renderer-2026-12-04/2550-bgfx-swap-misura.csv) ·
[Cattura con ribbon e Misura](benchmarks/renderer-2026-12-04/2550-bgfx-ribbon-e-misura.png).

Il controllo con il solo ribbon, stessa scena e MSAA 8×, ha rilevato
quattro attese oltre 50 ms nello swap, con massimo 154,68 ms. Con Misura
aperto se ne rilevano tre, con massimo 256,56 ms. Il P95 durante la
rotazione continua passa da 33,57 a 35,31 ms aprendo Misura, in queste
singole sessioni. I picchi si verificano anche senza pannello funzione.
[Traccia con il solo ribbon](benchmarks/renderer-2026-12-04/2550-bgfx-swap-ribbon.csv).

### Build finale con swap gestito da Qt

La variante che chiedeva ogni frame tramite `QWindow::requestUpdate()`
ha smesso di consegnare frame durante lo zoom sul 2550, quindi è stata
scartata. La build finale conserva la richiesta accodata e lascia a Qt
la configurazione dello swap. Il banco richiede segnali per entrambi i
gesti continui e per ciascuna ripresa dopo le pause.

| Misura | OpenGL 3.3 | bgfx/OpenGL, build finale |
| --- | ---: | ---: |
| Rotazione continua, mediana / P95 | 24,27 / 27,10 ms | 29,15 / 33,11 ms |
| Zoom continuo, mediana / P95 | 24,56 / 27,82 ms | 28,83 / 33,35 ms |
| Primo frame in rotazione dopo 2 s | 36,17–67,10 ms | 31,24–32,76 ms |
| Primo frame in rotazione dopo 5 s | 65,11–66,95 ms | 29,77–32,83 ms |
| Primo frame in zoom dopo 2 s | 80,29–82,00 ms | 45,52–48,24 ms |
| Primo frame in zoom dopo 5 s | 80,38–83,17 ms | 47,19–48,65 ms |
| Picco RSS dall’apertura del documento | 2,73 GiB | 3,56 GiB |
| `VmSwap` massimo campionato ogni secondo | 0 KiB | 0 KiB |

Acquisiti 466 frame su bgfx con 11.685.567 triangoli inviati per frame e
zero tessellazioni, miss e upload di mesh statiche. Il controllo alla
chiusura rileva ancora zero pixel residui. Nelle serie dopo la pausa da
5 s, si rilevano sei attese oltre 50 ms dal submit al segnale post-swap.
Il massimo di 233,23 ms si osserva in rotazione, con 7,65 ms di submit
nello stesso frame. Su questo caso OpenGL offre moto continuo più
regolare, mentre bgfx risponde prima al primo comando dopo la pausa.
Il banco misura fino al segnale del backend e l’intervallo effettivo
fra gli input sintetici dipende dal ciclo eventi.

[Frame bgfx finali](benchmarks/renderer-2026-12-04/2550-bgfx-swap-qt-misura.csv) ·
[Segnali bgfx finali](benchmarks/renderer-2026-12-04/2550-bgfx-swap-qt-misura.csv.signals.csv) ·
[Memoria bgfx](benchmarks/renderer-2026-12-04/2550-bgfx-swap-qt-misura.memory.csv) ·
[Cattura con ribbon e Misura](benchmarks/renderer-2026-12-04/2550-bgfx-swap-qt-misura.png.ui.png) ·
[Fondale dopo chiusura](benchmarks/renderer-2026-12-04/2550-bgfx-swap-qt-misura.png.closed.png).

Build Release e CTest mirati su cache e telemetria riusciti. La mappa
architetturale aggiornata ha 872 file, 12.816 relazioni e zero diagnostiche.
Verificati i collegamenti del viewport, del vetro e della telemetria. Il
richiamo di Misura nel template del banco è verificato nel sorgente e
nella prova nativa.

### Attesa Qt Wayland e attesa nativa EGL

Una sonda temporanea, limitata al processo di prova, ha misurato
separatamente `QWaylandWindow::waitForFrameSync()` ed `eglSwapBuffers()`.
Nel frame più lento della baseline sul 2550, con Misura aperto e MSAA 8×,
Qt ha aspettato 100,43 ms, con timeout del callback. Nello stesso frame
EGL ha atteso 195,20 ms. Il tempo complessivo dal submit al segnale è
295,70 ms. [Log delle chiamate](benchmarks/renderer-2026-12-04/2550-bgfx-probe-qtwait.log) ·
[Traccia baseline](benchmarks/renderer-2026-12-04/2550-bgfx-probe-qtwait.csv).

Il viewport bgfx richiede ora intervallo EGL zero tramite Qt. Il primo
swap con questa impostazione riusciva, ma dopo un ridimensionamento Qt
segnalava la sottosuperficie visibile come non esposta in attesa di un
callback. Il viewport usa l’esposizione della finestra padre, così può
presentare il frame che aggiorna la sottosuperficie. La build completa
con questa correzione ha superato i test nativi su Ciotola e sul 2550.
Sul 2550 la sonda non rileva attese Qt oltre 7,5 ms e il massimo
post-submit passa a 118,07 ms, dentro EGL. La variante con cadenza
controllata dal callback e recupero dopo due refresh è stata scartata:
P95 in rotazione 49,75 ms e picco EGL ancora 116,23 ms.

[Traccia intervallo zero](benchmarks/renderer-2026-12-04/2550-bgfx-swap0-exposure.csv) ·
[Log EGL](benchmarks/renderer-2026-12-04/2550-bgfx-swap0-exposure.log) ·
[Traccia variante con callback](benchmarks/renderer-2026-12-04/2550-bgfx-swap0-paced.csv).

Il controllo con `libnvidia-egl-wayland.so.1` legacy, selezionata solo
nel processo di prova, ha rilevato un picco EGL di 153,51 ms e 16 frame
oltre 50 ms dal submit al segnale. La libreria EGL predefinita resta la
configurazione della prova finale. Il sorgente NVIDIA documenta un’attesa
quando i buffer di presentazione sono occupati anche a intervallo zero.
La sonda localizza l’attesa nativa dentro EGL, senza identificare la fence
specifica. [Traccia variante EGL legacy](benchmarks/renderer-2026-12-04/2550-bgfx-swap0-legacy-egl.csv) ·
[Gestione dei buffer NVIDIA](https://github.com/NVIDIA/egl-wayland2/blob/v1.0.2/src/wayland/wayland-swapchain.c#L675-L746).

#### Prova finale sul 2550

Qt 6.12.1 e Wayland, Quadro RTX 3000 con driver 620.85.02, viewport
1319×933, MSAA 8×, ribbon e Misura aperti. Il 2550 è la stessa copia
congelata, con 11.685.567 triangoli inviati per frame. Modalità Light,
due riprese per gesto e pausa, senza sonda e con EGL predefinita.

| Misura | Baseline con attesa Qt, sonda attiva | Build finale, sonda assente |
| --- | ---: | ---: |
| Rotazione continua, mediana / P95 | 16,77 / 28,03 ms | 16,23 / 35,66 ms |
| Zoom continuo, mediana / P95 | 16,77 / 27,66 ms | 15,92 / 19,79 ms |
| Primo frame in rotazione dopo 2 s | 11,91–32,85 ms | 33,03–33,15 ms |
| Primo frame in rotazione dopo 5 s | 7,85–27,60 ms | 25,70–27,42 ms |
| Primo frame in zoom dopo 2 s | 49,87–50,25 ms | 25,51–48,10 ms |
| Primo frame in zoom dopo 5 s | 28,73–43,98 ms | 45,24–48,69 ms |
| Picco post-submit fino al segnale | 295,70 ms | 121,27 ms |
| Frame con attesa post-submit oltre 50 ms | 7 su 528 | 8 su 548 |

Il P95 considera gli intervalli dopo i primi 350 ms dei gesti continui.
Le riprese riportano le due misure del primo frame. Il profilo finale
rimuove il timeout Qt e riduce la durata massima osservata. Restano
attese native nelle raffiche successive alla pausa. Fondale prima e dopo
la chiusura identico pixel per pixel, `VmSwap` campionato a 0 e zero
miss, upload statici o tessellazioni nei frame acquisiti. Passano i test
mirati di cache e telemetria.

[Traccia finale](benchmarks/renderer-2026-12-04/2550-bgfx-swap0-finale.csv) ·
[Segnali delle riprese](benchmarks/renderer-2026-12-04/2550-bgfx-swap0-finale.csv.signals.csv) ·
[Cattura con Misura](benchmarks/renderer-2026-12-04/2550-bgfx-swap0-finale.png.ui.png).

Mappa architetturale rigenerata e verificata con `--check` (872 file,
12.816 relazioni, zero diagnostiche). Verificate le tre chiamate al
controllo di esposizione del padre e i collegamenti del viewport,
compositore e telemetria.

### Coda dei buffer EGL e composizione nella finestra Qt

La nuova sonda misura gli ioctl DRM dentro `eglSwapBuffers()` nello
stesso processo di prova. Nel frame più lento, lo swap del viewport
ha impiegato 117,97 ms. Di questi, 117,67 ms sono ricaduti in
`DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT` con `WAIT_AVAILABLE`, quattro handle
e timeout indefinito. Il driver era in attesa di un punto di rilascio
per la coda dei buffer. Il massimo dal submit al segnale risultava
118,04 ms, con nove attese sopra 50 ms su 550 frame.
[Log DRM/EGL](benchmarks/renderer-2026-12-04/2550-bgfx-egl-native-waits.log) ·
[Traccia viewport nativo](benchmarks/renderer-2026-12-04/2550-bgfx-egl-native-waits.csv).

Il percorso bgfx ora rende scena e vetro fuori schermo. Risolve MSAA,
scrive in una texture OpenGL importata da bgfx e trasferisce il colore
tra framebuffer dello stesso contesto nel `QOpenGLWidget`. Qt compone
la vista con ribbon, annotazioni e pannelli e presenta la finestra. Si
eliminano la sottosuperficie EGL dedicata e il suo swap. Il trasferimento
resta sulla GPU. La prova su Ciotola con MSAA 8× conserva la sfocatura e
il fondale torna identico dopo la chiusura di Misura.

In questa prova Ciotola ha registrato 458 frame, con un massimo di
16,40 ms tra fine del rendering bgfx e segnale di swap di Qt.
[Traccia Ciotola](benchmarks/renderer-2026-12-04/ciotola-bgfx-qt-composed.csv) ·
[Cattura con Misura](benchmarks/renderer-2026-12-04/ciotola-bgfx-qt-composed.png.ui.png).

Sul display fisico l'intervallo zero è impostato per la finestra Qt
quando è selezionato bgfx su Wayland. Evita l'attesa sincrona con cui Qt
può emulare lo swap bloccante. La sola composizione unificata con
intervallo zero lasciava ancora un'attesa DRM di 103,33 ms nella finestra
Qt durante un tentativo. [Log intervallo zero](benchmarks/renderer-2026-12-04/2550-bgfx-composed-swap0-physical.log) ·
[Swap Qt Wayland](https://codebrowser.dev/qt6/qtbase/src/plugins/platforms/wayland/plugins/hardwareintegration/wayland-egl/qwaylandglcontext.cpp.html#403).

Il controllo asincrono aggancia la composizione al callback del
compositore tramite `QWindow::requestUpdate()`. Nella prima variante,
che aspettava sempre il callback, lo swap EGL restava sotto la soglia
della sonda (7,5 ms) e il massimo fino al segnale era 17,86 ms. La
cadenza mediana scendeva a circa 30 fps. La variante finale può avviare
subito una composizione e raggruppa le richieste successive fino al
callback. [Traccia con attesa a ogni frame](benchmarks/renderer-2026-12-04/2550-bgfx-composed-paced-physical.csv) ·
[Consegna asincrona Qt Wayland](https://codebrowser.dev/qt6/qtbase/src/plugins/platforms/wayland/qwaylandwindow.cpp.html#1754).

#### Verifica sul display fisico

Quadro RTX 3000 con driver 620.85.02, KWin Wayland, Qt 6.12.1, viewport
1319×933, MSAA 8×, 1.196 corpi logici e 11.685.567 triangoli inviati per
frame. Caricamento fuori misura. Ribbon e Misura aperti, sfocatura 12 e
opacità 68%. Due riprese per combinazione di gesto e pausa.

| Misura | Baseline nativa senza sonda | Variante finale senza sonda |
| --- | ---: | ---: |
| Rotazione continua, mediana / P95 | 16,23 / 35,66 ms | 16,18 / 38,68 ms |
| Zoom continuo, mediana / P95 | 15,92 / 19,79 ms | 14,71 / 41,80 ms |
| Primo frame in rotazione dopo 2 s | 33,03–33,15 ms | 32,99–34,79 ms |
| Primo frame in rotazione dopo 5 s | 25,70–27,42 ms | 18,98–33,99 ms |
| Primo frame in zoom dopo 2 s | 25,51–48,10 ms | 50,56 ms |
| Primo frame in zoom dopo 5 s | 45,24–48,69 ms | 51,00–51,93 ms |
| Picco dopo il rendering fino al segnale | 121,27 ms | 55,71 ms |
| Frame con attesa post-rendering oltre 50 ms | 8 su 548 | 1 su 466 |

Il segnale è quello consegnato dall'applicazione dopo lo swap. La misura
di ripresa parte dall'input sintetico e il P95 esclude i primi 350 ms dei
gesti continui. La variante con sonda, sulla stessa build e sullo stesso
display, ha registrato 475 frame e un solo picco post-rendering oltre
50 ms, pari a 80,45 ms durante la rotazione continua. Nella stessa fase
`eglSwapBuffers` ha impiegato 73,44 ms. La sonda ha rilevato un ioctl di
1,96 ms dentro quell'attesa, senza una lunga attesa sui quattro punti di
rilascio come nella baseline. Il resto di quell'intervallo resta da
attribuire. Lo zoom dopo una pausa resta intorno a 50 ms e il suo P95
continuo è più alto della baseline, pur con una mediana simile.

La sfocatura ha modificato 92.256 pixel nell'area di Misura. Il fondale
prima dell'apertura e dopo la chiusura coincide pixel per pixel. Nei
frame acquisiti nessuna nuova tessellazione, miss della cache o upload
statico. Il `VmSwap` campionato è rimasto a zero.

[Traccia finale](benchmarks/renderer-2026-12-04/2550-bgfx-composed-finale.csv) ·
[Segnali delle riprese](benchmarks/renderer-2026-12-04/2550-bgfx-composed-finale.csv.signals.csv) ·
[Log con sonda EGL](benchmarks/renderer-2026-12-04/2550-bgfx-composed-ahead-physical.log) ·
[Cattura con Misura](benchmarks/renderer-2026-12-04/2550-bgfx-composed-finale.png.ui.png).

La build Release e i due CTest mirati sono passati. La mappa architetturale
è aggiornata e verificata (872 file, 12.815 relazioni, zero diagnostiche).

### Prima prova del backend bgfx/Vulkan

Una sonda fuori dal viewport ha inizializzato Vulkan con lo stesso SDK
bgfx su Quadro RTX 3000 (`10de:1f36`), selezionando l'ICD NVIDIA nel
processo di prova. Sono disponibili MSAA 8× su RGBA8 e D24S8. Un
triangolo renderizzato nello stesso tipo di framebuffer multisample
con gli shader di scena ForgeCAD compilati in SPIR-V ha restituito
il pixel atteso dopo il resolve. Lo shader del vetro compila per
SPIR-V e GLSL con un inizializzatore di array portabile provato su
una copia. Il programma Vulkan del vetro si crea correttamente.
La prova riguarda il rendering fuori schermo. L'integrazione del
viewport richiede ancora la consegna GPU della texture a Qt e la
sincronizzazione fra i due renderer, prima del confronto sul 2550.

#### Integrazione Vulkan con i widget Qt

`FORGECAD_RENDERER=bgfx-vulkan` seleziona il prototipo Linux Wayland su
Qt 6.12. Il `QRhiWidget` usa Vulkan e mantiene il dispositivo e la coda
Qt. Dopo aver verificato l'adattatore PCI e la famiglia della coda,
bgfx usa quel dispositivo e accoda i comandi sul thread Qt. La scena
usa gli stessi pacchetti, la stessa cache e lo stesso vetro del backend
bgfx/OpenGL. MSAA appartiene alle passate bgfx. Il compositore lascia
il risultato risolto a un campione in una `VkImage` di Qt importata da
bgfx. Due barriere e una copia Vulkan nello stesso flusso di coda
consegnano il risultato alla texture del `QRhiWidget`. Ribbon, annotazioni
raster e pannelli rimangono in Qt Widgets. La lettura di pixel è riservata
alle acquisizioni esplicite del viewport, come nel controllo del banco.
[Composizione QRhiWidget](https://doc.qt.io/qt-6/qrhiwidget.html#frameSubmitted).

L'SDK bgfx 1.173.9671 con commit `692400475b7f1edb7987c154ee15bb465d84300a`
richiede la [patch per il dispositivo Vulkan di Qt](../cmake/patches/bgfx-vulkan-external-device.patch).
La patch preserva il dispositivo importato se `bgfx::init` fallisce e
impedisce di usare estensioni solo perché il dispositivo fisico le
supporta. Lo shader del vetro usa la stessa inizializzazione dell'array
in SPIR-V e GLSL. CMake verifica la presenza della patch prima di
compilare il percorso di importazione Vulkan. Lo shaderc del pacchetto
ufficiale può essere riutilizzato per entrambi i backend.
[Sorgente Vulkan bgfx fissato](https://github.com/bkaradzic/bgfx/blob/692400475b7f1edb7987c154ee15bb465d84300a/src/renderer_vk.cpp).

Per costruire uno SDK dalla stessa revisione, usare `bgfx.cmake` al tag
`v1.173.9671-623` e i checkout `bgfx`, `bx` e `bimg` ai commit elencati
nel suo `CMakeLists.txt`. Applicare la patch al checkout di bgfx e
configurare il pacchetto con i tre percorsi dei sorgenti:

```sh
git -C "$BGFX_SRC" apply "$FORGECAD_SRC/cmake/patches/bgfx-vulkan-external-device.patch"
cmake -S "$BGFX_CMAKE_SRC" -B "$BGFX_BUILD" -DCMAKE_BUILD_TYPE=Release \
  -DBGFX_DIR="$BGFX_SRC" -DBX_DIR="$BX_SRC" -DBIMG_DIR="$BIMG_SRC" \
  -DBGFX_BUILD_TOOLS=OFF -DBGFX_BUILD_EXAMPLES=OFF -DBGFX_BUILD_TESTS=OFF \
  -DCMAKE_INSTALL_PREFIX="$BGFX_QT_SDK"
cmake --build "$BGFX_BUILD" --parallel 8
cmake --install "$BGFX_BUILD"
cmake -S "$FORGECAD_SRC" -B "$FORGECAD_BUILD" -DFORGECAD_ENABLE_BGFX=ON \
  -Dbgfx_DIR="$BGFX_QT_SDK/lib/cmake/bgfx" -Dshaderc_EXECUTABLE="$BGFX_STOCK_SDK/bin/shaderc"
```

La build con la patch ha completato Ciotola con MSAA 8×, Misura e
validazione Khronos delle API e della sincronizzazione. I 497 frame
registrati hanno sfocato l'area del pannello e il fondale dopo la chiusura
è risultato identico alla cattura iniziale. La validazione Vulkan ha
riportato zero errori e un avviso per il nome deprecato dell'opzione
di sincronizzazione.

#### Confronto bgfx/OpenGL e bgfx/Vulkan sul 2550

Display fisico KWin Wayland, Qt 6.12.1, Quadro RTX 3000 con driver
620.85.02, viewport 1319×933, MSAA 8×, Misura aperto con sfocatura 12 e
opacità 68%. Stessa copia del 2550 con 1.196 corpi logici, 2.357 draw call
e 11.685.567 triangoli inviati per frame. Modalità Light senza layer di
validazione, due riprese per gesto e pausa. Ogni sessione controlla
l'adattatore e verifica che la sfocatura cambi il fondale all'apertura
ed elimini ogni traccia alla chiusura.

| Misura | bgfx/OpenGL | bgfx/Vulkan, verifica finale |
| --- | ---: | ---: |
| Rotazione continua, mediana / P95 | 16,28 / 32,01 ms | 16,28 / 34,38 ms |
| Zoom continuo, mediana / P95 | 14,65 / 41,18 ms | 14,15 / 33,84 ms |
| Rotazione dopo 2 s, primo frame | 34,13–34,37 ms | 11,57–29,36 ms |
| Rotazione dopo 5 s, primo frame | 34,15–36,67 ms | 9,84–31,20 ms |
| Zoom dopo 2 s, primo frame | 25,89–48,53 ms | 24,58–45,77 ms |
| Zoom dopo 5 s, primo frame | 48,91–50,39 ms | 30,49–47,75 ms |
| Picco dopo il rendering fino al segnale Qt | 96,54 ms | 17,50 ms |
| Frame con attesa post-rendering oltre 50 ms | 1 su 468 | 0 su 507 |
| RAM residente massima nel processo | 3,77 GiB | 6,58 GiB |
| RAM residente mediana dopo 55 s | 3,60 GiB | 3,69 GiB |

I tempi di ripresa partono dall'input e terminano al segnale Qt della
finestra dopo la composizione. Il P95 esclude i primi 350 ms dei gesti
continui. Il picco OpenGL dipende da un singolo frame. La prima prova
Vulkan ha registrato un picco di 19,63 ms su 495 frame, con P95 dello
zoom 31,39 ms. La conferma dopo l'aggiunta del controllo di identità
dell'adattatore mantiene il miglioramento in zoom e la riduzione del
picco. La cadenza mediana è simile. La RAM Vulkan aumenta durante
l'avvio della scena e torna vicino a quella di OpenGL a regime.
`VmSwap` campionato a zero per entrambi. Nel tratto misurato i due
backend hanno riutilizzato i buffer di geometria senza nuovi upload
statici o tessellazioni.

Il controllo negativo dell'SDK ha richiesto il vendor Intel su un
dispositivo NVIDIA. bgfx ha rifiutato l'importazione e il proprietario
ha continuato a usare il `VkDevice`. Passati i test mirati di cache e
telemetria e il test QRhi con `--require-window` su Wayland e Quadro.

[OpenGL CSV](benchmarks/renderer-2026-12-04/2550-bgfx-confronto-opengl.csv) ·
[Vulkan CSV](benchmarks/renderer-2026-12-04/2550-bgfx-confronto-vulkan-verifica.csv) ·
[Prima prova Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-confronto-vulkan.csv) ·
[Segnali Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-confronto-vulkan-verifica.csv.signals.csv) ·
[Vulkan con Misura](benchmarks/renderer-2026-12-04/2550-bgfx-confronto-vulkan-verifica.png.ui.png) ·
[Log validazione Ciotola](benchmarks/renderer-2026-12-04/ciotola-bgfx-vulkan-validazione.log).

### Picco di RAM all'avvio di bgfx/Vulkan

Una sonda temporanea su ForgeCAD e sullo stesso SDK bgfx ha separato
l'accodamento dei vertici dallo staging Vulkan nel primo frame del 2550.
ForgeCAD accodava 1.747.635.216 byte di vertici. Prima del submit il
processo aveva 3,40 GiB di RSS. Per trasferirli ai buffer della GPU bgfx
ha consumato tutto lo staging riutilizzabile da 32 MiB del frame e ha
allocato altri 2.254 buffer host-visible, per 1.714.081.392 byte totali.
Sorgenti e staging si sovrapponevano. L'RSS misurato alla fine di quella
fase era 6,56 GiB e il massimo di processo 6,57 GiB.
[Traccia diagnosi](benchmarks/renderer-2026-12-04/2550-bgfx-vulkan-ram-diagnosi.log) ·
[Dimensioni dello staging bgfx](https://github.com/bkaradzic/bgfx/blob/692400475b7f1edb7987c154ee15bb465d84300a/src/config.h#L580-L594).

Il renderer ora prepara i buffer statici mancanti prima di registrare i
draw call. Su Vulkan sottopone gli upload a gruppi da 24 MiB. Una mesh
singola più grande occupa un gruppo da sola. I submit intermedi eseguono
solo i comandi bgfx. Il viewport Qt presenta la scena completa e i frame
generati dalla cache conservano un solo submit bgfx. Il gruppo più grande
sul 2550 era 31,14 MiB. La sonda ha misurato 11 allocazioni extra per
287 MiB complessivi, con un picco RSS di 2,31 GiB. L'immagine Vulkan con
Misura e quella con il fondale scoperto coincidevano pixel per pixel con
le catture precedenti. Le sonde sono state rimosse dalla build finale.
[Traccia upload a gruppi](benchmarks/renderer-2026-12-04/2550-bgfx-vulkan-ram-gruppi-sonda.log).

La prima prova senza sonda sul display fisico è stata scartata perché
KWin ha bloccato la sessione durante OpenGL. Il confronto controllato
su un output KWin virtuale a 60 Hz ha usato la stessa Quadro RTX 3000,
il viewport 1319×933, Misura e MSAA 8× con tutte le riprese dopo 2 e 5 s.
Il picco RSS è stato 3,78 GiB con OpenGL e 2,34 GiB con Vulkan. Il P95
dello zoom continuo era 33,76 e 31,93 ms rispettivamente. Le catture
Vulkan con Misura coincidevano con la baseline sul display fisico.
[OpenGL virtuale](benchmarks/renderer-2026-12-04/2550-bgfx-opengl-ram-finale-virtuale.csv) ·
[Vulkan virtuale](benchmarks/renderer-2026-12-04/2550-bgfx-vulkan-ram-finale-virtuale.csv).

#### Conferma sul display fisico dopo la riduzione del picco

Stessa copia del 2550, Quadro RTX 3000 con driver 620.85.02, Qt 6.12.1
su KWin Wayland, viewport 1319×933, MSAA 8× e Misura aperto con sfocatura
12 e opacità 68%. Build Release senza sonde, due riprese per gesto e
pausa. Il massimo RSS proviene da `VmHWM`, la mediana a regime da
`VmRSS` campionato dopo 55 s. `VmSwap` è rimasto a zero per entrambi.

| Misura | bgfx/OpenGL | bgfx/Vulkan |
| --- | ---: | ---: |
| Picco RSS | 3,72 GiB | 2,33 GiB |
| RSS mediano a regime | 3,58 GiB | 2,33 GiB |
| Rotazione continua, mediana / P95 | 15,93 / 37,82 ms | 16,41 / 32,77 ms |
| Zoom continuo, mediana / P95 | 15,50 / 42,41 ms | 14,68 / 44,00 ms |
| Rotazione dopo 2 s, primo frame | 32,77–33,64 ms | 28,19 ms |
| Rotazione dopo 5 s, primo frame | 33,60–34,68 ms | 29,95–30,16 ms |
| Zoom dopo 2 s, primo frame | 49,95–50,73 ms | 44,76–45,11 ms |
| Zoom dopo 5 s, primo frame | 24,63–24,93 ms | 45,82–46,00 ms |
| Picco dopo il rendering fino al segnale Qt | 105,27 ms | 16,46 ms |
| Frame con attesa post-rendering oltre 50 ms | 1 su 465 | 0 su 505 |

Il picco Vulkan sul display fisico è sceso da 6,58 a 2,33 GiB rispetto
alla verifica precedente. Il P95 dello zoom continuo è passato da
33,84 a 44,00 ms tra le due sessioni fisiche Vulkan. Il picco dopo il
rendering è passato da 17,50 a 16,46 ms. In questa coppia OpenGL ha
risposto prima nello zoom dopo 5 s. Entrambi hanno inviato gli stessi
11.685.567 triangoli in 2.357 draw call per frame e hanno riusato i
buffer durante i gesti, con zero upload statici, miss o tassellazioni.
Confronto pixel riuscito per il fondale alla chiusura di Misura con
entrambi i backend. La cattura Vulkan con Misura coincide con quella
precedente alla modifica.

[Traccia OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-opengl-ram-fisico.csv) ·
[Traccia Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-vulkan-ram-fisico.csv) ·
[Profilo RAM Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-vulkan-ram-fisico.memory.csv) ·
[Cattura Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-vulkan-ram-fisico.png.ui.png).


### Clock Quadro e ripresa di zoom e rotazione

Il banco sincronizza il CSV dei segnali Qt con il campionamento NVML
attraverso l’origine monotona stampata nel log. Con il 2550, Misura
aperto (sfocatura 12, opacità 68%) e MSAA 8×, la Quadro RTX 3000
con driver 620.85.02 passa a P8 prima di tutte le riprese Vulkan
iniziali a 5 s. In queste riprese NVML ha letto 300 MHz sul core e
405 MHz sulla memoria prima dell’input. Nelle rotazioni continue il
core era in mediana a 1.680 MHz, nello zoom a 1.650 MHz e la memoria
a 6.801 MHz. Il campionamento ha una cadenza mediana di circa 20 ms.

A 5 s, le due riprese dello zoom prima della modifica hanno registrato
27,48 e 45,05 ms con gli stessi clock iniziali. L’intervallo dall’input
all’inizio del rendering era 18,1–21,4 ms per lo zoom e 4,4–4,6 ms per
la rotazione. Il timer della rotella partiva con un intervallo di
16 ms. Il clock basso è confermato, la variabilità a clock uguali
mostra che anche la pianificazione dei frame incide sulla ripresa.

Il controller condiviso da viewport 3D e tavole ora richiede il
primo passo a 4 ms. Poi riprende la cadenza da 16 ms. Il passo usa
il tempo trascorso e conserva durata, ampiezza e ancoraggio scelti.
Il renderer bgfx invia le uniform di sezione e illuminazione una
volta per frame, dato che i draw della scena usano lo stesso shader
e sono eseguiti in sequenza. Sono passati i CTest mirati per zoom,
telemetria e cache display.

#### Confronto sul 2550 a parità di configurazione

Build Release, Qt 6.12.1, output KWin Wayland virtuale a 60 Hz,
viewport 1319×933, Quadro RTX 3000, Misura aperto e MSAA 8×. Due
riprese per gesto e pausa. La prova fisica iniziale è stata scartata
perché mancava una ripresa. Il confronto usa gli stessi input e
telemetria GPU in tutte e tre le sessioni. I tempi di ripresa
terminano al segnale Qt di invio, non alla scansione del display.

| Misura | bgfx/Vulkan prima | bgfx/Vulkan dopo | bgfx/OpenGL dopo |
| --- | ---: | ---: | ---: |
| Rotazione continua, mediana / P95 | 16,63 / 25,11 ms | 16,55 / 18,15 ms | 16,19 / 35,00 ms |
| Zoom continuo, mediana / P95 | 15,79 / 27,37 ms | 15,22 / 31,30 ms | 14,88 / 36,77 ms |
| Rotazione dopo 2 s | 27,13–27,70 ms | 6,56–24,35 ms | 28,47–34,63 ms |
| Rotazione dopo 5 s | 24,78–26,02 ms | 26,85–27,49 ms | 31,19–31,71 ms |
| Zoom dopo 2 s | 23,93–34,75 ms | 28,42–31,54 ms | 36,15–36,18 ms |
| Zoom dopo 5 s | 27,48–45,05 ms | 31,79–32,96 ms | 34,54–35,75 ms |
| Zoom dopo 5 s, input → inizio rendering | 18,1–21,4 ms | 9,5 ms | 9,2–9,5 ms |

Nelle due riprese dello zoom Vulkan a 5 s dopo la modifica il core
era ancora a 300 MHz, con la memoria a 810 MHz in P5. Il timer
anticipato riduce di 9–12 ms il tempo prima che parta il rendering.
L'attesa complessiva dello zoom a 5 s è più raccolta in questa coppia.
La rotazione a 5 s è più lenta di circa 1–3 ms rispetto alla Release
precedente, e il P95 dello zoom continuo aumenta di 3,93 ms. Questi
risultati descrivono una singola sessione per configurazione. Il P95
della sola chiamata bgfx durante lo zoom continuo passa da 0,99 a
2,46 ms, con mediana da 0,84 a 0,63 ms. I timestamp GPU degli ultimi
frame completati riportano circa 9 ms mediani in zoom continuo con
Vulkan, in entrambe le sessioni. I timestamp completati servono a
valutare il carico a regime, non il primo frame alla riattivazione.

I tre profili hanno 2.357 draw call e 11.685.567 triangoli inviati per
frame, senza nuovi upload statici, cache miss o tessellazioni durante
i gesti. Le catture Vulkan con Misura e del fondale prima e dopo
coincidono byte per byte. OpenGL ripristina lo stesso fondale chiudendo
Misura. Picco RAM Vulkan nel confronto virtuale 2,31 → 2,28 GiB.

[Vulkan prima](benchmarks/renderer-2026-12-04/2550-bgfx-idle-prima-virtuale.csv) ·
[Vulkan dopo](benchmarks/renderer-2026-12-04/2550-bgfx-idle-dopo-virtuale.csv) ·
[OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-idle-gl-virtuale.csv) ·
[Clock Vulkan prima](benchmarks/renderer-2026-12-04/2550-bgfx-idle-prima-virtuale.clock.csv) ·
[Clock Vulkan dopo](benchmarks/renderer-2026-12-04/2550-bgfx-idle-dopo-virtuale.clock.csv).


### Scatti nello zoom continuo sul display fisico

La baseline sul pannello eDP a 60 Hz ha riprodotto il P95 a 30,90 ms.
Il frame al P95 aveva atteso 23,73 ms fra il segnale Qt precedente
e l’inizio della preparazione. Il rendering sulla CPU è durato
2,47 ms e l’intervallo successivo fino al segnale Qt 4,71 ms.
Una sonda temporanea sulle chiamate offscreen Qt, con contatori
hardware del thread, ha separato due tipi di scatto. Alcuni frame
partono tardi pur disponendo di un core a circa 4–5 GHz. Nei frame
peggiori il core resta intorno a 0,90 GHz durante il disegno. Nella
rotazione i campioni sotto 20 ms avevano una mediana CPU intorno a
4,2 GHz, contro circa 0,90 GHz nei campioni da almeno 29 ms. Nei
frame dello zoom oltre 43 ms la GPU rimane intorno a 9 ms e il
thread impiega 7–8 ms a preparare la scena. I valori GPU sono quelli
dell’ultimo frame completato, mentre i contatori CPU si riferiscono
alla preparazione del frame in esame. Le chiamate di apertura e
chiusura offscreen di Qt, nei frame zoom lenti, durano in mediana
0,02 e 0,01 ms. In una sessione successiva i sensori della macchina
hanno inoltre raggiunto 100 °C con incrementi del contatore di
limitazione termica del package durante la prova.

Nel percorso Vulkan un aggiornamento già accodato ora può essere
eseguito trascorso un intervallo di refresh dall’ultimo aggiornamento
se il callback Wayland tarda. Quando il callback arriva in tempo,
consegna lui l’aggiornamento. Il timer è singolo, scatta soltanto se
c’è lavoro accodato e non genera frame a vista ferma. Il percorso EGL
mantiene il controllo del callback già in uso.

La variante ha completato la prova KWin virtuale, con la stessa Quadro,
viewport 1319×933, Misura con sfocatura 12 e MSAA 8×. P95 18,20 ms
nello zoom e 19,38 ms nella rotazione, mediana 15,83 e 16,58 ms.
Una ripresa per combinazione: zoom dopo 2 e 5 s a 30,07 e 30,02 ms.
L’immagine Vulkan con Misura coincide con la cattura della baseline
fisica. Gli stessi 2.357 draw call e 11.685.567 triangoli per frame,
nessuna tessellazione o nuova allocazione di mesh nei gesti.

[Baseline fisica](benchmarks/renderer-2026-12-04/2550-bgfx-zoom-continuo-prima-fisico.csv) ·
[Diagnostica Qt e CPU](benchmarks/renderer-2026-12-04/2550-bgfx-zoom-continuo-sonda-fisico.qt.csv) ·
[Sessione virtuale corretta](benchmarks/renderer-2026-12-04/2550-bgfx-zoom-continuo-dopo-virtuale.csv).


#### Confronto finale sul pannello fisico eDP

Wayland, eDP 1920×1080 a 60 Hz, Quadro RTX 3000 con driver 620.85.02,
Qt 6.12.1, viewport 1319×933, stesso 2550, Misura aperto con
sfocatura 12 e opacità 68%, MSAA 8×. Due riprese per gesto e pausa.
Entrambe le Release principali hanno la telemetria GPU bgfx attiva,
senza la sonda Qt. Le prove interrotte dal blocco dello schermo sono
state scartate. Il test finale ha richiesto una sospensione temporanea
del blocco per inattività, rilasciata quando è finito il processo.

| Misura | Prima | Con recupero del callback |
| --- | ---: | ---: |
| Zoom continuo, mediana / P95 | 14,00 / 30,90 ms | 15,15 / 32,17 ms |
| Zoom continuo, intervallo massimo | 53,47 ms | 35,31 ms |
| Zoom continuo, intervalli oltre 40 ms | 2 su 210 | 0 su 212 |
| Zoom continuo, P95 del tempo prima della preparazione | 23,81 ms | 13,98 ms |
| Zoom continuo, P95 con preparazione CPU sotto 4 ms | 30,26 ms, 198 frame | 18,15 ms, 192 frame |
| Rotazione continua, mediana / P95 | 16,36 / 33,41 ms | 16,35 / 33,04 ms |
| Zoom dopo 2 s | 31,09–33,12 ms | 11,96–21,74 ms |
| Zoom dopo 5 s | 15,52–34,12 ms | 31,88–37,35 ms |

Il limite di 4 ms separa i frame dalla preparazione rapida dalle
serie con preparazione intorno a 7 ms. La correzione riduce il
ritardo di avvio dei frame e il massimo osservato, mentre il P95
globale dello zoom nella prova fisica resta a 32,17 ms. Nel tratto
continuo dello zoom la CPU package restava intorno a 52 °C ed il
contatore termico non si è mosso. Il picco a 100 °C con incrementi
del contatore appartiene al caricamento e alle fasi antecedenti alla
misura. La ripetizione con sonda sulla build corretta ha rilevato un P95 di
31,61 ms. Nei 16 frame zoom di almeno 29 ms il clock mediano del
thread di rendering era 898 MHz e la preparazione durava 7,11 ms.
Nei 189 frame fino a 20 ms i valori mediani erano 4.689 MHz e 2,16 ms.
La scansione del package a 52 °C durante lo zoom senza sonda lascia
aperta la causa del calo di frequenza durante l’interazione.
La cattura Vulkan con Misura sul display fisico è identica alla
baseline e il fondale torna identico chiudendo il pannello. Sono
passati i tre CTest mirati e la verifica della mappa architetturale.

[Traccia fisica finale](benchmarks/renderer-2026-12-04/2550-bgfx-zoom-continuo-finale-fisico.csv) ·
[Segnali Qt](benchmarks/renderer-2026-12-04/2550-bgfx-zoom-continuo-finale-fisico.csv.signals.csv) ·
[Contatori CPU finali](benchmarks/renderer-2026-12-04/2550-bgfx-zoom-continuo-finale-sonda-fisico.qt.csv) ·
[Temperatura del package](benchmarks/renderer-2026-12-04/2550-bgfx-zoom-continuo-finale-fisico.thermal.csv).


### Profilo energetico e calo di frequenza CPU sul Dell Precision 7750

Due sessioni consecutive sul pannello fisico eDP a 60 Hz, con la stessa
Release di ForgeCAD, driver 620.85.02, Quadro RTX 3000, 2550, viewport
1319×933, Misura aperto con sfocatura 12 e opacità 68% e MSAA 8×.
Entrambe usano la sonda Qt temporanea e la stessa acquisizione dei
contatori hardware del thread. Due riprese per gesto e pausa. Le
frequenze effettive provengono dal rapporto tra cicli e cicli di
riferimento, scalato sui 2.400 MHz nominali del Xeon W-10885M.

| Misura | Bilanciato | Prestazioni |
| --- | ---: | ---: |
| Zoom continuo, mediana / P95 | 15,40 / 29,61 ms | 16,03 / 19,13 ms |
| Zoom continuo, intervallo massimo | 40,01 ms | 22,54 ms |
| Frame di zoom sotto 1,2 GHz | 12 su 207 | 0 su 188 |
| Rotazione continua, mediana / P95 | 16,27 / 30,96 ms | 16,61 / 19,66 ms |
| Zoom dopo 2 s | 30,58–33,10 ms | 11,41–12,00 ms |
| Zoom dopo 5 s | 31,68–35,70 ms | 12,45–13,05 ms |

I frame di zoom sotto 1,2 GHz in Bilanciato avevano una frequenza
mediana di 898 MHz e 7,08 ms di preparazione sulla CPU. Con
Prestazioni la preparazione ha impiegato 1,99 ms in mediana e la
frequenza mediana è salita a 4,79 GHz. Le scritture nei buffer, la
geometria inviata e l’immagine con Misura rimangono equivalenti. Lo
zoom continuo si è svolto a 58–64 °C in Bilanciato e a 66–71 °C in
Prestazioni. Nel primo intervallo ci sono stati tre incrementi del
contatore termico del package, nel secondo zero. I cali di clock sono comparsi nella sessione con le temperature
più basse.

L’alimentatore era sempre collegato e i limiti RAPL PL1/PL2 esposti
hanno indicato 75/135 W in entrambe le sessioni. Prestazioni commuta
due controlli insieme. La preferenza hardware Intel (EPP) passa da
`balance_performance` a `performance` e la modalità della piattaforma
Dell passa da `balanced` a `performance`. Il confronto dimostra che
la combinazione Prestazioni ha evitato i cali osservati. Il contributo dei singoli controlli resta da isolare. Dell descrive una risposta analoga al
profilo Bilanciato su Windows. Su questo host Linux vale il riscontro
del banco e della telemetria di `intel_pstate`.
[Documentazione intel_pstate](https://docs.kernel.org/admin-guide/pm/intel_pstate.html) ·
[Nota Dell sui profili energetici](https://www.dell.com/support/kbdoc/en-us/000139695/balanced-or-dell-power-profiles-are-causing-throttling-of-the-central-processing-unit-cpu).

L’avvio esplicito da `tools/run_bgfx_vulkan_performance.sh` seleziona
bgfx/Vulkan e chiede a `power-profiles-daemon` il profilo Prestazioni
per la durata del processo tramite `powerprofilesctl launch`. Il
profilo agisce sul sistema durante la richiesta. Il daemon la
rilascia alla chiusura dell’applicazione. Questo avvio riguarda Linux
ed è disponibile sui sistemi con `powerprofilesctl`, profilo
Prestazioni e build Release bgfx/Vulkan in `forgecad-release/`.
[Semantica del profilo temporaneo](https://upower.pages.freedesktop.org/power-profiles-daemon/gdbus-org.freedesktop.UPower.PowerProfiles.html).

[Bilanciato, frame](benchmarks/renderer-2026-12-04/2550-bgfx-clock-balanced-fisico.csv) ·
[Bilanciato, contatori CPU](benchmarks/renderer-2026-12-04/2550-bgfx-clock-balanced-fisico.qt.csv) ·
[Prestazioni, frame](benchmarks/renderer-2026-12-04/2550-bgfx-clock-performance-fisico.csv) ·
[Prestazioni, contatori CPU](benchmarks/renderer-2026-12-04/2550-bgfx-clock-performance-fisico.qt.csv) ·
[Prestazioni, telemetria di sistema](benchmarks/renderer-2026-12-04/2550-bgfx-clock-performance-fisico.system.csv).


#### Verifica sullo schermo fisico con l’avvio Prestazioni, senza sonda CPU

Il processo avviato dallo script ha completato la stessa prova sul
2550, con Quadro RTX 3000, Misura aperto e MSAA 8×. P95 dello zoom
continuo 19,46 ms, mediana 15,97 ms e massimo 23,58 ms. P95 della
rotazione 18,83 ms, mediana 16,63 ms. Primo zoom dopo 2 s 11,01–11,94 ms
e dopo 5 s 11,83–13,03 ms. La temperatura CPU package durante lo zoom
era 54–66 °C, con contatore termico stabile. La traccia passa da
Prestazioni e `performance` a Bilanciato e `balance_performance` alla
chiusura. Lo stato finale del daemon è Bilanciato e la lista delle
richieste attive è vuota.

La cattura con Misura sul display fisico coincide byte per byte con
quella di Bilanciato. Chiudendo il pannello il fondale torna identico.
Le sessioni hanno 2.357 draw call, 11.685.567 triangoli inviati per
frame e nessuna nuova tessellazione, cache miss o upload statico
durante i gesti. I tre CTest mirati sono passati.

[Frame fisici senza sonda CPU](benchmarks/renderer-2026-12-04/2550-bgfx-clock-performance-finale-fisico.csv) ·
[Segnali Qt e riprese](benchmarks/renderer-2026-12-04/2550-bgfx-clock-performance-finale-fisico.csv.signals.csv) ·
[Profilo e ripristino](benchmarks/renderer-2026-12-04/2550-bgfx-clock-performance-finale-fisico.system.csv).


### Confronto bgfx/Vulkan e bgfx/OpenGL con Prestazioni

Quattro sessioni sul display fisico Wayland, pannello eDP 1920×1080 a
60 Hz, Quadro RTX 3000 con driver 620.85.02, Qt 6.12.1. Stessa Release,
copia congelata del 2550 e viewport 1319×933. MSAA 8×, ribbon e Misura
aperti, sfocatura 12 e opacità 68%. La coppia A ha eseguito Vulkan poi
OpenGL. La coppia B ha invertito l’ordine. I log di sistema confermano
`performance` per EPP e profilo della piattaforma durante i gesti, con
alimentatore collegato. Il profilo di sistema era già Prestazioni
prima della prova. Al termine è tornato in uso senza richieste attive.

Il P95 dei gesti continui raggruppa i frame delle due sessioni per
backend e scarta i primi 350 ms di ogni gesto. I valori dopo la
pausa sono minimo e massimo di quattro riprese per combinazione,
misurate dall’input al primo segnale Qt del viewport.

| Misura | bgfx/Vulkan | bgfx/OpenGL |
| --- | ---: | ---: |
| Rotazione continua, mediana / P95 | 16,67 / 19,36 ms | 16,78 / 23,38 ms |
| Zoom continuo, mediana / P95 | 15,97 / 19,56 ms | 16,29 / 24,86 ms |
| Rotazione dopo 2 s | 6,44–8,48 ms | 7,76–8,90 ms |
| Rotazione dopo 5 s | 7,58–8,56 ms | 7,09–7,43 ms |
| Zoom dopo 2 s | 10,82–13,83 ms | 11,86–13,00 ms |
| Zoom dopo 5 s | 10,73–12,34 ms | 11,43–18,24 ms |
| Picco RSS nelle due sessioni | 2,30–2,31 GiB | 3,67–3,71 GiB |
| Massimo dopo il rendering fino al segnale Qt | 8,68 ms | 90,12 ms |
| Frame con attesa post-rendering oltre 50 ms | 0 su 1.092 | 2 su 933 |

Il P95 dello zoom Vulkan era 19,45 e 19,57 ms nelle due sessioni. Per
OpenGL era 24,86 ms in entrambe. Il P95 della rotazione era 19,13 e
19,96 ms con Vulkan, 25,23 e 21,24 ms con OpenGL. I due picchi OpenGL
dopo il rendering, 90,12 e 75,90 ms, sono arrivati entrambi al quinto
frame di una ripresa di rotazione dopo 2 s. I rispettivi intervalli
fra segnali sono stati 101,33 e 85,03 ms. Le riprese in tabella
misurano il primo frame, che in quelle sequenze era arrivato prima
che comparisse il picco.

Ogni frame ha inviato 2.357 draw call e 11.685.567 triangoli, con zero
cache miss, upload statici o tessellazioni durante la misura. Il
contatore termico del package è rimasto fermo nei tratti continui
di entrambe le sessioni per backend. La sfocatura ha modificato
92.363 pixel nell’area Misura su Vulkan e 92.256 su OpenGL. I fondali
prima dell’apertura e dopo la chiusura coincidevano byte per byte
in tutte le sessioni, al pari delle catture aperte fra i due tentativi
dello stesso backend.

[Vulkan A](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-vulkan-fisico-a.csv) ·
[Vulkan B](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-vulkan-fisico-b.csv) ·
[OpenGL A](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-opengl-fisico-a.csv) ·
[OpenGL B](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-opengl-fisico-b.csv).


### Blocco EGL al quinto frame e limite dei frame OpenGL in elaborazione

Il confronto precedente sul 2550 aveva rilevato, in due sessioni
OpenGL, 90,12 e 75,90 ms tra fine del disegno e segnale Qt al quinto
frame di una rotazione ripresa dopo 2 s. In quei frame i più recenti
timestamp GPU disponibili mostravano 38,95 e 43,62 ms, contro circa
12–13 ms nello zoom continuo. Una sonda sullo stesso display ha
riprodotto un blocco anche al quinto frame dell’avvio della
rotazione continua. Dei 134,69 ms post-rendering, 130,94 ms sono
caduti dentro `eglSwapBuffers`. Il timestamp GPU più recente era
63,82 ms. La sonda delle attese Qt non ha riportato un’attesa
`waitForFrameSync` in quel frame. Dentro EGL la sonda ha attribuito
1,29 ms a un ioctl NVIDIA. Il dettaglio del resto dell’attesa interna
al driver resta opaco.

La chiamata è sincrona sul thread GUI e può trattenere anche gli
input. Con la GPU lenta sui primi frame, accodare ulteriori immagini
prima che il rendering precedente sia completato aumenta la
pressione sulla coda di presentazione. Il codice di EGL Wayland
NVIDIA v1.0.2 prevede fino a quattro buffer presentabili e un’attesa
di rilascio quando li esaurisce. Il limite lato applicazione
rallenta l’invio di nuovi frame prima dello swap.
[Swap di Qt Wayland](https://codebrowser.dev/qt6/qtbase/src/plugins/platforms/wayland/plugins/hardwareintegration/wayland-egl/qwaylandglcontext.cpp.html#403) ·
[Coda dei buffer in NVIDIA EGL Wayland](https://github.com/NVIDIA/egl-wayland2/blob/v1.0.2/src/wayland/wayland-swapchain.c).

Su bgfx/OpenGL, dopo la composizione e la copia del frame, il widget
inserisce una fence EGL nella coda GPU. Con due frame ancora in
elaborazione il timer controlla la fence più vecchia con timeout
zero, accorpando le richieste di ridisegno nel frattempo. Il timer
ricontrolla ogni 2 ms soltanto se esiste un aggiornamento in coda.
Il primo frame dopo una pausa può partire subito quando la GPU è
libera. La cadenza Wayland continua a gestire le richieste già
pendenti. La variante iniziale con una sola fence e una richiesta
Wayland in più dopo ogni ridisegno ha eliminato il picco di swap in
una prova, ma portava il passo mediano continuo a 33 ms. È stata
scartata. Con due fence il primo controllo fisico ha misurato un
massimo post-rendering di 8,89 ms, mediana 17,18 ms in rotazione e
16,19 ms in zoom, e fondale identico alla baseline.
[Verifica non bloccante in EGL 1.5](https://registry.khronos.org/EGL/specs/eglspec.1.5.pdf#page=76).

La ripetizione OpenGL con la sonda ha registrato 469 fence, 691
interrogazioni a timeout zero, 228 risposte di GPU ancora occupata e
zero errori. La chiamata di interrogazione più lenta è durata 63 µs.
Al quinto frame delle due riprese dopo 2 s il tempo post-rendering era
3,81 e 4,05 ms. I timestamp GPU precedenti erano ancora intorno a
43,5 ms. Nessuno swap EGL ha superato la soglia strumentata di 7,5 ms
in questa ripetizione. Il massimo tra fine del disegno e segnale Qt
su tutti i 458 frame acquisiti era 5,87 ms.

[Sonda EGL prima](benchmarks/renderer-2026-12-04/2550-bgfx-quinto-egl-sonda-fisico.log) ·
[Sonda EGL con due fence](benchmarks/renderer-2026-12-04/2550-bgfx-quinto-egl-due-sonda-fisico.log) ·
[Primo test pulito con due fence](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-opengl-fisico-egl-fence-two.csv).

#### Confronto finale con le due fence EGL

Una sessione per backend, Vulkan poi OpenGL, sulla stessa build
Release. Il 2550 contiene 1.196 corpi e il banco ha caricato 1.200
record. Quadro RTX 3000 con driver 620.85.02, KWin Wayland sul
display fisico eDP 1920×1080 a 60 Hz, profilo Prestazioni e
alimentatore collegato. Il viewport misurava 1319×933 con MSAA 8×
effettivo e Misura aperto, sfocatura 12 e opacità 68%.

| Misura | bgfx/OpenGL | bgfx/Vulkan |
| --- | ---: | ---: |
| Rotazione continua, mediana / P95 | 17,35 / 26,87 ms | 16,45 / 19,05 ms |
| Zoom continuo, mediana / P95 | 15,86 / 27,38 ms | 15,96 / 19,44 ms |
| Prima immagine in rotazione dopo 2 s | 8,02–9,34 ms | 7,66–7,84 ms |
| Prima immagine in rotazione dopo 5 s | 8,54–8,94 ms | 8,19–8,89 ms |
| Prima immagine nello zoom dopo 2 s | 11,66–12,78 ms | 12,21–14,93 ms |
| Prima immagine nello zoom dopo 5 s | 11,89–13,00 ms | 11,35–12,24 ms |
| Intervallo massimo successivo, rotazione dopo 2 s | 116,65 ms | 46,26 ms |
| Intervallo massimo successivo, rotazione dopo 5 s | 166,91 ms | 155,25 ms |
| Intervallo massimo successivo, zoom dopo 2 s | 55,97 ms | 46,55 ms |
| Intervallo massimo successivo, zoom dopo 5 s | 162,41 ms | 96,95 ms |
| Massimo fra fine del rendering e segnale Qt | 10,26 ms | 8,80 ms |
| Frame con attesa post-rendering oltre 50 ms | 0 su 472 | 0 su 548 |
| Picco RSS | 3,65 GiB | 2,31 GiB |

Come nel confronto precedente, mediana e P95 scartano i primi
350 ms del gesto continuo. La prima immagine è misurata
dall’input al segnale Qt. L’intervallo massimo successivo è
misurato fra due frame consecutivi della ripresa, escludendo il
tratto di pausa. Sono state registrate due riprese per durata,
gesto e backend.

Nella prima ripresa OpenGL della rotazione dopo 2 s, il quinto
frame è arrivato 42,57 ms dopo il quarto e il segmento
post-rendering è durato 3,47 ms. Nel secondo tentativo OpenGL
la sequenza ha prodotto solo tre frame entro la finestra
misurata dal banco. Il massimo tra due frame è stato di
116,65 ms con 4,75 ms dopo il rendering. Il blocco nello swap
riprodotto con la sonda è scomparso. Restano scatti fra frame
dopo le pause, soprattutto dopo 5 s. Anche Vulkan li mostra,
con un P95 migliore durante entrambi i gesti continui.

Le catture a pannello aperto coincidono byte per byte con le
rispettive baseline. Dopo la chiusura il fondale torna identico.
Entrambi i backend registrano 2.357 draw call e 11.685.567 triangoli
per frame, senza nuove tessellazioni, cache miss o upload statici
durante la prova. I tre CTest mirati sono passati.

[Frame OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-opengl-fisico-egl-finale.csv) ·
[Segnali Qt OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-opengl-fisico-egl-finale.csv.signals.csv) ·
[Profilo OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-opengl-fisico-egl-finale.system.csv) ·
[Cattura OpenGL](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-opengl-fisico-egl-finale.png.ui.png).

[Frame Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-vulkan-fisico-egl-finale.csv) ·
[Segnali Qt Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-vulkan-fisico-egl-finale.csv.signals.csv) ·
[Profilo Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-vulkan-fisico-egl-finale.system.csv) ·
[Cattura Vulkan](benchmarks/renderer-2026-12-04/2550-bgfx-prestazioni-vulkan-fisico-egl-finale.png.ui.png).


### Ripresa dopo 5 secondi e avvio su NVIDIA

Nella prova precedente l’intervallo OpenGL di 166,91 ms tra il
primo e il secondo frame comprendeva 2,8 ms di lavoro CPU e 3,3 ms
dopo il rendering. Nei frame immediatamente successivi le query GPU
hanno restituito fino a 152 ms di lavoro completato. Nella stessa
prova Vulkan mostrava un intervallo di 155,25 ms con 2,2 ms sulla
CPU e 5,0 ms dopo il rendering, seguito da una query di 151,2 ms.
I timestamp GPU sono dei frame completati e arrivano con ritardo.
Non ci sono nuove tessellazioni, upload statici o miss di cache
nelle sequenze. Il costo è concentrato prima della presentazione,
durante la ripresa del lavoro GPU. Il primo segnale Qt può essere
notificato prima che tutto il lavoro GPU sia completato.

Una precedente misura delle frequenze aveva rilevato P8,
300 MHz sul core e 405 MHz sulla memoria prima della ripresa a
5 s. Nella stessa prova fisica ripetuta durante questa indagine,
PowerMizer adattivo e campionamento NVML circa ogni 19 ms, la
Quadro è rimasta in P2 a 945/6801 MHz all’inizio di tutte le
riprese. Il massimo in rotazione dopo 5 s è stato 36,7 ms su
OpenGL e 23,0 ms su Vulkan. Nel giro attuale non si è riprodotto
il calo fino a P8. Queste sessioni separano le osservazioni sul
lavoro GPU nel caso lento dall’esperimento sul profilo del driver.

Su Linux l’avvio Prestazioni seleziona bgfx/Vulkan, o bgfx/OpenGL
con `FORGECAD_RENDERER=bgfx`, e chiede il profilo di piattaforma
a `powerprofilesctl`. Se NVML segnala NVIDIA, lo stesso avvio
imposta PRIME e limita a NVIDIA gli ICD Vulkan. Se è presente
una sola scheda NVIDIA e il driver supporta PowerMizer, richiede
anche Prestazioni per la GPU fino alla chiusura del processo,
ripristinando il valore precedente. È un avvio esplicito, con
un possibile aumento di consumo durante l’inattività. Con
PowerMizer indisponibile prosegue con il profilo della piattaforma.
[PowerMizer in NVML](https://docs.nvidia.com/deploy/nvml-api/620/api/group__nvmlDeviceQueries.html) ·
[PRIME NVIDIA](https://download.nvidia.com/XFree86/Linux-x86_64/550.135/README/primerenderoffload.html).

La sonda Qt Wayland ha restituito Mesa Intel UHD P630 con il
binario avviato direttamente, Quadro RTX 3000 con `prime-run`.
Il lanciatore installato del menu contiene già `prime-run`.
Lo script Prestazioni precedente selezionava il backend Vulkan
e il profilo CPU, ma lasciava la scelta GPU all’ambiente di avvio.

```sh
tools/run_bgfx_vulkan_performance.sh
FORGECAD_RENDERER=bgfx tools/run_bgfx_vulkan_performance.sh
```

#### Recupero del callback Wayland e nuova prova fisica

Con l’avvio aggiornato, OpenGL ha ancora mostrato 50,85 ms fra
due frame in rotazione dopo 5 s. In quel punto l’ultimo lavoro
GPU completato era 17,86 ms, la CPU 3,67 ms e il tratto dopo il
rendering 4,69 ms. Il resto precedeva l’inizio del frame.
Il percorso OpenGL aspettava il callback Wayland quando si
accodava un altro aggiornamento. Il timer già usato da Vulkan
ora recupera anche il ridisegno OpenGL dopo un intervallo di
refresh. Il timer è singolo e interviene con lavoro in coda.
OpenGL verifica comunque le due fence EGL con timeout zero
prima di avviare il frame, senza accumulare ulteriore lavoro
sulla GPU occupata.

Stessa copia del 2550 (1.196 corpi, 1.200 record), display
fisico eDP 1920×1080 a 60 Hz, KWin Wayland, driver NVIDIA
620.85.02, Qt 6.12.1, Quadro RTX 3000 con Prestazioni
di piattaforma e PowerMizer, Misura aperto con sfocatura 12 e
opacità 68%, viewport 1319×933 e MSAA 8×. Due riprese per
gesto e durata. Entrambe le prove usano il lanciatore del
repository senza preselezionare il driver dal banco. Il log
dell’app ha confermato la Quadro e il ripristino da PowerMizer
Prestazioni ad Adattivo dopo ciascuna chiusura.

| Misura | OpenGL prima del recupero | OpenGL con recupero | Vulkan, stessa build |
| --- | ---: | ---: | ---: |
| Rotazione continua, mediana / P95 | 16,79 / 24,67 ms | 16,59 / 19,82 ms | 16,65 / 19,90 ms |
| Zoom continuo, mediana / P95 | 15,53 / 25,07 ms | 15,95 / 19,63 ms | 16,25 / 19,36 ms |
| Massimo fra frame in rotazione dopo 2 s | 50,45 ms | 23,31 ms | 21,02 ms |
| Massimo fra frame nello zoom dopo 2 s | 40,17 ms | 22,91 ms | 21,56 ms |
| Massimo fra frame in rotazione dopo 5 s | 50,85 ms | 22,35 ms | 23,41 ms |
| Massimo fra frame nello zoom dopo 5 s | 32,31 ms | 22,05 ms | 18,92 ms |
| Massimo dal rendering al segnale Qt | 7,88 ms | 8,51 ms | 7,82 ms |

Il massimo fra frame esclude l’intervallo della pausa. Il primo
segnale Qt è arrivato entro 14,35 ms dall’input. I P95 eliminano
i primi 350 ms del gesto continuo. Il contatore di limitazione
termica CPU è rimasto fermo nei tratti continui delle due prove
finali. Le catture con Misura coincidono byte per byte con le
rispettive baseline, e la chiusura ripristina gli stessi pixel.
Ogni frame ha inviato 2.357 draw call e 11.685.567 triangoli,
senza nuove tessellazioni, cache miss o upload statici. La
build Release e i tre test mirati sono passati.

Il confronto con e senza recupero Wayland qui sopra usa lo stesso
avvio con PowerMizer. Attese di 150–167 ms del confronto precedente
non sono ricomparse nemmeno nelle ripetizioni odierne con PowerMizer
adattivo e GPU già in P2. Perciò la misura quantifica la riduzione
del ritardo del callback e lascia aperta la verifica di PowerMizer
in una ripresa da P8 sulla macchina. È stato inoltre verificato
`GL_RENDERER` dell’app Release vera e propria sulla sessione
Wayland, con Intel all’avvio diretto e Quadro usando l’`Exec` della
voce di menu con `prime-run`.

[Clock OpenGL in Adattivo](benchmarks/renderer-2026-12-04/2550-bgfx-ripresa-5s-base-fisico.clock.csv) ·
[Clock Vulkan in Adattivo](benchmarks/renderer-2026-12-04/2550-bgfx-vulkan-ripresa-5s-base-fisico.clock.csv) ·
[OpenGL prima del recupero](benchmarks/renderer-2026-12-04/2550-bgfx-ripresa-5s-avvio-fisico.csv.signals.csv) ·
[OpenGL finale](benchmarks/renderer-2026-12-04/2550-bgfx-ripresa-5s-callback-fisico.csv.signals.csv) ·
[Vulkan finale](benchmarks/renderer-2026-12-04/2550-bgfx-vulkan-ripresa-5s-callback-fisico.csv.signals.csv).


### Verifica Quadro P8 sul display fisico · 5 dicembre 2026

Il caso storico da verificare è l’intervallo OpenGL di 166,91 ms
fra primo e secondo frame in rotazione dopo una pausa di 5 s. Lo
stato P8 era stato osservato in precedenza sul banco con output
virtuale. Per il frame fisico da 166,91 ms ci sono i tempi GPU,
CPU e Qt, ma manca il campione P-state contemporaneo.

Il confronto usa la stessa Release (`29837afc8dbe0`), la copia
congelata del 2550 (`5b3d658321f4`, 1.196 corpi, 1.200 record)
e solo bgfx/OpenGL, il backend del caso da 166,91 ms.
Quadro RTX 3000 con driver 620.85.02, Qt 6.12.1, KWin Wayland
e display fisico eDP 1920×1080 a 60 Hz. Viewport 1319×933,
Misura aperto con sfocatura 12 e opacità 68%, MSAA 8× effettivo.
Stesso profilo di piattaforma ed EPP `performance`, con PowerMizer
Adattivo (NVML 0) nella prima sessione e Prestazioni (NVML 1)
nella seconda. Tre riprese per combinazione di gesto e pausa.
Senza nvtop o MangoHud attivi nelle sessioni.

| Misura | Adattivo | Prestazioni |
| --- | ---: | ---: |
| Stato alla ripresa, tutte le pause | P2, 945 / 6.801 MHz | P2, 945 / 6.801 MHz |
| Rotazione continua, mediana / P95 | 16,56 / 19,76 ms | 16,59 / 19,24 ms |
| Zoom continuo, mediana / P95 | 16,14 / 19,24 ms | 16,08 / 19,66 ms |
| Intervallo massimo fra frame, rotazione dopo 2 s | 23,42 ms | 20,93 ms |
| Intervallo massimo fra frame, zoom dopo 2 s | 23,55 ms | 21,50 ms |
| Intervallo massimo fra frame, rotazione dopo 5 s | 23,06 ms | 22,90 ms |
| Intervallo massimo fra frame, zoom dopo 5 s | 22,62 ms | 21,91 ms |
| Massimo fra fine del rendering e segnale Qt | 8,11 ms | 8,76 ms |

I massimi di ripresa escludono l’intervallo di pausa. Le letture
NVML dei clock sono allineate all’input col clock monotono e
l’ultimo campione prima della ripresa dista 1–65 ms. Tutti i
campioni durante la misura sono in P2. Le immagini con Misura
coincidono byte per byte fra i modi e con la prova fisica del
4 dicembre. Confermati 2.357 draw call, 11.685.567 triangoli,
zero tessellazioni, cache miss e upload statici per frame
misurato. Il confronto verifica la ripresa da P2.

[Frame Adattivo](benchmarks/renderer-2026-12-05/adattivo-gl-fisico.csv) ·
[Clock Adattivo](benchmarks/renderer-2026-12-05/adattivo-gl-fisico.clock.csv) ·
[Frame Prestazioni](benchmarks/renderer-2026-12-05/prestazioni-gl-fisico.csv) ·
[Clock Prestazioni](benchmarks/renderer-2026-12-05/prestazioni-gl-fisico.clock.csv) ·
[Dettaglio per ripresa](benchmarks/renderer-2026-12-05/confronto-powermizer.txt).

#### Controlli senza campionamento continuo

Per limitare l’effetto dell’osservazione, una seconda serie in
Adattivo legge NVML soltanto al momento di inoltrare il primo
input dopo la pausa, prima di consegnarlo a Qt. La sonda conferma
P2 a 945 / 6.801 MHz in otto riprese su otto, con un massimo in
rotazione dopo 5 s di 20,48 ms. La sonda aggiunge alcuni
millisecondi al primo input. L’intervallo fra frame successivi
esclude questo costo diretto.

Una terza serie ripete lo stesso controllo con
`CUDA_VISIBLE_DEVICES` vuoto solo nel processo di prova. Il
rendering rimane bgfx/OpenGL sulla Quadro, con stessa geometria
e stessi pixel. Le otto riprese sono tutte in P0 a 945 /
7.000 MHz. Il massimo in rotazione dopo 5 s è 20,63 ms.
A fine lavoro, senza ForgeCAD e con carico GPU allo 0%,
il desktop fisico riportava ancora P0 a 945 / 7.000 MHz.
Questi controlli mostrano che il campionamento continuo e
CUDA non sono condizioni necessarie alla persistenza del
clock di 945 MHz sul display fisico. La causa per cui il
driver mantiene quello stato nella sessione attuale resta
da isolare.

Nessuna delle 40 riprese misurate è partita in P8 e il picco
storico da 166,91 ms non si è riprodotto. I tempi osservati
in P2 con Adattivo e Prestazioni sono vicini. Rimane aperta
la verifica di PowerMizer Prestazioni in condizioni dove
Adattivo scende realmente in P8. Al termine è stato
verificato il ritorno a PowerMizer Adattivo e al profilo di
sistema Bilanciato, senza richieste attive. L’app Release è
la stessa per tutte le sessioni.

[Sonda puntuale, CUDA disponibile](benchmarks/renderer-2026-12-05/sonda-adattivo-gl-fisico.log) ·
[Sonda puntuale, CUDA nascosto](benchmarks/renderer-2026-12-05/isolato-adattivo-gl-fisico.log) ·
[Dettaglio dei controlli](benchmarks/renderer-2026-12-05/controlli-puntuali.txt) ·
[Stati e modalità NVML](https://docs.nvidia.com/deploy/nvml-api/620/api/group__nvmlDeviceQueries.html).


### Cerchio di snap e anteprima della polilinea in bgfx

Lo snap veniva calcolato anche in bgfx, come mostrava l’etichetta
Origine. Il marcatore e il tratto transitorio erano ancora nella
passata OpenGL diretta. La vista RHI e bgfx disegnava la geometria
già confermata e le etichette, perciò questi due indicatori
mancavano sia in bgfx/OpenGL sia in bgfx/Vulkan.

Le annotazioni comuni di `CadViewport` disegnano l’anello sul
punto agganciato e il tratto arancione dal punto confermato
alla posizione risultante dall’inferenza. Al primo clic il
viewport registra anche l’inferenza corrente e richiede il
ridisegno. La linea continua a seguire gli agganci durante
tutta la polilinea. Il codice di snap e quello di creazione
delle entità conservano le stesse regole.

Release ricompilata. Il test schizzo controlla i pixel
dell’anello all’origine e del segmento prima del secondo clic,
la prosecuzione dopo il clic e la scomparsa dell’anteprima con
Esc senza cancellare il segmento confermato. Quattro CTest
mirati passati. La verifica nativa su Wayland è passata con
bgfx/OpenGL e bgfx/Vulkan sulla Quadro RTX 3000 con MSAA 8×.
Le catture sono state prese prima di confermare il secondo punto.

[Cattura bgfx/OpenGL](benchmarks/renderer-2026-12-05/schizzo-snap-bgfx.png) ·
[Cattura bgfx/Vulkan](benchmarks/renderer-2026-12-05/schizzo-snap-bgfx-vulkan.png).

Il trattino iniziale della prima cattura era il marcatore orizzontale
del punto già confermato, ripreso dal renderer OpenGL diretto.
Il marcatore è ora un punto arancione pieno di 6 pixel logici.
La Release e il test schizzo sono stati ricompilati. Il controllo
dei pixel è passato anche su Wayland con entrambi i backend bgfx,
Quadro RTX 3000 e MSAA 8×.
[Cattura con il punto iniziale](benchmarks/renderer-2026-12-05/schizzo-punto-iniziale-bgfx-vulkan.png).


### Ripresa da P8 riprodotta sul display fisico · 5 dicembre 2026

Il display fisico eDP 1920×1080 a 60 Hz è collegato a Intel
`i915`. Tutti i connettori DRM della Quadro RTX 3000 erano
disconnessi. Sulla stessa sessione KWin, con l’alimentatore
collegato, prima del banco la Quadro ha mostrato P8, flag
NVML Idle attivo e circa 6 W. È rimasta in PCI D0, con RTD3
disabilitato. Il display acceso è quindi compatibile con
la discesa in P8 della GPU di offload.

Il controllo isolato su Qt/OpenGL ha riprodotto il clock alto
a finestra chiusa. Con una richiesta PowerMizer Prestazioni
ancora attiva, la Quadro era in P0 a 945 / 7.000 MHz, circa
31 W, con flag Idle assente. Nello stesso istante, il client
NVML che aveva richiesto Prestazioni leggeva modalità 1 e un
secondo processo leggeva modalità 0 sullo stesso dispositivo.
Applicando Adattivo dal client che deteneva la richiesta, a
+6 s la Quadro era in P8 a 300 / 405 MHz, circa 7,5 W e flag
Idle attivo. Questo riproduce come si possa leggere Adattivo
da un altro processo con clock ancora alti. Nelle prove
precedenti manca una traccia del client che avrebbe avanzato
la richiesta o di un’altra causa iniziale del clock alto.
[Diagnostica NVML Idle](https://docs.nvidia.com/deploy/nvml-api/620/api/group__nvmlClocksEventReasons.html) ·
[Ciclo del contesto Qt e lettore NVML separato](benchmarks/renderer-2026-12-05/ritorno-p8-ciclo-contesto-opengl.log).

#### Confronto sul 2550

Stessa Release (`2ae57caced60`) e copia congelata del 2550
(`5b3d658321f4`, 1.196 corpi, 1.200 record), bgfx/OpenGL su
Quadro RTX 3000 driver 620.85.02, Qt 6.12.1, Wayland fisico
a 60 Hz. Viewport 1319×933, Misura aperto con sfocatura 12
e opacità 68%, MSAA 8× effettivo. Profilo piattaforma ed EPP
Prestazioni per tutte le sessioni. Due sessioni Adattivo, una
prima e una dopo la richiesta esterna Prestazioni. Per il
confronto in tabella, Prestazioni è richiesto e confermato
dal medesimo client NVML dentro il processo di prova. Tre
riprese per gesto e pausa per sessione.

| Misura | Adattivo, 6 riprese | Prestazioni confermato, 3 riprese |
| --- | ---: | ---: |
| Rotazione dopo 2 s, massimo fra frame | 87,29 ms (P3/P5) | 20,89 ms (P2) |
| Zoom dopo 2 s, massimo fra frame | 44,69 ms (P3) | 21,62 ms (P2) |
| Rotazione dopo 5 s, massimo fra frame | 163,13 ms (P8) | 20,97 ms (P2) |
| Zoom dopo 5 s, massimo fra frame | 147,93 ms (P8) / 242,00 ms (P5) | 19,82 ms (P2) |
| Rotazione continua, P95 delle sessioni | 18,17–18,52 ms | 18,76 ms |
| Zoom continuo, P95 delle sessioni | 18,28–18,48 ms | 18,63 ms |

Tutte e sei le rotazioni Adattivo dopo 5 s partono da P8
a 300 / 405 MHz e il terzo segnale Qt arriva 139,87–163,13
ms dopo il secondo. Nelle riprese peggiori la preparazione
CPU resta sotto 5 ms e l’attesa dopo il rendering sotto
6 ms. I timestamp GPU completati nei frame successivi
arrivano a circa 154 ms. Con Prestazioni confermato tutte
le dodici riprese partono da P2 a 945 / 6.801 MHz. Le
prove con la richiesta da un altro processo hanno
registrato gli stessi clock e tempi simili, anche quando
il lettore dentro ForgeCAD ha riportato modalità 0.

I tempi fra frame sono intervalli fra i segnali Qt ed
escludono la pausa. La sonda legge NVML prima dell’inoltro
dell’input e aggiunge alcuni millisecondi al solo primo
input. Le catture con Misura coincidono byte per byte, il
fondale si ripristina alla chiusura e la scena mantiene
2.357 draw call, 11.685.567 triangoli, zero tessellazioni,
cache miss e upload statici nei frame misurati. Il banco
ha rilasciato le proprie richieste temporanee e ripristinato
PowerMizer Adattivo.

[Adattivo, prima serie](benchmarks/renderer-2026-12-05/ritorno-p8-adattivo-gl-fisico.log) ·
[Adattivo, replica](benchmarks/renderer-2026-12-05/ritorno-p8-adattivo-replica-gl-fisico.log) ·
[Prestazioni confermato](benchmarks/renderer-2026-12-05/ritorno-p8-prestazioni-stesso-processo-gl-fisico.log) ·
[Dettaglio di tutte le riprese](benchmarks/renderer-2026-12-05/ritorno-p8-riepilogo.txt).

### Confronto bgfx/Vulkan e bgfx/OpenGL nei due profili NVIDIA

Stessa Release (`2ae57caced60`) e copia congelata del 2550
(`5b3d658321f4`, 1.196 corpi, 1.200 record) su Quadro RTX 3000,
driver 620.85.02, Qt 6.12.1 e display fisico eDP 1920×1080 a 60 Hz
con KWin Wayland. Viewport 1319×933, MSAA 8× effettivo, ribbon visibile
e Misura aperto con sfocatura 12 e opacità 68%. Piattaforma ed EPP
in Prestazioni e alimentatore collegato per entrambe le modalità
PowerMizer. Ogni sessione ha tre riprese per coppia gesto e pausa.
Lo stesso client NVML dentro ForgeCAD ha applicato e confermato il
profilo e campionato P-state e clock prima del primo input di ogni
ripresa, senza interrogazioni periodiche durante la pausa.

I valori dopo pausa sono i massimi fra segnali Qt `frameSwapped`
consecutivi dopo la ripresa, escluso il tempo in attesa del primo
frame. I valori del gesto continuo sono P95 dopo i primi 350 ms.

| Misura | OpenGL Adattivo | Vulkan Adattivo | OpenGL Prestazioni | Vulkan Prestazioni |
| --- | ---: | ---: | ---: | ---: |
| Rotazione dopo 2 s | 69,58 ms (P3/P5) | 43,08 ms (P3) | 21,01 ms (P2) | 19,75 ms (P2) |
| Zoom dopo 2 s | 42,29 ms (P3) | 42,20 ms (P3) | 20,28 ms (P2) | 19,02 ms (P2) |
| Rotazione dopo 5 s | 155,43 ms (P8) | 155,60 ms (P8) | 20,81 ms (P2) | 18,98 ms (P2) |
| Zoom dopo 5 s | 146,56 ms (P8) | 95,37 ms (P5) | 23,37 ms (P2) | 19,14 ms (P2) |
| Rotazione continua, P95 | 18,10 ms | 18,80 ms | 18,00 ms | 18,77 ms |
| Zoom continuo, P95 | 18,82 ms | 17,83 ms | 18,60 ms | 18,79 ms |

In Adattivo le sei rotazioni dopo 5 s partono da 300 / 405 MHz.
Il picco arriva al secondo segnale Qt in tutte le riprese Vulkan
e al terzo o quarto in quelle OpenGL. Il primo frame arriva in
11,73–14,18 ms dall’input. Dopo 2 s, considerando solo le rotazioni
da P3, i massimi sono 46,41 ms in OpenGL (due riprese) e 43,08 ms
in Vulkan (tre riprese). In Prestazioni tutte le 24 riprese
partono da P2, a 945 / 6.801 MHz.

Una seconda sessione Vulkan in Adattivo ha riprodotto il picco
in rotazione da P8, con 154,99 ms di massimo su due riprese e
100,34 ms nella ripresa da P5. Tutti e sei gli zoom Vulkan dopo
5 s sono partiti da P5, a 300 / 810 MHz, con massimi da 94,64 a
95,80 ms. I tre zoom OpenGL in Adattivo sono partiti da P8,
a 300 / 405 MHz. Per lo zoom dopo 5 s manca un confronto a
parità di P-state in Adattivo.

I 2.357 draw call e gli 11.685.567 triangoli sono identici e i
contatori di tessellazione, cache miss e upload statici restano
a zero nei frame misurati. L’intervallo fra immagine pronta e
segnale Qt è al massimo 6,16 ms nelle quattro serie principali
e 8,53 ms nella replica. Le immagini del fondale con Misura
coincidono byte per byte fra profili per ciascun backend e il
fondale torna identico dopo la chiusura del pannello. A banco
terminato PowerMizer è tornato in Adattivo e la Quadro è tornata
in P8 a 300 / 405 MHz. Il profilo piattaforma è rimasto
Prestazioni e le richieste temporanee sono state rilasciate.

[Tempi e P-state per ripresa](benchmarks/renderer-2026-12-05/p8-confronto-riepilogo.txt) ·
[Log del banco](benchmarks/renderer-2026-12-05/p8-confronto-profilo.log) ·
[Misura su OpenGL](benchmarks/renderer-2026-12-05/p8-confronto-opengl-adattivo-fisico.png.ui.png) ·
[Misura su Vulkan](benchmarks/renderer-2026-12-05/p8-confronto-vulkan-adattivo-fisico.png.ui.png).


### Verifica preliminare per l’integrazione bgfx e Metal

Il confronto sul 2550 consente di mantenere bgfx/Vulkan come scelta esplicita
su Linux Wayland, tramite `FORGECAD_RENDERER=bgfx-vulkan`. La build richiede
l’SDK bgfx con la patch per il dispositivo Vulkan di Qt. Il passaggio a
un'impostazione predefinita richiede di gestire più viewport per processo,
inclusi cambio di scheda e anteprima file. La factory bgfx attuale ammette
una sola vista alla volta.

Sul sistema Linux, `shaderc` 1.19.173 ha compilato tutti e quattro gli shader
della scena e della sfocatura per `--platform osx -p metal`. Qt espone
il dispositivo e la coda Metal e bgfx prevede l’importazione di una coda
Metal esistente. Il prototipo può riusare scene, cache delle mesh e passate
bgfx, adattando l’importazione e la sincronizzazione della texture con Qt.
La verifica svolta riguarda gli shader e la fattibilità del collegamento.
Restano aperte la build della superficie e la prova a runtime su macOS.
La tassellazione CUDA o Metal è indipendente dalla scelta del renderer.


### bgfx/Vulkan con più schede e prototipo Metal

`FORGECAD_RENDERER=bgfx-vulkan` è la scelta esplicita per la build bgfx
su Linux Wayland. OpenGL 3.3 Core resta la configurazione predefinita.
Le schede 3D della finestra condividono una sessione bgfx sul QRhi di Qt
e tengono separate le risorse della scena e della sfocatura. Il pacing
Wayland si stacca dalla scheda nascosta. La chiusura di una scheda smaltisce
i suoi framebuffer e mantiene il dispositivo finché è usato da altre schede.
Il dialogo Apri possiede un QRhi separato e rende l’anteprima tramite QRhi
Vulkan, con il percorso di lettura e cache dei documenti già previsto.

Release Linux ricompilata. Il controllo Wayland su Quadro RTX 3000 con
copie di 2550 e Parallelepipedo ha verificato il clic fra le due schede,
due viewport bgfx/Vulkan, frame distinti e MSAA 8× effettivo in entrambi.
La prova del dialogo Apri con Flacone3 e Parallelepipedo aperti ha usato
una copia con cache 3D di Parallelepipedo. Il framebuffer dell’anteprima
contiene tre corpi e 52.916 pixel che si discostano dal fondale vuoto.
Ripristino delle immagini delle schede, chiusura di una scheda con l’altra
attiva e chiusura dell’ultima verificati. L’avvio con variabile di scelta
assente ha presentato una scena con il percorso OpenGL Core.

Su macOS il prototipo `bgfx-metal` importa il dispositivo e la coda Metal
di Qt in bgfx e registra la copia della texture sulla stessa coda. Riusa la
sessione per finestra, gli shader e la composizione bgfx. CMake configura
le risorse Metal con `shaderc` e la superficie usa depth/stencil D32FS8.
Verificati su Linux i quattro shader Metal e la sintassi C++/ARC del ramo
con dichiarazioni Metal simulate. Build e presentazione native da verificare
su macOS.

[Prova cambio scheda sul 2550](benchmarks/renderer-2026-12-05/integrazione-bgfx-schede-2550.log) ·
[Prova dialogo e chiusura scheda](benchmarks/renderer-2026-12-05/integrazione-bgfx-anteprima.log) ·
[Cattura anteprima](benchmarks/renderer-2026-12-05/integrazione-bgfx-anteprima.png) ·
[Avvio OpenGL predefinito](benchmarks/renderer-2026-12-05/integrazione-bgfx-default-gl.log).


#### Disponibilità di un Mac per il collaudo

La sessione di esecuzione è Linux x86_64. Mancano Xcode e un host macOS
configurato per l’accesso remoto. La CI esistente su macOS usa Qt offscreen
e la configurazione predefinita con bgfx disattivato. Predisposta una sonda
temporanea per riconoscere bgfx/Metal nelle due schede, verificare i pixel
dell’anteprima QRhi Metal e controllare OpenGL Core in un avvio separato.
La compilazione, l’avvio e le verifiche di interfaccia su Mac sono in attesa
di un host macOS con sessione grafica. Disponibile il pacchetto SDK macOS
della [versione bgfx fissata](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).

Per l’accesso al Mac è stata predisposta una chiave SSH dedicata alla prova.
In attesa di Login remoto attivo e dell’indirizzo del Mac.

Ricevuto l’indirizzo del Mac. Il primo tentativo SSH ha raggiunto il timeout
sulla porta 22. La prova nativa resta in attesa di una connessione attiva.

Il tentativo successivo ha confermato il rifiuto della connessione sulla
porta 22, prima dell’autenticazione. Da verificare Login remoto sul Mac.

La sessione SSH condivisa ha dato accesso a macOS arm64 con sessione grafica
attiva e Qt 6.12.0. Preparata una copia isolata dei sorgenti e dei documenti.
L’archivio SDK bgfx per macOS consegna shaderc senza il bit eseguibile.
Corretto il permesso nella copia di prova e confermata la versione nativa.


#### Verifica nativa su macOS

Build Release arm64 riuscita su MacBook Air (MacBookAir10,1), macOS
27.0.1, AppleClang 21 e Qt 6.12.0. SDK bgfx.cmake v1.173.9671-623
per macOS arm64, con il bit eseguibile di shaderc ripristinato dopo
l’estrazione. Eseguibile ForgeCAD avviato con richiesta `bgfx-metal`
e una copia di Parallelepipedo.prt. La sonda grafica è stata collegata
con gli stessi oggetti compilati dell’applicazione e avviata su Cocoa.

Flacone3 e Parallelepipedo erano aperti insieme e le due schede hanno
presentato i rispettivi frame in **bgfx/Metal**, con MSAA 4× effettivo.
Nel dialogo Apri, sul dispositivo dedicato **QRhi Metal**, l’anteprima
della copia con cache 3D ha mostrato tre corpi e 211.129 pixel che
si discostano dal fondale di riferimento. Dopo Apri e dopo la chiusura
della prima scheda, il viewport del documento attivo ha presentato
un frame valido. Un avvio separato con `FORGECAD_RENDERER` assente
ha renderizzato la scena in OpenGL Core, con contesto 4.1 effettivo.

[Build macOS](benchmarks/renderer-2026-12-05/metal-macos-build.log) ·
[Avvio dell’eseguibile](benchmarks/renderer-2026-12-05/metal-macos-avvio.log) ·
[Prove di viewport e OpenGL Core](benchmarks/renderer-2026-12-05/metal-macos-smoke.log) ·
[Prima scheda](benchmarks/renderer-2026-12-05/metal-macos-flacone3.png) ·
[Seconda scheda](benchmarks/renderer-2026-12-05/metal-macos-parallelepipedo.png) ·
[Anteprima file](benchmarks/renderer-2026-12-05/metal-macos-anteprima.png).


#### Banco 2550 sul Mac con Misura

Predisposto sul Mac M1 il confronto fra bgfx/Metal e OpenGL Core con
il 2550 congelato della prova Linux (SHA256 `5b3d658321f4`),
pannello Misura, MSAA 4× e tre riprese per ciascuna pausa di 2 e 5 s.
Il confronto è stato completato sul MacBook Air M1 a **1327×935 pixel
effettivi**, con alimentatore collegato. La sessione Cocoa era sbloccata.
Misura era nella stessa posizione in entrambi i renderer, sfocatura 12 e
opacità 68%. La cattura a pannello chiuso coincide con quella iniziale
per entrambi. Ogni frame della prova contiene 11.692.859 triangoli e i
contatori di tessellazione, cache miss e upload statici restano a zero.

Il banco temporaneo usa gli oggetti Release macOS e preferenze isolate.
Il primo tentativo non raccoglieva frame durante i gesti. La variante
valida usa il ciclo eventi Cocoa, esclude gli input spontanei della
finestra di misura e richiede un aggiornamento a ogni input sintetico.
Le pause sono cronometrate senza inviare input. In entrambi i renderer,
due pause di rotazione contengono un frame residuo nei primi 122 ms.
Nelle altre pause non sono stati rilevati frame. Ogni riga dopo pausa
riporta il massimo di tre riprese. Il primo frame è misurato dall’input.
Gli intervalli successivi e il P95 continuo derivano dai segnali Qt.

| Misura | bgfx/Metal | OpenGL Core |
| --- | ---: | ---: |
| Rotazione continua, mediana / P95 | 56,6 / 60,6 ms | 97,2 / 101,2 ms |
| Zoom continuo, mediana / P95 | 57,1 / 61,5 ms | 84,0 / 100,5 ms |
| Rotazione dopo 2 s, massimo fra frame | 56,9 ms | 101,6 ms |
| Zoom dopo 2 s, massimo fra frame | 58,3 ms | 101,1 ms |
| Rotazione dopo 5 s, massimo fra frame | 57,7 ms | 123,7 ms |
| Zoom dopo 5 s, massimo fra frame | 59,7 ms | 103,7 ms |
| Rotazione dopo 5 s, massimo al primo frame | 158,3 ms | 169,2 ms |
| Zoom dopo 5 s, massimo al primo frame | 154,0 ms | 164,1 ms |

[Riepilogo per ripresa](benchmarks/renderer-2026-12-05/macos-2550-msaa4-riepilogo.txt) ·
[Segnali Metal](benchmarks/renderer-2026-12-05/macos-2550-msaa4-metal.signals.csv) ·
[Segnali OpenGL](benchmarks/renderer-2026-12-05/macos-2550-msaa4-opengl.signals.csv) ·
[Misura su Metal](benchmarks/renderer-2026-12-05/macos-2550-msaa4-metal.png) ·
[Misura su OpenGL](benchmarks/renderer-2026-12-05/macos-2550-msaa4-opengl.png).


### Avvio automatico bgfx su macOS e Linux NVIDIA

ForgeCAD sceglie il backend prima di creare la finestra principale.
Un processo separato prova l’inizializzazione della GPU, il caricamento
degli shader e il rendering nella texture che Qt compone.
La selezione automatica ricade su OpenGL se la prova fallisce.
Su Linux ibrido, PRIME da solo lasciava visibile Intel come primo adapter Qt.
L’avvio filtra i manifest NVIDIA del loader quando l’utente non ha indicato
i propri driver, poi verifica l’ID PCI del dispositivo importato da Qt.

Le build Release sono state verificate su MacBook Air M1 con Qt 6.12.0 e
su Quadro RTX 3000 con Qt 6.12.1. Senza impostare `FORGECAD_RENDERER`,
le prove grafiche hanno aperto Flacone3 e Parallelepipedo in due schede,
cambiato scheda, controllato i pixel del modello nell’anteprima **Apri**
e chiuso una scheda con l’altra ancora attiva. Ripetute su Cocoa con
Metal e MSAA 4× e su Wayland e XWayland con Vulkan e MSAA 8×.
Con il solo ICD Intel su Linux il viewport è partito in OpenGL Core.
La scelta esplicita di OpenGL ha disegnato il modello su entrambi i sistemi.

La configurazione CMake senza SDK bgfx è riuscita; con l’SDK per Mac,
CMake ha preparato uno shaderc eseguibile mentre l’originale è rimasto
senza permesso di esecuzione. [Configurazione della build](../README.it.md#renderer-del-viewport).

Una sessione dell’eseguibile Release sul 2550, con il display Wayland
e Misura aperto, ha riportato dal footer `bgfx Vulkan | Quadro RTX 3000`
senza flag PRIME o scelta manuale dell’ICD. MSAA 8×, 1.200 record e
456 frame registrati durante zoom, rotazione e riprese da 2 e 5 secondi.
Il confronto dei pixel dopo la chiusura del pannello non ha rilevato residui.

#### Avvio di MacOsCad dal Dock

Il collegamento nel Dock punta a `/Applications/MacOsCad.app`, che
contiene una copia dell’eseguibile. Aggiornata quella copia con la
Release arm64 verificata, conservando il binario precedente in
`~/Library/Application Support/ForgeCAD/Backups`.
L’apertura tramite LaunchServices, senza forzare il renderer,
ha registrato `bgfx Metal | Apple M1 | texture GPU condivisa`.
Il processo del bundle carica il driver AGX Metal.

### Memoria e ritorno al 2550 con due schede

La scheda **Memoria** del pannello Prestazioni mostra le dimensioni logiche
dei buffer mesh e delle texture di scena, sfocatura e composizione della
scheda. Legge anche le allocazioni Metal e il limite consigliato, oppure
l’uso e il budget dei heap Vulkan locali, se esposti dal driver.
Le letture del dispositivo hanno portata diversa dalle stime della scheda.
[Contatori Metal](https://developer.apple.com/documentation/metal/device-inspection) ·
[Budget Vulkan](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_memory_budget.html).

Prova Release con il 2550 congelato (SHA256 `5b3d658321f4`, 1.200 record)
nella prima scheda e Parallelepipedo.prt nella seconda. La scheda Memoria
è stata aperta per verificare la visualizzazione, poi nascosta durante i
cambi. Cinque ritorni per pausa, dal clic su 2550 al primo nuovo segnale
Qt di presentazione del suo viewport. La pausa inizia quando è attiva la
seconda scheda. Usate le risoluzioni e le impostazioni MSAA native della
prova su ciascun computer.

| Backend | Viewport e MSAA | Pausa 2 s, mediana (min–max) | Pausa 5 s, mediana (min–max) |
| --- | --- | ---: | ---: |
| Metal, Apple M1, Cocoa | 1.334 × 1.534 px, 4× | 160,3 (158,3–164,3) ms | 155,7 (150,2–164,9) ms |
| Vulkan, Quadro RTX 3000, Wayland | 692 × 763 px, 8× | 62,9 (23,6–66,9) ms | 65,3 (30,5–67,0) ms |

| Misura | Metal | Vulkan |
| --- | ---: | ---: |
| Buffer del 2550 a scheda attiva e nascosta | 1,629 GiB | 1,628 GiB |
| Texture del 2550 a scheda nascosta, stima | 118,1 MiB | 39,3 MiB |
| GPU in uso con due schede | 1,989 GiB | 2,064 GiB |
| Limite consigliato Metal / budget locale Vulkan | 11,840 GiB | 5,653 GiB |
| GPU in uso dopo la chiusura della seconda scheda | 1,876 GiB | 2,057 GiB |

Sul Mac il footprint di processo era 4,17 GiB con la seconda scheda
attiva. Su Linux, RSS 2,22 GiB con due schede, picco fino alla misura
2,27 GiB e swap zero. Le due letture del processo usano metriche del
sistema operativo diverse. Le cifre Metal si riferiscono a memoria
unificata, quindi footprint e allocazioni Metal possono sovrapporsi.
I buffer del 2550 sono rimasti allocati a scheda nascosta e dopo i
ritorni su entrambe le piattaforme.

Aggiornato l’eseguibile di MacOsCad.app con la build della prova e
ricontrollata la sonda Metal sul binario installato. Il precedente è
conservato in `~/Library/Application Support/ForgeCAD/Backups`.


### Parità delle sovrimpressioni di schizzo e del viewport

I punti di modifica, gli estremi e i punti medi delle linee, le maniglie
tangenti, le guide e i nodi delle spline erano disegnati nella sola
passata OpenGL diretta. Ora sono nelle annotazioni 2D condivise con
bgfx, insieme ai pettini di curvatura, ai contorni topologici e alle
sezioni segnalate quando la guida di un loft non le intercetta.
La selezione da schizzo evidenzia col mouse il piano selezionabile,
anche visto di taglio. Il clic crea o riusa l’intersezione associativa
ai fini dei vincoli. L’hover lascia intatto lo schizzo e la scelta
delle entità locali conserva la priorità.

Il frame GPU RHI contiene ora anche i tratteggi delle costruzioni e
degli assi di simmetria, le guide dei poli, le punte degli assi nelle
rispettive passate e il contorno della regione nella prova volumetrica.
OpenGL e RHI condividono la generazione dei trattini. Il ritaglio in
coordinate schermo limita il costo quando si ingrandisce una guida
che attraversa soltanto in parte il viewport.

Il test mirato, collegato agli oggetti Release, ha verificato pixel di
nodi, maniglie, estremi, punti medi, pettine, sezione di loft e contorno
topologico, l’hover e il clic sul piano XZ visto di taglio, e le passate
RHI di trattini, frecce e regione volumetrica. Prove native completate
su bgfx/Metal (macOS, Apple M1), bgfx/Vulkan e bgfx/OpenGL (Linux Wayland)
e OpenGL diretto (Linux Wayland). Aggiornati l’eseguibile Linux e
l’app MacOsCad nel Dock. Verificata la sonda Metal sul binario installato.


#### Specchio e vincolo Simmetrico con un piano visto di taglio

In uno schizzo XY di prova, con il piano XZ visto di taglio, il passaggio
del mouse evidenzia il piano e il clic importa come riferimento
associativo la sua intersezione Y=0. Il pannello Specchio propone
questa retta quando è selezionata insieme all’entità da copiare.
La prova Vulkan aveva riprodotto un’anteprima errata cambiando retta:
l’esclusione del segmento usato come asse poteva precedere il suo
aggiornamento. Anteprima e conferma ora ricevono insieme i parametri
della retta e il relativo segmento da escludere.

Sulla Release bgfx/Metal (Apple M1) e bgfx/Vulkan (Quadro RTX 3000,
Wayland), la prova interattiva ha cambiato retta e riselezionato XZ,
verificato la sola copia in anteprima e premuto **Conferma** nel
pannello Specchio. Il segmento da (−16, 9) a (12, 23) mm è rimasto
intatto e la copia va da (−16, −9) a (12, −23) mm. In un secondo schizzo,
il pulsante **Simmetrico** nel pannello Vincoli ha allineato una coppia
inizialmente asimmetrica sullo stesso piano, con errore inferiore a
1 µm. In entrambi i casi sono stati ricontrollati la geometria e il
riferimento associativo uscendo e rientrando nello schizzo.

### Anteprime di Estrusione e Rivoluzione durante il ridimensionamento

Su Wayland, la Quadro RTX 3000 con driver NVIDIA 620.85.02 andava in crash
nella compilazione della prima pipeline di profondità dell’anteprima.
La traccia di `vkCreateGraphicsPipelines` mostra la maschera colore azzerata
e la scrittura della profondità attiva. Il caso si riproduce invocando
l’anteprima sul viewport anche senza aprire il pannello funzione.

bgfx/Vulkan usa ora shader SPIR-V dedicati per le passate di profondità
e stencil. Queste passate applicano la proiezione e il ritaglio della
scena e lasciano le scritture colore disattivate. Il programma di
illuminazione, la composizione del vetro e i widget dei pannelli conservano
la configurazione precedente.

Con MSAA 8× effettivo, i comandi Estrusione e Rivoluzione avviati dallo
schizzo hanno mantenuto la stessa anteprima GPU durante otto
ridimensionamenti ciascuno. Vincoli è rimasto a fianco del comando quando
c’era spazio ed è riapparso allargando la finestra. Entrambe le conferme
hanno creato il solido B-rep. La validazione Khronos delle API e della
sincronizzazione ha segnalato zero errori. La verifica sui pixel ha
confermato ritaglio, occlusione e attivazione della campitura di sezione. I CTest dei pannelli e della selezione dei raccordi sono passati.

### Anteprima di una rivoluzione aperta con spline

Il 9 dicembre, con l’unione automatica attiva, una rivoluzione aperta a
360° su spline cubica produceva una lamina valida alla conferma. La
copia di recupero ha riprodotto il blocco dell’anteprima. La tassellazione
normale della lamina impiegava circa 4 ms. L’anteprima della fusione
usava invece la scatola dell’unico vertice topologico per scegliere
la deflessione e restava oltre 15 s nel controllo dei contorni
pizzicati. La traccia GDB è stata acquisita su una copia di prova.
Il processo originale è rimasto aperto.

La costruzione e la conferma registrano la lamina come corpo autonomo.
L’anteprima prepara la mesh completa con la griglia U/V e mantiene
visibili i solidi candidati alla fusione. Per le patch con una scatola
dei vertici degenere, la scala può usare anche le curve dei bordi.
Il controllo dei contorni pizzicati verifica l’annullamento durante
la scansione. La build Linux Release ha prodotto 1.811 triangoli in
4,4 ms sulla copia di recupero, con zero operandi di unione.
Anche il percorso locale chiamato direttamente sulla stessa faccia
ha impiegato circa 4,5 ms. Una tassellazione con deflessione forzata
a 10⁻¹² mm ha recepito l’annullamento dopo il ritardo di prova di
2 s. In Qt offscreen sono passati il riuso dell’anteprima (inclusi
unione automatica e sottrazione manuale su una lamina), la storia di
Rivoluzione, le maniglie e le prestazioni dell’anteprima.

### bgfx/Direct3D 11 su Windows

Le schede 3D e il dialogo **Apri** condividono il dispositivo Direct3D 11
di bgfx. Qt compone il fotogramma letto dal framebuffer e gestisce ribbon
e pannelli.
bgfx applica la sfocatura nel viewport.

Per una build Windows x64 usare Visual Studio 2022 o clang-cl con il Windows
SDK, Qt 6, zlib, zstd e lo
[SDK bgfx Windows 1.173.9671](https://github.com/bkaradzic/bgfx.cmake/releases/tag/v1.173.9671-623).
Impostare `bgfx_DIR` sulla cartella `lib/cmake/bgfx` dello SDK e
`FORGECAD_ENABLE_BGFX=ON`. Per compilare le verifiche di interazione,
impostare anche `FORGECAD_BUILD_VIEW_TESTS=ON`. Da una sessione Windows con
desktop, dopo la build:

```powershell
ctest --test-dir build-windows -C Release -R forgecad_bgfx_d3d11 --output-on-failure
$env:FORGECAD_RENDERER = 'bgfx-d3d11'
.\build-windows\Release\forgecad.exe
```

Il percorso dell’eseguibile sopra corrisponde al generatore Visual Studio.
La sonda controlla il rendering e la copia della texture. La prova con due
documenti controlla il ritorno alle anteprime di Estrusione e Rivoluzione,
la presenza di Vincoli, la conferma dei solidi e il riquadro di anteprima file.

La Release x64 è stata compilata con clang-cl, Windows SDK e Qt 6.12.1.
Su Wine 11.23 con DXVK 3.2 e Quadro RTX 3000, i due documenti hanno usato
bgfx/Direct3D 11. Entrambe le anteprime erano ancora visibili con Vincoli
al ritorno alla scheda e la conferma ha creato i due solidi. L’anteprima di
Apri è stata disegnata in QRhi Direct3D 11, poi le due schede bgfx hanno
ripreso a presentare i fotogrammi. Sono passati entrambi i CTest tramite
Wine/DXVK, cinque ripetizioni del test delle schede e una prova di
ridimensionamento con le anteprime attive. Il test delle schede è passato
anche su Linux con bgfx/Vulkan.

Il 5 dicembre 2026 l’utente ha confermato l’esito positivo della prova
iniziale di bgfx/Direct3D 11 su Windows negli ambienti 3D e Schizzo. Ha
segnalato limiti prestazionali nella macchina virtuale.

### Direct3D 11 sulla VM Windows 11 del 13 dicembre 2026

La Release x64 del 13 dicembre è stata ricompilata dai sorgenti locali
(base Git 2097deb con modifiche di lavoro), con clang-cl, Qt 6.12.1, bgfx
1.173.9671 e Open Image Denoise 2.5.1 CPU, senza CUDA. Il runner riusa i
file oggetto dell'app per le unità in comune. La prova è stata eseguita
nel desktop Windows della VM. DXGI ha aperto il dispositivo VirtIO
1af4:1050, driver vgpu3d 1.0.26313.18562, livello 11.0, tramite DXVK/Venus.
Con il driver VioGpuDod la stessa sonda aveva caricato il renderer software
WARP. I tempi dipendono anche dalla virtualizzazione e dal driver.

La compilazione ha richiesto gli include espliciti di QWidget nei sorgenti
di avvio e del viewport e la lettura delle lampade a LOD zero nel ciclo HLSL.
La prima prova mostrava un'anteprima nera e ombre assenti. Nel codice
Direct3D compilato le costanti globali erano lette da registri aggiuntivi
del buffer che il renderer non popolava. La macro CONST di bgfx le rende
costanti di compilazione. I buffer di materiali, integratore e filtro
richiedono rispettivamente 13, 29 e 3 registri, come previsto.

Lo ZIP di prova contiene Avvia-Direct3D11.cmd. Verifica-Direct3D11.cmd e
Verifica-Rendering.cmd hanno completato le prove con codice 0, inclusi
cambio scheda, anteprime, materiali, ombre, tre potenze di luce, prisma,
caustiche, ray tracing, path tracing, confronto GPU/ibrido e OIDN.
La calibrazione sul piano ha dato uno scarto assoluto inferiore all'1%.
Non è stata eseguita una regressione completa di tutte le funzioni CAD.

Benchmark-12.cmd e Benchmark-48.cmd ripetono la scena descritta in
[Prestazioni di Abbe e caustiche](#prestazioni-di-abbe-e-caustiche).
Le mediane sono in millisecondi. Le impronte RGBA sono stabili nelle
ripetizioni di ciascuna configurazione e distinte fra le 16 configurazioni.

| Abbe | Caustiche | Path 12 | Ray 12 | Path 48 | Ray 48 |
| --- | --- | ---: | ---: | ---: | ---: |
| 0 | 0% | 143 | 201 | 358 | 571 |
| 50 | 0% | 362 | 783 | 1140 | 2854 |
| 0 | 100% | 197 | 275 | 415 | 639 |
| 50 | 100% | 527 | 1035 | 1370 | 3479 |

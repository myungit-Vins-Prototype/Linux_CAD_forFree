# Priorità 13 · Memoria temporanea del tassellatore

Sul 2550, tre cicli Alta → Bassa per processo. Tempo totale 114,19 → 114,35 s, picco RSS 4022,7 → 3906,2 MiB, RSS al ritorno 532,2 → 502,1 MiB. Crescite dei vettori di raffinamento −76,0%, capacità cumulata −20,8%. Su sei cicli consecutivi il picco scende di 54,6 MiB, il tempo aumenta dell’1,6% e la RAM al ritorno resta variabile. Linux 279/279. 3/3 prove supplementari Vulkan completate.

Il picco del processo è sceso in entrambe le coppie, di 121,6 e 111,5 MiB. La CPU cumulata diminuisce del 2,3%. I tempi totali cambiano di −0,78 e +1,10 s, quindi queste prove non dimostrano un'accelerazione complessiva. La memoria al ritorno in Bassa è più variabile del picco. Il massimo tra i sei ritorni scende da 579,5 a 566,9 MiB. Lo spazio libero nelle arene aumenta in mediana di circa 107 MiB a heap occupato sostanzialmente invariato.

## Confronto sul 2550

Due confronti a ordine invertito. Prima e dopo nella prima coppia, dopo e prima nella seconda. Ciascun processo apre una sola volta la copia di 2550 e alterna tre volte Alta e Bassa nella stessa vista. Nessuna chiusura del modello, svuotamento diagnostico o riavvio tra i cicli. La base include la priorità 12 e la stessa sonda multiciclo. Le prove esplorative e quelle con contatori aggiuntivi sono escluse.

| Misura | Prima | Dopo | Differenza | Variazione |
|---|---:|---:|---:|---:|
| Tre cicli con caricamento e controlli, s | 114,19 | 114,35 | 0,16 | 0,1% |
| CPU cumulata del processo, s | 1356,67 | 1326,13 | −30,54 | −2,3% |
| Calcolo Alta, ms | 32636,0 | 32196,0 | −440,0 | −1,3% |
| Calcolo Bassa, ms | 1301,0 | 1280,5 | −20,5 | −1,6% |
| Picco RSS del processo, MiB | 4022,7 | 3906,2 | −116,6 | −2,9% |
| Picco RSS campionato per ciclo, MiB | 3962,4 | 3894,7 | −67,7 | −1,7% |
| RSS iniziale in Bassa, MiB | 498,6 | 499,3 | 0,7 | 0,1% |
| RSS a fine calcolo in Alta, MiB | 3421,9 | 3401,3 | −20,6 | −0,6% |
| RSS al ritorno in Bassa, MiB | 532,2 | 502,1 | −30,1 | −5,7% |
| RSS al terzo ritorno in Bassa, MiB | 555,1 | 534,6 | −20,4 | −3,7% |
| Heap occupato in Bassa, MiB | 379,4 | 379,3 | −0,0 | −0,0% |
| Heap libero nelle arene in Bassa, MiB | 983,5 | 1090,4 | 106,9 | 10,9% |

Mediane su due processi per versione per totale, CPU, massimo del processo, stato iniziale e terzo ritorno. Per le altre righe, mediane su sei cicli per versione. I tre valori di ogni cella qui sotto seguono l'ordine dei cicli. L'RSS è in MiB.

| Coppia | Alta, ms | Bassa, ms | Picco campionato | Ritorno in Bassa | Totale, s | Picco processo |
|---|---:|---:|---:|---:|---:|---:|
| 1 prima | 33487 / 32786 / 33143 | 1267 / 1281 / 1315 | 3873,8 / 3883,1 / 4012,7 | 522,1 / 507,0 / 542,3 | 116,22 | 4030,4 |
| 1 dopo | 32243 / 32149 / 33786 | 1280 / 1303 / 1271 | 3899,2 / 3877,0 / 3863,6 | 470,8 / 486,2 / 502,4 | 115,44 | 3908,8 |
| 2 prima | 32486 / 31736 / 31142 | 1312 / 1333 / 1290 | 3982,8 / 3992,3 / 3942,0 | 579,5 / 474,6 / 567,8 | 112,16 | 4015,1 |
| 2 dopo | 32329 / 31844 / 31988 | 1281 / 1292 / 1250 | 3904,7 / 3897,0 / 3892,4 | 501,9 / 518,2 / 566,9 | 113,26 | 3903,6 |

GNU time misura il processo e il suo massimo RSS. La CPU somma utente e sistema su tutti i thread. Il profilo della vista cronometra la ricostruzione delle mesh di 1.191 corpi, escluso il calcolo delle firme. Il campionatore esterno legge `/proc` ogni 25 ms circa e può perdere picchi brevi. Il contatore RSS campionato e il massimo del kernel hanno granularità differenti e possono differire leggermente anche nello stesso istante. L'RSS agli stati fissi viene da `smaps_rollup`, l'heap da `mallinfo2`. Le pagine libere delle arene possono essere già state restituite al sistema. La loro dimensione va tenuta distinta dalla memoria residente.

Linux Release, GCC 16.2.1, Xeon W-10885M, 8 core e 16 thread, circa 31 GiB di RAM. Vista fuori schermo, senza rendering né misura VRAM. Il comando è `forgecad_view_tests --mesh-memory-benchmark file.prt --mesh-cycles 3` con `QT_QPA_PLATFORM=offscreen` e `FORGECAD_PROFILE=1`. Il valore predefinito resta un ciclo.

## Controllo su sei cicli consecutivi

Seconda prova con sei salite e sei discese nella stessa vista. Un processo per versione, prima quella aggiornata, poi la base. Questa prova resta separata dalle mediane sopra riportate.

| Versione | Totale, s | CPU, s | Picco RSS, MiB | Inizio, MiB | RSS dopo ciascun ritorno in Bassa, MiB |
|---|---:|---:|---:|---:|---|
| Prima | 210,14 | 2562,87 | 4049,2 | 489,7 | 521,7 / 586,7 / 580,4 / 507,9 / 483,0 / 543,4 |
| Dopo | 213,59 | 2496,99 | 3994,5 | 499,8 | 497,3 / 524,3 / 549,6 / 630,4 / 563,8 / 503,0 |

Il picco del processo scende di 54,6 MiB e il tempo CPU del 2,6%. Il tempo trascorso aumenta di 3,45 s (+1,6%). In Bassa la mediana dei sei ritorni passa da 532,6 a 537,0 MiB e il massimo da 586,7 a 630,4 MiB. Il vantaggio sulla RAM al ritorno osservato nelle serie brevi non si ripete in modo uniforme.

Nella versione aggiornata l'RSS in Bassa aumenta fino a 630,4 MiB al quarto ritorno e torna a 503,0 MiB al sesto, circa 3,1 MiB sopra il valore iniziale. L'heap occupato rimane a 379,3 MiB arrotondati e le pagine dedicate sono a zero dopo ogni discesa. Nello stesso intervallo le arene libere passano da 1.291,8 a 1.017,9 MiB. Il comportamento è compatibile con variazioni di residenza delle pagine dell'allocatore. Sei cicli non consentono di escludere problemi su sessioni più lunghe.

## Come viene scelta la memoria da conservare

Lo studio nello ZIP, `ForgeCAD_studio_rappresentazioni_adattive.md`, §§ 1 e 6, propone di scegliere in base alla dimensione locale e alla possibilità di riuso e di verificare picco e parallelismo. Le soglie seguenti derivano dalle prove locali.

- In `kernel/fk_tessellate.cpp` un solo vettore raccoglie i lati da valutare e quelli rinviati. La compattazione avviene sul posto prima dell'ordinamento deterministico. Restano invariati precisione, tolleranze e criteri geometrici.
- In `kernel/fk_refinement_scratch.h` sette vettori di lavoro possono conservare capacità tra facce seriali dello stesso corpo. Il contenuto e i marcatori vengono azzerati. Un errore, il superamento del limite o la fine del corpo liberano le risorse. Le facce parallele usano spazio privato. Sul thread resta solo la quota, ripristinata all'uscita.
- In `forgeCad2026_viewport_document.cpp` il piano adattivo in salita assegna per worker il minimo fra 512 KiB e RAM disponibile divisa per 2.048 e per il numero di worker. Con 16 worker si trattengono al massimo 8 MiB complessivi tra facce. Questo limite lascia libera la singola faccia di usare la memoria necessaria. Con disponibilità ignota, fuori dai lotti adattivi e in discesa il riuso è disattivato.
- Quando i canali pubblicati in salita raggiungono il budget del lotto, pari al minimo fra 1.536 MiB e un sesto della RAM disponibile, il parallelismo solo esterno scende al massimo a tre quarti dei thread, con soglia minima di due e senza alzare limiti preesistenti. Si preservano le riserve interne sulle facce. Sul 2550 il lotto da 175 corpi passa da 16 a 12 worker. Resta invariato il piano dell'ultimo lotto con due corpi a parallelismo interno.

Una misura esplorativa senza riuso ha rilevato 28.691 passaggi fra facce seriali in Alta. Il 90,38% rientra in 512 KiB. Salire a 4 MiB coprirebbe il 98,76% ma consentirebbe di trattenere otto volte più memoria. La singola osservazione massima è circa 25,4 MiB.

## Verifiche separate

Su un passaggio ad Alta con contatori, per le stesse 30.456 chiamate al raffinamento, le crescite dei vettori osservati scendono da 1.360.800 a 326.798. La somma delle nuove capacità a ogni crescita passa da 23.471.468.832 a 18.578.558.648 byte. La misura riguarda code, marcatori, candidati e campioni, inclusi i risultati. Non equivale alla RAM simultaneamente occupata né al totale delle allocazioni del processo.

- In tutti i cicli le mesh hanno 114.164.773 triangoli e 3.029.585.200 byte in Alta, 2.416.629 triangoli e 72.417.318 byte in Bassa. Al ritorno le pagine dedicate vive risultano sempre a zero. La sonda in `tests/test_mesh_memory.h` verifica l'identità delle B-rep e la firma di vertici, normali e riferimenti alle facce in Bassa.
- Confronto separato delle firme per corpo in Alta e Bassa su 2550, Astina, Scatola e Piastra. Identici anche i dati binari su 30 casi di kernel con parametri UV, facce selezionate, variazioni di tolleranza e parallelismo.
- Ricompilati ForgeCAD, anteprima ribbon e test. Linux, 203 test applicativi superati tramite CTest, uno aggiunto su Wayland dopo il salto in modalità senza schermo, 74 del kernel e un eseguibile OCCT con 617/617 casi. Durante l'esecuzione concorrente il test dei profili di raccordo ha superato i 60 s. Ripetuto da solo con lo stesso limite, è passato in 34,62 s. 3/3 prove supplementari Vulkan completate.
- In `kernel/tests/test_tessellate.cpp` nuova prova sulle quote, rilascio, isolamento e ripristino, più controlli di equivalenza in serie e parallelo. 14/14 anche con ASan, rilevamento perdite e UBSan, e 14/14 con TSan. Mappa aggiornata e controllata. MinGW ha compilato gli oggetti per il tassellatore e la prova di memoria nativa. Restano da verificare la build completa e le misure native su Windows e macOS.

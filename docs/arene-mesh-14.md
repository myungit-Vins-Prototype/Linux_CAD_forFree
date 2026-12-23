# Priorità 14 · Frammentazione delle arene e restituzione della RAM

Due coppie di processi sul 2550 con sei cicli Alta → Bassa per processo. Mediane del tempo totale 204,86 → 203,94 s, del picco RSS 4017,7 → 4011,1 MiB e della RAM al ritorno 540,2 → 557,1 MiB. Al sesto ritorno la mediana scende di 79,0 MiB. Su tutti i ritorni aumenta di 16,8 MiB. Il picco cambia poco e la riduzione della frammentazione resta da dimostrare. Linux 279/279. 3/3 prove supplementari Vulkan completate.

Il gestore è attivo. Sul 2550 riduce il budget della parte finale della salita, portando i lotti da sette a otto in ciascuno dei dodici cicli aggiornati. Il picco del processo scende di 33,7 MiB nella prima coppia e sale di 20,6 MiB nella seconda. Il tempo totale cambia di −2,46 e +0,62 s. Le due coppie non bastano per concludere che il nuovo piano sia più veloce o che riduca stabilmente il picco.

Il sesto ritorno è migliorato in entrambe le coppie. Sui dodici ritorni per versione, però, la RAM residente mediana aumenta del 3,1%, mentre il massimo passa da 613,0 a 590,9 MiB. L'heap occupato rimane intorno a 379,3 MiB. Le arene in Bassa hanno in mediana circa 65,3 MiB liberi in più. Questo dato include anche pagine non residenti e non quantifica da solo la frammentazione. Le misure mostrano la restituzione di pagine durante la salita ma non una riduzione generale della dispersione delle allocazioni.

Il massimo campionato cade sempre nell'ultimo lotto. Prima dell'ultimo lotto il picco mediano per ciclo scende da 3.789,0 a 3.753,3 MiB. Nell'ultimo lotto passa da 3.919,3 a 3.923,0 MiB. È qui che rimane il margine di intervento sul picco complessivo.

## Confronto sul 2550

Base locale della priorità 13, stesso eseguibile di prova della sessione precedente verificato tramite SHA-256. Prima coppia con la base seguita dalla versione 14, seconda in ordine inverso. Ogni processo apre una sola volta la copia del 2550, effettua sei salite e sei discese nella stessa vista e controlla ogni ritorno alla qualità iniziale. Nessuno svuotamento diagnostico tra i cicli. Una sessione interrotta all'inizio del quarto ciclo è stata esclusa e ripetuta integralmente. La compilazione, i test, le prove esplorative e le sonde aggiuntive sono stati tenuti separati dalle misure temporizzate.

| Misura | Prima | Dopo | Differenza | Variazione |
|---|---:|---:|---:|---:|
| Sei cicli con caricamento e controlli, s | 204,86 | 203,94 | −0,92 | −0,4% |
| CPU cumulata del processo, s | 2362,14 | 2356,54 | −5,61 | −0,2% |
| Calcolo Alta, ms | 30590,5 | 29638,5 | −952,0 | −3,1% |
| Calcolo Bassa, ms | 1276,0 | 1261,0 | −15,0 | −1,2% |
| Picco RSS del processo, MiB | 4017,7 | 4011,1 | −6,6 | −0,2% |
| Picco RSS campionato per ciclo, MiB | 3919,3 | 3923,0 | 3,7 | 0,1% |
| RSS iniziale in Bassa, MiB | 501,4 | 501,9 | 0,5 | 0,1% |
| RSS a fine calcolo in Alta, MiB | 3448,6 | 3418,3 | −30,3 | −0,9% |
| RSS al ritorno in Bassa, MiB | 540,2 | 557,1 | 16,8 | 3,1% |
| RSS al sesto ritorno in Bassa, MiB | 599,3 | 520,3 | −79,0 | −13,2% |
| Heap occupato in Bassa, MiB | 379,3 | 379,3 | −0,0 | −0,0% |
| Heap libero nelle arene in Bassa, MiB | 1076,5 | 1141,8 | 65,3 | 6,1% |

Mediane su due processi per versione per totale, CPU, massimo del processo, stato iniziale e sesto ritorno. Per le altre righe, mediane su dodici cicli per versione. Il numero di processi limita la precisione del confronto. Le differenze sono calcolate prima dell'arrotondamento.

| Coppia | RSS inizio, MiB | RSS dopo i sei ritorni in Bassa, MiB | Totale, s | CPU, s | Picco RSS, MiB |
|---|---:|---:|---:|---:|---:|
| 1 prima | 503,1 | 492,6 / 553,4 / 519,2 / 525,8 / 541,8 / 613,0 | 211,39 | 2391,4 | 4012,2 |
| 1 dopo | 502,5 | 487,1 / 532,7 / 564,8 / 514,0 / 578,1 / 520,4 | 208,93 | 2396,7 | 3978,5 |
| 2 dopo | 501,2 | 590,9 / 559,4 / 554,7 / 560,0 / 579,8 / 520,3 | 198,94 | 2316,4 | 4043,7 |
| 2 prima | 499,7 | 538,6 / 512,2 / 532,1 / 570,7 / 546,2 / 585,7 | 198,32 | 2332,9 | 4023,2 |

GNU time misura il processo e il suo massimo RSS. La CPU somma utente e sistema su tutti i thread. Il profilo della vista cronometra la ricostruzione delle mesh di 1.191 corpi, escluso il calcolo delle firme. Il campionatore esterno legge `/proc` ogni 25 ms circa e può perdere picchi brevi. L'RSS agli stati fissi viene da `smaps_rollup`, l'heap da `mallinfo2`. Le pagine libere delle arene possono essere già state restituite al sistema. La loro dimensione va tenuta distinta dalla memoria residente.

Linux Release, GCC 16.2.1, Xeon W-10885M, 8 core e 16 thread, circa 31 GiB di RAM. Vista fuori schermo, senza rendering né misura VRAM. Il comando è `forgecad_view_tests --mesh-memory-benchmark file.prt --mesh-cycles 6` con `QT_QPA_PLATFORM=offscreen` e `FORGECAD_PROFILE=1`.

## Decisione adattiva

Lo studio nello ZIP, `ForgeCAD_studio_rappresentazioni_adattive.md`, §§ 1 e 6, propone di scegliere in base al costo locale, misurando memoria e parallelismo. Le soglie seguenti sono scelte implementative della priorità 14. Restano invariati l'allocatore globale del processo, la geometria, la precisione e il formato dei file.

- In `cad_mesh_heap.h` il piano dura una transizione. In salita, dopo la conclusione dei worker, considera i byte dei canali appena pubblicati. Il primo intervallo è 256 MiB. Dopo un recupero di almeno 128 MiB di RSS scende a 128 MiB. Se il calo è inferiore a 16 MiB sale a 512 MiB. Negli altri casi torna a 256 MiB. Con RAM disponibile nota sotto 1 GiB la verifica parte da 16 MiB. L'ultimo lotto mantiene il limite di 64 MiB in condizioni ordinarie.
- In `cad_memory.cpp` il rilascio intermedio può essere evitato quando le arene segnalano meno di 32 MiB liberi. Le misure mancanti non bloccano il rilascio. Se manca l'RSS il piano ripristina le soglie iniziali. Le osservazioni riguardano il processo intero e sono indizi di pressione e frammentazione, senza un censimento dei singoli blocchi.
- Dopo un calo RSS di almeno 256 MiB e con almeno un terzo delle arene libero quando misurabile, il piano dimezza il limite dei prossimi lotti se è già stato pubblicato almeno un budget completo e il limite è di almeno 512 MiB. Esce da questa modalità sotto 64 MiB recuperati o sotto un quarto libero. In `cad_mesh_batch.h` rimane garantito l'avanzamento anche per un singolo corpo oltre budget. In `forgeCad2026_viewport_document.cpp` gli assiemi mantengono i confini di condivisione delle copie FBR4.
- In `forgeCad2026_viewport.cpp` la discesa continua a chiedere il rilascio oltre 64 MiB di riduzione. Tra 16 e 64 MiB interviene anche sotto pressione o se almeno 128 MiB e un terzo delle arene sono liberi. La soglia di pulizia della cache grafica resta invariata.
- Linux con glibc 2.33 o successiva legge le arene con `mallinfo2`, macOS usa le statistiche della zona predefinita. Windows usa la variazione del working set senza enumerare gli heap. Le richieste native restano `malloc_trim`, `malloc_zone_pressure_relief` e `HeapOptimizeResources`. Il recupero dipende dall'allocatore. Nessun dato vivo è spostato direttamente.

## Diagnostica e prove escluse dalle mediane

Con la versione di riferimento la prima salita strumentata ha restituito fra 375 e 923 MiB di RSS a ogni richiesta, con un costo di circa 8–14 ms. La sonda separata sulla versione aggiornata ha misurato 8 richieste in salita con variazioni da 366,1 a 646,8 MiB. I cali dei singoli lotti non si sommano come risparmio di picco. Le stesse pagine possono essere riutilizzate più volte.

Le prove `prova-0`, `prova-1` e `prova-3` hanno confrontato il comportamento originale e due copie esplicite dei dati in Bassa, prima i metadati e poi anche i canali. Entrambe le copie sono state escluse perché il recupero è rimasto variabile. Le prove `p-lotti-4` e `p-lotti-2` hanno ridotto il limite dei lotti finali rispettivamente a un quarto e a metà, con un intervallo sperimentale di rilascio di 96 MiB. In un ciclo ciascuna, un quarto ha richiesto 43,29 s e 3.826,2 MiB contro 42,22 s e 3.843,4 MiB a metà. È stata scelta la seconda variante con intervallo di rilascio adattivo.

## Controlli

- In tutti i cicli le mesh hanno 114.164.773 triangoli e 3.029.585.200 byte in Alta, 2.416.629 triangoli e 72.417.318 byte in Bassa. Al ritorno le pagine dedicate vive risultano sempre a zero. La sonda verifica l'identità delle B-rep e la firma di vertici, normali e riferimenti alle facce in Bassa.
- Firme per corpo confrontate con la priorità 13 su 2550, Astina, Scatola e Piastra. Coincidono anche gli indici e le normali in Alta.
- Ricompilati ForgeCAD, anteprima ribbon e test. Linux, 203 test applicativi superati tramite CTest, uno su Wayland dopo il salto senza schermo, 74 del kernel e un eseguibile OCCT con 617/617 casi. 3/3 prove supplementari Vulkan completate. Il test dei profili di raccordo è passato al primo tentativo in 54,39 s entro il limite di 60 s.
- In `tests/test_native_memory.cpp` controlli di pressione, isteresi, dati assenti o incoerenti, rilascio finale e corpo oltre budget. Prove native della memoria anche con ASan, rilevamento perdite e UBSan, e con TSan. Mappa aggiornata e controllata. MinGW ha compilato gli oggetti per il gestore e la prova di memoria nativa. Restano da verificare la build completa e le misure native su Windows e macOS.

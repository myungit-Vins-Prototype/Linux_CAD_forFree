# ForgeCAD · Soglia adattiva delle allocazioni mesh

20 dicembre 2026 · Confronto con la versione locale a soglia fissa di 128 KiB sul ramo main, già modificata rispetto a 5fba53e. La patch è incrementale rispetto allo stato di lavoro iniziale.

## Come viene scelta la memoria

Lo studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP mostra che due carichi con 384 facce possono richiedere strategie opposte. Le sezioni 4–6 suggeriscono di misurare costo di preparazione, riuso effettivo e memoria prima di cambiare rappresentazione. Qui applico lo stesso criterio ai nuovi buffer delle mesh indicizzate. Le soglie numeriche sono ipotesi di lavoro introdotte per ForgeCAD e vanno verificate su altri carichi.

`cad_mesh_page_policy.h` contiene la decisione comune in C++17. `cad_memory.cpp` fornisce orologio monotono, campione di RAM al massimo ogni 500 ms, stato per processo protetto da mutex e contatori. Le chiamate di sistema per allocare e rilasciare le pagine avvengono fuori dal mutex.

| Soglia | Quando si applica | Effetto |
|---|---|---|
| 128 KiB | Avvio e condizioni ordinarie | Politica precedente. I blocchi più piccoli restano in Qt. |
| 64 KiB | RAM disponibile sotto 1 GiB oppure almeno 512 MiB già su pagine dedicate | Anche i blocchi intermedi possono essere restituiti direttamente al sistema. La pressione termina da 1,5 GiB disponibili e il regime di grandi volumi termina a 256 MiB in uso o meno. Ciascuna condizione può mantenere attiva la soglia. |
| 256 KiB | Almeno 4 GiB disponibili, nessuna pressione, riuso frequente e costo misurato sufficiente | Nella classe interessata si usa un array condiviso su heap con scrittura lineare, lasciando all’allocatore il riciclo dello spazio. |

Una misura di RAM pari a zero è sconosciuta. Conserva la pressione precedente e impedisce la promozione a 256 KiB. Fra 128 e 256 KiB, quattro classi di ampiezza 32 KiB tengono traccia di rilasci e nuove richieste entro finestre di due secondi. Servono almeno quattro abbinamenti e un costo medio di almeno 2 µs per prenotazione e rilascio. Il costo di prenotazione è una media mobile per classe. Ogni durata è limitata a 16 µs e ogni finestra registra al massimo 64 rilasci. Il costo osservato riguarda la gestione delle pagine, senza il primo accesso ai dati. Le decisioni valgono per i nuovi blocchi. Quelli pubblicati mantengono indirizzo e proprietario fino all’ultima copia.

`cad_mesh_buffer.h` usa `mmap/munmap` su Linux e macOS e `VirtualAlloc/VirtualFree` su Windows tramite lo stesso gestore. Sotto 64 KiB, per i percorsi esclusi e se il sistema rifiuta la mappatura rimane disponibile il contenitore Qt. `cad_display_vectors.h` distingue ora memoria Qt, array condiviso e pagine native. La scelta iniziale delle mesh candidate in `cad_forge.cpp` rimane legata alla qualità Alta o alla dimensione stimata di almeno 8 MiB. Il budget di caricamento GPU è indipendente da questa scelta.

## Protocollo sul 2550

Processo nuovo per ogni ciclo Bassa → Alta → Bassa. Tempo reale di tutto il processo, inclusi lettura e controlli, misurato con `/usr/bin/time`. Picco RSS espresso in MiB, convertito da KiB Linux e byte macOS. Le letture puntuali provengono dal processo. Nessun rilascio forzato dell’heap. La sonda confronta la firma dei vertici, delle normali e degli indici di faccia della mesh in Bassa prima e dopo e verifica l’identità dei corpi B-rep nel ciclo. La verifica in Alta confronta i conteggi, senza asserire identità bit per bit fra versioni.

* Linux usa Wayland, bgfx Vulkan, Quadro RTX 3000 e finestra 640 × 480. La sonda attende nuovi fotogrammi e legge i buffer bgfx. Il massimo di `nvidia-smi` ogni 100 ms include l’intera scheda. Due esecuzioni iniziali a soglia fissa e una ripetizione con lo stesso binario di riferimento sono confrontate con tre esecuzioni adattive.
* macOS usa un M1 in modalità offscreen, senza disegno né caricamento del 2550 su Metal. Ordine fissa, adattiva, adattiva, fissa. Il controllo a 128 KiB è un runner ricollegato al gestore precedente con soglia costante e contatori di politica disattivati. Le prove Metal sono separate.
* Il file Linux pesa 94.505.715 byte, SHA-256 `5b3d658321f460e826ff1e3c1415054f003ebc03325aa9e69da2a346be227791`. Quello macOS pesa 378.878.911 byte, SHA-256 `709d629c8703d5c62157c14a2b3683146f28093411a1c3362f0b5037bb0dab81`. Il confronto ha senso solo all’interno di ogni sistema. Su Windows sono stati usati carichi sintetici. Nessun modello CAD è stato trasferito fra macchine.

## Risultati sul modello

Le tabelle riportano mediane per misura. Con due campioni la mediana coincide con la loro media. Gli scarti sono calcolati prima dell’arrotondamento. Le serie brevi non permettono di attribuire con certezza le piccole variazioni al cambio di allocatore.

### Linux, Vulkan con fotogrammi reali

| Misura | Fissa | Adattiva | Differenza |
|---|---:|---:|---:|
| Ciclo completo (s) | 68,39 | 66,62 | −1,77 |
| Picco RSS (MiB) | 4.549,86 | 4.585,52 | +35,66 |
| Bassa iniziale (MiB) | 694,05 | 693,33 | −0,72 |
| Alta (MiB) | 3.962,89 | 3.951,53 | −11,36 |
| Ritorno in Bassa (MiB) | 923,23 | 910,15 | −13,08 |
| Capacità dei blocchi dedicati in Alta (MiB) | 2.353,02 | 2.392,16 | +39,14 |
| Numero di blocchi dedicati in Alta | 2.240,00 | 2.677,00 | +437,00 |
| Memoria dei dati mesh in Alta (MiB) | 2.889,24 | 2.889,24 | 0,00 |
| Buffer GPU in Alta (MiB) | 4.169,20 | 4.169,20 | 0,00 |
| Buffer GPU in Bassa (MiB) | 189,20 | 189,20 | 0,00 |
| Massimo della scheda (MiB) | 4.437,00 | 4.437,00 | 0,00 |

Su Linux il ciclo mediano dura 1,77 s in meno (−2,59%). La ripetizione del vecchio eseguibile dopo lo spegnimento della VM dura però 66,89 s, vicina ai 66,62 s della mediana adattiva. Il picco di RAM cresce di 35,66 MiB (+0,78%) e la memoria residente al ritorno diminuisce di 13,08 MiB (−1,42%). La dispersione dei valori di partenza è maggiore di questi scarti. **Questa serie non dimostra una riduzione del picco di RAM.** Il cambiamento ripetibile è il passaggio di circa 39 MiB in più su pagine restituibili al sistema. La capacità complessiva dei dati mesh e i buffer GPU restano uguali. Tutte le prove Vulkan con la scheda inizialmente a 13 MiB hanno completato il ciclo.


### macOS, CPU senza rendering

| Misura | Fissa | Adattiva | Differenza |
|---|---:|---:|---:|
| Ciclo completo (s) | 80,27 | 81,20 | +0,93 |
| Picco RSS (MiB) | 3.935,66 | 3.940,95 | +5,29 |
| Bassa iniziale (MiB) | 513,13 | 513,96 | +0,83 |
| Alta (MiB) | 3.913,83 | 3.919,11 | +5,28 |
| Ritorno in Bassa (MiB) | 1.440,28 | 1.401,77 | −38,52 |
| Capacità dei blocchi dedicati in Alta (MiB) | 2.353,09 | 2.392,24 | +39,15 |
| Numero di blocchi dedicati in Alta | 2.240,00 | 2.677,00 | +437,00 |
| Memoria dei dati mesh in Alta (MiB) | 2.889,32 | 2.889,32 | 0,00 |

Sul Mac la memoria residente dopo il ritorno diminuisce di 38,52 MiB. Il risparmio è vicino ai 39,15 MiB di dati passati alle pagine dedicate. Il costo osservato è di 0,93 s per ciclo in più e il picco aumenta di 5,29 MiB, meno della dispersione fra le singole prove a soglia fissa.

### Linux, controllo CPU

| Misura | Fissa | Adattiva | Differenza |
|---|---:|---:|---:|
| Ciclo completo (s) | 68,22 | 66,66 | −1,56 |
| Picco RSS (MiB) | 4.103,26 | 4.132,21 | +28,95 |
| Bassa iniziale (MiB) | 511,49 | 505,11 | −6,38 |
| Alta (MiB) | 3.424,62 | 3.459,53 | +34,91 |
| Ritorno in Bassa (MiB) | 540,50 | 569,07 | +28,57 |
| Capacità dei blocchi dedicati in Alta (MiB) | 2.353,02 | 2.392,16 | +39,14 |
| Numero di blocchi dedicati in Alta | 2.240,00 | 2.677,00 | +437,00 |
| Memoria dei dati mesh in Alta (MiB) | 2.889,24 | 2.889,24 | 0,00 |

Per questa verifica supplementare ho usato l’ordine fissa, adattiva, adattiva, fissa. La VM era accesa all’inizio della serie ed è stata spenta durante la prima prova adattiva. Il carico dell’host è quindi cambiato. Il picco mediano sale di 28,95 MiB e il residuo mediano di 28,57 MiB. Entrambi gli scarti sono inferiori alla dispersione fra le due prove della base. Il calo di 1,56 s ha lo stesso limite. Questa tabella documenta i cicli senza GPU e non viene sommata alla serie Vulkan.

### Tutti i cicli completati

| Prova | Secondi | Picco MiB | Alta MiB | Ritorno MiB |
|---|---:|---:|---:|---:|
| runner-prima1 | 68,39 | 4.549,86 | 3.940,55 | 1.077,36 |
| runner-prima2 | 69,34 | 4.564,82 | 3.978,88 | 886,33 |
| runner-base3 | 66,89 | 4.465,55 | 3.962,89 | 923,23 |
| runner-dopo1 | 66,62 | 4.585,52 | 3.908,78 | 910,15 |
| runner-dopo2 | 66,58 | 4.509,47 | 4.036,10 | 884,30 |
| runner-dopo3 | 66,90 | 4.587,30 | 3.951,53 | 916,75 |
| mac-prima1 | 79,66 | 3.924,28 | 3.902,41 | 1.434,19 |
| mac-prima2 | 80,88 | 3.947,05 | 3.925,25 | 1.446,38 |
| mac-dopo1 | 81,15 | 3.932,31 | 3.910,48 | 1.397,20 |
| mac-dopo2 | 81,25 | 3.949,59 | 3.927,73 | 1.406,33 |
| cpu-prima1 | 72,33 | 4.129,13 | 3.448,12 | 507,06 |
| cpu-prima2 | 64,10 | 4.077,39 | 3.401,11 | 573,93 |
| cpu-dopo1 | 68,27 | 4.167,02 | 3.471,93 | 534,50 |
| cpu-dopo2 | 65,05 | 4.097,40 | 3.447,12 | 603,64 |

Linux contiene 1.200 lavorazioni, 2.416.629 triangoli in Bassa e 114.164.773 in Alta. La copia Mac ne contiene rispettivamente 1.203, 2.414.191 e 114.165.924. I conteggi per sistema si conservano. La mesh iniziale è stata riprodotta esattamente in ogni ciclo completato e le pagine dedicate sono tornate a zero. Il contatore dei byte vivi è tornato a zero nelle prove adattive. In Alta le decisioni cumulative sulle tre soglie 64, 128 e 256 KiB sono state in mediana 2.546, 677, 18 su Linux Vulkan e 2.546, 675, 18 sul Mac. Una decisione può riguardare un blocco già rilasciato o un’allocazione su heap.

### Vulkan con la VM attiva

La scheda partiva con 707 MiB occupati rispetto ai 13 MiB delle prime misure. Con entrambe le versioni l’ultimo fotogramma in Alta è stato disegnato con 4.371.720.192 byte di buffer mesh e il massimo campionato sulla scheda è stato di 5.132 MiB. All’ultima lettura, il budget di 5.452.201.984 byte, l’uso di 4.725.473.280 byte e la riserva del 10% lasciavano circa 173,10 MiB per nuovi upload. La scena in Bassa richiede circa 189,20 MiB. Non è stato osservato il valore esatto del driver durante il rifiuto.

Il renderer ha segnalato memoria insufficiente nel ritorno in Bassa. La sonda ha restituito codice 1 per assenza del fotogramma richiesto, senza arresto anomalo del driver. Questo è avvenuto con la soglia fissa e con quella adattiva. I 71,42 e 74,28 secondi fino all’interruzione sono esclusi dalle mediane. Il problema della transizione con una scheda già occupata resta aperto. È opportuno provare un nuovo tentativo dopo il rilascio effettivo delle vecchie risorse, mantenendo la riserva di sicurezza.

## Cosa cambia nei carichi sintetici

Ogni processo esegue quattro cicli. La tabella usa la mediana dei tre cicli dopo il riscaldamento, con due processi per variante su Linux e Windows e uno sul Mac. La memoria residua è la differenza fra la memoria residente subito dopo il rilascio e quella prima del primo ciclo del processo. Su Windows la sonda usa il working set. Le misure Mac sono state raccolte durante il lavoro di compilazione. Le durate sono indicative, soprattutto fra sistemi differenti.

* Riuso ripetuto, 64 giri di 8 blocchi da 192 KiB. La promozione all’heap evita mappature ripetute e può trattenere spazio per il prossimo utilizzo.
* Volume di 608 MiB, 512 blocchi da 1 MiB seguiti da 1.024 da 96 KiB. Nella variante adattiva le 1.024 richieste intermedie diventano idonee alle pagine dedicate dopo il passaggio a 512 MiB vivi.

| Sistema | Carico | Millisecondi prima → dopo | Residuo MiB prima → dopo |
|---|---|---:|---:|
| Linux | Riuso | 47,76 → 45,92 | 0,07 → 0,19 |
| Linux | 608 MiB | 336,00 → 342,18 | 96,23 → 0,20 |
| macOS | Riuso | 87,85 → 77,96 | 0,03 → 3,06 |
| macOS | 608 MiB | 575,78 → 561,42 | 136,03 → 0,20 |
| Windows 11 VM | Riuso | 118,15 → 121,68 | 0,06 → 0,45 |
| Windows 11 VM | 608 MiB | 879,69 → 844,73 | 0,60 → 0,09 |

Il beneficio più evidente su macOS riguarda il residuo del lotto da 608 MiB. Il carico ripetuto mostra il compromesso opposto, con 3,06 MiB residui sul Mac. In Windows il riuso ha richiesto circa 3,5 ms in più ed è rimasto meno di mezzo MiB sul working set. I contatori di pagine vive tornano a zero a ogni rilascio. Il sistema operativo e l’heap possono comunque trattenere memoria residente.

## Verifiche per piattaforma

### Windows 11 e Direct3D

Il driver mostrato in Gestione dispositivi è operativo. Lo stesso programma diagnostico nella stessa VM ha dato due risultati diversi. Il servizio QEMU Guest Agent nella sessione 0 vedeva `vgpu VirtIO GPU 3D (WDDM)`, ID 1af4:1050, ma la creazione del device hardware rendeva `0x80004005` anche selezionando esplicitamente l’adattatore. In quella sessione funzionava WARP. Sul desktop interattivo, sessione 1, funzionavano sia il percorso hardware predefinito sia la selezione esplicita di VirtIO. Direct3D 11 ha restituito feature level 11.0 e un budget DXGI di 5.818.232.116 byte, circa 5,42 GiB. È un budget della VM rilevato in quel momento. La quantità di VRAM fisica dell’host non si ricava da questo dato.

Anche la prova ForgeCAD `--device` è riuscita sul desktop. Il risultato iniziale di indisponibilità riguardava il contesto di esecuzione del test. Non occorre reinstallare il driver sulla base di quel risultato. Non sono state modificate le impostazioni grafiche. Attività temporanea e programmi di prova sono stati rimossi dalla VM.

Compilazione incrociata x64 con MinGW-w64 e Qt 6.12.0. Nella VM superate le prove della politica e delle pagine su quattro thread, la cache Qt senza GPU, il budget DXGI su WARP e su VirtIO e i due carichi sintetici. Compilati anche gli oggetti Windows per cad_forge.cpp, anteprime, prova QR e runner del viewport con MinGW, senza collegare l’intera applicazione. Restano da verificare la build Windows completa con bgfx, la regressione integrale e il 2550 in Direct3D, anche su GPU fisica.

### macOS

Compilazione Apple Silicon Release con Qt 6.12.0. La prima esecuzione ha evidenziato 14 arresti in uscita. Una voce della cache di anteprima liberava la propria quota dopo la distruzione del mutex del gestore. In `forgeCad2026_feature_preview.cpp` la cache ora nasce al primo utilizzo e viene distrutta prima dei gestori. Le 14 prove sono passate alla ripetizione. In `CMakeLists.txt` il test di confronto esatto dei due percorsi QR usa la stessa regola del kernel sulla contrazione delle operazioni in virgola mobile con GCC e Clang. Nessuna tolleranza è stata allargata.

Sono state eseguite tutte le 276 prove configurate, 202 applicative e 74 del kernel, senza il confronto opzionale OCCT. Nel conteggio consolidato **274 superate, una saltata e una fallita**. Il profilo raccordi è rientrato nel limite originale di 60 s a macchina libera (28,24 s). Le tavole sono passate con una cartella di preferenze nuova, evitando il formato verticale lasciato dall’esecuzione precedente. La prova overlay saltata offscreen è passata su Cocoa. Passate anche la cache con OpenGL e le prove Metal. Il benchmark sintetico con l’app su Metal ha prodotto 168 fotogrammi in circa 3 s. CUDA TPMS resta saltato sul Mac.

`forgecad_view_tests` fallisce su `Applicatore.prt` locale, 38.338.824 byte, SHA-256 `c14912322f1546f3dbdc426bb1058f7eefed77bb5c8e0489b796866c6954d065`. Il controllo della distanza fra i punti tassellati e la superficie valutata alle rispettive coordinate UV richiede al massimo 10⁻⁵. Lo stesso errore si manifesta con il controllo a soglia fissa e dopo la ricostruzione delle 11 lavorazioni su una copia temporanea. La copia Linux pesa 8.802 byte e ha impronta diversa. L’errore è riproducibile indipendentemente dalla soglia nel confronto sul Mac. Non è stato sostituito l’esempio per ottenere un test verde.

La sonda diagnostica aggiuntiva trova esattamente **2 punti fuori tolleranza su 40.841** su due facce, senza valori non finiti. La distanza massima è 0,000038094 sulla faccia di indice 14, una B-spline. Lo stesso conteggio e lo stesso massimo risultano dalla copia rigenerata. La causa geometrica precisa è ancora aperta.

### Linux

Compilati ForgeCAD Release, anteprima ribbon e runner. Superate tutte le 279 prove distinte configurate dopo le ripetizioni. Le 204 applicative includono l’overlay saltato offscreen e superato su Wayland. Fra le 74 del kernel il profilo dei raccordi, scaduto sotto carico, è passato in 35,51 s a fronte del limite invariato di 60 s. Il runner con OCCT ha superato 615 controlli su 615, conta come una prova CTest ed è passato in 875,80 s. Controllati anche cache OpenGL, cambio scheda e materiali Vulkan. La verifica del registro CTest confronta per nome i test configurati e gli esiti JUnit per evitare duplicazioni.

`tests/test_native_memory.cpp` controlla confini, isteresi, scadenza, costi e 256 decisioni su quattro thread. `tests/test_display_mesh.h` copre le dimensioni esterne all’intervallo adattivo e il comportamento delle copie. La sonda separata, con AddressSanitizer, UndefinedBehaviorSanitizer e rilevamento delle perdite abilitati, ha superato 120 combinazioni di soglie, allocazioni fallite e compattazione, tre casi di copia su scrittura e la prova nativa concorrente.

La vista architetturale locale è stata rigenerata. Verificati 968 file, 14.396 relazioni e 470 unità di compilazione senza diagnostica, con controllo delle dipendenze in entrata e in uscita di politica, memoria, mesh, anteprime e test. Il grafo deriva dalla configurazione Linux. Le verifiche native e di compilazione degli altri sistemi sono indipendenti.

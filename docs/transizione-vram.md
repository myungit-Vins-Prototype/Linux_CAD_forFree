# ForgeCAD · Transizioni di qualità con memoria grafica limitata

20 dicembre 2026. Confronto con la copia di lavoro locale a soglia CPU adattiva, comprendente modifiche successive a 5fba53e. La gestione riguarda il percorso bgfx con Vulkan, Metal e Direct3D 11. Il percorso OpenGL classico mantiene il proprio gestore.

## Perché il ritorno in Bassa si fermava

La cache elimina i buffer della vecchia scena prima di creare quelli mancanti. Il driver può aggiornare i contatori di memoria in un momento successivo. Nella sonda Vulkan sul 2550 il renderer aveva richiesto il rilascio di 4.371.720.192 byte. Prima e dopo ciascuno dei primi tre avanzamenti della coda il driver riportava ancora 4.778.164.224 byte in uso. Dopo il quarto ne riportava 436.928.512. È un’osservazione della singola prova. Su altri dispositivi il numero di avanzamenti può cambiare.

Con la scheda già occupata la prima versione poteva quindi incontrare un margine minore dei 189,20 MiB della nuova scena e rifiutare il caricamento. La vecchia contabilità conservava il minimo delle letture. Anche un successivo aumento del margine restava inutilizzabile in quello stesso fotogramma.

## Decisioni implementate

Lo studio sulle rappresentazioni adattive nell’archivio propone di usare costo e riuso osservati per decidere quando cambiare strategia. La correzione applica quel principio alla sostituzione delle mesh. Le soglie operative derivano dalle prove su ForgeCAD.

* In `cad_bgfx_viewport.cpp` il renderer individua le geometrie riutilizzabili e ritira solo i buffer superati. Per una sostituzione di almeno 64 MiB conserva i tre avanzamenti iniziali della coda. La stessa funzione di avanzamento azzera lo staging pendente.
* In `cad_mesh_upload_budget.h` una sola istanza di `MeshUploadWindow` contabilizza le nuove richieste di un disegno. Se manca spazio per il prossimo buffer e i byte appena ritirati potrebbero coprire lo scarto, fa avanzare la coda e rilegge il budget. Il limite complessivo è di cinque tentativi supplementari, condivisi fra tutti i buffer di quel disegno. Se nessuna mesh è stata ritirata o se il deficit è maggiore del totale ritirato, il rifiuto è immediato. Il limite è sul numero di operazioni. La latenza di un singolo avanzamento dipende dal driver.
* Il nuovo margine si basa su una lettura effettiva. I byte ritirati non diventano automaticamente disponibili. Sulle GPU dedicate la riapertura del budget addebita di nuovo tutti i byte prenotati nel disegno, così da coprire i comandi ancora invisibili al driver.
* Su Metal e Direct3D a memoria unificata, raggiunti 128 MiB prenotati, il caricamento avanza prima di accettare il buffer successivo e rilegge GPU e RAM. Un singolo buffer può oltrepassare il confine del lotto. Il gestore considera visibili al massimo i byte prenotati e solo fino alla crescita netta dell’uso segnalata dal driver rispetto alla prima lettura. Il resto continua a gravare sul margine. Una lettura invariata non rinnova il credito a parità di budget. Se manca il campione della RAM il limite precedente può solo diminuire.
* Rimangono la riserva grafica pari al maggiore fra 256 MiB e il 10% del budget, il limite di metà della RAM disponibile oltre 256 MiB sulle GPU unificate e lo staging Vulkan di 24 MiB. Se il backend non fornisce alcuna misura rimane il comportamento precedente. Se lo spazio continua a mancare, il renderer scarta la scena parziale e il menu può ridurre la qualità. Nessuna opzione di simulazione entra in ForgeCAD.

## Metodo

Il riferimento Linux è l’eseguibile della precedente consegna, SHA-256 `88c298ccc9ad2394eb81863ed8530a4f7f0f888ad275a20d094b41e5bac324c8`. Su Mac il riferimento è ricompilato dagli stessi sorgenti iniziali. Entrambe le prove usano il renderer reale, una finestra di 640 × 480 e lo stesso file locale prima e dopo. Ogni esecuzione parte con un processo nuovo e attraversa Bassa → Alta → Bassa. La sonda attende nuovi fotogrammi, confronta la firma di vertici, normali e riferimenti alle facce della mesh iniziale e verifica l’identità dei corpi B-rep.

| Ambiente | File locale del 2550 | Lavorazioni | Triangoli in Alta |
|---|---:|---:|---:|
| Linux, Quadro RTX 3000, Vulkan | 94.505.715 byte | 1.200 | 114.164.773 |
| macOS, Apple M1, Metal | 378.878.911 byte | 1.203 | 114.165.924 |

Le due versioni del documento differiscono. L’impronta Linux è `5b3d658321f460e826ff1e3c1415054f003ebc03325aa9e69da2a346be227791`, quella macOS `709d629c8703d5c62157c14a2b3683146f28093411a1c3362f0b5037bb0dab81`. I confronti sono interni a ciascuna piattaforma. Nessun documento CAD ha attraversato la rete.

Durata reale e picco RSS provengono da `/usr/bin/time`. La durata include apertura e controlli. I tempi parziali Linux sono segnalati da un lettore con orologio monotono alla ricezione delle righe JSON scaricate dalla sonda. Il cambio di qualità va dall’ultimo campione della qualità precedente al primo nuovo fotogramma. Il tempo dopo l’aggiornamento della mesh misura il tratto residuo fino a quel fotogramma. Include il lavoro della finestra e la lettura delle statistiche.

Su Linux `nvidia-smi` campiona l’intera scheda ogni 100 ms. Le letture del driver associate alle singole fasi e i byte dei buffer mesh hanno un significato diverso da quel massimo. Su M1 la GPU condivide la RAM. La misura Metal è `currentAllocatedSize` ai punti di osservazione e può perdere picchi intermedi. Non va sommata alla RSS. Su una prova interrotta la durata e i massimi riguardano il tratto eseguito. Un rifiuto della sonda è distinto da un arresto anomalo del driver.

## Linux · Vulkan

### Budget limitato

Due runner diagnostici hanno abbassato il budget dichiarato al minore fra la lettura reale e 5.452.201.984 byte, valore osservato nella regressione. Il limite è esterno alla versione di produzione. La seconda coppia è partita con 594 MiB occupati sulla scheda in entrambi i casi. Le memorie nelle tabelle sono in MiB.

| Esecuzione | Esito | Durata (s) | Picco RSS | Picco scheda | Ritorno (ms) |
|---|---|---:|---:|---:|---:|
| Prima | Rifiuto in Bassa | 92,72 | 4.060,71 | 5.019,00 | — |
| Dopo | Completato | 93,05 | 3.980,33 | 5.019,00 | 2.773,58 |

In Alta i due eseguibili hanno disegnato tutti i fotogrammi. Il riferimento si è fermato dopo la ricostruzione CPU di Bassa senza produrre l’immagine. Nella variante aggiornata è bastato un avanzamento supplementare. Dei 2,774 s per tornare alla prima immagine, 0,430 s sono trascorsi dopo l’aggiornamento della mesh. Il tempo del rifiuto non costituisce una misura di un ciclo completo. La prima coppia di sviluppo ha dato lo stesso esito a 4.940 MiB di picco della scheda e un tentativo aggiuntivo. Le letture sono in `runner-capbase` e `runner-capnew`.

### Budget reale senza tetto artificiale

| Esecuzione | Esito | Durata (s) | Picco RSS | Picco scheda | Ritorno (ms) |
|---|---|---:|---:|---:|---:|
| Prima 1 | Completato | 87,74 | 4.492,38 | 5.019,00 | 2.289,47 |
| Prima 2 | Completato | 84,04 | 4.531,61 | 5.019,00 | 2.308,15 |
| Dopo 1 | Completato | 92,81 | 4.368,35 | 5.019,00 | 2.600,21 |
| Dopo 2 | Completato | 80,23 | 4.503,95 | 5.019,00 | 2.184,29 |

| Mediana Linux | Prima → dopo |
|---|---:|
| Tempo ciclo (s) | 85,89 → 86,52 |
| Picco RSS (MiB) | 4.512,00 → 4.436,15 |
| RSS in Alta (MiB) | 3.922,74 → 3.861,08 |
| RSS in Bassa al ritorno (MiB) | 967,21 → 897,27 |
| Picco scheda (MiB) | 5.019,00 → 5.019,00 |
| Cambio in Alta (ms) | 68.920,66 → 68.955,17 |
| Cambio in Bassa (ms) | 2.298,81 → 2.392,25 |
| Dopo aggiornamento mesh → fotogramma in Bassa (ms) | 346,95 → 352,15 |

La memoria dei buffer della mesh passa da 4.169,20 MiB in Alta a 189,20 MiB in Bassa. La serie è stata eseguita nell’ordine dopo, prima, prima, dopo. Durante parte delle misure erano attive la compilazione delle metriche e l’analisi architetturale a bassa priorità. I due runner aggiornati hanno lo stesso codice di caricamento GPU. La correzione separata degli input della camera è stata ricollegata durante la verifica. I tempi includono la ricostruzione CPU e il carico della macchina, quindi questi campioni brevi non consentono di stimare un’accelerazione generale.

## macOS · Metal

Il primo tentativo sulla copia Mac si è fermato già nel passaggio ad Alta. Dopo la preparazione CPU restavano circa 7.078 MiB disponibili. La metà del margine oltre la riserva dava circa 3.411 MiB per i nuovi caricamenti. I buffer di Alta richiedevano 4.169,31 MiB. L’avanzamento supplementare della sola coda non ha risolto questo caso. La sonda a lotti ha invece completato il ciclo. L’uso osservato di Metal è salito da circa 23 MiB fino a 4.280 MiB e il contatore è sceso dopo il ritiro. Per evitare il doppio conteggio le tabelle tengono separate RAM residente, allocazioni Metal e picco dell’impronta fisica del processo restituito da macOS.

| Esecuzione | Esito | Durata (s) | Picco RSS | GPU Metal osservata | Impronta fisica |
|---|---|---:|---:|---:|---:|
| Prima 1 | Rifiuto in Alta | 77,38 | 5.336,98 | 292,22 | 8.392,46 |
| Prima 2 | Completato | 81,83 | 9.514,05 | 4.280,08 | 9.766,70 |
| Dopo 1 | Completato | 82,46 | 7.853,53 | 4.280,08 | 9.123,51 |
| Dopo 2 | Completato | 80,99 | 8.884,12 | 4.280,08 | 9.091,34 |
| Dopo 3 | Completato | 79,53 | 8.853,77 | 4.280,08 | 9.076,19 |

L’unica esecuzione iniziale completata ha impiegato 81,83 s e raggiunto 9.514,05 MiB RSS, con circa 8.762 MiB disponibili dopo la preparazione CPU. Sulle tre esecuzioni completate con i lotti, la mediana è 80,99 s e il picco RSS mediano è 8.853,77 MiB. La mediana dei picchi di impronta fisica è 9.091,34 MiB. Le differenze di memoria libera impediscono di attribuire la variazione della RSS interamente al renderer. Il terzo ciclo usa l’eseguibile ricollegato dopo la correzione delle metriche.

### Ripetizione Metal a pari limite

Nelle due prove seguenti il valore della memoria di sistema disponibile è limitato al minore fra la lettura reale e i 7.421.427.712 byte del primo rifiuto. Il limite riguarda la sonda del renderer. Non vengono occupate pagine artificialmente.

| Esecuzione | Esito | Durata (s) | Picco RSS | GPU Metal osservata | Impronta fisica |
|---|---|---:|---:|---:|---:|
| Prima | Rifiuto in Alta | 82,87 | 8.449,92 | 292,22 | 8.012,73 |
| Dopo | Completato | 86,60 | 8.833,42 | 4.280,08 | 9.051,82 |

Dopo la ricostruzione CPU di Alta entrambe le sonde riportano esattamente 7.421.427.712 byte disponibili per il calcolo del limite. Il riferimento si ferma dopo 82,87 s senza disegnare Alta. Il caricamento a lotti completa l’intero ciclo in 86,60 s. Al quinto fotogramma in Bassa la memoria Metal rilevata è tornata a 291,95 MiB, la RSS a 1.435,69 MiB e il contatore dei blocchi di grandi dimensioni ancora attivi è zero. La sonda campiona Metal ai confini delle fasi. Nel caso interrotto manca il campione a caricamento ultimato, quindi i 292,22 MiB osservati prima del rifiuto non descrivono il picco durante il tentativo.

## Controlli di sicurezza e portabilità

**Spazio realmente insufficiente.** Con 32 corpi del 2550 e margine utile limitato a 16 MiB nella sonda, il ritorno automatico a Media ha mantenuto la stessa firma dell’immagine di partenza. Il menu e il viewport concordavano sulla qualità, la barra di stato mostrava l’avviso e i corpi B-rep sono rimasti invariati. Il nuovo controllo non forza il caricamento quando mancano risorse.

**Prove automatiche.** Per ciascuno dei cinque casi Vulkan locale, Metal dedicato e unificato, Direct3D dedicato e unificato, `tests/test_native_memory.cpp` verifica il rifiuto senza buffer ritirati, il ritardo di pubblicazione, il limite dei tentativi, l’assenza di doppio credito e il caso in cui nessun rilascio sarebbe sufficiente. Sui dispositivi condivisi verifica inoltre memoria confermata, contatori fermi, lettura mancante e caduta della RAM disponibile. La prova Linux ha superato anche AddressSanitizer, UndefinedBehaviorSanitizer e il controllo delle perdite.

**Windows 11.** Compilati per Windows x64 i sorgenti del viewport bgfx con il percorso D3D11 attivo e il lettore DXGI, con Qt 6.12.0 e MinGW-w64. Nella VM hanno superato la prova la logica comune, la memoria nativa su quattro thread, la lettura del budget WARP e la lettura hardware sul desktop VirtIO. La sessione del servizio restituisce ancora 0x80004005 nella creazione del device hardware. L’esecuzione interattiva tramite attività temporanea a privilegi normali ha permesso di esercitare il driver effettivo.

Una sonda D3D11 separata crea due buffer da 96 MiB, li copia e li rilascia, quindi crea e copia due buffer da 32 MiB e attende il completamento con una query Direct3D. La prima lettura del margine è limitata a 16 MiB per provocare il recupero. Su entrambi i dispositivi è bastato un tentativo. Dalla richiesta di sostituzione al completamento della copia sono trascorsi 39,179 ms su VirtIO e 92,694 ms su WARP. Queste durate sono singoli campioni sintetici. Il budget DXGI era di 5.818.232.116 byte. Il contatore di uso locale ha restituito zero anche con i buffer creati. Non è possibile dedurne il picco di VRAM.

Nelle cartelle controllate della VM non risultavano una copia del 2550 e la toolchain completa di ForgeCAD. Restano da verificare la build Windows completa con bgfx, la regressione integrale e il 2550 su Direct3D. Nessun programma è stato installato nella VM. Attività e programmi di prova temporanei sono stati rimossi.

### Ordine degli eventi e affidabilità delle misure

Durante le regressioni su M1, `forgecad_render_metrics_tests` ha riprodotto un difetto nelle metriche del viewport. La sonda ha registrato 9 fallimenti su 20, tutti con distanza temporale zero fra inizio del fotogramma e nuovo input. A parità di lettura dell’orologio il confronto precedente attribuiva lo zoom al fotogramma già iniziato. In `cad_render_metrics.cpp` il campione ricorda l’input noto all’avvio del fotogramma per risolvere la parità. Restano validi gli eventi con timestamp strettamente precedente. Il test originale invariato è passato 200 volte consecutive su Linux e altre 200 su macOS. Questa modifica riguarda i contatori di interazione. I tempi delle tabelle sono misurati dall’esterno.

## Compilazione e regressioni

| Piattaforma | Verifica | Esito consolidato |
|---|---|---|
| Linux | Release, ForgeCAD e anteprima ribbon, 204 prove applicative, 74 del kernel e confronto OCCT | 279 su 279 superate |
| macOS M1 | Release, ForgeCAD, 202 prove applicative e 74 del kernel | 274 superate, una saltata e una fallita |
| Windows 11 | Oggetti del renderer compilati per x64, prove mirate di memoria e Direct3D | Superate sul desktop, copertura parziale |

**Linux.** Il confronto OCCT comprende 615 verifiche su 615 superate. Alla prima esecuzione parallela `forgekernel_blend_profile_tests` ha superato il limite di 60 s. Ripetuto da solo ha impiegato 35,06 s con il limite originale. Sono stati provati anche overlay, riuso della cache OpenGL, spazio di lavoro e materiali con Vulkan.

**macOS.** L’overlay saltato nel contesto di CTest è stato eseguito con esito positivo su Cocoa. Passano anche la prova di riuso OpenGL e la prova interattiva Metal. CUDA non è disponibile su M1. Il confronto opzionale OCCT non era configurato. La suite `forgecad_view_tests` continua a segnalare un vertice della mesh fuori dalla superficie sul file locale `Applicatore.prt`. La verifica precedente aveva isolato due punti su 40.841, riproducibili anche a soglia fissa e dopo la rigenerazione. Si tratta di un file diverso da quello Linux. La tolleranza geometrica e il test restano invariati.

**Verifica del codice.** La mappa è stata rigenerata e sono stati controllati i collegamenti fra il viewport, la gestione del budget e i test. La patch è riferita alla copia di lavoro iniziale. I log separano le prime esecuzioni dalle ripetizioni e dalle prove con finestra nativa.

# Memoria adattiva su Linux, macOS e Windows

Verifica del 20 dicembre 2026 sulla copia di lavoro di ForgeCAD, base Git `5fba53e` più le ottimizzazioni già applicate al 2550. Il risultato più evidente riguarda il rilascio dei blocchi sul Mac. In una prova controllata con 128 MiB di dati, i contenitori della mesh hanno lasciato residenti 0,03 MiB sopra il livello iniziale con le pagine dedicate e 136,58 MiB con l’allocazione Qt. Il ciclo ripetuto ha richiesto circa 38 ms in più. Su Windows la prova di memoria è passata nella VM e il driver software ha esposto DXGI. Rimane da verificare Direct3D su GPU fisica.

## Quali ottimizzazioni sono condivise

Lo studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP del 19 dicembre riprende le [rappresentazioni compatte di Redis](https://redis.io/docs/latest/operate/oss_and_stack/management/optimization/memory-optimization/). In ForgeCAD una sola geometria esatta alimenta strutture di lavoro scelte in base a carico, riuso e memoria. Il progetto non richiede un server Redis.

| Parte | Comportamento comune |
|---|---|
| Proiezioni e raggi | Candidati locali, scansione lineare o BVH in base al carico e al budget, riuso dei classificatori nell’operazione |
| Topologia | Contorni compatti, visite senza copie, indici di adiacenza costruiti quando servono, condivisione fra revisioni nei percorsi abilitati |
| Cache | Riduzione con poca RAM e ripresa con isteresi. La stima del sistema alimenta anche i limiti di apertura e le prenotazioni del BVH |
| Mesh | Rappresentazione diretta o indicizzata, con indici a 16 o 32 bit. Le copie condividono i blocchi pubblicati fino all’ultimo riferimento |
| Assiemi | Riuso delle sorgenti e validazione delle dipendenze. Linux usa anche inode e tempi in nanosecondi, macOS e Windows usano le informazioni sui file di Qt |

Le regole sono comuni nel sorgente. Le misure e le dipendenze grafiche variano con la piattaforma. Nessuna modifica in questo intervento alle tolleranze, alla B-rep, alla genealogia o ai formati salvati.

## Modifiche

`cad_memory.cpp` e `cad_memory.h` costituiscono la libreria `forgecad_memory`. `cad_mesh_buffer.h` la usa per isolare i blocchi grandi. Il criterio esistente in `cad_display_vectors.h` permette le pagine per mesh indicizzate in Alta o con almeno 8 MiB complessivi per posizioni, normali e indici. Il singolo blocco deve raggiungere 128 KiB. I dati più piccoli usano Qt. Se la prenotazione nativa fallisce, il codice prova il vettore Qt. Le soglie derivano dalle prove Linux sul 2550 e rimangono da calibrare su altri assiemi.

| Sistema | Pagine private | Stima RAM e processo | Richiesta facoltativa di recupero |
|---|---|---|---|
| Linux | mmap anonima e munmap | MemAvailable e limite cgroup v2 leggibile, VmRSS e VmHWM | malloc_trim su glibc |
| macOS | mmap con MAP_ANON e munmap | Pagine libere e inattive da Mach, residente e picco da task_info | malloc_zone_pressure_relief |
| Windows | [VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc) e VirtualFree con MEM_RELEASE | Minimo fra disponibilità fisica, commit e spazio virtuale, working set e picco | [HeapSetInformation](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapsetinformation) sull’heap del processo |

La richiesta all’allocatore è facoltativa. Il rilascio diretto delle pagine avviene invece quando cade l’ultimo riferimento. La RAM disponibile è una stima. Zero indica misura assente, un byte rappresenta un campione esaurito, così le cache facoltative si riducono anche in quel caso.

### Limite dei caricamenti grafici

Il budget di `cad_mesh_upload_budget.h` riserva il maggiore fra 256 MiB e il 10% del limite comunicato dal dispositivo. Sottrae l’uso segnalato e tiene conto delle richieste già accodate. Con memoria unificata Metal o D3D11 e una stima RAM valida, il massimo caricabile è anche limitato a metà della RAM disponibile oltre 256 MiB. Il campione può cambiare durante un fotogramma. Il controllo riduce il rischio di esaurimento della memoria durante il caricamento.

- Su Apple Silicon `cad_bgfx_metal.mm` abbina la RAM al limite Metal e alle allocazioni del dispositivo.
- Su Windows `cad_bgfx_viewport.cpp` usa il device D3D11 della sessione bgfx. `cad_d3d11_memory.cpp` ricava l’adattatore e legge [QueryVideoMemoryInfo](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgiadapter3-queryvideomemoryinfo) sul segmento locale del nodo zero. La verifica UMA usa le opzioni del dispositivo.
- Su Linux resta il percorso Vulkan. Quando manca una misura valida del dispositivo, il limite basato sul driver non è disponibile. Anche OpenGL resta privo di questa interrogazione.
- L’ispettore delle prestazioni indica il tipo di memoria e la RAM disponibile quando condivisa. Il benchmark del gizmo legge ora la memoria del processo sulle tre piattaforme. La sonda di tassellazione conta i blocchi una sola volta e registra memoria delle pagine, disponibilità e picco.

## Misure ripetibili

Ogni prova usa due processi distinti e sei cicli per processo. Le tabelle mostrano la mediana degli ultimi cinque. La memoria residua è la differenza immediata fra la misura dopo la distruzione e quella prima del primo ciclo del processo. Include l’allocatore e gli eventuali metadati. I tempi comprendono prenotazione, scrittura e rilascio, escludendo le letture dei contatori. Le macchine avevano carichi diversi, in particolare la VM e l’host condividevano la CPU.

### Contenitori reali, 512 blocchi da 256 KiB

`mesh.cpp` usa `MeshBuffer<unsigned>` con `prepare(count, false)` per il percorso Qt e `prepare(count, true)` per le pagine. Scrive e verifica gli indici in 128 MiB utili. I valori residenti possono superare i byte utili per l’arrotondamento delle allocazioni. Il riuso dello stesso heap caldo favorisce i cicli con Qt su macOS.

| Sistema | Residuo Qt → pagine, MiB | Tempo Qt → pagine, ms |
|---|---:|---:|
| macOS M1 | 136,58 → 0,03 | 42,77 → 80,41 |
| Linux | 0,26 → 0,10 | 133,89 → 117,68 |

### Solo allocatore, 128 MiB

`ciclo.cpp` confronta malloc con il gestore nativo, tocca un byte ogni 4 KiB e controlla la scrittura finale. In tutti e tre i casi la mediana del calo di memoria residente fra pieno e rilascio delle pagine è di 128 MiB. L’heap può trattenere spazio per il riuso. Questa prova non misura la velocità di tassellazione.

| Sistema | Residuo heap → pagine, MiB | Tempo heap → pagine, ms |
|---|---:|---:|
| Windows 11 virtualizzato | 0,99 → 0,05 | 57,60 → 47,78 |
| macOS M1 | 128,53 → 0,02 | 0,44 → 9,08 |
| Linux | 0,19 → 0,07 | 39,59 → 58,18 |

Questi risultati sostengono l’uso selettivo dei blocchi. Soprattutto su macOS, rilasciare subito le pagine costa tempo quando il ciclo seguente richiede le stesse dimensioni.

## Verifiche per sistema

**macOS.** Build Release arm64 temporanea dell’app completa con Qt 6.12 e bgfx. La copia temporanea di shaderc è stata terminata dal sistema. Per rigenerare gli shader attuali è stato usato il compilatore già funzionante sul Mac, con identico SHA-256. Superate tre prove CTest su memoria nativa, cache e Metal. Sul dispositivo M1 la prova registrata ha letto 12.713.115.648 byte di limite consigliato e 8.424.603.648 byte di RAM disponibile. Il margine di caricamento risultante era 4.078.084.096 byte. Nell’app con una griglia sintetica di 64 moduli a 2.560 × 1.600 il benchmark ha completato 168 frame in circa tre secondi, a 55,96 fps e con 246.208 KiB di picco residente.

**Windows 11.** Eseguibili x64 costruiti con MinGW-w64 in una cartella temporanea Linux, trasferiti e verificati con SHA-256 nella VM. Passate le prove native di RAM e del budget software WARP. Nella sessione del Guest Agent, con adattatore VirtIO GPU 3D, D3D11CreateDevice hardware ha restituito 0x80004005. Il test hardware ha segnalato 77, cioè saltato. Con il Microsoft Basic Render Driver via WARP, DXGI ha restituito 5.818.232.116 byte di budget e il codice ha calcolato 4.720.648.192 byte disponibili per il caricamento. Prova separata Wine positiva e controllo sintattico del ramo D3D11 di bgfx con Qt Linux. Mancano la build completa con Qt Windows e una prova interattiva su GPU fisica. Il risultato della sessione di servizio non permette di giudicare il driver nella sessione desktop.

**Linux.** Ricompilate Release e anteprima ribbon. CTest applicativo con 203 superati su 204 e una prova saltata in modalità senza schermo. L’overlay è passato sul desktop Wayland. Superate anche le verifiche di cache OpenGL, cambio scheda, anteprime e materiali Vulkan.

Superate tutte e 74 le prove specifiche del kernel in questa esecuzione. Per la prova generale OCCT si conserva il precedente esito positivo. SHA-256 identici sia per l’eseguibile della prova generale sia per la libreria del kernel. Nessun file del kernel è cambiato in questa estensione.

### Modello 2550 su Linux Vulkan

Copia locale del modello con 1.196 corpi, 1.200 elementi nel contatore della sonda. Tre cicli Bassa → Alta → Bassa nello stesso tipo di viewport. Fra le tre serie coincidono i dieci campioni per qualità, conteggi, capacità logica degli array e byte delle mesh sulla GPU. La sonda conferma il mantenimento della B-rep e la riproduzione esatta della mesh iniziale. Il documento è rimasto sul computer Linux.

| Prova | Durata, s | Picco RSS, MiB | RSS finale, MiB | Picco intera scheda, MiB |
|---|---:|---:|---:|---:|
| Prima dell’estensione, protezione Vulkan già attiva | 68,72 | 4442,05 | 956,07 | 4437 |
| Dopo, VM e analisi concorrenti | 101,70 | 4543,11 | 999,52 | 5006 |
| Dopo, senza tali carichi | 67,04 | 4512,14 | 898,96 | 4437 |

Nella ripetizione a carico ridotto, rispetto alla prova precedente, il picco di RAM del processo è aumentato di circa 70 MiB, la memoria residente finale è scesa di circa 57 MiB e il picco complessivo della GPU è rimasto a 4.437 MiB. La durata è passata da 68,72 a 67,04 secondi.

In Alta si contano 114.164.773 triangoli, 2.889,24 MiB di array per la mesh e 4.169,20 MiB di buffer grafici. Dei primi, 2.353,02 MiB si trovano nei 2.240 blocchi su pagine dedicate. Tornando a Bassa restano 2.416.629 triangoli e 189,20 MiB di buffer grafici, con zero blocchi dedicati. Il picco dell’intera scheda include altri processi. La quantità di RAM residente comprende anche memoria di lavoro, librerie e driver. Le singole ripetizioni, con carichi diversi, non bastano a stimare un miglioramento percentuale.

### Riproduzione e limiti

I test `forgecad_native_memory_tests`, `forgecad_display_cache_memory_tests`, `forgecad_metal_memory_tests`, `forgecad_dxgi_memory_tests` e `forgecad_warp_memory_tests` sono registrati secondo la piattaforma. Per una compilazione configurata sono eseguibili con `ctest --test-dir forgecad-release -R 'forgecad_(native|dxgi|warp|metal|display_cache)_memory_tests' -V`. Per misurare un documento locale usare il runner `forgecad_view_tests --mesh-memory-benchmark modello.prt --gl` con il renderer appropriato. L’opzione `--memory-trim` aggiunge richieste diagnostiche di recupero.

La mappa di architettura è stata rigenerata sulla build Linux e verificata su 470 unità, 967 file e 14.389 relazioni. Le chiamate risolte riflettono la configurazione Linux. I rami Metal e DXGI vanno verificati nelle rispettive configurazioni e con le prove su dispositivo.

La prossima verifica di portabilità richiede una build completa Windows con Qt e bgfx, il test hardware e la misura del 2550 su GPU fisica Windows e su Metal. I risultati del modello su Linux non sono trasferibili automaticamente alle altre macchine.

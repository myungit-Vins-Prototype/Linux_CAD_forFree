# ForgeCAD · Priorità 10, picco temporaneo OpenGL

21 dicembre 2026 · Confronto con la 9D sul 2550

**Il picco della scheda scende da 5.258 a 2.932 MiB.** La RAM di picco del processo passa da 8.543,4 a 6.274,3 MiB. La correzione elimina un secondo caricamento di 2.476.486.724 byte in Alta dopo la lettura delle statistiche. È un risparmio misurato nel ciclo diagnostico. A parità di scena, senza interrogare la cache, i due codici mostrano lo stesso numero di riusi nel controllo su 32 fotogrammi.

## Quadro RTX 3000 con PRIME

| Mediana di tre cicli per versione | 9D | 10 | Variazione |
|---|---:|---:|---:|
| Primo fotogramma in Alta | 1,402 s | 1,241 s | −11,43% |
| Fotogrammi 2–5 in Alta | 1,577 s | 0,339 s | −78,50% |
| Cinque fotogrammi in Alta | 3,057 s | 1,599 s | −47,68% |
| Tempo totale del processo | 54,13 s | 51,14 s | −5,51% |
| CPU utente e sistema | 575,29 s | 572,11 s | −0,55% |
| Picco RSS del processo | 8.543,4 MiB | 6.274,3 MiB | −26,56% |
| RSS al quinto fotogramma in Alta | 8.342,9 MiB | 6.162,3 MiB | −26,14% |
| RSS al ritorno in Bassa | 965,1 MiB | 820,9 MiB | −14,95% |
| VRAM prima dell’avvio | 363 MiB | 363 MiB | 0,00% |
| Picco VRAM | 5.258 MiB | 2.932 MiB | −44,24% |
| VRAM al quinto fotogramma in Alta | 2.994 MiB | 2.884 MiB | −3,67% |
| VRAM al ritorno in Bassa | 485 MiB | 458 MiB | −5,57% |

Il ciclo completo comprende avvio, caricamento, tassellazione, disegno, controlli e chiusura. Per distinguere l’effetto della cache dal tempo della tassellazione considero separatamente i cinque fotogrammi successivi alla preparazione di Alta. Le differenze sul tempo di processo includono la variabilità del carico CPU.

| Ordine di esecuzione | Preparazione Alta, s | Cinque frame in Alta, s | Processo, s | Picco RSS, MiB | Picco scheda, MiB |
|---|---:|---:|---:|---:|---:|
| 9D · 1 | 36,636 | 3,057 | 54,13 | 8.577,3 | 5.258 |
| 10 · 1 | 33,699 | 1,569 | 48,52 | 6.337,1 | 2.932 |
| 9D · 2 | 38,735 | 3,087 | 56,02 | 8.543,4 | 5.258 |
| 10 · 2 | 36,109 | 1,640 | 51,44 | 6.229,6 | 2.932 |
| 9D · 3 | 36,411 | 2,875 | 53,21 | 8.472,3 | 5.258 |
| 10 · 3 | 36,049 | 1,599 | 51,14 | 6.274,3 | 2.932 |

### Intel UHD P630 su Wayland

Una coppia di controllo con la grafica integrata. I cinque fotogrammi in Alta da 4,12 a 3,80 s. L’intero processo da 55,63 a 53,98 s. Il picco RSS da 4.210,59 a 4.151,48 MiB. La singola coppia è indicativa.

## Causa verificata

Il [rapporto sulla VRAM](vram-2550.md) segnalava un picco temporaneo di OpenGL sul modello 2550. Per localizzarlo ho applicato il criterio dello studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP, sezioni 1 e 6. Ho confrontato il lavoro effettivo con quello necessario per riusare i dati e ho separato le misure di memoria dalle verifiche geometriche.

La cache riconosce una mesh dagli indirizzi di posizioni, normali e bordi. Trattiene una copia del display che condivide lo spazio dei vettori Qt con il modello. Il metodo `DisplayCache::statistics() const` attraversava due volte i bordi. Nella seconda visita il puntatore intelligente era costante, ma l’oggetto puntato consentiva ancora la scrittura. Il ciclo sui bordi poteva quindi chiedere a Qt un iteratore modificabile e separare il vettore condiviso, cambiando proprio un indirizzo della chiave. Bastava leggere le statistiche dopo il primo fotogramma per rendere irriconoscibili molte mesh al secondo.

Nel fotogramma successivo i nuovi buffer venivano caricati prima del ritiro dei precedenti a fine disegno. Il conteggio rilevato a fotogramma concluso nascondeva questa sovrapposizione. La 10 conta i byte delle linee durante la visita già in sola lettura. Distingue la memoria CPU condivisa delle basi istanziate dai byte GPU della risorsa effettivamente pronta. Chiave, invalidazione dopo una modifica reale, durata della cache e formati restano invariati. Nessun nuovo limite di VRAM o sincronizzazione forzata.

### Byte richiesti a OpenGL per fotogramma sul 2550

Due runner diagnostici esterni sommano i byte passati a OpenGL. I tempi principali provengono dai runner Release privi di questa strumentazione.

| Fase | 9D | 10 |
|---|---:|---:|
| Prima Bassa, fotogramma 1 | 60.819.146 | 60.819.146 |
| Alta, fotogramma 1 | 2.575.249.268 | 2.575.249.268 |
| Alta, fotogramma 2 | 2.476.486.724 | 0 |
| Alta, fotogrammi 3–5 | 0 | 0 |
| Ritorno a Bassa, fotogramma 1 | 60.819.146 | 60.819.146 |
| Ritorno a Bassa, fotogramma 2 | 57.520.850 | 0 |

Il costo del primo caricamento resta. Il beneficio interessa i percorsi che interrogano la cache fra due disegni, fra cui il banco di misura. Il metodo risulta chiamato dai test del ciclo di memoria e della durata dei documenti. Non ho trovato una chiamata nel normale ciclo di disegno del viewport. Il picco storico sul banco non dimostra da solo una duplicazione nella sessione interattiva ordinaria.

### Controllo indipendente della frequenza di lettura

Una mesh con un triangolo e una polilinea è già in cache. Il banco esterno esegue altri 32 fotogrammi invariati. Intel UHD P630 su Wayland e Quadro RTX 3000 su XCB danno gli stessi conteggi.

| Frequenza di lettura | Ricaricamenti 9D | Ricaricamenti 10 |
|---|---:|---:|
| Nessuna lettura | 0 | 0 |
| Ogni quattro fotogrammi | 8 | 0 |
| Ogni fotogramma | 32 | 0 |

Il nuovo test permanente fallisce sul codice 9D e passa sulla correzione. Verifica anche il mancato ritiro dei buffer riusati, la memoria dei bordi condivisi, l’esclusione di una polilinea di un solo punto e l’invalidazione dopo un cambiamento reale di un bordo.

## Perimetro e ripetibilità

- Copia del 2550 con SHA-256 `5b3d658321f460e826ff1e3c1415054f003ebc03325aa9e69da2a346be227791`. Build Release su Linux x86-64, Intel Xeon W-10885M, 31 GiB di RAM. La 9D è l’albero di lavoro locale precedente all’intervento, con le modifiche successive a bda227c ancora presenti. Ho conservato il runner prima della modifica. Dopo la compilazione ho alternato i due eseguibili sulla stessa macchina. Le prove comparative escludono la compilazione e CTest.
- Qt Wayland, viewport 640 × 480, OpenGL, cinque fotogrammi per fase. Il timer inizia prima di avviare il processo. Le durate parziali fra i campioni JSON includono la sincronizzazione della sonda e la raccolta delle statistiche. Non sono stime degli FPS interattivi. La CPU è cumulata fra i thread. La RAM è l’RSS del processo, con massimo da `getrusage` e campioni per stadio da Linux. Le pagine e la memoria dei buffer sono contatori logici distinti.
- La VRAM è l’occupazione dell’intera scheda NVIDIA, inclusi desktop e applicazioni, campionata con `nvidia-smi` ogni 25 ms circa. Un picco più breve può sfuggire. Il valore a regime è l’ultimo campione prima della registrazione del quinto fotogramma in Alta. La GPU Intel condivide la RAM. I valori NVIDIA di quel ciclo non misurano la memoria usata dalla GPU integrata.
- Nei controlli con 1.191 elementi nella cache la visualizzazione in Alta conserva 114.164.773 triangoli, 3.029.585.200 byte di mesh CPU e 2.575.249.268 byte di buffer GL. In Bassa restano 2.416.629 triangoli e 60.819.146 byte di buffer. La firma della mesh iniziale, inclusi normali e riferimenti ai triangoli, torna identica. I riferimenti alla B-rep restano invariati. Al quinto fotogramma di ritorno i byte delle pagine dedicate sono zero.

## Verifiche e limiti

Ricompilati ForgeCAD, anteprima ribbon e test in Release. Correzione in `cad_display_cache.cpp`, regressione in `tests/test_display_cache_memory.cpp` e descrizioni in `tools/generate_architecture.py`. Mappa verificata su 470 unità, 970 file e 14.415 relazioni, senza errori diagnostici.

Tutte le 279 prove registrate sono coperte su Linux. CTest ne esegue 278 e salta quella sugli uniform OpenGL nel contesto fuori schermo. L’esecuzione della stessa prova su Wayland passa. La suite del kernel con OpenCASCADE supera 615 controlli su 615. La regressione della cache è passata su Wayland Intel e XCB NVIDIA. La superficie offscreen del test con Wayland e PRIME non ha creato il contesto richiesto. Il viewport completo del 2550 ha funzionato su Wayland con PRIME.

I controlli mirati con AddressSanitizer e UndefinedBehaviorSanitizer non segnalano accessi invalidi né comportamento indefinito. Il controllo separato LeakSanitizer su Wayland segnala 183 byte in quattro allocazioni all’uscita, riprodotti anche nella 9D e in un eseguibile Qt con solo contesto e framebuffer, privo di sorgenti e librerie ForgeCAD. Il modulo esatto non è identificato. Fuori schermo senza GL non risulta quella segnalazione.

Nelle prove supplementari Vulkan sotto carico il controllo visivo del pan ha fallito a intermittenza su entrambe le versioni. Una ripetizione ha anche mancato lo spessore atteso di un bordo. In tre coppie isolate il controllo dello spazio di lavoro ha superato 3/3 tentativi sulla 9D e 3/3 sulla 10. La verifica materiali è passata. Resta da isolare la causa dell’intermittenza. Non sono stati modificati il percorso Vulkan o le soglie dei test.

Sono rimaste fuori da questa verifica le esecuzioni native macOS e Windows. Restano aperte nell’indice anche la tolleranza su Applicatore Mac, la build Windows completa, le prove Direct3D e la taratura della 9D su altri assiemi.

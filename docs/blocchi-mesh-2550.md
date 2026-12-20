# ForgeCAD · Allocazione adattiva dei grandi blocchi delle mesh sul 2550

20 dicembre 2026 · Linux Release · modello `2550_ASSIEME-ST5674-COMPLETO.prt` · SHA-256 `5b3d658321f460e826ff1e3c1415054f003ebc03325aa9e69da2a346be227791`.

Con i grandi blocchi su pagine dedicate e il rilascio dopo i lotti più pesanti, il 2550 usa **742 MiB (−17,9%) in meno a qualità massima** e **235 MiB (−31,0%) in meno al ritorno alla bassa**. Il picco transitorio scende del 2,5%. Il passaggio alla massima è più lento in tre prove su quattro, con una differenza fra mediane di 5,13 s (+9,6%). La qualità intermedia presenta un lieve aumento del picco di apertura. Le misure confrontano la build precedente già indicizzata con la build finale. Le prove intermedie sono escluse dalle mediane.

## Confronto a qualità variabile

La base è la build con le mesh già indicizzate a 16 e 32 bit. Le due versioni usano gli stessi criteri di tassellazione e lo stesso formato documento. Le impostazioni globali di glibc sono rimaste invariate.

| Misura | Prima | Dopo | Variazione |
|---|---:|---:|---:|
| RSS a qualità bassa iniziale, MiB | 502,08 | 501,61 | −0,1% |
| RSS a qualità massima, MiB | 4.150,38 | 3.408,16 | −17,9% |
| RSS al ritorno alla bassa, MiB | 756,05 | 521,46 | −31,0% |
| Picco RSS campionato nel ciclo, MiB | 4.150,76 | 4.046,57 | −2,5% |
| Passaggio alla massima, s | 53,24 | 58,37 | +9,6% |
| Ritorno alla bassa, s | 1,56 | 1,51 | −3,0% |

Quattro coppie di cicli completi, in processi indipendenti e ordine invertito. Le mediane sintetizzano un campione piccolo. I tempi delle transizioni sono intervalli fra i messaggi della sonda del runner. Includono l’acquisizione delle statistiche finali. Le misure usano Qt offscreen senza rendering. La RSS è la RAM residente del processo, in MiB da 1.048.576 byte. Il monitor campiona il picco ogni 100 ms circa. Un picco più breve potrebbe sfuggire.

| Giro | Versione | Bassa iniziale, MiB | Massima, MiB | Ritorno, MiB | Dopo trim diagnostico, MiB |
|---|---|---:|---:|---:|---:|
| 1 | prima | 501,46 | 4.186,65 | 732,12 | 732,12 |
| 1 | dopo | 500,61 | 3.408,56 | 592,38 | 592,38 |
| 2 | prima | 508,97 | 4.114,11 | 779,98 | 779,96 |
| 2 | dopo | 504,34 | 3.400,67 | 525,05 | 525,04 |
| 3 | prima | 502,69 | 4.195,94 | 847,11 | 846,96 |
| 3 | dopo | 502,61 | 3.487,73 | 517,88 | 517,70 |
| 4 | prima | 499,87 | 4.091,31 | 712,52 | 712,30 |
| 4 | dopo | 498,47 | 3.407,77 | 472,88 | 472,88 |

Il passaggio alla massima varia fra 51,64 e 69,40 s prima e fra 51,42 e 70,49 s dopo. Il carico della macchina non era controllato in laboratorio. Le misure cronometrate della build finale sono state separate da compilazioni, generazione della mappa e regressioni. I tempi delle singole transizioni sono nel file `cicli.csv`.

Il campione di ritorno alla bassa include la normale gestione della memoria di ForgeCAD e precede la chiamata diagnostica aggiuntiva a `malloc_trim`. Le firme iniziali e finali alla qualità bassa coincidono e gli oggetti B-rep restano gli stessi. La scena ha 2.416.629 triangoli alla qualità bassa e 114.164.773 alla massima. La capacità complessiva degli array è rimasta rispettivamente di 69,06 e 2.889,24 MiB. La differenza di RSS deriva da come la memoria è gestita e resa al sistema operativo. Le mappature dirette non rientrano nei contatori dell’heap di glibc, quindi il confronto principale usa la RSS.

## Decisione per singolo blocco

Lo studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP lega la scelta della rappresentazione alla dimensione effettiva del lavoro. La versione finale considera sia il carico per corpo sia la capacità dei singoli array. Le soglie sono scelte empiriche per il contesto misurato e richiedono ulteriori prove per stabilire se siano ottimali su altri modelli.

La prima variante isolava tutti gli array indicizzati da 128 KiB su Linux a qualsiasi qualità. In quattro coppie di aperture intermedie il picco mediano saliva da 844,80 a 882,54 MiB. Il blocco di canali più grande del 2550 a questa qualità vale circa 5,34 MiB. Ho quindi introdotto un limite per corpo di 8 MiB alle qualità ordinaria e bassa per lasciare questi dati sull’heap riutilizzabile. Il confronto esplorativo è riportato separatamente in `intermedia/aperture/misure.csv`.

1. Prima della conversione, `cad_forge.cpp` calcola il numero di punti e di riferimenti. `cad_display_vectors.h` conserva la scelta fra forma diretta e indici a 16 o 32 bit.
2. Alla qualità massima sono candidati tutti i corpi indicizzati, alle qualità bassa e intermedia soltanto quelli con almeno 8 MiB complessivi di posizioni, normali e indici. Nei corpi candidati `cad_mesh_buffer.h` usa il vettore Qt sotto 128 KiB. Da 128 KiB, su Linux, prova una mappatura anonima privata per il singolo array. Se il sistema rifiuta la mappatura, resta disponibile il percorso Qt. Le piattaforme diverse da Linux mantengono l’allocazione Qt.
3. Il proprietario condiviso mantiene i blocchi finché esiste una copia che li usa. L’ultima copia li restituisce con `munmap`. Una scrittura espande il solo canale modificato. Se il filtro elimina triangoli la compattazione degli indici rivaluta la dimensione.
4. Le mesh dirette, la mappa triangolo-faccia, i vettori dei bordi e le strutture temporanee del kernel mantengono i rispettivi allocatori. Il nuovo percorso non cambia la precisione della geometria né le regole di selezione.
5. Quando la qualità aumenta, il viewport somma la capacità dei nuovi canali e degli indici per le mesh già preparate che sta sostituendo. Dopo un lotto completo, se la somma ha raggiunto 256 MiB, richiede a glibc il rilascio delle pagine già libere e azzera il contatore. All’ultimo lotto la soglia è 64 MiB. Le richieste avvengono dopo la conclusione dei worker e la pubblicazione delle mesh. Il rilascio usa la funzione già disponibile in ForgeCAD, senza cambiare la configurazione dell’allocatore. Il suo effetto può interessare le pagine libere di tutte le arene del processo. Su piattaforme senza glibc questa funzione non esegue operazioni.

| Fase | Blocchi mappati | MiB mappati | MiB dei canali | Copertura |
|---|---:|---:|---:|---:|
| Bassa | 0 | 0,00 | 51,33 | 0,0% |
| Massima | 2.240 | 2.353,02 | 2.433,05 | 96,7% |
| Ritorno alla bassa | 0 | 0,00 | 51,33 | 0,0% |

La sonda dedicata conta gli indirizzi unici. I MiB mappati indicano la capacità richiesta senza arrotondamento alle pagine dell’OS. La copertura è riferita alle posizioni, alle normali e agli indici, esclusi gli altri array. Nel pacchetto, `soglie.csv` riporta la distribuzione osservata da 32 a 512 KiB. Le altre soglie sono conteggi ipotetici su quegli stessi blocchi, prima di applicare il criterio per corpo.

## Apertura e tassellazione a qualità intermedia

| Misura | Prima | Dopo | Variazione |
|---|---:|---:|---:|
| Apertura, s | 13,12 | 13,42 | +2,2% |
| Picco RSS durante la prova di apertura, MiB | 845,28 | 852,36 | +0,8% |
| Tassellazione e conversione isolate, s | 13,48 | 13,52 | +0,3% |
| Sola conversione, ms | 559,03 | 638,81 | +14,3% |
| Picco RSS prova isolata, MiB | 529,61 | 524,58 | −0,9% |

Quattro coppie alternate di aperture e quattro coppie di prove isolate. L’apertura include lettura e ricostruzione. Il suo picco di processo misurato con GNU time include anche la successiva generazione delle firme. La prova isolata usa i medesimi 1.191 corpi serializzati, in serie con parallelismo interno a ciascun corpo. Usa gli estratti delle due implementazioni di `tessellateFaces` senza acceleratore. Il suo picco è rilevato prima delle firme. I tempi delle due prove non si sommano.

L’apertura è risultata più lenta in tutte e quattro le coppie, con una differenza fra mediane di 295 ms. Il picco è aumentato di 7,08 MiB, con intervalli delle misure sovrapposti. La singola soglia della prima variante aveva fatto registrare una differenza di 37,74 MiB in un altro gruppo di prove. Il confronto non dimostra che la soglia per corpo sia l’unica causa della differenza. Nella prova isolata, la conversione richiede circa 80 ms aggiuntivi in mediana. Sul tempo totale della prova la variazione è dello 0,3%.

Su 1.200 elementi il 2550 conserva 1.196 corpi validi, 1.191 con mesh e 11.685.567 triangoli. In tutte le aperture coincidono le firme delle geometrie e delle mesh visualizzate, inclusi ordine, normali, riferimenti delle facce, bordi, etichette e trasformazioni. Gli elementi agli indici 274, 281, 288 e 295 del runner sono privi di geometria importata già nella versione di partenza. Gli originali restano invariati.

## Convalida

- Ricompilati ForgeCAD, runner e anteprima ribbon. Coperte 278 prove registrate, con l’unica prova OpenGL saltata offscreen eseguita direttamente su Wayland. La suite generale comprende 615 casi riusciti.
- I 27 test adattivi sono passati in 32 ripetizioni. Verificati 64 casi del kernel con sanitizzatori e 41 confronti di geometria e genealogia. Il controllo dei nuovi blocchi usa sonde separate con ASan, UBSan e rilevamento delle perdite.
- Il test dedicato ha contato dieci mappature riuscite e altrettanti rilasci. Con il rifiuto simulato di tutte e dieci le richieste, i controlli hanno ottenuto gli stessi valori tramite Qt. Verificate dimensioni al limite, lettura dopo il rilascio del produttore, copie concorrenti, espansione privata, riduzione e serializzazione.
- OpenGL su Wayland con framebuffer dedicato, 64 corpi del 2550 e cinque frame per ciascuna delle tre fasi di qualità, per versione. Firme coincidenti e nessun errore GL. I buffer alla massima restano a 148,42 MiB. Anche la vista Qt aggiornata ha completato 15 frame con acquisizione esplicita e rilasciato la cache. Nessuna misura della VRAM totale o della fluidità dell’intero assieme.
- Mappa aggiornata e verificata con 962 file, 14.352 relazioni e 469 unità senza diagnostica. Controllati i collegamenti in entrambi i versi e l’applicazione e il ripristino delle patch su una copia.

Le prove aggiuntive su Piastra e girante usano dodici coppie ciascuna con ricostruzione forzata e firme identiche.

| Modello | Apertura mediana prima → dopo, ms | Picco RSS mediano prima → dopo, MiB |
|---|---:|---:|
| Piastra | 190,47 → 188,00 | 96,27 → 99,41 |
| girante | 3.026,83 → 3.019,04 | 253,24 → 257,29 |

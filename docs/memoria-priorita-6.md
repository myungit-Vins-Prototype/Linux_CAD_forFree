# ForgeCAD · Priorità 6 · Gestione condivisa della RAM

Linux, Qt 6, Release, 20 dicembre 2026. Confronto sulla copia locale di `main` a partire da `5fba53e` con le priorità 1–5 già integrate. Le modifiche precedenti sono conservate.

**Con dieci viste e anteprime sintetiche pesanti**, la RAM residente mediana a regime passa da 197,19 a 127,44 MiB (-35,4%). Dopo il segnale di pressione simulata scende a 69,77 MiB, con tutte le anteprime attive ancora valide. Nelle 24 coppie per documento i tempi di apertura restano entro la variabilità, ma il picco RSS aumenta di 5,50 MiB sulla Piastra e 12,26 MiB sulla girante. Le letture di Linux attribuiscono circa 6,9 MiB in più alle pagine del runner residenti. Il resto della differenza non ha una causa isolata.

## Come decide il sistema

Lo studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP propone di valutare lavoro residuo, riuso, costo di costruzione e memoria per ogni rappresentazione, mantenendo la geometria esatta in double. Restano le soglie locali già provate. Le soglie globali seguenti sono scelte di questa implementazione, da ricalibrare su macchine e carichi diversi.

1. `kernel/fk_cache_budget.h` e `.cpp` tengono il conto dei byte per famiglia e del totale di processo. Un unico controllo sincronizzato verifica i limiti prima di ammettere i dati. Allocazioni, geometria, accessi alle strutture già pubblicate e operazioni Qt avvengono fuori dal blocco di sincronizzazione del budget.
2. In presenza di un viewport, un timer unico del processo legge ogni secondo la disponibilità stimata da `cad_memory.cpp`. Su Linux usa MemAvailable e considera il limite cgroup v2 leggibile. Su macOS usa le pagine libere e inattive. Il tetto è il minimo fra 128 MiB e un trentaduesimo della RAM disponibile oltre un margine di 64 MiB. Una disponibilità positiva fino a 64 MiB impedisce nuove prenotazioni. Zero dalla sonda indica una misura assente e conserva l’ultimo limite. Fuori dalla GUI il kernel mantiene il tetto iniziale finché il chiamante non comunica una stima e continua ad applicare i limiti propri di ogni lotto.
3. Il tetto scende subito. Per risalire occorre un incremento di almeno un quarto del valore corrente e almeno 1 MiB, oppure il ritorno al tetto massimo. Al massimo tre quarti del budget complessivo possono essere usati dalle due cache di anteprima.
4. Le prenotazioni degli indici già pubblicati restano valide fino alla fine della fase o del lotto. Un calo di disponibilità può portare temporaneamente il totale sopra il nuovo limite. Sono escluse nuove prenotazioni che superino il tetto. Il programma può tornare alla scansione o alla classificazione diretta senza modificare il risultato.
5. Le copie di anteprima vengono rimosse sul thread GUI e le griglie preparate sono protette da un proprio mutex. Dopo una riduzione sotto pressione di almeno 16 MiB nelle prenotazioni delle anteprime, il successivo evento Qt chiede a glibc di restituire pagine libere. La chiamata è fuori dai lock e non è eseguita per ogni inserimento. Senza glibc resta la liberazione degli oggetti.

| Famiglia e sorgenti | Durata e criterio di rilascio |
|---|---|
| BVH, `kernel/fk_ray_batch.cpp` | Lotti concorrenti, massimo locale predefinito 16 MiB e 64 MiB per famiglia. Il filtro automatico conserva il campionamento delle direzioni. Riduce i nodi prima di scegliere la scansione. |
| Classificatori, stessa unità | Preparazione al terzo o sesto uso. La risorsa PMR conteggia anche allocazioni transitorie. 4 MiB per lotto e 32 MiB per famiglia come massimi predefiniti. |
| Adiacenze, `kernel/fk_vertex_edges.h` e `.cpp` | Indice su corpo immutato dopo quattro scansioni. Fino a 4 MiB per contesto. Prenotazione trasferita solo a costruzione completata. |
| Anteprime preparate, `forgeCad2026_feature_preview.h` e `.cpp` | 16 MiB e 256 voci al massimo. Elimina risultati senza corpo o senza basi valide. Fra le altre voci rimuove prima quelle con il valore più basso di tempo di ricostruzione × (1 + riusi, fino a sette) diviso per byte e anzianità in accessi. |
| Anteprime locali, `forgeCad2026_viewport.h`, `.cpp` e `forgeCad2026_viewport_preview.cpp` | Massimo quattro risultati per vista e 64 MiB, condividendo il limite globale. Elimina prima il risultato usato meno di recente nella vista. La geometria attiva, i dati già consegnati e gli snapshot dei worker restano disponibili. |

**Confini del conteggio.** Il limite riguarda cinque famiglie ricostruibili. I vettori grafici sono stimati dalle capacità e possono essere condivisi da Qt. Sono esclusi i costi interni dell’allocatore, il resto degli oggetti, il grafo B-rep condiviso, le mesh attive, gli snapshot Undo/Redo, immagini e risorse GPU. L’RSS include tutte le pagine residenti del processo. Le dimensioni contabilizzate e la memoria fisica liberata possono quindi differire.

## Dieci viste e pressione simulata

Dodici coppie di processi, in ordine alternato. Ogni vista conserva una geometria attiva. In totale 480 aggiornamenti per processo, ciascuno con 180.000 posizioni e altrettante normali nuove. Cambiano le dimensioni della geometria di prova e i parametri. Il sensore della sonda restituisce 8 GiB, poi 32 MiB, infine 8 GiB. La versione precedente aveva soltanto limiti locali. Per la nuova versione la sonda richiama il segnale del timer e fa elaborare l’evento di rilascio. Il sistema operativo non è stato portato in esaurimento di RAM.

Mediane prima → dopo. Gli aggiornamenti misurano il costo dei vettori sintetici e della gestione delle anteprime. La riga di svuotamento misura soltanto il passaggio al regime di pressione. Le colonne di memoria sono campionate alla fine di ogni fase, quindi non sono picchi.

| Fase | Voci nelle viste | RSS in MiB | Heap e mmap in MiB | Tempo in ms |
|---|---:|---:|---:|---:|
| Primi 120 aggiornamenti | 40 → 23 | 197,19 → 127,44 | 166,05 → 95,62 | 81,602 → 63,398 |
| Secondi 120 | 40 → 23 | 197,19 → 127,44 | 166,05 → 95,62 | 34,205 → 34,137 |
| Svuotamento sotto pressione | 40 → 0 | 197,19 → 69,77 | 166,05 → 41,88 | 0,003 → 2,231 |
| 120 con pressione | 40 → 0 | 197,19 → 71,81 | 166,05 → 41,88 | 34,155 → 30,163 |
| 120 dopo il recupero | 40 → 23 | 197,19 → 127,45 | 166,05 → 95,62 | 34,003 → 39,313 |
| Chiusura delle viste | 0 → 0 | 28,62 → 29,02 | 0,30 → 0,30 | 5,941 → 2,554 |

A regime la cache delle anteprime locali impegna 94,87 MiB dei 96 MiB disponibili per le anteprime. Il ricambio delle copie ha un costo e riduce i risultati immediatamente riusabili. Nella fase di ripresa i 120 aggiornamenti impiegano 39,31 ms contro 34,00 ms, mentre a regime i tempi sono quasi identici. La sonda diagnostica senza restituzione esplicita mostrava che l’allocatore poteva trattenere circa 57 MiB subito dopo lo svuotamento. La soglia di 16 MiB limita il ricorso a questa operazione.

## Anteprime geometriche e sessione di durata

Quattro viewport offscreen, profili indipendenti in memoria, 600 cicli e dieci sequenze di riduzione e recupero. Il percorso di anteprima asincrono ha prodotto 2.400 volumi coerenti con le estrusioni richieste e mesh disponibili. I contatori delle cache sono scesi a zero in tutti i passaggi critici e alla chiusura. Fra il primo e il decimo blocco ordinario la mediana RSS è passata da 32,25 a 32,79 MiB. La prova copre il ciclo di vita dei dati con profili piccoli. Non misura ore di interazione o la VRAM.

Sei coppie ulteriori, richieste ripetute con geometria già disponibile. Tempi mediani in millisecondi delle sole risposte nelle prove del viewport.

| Funzione | Prima | Dopo |
|---|---:|---:|
| Estrusione | 0,0687 | 0,0487 |
| Rivoluzione | 0,0427 | 0,0408 |
| Sweep | 0,0569 | 0,0488 |
| Loft | 0,0552 | 0,0521 |

## Carico simultaneo nel kernel

Sedici lotti contemporaneamente vivi, eseguiti in sequenza sullo stesso prisma con 144 fori. Venti raggi e venti interrogazioni di adiacenza per lotto. Dodici coppie in ordine alternato. Le firme di spigoli e facce e i parametri di intersezione coincidono. I byte sono la somma dei tre tipi di acceleratori, distinti in `lotti.csv`. L’heap comprende le altre strutture del processo.

| RAM segnalata | Byte degli acceleratori | Tempo in ms | Heap e mmap in MiB |
|---|---:|---:|---:|
| 8 GiB iniziali | 1.119.680 → 1.119.680 | 19,09 → 19,01 | 2,142 → 2,139 |
| 96 MiB | 1.119.680 → 1.045.768 | 18,43 → 19,13 | 2,145 → 2,072 |
| 32 MiB | 1.119.680 → 0 | 17,76 → 27,46 | 2,145 → 1,077 |
| 8 GiB al ritorno | 1.119.680 → 1.119.680 | 17,65 → 17,58 | 2,145 → 2,142 |

A 32 MiB disponibili il kernel rinuncia a tutti e tre gli acceleratori. Il tempo varia del 54,6% rispetto alla versione precedente. Questa è la penalità misurata per preservare memoria in condizioni critiche.

## Aperture con ricostruzione forzata

Ventiquattro coppie per documento, ordine alternato, processi distinti e impostazioni temporanee. Runner ordinario Release, tempi mediani in millisecondi. L’apertura include la ricostruzione. I tempi dei raccordi sono la somma per esecuzione dei tempi delle relative lavorazioni. Il picco dell’intero processo include anche mesh e controlli delle firme. Le 96 aperture conservano le impronte dei corpi, le lavorazioni e il conteggio dei triangoli di riferimento.

| Documento | Apertura in ms | Raccordi in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra.prt | 183,11 → 181,93 | 123,00 → 122,00 | 99,54 → 105,04 |
| girante.prt | 2902,83 → 2899,43 | 2231,00 → 2231,00 | 256,05 → 268,31 |

Intervalli indicativi al 95% sulla differenza fra mediane, dopo meno prima, con 20.000 ricampionamenti delle coppie. Un intervallo che comprende zero non permette di distinguere l’effetto dalla variabilità del campione.

| Documento | Apertura in ms | Raccordi in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra | [-4,39 … 2,71] | [-2,00 … 1,00] | [2,48 … 9,98] |
| girante | [-35,19 … 11,35] | [-27,50 … 10,00] | [6,46 … 15,62] |

### Controllo dell’aumento di RSS

Nella prima serie i picchi risultavano superiori di 5,77 MiB per la Piastra e 9,72 MiB per la girante. Ho ripetuto le dodici coppie per documento invertendo l’ordine iniziale. I risultati aggregati sopra includono tutte le 24 coppie in configurazione ordinaria. Un terzo confronto diagnostico con `MALLOC_ARENA_MAX=2` riguarda solo i processi di prova. L’applicazione e il sistema conservano la configurazione originale.

| Serie | Documento | Apertura in ms | Picco RSS in MiB | Intervallo Δ RSS |
|---|---|---:|---:|---:|
| Prima serie | Piastra | 183,59 → 179,56 | 100,37 → 106,14 | [1,89 … 11,77] |
| Prima serie | girante | 2895,17 → 2903,25 | 256,05 → 265,77 | [4,10 … 15,53] |
| Seconda serie | Piastra | 181,76 → 182,92 | 98,90 → 103,64 | [1,74 … 9,47] |
| Seconda serie | girante | 2915,05 → 2879,58 | 255,30 → 268,97 | [5,87 … 18,53] |
| Due arene glibc | Piastra | 243,63 → 249,90 | 84,44 → 92,54 | [5,55 … 9,96] |
| Due arene glibc | girante | 3128,03 → 3094,16 | 203,97 → 212,77 | [5,20 … 11,47] |

In sei coppie ulteriori per documento ho campionato `/proc/PID/status` dei runner ordinari circa ogni 5 ms, senza modificare gli eseguibili. Le prime tre colonne numeriche sono le mediane riferite al campione di RSS più alto di ogni esecuzione. L’ultima riporta la mediana dei massimi di memoria anonima, anche se raggiunti in un altro istante. Il campionamento può perdere picchi brevi. Le mediane delle componenti non sono necessariamente additive.

| Documento | RSS in MiB | Anonima in MiB | Associata a file in MiB | Massimo anonimo in MiB |
|---|---:|---:|---:|---:|
| Piastra | 97,46 → 102,52 | 58,64 → 57,77 | 37,87 → 44,89 | 58,64 → 57,77 |
| girante | 260,52 → 268,89 | 223,16 → 224,00 | 37,31 → 44,96 | 223,16 → 224,00 |

Quattro coppie aggiuntive per documento hanno permesso di leggere le mappe del processo tramite `/proc/PID/smaps`. A 170 ms dalla partenza sulla Piastra la parte residente di `forgecad_view_tests` passa da 11,82 a 18,73 MiB. A 2.400 ms sulla girante passa da 12,59 a 19,52 MiB. Gli altri file mappati cambiano di meno di 0,2 MiB. Sono pagine del binario di prova caricate in RAM, in parte condivisibili e recuperabili. Il file su disco cresce di soli 28.544 byte. Questi campioni a tempo fisso spiegano una componente ripetibile del fenomeno senza stabilire il motivo della diversa residenza o spiegare tutto lo scarto fra picchi misurati in altre esecuzioni. Non è possibile estendere direttamente questa cifra al binario GUI. Ridurre le arene abbassa il picco assoluto ma rallenta le aperture e lascia una differenza fra le versioni. Per questo la configurazione di glibc rimane invariata.

Sei coppie separate per documento con sonde glibc, dopo la mesh, in MiB. `uordblks` comprende eventuali cache dei thread contabilizzate come occupate, `fordblks` le pagine libere nelle arene. La sonda non richiede restituzioni esplicite. Queste prove si sono sovrapposte alle regressioni e sono escluse dal confronto dei tempi.

| Documento | Occupata | Libera nelle arene | RSS |
|---|---:|---:|---:|
| Piastra.prt | 23,003 → 23,005 | 34,66 → 34,56 | 100,47 → 95,10 |
| girante.prt | 78,423 → 78,423 | 129,37 → 133,71 | 247,39 → 244,59 |

## Verifiche e limiti

- Ricompilati ForgeCAD, runner e anteprima ribbon. Stessa libreria verificata nelle due suite CTest. 278 prove distinte, compreso OpenGL su Wayland dopo il salto offscreen. Suite generale del kernel con 615 prove interne. Al primo passaggio parallelo, durante la rigenerazione della mappa, il caso dei profili di raccordo ha superato i 60 secondi. Isolato sulla stessa build, con il timeout originale, ha superato le 59 prove in 32,11 secondi. Il superamento del limite sotto carico rimane documentato. Impronte dei tre file esterni controllati invariate.
- `kernel/tests/test_adaptive_faces.cpp` e `tests/test_viewport.cpp` verificano limiti simultanei, concorrenza, isteresi, dati vivi, rifiuto delle nuove prenotazioni, memoria liberata e ripresa. 20 prove adattive superate 32 volte. 45 prove con AddressSanitizer e UndefinedBehaviorSanitizer sulle unità interessate, ripetute con LeakSanitizer. Identici 36 corpi e relative genealogie prima e dopo.
- Cento cicli separati hanno controllato la conservazione di una griglia riutilizzata, la validità di una copia dopo la rimozione e il rilascio alla scadenza del corpo.
- Aggiornato `tools/generate_architecture.py`. Mappa rigenerata e verificata su 469 unità di compilazione, 960 file e 14.292 relazioni, senza errori diagnostici. Controllate le relazioni da e verso i moduli interessati. Patch verificate in avanti e in ordine inverso su copia.
- Prove eseguite su Linux. Non è stato misurato l’effetto su macOS o su altri allocatori. La priorità 7 rimane uno studio separato sulla condivisione della topologia tra revisioni e sulla copia alla scrittura.

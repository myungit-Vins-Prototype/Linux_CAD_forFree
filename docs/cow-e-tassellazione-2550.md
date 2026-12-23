# ForgeCAD · Priorità 12 e ottimizzazione CPU e RAM del 2550

Su AP0730, 64 revisioni locali dopo l’estrazione dei gusci passano da 10,71 a 1,16 MiB di heap aggiuntivo. Dopo la 12, sul 2550 il ciclo completo passa da 48,38 a 42,70 s e la CPU cumulata scende dell’11,5%. La capacità cumulata dei vettori intermedi scende del 18,3%. Il picco RSS mediano cala di 37,0 MiB. Al ritorno a Bassa restano 20,4 MiB residenti in più. Superati i 279 test Linux. Una delle tre prove supplementari Vulkan ha mancato il controllo sullo spessore di un bordo.

## Prima fase · Costo della copia alla scrittura

Le frecce indicano il passaggio dalla priorità 11 alla 12. Mediane di 16 coppie in processi distinti. I lotti partono dal risultato di un’estrazione di gusci e mantengono vive tutte le revisioni.

| Prova | Tempo del lotto (ms) | Heap aggiuntivo (MiB) | Picco RSS (MiB) |
|---|---:|---:|---:|
| AP0730, 64 copie senza modifiche | 3,025 → 0,005 | 10,710 → 0,014 | 32,54 → 23,48 |
| AP0730, 64 revisioni di un vertice | 2,809 → 0,044 | 10,710 → 1,161 | 32,59 → 23,50 |
| AP0730, 64 pose rigide | 15,092 → 13,294 | 21,779 → 15,934 | 43,81 → 38,03 |
| Piastra a 256 fori, 32 revisioni di un vertice | 7,358 → 0,548 | 20,795 → 2,520 | 43,68 → 25,82 |
| AP0730, 16 nuove estrazioni senza riuso | 7,494 → 7,749 | 4,276 → 4,283 | 25,96 → 26,09 |
| Prisma semplice, 128 revisioni di un vertice | 0,120 → 0,121 | 0,395 → 0,395 | 19,56 → 19,63 |

Il costo di pubblicazione è visibile quando si estraggono i gusci senza riutilizzarli, con +3,4% sul tempo del lotto e circa 6 KiB aggiuntivi di heap. Sul prisma semplice la memoria delle revisioni rimane invariata. Le pose rigide cambiano anche spigoli e facce e riducono l’heap del 26,8%. La piastra forata con modifiche locali risparmia l’87,9%.

## Seconda fase · 2550 in Bassa → Alta → Bassa

La base è la 12 già integrata. Le mediane derivano da quattro coppie complete. Le prove preliminari, la profilazione e le sonde geometriche sono escluse.

| Misura | Prima → dopo | Variazione |
|---|---:|---:|
| Preparazione Alta (ms) | 35.532,5 → 30.116,5 | −15,2% |
| Ritorno a Bassa (ms) | 1.354,5 → 1.232,5 | −9,0% |
| Durata processo (s) | 48,38 → 42,70 | −11,7% |
| CPU cumulata (s) | 577,68 → 511,15 | −11,5% |
| Picco RSS (MiB) | 4.022,7 → 3.985,7 | −0,9% |
| RSS dopo Alta (MiB) | 3.407,9 → 3.422,4 | +0,4% |
| RSS dopo il ritorno (MiB) | 508,1 → 528,5 | +4,0% |

I tempi di Alta, Bassa, ciclo completo e CPU diminuiscono in tutte e quattro le coppie. La salita ad Alta richiede 5,42 s in meno alla mediana. Sul tempo dell’intero ciclo il risparmio è di 5,68 s. Il tempo CPU cumulato somma il lavoro dei vari thread e diminuisce di circa 66,5 s per ciclo.

**Il vantaggio sul picco di RAM è contenuto e variabile.** Il picco scende in tre coppie, con differenze da −226,8 a +52,2 MiB. La mediana dei picchi scende di 37,0 MiB. Dopo Alta la RSS mediana aumenta di 14,5 MiB. Dopo il ritorno a Bassa aumenta in tutte le coppie, di 20,4 MiB alla mediana. Si tratta di memoria ancora residente nel processo prima della chiusura.

In Bassa la capacità della mesh torna a 72.417.318 byte, le pagine dedicate e il contatore di memoria viva della politica adattiva tornano a zero in tutti gli otto cicli. La mediana dell’heap in uso dopo il ritorno passa da 379,35 a 379,34 MiB. Questi contatori non mostrano un aumento dei dati vivi della mesh. La differente residenza delle pagine dell’allocatore è una possibile spiegazione, da verificare su più transizioni consecutive nello stesso processo. In Alta si confermano 114.164.773 triangoli, 3.029.585.200 byte di mesh e 1.191 richieste elaborate in sette lotti.

### Memoria delle mesh intermedie

Una sonda separata in `cad_forge.cpp` ha contato la capacità dei vettori di punti, normali, UV e triangoli restituiti dal kernel, prima della conversione per la vista. Le due esecuzioni hanno entrambe elaborato 1.191 risultati in Alta, per 30.466 facce, 58.704.418 punti e 114.360.897 triangoli grezzi. Il filtro dei triangoli di visualizzazione lascia i 114.164.773 triangoli finali già indicati. Tutti i conteggi e le capacità diverse dagli UV coincidono confrontando i risultati indipendentemente dall’ordine di completamento dei thread.

| Capacità dei quattro vettori in Alta | Prima | Dopo |
|---|---:|---:|
| Somma dei 1.191 risultati | 7.219,24 MiB | 5.895,34 MiB |
| Mediana per risultato | 2,89 MiB | 2,36 MiB |
| Massimo per risultato | 133,65 MiB | 109,08 MiB |

La differenza cumulata di 1.388.208.224 byte (−18,3%) corrisponde alla capacità UV rilasciata al termine di ciascuna faccia. I risultati vengono prodotti e rilasciati in tempi diversi. Questa somma non rappresenta una quantità di RAM simultaneamente occupata. Nelle quattro coppie, il massimo RSS campionato per lotto ha una mediana inferiore in tutti e sette i lotti.

### Tutte le coppie

| Coppia | Alta (s) | Ciclo (s) | CPU (s) | Picco RSS (MiB) |
|---|---:|---:|---:|---:|
| 1 | 33,260 → 28,350 | 45,86 → 40,84 | 549,52 → 498,19 | 4.015,2 → 3.978,7 |
| 2 | 35,251 → 28,655 | 47,93 → 41,08 | 575,21 → 499,46 | 3.983,6 → 4.035,8 |
| 3 | 35,949 → 31,578 | 49,30 → 44,32 | 580,16 → 525,61 | 4.030,1 → 3.992,6 |
| 4 | 35,814 → 31,850 | 48,83 → 44,67 | 581,60 → 522,84 | 4.128,7 → 3.901,8 |

### Dove si concentra la RAM

Massimo RSS campionato per lotto, mediana di quattro cicli per versione. Il massimo tra queste mediane può risultare inferiore alla mediana dei picchi del processo.

| Lotto in Alta | Corpi | RSS prima → dopo (MiB) |
|---:|---:|---:|
| 1 | 178 | 1.427,1 → 1.384,5 |
| 2 | 189 | 2.084,6 → 2.015,2 |
| 3 | 168 | 2.926,5 → 2.746,8 |
| 4 | 209 | 3.087,5 → 2.978,9 |
| 5 | 231 | 3.578,0 → 3.468,2 |
| 6 | 175 | 4.017,9 → 3.972,3 |
| 7 | 41 | 3.984,0 → 3.930,2 |

### Esperimenti preliminari

Una sola esecuzione per variante, in ordine cumulativo. Sono prove di selezione e risentono della variabilità del sistema.

| Variante | Alta (s) | Intero ciclo (s) | CPU (s) | Picco RSS (MiB) |
|---|---:|---:|---:|---:|
| Base con priorità 12 | 36,923 | 49,54 | 582,63 | 4.097,8 |
| Rilascio UV e opzioni condivise | 37,694 | 50,44 | 598,43 | 3.987,0 |
| Anche campioni rinviati e ricerche sui lati | 33,500 | 46,50 | 549,40 | 3.951,0 |
| Anche aggiornamento locale delle adiacenze | 31,971 | 44,83 | 530,51 | 4.040,3 |

Nella singola prova la variante finale ha il tempo più basso. Quella immediatamente precedente ha il picco di RAM più basso. La scelta finale bilancia entrambi gli obiettivi.

## Scelte di implementazione

Lo studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP di contesto, sezioni 1, 4 e 6, valuta il lavoro realmente richiesto, il riuso e il costo delle strutture ausiliarie. La priorità 12 applica questo criterio alla durata delle revisioni. L’intervento successivo sul 2550 lo applica ai dati temporanei della tassellazione. Le due modifiche sono separabili e hanno basi di confronto diverse. Restano invariati geometria esatta in doppia precisione, tolleranze, identificatori e formato dei documenti.

### Priorità 12 · Copia alla scrittura

Il codice della priorità 7 distingue le tabelle locali ancora modificabili dalle tabelle immutabili pubblicate. Alcuni percorsi di modellazione creavano direttamente uno `shared_ptr<const Body>`. La copia di quel puntatore costava poco, ma la creazione di una nuova identità a partire dal corpo così conservato duplicava le tabelle locali. La prova passa dalla vera funzione `forgeKeepShells` prima di creare le revisioni.

Ora 12 punti in sette file usano `Kernel::publishBody`. Da 8 KiB di slot topologici in su, le revisioni condividono le sette tabelle. Al primo accesso modificabile si copia l’intera tabella interessata. Restano immutati il meccanismo per i corpi piccoli, i riferimenti di genealogia e la regola di riacquisire i riferimenti dopo una modifica. Si mantiene una sola rappresentazione geometrica esatta.

| File | Risultati pubblicati |
|---|---|
| `cad_extrude.cpp` | Gusci estratti, unioni disgiunte e combinazione di solidi |
| `cad_feature_build.cpp` | Componenti e strutture volumetriche |
| `cad_assembly_workspace.cpp` | Geometria raccolta per istanze di assieme |
| `cad_surface_poles_session.cpp` | Sorgente preparata e riusata durante la modifica dei poli |
| `cad_surface_tools.cpp` | Tre risultati di lavorazioni di superficie |
| `cad_surface_mapping.cpp` | Risultato dello sviluppo |
| `cad_solid_trim.cpp` | Risultato del taglio fra limiti |

I corpi interni temporanei della raccolta, il foglio usato come utensile di taglio e l’utensile di fine estrusione mantengono il percorso precedente. Il risultato misurato sui gusci rappresenta il costo di creare revisioni distinte. Undo e Redo possono già condividere direttamente il puntatore. Il risparmio misurato sulle tabelle non si trasferisce automaticamente all’intera cronologia.

### Profilo CPU e RAM sul 2550

Dopo la 12 ho conservato una copia del runner Release e misurato la base prima di intervenire sul tassellatore. In una seconda esecuzione separata, `perf` a 149 Hz ha raccolto 90.807 campioni dei cicli in spazio utente. Le quote stimate sono il 24,88% per il raffinamento, il 16,79% per gli scambi di diagonale, il 7,65% e il 6,11% per collegare e scollegare triangoli. In totale il 55,43%. Il primo picco RSS di circa 4 GiB coincide con il sesto dei sette lotti di preparazione in Alta. A quel punto si sommano le mesh già costruite, i temporanei e le pagine libere che l’allocatore trattiene.

Le modifiche sono circoscritte a `kernel/fk_tessellate.h`, `kernel/fk_tessellate.cpp` e al chiamante della vista in `cad_forge.cpp`.

1. La variante `tessellateForDisplay` usa le coordinate UV durante la lavorazione ma le libera al termine di ciascuna faccia. La funzione generale `tessellate` continua a restituirle. Ogni faccia legge le opzioni del lotto senza duplicare il vettore delle facce selezionate.
2. Il raffinamento riusa i vettori dei candidati tra iterazioni e salva separatamente solo i campioni rinviati. I campioni immediatamente consumati restano nel vettore del giro. Sul percorso CPU si calcolano le normali necessarie quando un punto diventa vertice. Restano disponibili le normali del valutatore accelerato quando usato.
3. I lati con un vertice appena aggiunto durante il raffinamento sono interni. Si evita la ricerca del lato nella tabella dei bordi fissi. Le cancellazioni di voci appena trovate sfruttano la posizione nota prima di qualsiasi modifica alla tabella.
4. Se le quattro incidenze esterne di uno scambio di diagonale sono presenti, si aggiornano sul posto riproducendo l’ordine dei vicini. Solo la diagonale cambia chiave. Quando manca un’incidenza prevista, resta il percorso generale. L’ordine di triangolazione, la valutazione dei punti e le regole geometriche dello scambio restano invariati.

## Metodo e limiti delle misure

Linux x86-64, Xeon W-10885M, 8 core e 16 thread, circa 31 GiB di RAM. Build CMake Release. La base di partenza è la priorità 11 locale su `bda227c`, comprensiva delle modifiche non ancora registrate in Git. Sorgente dello STEP in forma B-rep già verificata nelle prove della priorità 7. Le impronte dei modelli sono in `input.sha256`. I documenti restano fuori dal pacchetto.

**Revisioni.** Sedici coppie per caso con ordine alternato su CPU logica 4. La sonda è collegata agli oggetti reali del runner Qt delle due versioni. Ogni esecuzione parte in un nuovo processo, tiene vivi tutti i risultati e verifica che la sorgente sia identica byte per byte dopo le operazioni. Il tempo del lotto esclude la prima estrazione e i controlli finali. Le modifiche di un vertice sono revisioni indipendenti dello stesso corpo. Il caso delle 16 estrazioni misura invece anche la pubblicazione, senza successivo riuso. Heap aggiuntivo stimato da `mallinfo2` di glibc, picco RSS letto da VmHWM fino alla fine del lotto. Il riuso di pagine rende le due misure distinte.

**2550.** Copia locale in modalità fuori schermo, senza rendering. Si misurano il caricamento iniziale in Bassa, la salita ad Alta e il ritorno a Bassa. Quattro coppie di processi, alternando la prima versione e separando le prove da compilazioni, regressioni e sonde di geometria. Le durate delle mesh provengono dal viewport. GNU time restituisce tempo reale dell’intero processo, somma dei tempi CPU utente e sistema e picco RSS. I campioni per lotto provengono da /proc a circa 50 ms di intervallo. Il numero di lotto è ricostruito dal log, quindi è indicativo vicino alle transizioni. Per la RSS dopo Alta e dopo il ritorno si usano i punti di misura del runner. I valori descrivono questa macchina e il percorso CPU. La prova non misura la VRAM.

## Verifiche

- La regressione permanente in `tests/test_extrusion_history.h` copre un prisma sotto soglia e un prisma con otto fori. Controlla l’identità del risultato estratto, gli indirizzi condivisi, il distacco dei vertici, il mantenimento della condivisione delle facce e la serializzazione invariata del corpo originario. Sono passati anche i controlli di genealogia delle estrusioni e il salvataggio e la rilettura PRT.
- I test in `kernel/tests/test_tessellate.cpp` confrontano il risultato completo e la nuova variante di visualizzazione, inclusi bordi e ritorno al percorso CPU. Il confronto differenziale esterno su 30 casi con AP0730, cilindro, sfera, toro e parallelepipedo usa le due versioni del tassellatore generale. Il flusso di punti, normali, UV, connettività, bordi e identificativi produce la stessa impronta SHA-256.
- Sul 2550, le 2.386 firme di qualità, indice del corpo, conteggio dei triangoli e contenuto della mesh coincidono riga per riga. Sono identiche anche le 30 firme di Astina, Scatola e Piastra. Ho verificato la corrispondenza anche con i risultati conservati della 11. Le sonde includono gli array dei vertici e delle normali con i relativi indici, le polilinee, gli identificativi e i riferimenti per la selezione. Le due sonde della fase 2550 sono collegate alle medesime dipendenze Release.
- I 13 test mirati del tassellatore sono passati in Release, con AddressSanitizer, rilevamento perdite e UndefinedBehaviorSanitizer, e separatamente con ThreadSanitizer. Il test di memoria nativa è passato con i primi controlli. La strumentazione riguarda le unità in prova, con il resto del kernel in Release.
- MinGW-w64 ha compilato il tassellatore e il test di memoria in oggetti per Windows x64. La prova non copre la GUI Qt o l’esecuzione su Windows. Le build e le verifiche native di questa sessione riguardano Linux. Restano aperte le verifiche native macOS e Windows.
- Ricompilati ForgeCAD Release, i target di prova e Ribbon Preview. Superati tutti i 279 test Linux distinti registrati da CMake. I 204 dell’applicazione comprendono 203 successi diretti e l’overlay saltato fuori schermo, poi superato in Wayland. Sono passati i 74 test separati del kernel e la suite di confronto OCCT, che contiene 616 casi su 616 superati.
- Nelle prove grafiche supplementari su Quadro RTX 3000, i controlli di memoria della cache OpenGL e dell’overlay sono passati in tutti e tre i cicli. La prima esecuzione dello spazio di lavoro Vulkan ha mancato il controllo sullo spessore di un bordo. Le due successive sono passate, comprese le prove dei materiali. Prima delle modifiche, una delle tre esecuzioni sulla versione 11 aveva mancato il controllo del pan. Entrambi i sintomi sono già documentati nella priorità 10. L’intermittenza rimane da diagnosticare. I controlli grafici e le loro soglie sono invariati.
- Rigenerata e verificata la mappa architetturale, con 470 unità, 970 file, 14.423 relazioni e nessun errore di analisi. Sono state controllate le chiamate dei sette moduli a `publishBody`, della vista e del test alla variante di tassellazione e del test di estrusione a `forgeKeepShells`.

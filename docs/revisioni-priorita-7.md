# ForgeCAD · Priorità 7 · Topologia condivisa tra revisioni

20 dicembre 2026 · Linux Release · Base locale dopo la priorità 6, su `main` a partire da `5fba53e`.

**Su AP0730, 64 revisioni con modifica di un vertice sono passate da 10,68 a 1,17 MiB di heap aggiuntivo (−89,1%).** Il tempo del lotto è passato da 2,490 a 0,047 ms. Con 64 pose rigide il risparmio di heap è del 26,7%. Il vantaggio dipende da quante tabelle restano immutate. Una copia nel kernel e un passo Undo nell’applicazione hanno costi diversi.

## Scelta della rappresentazione

Lo studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP misurava 178.564 byte e 345 allocazioni per una copia del corpo STEP originale. Stimava circa il 2,24% di risparmio sul corpo completo cambiando soltanto la lista di contorni delle facce. Quei numeri precedono le modifiche 1–6 e usano un contatore diverso. Qui il confronto diretto parte dalla Release 6, che incorpora già FaceLoops. Il criterio ripreso dallo studio è conservare la geometria esatta e adattare la rappresentazione ai dati e alla fase di lavoro.

- Durante la costruzione ogni tabella usa il proprio vettore. Una copia duplica le tabelle scrivibili anche quando sembra che nessuno le stia modificando. Un riferimento mutabile già consegnato al chiamante potrebbe ancora scriverci.
- A costruzione terminata, `publishBody` crea un corpo con identità propria. Da 8 KiB di slot complessivi, inclusi quelli cancellati, trasferisce i sette vettori in blocchi immutabili indipendenti. La soglia è una scelta ingegneristica, calcolata sui record di vertici, spigoli, fin, contorni, facce, gusci e regioni. Esclude capacità inutilizzata, liste annidate e geometria. Sotto soglia evita i sette blocchi aggiuntivi.
- Una copia del corpo pubblicato condivide le tabelle immutabili. Il primo accesso non const duplica la sola tabella richiesta. Anche una semplice lettura da un riferimento non const può avere questo costo. I riferimenti const vanno riacquisiti per ID dopo una modifica. Chi trasferisce un corpo con move alla pubblicazione deve cessare di usare i riferimenti mutabili ceduti.
- Il primo accesso scrivibile è sincronizzato sul blocco di origine. Revisioni indipendenti possono quindi attendere brevemente la copia dello stesso blocco. Un errore di allocazione lascia leggibile l’originale. Dopo il distacco i lettori precedenti conservano la sorgente fino a ripubblicazione, sostituzione o distruzione. La ripubblicazione rilascia i blocchi sostituiti e riusa direttamente gli altri, senza catene di corpi.
- Restano valide le normali restrizioni sulle scritture simultanee. I worker possono operare su record distinti a struttura fissa. Scritture sullo stesso record, variazioni del numero di elementi e pubblicazione richiedono coordinamento esterno.

Il kernel usa `RevisionTable` in `fk_topology.h/.cpp`, `fk_body_io.cpp` e `fk_body_collection.cpp`. I punti di pubblicazione attivati sono in `cad_forge.cpp`, `cad_document_io.cpp`, `cad_import.cpp` e `cad_pattern.cpp`. Il percorso di posa modifica vertici, spigoli e facce e conserva le incidenze della base. I costruttori esterni che continuano a usare direttamente `make_shared<const Body>` su vettori locali mantengono le copie private. Undo/Redo, anteprime e istanze che già trattengono un `ForgeBody` continuano a condividere il puntatore. La genealogia resta associata all’identità del corpo. La rappresentazione binaria e le tolleranze restano invariate. La dimensione C++ di Body passa da 168 a 336 byte su questa piattaforma. Occorre ricompilare i client.

## Costo delle revisioni

Mediane prima → dopo, 16 coppie alternate per riga in processi distinti sul core 4. Tempo complessivo del lotto con le revisioni ancora vive, esclusi lettura e controllo finale. L’heap aggiuntivo stima la memoria trattenuta dalle allocazioni del lotto, misurata con la differenza di `mallinfo2().uordblks + hblkhd`. Il picco RSS è la massima RAM residente dell’intero processo registrata da VmHWM fino alla fine del lotto. Le sonde STEP e Qt hanno eseguibili diversi, quindi il confronto dei picchi vale all’interno della singola riga. L’allocatore può riutilizzare pagine già residenti.

### AP0730-REV00.STEP · 336 facce · 64 risultati

Il primo corpo letto dal file dello studio è stato confrontato byte per byte e memorizzato come B-rep per escludere l’importazione dalle misure. Ogni posa trasla la stessa base. La modifica locale varia la tolleranza di un vertice su copie successive solo nella sonda. Il caso con sette accessi scrivibili forza la duplicazione di tutte le tabelle senza alterare la geometria.

| Caso | Tempo in ms | Heap in MiB | Picco RSS in MiB |
|---|---:|---:|---:|
| Copia senza modifiche | 2,636 → 0,006 | 10,683 → 0,022 | 18,00 → 8,86 |
| Modifica di un vertice | 2,490 → 0,047 | 10,683 → 1,167 | 17,99 → 8,85 |
| Pose rigide | 12,999 → 11,476 | 21,760 → 15,953 | 29,15 → 23,38 |
| Accesso scrivibile a tutte le tabelle | 2,453 → 2,507 | 10,683 → 10,734 | 17,98 → 18,09 |
| Sola pubblicazione di copie private già costruite | 0,003 → 0,010 | 0,012 → 0,063 | 19,39 → 19,43 |

La sola pubblicazione di una copia privata costa circa 0,041 → 0,161 µs per corpo. Le 64 copie private sono già in memoria all’inizio di questa riga. La pubblicazione iniziale, i metadati e la duplicazione completa nei casi che accedono a tutto sono il prezzo della condivisione.

### Corpi sintetici, cronologia e anteprime

| Caso | Tempo in ms | Heap in MiB | Picco RSS in MiB |
|---|---:|---:|---:|
| Prisma senza fori, 128 copie | 0,106 → 0,119 | 0,392 → 0,413 | 19,76 → 19,79 |
| 1 foro, 128 copie | 0,183 → 0,194 | 0,747 → 0,769 | 5,84 → 5,90 |
| 4 fori, 128 copie | 0,535 → 0,019 | 1,794 → 0,047 | 7,07 → 5,36 |
| 16 fori, 64 copie | 0,937 → 0,008 | 2,992 → 0,022 | 22,68 → 19,73 |
| 256 fori, 32 copie | 7,349 → 0,005 | 22,471 → 0,011 | 44,41 → 22,56 |
| 256 fori, 32 modifiche di un vertice | 7,243 → 0,528 | 22,471 → 2,524 | 44,36 → 24,68 |
| 256 fori, 32 pose rigide | 29,705 → 25,057 | 34,025 → 21,737 | 56,36 → 44,15 |
| 256 fori, 32 registrazioni, 32 Undo e 32 Redo | 0,027 → 0,026 | 0,186 → 0,186 | 22,84 → 22,72 |
| 256 fori, 32 copie di Preview | 0,012 → 0,012 | 0,158 → 0,158 | 22,68 → 22,70 |

I casi con zero e un foro restano sotto soglia. Quello con quattro la supera. La prova della cronologia usa `History` e `DocumentState` e verifica il valore ripristinato e il puntatore geometrico a ogni passaggio. La copia di Preview misura la struttura di anteprima con la geometria condivisa, senza generazione della mesh.

In un secondo esperimento Qt offscreen, sei coppie di sessioni con 600 cicli di quattro viste ciascuna hanno eseguito 28.800 richieste di anteprima complessive. Tempo per processo con avvio e attese 4326,83 → 4395,74 ms, picco RSS 34,99 → 35,90 MiB. La sonda controlla il volume, la presenza della mesh, il rispetto del budget e l’azzeramento delle risorse facoltative alla chiusura. Qui il gestore legge la memoria del sistema. Nelle due versioni la variabile di prova impostata dal driver non ha effetto sul gestore di produzione.

## Ricostruzione dei documenti nativi

Dodici coppie alternate per documento, 48 processi del runner Qt Release senza strumentazione della topologia, profilo applicativo, CPU, ricostruzione forzata e impostazioni temporanee. Verificati corpi, lavorazioni, mesh preparate e triangoli visibili rispetto ai riferimenti. Il picco RSS da GNU time include il programma e le librerie.

| Documento | Apertura in ms | Raccordi in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra.prt | 185,20 → 182,65 | 124,50 → 123,50 | 104,83 → 104,66 |
| girante.prt | 2901,12 → 2901,80 | 2236,50 → 2238,50 | 269,09 → 265,08 |

Intervallo indicativo al 95% della differenza fra mediane, 20.000 ricampionamenti delle coppie.

| Documento | Apertura in ms | Picco RSS in MiB |
|---|---:|---:|
| Piastra | da −8,11 a 6,98 | da −5,90 a 3,78 |
| Girante | da −23,03 a 75,40 | da −8,31 a −0,28 |

In tre processi aggiuntivi per modello una sonda separata ha contato le tabelle già condivise all’ingresso di publishBody e gli accessi scrivibili su blocchi condivisi nei metodi topologici. Le colonne riportano le mediane. L’ultima somma le dimensioni nominali degli slot agli accessi rilevati, escludendo liste e capacità. Accessi contemporanei possono contare più volte uno stesso distacco.

| Documento | Pubblicazioni | Almeno 8 KiB | Con riuso | Tabelle riusate | Accessi scrivibili su blocchi condivisi | Byte di slot interessati |
|---|---:|---:|---:|---:|---:|---:|
| Piastra.prt | 35 | 8 | 0 | 0 | 16 | 67968 |
| girante.prt | 30 | 20 | 0 | 0 | 46 | 302512 |

I tempi di apertura di entrambi i documenti e il picco di Piastra sono compatibili con la variabilità delle prove. Sulla girante il picco RSS mediano scende di 4,01 MiB ed è inferiore in nove coppie su dodici. La variazione è osservata su questa macchina. La misura del processo comprende anche pagine di codice e memoria gestita dall’allocatore e non consente di attribuire i 4,01 MiB alla sola topologia.

Nelle sei ricostruzioni strumentate nessun risultato è entrato in pubblicazione con una tabella ereditata. Il meccanismo può comunque risparmiare copie di lavoro temporanee che non arrivano alla pubblicazione. I contatori da soli non ne misurano il risparmio. Le pose e le modifiche locali sono i casi in cui il vantaggio è stato misurato direttamente.

Sui piccoli prismi, 128 copie costano circa 0,106 → 0,119 ms e 0,392 → 0,413 MiB, perché i metadati rimangono nel corpo anche sotto soglia. Il limite di 8 KiB separa i campioni a uno e quattro fori. Non è stato ottimizzato su un intero parco di assiemi. Prima di ampliare il perimetro conviene misurare un assieme reale con molte istanze e distinguere modifiche locali da ricostruzioni integrali.

## Controlli

- Ricompilati il kernel, ForgeCAD Release, l’anteprima ribbon e i target di prova. 278 verifiche CTest distinte coperte, 277 passate direttamente e una OpenGL saltata offscreen ma passata su Wayland. La suite del kernel include 615 prove interne. I 59 casi dei profili di raccordo sono passati in 35,83 s al primo tentativo.
- Le 25 prove adattive, cinque nuove, sono state ripetute 32 volte. Il primo test di genealogia scritto per le pose presumeva erroneamente di trovare origini negli slot morti e accedeva a una lista vuota. Corretto il test, ora controlla separatamente gli ID vivi e quelli cancellati.
- 50 prove con ASan e UBSan sulle unità selezionate, anche con controllo perdite. ThreadSanitizer sul contenitore in isolamento, 150 cicli con otto thread e prova di recupero da errore di allocazione. La prova isolata non certifica la sincronizzazione dell’intera applicazione.
- Geometria serializzata e genealogia identiche byte per byte in 36 lavorazioni con due precisioni e cinque pose successive dello STEP. Verificati anche la cancellazione delle operazioni e il corpo STEP di partenza.
- Mappa architetturale rigenerata e controllata su 469 unità, 960 file e 14.299 relazioni, senza diagnostiche. Verificati chiamanti, dipendenze e inclusioni del blocco interessato.

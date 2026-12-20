# ForgeCAD · Assiemi e costo dei metadati

Estensione della priorità 7 · 20 dicembre 2026 · Linux Release. Confronto con la copia di lavoro che aveva già la condivisione per tabella. Le misure si leggono prima → dopo.

**La dimensione di Body passa da 336 a 192 byte, con 144 byte in meno per corpo.** I sette vettori di partenza occupano 168 byte su questa piattaforma. La parte aggiunta dalla condivisione scende da 168 a 24 byte (−85,7%). Il peso dei dati geometrici e delle mesh non cambia. Per 65.536 copie di una stessa topologia condivisa, la memoria addizionale scende da 24,00 a 15,00 MiB.

## Scelta tecnica

Lo studio nello ZIP propone di adattare la rappresentazione al lavoro effettivo, conservando geometria esatta e ID. L’intervento mantiene la soglia di 8 KiB di slot del corpo e la copia alla scrittura per tabella della priorità 7. Cambia la posizione delle informazioni necessarie per condividere i dati.

- Nel corpo restano sette vettori locali, un unico riferimento all’istantanea e una maschera atomica con un bit per tabella. I piccoli corpi privati non allocano il registro esterno.
- La pubblicazione di un corpo sopra soglia sposta i vettori locali in blocchi immutabili indipendenti. Copiando un corpo già pubblicato si condivide il registro. Dopo una modifica, la successiva pubblicazione costruisce un nuovo registro con i soli blocchi attuali, senza collegamenti alle revisioni precedenti.
- Al primo accesso non const la copia di una tabella si sincronizza sul corpo di destinazione. Il bit cambia solo a copia riuscita. Le copie delle tabelle private rimangono profonde anche se un riferimento scrivibile è ancora in uso. Il corpo in lavorazione può trattenere i blocchi di origine fino alla ripubblicazione o distruzione.
- Il kernel seleziona un mutex in base all’indirizzo del corpo che sta ricevendo la modifica. Il gruppo fisso di 127 mutex richiede circa 5 KiB complessivi su questa piattaforma. Se due destinazioni ricadono sullo stesso mutex possono attendere, ma non condividono dati per questo motivo. Rimangono ammessi aggiornamenti di record disgiunti a struttura fissa. Operazioni strutturali, scritture sullo stesso record e pubblicazione richiedono coordinamento esterno.

I sorgenti interessati sono `kernel/fk_topology.h`, `kernel/fk_topology.cpp`, `kernel/fk_body_collection.cpp`, `kernel/fk_body_io.cpp` e `kernel/tests/test_adaptive_faces.cpp`. Nessuna modifica al formato dei documenti o alle tolleranze. I client C++ devono essere ricompilati perché cambia la disposizione in memoria di Body.

## Corpi piccoli e revisioni

Mediane di 16 coppie alternate in processi indipendenti. Ogni lotto conserva tutti i risultati fino alla misura. Tempo per l’intero lotto, esclusi il caricamento del prototipo e il controllo finale. L’heap aggiuntivo è la differenza di `mallinfo2().uordblks + hblkhd` di glibc. Il picco RSS è la massima RAM residente dell’intero processo fino al campionamento. I confronti sono validi all’interno di ogni riga. I test su un solo thread sono fissati al core 4.

| Lotto di copie con nuova identità | Tempo in ms | Heap in MiB | Picco RSS in MiB |
|---|---:|---:|---:|
| 65.536 corpi con la sola regione esterna | 9,299 → 6,383 | 27,004 → 18,004 | 31,82 → 22,85 |
| 16.384 prismi senza fori | 14,826 → 13,898 | 53,003 → 50,753 | 58,21 → 55,94 |
| 8.192 prismi con un foro | 13,312 → 12,791 | 49,253 → 48,128 | 54,49 → 53,31 |
| 65.536 copie condivise di un prisma con quattro fori | 10,613 → 6,087 | 24,004 → 15,004 | 29,43 → 20,40 |

La prima riga è un controllo del solo involucro con la regione esterna. Il prisma senza fori e quello con un foro restano sotto soglia e duplicano le righe. Le 65.536 copie dell’ultima riga condividono le tabelle e mantengono identità distinte. L’involucro C++ diminuisce del 42,9%, mentre il risparmio sull’heap dell’intero lotto di prismi senza fori è del 4,2%.

| Verifica di continuità con la priorità 7 | Tempo in ms | Heap in MiB | Picco RSS in MiB |
|---|---:|---:|---:|
| AP0730, 64 copie senza modifiche | 0,006 → 0,004 | 0,022 → 0,014 | 8,81 → 8,99 |
| AP0730, 64 modifiche di un vertice | 0,047 → 0,046 | 1,167 → 1,164 | 8,80 → 8,98 |
| AP0730, 64 pose rigide | 11,554 → 11,733 | 15,953 → 15,945 | 23,35 → 23,53 |
| AP0730, 64 accessi a tutte le tabelle scrivibili | 2,482 → 2,492 | 10,734 → 10,714 | 18,08 → 18,22 |
| AP0730, sola pubblicazione di 64 copie private | 0,010 → 0,008 | 0,063 → 0,043 | 19,43 → 19,59 |
| 256 fori, 32 registrazioni più Undo e Redo | 0,025 → 0,027 | 0,186 → 0,186 | 24,81 → 22,67 |
| 256 fori, 32 copie di anteprima | 0,012 → 0,013 | 0,158 → 0,158 | 24,58 → 22,62 |

## Apertura dei modelli reali

Tre assiemi nativi e un documento PRT importato con 1.200 elementi. Quattro coppie alternate per modello, otto processi Qt offscreen con impostazioni temporanee per riga. Il tempo include lettura e caricamento del modello nella vista. Il picco RSS di GNU time comprende l’intero processo di benchmark, incluse le verifiche di geometria e mesh. La colonna cache conta i corpi già disponibili alla lettura. Il conteggio delle feature comprende gli stadi della storia.

| Documento | Validi / feature | Cache | Triangoli visibili | Apertura in ms | Picco RSS in MiB |
|---|---:|---:|---:|---:|---:|
| 2550 PRT | 1196 / 1200 | 0 | 11685567 | 11887,80 → 11878,83 | 1611,77 → 1614,48 |
| Astina | 11 / 11 | 11 | 152786 | 638,75 → 635,39 | 892,96 → 892,63 |
| Scatola | 7 / 7 | 7 | 78918 | 268,73 → 271,74 | 454,47 → 455,45 |
| Piastra ASM | 10 / 10 | 10 | 73138 | 172,42 → 170,47 | 184,40 → 184,71 |

Su 2550 i quattro elementi agli indici 274, 281, 288, 295 del runner risultano privi di geometria importata già nella versione precedente. Il confronto include questi esiti. Sono rimasti identici in ogni apertura gli indici, gli errori, le impronte delle B-rep e delle mesh disponibili, le feature, i corpi validi e i triangoli visibili.

Il picco RSS delle aperture varia di meno dello 0,3% su ciascuno dei quattro modelli. Il 2550 richiede circa 1,6 GiB di picco in entrambe le versioni e presenta 11,69 milioni di triangoli visibili. Su 1.196 corpi il risparmio diretto di 144 byte per involucro corrisponde a circa 0,16 MiB. La variazione dell’intero processo può facilmente superare questo valore. Quattro coppie per modello non bastano a dimostrare un vantaggio generale di apertura.

## Pose sulle geometrie reali

Dopo l’apertura una sonda separata raccoglie i corpi distinti in memoria con almeno una fin, ossia un uso orientato di uno spigolo. Esegue nuove pose rigide a rotazione su queste geometrie, mantenendo tutti i risultati in memoria. Sono pose generate per la prova. Il numero di componenti effettivi nei file resta quello d’origine. La prova non include il solutore dei vincoli né il rendering GPU.

La colonna Transform conta le feature di trasformazione con geometria. Le tabelle fin distinte sono contate dall’indirizzo della prima fin viva. La colonna riuso confronta la fin dell’istanza con quella della base allo stesso ID. I conteggi coincidono nelle due versioni. Il tempo misura solo la costruzione delle pose. La firma di ogni lotto usa le B-rep serializzate ed è controllata fuori dal tempo misurato.

| Modello | Corpi distinti | Con fin | Tabelle fin | Transform | Riuso / pose | Tempo in ms | Heap in MiB |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2550 PRT | 1196 | 1160 | 1160 | 0 | 312 / 1200 | 21,35 → 21,53 | 20,563 → 20,406 |
| Astina | 11 | 11 | 11 | 8 | 92 / 128 | 195,82 → 196,17 | 279,895 → 279,378 |
| Scatola | 7 | 7 | 7 | 5 | 128 / 128 | 57,41 → 56,83 | 98,689 → 98,657 |
| Piastra ASM | 7 | 7 | 4 | 8 | 128 / 128 | 14,25 → 13,93 | 21,428 → 21,411 |

| Modello | RSS iniziale in MiB | RSS finale in MiB | Picco fino al campionamento in MiB |
|---|---:|---:|---:|
| 2550 PRT | 1549,47 → 1543,10 | 1549,63 → 1543,25 | 1620,34 → 1613,98 |
| Astina | 515,08 → 510,71 | 603,43 → 598,00 | 896,64 → 892,66 |
| Scatola | 295,99 → 285,54 | 321,82 → 311,00 | 462,32 → 453,32 |
| Piastra ASM | 149,53 → 145,76 | 149,88 → 146,08 | 187,21 → 183,65 |

Su 2550 il lotto di 1.200 pose trattiene circa 0,16 MiB in meno di heap con tempi mediani entro l’1% del valore di partenza. Scatola e Piastra ASM condividono la tabella delle fin per tutte le pose generate. Il conteggio del riuso non cambia perché la soglia è invariata. Le differenze di picco tra i processi che eseguono le pose includono anche il caricamento. Una parte della differenza è già presente nell’RSS prima del lotto, quindi non va attribuita alla sola creazione delle istanze.

### Posa simultanea di 256 istanze di AP0730

Nella prima versione compatta, un solo mutex per istantanea serializzava anche i primi accessi di copie indipendenti. Con otto worker il tempo mediano è salito da 12,22 a 14,56 ms (+19,2%). Per questo la versione finale usa il corpo di destinazione come chiave di sincronizzazione. La tabella confronta la priorità 7 con la versione finale. Le misure della versione intermedia sono separate nel pacchetto.

Mediane di 16 coppie per numero di worker. Ogni istanza ha una posa distinta. Controllate la condivisione delle fin, l’integrità dell’originale e la corrispondenza con la costruzione seriale su un campione delle pose.

| Worker | Tempo in ms | Heap in MiB | Picco RSS in MiB |
|---|---:|---:|---:|
| 1 | 48,570 → 48,791 | 63,810 → 63,777 | 71,46 → 71,13 |
| 4 | 18,552 → 17,409 | 63,817 → 63,785 | 71,89 → 71,56 |
| 8 | 12,757 → 11,338 | 63,827 → 63,794 | 72,24 → 71,93 |

Nella prova finale a otto worker il tempo diminuisce dell’11,1%. Il nuovo codice è più rapido in 9 coppie su 16. L’intervallo indicativo al 95% della differenza fra mediane va da −1,93 a −0,46 ms, su 20.000 ricampionamenti delle coppie. Con quattro worker la mediana diminuisce del 6,2%. Con un worker aumenta dello 0,5%. Il confronto finale usa una nuova serie accoppiata, separata da quella del prototipo intermedio.

## Ricostruzione delle parti native

Dodici coppie per documento, 48 processi Release con ricostruzione forzata. Il tempo di apertura comprende le lavorazioni e la preparazione della vista. Identici gli esiti delle feature, i corpi e i triangoli rispetto ai riferimenti.

| Parte | Apertura in ms | Raccordi in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra.prt | 182,74 → 182,50 | 123,00 → 123,00 | 96,56 → 98,51 |
| girante.prt | 2857,90 → 2876,88 | 2197,00 → 2209,50 | 257,78 → 259,30 |

Intervalli indicativi al 95% della differenza fra mediane su 20.000 ricampionamenti delle coppie.

| Parte | Apertura in ms | Picco RSS in MiB |
|---|---:|---:|
| Piastra | da −3,23 a 3,45 | da −3,94 a 4,88 |
| Girante | da −1,40 a 159,46 | da −4,55 a 4,16 |

Gli intervalli per i tempi complessivi di apertura e per il picco di RAM includono lo zero. I picchi mediani aumentano di 1,95 MiB sulla Piastra e 1,53 MiB sulla girante. Sulla girante il tempo dei soli raccordi cresce di 12,5 ms (+0,57%, intervallo indicativo da +0,5 a +47 ms). È un segnale sfavorevole in questa serie, di cui non è stata isolata la causa. Non emerge un miglioramento generale della ricostruzione delle parti.

## Verifiche

- Ricompilati ForgeCAD Release, kernel, anteprima ribbon e target di prova. Coperte 278 verifiche CTest, 277 passate direttamente e una OpenGL saltata offscreen ma passata su Wayland. La suite generale include 615 casi interni. I 59 test dei profili di raccordo hanno completato il passaggio in 36,81 s, nel limite originale.
- 27 test adattivi ripetuti 32 volte. Le due nuove prove verificano le 128 combinazioni di condivisione, la ripubblicazione, il limite dimensionale e i distacchi concorrenti su tre tabelle diverse.
- 52 prove sulle unità strumentate con ASan e UBSan, anche con controllo perdite. ThreadSanitizer sul contenitore in isolamento con due tabelle, otto worker, 150 cicli e verifica del recupero dopo il fallimento di una copia. La prova non copre ogni possibile concorrenza dell’applicazione.
- Invariate le firme di 36 lavorazioni e cinque pose STEP con le rispettive genealogie. Controllati anche il corpo di partenza e le impronte degli originali.
- Mappa architetturale rigenerata e verificata su 469 unità con controllo dei chiamanti, delle dipendenze e delle inclusioni. In totale 960 file e 14.299 relazioni, con zero unità in errore.

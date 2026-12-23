# ForgeCAD · Priorità 11 · Ripartire la tassellazione fra corpi e facce

L’indice arrivava alla priorità 10. Fra i punti ancora aperti ho scelto la taratura dei lotti su assiemi diversi dal 2550. Il pianificatore ora usa il numero di richieste, il costo stimato di ciascuna e la RAM disponibile per decidere quanti thread dedicare ai singoli corpi. Una parte del lavoro può procedere sulle facce dei corpi più impegnativi.

## Risultati su Linux

Le frecce vanno dalla priorità 10 alla 11. Le prime quattro righe riportano la mediana di cinque cicli per versione. Il 2550 è un controllo separato con un solo ciclo per versione.

| Modello | Richieste | Alta (ms) | Variazione | Picco RSS (MiB) | Differenza (MiB) |
|---|---:|---:|---:|---:|---:|
| Astina | 3 | 1.060 → 728 | −31,3% | 891,3 → 896,3 | +5,0 |
| Scatola | 2 | 460 → 517 | +12,4% | 451,6 → 455,2 | +3,7 |
| Piastra | 5 | 292 → 262 | −10,3% | 227,8 → 210,2 | −17,6 |
| 1476 | 153 | 2.417 → 1.734 | −28,3% | 1.383,2 → 1.384,8 | +1,6 |
| 2550¹ | 1.191 | 35.310 → 34.939 | −1,1% | 4.034,0 → 4.056,6 | +22,7 |

¹ Il 2550 ha 1.191 richieste di cambio qualità. Il numero di richieste può differire dal numero di corpi presenti nel documento.

| Modello | Intero ciclo (s) | CPU cumulata (s) | Bassa (ms) | RSS dopo Alta (MiB) | RSS dopo il ritorno (MiB) |
|---|---:|---:|---:|---:|---:|
| Astina | 3,04 → 2,52 | 8,88 → 7,34 | 412 → 413 | 772,2 → 748,9 | 773,4 → 751,0 |
| Scatola | 1,45 → 1,43 | 4,30 → 3,98 | 265 → 263 | 438,1 → 416,7 | 424,6 → 417,0 |
| Piastra | 0,80 → 0,77 | 1,83 → 1,56 | 163 → 166 | 227,7 → 210,5 | 221,8 → 204,2 |
| 1476 | 4,62 → 3,97 | 29,59 → 29,35 | 170 → 152 | 480,2 → 474,6 | 341,5 → 334,0 |
| 2550¹ | 48,15 → 47,88 | 556,62 → 570,68 | 1.350 → 1.294 | 3.433,8 → 3.424,9 | 503,0 → 515,3 |

### Ripetibilità

| Modello | Alta prima, min–max (ms) | Alta dopo, min–max (ms) | Coppie con Alta più rapida |
|---|---:|---:|---:|
| Astina | 990–1180 | 671–731 | 5/5 |
| Scatola | 449–596 | 386–560 | 3/5 |
| Piastra | 268–297 | 259–265 | 5/5 |
| 1476 | 2354–2598 | 1699–1807 | 5/5 |

Su Astina e sul 1476 la riduzione del tempo in Alta si vede anche sull’intero ciclo, rispettivamente −17,1% e −14,1%. Sul 1476 la CPU cumulata varia di meno dell’1%. Il vantaggio viene soprattutto dall’esecuzione contemporanea delle richieste più lunghe. Su Piastra il ciclo scende di 30 ms, il ritorno a Bassa aumenta di 3 ms e il picco scende di 17,6 MiB.

I picchi RSS crescono di 5,0 MiB su Astina, 3,7 MiB su Scatola e 1,6 MiB sul 1476. Le tre variazioni sono inferiori all’1%. Sui quattro modelli la RSS campionata dopo Alta è più bassa. Il picco dell’intero processo e la memoria residente a cambio di qualità completato descrivono momenti diversi.

### Approfondimento su Scatola

La prima serie dà un aumento del 12,4% confrontando le due mediane, mentre la nuova versione è più rapida in tre coppie su cinque. Per verificare questa instabilità ho eseguito altre quindici coppie, proseguendo l’alternanza. I dati della prima serie restano in tabella.

| Coppie | Alta (ms) | Coppie più rapide | Intero ciclo (s) | Picco RSS (MiB) |
|---|---:|---:|---:|---:|
| Prime 5 | 460 → 517 | 3/5 | 1,450 → 1,430 | 451,6 → 455,2 |
| Altre 15 | 562 → 515 | 11/15 | 1,520 → 1,450 | 452,3 → 456,7 |
| Tutte e 20 | 560,5 → 515,5 | 14/20 | 1,495 → 1,440 | 452,2 → 456,1 |

Nel campione esteso la mediana di Alta scende dell’8,0%. La mediana delle differenze fra le esecuzioni abbinate è di −41 ms. La CPU cumulata diminuisce in tutte le coppie, con mediana da 4,305 a 4,010 s. Il picco RSS aumenta in 19 coppie su 20. Mantengo la regola per due richieste, con questo costo di circa 4 MiB e un vantaggio nella latenza che varia tra esecuzioni. La serie è stata estesa dopo avere osservato i primi risultati.

### Controllo sul 2550

In Alta risultano 114.164.773 triangoli e 3.029.585.200 byte di mesh per entrambe le versioni. Nei primi sei lotti resta attivo soltanto il parallelismo fra corpi. Nell’ultimo lotto, con 41 richieste, si attivano due gruppi da due thread con 14 worker esterni. L’intero ciclo dura 0,27 s in meno. La CPU cumulata aumenta di 14,06 s (+2,5%), il picco di 22,7 MiB (+0,6%) e la memoria dopo il ritorno di 12,3 MiB. La singola coppia non consente di attribuire queste differenze alla modifica. Il controllo riguarda il percorso CPU senza rendering, quindi non misura i picchi di VRAM.

### Come il pianificatore ha distribuito i thread

Sul sistema a 16 thread, Astina ha ricevuto fino a cinque thread per ciascuna delle tre richieste, Scatola otto per due richieste e Piastra tre per cinque richieste. Sul 1476 la coda dei corpi ha usato 13 thread, con un thread supplementare per ciascuno dei primi tre corpi. Le quote comprendono il chiamante. Il profilo descrive il massimo assegnato, che può superare il numero di thread effettivamente attivi.

## Criterio di scelta

Lo studio `ForgeCAD_studio_rappresentazioni_adattive.md` nello ZIP, sezioni 1, 4 e 6, propone di scegliere la struttura in funzione del lavoro effettivo, della frequenza e della memoria. Ho applicato il criterio ai lotti di [tassellazione adattiva della 9D](grandi-assiemi-9d.md). La geometria esatta rimane in doppia precisione. Restano invariati ordine di pubblicazione, tolleranze, formati degli indici, prototipi FBR4 e scelta della qualità.

Nella 10 il lavoro esterno tra corpi esclude il parallelismo sulle facce. Su 16 thread logici questo porta a due casi opposti.

- Nei tre piccoli assiemi il viewport tratta un corpo alla volta, affidandone le facce al kernel. Una prova con il solo parallelismo esterno ha peggiorato il passaggio ad Alta su tutti e tre. In una singola esecuzione Astina passa da 1.087 a 1.636 ms, Scatola da 578 a 826 ms e Piastra da 303 a 535 ms. L’esecuzione esterna comprendeva una sonda per corpo.
- Il 1476 presenta 153 richieste al cambio di qualità. Nella prima sonda i tre corpi più costosi durante il passaggio ad Alta richiedono circa 2.355, 1.660 e 1.259 ms ciascuno, con elaborazione parzialmente sovrapposta. I tre corpi più grandi secondo la stima basata sui triangoli di Bassa includono due dei tre più lenti. Il modello di costo è un’approssimazione.

### Esperimenti sul 1476

Una prova per combinazione, solo per scegliere la politica. Ogni gruppo interno include il chiamante. Il totale dei worker resta 16.

| Corpi avviati con un gruppo di facce | Thread per gruppo | Worker esterni | Alta in ms |
|---:|---:|---:|---:|
| 3 | 3 | 10 | 1.752 |
| 2 | 3 | 12 | 2.350 |
| 4 | 2 | 12 | 1.727 |
| 3 | 2 | 13 | 1.745 |
| 1 | 4 | 13 | 2.273 |
| 0 | 1 | 16 | 2.812 |

Questi risultati favoriscono pochi gruppi di due thread. La differenza fra tre e quattro gruppi è troppo piccola per preferire un numero fisso su una singola esecuzione.

### Regole integrate

1. Il percorso si applica al cambio verso una qualità superiore con mesh già esistenti. Conserva la soglia generale di 32 richieste e include i documenti di assieme con almeno due richieste e al massimo metà dei thread logici. Apertura e ritorno a Bassa mantengono la distribuzione precedente.
2. Il limite complessivo deriva dalla RAM disponibile, con un worker per 256 MiB e un tetto pari ai thread logici. Il budget indicativo del lotto resta un sesto della RAM disponibile, fino a 1.536 MiB. Una lettura sconosciuta conserva il ripiego su 128 MiB e al massimo quattro worker, senza nuova riserva per le facce.
3. Per un gruppo di assieme che rientra per intero nel piano e può ricevere almeno due worker per corpo, il pianificatore divide il budget fra le richieste. Ogni gruppo usa al massimo la parte intera del rapporto. Ad esempio, con 16 worker e tre richieste il massimo è cinque thread per corpo. Le istanze e le copie condivise possono lasciare una parte della quota inutilizzata.
4. Per un lotto con almeno due richieste per worker, che usa al massimo metà del budget di byte stimati, il pianificatore offre un secondo thread ai primi corpi in ordine di costo se superano sia 4 MiB stimati sia il costo medio per worker. Riserva al massimo un quarto dei worker. Se mancano l’ordinamento o la copertura completa del gruppo FBR4, mantiene il parallelismo esterno.
5. Il kernel accetta solo la quota esplicita sul primo livello interno. Lo stato locale al thread viene ripristinato all’uscita, incluse le eccezioni. Il limite per un gruppo comprende il chiamante. Il budget dei thread limita la concorrenza del lotto, senza imporre un limite assoluto alle allocazioni del processo.

## Metodo

Linux x86-64, Intel Xeon W-10885M, 8 core e 16 thread logici, 31 GiB di RAM, GCC 16.2.1 e Qt 6.12.1. La base è la 10 locale, che comprende le modifiche successive a bda227c. Prima di intervenire ho salvato il runner Release ed eseguito i cicli iniziali. Le mediane derivano da cinque coppie di processi per documento, invertendo la precedenza fra 10 e 11 a ogni coppia. Le prove sono eseguite su copie locali, senza rendering né test in parallelo.

La preparazione delle mesh richieste in Alta e in Bassa è misurata dal viewport. GNU time rileva durata dell’intero processo, CPU cumulata e picco RSS. L’intero processo comprende lettura, caricamento, due cambi di qualità, controlli e chiusura. I campioni RSS dopo Alta e dopo il ritorno provengono da Linux. Il picco può avvenire durante la lettura del documento. I tempi nel rapporto descrivono questa macchina e questi modelli. Il controllo singolo sul 2550 serve a rilevare regressioni evidenti e non a stimare un miglioramento stabile.

## Verifiche e limiti

- Due eseguibili diagnostici con il viewport e il tassellatore delle rispettive versioni, collegati alle stesse dipendenze Release, hanno prodotto 339 firme sui quattro modelli e 2.386 sul 2550. Le firme coincidono riga per riga. Comprendono qualità, indice del corpo, conteggio dei triangoli e SHA-256 sui dati delle mesh, sulle polilinee, sugli identificativi, sulle associazioni faccia-spigolo e sui punti delle etichette. Le sonde restano fuori dai tempi di confronto.
- Build Release di ForgeCAD, dei test e di Ribbon Preview. Su Linux risultano superati 279 test distinti, compreso quello dell’overlay saltato in modalità senza schermo e ripetuto su Wayland. La suite di confronto OCCT è uno dei 279 test e contiene 616 casi superati.
- Tre esecuzioni complete su Wayland e Quadro RTX 3000 hanno superato le prove di cache e overlay OpenGL, pan Vulkan, anteprime, cambio scheda e materiali. Il problema intermittente del pan sotto carico osservato nella 10 resta aperto.
- Il test di memoria verifica il limite dei worker su 8.320 combinazioni di thread e richieste, oltre ai casi di memoria ignota e ridotta. La regressione del kernel verifica le chiamate interne, il ripristino del limite e l’uscita per eccezione. I 13 test mirati passano sia con AddressSanitizer, rilevamento perdite e UndefinedBehaviorSanitizer sia con ThreadSanitizer. Il test di memoria passa con AddressSanitizer e UndefinedBehaviorSanitizer. La strumentazione del kernel riguarda il tassellatore e i test mirati, con il resto della libreria in Release.
- Il codice è C++17 condiviso. MinGW x64 ha compilato in oggetti il tassellatore e il test di memoria che include il pianificatore. Restano da verificare la build Qt completa e l’esecuzione nativa su Windows e macOS.
- Sono cambiati `cad_mesh_batch.h`, `forgeCad2026_viewport_document.cpp`, `kernel/fk_parallel.h`, `kernel/fk_tessellate.h`, `kernel/fk_tessellate.cpp`, `kernel/tests/test_tessellate.cpp`, `tests/test_native_memory.cpp` e `tools/generate_architecture.py`. La mappa architetturale locale è stata rigenerata e controllata.

## Pulizia della build

Rimossi da `forgecad-release` i 16 binari e oggetti storici dell’inventario di ottobre, per 494,04 MiB di blocchi su disco. Le copie di confronto e le vecchie sonde HLR sono rimaste assenti dopo la ricompilazione. Per eseguire ForgeCAD e la suite attuale non serve ricostruirle. Per ripetere quelle specifiche prove storiche servirebbero le corrispondenti versioni dei sorgenti.

# Trascinamento del gizmo su grandi assiemi

Prove del 13 dicembre 2026 con ForgeCAD Release, Qt 6.12.1, Wayland e bgfx Vulkan sulla Quadro RTX 3000 da 6 GiB. La finestra di prova misura 1280 × 800 pixel, con MSAA disattivato. Per ripetere la prova vedi la [guida](assiemi.md#misura-della-fluidità-nella-finestra-3d).

## Risultati durante lo sviluppo

| Versione e griglia | Moduli | Frame in 5 s | FPS | Mediana | 95° percentile | Comandi per frame |
|---|---:|---:|---:|---:|---:|---:|
| Prima del raggruppamento, 22 × 22 | 484 | 295 | 59,0 | 16,92 ms | 17,86 ms | 976 |
| Buffer raggruppati, 64 × 64 | 4.096 | 284 | 56,8 | 16,97 ms | 19,96 ms | 138 |
| Anche rigenerazione selettiva, 64 × 64 | 4.096 | 295 | 59,0 | 16,83 ms | 18,16 ms | 138 |

Prima della modifica, il renderer segnalava risorse insufficienti con 1.600 moduli e non presentava fotogrammi validi con 4.096. Queste esecuzioni sono escluse dal confronto dei tempi. Dopo la modifica, la griglia da 4.096 moduli presenta 98.304 triangoli per frame. Nella terza prova il tempo GPU mediano registrato è stato di 2,19 ms. Un intervallo ha superato 25 ms, con massimo di 34,84 ms. La conferma al rilascio ha richiesto 215 ms e non è inclusa nei tempi di trascinamento.

## Memoria a 4.096 moduli

| Memoria del processo | Prima della rigenerazione selettiva | Dopo |
|---|---:|---:|
| RAM residente durante il movimento | 772 MiB | 773 MiB |
| RAM residente dopo il rilascio | 1.109 MiB | 864 MiB |

Durante la terza prova le mesh grafiche occupavano 40,5 MiB. I buffer di scena e composizione occupavano 7,8 MiB ciascuno. Il contatore di memoria locale del dispositivo riportava 297 MiB utilizzati su un budget disponibile di 5.812 MiB. Questi contatori hanno ambiti diversi e non vanno sommati. La RAM include la cronologia necessaria per annullare il movimento.

La scena sintetica contiene 8.192 solidi semplici. Un solo componente si muove in ogni gesto. Geometrie complesse, catene con molti membri mobili, sezioni, risoluzioni diverse e vincoli che richiedono la rigenerazione di altri rami possono dare tempi differenti. La prova misura un gesto e non verifica l’andamento della memoria in una sessione prolungata.

## Astina prima delle mesh residenti

Con **Coassiale 6**, nella vista di prova iniziale, 50 e 60 pixel verso il basso producevano rispettivamente −44,679 e −17,394 mm lungo Z. Il calcolo della scala usava la posizione mobile dell’anteprima insieme al centro iniziale. Con entrambi i riferimenti fissati all’inizio del gesto, gli stessi due punti producono −7,213 e −8,656 mm. La conversione dipende da vista e zoom. Il test di regressione controlla 150 passi da un pixel, poi inversioni, ritorni e conferma.

Per ripetere le prove con un proprio assieme che abbia un componente mobile visibile con vincolo coassiale lungo Z si può usare il primo comando per il file diretto e il secondo per quattro istanze flessibili. Con più istanze il documento deve poter essere inserito come sottoassieme. Omettere FORGECAD_GIZMO_FINE per la qualità normale.

```sh
FORGECAD_PERFORMANCE_GPU=1 forgecad-release/forgecad --benchmark-gizmo /tmp/diretto.csv 1 6 modello.asm
FORGECAD_PERFORMANCE_GPU=1 FORGECAD_GIZMO_FINE=1 forgecad-release/forgecad --benchmark-gizmo /tmp/multiplo.csv 4 6 modello.asm
```

La prova diretta usa una copia identica al file sul Desktop. L’identificativo del documento di una delle tre parti esterne differiva da quello salvato. Per le istanze multiple è stata creata una copia temporanea autonoma con le tre geometrie incorporate e i vincoli salvati. L’assieme di prova collega questa copia come sottoassieme flessibile. La prova non include il ricaricamento dei PRT. La tessellazione di un sottoassieme dipende dalla diagonale complessiva, quindi i triangoli della scena diretta e di quella multipla non sono proporzionali.

Misure su XWayland con KWin virtuale a 60 Hz, Quadro RTX 3000, bgfx Vulkan, finestra 1280 × 800, senza MSAA. Ogni riga è una sessione nuova con sei secondi di movimento. I tempi riguardano il segnale di presentazione Qt e non misurano la latenza del monitor. Il banco applica un gesto indipendente per istanza in versi alternati e combina le anteprime nello stesso fotogramma. La conferma è sequenziale. La griglia usa eventi mouse sul solo componente attivo. Le prove su file chiamano i gestori del gizmo dal banco e verificano sia lo spostamento in anteprima sia la posa salvata in memoria. Questa modalità non introduce un comando di trascinamento multiplo nell’interfaccia.

| Scena | Triangoli/frame | FPS | Mediana ms | P95 ms | Max ms | Intervalli oltre 25 ms | Avvio ms | Conferma ms |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Griglia 64 × 64 | 98 304 | 58,5 | 16,99 | 18,08 | 39,11 | 1/350 | 3 | 97 |
| Astina diretta | 118 586 | 59,6 | 16,66 | 17,95 | 38,64 | 1/357 | 2 | 278 |
| 2 flessibili | 69 778 | 60,0 | 16,62 | 17,79 | 34,96 | 1/359 | 889 | 1 753 |
| 4 flessibili | 139 558 | 56,3 | 17,35 | 18,53 | 49,80 | 7/337 | 1 399 | 3 874 |
| 6 flessibili | 209 390 | 49,7 | 19,72 | 24,84 | 35,99 | 14/297 | 2 094 | 5 400 |
| 2 flessibili, fine | 955 332 | 31,8 | 32,68 | 34,99 | 36,53 | 190/190 | 911 | 2 241 |
| 4 flessibili, fine | 1 911 984 | 15,5 | 63,85 | 76,82 | 78,63 | 92/92 | 1 454 | 5 040 |

| Scena | RAM pronta | RAM in moto | RAM dopo | Picco RAM | Mesh grafiche in moto | Memoria dispositivo usata |
|---|---:|---:|---:|---:|---:|---:|
| Griglia 64 × 64 | 776 | 777 | 837 | 837 | 40,5 | 300,6 |
| Astina diretta | 379 | 410 | 615 | 615 | 18,7 | 233,8 |
| 2 flessibili | 611 | 912 | 1 071 | 1 071 | 14,4 | 236,6 |
| 4 flessibili | 715 | 1 259 | 1 564 | 1 564 | 28,8 | 300,6 |
| 6 flessibili | 808 | 1 590 | 2 049 | 2 049 | 43,2 | 300,6 |
| 2 flessibili, fine | 918 | 1 276 | 1 532 | 1 924 | 140,2 | 400,6 |
| 4 flessibili, fine | 1 104 | 1 771 | 2 224 | 2 740 | 280,5 | 564,7 |

Memoria in MiB. La RAM è la memoria residente del processo, campionata a fine trascinamento e dopo il rilascio. Il picco è il massimo dell’intera esecuzione. Il dato del dispositivo comprende altre allocazioni e non si somma alle mesh. Ogni buffer di scena e composizione misura 7,8 MiB. Queste prove brevi non permettono di valutare eventuali perdite di memoria nel tempo.

Errore massimo rilevato sul moto coassiale e sulla posa confermata pari a 0,00000381 mm. Nessuna nuova tessellazione durante le finestre misurate. Con qualità fine il carico aumenta molto. In questa prima versione le mesh mobili venivano trasformate sulla CPU e i relativi buffer venivano ricreati. Avvio e conferma includono l’elaborazione dei modelli e restano separati dagli intervalli fra i frame. I 18 test di regressione selezionati sono passati.

Con quattro istanze a qualità fine, il tempo CPU mediano registrato è di 41,13 ms e vengono ritirati otto buffer per fotogramma. Il solo tempo CPU supera già i 16,67 ms disponibili per 60 fps.

## Mesh residenti durante il trascinamento

Nella Release del 13 dicembre 2026 il percorso bgfx mantiene gli array locali condivisi e i buffer delle anteprime rigide. La matrice appartiene alla singola istanza nel fotogramma. Il renderer la applica ai vertici e ruota normali e tangenti prima del calcolo di profondità, sezione e contorni. La stessa mesh può comparire con pose diverse. Il percorso CPU resta disponibile senza bgfx. Quando i vincoli richiedono la rigenerazione della geometria restano necessarie nuove mesh. La conferma aggiorna ancora le B-rep esatte.

Il confronto usa lo stesso banco, le stesse copie e lo stesso display XWayland virtuale della prova precedente, con qualità fine, Vulkan sulla Quadro RTX 3000 e finestra 1280 × 800. Una istanza indica l’apertura diretta della copia del documento. Le altre scene usano istanze flessibili con movimento indipendente e conferme in sequenza. Sono misure di presentazione Qt. Il tempo CPU indicato è la mediana registrata dal renderer. La colonna P95 riporta il tempo entro cui si conclude il 95% degli intervalli tra fotogrammi.

| Scena | Triangoli | FPS | P95 ms | Max ms | CPU ms | Intervalli oltre 25 ms | Avvio ms | Conferma ms |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Diretta | 1 028 458 | 59,3 | 18,04 | 53,49 | 3,56 | 4/355 | 3 | 219 |
| 2 flessibili | 955 332 | 60,3 | 17,33 | 22,80 | 3,34 | 0/361 | 792 | 2 382 |
| 4 flessibili | 1 911 984 | 60,1 | 18,04 | 41,09 | 4,75 | 2/360 | 1 612 | 4 717 |
| 6 flessibili | 2 869 204 | 59,6 | 17,91 | 18,82 | 4,88 | 0/357 | 2 676 | 7 318 |
| 4 flessibili, 24 s | 1 911 984 | 60,5 | 17,77 | 21,51 | 4,68 | 0/1451 | 1 607 | 4 584 |

| Scena | RAM pronta | RAM in moto | RAM dopo | Picco RAM | Mesh GPU | Picco GPU campionato |
|---|---:|---:|---:|---:|---:|---:|
| Diretta | 891 | 790 | 935 | 1 052 | 145,8 | 440 |
| 2 flessibili | 909 | 1 185 | 1 459 | 1 786 | 140,2 | 440 |
| 4 flessibili | 1 052 | 1 611 | 2 135 | 2 659 | 280,5 | 588 |
| 6 flessibili | 1 266 | 2 143 | 2 880 | 3 404 | 420,9 | 966 |
| 4 flessibili, 24 s | 1 067 | 1 609 | 2 169 | 2 693 | 280,5 | 638 |

Memoria in MiB. Il picco video è il massimo dei campioni di memoria framebuffer del solo processo, rilevati con NVIDIA SMI durante l’intera prova, inclusi caricamento e conferma. Può non cogliere picchi brevi. Comprende le mesh e altre risorse grafiche. Le misure RAM sono RSS su Linux e il picco è VmHWM. Ogni sessione dura sei secondi di movimento, salvo l’ultima. La prova da 24 secondi non esclude perdite su sessioni più lunghe.

Dopo il caricamento iniziale, in 2889 fotogrammi misurati non sono stati rilevati caricamenti o ritiri di buffer statici, mancate corrispondenze nella cache o nuove tessellazioni. Restano dinamici gli elementi di interfaccia. L’errore massimo sul movimento e sulla posa confermata è stato 0,00000381 mm. La verifica grafica separata a qualità normale ha confrontato il risultato delle matrici con le coordinate trasformate sulla CPU per la stessa posa, a 1, 55 e di nuovo 1 pixel. Nelle sei immagini dirette e doppie nessun pixel ha superato una differenza cumulativa di 12 livelli sui tre canali RGB.

Con quattro istanze a qualità fine, a parità di triangoli, il banco passa da 15,5 a 60,1 fps e da 744 buffer statici creati e ritirati a zero durante sei secondi di movimento. Il tempo CPU mediano scende da 41,13 a 4,75 ms. Nella prova di 24 secondi, durante la fase stabile di trascinamento i campioni indicano circa 1.610 MiB di RAM e 572 MiB di memoria video. Il rilascio resta costoso, soprattutto per le conferme sequenziali e la memoria usata dalla rigenerazione dei corpi. Con sei istanze le conferme durano complessivamente 7,32 s e il picco di RAM raggiunge 3.404 MiB.

## Seconda versione di Astina

Durante le prove il file sul Desktop è cambiato. Il confronto storico sopra usa la copia iniziale di 33.069.092 byte. Le righe seguenti riguardano il documento da 107.999.854 byte copiato separatamente, con un applicatore diverso. In questa versione gli identificativi delle tre parti corrispondono. Il banco salta gli appoggi con dipendenze e muove **Coassiale 11**. Le istanze multiple sono collegate a una copia temporanea con geometrie incorporate. Il file originale non viene usato come destinazione di scrittura. Anche a qualità fine su questa seconda versione, il confronto CPU e GPU su sei fotogrammi a 1, 55 e di nuovo 1 pixel ha rispettato la stessa soglia RGB. Il renderer resta quello usato nella serie precedente. I dati della seconda versione non sono confrontabili direttamente con quelli della prima.

| Scena a qualità fine | Triangoli | FPS | P95 ms | Intervalli oltre 25 ms | RAM in moto MiB | Picco RAM MiB | Mesh GPU MiB | Picco GPU campionato MiB | Conferma ms |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Diretta | 1 112 184 | 60,7 | 20,02 | 0/363 | 1 148 | 1 522 | 163,1 | 463 | 796 |
| 2 flessibili | 1 180 065 | 50,6 | 38,85 | 45/303 | 2 258 | 3 665 | 182,9 | 551 | 8 610 |
| 2 flessibili, ripetizione | 1 180 065 | 59,3 | 19,05 | 4/355 | 2 291 | 3 701 | 182,9 | 632 | 8 258 |
| 4 flessibili | 2 359 161 | 60,4 | 18,76 | 0/362 | 3 920 | 5 935 | 365,6 | 875 | 16 531 |

Nessun nuovo buffer statico e nessuna nuova tessellazione nei 1387 fotogrammi di questa seconda serie. I 18 test di regressione selezionati sono passati anche dopo l’aggiornamento della selezione del componente nel banco.

La variabilità con due istanze resta da spiegare. Il calo iniziale a 50,6 fps non si è ripetuto nella seconda misura. Con quattro istanze la fase di avvio è durata 11,55 s e quella di conferma 16,53 s. Entrambe sono escluse dagli fps. Durante il moto sono stati campionati 681 MiB di memoria video per il processo e il picco di 875 MiB è stato rilevato in preparazione del gesto.

## Caricamento e rilascio del gizmo sui sottoassiemi flessibili

La sorgente risolta è condivisa dalle istanze dello stesso documento. La cache copre l’ultima sorgente usata per il gesto e viene svuotata dopo 30 secondi senza nuovi avvii. Il controllo riguarda anche le dipendenze annidate. La soluzione dei vincoli e le configurazioni restano separate per istanza. Le viste di lavoro costruiscono la geometria esatta senza preparare la scena. Le copie con lo stesso blocco di dati e una sola traslazione possono riutilizzare la triangolazione iniziale.

Al rilascio si propagano le modifiche attraverso le dipendenze. La raccolta esatta della singola istanza viene riutilizzata senza rileggerne il binario. Per un movimento rigido indipendente a un livello, quando la geometria di origine coincide con quella salvata e la topologia è stabile, si aggiornano i triangoli mobili e l’indice di selezione. Negli altri casi si mantiene la rigenerazione della mesh. Non è cambiato il formato dei file.

Prove Release sulla Quadro RTX 3000 con Vulkan e XWayland virtuale, 1280 × 800, qualità fine, sei secondi di movimento. Le prime righe confrontano la stessa sorgente da 108 MB della serie precedente. Le ultime usano una copia del Desktop da 89 MB. In entrambe le versioni si muove Coassiale 11. Le scene multiple fanno riferimento a una copia autonoma con le geometrie incorporate. Il banco applica gesti indipendenti in un fotogramma e conferma le istanze in sequenza.

Il caricamento include la preparazione della scena sintetica prima di mostrare la finestra, compresa la lettura del modello usato come riferimento. Non rappresenta il solo tempo di apertura nell’interfaccia. Questa misura non era disponibile nelle prove storiche. L’avvio comprende l’aggancio e il primo movimento. Il rilascio misura la conferma prima della successiva presentazione Qt.

| File e istanze | Caricamento s | Avvio s | Rilascio s | FPS | P95 ms | RAM in moto MiB | RAM dopo MiB | Picco RAM MiB | Picco GPU campionato MiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 108 MB ×2 prima | — | 5,755 | 8,610 | 50,6 | 38,85 | 2 258 | 3 276 | 3 665 | 551 |
| 108 MB ×2 prima, ripetizione | — | 5,754 | 8,258 | 59,3 | 19,05 | 2 291 | 3 298 | 3 701 | 632 |
| 108 MB ×2 ora | 6,79 | 2,855 | 2,470 | 59,5 | 17,75 | 1 719 | 2 033 | 2 416 | 632 |
| 108 MB ×4 prima | — | 11,548 | 16,531 | 60,4 | 18,76 | 3 920 | 5 379 | 5 935 | 875 |
| 108 MB ×4 ora | 6,83 | 2,922 | 4,919 | 59,1 | 17,73 | 2 169 | 2 878 | 3 336 | 682 |
| 89 MB diretta | 1,91 | 0,004 | 0,747 | 60,5 | 17,63 | 1 150 | 1 283 | 1 493 | 463 |
| 89 MB ×2 | 6,62 | 2,668 | 2,450 | 59,3 | 17,81 | 1 695 | 2 002 | 2 386 | 551 |
| 89 MB ×4 | 6,71 | 2,910 | 4,805 | 60,5 | 17,55 | 2 119 | 2 843 | 3 300 | 682 |

La memoria di processo è RSS e il picco è VmHWM. NVIDIA SMI ha campionato la memoria video del solo processo di prova. La voce GPU non va sommata alla RAM. Sono prove brevi su una singola macchina.

La cronologia conserva dati di importazione, pose, vincoli e B-rep. Non trattiene le mesh rigenerabili dei corpi flessibili. Quando una geometria coincide con quella attiva, Annulla e Ripristina recuperano il display esistente. Per gli stadi cambiati la mesh si ricostruisce anche con la sorgente offline. In una verifica strumentata a parte sul file da 89 MB, i quattro display sostituiti avevano complessivamente 170.224.992 byte di vertici e normali. Nei quattro snapshot della cronologia ne risultavano zero. Il conteggio riguarda solo quei due array e non equivale a una misura della memoria totale della cronologia. Quattro annullamenti e quattro ripristini hanno recuperato le pose attese. Per ripetere la verifica delle pose si può aggiungere FORGECAD_GIZMO_UNDO=1 al comando del banco su file con più istanze. Superati i 20 test selezionati.

Con quattro istanze da 108 MB l’avvio del gesto è diminuito del 74,7%, il rilascio del 70,2% e il picco di RAM del 43,8%. Il riuso della triangolazione nelle copie traslate ha portato i triangoli per fotogramma da 2.359.161 a 2.364.236 a parità di qualità fine. L’apertura del solo documento da 89 MB ha richiesto 1,91 s nel banco. Per quattro istanze da 89 MB nessuno dei 362 intervalli ha superato i 25 ms. Restano percepibili i tempi di preparazione e conferma sequenziale. La ricostruzione delle mesh al ripristino degli stadi modificati comporta lavoro aggiuntivo per Annulla e Ripristina.

## 13 dicembre 2026 · Apertura e conferma asincrona

Prova Release a qualità Fine, bgfx Vulkan su Quadro RTX 3000, 1280 × 800 in una sessione XWayland isolata. Copia di AssiemeAstina.asm da 89.249.266 byte, SHA-256 `d4f651a0c490e1db28e9c69ee08fa0876e55e21a5894ffec31f0a8c7116dd038`. Il banco multiplo usa la stessa geometria con i riferimenti esterni congelati e una guida coassiale indipendente per istanza. Questo isola il costo del movimento dal controllo dei file collegati.

### Perché la vista si bloccava appena aperta

Una sonda Qt fuori schermo ha cronometrato la lettura dei metadati (79 ms), il caricamento completo (714 ms) e la preparazione della vista (1.288 ms). A questi tempi si aggiungeva il primo controllo di PartMonitor. Il timer da 900 ms chiamava refreshLinkedPart per ogni sorgente. readSolids ricostruiva la parte in una vista nascosta anche quando il contenuto era identico. runWhileResponsive esegue direttamente il lavoro per una finestra nascosta. Nella sonda Applicatore4.prt ha richiesto 20.986 ms, CT0578.prt 8.109 ms e capsula.prt 4 ms. Nessuna istanza è cambiata. Queste durate per fase non misurano il tempo complessivo di avvio della finestra principale.

Ora la prima verifica automatica dei PRT usa un processo ForgeCAD fuori schermo alla volta. Confronta impronte SHA-256 della rappresentazione risolta, inclusi identità e riferimenti topologici. Il controllo si ripete se la sorgente cambia durante il calcolo. File diversi o illeggibili, aggiornamento manuale, modifiche successive e collegamenti ASM seguono il percorso ordinario di rigenerazione e possono ancora occupare l'interfaccia. La lettura iniziale dell'ASM e la costruzione della prima scena restano sincrone.

Nella sonda con il monitor attivo, durante i tre controlli sono state osservate 2.068 rotazioni in 33,3 s con timer da 16 ms e intervallo massimo di 51 ms. In una seconda prova contemporanea alle compilazioni, il processo di verifica ha raggiunto 376 MiB RSS, la somma campionata dei due processi 1.029 MiB (possibili pagine condivise). È una misura separata dalla prova GPU.

### Rilascio del gizmo

La vista mantiene l'anteprima durante la rigenerazione delle pose vincolate indipendenti e dei sottoassiemi flessibili con percorso di trasformazioni verificato. Le conferme inviate nello stesso giro del ciclo eventi lavorano su copie private con al massimo due istanze in parallelo. La pubblicazione avviene una sola volta sul thread Qt dopo il successo di tutti i calcoli. Se cambia il documento, il risultato obsoleto viene scartato. Il banco invia più pose nello stesso giro, mentre il gesto normale comanda una sola maniglia. La creazione di una posa libera diretta, le catene chiuse dirette e le dipendenze complesse come gli schizzi associati conservano il percorso sincrono.

| Astina | FPS | p95 ms | Invio ms | Conferma s | Rotazioni | Ciclo max ms | RSS in moto / dopo / picco MiB | VRAM max MiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Diretta | 56,8 | 17,65 | <1 | 0,888 | 50 | 67 | 1112 / 1245 / 1455 | 465 |
| 2 flessibili | 58,8 | 17,90 | <1 | 2,511 | 154 | 11 | 1699 / 2052 / 2446 | 551 |
| 4 flessibili | 59,1 | 17,77 | <1 | 3,297 | 199 | 26 | 2115 / 2931 / 3396 | 844 |

FPS e percentile riguardano sei secondi di trascinamento. Invio misura il ritorno dal gestore di rilascio, conferma include l'attesa della nuova geometria e l'applicazione del gruppo. Rotazioni conta gli eventi mouse che hanno modificato la proiezione durante la conferma. Ciclo max misura la chiamata più lunga a processEvents con attesa di 1 ms, escluso il ridisegno successivo. RSS di picco da VmHWM prima delle prove di cronologia. VRAM da NVIDIA SMI per il processo sull'intera esecuzione, incluso Annulla e Ripristina. Con quattro istanze durante il gesto erano campionati 682 MiB di VRAM.

Errore massimo di spostamento 0,000004 mm. Nessuna nuova tassellazione o mancata corrispondenza nella cache delle mesh durante il gesto. Un solo Annulla e un solo Ripristina hanno restituito tutte le pose per due e quattro istanze. Con quattro istanze i tempi sono stati 0,942 e 3,107 s. Rispetto alla precedente prova a quattro istanze la conferma è scesa da 4,805 a 3,297 s e la RAM di picco è aumentata di 96 MiB. Il primo aggancio richiede ancora circa 3 s. Nella prima variante asincrona la ripresa della faccia selezionata sul thread Qt provocava una pausa di 517 ms. Anche questa operazione ora usa il worker.

Durante il trascinamento diretto si è osservato un intervallo isolato di 365,9 ms. Nelle due ripetizioni la media è stata 60,5 fps, con massimi rispettivamente di 22,01 e 19,65 ms e conferme di 904 e 890 ms. La causa dello scatto isolato resta da identificare. Con due e quattro istanze sono stati registrati rispettivamente 8 e 3 intervalli sopra 25 ms. La prova non garantisce assenza di scatti su altre scene o configurazioni.

Compilati applicazione e runner Release. Superati 20 test CTest selezionati inclusi errori di gruppo, invalidazione della conferma e Annulla. Mappa aggiornata e collegamenti verificati in entrambe le direzioni.


## 13 dicembre 2026 · Primo aggancio e storia dipendente

Le prove usano la stessa copia di AssiemeAstina.asm da 89 MB della sezione precedente. Release Linux, qualità Fine, bgfx Vulkan su Quadro RTX 3000, 1280 × 800, sei secondi di trascinamento per esecuzione. La prova diretta usa la copia del file del Desktop. I gruppi usano la geometria di Astina con collegamenti esterni congelati e istanze flessibili con moto coassiale indipendente.

L'aggancio comprende selezione, preparazione delle istanze e primo movimento. Il banco ha tre modalità per il gruppo di quattro.

- Dopo l'inserimento la vista riusa il modello risolto e la mappa delle entità della raccolta per tutte le copie identiche. Il tempo di riuso si rinnova per 30 secondi a ogni presa. Il controllo dei file annidati invalida la cache se cambia una sorgente.
- Con `FORGECAD_GIZMO_REOPEN=1` il banco passa per un documento vuoto e ricarica in memoria lo stato del gruppo. Questo elimina la cache di inserimento. Durante il caricamento vengono preparati i dati del primo assieme flessibile idoneo. La preparazione anticipata è limitata a importazioni e trasformazioni con B-rep native complete, senza pose interne, schizzi o ulteriori file collegati. Prima del riuso viene confrontato il contenuto binario di tutta l'istanza. La prova esclude l'apertura del file padre da disco e la gestione dell'accesso.
- Con `FORGECAD_GIZMO_COLD=1` il banco elimina la cache immediatamente prima di selezionare la prima istanza. Questo include il costo di rilascio del modello precedente e forza il caricamento sincrono. Anche con preparazione anticipata, una presa prima del completamento può richiedere il percorso ordinario.

| Scena | Preparazione scena s | Aggancio ms | FPS | p95 ms | Conferma s | Rotazioni | Ciclo max ms | RSS pronta / gesto / dopo / picco MiB | VRAM max MiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Diretta | 1,951 | 4 | 60,5 | 18,07 | 1,214 | 71 | 64 | 1246 / 1120 / 1269 / 1480 | 463 |
| Diretta con schizzo | 2,784 | 4 | 60,5 | 18,05 | 0,885 | 51 | 61 | 1224 / 1122 / 1267 / 1468 | 463 |
| 2 dopo inserimento | 6,793 | 48 | 60,5 | 17,52 | 2,173 | 126 | 128 | 1679 / 1654 / 2040 / 2446 | 551 |
| 4 dopo inserimento | 6,919 | 99 | 60,0 | 17,72 | 3,363 | 202 | 54 | 2003 / 2090 / 2884 / 3369 | 746 |
| 4 dopo ricaricamento | 6,847 | 101 | 60,6 | 17,66 | 3,191 | 193 | 17 | 1984 / 2143 / 2904 / 3368 | 777 |
| 4 con cache svuotata | 7,010 | 3055 | 60,7 | 17,84 | 3,464 | 209 | 20 | 1985 / 2282 / 3050 / 3535 | 746 |

Rispetto ai 2.996 ms della versione precedente, l'aggancio dopo inserimento con quattro copie è diminuito del 96,7%. La memoria residente prima dell'aggancio è aumentata di 418 MiB. Il campionamento della VRAM comprende le prove di cronologia. Il picco RSS è VmHWM prima di Annulla. Gli intervalli del ciclo eventi misurano le chiamate di elaborazione durante la conferma, escluso il ridisegno successivo. Su quattro copie il massimo intervallo fra fotogrammi durante il gesto è stato di 42,49 ms, con 2 intervalli sopra 25 ms su 360 fotogrammi. Le prove sono brevi e i massimi possono variare.

Il gestore di rilascio ha restituito il controllo in meno di 1 ms in ogni scena. La durata completa della conferma è riportata separatamente. Nessuna nuova tassellazione o mancata corrispondenza nella cache delle mesh durante il trascinamento. Un singolo Annulla e un singolo Ripristina hanno restituito l'intero gruppo in tutte le prove multiple. Errore massimo della traiettoria inferiore a 0,001 mm.

### Dipendenze complesse

Il worker segue l'ordine della storia, aggiorna gli appoggi, ricalcola gli schizzi associativi e costruisce le lavorazioni dipendenti, comprese copie e scale. La conferma della catena chiusa dal gizmo riunisce le aste. Ogni gruppo viene pubblicato solo se tutti i calcoli riescono. Se più job vogliono scrivere lo stesso stadio o lo stesso schizzo, il gruppo è annullato. Le ripetizioni, i ponti 3D con percorsi di schizzo da rimappare e le storie parziali mantengono il rigeneratore ordinario. La creazione di una nuova posa libera diretta e l'anteprima complessa senza separazione delle mesh possono ancora richiedere il thread GUI.

Con `FORGECAD_GIZMO_SUPPORT=1` la prova aggiunge in memoria uno schizzo sulla faccia piana della guida coassiale e controlla che il piano segua la stessa corsa Z del componente. Il test automatico confronta la B-rep di una copia seguita da scala con la rigenerazione completa e controlla il ripristino con Annulla.

# ForgeCAD · Priorità 4 · Raccordi e RAM

20 dicembre 2026. Linux x86-64, Intel Xeon W-10885M, 8 core e 16 thread, glibc 2.44, GCC 16.2.1, CMake 4.5.2, build Release. Base locale della priorità 4 dopo i punti 1–3, su main a partire da `5fba53e`.

## Tempi e memoria prima e dopo

La tabella confronta la build subito precedente alla priorità 4 e quella ricompilata. Mediane di dodici processi per documento e versione, ricostruzione forzata su CPU e Qt offscreen. I tempi sono in millisecondi, il picco RSS in MiB.

| Documento | Apertura, ms | Δ apertura | Solo raccordi, ms | Δ raccordi | Picco RSS, MiB | Δ MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Piastra.prt | 275,20 → 181,58 | -34,0% | 217,00 → 122,50 | -43,5% | 104,06 → 102,01 | -2,06 |
| girante.prt | 3.251,29 → 2.892,32 | -11,0% | 2.560,00 → 2.223,50 | -13,1% | 268,91 → 261,02 | -7,89 |

Il solo Raccordo 10 della girante passa da 1.260,50 a 1.202,00 ms (-4,6%). Il costo di tutti i raccordi è la somma per processo delle durate intere delle lavorazioni. I tempi dell’apertura includono lettura, ricostruzione e preparazione delle mesh. Il picco RSS è il massimo di tutto il processo misurato da GNU time, comprese le verifiche successive. Le differenze sono calcolate prima dell’arrotondamento.

Le prove usano copie dei due modelli. Sono state confrontate anche le build storiche precedenti ai punti 1–3. Sono state eseguite due rotazioni di tutte le sei permutazioni delle tre build, mantenendo lo stesso percorso di esecuzione. Nessuna suite di regressione in parallelo alle misure principali.

### Controllo dello scarto storico sul picco RSS

| Documento | Prima di 1–3 | Dopo 1–3 | Dopo 4 | Δ punti 1–3 | Δ punto 4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Piastra | 102,66 | 104,06 | 102,01 | +1,40 | -2,06 |
| girante | 269,08 | 268,91 | 261,02 | -0,17 | -7,89 |

Per Piastra l’intervallo empirico sulla differenza di picco tra le due build storiche va da -0,78 a 6,24 MiB. Per la priorità 4 va da -6,55 a -0,35 MiB. Per girante l’intervallo empirico sulla differenza di picco tra le due build storiche va da -3,48 a 8,36 MiB. Per la priorità 4 va da -9,63 a -0,07 MiB. Sono i percentili 2,5 e 97,5 di 20.000 ricampionamenti delle dodici terne, con rimpiazzo. Servono a valutare la dispersione su questa macchina.

## Da dove vengono i circa 6 MiB

Nel confronto originario fra la prima integrazione e i punti 1–3, su dieci coppie, il picco RSS era salito di 5,74 MiB sulla Piastra e di 6,05 MiB sulla girante. Le prove successive separano il contenuto ancora allocato, le pagine libere conservate dalle arene di glibc e i buffer temporanei della verifica.

### Dopo la mesh e prima delle firme

Mediane in MiB su sei esecuzioni per documento e libreria, con lo stesso codice applicativo strumentato, le sei permutazioni dell’ordine e nessuna richiesta di rilascio. La colonna “occupata” riporta `mallinfo2().uordblks`. A questo punto le allocazioni separate tramite mmap rilevate da glibc hanno mediana zero. Il valore RSS include anche librerie, codice e pagine libere residenti. Alcuni byte liberi nelle arene possono già essere fuori dalla RAM.

| Documento | Versione | Occupata | Libera nelle arene | RSS in quel momento |
|---|---|---:|---:|---:|
| Piastra | Prima di 1–3 | 23,32 | 34,11 | 94,77 |
| Piastra | Dopo 1–3 | 23,31 | 34,71 | 94,42 |
| Piastra | Dopo 4 | 23,00 | 35,56 | 94,74 |
| girante | Prima di 1–3 | 81,33 | 132,46 | 244,51 |
| girante | Dopo 1–3 | 81,33 | 131,36 | 245,46 |
| girante | Dopo 4 | 78,42 | 131,90 | 242,54 |

In queste misure i punti 1–3 lasciano quasi invariati i byte occupati a parità di fase. La priorità 4 li riduce di 0,31 MiB sulla Piastra e 2,91 MiB sulla girante. Sulla girante, nelle sei esecuzioni della versione dopo 1–3, tra minimo e massimo l’occupato differisce di soli 0,013 MiB, lo spazio libero nelle arene di 12,42 MiB. La lettura del documento aveva già lasciato circa 141 MiB liberi nelle arene prima della ricostruzione. Il riuso delle pagine dipende anche dalla sequenza delle allocazioni nei thread.

**Verifica di rilascio.** Su altre sei esecuzioni per versione la sola sonda Linux ha chiamato `malloc_trim(0)` subito dopo la mesh. La mediana della riduzione RSS misurata nella stessa esecuzione è 17,53 MiB sulla Piastra e 76,67 MiB sulla girante dopo le priorità 1–3. Con la priorità 4 è rispettivamente 17,44 e 80,01 MiB. La quantità occupata rimane pressoché invariata. Sono pagine recuperabili in quell’istante. Questa chiamata non riduce retroattivamente il picco, può comportare nuovo lavoro alle successive allocazioni e non è stata inserita nel prodotto.

**Effetto della verifica.** Il timer di apertura termina prima di serializzare i corpi e la mesh per il confronto delle firme. Il misuratore RSS del processo continua fino all’uscita. Senza rilascio esplicito, dopo i punti 1–3, alla serializzazione dell’ultimo corpo della girante si osservano circa 25,11 MiB di allocazioni mappate. Il buffer della firma della mesh occupa temporaneamente altri 8 MiB in una fase diversa, su entrambi i documenti. Rispetto alla fine della mesh, l’incremento mediano del massimo campionato nelle verifiche successive è 1,64 MiB sulla Piastra e 16,90 MiB sulla girante. Le quantità si riferiscono a fasi e contatori diversi e non vanno sommate.

**Conclusione.** Il precedente +6 MiB è compatibile con la variabilità delle pagine trattenute da glibc e con il lavoro temporaneo successivo al caricamento. Non emerge un incremento permanente di 6 MiB nelle strutture dei classificatori. Non erano disponibili le misure per fase dei processi originari, quindi non si può attribuire l’intero scarto storico a una singola allocazione. Le prove riguardano processi di breve durata. Restano da misurare sessioni lunghe con aperture, chiusure, modifiche e annullamenti. Al punto 6 conviene distinguere sempre RSS a fine caricamento, byte effettivamente allocati, pagine recuperabili e massimo del banco di prova.

## Risultati per intervento

Quattro rotazioni su eseguibili separati. Tempi di apertura in ms. Le due build intermedie isolano prima il filtro poi, in aggiunta, la gestione dei lotti, dei vettori e delle proiezioni ripetute. La versione completa aggiunge il riuso delle verifiche. La serie principale sopra è più estesa.

| Modello | Base | + Tangenza | + Lotti e memoria | + Riuso |
| --- | ---: | ---: | ---: | ---: |
| Piastra | 275,04 | 239,14 | 180,68 | 183,13 |
| girante | 3.261,32 | 3.250,04 | 2.971,80 | 3.074,42 |

Il confronto breve mostra un aumento di apertura all’ultimo passaggio per entrambi i modelli. Sulla Piastra il picco della build intermedia è 94,14 MiB contro 107,59 MiB nella finale in questa serie. Per verificare il contributo del solo riuso sono state quindi realizzate altre otto coppie alternando due eseguibili con identico ordine di collegamento dei moduli. Le quattro rotazioni iniziali restano nella tabella e nei dati.

| Solo riuso, otto coppie | Apertura, ms | Raccordi, ms | Picco RSS, MiB |
| --- | ---: | ---: | ---: |
| Piastra | 182,70 → 181,96 | 124,00 → 122,00 | 102,05 → 98,41 |
| girante | 2.981,48 → 2.889,90 | 2.302,00 → 2.224,00 | 264,02 → 261,28 |

Il confronto controllato indica un beneficio più chiaro sulla girante, con 78 ms mediani in meno per i raccordi. Sulla Piastra i 2 ms di differenza hanno un peso ridotto. Il confronto riguarda insieme la raccolta e il riuso delle misure.

### Fasi dei raccordi

Mediana di otto coppie di profili esterni. Due dei primi quattro profili di partenza sul Raccordo 10 hanno superato 1,7 s. Si sono aggiunte quattro coppie per ridurre la sensibilità a queste oscillazioni, conservando tutti i risultati. Tempi esclusivi del coordinatore in ms, incluse le attese dei worker. Le mediane dei singoli tempi possono non sommarsi al totale.

| Fase | Piastra | girante | Solo Raccordo 10 |
| --- | ---: | ---: | ---: |
| Totale | 218,38 → 123,61 | 2.564,05 → 2.219,61 | 1.259,68 → 1.195,48 |
| Box e precontrolli | 1,47 → 1,55 | 99,73 → 104,83 | 20,18 → 21,39 |
| Riferimenti | 2,99 → 2,88 | 84,72 → 89,64 | 20,10 → 20,72 |
| Selezione dei percorsi | 20,73 → 7,16 | 129,80 → 133,81 | 37,65 → 39,61 |
| Catene | 0,97 → 0,98 | 182,02 → 181,75 | 67,01 → 67,44 |
| Divisione dei tratti | 1,07 → 1,04 | 478,62 → 478,32 | 255,48 → 255,58 |
| Estremi | 0,23 → 0,23 | 204,83 → 203,02 | 109,77 → 108,97 |
| Fit delle superfici | 11,90 → 11,54 | 185,42 → 185,45 | 164,67 → 165,53 |
| Curve parametriche | 10,69 → 10,79 | 441,33 → 364,42 | 308,23 → 303,13 |
| Controllo scarti | 14,62 → 14,45 | 118,41 → 118,10 | 58,53 → 58,63 |
| Tagli booleani | 81,20 → 43,57 | 0,00 → 0,00 | 0,00 → 0,00 |
| Validazione geometrica | 50,83 → 7,97 | 338,64 → 60,22 | 93,06 → 22,53 |
| Genealogia | 0,03 → 0,03 | 0,20 → 0,17 | 0,01 → 0,01 |

Il guadagno principale sulla girante proviene dalla validazione geometrica. Il costo delle divisioni dei tratti rimane intorno a 478 ms. Nella serie principale l’apertura è stata più rapida in 12 confronti su 12 per la Piastra e in 10 su 12 per la girante. Il picco RSS è sceso in 9 e 10 confronti su 12 rispettivamente. Le differenze di memoria delle singole varianti vanno lette insieme alla variabilità delle arene.

## Cosa cambia nel kernel

**Tagli booleani della Piastra.** In `fk_boolean.cpp` e `fk_boolean_boundary.h/.cpp` il calcolo dei tagli evita il tracciamento del parallelo tangente quando il piano è esattamente all’estremo assiale del toro. La quota del toro lungo l’asse varia fra il centro meno il raggio minore e il centro più il raggio minore. Ai due estremi il contatto non attraversa la superficie. Il controllo è simmetrico e ristretto agli assi cartesiani esatti, con la componente assiale di entrambe le direzioni del piano e del piano equatoriale nulla. Dopo aver ordinato le quote per modulo, si verifica anche il residuo della sottrazione. Una quota quasi tangente che arrotonda allo stesso valore continua sul percorso generale. L’operazione di sezione mantiene il percorso originale.

I quattro raccordi della Piastra producono 1.022 coppie teoriche. La ricerca tramite box ne lascia 240, l’affinamento già presente ne conserva 240. Il nuovo controllo evita cinque tracciamenti, quattro nel Raccordo 5 e uno nel Raccordo 9. Rimangono 235 coppie inviate al calcolo, 70 con archi, 79 archi prima della raccolta dei tagli e nessuna ripetizione. Fra le cinque coppie escluse una sola richiedeva circa 56 ms in una prova diagnostica. I tempi delle coppie parallele non si sommano.

**Carico effettivo delle spline.** In `fk_pcurve.cpp` i lotti da 8 a 63 fin mancanti con almeno quattro supporti B-spline, contati per fin, possono impiegare fino a otto thread, senza superare il numero di supporti onerosi e quello dei thread disponibili. In `fk_body_check.cpp` i controlli su corpi da 32 a 255 spigoli con almeno otto curve B-spline adottano lo stesso limite di otto. Le soglie precedenti per i lotti grandi restano attive. I lavori parallelizzati conservano l’ordine delle assegnazioni, delle eccezioni e delle segnalazioni. `parallelFor` evita il parallelismo annidato e propaga precisione e annullamento. Le soglie sono scelte empiriche per questi carichi.

**Memoria di costruzione.** I nodi di Hermite vengono compattati nello stesso vettore, preservando il primo valore valido di ogni parametro. Per le spline cubiche si riserva spazio per 3n − 2 poli e 3n + 2 nodi. Anche il ripiego lineare usa la lunghezza disponibile alla fine del raffinamento. Per i due fit lineari più grandi del Raccordo 10 le capacità totali dei soli vettori di poli e nodi scendono da 3.145.728 a 1.997.960 byte. Nella girante la somma sulle 72 costruzioni oltre 1.000 poli passa da 8.373.344 a 5.611.816 byte. I valori indicano capacità cumulative. Il picco dipende anche dalla durata di vita dei vettori.

**Riuso entro il singolo raccordo.** Lo studio allegato propone di adattare la rappresentazione al lavoro e alla possibilità di riuso. In `fk_blend_surface.cpp` il primo passaggio conserva le curve esistenti. Si ritenta dopo la misura degli scarti soltanto se restano curve mancanti. Si evitano inoltre la doppia valutazione del lato iniziale e la seconda proiezione sulla medesima cucitura. Si conservano la continuazione numerica, la ricerca degli attraversamenti e il controllo del corpo.

In `fk_pcurve_checks.h`, `fk_pcurve.cpp` e `fk_body_check.cpp` una tabella locale conserva il limite misurato sui fit nuovi con almeno 256 poli già entro la tolleranza dello spigolo. Su ciascuno degli stessi intervalli di nodo gli otto sottointervalli del controllo corrispondono agli indici pari dei sedici del fit. La misura può evitare il ricalcolo solo sullo stesso corpo, alla stessa precisione, con supporto, curva 3D, curva parametrica, intervallo, versi e scarto dichiarato invariati. Viene verificato il budget effettivo corrente dello spigolo anche se è stato aggiornato tra le due fasi. Il controllo completo rimane disponibile per ogni altro caso e per le chiamate pubbliche a `checkBody`. Il riuso riguarda esclusivamente questi campioni, senza alcuna certificazione continua o modifica delle tolleranze. I riferimenti alle geometrie immutabili scadono alla fine del raccordo.

Sul Raccordo 10 erano già presenti 496 curve su 680. Il primo passaggio costruisce le 184 mancanti. Il passaggio che prima ripercorreva le 680 fin senza produrre nuove curve viene evitato. Le misure riutilizzate sono 32 per questo raccordo, incluse le curve con 41.182 e 42.065 poli. In totale si riusano 114 misure sulla girante e 16 sulla Piastra. Nella girante il numero di fin esaminate dalle chiamate di preparazione delle curve durante i raccordi scende da 6.962 a 4.736, a parità di 516 curve richieste. Ogni visita è contata, anche se riguarda una fin già vista in un’altra lavorazione.

## Collaudo e limiti

- Ricompilati il kernel, ForgeCAD, gli eseguibili di test e l’anteprima ribbon. Le impronte verificano che i due gruppi CTest usino la stessa libreria. La build presenta avvisi in altri sorgenti di test, tra cui inizializzatori mancanti e chiamate Qt deprecate.
- 278 voci distinte di CTest, compresa la suite generale del kernel con 615 prove interne. Fra le altre 277, 276 sono passate su Qt offscreen. Il test OpenGL saltato su offscreen è stato superato sul sistema Wayland. Verificate le impronte di tre modelli esterni.
- In `kernel/tests/test_adaptive_faces.cpp` tre nuovi test coprono tangenza esatta e quasi tangenza, cambi dei dati del fit, ordine delle diagnostiche, precisione, annullamento e uguaglianza binaria dei percorsi seriale e adattivo. Tutte le 14 prove del gruppo superate per 32 volte consecutive.
- 39 prove con AddressSanitizer, UndefinedBehaviorSanitizer e LeakSanitizer sui moduli interessati, incluso il codice booleano. Il resto della libreria era in Release. Il rilevamento delle perdite è stato eseguito sul sistema ospite.
- 36 operazioni sintetiche con raccordi e smussi, bordi adiacenti, percorsi generali e analitici, più raggi e due precisioni. Corpi binari e genealogie di facce, spigoli e vertici identici fra le due versioni. Controllate anche triangolazione, validazione e cancellazione.
- Le 72 aperture della serie principale, le 32 delle varianti incrementali, le 32 sul riuso isolato, le 32 con profilo delle fasi e le 72 delle due serie di memoria conservano le firme SHA-256 dei corpi e delle mesh visibili. Su Piastra sono stati verificati 7 corpi e 33.546 triangoli, su girante 10 corpi e 37.647 triangoli. L’ordine di verifica delle impronte è esterno al timer di apertura.
- Mappa di architettura aggiornata e controllata con `tools/generate_architecture.py`, 467 unità senza diagnostiche, 956 file, 14.248 relazioni. Controllati inclusioni, chiamate e riferimenti per i moduli interessati. Nessun cambiamento del formato dei documenti o delle impostazioni di memoria del sistema.
- I risultati descrivono questa macchina e i casi misurati. Sono ancora da verificare altri insiemi di STEP e documenti nativi, sessioni lunghe, carichi in parallelo su altri processori, GPU, Windows e macOS. La divisione dei tratti della girante richiede ancora attenzione. Restano aperti gli errori precedenti su Applicatore e Ciotola registrati nel progetto. La verifica delle impronte riguarda l’integrità dei file. Nessun commit o invio remoto.

## Prossimo punto dell’indice

La priorità 5 riguarda gli indici adattivi di adiacenza. Nel lavoro successivo conviene misurare il numero di richieste per vertice su ciascun corpo immutabile e il costo delle visite dirette, specialmente sulle cuciture. La decisione di costruire un indice dipenderà dal beneficio osservato rispetto al suo costo in tempo e memoria. Per la priorità 6 restano necessarie misure distinte di memoria effettivamente occupata, RSS e cache riutilizzabili.

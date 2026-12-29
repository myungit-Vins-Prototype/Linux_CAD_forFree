# Raccordo 39 del collettore

29 dicembre 2026 · Linux Release. Prove sulle copie dei documenti
con parametri cambiati solo in memoria.

## Attraversamento segnalato a R2,3

La copia di exhaustMainfold.prt pesa 10.608 byte e ha SHA-256
`b3a2e0c7cd6ae5fdcb4f20227a477e0da19a788d44eb669bb07b39b4571e47d6`.
Il raggio salvato è 2,2 mm. La posizione 39 della storia usa 22 spigoli.
Un secondo Raccordo 39 alla posizione 42 conserva R3.

Nella versione a251eb7 l'intersezione dello spigolo 288 col cono
della faccia 14 è a u = π, v = 46,8998882955. Il punto 3D dista
7,05735 mm dal bordo più vicino. La classificazione cambiava da
interna a esterna con una variazione di un miliardesimo di radiante
in u, in entrambe le direzioni.

Le due curve parametriche incidenti nello stesso vertice degli spigoli
108 e 109 terminano a u = 3,141592653652 e 3,141592653402. La
differenza sul supporto è circa 1,4 × 10⁻⁸ mm. La prima perturbazione
della semiretta rimaneva nel varco e mancava un attraversamento.
La classificazione ora esclude a ogni tentativo l'intervallo effettivo
fra le immagini dello stesso vertice, riportate nello stesso periodo.
Restano distinti i cammini intenzionali ai poli. Il cilindro finito mantiene
il controllo bilaterale già presente,
che richiede un ingresso e un’uscita anche quando ogni tentativo
cade fra le due immagini di un bordo tollerante. Il controllo degli
intervalli vale anche
per la classificazione preparata e per le altre superfici periodiche.

Il controllo di attraversamento rimane attivo. Il nuovo test in memoria
usa un tronco di cono con la discontinuità sulla cucitura, verifica il
volume analitico, l'interno, il bordo ed entrambi i prolungamenti
in due pose con rilettura. Fallivano 12 controlli prima della correzione.

## Prove sul documento

La versione finale supera 20 ricostruzioni su 20 da R2,21 a R2,40
a passi di 0,01 mm. In ciascuna delle 20 prove la storia arriva
fino alla funzione 54 senza errori, comprese le 15 lavorazioni
successive a Raccordo 39. La prova copre i raggi campionati.

La costruzione a R2,3 ha volume 1.140.329,951640 mm³ dopo il raccordo
e 1.130.177,866211 mm³ dopo Smusso 56. La ricostruzione esplicita
termina senza errori su 54 funzioni.

Sul corpo prima del raccordo sono stati verificati anche R2,211,
2,215, 2,224, 2,225, 2,226, 2,245, 2,275, 2,305, 2,345, 2,385 e
2,399 mm. Tutti i risultati hanno 128 facce e superano il controllo
del corpo riletto. Questa prova aggiuntiva riguarda il singolo
raccordo. A 2,5 e 3 mm il kernel continua a rifiutare la sezione.
La legittimità geometrica di questi due rifiuti resta da stabilire.

## Ricostruzione e proprietà di massa

La ricostruzione del collettore ripeteva le booleane di Raccordo 43
in sistemi di riferimento diversi. I 39 spigoli con tolleranza superiore
alla risoluzione lineare erano già presenti. Lo scarto massimo era
4,3033 × 10⁻⁷ mm sia prima sia dopo la lavorazione. La nuova verifica
richiede per ciascun tratto l'identità di curva 3D, intervallo,
tolleranza, supporti e curve parametriche su entrambi i lati. Ogni
corrispondenza è utilizzata una sola volta. Se tutti gli scarti sono
ereditati, il kernel evita le ripetizioni per migliorare la precisione.
I tentativi di recupero delle costruzioni fallite restano disponibili.

In Fionda la lavorazione più lenta è Svuota 1. Il costo comune
dell'audit è l'integrazione delle proprietà di massa su grandi
superfici. Nel collettore pesano soprattutto le spline degli sweep
e i bordi con molte campate, in Fionda le parallele delle superfici
di riempimento. Ora anche le lunghe tracce sulle parallele vengono
ripartite fra i lavoratori mantenendo l'ordine delle somme. Per le
derivate seconde bicubiche si riutilizzano i poli della riga e per
il primo ordine delle parallele si deriva direttamente la normale.

Nella quadratura vettoriale la verifica completa dei prodotti
subnormali rimane attiva quando ci sono campioni non nulli inferiori
in modulo a 2⁻⁹⁵⁰. Negli altri casi le somme di coppie sono multipli
di 2⁻¹⁰⁰² e il peso minimo supera 2⁻⁷. Non occorre riscorrere tutti
i campioni. Rimangono i recuperi per semiampiezze subnormali
arrotondate, overflow e risultati non finiti.

Le sonde di confronto su 130.378 valutazioni di superficie e 38.208
quadrature hanno dato gli stessi valori binari ed esiti, incluse le
eccezioni. Il calcolo mantiene tutte le componenti di massa. Su due
facce spline di Fionda una sonda con suddivisione aggiuntiva ai nodi
ha variato il contributo al volume di circa 0,000729 mm³ per faccia.
La [verifica indipendente successiva](massa-nurbs.md) ha isolato lo
scarto e documenta la correzione. Le misure di questa pagina restano
quelle precedenti alla modifica della partizione.

## Protocollo delle misure

Fionda.prt pesa 4.136 byte e ha SHA-256
`0a3478c1c202869262b3a709a9a4424a2052dde38ba1ea6ffff599a8b0487ca1`.
Entrambi i documenti differiscono da quelli del [22 dicembre](velocita-fionda.md).
Gli 8,888 s di quel rapporto riguardavano la sola ricostruzione del
collettore. La prova attuale distingue caricamento con prima costruzione,
ricostruzione esplicita e proprietà di massa di tutti i solidi
intermedi con precisione relativa 10⁻⁸. Ogni esecuzione parte in un
nuovo processo Qt fuori schermo, senza mesh anticipate e senza GPU.
La prova iniziale sul collettore ha misurato 27,59 + 30,15 + 89,27 s
con 1.174 s complessivi di CPU. Su Fionda 8,55 + 8,63 + 11,14 s.

## Confronto a macchina libera

Una misura per versione e per documento sulla stessa macchina, in
sequenza dopo gli altri test. Tempi reali in secondi, ultima colonna
in secondi di CPU cumulati fra i thread. Il totale include la copia
dello stato del documento, inferiore a 1 ms. I valori sono una
misura locale, non una mediana.

| Documento e kernel | Caricamento | Ricostruzione | Masse | Totale | CPU totale |
|---|---:|---:|---:|---:|---:|
| Collettore R2,2 · a251eb7 | 24,974 | 24,909 | 66,268 | 116,151 | 1030,068 |
| Collettore R2,2 · aaa918b | 13,717 | 13,745 | 55,500 | 82,963 | 734,787 |
| Collettore R2,3 · aaa918b | 13,776 | 13,753 | 55,625 | 83,153 | 735,391 |
| Fionda · a251eb7 | 8,095 | 7,927 | 10,641 | 26,663 | 78,355 |
| Fionda · aaa918b | 3,907 | 3,912 | 3,833 | 11,652 | 102,482 |

Sul collettore a R2,2 il tempo della ricostruzione cala del 44,8%.
Raccordo 43 passa da 11,496 a 1,049 s. Le masse rappresentano ancora
il 67% del tempo totale. Su Fionda la ricostruzione cala del 50,6%
e le masse del 64,0%. Il lavoro distribuito riduce l'attesa, con
un aumento della CPU totale di Fionda del 30,8%. Svuota 1 passa
da 6,955 a 2,924 s durante la ricostruzione.

Tra le due versioni sullo stesso input coincidono i numeri di facce
e i volumi dei 38 solidi intermedi del collettore e dei due solidi di
Fionda alle 12 cifre decimali registrate. A R2,3 il confronto è fra
la prima correzione della classificazione e il kernel finale. Anche
qui tutti i 38 volumi e i numeri di facce coincidono.

## Verifiche di regressione su Linux

La build Release di ForgeCAD è stata ricompilata in `forgecad-release`.
La [verifica del caso 3285](svuota-3285.md) usa la stessa versione finale.

| Gruppo | Esito |
|---|---|
| 4.200 rb, 3.000 sh2, 3.000 sh5 | Stesse classificazioni e stessi volumi registrati nelle due pose |
| 382 segnalazioni storiche, 369 geometrie | Scarto relativo massimo 6,206 × 10⁻¹⁰ |
| 140 casi di Svuota e 3285 | Scarto relativo massimo 2,296 × 10⁻¹⁰ |
| 1.176 anelli | 1.176 concordi col riferimento |
| 6.480 catene e 72 di controllo | Nessuna catena riuscita persa, nessuno stadio perso o modificato |
| 198 pezzi comuni | 138 + 60 concordi nelle due pose |
| 23 PRT su copie | Rapporto identico byte per byte alla verifica dei 140, nessun errore di massa |
| Pannelli Sformo e Svuota | Anteprima, conferma e rilettura in memoria su Linux, anche in Wayland |

Nei PRT restano 10 errori preesistenti in Flacone3 e 3 in prova con loft.
Le matrici rb e sh mantengono le etichette della prima campagna.
Il confronto dei volumi usa il riferimento corretto per sezioni e flusso.

Tutte le 340 prove hanno avuto esito positivo contando le ripetizioni.
La prima esecuzione completa ha dato 334 successi, cinque mancate
riuscite e una prova OpenGL saltata fuori schermo. Il primo filtro UV
disturbava la classificazione su un cilindro nella catena lontana.
Due suite richiedevano il vecchio rifiuto del prisma pentagonale.
Un programma era in fase di collegamento e un test di mappatura ha
superato i 180 secondi. Dopo le correzioni sono stati ripetuti i 14 test
del kernel avviati prima del nuovo collegamento, la suite integrale
del kernel e le 210 prove dell'applicazione. Le ripetizioni isolate
di anteprima, pannelli, tavola collegata e mappatura sono passate
in 12,75, 3,00, 1,83 e 73,00 s con i limiti invariati.
OpenGL è passato eseguendo direttamente il test in Wayland.
La mappa architetturale verifica 1.038 file, 15.765 relazioni e
497 unità senza diagnostica.

Registri e sonde locali in `forgecad-release/verifica-svuota-3285/`.
Non sono stati eseguiti test nativi su macOS o Windows in questa sessione.

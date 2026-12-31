# Interferenze, offset e riferimenti del collettore

Prove Linux Release del 31 dicembre 2026. Seguito di [Tempi di ricostruzione e intersezioni parzialmente coincidenti](prestazioni-31.md). I tempi qui sotto sono misure di calcolo. Escludono visualizzazione e interazione.

## Part23 e Hook

In `fk_body_check.cpp`, il controllo delle interferenze dopo i raccordi usava l'intera sfera di un cerchio anche per un arco corto. Il secondo filtro considera estremi e punti stazionari di ogni coordinata dell'arco, compreso il passaggio per il periodo. Tiene un margine per l'arrotondamento del box. Per angoli molto grandi include tutti gli estremi del periodo. Sui piani e sui cilindri limitati le coordinate raggiungono gli estremi anche al bordo. Per questi supporti si usa anche il box dei contorni, con le tolleranze esistenti dei lati e delle curve parametriche. Restano invariati ordine di scansione, box usato nelle sezioni e controlli esatti sulle coppie ammissibili. Il filtro anticipa l'esclusione delle coppie incidenti e dei tipi non gestiti dal controllo spigolo–faccia.

In un confronto alternato di due prove per versione la somma dei tempi delle lavorazioni è scesa da 1,553 a 1,317 s su Part23 e da 10,454 a 10,281 s su Hook. Sono misure del prototipo. Su Hook, Raccordo 14 passa da 827 a 776 ms e Raccordo 15 da 1.604 a 1.555 ms. Loft 3 dura circa 6 s e non spiega il rincaro del raccordo. Il recupero rispetto al 25 dicembre è parziale. Un controllo separato del filtro finale con seme fisso ha verificato il contenimento di 5.130.000 punti su 10.000 archi circolari ed ellittici con pose, scale e intervalli diversi.

### Loft 3 di Hook

Misurando le fasi separatamente, quasi tutto il tempo della costruzione delle otto pezze di Loft 3 va nell'inserimento dei nodi delle guide. Ogni pezza ha 193 righe e ogni riga passa da 11 a 1.483 poli. La scorciatoia per due sezioni non copriva le tre sezioni di Hook. Il percorso generale ricopiava e riconvertiva tutti i poli a ogni gruppo di nodi.

In `fk_loft.cpp` il percorso specializzato ora copre anche le righe quintiche con più campate e giunti interni di molteplicità cinque. Controlla che l'unione conservi i nodi sorgente. Al passaggio di ogni giunto conserva il polo condiviso e carica soltanto i cinque nuovi. Riproduce le conversioni in coordinate omogenee delle campate precedenti e successive fino al punto fisso. Per gli altri vettori di nodi resta il percorso generale.

La B-rep serializzata di Loft 3 è identica prima e dopo, 73.685.157 byte. Una sonda con seme fisso ha confrontato 900 righe razionali, da una a nove campate, con l'inserimento sequenziale. Nodi, pesi e coordinate coincidono anche con inserti a un solo valore rappresentabile di distanza dal giunto. `LoftFollowsEntireCircularGuides` verifica due, tre e cinque sezioni nei due versi, con guide circolari o razionali, G1 e G2. Superate anche le otto suite specializzate sul loft.

## Bottle, Offset 18

In `fk_offset.cpp` le ultime suddivisioni di una superficie razionale densa modificavano poche celle, ma ricalcolavano la parallela originale nei 21 punti di ogni cella interessata dal nuovo interpolante. La superficie iniziale resta fissa per tutta la costruzione. Una sola griglia locale conserva quei campioni se la crescita rallenta, fino a 80.000 celle (meno di 39 MiB di dati aggiuntivi per supporto). Le righe e le colonne divise perdono il collegamento. I campioni non disponibili vengono ricalcolati e ogni verifica richiesta sul nuovo interpolante resta attiva. Le tolleranze di fit e di rifilo sono invariate.

Due ricostruzioni del prefisso fino a Offset 18 hanno prodotto la stessa B-rep serializzata di 36.765.466 byte. Nella seconda coppia la lavorazione richiede 31,96 s prima e 20,48 s dopo. La compilazione di altre sonde in parte sovrapposta limita la precisione della stima.

## Collettore e identità degli spigoli

La costruzione automatica di Estrusione 14 aveva mantenuto due corpi indipendenti. Ripetizione 15 usa uno di essi. Alla modifica della quota si rieseguiva la ricerca dei corpi da unire e si consumava il tubo necessario alla ripetizione. `CadViewport::withMergeCandidates` conserva la lista risolta, anche vuota, se cambia solo la distanza di un'estrusione in unione automatica già riuscita. Una nuova lavorazione, la modifica del limite, la scelta esplicita, il taglio automatico e l'estensione fino al prossimo corpo mantengono le proprie regole.

In `cad_topology_ref.cpp` il nome di un bordo prima unico può ricomparire su più copie. Per i coperchi piani si registrano in memoria la normale orientata e tre punti interni, inclusa la presa proiettata. Su una stessa base si controllano nome, curva, contesto, entrambi gli appoggi e appartenenza dei tre punti traslati lungo la normale a un solo tratto finito. Per un tratto assorbito serve anche la provenienza di appoggi già accorpati. Non si sceglie in base alla distanza minima. La presa si aggiorna sul tratto risolto, mantenendo distinte le prese confluite sullo stesso arco. Nessun campo nuovo nel PRT per questa modifica.

Con Estrusione 14 a +3%, E28 ha quattro omonimi. Soltanto uno contiene i tre punti traslati di 0,30 mm. Più avanti quattro coppie di tratti confluiscono su quattro archi. Il kernel riceve otto spigoli distinti invece dei dodici originali. Raccordo 45, a raggio 5 mm, produce 199 facce e supera anche i controlli di incrocio. L'ultima lavorazione raggiunge 296 facce, rispetto a 286 nello stato nominale.

### Gradino e facce adiacenti

Con Estrusione 3 a +3% o Estrusione 14 a −3%, il contatto su E38 incontra E39 fra i vertici 35 e 36. Sul supporto F5 si passa dal piano F42 alla parete F23 e poi al piano parallelo F17. La differenza fra i piani è 0,30 mm. Il contatto del raccordo da 5 mm oltrepassa il bordo. Il tentativo esistente di prosecuzione sulla quarta faccia non trova una chiusura valida. La proiezione si arresta sul vertice e resta uno scarto di 4,70 mm. `BlendClosureError` comunica il bordo d'ingresso, la corda e lo scarto. L'interfaccia evita il suggerimento fuorviante su microspigoli estranei. È un limite della costruzione locale in questa configurazione. Non dimostra che ogni raccordo di raggio 5 sia impossibile.

Un controllo separato sui due corpi prima del raccordo dà lo stesso esito. A raggio 0,20 e 0,299 mm i dodici spigoli producono 199 facce e nessun errore nelle verifiche topologiche, dei contorni e delle interferenze. A 0,300 mm il contatto raggiunge un estremo e la costruzione viene rifiutata. A 0,301 mm lo scarto segnalato è 0,001 mm. Nessuna quota del PRT è stata cambiata. Proseguire con raggio 5 mm richiederebbe definire una transizione tra appoggi a quote diverse. Ridurre il raggio di nascosto o estendere la tolleranza falserebbe il risultato.

## PompaGhisa, 34° documento della campagna di stabilità

L'originale in formato 113 è stato verificato separatamente per preservare il confronto sui 33 PRT storici. Ne sono stati confrontati tutti i volumi disponibili, i conteggi delle facce, gli stati e gli errori delle variazioni prima e dopo gli interventi. I risultati coincidono. Le 33 lavorazioni nominali terminano senza errori. Sweep 33 dà un solido di 181 facce e 311.164,529802 mm³. La rigenerazione riproduce gli stessi byte. Il controllo completo con incroci di contorni e facce non rileva problemi. Sulle facce 173 e 174 nessuna inversione nelle tre qualità CPU. Sulle facce 31 e 32 rimangono in Bassa i due triangoli quasi degeneri già presenti prima di Sweep 33, di circa 5,21 × 10⁻⁷ mm² ciascuno. Vedi anche [verifica della triangolazione](indice-kernel-adattivo.md#pompaghisa--31122026).

| Quota variata | Originale | Copia con sola coincidenza | Copia con entrambi gli interventi |
| --- | --- | --- | --- |
| Estrusione 7, da 82 a 84,46 mm | 20 errori a partire da Estrusione 13 | OK | OK |
| Estrusione 7, da 82 a 79,54 mm | 20 errori a partire da Estrusione 13 | 3 errori a partire da Estrusione 31 | OK |
| Estrusioni 18, 20 e 31, ±3% | 6/6 OK | 6/6 OK | 6/6 OK |

**Modellazione.** In Schizzo 5 il tratto inferiore corto inizia in (−71, −41). Al variare di Estrusione 7 il lato lungo termina invece in (−71, −42,23) o (−71, −39,77). Il contorno si apre di 1,23 mm. Il punto superiore ha il vincolo corrispondente. Sulla copia è stata aggiunta una sola coincidenza fra inizio del segmento 9 e fine del segmento 11 (indici interni da zero). Le due aree tornano a chiudersi. Il kernel non deve riempire una fessura di questa dimensione.

**Riferimenti.** Dopo la chiusura, soltanto a −3% lo Schizzo 12 perde la faccia di Specchio 30. Ci sono due coperchi omonimi `f18:cap.start` con normali opposte. Il supporto con normale −Y mantiene il punto proiettato al suo interno, ma i contorni passano da 14 a 12 bordi complessivi e il risolutore rifiuta il cambio di contesto. Sulla seconda copia lo schizzo prende lo stesso piano direttamente da `f7:cap.end` di Estrusione 7. È una dipendenza esplicita più corta. L'originale e la regola generale di selezione fra piani opposti restano invariati. La copia rigenerata conserva i conteggi di facce e i volumi nominali di tutte le lavorazioni. Il confronto della B-rep finale dell'originale e della copia rileva dodici cambi di segno su valori zero in 3.538.338 byte. Tutti gli altri byte coincidono. I risultati migliorati della copia sono esclusi dai conteggi dell'originale.

## Superfici, chiusura e costo

ForgeCAD memorizza superfici rifilate, lati orientati, contorni, facce, gusci e regioni. `Body::isSheet()` legge lo stato delle regioni. Un corpo già verificato lo espone senza reintegrare il volume. Una verifica topologica controlla connessioni e adiacenze. Restano necessari i controlli geometrici per bordi incoerenti e autointersezioni. Il flusso su una superficie aperta può essere diverso da zero. Per esempio, togliendo la base a un cubo appoggiato sul piano z = 0, il flusso del campo (0, 0, z) resta uguale perché sulla base era nullo. Si ottiene lo stesso valore anche se il cubo è aperto.

| Corpo già ricostruito | Stato regioni | Controllo topologico | Volume preliminare | Proprietà di massa complete |
| --- | ---: | ---: | ---: | ---: |
| Part23 dopo Raccordo 26 | 23 ns | 0,403 ms | 335,7 ms | 654,3 ms |
| Hook dopo Raccordo 15 | 22 ns | 0,255 ms | 2308,8 ms | 2597,1 ms |
| Collettore prima di Raccordo 45 | 22 ns | 0,292 ms | 1712,5 ms | 1309,7 ms |

Sonda Linux dopo la campagna parallela, su corpi deserializzati in memoria. Medie rispettivamente di 500.000 chiamate a `isSheet()`, 100 a `checkBody(body,{false})`, 4 a `detail::preliminaryVolume(body)` e 2 a `massProperties(body)`. La prima lettura presuppone che le regioni siano già classificate. La seconda controlla la topologia. La terza integra il flusso orientato dei soli solidi, usato nel controllo del contenimento. L'ultima calcola anche area, baricentro e inerzia. Le prove usano il corpo del raccordo e quindi escludono la sfera separata successiva di Part23 e la lamina finale di Hook.

Il confronto è coerente con la [descrizione della B-rep di Fusion](https://help.autodesk.com/cloudhelp/ENU/Fusion-360-API/files/BRepGeometry_UM.htm) e con la [selezione dei corpi interessati in SOLIDWORKS](https://help.solidworks.com/2021/english/SolidWorks/sldworks/r_feature_scope_multibody_parts.htm?id=26.3.8). Conviene tenere separati tre compiti. La topologia stabilisce quali superfici sono connesse, la storia identifica quali operandi e supporti una lavorazione intende usare e l'integrazione fornisce misure fisiche quando richieste. Si può alleggerire la storia conservando gli identificativi e rilasciando le copie geometriche ricalcolabili. Questa politica di memoria resta una proposta.

## Esito complessivo

Le prove finali confrontano lo stato locale precedente a queste quattro priorità con la versione completa. Dopo compilazioni, test e campagna dei 33 PRT le ricostruzioni sono state eseguite una alla volta in ordine A, B, B, A, con una sola coppia A, B per Bottle, Ciotola, ProvaTrapunta e girante. Si usa la media dei tempi di costruzione, senza triangolazione, lettura, disegno o calcolo finale della massa. Il totale somma i tempi delle funzioni, alcune delle quali possono sovrapporsi. Il numero di facce e gli stati di tutte le lavorazioni coincidono nelle due versioni.

| Modello | Misura | Prima | Dopo | Differenza |
| --- | --- | ---: | ---: | ---: |
| Part23 | Totale lavorazioni | 1,554 s | 1,327 s | -14,6% |
| Hook | Totale lavorazioni | 10,368 s | 4,826 s | -53,5% |
| Hook | Loft 3 | 5,911 s | 0,411 s | -93,0% |
| Hook | Raccordo 15 | 1,604 s | 1,577 s | -1,6% |
| Bottle | Totale lavorazioni | 60,069 s | 51,753 s | -13,8% |
| Bottle | Offset 18 | 28,248 s | 20,558 s | -27,2% |
| PompaGhisa | Totale lavorazioni | 15,300 s | 15,208 s | -0,6% |
| PompaGhisa | Sweep 33 | 0,406 s | 0,417 s | 2,8% |
| Ciotola | Totale lavorazioni | 21,606 s | 20,816 s | -3,7% |
| ProvaTrapunta | Totale lavorazioni | 9,311 s | 9,256 s | -0,6% |
| girante | Totale lavorazioni | 2,689 s | 2,716 s | 1,0% |

Il contributo maggiore su Hook viene da Loft 3. Raccordo 15 cambia poco. Su PompaGhisa, Raccordo 11 e Raccordo 12 occupano insieme circa 12,2 s. Su girante, l'aumento dell'1% in una sola coppia non basta per stabilire una regressione.

### Stabilità a quota nominale e con variazioni del 3%

Tutti i 33 PRT di riferimento si rigenerano senza errori, con gli stessi stati e numeri di facce per 1.294 lavorazioni rispetto al controllo precedente in `verifica-prestazioni-31`. Su 154 variazioni singole delle estrusioni a distanza libera, 148 riescono e nessuna modifica viene rifiutata in ingresso. Le variazioni con problemi scendono da 7 a 6 e le lavorazioni in errore, dipendenze incluse, da 92 a 36. Nessuna variante prima riuscita peggiora. Anche dopo la modifica del loft gli esiti delle due campagne coincidono, esclusi i tempi.

| Modello | Quota | Prima lavorazione in errore | Diagnosi | Errori per prova |
| --- | --- | --- | --- | ---: |
| Esercizio269 | Estrusione 2 oppure 6, +3% | Raccordo 18 | [Il contatto R1 oltrepassa il bordo](raccordo-18.md) di 0,139705 o 0,014075 mm | 2 |
| Valvola_recuperata | Estrusione 1 −3% oppure 2 +3% | Filettatura 3 | Profondità oltre il tratto cilindrico utile del foro | 6 |
| exhaustMainfold | Estrusione 3 +3% oppure 14 −3% | Raccordo 45 | Limite del raccordo locale sul gradino di 0,30 mm | 10 |

Il confronto automatico con la versione precedente esce con codice 1 per le differenze su tre variazioni del collettore, tra cui il messaggio più preciso per Estrusione 3. La prova supplementare su PompaGhisa porta il totale a 34 originali riusciti e 154 variazioni riuscite su 162. La copia corretta passa tutte e otto le sue variazioni. Anche il documento aggiuntivo `prova loft.prt` passa le tre lavorazioni nominali, senza estrusioni variabili. Le impronte SHA-256 degli originali restano invariate.

Linux Release, Qt offscreen. Applicazione e runner CMake ricompilati. Per i PRT, ingresso Qt leggero con la stessa routine `auditRebuild` e gli stessi oggetti Release. Verifica senza massa sui 33 storici, con massa sui due aggiuntivi. Superati 720 test del kernel, 218 prove sui contorni di cucitura, 46 sulle pose, la griglia delle intersezioni, 8 suite loft e 21 CTest applicativi. Verificati Undo, Redo, salvataggio, riapertura e ripristino della quota su Estrusione 14 del collettore. Mappa aggiornata, 1.042 file, 15.867 relazioni e nessuna unità con diagnostica. Restano da verificare interazione fisica, macOS e Windows.

Rapporti locali in `forgecad-release/verifica-priorita-31/`. Il confronto parallelo con tre processi e compilazioni concorrenti segnala 872 aumenti oltre il 20% in `oltre-20.csv`, di cui 189 di almeno 10 ms. Sono segnalazioni da ricontrollare singolarmente. Nelle misure separate sui sette modelli in `prestazioni.csv`, 24 lavorazioni superano la soglia percentuale. La differenza massima fra queste è di 6,79 ms, su Raccordo 5 di PompaGhisa. Su Ciotola, Solido cucito 44 passa da 8,707 a 8,549 s nella ripetizione isolata. I tempi degli altri modelli della campagna parallela non sono stati tutti ripetuti in isolamento. Vedi anche `varianti-con-pompa.csv`, `esiti.csv` e `riscontri.log`. La copia `PompaGhisa_stabile.prt` è locale.

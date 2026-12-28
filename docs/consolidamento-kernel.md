# Consolidamento del kernel geometrico

Piano operativo del 26/12/2026. La [tabella Excel](consolidamento-kernel.xlsx) riporta i passi e le prove filtrabili. Ogni passo si chiude con una prova o un risultato controllabile. I dieci passi iniziali conservano i risultati storici. La [verifica per stadio del 27 dicembre](#verifica-per-stadio-del-27-dicembre) aggiunge quattro passi. I primi due sono conclusi su Linux.

| Passo | Attività e criterio di completamento | Stato | Riscontro |
|---|---|---|---|
| 1 | Censire API, test, controlli disponibili e vincoli del progetto | Completato | Mappa e test esaminati. API draftFaces, blendEdges, shellBody, booleanOperation, checkBody e massProperties. Checkout Linux con modifiche concorrenti. |
| 2 | Generare in memoria sequenze ripetibili di Sformo, Raggio, Svuota e booleane. Controllare ogni stadio e gli operandi | Completato | Linux, eseguibile di prova C++17. Prototipo con sette ordini, poi esteso a 72, controlli B-rep, integrali, volumi analitici e operandi immutati. Verificata la soglia di spessore dopo SD. |
| 3 | Isolare i casi, limitare i tempi, registrare parametri ed esiti e riprodurre i problemi con un comando | Completato | run_geometry_stress.py, isolamento per processo, timeout, JSONL e ripetizione per ID. Otto casi nominali obbligatori. ID 84 riproduce il rifiuto dello sformo. |
| 4 | Eseguire la prima campagna e separare errori, rifiuti, casi incompleti e copertura effettiva | Completato | 432 catene, 275 completate, 125 rifiutate, 32 aperture invertite accettate dal kernel, zero crash e timeout. Segnalazione Claude separata. |
| 5 | Isolare un difetto riproducibile, correggerne la causa nel kernel e vincolare la correzione con una regressione | Completato | DraftHollowWallInversion falliva 4 controlli, ora passa nelle due pose. Il kernel rifiuta il cambio di lato dei piani conservati. Il cono con riferimento negativo riceve una diagnosi di dominio. |
| 6 | Ripetere la campagna a parità di parametri, verificare test mirati e integrare controlli brevi in CTest. Ripetere la sonda di Claude nelle due pose | Completato | 6.480 catene, 3.465 completate e 3.015 rifiutate. 25 falsi successi confermati analiticamente. 11 CTest superati. Sonda di Claude ripetuta su 6.000 semi in due pose. |
| 7 | Documentare comandi, esiti, limiti residui, aggiornare e verificare la mappa architetturale | Completato | 647 test del kernel superati. Mappa verificata su 483 unità. Ripetizione dei 432 casi fissi identica. Restano 124 differenze di posa nella sonda e lo scarto mesh del seme 1102. |
| 8 | Correggere le differenze di posa. Verificare anche la tassellazione, le superfici libere, i raggi variabili, le tangenze e i collassi multipli | Completato | Rilettura senza scarti a 0,42 rad (18.000), 2,13 rad (9.000) e X 45° e 90° (1.500 ciascuna). Verifica Claude e Offset 511 riportano i limiti. |
| 9 | Confrontare rigenerazione senza cache, modifica e ripristino, seriale e parallela. Verificare volume, area, baricentro e numero di facce per lavorazione | Completato | Con e senza cache, esecuzione seriale e automatica. Rilevata una traslazione a volume invariato. Raggio ±5% e ripristino senza scarti sul PRT esistente. Vedi Misure PRT. |
| 10 | Ripetere con sanitizer e su Linux, macOS e Windows. Pubblicare la matrice delle differenze riproducibili | Completato | Linux, Windows 11 e macOS concordano su 6.480 catene × 5 pose e 72 catene indipendenti × 5. Il confronto nativo e la CI sono prove distinte. Vedi il foglio Punto 10. |
| 11 | Confrontare ogni passaggio riuscito, anche se la catena si interrompe più avanti. Controllare le misure e la topologia in cinque pose. | Completato | Linux, 6.480 catene e 72 indipendenti in cinque pose. Nessuna perdita rispetto al punto 10. Il confronto include anche i passaggi prima del primo rifiuto. |
| 12 | Correggere le differenze di topologia e di tangenza dopo booleana, sformo e svuotamento. Verificare il volume per sezioni. | Completato | Il calcolo analitico dei bordi ha eliminato 4 differenze di topologia e 124 scarti di tangenza. Su Linux si completano 4.500 catene principali e 34 indipendenti. |
| 13 | Classificare i rifiuti per causa geometrica e per primo stadio. Riprodurre i casi costruibili su profili complessi. | Completato | Su Linux si completano 4.576 catene su 6.480 e 36 su 72, in cinque pose. Recuperate 76 e 2 catene. Restano 1.844 interferenze e 60 risalti con sezione interna nulla o cavità isolata. |
| 14 | Ripetere la matrice estesa su macOS e Windows e confrontarla con Linux. Ripetere le prove con i sanitizer. | In corso | Linux, tre prove sui prismi a due fori e tre suite con AddressSanitizer e UBSan superate. Le nuove matrici per macOS e Windows restano da eseguire. |

## Criteri

Contano le sequenze completate e il primo stadio in cui ogni prova si arresta. Un rifiuto esplicito richiede verifica della fattibilità. Un risultato invalido, una modifica degli operandi, un arresto o un superamento del tempo richiedono indagine. Un caso nominale obbligatorio deve riuscire per intero. I controlli usano il B-rep in doppia precisione. Nessuna modifica alle tolleranze e nessun file CAD generato.

## Segnalazione esterna

Il rapporto di Claude descrive 6.000 catene su scatole, prismi, profili a L, risalti e fori ciechi. Ogni seme viene eseguito in due pose. La sonda esterna usa anche le triangolazioni per segnalare attraversamenti sospetti. Il suo registro originale contiene 3.510 successi, 2.377 rifiuti, 76 differenze di posa e 37 segnalazioni di interferenza. Non sono stati osservati crash o blocchi. I 37 casi non sono stati tutti confermati a mano. Nessuna prova della GUI. La matrice con le booleane e la sonda esterna usano campioni e criteri diversi e restano separati.

## Riproduzione

Richiede Python 3 e una build CMake Release. Dalla radice del progetto eseguire i comandi seguenti. Il programma C++ usa soltanto ForgeKernel. Il test parte da un parallelepipedo costruito in memoria e non legge né scrive documenti CAD. I percorsi JSONL devono essere nuovi.

```sh
cmake -S . -B forgecad-release -DCMAKE_BUILD_TYPE=Release
cmake --build forgecad-release --parallel 10 --target forgekernel_stress forgekernel_draft_tests forgekernel_offset_validation_tests
ctest --test-dir forgecad-release --output-on-failure -R '^forgekernel_(geometry_stress|stress_ellipse|draft|offset_validation)_tests$'
python3 tools/run_geometry_stress.py forgecad-release/kernel/forgekernel_stress --profiles 90 --seed 26 --jobs 4 --output prova-26.jsonl
python3 tools/run_geometry_stress.py forgecad-release/kernel/forgekernel_stress --case 1476 --seed 26
forgecad-release/kernel/forgekernel_stress SD 1 4 2 1
```

Dopo una modifica, ripetere con gli stessi parametri e aggiungere `--baseline prova-26.jsonl --output confronto-26.jsonl` al posto del precedente `--output`. Lo script controlla l'identità di parametri e sequenze e segnala come regressione ogni ID riuscito che smette di riuscire. Per confronti tra versioni di Python si possono riusare i parametri espliciti del campo `command`. La catena ridotta SD sopra riportata deve terminare con rifiuto e codice 2 del programma C++.

### Come leggere la campagna

- Il runner [Python](../tools/run_geometry_stress.py) assegna un processo a ogni ID. Il limite predefinito è 20 s. Scrive esito, tempi, parametri, comando, ultimo stadio, volumi e conteggi delle facce per tutti gli stadi completati. `--case` isola un solo caso. `--smoke` impone otto sequenze valide. Un errore, un crash, un timeout, una regressione, un lotto senza successi o un rifiuto nella prova breve fanno fallire il comando.
- L'[eseguibile](../kernel/tests/stress_geometry.cpp) riceve ordine, scala, gradi, raggio e spessore in mm già scalati. Il prisma di base misura 30 × 22 × 12 mm. D applica lo sformo automatico rispetto alla base, R raccorda lo spigolo uscente dall'origine, S apre il piano superiore. B sottrae un cilindro passante centrale, U unisce un risalto cilindrico al fondo e I ritaglia il lato opposto al raccordo con un parallelepipedo.
- Sei profili fissi e 84 generati con seme 26. Per ciascuno, 24 permutazioni di D, R, S e una booleana, ripetute per tre booleane. Gli angoli generati esplorano anche il 99% e il 101% della soglia teorica della parete. Scala 0,1×, 1× e 10×. Il gruppo fisso da 432 prove è incluso nel totale.
- Controlli a ogni stadio su chiusura del solido, topologia, curve UV e incroci tra contorni della stessa faccia, area, volume e baricentro finiti, direzione delle variazioni di volume dove prevista e confronto binario degli operandi anche al rifiuto. Alcune lavorazioni dispongono anche di una formula analitica indipendente, con soglia relativa di confronto 10⁻⁸. Le tolleranze del kernel restano invariate.

### Difetti riprodotti e correzioni

1. **Svuota → Sformo.** A quota z la parete del prisma misura `w − 2 z tan(α)` lungo l'asse trasversale. Con altezza 12 mm e parete 1 mm si annulla a circa 2,386°. A 4° la misura con segno in alto è −0,678 mm. Dopo la cucitura il piano superiore poteva risultare invertito con contorni coerenti e volume positivo. In [fk_draft.cpp](../kernel/fk_draft.cpp) il percorso a topologia fissa confronta il verso dei piani conservati con gli antenati dichiarati. Rifiuta l'inversione prima di restituire il solido. La regressione `DraftHollowWallInversion` prova anche rotazione, traslazione, storia facoltativa e immutabilità. ID 84.
2. **Raggio → Sformo → Svuota.** Se il raggio di riferimento del cono traslato `r + d cos(α)` è negativo, il costruttore riceveva un parametro invalido. [fk_offset.cpp](../kernel/fk_offset.cpp) interrompe la costruzione con una diagnosi di dominio. Il riferimento all'apice resta ammesso. La riparametrizzazione del cono e la ricostruzione di una cresta diversa restano aperte. Test `OffsetConeReferenceRadius` e ID 942.
3. **Svuota → Sformo → Raggio → Unione.** Il vertice comune era stato spostato dalla fusione di estremi vicini, il parametro della sezione ellittica restava quello precedente. In [fk_boolean.cpp](../kernel/fk_boolean.cpp) la correzione conserva il ramo periodico e richiede che il punto ricada sull'ellisse entro la risoluzione geometrica. Esclusi gli archi con vincoli di bordo, complanari o impressi. Nel caso 1476 la correzione riduce la distanza di un estremo dal vertice da 1,69 × 10⁻⁵ a 2,57 × 10⁻¹⁵ mm. Il volume aggiunto dal cilindro viene confrontato con la formula analitica.
4. **Giunzioni.** Due catene già riuscite, 18 e 42, fallivano alla prima correzione ellittica. Il richiamo al punto iniziale poteva fermare il calcolo prima del raggiungimento del residuo richiesto. Per vertici tra piani e cilindri il secondo tentativo riduce il peso del richiamo senza allargare la tolleranza. Per tre piani indipendenti e bordi tra piani trasversali si usa direttamente l'intersezione senza richiamo. Per SD si confronta il volume esterno meno la cavità, integrando le due aree di sezione a partire dalle quote 0 e w.

### Interferenze tra facce

In [fk_body_check.h](../kernel/fk_body_check.h) l'opzione `CheckOptions::faceCrossings` è esplicita. Per analizzare un corpo già costruito usare `checkBody(body,{true,true,true})`. Il controllo ordinario senza opzioni conserva il comportamento precedente. La nuova verifica è attiva prima di restituire un solido da `draftFaces`, `shellBody` e `blendEdges`. Svuota verifica anche i contorni della stessa faccia, incluso il percorso tramite sottrazione booleana. La campagna richiede i tre controlli anche dopo ciascuna booleana. Il codice non cambia il formato PRT né salva mesh.

[fk_body_check.cpp](../kernel/fk_body_check.cpp) ordina i volumi di ingombro lungo X. Solo per le coppie che si sovrappongono cerca le intersezioni fra bordi rettilinei, circolari, ellittici o B-spline e facce piane, cilindriche o coniche. Verifica il cambio di lato oltre la tolleranza, l'appartenenza al dominio rifilato e la distanza dal contorno. Sul piano conferma la classificazione da due punti interni al disco libero da bordi, per evitare falsi positivi quando un raggio UV passa per un vertice. Per cono contro piano controlla anche le generatrici estreme nella direzione della normale del piano. Per B-spline contro piano esamina le due isoparametriche centrali. Si ferma al primo riscontro.

**Limiti.** Un esito pulito non dimostra l'assenza di tutte le autointersezioni. Restano scoperte intersezioni interne lontane dalle sezioni esaminate, tangenze, sovrapposizioni, superfici prive di curve UV utilizzabili e altre combinazioni di superfici libere. Il controllo si applica ai percorsi indicati. Non è stato misurato il costo su grandi parti di produzione.

### Riscontri sulle soglie

| Prova | Limite calcolato | Sotto soglia | Oltre soglia |
|---|---|---|---|
| Scatola aperta 30 × 30 × 20 mm, parete 1 mm, sformo positivo | atan(1/40) ≈ 1,4321° | 1,4° accettato | 1,5° e 2° rifiutati |
| Scatola 20 × 30 × 20 mm, foro cieco centrale R5,4 con fondo a quota 8 mm | (10 − 5,4)/2 = 2,3 mm | 2,2 e 2,29 mm accettati | 2,31 e 2,5 mm rifiutati |
| Guscio chiuso 30 × 30 × 20 mm, parete 0,7 mm | 0,7/(1 − 1/√2) ≈ 2,3899 mm | R2 e R2,35 mantengono la cavità chiusa | R2,42 e R4 aprono la cavità nella posa di riferimento |
| Svuota, Raggio, Intersezione, Sformo con raggio e parete 0,065716 mm | ID 567, primo contatto a z ≈ 1,004159 mm su 1,2 mm | 1,27° accettato | 1,4° e 1,552777° rifiutati |

Il collasso positivo della prima prova non si applica all'angolo opposto. Con −2° lo spessore aumenta. Nel terzo caso la soglia è reale, ma la booleana del raccordo può rifilare la zona di passaggio. A R2,42 la faccia cilindrica ha un secondo contorno chiuso e i due gusci diventano uno. Ho mantenuto questo comportamento. L'eventuale divieto di aprire cavità chiuse è un vincolo progettuale da decidere separatamente.

Per le 25 catene passate da successo a rifiuto, tutte con spigolo interno vivo e sformo finale, siano `δ = z tan(α)`, `w` lo spessore e `r` il raggio. Alla quota superiore il residuo sul piano è `w − 2δ`. Lungo la bisettrice, espresso nella stessa coordinata trasversale, il margine è `w − 2δ − (r − δ)(1 − 1/√2)`. I 25 residui piani sono positivi e tutti i margini all'angolo sono negativi. I valori sono ricalcolabili nel foglio Soglie. Non applicare questa formula se anche l'interno è raccordato, ad esempio in RSID con raggio maggiore dello spessore.

### Campagna locale con booleane

| Kernel Linux Release, seme 26 | Completate | Rifiutate | Anomalie rilevate | Crash | Timeout |
|---|---:|---:|---:|---:|---:|
| Prima delle modifiche | 2.857 | 2.931 | 692 | 0 | 0 |
| Con le correzioni e il controllo tra facce | 3.465 | 3.015 | 0 | 0 | 0 |

- Delle 692 anomalie iniziali, 526 erano inversioni della bocca, 160 eccezioni interne sul cono e 6 volumi errati dopo unione. Le prime 686 ora generano rifiuti geometrici, le ultime 6 superano il confronto. Altre 627 catene prima rifiutate riescono. Il confronto con la versione iniziale restituisce intenzionalmente codice non nullo per i 25 rifiuti da esaminare, confermati sopra. Il saldo è +608 completamenti.
- Le 3.465 catene coprono tutti i 72 ordini. Delle 540 che iniziano con SD, 306 hanno margine positivo e riescono, con scarto relativo massimo sul volume SD pari a 8,64 × 10⁻¹⁰ arrotondato per eccesso. Le 234 con parete invertita si fermano allo sformo. La matrice fissa da 432 passa a 318 successi e 114 rifiuti. Una ripetizione con tre processi restituisce per tutti gli ID gli stessi esiti, stadi, volumi, conteggi delle facce e diagnosi rispetto alla campagna con quattro processi.
- Un secondo seme, 97 con 26 profili, dà 1.067 successi e 805 rifiuti su 1.872 sequenze. Include gli stessi sei profili fissi. Le cinque ulteriori sequenze fermate rispetto alla build intermedia hanno anch'esse margine negativo all'angolo.

### Ripetizione della sonda esterna

La replica usa i sorgenti temporanei indicati dall'utente, ricompilati separatamente contro la libreria Release. I 6.000 semi, ordini e descrizioni degli ingressi coincidono riga per riga con il registro originale. La sonda e le sue triangolazioni restano esterne al progetto. Il foglio Sonda contiene i 535 semi con cambiamenti di categoria o anomalie in almeno una versione.

| Versione | Successi | Rifiuti | Pose discordanti | Interferenze segnalate | Volume mesh discordante | Crash o blocchi |
|---|---:|---:|---:|---:|---:|---:|
| Registro di Claude | 3.510 | 2.377 | 76 | 37 | 0 | 0 |
| Replica dopo le correzioni | 3.872 | 2.003 | 124 | 0 | 1 | 0 |

- Dei 37 casi iniziali, 35 si fermano in entrambe le pose. I semi 2134 e 4364 riescono nella posa iniziale e si fermano a Raggio in quella ruotata. La misura basata su triangoli è un segnale diagnostico. Non dimostra validità generale.
- Dei 124 disaccordi di posa, 74 erano già presenti, 44 erano rifiuti in entrambe le pose, 4 erano successi e 2 avevano interferenze segnalate. Degli originali 3.510 successi, 3.502 restano successi, 4 diventano rifiuti e 4 richiedono un'indagine sulla posa. Priorità ai semi 3574, 4696, 5092 e 5267.
- Nel gruppo DS su profilo a L i successi passano da 24 a 63 su 64. Resta il seme 3272 con inversione di un bordo della cavità. Scatole e prismi convessi restano a 127 su 127.
- Il seme 1102 ruotato mostra volumi di 7.953,359 mm³ sul B-rep e 7.652,548 mm³ sulla mesh con freccia 0,01 mm. A 0,001 mm la mesh dà circa 7.953,22 mm³. Il difetto a 0,01 mm resta aperto. Nessuna modifica alle impostazioni di tassellazione.

### Confronto di posa ripetibile nel progetto

```sh
python3 tools/run_geometry_stress.py forgecad-release/kernel/forgekernel_stress --compare-pose --profiles 6 --jobs 4 --output pose-26.jsonl
python3 tools/run_geometry_stress.py forgecad-release/kernel/forgekernel_stress --compare-pose --case 150
forgecad-release/kernel/forgekernel_stress RDS 1 -3 1 1 --rotated
```

La rotazione è di 0,42 radianti attorno all'asse (1, 2, 0,3) passante per (12, −23, 7). Si muovono insieme pezzo, utensili e riferimenti. Il confronto esamina esito, stadio, numero di facce e volume a ogni passo con soglia relativa 10⁻⁶. Dei 432 casi fissi, 306 riescono in entrambe le pose, 114 hanno rifiuti concordi e 12 cambiano esito. Tutti i 12 hanno Raggio prima di Sformo e poi Svuota, con raggio e parete pari a 1 mm e sformo di −3°. Nella posa ruotata l'offset segnala l'inversione di un bordo. Il comando restituisce un errore per evidenziare i disaccordi. Questi 12 casi appartengono alla matrice locale, distinta dai 124 della sonda esterna.

### Verifiche al punto 7

Su Linux Release sono stati ricompilati ForgeCAD, il kernel e i test. Superati 11 CTest mirati e 647 test del runner completo eseguiti per nome, compresi i tre nuovi test in [test_draft.cpp](../kernel/tests/test_draft.cpp). Le prove IGES che usano lo stesso file temporaneo sono state serializzate dopo un conflitto fra processi. Non sommare i due conteggi perché i gruppi si sovrappongono. La mappa architetturale locale è stata rigenerata e verificata. Nessuna verifica interattiva della GUI, su macOS o su Windows.

Il foglio Piano e la tabella di questo rapporto vengono aggiornati alla chiusura di ogni passo. Le campagne da terminale producono JSONL e non sovrascrivono il registro Excel. Le verifiche successive sono raccolte nel punto 8.

## Punto 8 · Indagine sulle differenze di orientamento

### Perché le segnalazioni sono salite da 76 a 124

Il confronto per seme separa gli effetti nascosti dal dato totale. Dei 76 casi iniziali, 74 presentavano ancora uno scarto dopo il punto 7. Uno era diventato un successo concorde e uno un rifiuto concorde. Ai 74 si sono aggiunti 50 casi.

| Esito nel registro originale | Nuovi scarti al punto 7 | Che cosa è cambiato |
|---|---:|---|
| Rifiuto in entrambe le pose | 44 | 40 sequenze Sformo → Raggio → Svuota, 2 Sformo → Svuota → Raggio, una Raggio → Svuota → Sformo e una Svuota → Sformo → Raggio. Le lavorazioni prima interrotte possono proseguire in almeno una posa o fermarsi a stadi diversi. |
| Successo in entrambe le pose | 4 | 3574 e 5092 hanno 12 e 13 facce. 4696 e 5267 si fermano in una sola posa. |
| Interferenza segnalata nella posa ruotata | 2 | 2134 e 4364. Dopo il punto 7 il raccordo nella posa ruotata viene rifiutato dal controllo fra facce. |

Su 124 semi, 78 cambiano tra successo e rifiuto, 23 si fermano a passi diversi, 13 hanno un diverso numero di facce e 10 superano la soglia di volume a parità di facce. Il foglio **Orientamento** consente di filtrare per tipo di scarto, seme e ordine. Riporta l'unione dei semi discordanti, compresi i due già risolti al punto 7. Nel confronto la prima posa è quella di costruzione.

### Primo punto di divergenza

- **33**, scatola aperta. Dopo Svuota, Raggio sugli spigoli 14, 4, 10 e 5 riesce in una posa e la booleana fallisce nella divisione di una faccia nell'altra.
- **197**, profilo a L. Lo sformo lascia otto piani. Il raccordo sugli spigoli 17, 2, 4 e 16 produce quattro cilindri. Nella posa ruotata la booleana analitica trova uno spigolo senza due fin opposte e il percorso alternativo produce quattro superfici B-spline. Lo svuotamento segnala la mancata convergenza al passo successivo. La prima divergenza osservata precede l'errore.
- Nel prototipo con le tre lavorazioni eseguite nel riferimento del pezzo restavano 17 differenze di volume sui 124 casi. Anche con la stessa geometria locale, rifare l'integrazione globale su bordi approssimati può dare risultati dipendenti dagli assi. Ad esempio il seme 691 ha 17 facce in entrambe le pose e volumi di circa 1.719,22 e 1.719,20 mm³. I 17 casi del prototipo includono catene che al punto 7 si fermavano prima di poter confrontare le masse.

### Modifiche nel kernel per la prima prova in memoria

- `transformBody` e `placeInstance` associano alle rototraslazioni dirette la definizione B-rep locale immutabile e la posa. Le pose successive si compongono. La revisione condivide i blocchi e verifica per uguaglianza esatta quelli staccati da un accesso mutabile. Se i dati cambiano, la lavorazione riparte dal corpo corrente. La definizione locale occupa memoria durante l'uso. Non viene scritta nel file e non contiene mesh.
- `draftSideFaces`, `draftFaces`, `blendEdges` e `shellBody` usano la definizione locale ancora valida. Per lo sformo si riportano anche origine e direzione nel riferimento del pezzo. `booleanOperation` usa il riferimento comune solo se le pose dei due operandi coincidono. La trasformazione del risultato conserva gli ID, le SP-curve e l'identità delle superfici e delle curve invariate. La storia viene assegnata solo a trasformazione riuscita.
- In `fk_mass.cpp` il punto di riferimento del flusso è la media di vertici e punti medi degli spigoli. Le somme sono calcolate per scarti dal primo punto, in precisione estesa dove disponibile. Su bordi tolleranti l'integrale delle normali del guscio può avere un piccolo residuo. Se si cambia riferimento di un vettore d, il volume calcolato cambia di −d · ∫ n dA / 3. Il centro della scatola allineata agli assi si sposta rispetto al pezzo in rotazione, la media degli stessi punti segue il pezzo. La diagonale del box serve ancora come scala numerica.
- Il prototipo che integrava solo il corpo locale differiva dalla rilettura di una booleana tra cilindri di 6,51 × 10⁻¹⁰ mm³, oltre la soglia del test `BodyIORoundTrip`. La versione finale integra direttamente il B-rep corrente anche nella posa ruotata, senza consultare la definizione locale per le masse. La prova passa a soglia invariata. I test confrontano anche le masse di una scatola riletta senza riferimento locale e, sui due semi, superfici e punti degli spigoli dopo rilettura binaria.
- Nessun cambio di tolleranza o formato PRT. Il controllo nominale CTest confronta entrambe le pose. Il confronto verifica anche la lunghezza delle sequenze completate. Una variazione di esito, stadio, numero di facce o volume oltre soglia resta un errore.

**Limiti della prima prova in memoria.** Il sistema conserva l'invarianza quando è nota la rototraslazione del corpo. La costruzione indipendente di due B-rep già orientati, l'importazione di sole coordinate globali, le pose diverse fra utensile e pezzo e i corpi modificati fuori dalle operazioni coperte restano da verificare separatamente. La rilettura delle sole entità B-rep non recupera il riferimento originario. Scale e specchi seguono i percorsi geometrici dedicati. I test non dimostrano l'assenza generale di errori nelle intersezioni tangenti.

### 8.5 · Risultato intermedio in memoria

**124 → 0 valeva solo in memoria.** Con la definizione locale disponibile, la prima ripetizione della sonda dava 3.962 successi e 2.038 rifiuti. Dei 124 semi discordanti, 89 riuscivano e 35 venivano rifiutati in entrambe le pose. Tra questi ultimi, 12 prima riuscivano solo ruotati. L'assenza di scarti, da sola, non dimostrava che i calcoli sulle coordinate globali fossero corretti. I fogli **Orientamento** e **Masse** del file Excel conservano quella fotografia.

La review di Claude ha segnalato il problema ripetendo la prova dopo la serializzazione. Sulla libreria ricompilata prima delle correzioni globali, `stress2.cpp` replica i 39 scarti sui semi 0–1499, di cui 23 di esito, 10 di stadio, 3 di facce e 3 di volume. La prova su tutti i semi ne trova **127 su 6.000**, con 77 differenze di esito, 27 di stadio, 13 di facce e 10 di volume. Dei 124 del punto 7 ne ricompaiono 118. Si aggiungono 9 semi, 4 prima riusciti e 5 prima rifiutati. La lista è cambiata fra le versioni. Il confronto prima/dopo le correzioni globali usa la stessa modalità di rilettura.

### 8.6 · Raggi profilati e smussi

La sonda esterna `paths.cpp` di Claude, ricompilata con la libreria locale, ha confermato sei interferenze ammesse su una scatola chiusa 30 × 30 × 20 mm con parete da 0,7 mm. Il controllo topologico non segnalava il problema. Il commit separato `a58ca3c` verifica il risultato prima di pubblicare la storia. Se la verifica rileva un attraversamento, il comando rifiuta il risultato e lascia intatto il corpo di partenza. La regressione `BlendProfileThinWallCrossings` controlla anche la storia preesistente.

| Lavorazione | Quote in mm | Esito dopo la correzione |
|---|---|---|
| Raggio variabile con secondo valore pari a 1,2 volte il primo | 2,35 · 2,42 · 3 · 4 | Quattro rifiuti per interferenza fra le facce 12 e 6 |
| Raggio conico con ρ = 0,5 | 2,35 · 3 · 4 | 2,35 valido, 3 e 4 rifiutati per interferenza |
| Raggio costante | 2,35 · 2,42 · 3 · 4 | Quattro successi. Il primo mantiene due gusci, gli altri tre aprono la cavità con rifilo valido |
| Smussi con `blendEdges` e `chamferEdges` | 1,30 · 1,50 · 2 · 3 | Otto successi, nessuna interferenza rilevata |

### 8.7–8.9 · Correzioni sulle coordinate globali

1. **Rette e tangenze.** Dopo l'offset di due piani trasversali, approssimare separatamente il bordo e la sua proiezione UV poteva generare due radici al posto di un contatto tangente. Sul seme 19 il taglio spurio misurava circa 0,000054 mm. In `fk_offset.cpp` ora si costruiscono la retta e la relativa proiezione affine sul piano, con verifica agli estremi. In `fk_intersect.cpp` una radice doppia delle coniche viene riconosciuta anche per arrotondamento per difetto, con un limite pari al minore fra l'errore numerico stimato e la tolleranza esistente.
2. **Intersezione dei raccordi.** Al seme 33 il tracciamento di due cilindri generava frammenti di bordo quasi coincidenti. Per due cilindri di uguale raggio e assi incidenti, sottraendo le equazioni implicite si ottengono i piani bisettori. `fk_boolean.cpp` costruisce direttamente le due ellissi e i punti singolari. Restano sul percorso generale le coppie fuori condizione, inclusi gli assi quasi paralleli.
3. **Svuotamento dopo i raggi.** I semi 106, 768, 795, 2490, 4093 e 4233 hanno rivelato una regressione del primo prototipo con ellissi. A parità di riduzione di raggio, la sezione interna è omotetica all'esterna. Il kernel verifica le proiezioni sui due cilindri, ricalcola i parametri degli estremi e controlla la direzione del bordo. Il caso generale resta soggetto al controllo di inversione. Nel seme 197 il primo errore dipendeva dal rifilo del raccordo a monte. Non è stato necessario allentare la convergenza di `tolerantSeamPoint`.
4. **Rifilo degli utensili.** Nei raccordi multipli può restare ambiguo il contatto fra il bordo della sezione e una cucitura periodica. Se la costruzione analitica fallisce, `fk_blend.cpp` riprova dagli operandi originali, orientando la sezione con la normale della faccia e portando la cucitura del giro completo fuori dagli assi della sezione. La storia viene pubblicata solo dopo il successo. Al seme 3798 la prova controlla che il raccordo produca 11 facce in entrambe le pose. Il seme 2292 arriva allo sformo e viene rifiutato in entrambe perché l'asse della faccia curva non è parallelo all'estrazione.
5. **Volumi.** Due bordi tolleranti possono arrivare allo stesso vertice con parametri UV leggermente diversi. Nei piani, cilindri e coni, `fk_mass.cpp` completa il cammino dell'integrale di Green sul periodo più vicino entro il budget degli estremi. La prova della quantità esatta aggiunta o asportata dalla booleana resta a errore relativo massimo 10⁻⁸. Sono stati ricontrollati gli ID interni 6, 30 e 5856.
6. **Triangolazione.** Al seme 1102, con freccia 0,01 mm, la faccia conica interna 17 aveva area B-rep 778,93 mm² e area triangolata 955,11 mm² nella posa ruotata. Due anelli quasi orizzontali nel piano UV inducevano diagonali fra campioni lontani dello stesso anello. `fk_tessellate.cpp` collega le due catene in ordine angolare, solo quando le cuciture e il verso dei triangoli lo consentono. La verifica controlla la superficie dei coni e il volume della mesh senza aumentare la risoluzione e senza scrivere mesh nel PRT.

### Come ripetere le verifiche

Dalla radice del progetto, con la configurazione Linux Release. Usare un nome di output nuovo per ogni campagna.

```bash
cmake --build forgecad-release --parallel 10 --target forgekernel_stress forgekernel_shell_pose_tests forgekernel_blend_profile_tests
ctest --test-dir forgecad-release -R 'forgekernel_(geometry_reread.*|shell_pose_global|shell_pose_trims|blend_profile)_tests' --output-on-failure
forgecad-release/kernel/forgekernel_stress RDSB 1 -3 1 1 --rotated-reread
python3 tools/run_geometry_stress.py forgecad-release/kernel/forgekernel_stress --case 150 --compare-pose --reread
python3 tools/run_geometry_stress.py forgecad-release/kernel/forgekernel_stress --profiles 90 --compare-pose --reread --jobs 3 --output /tmp/forgecad-pose-riletta.jsonl
```

Per la modalità in memoria omettere `--reread`. La modalità con rilettura ruota il pezzo e gli utensili e applica `readBodyBinary(writeBodyBinary(...))` prima del loro impiego. Nessuna definizione locale è serializzata. Il runner confronta gli stadi completati, le facce e i volumi dopo ciascuna operazione. I riferimenti JSONL di modalità diverse non sono intercambiabili. Gli ID del runner interno sono distinti dai semi della sonda esterna.

Per la sonda esterna fornita da Claude, con il percorso alla sorgente in `PROBE`, usare la libreria ricompilata. Il limite superiore è escluso.

```bash
g++ -O2 -std=c++17 -Ikernel "$PROBE/stress2.cpp" forgecad-release/kernel/libforgekernel.a -o /tmp/forgecad-stress2
REREAD=1 /tmp/forgecad-stress2 33 34
REREAD=1 /tmp/forgecad-stress2 0 6000
/tmp/forgecad-stress2 0 6000
```

La sonda esterna resta in una cartella temporanea. Le regressioni permanenti in `kernel/tests/test_shell_pose.cpp` ricostruiscono con quote complete i semi 33, 197, 314, 486, 1102, 3798 e 4233, senza dipendere dalla sonda. Il primo gruppo richiede due successi oltre al confronto di topologia, posizione, massa e superficie.

### 8.10 · Risultati sui primi 6.000 semi prima dell’estensione

| Sonda esterna, semi 0–5999 | Successi | Rifiuti concordi | Scarti di posa | Altre anomalie |
|---|---:|---:|---:|---:|
| Punto 7, in memoria | 3.872 | 2.003 | 124 | 1 mesh |
| Prima correzione in memoria, 8.5 | 3.962 | 2.038 | 0 | 0 |
| Prima delle correzioni globali, dopo rilettura | 3.873 | 1.999 | 127 | 1 mesh |
| Finale in memoria | 4.049 | 1.951 | 0 | 0 |
| Finale dopo rilettura | 4.049 | 1.951 | 0 | 0 |

- Dei 124 casi discordanti del punto 7, 101 riescono in entrambe le pose. Comprendono tutti i 78 che riuscivano in una sola posa e tutti i 23 che differivano per facce o volume. Gli altri 23 venivano già rifiutati in entrambe le pose, a passi diversi. Ora 21 si fermano allo sformo e 2 allo svuotamento in entrambe le pose.
- Dei 127 casi discordanti dopo rilettura prima delle correzioni globali, 100 riescono in entrambe le pose e 27 vengono rifiutati allo stesso stadio. Tutti i 3.873 successi precedenti sono rimasti tali. Altri 75 semi prima rifiutati ora riescono. Il caso con anomalia di mesh è riuscito. I due registri finali della sonda esterna, in memoria e dopo rilettura, sono identici.
- Sui primi 1.500 semi riletti, 39 → 0, con 997 successi e 503 rifiuti. Nelle campagne esterne finali non si sono osservati crash, blocchi, anomalie di volume mesh o interferenze segnalate dalla sonda.
- Campagna interna con booleane e rilettura di pezzo e utensili, 3.517 successi, 2.963 rifiuti concordi e 21.577 stadi completati. Nessun errore e nessuno scarto. Conservati tutti i 3.465 successi del confronto interno 8.5.

La replica interna finale in memoria dà gli stessi esiti e stadi della prova con rilettura. Il massimo scarto relativo di volume fra le pose dopo rilettura è circa 3,11 × 10⁻¹². La campagna interna verifica facce e volume dopo ogni passaggio completato. La sonda esterna confronta il risultato finale e lo stadio raggiunto.

**Verifica Linux Release.** Ricompilati il kernel e l'eseguibile ForgeCAD. Superati 647 test del runner per nome e 18 CTest mirati, compreso quello dei profili eseguito separatamente. Mappa rigenerata su 483 unità senza diagnostica, verificati 1.006 file e 15.183 relazioni. Controllati i collegamenti delle operazioni modificate e quelli dei test con lettura binaria, controllo delle interferenze e tassellazione. I fogli **Sintesi 8** e **Rilettura** contengono il confronto delle campagne e le diagnosi per seme.

**Limiti della misura.** I 6.000 semi esterni e i 6.480 ID interni non rappresentano tutti i modelli possibili. Il generatore esterno sceglie bordi dalla topologia prodotta ai passi precedenti. Fra versioni, uno stesso seme può quindi selezionare un bordo diverso se la topologia è cambiata. Nella stessa esecuzione la seconda posa ricerca geometricamente il bordo della prima. Un rifiuto concorde non certifica che il comando fosse impossibile. Le sezioni successive estendono la copertura a superfici libere, combinazioni di raggi variabili, collassi multipli e importazioni STEP sintetiche. Nessun cambio al formato PRT, nessun salvataggio della mesh o di `RigidModel`. La prova non include interazione con la GUI né verifica multipiattaforma.

### 8.11 · Estensione ai semi 6000–11999

La sonda esterna è stata ricollegata alla libreria Linux Release. Con la rotazione e la rilettura binaria del pezzo prima della catena, il secondo gruppo di 6.000 semi ha mostrato altri 13 scarti. Le quantità della prima campagna restano in 8.10 per rendere confrontabili le versioni.

| Campione con rilettura | Successi | Rifiuti concordi | Scarti di posa | Altre anomalie |
|---|---:|---:|---:|---:|
| 0–5999 prima | 4.049 | 1.951 | 0 | 0 |
| 0–5999 dopo | 4.050 | 1.950 | 0 | 0 |
| 6000–11999 prima | 3.941 | 2.046 | 13 | 0 |
| 6000–11999 dopo | 3.954 | 2.046 | 0 | 0 |
| Totale dopo | 8.004 | 3.996 | 0 | 0 |

I 7.990 successi iniziali sono rimasti tali. Dei 13 casi discordanti, 12 completano la catena. Il seme 10514 completa il raccordo e lo svuotamento e si ferma allo sformo in entrambe le pose. Il corpo ha un guscio esterno e una cavità chiusa. Lo sformo richiede un solo guscio. Altri due rifiuti, 531 e 10743, sono ora successi. Nessun rifiuto comune alle due versioni ha cambiato stadio.

**Cause e controlli**

- Classificazione UV dei cilindri. Le due immagini dello stesso vertice su carte periodiche possono differire negli ultimi bit. Al seme 6340 la semiretta passava fra le immagini e classificava come interno un punto 2,418 mm oltre il bordo. In [fk_classify.cpp](../kernel/fk_classify.cpp) si riusa il passo di riprova del classificatore e si verifica che la generatrice abbia contorni da entrambi i lati del punto interno.
- Raccordi e cuciture. Per alcune tasche un raccordo circolare riusciva in forma analitica solo in una posa. Nell'altra il percorso alternativo produceva due pezze spline al posto di un toro, anche con volume quasi identico. [fk_blend.cpp](../kernel/fk_blend.cpp) riparametrizza la sezione dopo un fallimento, compresi i cerchi completi singoli. La storia del tentativo viene pubblicata solo al termine.
- Divisione delle facce. Al seme 6889 un estremo vicino a una tangenza si proiettava su due rami diversi. Il budget di cucitura di 10⁻⁶ mm accettava scarti di 4,62 e 6,52 × 10⁻⁷ mm. [fk_boolean.cpp](../kernel/fk_boolean.cpp) ripete la divisione fallita in presenza di queste proiezioni, applicando la precisione geometrica del documento ai tagli interni. Il nuovo tentativo controlla anche i loop e le interferenze. Restano invariati i limiti di cucitura, il formato PRT e la persistenza del riferimento locale.

**Rifiuti da distinguere dagli scarti di posa.** Sui 12.000 semi riletti, 1.528 rifiuti riguardano assi di superfici curve non paralleli all'estrazione, 1.125 il requisito di un solo guscio, 443 il rifilo e la cucitura degli offset e 68 la convergenza di intersezioni tolleranti. Il solo ordine Sformo → Svuota sui profili a L ha dato 123 successi su 124. Il rifiuto segnala l'inversione di un bordo della cavità. Nessuna delle 68 mancate convergenze ricade in questo sottogruppo. La fattibilità di tutti i rifiuti resta da stabilire.

### 8.12 · Prove permanenti e formule di controllo

[Le regressioni estese](../kernel/tests/test_geometry_chains.cpp) fissano le quote dei 13 scarti e dei due rifiuti recuperati. Dopo ogni stadio riuscito confrontano numero di facce, area, volume e baricentro riportato nella posa prevista. Richiedono l'esito atteso anche quando entrambe le pose darebbero lo stesso errore.

| Prova | Riscontro |
|---|---|
| Superficie libera cucita | In [test_shell_pose.cpp](../kernel/tests/test_shell_pose.cpp) rotazione, codec binario e poi svuotamento a 0,5 mm. Controllo della storia, delle cuciture e di punti interni su almeno sei facce della cavità. |
| Collassi a due soglie | Scatola 20 × 16 × 12 mm, due coppie di spigoli verticali con raggi 1 e 2 mm. Sei spessori da 0,8 a 2,2 mm, inclusi i due valori limite. Ogni angolo sottrae alla sezione interna (1 − π/4) max(0, R − t)². Dopo lo svuotamento il foro passante di raggio 1 toglie 2πt mm³. |
| Tangenze e raggi variabili | Otto spigoli tangenti su un unico contorno chiuso, legge 0,5 / 0,7 / 0,5 / 0,6 / 0,5 mm. Il foro centrale di raggio 0,7 attraversa 3 mm di materiale. |
| STEP in memoria | AP203, AP214 e AP242, due orientamenti, lettura con 1 e 4 thread richiesti. Raccordo, svuotamento e sottrazione dopo importazione di pezzo e cilindro. In 12 prove si ottengono 16 facce e uno scarto assoluto massimo di 1,14 × 10⁻¹² mm³ dal volume atteso. Sono modelli sintetici, senza verifica di file di terzi. |

Le 6.480 catene interne con utensili riletti hanno dato 3.517 successi e 2.963 rifiuti, con gli stessi esiti, stadi, volumi entro il criterio del runner e numeri di facce del riferimento precedente. La campagna esterna considera volume e facce finali. I suoi test permanenti controllano anche i risultati intermedi.

### 8.13 · Soglia del profilo a L e confronto in memoria

A 0,42 rad, semi 0–11999, i registri completi in memoria e dopo rilettura coincidono, con 8.004 successi, 3.996 rifiuti concordi e zero scarti. I primi 1.500 sono ora 998 successi e 502 rifiuti. Il miglioramento rispetto a 8.10 deriva dal recupero del seme 531. I due gruppi di 12.000 condividono gli stessi semi.

Sul seme 3272, il ramo stretto ha larghezza iniziale a = 9,74305764 mm e altezza h = 25,83741634 mm. Lo sformo positivo α restringe entrambe le pareti. Lo spessore t misurato normalmente alla parete sottrae t / cos(α) da ogni lato sul piano dell'apertura. La larghezza residua è a − 2 h tan(α) − 2 t / cos(α). Si annulla a t = 1,2699823813 mm. A 2,3878429341 mm richiesti dal seme sarebbe negativa di 2,25719 mm. È corretto impedire il ripiegamento della cavità.

`ExtendedPose3272` controlla nelle due pose tre spessori sotto la soglia fino a 0,0001 mm di distanza, il limite, il superamento di 0,0001 mm e la quota originale. Il volume di riferimento sotto soglia deriva dall'integrazione esatta delle sezioni quadratiche. Al collasso e oltre si verifica il rifiuto con sorgente intatta. La suite dei casi di posa estesi è passata anche nella build del solo kernel e con ASan e UBSan.

### 8.14 · Verifica indipendente del 26/12, libreria delle 20:26

Dati di Claude prima delle correzioni, con rilettura binaria. Il risultato di 8.13 vale solo per la posa a 0,42 rad e i semi 0–11999. Nella stessa posa, sui semi 12000–17999 divergono 15231, 16162, 17363 e 17772. A 2,13 rad intorno all'asse (−0,7, 0,4, 1) passante per (−310, 95, 41), 59 divergenze e 12 errori mesh su 9000 (0–5999 e 12000–14999). Sui primi 1500 le differenze scendono da 64 in a58ca3c a 12, inclusi due nuovi rifiuti (255, 260). Attorno a X, 45° e 90°, zero su 1500 per posa. Suite esterna 298 superati, 2 falliti (Flacone e UV), 1 saltato (overlay).

Gli anelli periodici di un cilindro possono oscillare in UV come quelli di un cono. La triangolazione per strisce unisce in ordine angolare i due anelli opposti senza fori. Restano i vincoli di monotonia e orientamento. Riprovati i 12 errori, nessuna discordanza mesh, 6 successi e 6 rifiuti successivi allo sformo. ExtendedPoseCylinderMesh controlla area di ogni faccia e volume a frecce 0,01 e 0,005 sui semi 972 e 2009. Il quilt razionale a UV 100000 senza rotazione supera la validazione completa. Restano tre rifiuti atomici, 22 prove UV superate.

### 8.15 · Correzioni e verifica dei 511 rifiuti

Il foglio **Offset 511** conserva il seme, l'ordine, le quote stampate dalla sonda e lo stadio del primo errore. Le quote visualizzate sono arrotondate. Per riprodurre le tangenze usare il seme o le costanti complete in `kernel/tests/test_geometry_chains.cpp`. D indica Sformo, R Raggio e S Svuotamento. La selezione è fissa sui 12.000 esiti iniziali della sezione 8.13. Un cambio di messaggio di errore da solo non conta come recupero.

| Esito alla riprova | Rifilo | Convergenza | Totale |
|---|---:|---:|---:|
| Catena completata | 22 | 38 | 60 |
| Svuotamento riuscito, sformo successivo rifiutato | 2 | 0 | 2 |
| Supporti separati | 381 | 0 | 381 |
| Sezione circolare chiusa prima della quota richiesta | 15 | 29 | 44 |
| Spessore invertito | 18 | 1 | 19 |
| Piano esterno al settore del raccordo concavo | 5 | 0 | 5 |
| Totale | 443 | 68 | 511 |

I due avanzamenti sono il 1221, con assi incompatibili con la direzione dello sformo successivo, e il 7595, con due gusci dopo lo svuotamento chiuso. I vincoli numerici riportati in Excel si riferiscono alla costruzione richiesta e alle adiacenze da conservare. Non dimostrano che sarebbe impossibile progettare una forma diversa.

- **Supporti separati**. In 370 casi la proiezione sulla normale del piano lascia un intervallo vuoto. Per il cilindro si sottraggono il raggio residuo e lo spostamento assiale massimo nel campo di rifilo. Per il toro si sottraggono il raggio minore residuo e la proiezione del raggio maggiore. In un caso la retta dei due piani manca il cilindro. In altri cinque casi (1704, 3902, 5939, 8738, 11121) tutti i poli della pezza NURBS di offset a pesi positivi restano sotto l'apertura. Per 4137, 8709, 10276 e 10450 due piani paralleli separati di due spessori dovrebbero avere un vertice comune. Nel 236 i cilindri paralleli sono disgiunti.
- **Apici e pareti**. Il raggio con segno alla quota h è r + h tan(a) + d / cos(a), con d orientato secondo la normale del supporto. Per un anello intero la chiusura prima della quota impedisce di mantenere l'apertura. Un settore di raccordo può invece terminare all'apice. Per le pareti opposte selezionate la distanza si annulla a t / (2 tan(a)). Nel 5168 si confrontano foro conico e faccia esterna alla quota del fondo interno, includendo il contributo di entrambi gli offset.
- **Adiacenze da cambiare**. Nei semi 189, 4187, 4204, 10325 e 10768 lo spessore supera il raggio del raccordo convesso. Dopo la sua contrazione il piano e il raccordo concavo adiacente si spostano su lati opposti del contatto. La normale del piano è perpendicolare all’asse. Su ogni generatrice la proiezione è quindi costante e basta limitarla sui bordi. Proiettando i poli Bézier a pesi positivi e scalando la parte radiale di (r + t) / r si ottiene un limite superiore per tutto il settore. I distacchi minimi, nell’ordine, superano 0,58297, 1,43057, 0,78704, 1,06163 e 0,31005 mm. I rifiuti preservano le adiacenze richieste. Una diversa costruzione che eliminasse altre facce resterebbe da valutare separatamente.

Nei semi 1547 e 17003 il messaggio passa da inversione del bordo a rifilo impossibile. Entrambi erano già rifiutati. Alla sommità della borchia il raggio residuo è rispettivamente −0,8440 e −0,4332 mm. Non fanno parte della selezione iniziale dei 511.

Il rifilo usa la generatrice tangente e il terzo piano, conserva le sezioni ellittiche e confronta gli assi dei cerchi completi quando la posizione delle cuciture differisce. Se il raccordo conico si annulla solo per parte dell'altezza, si tagliano gli spigoli al punto di tangenza e si mantiene la faccia conica fino all'apice. Nei prismi con un unico sformo e apice concavo già presente, lo spostamento del piano neutro di t / sin(|a|) è subordinato alla verifica del profilo iniziale, dei vertici, degli integrali e del volume asportato. Le prove 4008 e 11526 aprono la faccia 16 dopo lo sformo.

Per le tasche e i colli cavi si sformano separatamente i due contorni, con versi opposti. La sottrazione deve conservare il bordo di apertura e le facce piane. Il risultato passa i controlli B-rep e la storia viene trasferita solo a operazione riuscita. Non sono state modificate le tolleranze del kernel né la serializzazione di RigidModel.

### 8.16 · Flacone e pose multiple

Nel raccordo del flacone la curva di bordo della superficie di rivoluzione passava da un parametro vicino a 2π a uno vicino a zero. L'interpolazione attraversava il ramo lungo. La costruzione della pezza ora usa l'incremento angolare periodico locale, mantenendo il controllo delle interferenze. Per R0,3 si controllano la massa finita e l'accordo con il volume della mesh. Le riprove a due e tre bordi hanno restituito 35 facce e volume di circa 21.235,75 mm³.

Le proiezioni nelle intersezioni propagano l'errore dei prodotti scalari prima della sottrazione. Le sezioni dei raccordi possono cambiare riferimento di calcolo usando la geometria dei supporti. Il contatto sul vertice terminale della spline viene controllato sui poli della campata. Su piccoli archi, prima del collasso, si ricava il parametro dal piede sul piano tangente e si verifica nuovamente la normale. Per i prismi convessi con un solo settore cilindrico si può ricostruire la corda dai due piani tangenti. Questo tratta anche 4181 e 14526, emersi dopo il recupero dello sformo interno.

`--compare-pose` confronta la posa di partenza con quattro trasformazioni. `--reread` rilegge dal binario anche gli utensili prima delle booleane. I casi 2528 e 3534 esercitano due profili in scala 0,1. Il test indipendente usa il seme 731 e parte dal primo profilo casuale. Il comando completo per Linux è il seguente.

```bash
cmake --build forgecad-release --parallel 10
ctest --test-dir forgecad-release -j4 --output-on-failure
python3 tools/run_geometry_stress.py forgecad-release/kernel/forgekernel_stress --compare-pose --reread --jobs 5 --profiles 90 --output esiti-26.jsonl
python3 tools/run_geometry_stress.py forgecad-release/kernel/forgekernel_stress --compare-pose --reread --case 2528
```

### 8.17 · Misure Linux Release dopo le correzioni

Sui primi 12.000 semi a 0,42 rad il conteggio passa da 8.004 a 8.104 successi, senza perdite. Dei 100 recuperi, 60 appartenevano alla lista dei 511. Gli altri 40 riportavano inizialmente inversione di un bordo della cavità (25), raggio conico di riferimento negativo (11) o vettore nullo o non finito (4). Dei quattro scarti sui nuovi semi 12000–17999, tre riescono. Il 15231 si ferma correttamente in entrambe le pose sullo svuotamento. La pezza di offset della faccia 9 ha quota massima dei poli 21,3371 mm e pesi positivi, mentre l'apertura è a 23,0475 mm.

**Matrice interna con booleane.** Su 6.480 catene per ciascuna delle cinque pose, 4.484 completate, 1.996 rifiutate allo stesso stadio e 22.814 operazioni riuscite per posa. Confronto con i parametri del registro precedente, 3.517 successi confermati e 967 recuperi. Nessuno scarto di posa. Nessun errore di processo.

**Verifica indipendente dei volumi.** Per una sezione rettangolare con un raccordo, dall'area del rettangolo si sottrae (1 − π/4) ρ², con ρ il raggio residuo positivo. Integrando a tratti fino all'apice e dopo l'apice si usa la regola di Simpson esatta sulle quadratiche. In RDS l'arretramento orizzontale è t / cos(a). In RSD e SRD i lati interni ed esterni si muovono in direzioni opposte. Il controllo riguarda il terzo stadio, anche se la booleana seguente è rifiutata. Sui registri delle cinque pose passano 1.350 confronti RDS, 555 RSD e 420 SRD. Scarto relativo massimo inferiore a 2,20 × 10⁻¹³. Copie con volume del terzo stadio azzerato hanno prodotto 2.325 segnalazioni su 2.325. Il controllo è presente sia nel runner Python sia nella lettura dei registri per il confronto fra piattaforme.

**Sonda esterna con rilettura.** La riprova sulla libreria ricompilata comprende 30.000 confronti e 18.000 semi distinti. I campioni si sovrappongono. Si controllano gli identificativi, l’assenza di doppioni, l’esito e lo stadio raggiunto. Nei campioni comuni i registri coincidono. Nessun successo precedente perso a 0,42 o 2,13 rad.

| Rotazione | Semi | Successi | Rifiuti concordi | Scarti di posa | Errori mesh |
|---|---|---:|---:|---:|---:|
| 0,42 rad | 0–11999 | 8.104 | 3.896 | 0 | 0 |
| 0,42 rad | 12000–17999 | 4.064 | 1.936 | 0 | 0 |
| 2,13 rad | 0–5999 e 12000–14999 | 6.140 | 2.860 | 0 | 0 |
| X 45° | 0–1499 | 1.008 | 492 | 0 | 0 |
| X 90° | 0–1499 | 1.008 | 492 | 0 | 0 |

Dei 59 scarti a 2,13 rad, 47 catene riescono, comprese 255 e 260. Per le altre 12 lo svuotamento riesce ma lo sformo successivo richiede un solo guscio (6) o assi paralleli all’estrazione (6). Dei 12 errori mesh originari, 6 completano la catena, 4 incontrano il limite sui gusci e 2 quello sugli assi. La concordanza di posa riguarda le trasformazioni e i semi indicati. Un rifiuto concorde non basta per dedurre che la geometria sia impossibile.

### 8.18 · Superfici libere, 27 dicembre

La prima selezione di 25 suite è passata anche sulla revisione c28497d. La sonda aggiuntiva ha però trovato 10 attraversamenti ignorati su 12, con 8 controlli separati o tangenti. Il controllo esaminava due sezioni centrali contro il piano e tralasciava le coppie NURBS. La modifica dei poli verificava i contorni ma ometteva la ricerca di interferenze.

**Riferimento indipendente.** Una scatola alta 1 mm ha una o due pareti di grado 4, con una o quattro pezze. In una campata la funzione di Bernstein B₁⁴(t) = 4t(1−t)³ raggiunge 27/64 per t = 1/4. B₃⁴ raggiunge lo stesso valore per t = 3/4. Il massimo del prodotto è P = 729/4096. Se il peso di un solo polo interno è w e tutti gli altri valgono 1, il coefficiente razionale massimo è wP / (1 + (w−1)P). La soglia dello spostamento totale è quindi (1 + (w−1)P) / (wP) mm. Per due facce si applica metà spostamento per lato alla stessa posizione XY.

Con quattro poli contigui di pari peso, la funzione per asse è F(t) = B₁⁴(t) + B₂⁴(t). La derivata 4[(1−t)³ − 3t²(1−t)] dà il massimo interno in t = 1/(1+√3), oppure nel punto speculare invertendo gli indici. Nella stessa formula di soglia si usa P = F(t)². Il campionamento iniziale non rilevava due attraversamenti dello 0,1% oltre la soglia per due pareti NURBS, sia a peso 1 sia a peso 2. Il controllo riutilizza le valutazioni nelle due direzioni UV e, se necessario, raffina un minimo interno della distanza lungo la normale di riferimento, dimezzando il passo per 12 iterazioni. Per segnalare l’interferenza serve comunque un cambio di lato confermato entro i rifili.

**Regressione permanente.** `ExtendedPoseFreeformInterference` in `kernel/tests/test_geometry_chains.cpp` considera un polo o quattro poli vicini, due lati possibili per il picco, pesi 1 e 2, uno o due supporti NURBS, una o quattro pezze e quattro spostamenti relativi alla soglia (0,999, 1, 1,001 e 1,3). Le tre pose, compresa quella lontana, vengono rilette dal binario. Per sistema si verificano 192 attraversamenti, 96 distacchi e 96 tangenze. La tangenza esatta non è un attraversamento trasversale. Questa distinzione da sola non certifica che il solido sia producibile. `ExtendedPoseFreeformPoleEdit` verifica due modifiche valide e due rifiuti con operando e genealogia intatti. Entrambe le prove rientrano nella suite dei casi estesi.

**Metodo e limiti.** Contro un piano si usano i poli di Bézier per escludere pezze da un lato solo e sezioni esatte sulle regioni residue. Si riutilizzano le sezioni coincidenti. Per due NURBS si confrontano le gerarchie dei box, invertendo localmente la proiezione sul piano tangente. Un cambio di segno richiede conferma del punto sul supporto e dell’appartenenza a entrambi i rifili. Ogni rifilo si valuta sul proprio supporto. Nel prototipo due raccordi vicini al bordo erano segnalati erroneamente con residuo di circa 9,7 × 10⁻⁸ mm. Le sette prove sui supporti NURBS ora passano. La suite dei raccordi, che nel prototipo aveva superato il limite di 60 s sotto carico, è passata in 30,20 s nella selezione Linux di 44 suite. I tempi dipendono dal carico.

**Sformi già rifilati.** La prima suite completa ha segnalato tre falsi allarmi in `DraftDoubleSplineContact`, `DraftUnequalNecks` e `DraftSimultaneousMovingChains`. Fra pareti quasi tangenti un residuo normale di circa (0,9–1,25) × 10⁻⁸ mm lasciava il punto stimato a 1,03–1,43 × 10⁻⁷ mm dal bordo. La bisezione ora richiede anche che la corda fra gli estremi di segno opposto rientri nel budget già previsto per il fit delle intersezioni. Le tre prove originali passano senza escludere facce adiacenti.

Per ogni coppia la ricerca aggiuntiva esamina al massimo 128 sottodomini candidati contro un piano, fino a profondità 12, oppure 24 coppie di pezze NURBS con una griglia legata al grado, fino a 8 intervalli per asse. Un incrocio molto localizzato, una singolarità, una piega interna della stessa faccia o una coppia oltre il limite di ricerca possono sfuggire. Il controllo resta una ricerca di attraversamenti dimostrabili. Il kernel non ricava le decisioni geometriche dalla mesh e le tolleranze sono invariate.

### 9 · Rigenerazione del documento

Il test [document_regression.h](../tests/document_regression.h) valuta anche la differenza tra la geometria iniziale e la prima rigenerazione. Una discrepanza resta visibile anche se le ricostruzioni successive sono identiche. Il confronto include l'identità della lavorazione, l'ordine, il corpo proprietario, la topologia, le misure e i nomi. Per i solidi si confronta anche la distanza fra i baricentri in mm. L'esame B-rep include i loop e le interferenze supportate. Le prove parametriche aggiungono ±5% alle variazioni di ±0,1%.

Il test CTest `forgecad_document_rebuild_tests` usa il codec in memoria su due primitive, una fusione e un raccordo. Confronta gli stadi con e senza cache e con i worker del kernel abilitati o inibiti sul thread chiamante. Cambia e ripristina il raggio. Una traslazione intenzionale deve far fallire il confronto con la geometria iniziale. Le impronte restano nella diagnosi del test. Non si aggiungono dati al PRT. Su un documento esterno senza cache e senza riferimento indipendente il solo file non consente di ricostruire le misure della versione precedente.

La cache compatta rinvia esplicitamente le lavorazioni intermedie tramite `deferredGeometry`. All'apertura il confronto usa le geometrie presenti, controlla i riferimenti e richiede la ricostruzione delle forme rinviate. La ripetizione e il ripristino confrontano tutte le lavorazioni. Quando mancano le misure iniziali di uno stadio rinviato, il rapporto di base ne indica il limite. Il test sintetico dispone invece del riferimento completo precedente alla codifica.

Sul documento di regressione esistente `tests/data/superfice_piana_influenzata.prt` si è variato il raccordo 6. Il volume iniziale di 24,687146174 mm³ passa a 24,725835672 mm³ con R0,475 e a 24,646564128 mm³ con R0,525. Le varianti si ripetono senza scarti e tornano alle misure iniziali ripristinando R0,5. Impronta del file invariata. Misure e aree nel foglio **Misure PRT**.

La verifica automatica delle quattro combinazioni di cache e parallelismo è passata in CTest con Qt fuori schermo. L'esecuzione seriale inibisce i worker annidati del kernel sul thread chiamante. Il percorso automatico consente al kernel di scegliere i worker secondo la dimensione del problema. Non è una misura del numero di thread effettivamente utilizzati da ogni operazione.

### 10 · Matrice della regressione

Il [workflow manuale](../.github/workflows/geometry.yml) compila il solo kernel, esegue CTest e raccoglie i JSONL delle tre piattaforme. [Il confronto](../tools/compare_geometry_stress.py) verifica la completezza della matrice, i parametri, le cinque pose, gli esiti e gli stadi, poi volume e facce per lavorazione. La verifica locale su due campagne Linux ha dato zero scarti. Alterando appositamente l'ultimo stadio della posa ruotata di ID 0, il confronto rileva lo scarto e restituisce codice 1.

Il workflow comprende anche gli sformi, i supporti NURBS e una campagna indipendente con seme 731. Il generatore e il confronto accettano entrambi `--first-profile 6 --profiles 1 --seed 731` per ripetere i 72 ID da 432 a 503. Il confronto rifiuta omissioni, duplicati e ID esterni all’intervallo. Una prova con il numero di facce alterato sull’ultimo stadio di una posa ha prodotto uno scarto.

Per rigiocare la verifica senza Qt, CUDA o file CAD, usare una directory dedicata.

```bash
cmake -S . -B forgecad-release/geometry -G Ninja -DCMAKE_BUILD_TYPE=Release -DFORGECAD_KERNEL_ONLY=ON
cmake --build forgecad-release/geometry --parallel 10 --target forgekernel_stress forgekernel_shell_pose_tests forgekernel_blend_profile_tests forgekernel_draft_tests forgekernel_nurbs_support_tests
ctest --test-dir forgecad-release/geometry -R '^forgekernel_(geometry_.*|shell_pose_.*|blend_profile|draft|nurbs_support)_tests$' --no-tests=error --output-on-failure
forgecad-release/geometry/kernel/forgekernel_shell_pose_tests --exact ExtendedPose6889
```

Risultati precedenti alla verifica delle 20:26 per confronto storico.

| Ambiente | Verifica | Esito |
|---|---|---|
| Linux Release | Applicazione, kernel e programma delle prove del documento ricompilati | 647 test del kernel, 21 CTest mirati, suite dei profili e test del documento superati |
| Linux Release, solo kernel | 16 CTest della matrice e 10 aggiuntivi su classificazione, tangenze, rifilo e tolleranze | Tutti superati |
| Linux Clang, ASan e UBSan | 13 CTest, 60 prove dei raccordi, 19 estese comprese le soglie | Superati senza segnalazioni dei sanitizer |
| macOS | Prova iniziale del 26 dicembre | Mancava in questa campagna. Vedi sotto per CI e matrice del 27. |
| Windows | Prova iniziale del 26 dicembre | Mancava in questa campagna. Vedi sotto per la VM Windows 11. |

I gruppi di test si sovrappongono. La scansione completa ha registrato 645 risultati prima dell’interruzione del processo di controllo. Le due prove rimanenti, `ShellStitchedTolerantTangencies` e `SweepLocalFoldUsesSectionGeometry`, sono state rilanciate per nome e superate. Anche il confronto in memoria è stato completato rilanciando i blocchi incompleti. Il controllo finale richiede tutti gli ID da 0 a 11999 una sola volta.

Nella verifica del 26 dicembre mancavano i registri macOS e Windows. Nessuna prova interattiva del viewport. La copertura delle intersezioni fra superfici libere rimane parziale.

La mappa di quella revisione contava 1.009 file e 15.225 relazioni.

#### Esito Linux dopo la verifica esterna

La build Release completa è stata eseguita senza selezione di target. Una prima esecuzione con sei processi durante le campagne e la generazione della mappa ha superato i 60 s del test dei profili di raccordo. Lo stesso test è passato isolato in 16,63 s. Nella suite successiva il test ha richiesto 33,16 s. Il limite è rimasto invariato. Nella verifica finale con quattro processi, 303 CTest superati, nessun fallimento e un test saltato su 304. Tra i test superati figurano il flacone, la validazione UV, la matrice con seme indipendente e il gruppo da 647 prove del kernel.

Il test saltato, `forgecad_overlay_uniform_tests`, è passato separatamente con `QT_QPA_PLATFORM=xcb LIBGL_ALWAYS_SOFTWARE=1`. Il risultato riguarda il rendering software. Le 21 prove ExtendedPose sono state ricompilate con Clang, ASan e UBSan e superate senza segnalazioni, anche con la ricerca delle perdite attiva. Mappa rigenerata e verificata su 484 unità senza diagnostica, 1.009 file e 15.237 relazioni. La directory locale `forgecad-release/verifica-kernel-26-12/` conserva sonde esterne, registri e impronta SHA-256 della libreria. La cartella di build è esclusa da Git.

#### Verifica locale del 27 dicembre

**Risultato.** Linux e Windows 11 concordano su tutte le 6.480 catene del seme 26, ciascuna provata nella posa originale e in quattro trasformazioni con rilettura binaria del pezzo e degli utensili. Le 4.484 riuscite e i 1.996 rifiuti si riferiscono alle catene, che diventano 32.400 esecuzioni per sistema. Nessuna riuscita persa rispetto al riferimento Linux del 26 dicembre. I 114.070 stadi completati concordano per operazione, facce e volume entro soglia. Il seme indipendente 731 aggiunge 360 esecuzioni per sistema, con 32 catene riuscite, 40 rifiutate e nessuno scarto. Sono campioni distinti dalle sonde esterne del punto 8. Un rifiuto concorde può ancora riguardare un caso fattibile.

**Misure.** Il confronto usa la soglia relativa preesistente di 10⁻⁶ sui volumi. La tabella riporta anche gli scarti minori fra i valori a 17 cifre delle lavorazioni corrispondenti. Il massimo relativo è calcolato rispetto a Linux e può trovarsi su una lavorazione diversa dal massimo assoluto.

| Posa | Stadi confrontati | Volumi diversi in virgola mobile | Massimo assoluto (mm³) | ID e operazione | Massimo relativo |
|---|---:|---:|---:|---|---:|
| Riferimento | 22.814 | 150 | 1,863e-09 | 288, DRSB · S (3) | 1,454e-15 |
| 0,42 rad | 22.814 | 417 | 1,863e-09 | 335, USRD · D (4) | 2,368e-15 |
| 2,13 rad | 22.814 | 1.484 | 3,492e-09 | 6049, DRBS · S (4) | 2,962e-14 |
| X 45° | 22.814 | 21.330 | 9,313e-09 | 2905, DRUS · U (3) | 2,03e-14 |
| X 90° | 22.814 | 448 | 1,863e-09 | 5233, DRIS · S (4) | 1,807e-15 |

**Windows 11.** Esecuzione nativa nella VM locale di binari x64 compilati su Linux con MinGW GCC 16.2. Una definizione unica del token di annullamento per thread risolve il collegamento su MinGW. Sono passate 225 prove mirate, di cui 123 sformi, 60 raccordi, 33 pose e svuotamenti, 7 supporti NURBS e 2 prove di annullamento. I 384 casi analitici della sezione 8.18 sono interni alla suite di posa.

La prima matrice usava un processo per esecuzione. Dopo gli aggiornamenti di Windows si sono recuperate le righe complete, ripetendo le prove mancanti o scadute e verificando ogni ID con la sua posa e i parametri. Questa prima campagna precedeva le ultime correzioni sulle NURBS. La seconda ha usato il kernel finale e due processi persistenti, uno per gli indici pari e uno per i dispari, richiamando lo stesso ingresso C++ del programma di stress con gli stessi argomenti. Entrambe sono state confrontate con il riferimento Linux finale.

**Linux.** Build Release completa senza selezione dei target, 303 CTest superati su 304, zero fallimenti. L’overlay saltato è passato separatamente su XCB con rendering software. I 21 CTest selezionati da `geometry.yml` sono passati anche nella configurazione solo kernel. Con Clang, ASan, UBSan e rilevamento delle perdite sono passate 103 prove, incluse le tre regressioni sugli sformi. Mappa rigenerata e verificata su 485 unità, 1.010 file, 15.247 relazioni e nessuna diagnostica.

**Riproducibilità e limiti.** I dati locali sono in `forgecad-release/verifica-kernel-27-12/`, con JSONL, risultati Windows, programmi delle sonde, log e impronte SHA-256. I nomi `win-jobs` e `win2-jobs` distinguono la campagna a processi separati dalla ripetizione finale. Per ripetere il confronto dalla radice del progetto si possono usare i comandi seguenti.

```bash
d=forgecad-release/verifica-kernel-27-12
python3 tools/compare_geometry_stress.py "$d/lgrid.jsonl" "$d/win-jobs.jsonl" "$d/win2-jobs.jsonl"
python3 tools/compare_geometry_stress.py --seed 731 --first-profile 6 --profiles 1 "$d/lholdgrid.jsonl" "$d/win3-hold.jsonl"
```

Il confronto seguente include macOS nativo. Resta separata l’esecuzione remota di geometry.yml con ClangCL su Windows. Le prove Windows riguardano il kernel. L’interfaccia grafica non è stata provata sulla VM.

### Verifica del 27 dicembre su documenti e pose lontane

I dati iniziali su documenti e piattaforme descrivono lo stato di 4bb4c5e. Per il confronto dopo l’integrazione della sweep, vedere [Verifica successiva alla revisione esterna](#verifica-successiva-alla-revisione-esterna).

#### Controllo degli incroci

La verifica esterna su c28497d segnalava F305/F315 ed E751. Prima della correzione locale, sullo stesso FlaconeSephora comparivano F17/F147 ed E79. Il controllo esamina la curva **rifilata** dello spigolo condiviso o il vertice incidente e usa la tolleranza propria di quell'entità. Non si estende il margine al resto delle due facce. Nessun aumento della tolleranza globale.

Sul B-rep ricevuto dalla verifica esterna, riducendo solo il margine di E79 ricompare 17/147, riducendo solo quello di E751 ricompare 305/315. Le prove permanenti in memoria ricreano entrambe le configurazioni, NURBS/NURBS e NURBS/piano, in due pose. Restano rilevati gli attraversamenti sulle superfici libere e quelli sulle pareti sottili. Una prova locale con la vecchia costruzione errata del flacone ha confermato il rifiuto dello spigolo 18 attraverso la faccia 28 con due e tre bordi selezionati.

#### Documenti locali

La sonda [audit_prt.py](../tools/audit_prt.py) copia un PRT alla volta in una directory temporanea, esegue il viewport offscreen e verifica l'impronta SHA-256 prima e dopo. Produce una riga per ogni lavorazione, anche se fallita o soppressa. Le lamine non hanno volume. Un errore di integrazione è esplicito. Non esiste un limite di quattro corpi. Il confronto richiede stessa impronta del documento, indice e ID della lavorazione. La soglia di segnalazione del confronto numerico è 10⁻⁸ relativa o 10⁻⁶ mm³ assoluta. Non influenza la costruzione del B-rep.

Prima di una modifica e dopo la ricompilazione, usare nomi di rapporto distinti. La seconda esecuzione restituisce 1 per differenze da ispezionare, 2 se manca un documento del campione in esecuzione. Il rapporto completo viene comunque scritto in presenza di scarti misurati.

```bash
python3 tools/audit_prt.py forgecad-release/forgecad_view_tests "$PRT_DIR" /tmp/prima.json --jobs 2
cmake --build forgecad-release --parallel 10
python3 tools/audit_prt.py forgecad-release/forgecad_view_tests "$PRT_DIR" /tmp/dopo.json --baseline /tmp/prima.json --jobs 2
```

Per le revisioni precedenti alla modalità `--audit-rebuild` è stato collegato lo stesso rilevatore agli oggetti dei rispettivi runner. La base storica è v0.2.0-alpha (1424428), la misura prima delle correzioni è su ee3ea42. I dati dei clienti e i file PRT restano fuori da Git.

| Documento | Errori alpha | Prima | Dopo | Primo errore residuo e diagnosi |
|---|---:|---:|---:|---|
| FlaconeSephora | 1/11 | 2/11 | 1/11 | Solido cucito 5, indice 10, lascia 24 bordi liberi. L'errore del raccordo all'indice 9 era una regressione. |
| Scatola | 9/17 | 15/17 | 9/17 | Sweep 9 esaurisce le suddivisioni. Il riferimento perduto a Raccordo 2 era una regressione. |
| Flacone3 | 10/17 | 10/17 | 10/17 | Riempimento 1, riferimento associativo non risolto nello schizzo 7, già presente. |
| Mouse | 9/18 | 9/18 | 9/18 | Raccordo 12, sezione non trovata, già presente. |
| prova con loft | 3/7 | 3/7 | 3/7 | Superficie planare 1, loop aperto, già presente. |

Sulle 377 lavorazioni di 23 documenti, 18 file si rigenerano senza errori. Le lavorazioni in errore scendono da 39 a 32, lo stesso totale della versione alpha. I cinque file elencati conservano lo stesso primo errore che avevano in 1424428. Le due regressioni eliminate interrompevano prima la storia di FlaconeSephora e Scatola.

Il confronto diretto con l'alpha mostra 28 differenze di volume su sette documenti. Per distinguere l'effetto del calcolo di massa da quello della costruzione ho collegato alle geometrie dell'alpha il calcolo di massa corrente, adattando l'accesso agli spigoli. Con questo controllo a parità di integratore, sui 23 documenti coincidono gli esiti, i messaggi, le facce e i volumi entro la soglia del confronto. L'accordo delle misure non certifica l'identità delle superfici.

Su Scatola quattro spigoli interni fra piani hanno ora una retta esatta al posto della B-spline. Il punto salvato corrispondeva a uno spessore di 1 mm, quello ricostruito è 1,5 mm. Sulla stessa base si richiedono nome, indice persistente e contesto dei due piani non paralleli. Un riordino o un contesto diverso non autorizzano questa conversione. La prova in memoria verifica anche gli indici incoerenti.

#### Nuove pose e tassellazione

La sonda esterna usa le catene casuali D/R/S. È distinta dalla matrice interna con booleane. Si legge il corpo trasformato da binario senza salvare un riferimento locale. La correzione conservativa della generatrice tangente agisce su una copia per l'estrazione del profilo. Le proiezioni devono rientrare nella precisione già dichiarata da bordi e vertici.

| Semi | Verifica |
|---|---|
| 20545 | Nel collo cavo il raggio residuo è R − t + 2h tan(α). Il rifilo che conserva due anelli rifiuta la seconda falda del cono. Prova anche sotto la soglia e con operando immutato. |
| 23340, 24614, 24823 | Le due basi di un raccordo possono avere parametri diversi alla tangenza. La generatrice si ricava dai supporti prima dello sformo. Riescono anche con rilettura. 24823 è provato anche con centro diviso per dieci. |
| 25343 | L'ellisse comune si restringe per omotetia. Il controllo distingue l'errore di rappresentazione del centro globale da quello dei semiassi locali, mantenendo il limite sulla somma. Riesce lo svuotamento chiuso. Lo sformo rifiuta due gusci. |
| 27245, 28778 | Due cilindri tangenti allo stesso piano determinano il vertice tramite le generatrici. Il sistema iterativo delle tre normali perde rango. |
| 27742 | Il rifilo su più lati usa anche basi dei supporti piani per ridurre l'errore dei contatti nelle booleane successive. |
| 22933 | La cucitura meridiana del toro contiene più segmenti. La striscia triangolata reinserisce ogni campione. Area per faccia e volume orientato sono controllati a freccia 0,01 e 0,005, con centri moltiplicati per 0,97, 1 e 1,02. |

Per il toro 22933 a freccia 0,01 il volume della mesh passa da −303,18 a 6.635,32 mm³ contro 6.638,85 del B-rep. La faccia 18 passa da 162,78 a circa 148,49 mm² contro 148,698. La discretizzazione resta approssimata.

La ripetizione copre 10.000 semi distinti, ciascuno nella configurazione di partenza e in una seconda posa con rilettura. Il confronto della sonda riguarda esito e stadio, più facce e volume finale per le catene riuscite. Gli otto scarti iniziali comprendono i cinque della verifica esterna e tre emersi proseguendo su trasformazioni diverse.

| Semi | Riuscite | Rifiuti | Differenze di posa iniziali | Differenze alla verifica |
|---|---:|---:|---:|---:|
| 20000–26999 | 4.668 | 2.332 | 5 | 0 |
| 27000–28999 | 1.317 | 683 | 3 | 0 |
| 29000–29999 | 663 | 337 | Campione indipendente | 0 |
| Totale | 6.648 | 3.352 | | 0 |

I risultati comprendono le quattro ripetizioni isolate e la controprova del 20798 descritte sotto. Un rifiuto concorde non implica che la forma richiesta sia impossibile. I 3.352 rifiuti non sono stati tutti classificati per fattibilità.

| Semi | Centro di rotazione (mm) | Asse | Angolo (rad) |
|---|---|---|---:|
| 20000–21499 e 25500–26999 | (700, −1200, 350) | (0,3 · −1 · 0,55) | 1,13 |
| 21500–22499 | (0, 0, 0) | (0 · 0 · 1) | 0,2967 |
| 22500–23499 e 24500–25499 | (4000, 2500, −3000) | (0,8 · 0,6 · −0,2) | 2,9 |
| 23500–24499 | (15, 8, 3) | (1 · −0,1 · 0,9) | 0,031 |
| 27000–27999 | (−1800, 3900, 820) | (−0,9 · 0,05 · 0,74) | 1,97 |
| 28000–28999 | (810, −430, 33) | (0,6 · 0,44 · 0,7) | 2,4 |
| 29000–29499 | (185, −337, 91) | (0,72 · 0,09 · −0,3) | 1,53 |
| 29500–29999 | (−830, 409, 1100) | (−0,4 · 0,9 · −0,61) | 2,71 |

Nel gruppo 28000–28999 i semi 28547 e 28731 hanno superato i 40 s a bassa priorità. Eseguiti singolarmente senza modificare il limite, entrambi sono riusciti in circa 25 e 21 s rispettivamente.

Il seme 20798 viene segnalato dalla sonda sulle facce 6 e 15 a freccia 0,01 mm. Nelle due pose lo scarto radiale fra lo spigolo 30 e il cilindro è 0,000446 mm. Ripetendo il controllo dei triangoli a freccia 0,0001 mm, il falso allarme scompare e lo sformo si arresta in entrambe le pose per asse non parallelo all’estrazione. Il registro grezzo conserva la prima segnalazione.

Sul campione 29000–29999 i semi 29820 e 29895 sono scaduti sotto carico a 40 s. Ripetuti singolarmente con lo stesso limite, il secondo è riuscito. Nel primo il piano di apertura dista 2,095138 mm dagli assi dei due raccordi paralleli al piano. Dopo lo svuotamento il raggio è 1,272129 mm. Manca quindi un contatto di 0,823009 mm in entrambe le pose. Il rifiuto è necessario se si conserva quel rifilo.

#### Piattaforme

La [CI del gruppo Linux ASan e UBSan 2/3](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/runs/52059367700/job/160968572837) su c28497d si è conclusa con successo. La [CI macOS](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/runs/52059367700/job/160968572940) ha superato i 152 test configurati. Sono esiti storici, distinti dalle prove locali sulla revisione in lavorazione.

Su Apple Silicon la prima matrice aveva gli stessi esiti ma 72 angoli differivano di un bit fra librerie matematiche. Il generatore calcola ora la serie di atan in aritmetica decimale a 48 cifre nel solo intervallo di generazione. Gli input di Linux e Windows sono rimasti invariati. Il confronto rigoroso con macOS passa per 6.480 catene × 5 pose e 72 × 5 con seme 731. La matrice contiene 4.484 successi e 1.996 rifiuti concordi per posa. Zero differenze su questo insieme non prova l'invarianza per tutte le trasformazioni.

La CI Linux abilita il viewport offscreen. Mouse e Applicatore hanno test separati che riportano lo skip se manca il documento. La fixture compressa del raccordo del flacone resta obbligatoria. Il nuovo workflow non è stato pubblicato.

La build Linux completa, senza selezione dei target, è seguita da 305 CTest. 304 superati, nessun fallimento, un test OpenGL saltato offscreen e superato separatamente su XCB con rendering software. Una prima suite sotto carico aveva segnalato un errore intermittente di rilascio del corpo in `forgecad_document_lifetime_tests`. Venti ripetizioni isolate e la suite finale sono passate. La causa non è stata accertata. Su Linux sono passate anche sette regressioni mirate con ASan e UBSan.

Sul Mac sono passati i 28 casi di `ExtendedPose` e i 21 CTest della selezione geometrica. Il test dei profili di raccordo aveva superato il limite nella prima esecuzione. È passato isolatamente e nella selezione completa, mantenendo lo stesso limite di 60 s e tenendo attivo il Mac.

La mappa locale è stata rigenerata e verificata su 485 unità di compilazione, 1.012 file e 15.266 relazioni, senza diagnostica. Dal viewport è risolta la chiamata al rilevatore di rigenerazione e da lì a caricamento, storia, viewport e calcolo di massa. Il programma Python è censito ma le chiamate esterne da Python non sono relazioni C++.

La verifica finale su Windows 11 ha usato il kernel MinGW x64 compilato da Linux ed eseguito nella VM. Passano i 28 test di `ExtendedPose`. Le 6.480 catene × 5 pose e le 72 × 5 del seme 731 concordano sui tre sistemi per esito, stadio, numero di facce e volume entro soglia. Su 114.070 stadi della matrice principale lo scarto massimo assoluto rispetto a Linux è 4,191 × 10⁻⁹ mm³ sul Mac e 9,313 × 10⁻⁹ mm³ su Windows. Un'ulteriore esecuzione integrale dei 1.000 semi indipendenti in Linux coincide riga per riga con i risultati verificati, senza scadenze.

#### Scatola prima della correzione

Il confronto precedente termina a 4bb4c5e. Su ee3ea42 il primo errore era Raccordo 2. Il recupero dei riferimenti ha riportato Scatola alle prime otto lavorazioni valide della versione alpha. La nona si fermava nella verifica globale delle superfici. Le otto successive dipendevano dalla sweep, a partire da Unione 10.

La sweep chiusa ha quattro tratti di profilo e otto di percorso. Le porzioni 3 e 4 si incontrano alla chiusura del profilo fra rettilineo e curva, intorno a (47, −25, 35) mm. Alla profondità 24 il controllo locale considera quattro porzioni, con velocità parametriche di circa 94 e 4,24 mm per unità. Nella stima conservativa il limite cumulato di 8,35 × 10⁻⁹ mm per le discontinuità di bordo diventava 1,14 × 10⁻⁵ mm contro una tolleranza di 10⁻⁷ mm. La verifica restava inconcludente anche con profondità 32 e 40. Il prototipo esterno certificava le 32 superfici a profondità 8 ma presupponeva che le celle fossero allineate.

#### Sweep e rivoluzione integrate

Il kernel usa scale locali per striscia di parametri e il limite inferiore di Gershgorin per l’autovalore minimo. Prima della riscalatura `certifyRegion` raccoglie tutti gli estremi in U e V. Richiede un intervallo elementare per direzione, numero esatto di celle e una sola occupazione di ogni posizione. Se la verifica fallisce, il certificato resta irrisolto. Il test a T sulle due direzioni distingue il codice integrato dal prototipo. Restano invariati le tolleranze e il limite di profondità 24.

Nello sweep circolare la classificazione verifica sia la direzione della retta sia l’errore di sottrazione delle coordinate globali. I casi inclinati 41 e 55 generano cilindri. Le inclinazioni che escono dal dominio del cono analitico conservano la superficie razionale o la generatrice della rivoluzione. In Rivoluzione sostituire la soglia storica con l’uguaglianza esatta cambiava il tipo dei supporti e interrompeva cinque documenti. Quella variante è stata ritirata.

La selezione permanente ha superato 38 test su 38. Comprende rettangoli raccordati con w/ρ di 0,995 e 1,005 e percorsi a omega con code di lunghezza 0,997 T e 1,003 T, dove T = (ρ − w) cos(d) / sin(d). Sono coperti archi analitici e NURBS, suddivisioni, pose inclinate e volume secondo Pappo. Le sonde esterne ricompilate sul kernel finale hanno accettato le 96 sweep valide con volume corretto e rifiutato tutte le 124 autointersecanti.

#### Ripetizione delle verifiche

I risultati locali sono in `forgecad-release/verifica-kernel-27-review/`, esclusa da Git. In `pezzi/` le chiavi dei rapporti conservano i nomi originali. I rapporti includono le impronte dei documenti. Gli originali non sono inclusi. Per ripetere su un campione identico, indicare in `PRT_DIR` la cartella dei 23 documenti e scegliere un nome JSON non ancora esistente.

```bash
d=forgecad-release/verifica-kernel-27-review
python3 tools/audit_prt.py forgecad-release/forgecad_view_tests "$PRT_DIR" /tmp/verifica-successiva.json --baseline "$d/pezzi/finale.json" --jobs 2
m="$d/matrici"
python3 tools/compare_geometry_stress.py "$m/linux.jsonl" "$m/mac3.jsonl" "$m/wincheck-jobs.jsonl"
python3 tools/compare_geometry_stress.py --seed 731 --first-profile 6 --profiles 1 "$m/linuxhold.jsonl" "$m/mac3hold.jsonl" "$m/wincheck-hold.jsonl"
```

#### Diagnosi dei quattro primi errori storici

Le misure sono state raccolte durante la rigenerazione su copie locali, prima del primo errore di ciascun documento. Lo stesso arresto era presente nella v0.2.0-alpha. I messaggi a valle dipendono da queste quattro lavorazioni.

| Documento e prima lavorazione in errore | Riscontro | Classificazione e conseguenza |
|---|---|---|
| FlaconeSephora, Solido cucito 5 | Le due superfici cucite con tolleranza 0,00001 mm formano un guscio con 24 bordi liberi. I bordi formano un unico contorno esteso per oltre 34 mm. | Modello aperto. Per ottenere un solido occorre completare la copertura. Raccordo 9 resta valido. |
| Flacone3, Riempimento 1 | Nello Schizzo 5 le curve collegate a E6 ed E7 di Raccordo 6 passano da 1.834 a 1.843 punti di controllo. La corrispondenza dei controlli salvati fallisce e Schizzo 7 perde la sorgente. | Compatibilità associativa dello schizzo salvato. Il problema si manifesta prima della chiamata al riempimento del kernel. Nessuna sostituzione per prossimità. |
| Mouse, Raccordo 12 | Su Taglio 9, spigoli 2 e 12, la B-spline cambia normale ai nodi interni v=1 e v=2. Con punti distanti meno di 8 × 10⁻⁹ mm le normali differiscono di 0,001357 e 0,001419 in norma. A R2 il centro della sfera salta di 0,002713 e 0,002839 mm. | Geometria del supporto priva di continuità G1 in quei punti. Il metodo di raccordo continuo non può proseguire con lo stesso contatto. Servirebbe regolarizzare il supporto o progettare una transizione tra tratti. |
| prova con loft, Superficie planare 1 | I sei bordi selezionati a y=100 hanno due estremi a z=24 e z=24,00667477 mm per x=9,09326674. Il divario supera circa 240 volte la tolleranza locale di 0,0000277804 mm. | Contorno del modello aperto. Chiuderlo automaticamente introdurrebbe un bordo o sposterebbe la geometria. |

Nessuna di queste misure giustifica una modifica delle soglie del kernel. Restano da risolvere le definizioni dei modelli o il trasferimento dei vincoli fra rappresentazioni diverse della curva. Le sonde di misura sono diagnostiche locali. Il controllo ripetibile dei risultati è affidato a `tools/audit_prt.py`.

### Verifica successiva alla revisione esterna

#### Condizionamento geometrico dopo rilettura

Le coordinate globali dei punti di contatto perdono precisione quando la loro distanza dall’origine è grande rispetto alle dimensioni del pezzo. In una sequenza di tagli tangenti l’ordine delle booleane può anche determinare se il raccordo resta analitico o viene sostituito da patch approssimate.

- Per i raccordi su pezzi lontani si ripete la sequenza in una base piana del corpo quando fallisce o produce bordi imprecisi. Si mantengono gli ID e si controlla il risultato nella posa di ingresso. Si scartano sostituzioni con più facce B-spline o con errore aumentato su bordi già approssimati.
- Fra cilindri dello stesso raggio che si riducono insieme, l’offset può ricostruire l’ellisse sul piano bisettore. Si controllano assi, centro, estremi e poli della B-spline sorgente. Restano attive le verifiche di orientamento e di compenetrazione.
- Nel caso 41016 la sottrazione di tre utensili falliva vicino all’origine. La successiva approssimazione delle superfici impediva il collasso locale dei raggi. Solo se falliscono i tentativi precedenti e gli utensili sono tutti sottrattivi, si prova l’ordine inverso. Ora lo svuotamento riesce in entrambe le pose. Il successivo sformo richiede un solo guscio ed è rifiutato in entrambe.
- Per i prismi con raccordi longitudinali e bordi tolleranti lontani dall’origine, lo svuotamento con una sola apertura piana può usare il riferimento di quella faccia. Il risultato deve superare il controllo B-rep nella posa finale.

Le sei prove permanenti `ExtendedPoseDistant*` passano su Linux. Comprendono le nuove regressioni 41016, 41575, 42464 (anche con centro ridotto), 42959, 43812 e 43884, più 47855, 47861, 48885 e 48920 trovati nelle prove successive. Per ogni passaggio riuscito si confrontano facce, area, volume e baricentro. La rilettura binaria precede le lavorazioni. Non si aggiunge alcun riferimento persistente al formato del corpo.

La variante sperimentale che ricalcolava sempre i raccordi lontani in una base locale è stata scartata. Aveva introdotto altri scarti e, sul 40764, un errore di volume della mesh.

#### Nuovi semi e pose di controllo

Le sonde esterne ricompilate con il kernel di c539e00 confrontano la catena all’origine con quella sul corpo ruotato e riletto da binario. Sono registrati esito e stadio di arresto, numero di facce e volume finale per le catene riuscite. A ogni passo la sonda verifica B-rep, massa positiva e finita, triangolazione, volume mesh entro l’1% del B-rep e incroci sulle triangolazioni. Queste prove non equivalgono a una certificazione analitica universale. La soglia dell’1% appartiene alla sonda esterna, non al kernel.

| Semi inclusi | Centro di rotazione in mm | Asse | Radianti | Riuscite | Rifiutate | Scarti |
|---|---|---|---:|---:|---:|---:|
| 40000–41999 | (2600, 1900, −750) | (0.45, 0.2, −1) | 0,77 | 1384 | 616 | 0 |
| 42000–43999 | (−5200, 300, 4100) | (1, 0.35, 0.6) | 2,35 | 1351 | 649 | 0 |
| 44000–45499 | (12, −40, 7) | (0.1, 1, 0.4) | 1,71 | 988 | 512 | 0 |
| 45500–46999 | (350, −220, 480) | (−0.5, 0.5, 0.9) | 0,63 | 1005 | 495 | 0 |
| 47000–47499 | (−2360, 1200, 1870) | (0.15, −0.46, 0.92) | 1,26 | 334 | 166 | 0 |
| 47500–47999 | (4720, −3700, −991) | (1, 0.75, −0.4) | 2,77 | 349 | 151 | 0 |
| 48000–48499 | (2100, −3640, 1200) | (0.81, 0.3, −1.1) | 2,24 | 345 | 155 | 0 |
| 48500–48999 | (−3680, 4250, −2270) | (−0.55, 0.29, 1) | 1,32 | 345 | 155 | 0 |
| 49000–49499 | (980, −1050, 760) | (0.6, −0.73, 0.9) | 1,52 | 343 | 157 | 0 |
| 49500–49999 | (−2110, 1710, 890) | (−0.79, 0.25, 1) | 1,88 | 329 | 171 | 0 |
| **Totale** | | | | **6773** | **3227** | **0** |

Le prime due pose riprendono quelle dei sei scarti segnalati su 4bb4c5e. Per i 3.000 semi vicini all’origine la revisione indicava solo una distanza massima. Qui sono state scelte due rotazioni esplicite. I semi 47000–48999 hanno contribuito al lavoro di correzione. Gli ultimi 1.000 semi, con due pose ulteriori, sono stati riservati alla verifica finale. La distanza del centro di rotazione non è una soglia di sicurezza per il pezzo.

Al primo passaggio 9.997 catene si sono concluse entro 40 secondi. Con la stessa libreria e un limite diagnostico di 180 secondi, il 42119 è riuscito, il 43955 si è fermato allo sformo e il 47678 allo sformo dopo il raccordo. Le ripetizioni sotto carico hanno richiesto rispettivamente 115,4, 78,1 e 100,9 secondi. Gli esiti sono concordi. Resta un costo di calcolo da monitorare. Nessun crash né errore mesh rilevato sui 10.000 esiti completi. Un rifiuto concorde non dimostra l’impossibilità geometrica dell’operazione.

#### Risultato della build e della rigenerazione

La build Linux Release completa con almeno 10 processi, senza selezione dei target, è riuscita. La prima esecuzione dei 305 test in parallelo alla rigenerazione dei documenti ha dato 301 superamenti, tre timeout e un test OpenGL saltato. Ripetendo in serie soltanto i timeout con gli stessi limiti sono passati `forgekernel_blend_profile_tests` (17,42 s), `forgekernel_surface_mapping_tests` (21,98 s) e `forgekernel_mapping_global_validation_tests` (28,25 s). L’overlay è passato separatamente con X11 e rendering software. I 305 test hanno quindi avuto tutti un esito positivo, includendo le ripetizioni.

Con `tools/audit_prt.py` e la baseline `pezzi/finale.json`, 22 documenti su 23 danno rapporti identici. **Scatola passa da 9 errori a 0 su 17 lavorazioni**. Le prime otto lavorazioni restano identiche. Sweep 9 produce 32 facce e 591,423024 mm³. Riescono anche tutte le otto lavorazioni dipendenti. Il totale scende da 32 a 23 errori su 377 lavorazioni e da cinque a quattro documenti con errori. I quattro primi arresti sono descritti sopra.

La copia in uso di Scatola era cambiata durante le verifiche. La prima campagna finale ne ha ricostruito tutte le 18 lavorazioni. Per il confronto storico è stata eseguita una seconda campagna su copie di tutti e 23 i file, verificando la corrispondenza di ciascuna impronta con il riferimento. Solo quest’ultima entra nei conteggi su 377 lavorazioni. Nessun originale è stato sovrascritto.

I risultati locali, esclusi da Git, sono in `forgecad-release/verifica-sweep-27/`. Le cartelle `pose/`, `sweep/`, `primi-errori/` e `log/` contengono le prove, le ripetizioni e il confronto con la baseline. Il file `SHA256SUMS` consente di verificarne l’integrità. La matrice Mac e Windows sopra riportata riguarda la revisione precedente. Non è stata ripetuta sul nuovo kernel. La CI del push è una verifica separata.

#### Prima CI con test grafici Linux

Sul [commit 2d824f6](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/runs/52092312089) sono passati 291 test Linux, 5 sono stati saltati e 2 sono falliti. Su macOS sono passati 149 test e 3 sono stati saltati. I gruppi sanitizer 1/3 e 3/3 sono passati. Il primo tentativo del gruppo 2/3 si è fermato con codice 143 e segnale di arresto del runner.

Il secondo tentativo si è fermato con un altro arresto del runner (codice 143) dopo 246 prove su 247. Era attivo solo il raccordo sul contorno a 46 spigoli. Restavano 893 MiB disponibili all’ultimo campione. I registri non stabiliscono la causa dello spegnimento.

Su una copia isolata di 2d824f6 le 247 prove del gruppo 2/3 sono passate con ASan e UBSan a due processi. La prova del contorno con 46 spigoli tangenti ha occupato da sola oltre 7 GiB. La configurazione successiva riduce da quattro a due i processi simultanei del solo gruppo 2/3. I limiti dei test sono invariati.

Sul contorno sono ora eseguiti due test distinti, uno per raggio. Lo script dei sanitizer attende che siano terminati gli altri processi del gruppo prima di avviare ciascuno dei due. Nella verifica locale con ASan e UBSan sono passati entrambi. R7 in 6:44,29 con picco RSS di 5,62 GiB. R4 in 10:10,57 con picco RSS di 11,54 GiB. La distribuzione del nuovo elenco è di 247 prove per gruppo, 741 in tutto, ognuna assegnata una sola volta. Dopo la separazione su Qt 6.10.2 la suite completa ha impiegato 1614,22 secondi sotto carico con 292 prove superate, cinque skip e 2 timeout. Le ripetizioni in serie con limiti invariati hanno portato a 294 superamenti. Tempi delle ripetizioni per forgekernel_blend_profile_tests (20,41 s), forgekernel_surface_mapping_tests (23,87 s).

Entrambi i fallimenti grafici erano nella simulazione del trascinamento del pannello funzione. Su Qt 6.10.2 costruire i tre eventi prima di inviarli dava le stesse coordinate globali alla pressione e al movimento. L’invio immediato in cef0fdd preserva il delta originale e le asserzioni di 30 × 20 pixel con viewport invariato. In una build isolata su Qt 6.10.2 sono passati i due test grafici e, sull’intera suite, 294 test con cinque skip in 575,88 secondi. La selezione locale comprende anche il comparatore numerico delle mesh. Nella build Linux principale su Qt 6.12.1 la ripetizione completa senza audit concorrente su 2d824f6 ha dato 304 superamenti e un solo skip OpenGL in 453,96 secondi.

## Verifica per stadio del 27 dicembre

I passi 1–10 descrivono campagne concluse sulle rispettive revisioni. L'ultima matrice comune ai tre sistemi precede le correzioni di Sformo e Svuota. Questa ripresa parte da `80420a5`. I passi 11–14 estendono il piano originale. Il confronto con i vecchi registri misura i progressi dell'intero intervallo, non attribuisce alla correzione di oggi i successi recuperati nelle revisioni intermedie.

### 11. Misure per ogni operazione

Prima, `--baseline` contava solo le catene interamente riuscite divenute insuccessi. Per l'ID 432 del seme 731 bastava impostare nella copia di riferimento il primo volume a 7,4 mm³ anziché 7,0170376253632 in tutte le pose. Il processo terminava con codice 0. Ora esce con 1, indica posa, operazione e valori. Anche una traslazione di 0,001 mm a volume invariato viene rilevata, compreso il primo R dell'ID 440 prima di un rifiuto. Un elenco di misure troncato viene respinto prima dell'esecuzione.

La sonda riusa gli integrali del B-rep e riporta il baricentro nel riferimento iniziale del pezzo. Confronta volume e area entro 10⁻⁶ relativo, baricentro entro 10⁻⁷ mm e conteggi esatti di facce, spigoli, vertici e gusci. Controlla l'ordine degli stadi e la coerenza con il primo rifiuto. Un progresso è ammesso solo se conserva tutti i passaggi già completati. Fra piattaforme è richiesta anche l'identità di esito e stadio. I vecchi registri consentono il confronto dei soli stadi, volumi e facce. Non c'è identificazione di entità per prossimità. Conteggi e integrali non dimostrano l'identità punto per punto di due solidi.

| Matrice Linux, cinque pose | Successi al passo 10 | Successi attuali | Rifiuti attuali | Stadi confrontati misurati nelle cinque pose | Di cui prima di un rifiuto |
|---|---:|---:|---:|---:|---:|
| 90 profili, seme 26 | 4.484 | 4.500 | 1.980 | 114.260 | 24.260 |
| Profilo 6, seme 731 | 32 | 34 | 38 | 1.120 | 440 |

Nessuna catena riuscita persa, nessuna variazione oltre soglia sugli stadi storici, nessun errore, crash o timeout nelle due campagne finali. Rispetto alla posa iniziale, massimi relativi di 4,93 × 10⁻¹³ sul volume e 5,53 × 10⁻¹⁴ sull'area. Lo scarto massimo del baricentro è inferiore a 6,60 × 10⁻¹³ mm. Le quattro pose ruotate usano pezzo e utensili riletti dal B-rep prima della sequenza.

### 12. Spigoli fra piani e tangenza al cono

* Prima della correzione in `fk_offset.cpp`, nella posa lontana restavano 19 vertici anziché 18 per gli ID 3802 e 3812 del seme 26, 23 anziché 22 per gli ID 466 e 476 del seme 731. Due segmenti collineari restavano distinti. Nel caso 466 il prodotto vettoriale delle direzioni ricavate dagli estremi aveva norma 1,01519 × 10⁻¹², oltre il limite di unificazione di 10⁻¹². Ora la direzione è data dal prodotto vettoriale delle normali dei piani se trasversali e coerenti con gli estremi. Restano invariati limiti e controlli di unificazione.
* Il piano tangente e il cono hanno un'intersezione doppia. Ricostruire il bordo per punti poteva spostare la normale vicino all'apice. Si verificano angolo, quota del piano e appartenenza di entrambi gli estremi allo stesso ramo positivo. La generatrice usa una retta e una curva UV a longitudine costante. In assenza della prova geometrica continua a valere il percorso generale.
* Per RIDS, IRDS, RUDS e URDS si controllano le normali orientate a un quarto, metà e tre quarti di entrambe le generatrici esterne, dopo D e dopo S quando riesce. Il limite sulla norma della differenza è 10⁻⁸. Nella matrice principale gli scarti passano da 124 a zero su 360 catene. Le 16 interruzioni a S restano rifiuti. La sonda integra anche la sezione del prisma tagliato e i tronchi di cono del risalto e della cavità, con limite relativo 10⁻⁸. Le prove permanenti verificano i quattro ID e ripetono la prova per H tan(a) pari a 0,9999 e 1,0001 volte il raggio. Non sono cambiate le tolleranze del kernel.

### 13. Quali rifiuti sono giustificati

La tabella seguente fotografa la revisione `586095e`. I [risultati successivi](#recupero-delle-sequenze-originali) distinguono i casi risolti dai cambi di topologia ancora rifiutati.

| Primo arresto e causa | Seme 26 | Seme 731 | Evidenza |
|---|---:|---:|---|
| D, pareti invertite alla bocca | 1.400 | 36 | Spessore negativo lungo il fianco |
| D, interferenza nell'angolo | 444 | 0 | Sezione negativa sulla bisettrice |
| D, contorno circolare chiuso | 22 | 2 | Costruzione alternativa verificata |
| D, mancata convergenza con cavità | 54 | 0 | Costruzione alternativa verificata |
| D, chiusura del foro interno del risalto | 20 | 0 | Cambio di topologia da valutare |
| S, risalto già sformato | 32 | 0 | Raggio interno non positivo alla bocca |
| S, risalto cilindrico | 8 | 0 | Spessore pari al raggio del cilindro |
| Totale | 1.980 | 38 | Una sola causa per catena |

**Interferenza dimostrata.** Vale per i prismi della matrice, con S prima di D. Posti t = tan(a), H altezza e w spessore, lo spazio residuo al bordo è w − 2Ht. Dove questo non basta a decidere, sulla bisettrice dell'angolo si valuta a z = w e z = H la differenza

```text
w − 2zt − (1 − 1/√2) (ρ_est − ρ_int)
ρ_est = max(0, R − zt)
ρ_int = max(0, R − w + zt) se R precede S e R > w, altrimenti 0
```

Un valore negativo dimostra intersezione per lo sformo richiesto. Un valore positivo non garantisce la validità dell'intero corpo. La verifica automatica segnala come errore anche un eventuale successo con questa interferenza.

**Limiti dimostrati.** Nei 22 casi RBDS e BRDS più 2 indipendenti, `profileHull` in `fk_draft_profile.cpp` richiede una corda non nulla anche al bordo intero del foro. La controprova sforma il prisma raccordato e il cilindro con angoli opposti prima della sottrazione. Il raggio del foro è 2s + zt, con s scala. Lo scarto relativo massimo sul volume è inferiore a 3,7 × 10⁻¹⁵. Per i 54 casi RSBD, RBSD, BRSD, RSUD, RUSD, URSD e RSID si sforma prima il guscio raccordato. Si costruiscono poi il foro, il tubo o il risalto con i relativi coni, oppure si taglia con il piano x = 24s − zt. Si ottiene uno scarto relativo inferiore a 1,43 × 10⁻¹³. Entrambe le controprove usano due pose con rilettura, controllo del solido e tangenza sulle due generatrici esterne. Gli integrali sono ripetibili in `rounded_volume_error`. La sequenza originale resta rifiutata. Per risolverla occorre conservare contorni interni e storia delle entità durante il cambio di topologia. La controprova non viene usata per riordinare automaticamente le lavorazioni.

Per riprodurre le due famiglie si usa ID = 72 × profilo + indice. I numeri identificano combinazioni di prova, mai entità del modello.

| Serie | Profili | Indici nelle permutazioni |
|---|---|---|
| Contorno chiuso, seme 26 | 6, 12, 29, 30, 49, 52, 55, 63, 64, 76, 85 | 10 e 20 |
| Contorno chiuso, seme 731 | 6 | 10 e 20 |
| Convergenza, seme 26 | 23, 35, 36, 54, 60, 67, 73, 81 | 9, 11, 21, 33, 35, 45 e 57. Per il profilo 54 escludere 35 e 45, che chiudono il foro |

**Da decidere.** Nei 60 casi restanti la sezione interna del risalto si chiude o si annulla. La sola perdita della sezione non stabilisce se la cavità debba sparire, separarsi o imporre il rifiuto. La prossima verifica deve distinguere queste situazioni e ripetere le prove su profili non rettangolari con più contorni.

#### Recupero delle sequenze originali

In `125bbcc` lo sformo dei supporti analitici conserva gli anelli interi durante il cambio di topologia. La scelta richiede pareti piane o cilindriche e nessuna selezione da propagare oltre quella già esplicita. Un anello è identificato dalla coppia delle facce di origine, fianco e piano. Le coppie ambigue restano senza attribuzione. La sezione circolare conserva la fase del vertice di chiusura. In `e85e188` la verifica della generatrice rettilinea su tutti i poli della B-spline vale anche se la superficie iniziale è un cilindro. Restano le prove di direzione, tangenza dei piani al cono e incidenza dell’apice.

Il test `DraftVanishingRoundWithTwoBores` verifica due fori su un prisma pentagonale, compresa la storia dei quattro anelli e dei vertici. `DraftInnerApexAfterShellWithTwoBores` parte dal prisma svuotato con due tubi e verifica le due generatrici interne. Per entrambi si controllano la validità, la tassellazione e l’integrale di sezioni quadratiche separate all’apice, nei due orientamenti dopo rilettura. Il rapporto fra avanzamento e raggio attraversa 1 da 0,9999 a 1,0001. Le prove Python vincolano i due ordini con foro, le sette sequenze con cavità e il volume di S dopo D.

| Campagna in cinque pose | Prima | Dopo | Recuperate | Perdite o stadi precedenti modificati |
|---|---:|---:|---:|---:|
| 6.480 catene, seme 26 | 4.500 | 4.576 | 22 con anelli e 54 con cavità | 0 |
| 72 catene, seme 731 | 34 | 36 | 2 con anelli | 0 |

I 78 recuperi sono gli stessi ID dell’elenco precedente. Le cinque pose totalizzano 115.890 passaggi riusciti, di cui 23.650 prima di un arresto. Lo scarto relativo massimo sul volume dopo D rispetto agli integrali delle controprove è 1,46 × 10⁻¹³. Per le 390 esecuzioni recuperate una sonda aggiuntiva controlla a un quarto, metà e tre quarti di ogni generatrice le normali orientate del raccordo esterno dopo D e dopo l’eventuale S successivo. Dove S precede D verifica anche il raccordo interno dopo D. Nessuno scarto sopra 10⁻⁸. Le lavorazioni conservano l’ordine originale.

**Due raccordi e pose lontane.** Su un pentagono con due fori e due raccordi a raggi diversi, la controprova ha fatto emergere una dipendenza dalla posa appena prima dell’apice. Dopo rilettura a distanza di metri, la proiezione punto per punto di un piccolo arco amplificava il rumore angolare. In `b9c04e1`, quando il fit raggiunge il limite, `coneSectionUV` ricava la longitudine e il verso dagli assi dell’arco. Per gli archi parziali confronta i coefficienti delle due parametrizzazioni 3D. Posto lo scarto pari a ΔC + ΔX cos(t) + ΔY sin(t), la somma delle tre norme deve rientrare nella tolleranza del bordo per accettare la retta UV. Il percorso per i cerchi interi è invariato.

Il test `DraftTwoApexHeightsAfterReread` copre 36 combinazioni. Il prisma è pieno o svuotato, con due quote di esaurimento. Per ogni quota si provano i fattori 0,9999, 1,0001 e 1,2. Si rilegge la B-rep nel riferimento di partenza e in due pose ruotate, l’ultima intorno a (5000, −3200, 2100) mm. Sono verificati l’integrale a tratti del volume, la tangenza su quattro oppure otto generatrici e la tassellazione.

**Classificazione dei 60 cambi di topologia.** Il risalto nella matrice si estende da −2s a 0 e ha raggio iniziale 2s. Dopo lo spostamento dei piani si valuta il raggio interno alle due estremità, z = w − 2s e z = w. La legge è affine, quindi i due valori determinano il segno su tutto l’intervallo.

| Ordine relativo | Raggio interno richiesto | Chiusura prima della bocca | Nessuna sezione positiva |
|---|---|---:|---:|
| U, S, D con arresto in D | 2s − w + z tan(a) | 20 | 0 |
| U, D, S con arresto in S | 2s − w / cos(a) − z tan(a) | 24 | 8 |
| U, S su risalto ancora cilindrico | 2s − w | 0 | 8 |

Nei 44 casi in cui il raggio è positivo al fondo e si annulla prima della bocca, il volume residuo sarebbe una cavità isolata. Negli altri 16 la cavità del risalto scompare. In entrambi i gruppi è impossibile conservare lo scavo comunicante con la cavità principale. Si mantiene il rifiuto. Lasciare un vuoto interno o un risalto pieno richiederebbe una decisione sulla funzione richiesta e sulla genealogia delle facce soppresse. Questi 60 casi restano distinti dalle 1.844 compenetrazioni. La classificazione del punto 13 è conclusa per questa matrice. La generalizzazione delle operazioni che cambiano la connettività resta aperta.

Il seme aggiuntivo 915, profili 6–17 in cinque pose con rilettura, dà 648 catene complete su 864. Dei 216 rifiuti, 180 derivano dall’inversione delle pareti alla bocca, 24 dalla bisettrice, 8 dalla cavità isolata e 4 dalla perdita dell’intera sezione interna. Nessuna discordanza di posa. Questa prova non aveva una matrice precedente.

Le tre campagne sono state ripetute con la correzione degli archi vicini al polo. Esiti e volumi registrati coincidono nei primi due gruppi. Nel terzo, il confronto di tutti gli stadi con il riferimento precedente non ha rilevato differenze oltre i limiti di controllo.

Per ripetere le campagne dalla radice, con la sonda Release aggiornata e i registri precedenti disponibili localmente, si usano questi comandi. Senza archivio si può omettere `--baseline` per confrontare soltanto le cinque pose con gli integrali.

```sh
runner=forgecad-release/kernel/forgekernel_stress
prima=forgecad-release/verifica-kernel-27-stadi/final
python3 tools/run_geometry_stress.py "$runner" --profiles 90 --seed 26 --jobs 8 --timeout 90 --compare-pose --reread --baseline "$prima/after-main.jsonl" --output main.jsonl
python3 tools/run_geometry_stress.py "$runner" --profiles 1 --first-profile 6 --seed 731 --jobs 8 --timeout 90 --compare-pose --reread --baseline "$prima/after-hold.jsonl" --output hold.jsonl
python3 tools/run_geometry_stress.py "$runner" --profiles 12 --first-profile 6 --seed 915 --jobs 4 --timeout 90 --compare-pose --reread --output extra.jsonl
```


### 14. Riproduzione e limiti di piattaforma

```bash
cmake --build forgecad-release --parallel 10 --target forgekernel_stress
d=$(mktemp -d)
runner=forgecad-release/kernel/forgekernel_stress
python3 tools/run_geometry_stress.py "$runner" --profiles 90 --seed 26 --jobs 5 --timeout 90 --compare-pose --reread --output "$d/main.jsonl"
python3 tools/run_geometry_stress.py "$runner" --first-profile 6 --profiles 1 --seed 731 --jobs 5 --timeout 90 --compare-pose --reread --output "$d/hold.jsonl"
python3 tools/run_geometry_stress.py "$runner" --case 466 --seed 731 --compare-pose --reread --baseline "$d/hold.jsonl"
python3 -B tools/test_geometry_stress.py "$runner"
```

I tre CTest mirati con AddressSanitizer e UBSan su Linux hanno superato le prove di confronto, posa e rilettura. Il nuovo lettore ha ricontrollato le campagne archiviate del punto 10 dei tre sistemi, senza scarti sulle misure allora registrate. Mancano esecuzioni native di questa revisione su macOS e Windows, inclusi i controlli estesi di area, baricentro e topologia.

#### Verifiche Linux dopo il recupero delle sequenze originali

Build Release di ForgeCAD e runner ricompilati con il kernel `b9c04e1`. I 95 test separati del kernel sono passati, compreso `forgekernel_blend_profile_tests` entro il limite di 60 secondi. Il primo processo del test aggregato si è interrotto con segnale 15. La nuova esecuzione dell’aggregato ha superato 685 controlli su 685. I 209 test applicativi eseguibili fuori schermo sono passati. Il controllo OpenGL escluso in quella configurazione è passato su Wayland. I tre test del pentagono e le tre suite geometriche mirate sono passati con ASan e UBSan. Mappa verificata su 487 unità di compilazione, 1.018 file e 15.401 relazioni.

Il pannello Sformo è stato provato in automatico fuori schermo e su Wayland. Verificati modifica R2 → R1,5 e svuotamento su gruppi di 2, 3, 8 e 12 spigoli. Sulla copia di Mouse, con il solo E2, si completano Raccordo 12, Taglio 11, Superficie planare 1, Cucitura 14 e Raccordo 14. Nell’audit delle copie dei 23 PRT tutti i rapporti sono identici a quelli di partenza, comprese le impronte di ingresso e i volumi. Restano 18 errori su 377 lavorazioni, con 19 documenti senza errori. In Mouse il primo arresto resta Spessore 1.

I rapporti locali sono in `forgecad-release/verifica-kernel-13-anelli/`. La tabella Excel riporta lo stato corrente nel foglio Piano e conserva le campagne storiche negli altri fogli. Resta aperto il punto 14 per le misure native su macOS e Windows.

#### Verifiche Linux precedenti al recupero delle sequenze originali

Build Release di ForgeCAD, sonda e test aggiornati. CTest è stato eseguito in due gruppi, 96 prove del kernel e 210 dell'applicazione. La suite del kernel ha avuto un timeout in `forgekernel_blend_profile_tests` dopo 60 secondi sotto carico. La ripetizione mirata ha richiesto 48,03 secondi e quella finale a macchina scarica 18,17 secondi con lo stesso limite. Il test aggregato ha superato 682 controlli su 682. Nell'applicazione sono passate 209 prove. L'unico test saltato fuori schermo, OpenGL, è passato separatamente su Wayland. La mappa è verificata su 487 unità di compilazione.

Il pannello Sformo è stato provato automaticamente fuori schermo e su Wayland, compresi modifica del raggio e svuotamento. Sulla copia di Mouse con il solo bordo E2, la sequenza passa da Raccordo 12 a Raccordo 14 incluso. L'audit dei 23 PRT con impronte di ingresso invariate conserva 18 errori su 377 lavorazioni e 19 documenti senza errori. Restano 10 errori in Flacone3, 4 in Mouse a partire da Spessore 1, 3 in prova con loft e 1 in FlaconeSephora. Rispetto all'audit precedente 22 rapporti sono identici. In CT0578 cambiano solo i volumi di Raccordo 35–38, con differenza assoluta massima inferiore a 10⁻¹² mm³. Nessuna differenza oltre la soglia dell'audit.

I [controlli esterni di Sformo e Svuota](sformo-verifiche.md#stabilità-dei-bordi-del-27-dicembre) riportano separatamente integrali e campionamento. I registri locali sono in `forgecad-release/verifica-kernel-27-stadi/`, esclusi da Git. In `final/` si trovano le due matrici `after-main.jsonl` e `after-hold.jsonl` e le classificazioni `rejected-main.json` e `rejected-hold.json`. Le controprove `bore.cpp` e `cavity.cpp` condividono la sonda in `kernel/tests`. I risultati non contengono file CAD o mesh.

### Svuota su anelli di raccordi

Verifica Linux del 28 dicembre. La vaschetta 60 × 40 × 25 con verticali R6 e fondo propagato non presenta otto superfici analitiche. Il raccordo genera otto pezze NURBS razionali. Prima della modifica l'offset attraversava il centro delle sezioni e invertiva i bordi fra pezze. Al limite R = spessore incontrava invece una singolarità.

Svuota ora verifica le sezioni quadratiche razionali su ogni intervallo della guida, il centro comune alle due normali nel piano della sezione, il raggio costante e il verso uscente. È un riconoscimento geometrico campionato, non una certificazione di qualunque NURBS. L'offset contrae i bordi di estremità e accoppia le sponde mediante l'orientamento dei contorni. Fra piano e cilindro resta una sezione circolare o ellittica. La mappa di assemblaggio conserva la faccia soppressa come origine dello spigolo, anche dopo la cucitura. Se anche il verticale si esaurisce, la giunzione può ridursi a vertice. Non si scambiano le lavorazioni. I raccordi di raggio residuo positivo restano nella cavità. Le transizioni parziali senza due appoggi identificabili sono un limite del kernel e vengono rifiutate. Nessuna modifica alle tolleranze.

Con spessore 2, i volumi aperti per R 0,5 / 1 / 1,9 / 2 sono 13165,187495 / 13134,918699 / 13030,430826 / 13014,897665 mm³. In tutti e quattro i casi le 27 facce e il volume concordano con l'ordine inverso. La regressione permanente copre i sei rapporti richiesti in aperto e chiuso, con angoli 0 e ±0,03 rad, tre pose con rilettura inclusa una simmetria, anche R verticale 1,5 e 2, asola, L e pentagono a raggi diversi. Verifica gli appoggi tangenti, la storia, il raccordo interno successivo, la torretta, il foro e il passaggio STEP. L'integrale indipendente vale per la vaschetta diritta. Per una sezione di area A e perimetro P l'area arretrata è A − P d + π d², con d = R − √(R² − (z − R)²). Si sottrae la cavità calcolata col raggio residuo. L'ordine inverso è un riferimento solo per R ≤ spessore.

Tre CTest ShellRing superati. Sonda esterna dei 138 pezzi riuscita su entrambe le pose, incluso il seme 600 ripetuto separatamente dopo un timeout sotto carico. Prova automatica del pannello Qt fuori schermo e su Wayland con anteprima pronta, conferma, modifica R1 → R3, Annulla, salvataggio e riapertura di una copia temporanea. Nessuna verifica manuale del disegno sul monitor.

### Campagna permanente dei pezzi comuni

Compilare anche il target `forgekernel_common_parts` e lanciare `python3 tools/run_common_parts.py forgecad-release/kernel/forgekernel_common_parts --output parts.jsonl`. Il programma esegue un processo per seme. Ogni riga registra famiglia, parametri del raccordo quando disponibili, volumi successivi, numero di operazioni riuscite (primitiva inclusa), prima operazione interrotta e messaggio per entrambe le pose. Il secondo ingresso è trasformato e riletto. Controlli B-rep, volume, triangolazione e accordo a ogni stadio. Il limite di 120 secondi è per pezzo. Errori di verifica, differenze di posa, crash e timeout falliscono la campagna.

I 138 semi di parti.cpp sono regressioni obbligatorie. I sei CTest 600–605 esercitano anche la variante con due torrette collegate da una nervatura trasversale che interseca la prima, con riapertura di entrambi i fori. Le altre cinque famiglie sono bicchiere con manico e finestra, staffa a L, flangia, tasca con foro obliquo e asola con colonnina. I 60 semi consecutivi da 900000 sono stati riservati prima dello sviluppo, esclusi dalle correzioni. Un rifiuto concorde in questo gruppo è registrato separatamente da un errore di verifica. Il confronto multipiattaforma richiede tutti i semi nello stesso ordine, la stessa prima interruzione e concordanza relativa 10⁻⁷ sui volumi intermedi di entrambe le pose.

Misura Linux sui semi riservati 900000–900059 con la variante estesa. Completati 60 su 60 in due pose, dieci per famiglia, senza rifiuti, errori o timeout. Anche le 138 regressioni originali sono complete. Il workflow manuale `geometry.yml` archivia e confronta i 198 registri per sistema operativo. Le misure locali non attestano l'esito dei runner remoti.

### Quota di chiusura della cavità del risalto

I 60 cambi di connettività restano rifiutati. Verificata la quota nella diagnosi dei 60 casi base. Per Sformo si misura dal piano neutro lungo il tiro. Per Svuota lo zero è il piano originale della parete e le quote crescono verso il fondo del risalto. La sezione arretrata per uno spessore t ha raggio r(z) − t √(1 + m²) con m pendenza della generatrice. Se l'intera cavità si annulla il messaggio indica l'intervallo interessato. Le quote sono in millimetri. Il controllo aggiunto a test_geometry_stress.py verifica i due riferimenti e gli estremi del tratto. Resta rimandata qualsiasi modifica alla topologia.

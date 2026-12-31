# Riferimenti, raccordi e prove con quote variate

Indagine Linux del 30 dicembre 2026 sulla stessa raccolta locale di 33 PRT del [controllo 219](regressioni-219.md). I conteggi riguardano le lavorazioni in errore, comprese quelle prive del corpo di ingresso. Le prove usano copie. Gli originali e i raggi dei modelli restano invariati. I limiti geometrici sono gli stessi della prova iniziale.

**Aggiornamento successivo.** La [verifica di Girante e Onion](ultimi-prt.md) approfondisce le due diagnosi rimaste aperte, il ruolo delle tangenze e il calcolo del volume in punta. I dati sotto descrivono la fase precedente.

## Estensione a PompaGhisa

Dal 31 dicembre la campagna comprende anche [PompaGhisa](interferenze-offset-collettore.md#pompaghisa-34-documento-della-campagna-di-stabilità). Per mantenere confrontabili i rapporti dei 33 PRT, eseguire un secondo controllo sulla copia invariata di `PompaGhisa.prt` in una cartella separata con `--expect-count 1 --variants`, includendo le proprietà di massa. Confrontare sempre file dello stesso contenuto. Le copie con vincoli o appoggi modificati hanno un rapporto distinto.

## Come ripetere il confronto

Usare la stessa versione del controllo per entrambi gli eseguibili. Il riferimento storico qui impiega il risolutore di 47e7b15 con le altre correzioni del 219 già presenti. Un confronto di versioni complete richiede due build complete.

```sh
python3 tools/audit_prt.py "$precedente" "$cartella" "$prove/prima.json" --variants --skip-mass --expect-count 33 --timeout 7200
python3 tools/audit_prt.py forgecad-release/forgecad_view_tests "$cartella" "$prove/dopo.json" --variants --skip-mass --expect-count 33 --timeout 7200 --baseline "$prove/prima.json"
```

Dopo la rigenerazione nominale il runner modifica una sola estrusione a distanza fissa e non nulla, prima del +3% poi del −3%. Fra le due prove ripristina lo stato con Undo e ricontrolla quota, indice e ID. Sono escluse booleane, lavorazioni soppresse ed estensioni diverse dalla distanza. Il rapporto distingue una modifica respinta da una accettata con lavorazioni in errore. Confronta anche gli ID e i messaggi a parità di conteggio. Le differenze di esito, compresi i recuperi, danno codice 1. Un controllo incompleto dà codice 2. Gli aumenti di tempo oltre il 20% sono avvisi. Quando le campagne condividono la macchina con altre compilazioni i tempi non misurano il costo isolato. Senza `--skip-mass` vengono confrontati anche i volumi nominali.

## Da dove provenivano i 57 errori

| Documento | Prima | Primo arresto e prove |
|---|---:|---|
| Ciotola | 47 | Due rami di riferimenti. Quattro errori da Superficie planare 1 su Offset 37. Altri 43 a partire da Schizzo 3D 1 e Loft 5. |
| girante | 5 | Raccordo 6 e quattro dipendenze. I tre spigoli 39, 54 e 79 sono risolti. Singolarmente e insieme, con raggio 10, 5 e 1 mm, il percorso analitico rifiutava la parete toroidale obliqua. |
| Bottle | 3 | Raccordo 31, poi Rivoluzione 32 e Raccordo 33. A 1,1 mm lo scarto della cubica di raccordo fra i lembi era 0,123426 mm contro 0,011 mm ammessi. A 1 e 0,8 mm la costruzione isolata riusciva. |
| Esercizio269 | 1 | Raccordo 17. Fra le 32 selezioni ci sono quattro giunti con secondo supporto comune. Scarti delle due file circa 1,74 × 10⁻¹⁰ e 2,36 × 10⁻⁶ mm. Il calcolo della mitra accettava solo il primo supporto comune. |
| Onion | 1 | Raccordo 25. Sul bordo 1 le normali sono opposte a z circa 0,000251 mm, con cambio di segno del diedro. La variazione del parametro generale non basta a verificare le 18 leggi di raggio variabile. Vedi la prova successiva. |

### Criterio di identità

Il nome dell'operazione individua la famiglia. Il percorso orientato su ciascuna faccia fornisce i due vicini in ordine. Ordinando soltanto le facce, rimangono distinguibili i contorni specchiati, gli estremi di estrusione e i tratti delimitati da fianchi diversi. Il documento conserva in memoria i vicini orientati, le facce e gli estremi per riconoscere una rifilatura sullo stesso supporto. Dopo una ricostruzione riuscita un punto ancora sul bordo viene riproiettato sul tratto rifilato, altrimenti si usa il punto medio parametrico del bordo identificato. Si salva il punto aggiornato. Al caricamento si ricava di nuovo l'identità topologica dai corpi disponibili. Gli estremi non sono una graduatoria di distanze. I riferimenti aggiornati entrano nella copia del documento usata per Undo e Redo. Il formato PRT resta invariato.

Il controllo negativo usa gli algoritmi di raccordo di 47e7b15 per riprodurre la perdita della giunzione del 219. I 13 errori sono attesi in questa sola prova. Il primo segnala E36 di Raccordo 27 perso in Schizzo 13. E28 non viene scelto.

### Onion

La prima pezza di Loft 3 e la sua copia adiacente in Ripetizione 4 hanno già la stessa inversione prima di Cucitura 22 e Solido cucito 24. A z = 0,00025074 mm le normali sono circa (0,984808, 0,173648, −0,000000005) e (−0,984808, −0,173648, 0,000000005). Il difetto locale interessa le giunzioni ripetute. Per intervenire sul pezzo controllare la tangenza alla base del loft e il profilo generatore di una sola pezza prima della ripetizione. Questa misura da sola non distingue un vincolo imposto nello schizzo da una piccola oscillazione introdotta dall'interpolazione del loft.

### Ciotola

La presa di Superficie planare 1 indicava un raggio di 47,5 mm su un orlo diventato 47 mm. L'asse della rivoluzione distingue il piano a quota 0 da quello a 70 mm. La regola richiede due orli completi della stessa faccia e un solo piano compatibile con la presa.

Gli altri errori partono da due riferimenti del ponte sull'estrusione di Schizzo 3. I punti storici hanno angolo −40°, mentre il profilo attuale è a −45°. La sezione di Loft 5 e la sua faccia di contatto indicavano ancora L0, ora linea di costruzione. L1 è il profilo attivo. Gli angoli servono a spiegare il file, non entrano nell'algoritmo. La riparazione richiede la cache di geometria del documento. Questa contiene un solo segmento intero condiviso fra le due lamine. Entrambe le guide connettono esattamente i due capi di quella sezione ai ponti sull'altra lamina. La migrazione usa l'intero gruppo solo con questa verifica congiunta della cache. Con la sola riparazione degli orli rimanevano 43 errori, con quella dei soli ponti oltre agli orli 42. Dopo la verifica congiunta si ricostruiscono 52 lavorazioni su 52.

### Valvola recuperata

Il profilo di Raccordo 19 ha due archi selezionati e dieci bordi dopo la propagazione. Il costo era nelle intersezioni ripetute della booleana quando il kernel cambiava riferimento per tentare di ridurre lo scarto massimo. Il risultato già valido e le diverse basi di lavoro hanno dato circa 8,73 × 10⁻⁶ mm. Una prova isolata senza le riprove ha dato 277 facce e volume 335904,102966164 mm³, uguali alla misura iniziale, con piccole differenze numeriche sulle tolleranze degli spigoli. La correzione conserva il migliore dei risultati e interrompe la ricerca sulle catene miste solo dopo aver verificato l'invarianza dello scarto entro l'arrotondamento del cambio di base.

La campagna ha rivelato anche che la base di selezione di Raccordo 19 era ancora ID 21, mentre la costruzione lavorava su ID 25. Dopo una rigenerazione riuscita la base viene aggiornata solo quando tutti gli spigoli del gruppo sono riconosciuti per nome sul tratto rifilato. Le due variazioni di Estrusione 13 spostano i bordi di 0,3 mm. Il controllo intermedio dava due errori per variante, ora entrambi i conteggi sono zero.

### Esercizio269

Il raccordo da 0,2 mm riesce su 198 facce applicando la mitra anche quando è comune il secondo supporto. Con Estrusione 1 aumentata del 3%, il primo arco dello schizzo legato allo specchio si sposta di 0,48 mm. Il verso dei vicini distingue il lato della copia. Resta separata la variante con Estrusione 2 al 97%, che fallisce già nella versione precedente durante la costruzione delle aree di Schizzo 4.

### Bottle

Il raccordo falliva dove due superfici diventano tangenti. Il primo punto interno scelto per tracciare l'intersezione era troppo vicino alla singolarità. Solo dopo uno scarto fuori limite, in assenza di un certificato, il kernel riprova da 3 × 10⁻⁴ dell'intervallo invece di 10⁻⁴. Il limite di 0,011 mm resta identico. Nella prova isolata del raggio originale lo scarto massimo della seconda costruzione era inferiore a 0,0024 mm. La rivoluzione e il raccordo successivi riescono senza modifiche al modello.

### girante

La prima causa era nel kernel. Tre raccordi rettilinei concavi fra piani terminano sulla parete toroidale. L'utensile ora si prolunga da quel lato di un quarto del raggio. Si accetta il risultato solo se il tappo dell'utensile è scomparso, ogni faccia precedente ha esattamente un discendente e c'è una sola faccia in più per raccordo. Con 10 mm si passa da 33 a 36 facce. Riescono Raccordo 6 e i successivi 9, 7 e 8.

Raccordo 10 ha un problema indipendente. A 2,5 mm il bordo E49 da solo produce 117 facce. Da E35 la propagazione passa per E39 e termina al limite E40. Su un appoggio lo scarto è 2,4906744 mm presso (−41,9794, 86,6975, 5,07171), sull'altro è circa 2,14 × 10⁻¹⁴ mm. La chiusura lascia un varco di 2,70444 mm contro 0,0025 mm ammissibili. Neppure 2 e 1 mm, l'ordine inverso o un'altra base di lavoro risolvono il problema. Aggiungere E40 cambia la selezione e incontra un vertice non supportato. Resta da risolvere il contatto terminale della catena nel kernel. Le misure non dimostrano che il raggio scelto sia sbagliato.

### Altri casi emersi con le quote variate

- In ProvaTrapunta sei copie hanno perfino gli stessi vicini orientati. La variazione le trasla di 0,555 mm. A parità di numero di copie e di appoggi, il confronto usa il punto medio parametrico e i due estremi del bordo rispetto al baricentro del gruppo. Occorre una sola corrispondenza. Questo criterio non copre rotazioni o deformazioni arbitrarie.
- Nella cache di Ciotola i vicini di una lamina usavano lo stesso nome. Ricostruendo, ricevono nomi distinti per i due profili e i fianchi. Anche in exhaustMainfold la rifilatura cambia i vicini di Raccordo 43. Se un gruppo di omonimi cambia, una presa ancora sul tratto è ammessa solo con gli stessi appoggi, tipo e contesto e con corrispondenza univoca. Per Raccordo 45, quando si separano facce precedentemente unite, si controlla la genealogia di entrambe le facce e l'appartenenza al tratto o la traslazione dei due estremi e del punto medio.
- Le prese delle proiezioni storiche arrotondate in singola precisione possono essere confermate dalla geometria proiettata già salvata. Occorrono un solo candidato e la corrispondenza delle entità orientate, inclusi grado, nodi, pesi e poli per le NURBS. Il ramo non vale per una curva soltanto simile.
- Il coperchio di Superficie planare 2 del 219 usa due punti a quota −8 mm mentre l'estremo della stessa estrusione è a −4 mm. La verifica lungo la generatrice è la stessa del primo intervento. Ora si conservano le prese aggiornate solo se la costruzione del coperchio riesce.

## Risultati delle prove

La prima campagna con la regola rigida aveva 57 errori su cinque file. Sostituendo solo il risolutore con quello di `47e7b15`, a parità delle correzioni del 219, erano 53. La differenza è il gruppo di quattro errori su Offset 37 di Ciotola. Il riferimento storico del confronto delle varianti è questo secondo eseguibile.

| Quota modificata | Risolutore storico | Punto assoluto obbligatorio | Dopo l'intervento |
|---|---:|---:|---:|
| Cesto, Estrusione 4, ±3% | 0 / 0 | 9 / 9 | 0 / 0 |
| Testata, Estrusione 4, ±3% | 0 / 0 | 1 / 1 | 0 / 0 |
| Esercizio269, Estrusione 1, ±3% | 0 / 1 | 8 / 8 | 0 / 0 |
| Esercizio269, Estrusione 2, ±3% | 1 / 14 | 8 / 14 | 0 / 14 |
| Esercizio269, Estrusione 4, ±3% | 1 / 1 | 8 / 8 | 0 / 0 |

Il primo numero di ogni coppia riguarda l'aumento, il secondo la riduzione. Per la colonna centrale è stata usata la sonda di riproduzione senza riuso delle geometrie. Le altre colonne provengono dal controllo con rigenerazione completa e Undo. In Esercizio269 anche il kernel dei raccordi cambia fra la prima e l'ultima colonna.

Sono state provate 77 quote di estrusione su 27 documenti. Gli altri sei file contribuiscono solo alla prova nominale. Su 154 variazioni si passa da 121 a 142 rigenerazioni pulite, da 31 a 12 con errori, da due a zero modifiche respinte. Gli errori comprensivi delle dipendenze passano da 326 a 130. Nessun nuovo ID di lavorazione in errore per la stessa variante. I sei casi di Ciotola e i sei del 219 sono tutti riusciti. Il controllo riporta anche le modifiche della diagnosi a conteggio invariato. La prova in negativo con la giunzione del 219 mancante ha confermato il rifiuto di E28 anche dopo la correzione degli omonimi.

### Le dodici varianti ancora in errore

| File e variazione | Errori per prova | Primo arresto | Diagnosi |
|---|---:|---|---|
| Bocchello, Estrusione 3 −3% | 17 | Rivoluzione 4 | Kernel della fusione, intervallo non valido in `quadrantBreakpoints`. |
| Esercizio269, Estrusione 2 −3% | 14 | Estrusione 4 | Fallisce l'ordinamento dei tratti in un nodo delle aree di Schizzo 4. Da distinguere una degenerazione del profilo da un limite del calcolo delle aree. |
| FondoCoca, Estrusione 3 ±3% | 1 | Rivoluzione 16 | Schizzo 9 segnala vincoli incompatibili. E23 viene risolto a quota 40,15 e 39,85 mm partendo da 40 mm. |
| KnifeHandle, Estrusione 11 +3% | 1 | Deforma corpo su superficie | Campata numericamente degenere di Riempimento 20. La diagnosi da sola non stabilisce la causa della degenerazione. |
| Scatola, Estrusione 1 ±3% | 3 | Estrusione 10 | Riferimento alla faccia di appoggio di Schizzo 4. Dopo Raccordo 9 il nome `f1:cap.end` non individua una sola faccia. |
| Valvola_recuperata, Estrusione 1 −3% oppure 2 +3% | 6 | Filettatura 3 | La profondità impostata supera il tratto cilindrico utile del foro. È un limite dimensionale delle varianti. |
| exhaustMainfold, Estrusione 3 +3% | 10 | Raccordo 45 | Chiusura del raccordo oltre il limite di precisione, con bordi locali di 0,027 mm. La riduzione del 3% riesce. |
| exhaustMainfold, Estrusione 14 ±3% | 34 | Ripetizione 15 | Booleana del kernel, spigolo condiviso da più facce non risolto. |

Questa tabella riguarda modifiche ipotetiche. Le 130 segnalazioni includono le conseguenze di dodici arresti e non vanno sommate ai due errori dei documenti nominali.

### Tracciabilità

Le modifiche ai riferimenti sono in `cad_types.h`, `cad_topology_ref.cpp/.h`, `cad_sketch_refs.cpp`, `cad_feature_build.cpp` e `forgeCad2026_viewport_document.cpp`. I raccordi cambiano in `kernel/fk_blend.cpp`, `kernel/fk_blend_surface.cpp` e `kernel/fk_blend_mitre.cpp/.h`. La prova della cava in `tests/test_viewport.cpp` copre le due direzioni di traslazione, Undo, Redo e il caso del tratto rimosso. I controlli delle varianti sono in `tests/document_rebuild_audit.h` e `tools/audit_prt.py`.

Il confronto delle varianti usa l'ingresso Qt senza schermo collegato agli oggetti CAD, con la stessa funzione di prova del runner CMake. Dopo il passaggio sui 33 PRT sono stati ripetuti i cinque più direttamente interessati dall'ultimo cambiamento sugli omonimi e sul coperchio. Il rapporto raccoglie l'ultima prova di ogni file, 28 dal passaggio completo e cinque dalla ripetizione su Ciotola, FondoCoca, ProvaTrapunta, SurfaceModellingExample219 ed exhaustMainfold. Le campagne hanno usato `--skip-mass`. L'assenza di errori non prova l'equivalenza geometrica di tutte le varianti.

### Verifica della build Linux Release

Compilati sia `forgecad` sia `forgecad_view_tests`. La verifica nominale ripetuta con il runner CMake definitivo sui 33 file ha registrato i tempi di 1.292 lavorazioni e confermato **31 modelli puliti e 2 errori**. A parità di documento, gli esiti e i numeri di facce delle lavorazioni coincidono con la campagna delle varianti. Le impronte SHA-256 dei 33 originali coincidono con quelle delle copie e della prima campagna.

Nel passaggio nominale con due processi Svuota 1 del 219 richiede 9,877 s. Su Bottle, Raccordo 31, Rivoluzione 32 e Raccordo 33 producono rispettivamente 163, 165 e 182 facce. Su Valvola_recuperata, Raccordo 19 richiede 3,259 s.

Raccordo 19 di Valvola_recuperata richiedeva 20,854 s nella prima ricostruzione strumentata. La prova separata usa lo stesso B-rep in ingresso, gli stessi due archi e il raggio originale di 2 mm. In ordine precedente, attuale, attuale, precedente, i tempi sono 16,046, 2,133, 2,219 e 16,114 secondi. Media da **16,08 a 2,18 s** per il solo raccordo. Le due costruzioni hanno 277 facce, 668 spigoli e volume 335904,102966164 mm³. Nella serie con la mappa in elaborazione le medie erano 25,27 e 3,74 s.

Superati 715 test del kernel e 21 CTest mirati, inclusi genealogia, rifilature, schizzi associativi e validazione dei raccordi. Verificati anche i confronti delle varianti con errori aggiunti, rimossi e modificati, la variazione assente, la quota diversa, il rifiuto esplicito, l'ordine delle prove e la soglia stretta del 20%. Mappa verificata in entrambi i versi sulle chiamate modificate, 1.042 file, 15.837 relazioni, nessuna unità con diagnostica. Prove Linux senza interazione grafica, nessuna verifica su macOS o Windows.

Rapporti locali in `forgecad-release/verifica-varianti-30/`. I file `prima.json` e `dopo.json` contengono le varianti, `nominale.json` la ripetizione CMake e `negativo219.json` la controprova della giunzione mancante. I tempi delle campagne parallele risentono di compilazioni e test simultanei. Gli avvisi oltre il 20% in `avvisi-varianti.log` e `nominale.log` servono a scegliere le lavorazioni da rimisurare da sole. Rispetto al primo controllo dei 33 PRT si contano 203 avvisi nella prova nominale. Di questi, 151 riguardano operazioni riuscite in entrambe le campagne. L'aumento assoluto maggiore fra queste è di 0,274 s su Raccordo 5 di girante. Le lavorazioni prima bloccate a monte avevano tempi prossimi a zero e oggi costruiscono effettivamente geometria. Le percentuali di quelle righe non indicano rallentamenti a parità di lavoro.

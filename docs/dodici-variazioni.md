# Le dodici variazioni di quota del 30 dicembre

Si parte da `d02385e` e dalla [campagna sui 33 PRT](ultimi-prt.md). Ogni prova modifica una sola distanza libera di estrusione. Il segno in tabella indica la variazione del modulo. Ad esempio il +3% su −10 mm produce −10,30 mm. Il programma ripristina lo stato con Undo prima della prova successiva.

**33 PRT su 33 senza errori nominali, 149 variazioni su 154 riuscite** contro 142. Sette recuperi, nessuna nuova variazione in errore e nessuna modifica respinta. Le segnalazioni, incluse le dipendenze, scendono da 130 a 90. Le cinque prove restanti mantengono gli stessi ID e messaggi. Su 1.292 lavorazioni gli stati nominali, il tipo solido o superficie e il numero di facce coincidono con il riferimento.

Le 154 variazioni riguardano 77 distanze di 27 PRT. Gli altri sei PRT non hanno un'estrusione libera adatta alla prova. I 33 file di ingresso hanno le stesse impronte SHA-256 della campagna precedente. La verifica Linux ha superato anche 716 test del kernel e 20 CTest mirati.

## Esito per singola prova

La colonna degli errori conta anche le lavorazioni bloccate a valle. La diagnosi si riferisce alla prima lavorazione che fallisce. Le prove con una seconda modifica servono a isolare la causa e sono escluse dal punteggio.

| PRT | Estrusione | Variazione | Quota in mm | Prima lavorazione | Errori prima → dopo | Causa |
|---|---|---|---:|---|---:|---|
| Bocchello | 3 | −3% | 6,79 | Rivoluzione 4 | 17 → 0 | Kernel, passo fuori dal meridiano rifilato |
| Esercizio269 | 2 | −3% | 87,30 | Estrusione 4 | 14 → 0 | Risolutore dello schizzo, doppia incidenza in tangenza |
| FondoCoca | 3 | +3% | 5,15 | Rivoluzione 16 | 1 → 0 | Risolutore, copia di offset ferma mentre la sorgente sale |
| FondoCoca | 3 | −3% | 4,85 | Rivoluzione 16 | 1 → 0 | Risolutore, stessa copia mentre la sorgente scende |
| KnifeHandle | 11 | +3% | 30,90 | Deforma corpo su superficie | 1 → 0 | Kernel, passo di derivazione non rappresentabile |
| Scatola | 1 | +3% | −46,35 | Estrusione 10 | 3 → 0 | Riferimenti, piano interno fra facce omonime |
| Scatola | 1 | −3% | −43,65 | Estrusione 10 | 3 → 0 | Riferimenti, fondo esterno più vicino del piano interno |
| Valvola_recuperata | 1 | −3% | 69,84 | Filettatura 3 | 6 → 6 | Quote, 8 mm richiesti e 6,92 mm disponibili |
| Valvola_recuperata | 2 | +3% | 57,68 | Filettatura 3 | 6 → 6 | Quote, 8 mm richiesti e 7,16 mm disponibili |
| exhaustMainfold | 3 | +3% | −10,30 | Raccordo 45 | 10 → 10 | Gradino nuovo, il raccordo da 5 mm supera la parete da 0,30 mm |
| exhaustMainfold | 14 | +3% | −10,30 | Ripetizione 15 | 34 → 34 | Fusione automatica, poi limite della booleana sulla ripetizione |
| exhaustMainfold | 14 | −3% | −9,70 | Ripetizione 15 | 34 → 34 | Stessa fusione e stesso limite della booleana |

## Correzioni

**Bocchello.** Durante la fusione il tracciamento dell'intersezione faceva un passo già esterno al dominio. La curva rifilata passava al cerchio un intervallo invertito, da 0,27472439783401048 a 0,27472439783400637. In `kernel/fk_marching.cpp` la ricerca dei nodi considera solo l'intersezione con il dominio non periodico. Il controllo di arresto resta sul passo completo.

**Esercizio269.** I due estremi del segmento e dell'arco sono ciascuno sul supporto opposto. Con una tangente esiste un solo punto comune. Lo scarto lungo la tangente era circa 7,3 × 10⁻⁶ mm anche con un residuo radiale dell'ordine di 10⁻¹² mm. In `cad_constraints.cpp` una seconda equazione controlla la componente tangenziale con entrambe le incidenze esplicite. La tangenza da sola lascia liberi gli estremi.

La prima versione spostava di 0,07845 mm anche il profilo libero dello Schizzo 7 di Valvola, facendo perdere entrambe le prese del Raccordo 19. Il risolutore ora verifica prima una correzione locale dei soli estremi mobili, entro lo scarto tangenziale compatibile col residuo radiale. La conserva solo se tutte le equazioni rientrano nella soglia del risolutore. Altrimenti riparte dallo stato precedente. Il test copre anche un profilo libero e verifica che segmento e centro restino fermi.

**FondoCoca.** Nello Schizzo 9 il bordo di origine è quello giusto. La quota porta la base da 40 a 40,15 o 39,85 mm. La chiusura orizzontale vincola il profilo alla copia a distanza 1 mm, bloccata alla posizione precedente. Se il primo tentativo fallisce senza trascinamento, il risolutore ricava una stima su una copia temporanea escludendo le sole relazioni con le copie di offset. Ripristina poi tutti i vincoli, rigenera gli offset e accetta solo la soluzione completa. Il test copre anche il conflitto reale con una copia fissata.

**KnifeHandle.** Su F0 del corpo 40 di Riempimento 20 una campata occupa 32 intervalli rappresentabili consecutivi. Un centesimo della sua larghezza, sommato al parametro, ricade sullo stesso numero. La sola verifica del primo passo non bastava sulla F3 del corpo 36 nominale, dove due campioni successivi ricadevano sullo stesso numero. In `kernel/fk_mapping_fit.cpp` il calcolo usa un ottavo della campata quando il passo è al di sotto o al livello della precisione relativa del parametro e verifica che le cinque posizioni siano distinte. Nodi, controlli interni e soglie di errore restano invariati. Una campata di un solo intervallo rappresentabile viene rifiutata.

**Scatola.** Il fondo esterno a −45 mm e quello interno a −44 mm condividono il nome `f1:cap.end`. A −43,65 mm il vecchio punto dista 0,35 mm dal lato sbagliato e 1,35 dal lato corretto. In `cad_datum.cpp` la normale uscente salvata dello Schizzo 4 distingue i lati opposti. Le facce concordi devono individuare un solo piano. La proiezione deve restituire un solo pezzo per nome, con verso e contesto coerenti. Il documento, il disegno e la ripetizione con varianti passano il riferimento del piano precedente. Nessuna modifica alla scelta degli spigoli per vicinanza o al formato del PRT.

## Cosa cambiare nel modello, se corrisponde all'intento progettuale

### Valvola_recuperata

Il tratto cilindrico nominale è lungo esattamente 8 mm. Entrambe le prove accorciano il tratto utile. `cad_thread.cpp` impedisce al filetto di oltrepassarlo. Una controprova con lunghezza 6,90 mm rigenera il modello in entrambi i versi. Anche usare l'intera lunghezza disponibile, con il valore interno zero, funziona. Il campo del pannello parte da 0,001 mm, dunque lo zero è una prova interna. Se servono davvero 8 mm filettati occorre assicurare almeno 8 mm di tratto cilindrico per tutto l'intervallo. La prova a 6,90 mm non stabilisce la lunghezza necessaria per l'impiego.

### exhaustMainfold

Le estrusioni 3 e 14 partono da Y = −85 mm e finiscono a Y = −75 mm. Variarne una sola rompe la complanarità. Ci sono inoltre due diverse decisioni nella storia, la fusione automatica di Estrusione 14 e l'Unione 19 dopo la ripetizione.

* **Estrusione 3 +3%.** Il primo coperchio passa a Y = −74,70 mm. Al termine del raccordo da 5 mm il bordo E39 offre un gradino di 0,30 mm. Il residuo di chiusura è 4,70 mm. Gli spigoli corti da 0,027 mm elencati nel messaggio generico non individuano la causa. Con raggio 0,20 mm il modello si rigenera. Un raccordo che oltrepassi il gradino richiederebbe una diversa gestione delle facce adiacenti. La prova non dimostra l'impossibilità di una diversa soluzione geometrica a raggio 5.
* **Estrusione 14 +3%.** Il coperchio arriva a Y = −74,70 mm. Il documento contiene un'unione automatica senza operandi memorizzati. Alla modifica il CAD esamina di nuovo i candidati, incorpora Sweep 12 e porta la base da 10 a 21 facce. Ripetizione 15 copia anche il tubo. Tenendo separate le geometrie in memoria si supera la ripetizione. Poi lo Schizzo 10 di Sweep 27 perde E28 di Unione 19, perché il nome prima unico ora individua quattro bordi alla nuova quota. Il bordo allineato al punto precedente avrebbe X = 217,5 mm. Gli altri sono a −157,5, −32,5 e 92,5 mm.
* **Estrusione 14 −3%.** Il coperchio arriva a Y = −75,30 mm. La stessa fusione porta la base da 10 a 20 facce. Con corpo separato si supera la ripetizione e si arriva a Raccordo 45, dove le identità di E36, E50, E42 ed E56 non superano il controllo sui contorni cambiati. Questi numeri locali appartengono al collettore, indipendentemente dal caso dello schizzo del 219.

In entrambe le variazioni di Estrusione 14 il primo errore osservato nella prova standard resta quello della booleana. Nell'unione delle copie si incontrano tre usi dello stesso spigolo vicino a (201,6421, 14,1421, 201,0449) mm. Invertire gli operandi nella prova a −3% non risolve il problema. È un limite del kernel con le superfici parzialmente coincidenti delle copie dei tubi. I riferimenti descritti sopra sono problemi successivi nella prova modificata. Forzare sempre un corpo distinto cambierebbe la semantica della fusione automatica e non basterebbe a ripristinare il modello.

**Controprova a raggio invariato.** Partendo in ciascun caso dallo stato nominale già rigenerato, ho cambiato insieme le due distanze in memoria, conservando i riferimenti aggiornati e gli operandi salvati. Ho ricaricato lo stato e richiesto una rigenerazione completa. Con entrambe a −9,70 mm e con entrambe a −10,30 mm il risultato è zero errori, Raccordo 45 da 5 mm compreso. La prova che altera le quote prima della prima rigenerazione perde riferimenti di Raccordo 45 in entrambi i versi. Contano quindi anche le identità transitorie ricavate dal corpo precedente.

Se la ripetizione deve interessare solo la flangia, conviene separarla esplicitamente fino a Unione 19 e governare entrambe le profondità con la stessa quota o lo stesso piano finale. Questa indicazione deriva dalla prova congiunta in memoria. Non è stato modificato né riaperto un file salvato con un nuovo vincolo parametrico.

## Verifica riproducibile

Per il confronto usare la stessa cartella locale di 33 originali della [campagna precedente](varianti-prt.md). Non includere il file aggiuntivo `prova loft.prt`. Lo strumento copia i PRT, controlla SHA-256 e registra per ogni prova anche le modifiche respinte e gli identificativi delle lavorazioni in errore.

```sh
python3 tools/audit_prt.py "$runner_precedente" "$cartella" "$prove/prima.json" \
    --skip-mass --variants --expect-count 33 --jobs 3 --timeout 7200
python3 tools/audit_prt.py "$runner_aggiornato" "$cartella" "$prove/dopo.json" \
    --skip-mass --variants --expect-count 33 --jobs 3 --timeout 7200 \
    --baseline "$prove/prima.json"
```

Con `--baseline` anche una riduzione degli errori produce un codice di uscita 1. Il confronto richiede di verificare le singole differenze. Il confronto è stato eseguito con il rapporto precedente già disponibile e una compilazione Linux Release senza CUDA da `d02385e` più le sole modifiche qui descritte. Il programma temporaneo di verifica richiamava `auditRebuild` da `tests/document_rebuild_audit.h` con gli oggetti dell'applicazione.

La misura di massa è esclusa. Le durate per lavorazione e i 638 avvisi oltre il 20% sono raccolti mentre altre compilazioni e verifiche usano i core. Servono a individuare casi da ripetere a carico controllato. Questa campagna non certifica le prestazioni, l'identità geometrica completa o il comportamento sulle altre piattaforme.

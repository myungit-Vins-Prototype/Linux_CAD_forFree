# Match Surface associativo

31 dicembre 2026 · [Percorso verso le superfici di Classe A](roadmap.md#superfici-di-classe-a)

## Uso

1. Apri **Superfici → Match Surface…**. La scelta della superficie mobile è già attiva. Clicca all'interno della faccia NURBS da modificare, poi all'interno di quella che deve restare fissa. Il pannello mostra soltanto le scelte effettuate.
2. Con un unico bordo comune l'anteprima parte subito. Con superfici separate scegli nella vista prima il bordo mobile e poi quello fisso. Quando due bordi si sovrappongono a schermo, la selezione si limita al corpo della superficie richiesta. Se due facce condividono più bordi, indica quello desiderato.
3. Scegli **G0** per far coincidere i bordi, **G1** per allineare anche i piani tangenti, **G2** per raccordare anche le curvature e **G3** per uniformare anche la loro variazione trasversale. Se i parametri crescono in versi opposti, usa **Inverti corrispondenza degli estremi**.
4. Se vuoi attenuare le ondulazioni nella fascia del giunto, attiva **Regolarizza i poli interni**. Lascia selezionato [Guida con la curvatura delle sezioni](guida-curvatura.md) per controllare anche picchi, estremi e cambi di segno. Per guidare la correzione con tagli precisi vedi [Piani di sezione](piani-curvatura.md). Imposta lo **spostamento massimo dei poli**. Il valore iniziale è 1 mm. Il limite si applica al singolo polo. Le variazioni dei pesi di una NURBS possono cambiare la forma anche a parità di posizioni dei poli.
5. Controlla gli scarti in anteprima e apri [Analisi](analisi-superfici.md) per zebra, linee di curvatura e pettini. Conferma e usa **Giunzioni** sul risultato per un controllo indipendente dei bordi condivisi. Su due corpi distinti Match lascia i corpi separati. Per unirli usa **Cuci superfici**.

**Scorciatoia per un giunto condiviso.** Premi **Scegli bordo** nella riga **Mobile** e clicca direttamente lo spigolo comune alle due facce NURBS. Verifica nella vista i lati selezionati. Usa **Scambia mobile e fisso** per invertirli. Per correggere una scelta premi il pulsante con il nome della superficie o del bordo e clicca di nuovo sul modello.

La lavorazione conserva i due riferimenti, il livello, il verso e il limite. Per cambiare questi dati riapri la lavorazione nella storia. Se la guida è su un altro corpo, questo rimane disponibile. Se il giunto appartiene allo stesso corpo, il risultato sostituisce il corpo di partenza e mantiene il supporto della guida.

Se una superficie è nascosta, rendila visibile prima della selezione. Il comando rispetta la visibilità del modello.

## Campo di applicazione

I due supporti devono essere NURBS. La continuità si applica al giunto selezionato. Controlla anche le estremità, le altre giunzioni e le sezioni interne. Leggi le [misure G3 e le prove dei rifili](match-g3.md) per i risultati e i limiti.

- **Bordi naturali completi**. Match armonizza basi diverse mediante inserimento di nodi ed elevazione esatta del grado. La corrispondenza usa le coordinate normalizzate dei supporti e può scambiare U e V. Nella direzione trasversale il lato dev'essere aperto con nodi estremi bloccati. Il comando preserva la posizione del bordo opposto. Grado, nodi e dimensioni della rete possono cambiare. Se hai comandi Poli a valle, verifica la loro griglia.
- **Rifili**. Se almeno un bordo è parziale o curvo nel dominio UV, il comando accoppia le due curve di rifilo usando i rispettivi intervalli normalizzati. L'inversione scambia gli estremi. In questa modalità i pesi e la base della mobile restano invariati. Sono esclusi il supporto mobile periodico e le cuciture ambigue. La soluzione può mancare per incompatibilità geometrica, griglia insufficiente o complessità eccessiva.
- **Limiti**. Pesi non positivi, inversioni rilevate, superamento dello spostamento o verifica del giunto fallita impediscono la conferma. La verifica è campionata. Possono rimanere picchi tra i campioni.

## Metodo e riferimenti

Su bordi naturali `kernel/fk_match_surface.cpp` impone in coordinate omogenee le prime una, due, tre o quattro file. Usa le derivate delle basi effettive e un unico rapporto di scala trasversale, stimato dalla mediana dei rapporti delle velocità. Il cambio di lato inverte il segno delle derivate dispari. Su bordi rifilati `kernel/fk_match_trim.cpp` risolve le condizioni geometriche sui poli effettivamente coinvolti. La guida rimane fissa.

Il controllo locale usa la tolleranza lineare della funzione, 0,00001° tra normali, 0,001 mm⁻¹ per la differenza delle seconde forme fondamentali e 0,00001 mm⁻² per la differenza delle derivate di curvatura nella sezione normale trasversale. `editBodyFacesPoles` ricostruisce il B-rep, i rifili e la genealogia. Il calcolo usa i supporti NURBS in doppia precisione.

`cad_surface_tools.cpp` registra due coppie faccia e bordo, ognuna legata alla lavorazione di origine. Nei Loft più facce possono avere lo stesso nome e il punto di un giunto appartiene a entrambe. In caso di omonimia il lato viene verificato per indice, tipo e contesto nello stesso stadio. Per uno spigolo condiviso con nome, Match verifica la coppia delle facce e l'unicità del bordo compatibile. Le due facce salvano inoltre ciascuna il vertice di partenza dello spigolo nel verso del proprio contorno. In caso di rinumerazione, un unico omonimo con entrambi gli estremi orientati coincidenti, stesso tipo e contesto compatibile consente di riconoscere di nuovo i lati. Il punto medio resta sul riferimento allo spigolo. La regola è circoscritta a Match ed esclude il recupero per sola prossimità. Se cambiano sia gli estremi sia gli indici delle facce omonime può servire una nuova selezione.

Il modo 6 conserva lo schema 18 per G0–G2 senza regolarizzazione. G3 e la regolarizzazione della rete usano lo schema 19 degli extra. La guida per curvatura nei modi 2 e 6 usa lo schema 20 per le sezioni automatiche e lo schema 21 con asse e quota per i piani scelti. Le [sezioni oblique e le fasce](fasce-oblique.md) richiedono lo schema 22, con angoli della normale e collegamento fra piani consecutivi. I documenti privi della nuova funzione conservano la versione richiesta dalle loro lavorazioni. La chiave dell'anteprima comprende ordine, verso, regolarizzazione e, per le importazioni, l'impronta dei dati STEP. Una guida sostituita mantenendo il proprio ID rigenera le funzioni dipendenti.

## Prove precedenti su Hook e Bottle fino a G2

Le prove usano copie in memoria fino a **Loft 3**. Si inserisce Match in G0, lo si modifica in G1 e in G2, si controlla il corpo e si misura il giunto con **Giunzioni** a ogni passaggio. Infine si salva il PRT senza cache, si riapre e si rigenera. Il giunto era già chiuso in posizione in entrambi i modelli, quindi G0 lascia invariati i poli. Il caso con bordi separati è coperto dalle prove automatiche.

| Modello e giunto | Angolo in G0 | Angolo dopo G1 | Salto di curvatura dopo G1 | Salto dopo G2 | Spostamento massimo dei poli in G2 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hook, F6 verso F0, E3 | 1,56902° | 7,97 × 10⁻¹²° | 0,700626 mm⁻¹ | 1,988 × 10⁻¹¹ mm⁻¹ | 0,013481 mm |
| Bottle, F0 verso F1, E1 | 0,282363° | 3,776 × 10⁻⁸° | 0,0286101 mm⁻¹ | 0,000130954 mm⁻¹ | 0,91094 mm |

Dopo la riapertura, **Giunzioni** ritrova gli stessi massimi su 7.042 campioni per Hook e 7.088 per Bottle. Il massimo scarto di posizione è inferiore a 3 × 10⁻¹⁴ mm su entrambi. La misura indipendente più densa su Bottle rileva 0,000130954 mm⁻¹ contro 0,0000681 mm⁻¹ dell'anteprima. Su Hook la sola tangenza aumenta il salto di curvatura rispetto agli 0,0809721 mm⁻¹ iniziali. Per quel bordo conviene G2.

Dopo la riapertura di Bottle in G2 sono state variate separatamente le quote di Piano 1 e Piano 2. La tabella riporta lo spostamento del punto medio parametrico di E1 e il massimo salto misurato dopo la rigenerazione.

| Quota originale | Variazione | Spostamento di E1 | Salto di curvatura |
| --- | ---: | ---: | ---: |
| Piano 1, 180 mm | +3% | 2,58247 mm | 0,000140589 mm⁻¹ |
| Piano 1, 180 mm | −3% | 2,57332 mm | 0,000078118 mm⁻¹ |
| Piano 2, 120 mm | +3% | 0,171028 mm | 0,000091199 mm⁻¹ |
| Piano 2, 120 mm | −3% | 0,213224 mm | 0,000097082 mm⁻¹ |

Tutte e quattro le variazioni mantengono il giunto G2 entro la soglia. Su Hook, variare Piano 2 di ±3% conserva il risultato ma lascia fermo il punto medio di E3.

Su Hook, prova aggiuntiva con Match G2 già inserito, salvato e riaperto. Si riduce del 3% una sola influenza del Loft alla volta.

| Influenza | Prima → dopo | Spostamento di E3 | Salto di curvatura |
| --- | ---: | ---: | ---: |
| Inizio | 1 → 0,97 | 0 mm | 1,988 × 10⁻¹¹ mm⁻¹ |
| Fine | 0,25 → 0,2425 | 0,004959 mm | 2,841 × 10⁻¹¹ mm⁻¹ |
| Guide | 1 → 0,97 | 2,06078 mm | 6,041 × 10⁻¹¹ mm⁻¹ |

Nel secondo caso il Loft passa da sette facce a sei. F6 scompare e il lato mobile di E3 diventa F5. I due estremi restano fermi entro la risoluzione lineare. La verifica indipendente su F5 dopo il riconoscimento conta 7.012 campioni validi.

## Verifiche automatiche

- `kernel/tests/test_surface_tools.cpp` distingue G0, G1 e G2 su due superfici inizialmente separate, con foro interno. Controlla anche il lato opposto, la guida, il verso errato, il limite, il rifiuto di un rifilo che invertirebbe la superficie e un giunto condiviso.
- `tests/test_surface_tools_gui.h` esercita il pannello, la riapertura senza cache, una guida STEP che si sposta da 0,15 a 0,30 mm, Annulla e Ripristina. Un riferimento inesistente deve fallire lasciando valido lo stato precedente. Un'altra prova colloca il punto salvato su un altro giunto omonimo, simula una rinumerazione e verifica che un solo estremo coincidente non basti.

La suite generale del kernel Linux Release ha superato 722 test. Il comando iniziale ha raggiunto il limite di tempo dopo 662 esiti positivi. Le altre 60 prove sono state eseguite singolarmente con `--exact`. La verifica finale confronta l'elenco completo, comprese le molteplicità dei nomi, con gli esiti dei due gruppi.

### Revisioni di PompaGhisa

Durante il controllo è cambiato il file nella cartella dei modelli. Entrambe le revisioni sono state confrontate su copie con la versione precedente. L'esito è invariato per ciascun contenuto.

- La prima copia ha 29 lavorazioni. Sweep 33 segnala un appoggio mancante di Schizzo 14 su Piano 3, ID 27. Le otto variazioni contengono errori.
- La revisione più recente ha 31 lavorazioni e si rigenera senza errori. Supera 8 variazioni su 10. Con Estrusione 7 a ±3% il contorno usato da Estrusione 13 risulta aperto, con 18 errori per variante inclusi i dipendenti. Questa è la revisione conteggiata insieme ai 33 PRT.
- La copia di controllo preesistente `PompaGhisa_stabile.prt` con vincoli corretti supera separatamente la rigenerazione e 8 variazioni su 8. Non entra nel conteggio.

## Rigenerazione dei PRT prima della pubblicazione

La campagna Linux Release usa copie dei PRT e la funzione di verifica di `tests/document_rebuild_audit.h`, collegata agli oggetti dell'applicazione. `tools/audit_prt.py` ricostruisce dal documento e modifica una distanza di estrusione per volta, con ripristino dopo ogni prova. La verifica riguarda rigenerazione e riferimenti. Il calcolo separato di massa e volume è disattivato. Per i modelli invariati la base è il rapporto di `e25f62a`. Per SurfaceModellingExample219 e PompaGhisa, cambiati dalla verifica precedente, è stata rieseguita anche la build di confronto. Ogni confronto richiede la stessa impronta del PRT sui due lati.

| Gruppo | PRT senza errori | Lavorazioni nominali | Variazioni senza errori | Variazioni respinte |
| --- | ---: | ---: | ---: | ---: |
| Raccolta storica | 33/33 | 1.294 | 148/154 | 0 |
| PompaGhisa corrente | 1/1 | 31 | 8/10 | 0 |
| Totale | 34/34 | 1.325 | 156/164 | 0 |

Sono invariati gli stati e i conteggi delle facce per lavorazione. Coincidono anche gli identificativi e i messaggi dei 72 errori nelle otto variazioni, contando i dipendenti. Hook supera due variazioni e Bottle quattro. Le prove con Match inserito al livello del Loft sono distinte dalla rigenerazione dei documenti completi originali.

| Modello | Estrusioni interessate | Prima lavorazione in errore | Errori per variante |
| --- | --- | --- | ---: |
| Esercizio269 | 2 e 6, entrambe +3% | Raccordo 18 | 2 |
| Valvola_recuperata | 1 −3%, 2 +3% | Filettatura 3 | 6 |
| exhaustMainfold | 3 +3%, 14 −3% | Raccordo 45 | 10 |
| PompaGhisa | 7 ±3% | Estrusione 13 | 18 |

Sono passati 41 test CTest mirati, inclusi i pannelli, le anteprime, la modifica dei poli, la persistenza e l'analisi di forma. Il test generale dei pannelli aveva attivato il controllo interno dei cinque secondi sotto carico. Nella suite finale in sequenza è passato in 2,13 s con lo stesso limite. Le prove grafiche sono state eseguite su Linux con Qt fuori schermo. Rimangono da provare il mouse su schermo fisico e le build native Windows e macOS.

I risultati locali in `forgecad-release/verifica-match-31/` includono i rapporti JSON e i CSV delle singole prove. La campagna parallela segnala 440 lavorazioni oltre il +20%. I tempi comprendono la contesa con compilazione, indicizzazione e altre ricostruzioni. Per questo motivo i singoli avvisi richiedono misure a carico confrontabile prima di attribuirli a modifiche del software.

### Prove in sequenza

Terminati gli altri lavori, il test dei pannelli è passato tre volte consecutive in 1,90, 1,93 e 2,02 secondi. Mappa architetturale rigenerata e verificata su 1.047 file e 15.955 relazioni.

Per Hook e Bottle si sono alternate le build in ordine precedente, nuova, nuova, precedente. Sono tempi di ricostruzione nominale ottenuti sommando i tempi delle lavorazioni. I PRT originali non contengono la nuova funzione. Queste misure controllano eventuali regressioni sulla storia esistente e non misurano il costo di interazione del pannello.

| Modello | Media precedente | Media nuova | Variazione |
| --- | ---: | ---: | ---: |
| Hook | 5,188 s | 5,181 s | −0,14% |
| Bottle | 53,955 s | 53,432 s | −0,97% |

Le differenze complessive sono inferiori all'1% su due misure per build. Quattro lavorazioni di Hook superano il +20% relativo, tutte sotto 0,36 ms nella nuova build. Sono Piano 1 e Superficie planare 1, 2 e 3. Nessuna lavorazione di Bottle supera il +20% in questa prova.

## Selezione nel viewport

Il pannello di `forgeCad2026_dialogs_surface_tools.cpp` avvia la selezione della faccia mobile all'apertura. I pulsanti indicano la lavorazione e la faccia scelta. Al cambio di un lato si aggiorna anche il giunto. I nomi persistenti restano nella definizione della funzione. Per evidenziare le facce correnti di un Loft con nomi uguali la vista usa l'identità già selezionata. Il filtro dei bordi in `forgeCad2026_viewport_selection.cpp` esclude assi, schizzi e curve ausiliarie.

Prove Linux Release con eventi del mouse inviati al viewport Qt fuori schermo, su copie fino a Loft 3. Su Hook, reso visibile il corpo nascosto, i clic su F6 e F0 selezionano E3. Su Bottle, F0 e F1 selezionano E1. Entrambi i risultati G2 superano il controllo del corpo e la riapertura senza cache. Il test in `tests/test_surface_tools_gui.h` copre anche il rifiuto della stessa faccia, il cambio di lato, la selezione di bordi sovrapposti nella vista su corpi distinti e la pulizia all'annullamento. Verificati separatamente la scelta diretta del bordo, lo scambio dei lati e la modifica della guida dal pannello riaperto.

Dopo la modifica della selezione sono passati 26 test CTest mirati. Il confronto con `f559d48` sui 34 PRT ha confermato 1.325 lavorazioni nominali senza errori e 156 variazioni riuscite su 164. Nessuna variazione respinta o nuova differenza negli errori e nelle facce. I 506 avvisi di tempo oltre il 20% sono misure parallele sotto carico. Rapporti e schermate in `forgecad-release/verifica-selezione-match-31/`.

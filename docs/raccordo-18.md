# Esercizio269, Raccordo 18

30 dicembre 2026 · Linux Release · base `203a031`

**Il modello nominale si rigenera con R1.** Aumentando separatamente le due estrusioni del 3%, il contatto del raccordo supera un bordo già presente sulla faccia di appoggio. Il controllo del kernel rileva due interferenze reali. I cinque riferimenti restano corretti. Raccordo 19 resta bloccato perché manca il corpo prodotto da Raccordo 18.

Il limite riguarda la costruzione con i contatti attuali. Per mantenere R1 oltre il limite occorrerebbe modificare gli appoggi o rifilare tra loro le superfici coinvolte. Il percorso locale di ForgeCAD non esegue quel rifilo in questi due casi. Non è dimostrato che ogni altra costruzione di R1 sia impossibile.

## Spazio sul pezzo

Tutte le quote sono in millimetri. Un margine positivo è la distanza residua tra i bordi sul rispettivo appoggio. Un valore negativo indica quanto la traccia del raccordo supera il bordo. Le quote sono variate una alla volta, con ripristino del nominale tra le prove.

| Quota | Variazione | Limite incontrato | Margine nominale R1 | Margine a +3% R1 | Margine a +3% R0,85 |
|---|---|---|---:|---:|---:|
| Estrusione 2 | 90 → 92,70 | Fianco circolare di Estrusione 4 | +0,696160 | −0,139705 | +0,010295 |
| Estrusione 6 | 5 → 5,15 | Contatto di Raccordo 17 | +0,060925 | −0,014075 | +0,135925 |

**Estrusione 2.** Sul piano z = −21, la traccia di Raccordo 18 è l'arco parallelo di raggio 10 + R del fianco `f3:side.C3.0`, centrato in (40, 31,412892956). Il fianco opposto `f4:side.C31.0` ha centro (−0,000000656, −0,000050487) e raggio 40,000033886. Sottraendo i due raggi dalla distanza fra i centri si ottiene il margine. Il minimo cade all'interno degli archi rifilati. Il limite locale è R ≈ 0,860295. In rigenerazione R0,860 passa e R0,861 fallisce.

Sul risultato scartato, i bordi 58 e 75 della faccia 15 si attraversano in (30,478095, 25,905324, −21) e (32,392140, 23,468054, −21).

**Estrusione 6.** Il contatto del raccordo sul cilindro `f2:side.C1.0` raggiunge il minimo y quando il centro della sfera è sul punto più basso del cilindro parallelo al fianco `f3:side.C5.0`. La quota è 106,910924652 − (90 + R). La traccia di Raccordo 17, generata a partire da `f6:cap.start` e dal cilindro, passa da y = 15,850 a 15,925. Il limite locale è R ≈ 0,985925. In rigenerazione R0,985 passa e R0,986 fallisce.

Sul risultato scartato, i bordi 99 e 101 della faccia 21 si attraversano in (67,666141, 15,925, −15,201875) e (71,222748, 15,925, −12,740822).

Le coppie di punti sono state verificate sulle curve 3D del risultato provvisorio con scarto inferiore a 10⁻⁹ mm. Gli indici di questi bordi appartengono al tentativo fallito. I cinque spigoli selezionati su Smusso 17 restano 95, 94, 83, 289 e 282, con gli stessi nomi di origine. L'operazione diretta del kernel sul corpo di Smusso 17 riproduce entrambi i fallimenti senza passare dalla risoluzione dei riferimenti.

## Alternative provate in memoria

- **Conservare R1** e limitare la variazione. Passano sia 92,16 per Estrusione 2 sia 5,12 per Estrusione 6 (+2,4% ciascuna, separatamente). Sono due valori provati, senza ricerca della massima variazione possibile.
- **Conservare la libertà di variazione a ±3%**. Con R0,85 su Raccordo 18 passano il nominale e 14 variazioni su 14. Nel nominale e nei due casi critici, Smusso 17, Raccordo 18 e Raccordo 19 hanno rispettivamente 197, 244 e 245 facce. Nessuna segnalazione da `checkBody` con `loopCrossings` e `faceCrossings` attivi su questi nove corpi. Il controllo delle interferenze tra facce ha i limiti indicati in `fk_body_check.h`.
- **Aumentare il margine**. Con R0,80 passano ancora 14 variazioni su 14. Nei due casi critici rimangono rispettivamente 0,060295 e 0,185925 mm di spazio.

Come prova aggiuntiva ho variato in sequenza Estrusione 2 e poi Estrusione 6, dopo aver rigenerato il nominale. Le quattro combinazioni dei segni ±3% passano con R0,80 e con R0,85, con 245 facce finali. A R1 passano solo le due riduzioni insieme. Con Estrusione 2 allungata si ritrova il primo incrocio. Con Estrusione 2 ridotta ed Estrusione 6 allungata il raccordo raggiunge il limite dello spigolo vicino 299. Queste prove sono separate dalle 154 variazioni standard.

La modifica diretta delle distanze prima del primo caricamento non è equivalente alla modifica dal CAD. In quella prova Schizzo 7 perde già il riferimento a E30 di Rivoluzione 10, prima di Raccordo 18. Le prove riportate usano il caricamento nominale seguito da modifica e Undo. Gli esiti sono verifiche geometriche, senza valutazione delle tolleranze di fabbricazione. Il PRT originale rimane a R1.

## Intervento

Il messaggio associava all'incrocio anche quattro spigoli quasi tangenti del corpo di partenza. Il loro ruolo causale non era dimostrato. Ora `fk_blend_model.h` converte solo `CheckCode::LoopsCross` in `BlendContourError`, derivato da `std::domain_error` in `fk_blend.h`. Le catene piane e quelle su superfici mantengono gli stessi controlli. `fk_blend.cpp` conserva la prima interferenza se falliscono anche gli altri percorsi, senza cercare parole nel testo dell'eccezione.

In `cad_forge.cpp` il messaggio invita a controllare lo spazio disponibile e il raggio o le distanze dello smusso. Precisa che le coordinate e gli indici riguardano il risultato provvisorio. Il suggerimento sulle micro-geometrie resta disponibile per gli altri errori. Nessun cambiamento ai raggi salvati, alle tolleranze, ai riferimenti o ai criteri di accettazione.

Il test `BlendContactCrossesHole` costruisce in memoria una piastra forata con 1 mm tra foro e bordo. Con R0,99 il percorso locale riesce. Con R1,01 segnala l'incrocio e lascia intatti ingresso e cronologia. Il percorso analitico riesce ancora a rifilare il raccordo. Questa distinzione evita di interpretare l'errore locale come un limite universale del raggio.

## Verifica dei documenti

La copia di Esercizio269 provata ha 19 lavorazioni e impronta SHA-256 `5078d95833ea56000b339a3d2aaded3a527d45d84550675bf14f3923d5d2a396`. La [campagna precedente](dodici-variazioni.md) usava la versione con 17 lavorazioni. I 32 altri PRT hanno la stessa impronta della campagna precedente.

Il checkout locale comprende sviluppi paralleli di Smusso con formato 113. Per la versione isolata del commit, che legge fino al formato 112, il serializzatore è stato usato su una copia in formato 112. Il confronto binario di tutti gli 8.444 byte mostra una sola differenza, il byte della versione. La rigenerazione prima della modifica riproduce gli stessi esiti nelle 14 prove con entrambi i lettori.

La build Linux Release locale ha superato i dieci CTest di raccordi, smusso, etichette topologiche, diagnostica della storia e micro-geometrie con Qt fuori schermo. La mappa architetturale aggiornata riconosce le due chiamate al controllo comune e supera `--check`.

La versione isolata ha superato i 717 test del kernel. La verifica con `tools/audit_prt.py`, opzioni `--skip-mass --variants --expect-count 33`, usa lo stesso controllo del documento del runner Qt, collegato agli oggetti Release. Il confronto usa le prove precedenti sui 32 PRT invariati e una nuova misura di Esercizio269 su `203a031`.

| Controllo sulla versione isolata | Prima | Dopo |
|---|---:|---:|
| PRT nominali senza errori | 33/33 | 33/33 |
| Lavorazioni nominali registrate | 1.294 | 1.294 |
| Variazioni riuscite su 77 quote libere di 27 PRT | 147/154 | 147/154 |
| Modifiche respinte dal comando | 0 | 0 |
| Lavorazioni in errore nelle varianti, comprese le dipendenti | 94 | 94 |

I sei documenti senza estrusioni libere sono controllati al nominale. Le sette prove in errore restano le stesse, due su Esercizio269, due su Valvola_recuperata e tre su exhaustMainfold. Il controllo segnala le due variazioni del testo di Raccordo 18 e quindi termina con codice 1. Confrontando i singoli risultati coincidono le quote, le lavorazioni in errore e i conteggi nominali delle facce. Non sono state misurate le masse. I 692 avvisi di tempo oltre il 20% nella build isolata sono stati raccolti con verifiche e compilazioni concorrenti. Non permettono di attribuire rallentamenti a questa modifica.

La seconda verifica completa usa `forgecad-release/forgecad_view_tests` sul checkout locale, con la copia in formato 113 senza ricodifica. Conferma tutti i risultati della tabella e gli stessi due cambi di messaggio. Le 154 righe delle varianti coincidono integralmente tra le due build. Anche i 565 avvisi sui tempi della seconda prova risentono del carico condiviso. Le impronte dei 33 originali coincidono prima e dopo le prove. Rapporti e registri locali in `forgecad-release/verifica-r18/`.

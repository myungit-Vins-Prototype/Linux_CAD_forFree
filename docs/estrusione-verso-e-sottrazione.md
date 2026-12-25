# Verso dalla maniglia e sottrazione automatica

Vale per Estrusione e Rivoluzione, nella creazione e nella modifica.

## Uso

- **Verso.** Trascinare la freccia oltre il piano dello schizzo inverte l'estrusione. Il pannello aggiorna insieme distanza e pulsante del verso. La rivoluzione fa lo stesso quando l'angolo attraversa lo zero. L'estrusione simmetrica non ha un verso, quindi la freccia si ferma a zero. Con «Due versi» si scambiano i due lati, come con il pulsante.
- **Quota nella vista.** Per l'estrusione resta una distanza assoluta, senza segno. Per la rivoluzione un angolo negativo inverte il verso.
- **Sottrai in automatico se interseca un solido.** La casella è attiva nelle funzioni nuove. Se il corpo generato ha volume in comune con un solido visibile, «Risultato» passa a «Sottrai dai solidi». Se il volume comune sparisce, torna l'operazione di partenza: unione oppure corpo nuovo.
- **Scelta a mano.** Scegliere una voce in «Risultato» disattiva l'automatico. Spuntare di nuovo la casella lo riattiva. L'elenco dei solidi si può compilare solo con una scelta a mano.
- **Modifica.** Resta l'operazione salvata. L'automatico entra in funzione quando si inverte il verso rispetto a quello salvato, e si disattiva tornando al verso salvato.

## Regole di calcolo

- Conta il volume comune, ricavato dall'intersezione esatta dei B-rep. Il solo contatto tra facce non provoca una sottrazione.
- Si sottrae soltanto dai solidi attraversati. Quelli a contatto restano separati.
- Se la sottrazione eliminasse tutto il materiale, resta l'operazione di partenza.
- Una superficie (profilo aperto o «Solo superficie») non si sottrae.
- La decisione avviene nella costruzione, una volta sola. Se l'anteprima è pronta, OK ne riusa il B-rep. Questo vale ora per tutte le fusioni automatiche, che prima venivano ricalcolate alla conferma.
- Nel documento si salvano l'operazione risultante e i solidi coinvolti. Il formato dei file non cambia.

## Codice

- `mergeCutOnOverlap` in [cad_types.h](../cad_types.h): richiesta provvisoria, mai salvata.
- `mergeFeatureResult` e `forgeSharesMaterial` in [cad_extrude.cpp](../cad_extrude.cpp): scelta dell'operazione. Due box senza spessore comune evitano la booleana.
- `ResultOperation` in [forgeCad2026_dialogs_solids.cpp](../forgeCad2026_dialogs_solids.cpp): stato condiviso dai due pannelli.
- `dragFeatureHandle` in [forgeCad2026_viewport.cpp](../forgeCad2026_viewport.cpp): passaggio per lo zero.
- Prova: `forgecad_extrude_direction_cut_tests`, con eventi reali del mouse sulla maniglia.

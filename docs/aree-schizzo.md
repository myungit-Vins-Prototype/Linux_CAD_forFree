# Aree racchiuse dello schizzo

Un solo schizzo può servire a più funzioni: ogni estrusione o rivoluzione usa le aree che le servono.

## Uso

**Nello schizzo.** Con lo strumento Selezione le aree racchiuse hanno una velatura azzurra. Passandoci sopra si evidenziano, un clic le seleziona in giallo.

- **Clic** sceglie una sola area. **Maiusc + clic** o **Ctrl + clic** la aggiunge o la toglie.
- Punti, tratti, quote e bordi del modello hanno la precedenza sull’area. Trascinando dall’interno si apre il riquadro di selezione.
- **Esc**, un clic fuori o la scelta di un tratto svuotano la selezione. Uscendo dallo schizzo si perde.
- La barra di stato mostra il numero di aree e la superficie totale.

**Nei pannelli Estrusione e Rivoluzione.** La riga **Aree** parte dalla selezione fatta nello schizzo. Finché il pannello è aperto, ogni clic nella vista aggiunge o toglie un’area, anche con la vista ruotata. **Tutto il profilo** toglie la scelta. Aree adiacenti diventano un solo profilo, senza facce interne.

Confermata una funzione, lo schizzo resta disponibile per la successiva. Le aree si cambiano in seguito da Modifica.

**Rivoluzione.** Conta solo il lato delle aree scelte. Il resto dello schizzo può attraversare l’asse.

## Che cosa succede modificando lo schizzo

| Modifica | Effetto sulla funzione |
| --- | --- |
| Quote, trascinamenti, vincoli | L’area segue i suoi lati |
| Nuovi tratti, anche dentro l’area | Nessuno: vale il contorno scelto |
| Raccordo o smusso di uno spigolo | L’area comprende il nuovo lato |
| Lato eliminato, diviso, o cerchio tagliato in un arco | Errore, con l’invito a scegliere di nuovo |
| Contorno che non si chiude più o casi ambigui | Errore, con l’invito a scegliere di nuovo |

ForgeCAD non sostituisce mai un’area con quella più vicina.

## Limiti

- Senza scelta vale tutto il profilo, come prima. Se i tratti sporgono da un unico contorno chiuso, il pannello parte da quell’area.
- Dentro un’area il clic non propone più la sezione della faccia del solido sottostante. Per quella resta **Ctrl + clic**.
- Due aree con gli stessi lati, come le lunule fra un cerchio e un’ellisse, si distinguono dalla posizione lungo i tratti. Se cambia il loro numero la funzione chiede di scegliere di nuovo. Se un incrocio scavalca il punto iniziale di un cerchio o di un’ellisse, la funzione può dare errore o passare all’area gemella.
- Durante un trascinamento le aree non sono mostrate. Ricompaiono al rilascio.
- Una spline che ripercorre esattamente se stessa può impedire il riconoscimento. Il pannello lo segnala e resta disponibile tutto il profilo.
- Sweep, loft e superficie piana usano ancora tutto il profilo.

## Codice

- [fk_arrangement](../kernel/fk_arrangement.h): divide i tratti dove si incontrano, si toccano o si sovrappongono, e ricava le celle con i loro fori. Le curve restano quelle dello schizzo. L’unione delle celle elimina i lati comuni senza booleane.
- [cad_sketch_regions](../cad_sketch_regions.h): riferimento `SketchRegionRef`, fatto dalle identità persistenti dei lati con il loro verso. Il calcolo usa solo i tratti del contorno, perciò gli altri non contano.
- [forgeCad2026_viewport_regions.cpp](../forgeCad2026_viewport_regions.cpp): riconoscimento con cache, disegno e scelta.
- `SketchAreaChoice` in [forgeCad2026_dialogs_solids.cpp](../forgeCad2026_dialogs_solids.cpp): riga comune ai due pannelli.
- Formato 102 per `.prt` e `.asm`. I file precedenti si leggono come prima. Le versioni dell’app ferme al formato 101 non aprono i nuovi file.
- `windingNumber` in [fk_profile.cpp](../kernel/fk_profile.cpp) tiene conto dell’arrotondamento: prima poteva fallire per un punto a meno di un millesimo da una spline.
- Prove: `forgekernel_arrangement_tests` e `forgecad_sketch_areas_tests`. Con migliaia di schizzi casuali di segmenti, cerchi, archi e spline, il volume dei solidi estrusi corrisponde all’area delle celle.

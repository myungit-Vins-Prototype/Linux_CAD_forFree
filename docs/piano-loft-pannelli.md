# Piano di costruzione, Loft e passo attivo

## Piano di costruzione

- In **Parallelo a distanza** scegli il piano di riferimento. Scrivi la distanza nel pannello o nel campo in vista e premi Invio. La freccia segue il verso dello spostamento. Puoi trascinarla anche oltre il piano.
- Con **Aggancia un punto** puoi scegliere nella vista un punto di schizzo, un vertice, un punto medio o un centro di spigolo circolare. Il piano passa per il punto e si aggiorna quando cambia la geometria. **Inverti il verso** costruisce la posizione speculare mantenendo il collegamento.
- La quota collegata è in sola lettura. Usa **×** accanto al punto per conservare la quota corrente e tornare alla modifica manuale. Un punto perduto genera un errore in ricostruzione.
- In **Per una retta, ad angolo da un piano** scegli piano e asse, poi trascina l’arco o digita l’angolo. Distanza e angolo mostrano il valore assoluto, anche riaprendo una feature con una quota negativa. **Inverti il verso** cambia il lato o il senso di rotazione. L’inversione della normale resta indipendente.

## Loft e pannelli

Una nuova Loft solida o di superficie si apre su **Sezioni**. Seleziona in vista o nella storyboard, nell’ordine desiderato. Il selettore **Sezioni in vista** propone tre modalità.

- **Schizzo intero** è la scelta iniziale. Il passaggio su un lato evidenzia lo schizzo, anche sul vertice tra due segmenti. Un clic acquisisce il profilo completo. Un secondo clic su un altro lato dello stesso schizzo lo toglie. È richiesto un singolo contorno senza fori o una sola catena aperta.
- **Singolo tratto** prende il segmento o la curva cliccata. Per esempio, un lato di un rettangolo può diventare una sezione aperta. Si possono scegliere anche punti come estremi della Loft.
- **Tratti consecutivi** permette di combinare segmenti e curve in una sola sezione, anche se lo schizzo contiene altra geometria. Seleziona almeno due tratti dello stesso schizzo nella vista o espandendo lo schizzo nella storyboard. Un secondo clic su un tratto lo toglie. **Azzera tratti** svuota la scelta in corso. Premi **Aggiungi sezione** per inserire una sola riga, poi puoi subito comporre la successiva.

I tratti della sezione devono formare una catena continua aperta o un contorno chiuso senza diramazioni. Puoi cliccarli in ordine diverso. Se la catena è incompleta, il pannello mantiene la scelta e permette di correggerla. Le sezioni non puntuali di una stessa Loft devono essere tutte aperte o tutte chiuse. Per sostituire una catena già aggiunta, rimuovi la riga, componila di nuovo e riposizionala con le frecce.

Il selettore vale per le prossime sezioni scelte in vista. Le righe precedenti e le guide restano indipendenti. Da due sezioni in poi è disponibile l’anteprima. Passa a **Guide** per aggiungere le curve. Le frecce riordinano le righe. **Rimuovi** elimina la riga corrente anche dall’anteprima e dalla definizione da confermare. In modifica compaiono solo i riferimenti già scelti.

L’illustrazione apre sia il pannello Piano sia il pannello Loft. È alta 150 pixel e nella Loft precede il selettore delle sezioni. I pannelli basati su `FunctionDialogPanel` indicano nella testata il passo o il campo corrente. Il contorno segue il controllo attivo. Quando cambia la selezione richiesta in vista, il pannello porta il controllo corrispondente nell’area visibile.

## Implementazione e verifiche del 30 dicembre 2026

- `cad_types.h`, `cad_datum.*`, `cad_document_io.cpp`, `cad_feature_build.cpp`, `cad_pattern_variation.cpp` e `forgeCad2026_feature_preview.cpp` gestiscono il riferimento opzionale, la sua proiezione firmata e la ricostruzione. Il secondo riferimento del modo 0 conserva il punto. Il flag dipendente dal modo conserva il verso e resta dedicato a `onCurve` nel modo 2. Il piano riutilizza i campi esistenti.
- `forgeCad2026_dialogs_sketch.cpp`, `forgeCad2026_gui.cpp` e `forgeCad2026_viewport*` collegano anteprima, snap e maniglie condivise con estrusione e rivoluzione. `forgeCad2026_dialogs_surfaces.cpp` ricava la Loft dalle righe presenti. `forgeCad2026_dialogs_common.*` centralizza il passo attivo, con selettori espliciti nei pannelli.
- La prova di corrispondenza della Loft falliva anche con il vecchio eseguibile. In `cad_topology_ref.cpp`, per un estremo mobile con contesto e gruppo di bordi omonimi invariato, se il punto esce dai tratti rifilati si verifica l’unicità della curva di supporto. Restano esclusi i casi ambigui e i punti interni fuori dominio.
- `tests/test_function_panels.h` e `tests/test_viewport.cpp` verificano modifica, inversione, sgancio, ricostruzione dopo salvataggio in memoria, selezione, rimozione e anteprima. Prova Qt aggiuntiva in memoria con tastiera e mouse simulati su vertice, punto medio e centro circolare. Dopo rilettura e aumento dell’altezza la distanza passa da 9 a 12 mm in tutti e tre i casi. Verificati anche la modifica incrementale da 9 a 11 mm, Annulla e Ripristina. Il trascinamento dell’arco attraverso zero segue il movimento misurato sui pixel. La distanza trascinata da +3 a −4 mm è visualizzata come 4 mm. Inversione da zero e digitazione di 17 mm nel pannello portano a −17 mm. La digitazione di 125° nella vista aggiorna il pannello.
- La prova aggiuntiva ha superato 56 controlli. Verificata la testata in tema chiaro e scuro.
- In `cad_loft_correspondence.h` il ruolo `kLoftWholeSketchRole` attiva la scelta dello schizzo completo in `forgeCad2026_viewport_selection.cpp` solo per il campo delle sezioni. La prova in `tests/test_function_panels.h` usa clic e passaggio del mouse su un rettangolo. La verifica aggiuntiva ha creato, salvato in memoria, riletto e ricostruito la Loft solida tra rettangoli e quelle di superficie tra singoli lati o profili aperti di tre tratti.
- La stessa prova su due profili a D ha verificato il clic sull’arco. Lo schizzo intero produce una Loft solida tra i profili, il singolo tratto una superficie tra gli archi. Entrambe si ricostruiscono alla riapertura.
- Applicazione e runner ricompilati in Release su Linux. Prima delle sezioni composte, 103 CTest mirati su 103 superati. Le verifiche Qt hanno usato la piattaforma offscreen. Restano da verificare la resa sullo schermo fisico, il mouse reale, macOS e Windows.

## Sezioni composte

Il formato nativo **112** conserva per ciascuna sezione composta il riferimento allo schizzo e gli indici dei segmenti e delle curve. ForgeCAD continua a leggere i formati precedenti. Per aprire documenti salvati nella versione 112 occorre una build che la supporti.

- `cad_types.h` e `cad_document_io.*` conservano i tratti nella sezione, inclusa la definizione per le tavole. `cad_loft_correspondence.*` risolve il sottoinsieme sulla geometria esatta e verifica i collegamenti. `cad_loft_diagnostics.cpp` e la viewport evidenziano solo i tratti scelti.
- `forgeCad2026_dialogs_surfaces.cpp` condivide con le guide la selezione provvisoria e tiene distinti i due elenchi. `forgeCad2026_feature_preview.cpp` distingue catene diverse dello stesso schizzo. `forgeCad2026_viewport_sketch.cpp`, `cad_sketch_reference_usage.cpp` e `cad_pattern_variation.cpp` rimappano le entità quando cambiano gli indici.
- Prova Qt in memoria con mouse e tastiera simulati. Verificati quattro lati chiusi con geometria estranea, due lati aperti selezionati anche dalla storyboard e una catena mista di due segmenti e un arco. Per tutte e tre le Loft sono riusciti il salvataggio, la rilettura, la ricostruzione dopo lo spostamento del secondo schizzo e la rimozione in modifica. Eliminando un tratto estraneo la sezione resta valida. Eliminando un tratto usato, l’errore resta riconoscibile anche dopo la riapertura.

## Apertura dei pannelli

L’immagine era stata spostata dopo i comandi e richiedeva di scorrere fino in fondo. In `forgeCad2026_dialogs_surfaces.cpp` e `forgeCad2026_dialogs_sketch.cpp` è ora la prima riga del modulo. L’altezza ridotta riguarda soltanto queste due illustrazioni, compresa `LoftSelectionDiagram` in `forgeCad2026_dialogs_common.cpp`.

La prova Qt fuori schermo ha superato 114 controlli, compresi nove sull’apertura in cima. Nella Loft nuova a 380 × 593 pixel sono visibili l’immagine, il selettore, l’elenco delle sezioni e i suoi pulsanti. Nel pannello di modifica a 405 × 768 pixel si vedono anche le guide e i relativi comandi. Nel Piano a 380 × 492 pixel restano visibili il riferimento, il punto facoltativo, la distanza e le due inversioni. Nei pannelli più bassi le righe successive richiedono lo scorrimento.

La compilazione Release Linux è ripresa dopo un’interruzione con codice 143. L’eseguibile è stato aggiornato. La prova al 150% ha superato gli stessi 114 controlli. Con gli oggetti della Release al 100% le tre schermate coincidono con quelle verificate in precedenza.

Aggiornata la mappa architetturale dopo il riposizionamento. Controllo superato su 1.042 file e 15.852 relazioni, nessuna diagnostica sulle 498 unità analizzate. Verificati i collegamenti dei pannelli con le illustrazioni, la selezione in vista, le maniglie e la risoluzione delle sezioni composte.

Applicazione e runner ricompilati in Release su Linux. Dopo il riposizionamento la prima esecuzione con tre test in parallelo ha superato 123 prove su 124. In `forgecad_function_panels_tests` è fallita la verifica della chiusura definitiva, dello sblocco e della pulizia dell’anteprima. La prova isolata è riuscita. La ripetizione dell’intero gruppo con due test in parallelo ha superato **124 prove su 124**, senza cambiamenti al codice. La causa del primo errore resta indeterminata.

## Integrazione con le dodici variazioni

Il 30 dicembre la Release Linux con Piano, Loft e formato 112 ha superato 35 CTest mirati. Il test aggiuntivo dei pannelli al 150% richiede di ripristinare una larghezza di 600 pixel. Sullo schermo predefinito di Qt offscreen rimangono 533 × 533 pixel logici e questa verifica fallisce. Con schermo virtuale da 1920 × 1080 e scala invariata, 1280 × 720 pixel logici, la prova si conclude con successo.

Il controllo sui [33 PRT e sulle 154 variazioni](dodici-variazioni.md) è stato ripetuto con gli oggetti della Release integrata. Rispetto a `8c4668c` coincidono gli esiti di tutte le variazioni e i conteggi delle facce per lavorazione. Restano 33 nominali riusciti e 149 variazioni riuscite. Le misure in parallelo hanno prodotto 408 avvisi di tempo oltre il 20% rispetto al riferimento iniziale. Il carico era diverso nelle due campagne.

Due salvataggi successivi di Esercizio269, estranei alla raccolta di confronto, sono stati provati su copia con il runner Release. Il primo passa 14 variazioni su 14. Il secondo aggiunge Raccordo 18, si rigenera al nominale e passa 12 variazioni su 14. Con Estrusione 2 al +3% i bordi 58 e 75 si incrociano sulla faccia 15. Con Estrusione 6 al +3% si incrociano i bordi 99 e 101 sulla faccia 21. La causa geometrica del nuovo caso è ancora da isolare.

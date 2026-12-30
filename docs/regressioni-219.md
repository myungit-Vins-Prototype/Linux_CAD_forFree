# SurfaceModellingExample219 e controllo dei PRT del 30 dicembre 2026

Il riferimento di partenza è `47e7b15`. La prova riguarda la copia con SHA-256 `9c245711884cc92c0d42b65eec3e80af1306fd42ad2bb4b15163b1ae91b8670b`. Gli originali rimangono invariati.

> Questa è la prima campagna del 30 dicembre. Il [seguito sui riferimenti e sulle quote variate](varianti-prt.md) aggiorna la regola per gli omonimi, la diagnosi di Ciotola e i risultati sui 33 PRT.

## Le due differenze geometriche

1. Prima di Loft 11 il contatto fra un arco e il piano dello schizzo ha termine a 3π/2. Con termine costante 14,999999999999998 e ampiezza 15 l'arrotondamento di `trigRoots` azzera una coordinata di circa 8,55 × 10⁻¹⁷. La correzione di `2c08e97` è rimasta inalterata.
2. Cambia quale costruzione del raccordo riesce per prima. La costruzione per sezioni normali di Raccordo 25 introduce due transizioni fra il limite al vecchio vertice e la cucitura effettiva dei fianchi. Le transizioni lunghe 0,409221 mm coprono le quote 92,98726–93,39618 mm. In `fk_blend_surface.cpp`, su un piano con fianchi B-spline adiacenti distinti, si tenta prima la guida intrinseca. Resta disponibile la via ordinaria se la guida fallisce. Non si scartano facce o spigoli in base alla dimensione.
3. Il ripristino delle 31 facce da solo lascia ancora la giunzione mancante. L'atlante di Raccordo 27 compone anche superfici G1 lontane dall'appoggio richiesto. In `fk_blend.cpp`, se la composizione fonderebbe anche carte estranee, si prova prima il raccordo sulle carte originali. Se il tentativo fallisce resta disponibile il corpo composto.
4. Si ritrovano 31 facce dopo Raccordo 25, 62 dopo Svuota 1 e 66 dopo Raccordo 27. La giunzione di Schizzo 13 sul piano y = 0 va da (−55, 0, 15) a (−78,1053, 0, 82,5887). La ricostruzione delle 41 lavorazioni termina senza errori.

## Costo delle parallele e dell'orientamento

Per le reti da 4096 poli in su `fk_offset.cpp` prova l'approssimazione adattiva dopo i controlli sulla curvatura e sulla continuità delle normali. Restano i limiti delle celle e le 65 verifiche per ogni rifilo contro la rispettiva tolleranza. Un errore del fit o una verifica negativa ripristina la parallela esatta. La soglia è una scelta di costo, non un criterio di validità geometrica. Le reti piccole conservano il percorso esatto.

Il volume interno di Svuota viene riusato nel confronto con l'esterno. La stima di flusso con il controllo di cancellazione e il ricorso a `massProperties` per volumi quasi uguali o cavità esigue rimangono quelli di `fk_mass.cpp` e `fk_shell.cpp`. Il risparmio qui deriva dalla superficie che la quadratura valuta. Non si introduce un nuovo limite rigoroso all'errore del volume.

Su Spessore, `fk_open_offset.cpp` passa lo spessore alla cucitura. In `fk_sew.cpp` si può determinare il lato esterno partendo da un punto interno a un rifilo piano. La semiretta normale deve risultare libera rispetto a tutte le altre facce. Per i cilindri si limita la variazione della distanza radiale lungo il percorso. In caso di incertezza resta il calcolo del flusso. Il metodo vale sul guscio unico. Non si usano triangoli per calcolare il segno.

## Identità dello spigolo

`cad_topology_ref.cpp` segnala la perdita quando nessuno dei tratti omonimi contiene il punto. Il test di genealogia sposta una cava sopra il punto lasciando due segmenti dello stesso tipo. Verifica il rifiuto, la diagnosi nel grafo e il ripristino. Restano le regole per i nomi univoci e per l'estremo mobile di un ponte sul supporto univoco. `cad_datum.cpp` riporta il motivo della perdita.

Nei documenti storici alcuni punti in singola precisione non appartengono neppure al bordo corretto. Per E36 lo scarto è 0,105418 mm. Per Schizzo 11 le due proiezioni conservano 671 poli ciascuna, stessi nodi e pesi, con scarto massimo fra poli di 4,86 × 10⁻⁸ mm. In `cad_sketch_refs.cpp` il recupero richiede il proprietario persistente, nome, tipo, contesto, punto nel box, riproduzione univoca di **tutte** le entità proiettate e nuova risoluzione del punto interno sulla curva. La distanza minima da un altro bordo non entra nel criterio. La verifica di una proiezione conserva l'immagine sullo schizzo, non certifica l'intera forma tridimensionale.

Per le chiusure planari di una lamina estrusa in un solo verso, `cad_feature_build.cpp` verifica il profilo iniziale e il finale lungo la stessa generatrice. Nel 219 il punto a −8 mm si proietta sui due orli a 0 e −4 mm con scarto 4,41 × 10⁻⁹ mm. L'aggiornamento avviene sulla copia del riferimento impiegata per la costruzione.

## Cause dei tempi

- **Part23**. I controlli delle interferenze aggiunti dopo i raccordi e gli smussi assorbivano circa 2,23 s su 3,28 s nella prova strumentata. In `fk_body_check.cpp` le coppie sono esaminate in parallelo in lotti fino a 1024. Si conserva l'ordine della prima diagnosi e si applica la precisione del chiamante.
- **Cesto**. Spessore 1 passa da circa 10,4 a 3,0 s nella prova differenziale con il solo oggetto di massa storico. La suddivisione dei bordi proiettati presso nodi, estremi e contatti rende costosa la quadratura per orientare il guscio. La verifica della semiretta evita il lavoro in questo modello.
- **Hook**. Il differenziale si concentra nei raccordi 14 e 15 e nel Solido cucito 12. Nella sonda strumentata circa 0,99 s riguardano le interferenze. Una parte del costo rimane nei calcoli di flusso e nella diversa costruzione del raccordo. Le facce dopo Raccordo 15 sono 182 contro le 184 della prova storica. La variazione complessiva non è attribuibile con certezza a una sola modifica.
- **Shower Head**. Spessore 1 richiede l'orientamento di pareti con grandi reti NURBS. Il bordo anulare consente di evitare la quadratura. Il controllo di interferenza incide anche su Raccordo 12. I tempi storici di Spessore variano molto col carico della macchina.

## Procedura prima di ogni commit sul kernel

Ricostruire tutte le 33 copie e conservare un rapporto nuovo. Per le misure usare la stessa macchina, modalità, numero di processi e stato di carico. Il percorso `PRT_DIR` indica la cartella locale degli originali.

```sh
cmake --build forgecad-release --target forgecad_view_tests --parallel 10
python3 tools/audit_prt.py forgecad-release/forgecad_view_tests "$PRT_DIR" /tmp/prima.json --expect-count 33 --jobs 1 --skip-mass
# Dopo la modifica e la ricompilazione
python3 tools/audit_prt.py forgecad-release/forgecad_view_tests "$PRT_DIR" /tmp/dopo.json --expect-count 33 --jobs 1 --skip-mass --baseline /tmp/prima.json
```

Senza `--skip-mass` il controllo include anche le proprietà di massa come in precedenza. `build_ms` viene dal timer di costruzione della singola lavorazione prima della mesh. Non è serializzato nel PRT. Le lavorazioni parallele possono sovrapporsi e la somma non è il tempo trascorso. Si confrontano file con lo stesso hash, stessa modalità e lavorazioni con lo stesso indice e ID. Un aumento strettamente superiore al 20% genera un avviso, distinto dalle differenze geometriche. Un rapporto precedente senza tempi non costituisce una base temporale. Verificati soglia esatta, un nanosecondo sopra soglia, tempi piccoli, mancanti, decrescenti e base nulla. Verificato anche il rifiuto di un conteggio errato.

## Verifiche Linux Release

Due passaggi per versione in ordine A, B, B, A con A = `47e7b15`, B = modifiche locali. Secondi medi di caricamento nel viewport offscreen con cache geometriche disattivate. Il timer inizia dopo la lettura del file. Una sola prova CAD di questa serie alla volta, senza fissare l'affinità dei core. Durante parte della serie era attiva anche la generazione della mappa. I tempi della campagna parallela dei 33 PRT non sono usati per questa tabella.

| Modello | Prima (s) | Dopo (s) | Variazione |
|---|---:|---:|---:|
| Part23 | 3,29 | 2,01 | -39,0% |
| Cesto | 10,21 | 2,12 | -79,2% |
| Hook | 12,38 | 12,30 | -0,6% |
| Shower Head | 8,08 | 2,86 | -64,6% |

In una seconda serie su Hook, dopo la generazione della mappa, le medie sono 11,91 s prima e 10,95 s dopo. Il tempo dei raccordi cala, il recupero sul totale è modesto. Part23 e Hook restano sopra i tempi indicati per il 25 dicembre.

**219 senza cache**. Totali di 26,46 e 26,39 s, di cui 9,60 e 9,71 s per Svuota 1. Nella controprova con i due soli moduli dei raccordi di `47e7b15` e il nuovo controllo dei riferimenti si ottengono 33, 66 e 67 facce e 13 errori. Il primo dichiara esplicitamente perso E36 nello schizzo 13. Nessuna sostituzione con E28. Ripristinando i due moduli corretti si torna a 0 errori.

**33 PRT su copie verificate per hash**, 1.292 lavorazioni con tempo registrato, 28 modelli senza errori. L'audit ha usato tre processi, la funzione di prova di `document_rebuild_audit.h` con un ingresso dedicato collegato agli oggetti Release e `--skip-mass`. Sul Cesto il runner CMake completo dà lo stesso rapporto salvo i tempi. Nessun confronto di massa sull'intero insieme. I 57 errori includono le dipendenze in cascata.

| File | Errori | Prima lavorazione con errore |
|---|---:|---|
| Ciotola | 47 | Schizzo 3D 1 |
| girante | 5 | Raccordo 6 |
| Bottle | 3 | Raccordo 31 |
| Onion | 1 | Raccordo 25 |
| Esercizio269 | 1 | Raccordo 17 |

La prima anomalia di ciascun modello era già riproducibile prima delle correzioni del kernel. **Ciotola passa da 43 a 47**. Il punto salvato su Offset 37 ha raggio 47,5 mm e l'orlo disponibile 47 mm. Il riferimento resta perso, con errore su Superficie planare 1 e tre dipendenze. Non si sposta il collegamento e non si modifica il documento.

App e runner compilati, 15 CTest superati. 200 test kernel distinti superati, fra cui 46 pose, 22 offset aperti, 71 raccordi, 29 test filtrati per Shell, 23 per Mass, 7 per Intersect, `DraftFreeformParallel` e `DraftPythagoreanWall`. Verifiche Linux, senza prova interattiva o su altri sistemi. Mappa rigenerata e verificata, 1.042 file e 15.836 relazioni. I rapporti locali sono in `forgecad-release/verifica-219-30/`.

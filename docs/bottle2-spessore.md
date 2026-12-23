# Bottle2 · parete da 1 mm verso l’interno

## Lavoro precedente sui raccordi

23/12 [Bottle2](raccordo-fascia-tangente.md) R5 dopo R3. Invertire R3/R5 fallisce. fk_blend_band e blend_surface superano il loft sulla fascia G1 della lamina, un ingresso e una uscita per fianco. E1 con E0 18 facce, 15CT. E1+E6 fallivano insieme. fk_blend separa componenti e compone storie. Su copia entrambi gli ordini 20 facce valide, mesh, Undo/Redo, riapertura senza cache OK, 33.955 sezioni R5 scarto ≤1,04e-9 mm. Release Linux app e runner aggiornati. 46/46 CTest inclusi BlendDisjointBandAndCap e 638/638 kernel. Indice, generate_architecture e mappa 979/14646, chiamate e diff OK.

## Offset e svuotamento

Il fit delle curve UV non convergeva sui nodi tripli delle fasce di raccordo. In fk_offset.cpp e fk_offset_support.h l’offset con giunzioni prova sezioni circolari concentriche e verifica per campata il verso e lo scarto sulla superficie. In fk_shell.cpp la composizione dei gusci con apertura planare è disponibile anche per bordi precisi.

La costruzione riguarda fasce razionali cubiche in U e quadratiche in V con un arco trasversale. Il centro si ricava dalla corda e dalla saetta. A estremi e terzi di ciascuna campata longitudinale si cambia il raggio con segno determinato dalla normale. Si interpolano in coordinate omogenee le sezioni così ottenute. Il candidato deve conservare il verso e soddisfare la tolleranza anche riproiettando localmente il punto a distanza normale. Le verifiche includono entrambi i lati dei nodi. Sono campionate e non costituiscono una prova continua. Restano i controlli di curvatura, regolarità e validità del corpo. In assenza di riconoscimento si usa il fit generale.

Le curve UV si ricavano sul nuovo supporto, con un secondo tentativo alle discontinuità di derivata del bordo se il raffinamento si esaurisce. La distanza e le tolleranze restano quelle richieste dal chiamante. Il guscio annidato usa la provenienza delle facce e verifica contenimento, volume e chiusura prima di accettare il risultato. Resta disponibile la sottrazione booleana.

## Prove su copie del 23 dicembre 2026

Build Linux Release, kernel e applicazione Qt offscreen. Il file originale resta invariato. Il primo salvataggio arrivava a Solido cucito 19, ottenuto chiudendo Raccordo 17 con Superficie planare 1. Svuota rimuovendo F26 e Spessore sulla superficie aperta prima della chiusura fallivano durante il fit. Dopo la correzione entrambi i risultati hanno 53 facce e 106 spigoli. Svuota verificato anche dal viewport.

Il secondo salvataggio arriva a Raccordo 19 sul collo. Lo spessore di 1 mm si orienta verso l’interno con **Tutta la superficie**, **Normale della superficie**, **Nel verso della direzione**. In alternativa si cuciono Raccordo 19 e Superficie planare 1 in solido, poi si seleziona per Svuota il disco superiore F28 a quota 160 mm.

| Operazione dopo Raccordo 19 | Facce | Spigoli | Scarto massimo campionato da 1 mm |
| --- | ---: | ---: | ---: |
| Spessore 20 | 58 | 120 | 0,00000318 mm |
| Solido cucito 20 e Svuota 21 | 57 | 116 | 0,000000045 mm |

Una misura per ognuna delle 28 facce esterne, dal punto interno alla faccia lungo la normale entrante fino alla prima intersezione della B-rep, escluso il bordo di chiusura. Le due operazioni hanno discretizzazioni parametriche diverse della parete e del bordo superiore. Entrambe danno un solido con un guscio, zero bordi liberi, controlli del corpo e tassellazione senza errori. Fondo da quota 0 a 1 mm, spalla da 149 a 150 mm, collo aperto con raggi 24 e 25 mm. Classificazione di punti nel materiale e nel vuoto, annulla e ripristina, salvataggio e ricostruzione senza cache verificati dal viewport. Nessuna prova interattiva di rendering. Il ricalcolo può richiedere decine di secondi.

Nel successivo salvataggio dell’utente è presente **Spessore 1** su Raccordo 19. Il corpo ricostruito dal file è identico, byte per byte nella serializzazione B-rep del kernel, al risultato di Spessore 20. La via diretta dopo il raccordo sul collo usa già il percorso per superfici lisce e funziona anche nella build precedente. La correzione riguarda la superficie prima di quel raccordo e il percorso di Svuota con chiusura superiore.

La regressione in memoria OffsetCircularSectionsAcrossTripleKnot usa una fascia a quarto di cerchio R3 con un nodo triplo e una piccola perturbazione della tangente. Verifica gli offset di entrambi i segni e il rifiuto di collasso, superamento del raggio, coniche non circolari e normali disallineate.

Build Release Linux di forgecad e runner aggiornati. CTest con filtro su shell, thicken, offset, blend_cavity_tests e forgekernel_tests superato su 14 eseguibili o gruppi, inclusi 638/638 casi del runner generale. Mappa verificata su 979 file e 14648 relazioni, incluse le chiamate in ingresso e in uscita dai blocchi interessati. Nessun errore di analisi.

## Tempi della cucitura di Spessore 1

Sulla lamina dopo Raccordo 19 la prima misura del kernel richiedeva 31,318 s, di cui 29,267 s per stabilire il verso. L’assemblaggio era già sotto il secondo. Il costo principale era l’integrale di volume su tutte le facce, incluse le reti NURBS lunghe dei raccordi. Nella cucitura finale di Spessore serve soltanto il segno del volume per orientare il guscio.

### Scelta del metodo

Per lo spessore lungo la normale, fk_thicken comunica la distanza fra i due strati alla cucitura tramite fk_sew_volume.h. fk_sew conserva l’assemblaggio, la verifica di chiusura e la genealogia. Su un guscio unico cerca due facce piane con un contorno ciascuna e normali opposte, separate dallo spessore richiesto. Per una faccia candidata proietta sul piano il centro del box e richiede che sia interno al contorno. Controlla che la semiretta normale intersechi la seconda faccia al suo interno e che nessun’altra faccia possa incontrarla, dalla prima faccia fino all’infinito. Per ogni altra faccia usa il box conservativo nel riferimento della semiretta e, se necessario, i box dei poli delle singole pezze Bézier. Una volta esclusi altri attraversamenti, il lato della seconda faccia rivolto all’infinito è esterno. Basta questo dato per orientare il guscio già coerente.

La prova considera le tolleranze di bordo e delle curve UV, con margine per l’arrotondamento dei box. Scarta le pareti di spessore fino a quattro volte il margine geometrico, prova al massimo otto piani di partenza e limita la ricerca aggiuntiva sulle reti a 300.000 poli. Se la prova non basta, si calcola il volume orientato come prima. Stesso metodo precedente per gusci multipli, spessore direzionale, cucitura generica e cavità di Svuota. Nessuna modifica alle proprietà di massa, alle tolleranze del modello o al formato del file.

### Controlli

In kernel/tests/test_sew_pcurve_validation.cpp il caso thickening_orientation confronta la B-rep serializzata con la cucitura generale e controlla la provenienza delle facce. Copre scatole orientate nei due versi, un prisma a U che ostacola il passaggio, una parete con foro centrale e una scatola obliqua. Sul modello è stato ripetuto il controllo lungo le normali di 28 facce a 1 mm, con scarto massimo 0,00000318 mm e corpo binario identico al precedente, 58 facce e 120 spigoli.

### Confronto in ForgeCAD

Linux Release, Qt offscreen, copia del salvataggio contenente Spessore 1 da 1 mm dopo Raccordo 19. Tre processi per versione, ordine prima, prima, dopo, prima, dopo, dopo. Nessuna compilazione o rigenerazione della mappa durante la misura. Il tempo del comando è la costruzione del corpo 19, quello del documento è `open_seconds` e include anche la storia e la mesh visibile, senza il primo fotogramma interattivo.

| Fase | Prima, secondi | Dopo, secondi | Mediana prima | Mediana dopo |
|---|---|---|---:|---:|
| Verso del guscio | 22,000 · 20,142 · 23,004 | 0,065 · 0,066 · 0,064 | 22,000 | 0,065 |
| Cucitura finale | 22,503 · 20,706 · 23,479 | 0,661 · 0,558 · 0,612 | 22,503 | 0,612 |
| Spessore 1 | 23,812 · 21,889 · 24,703 | 1,833 · 1,816 · 1,806 | 23,812 | 1,816 |
| Documento completo | 28,486 · 26,439 · 29,170 | 6,416 · 6,242 · 6,209 | 28,486 | 6,242 |

Le durate sono incluse una nell’altra. La mediana di Spessore 1 si riduce del 92,4% e quella della cucitura del 97,3%. Il valore iniziale di 31,318 s era una misura isolata del kernel. Il confronto usa la stessa procedura su entrambe le versioni. Il costo principale rimasto in Spessore è la superficie a distanza, 1,152 s in mediana. Le impronte delle 20 B-rep e della mesh visibile da 205.176 triangoli sono identiche in tutte e sei le prove. Nel kernel sono risultati identici anche i corpi serializzati a 0,8 e 1,5 mm verso l’interno, 1 mm verso l’esterno e 1 mm simmetrico. Questi quattro confronti sono di geometria e non rientrano nella misura dei tempi.

Per ripetere una prova su una copia con la stessa storia usare il runner della build corrispondente.

```sh
export QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion
export FORGECAD_PROFILE=1 FK_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$COPIA" --rebuild
```

Build Linux Release aggiornata. Passati 16/16 gruppi CTest, inclusi 638/638 casi del kernel e 218/218 della cucitura. Verificati la mappa architetturale con 979 file e 14.655 relazioni, i collegamenti in ingresso e in uscita e il confronto con l’originale intatto. Le prestazioni su Windows e macOS restano da misurare.

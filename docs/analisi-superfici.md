# Analisi della forma durante la costruzione

31 dicembre 2026 · Primo intervento del [percorso verso le superfici di Classe A](roadmap.md#superfici-di-classe-a).

## Uso in anteprima

1. Crea o modifica un Loft o uno Sweep, solido o superficie. Nel pannello, accanto a **Parametri**, apri **Analisi**. Gli stessi controlli sono disponibili in **Superficie di riempimento** e **Superficie tra curve**.
2. Attiva **Zebra** e, se vuoi ruotare le strisce automaticamente, **Anima riflessi**. Regola direzione e densità delle strisce. Ruota la vista per seguire i riflessi da una faccia all'altra. Uno scatto, un angolo o una variazione brusca della spaziatura indicano dove approfondire la verifica.
3. Per seguire le direzioni principali, seleziona **Linee di curvatura**. Le due famiglie sono ciano e magenta. Per leggere invece l'andamento della curvatura normale lungo le isoparametriche, scegli **Pettini U/V**. La lunghezza dei denti è proporzionale alla curvatura. La scala manuale in mm² permette di confrontare due forme alla stessa scala.
4. Regola la densità delle linee. **Mostra anche le linee nascoste** permette di vedere oltre la superficie. La zebra è indipendente dalla scelta delle linee. Torna a **Parametri** e modifica sezioni e guide mantenendo attiva la vista scelta.
5. **Disattiva analisi** ripristina la visualizzazione dell'anteprima. Conferma o Annulla chiudono anche l'ispezione. Ogni pannello parte con l'analisi spenta.

La scheda è condivisa anche da Rigata, Planare, Cucitura, Spessore, Offset, Estensione, strumenti di rete e modifica dei poli, Taglia/Dividi, Estrusione e Rivoluzione. La disponibilità del risultato segue quella della normale anteprima del comando. Nelle anteprime con più risultati le strisce si applicano anche alle visualizzazioni aggiuntive, le linee sono calcolate sul corpo principale. Una modifica locale limita le linee alle facce del risultato visualizzato.

Puoi anche [confrontare due sezioni alla stessa quota e scala](ondulazioni.md) e visualizzare **Giunzioni tra facce** in costruzione. Nel comando di analisi del corpo è disponibile il controllo facoltativo della variazione di curvatura trasversale sui giunti entro soglia G2.

## Lettura delle giunzioni

Sul corpo costruito apri l'analisi della forma e scegli **Giunzioni — semaforo**. Puoi restringere la verifica a una faccia. Il rapporto distingue gli spigoli condivisi E e i tratti interni delle superfici B-spline F con il valore del nodo U o V. Per confrontare due superfici distinte occorre una giunzione topologica nello stesso corpo.

| Misura | Significato | Segnalazione |
| --- | --- | --- |
| G0 in mm | Distanza tra i punti ricavati dalle due curve di rifilo allo stesso parametro dello spigolo | Rosso oltre 0,00001 mm |
| G1 in gradi | Angolo tra le normali, dopo averne allineato il verso | Rosso oltre la soglia del pannello |
| G2 in mm⁻¹ | Norma di Frobenius della differenza dei tensori di curvatura nello stesso sistema di riferimento | Arancio oltre soglia se G0 e G1 rientrano |

Il verde indica che i campioni valutati rientrano nelle soglie. Il grigio identifica un bordo libero o una verifica incompleta senza difetto accertato. Un superamento misurato resta visibile anche se parte del tratto è incerta. In questo caso il rapporto aggiunge «verifica incompleta». Le coordinate individuano il massimo campionato della prima condizione superata in ordine G0, G1, G2. Gli altri massimi possono trovarsi altrove. Dove manca una normale regolare si può comunque misurare G0.

Il campionamento conserva la griglia precedente, aggiunge gli estremi, intercetta i nodi delle curve e degli appoggi, valuta i limiti laterali e suddivide i tratti dove la deviazione varia rapidamente. Sulle B-spline controlla anche i nodi interni per cui grado meno molteplicità è inferiore a due. Le intersezioni con le curve di rifilo e la classificazione UV del kernel delimitano i tratti interni da misurare. Una linea coincidente con il contorno non costituisce una giunzione interna. Ogni tratto ha un limite di 32.768 valutazioni. L'esaurimento del limite viene segnalato.

**Sono massimi campionati.** Possono rimanere picchi tra due valutazioni. La qualità estetica richiede anche il controllo dei riflessi e delle ondulazioni all'interno delle facce. Questo intervento aiuta a individuare e localizzare i difetti. Per correggere i giunti tra bordi naturali NURBS compatibili è disponibile [Match Surface](match-surface.md).

## Implementazione

- `forgeCad2026_dialogs_inspection.cpp` costruisce la scheda condivisa. I pannelli di superfici, strumenti, solidi e rifilo la collegano all'anteprima.
- `forgeCad2026_viewport_preview.cpp` pianifica le linee in un thread di lavoro dopo 65 ms dall'ultima modifica, annulla le richieste superate e scarta i risultati della generazione precedente. Cambiare direzione e densità della zebra riusa la forma già calcolata. La verifica numerica completa si avvia a parte.
- `cad_principal_lines.cpp` diagonalizza la forma di curvatura in una base tangente ortonormale e integra le due direzioni sulla superficie con il metodo del punto medio. Si arresta ai rifili e dove le direzioni sono indistinguibili, per esempio su piani e sfere. La mesh limita il disegno nei contorni e nei fori con precisione grafica. Le derivate provengono dal supporto geometrico. `cad_shape_analysis.cpp` fornisce i pettini.
- `forgeCad2026_viewport_render.cpp`, `forgeCad2026_viewport_frame.cpp` e `forgeCad2026_scene_renderer.cpp` gestiscono zebra e linee in OpenGL e bgfx, con compensazione della profondità per i tratti sulla superficie.
- `cad_joint_analysis.cpp` effettua le misure sulla B-rep. `cad_shape_analysis_internal.h` condivide il filtro della faccia. `forgeCad2026_dialogs_analysis.cpp` spiega il semaforo. I nuovi moduli sono registrati in CMake. Nessuna modifica al kernel, alle tolleranze geometriche o al formato dei PRT.

## Verifiche Linux Release

- `tests/test_shape_analysis.cpp` controlla su cilindro le direzioni assiale e circonferenziale, su una quadratica obliqua le diagonali, su un foro il ritaglio anche con punti iniziali sul bordo. Verifica piani, sfere, filtri di faccia e giunti su superfici B-spline.
- La [sonda di regressione](roadmap.md#superfici-di-classe-a) rileva e localizza ora entrambi i salti di 0,020 mm⁻¹ a x = 32 e 33 mm con spigolo rettilineo senza nodi. La coppia piana resta regolare. Una singola faccia con nodo C1 mostra il salto atteso di 2 mm⁻¹. Un foro lascia due soli tratti con estremi corretti. Un rifilo mancante impedisce di dichiarare regolare il giunto.
- `tests/test_viewport.cpp` controlla i pannelli, l'aggiornamento delle linee, il riuso dell'anteprima, la visibilità e la chiusura. Applicazione e runner ricompilati. Superati 25 CTest mirati e la prova grafica `--shape-analysis --gl`. Verifiche guidate in sessione Wayland virtuale su un Loft solido in OpenGL e un Loft di superficie in Vulkan con quattro sezioni circolari in memoria.
- Restano da verificare mouse fisico, macOS e Windows. Questa sessione non ripete la campagna completa dei PRT con variazioni di quota o lo scambio STEP.

## Prove su Hook e Bottle

Ho usato le B-rep già ricostruite di [Loft 3 di Hook e Offset 18 di Bottle](interferenze-offset-collettore.md), senza scrivere sui documenti originali. Le prove usano i valori iniziali del pannello, 0,1° per G1 e 0,001 mm⁻¹ per G2. Sono soglie di indagine, da adattare alla zona visibile e all'intento del progetto.

| Corpo intermedio | Bordi liberi | Giunti oltre G1 | Picco G1 | Tratti interni oltre G2 | Picco G2 interno |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hook, 7 facce | 14 | 6 su 7 | 1,569° | 24 su 198 | 0,05413 mm⁻¹ |
| Bottle, 8 facce | 16 | 8 su 8 | 0,300° | 81 su 3.852 | 0,04082 mm⁻¹ |

I tratti sono suddivisioni delle superfici. Più segnalazioni possono appartenere a una sola zona del pezzo. Questi risultati non contano gli errori di ricostruzione e non stabiliscono se una discontinuità sia voluta. Su Hook il massimo G1 è su E3, il massimo G2 interno su F5 a V ≈ 0,700908. Su Bottle la verifica di E17 è parziale. Tra due parametri consecutivi non esiste un valore intermedio rappresentabile in doppia precisione. Resta misurato un salto di circa 0,300° altrove sullo stesso bordo. Il massimo G2 interno è su F4 a V ≈ 0,999236.

### Costo del calcolo

Mediana di tre esecuzioni per corpo in ordine alternato. La sonda Linux Release ha letto la B-rep prima di avviare il cronometro. Ha richiesto una densità di 5 per famiglia. I tempi comprendono l'estrazione delle linee o il calcolo del rapporto. Restano esclusi l'attesa di 65 ms, la rigenerazione della lavorazione e il disegno a video. Il rapporto delle giunzioni è risultato identico a ogni esecuzione.

| Corpo | Linee principali | Pettini U/V | Giunzioni, comando separato |
| --- | ---: | ---: | ---: |
| Hook, Loft 3 | 609 ms | 518 ms | 2.158 ms |
| Bottle, Offset 18 | 130 ms | 118 ms | 4.013 ms |

La zebra riusa il disegno dell'anteprima. Non è stato misurato il costo per fotogramma. Su Hook l'aggiornamento delle linee può restare visibilmente in ritardo rispetto alla modifica della geometria.

I rapporti locali e le schermate della prova si trovano nella build, in `forgecad-release/verifica-superfici-31/`.

# SolidCraft e ForgeCAD, dai comandi al risultato geometrico

27 dicembre 2026 · Analisi mirata del codice e prove in memoria su Linux

**Misurato.** Su una parete già inclinata di 30°, una seconda richiesta di 5° produce 35° in SolidCore e 5° in ForgeCAD. Su un fianco con raccordo R1, la selezione che conserva la tangenza è diversa. L’angolo fra le normali al bordo permette di distinguere due risultati che superano entrambi i rispettivi controlli di validità.

## Come leggere le prove

- **Misurato** indica le esecuzioni svolte per questo confronto. Le prove invocano direttamente i kernel. Nessun file CAD è stato creato o modificato.
- **Codice verificato** indica un comportamento individuato nel ramo di sorgente collegato. La lettura non equivale a un test dell'interfaccia.
- **Dato dedotto** indica un calcolo geometrico indipendente o una mia interpretazione. Le proposte sono esplicitamente distinte.
- **Non verificato** indica un limite delle prove. Le verifiche di altri rapporti non entrano nei risultati misurati qui.

**Revisioni verificate.** [SolidCraft bf770072](https://github.com/tangency-labs/solidcraft/tree/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a) comprende il codice SolidCore usato per la prova Rust. [ForgeCAD 2d824f66](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/tree/2d824f66ac1ff608687fc12c496656489f0b6839) è la base della prova C++. La colonna «Forge locale» comprende le modifiche concorrenti a `fk_draft.cpp` e `fk_offset.cpp` identificate in appendice. Nessun sorgente dell'applicazione è stato cambiato da questa analisi.

## Risultati delle prove

**Misurato.** Blocco 20 × 10 × 5 mm con vertice minimo all'origine. Piano neutro Z = 0, estrazione +Z, fianco iniziale X = 20. Ogni gruppo riparte da un blocco nuovo. R1 interessa lo spigolo parallelo a Y passante per (20, 5, 5). I volumi sono in mm³, arrotondati a sei decimali.

| Operazione | SolidCore | Forge base | Forge locale |
|---|---:|---:|---:|
| Blocco iniziale | 1.000,000000 | 1.000,000000 | 1.000,000000 |
| Apertura superiore, svuotamento interno 1 mm | 424,000000 | 424,000000 | 424,000000 |
| Sottrazione passante 4 × 4 mm | 920,000000 | 920,000000 | 920,000000 |
| Sformo singolo 30° | 927,831216 | 927,831216 | 927,831216 |
| Sullo stesso fianco, altro sformo di 5° | 912,474058 | 989,063917 | 989,063917 |
| Angolo finale della parete | **35°** | **5°** | **5°** |
| R1 da solo | 997,853982 | 997,853982 | 997,853982 |
| R1 poi 5°, selezionato solo il piano | 987,318255 | 992,466749 | 992,466749 |
| Angolo fra le normali al bordo laterale | **1,20 × 10⁻¹³°** | **49,641230°** | **49,641230°** |
| R1 poi 5°, selezionati piano e cilindro | Rifiutato | Rifiutato | 987,318255 |
| Angolo fra le normali con entrambi selezionati | — | — | **4,77 × 10⁻¹⁵°** |

**Misurato.** Tre esecuzioni finali di ciascuna sonda hanno prodotto la stessa uscita testuale per quella sonda. Il test originale Rust [a_side_that_already_leans_turns_by_the_draft_angle_more](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-offset/src/offset/draft.rs#L1261-L1287) è passato, con altri 613 test esclusi dal filtro. Le chiamate che hanno restituito corpi nelle prove hanno superato `checkBody({true,true,true})` oppure `check(CheckLevel::All)`. I due controlli hanno implementazioni diverse. I rifiuti riguardano il cilindro selezionato espressamente con asse trasversale al tiro.

**Misurato.** Con il piano selezionato da solo, ForgeCAD mantiene il cilindro centrato in X = 19, Z = 4, con raggio 1. Il bordo laterale passa per X = 19,711520589 e Z = 3,297334752. In SolidCore il record restituito dopo lo sformo riporta un cono con semiangolo 0 e raggio all'origine 1,0000000000000007. L'asse passa per X = 18,646225508 e Z = 4. In Forge locale con entrambe le facce selezionate il supporto è un cilindro di raggio 1 con le stesse coordinate d'asse alle cifre indicate. Le normali sono state confrontate su un punto per giunzione. Il controllo non certifica l'intera estensione della superficie.

### Controllo indipendente dei volumi

**Dato dedotto dalle dimensioni.** Per il blocco svuotato il volume atteso è 1.000 − 18 × 8 × 4. Per il taglio passante è 1.000 − 4 × 4 × 5. Per R1 è 1.000 − 10(1 − π/4). Per un singolo fianco a inclinazione finale θ è 1.000 − 125 tan θ. In quest'ultima formula uso l'angolo finale proprio di ciascuna operazione.

**Dato dedotto dalla sezione XZ.** Con R1 tangente alle due pareti e θ = 5°, pongo α = 90° − θ. Al volume già sformato sottraggo 10[tan(α/2) − α/2], con α in radianti nella formula. Ottengo 987,318254640061 mm³. Con il cilindro fermo integro invece la retta x = 20 − z tan θ fino all'intersezione inferiore con il cerchio e poi x = 19 + √(1 − (z − 4)²) fino a z = 5. Moltiplico l'area per 10. Ottengo 992,466749433770 mm³.

**Misurato rispetto ai riferimenti dedotti.** In entrambe le prove Forge con il solo piano dopo R1 il volume è inferiore al secondo riferimento di **2,55 × 10⁻⁷ mm³**. Ho riscontrato lo stesso riferimento con integrazione numerica di Simpson. Questa differenza supera la soglia diagnostica di 10⁻⁹ mm³ scelta per il confronto e mantenuta nei calcoli. Per gli altri risultati con volume lo scarto assoluto è inferiore a 10⁻⁹ mm³. La soglia è interna a questa verifica. Nessuna tolleranza del kernel è stata modificata.

**Non verificato.** Non ho isolato la causa del piccolo scarto volumetrico. Lo scarto rispetto alla sezione ideale e la perdita di tangenza misurata sono due osservazioni distinte.

## Valutazione per ForgeCAD

**Dato dedotto, giudizio tecnico.** Per progettare uno stampo in cui il raggio deve rimanere tangente, nel caso provato preferisco la selezione del solo piano di SolidCore. Forge locale consente di ottenere le stesse misure selezionando anche il cilindro e lascia disponibile il rifilo con cilindro fermo. Lo sformo assoluto di ForgeCAD è utile quando il progettista specifica l'angolo finale. Lo sformo incrementale di SolidCore è utile quando specifica una variazione. I risultati non stabiliscono quale kernel sia più robusto in generale.

**Proposte, nessuna implementata.**

1. Indicare nel pannello se l'angolo è finale o aggiuntivo. Su una parete inclinata mostrare inclinazione iniziale e prevista. Conservare la semantica dei documenti già salvati.
2. Rendere esplicita la scelta di mantenere il raccordo tangente. In anteprima evidenziare i contatti che cambiano e verificare lo scarto fra normali sul bordo, oltre alla validità del corpo.
3. Trasformare i casi misurati in regressioni su angolo finale, bordo, raggio e volume, includendo il caso di selezione doppia. Per la diagnostica valutare un registro dei tentativi sul modello di `attempts`.

## Percorsi verificati nei sorgenti

**Codice verificato.** I paragrafi di questa sezione descrivono i rami letti nelle revisioni indicate. Ho separato le misure nella tabella iniziale. Il nome di una funzione o la presenza di un test non provano che tutti i casi geometrici riescano.

### 1. Dal comando alla geometria

**SolidCraft.** `Session::execute` risolve eventuali plugin, cerca il comando e chiama il percorso registrato. Qui controlla se la sessione è provvisoria e se ci sono modifiche da valutare. Per `solid.draft` il gestore legge le facce, valuta l'espressione dell'angolo, risolve il piano e salva direzione e modalità tangente. La valutazione del documento distingue sformo tangente, normale e per linea di divisione. Il backend predefinito è SolidCore. L'adattatore invia sformo e svuotamento a `polyhedron`, raccordi a `blend` e booleane a `ops`. La presenza del router non stabilisce quali backend siano disponibili in ogni pacchetto distribuito.

[lib.rs L6556–6592](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/engine/src/lib.rs#L6556-L6592) · [features.rs L9907–9940](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/engine/src/cmd/features.rs#L9907-L9940) · [eval.rs L40759–40781](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/eval.rs#L40759-L40781) · [Cargo.toml L18–42](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/kernel/Cargo.toml#L18-L42) · [modelling.rs L59–121](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/kernel-solidcore/src/backend/modelling.rs#L59-L121)

**ForgeCAD.** Nel pannello Sformo la selezione puntuale aggiunge o rimuove un riferimento in `offsetFaces`. «Tutti i fianchi» chiama invece `draftSideFaces`. Il costruttore della lavorazione risolve il piano e passa la sua normale, eventualmente invertita, a `forgeDraft`. L'adattatore risolve ogni faccia, elimina i duplicati, converte i gradi in radianti e consegna al kernel gli identificatori. Il risultato comprende la storia topologica. Il percorso esaminato espone l'inversione della normale. In SolidCraft il parametro `pull` può essere indicato separatamente dal piano.

[forgeCad2026_dialogs_solids.cpp L2440–2509](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/forgeCad2026_dialogs_solids.cpp#L2440-L2509) · [cad_feature_build.cpp L389–404](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_feature_build.cpp#L389-L404) · [cad_forge.cpp L1317–1334](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_forge.cpp#L1317-L1334) · [offset_backend.rs L985–1004](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/kernel-solidcore/src/offset_backend.rs#L985-L1004)

### 2. Sformo di piani e raccordi

**SolidCore.** `plane_draft` determina la cerniera fra piano della faccia e piano neutro. Calcola l'inclinazione propria `own`, pone `target = own + angle` e verifica che la rotazione sia compatibile con la cerniera. Tra i rifiuti distinti compaiono `LeanPastSquare` e `AngleBeyondHinge`. La costruzione di più superfici controlla prima le pareti che si chiudono. Il percorso `draft_with` prepara i rifili UV, separa eventuali porzioni estranee alla selezione e passa le superfici a `move_draft_onto`. Per alcune tasche è previsto un secondo tentativo con ripristino dello stato. Il codice distingue anche il taglio di una parete da un fallimento nel seguire i raccordi.

[definition.rs L307–423](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-kernel/src/offset/draft/definition.rs#L307-L423) · [draft.rs L480–511](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-offset/src/offset/draft.rs#L480-L511) · [draft.rs L600–629](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-offset/src/offset/draft.rs#L600-L629) · [offset.rs L2502–2599](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-ops/src/offset.rs#L2502-L2599) · [offset_faces.rs L6448–6530](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-offset/src/offset/offset_faces.rs#L6448-L6530)

**ForgeCAD alla revisione fissata.** `draftConnected` controlla la selezione e l'angolo, poi esamina percorsi dedicati a simmetria assiale, contatti, profili e corpi concavi. Per i piani del ramo poliedrico, data la normale uscente n e il tiro unitario p, costruisce il versore trasversale t normalizzando n − p(n·p). La nuova normale è t cos θ + p sin θ. Il codice specifica che θ è assoluto. Nei solidi misti il ramo di sostituzione dei supporti controlla il parallelismo dell'asse del cilindro selezionato al tiro, poi rifila, cuce e controlla le facce. L'ingresso pubblico gestisce anche pose rigide e risultati con più gusci.

[fk_draft.cpp L99–192](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_draft.cpp#L99-L192) · [fk_draft.cpp L193–263](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_draft.cpp#L193-L263) · [fk_draft.cpp L264–295](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_draft.cpp#L264-L295) · [fk_draft.cpp L376–416](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_draft.cpp#L376-L416)

**ForgeCAD locale, variante distinta.** In [fk_draft.cpp](../kernel/fk_draft.cpp) la raccolta dei raccordi trasversali è interna al controllo `chosen.count(f.index)`. Per il cilindro selezionato `draftedRound` richiede due piani tangenti, almeno uno dei quali sostituito. Interseca i piani traslati del raggio con segno e ricrea l'asse. La variante comprende anche modifiche al rifilo in [fk_offset.cpp](../kernel/fk_offset.cpp). Questi due file erano già in lavorazione. La sonda li ha compilati a parte. Le [prove locali del progetto](sformo-verifiche.md) restano distinte dalle prove eseguite qui.

### 3. Raccordi, selezione e raggio richiesto

**SolidCraft.** Il gestore interpreta raggi per spigolo e una legge variabile con punti intermedi. Per `fit`, l'assenza del parametro seleziona `Exact`. I modi espliciti `Reduce` e `Taper` hanno rami separati. In caso di determinati errori, il primo può cercare raggi per gruppo e restituire quelli ridotti, il secondo costruire un raccordo rastremato. Nel ramo esatto con più spigoli esiste un tentativo per coppie di rialzi. L'adattatore prova anche gruppi isolati in successione su specifiche categorie di errore. Le prove qui eseguite usano direttamente `Blend::Round`, senza questi automatismi del documento.

[features.rs L4633–4705](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/engine/src/cmd/features.rs#L4633-L4705) · [features.rs L4742–4753](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/engine/src/cmd/features.rs#L4742-L4753) · [eval.rs L1543–1592](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/eval.rs#L1543-L1592) · [blend.rs L361–428](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/kernel-solidcore/src/blend.rs#L361-L428) · [blend.rs L269–283](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-ops/src/blend.rs#L269-L283)

**ForgeCAD.** `forgeBlend` riespande il contorno di una faccia durante la rigenerazione e rimuove le giunzioni lisce in quel ramo. Per la legge variabile risolve i riferimenti per percorso, conserva verso e interpolazione e chiama `blendProfileEdges`. Per il raccordo circolare ordinario chiama `blendEdges` con il valore richiesto. Per più gruppi, il kernel prova la costruzione separata e, su `domain_error`, può ripartire dall'ingresso con il calcolo simultaneo. Sono presenti percorsi polari, convessi, di giunzione e per catene su superfici. Il filtro `smoothBlendEdge` confronta le normali al 20%, 50% e 80% del parametro del bordo, con soglia sul prodotto scalare. Questi sono tre campioni identificabili nel codice.

[cad_feature_build.cpp L671–686](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_feature_build.cpp#L671-L686) · [cad_forge.cpp L615–670](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_forge.cpp#L615-L670) · [fk_blend.cpp L990–1020](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_blend.cpp#L990-L1020) · [fk_blend.cpp L1022–1113](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_blend.cpp#L1022-L1113) · [fk_blend.cpp L1133–1179](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_blend.cpp#L1133-L1179)

### 4. Svuotamento e operazioni booleane

**SolidCraft.** L'adattatore dello svuotamento individua le aperture e presenta uno spessore positivo dell'applicazione come offset negativo. Il singolo tentativo è racchiuso nel controllo `EachStep`. Due percorsi ulteriori, `ClosingHairs` e `TouchingWalls`, hanno condizioni specifiche e controllano la modalità di rigore. Per le booleane, in caso di operandi separati, il taglio restituisce il primo operando con la relativa provenienza e l'intersezione restituisce un risultato vuoto. Il ramo generale gestisce contatti, poli e sfioramenti. Alcune unioni con facce sferiche controllano la perdita di materiale.

[offset_backend.rs L390–456](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/kernel-solidcore/src/offset_backend.rs#L390-L456) · [ops.rs L22–40](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/kernel-solidcore/src/ops.rs#L22-L40) · [smlib_boolean.rs L170–237](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/kernel-solidcore/src/smlib_boolean.rs#L170-L237)

**ForgeCAD.** `shellBodyUnchecked` verifica il solido, lo spessore e le aperture. Fra i percorsi esaminati ci sono una cavità conica in casi delimitati, gusci annidati e sottrazione del corpo interno. `booleanOperation` riparte dagli operandi iniziali e azzera la storia a ogni tentativo. Dopo un errore di dominio, le condizioni del costruttore decidono se provare il metodo standard, mantenere gli estremi coincidenti o usare le divisioni geometriche. La cancellazione viene propagata immediatamente.

[fk_shell.cpp L368–384](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_shell.cpp#L368-L384) · [fk_shell.cpp L456–518](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_shell.cpp#L456-L518) · [fk_shell.cpp L550–569](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_shell.cpp#L550-L569) · [fk_boolean.cpp L3507–3540](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_boolean.cpp#L3507-L3540)

### 5. Volume, baricentro e inerzia

**SolidCraft.** Nel percorso `measure_mass` il ramo `b.mesh` misura direttamente un corpo mesh. Per la forma nativa SolidCore, dopo il controllo della cache protetta da mutex, `integrate` richiede `form.mass_properties(ACCURACY)`. L'adattatore SMLib imposta 10⁻⁸ e chiama le operazioni di SolidCore. Il calcolo delle proprietà baricentriche usa il B-rep preparato o la funzione di integrazione corrispondente. La cache conserva anche il tensore quando volume e valori soddisfano i controlli. La [lettura del 22 ottobre](solidcraft-comparison-2026-10-22.md) sulla triangolazione per la massa descrive un'altra revisione.

[measure.rs L65–125](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/kernel-solidcore/src/measure.rs#L65-L125) · [measure.rs L8–11](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/smlib/src/measure.rs#L8-L11) · [measure.rs L35–43](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/smlib/src/core/measure.rs#L35-L43) · [measure.rs L1151–1183](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-ops/src/measure.rs#L1151-L1183)

**ForgeCAD.** Per un solido `forgeMassProperties` chiama `massProperties`. La quadratura opera sui domini delle facce. Volume, baricentro e tensore rispetto al baricentro derivano dagli integrali. Il parametro relativo predefinito è 10⁻¹². Per una lamina il ramo dell'adattatore esaminato somma le aree e non imposta `hasCentroid`. Il percorso della curva è separato.

[cad_mass.cpp L13–35](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_mass.cpp#L13-L35) · [fk_mass.h L5–41](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_mass.h#L5-L41) · [fk_mass.cpp L1030–1049](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_mass.cpp#L1030-L1049) · [fk_mass.cpp L1196–1217](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/kernel/fk_mass.cpp#L1196-L1217)

**Non verificato.** L'errore effettivo su superfici arbitrarie. Il rapporto fra i due parametri di quadratura non è una misura comparativa di accuratezza. La sonda Rust interroga direttamente `Body::volume`. La cache dell'applicazione è stata esaminata nel sorgente, senza misurarne i tempi.

### 6. Identità delle facce e dei riferimenti di schizzo

**SolidCraft.** La risoluzione dei nomi usa la genealogia disponibile. Un ramo di recupero genera nomi geometrici marcati `Names::unverified`. Per i collegamenti dello schizzo, `update_link_from` cerca la corrispondenza dei nomi univoci e prevede anche nomi parziali e gruppi di pezzi per faccia. A livello inferiore, la selezione puntuale `nearest` restituisce `Miss::Ambiguous` quando la seconda distanza rientra nel limite di selezione e lo scarto dalla prima è entro la tolleranza del corpo. Questa funzione di selezione e la risoluzione di un nome persistente operano in contesti distinti.

[naming.rs L1065–1095](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/naming.rs#L1065-L1095) · [naming.rs L1143–1195](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/naming.rs#L1143-L1195) · [link.rs L2255–2334](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/sketch/src/link.rs#L2255-L2334) · [pick.rs L81–114](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-ops/src/pick.rs#L81-L114)

**ForgeCAD.** Nel ramo dei candidati omonimi la risoluzione considera tipo, posizione sul rifilo, supporto e distanza. Se l'alias è compatto e il punto non individua esattamente un candidato, quel ramo restituisce un identificatore vuoto con stato ambiguo. Per un nome non compatto può invece restituire un identificatore valido con stato `Ambiguous` e avviso. Il ramo di `forgeDraft` esaminato verifica la validità dell'identificatore. L'aggiornamento dei collegamenti di schizzo riproietta la sorgente, controlla il numero di entità, il tipo di curva e il numero di punti di controllo. In caso di incompatibilità prepara un errore che può includere l'elenco dei vincoli interessati.

[cad_topology_ref.cpp L132–203](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_topology_ref.cpp#L132-L203) · [cad_topology_ref.cpp L495–530](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_topology_ref.cpp#L495-L530) · [cad_forge.cpp L1322–1329](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_forge.cpp#L1322-L1329) · [cad_sketch_refs.cpp L953–1007](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_sketch_refs.cpp#L953-L1007)

**Non verificato.** Non ho riprodotto una riassociazione errata su un documento. La possibilità di restituire un ID ambiguo è visibile nel sorgente. Nessuna frequenza di errore è stata misurata.

### 7. Salvataggio, caricamento e rigenerazione

**SolidCraft.** Il salvataggio del modello registra stati, identificatori, impronte, tempi e riferimenti a dati condivisi. Quando riduce la cache, `thinned_without` considera prima lo stato finale e tiene conto di quali corpi e nomi sono già presenti. All'apertura `adopt_with` può rivalutare gli stadi mancanti. Esiste anche il percorso `final_only`, usato nella lettura di componenti collegati senza configurazione esplicita. Tra le condizioni compaiono impronta del documento coerente, stato finale disponibile, assenza di errori e di parametri pilotati e cursore a fine storia. La gestione dei nomi può imporre l'apertura completa.

[model_cache.rs L1051–1130](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/model_cache.rs#L1051-L1130) · [model_cache.rs L1921–2056](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/model_cache.rs#L1921-L2056) · [model_cache.rs L2600–2660](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/model_cache.rs#L2600-L2660) · [file.rs L4404–4440](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/engine/src/cmd/file.rs#L4404-L4440) · [component_link.rs L3236–3247](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/engine/src/cmd/component_link.rs#L3236-L3247)

**ForgeCAD.** `deferredStages` distingue gli stadi finali dei corpi dagli intermedi e dagli operandi consumati. Esclude gli assiemi da questa regola e protegge le basi di istanze e soppressioni. Il record 3 omette la geometria intermedia. Per corpi residenti il codice può scrivere il B-rep, i dati di visualizzazione se visibili e idonei, e la storia dichiarata. È quindi inesatto affermare che le parti ForgeCAD non salvino mai mesh. `materializeHistory` risale le dipendenze necessarie e richiama la rigenerazione degli indici raccolti.

[cad_document_io.cpp L1684–1712](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_document_io.cpp#L1684-L1712) · [cad_document_io.cpp L1749–1764](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_document_io.cpp#L1749-L1764) · [cad_document_io.cpp L1780–1833](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/cad_document_io.cpp#L1780-L1833) · [forgeCad2026_viewport_document.cpp L2612–2667](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/forgeCad2026_viewport_document.cpp#L2612-L2667)

**Non verificato.** Peso e tempi comparativi di due documenti parametrici equivalenti. Le misurazioni del [rapporto sulla cache PRT](cache-prt.md) riguardano varianti di ForgeCAD.

### 8. Parallelismo, anteprime e diagnosi

**SolidCraft.** Sono presenti percorsi di preparazione parallela per importazioni e componenti. `prefetch_components` esce subito, fra gli altri casi, con un solo componente o un solo core disponibile. La sessione di anteprima valuta i comandi su una copia di lavoro e può restituire anche il modello valutato. Il ramo desktop avvia un lavoro separato, quello `wasm32` esaminato calcola direttamente il candidato. Il registro facoltativo `attempts` consente di serializzare in JSON Lines i tentativi con percorso, genitore, esito, motivo e tempo quando disponibile.

[eval_parallel.rs L155–182](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/eval_parallel.rs#L155-L182) · [eval_parallel.rs L338–383](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/doc/src/eval_parallel.rs#L338-L383) · [lib.rs L9074–9106](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/engine/src/lib.rs#L9074-L9106) · [preview.rs L1652–1696](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/crates/ui-egui/src/preview.rs#L1652-L1696) · [attempts.rs L31–53](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-kernel/src/attempts.rs#L31-L53) · [attempts.rs L334–367](https://github.com/tangency-labs/solidcraft/blob/bf7700720a2b0de7ba5a2439f91bbdbb2a5abb3a/solidcore/crates/solidcore-kernel/src/attempts.rs#L334-L367)

**ForgeCAD.** `rebuildParallel` costruisce gruppi per livello e distribuisce il lavoro distinguendo il caso con una sola lavorazione geometrica nella porzione in corso. L'anteprima del raccordo compone una definizione di lavorazione e invoca `requestPreview`. Il lavoro asincrono controlla la cancellazione, calcola l'anteprima e verifica la generazione al rientro. Per le superfici interessate può consegnare prima le frecce di tangenza.

[forgeCad2026_viewport_document.cpp L2801–2896](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/forgeCad2026_viewport_document.cpp#L2801-L2896) · [forgeCad2026_viewport_preview.cpp L421–454](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/forgeCad2026_viewport_preview.cpp#L421-L454) · [forgeCad2026_viewport_preview.cpp L738–787](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/blob/2d824f66ac1ff608687fc12c496656489f0b6839/forgeCad2026_viewport_preview.cpp#L738-L787)

**Non verificato.** Latenza percepita, frequenza di aggiornamento, scalabilità, consumo di RAM e vantaggio relativo in produzione. Le prove sono chiamate di kernel costruite con profili di compilazione diversi.

## Appendice di riproduzione

**Esecuzione verificata.** Linux, C++17 con g++ e Rust 1.99.1. Ho compilato due volte i file di sformo e offset con `-O2 -std=gnu++17 -DNDEBUG -ffp-contract=off`, una volta dai file del commit Forge e una volta dai sorgenti locali. Ho collegato esplicitamente le due unità prima della libreria Release disponibile `forgecad-release/kernel/libforgekernel.a`, SHA-256 `a2f4521cf1d15ea6ecf5a25e00eade3e50b0633444bc158b39b379a97c55243b`. Gli altri oggetti di quella libreria non sono stati ricostruiti da zero. Gli identificativi Git dei contenuti locali sono `0021dc1d391a823bf89dc2b031e22f78a5481b20` per lo sformo e `12cd4cac98aaa0d0e85bdf9df7732d88ccab64a5` per l'offset.

Per la sonda Rust ho usato `solidcore-ops` con `all-fixes`, profilo dev senza simboli e senza compilazione incrementale. Il percorso nella dipendenza è quello del checkout temporaneo. La prova unitaria originale, dalla cartella `solidcore`, è stata eseguita con `cargo test --locked -j 10 -p solidcore-offset --lib a_side_that_already_leans_turns_by_the_draft_angle_more`. Per le sonde ho usato `make --jobs=10` e `cargo run --locked --offline -j 10` dopo la risoluzione delle dipendenze. I sorgenti sotto sono quelli delle sonde finali con uscite riportate integralmente. Il controllo Python legge i tre blocchi di uscita salvati nei file indicati.

**Limiti.** Non ho compilato i due CAD completi, eseguito una prova GUI, confrontato STEP o ricostruzioni dopo salvataggio, né svolto una revisione integrale di tutti i moduli. La lettura dei gestori applicativi e della cache è statica. I risultati geometrici sono limitati alle chiamate indicate. La sonda non prova quali opzioni o selezioni il programma propone automaticamente in ogni situazione.

<details>
<summary>Misure Forge base · forge.txt</summary>

```text
shell volume=424 check=0 faces=11
cut volume=920 check=0 faces=10
round edge 19 5 5 deg=7.01670929853488e-15
round edge 20 5 4 deg=1.05250639478023e-14
round cylinder radius=1 x=19 z=4 axis_y=1
round volume=997.853981633975 check=0 faces=7
round_draft edge 19 5 5 deg=7.01670929853488e-15
round_draft edge 19.7115205893711 5.00000000004732 3.29733475170277 deg=49.6412302931223
round_draft cylinder radius=1 x=19 z=4 axis_y=1
round_draft volume=992.466749178861 check=0 faces=7
round_draft_both error=sformo: l'asse della faccia curva deve essere parallelo all'estrazione
request=0 measured=0 volume=1000 check=0 faces=6
request=30 measured=30 volume=927.831216351297 check=0 faces=6
request=5 measured=5 volume=989.06391705926 check=0 faces=6
```

</details>

<details>
<summary>Misure Forge locale · local.txt</summary>

```text
shell volume=424 check=0 faces=11
cut volume=920 check=0 faces=10
round edge 19 5 5 deg=7.01670929853488e-15
round edge 20 5 4 deg=1.05250639478023e-14
round cylinder radius=1 x=19 z=4 axis_y=1
round volume=997.853981633975 check=0 faces=7
round_draft edge 19 5 5 deg=7.01670929853488e-15
round_draft edge 19.7115205893711 5.00000000004732 3.29733475170277 deg=49.6412302931223
round_draft cylinder radius=1 x=19 z=4 axis_y=1
round_draft volume=992.466749178861 check=0 faces=7
round_draft_both edge 18.646225508353 5 5 deg=7.01670929853488e-15
round_draft_both edge 19.6424202064447 5 4.08715574274766 deg=4.77083202219528e-15
round_draft_both cylinder radius=1 x=18.646225508353 z=4 axis_y=1
round_draft_both volume=987.318254640061 check=0 faces=7
request=0 measured=0 volume=1000 check=0 faces=6
request=30 measured=30 volume=927.831216351297 check=0 faces=6
request=5 measured=5 volume=989.06391705926 check=0 faces=6
```

</details>

<details>
<summary>Misure SolidCore · solidcore.txt</summary>

```text
shell edge [20.0, 5.0, 5.0] deg=90
shell edge [19.0, 5.0, 5.0] deg=90
shell volume=423.9999999999999 valid=true faces=11
cut edge [20.0, 5.0, 5.0] deg=90
cut volume=920 valid=true faces=10
round edge [19.0, 5.0, 5.0] deg=0
round edge [20.0, 5.0, 4.0] deg=0
round surface Cylinder { frame: Frame { origin: [19.0, -5.0, 4.0], x_axis: [0.0, 0.0, 1.0], y_axis: [1.0, 0.0, 0.0] }, radius: 1.0 }
round volume=997.8539816339744 valid=true faces=7
round_draft edge [18.64622550835296, 5.0, 5.0] deg=0
round_draft edge [19.642420206444704, 5.0, 4.087155742747656] deg=0.00000000000012006593922524773
round_draft surface Cone { frame: Frame { origin: [18.64622550835296, -5.0, 3.999999999999999], x_axis: [0.0, 0.0, 1.0], y_axis: [1.0, 0.0, 0.0] }, radius_at_origin: 1.0000000000000007, half_angle: 0.0 }
round_draft volume=987.3182546400614 valid=true faces=7
round_draft_both error=Unsupported("a drafted cone or cylinder's axis is not along the pull")
request=0 measured=0 volume=1000 valid=true faces=6
request=30 measured=30.00000000000001 volume=927.8312163512969 valid=true faces=6
request=5 measured=35.000000000000014 volume=912.4740577237864 valid=true faces=6
```

</details>

<details>
<summary>Scarti in mm³, calcolati sui valori stampati · compare.txt</summary>

```text
G1 987.3182546400612 trim 992.4667494337701 z 3.2973347518795824
forge request=0 1000 0.0 within 1e-9
forge cut 920 0.0 within 1e-9
forge shell 424 0.0 within 1e-9
forge round 997.8539816339745 4.547473508864641e-13 within 1e-9
forge request=30 927.8312163512968 2.2737367544323206e-13 within 1e-9
forge request=5 989.0639170592596 4.547473508864641e-13 within 1e-9
forge round_draft 992.4667494337701 -2.5490908228675835e-07 outside 1e-9
local request=0 1000 0.0 within 1e-9
local cut 920 0.0 within 1e-9
local shell 424 0.0 within 1e-9
local round 997.8539816339745 4.547473508864641e-13 within 1e-9
local request=30 927.8312163512968 2.2737367544323206e-13 within 1e-9
local request=5 989.0639170592596 4.547473508864641e-13 within 1e-9
local round_draft 992.4667494337701 -2.5490908228675835e-07 outside 1e-9
local round_draft_both 987.3182546400612 -2.2737367544323206e-13 within 1e-9
solidcore request=0 1000 0.0 within 1e-9
solidcore cut 920 0.0 within 1e-9
solidcore shell 424 -1.1368683772161603e-13 within 1e-9
solidcore round 997.8539816339745 -1.1368683772161603e-13 within 1e-9
solidcore request=30 927.8312163512968 1.1368683772161603e-13 within 1e-9
solidcore request=5 912.4740577237862 1.1368683772161603e-13 within 1e-9
solidcore round_draft 987.3182546400612 1.1368683772161603e-13 within 1e-9
Numerical cross-check 992.4667494337702
```

</details>

<details>
<summary>Sonda ForgeCAD · probe.cpp</summary>

```cpp
#include "fk_surface_algo.h"
#include "fk_draft.h"
#include "fk_primitives.h"
#include "fk_mass.h"
#include "fk_body_check.h"
#include "fk_precision.h"
#include "fk_curve_surface.h"
#include <iostream>
#include <iomanip>
#include <cmath>
using namespace ForgeCad::Kernel;
void extra();
int main() {
    extra();
    Body b=makeBox(Frame3(),20,10,5);
    for(double deg : {0.,30.,5.}) {
        auto wall=[](const Body& body) {
            for(auto f:body.faces()) {
                auto &face=body.face(f);
                if(face.surface->type()!=SurfaceType::Plane) continue;
                Vec3 n=static_cast<const Plane&>(*face.surface).frame().zDir()*(face.sense?1.:-1.);
                if(n.x()>0.8) return f;
            }
            throw std::runtime_error("wall missing");
        };
        if(deg!=0) b=draftFaces(b,{wall(b)},Vec3(),Vec3(0,0,1),deg*kPi/180.);
        auto &face=b.face(wall(b));
        Vec3 n=static_cast<const Plane&>(*face.surface).frame().zDir()*(face.sense?1.:-1.);
        std::cout<<std::setprecision(15)<<"request="<<deg<<" measured="<<std::atan2(n.z(),n.x())*180./kPi<<" volume="<<massProperties(b).volume<<" check="<<checkBody(b,{true,true,true}).size()<<" faces="<<b.faces().size()<<'\n';
    }
}
#include "fk_blend.h"
#include "fk_boolean.h"
#include "fk_shell.h"
void extra(){
    Body b=makeBox(Frame3(),20,10,5);
    auto show=[](const char* label,const Body& b){
        for(auto id:b.edges()){
            auto &e=b.edge(id);
            auto &a=b.face(b.finFace(e.forward)), &d=b.face(b.finFace(e.backward));
            if(a.surface->type()!=SurfaceType::Cylinder && d.surface->type()!=SurfaceType::Cylinder) continue;
            const auto p=e.curve->point((e.range.lo+e.range.hi)/2);
            if(std::abs(p.y()-5)>1e-6) continue;
            auto normal=[&](const Face& f){
                auto uv=projectPoint(*f.surface,p);
                return f.surface->normal(uv.u,uv.v)*(f.sense?1.:-1.);
            };
            auto u=normal(a),v=normal(d);
            std::cout<<std::setprecision(15)<<label<<" edge "<<p.x()<<" "<<p.y()<<" "<<p.z()<<" deg="<<std::atan2(norm(cross(u,v)),dot(u,v))*180/kPi<<"\n";
        }
        for(auto f:b.faces()) if(b.face(f).surface->type()==SurfaceType::Cylinder){auto &c=static_cast<const CylindricalSurface&>(*b.face(f).surface);auto p=c.frame().origin();std::cout<<std::setprecision(15)<<label<<" cylinder radius="<<c.radius()<<" x="<<p.x()<<" z="<<p.z()<<" axis_y="<<c.frame().zDir().y()<<"\n";}
        std::cout<<std::setprecision(15)<<label<<" volume="<<massProperties(b).volume<<" check="<<checkBody(b,{true,true,true}).size()<<" faces="<<b.faces().size()<<'\n';
    };
    auto match=[](const Body& b, Vec3 dir){
        for(auto f:b.faces()) {
            auto &face=b.face(f);
            if(face.surface->type()!=SurfaceType::Plane) continue;
            Vec3 n=static_cast<const Plane&>(*face.surface).frame().zDir()*(face.sense?1.:-1.);
            if(dot(n,dir)>0.99999) return f;
        }
        throw std::runtime_error("face");
    };
    show("shell",shellBody(b,{match(b,{0,0,1})},1.));
    show("cut",booleanOperation(b,makeBox(Frame3({8,3,-1},{0,0,1},{1,0,0}),4,4,7),BooleanOperation::Subtract));
    std::vector<EdgeId> picked;
    for(auto e:b.edges()){
        auto &edge=b.edge(e);
        if(distance(edge.curve->point((edge.range.lo+edge.range.hi)/2),Vec3(20,5,5))<1e-6) picked.push_back(e);
    }
    if(picked.size()!=1) throw std::runtime_error("edge");
    const auto rounded=blendEdges(b,picked,1.,false);
    show("round",rounded);
    try {
        auto after=draftFaces(rounded,{match(rounded,{1,0,0})},Vec3(),Vec3(0,0,1),5*kPi/180.);
        show("round_draft",after);
    } catch(const std::exception& e){ std::cout<<"round_draft error="<<e.what()<<'\n'; }
    try {
        std::vector<FaceId> both{match(rounded,{1,0,0})};
        for(auto f:rounded.faces()) if(rounded.face(f).surface->type()==SurfaceType::Cylinder) both.push_back(f);
        auto after=draftFaces(rounded,both,Vec3(),Vec3(0,0,1),5*kPi/180.);
        show("round_draft_both",after);
    } catch(const std::exception& e){ std::cout<<"round_draft_both error="<<e.what()<<"\n"; }
}
```

</details>

<details>
<summary>Makefile per i file estratti dal commit · Makefile</summary>

```makefile
all: probe
probe: probe.o fk_offset.o fk_draft.o
	$(CXX) $^ /home/myungit/Linux_CAD_forFree/forgecad-release/kernel/libforgekernel.a -pthread -o $@
CXXFLAGS=-O2 -std=gnu++17 -DNDEBUG -ffp-contract=off -I/home/myungit/Linux_CAD_forFree/kernel
```

</details>

<details>
<summary>Regola aggiuntiva per i file locali rinominati local_draft.cpp e local_offset.cpp · local.mk</summary>

```makefile
localprobe: probe.o local_offset.o local_draft.o
	$(CXX) $^ /home/myungit/Linux_CAD_forFree/forgecad-release/kernel/libforgekernel.a -pthread -o $@
```

</details>

<details>
<summary>Manifest della sonda Rust · Cargo.toml</summary>

```toml
[package]
name = "draft-comparison"
version = "0.1.0"
edition = "2021"
[dependencies]
solidcore-ops = { path = "/tmp/solidcraft-review-27dec/solidcore/crates/solidcore-ops", features = ["all-fixes"] }
```

</details>

<details>
<summary>Sonda SolidCore · src/main.rs</summary>

```rust
use solidcore_ops::{make_box, Body, CheckLevel, draft};
fn wall(b: &Body) -> (usize, f64, usize) {
    let (rec, order) = b.to_record().unwrap();
    let mut found = vec![];
    for i in 0..rec.faces.len() {
        let n = b.face_plane_normal(&order,i).unwrap().unwrap().value;
        if n[0] > 0.8 { found.push((i, n[2].atan2(n[0]).to_degrees(),rec.faces.len())); }
    }
    assert_eq!(found.len(),1);
    found[0]
}
fn main() {
    extra();
    let up = [0.,0.,1.];
    let b = make_box([0.;3],[20.,10.,5.]).unwrap();
    for deg in [0.0_f64,30.,5.] {
        if deg != 0. {
            let f = wall(&b).0;
            let order = b.to_record().unwrap().1;
            draft(&b,&order,&[f],[0.;3],up,up,deg.to_radians()).unwrap();
        }
        let (_,angle,n)=wall(&b);
        let report=b.check(CheckLevel::All).unwrap();
        println!("request={deg} measured={angle} volume={} valid={} faces={n}",b.volume(1e-8).unwrap(),report.is_valid());
        assert!(report.is_valid(), "{}", report.text);
    }
}
fn extra(){
    use solidcore_ops::{shell,boolean::boolean,BooleanOp,blend,Blend,Corners,pick};
    let block=||make_box([0.;3],[20.,10.,5.]).unwrap();
    let show=|label:&str,b:&Body| {
        let (rec,order)=b.to_record().unwrap();
        for e in 0..rec.edges.len(){
            let p=b.edge_middle(&order,e).unwrap();
            if p[0]<18. || p[2]<3. || (p[1]-5.).abs()>1e-6 {continue;}
            let ns:Vec<_>=(0..rec.faces.len()).filter_map(|f|b.face_normal_at_edge(&order,e,f).ok().map(|n|n.value)).collect();
            assert_eq!(ns.len(),2);
            let u=ns[0]; let v=ns[1];
            let sn=((u[1]*v[2]-u[2]*v[1]).powi(2)+(u[2]*v[0]-u[0]*v[2]).powi(2)+(u[0]*v[1]-u[1]*v[0]).powi(2)).sqrt();
            let cs=u[0]*v[0]+u[1]*v[1]+u[2]*v[2];
            println!("{label} edge {p:?} deg={}",sn.atan2(cs).to_degrees());
        }
        if label.starts_with("round"){ for face in &rec.faces{
            let desc=format!("{:?}",face.surface);
            if !desc.starts_with("Plane"){println!("{label} surface {}",desc.chars().take(240).collect::<String>());}
        }}
        let report=b.check(CheckLevel::All).unwrap();
        println!("{label} volume={} valid={} faces={}",b.volume(1e-8).unwrap(),report.is_valid(),b.to_record().unwrap().0.faces.len());
        assert!(report.is_valid(),"{}",report.text);
    };
    let b=block();
    let order=b.to_record().unwrap().1;
    let top=b.face_at(&order,[10.,5.,5.],1e-6).unwrap().unwrap();
    shell(&b,&order,&[top],-1.).unwrap();
    show("shell",&b);
    let cut=boolean(block(),make_box([8.,3.,-1.],[4.,4.,7.]).unwrap(),BooleanOp::Subtract).unwrap().unwrap();
    show("cut",&cut);
    let b=block();
    let e=pick::edges(&b,&[[20.,5.,5.]],1e-6).unwrap().unwrap();
    blend(&b,Blend::Round,&e,&[1.],&[],Corners::Filled).unwrap();
    show("round",&b);
    let order=b.to_record().unwrap().1;
    let f=b.face_at(&order,[20.,5.,2.],1e-6).unwrap().unwrap();
    let up=[0.,0.,1.];
    match draft(&b,&order,&[f],[0.;3],up,up,5_f64.to_radians()){
        Ok(())=>show("round_draft",&b),
        Err(e)=>println!("round_draft error={e:?}"),
    }

    let b=block();
    let e=pick::edges(&b,&[[20.,5.,5.]],1e-6).unwrap().unwrap();
    blend(&b,Blend::Round,&e,&[1.],&[],Corners::Filled).unwrap();
    let order=b.to_record().unwrap().1;
    let f=b.face_at(&order,[20.,5.,2.],1e-6).unwrap().unwrap();
    let mid=0.5_f64.sqrt();
    let c=b.face_at(&order,[19.+mid,5.,4.+mid],1e-6).unwrap().unwrap();
    assert_ne!(f,c);
    match draft(&b,&order,&[f,c],[0.;3],up,up,5_f64.to_radians()){
        Ok(())=>show("round_draft_both",&b),
        Err(e)=>println!("round_draft_both error={e:?}"),
    }
}
```

</details>

<details>
<summary>Confronto dei volumi e integrazione indipendente · validate.py</summary>

```python
from math import tan, pi, radians, sqrt, asin
from pathlib import Path
import re
t=tan(radians(5))
a=radians(90-5)
g1=1000-125*t-10*(tan(a/2)-a/2)
b=1-4*t
u=(b*t-sqrt(1+t*t-b*b))/(1+t*t)
z=4+u
trimmed=10*(20*z-t*z*z/2+19*(5-z)+pi/4-(u*sqrt(1-u*u)+asin(u))/2)
print("G1",g1,"trim",trimmed,"z",z)
for p in ['forge','local','solidcore']:
 s=Path(p+'.txt').read_text()
 target={'request=0':1000,'cut':1000-4*4*5,'shell':1000-18*8*4,'round':1000-10*(1-pi/4),'request=30':1000-125*tan(radians(30)),'request=5':1000-125*tan(radians(35 if p=='solidcore' else 5)),'round_draft':g1 if p=='solidcore' else trimmed}
 if p=='local':target['round_draft_both']=g1
 for k,v in target.items():
  row=next(l for l in s.splitlines() if l.startswith(k+' ') and 'volume=' in l)
  got=float(re.search('volume=(\\S+)',row)[1])
  assert ('valid=true' in row or 'check=0' in row)
  print(p,k,v,got-v,'within 1e-9' if abs(v-got)<1e-9 else 'outside 1e-9')
from math import cos, sin, fsum
lo,hi=3.,4.
for _ in range(60):
 mid=(lo+hi)/2
 if 20-mid*t>19+sqrt(1-(mid-4)**2):lo=mid
 else:hi=mid
def simpson(f,a,b,n=4096):
 h=(b-a)/n
 return h/3*fsum((1 if i in (0,n) else 4 if i%2 else 2)*f(a+i*h) for i in range(n+1))
cross=10*(simpson(lambda h:20-h*t,0,lo)+simpson(lambda v:(19+cos(v))*cos(v),asin(lo-4),pi/2))
print('Numerical cross-check',cross)
assert abs(cross-trimmed)<1e-10
```

</details>

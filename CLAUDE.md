# CLAUDE.md — memoria operativa ForgeCAD

**26/12/2026**.

[Cronologia](docs/history/claude-2026-11-02.md); [prima di Part23](docs/history/claude-prima-part23-2026-11-14.md).

## Regole permanenti

- Niente file di esempio. Verificare con test in memoria.

- **17/11: commit/push approvati, poi review.**
- Italiano, solo `main`, no `codex` nei branch. 14/12 142 file, EOF cad_assembly_display.h, no test. ef9a8e3,6b79499 main. Quota3D 9CT Linux,Mac 1→144px utente OK. `solver-mesh-gpu` arch. 30/10. CUDA/Metal opzionali.
- Per delegare, usare agenti della famiglia Sol (preferito GPT-6.2 Sol).
- A traguardi/risposta: prove/limiti. **~200 righe, ≤16KiB e ≤10 interventi**. `docs/`.
- Kernel generale, senza eccezioni CAD/spigoli. Consultare e aggiornare l’[indice delle ottimizzazioni](docs/indice-kernel-adattivo.md).
- **Geometria esatta** in `double`: curve analitiche/NURBS e B-rep. Mesh, campioni, pixel, `float`, `QVector3D` solo per display/pick. No booleane/CSG, misure o volumi su mesh.
- Unico kernel in `kernel/`, `ForgeCad::Kernel`, C++17 senza Qt/OCCT, anche per STEP/IGES. OpenCASCADE
  opzionale solo in `kernel/occt_tests`, escluso da dipendenze/flag app.
- Tolleranze: seguire [politica unica](docs/tolerance-policy.md), `kernel/fk_precision.h` e `cad_kernel.h`. Distinguere
  risoluzione, connessione, fit e budget locali; non aumentare tolleranze o indebolire test per nascondere errori.
  Genealogia e riferimenti topologici espliciti, senza riassociazione per sola vicinanza.
- Preservare file/enum. Moduli `cad_*`/`kernel/fk_*`, coordinatori brevi. Qt, membri `_`, 4 spazi, graffa in riga.
- Test su copie. Originali/processi intatti. Citare build.

## Stato

Qt6 2D/3D bgfx Metal/VK NVIDIA, GL3.3. MacOsCad/overlay/Simmetria, 2550 mesh 1,63 GiB, P95 61/101 ms. [Prove](docs/viewport-performance.md).

| Area | Moduli e comportamento attuale |
| --- | --- |
| Interfaccia | `forgeCad2026_gui*`, `dialogs*`, `storyboard*`: Vincoli autonomo. 18/12 dialogs_common/test_function_panels: pulsanti/campi 6px, lato frecce dritto, triangoli QSS. Rel Linux 9CT, clic/temi offscreen 100–200%, mappa OK. Win/Mac da provare. VK depth/stencil crash NVIDIA risolto. Quadro8× resize/OK Estr./Riv. D3D11 2CT Wine/DXVK, Win 3D/schizzo utente OK. [Prove](docs/viewport-performance.md). |
| Vista e anteprime | CPU/GL, pick, async, riuso B-rep. Sezione 3D anelli/angolo/Shift 3CT Wl. [Bordi](docs/viewport-performance.md) 3 cilindri GL/VK, 4 colori×2 zoom 11CT. 16/12 overlay 3D anticipato→sync bgfx. VK/Metal M1 135 coppie/21CT per OS. Dock OK. 18/12 Ispezione scene_lighting ±180° indipendenti, via speculare sfondo. Rel Linux GL/VK R38 vs Studio139, PRT/7CT/mappa OK. Win/Mac da provare. |
| Schizzi e vincoli | 23/12 [Snap](docs/sketch-tools.md) mancavano luce e meridiani. fk_apparent_contour, viewport_sketch/reference/selection e cad_snap. Polilinea, spline e arco 3 punti su solido, lamina e Bottle2 schizzi 2/3 (Offset 2 e F3 del Raccordo 11), vincolo senza Ctrl OK offscreen. Cache intersezioni, 41 punti ripetuti ≤3 ms, primo passaggio fino a 533 ms. Maniglie spline su corpo. In Selezione il riferimento esterno intercettava il clic prima del punto modificabile. viewport_interaction usa lo stesso punto per priorità e drag. test_sketch_reference_hover, guida sketch-tools e generate_architecture. Prima falliva, ora drag entrante/uscente su bordo e faccia di cilindro senza nuovi riferimenti, Undo unico. Release Linux app e runner, 30/30 CTest. Offscreen, modello della foto non provato. Mappa 977/14598, chiamate e diff OK. [Storico 19/12](docs/history/claude-schizzi-2026-12-19.md), [prove](docs/viewport-performance.md). Quote, solver, simboli e cache pan/zoom Metal/VK. Drag 373 vincoli M1 46 ms RTX 67. Zoom semplice variabile, luci Linux intermittenti, firma originale Mac non valida. cad_types/constraints/sketch_refs/expression, 2D/3D, cerchio3/asole/punti, polilinee, solver. Quota1 omotetia piana, cache fisse, vista/Undo, trapezio 1,74→50/6CT. Snap piani/assi/bordi/curve, cache nascoste, conversioni, costruzione opzionale fuori modifica. Quote prima su locali visibili. 14/12 sketchThroughBodies polilinea RTX VK50/100 GL6CT, via testi GDL GL/VK5CT, mappe OK. Pan VK168/10CT. 16/12 viewport: punti tondi, paint unico, cache pan/zoom. Rel VK quote 10→5,6ms, 800 tratti 103→14ms, zoom semplice variabile, 12CT/mappa [prove](docs/viewport-performance.md). Piano stile Quota, Facce/Elica/Raccordo hover/scelte senza punto. 23CT offscreen/mappa, desktop da provare. |
| Solidi e superfici | `cad_forge*`, `kernel/fk_*`: primitive, estrusione (anche fino al prossimo corpo), rivoluzione, sweep/loft, booleane, sformo, svuotamento/spessore, filettatura, cucitura, taglio/estensione, reti U/V e poli NURBS. Estendi apre il pannello prima della scelta dei bordi. Raccordi costanti, conici, variabili e tra facce; percorsi tangenti con leggi indipendenti e maniglie R. |
| Storia e genealogia | `cad_history*`, `cad_element_names*`, viewport e storyboard: schizzi/piani autonomi, riordino, rollback, soppressione, riparazione e Undo/Redo. Specchi/ripetizioni: evento unico, corpi separati, esclusioni, identità e dipendenze. Maniglia ferma in modifica, calcolo al cursore. 5 test OK. |
| Documenti | cad_document_io/read, cad_native_revisions, cad_workspace. PRT/ASM FCAD/FASM 109. 25/12 Valvola_recuperata.prt su copia, v103 iniziale priva di 3 campi per filetto. Default +34 B, Release Linux 8 schizzi, 2 solidi, 15/15 rigenerate. 22/12 [PRT](docs/cache-prt.md) cache 26, stadi a richiesta, nomi, HDRI RND5 esterno/incluso. Rel app/runner 58CT HDRI Vulkan/mappa OK. Piastra −48% edit/rollback OK. Misure/SolidCraft nel rapporto. Onion2/KnifeHandle >55s. Storico cad_document_io.cpp, zstd dal 56, zlib. Definizione/cache distinte, salvataggio atomico, recupero, lock, check-out/in, ripristino, rilascio, recupero catalogo. |
| Tavole 2D | `cad_drawing_*`: `.drw` multifoglio, viste proiettate/ausiliarie/dettagli/interrotte, sezioni composte/locali (contorno/profondità), centri sui bordi, scale, quote/tolleranze, datum/GD&T, badge persist., rugosità Ra/Rz, PDF vettoriale. Agganci esatti/genealogia, migrazione senza cache compatibile. `.drwt`: opzioni tavola condivise, predefinito per formato/orient. Rel/3CT/mappa/push. |
| Scambio e analisi | `kernel/fk_step*`, `fk_iges*`, `fk_exchange*`, `fk_mass*`: STEP/IGES propri, esportazione STL/OBJ, misure/massa, zebra e curvatura. Parsing numerico senza dipendenza dal locale, limiti su cicli/profondità/dimensioni in ingresso. STEP multibody: colori corpo persistenti. Release 8/8, 200 tinte, prova 3D e mappa OK. |

## Build, prove e documentazione

17/12 v0.1-alpha f013548 4 pkg+SHA, CI 50045391478 OK local_tools (centri >14), mappa940. 0.1.1 7d42849 HTTP+SHA OK. Win pulsanti opachi, raster Linux OK. packages.yml, package_sdks.py OIDN CPU/Metal, CUDA Win12.9 sm52/Linux13.5, startup D3D11 NVIDIA/auto/GL. 3 OS avvio/contrasto/OIDN CPU OK. Win cuobjdump sm52, M2200 e OIDN Metal da provare. CachyOS RTX3000 CUDA/VK 3CT OK. Mappa 942.

CMake ≥3.21, C++17, Qt6, zlib/zstd. [CI](docs/ci.md).

```sh
cmake -S . -B forgecad-release -DCMAKE_BUILD_TYPE=Release -DFORGECAD_BUILD_VIEW_TESTS=ON
cmake --build forgecad-release --parallel 10
ctest --test-dir forgecad-release --output-on-failure
./forgecad-release/kernel/forgekernel_tests Shell
./forgecad-release/forgecad
```

- `FORGECAD_BUILD_OCCT_TESTS=OFF`: salta confronti/`forgekernel_tests` come senza OCCT. Test indipendenti attivi. `FORGECAD_ENABLE_CUDA=OFF`: CPU.
- **17/11:** test/UI mirati, piattaforma/esito. Offscreen ≠ GL.
- 25/12: build locali almeno --parallel 10, analisi separate; in `/tmp` pulire solo ELF/archive ricreabili, tenere sorgenti/CAD/log/prove.
- Release `forgecad-release/forgecad`: CUDA/RTX3000 VK `e7b7948`, EGL Mesa 21/11 OK. Esclusi backup/cache Python. README IT/EN VK, Metal/Dock, render, OIDN/licenze. CMake VK+OIDN, RTX3000 Wl/XW OK, Mac da fonti. Commit unico.
- [Mappa](docs/architecture/README.md), [roadmap](docs/roadmap.md), [schizzi](docs/sketch-tools.md), [storia](docs/storyboard-history.md), [tavole](docs/drawing-revisions-study.md), [prestazioni](docs/viewport-performance.md), [review](docs/code-review-2026-11-15.md).

21/12 [1–16](docs/indice-kernel-adattivo.md). Redis4/4 9A–16 L279. A WinRAM B–D/11 SAN WinObj B–D VK. 10GL VK instab. 12COW 13–14RAM 15–16 219. Mac TODO [Mesh](docs/mesh-2550.md) −47%. [−17,9%,↓−31%,↑+9,6%](docs/blocchi-mesh-2550.md). [4592 MiB](docs/vram-2550.md). [RAM 3 OS](docs/memoria-multipiattaforma.md). [Soglia](docs/soglia-mesh.md). [VRAM](docs/transizione-vram.md) L279, Mac 1 KO. Applicatore base err10. Ciotola 4 E(|f4:side.L1),4 spigoli fuori punto,43 err.

## Limiti aperti

- Ripetizioni lineari/circolari variabili, anche Corpo intero. Quote dirette, rebuild isolato, codec=. Primitiva/estrusione/esclusioni/salvataggio/Undo/pannello Wayland OK.
  [Uso](docs/ripetizioni-variabili-2026-11-04.md), [Girante](docs/girante-variazioni-2026-11-13.md).

- Svuotamento `Superfici.prt`: originali aperto/chiuso0,5/1mm verificati. Fixture scalata2,5, anche ruotata0,42, ora
  riesce a1,25mm con proiezione UV corretta; aperto aggiuntivo PASS, limite ai casi provati.
  [Prove e costo](docs/review-k10-offset-pose-2026-11-17.md).
- Unione `Flacone3`, Corpo1/4: RAW attuale PASS nei due ordini sugli stessi record storici; inverso con connessione
  tollerante1,475e-7. Recupero app conservato; nessuna garanzia globale. [Prove](docs/review-boolean-order-tabs-2026-11-17.md).
- 18/12 [Raggio](docs/raggio-poliedri.md) Release, 180 test, piega curva e UV. Fionda G1 1,80.
  Raccordi liberi, sformo, collasso nello svuotamento e contorni apparenti parziali. Reti U/V Coons G0, non Gordon G1/G2. Poli campionati senza prova globale di assenza di auto-intersezioni.
- Riferimenti 57–59 indistinguibili dalle cache automatiche nascosti fino a riconversione. La promozione conserva i vincoli senza duplicarli. Per migrare tavole senza cache aprire prima con
  la geometria storica e salvare la tavola migrata; riferimenti assenti o spostati possono richiedere verifica, senza
  riaggancio per prossimità.
- Review del 2 novembre: B8 irrobustito e verificato con reingresso iniettato, senza evento normale riprodotto;
  Orfane/semplificazioni proposte. GL/pan Wayland/XCB; macOS/altri Qt/OCCT e CI storiche non ricertificati.
- Accelerazione: 10× globale non dimostrato. Lock cooperativi, senza autenticazione di rete. ZIP x64/runner, Wine/DXVK PASS.
  VM RTX3000 D3D11/Venus 1352×926/4×: 68,5–71,3/61,7 fps. 2550 1319×933/8×: VM 33,03/56,78, Linux Vulkan 60/62,49.
  [VM e prove D3D11](docs/history/windows-2026-12-13.md).

- Snap Intersezione: app/11CT/Wayland/Undo/codec/mappa586-8138 OK, fixture legacy.
  [Dettagli](docs/snap-intersezione-2026-11-04.md). Divisione facce coincidenti rinviata.
- ComplexSurfaceLofting S5/16/codec64, L10 poli/catene. Fill .95→.39/G2/8CT/17. S2–S6 .243+ULP cad_sketch_refs Rel/14CT/PRT/mappa, Converti H/C. [Loft](docs/loft-corrispondenze-2026-11-04.md).
  9/12 Cucitura16, 1mm opposto in 4,3s/14F. UV e bordi offset. Rel separata, UI offscreen, PRT/18 test/mappa.
  Tavola Loft. HLR .005 e snap NURBS, codec15/31. Quota 101,04 mm ricollegata nell’ultima copia, ID/posizione=. Rel dal menu verificata, 7 suite, UI e mappa OK.
  Hook: pieghe/unione/codec65, punta G1, influenza25% riduce rigonfiamento, limiti pezze OK. [Dettagli](docs/loft-hook-2026-11-04.md).

## Interventi recenti

27/12 [Stress](docs/consolidamento-kernel.md) Excel 9/10, Mac aperto. 384 NURBS, 6.480×5 Linux/Win OK. 303 CT+XCB, 103 ASan. CI c28497d/147 vista OK. Da a58ca3c FlaconeSephora perde un raccordo, falso allarme 305/315. Pose lontane 5/7.000, toro 22933 KO.

26/12 [Raggio](docs/raggio-selezione.md). Svuota, Rimuovi, filtro G1. Cesto E244–247 divergenti, Spigoli del foro +3/+2 e R1 OK su Raccordo 14 ricostruito. fillet_suggestions, test_fillet_selection_review. Dettagli in colonna, E248 e scroll OK. Release Linux 73+1 CT (runner -O0), 200%, GL virtuale, mappa OK. Desktop fisico/Mac/Win aperti.

26/12 [Taglia superficie](docs/taglia-superficie.md). 107–109 più corpi, Conserva/Elimina e rifilo strumento, 255 combinazioni OK. Raccordo.prt ripristinava 6 corpi futuri a 7/21. Contesto storico e strumenti filtrati. Release Linux, Qt offscreen su 20 e 21 passaggi, 4/6 parti e Annulla OK. 65 CT (test_viewport -O0), mappa OK. Desktop fisico/Mac/Win aperti.

25/12 [Dividi in parti uguali](docs/sketch-tools.md). Parametro persistente modificabile dal menu contestuale o pannello. Sorgente di costruzione con quote e maniglie, profilo dai tratti, ricalcolo per lunghezza d’arco. cad_types/constraints/sketch_edit/snap, cad_document_io 106, dialogs_sketch, viewport, gui, cad_icons, test_sketch_interaction/test_viewport. Qt offscreen conferma, Undo, PRT, drag, quota, raggio, maniglie, pesi, menu 8→5 e area chiusa OK. 100 curve, 1160 tratti, scarto max 1,11e-10 mm. Pezzi preesistenti privi del legame.

26/12 [Loft e conchiglia](docs/loft-corrispondenze-2026-11-04.md). Drag e snap su sezioni aperte, G1 contrapposte senza piega campionata (321²). S1 C1 al 50%, recupero del ponte per supporto ed estremi. Superficie tra curve schema 17, G1/G2 e G1 per profilo con influenza, Bézier 6×6. Conchiglia intatta, Qt offscreen 9 operazioni, 15 ricostruzioni, 45 mesh e conferma 1/0,8 OK. fk_tessellate su Cucitura 9, area stimata oltre 1° da 57,29% a 0,17% e da 16,07% a 0,0041%. Più triangoli, scarti residui. Release Linux app/runner 53 CT app, 11 CT kernel, 16 Tessell e mappa OK. Desktop fisico/Mac/Win aperti.

25/12 [Frecce di tangenza](docs/frecce-tangenza.md). Loft, guide, Rigata, Riempimento, Estendi e poli. G1 azzurro e G2 ambra prima del fit. cad_loft_diagnostics, viewport, pannelli, fk_surface_tangency, fk_loft, fk_fill e fk_surface_poles. Release Linux app/runner, 25 CTest e raster Qt offscreen OK. Desktop da provare. Mappa 1001/15030/481, diff OK. Push 8cf5dfe e 1424428 incl. Filettatura v105. Pubblicata v0.2.0-alpha su 1424428, 4 download HTTP 200 e SHA256SUMS OK. CI 51761110227 4/5, 3/3 SIGTERM 143 poi disconnesso, causa ignota. Locale 239/239 RSS 13,8 GiB. b11b1c4 run_sanitizer_tests.py separa 3 suite, log/min. Errori simulati, docs/ci e mappa OK. CI 51811618815 ASan+UBSan 718/718. Linux 130+3 skip, min RAM 3/3 4971 MiB. CI rossa solo per Mac senza runner 3 volte. Pacchetti Qt/contrasto/OIDN CPU OK. CachyOS locale, 51761134305 Win/Ubuntu, Mac 26 cancellato 3 volte in coda, packages.yml e155d9a Mac 15 OK 51767076868. ee6db87 README IT/EN sintetici e roadmap collegati alla Wiki 915fd73, saluto sostituito. 11 guide/lingua + indice, HTTP 23/23. GIF prevista dall’utente.

25/12 [Filettatura](docs/filettatura.md). cad_thread, D1 e punta. Linux 103 278 ISO e 341→32 ms. 104 punti multipli, 16 M6 307→56 ms, PRT e STEP. 105 schizzo intero da albero o pannello, punti dinamici e nomi stabili. Release app e runner, Qt offscreen, PRT vuoto, 37 CTest OK. Mappa OK.

25/12 [Aree racchiuse dello schizzo](docs/aree-schizzo.md) per Estrusione/Rivoluzione, 0.2.0 Alpha. kernel/fk_arrangement, cad_sketch_regions, viewport_regions, formato 102. Riferimenti per lati, mai per vicinanza. `windingNumber` robusto vicino al bordo. Release, 287 CTest, 1 saltato (OpenGL), kernel compreso. Offscreen, desktop e Win/Mac da provare.

24/12 [Verso dalla maniglia e sottrazione automatica](docs/estrusione-verso-e-sottrazione.md) in Estrusione/Rivoluzione, 0.2.0 Alpha. La maniglia attraversa il piano dello schizzo, `mergeCutOnOverlap` decide nella costruzione dal volume comune, scelta a mano prioritaria, OK riusa l’anteprima anche nelle fusioni automatiche. 207 CTest dell’app. Offscreen, desktop e Win/Mac da provare.

24/12 [Deforma corpo](docs/velocita-deforma.md), 86b52e1. Bottle2 97,1→0,65 s kernel, 78,3→1,05 s app. KnifeHandle 14→3 s, storia 122→40 s. B-rep identici. Box di campata, celle SP-curve, worker bendAll, mappa riusata. TSan, ASan e UBSan mirati OK. Release, 641 kernel, 282 CT, 1 saltato. Unione 189 di KnifeHandle già falliva. Win/Mac aperti.

[Stabilità, Bottle2, velocità, collettore, assiemi e rendering 13–24/12](docs/history/claude-prima-divisione-2026-12-25.md).
[Anteprime e verifiche fino al 12/12](docs/history/claude-anteprime-2026-12-22.md).
[Verifiche di novembre](docs/history/claude-verifiche-novembre-2026.md).

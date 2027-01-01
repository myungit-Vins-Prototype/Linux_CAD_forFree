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
| Documenti | cad_document_io/read, cad_native_revisions, cad_workspace. PRT/ASM FCAD/FASM 109. 25/12 Valvola_recuperata.prt su copia, v103 iniziale priva di 3 campi per filetto. Default +34 B, Release Linux 8 schizzi, 2 solidi, 15/15 rigenerate. 22/12 [PRT](docs/cache-prt.md) cache 26, stadi a richiesta, nomi, HDRI RND5 esterno/incluso. Rel app/runner 58CT HDRI Vulkan/mappa OK. Piastra −48% edit/rollback OK. 27/12 [SolidCraft](docs/solidcraft-2026-12-27.md) Rust/C++ 3×, 35° vs 5°, R1/G1. No GUI. Onion2/KnifeHandle >55s. Storico cad_document_io.cpp, zstd dal 56, zlib. Definizione/cache distinte, salvataggio atomico, recupero, lock, check-out/in, ripristino, rilascio, recupero catalogo. |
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

- [Svuota Superfici](docs/review-k10-offset-pose-2026-11-17.md) aperto/chiuso 0,5/1 mm OK. UV corretta, scala 2,5 anche ruotata 0,42 a 1,25 mm e aperto extra OK solo casi provati.
- [Unione Flacone3](docs/review-boolean-order-tabs-2026-11-17.md) corpi 1/4 RAW storici OK entrambi gli ordini. Inverso toll. 1,475e-7. Recupero app mantenuto, limite locale.
- 18/12 [Raggio](docs/raggio-poliedri.md) Release, 180 test, piega curva e UV. Fionda G1 1,80.
  Raccordi liberi, sformo, collasso nello svuotamento e contorni apparenti parziali. Reti U/V Coons G0, non Gordon G1/G2. Poli campionati senza prova globale di assenza di auto-intersezioni.
- Riferimenti 57–59 indistinti dalle cache automatiche nascosti fino a riconversione. Promozione conserva i vincoli senza duplicati. Tavole senza cache da riaprire con geometria storica e risalvare. Verificare riferimenti assenti o spostati, senza riaggancio per prossimità.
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

- Prima di ogni commit kernel ricostruire i 33 PRT su copie.

## Interventi recenti

01/01 [Analisi](docs/analisi-superfici.md), [Match](docs/match-surface.md), [sezioni](docs/ondulazioni.md), [G3](docs/match-g3.md), [κ](docs/guida-curvatura.md), [piani](docs/piani-curvatura.md). Offset 18 G0. [Fasce](docs/fasce-oblique.md). [Massimi](docs/massimi-sezioni.md) 5 PRT G3, flessi mouse2, 35 OK, 165/174=.

31/12 [Prestazioni](docs/prestazioni-31.md) e [riferimenti](docs/interferenze-offset-collettore.md). Trapunta 54,70→9,15 s, 219 cucitura 7,09→0,30 s. Nodo comune. Part23 1,554→1,327 s, Hook 10,368→4,826 s, Bottle O18 28,248→20,558 s. Loft/offset B-rep=. Collettore, operandi e prese E14+ OK riaperto. E14− ed E3+ R45 gradino E39, 4,70 mm. Linux app, runner, 720K 218 cuciture 46 pose e griglia, 8 loft, 21 CT, mappa OK. 33 PRT OK, ±3% 148/154, 92→36 errori. Aperti R45, R18 Esercizio269 e Filettatura 3 Valvola. forgecad-release/verifica-priorita-31/.

31/12 [PompaGhisa](docs/indice-kernel-adattivo.md). Inclusa come 34° PRT nei controlli ±3%. 33/33 nominali, 6/8 varianti OK. E7± apre 1,23 mm su Schizzo 5, vincolo mancante. Copia con coincidenza e appoggio Schizzo 12 su E7, 8/8 OK, volumi nominali identici. Sweep 33, disaccordo UV al giunto NURBS. fk_tessellate allinea la coordinata costante dopo verifica 3D, diagonali sulla punta. Copia, CPU/CUDA 3 qualità 0 invertiti in cavità, contorni e solido intatti. test_tessellate, Linux Release app e runner, 718K 14CT Qt offscreen e mappa OK. Limiti float e coni nel rapporto.

31/12 [Filettatura](docs/filettatura.md). cad_thread, cad_forge e dialogs. Preforo su cilindri con punta coassiale e bordi ad archi. Proiezione sulle facce rifilate dopo i box sovrapposti. Copia PompaGhisa, Ø6,8 → M8×1,25 su 4 fori, 12 mm e intero, due versi, solido e mesh 16/16 OK, 6,89 ms mediana calcolo. Linux Release app e runner, 39/39 CTest, Qt offscreen, angolo e volume, interferenze respinte, PRT senza cache e mappa OK. STEP quote OK, ΔV da +0,131 a +0,140 mm³. Esclusi tagli trasversali e svasature aperte.

30/12 [Piano e Loft](docs/piano-loft-pannelli.md). Inverti, quote in vista, snap associativo. Loft da Sezioni, intero, tratto o catena (112). Passo attivo, immagini in cima 150 px. Linux Release app e runner, Qt offscreen 114 OK al 100% e 150%. Mappa OK. CTest 124/124 alla ripetizione, un primo errore di chiusura pannello non riprodotto. Hardware e altri OS non provati. Integrazione 8c4668c 35/35, 33 PRT, 149/154. 150% OK Full HD, limite 533 px. 269 esterno R18 12/14.

30/12 [219](docs/regressioni-219.md) [±3%](docs/varianti-prt.md) [G/O](docs/ultimi-prt.md) [12](docs/dodici-variazioni.md) 149/154 716K 20CT. [R18](docs/raccordo-18.md) 112/113 33/33 147/154 R1, R0,8 OK 717K 10CT. 31/12 Valutazione sui rapporti, senza nuovi test. In 16/33 PRT la stessa lavorazione assorbe >50% in entrambe le build. Verificare intento dopo modifica.

29/12 [L](docs/sformo-verifiche.md) [269](docs/booleane-tangenti.md) [382](docs/volumi-382.md) [3285](docs/svuota-3285.md) [39](docs/raccordo-39.md) [M](docs/massa-nurbs.md) [26](docs/verifica-volumi-26.md) [Trim T](docs/schizzo-tagli.md) 26/26 715/715 Linux T480 Qt210 PRT23= [Anelli](docs/consolidamento-kernel.md#svuota-su-anelli-di-raccordi) c7c11bc CI OK. /tmp −14 GiB, verifiche-tmp-29.tar.zst senza ELF.

27/12 [Stress](docs/consolidamento-kernel.md) 13/14. PRT23 32→23, Scatola17/17. Sweep38+220 OK. 10k OK, 10k 6→0 ×3. L304+GL. Prec.6480×5 L24CT no GUI. CI 0f9758d 4/5 R4 143. [R→Sformo](docs/sformo-verifiche.md) 16→48/48, Qt4 STEP/PRT48 256×2. Mitra/apici, G1 50/50. 313/410, 52 nonconv. 954/1254, 916 completi. L653K/34CT. V5 rb1616 G937 V9 E2 384/570 V10 T11 66/66. 4576/6480+36/72. 44+16. L685K 305+GL Qt SAN PRT23=18err.

30/12 [Smusso](docs/smusso.md). Unificato con Raggio, 4 schede, gruppi, anteprima manuale, vertici a zero e lamine incrociate. Formato 113. Conico corretto, taglio rettilineo e distanza lungo il bordo. Release Linux, 21 sezioni, 47/87 mm³, 62+7 kernel, 38 CTest, Qt offscreen e mappa OK. Mouse e altri OS non provati. [Raggio 26/12](docs/raggio-selezione.md) Cesto e miniature, Linux 73+1 CT, GL virtuale.

26/12 [Taglia superficie](docs/taglia-superficie.md). 107–109 più corpi, Conserva/Elimina e rifilo strumento, 255 combinazioni OK. Raccordo.prt ripristinava 6 corpi futuri a 7/21. Contesto storico e strumenti filtrati. Linux Qt offscreen 20/21 passaggi, 4/6 parti e Annulla OK. 65 CT (test_viewport -O0), mappa OK. No fisico/Mac/Win.

[Dividi, Loft e conchiglia](docs/history/claude-prima-prestazioni-31.md). [Frecce, CI e pacchetti](docs/history/claude-frecce-ci-2026-12-31.md). [Filettatura e aree](docs/history/claude-prima-piani-2026-12-30.md). [Verso 24/12](docs/history/claude-prima-219-2026-12-30.md). [Stabilità, Bottle2, velocità, collettore, assiemi e rendering 13–24/12](docs/history/claude-prima-divisione-2026-12-25.md).
[Anteprime e verifiche fino al 12/12](docs/history/claude-anteprime-2026-12-22.md).
[Verifiche di novembre](docs/history/claude-verifiche-novembre-2026.md).

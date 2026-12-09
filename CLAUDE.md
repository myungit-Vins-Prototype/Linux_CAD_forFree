# CLAUDE.md — memoria operativa ForgeCAD

**09/12/2026**.

[Cronologia](docs/history/claude-2026-11-02.md); [prima di Part23](docs/history/claude-prima-part23-2026-11-14.md).

## Regole permanenti e decisioni

- **17/11: utente autorizza commit/push delle modifiche accumulate, poi proseguire la review.**
- Italiano, nessun `codex` nei nomi dei branch. Solo `main`. 26/11: 9 commit fino a `7de866c`.
  `solver-mesh-gpu` archiviato 30/10. CUDA/Metal opzionali.
- Aggiornare a traguardi e risposta, conservare prove/limiti. **~200 righe, ≤16KiB e ≤10 interventi**. Dettagli in `docs/`.
- Kernel generale, nessuna eccezione per CAD/spigoli.
- **Geometria esatta** in `double`: curve analitiche/NURBS e B-rep. Mesh, campioni, pixel, `float`, `QVector3D` solo per display/pick. No booleane/CSG, misure o volumi su mesh.
- Kernel di produzione unico in `kernel/`, `ForgeCad::Kernel`, C++17 senza Qt/OCCT, anche per STEP/IGES. OpenCASCADE
  opzionale solo in `kernel/occt_tests`, escluso da dipendenze/flag app.
- Tolleranze: seguire [politica unica](docs/tolerance-policy.md), `kernel/fk_precision.h` e `cad_kernel.h`. Distinguere
  risoluzione, connessione, fit e budget locali; non aumentare tolleranze o indebolire test per nascondere errori.
  La genealogia e i riferimenti topologici devono restare espliciti: non riassociare automaticamente per sola vicinanza.
- Preservare file/enum persistite. Moduli mirati `cad_*`/`kernel/fk_*`, coordinatori compatti. Stile Qt, membri con `_`, 4 spazi, graffa in riga.
- Prove su copie, originali/processi intatti. Citare build.

## Stato implementato

Qt6 2D/3D, bgfx Metal/Vulkan NVIDIA, ripiego GL3.3. MacOsCad/overlay/Simmetria, 2550 mesh 1,63 GiB, P95 61/101 ms. [Prove](docs/viewport-performance.md).

| Area | Moduli e comportamento attuale |
| --- | --- |
| Interfaccia | `forgeCad2026_gui*`, `dialogs*`, `storyboard*`: pannelli compatti, stile conservato, Vincoli autonomo. VK depth/stencil risolve crash NVIDIA. Quadro8× resize/conferma Estrusione/Rivoluzione OK. D3D11 2CT Wine/DXVK, 3D/schizzo Windows OK (utente). [Prove](docs/viewport-performance.md). |
| Vista e anteprime | `forgeCad2026_viewport*`, `cad_display_cache*`: camera/picking/render/passate separati. Anteprime asincrone cancellabili, riuso B-rep alla conferma. Cache CPU/GL con rilascio. GPU mirata. Sezione 3D: anelli, angolo modificabile, snap Shift (3CT/Wayland). |
| Schizzi e vincoli | `cad_types.h`, `cad_constraints*`, `cad_sketch_refs*`, `cad_expression*`: 2D/3D, cerchio3/asole/punti, polilinee, solver. Prima quota: omotetia locale su tracce piane, cache fisse, inquadratura/Undo. Trapezio 1,74→50 e 6 CTest OK. Snap univoci a piani/assi/bordi/curve, cache nascoste, conversioni conservate, costruzione opzionale fuori modifica. Priorità quote alle entità locali visibili. |
| Solidi e superfici | `cad_forge*`, `kernel/fk_*`: primitive, estrusione (anche fino al prossimo corpo), rivoluzione, sweep/loft, booleane, sformo, svuotamento/spessore, filettatura, cucitura, taglio/estensione, reti U/V e poli NURBS. Estendi apre il pannello prima della scelta dei bordi. Raccordi costanti, conici, variabili e tra facce; percorsi tangenti con leggi indipendenti e maniglie R. |
| Storia e genealogia | `cad_history*`, `cad_element_names*`, viewport e storyboard: schizzi/piani autonomi, riordino, rollback, soppressione, riparazione e Undo/Redo. Specchi/ripetizioni: evento unico, corpi separati, esclusioni, identità e dipendenze. Maniglia ferma in modifica, calcolo al cursore. 5 test OK. |
| Documenti | `cad_document_io*`, `cad_document_read*`, `cad_native_revisions*`, `cad_workspace*`: `.prt` FCAD88 (87:posa/texture;86:HDRI;85:materiali;84:tagli curva;83:fianchi;82:costole;81:celle;80:pori;79:ponte;78:chiusure;76:rifilo;75:spline;74:TPMS;73:giroide;70:ellisse per estremi); Zstandard dal 56 e lettura legacy zlib. Definizione/cache distinte, salvataggio atomico, recupero e lock. Check-out/in, ripristino, rilascio e recupero catalogo. |
| Tavole 2D | `cad_drawing_*`: `.drw` multifoglio, viste proiettate/ausiliarie/dettagli/interrotte, sezioni composte/locali (contorno/profondità), centri sui bordi, scale, quote/tolleranze, datum/GD&T, badge persist., rugosità Ra/Rz, PDF vettoriale. Agganci esatti/genealogia, migrazione senza cache compatibile. `.drwt`: opzioni tavola condivise, predefinito per formato/orient. Rel/3CT/mappa/push. |
| Scambio e analisi | `kernel/fk_step*`, `fk_iges*`, `fk_exchange*`, `fk_mass*`: STEP/IGES propri, esportazione STL/OBJ, misure/massa, zebra e curvatura. Parsing numerico senza dipendenza dal locale, limiti su cicli/profondità/dimensioni in ingresso. |

## Build, prove e documentazione

CMake ≥3.21, C++17, Qt6 Widgets/OpenGL/OpenGLWidgets, GL, zlib/zstd. [README](README.it.md), [CI](docs/ci.md).

```sh
cmake -S . -B forgecad-release -DCMAKE_BUILD_TYPE=Release -DFORGECAD_BUILD_VIEW_TESTS=ON
cmake --build forgecad-release --parallel 2
ctest --test-dir forgecad-release --output-on-failure
./forgecad-release/kernel/forgekernel_tests Shell
./forgecad-release/forgecad
```

- `FORGECAD_BUILD_OCCT_TESTS=OFF`: esclude confronti/`forgekernel_tests`; test indipendenti attivi.
  Se OCCT assente: avviso e confronti saltati. `FORGECAD_ENABLE_CUDA=OFF`: CPU. Opzioni CMake/README.
- **17/11:** test mirati; UI per modifiche/dipendenze/regressioni pertinenti. Offscreen ≠ verifica GL. Annotare piattaforma/esito.
- 17/11: compilazioni/analisi seriali; in `/tmp` ripulire solo ELF/archive ricreabili, conservare sorgenti/CAD/log/prove.
- Release `forgecad-release/forgecad`: CUDA/RTX3000 VK da `e7b7948`, EGL Mesa 21/11 OK. Esclusi backup/cache Python.
- Mappa: `AGENTS.md`, [procedura](docs/architecture/README.md).
- [roadmap](docs/roadmap.md), [schizzi](docs/sketch-tools.md),
  [storia](docs/storyboard-history.md), [tavole/revisioni](docs/drawing-revisions-study.md),
  [prestazioni](docs/viewport-performance.md), [review](docs/code-review-2026-11-15.md).

## Limiti aperti

- Ripetizioni lineari/circolari variabili, anche Corpo intero. Quote dirette, rebuild isolato, codec=. Primitiva/estrusione/esclusioni/salvataggio/Undo/pannello Wayland OK.
  [Uso](docs/ripetizioni-variabili-2026-11-04.md), [Girante](docs/girante-variazioni-2026-11-13.md).

- Svuotamento `Superfici.prt`: originali aperto/chiuso0,5/1mm verificati. Fixture scalata2,5, anche ruotata0,42, ora
  riesce a1,25mm con proiezione UV corretta; aperto aggiuntivo PASS, limite ai casi provati.
  [Prove e costo](docs/review-k10-offset-pose-2026-11-17.md).
- Unione `Flacone3`, Corpo1/4: RAW attuale PASS nei due ordini sugli stessi record storici; inverso con connessione
  tollerante1,475e-7. Recupero app conservato; nessuna garanzia globale. [Prove](docs/review-boolean-order-tabs-2026-11-17.md).
- Raccordi liberi, sformo generale, collasso dei raccordi nello svuotamento e alcune geometrie di contorno apparente restano
  limitati ai casi verificati. Le reti U/V sono celle Coons G0, non una superficie Gordon globale G1/G2. I controlli
  campionati dei poli non certificano l'assenza globale di auto-intersezioni.
- Riferimenti 57–59 indistinguibili dalle cache automatiche nascosti fino a riconversione. La promozione conserva i vincoli senza duplicarli. Per migrare tavole senza cache aprire prima con
  la geometria storica e salvare la tavola migrata; riferimenti assenti o spostati possono richiedere verifica, senza
  riaggancio per prossimità.
- Review del 2 novembre: B8 irrobustito e verificato con reingresso iniettato, senza evento normale riprodotto;
  Orfane/semplificazioni proposte. GL/pan Wayland/XCB; macOS/altri Qt/OCCT e CI storiche non ricertificati.
- Accelerazione: 10× globale non dimostrato. Lock cooperativi, senza autenticazione di rete. ZIP x64/runner, Wine/DXVK PASS.
  VM RTX3000 D3D11/Venus 1352×926/4×: 68,5–71,3/61,7 fps. 2550 1319×933/8×: VM 33,03/56,78, Linux Vulkan 60/62,49.
  5/12 7750 P630 eDP, RTX3000 IOMMU2/FLR, ISO26H2 SHA256 OK. Win11 Pro, backup XML/UEFI/TPM.
  VFIO/KWin RTX. SPICE. vgpu3d 1.0.26313.18562 OK, TrustedPublisher creato. qcow2 /var/lib/forgecad-win11.

- Snap Intersezione: app/11CT/Wayland/Undo/codec/mappa586-8138 OK, fixture legacy.
  [Dettagli](docs/snap-intersezione-2026-11-04.md). Divisione facce coincidenti rinviata.
- ComplexSurfaceLofting S5/16/codec64, L10 poli/catene. Fill .95→.39/G2/8CT/17. S2–S6 .243+ULP cad_sketch_refs Rel/14CT/PRT/mappa, Converti H/C. [Loft](docs/loft-corrispondenze-2026-11-04.md).
  9/12 Cucitura16, 1mm opposto in 4,3s/14F. UV e bordi offset. Rel separata, UI offscreen, PRT/18 test/mappa.
  Tavola Loft. HLR .005 e snap NURBS, codec15/31. Quota 101,04 mm ricollegata nell’ultima copia, ID/posizione=. Rel dal menu verificata, 7 suite, UI e mappa OK.
  Hook: pieghe/unione/codec65, punta G1, influenza25% riduce rigonfiamento, limiti pezze OK. [Dettagli](docs/loft-hook-2026-11-04.md).

## Interventi recenti

09/12 Sformo `cad_draft_analysis`: asse/normale/vettore, verso/soglie, intervalli per faccia. Raggi B-rep campionati sul singolo solido, lamine solo angoli. Riquadri piani con tolleranza lineare. Release/3CT/Wayland GL/QRhi/bgfx Vulkan OK. Icona 4 zone/palette, 16/24/36px nei due temi. Mappa 919/13188 e collegamenti OK.

08/12 Senza nome.prt: R12 Y±24→±12, rifilo/cache22, 30 kernel/cache/mappa. E20 R1,5 val.5: chiusura tangente piano-toro (fk_blend_surface), Rel/45 kernel/mappa, ±prop./cache, SHA=. A–A .drw: F3 tangente, parità piana fk_classify. Rel/5CT/PDF/mappa, tratteggio, SHA=. E16: HLR verticale, Rel/4CT/PDF/mappa, SHA=, push.

6/12 Raccordo/Smusso faccia+preselez.,5CT. 8/12 F0: destro da F32, Rel/PRT/2UI/mappa. Spigoli/rif.: giallo storyboard hover/clic. VK pixel/2UI/mappa OK; Metal da codice. Estratte sopra schizzi GL/bgfx, Taglia multit.84, Loft S·C/snap/area trasp./freccia, 8CT Wayland/mappa. Spline: frecce viola 3px. Picker 2D: piano/codec, 6CT/VK Wayland. Picker 3D: piano, rimappa/codec, Rel/5CT/mappa.
7/12 R88 bordi/BVH VK/EGL/M1 VK512~32s 35→23→1ms; R87 M1 OIDN76,3/77,7s zoom/IJKL, ibrido512 VK23,26→21,93s/M1 74,50→48,43s; R89 HDRI/PT48 VK/EGL,FBO/rientro CAD; R90 luci/drag/PRT/raster/PT/ibrido VK/EGL/mappa, coll.86 OIDN512 OK. Corpi/pick VK/EGL,icone/storia. Bordi bgfx 1–6px (3VK/2GL), schizzi +1, occlusione/bias subpx/colori distinti. VK150%/EGL/mappa. PT nero senza HDRI/foto/piano; VK/EGL/OIDN.

1/12 c2f6257 QRhi ARGB,selez.,ribbon/6 analisi GL/VK,U/V. Loft42%,U/V8 a riuso (11/13).
Ciotola 2schede/MSAA8 49→17ms,R47 8562△/4,46→3,01GiB/0,49s. Mesh fuori paint; sezione GL/VK OK.
2550 Quick VK60fps,rip.197ms (GL163/QRhi350),RAM/VRAM3,42/2,11GiB,picco7,01. Ibrido60fps,R47 GL/VK U/V OK.
GL baseline. 4/12 Inspector GL/QRhi: 966f/0upload-tess, diretto2550 stop, mappa. R47 riuso B-rep/mesh. Pannelli GL/PNG. Raccordi Ciotola OK7,75s, B-rep=, 8CT/mappa. [Prove](docs/viewport-performance.md).
[Avvio e limiti](README.it.md#renderer-del-viewport).
5/12 K10.6/Vincoli/Taglia/Ellisse 9CT, CI `e7b7948` ✓. Taglio22→4,+20/10CT/mappa. Punti/fianchi83,16CT/mappa; +20,25CT/pick/mappa. +20 Ponte/3D/legacy/quartili/grado/16CT. 8/12 K10.6/6CT,Ponte17,Lamine20/12CT. 9/12 Alias20/12CT/mappa. Lamine legacy/tavole79,20CT/mappa.
29/11 Ciotola da foto: loft 24 nervature, 1 solido senza cache.
21/11 [Viewport](docs/diagnostica-errori-viewport.md): clipping/frecce/AA, Wayland100/150%/4CT.
21/11 [Superfici_Riv_Tut](docs/review-superfici-riv-tut-2026-11-21.md): R15 2–4mm, Spessore108/0 liberi, Offset cucito36/20, copia2,5mm riaperta. 11 test kernel, Offset16 e quadratura OK.
21/11–1/12 [Review](docs/review-generale-2026-11-20.md) Rifilo/Cuci/F8/Cesto×6. [Stato](docs/review-punti-aperti-2026-11-17.md) Tavole53,K10.2 gr21/pelli, K10.4 fasi/rami, K10.5 168/Q12R/pelle/96/gr8/SAN. 33CTest/3audit. Taglia/Estendi16/16,Raccordi63/63,spline/6. K10.6 U3/V2–3,514,Y4CT/SAN;fori11,obl.6,raz.20/6CT/6SAN. Trim20+4;segno/subULP/Sturm49264;30C/15Q,8CT/14SAN. ×10 Q4/5,parz.,16385/rett.,8CT/17SAN. Q5/6/Möbius,4CT/24SAN;Q7-12×50/20C/S,piani12/pro6C/3×10/20N. CI2fix/494/CI. Estr.riuso/alias,16CT/13SAN/GL. RAM1024:Qt5,55MB;schede+0,52–0,56MB. UI:serie/tema/PDF9CT,estr6→4,assi2px,RSS1024. F31/35F,UV∞28CT/28SAN. K10.2 gr9. Nodi:7CT/3SAN/app. Unione 3–5, massa, R0,5, snap Alt.
[TPMS/celle](docs/roadmap.md#celle-curve-perforate-su-solidi-b-rep) App4 5113f/7–8s. P1,819643/D0,22/L2/2anelli/prt. Toro360°, SLS/N/mm, Bool4225 15,63→9,83s. `c9e07a4`: app Release/25 kernel.
17/11 CI 18d0adc→78d7268 Linux/macOS PASS. K10 numerico e carrier a quota affine, separabili/obliqui anche a rango incerto e istanziati: app/mappa/8CTest/36globali/26SAN PASS. [Prove](docs/review-k10-quota-zero-toro-2026-11-18.md).
18/11 Cesto: offset4CTest PASS. Spessore 2mm interno su Cucitura11 originale, 85facce/3asole, copia rigenerata. Shower5CTest PASS. Giunto R7: fasce0,05mm, R0,02 e Spessore2 PASS. [Offset](docs/review-cesto-offset-2026-11-18.md), [Spessore](docs/review-cesto-spessore-2026-11-18.md).
18/11 PRE9 Proiezione: reset picker/pulsanti/istruzioni al cambio modo. Baseline FAIL, app/2 test UI PASS. 35 rilievi.
[Numerico](docs/review-k10-underflow-2026-11-17.md), [carrier](docs/review-k10-carrier-globale-2026-11-17.md), [CI](docs/review-ci-repair-2026-11-17.md).

UI11 menu cache/ribbon 13/17→17/17 app/tema/mappa, K10 parz.34. 8/12 Compatta nel menu, riquadro in modifica. Rel/2UI/VK/mappa.
[Menu](docs/review-ui11-menu-cache-2026-11-17.md), [aperti](docs/review-punti-aperti-2026-11-17.md).
[Archivio](docs/history/claude-prima-riparazione-ci-2026-11-17.md).

Q/E17/11 app/6CT/59/52+SAN/ledger4/Fraction/mappa. [Q](docs/review-k10-pcurve-razionali-2026-11-17.md), [E](docs/review-k10-edge-razionali-2026-11-17.md).

Carrier ist.17/11:app/6CTest/46mirati+SAN/Fraction/mappa PASS. [Rapporto](docs/review-k10-carrier-istanze-2026-11-17.md).

Mapping nonPlane17/11: app/8CTest/40mirati+SAN/API+Fraction52/mappa PASS; cap invariati,K10parziale.
[Rapporto](docs/review-k10-mapping-nonplane-2026-11-17.md).

Flacone3 RAW2/2,schede/tema Wayland PASS;limiti nel rapporto.
[Prove](docs/review-boolean-order-tabs-2026-11-17.md).

Offset/Superfici17/11 posa/scala/aperto,cap invariati: app/21CT/483kernel/19SAN/Fraction/mappa. [Prove/limiti](docs/review-k10-offset-pose-2026-11-17.md).

K10 carrier2/3 raz.17/11:app/16CT/483kernel/67SAN/Fraction18fin/avvio/mappa.
[Prove](docs/review-k10-carrier-razionali-2026-11-17.md).
K10 nonISO: app/22CTest/55mirati+SAN/Fraction/mappa PASS. [Prove e limiti](docs/review-k10-noniso-2026-11-17.md).

16–17/11 [API](docs/review-legacy-api-2026-11-16.md), [UI9/UI10](docs/review-ui-colori-api-2026-11-16.md),
[CI Linux/macOS](docs/ci-sheet-join-2026-11-16.md), [K10](docs/review-k10-boundary-2026-11-16.md),
[Mitre](docs/review-k10-mitre-2026-11-16.md), [giunti](docs/review-k10-sheet-join-2026-11-16.md),
[Mapping UV](docs/review-k10-mapping-uv-2026-11-16.md), [UI8](docs/review-theme-tabs-2026-11-16.md).

16/11 K12 cavità R0,5 OK, stessi budget; app/34CT/8varianti/6regressioni/SAN/Wayland/Fraction OK.
[Audit734fin campionato e stato storico](docs/review-blend-cavity-2026-11-16.md).

K10 Helix/orfane, cucitura/PRE8: app/Wayland/SAN/Fraction/mappa OK.
[Elica su faccia](docs/roadmap.md#elica-su-una-faccia-di-rivoluzione) F1 altezza 3/3, pannello app/4test/mappa.
[Helix](docs/review-k10-helix-orphans-2026-11-16.md), [cucitura](docs/review-k10-sew-preview-2026-11-16.md).

UV/PRE7: Plane e picker corretti e verificati; [prove e limiti](docs/review-k10-uv-preview-2026-11-16.md).

Supporto.prt/K11: Corpo2/3 e tre corpi uniti, app/24CTest/38Boolean/78sanitizer PASS;
Output UUID nuovo, input SHA79887e91; originale70e4ec5c non ricertificato.
[Dettagli e limiti](docs/supporto-booleana-2026-11-16.md).

[PRE5/PRE6/UI2](docs/review-preview-unification-2026-11-16.md): 11 runner, app/24CT/Wayland.
[Ellisse per estremi](docs/ellisse-estremi-2026-11-16.md): 3 clic, 4 quote/vincoli, codec70; app/24CT/SAN/Wayland/GL/mappa.

[Review iniziale: sweep/vincoli, schede e tavole](docs/history/claude-prima-carrier-globale-2026-11-17.md).

Archivi precedenti: [Part23/raccordi/storyboard](docs/history/claude-prima-review-next-2026-11-15.md),
[contorno apparente](docs/history/claude-prima-sweep-review-fix-2026-11-15.md),
[riferimenti/anteprime](docs/history/claude-prima-schede-2026-11-14.md),
[Applicatore4, poli, memoria, KnifeHandle e quote2D](docs/history/claude-prima-review-2026-11-15.md).

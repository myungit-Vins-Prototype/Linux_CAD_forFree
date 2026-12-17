# CLAUDE.md — memoria operativa ForgeCAD

**15/12/2026**.

[Cronologia](docs/history/claude-2026-11-02.md); [prima di Part23](docs/history/claude-prima-part23-2026-11-14.md).

## Regole permanenti

- **17/11: commit/push approvati, poi review.**
- Italiano, solo `main`, no `codex` nei branch. 14/12 142 file, EOF cad_assembly_display.h, no test. ef9a8e3,6b79499 main. Quota3D 9CT Linux,Mac 1→144px utente OK. `solver-mesh-gpu` arch. 30/10. CUDA/Metal opzionali.
- Per delegare, usare agenti della famiglia Sol (preferito GPT-6.2 Sol).
- A traguardi/risposta: prove/limiti. **~200 righe, ≤16KiB e ≤10 interventi**. `docs/`.
- Kernel generale, senza eccezioni CAD/spigoli.
- **Geometria esatta** in `double`: curve analitiche/NURBS e B-rep. Mesh, campioni, pixel, `float`, `QVector3D` solo per display/pick. No booleane/CSG, misure o volumi su mesh.
- Unico kernel in `kernel/`, `ForgeCad::Kernel`, C++17 senza Qt/OCCT, anche per STEP/IGES. OpenCASCADE
  opzionale solo in `kernel/occt_tests`, escluso da dipendenze/flag app.
- Tolleranze: seguire [politica unica](docs/tolerance-policy.md), `kernel/fk_precision.h` e `cad_kernel.h`. Distinguere
  risoluzione, connessione, fit e budget locali; non aumentare tolleranze o indebolire test per nascondere errori.
  Genealogia e riferimenti topologici espliciti, senza riassociazione per sola vicinanza.
- Preservare file/enum. Moduli `cad_*`/`kernel/fk_*`, coordinatori brevi. Qt, membri `_`, 4 spazi, graffa in riga.
- Test su copie. Originali/processi intatti. Citare build.

## Stato

Qt6 2D/3D bgfx Metal/Vulkan NVIDIA, GL3.3. MacOsCad/overlay/Simmetria, 2550 mesh 1,63 GiB, P95 61/101 ms. [Prove](docs/viewport-performance.md).

| Area | Moduli e comportamento attuale |
| --- | --- |
| Interfaccia | `forgeCad2026_gui*`, `dialogs*`, `storyboard*`: pannelli compatti, stile conservato, Vincoli autonomo. VK depth/stencil risolve crash NVIDIA. Quadro8× resize/conferma Estrusione/Rivoluzione OK. D3D11 2CT Wine/DXVK, 3D/schizzo Windows OK (utente). [Prove](docs/viewport-performance.md). |
| Vista e anteprime | Viewport CPU/GL, pick, anteprime async, riuso B-rep. Sezione 3D anelli/angolo/Shift 3CT Wl. [Bordi](docs/viewport-performance.md) 3 cilindri GL/VK, 4 colori×2 zoom 11CT. 16/12 overlay 3D anticipato→sync bgfx. VK e Metal M1 135 coppie/21CT ciascuno. Dock OK. |
| Schizzi e vincoli | cad_types/constraints/sketch_refs/expression, 2D/3D, cerchio3/asole/punti, polilinee, solver. Quota1 omotetia piana, cache fisse, vista/Undo, trapezio 1,74→50/6CT. Snap piani/assi/bordi/curve, cache nascoste, conversioni, costruzione opzionale fuori modifica. Quote prima su locali visibili. 14/12 sketchThroughBodies polilinea RTX VK50/100 GL6CT, via testi GDL GL/VK5CT, mappe OK. Pan VK168/10CT. 16/12 viewport: punti tondi, paint unico, cache pan/zoom. Rel VK quote 10→5,6ms, 800 tratti 103→14ms, zoom semplice variabile, 12CT/mappa [prove](docs/viewport-performance.md). Piano stile Quota, Facce/Elica/Raccordo hover/scelte senza punto. 23CT offscreen/mappa, desktop da provare. |
| Solidi e superfici | `cad_forge*`, `kernel/fk_*`: primitive, estrusione (anche fino al prossimo corpo), rivoluzione, sweep/loft, booleane, sformo, svuotamento/spessore, filettatura, cucitura, taglio/estensione, reti U/V e poli NURBS. Estendi apre il pannello prima della scelta dei bordi. Raccordi costanti, conici, variabili e tra facce; percorsi tangenti con leggi indipendenti e maniglie R. |
| Storia e genealogia | `cad_history*`, `cad_element_names*`, viewport e storyboard: schizzi/piani autonomi, riordino, rollback, soppressione, riparazione e Undo/Redo. Specchi/ripetizioni: evento unico, corpi separati, esclusioni, identità e dipendenze. Maniglia ferma in modifica, calcolo al cursore. 5 test OK. |
| Documenti | `cad_document_io*`, `cad_document_read*`, `cad_native_revisions*`, `cad_workspace*`: `.prt` FCAD e `.asm` FASM 98 (98:pavimento;97:catene piane;96:posa vincolata;95:assiemi;94:IOR;93:divisione superficie;92:quote minime; 91:quote massime; 90:luci; 89:intensità HDRI; 88:displacement; 87:posa/texture;86:HDRI;85:materiali;84:tagli curva;83:fianchi;82:costole;81:celle;80:pori;79:ponte;78:chiusure;76:rifilo;75:spline;74:TPMS;73:giroide;70:ellisse per estremi); Zstandard dal 56 e lettura legacy zlib. Definizione/cache distinte, salvataggio atomico, recupero e lock. Check-out/in, ripristino, rilascio e recupero catalogo. |
| Tavole 2D | `cad_drawing_*`: `.drw` multifoglio, viste proiettate/ausiliarie/dettagli/interrotte, sezioni composte/locali (contorno/profondità), centri sui bordi, scale, quote/tolleranze, datum/GD&T, badge persist., rugosità Ra/Rz, PDF vettoriale. Agganci esatti/genealogia, migrazione senza cache compatibile. `.drwt`: opzioni tavola condivise, predefinito per formato/orient. Rel/3CT/mappa/push. |
| Scambio e analisi | `kernel/fk_step*`, `fk_iges*`, `fk_exchange*`, `fk_mass*`: STEP/IGES propri, esportazione STL/OBJ, misure/massa, zebra e curvatura. Parsing numerico senza dipendenza dal locale, limiti su cicli/profondità/dimensioni in ingresso. STEP multibody: colori corpo persistenti. Release 8/8, 200 tinte, prova 3D e mappa OK. |

## Build, prove e documentazione

CMake ≥3.21, C++17, Qt6 Widgets/OpenGL/OpenGLWidgets, zlib/zstd. [README](README.it.md), [CI](docs/ci.md).

```sh
cmake -S . -B forgecad-release -DCMAKE_BUILD_TYPE=Release -DFORGECAD_BUILD_VIEW_TESTS=ON
cmake --build forgecad-release --parallel 2
ctest --test-dir forgecad-release --output-on-failure
./forgecad-release/kernel/forgekernel_tests Shell
./forgecad-release/forgecad
```

- `FORGECAD_BUILD_OCCT_TESTS=OFF`: salta confronti/`forgekernel_tests` come senza OCCT. Test indipendenti attivi. `FORGECAD_ENABLE_CUDA=OFF`: CPU.
- **17/11:** test/UI mirati, piattaforma/esito. Offscreen ≠ GL.
- 17/11: build/analisi seriali; in `/tmp` pulire solo ELF/archive ricreabili, conservare sorgenti/CAD/log/prove.
- Release `forgecad-release/forgecad`: CUDA/RTX3000 VK `e7b7948`, EGL Mesa 21/11 OK. Esclusi backup/cache Python. README IT/EN VK, Metal/Dock, render, OIDN/licenze. CMake VK+OIDN, RTX3000 Wl/XW OK, Mac da fonti. Commit unico.
- [Mappa](docs/architecture/README.md), [roadmap](docs/roadmap.md), [schizzi](docs/sketch-tools.md), [storia](docs/storyboard-history.md), [tavole](docs/drawing-revisions-study.md), [prestazioni](docs/viewport-performance.md), [review](docs/code-review-2026-11-15.md).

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
  VFIO/KWin RTX. SPICE. vgpu3d 1.0.26313.18562 OK, TrustedPublisher creato. qcow2 /var/lib/forgecad-win11. 13/12 qemu:///session, backup ~/.local/share/forgecad-vm/backups/qga-20261213.qg1MJR, QGA persist./ping+SPICE OK. VirtIO 0.1.302. VioGpuDod/WARP→vgpu3d ripristinato da utente, DXGI desktop FL11 vgpu_d3d11+DXVK OK. X3511 bgfx_material.frag.sc LOD0, SM5 14/14 D3DCompiler47, Fix HLSL CONST materiali/PT/RT/filtro. ZIP x64 13/12 VM Download, 2 schede/render/OIDN/64 prove OK. Linux Rel 4CT/mappa/VK Xvfb OK. Wayland bloccato e virtuale timeout frameSwapped.

- Snap Intersezione: app/11CT/Wayland/Undo/codec/mappa586-8138 OK, fixture legacy.
  [Dettagli](docs/snap-intersezione-2026-11-04.md). Divisione facce coincidenti rinviata.
- ComplexSurfaceLofting S5/16/codec64, L10 poli/catene. Fill .95→.39/G2/8CT/17. S2–S6 .243+ULP cad_sketch_refs Rel/14CT/PRT/mappa, Converti H/C. [Loft](docs/loft-corrispondenze-2026-11-04.md).
  9/12 Cucitura16, 1mm opposto in 4,3s/14F. UV e bordi offset. Rel separata, UI offscreen, PRT/18 test/mappa.
  Tavola Loft. HLR .005 e snap NURBS, codec15/31. Quota 101,04 mm ricollegata nell’ultima copia, ID/posizione=. Rel dal menu verificata, 7 suite, UI e mappa OK.
  Hook: pieghe/unione/codec65, punta G1, influenza25% riduce rigonfiamento, limiti pezze OK. [Dettagli](docs/loft-hook-2026-11-04.md).

## Interventi recenti

15/12 Assiemi [guida](docs/assiemi.md), [storico](docs/history/claude-assiemi-2026-12-13.md). Mesh residenti bgfx, pose per istanza e fallback CPU. [Prove Astina](docs/assiemi-gpu.md). Vincoli rapidi e cronologia. Release FASM99, facce planari esplicite con Distanza, suggerimenti al cursore e fisso 0 GDL. Cache flessibili e storia asincrona. 32/32 test, mappa verificata. Astina x4 fine aggancio 96–121 ms con cache, 42,46/60/60,49 fps, pausa isolata 866 ms da indagare. Cache vuota ancora circa 3 s. Piastra: anteprima vincoli concatenati corretta, Coassiale 6 e 10, 10 test OK. Copia rapida: Assieme, due riferimenti, ripeti, undo unico. Release 19/19 CTest. Copia Assieme_Piastra fine, 2 viti con coassiale e battuta riaperte OK. Vulkan RTX3000 15,86 MiB mesh a 2 e 20 copie (due fori ripetuti), 32 ms mediana e +43 MiB RSS a 20. Configurazione interna condivisa, posa esterna locale. FPS non misurati. Gizmo sezione: Normale locale, campi con ombra. application_theme seleziona numeri, quote e XYZ al clic. Test poli multi usa functionCommitButtons. Release, 20 test e mappa OK. Apertura componente: Apri in modifica da vista e albero, schede PRT/ASM o Modello locale. Release 8/8, prova 6→11 mm con fisso e copia OK, guida e mappa verificate.

13/12 Pavimento richiesto nello stesso pannello dei materiali. cad_types, cad_render_scene_assets, cad_document_io PRT/ASM98, lettura colore precedente. Menu Pavimento e stesso editRenderMaterials dei corpi. bgfx raster e RT/PT CPU/GPU, texture locale, griglia displacement opzionale, solo ombre su foto. Release Linux app e runner, 7 CTest OK, README IT/EN e docs/assiemi. Test_cad_render_materials Wayland VK OK pannello comune, annulla, Undo/Redo, rilievo e texture. Test_bgfx_material_preview e test_bgfx_path_trace VK OK. PT 240×160×12 scarto RGB medio GPU/ibrido texture 0,0011 e rilievo 0,0093 su 255. Piano sottile, rilievo 131072 triangoli, limite scena 1,5 M. Windows e Metal da ricompilare e provare. tools/generate_architecture, mappa 922/13427, chiamate renderFloorMesh nei due motori e diff --check OK.
13/12 Caustiche puntinate riprodotte su sfere. Raggio fisso insufficiente nelle zone rade. Raggio locale per ricevitore in cad_bgfx_path_cpu e bgfx_path_integrator, livelli compatti. README IT/EN. Test_trace_optics prisma e luce OK. Specchio v1 zero buchi ma RMS 17%, RT 852 vs 611 ms. Piano precalcolato 2D multiscala, mesh griglie 3D. Specchio 8888→0/16384 sotto 10%, RMS 1,16%, flusso 99,98%. Denti presenti anche a caustiche 0, Fresnel ombre su normale interpolata, verso geometrico. Test vetro liscio/spigolo OK. Release Linux RTX3000 VK 360×240×12 Abbe50 caustiche100 RT 611→576 ms PT 245→247 ms. docs/viewport-performance e PNG docs/images. 7 CTest OK. Test_bgfx_path_trace export caustiche OK al secondo giro, prima difformità tasselli, poi 3/3 suite VK complete OK. Metal/D3D non verificati. Generatore, mappa 923/13442, chiamate packFloorLight/transmittance e diff --check OK.
13/12 Ray tracing CPU/bgfx, anteprime/Metodo, PRT allora invariato. Caustiche lampade 0–400%, Abbe 7 bande. HDR per classe (sfere 5,04×, piano 19,86×). Prisma/luce 3 potenze <1%, 7 CT (griglia const), Release/VK RTX3000/ibrido. OIDN PT 720×480 tasselli intermittente ±1 anche a batch uniformi. Metal da provare. README IT/EN. texelFetch, primo hit unico, mappa compatta (prisma SHA=). Benchmark VK 360×240×48 RT −44%, PT −49%, 1 pixel ±1. docs/viewport-performance.md. Runner 12 SHA 40/40. Ottimizzazioni VK/ibrido, 4CT, mappa913/13284 OK.


11/12 U/V PRT±cache, riuso mesh/B-rep. Via QRhiWidget/GuiPrivate. bgfx nativo, Qt da QImage. Vulkan RTX/27CT/Wayland/stock/mappa. 12/12 Apri modale isolato, bgfx condiviso, Wayland489→82ms/GL/PRT/9CT/mappa. 13/12 Corpi al 100% in scena. Trasmissione, Fresnel e IOR1–3 PRT94; vecchi 1,5. Release/14CT/Wayland VK raster/PT/ibrido, UI/PRT93–94/mappa912/13279 OK; Metal da provare.
1/12 c2f6257 QRhi ARGB,selez.,ribbon/6 analisi GL/VK,U/V. Loft42%,U/V8/11–13.
Ciotola 2schede/MSAA8 49→17ms,R47 8562△/4,46→3,01GiB/0,49s. Mesh fuori paint; sezione GL/VK OK.
2550 Quick VK60fps,rip.197ms (GL163/QRhi350),RAM/VRAM3,42/2,11GiB,picco7,01. Ibrido60fps,R47 GL/VK U/V OK.
GL baseline. 4/12 Inspector GL/QRhi: 966f/0upload-tess, diretto2550 stop, mappa. R47 riuso B-rep/mesh. Pannelli GL/PNG. Raccordi Ciotola OK7,75s, B-rep=, 8CT/mappa. [Prove](docs/viewport-performance.md).
[Avvio e limiti](README.it.md#renderer-del-viewport).
5/12 K10.6/Vincoli/Taglia/Ellisse 9CT,CI e7b7948✓. Taglio22→4,+20/10CT/mappa. Punti/fianchi83,16CT/mappa; +20,25CT/pick/mappa. +20 Ponte/3D/legacy/quartili/grado/16CT. 8/12 K10.6/6CT,P17,Lamine20/12CT. 9/12 Alias20/12CT,lamine/tavole79/20CT,mappa. Ponte14/18/20/20CT,Converti22CT. Ponte 1–280 su main, Rel/31–67CT/mappa. 15/12 281–360 Ponte Rel/65–67CT/mappa, vedi rapporto. 16/12 Sformo C0, spline, coniche 112+144+96. 17/12 Reti, pieghe, isole Rel109 SAN9 +184. UV riusa mesh. Ovali, pieghe UV, carte Rel113 SAN10 Qt16 +84. Limiti docs/sformo-verifiche.md.
29/11 Ciotola da foto: loft 24 nervature, 1 solido senza cache.
21/11 [Viewport](docs/diagnostica-errori-viewport.md): clipping/frecce/AA, Wayland100/150%/4CT.
21/11 [Superfici_Riv_Tut](docs/review-superfici-riv-tut-2026-11-21.md): R15 2–4mm, Spessore108/0 liberi, Offset cucito36/20, copia2,5mm riaperta. 11 test kernel, Offset16 e quadratura OK.
21/11–1/12 [Review](docs/review-generale-2026-11-20.md) Rifilo/Cuci/F8/Cesto×6. [Stato](docs/review-punti-aperti-2026-11-17.md) Tavole53,K10.2 gr21/pelli, K10.4 fasi/rami, K10.5 168/Q12R/pelle/96/gr8/SAN. 33CTest/3audit. Taglia/Estendi16/16,Raccordi63/63,spline/6. K10.6 U3/V2–3,514,Y4CT/SAN;fori11,obl.6,raz.20/6CT/6SAN. Trim20+4;segno/subULP/Sturm49264;30C/15Q,8CT/14SAN. ×10 Q4/5,parz.,16385/rett.,8CT/17SAN. Q5/6/Möbius,4CT/24SAN;Q7-12×50/20C/S,piani12/pro6C/3×10/20N. CI2fix/494/CI. Estr.riuso/alias,16CT/13SAN/GL. RAM1024:Qt5,55MB;schede+0,52–0,56MB. UI:serie/tema/PDF9CT,estr6→4,assi2px,RSS1024. F31/35F,UV∞28CT/28SAN. K10.2 gr9. Nodi:7CT/3SAN/app. Unione 3–5, massa, R0,5, snap Alt.
[TPMS/celle](docs/roadmap.md#celle-curve-perforate-su-solidi-b-rep) App4 5113f/7–8s. P1,819643/D0,22/L2/2anelli/prt. Toro360°, SLS/N/mm, Bool4225 15,63→9,83s. 09/12 Spline con ritorno in quota: separazione polare in `fk_cellular_revolution`, grafico adeguato. Prima FAIL, B-rep esatto chiuso, Rel/26 kernel/Qt/PRT/mappa OK. 09/12 Riv.aperta: anteprima unione→lamina, tass. annullabile, Rel/copia reale 4,4ms/4Qt/mappa.

[Verifiche di novembre](docs/history/claude-verifiche-novembre-2026.md).

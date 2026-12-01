# CLAUDE.md — memoria operativa ForgeCAD

Aggiornato **1 dicembre 2026**.

[Cronologia](docs/history/claude-2026-11-02.md); [prima di Part23](docs/history/claude-prima-part23-2026-11-14.md).

## Regole permanenti e decisioni

- **17/11: utente autorizza commit/push delle modifiche accumulate, poi proseguire la review.**
- Italiano, nessun `codex` nei nomi dei branch. Sviluppo solo su `main`. 26/11 integrati 9 commit fino a `7de866c`.
  `solver-mesh-gpu` archiviato il 30/10. CUDA/Metal opzionali.
- Aggiornare a ogni traguardo e prima della risposta finale; preservare le altre chat e distinguere
  implementato/verificato/sperimentale/proposto con prove e limiti.
- **Circa 200 righe, massimo 16 KiB e 10 interventi recenti**. Aggiornare le voci tematiche;
  dettagli in `docs/`/archivio, senza log grezzi o comandi ripetitivi.
- Correzioni generali del kernel; niente regole per singoli CAD/spigoli.
- **Geometria ingegneristica esatta**: coordinate e calcoli in `double`, curve analitiche/NURBS e solidi B-rep. Mesh,
  campioni di display, pixel, `float` e `QVector3D` servono alla visualizzazione/selezione, mai a booleane, misure o volumi.
  No CSG su mesh.
- Un solo kernel di produzione: `kernel/`, namespace `ForgeCad::Kernel`, C++17 puro senza Qt e senza OCCT. Anche STEP/IGES
  usano il kernel proprio. OpenCASCADE è facoltativo e confinato ai test di confronto in `kernel/occt_tests`; non deve
  entrare nelle dipendenze o nei flag dell'app.
- Tolleranze: seguire [politica unica](docs/tolerance-policy.md), `kernel/fk_precision.h` e `cad_kernel.h`. Distinguere
  risoluzione, connessione, fit e budget locali; non aumentare tolleranze o indebolire test per nascondere errori.
  La genealogia e i riferimenti topologici devono restare espliciti: non riassociare automaticamente per sola vicinanza.
- Conservare compatibilità dei documenti e valori delle enum persistite. Codice nuovo in moduli mirati `cad_*`/`kernel/fk_*`,
  evitando di ingrandire i coordinatori. Stile Qt, membri con `_`, quattro spazi e graffa sulla stessa riga.
- Prove su copie congelate, senza modificare CAD originali o chiudere processi utente. Eseguibile aggiornato solo dopo build; riaprire l’app.

## Mappa essenziale e stato implementato

CAD parametrico 2D/3D Linux/macOS, C++17/Qt6/GL3.3 Core. Finestra `PdfWindow`; legacy esclusi: `pdfReader.c`, `pdfView.c`, binari PDF.

| Area | Moduli e comportamento attuale |
| --- | --- |
| Finestra e interfaccia | `forgeCad2026_gui*`, `forgeCad2026_dialogs*`, `forgeCad2026_storyboard*`: ribbon, menu, Fusion chiaro/scuro/desktop persistente, pannelli incorporati agganciabili sinistra/destra o liberi, altezza piena opzionale e preferenze persistenti. |
| Vista e anteprime | `forgeCad2026_viewport*`, `cad_display_cache*`: camera, picking, rendering e passate separati; anteprime asincrone cancellabili e riuso del B-rep pronto alla conferma. Cache CPU/GL con rilascio. GPU mirata. Sezione 3D: anelli, angolo modificabile, snap Shift (3 CTest e Wayland). |
| Schizzi e vincoli | `cad_types.h`, `cad_constraints*`, `cad_sketch_refs*`, `cad_expression*`: 2D/3D, cerchio3/asole/punti, polilinee, solver. Prima quota lineare: omotetia locale su tracce di piano, cache fisse, inquadratura/Undo. Trapezio 1,74→50 e 6 CTest OK. Snap univoci a piani/assi/bordi/curve, cache nascoste, conversioni conservate, costruzione opzionale fuori modifica. Priorità quote alle entità locali visibili. |
| Solidi e superfici | `cad_forge*`, `kernel/fk_*`: primitive, estrusione (anche fino al prossimo corpo), rivoluzione, sweep/loft, booleane, sformo, svuotamento/spessore, filettatura, cucitura, taglio/estensione, reti U/V e poli NURBS. Estendi apre il pannello prima della scelta dei bordi. Raccordi costanti, conici, variabili e tra facce; percorsi tangenti con leggi indipendenti e maniglie R. |
| Storia e genealogia | `cad_history*`, `cad_element_names*`, viewport e storyboard: schizzi/piani autonomi, riordino, rollback, soppressione, riparazione e Undo/Redo. Specchi/ripetizioni: evento unico, corpi separati, esclusioni, identità e dipendenze. Maniglia ferma in modifica, calcolo al cursore. 5 test OK. |
| Documenti/revisioni | `cad_document_io*`, `cad_document_read*`, `cad_native_revisions*`, `cad_workspace*`: `.prt` FCAD79 (ponte/Ciotola E1,2; 78:chiusure tangenti; 76:rifilo; 75:spline; 74:TPMS; 73:giroide; 70:ellisse 4 estremi; 69:contorni; 68:nomi; 67:precisione; 66:piani; 65:loft; 64:corrispondenze; 63:variazioni); Zstandard dal 56 e lettura legacy zlib. Definizione e cache B-rep/mesh distinte, salvataggio atomico, recupero, consultazione concorrente e lock della modifica. Check-out/check-in, ripristino, rilascio coordinato e recupero catalogo. |
| Tavole 2D | `cad_drawing_*`: `.drw`, viste proiettate/ausiliarie, sezioni composte/locali con contorno e profondita’, centri sui bordi scelti, dettagli e viste interrotte, più fogli, scale foglio/vista, quote e tolleranze, datum/GD&T, badge persistenti, rugosità Ra/Rz e PDF vettoriale. Agganci alle geometrie esatte e nomi genealogici; portabilità senza cache del modello nei casi migrabili. |
| Scambio e analisi | `kernel/fk_step*`, `fk_iges*`, `fk_exchange*`, `fk_mass*`: STEP/IGES propri, esportazione STL/OBJ, misure/massa, zebra e curvatura. Parsing numerico indipendente dal locale, controlli di cicli/profondità e dimensioni dei dati importati. |

## Compilazione, verifiche e documentazione

CMake ≥ 3.21, C++17, Qt6 Widgets/OpenGL/OpenGLWidgets, OpenGL, zlib/zstd. [README](README.it.md), [CI](docs/ci.md).

```sh
cmake -S . -B forgecad-release -DCMAKE_BUILD_TYPE=Release -DFORGECAD_BUILD_VIEW_TESTS=ON
cmake --build forgecad-release --parallel 2
ctest --test-dir forgecad-release --output-on-failure
./forgecad-release/kernel/forgekernel_tests Shell
./forgecad-release/forgecad
```

- `FORGECAD_BUILD_OCCT_TESTS=OFF`: niente confronti OCCT/`forgekernel_tests`; restano i test indipendenti.
  Senza OCCT i confronti sono saltati con avviso. `FORGECAD_ENABLE_CUDA=OFF`: build CPU; altre opzioni in CMake/README.
- **17/11, richiesta utente:** test mirati all’area modificata; ripetere UI solo per modifiche UI, dipendenze coinvolte
  o regressioni concrete, non sistematicamente durante il lavoro kernel. Qt offscreen non certifica OpenGL.
  Distinguere piattaforma, skip, prove correnti, storiche e riferite dall'utente.
- 17/11, memoria: compilazioni/analisi seriali; ripulire solo ELF/archive ricreabili degli staging `/tmp` conclusi;
  conservare sorgenti, CAD, log e prove.
- App Linux: `forgecad-release/forgecad`; riaprirla dopo la build e verificare il collegamento effettivo.
  21/11 avvio EGL ripristinato: modulo NVIDIA e librerie riallineati dal riavvio; rimossa la forzatura del driver. Wayland/Mesa verificati.
  Non attribuire vecchi hash/test al nuovo HEAD.
- Architettura: prima delle modifiche consultare descrizioni e connessioni fra funzioni in `docs/architecture/index.html`/`graph.json`
  (richiesta permanente 13/11); `python3 tools/open_architecture.py` aggiorna all’apertura. Dopo modifiche strutturali aggiornare
  catalogo, rigenerare, `--check` e verificare HTML/collegamenti bidirezionali. CMake non rigenera; HTML/JSON ignorati.
  [Procedura](docs/architecture/README.md), dettagli permanenti in `AGENTS.md`.
- [roadmap](docs/roadmap.md), [schizzi](docs/sketch-tools.md),
  [storia](docs/storyboard-history.md), [tavole/revisioni](docs/drawing-revisions-study.md),
  [prestazioni](docs/viewport-performance.md), [review](docs/code-review-2026-11-15.md). Rapporti.

## Limiti ancora utili alla prosecuzione

- Ripetizioni variabili lineari/circolari anche con Corpo intero. Quote dirette, ricostruzione isolata, codec invariato. Primitiva, estrusione, esclusioni, salvataggio/Undo e pannello Wayland verificati.
  [Uso](docs/ripetizioni-variabili-2026-11-04.md), [Girante](docs/girante-variazioni-2026-11-13.md).

- Svuotamento `Superfici.prt`: originali aperto/chiuso0,5/1mm verificati. Fixture scalata2,5, anche ruotata0,42, ora
  riesce a1,25mm dopo correzione proiezioneUV; aperto aggiuntivo PASS. Non è prova universale per superfici libere.
  [Prove e costo](docs/review-k10-offset-pose-2026-11-17.md).
- Unione `Flacone3`, Corpo1/4: RAW attuale PASS nei due ordini sugli stessi record storici; inverso con connessione
  tollerante1,475e-7. Recupero app conservato; nessuna garanzia globale. [Prove](docs/review-boolean-order-tabs-2026-11-17.md).
- Raccordi liberi, sformo generale, collasso dei raccordi nello svuotamento e alcune geometrie di contorno apparente restano
  limitati ai casi verificati. Le reti U/V sono celle Coons G0, non una superficie Gordon globale G1/G2. I controlli
  campionati dei poli non certificano l'assenza globale di auto-intersezioni.
- Riferimenti storici: conversioni di costruzione nei formati 57–59 indistinguibili dalle cache automatiche restano nascoste
  finché riconvertite; la promozione non duplica i vincoli. Per migrare vecchie tavole senza cache occorre prima aprire con
  la geometria storica e salvare la tavola migrata; riferimenti assenti o spostati possono richiedere verifica, senza
  riaggancio per prossimità.
- Review del 2 novembre: B8 irrobustito e verificato con reingresso iniettato, senza evento normale riprodotto;
  orfane e semplificazioni restano proposte. Contesto GL e pan verificati su Wayland/XCB; macOS e combinazioni Qt/OCCT
  diverse da quelle locali non ricertificate. CI storiche non ricertificano queste modifiche.
- Accelerazione: nessun guadagno globale 10× dimostrato. Benefici e limiti dei backend sono specifici dei casi misurati. Lock
  cooperativi e release locali non costituiscono autenticazione o permessi di rete; Windows e pacchetto autonomo di rilascio
  non sono certificati. Priorità proposte nella roadmap.

- Snap Intersezione completato: app/11CTest/Wayland/Undo/codec/mappa586-8138 PASS; fixture legacy corretta.
  [Dettagli](docs/snap-intersezione-2026-11-04.md). Divisione facce coincidenti rinviata.
- Loft: controlli/codec64 verificati: [rapporto](docs/loft-corrispondenze-2026-11-04.md).
  Hook: pieghe/unione/codec65 verificati. G1 punta OK; influenza25% riduce rigonfiamento, limiti fra pezze conservati. [Dettagli](docs/loft-hook-2026-11-04.md).

## Ultimi interventi — esiti consolidati

29/11 Ciotola da foto: loft a 24 nervature, 1 solido rigenerato senza cache.
21/11 [Errori viewport](docs/diagnostica-errori-viewport.md): fuori campo, frecce e antialias; Wayland 100/150%, 4 test OK.
21/11 [Superfici_Riv_Tut](docs/review-superfici-riv-tut-2026-11-21.md). R15 2–4 mm: Spessore 108 facce/0 liberi, Offset cucito 36/20. Copia 2,5 mm riaperta. 11 test kernel. Offset16 e quadratura verificati.
21/11–1/12 [Review](docs/review-generale-2026-11-20.md) Rifilo/Cuci/F8/Cesto×6. [Stato](docs/review-punti-aperti-2026-11-17.md) Tavole53. K10.2 gr21/pelli, K10.4 fasi/rami, K10.5 168/Q12R/pelle/96/gr8/SAN. 33CTest/3audit. Taglia/Estendi16/16. Raccordi63/63,spline app/6. K10.6 U3/V2–3,514,aff.Y4CT/SAN;fori11,obl.6,raz.20/6CT/6SAN. Trim20+4;segno/subULP/Sturm49264;30C/15Q,8CT/14SAN. K10.6×10 Q4/5,parz.,16385/rett.,8CT/17SAN. Estr.riuso/alias,16CT/13SAN/GL. RAM1024:Qt 5,55MB;schede +0,52–0,56MB. UI:serie/tema/PDF9CT,estr6→4,assi2px,RSS1024. F31/35F,UV∞ 28CT/28SAN. K10.2 gr9. Nodi:7CT/3SAN/app. Unione 3–5, massa, R0,5, snap Alt.
24–26/11 [TPMS](docs/roadmap.md#giroide-a-parete-sperimentale) PR #2. Cache App4 5113 facce, 7–8 s, 2/2 OK. Senza nome1 30488 facce.
17/11 CI 18d0adc→78d7268 Linux/macOS PASS. K10 numerico e carrier a quota affine, separabili/obliqui anche a rango incerto e istanziati: app/mappa/8CTest/36globali/26SAN PASS. [Prove](docs/review-k10-quota-zero-toro-2026-11-18.md).
18/11 Cesto: offset4CTest PASS. Spessore 2mm interno su Cucitura11 originale, 85facce/3asole, copia rigenerata. Shower5CTest PASS. Giunto R7: fasce0,05mm, R0,02 e Spessore2 PASS. [Offset](docs/review-cesto-offset-2026-11-18.md), [Spessore](docs/review-cesto-spessore-2026-11-18.md).
18/11 PRE9 Proiezione: reset picker/pulsanti/istruzioni al cambio modo. Baseline FAIL, app/2 test UI PASS. 35 rilievi.
[Numerico](docs/review-k10-underflow-2026-11-17.md), [carrier](docs/review-k10-carrier-globale-2026-11-17.md), [CI](docs/review-ci-repair-2026-11-17.md).

UI11 menu cache/ribbon: 13/17 FAIL→17/17 PASS, app/tema/mappa; K10 parziale, 34 rilievi.
[Menu](docs/review-ui11-menu-cache-2026-11-17.md), [aperti](docs/review-punti-aperti-2026-11-17.md).
[Archivio](docs/history/claude-prima-riparazione-ci-2026-11-17.md).

Q/E17/11 app/6CT/59/52+SAN/ledger4/Fraction/mappa.
[Q](docs/review-k10-pcurve-razionali-2026-11-17.md), [E](docs/review-k10-edge-razionali-2026-11-17.md).

Carrier ist.17/11:app/6CTest/46mirati+SAN/Fraction/mappa PASS. [Rapporto](docs/review-k10-carrier-istanze-2026-11-17.md).

Mapping nonPlane17/11: app/8CTest/40mirati+SAN/API+Fraction52/mappa PASS; cap invariati,K10parziale.
[Rapporto](docs/review-k10-mapping-nonplane-2026-11-17.md).

Flacone3 RAW2/2,schede/tema Wayland PASS;limiti nel rapporto.
[Prove](docs/review-boolean-order-tabs-2026-11-17.md).

Offset/Superfici17/11 posa/scala/aperto,cap invariati:app/21CT/483kernel/19SAN/Fraction/mappa.
[Prove, costo e limiti](docs/review-k10-offset-pose-2026-11-17.md).

K10 carrier2/3 raz.17/11:app/16CT/483kernel/67SAN/Fraction18fin/avvio/mappa.
[Prove](docs/review-k10-carrier-razionali-2026-11-17.md).
K10 nonISO: app/22CTest/55mirati+SAN/Fraction/mappa PASS. [Prove e limiti](docs/review-k10-noniso-2026-11-17.md).

API16/11:16 rimosse/6 intenzionali;33 bug invariati,app/10CTest/mappa.
[Prove e limiti](docs/review-legacy-api-2026-11-16.md).

UI9/UI10: [prove storiche e limiti](docs/review-ui-colori-api-2026-11-16.md).

CI046685e Linux/macOS PASS: [log e perimetro](docs/ci-sheet-join-2026-11-16.md).

16/11 [K10](docs/review-k10-boundary-2026-11-16.md): 28CTest/15mirati/SAN/Wayland/Fraction; 24/24 parziali.

K10 mitre/giunti/Mapping: app e27/22/26CTest PASS; certificati ISO/Plane parziali,
Newton e carrier generici campionati. [Mitre](docs/review-k10-mitre-2026-11-16.md),
[giunti](docs/review-k10-sheet-join-2026-11-16.md), [UV](docs/review-k10-mapping-uv-2026-11-16.md).
Dettagli nella [memoria precedente](docs/history/claude-prima-legacy-api-2026-11-16.md).

UI8: [prove storiche e limiti](docs/review-theme-tabs-2026-11-16.md).

16/11 K12 cavità R0,5 corretto, budget invariati; app/34CTest/8varianti/6regressioni/SAN/Wayland/Fraction PASS.
[Audit734fin campionato e stato storico](docs/review-blend-cavity-2026-11-16.md).

K10 Helix/orfane e cucitura/PRE8: app/Wayland/SAN/Fraction/mappa PASS.
[Elica su faccia](docs/roadmap.md#elica-su-una-faccia-di-rivoluzione) F1 altezza 3/3, pannello app/4test/mappa.
[Helix](docs/review-k10-helix-orphans-2026-11-16.md), [cucitura](docs/review-k10-sew-preview-2026-11-16.md).

UV/PRE7: Plane e picker corretti e verificati; [prove e limiti](docs/review-k10-uv-preview-2026-11-16.md).

Supporto.prt/K11: Corpo2/3 e tre corpi uniti, app/24CTest/38Boolean/78sanitizer PASS;
output con UUID nuovo. Input prove SHA79887e91; originale successivo70e4ec5c non ricertificato.
[Dettagli e limiti](docs/supporto-booleana-2026-11-16.md).

[PRE5/PRE6/UI2](docs/review-preview-unification-2026-11-16.md): 11 runner, app/24CTest/Wayland.
[Ellisse per estremi](docs/ellisse-estremi-2026-11-16.md): 3 clic, 4 quote/vincoli, codec70; app/24CTest/SAN/Wayland/GL/mappa.

K2 in produzione:app/54kernel/8CTest/22sanitizer PASS; risorsefinite possono rifiutarecurvevalide.
[Prove/limiti](docs/sweep-k2-completamento-2026-11-15.md).

15/11: K4/K5/K6,S1/S2,UI1–6,PRE1–3 corretti; app/74kernel/34CTest/mappa PASS.
[Dettagli](docs/review-fix-next-2026-11-15.md).

K1/K3 corretti: app/42kernel/16CTest/mappa PASS. [Prove](docs/sweep-review-fix-2026-11-15.md).

Cache M1/M2: snapshot/CAS e copie atomiche; app/47CTest/5ASan/TSan PASS, timeout generale documentato.
[Prove e limiti](docs/cache-bspline-2026-11-15.md).

[Review iniziale: sweep/vincoli, schede e tavole](docs/history/claude-prima-carrier-globale-2026-11-17.md).

Archivi precedenti: [Part23/raccordi/storyboard](docs/history/claude-prima-review-next-2026-11-15.md),
[contorno apparente](docs/history/claude-prima-sweep-review-fix-2026-11-15.md),
[riferimenti/anteprime](docs/history/claude-prima-schede-2026-11-14.md),
[Applicatore4, poli, memoria, KnifeHandle e quote2D](docs/history/claude-prima-review-2026-11-15.md).

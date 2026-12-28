# Registro ForgeCAD dal 13 al 24 dicembre 2026

24/12 [Seconda analisi, Linux](../stabilita-kernel.md) su c8c16cb, 86b52e1. Dati STEP/IGES/B-rep/PRT alterati in memoria: mesh senza fine o >19 GB su bordi corrotti, ora limitata (fk_tessellate, fk_curve), mesh valide identiche al bit. Topologia errata dei POLY_LOOP, cicli e unità in fk_step/fk_iges. compact_ non inizializzato in dialogs_common, colori in cad_document_read. Release app e runner, 282 CTest, sanitizer kernel e app. Fixture multisheet/Mouse adeguate alla cache 26. Win/Mac, TSan e CI remota da provare.

24/12 [Stabilità](../stabilita-kernel.md). Mac Release 639/639, 273/279 CTest (3 saltati, 3 falliti anche su a5d56af, 2 per file di esempio assenti), sanitizer 713/713. Bottle2 e CI remota da provare. Commit c8c16cb. Nodi SP-curve a un ulp davano NaN e lettura oltre i poli (anche 5fba53e). fk_pcurve, fk_bspline_basis. Errore di mesh confinato al corpo (`tessellateForScene`), facce mancanti segnalate, non salvate in cache. `Application::notify` inefficace con Qt 6.12 Homebrew. CI ASan/UBSan, tools/run_sanitizer_tests.py. parseReal su libc++.

23/12 [Bottle2](../bottle2-deformazione.md) R5 e [Spessore](../bottle2-spessore.md) 23,812→1,816 s. Deforma 49 solidi ±lamina, conteggio per regione. R1 (quadratura anche 5fba53e) risolto 36/49, 639 test. Pubblicato 14a0db6 su main. [Stabilità](../stabilita-kernel.md)

22/12 Velocità di [219](../velocita-219.md), [Applicatore4](../velocita-applicatore4.md) e [Fionda](../velocita-fionda.md), riempimento, offset, svuota e conteggio righe. Impronte B-Rep e mesh invariate. [Storico](../history/claude-velocita-2026-12-22.md).

22/12 [Sweep, raccordi 38/39 e collettore](../history/claude-collettore-2026-12-22.md). 72,90→35,88→18,12→9,78 s. 38 B-Rep e mesh uguali. Sweep U/V trasparente GL/VK RTX. RAM e storia differita da seguire.

15/12 [Assiemi, prove e limiti](../history/claude-assiemi-2026-12-25.md).

13/12 [Pavimento, caustiche e ray tracing](../history/claude-render-2026-12-13.md).

24/12 [Deforma corpo](../velocita-deforma.md), 86b52e1. Bottle2 97,1→0,65 s kernel, 78,3→1,05 s app. KnifeHandle 14→3 s, storia 122→40 s. B-rep identici. Box di campata, celle SP-curve, worker bendAll, mappa riusata. TSan, ASan e UBSan mirati OK. Release, 641 kernel, 282 CT, 1 saltato. Unione 189 di KnifeHandle già falliva. Win/Mac aperti.

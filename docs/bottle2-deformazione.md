# Bottle2 · deformazione su Divisione 67

## Lavoro precedente sul file

23/12 [Bottle2](bottle2-spessore.md) R5 dopo R3 e bordi separati 46CT. Spessore 1 mm, fit UV ai nodi tripli, fk_offset/support sezioni concentriche campionate, fk_shell gusci annidati. Svuota F26 e R19 Spessore/Svuota F28 offscreen Undo e riapertura, scarto <0,000004 mm su 28 punti. 14CT/638 kernel. Ultimo Spessore 1 già valido. Ottimizzazione fk_sew, sew_volume e thicken, coppia di piani visibile dal vuoto o volume. Linux Release app e runner, mediane 3 prove Spessore 23,812→1,816 s, cucitura 22,503→0,612, apertura 28,486→6,242. 20 B-rep e mesh identiche. test_sew_pcurve_validation 218/218. 16CT/638 kernel OK, indice e mappa 979/14655, chiamate e diff OK.

## Arresto durante il conteggio

I due arresti Linux del 23 dicembre hanno la stessa catena di chiamate, da rebuildModelTree a bodyComponents, forgeComponentCounts, forgeKeepShells e Body::build. Su una copia del file con tre solidi e la faccia di Distendi superficie il risultato della piegatura è valido. Al conteggio una lamina aperta veniva ricostruita come un solido chiuso e un bordo privo di due fin opposte provocava un’eccezione non gestita.

Il conteggio ora usa le regioni della collezione, distingue le lamine e classifica le cavità solo fra gusci della stessa regione solida. In cad_extrude.cpp non crea più solidi temporanei per aggiornare le etichette. La prova in tests/test_surface_mapping.h include rimozione, annullamento, ripristino, cavità e un solido interno al volume delimitato da una lamina. Prima build Linux di app e runner con il conteggio corretto, 18 test CTest superati.

## Pareti dei cilindri

Il fit della parete perdeva il periodo. Su 148 facce valide, 30 fallivano la triangolazione perché i due anelli non definivano più una fascia nel dominio UV. Nella prova sul risultato serializzato il ripristino del periodo porta a 148 facce triangolate. fk_surface_mapping passa i periodi a fk_mapping_fit. Si richiede un giro completo entro gli arrotondamenti e si confrontano tutti i poli opposti nel budget di fit. Il test kernel tests/test_surface_mapping.cpp controlla anche la lettura binaria.

## Calcolo delle copie

cad_surface_mapping riusa la mappa in sola lettura per lotti di al massimo sei corpi. Ogni calcolo conserva il proprio risultato e la propria storia, con cancellazione condivisa. La pubblicazione e gli errori seguono l’ordine delle sorgenti. Le facce singole rimangono separate.

Dal 24 dicembre i lotti di sei sono sostituiti dalla divisione del lavoro descritta in [Velocità di Deforma](velocita-deforma.md).

## Verifica su Bottle2 aggiornato

Linux Release, 23 dicembre, Qt offscreen. Caricata una copia dell’originale e applicata in CadViewport la mappa di Distendi superficie sulla faccia F0 di Divisione 67. Rotazione, traslazione e distanza normale nulle. Conservate e nascoste le sorgenti. Nessuna unione booleana con il flacone.

- Bottle2-Deforma-49.prt riprende la selezione del pannello, compresa la faccia di Distendi superficie. Risultato di 49 solidi e una lamina, 148 facce triangolate.
- Bottle2-Solo-49-solidi.prt usa lo stesso appoggio senza duplicare la faccia. Risultato di 49 solidi, 147 facce triangolate.
- Entrambe le prove superano checkBody, conteggio, mesh senza facce vuote, annullamento, ripristino e riapertura con cache geometrica. Visibili solo il flacone e la deformazione. Scarto misurato dal kernel 2,00204 × 10⁻⁸ mm. Controlli su geometria e stato scena, senza verifica grafica OpenGL.
- Durante l’anteprima riduzione da 49 a 46, 22, 10, 5 e 3 corpi mantenendo la lamina. Conferma con tre, modifica a due e annullamento con ripristino binario identico, poi ripetizione della modifica. Nessun arresto.
- Singole misure indicative, con carichi diversi. Prima della modifica la versione seriale impiegava 239,775 s prima dell’eccezione. Nell’eseguibile di prova collegato agli oggetti Release finali le due creazioni concorrenti durante la compilazione hanno richiesto 88,029 e 86,921 s. Non è un confronto a carico costante.

## Modifica dopo riapertura

Una prova aggiuntiva di modifica sul file compatto ha mostrato che il piano di costruzione nascosto rimaneva differito. La superficie distesa era già caricata e interrompeva la ricerca delle dipendenze. Con il recupero del piano il passaggio 49→3→49→3 funziona. forgeCad2026_viewport_document.cpp richiede il piano della mappa quando è necessario. forgeCad2026_dialogs_mapping.cpp prepara gli appoggi della mappa scelta nel pannello prima dell’anteprima.

La build Release aggiornata ha riaperto entrambe le copie presenti in Cad_Example. Con prepareStoryboardEdit, requestPreview e updateBody sono stati mantenuti il primo, il venticinquesimo e l’ultimo elemento, seguiti da Annulla e Ripristina. Verificate 148→10→148→10 e 147→9→147→9 facce triangolate senza errori e identità binaria della geometria ripristinata. Superato anche updateBody diretto sulla copia con lamina. Nessuna riscrittura dell’originale. Le prove sono eseguite dal viewport senza inviare eventi del mouse al pannello.

## Esito delle regressioni

Build Linux Release di forgecad e forgecad_view_tests completata. Superati 31/31 CTest mirati su mappatura, controlli delle superfici, pannelli, anteprima, storia, cache, ripetizioni e spessore. Superati anche 638/638 test di forgekernel_tests. kernel/tests/test_mapping_fit_validation.cpp verifica inoltre il periodo V, gli intervalli parziali e i bordi divergenti nel mezzo. Mappa rigenerata tramite tools/generate_architecture.py, 979 file e 14661 relazioni, zero unità con diagnostica. Controllati chiamanti e chiamate del conteggio, della piegatura, del fit e del recupero delle dipendenze. Indice delle ottimizzazioni aggiornato. Controlli della mappa e git diff --check superati.

## Raccordo R1 sui rilievi

Il 23 dicembre altri due SIGABRT su Bottle2-Solo-49-solidi avvengono alla conferma del raccordo. I percorsi di ricalcolo diretto e promozione dell’anteprima passano entrambi per il calcolo della visualizzazione. La selezione delle 18:00 comprende 32 facce e 4 spigoli a 1 mm. Riprodotta la stessa eccezione anche con una faccia e con tutti i 49 rilievi.

Per restringere il box di una faccia periodica, faceBox usa l’area orientata del contorno UV. Su una campata cubica molto corta vicino a π/2 la quadratura non dispone più di un punto medio rappresentabile. fk_profile.cpp integra le campate strette spostando l’origine del parametro, conservando i poli, i pesi e le tolleranze. In fk_classify.cpp se l’area resta indeterminata si conserva il periodo completo per il box. La misura richiesta esplicitamente continua a segnalare eventuali errori. test_curve_algo.cpp verifica la cubica con nodi consecutivi nei due versi e il quarto di cerchio razionale.

### Confronto delle versioni

Il modello ispirato a Redis riguarda le rappresentazioni temporanee e la memoria come documentato in [Memoria adattiva](memoria-multipiattaforma.md). Il giornale locale parte dal 21 dicembre, dopo il passaggio. I quattro arresti registrati sono due nel conteggio delle lamine e due in quadratura. Il conteggio che ricostruiva la lamina come solido era presente anche in 5fba53e. La curva estratta dalla selezione R1 con 3421 poli, 3425 nodi e relativi estremi, esportata con 17 cifre significative, riproduce lo stesso errore nella funzione signedArea seriale compilata con fk_profile, fk_bspline, fk_bspline_basis e fk_curve di 5fba53e. Questo confronto isola il difetto numerico. Non dimostra che l’app precedente generasse la stessa curva né consente un confronto della frequenza di arresto tra versioni.

La sostituzione del solo fk_profile con la versione seriale precedente produce ancora la stessa eccezione sulla selezione originale. Lo stack passa da forgeTessellate a RayFaceIndex, faceBox e signedArea. Il contributo all’area della curva problematica, dopo la correzione, concorda entro 1,74 × 10⁻¹⁸ in coordinate UV con l’integrazione indipendente dei prodotti delle basi di Bernstein sui 1140 tratti cubici.

### Confronto sul kernel completo

Compilazione separata Release di tutto il kernel 5fba53e del 20 dicembre, prima dell’intervento adattivo bda227c. Ingresso comune binario con 49 solidi, 147 facce, 98 spigoli e nessun errore B-rep. Applicati gli stessi 36 bordi R1 con propagazione. Il vecchio kernel produce 219 facce valide ma il calcolo del box della faccia 57 genera l’eccezione. Anche un singolo spigolo E3 genera lo stesso errore su F4. Il kernel corretto completa i 219 box e triangola tutte le facce. Il difetto è quindi riproducibile anche senza i cambiamenti adattivi e il parallelismo recente. Non è stato confrontato il caricamento del documento con la vecchia interfaccia. Non ci sono dati anteriori sufficienti per misurare un cambiamento del tasso di crash.

### Prove nel viewport

App Linux Release, controlli Qt offscreen. Sulla copia dei soli solidi, anteprima e conferma della selezione di 32 facce e 4 bordi, 219 facce risultanti. Conferma diretta delle 49 facce superiori, 245 facce risultanti. Controllati conteggio dei solidi, validità, mesh completa, Annulla, Ripristina e riapertura con geometria identica. File nuovi Bottle2-R1-selezione.prt e Bottle2-R1-49.prt creati accanto alle sorgenti, confrontate con le copie di prova e rimaste intatte. La variante con lamina aggiuntiva rifiuta il raccordo con un errore di costruzione di un bordo libero, senza arresto. È un limite separato per le collezioni miste.

### Verifica finale R1

Ricompilati Linux Release forgecad, forgecad_view_tests e test kernel interessati. Superati i 639 test generali, inclusa ProfileAreaOnAdjacentSplineKnots. Dei 17 CTest mirati, 16 superati al primo giro. forgekernel_blend_profile_tests ha raggiunto il limite di 60 s sotto carico concorrente ed è passato da solo in 33,15 s con lo stesso limite. Mappa rigenerata e verificata con tools/generate_architecture.py, 979 file e 14663 relazioni, nessuna unità con diagnostica. Controllati i collegamenti in ingresso e uscita di faceBox e signedArea, distinguendo gli include dalle chiamate, e git diff --check.

# Velocità di Deforma corpo su superficie

24 dicembre 2026, Linux, Xeon W-10885M (8 core, 16 thread), 30 GB di RAM. Modelli di prova Bottle2-Deforma-49 (49 solidi e una lamina su una superficie di rivoluzione) e KnifeHandle (168 corpi di 8 facce su due facce NURBS di 192 × 723 campate). Originali non modificati, prove su copie.

## Risultato

| Misura | Prima | Dopo |
|---|---:|---:|
| Bottle2, piegatura dei 50 corpi nel kernel | 97,07 s | 0,64–0,66 s |
| Bottle2, solo la lamina con 10490 campate | 4,25 s | 0,23–0,24 s |
| Bottle2, ricostruzione nell’app di Distendi superficie e Deforma | 78,28 s | 1,03–1,04 s |
| KnifeHandle, mappa piano/superfici | 2,55 s | 0,44–0,46 s |
| KnifeHandle, piegatura dei 168 corpi | 11,52 s | 2,49–2,54 s |
| KnifeHandle, funzione Deforma completa nell’app | non misurata da sola | 2,15–2,25 s |
| KnifeHandle, ricostruzione dell’intera storia | 122,51 s | 38,36–40,27 s |

Le misure prima usano i sei thread della versione precedente, quelle dopo tutti i 16. I tempi del kernel comprendono la scrittura del B-rep usata per il confronto, circa 0,5 s su KnifeHandle. Ogni valore dopo è ripetuto due o tre volte, quelli prima sono misure singole.

Le geometrie non cambiano. L’impronta di tutti i corpi scritti in binario è la stessa della versione precedente, in sequenza e con 8 e 16 thread. Bottle2 `999553f39f4d5247`, lamina `5955322aa5ebcc71`, KnifeHandle `f73ecec9baa561af`. Nessuna tolleranza modificata.

## Dove andava il tempo

Su Bottle2 il 98,5% serviva a stabilire se un punto cade dentro il contorno della superficie di destinazione. Per ogni punto venivano visitate tutte le campate del contorno. Su KnifeHandle il tempo era diviso fra la prova intervallare delle SP-curve, che leggeva tutti i 140 mila poli della superficie per ogni bordo, la costruzione in sequenza della mappa e i fit. I corpi erano elaborati a gruppi di sei e ogni gruppo attendeva il più lento.

## Interventi

1. **Gerarchia dei box di campata** (`fk_bspline`, `fk_intersect`, `fk_curve_algo`, `fk_classify`). Ogni curva lunga conserva una gerarchia a otto rami dei box dei propri tratti di Bézier. Radici con un piano, proiezione e controllo di vicinanza aprono solo i tratti utili. I margini di esclusione sono più larghi di quelli usati sui singoli tratti, su cui il calcolo resta quello di prima. `fk_published_cache.h` pubblica la gerarchia una volta e la legge senza lock.
2. **Decisione invece della misura.** `curveWithin` e `surfaceWithinTolerance` rispondono se un punto è entro una distanza e si fermano appena la risposta è certa. La seconda serve anche alle booleane.
3. **Prova delle SP-curve** (`fk_surface_curve_bounds`, `fk_surface_bound_math.h`). I poli della superficie si leggono solo nelle celle attraversate. Le operazioni fra intervalli non hanno salti imprevedibili e i polinomi brevi non passano dall’allocatore.
4. **Divisione del lavoro** (`fk_quilt_mapping`, `fk_surface_mapping`, `fk_mapping_fit`, `fk_offset`, `fk_mapping_work.h`). `SurfaceQuiltMap::bendAll` assegna i corpi ai core a partire dai più costosi. Quando non ne restano di nuovi, i worker liberi aiutano dentro i corpi in corso su bordi, campate, griglie e SP-curve. La mappa usa lo stesso schema per le sezioni della superficie. Risultati, storia ed errori restano in ordine di sorgente e l’annullamento vale per tutti i worker.
5. **Riuso della mappa** (`cad_surface_mapping`). Spostamento, rotazione, quota e scelta dei corpi non la modificano. Le anteprime successive e la coppia Distendi e Deforma sulle stesse facce, con la stessa origine e la stessa precisione, la riusano. Sono conservate al massimo tre mappe, che scadono con i corpi di destinazione.

Criteri adattivi. La gerarchia si costruisce dai 48 poli per le radici e dalle 32 campate per la proiezione, sotto queste soglie resta la visita diretta. Un bordo si divide per campate da 32 in su, altrimenti il lavoro si divide per bordi e facce interi. La memoria dei contatti già calcolati ha un tetto comune ai corpi in corso.

## Effetto sulle booleane

In KnifeHandle la Deforma è seguita dall’unione con il manico. La verifica di coincidenza fra superfici cercava il minimo esatto anche per i punti chiaramente lontani. Con la sola decisione il tentativo di unione passa da 26,3 a 13,2 s e Taglio 13 da 2,24 a 0,86 s, con lo stesso B-rep.

## Prove

- `forgekernel_segment_boxes_tests`. Confronto con la visita tratto per tratto su curve 2D e 3D, anche razionali, decisioni sulla soglia esatta, un milione di operazioni fra intervalli contro la definizione per esteso, cache con più thread.
- `forgekernel_quilt_batch_tests`. Stessi bit fra calcolo in sequenza, corpo singolo e gruppo, storia compresa. Errori per sorgente, annullamento, fit con 9000 campate.
- `forgecad_surface_mapping_tests`. Mappa riusata uguale a una nuova.
- ThreadSanitizer sull’intero kernel con le due prove nuove, nessuna corsa segnalata. AddressSanitizer e UBSan sulle stesse prove, su `test_mapping_fit_validation` e `test_surface_mapping`, senza errori.
- Release Linux di app e runner. 641 test di `forgekernel_tests`, altri 77 CTest del kernel e 206 dell’app, di cui `forgecad_overlay_uniform_tests` saltato. Nessun fallimento. Prove app offscreen, pannello non provato a mano.

## Limiti

- L’unione che segue la Deforma in KnifeHandle non riesce. Il kernel si ferma con «tracciamento dell’intersezione non riuscito», e la libreria precedente dà lo stesso errore sugli stessi operandi. Le quattro funzioni successive restano quindi senza geometria. Dei circa 40 s di ricostruzione 24–26 sono i due tentativi di unione. È un difetto separato, da affrontare.
- Un cilindro ruotato di 0,35 rad sulla superficie di prova supera il budget continuo delle SP-curve e viene rifiutato, come nella versione precedente.
- Guadagno misurato solo su questa macchina. Windows e macOS da provare. Il calcolo resta su CPU in `double`, quindi non richiede CUDA o Metal.

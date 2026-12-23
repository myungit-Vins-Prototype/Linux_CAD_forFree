# Calcolo e anteprima delle sweep

22 dicembre 2026 · Linux x86-64, Xeon W-10885M, build Release.

## Misura su exhaustMainfold.prt

Il file di prova pesa 27.648.839 byte. Per isolare la ricostruzione il benchmark legge il documento e scarta in memoria la cache geometrica. Il file originale resta invariato. La normale apertura da cache non misura il lavoro delle sweep.

```sh
QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1 \
  forgecad-release/forgecad_view_tests --document-mesh-benchmark "$FILE" --rebuild
```

Tempi di costruzione CPU in millisecondi, senza tassellazione. I nomi sono quelli delle funzioni del documento. Le prime coppie possono essere eseguite in parallelo. La somma indica il costo cumulato delle otto funzioni e non coincide con il tempo trascorso.

| Lavorazione | Prima | Dopo |
|---|---:|---:|
| Sweep 8 | 4.041 | 245 |
| Sweep 12 | 4.044 | 202 |
| Sweep 27 | 3.298 | 384 |
| Sweep 30 | 3.314 | 423 |
| Sweep 31-SvuotamentoPipe | 4.815 | 374 |
| Sweep 32 SvuotamentoPipe | 4.075 | 448 |
| Sweep 33 SvuotamentoPipe | 4.022 | 344 |
| Sweep 34 | 5.108 | 586 |
| **Totale** | **32.717** | **3.006** |

Il tempo complessivo di lettura e ricostruzione forzata è passato da 72,90 a 35,88 s nel runner Release, con un fattore 10,88 sul costo cumulato delle sweep. In una seconda misura con il medesimo kernel durante la compilazione dei test si sono registrati 36,77 s totali e 3,20 s cumulati sulle sweep. I 54 record del benchmark coincidono, inclusi gli hash delle 38 B-Rep e della mesh visibile di 73.926 triangoli. Anche la filettatura beneficia del lavoro sulle superfici. I raccordi agli indici 37 e 41 restano i passaggi più lenti. I tempi dipendono da carico, geometria e ordine di visita.

La normale apertura con cache ha richiesto 0,52 s in una prova separata, con 53 stadi differiti. Confrontando la mesh salvata nel PRT con la nuova tassellazione CPU della stessa B-Rep a qualità 1, gli hash grezzi differiscono. Riordinando i triangoli per faccia e per permutazione ciclica dei vertici, tutte le 286 facce hanno gli stessi triangoli orientati. La norma massima della differenza fra vettori normali corrispondenti è di 5,48 × 10⁻¹⁵. Il formato e le regole della cache PRT restano invariati.

## Cosa cambia nel kernel

In `kernel/fk_sweep_surface_validation.cpp` il costo dominante della prima sweep era la ripetizione dei tagli di de Casteljau e delle operazioni intervallari. La scelta iniziale della direzione di taglio usa la variazione relativa di ciascuna derivata. Dopo quattro livelli le direzioni si alternano. La scelta degli assi di separazione parte dai centri delle box e valuta le normali solo se servono. La prova continua a richiedere proiezioni disgiunte dei poli oppure un certificato locale di iniettività.

- Il BVH usa limiti precalcolati per ogni cella. La stessa regione parametrica nella stessa famiglia riusa l'esito locale per la durata della singola validazione, fino a 2.048 voci. Ogni richiesta conta nel limite delle visite e controlla la cancellazione.
- Gli estremi coincidenti di un intervallo senza traslazione periodica usano i valori esatti 0 e 1. I coefficienti binomiali usano la ricorrenza intervallare originaria, tabulata fino al doppio del grado massimo ammesso.
- Prodotti con secondo fattore di segno noto e arrotondamento verso l'esterno evitano operazioni ridondanti. Per i double binari IEEE 754 finiti si usa il rappresentabile adiacente. Gli altri casi passano da `std::nextafter`. Un confronto locale con il calcolo precedente su due milioni di campioni e sugli estremi ha restituito gli stessi limiti numerici.
- Tolleranze, limiti di profondità e limiti di lavoro restano invariati. Una prova inconcludente resta tale. Cambiando l'ordine di suddivisione può cambiare il lavoro necessario per altri modelli.

## Anteprima di modifica

`forgeCad2026_feature_preview.cpp`, `forgeCad2026_viewport_preview.cpp` e `forgeCad2026_viewport_render.cpp` applicano lo stesso stile in creazione e modifica. Per sweep autonome la griglia U/V viene aggiunta alla mesh condivisa. In unione la base resta opaca. In sottrazione le facce conservate mostrano il taglio e solo la parte nuova è trasparente. Le pareti esterne possono nascondere le isoparametriche interne. Anche estrusione e rivoluzione mantengono la trasparenza alla riapertura.

`cad_forge.cpp` e `cad_forge.h` separano triangoli e bordi secondo gli ID della mesh dello stesso risultato e della stessa qualità. Le cuciture interne non sono bordi visibili. Se la mesh manca, ha qualità diversa o manca la mappa necessaria, l'anteprima può richiedere una tassellazione. Le curve restano nella cache delle anteprime e non vengono salvate nella mesh del documento.

Nella verifica delle otto sweep, in ordine di storia e nella stessa sessione, la preparazione dello stadio ha richiesto 194–1.253 ms e quella della mesh 11–47 ms. Dopo questi passaggi la prima anteprima ha richiesto 4–7 ms senza disegno a schermo e la seconda 0,15–0,27 ms. L'anteprima usa la B-Rep esistente e mostra 16 curve U/V per ciascuna sweep alla qualità provata. In tutti e quattro i tagli la somma dei triangoli opachi e trasparenti coincide con la mesh del risultato. La misura esclude il tempo del pannello e del rendering.

## Verifiche

- `kernel/tests/test_sweep_validation.cpp` include una striscia razionale lunga e un duplicato coincidente. La suite comprende cuciture periodiche, superfici ripiegate, contatti con tappi, tolleranze, annullamento e limiti di lavoro.
- `tests/test_edit_preview_reuse.h` controlla la griglia dopo riapertura PRT con e senza cache, il passaggio trasparente, le operazioni di unione e sottrazione e il riuso successivo. `tests/test_display_mesh.h` distingue il riuso effettivo dalla rigenerazione con cache parziale.
- Un eseguibile dedicato collegato al kernel Release con i test di `kernel/tests/test_sweep.cpp` e `kernel/tests/test_sweep_surfaces.cpp` ha superato 17 casi su 17. Coprono solidi, superfici, percorsi chiusi, eliche, archi e spline.
- Mappa aggiornata tramite `tools/generate_architecture.py`, controllati i collegamenti in ingresso e in uscita di validazione, anteprima e rendering.
- Il runner Release ha superato 14 gruppi CTest, inclusi i 31 casi della suite di validazione. Su Wayland virtuale con Quadro RTX 3000 il test `--edit-preview-reuse --gl` ha confrontato il framebuffer con e senza U/V sia in OpenGL sia in bgfx Vulkan. Acquisite anche le otto anteprime del collettore in OpenGL. Metal non provato.

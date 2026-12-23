# Svuota 1 di Fionda

22 dicembre 2026 · Linux x86-64, Xeon W-10885M, 16 processori logici, Release.

## Risultato

Il riferimento è la [versione con le prime ottimizzazioni di Fionda](velocita-fionda.md). Il confronto usa la stessa copia di `Fionda.prt` di 4.217 byte, SHA-256 `202d67b1206f53422f0ad669a6f6f7ad61944fe751a4c3a92da7998ce2758365`. Tutti i 21 stadi vengono elaborati. Il documento contiene 6 schizzi, zero corpi in cache e zero mesh in cache. Il benchmark segnala zero stadi differiti. L'originale non è stato risalvato.

Ogni colonna di tempi riporta tre processi distinti in millisecondi. L'ordine di lancio è prima/dopo, dopo/prima, prima/dopo. Le variazioni sono calcolate sulle mediane.

| Misura | Prima (ms) | Dopo (ms) | Mediana prima → dopo (ms) | Riduzione |
|---|---:|---:|---:|---:|
| Svuota 1 | 4436 / 4463 / 4338 | 2203 / 2286 / 2275 | 4436 → 2275 | 48,7% |
| Raccordo 21 | 259 / 256 / 259 | 103 / 101 / 99 | 259 → 101 | 61,0% |
| Riempimento 1 | 2022 / 1950 / 1946 | 1939 / 1922 / 1944 | 1950 → 1939 | 0,6% |
| Apertura Fionda | 6954 / 6898 / 6775 | 4437 / 4492 / 4496 | 6898 → 4492 | 34,9% |
| Preparazione selezione in background | 0 / 0 / 0 | 339 / 289 / 293 | 0 → 293 | — |
| Intero processo | 7286 / 7228 / 7099 | 4800 / 4812 / 4820 | 7228 → 4812 | 33,4% |

In queste prove l'apertura risparmia 2,406 secondi. Il riferimento rimisurato varia rispetto ai 7,163 secondi del rapporto precedente. Parte della preparazione della selezione prima avveniva durante la costruzione del modello. Ora richiede 293 ms in background. Il tempo complessivo del processo scende di 2,416 secondi. La piccola variazione su Riempimento 1 è entro la dispersione delle prove.

L'apertura comprende la lettura, la rigenerazione e la preparazione della mesh visibile. Il tempo della selezione misura la preparazione asincrona delle strutture di ricerca, avviata dopo la ricostruzione. Il tempo del processo è misurato dall'esterno e include anche inizializzazione, completamento dei lavori in background e uscita. Le durate possono sovrapporsi. Qt opera fuori schermo, senza rendering interattivo e senza CUDA. Non è stato misurato il tempo al primo fotogramma né quello del primo clic.

## Profilo di Svuota 1

La prova isolata riparte dalla B-Rep di `Solido cucito 19` e passa per la costruzione effettiva della lavorazione. Le durate per fase sono indicative, prese con sonde temporanee separate dalle prove di apertura. Non includono la verifica indipendente.

| Fase | Prima (ms) | Dopo (ms) |
|---|---:|---:|
| Costruzione della superficie interna mediante offset | 2.193 | 1.696 |
| Cucitura e orientamento della cavità | 1.063 | 447 |
| Controllo di contenimento di spigoli e facce | 890 | 127 |
| Confronto finale dei volumi | 436 | 26 |
| Assemblaggio e altre operazioni | 6 | 7 |
| **Totale isolato con sonde** | **4.588** | **2.303** |

L’offset resta la parte più costosa, circa il 74% del tempo isolato. Una parte del calcolo dei volumi è inclusa nella cucitura. La scomposizione iniziale usa anche il campionamento del profilo CPU, quindi per il guadagno complessivo fanno fede le prove Release senza sonde.

I due supporti maggiori arrivano ciascuno a 458 × 304 campate. La versione precedente ripeteva le ricerche delle derivate per ogni coppia U/V, calcolava più volte le basi ai quarti e arrivava a estrarre 139.232 pezze per supporto durante il controllo di pochi punti al bordo. Inoltre integrava due volte la cavità e classificava in serie le facce e gli spigoli interni.

## Modifiche

- In `kernel/fk_offset.cpp` le chiavi per coordinata e lato indicizzano i valori della superficie e delle derivate senza cambiare il lato ai nodi multipli. I campioni di bordo si condividono solo con parametri coincidenti dopo il calcolo in virgola mobile. Restano 21 confronti per cella, lo stesso ordine delle somme, le stesse soglie di suddivisione e il passaggio a Hermite nei casi previsti. Il riuso dei poli Hermite verificati è limitato a 32.768 celle per superficie.
- In `kernel/fk_shell.cpp` i test di contenimento usano fino a otto esecutori e conservano l'ordine topologico degli esiti. Si controllano ancora nove punti per spigolo e un punto interno per faccia. Il percorso delle aperture conserva i controlli sui contorni.
- In `kernel/fk_mass.cpp`, `kernel/fk_sew.cpp` e `kernel/fk_sew_volume.h` il flusso della cavità a tolleranza relativa 10⁻⁷ serve anche a orientarla. Il riuso richiede un solo guscio, volume positivo ben separato dallo zero e assenza di ritagli successivi. Le cavità sottili e i segni incerti conservano la verifica più fine. Al bordo di una spline non periodica, solo per questo calcolo, si accetta il piede vincolato dopo aver verificato regolarità, stazionarietà tangenziale, verso esterno del residuo e scarto entro la risoluzione lineare. Negli altri casi si usa l'inversione ordinaria. La funzione pubblica delle proprietà di massa resta invariata.
- In `kernel/fk_history.cpp` la classificazione riutilizza le coordinate UV da cui viene il punto. In `kernel/fk_classify.cpp` per grandi reti non periodiche con tutte le campate coinvolte basta il limite conservativo dei poli. La scatola può essere più larga, mentre i controlli geometrici successivi restano esatti. In `kernel/fk_blend_surface.cpp` un punto verificato in 3D dimostra che la distanza dal supporto è inferiore al limite, con margine per l'arrotondamento. Se la prova non basta si esegue la proiezione globale.
- In `kernel/fk_bspline_surface.cpp` le reti bicubiche polinomiali da 16.384 poli in su usano gli stessi inserimenti dei nodi delle curve, con coefficienti precalcolati per campata. Si evitano migliaia di curve temporanee quando la vista prepara la selezione. Le superfici razionali continuano a usare il procedimento generale.

## Verifiche

- In tutte le sei aperture coincidono le impronte SHA-256 delle 16 B-Rep e della mesh visibile di 35.978 triangoli. La B-Rep di `Svuota 1` ha 19 facce e impronta `19624e36358e475053e5d6ec9d59e15dc9746586808cc28f219eb2bdbe14ea65`. Una ricostruzione completa di controllo di `exhaustMainfold.prt` conserva le 38 B-Rep e la mesh visibile di 73.926 triangoli del riferimento.
- Nella prova isolata, prima e dopo, `checkBody` non indica errori. Nessuna curva parametrica mancante e nessuna faccia fallita nella triangolazione. Le 1.224 proiezioni indipendenti sui supporti B-spline, 17 per lato, sono nei limiti. Scarto massimo 9,74163 × 10⁻⁷ mm e rapporto massimo fra scarto e limite locale 0,6468, invariati.
- Applicazione e runner Release ricompilati. Superati 36 gruppi CTest del kernel e 19 della vista. Un eseguibile separato con 11 unità di test del progetto, incluso il confronto con OCCT, supera 184 casi su 184. Si tratta di una selezione mirata della suite.
- Sul modello reale lo spessore richiesto è 0,5 mm e le tre aperture corrispondono alle facce 8, 10 e 9. Partendo dal solido precedente ho misurato la distanza minima al supporto della faccia di origine su 626 punti interni ripartiti fra le otto facce generate. Lo scarto massimo rispetto allo spessore nominale è 3,21 × 10⁻⁸ mm. La prova ruotata di 0,42 radianti dà lo stesso massimo. Con scala uniforme 2,5 e spessore 1,25 mm, con e senza rotazione, il massimo è 8,02 × 10⁻⁸ mm. Tutte le prove restituiscono 19 facce, zero errori di `checkBody` e input invariato. Si tratta di verifiche a campione, non di un limite certificato su ogni punto della superficie.
- In `kernel/tests/test_shell.cpp` il test di cucitura confronta i risultati binari e controlla che una cavità sottile non riusi un volume incerto. In `kernel/tests/test_bspline_surface.cpp` una rete di 4.900 pezze con nodi semplici, doppi e tripli produce gli stessi nodi e 78.400 poli bit per bit uguali all’estrazione tramite curve.
- La mappa generata da `tools/generate_architecture.py` riporta 977 file e 14.518 relazioni, zero unità con diagnostica. Ho verificato chiamanti, dipendenze e inclusioni del nuovo header registrato in `kernel/CMakeLists.txt`.

## Ripetizione

Impostare `DIR` sulla cartella che contiene la stessa versione dei modelli. Il profilo su stderr espone i tempi di ogni lavorazione e della preparazione della selezione. L'output JSON contiene le impronte delle B-Rep e delle mesh.

```sh
export QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion
export FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$DIR/Fionda.prt"
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$DIR/exhaustMainfold.prt" --rebuild
```

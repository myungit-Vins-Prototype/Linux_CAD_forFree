# Applicatore4 in Documenti · ricalcolo completo della storia

23 dicembre 2026. ForgeCAD Release, CPU Intel Xeon W-10885M a 8 core e 16 thread logici. Il confronto parte dalla build successiva al [primo intervento](velocita-applicatore4.md) e riguarda solo `Documenti/File_Esempio/Applicatore4.prt` del 20 dicembre, 11.594 byte. Nessun intervento specifico sul TPMS e nessuna prova sul documento Desktop.

La mediana del ricalcolo completo con preparazione della vista passa da **4,182 a 2,375 s**, un risparmio di **1,807 s (43,2%)**. Le cinque prove aggiornate sono comprese tra 2,335 e 2,539 s. Sweep 4 e Differenza 6 scendono rispettivamente di 684 e 386 ms. I tempi residui più alti sono quelli di Raccordo 22 (430 ms), Rivoluzione 19 (376 ms) e Sweep 4 (342 ms). Ripetizione 5 e Raccordo 24 restano a 17 e 15 ms di mediana.

## Misure per lavorazione

| Lavorazione o misura | Prima, cinque prove (s) | Dopo, cinque prove (s) | Mediana prima (s) | Mediana dopo (s) | Variazione |
|---|---:|---:|---:|---:|---:|
| Lettura e ricalcolo | 4,301 · 4,109 · 4,160 · 4,545 · 4,183 | 2,540 · 2,353 · 2,376 · 2,386 · 2,336 | 4,183 | 2,376 | −43,2% |
| Ricalcolo e preparazione vista | 4,299 · 4,108 · 4,159 · 4,544 · 4,182 | 2,539 · 2,352 · 2,375 · 2,385 · 2,335 | 4,182 | 2,375 | −43,2% |
| Sweep 4 | 1,034 · 1,026 · 1,023 · 1,021 · 1,042 | 0,435 · 0,336 · 0,342 · 0,337 · 0,342 | 1,026 | 0,342 | −66,7% |
| Differenza 6 | 0,571 · 0,557 · 0,577 · 0,551 · 0,555 | 0,213 · 0,170 · 0,169 · 0,186 · 0,171 | 0,557 | 0,171 | −69,3% |
| Raccordo 22 | 0,553 · 0,551 · 0,545 · 0,601 · 0,547 | 0,449 · 0,430 · 0,424 · 0,437 · 0,421 | 0,551 | 0,430 | −22,0% |
| Rivoluzione 19 | 0,483 · 0,466 · 0,483 · 0,573 · 0,479 | 0,374 · 0,366 · 0,376 · 0,383 · 0,381 | 0,483 | 0,376 | −22,2% |
| Raccordo 23 | 0,311 · 0,310 · 0,317 · 0,388 · 0,331 | 0,256 · 0,247 · 0,247 · 0,245 · 0,238 | 0,317 | 0,247 | −22,1% |
| Raccordo 20 | 0,325 · 0,252 · 0,266 · 0,259 · 0,258 | 0,173 · 0,161 · 0,180 · 0,173 · 0,157 | 0,259 | 0,173 | −33,2% |
| Raccordo 17 | 0,166 · 0,143 · 0,144 · 0,139 · 0,153 | 0,096 · 0,106 · 0,107 · 0,106 · 0,105 | 0,144 | 0,106 | −26,4% |
| Raccordo 14 | 0,133 · 0,140 · 0,133 · 0,191 · 0,135 | 0,077 · 0,082 · 0,079 · 0,076 · 0,078 | 0,135 | 0,078 | −42,2% |
| Raccordo 13 | 0,109 · 0,103 · 0,103 · 0,142 · 0,104 | 0,047 · 0,049 · 0,048 · 0,047 · 0,047 | 0,104 | 0,047 | −54,8% |
| Raccordo 15 | 0,103 · 0,102 · 0,104 · 0,129 · 0,106 | 0,056 · 0,057 · 0,055 · 0,056 · 0,055 | 0,104 | 0,056 | −46,2% |
| Estrusione 16 | 0,098 · 0,092 · 0,093 · 0,121 · 0,092 | 0,071 · 0,070 · 0,070 · 0,069 · 0,071 | 0,093 | 0,070 | −24,7% |
| Raccordo 16 | 0,089 · 0,086 · 0,088 · 0,088 · 0,089 | 0,056 · 0,057 · 0,056 · 0,055 · 0,054 | 0,088 | 0,056 | −36,4% |
| Rivoluzione 9 | 0,078 · 0,078 · 0,076 · 0,103 · 0,076 | 0,053 · 0,055 · 0,053 · 0,055 · 0,054 | 0,078 | 0,054 | −30,8% |
| Estrusione 11 | 0,074 · 0,068 · 0,070 · 0,087 · 0,069 | 0,047 · 0,047 · 0,047 · 0,046 · 0,043 | 0,070 | 0,047 | −32,9% |
| Ripetizione 5 | 0,018 · 0,017 · 0,017 · 0,017 · 0,017 | 0,024 · 0,017 · 0,017 · 0,017 · 0,020 | 0,017 | 0,017 | +0,0% |
| Raccordo 24 | 0,018 · 0,015 · 0,015 · 0,015 · 0,015 | 0,020 · 0,015 · 0,015 · 0,015 · 0,015 | 0,015 | 0,015 | +0,0% |
| Lettura | 0,002 · 0,001 · 0,001 · 0,001 · 0,001 | 0,001 · 0,001 · 0,001 · 0,001 · 0,001 | 0,001 | 0,001 | — |
| Rivoluzione 1 | 0,001 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 3 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Elica 2 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 1 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |

## Come leggere i risultati

Il runner legge una copia del PRT, azzera le geometrie eventualmente salvate e forza la rigenerazione delle 20 voci, compresi i due piani e l’elica. I tempi della riga **Ricalcolo e preparazione vista** comprendono la mesh visibile. La riga **Lettura e ricalcolo** comprende anche la lettura del documento. Il confronto delle impronte viene eseguito dopo aver fermato il cronometro. La misura in modalità offscreen esclude il primo fotogramma a schermo e l’interazione.

Cinque prove per build in processi separati e alternati. Il runner registra la durata di costruzione di ciascuna voce in millisecondi interi. Più lavorazioni possono procedere insieme, quindi la somma non rappresenta il tempo totale. Sotto i 10 ms di mediana iniziale si omette la variazione percentuale. La durata riportata per ciascuna voce è quella della lavorazione nel contesto della storia.

```sh
QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion \
FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1 \
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$copia" --rebuild
```

## Interventi sul kernel

- **Sweep**. La validazione aveva 1.280 celle di partenza. Nel profilo iniziale i due rami principali impiegavano circa 400 ms ciascuno e il confronto tra i due circa 6 ms. In `fk_sweep_surface_validation.cpp` i sottoalberi disgiunti usano fino a otto worker con cache locali. Le derivate delle celle comuni vengono preparate prima di distribuirle. Le coppie di fratelli si verificano risalendo per livelli. Se una quota locale non basta, si riparte dall’albero originale in ordine seriale e con i limiti impostati. In `fk_sweep_atlas.cpp` le verifiche di testa e fianco possono procedere insieme sulle reti più grandi.
- **Intersezioni**. In `fk_marching.cpp` le direzioni delle derivate delle superfici razionali vengono limitate tramite i coefficienti di Bernstein del numeratore della derivata omogenea. Il filtro considera tutti i rami vicini e, se serve, quattro sottoparti della pezza razionale. Le direzioni incerte restano alla verifica completa. In una griglia 5 × 5 ogni blocco 2 × 2 contiene uno dei quattro punti con entrambi gli indici dispari, numerando da zero. Si può escludere la coincidenza di area se questi punti sono distanti o trasversali su tutte le pezze vicine di entrambi i lati. Il calcolo dei tagli resta quello originale quando il filtro è inconcludente.
- **Raccordi e rifili UV**. In `fk_pcurve.cpp` la ricerca di una rappresentazione affine si può interrompere su spline non periodiche e prive di lati degeneri quando gli scarti interni superano un maggiorante ricavato dal dominio UV. Il fit mantiene gli stessi campioni e la stessa tolleranza. I bordi con più poli iniziano prima, conservando l’ordine di pubblicazione e delle eccezioni. In `fk_body_check.cpp` e durante il fit i worker disponibili possono dividersi le misure di uno stesso bordo lungo.
- **Booleane e riferimenti della storia**. In `fk_curve_algo.cpp` i box di gruppi di 32 tratti consecutivi evitano scansioni complete delle spline lunghe nelle proiezioni entro una distanza. L’ordine dei candidati e le visite multiple ai nodi restano invariati. In `fk_classify.cpp` ogni thread può riutilizzare fino a 64 limiti di superficie già calcolati per la stessa decomposizione e la stessa finestra UV. Entrambe le cache usano riferimenti deboli.

Le ottimizzazioni si attivano per caratteristiche geometriche e risorse disponibili, senza dipendenze dal nome del file o dai numeri delle lavorazioni. I guadagni possono variare su documenti e CPU diversi. Nessun cambiamento al formato PRT o alle tolleranze geometriche.

## Controlli

- Il PRT di partenza ha impronta SHA-256 `6045d8ee94c11ca98fb387d0fd26fbe0e2b6effc089e1108359e5bf7522174ea`.
- Prove in memoria su contatti e coincidenze di spline con pesi non separabili, proiezioni ripetute ai confini dei gruppi, due finestre UV disgiunte, curva affine e curva con una deviazione locale, validazione di 128 carte con una o quattro unità di lavoro. Controllati anche i limiti di visita esatti e insufficienti.
- Prova numerica aggiuntiva su 5.000 pezze razionali con gradi da 1 a 5. Per 4.253 pezze il filtro ha prodotto un limite utile. Tutte le 514.613 normali campionate, compresi i bordi, vi rientrano entro il margine di confronto di 1e-11 sulla distanza fra versori. Questa prova a campione integra i test sui contatti e le verifiche delle B-Rep.
- App e runner Release ricompilati. Superati 635/635 test del kernel. Fionda, exhaustMainfold e SurfaceModellingExample219 conservano le impronte delle B-Rep e delle mesh visibili precedenti, rispettivamente su 16, 38 e 28 corpi validi. Queste prove sotto carico verificano la geometria e sono escluse dal confronto dei tempi.
- Aggiornato `tools/generate_architecture.py`. La vista locale ha superato la verifica su 977 file e 14.577 relazioni. Controllati i collegamenti di chiamata in entrambi i versi e le inclusioni dei moduli modificati.
- CTest ha superato tutte le 82 prove selezionate. Nelle dieci rigenerazioni di Applicatore4 nessun errore, nessuno stadio rinviato, nessuna B-Rep o mesh recuperata dal file. Le impronte SHA-256 delle 17 B-Rep serializzate e della mesh visibile di 109.752 triangoli coincidono con quelle precedenti. L’originale è invariato.

# Applicatore4 · Raccordo 22 e Rivoluzione 19

23 dicembre 2026. L’obiettivo è scendere sotto 2 s per la rigenerazione completa con preparazione della vista. La [misurazione precedente](applicatore4-algoritmi.md) era di 2,088 s. Il confronto qui sotto ripete la misura sulla stessa copia di `Documenti/File_Esempio/Applicatore4.prt` con i due eseguibili Release. Esclusi il modello sul Desktop e il codice TPMS.

**Cinque prove su cinque sotto 2 s.** Mediana del ricalcolo con preparazione della vista di **1,915 s**, minimo 1,859 s e massimo 1,988 s. Includendo la lettura, mediana 1,916 s e massimo 1,989 s. Raccordo 22 passa da 427 a 311 ms (−27,2%) e Rivoluzione 19 da 393 a 221 ms (−43,8%).

La versione precedente ha impiegato 2,367 s di mediana in questa sessione, con una variabilità di 2,243–2,733 s. Il risparmio di 451 ms (19,1%) è calcolato prima degli arrotondamenti. Rispetto ai 2,088 s registrati nella sessione precedente la nuova mediana è inferiore di 173 ms (8,3%). Il carico della macchina incide sulle misure. Il margine di 12 ms sul ricalcolo più lento rende possibile superare la soglia in altre condizioni.

## Dove si spendeva il tempo

Su Rivoluzione 19 il costo principale veniva dalla booleana che integra la rivoluzione nel pezzo. In una traccia diagnostica la ricerca delle intersezioni su 43 coppie ha impiegato circa 170 ms. La successiva suddivisione di una singola faccia con 652 tagli e 1.304 semispigoli ha richiesto circa 155 ms. Per decidere se il contorno ripercorresse interamente un taglio si cercavano i gemelli anche dopo aver incontrato un arco senza gemello.

Su Raccordo 22 il calcolo delle sezioni e delle curve di rifilo era accompagnato dalla ricostruzione delle origini degli spigoli e dai controlli di orientamento. Il controllo finale dipende dalle aree dei contorni nel piano parametrico. Su una curva lunga sono migliaia di intervalli su cui eseguire la quadratura.

## Come il kernel sceglie il calcolo

- In `fk_boolean.cpp` il primo arco senza gemello esclude il contorno interamente ripercorso. In assenza di tale prova la ricerca prosegue. La classificazione dei punti riutilizza i limiti esatti e i dati dei contorni della coppia di facce. I classificatori vengono rilasciati alla fine del lavoro sulla coppia. Nella scelta della sonda per un foro, se la distanza minima è già pari o inferiore al miglior valore, le altre copie periodiche possono solo diminuire quel minimo.
- In `fk_history.cpp` i limiti delle facce vengono calcolati alla prima necessità. Il confronto degli spigoli nuovi si svolge per faccia. Con almeno quattro facce e 64 combinazioni faccia-spigolo il kernel può assegnarlo a un massimo di 12 thread, nei limiti del budget disponibile. I risultati vengono registrati in ordine di operando e di faccia. Si rispettano le origini esplicite.
- In `fk_blend_surface.cpp` i quattro sistemi di controllo delle perturbazioni e quello della derivata di sezione hanno la stessa matrice. Si scelgono i pivot e si esegue l’eliminazione una volta sola per tutti e cinque i termini noti. Nella ricerca dei flessi una valutazione fornisce punto e derivata.
- In `fk_profile.cpp` le B-spline con almeno 512 intervalli possono ripartire le quadrature adattive in blocchi da 64, su un massimo di otto thread. L’accumulo dei contributi segue sempre l’ordine originale. Il calcolo resta seriale sui profili brevi e nei lavori paralleli senza risorse riservate.
- In `fk_curve_algo.cpp` la proiezione su una B-spline con pesi positivi e almeno 128 tratti nella finestra usa i limiti di gruppi di 32 tratti, fino a 65.536 tratti totali, per punti finiti. Si apre un gruppo se il suo limite inferiore può competere con il miglior candidato e precedere il prossimo tratto. A pari distanza si apre prima il gruppo, poi si decide per indice come nella coda completa. Per le altre dimensioni si usa direttamente la coda dei tratti.
- In `fk_surface_algo.cpp` la bisezione di Bézier riutilizza la memoria della pezza originale per il figlio destro. Si riusa il centro già valutato solo se ricade nella finestra UV. Restano i limiti geometrici, il raffinamento e la ricerca sui bordi.

Sono regole generali basate su geometria, quantità di lavoro e disponibilità di thread. I nomi delle lavorazioni e del documento non entrano nella scelta. Restano invariate le tolleranze, la doppia precisione e le verifiche di validità.

## Metodo di misura

Cinque processi per versione, ordine AB BA AB BA AB, A precedente e B aggiornata, sulla stessa CPU Intel Xeon W-10885M. La misura principale `load_seconds` include ricalcolo e preparazione della mesh visibile. `open_seconds` comprende anche la lettura del documento. Sono esclusi avvio della GUI, primo fotogramma, confronto delle impronte e strumentazione diagnostica interna. I tempi delle singole lavorazioni sono riportati dal profiler in millisecondi interi. Le mediane non sono additive. Sotto 10 ms iniziali la variazione percentuale è omessa.

```sh
QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion \
FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1 \
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$COPIA_APPLICATORE4" --rebuild
```

## Documenti

| Lavorazione o misura | Prima, cinque prove (s) | Dopo, cinque prove (s) | Mediana prima (s) | Mediana dopo (s) | Variazione |
|---|---:|---:|---:|---:|---:|
| Lettura e ricalcolo | 2,315 · 2,367 · 2,244 · 2,734 · 2,503 | 1,939 · 1,860 · 1,989 · 1,908 · 1,916 | 2,367 | 1,916 | −19,1% |
| Ricalcolo e preparazione vista | 2,313 · 2,367 · 2,243 · 2,733 · 2,502 | 1,938 · 1,859 · 1,988 · 1,907 · 1,915 | 2,367 | 1,915 | −19,1% |
| Raccordo 22 | 0,402 · 0,427 · 0,418 · 0,477 · 0,464 | 0,311 · 0,309 · 0,317 · 0,311 · 0,307 | 0,427 | 0,311 | −27,2% |
| Rivoluzione 19 | 0,350 · 0,393 · 0,378 · 0,455 · 0,395 | 0,216 · 0,221 · 0,227 · 0,221 · 0,214 | 0,393 | 0,221 | −43,8% |
| Sweep 4 | 0,253 · 0,257 · 0,225 · 0,263 · 0,273 | 0,248 · 0,190 · 0,259 · 0,204 · 0,253 | 0,257 | 0,248 | −3,5% |
| Raccordo 23 | 0,227 · 0,235 · 0,222 · 0,267 · 0,253 | 0,192 · 0,211 · 0,203 · 0,211 · 0,205 | 0,235 | 0,205 | −12,8% |
| Raccordo 20 | 0,170 · 0,184 · 0,170 · 0,264 · 0,205 | 0,158 · 0,152 · 0,161 · 0,153 · 0,150 | 0,184 | 0,153 | −16,8% |
| Differenza 6 | 0,182 · 0,178 · 0,177 · 0,216 · 0,181 | 0,167 · 0,157 · 0,162 · 0,187 · 0,162 | 0,181 | 0,162 | −10,5% |
| Raccordo 17 | 0,107 · 0,111 · 0,110 · 0,109 · 0,119 | 0,108 · 0,107 · 0,119 · 0,105 · 0,105 | 0,110 | 0,107 | −2,7% |
| Raccordo 14 | 0,089 · 0,087 · 0,080 · 0,090 · 0,091 | 0,080 · 0,077 · 0,080 · 0,081 · 0,080 | 0,089 | 0,080 | −10,1% |
| Estrusione 16 | 0,076 · 0,071 · 0,067 · 0,091 · 0,073 | 0,063 · 0,060 · 0,064 · 0,066 · 0,062 | 0,073 | 0,063 | −13,7% |
| Raccordo 15 | 0,061 · 0,063 · 0,057 · 0,075 · 0,069 | 0,059 · 0,056 · 0,060 · 0,057 · 0,058 | 0,063 | 0,058 | −7,9% |
| Raccordo 13 | 0,065 · 0,060 · 0,051 · 0,062 · 0,060 | 0,052 · 0,046 · 0,055 · 0,049 · 0,050 | 0,060 | 0,050 | −16,7% |
| Rivoluzione 9 | 0,069 · 0,059 · 0,058 · 0,057 · 0,058 | 0,056 · 0,053 · 0,068 · 0,053 · 0,051 | 0,058 | 0,053 | −8,6% |
| Raccordo 16 | 0,055 · 0,061 · 0,054 · 0,063 · 0,057 | 0,046 · 0,051 · 0,048 · 0,047 · 0,048 | 0,057 | 0,048 | −15,8% |
| Estrusione 11 | 0,058 · 0,051 · 0,051 · 0,068 · 0,045 | 0,047 · 0,041 · 0,043 · 0,041 · 0,049 | 0,051 | 0,043 | −15,7% |
| Ripetizione 5 | 0,018 · 0,020 · 0,017 · 0,020 · 0,019 | 0,017 · 0,016 · 0,017 · 0,017 · 0,017 | 0,019 | 0,017 | −10,5% |
| Raccordo 24 | 0,020 · 0,015 · 0,015 · 0,016 · 0,016 | 0,014 · 0,014 · 0,015 · 0,015 · 0,016 | 0,016 | 0,015 | −6,2% |
| Lettura | 0,002 · 0,001 · 0,001 · 0,001 · 0,001 | 0,001 · 0,001 · 0,001 · 0,001 · 0,001 | 0,001 | 0,001 | — |
| Rivoluzione 1 | 0,001 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 3 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Elica 2 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 1 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |

## Verifiche

- File di 11.594 byte, SHA-256 `6045d8ee94c11ca98fb387d0fd26fbe0e2b6effc089e1108359e5bf7522174ea`. Originale e copia coincidono.
- I nuovi casi in memoria in `kernel/tests/test_curve_algo.cpp` e `kernel/tests/test_history.cpp` controllano la scelta fra minimi equivalenti su gruppi diversi, l’area di una spline chiusa di 777 tratti e l’ordine delle origini su due operandi in serie e in parallelo.
- Prova numerica separata con seme 142219 e gradi 1, 2, 3 e 5, anche con pesi razionali e intervalli parziali. Su 6.400 proiezioni di curve 2D e 3D, 640 proiezioni di superfici e 40 aree, i 261.440 byte dei risultati in doppia coincidono fra le versioni.
- Dieci rigenerazioni di Applicatore4 con 20 voci, 17 B-Rep valide e una mesh visibile di 109.752 triangoli. In tutte le prove coincidono le impronte SHA-256 dei corpi e della mesh. Nessun errore, stadio rinviato, corpo o mesh recuperato dalla cache. Nessun calcolo CUDA o di coppie su GPU.
- Anche le copie di Fionda, exhaustMainfold e SurfaceModellingExample219 conservano tutte le impronte di riferimento delle 16, 38 e 28 B-Rep e delle 2, 1 e 2 mesh visibili rispettivamente. Su questi file si è verificata la geometria. Le prove non costituiscono un confronto di velocità sugli altri modelli.
- Compilati l’applicazione e i programmi di misura e test in Release. Superati 638/638 casi del kernel e 82/82 test CTest selezionati. Vista architetturale rigenerata e verificata con controllo di otto descrizioni e undici relazioni di chiamata in entrambi i versi. Per la funzione template di proiezione il grafo collega il test alla dichiarazione in `fk_curve_algo.h`.

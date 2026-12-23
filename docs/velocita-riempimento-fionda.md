# Riempimento 1 di Fionda

22 dicembre 2026 · Linux Release

**Riempimento 1 passa da 2,118 a 1,067 s durante la ricostruzione e l’apertura di Fionda da 4,009 a 2,991 s.** Geometria identica byte per byte, anteprima trasparente con le stesse curve U/V in creazione e modifica.

## Anteprima

In `forgeCad2026_feature_preview.cpp` mancava Riempimento fra le funzioni che richiedono la griglia completa. In `forgeCad2026_viewport_render.cpp` mancava fra le superfici semitrasparenti. Ora richiede lo stesso stile in creazione, modifica con riuso e modifica con ricalcolo. La griglia rimane separata dai dati persistenti della mesh.

Il test `--individual-fill` in `tests/test_viewport.cpp` verifica la nuova funzione, la prima modifica di un corpo costruito separatamente, una seconda modifica con griglia disponibile e il cambio di influenza. Verifica stile, curve, identità della B-Rep e condivisione dei vertici quando la definizione è invariata. Superato in Qt offscreen.

La vista in `forgeCad2026_viewport_render.cpp` considera solo la parte della superficie più vicina per ciascun pixel e applica il colore con opacità 42%. Questo evita accumuli di colore sui lembi sovrapposti. In `forgeCad2026_viewport_frame.cpp` le curve del riempimento su bgfx usano lo stesso scostamento di profondità dei bordi della mesh. Il primo tentativo senza scostamento lasciava piccoli vuoti nei tratti visibili in Vulkan.

Su Wayland virtuale e Quadro RTX 3000 ho acquisito la nuova funzione e due riaperture in modifica sulla storia di Fionda fino a Riempimento 1. In ogni modalità ci sono otto curve e 3.264 vertici. A parità di renderer le immagini in creazione e modifica sono identiche. Rimuovendo solo la griglia cambiano 1.541 pixel in OpenGL e 884 in bgfx Vulkan a 960 × 720. La prima modifica con B-Rep e mesh già pronte ha richiesto 4 ms in OpenGL e 2 ms in Vulkan per la preparazione, la successiva meno di 1 ms. Il tempo esclude il disegno e la ricostruzione delle dipendenze. Metal e Direct3D non provati.

## Misure

Linux x86-64, Xeon W-10885M con 16 processori logici, Release. Cinque coppie sullo stesso PC con ordine alternato e nuovo processo a ogni prova. Il riferimento è la [versione con l'offset già ottimizzato](velocita-offset-fionda.md), rimisurata in questa sessione. L'apertura Qt fuori schermo comprende la ricostruzione e la preparazione delle mesh visibili. Il primo fotogramma e la preparazione della selezione in background sono esclusi. La prova isolata usa la storia fino alla funzione precedente e cronometra solo `buildGeometry`. File di ingresso invariato, SHA-256 `202d67b1206f53422f0ad669a6f6f7ad61944fe751a4c3a92da7998ce2758365`.

| Misura | Prima (ms) | Dopo (ms) | Mediana prima → dopo (ms) | Riduzione |
|---|---:|---:|---:|---:|
| Riempimento 1 durante l'apertura | 2003 / 1994 / 2118 / 2255 / 2269 | 1067 / 1029 / 1104 / 1210 / 1023 | 2118 → 1067 | 49,6% |
| Riempimento 1 isolato | 2025 / 2163 / 2046 / 2026 / 2028 | 1115 / 1120 / 1075 / 1072 / 1117 | 2028 → 1115 | 45,0% |
| Svuota 1 | 1622 / 1555 / 1613 / 1727 / 1621 | 1638 / 1639 / 1623 / 1660 / 1588 | 1621 → 1638 | −1,0% |
| Raccordo 21 | 101 / 98 / 99 / 102 / 100 | 102 / 99 / 107 / 104 / 101 | 100 → 102 | −2,0% |
| Apertura Fionda | 3922 / 3821 / 4009 / 4272 / 4201 | 2991 / 2949 / 3023 / 3166 / 2902 | 4009 → 2991 | 25,4% |
| Durata processo di apertura | 4256 / 4204 / 4346 / 4621 / 4534 | 3321 / 3339 / 3367 / 3517 / 3234 | 4346 → 3339 | 23,2% |

Il risparmio mediano è di 1,051 s sulla lavorazione e di 1,018 s sull'apertura. La misura precedente di 1,862 s per il riempimento risale a un'altra sessione. Le piccole variazioni in aumento su Svuota 1 e Raccordo 21 ricadono in intervalli sovrapposti. Il picco mediano di memoria residente del processo nella prova isolata è passato da 75,4 a 74,1 MiB. Tutte le aperture di Fionda hanno ricostruito la storia senza cache, CUDA o stadi differiti.

## Interventi nel kernel

- In `kernel/fk_fill.cpp` i quattro aggiornamenti della curvatura nel percorso parametrico 3D hanno la stessa matrice e termini noti diversi. Il primo calcola il fattore di Cholesky, gli altri tre lo riusano nella stessa griglia. Il primo fit senza vincoli G2 ha un fattore proprio. Nessun riuso fra documenti, livelli o cambi di metrica.
- La normalizzazione dell'energia usa direttamente la diagonale della flessione e le matrici di Gram già disponibili. Il prodotto per il residuo scorre colonne contigue. La fattorizzazione e le sostituzioni lavorano su gruppi di quattro coefficienti mantenendo l'ordine dei contributi in ciascun valore.
- Per gli archi verticali parametrizzati sulle corde ogni livello parte dagli stessi dati. Se lo scarto precedente supera otto volte la tolleranza e sono disponibili almeno sei thread, le ultime due griglie possono procedere insieme. L'anticipo si applica da 32 campate, con limite di 96, fuori da altre regioni parallele. Ogni griglia usa fino a tre worker per le coordinate. La prima griglia accettabile mantiene la precedenza, anche quando il calcolo anticipato finisce prima. Il costo possibile è lavoro extra se basta la penultima griglia.
- Per verificare l'interno, su ciascuna ordinata V si selezionano una volta i lati che l'attraversano e si applica lo stesso test di orientamento in U. Restano tutti i nove punti per cella, le verifiche di finitezza e del Jacobiano, i controlli di bordo e continuità, gli 80 passi duali e i due passi di raffinamento numerico. Nessuna modifica alle tolleranze.

## Precisione e regressioni

- Sulla copia di Fionda, la B-Rep di Riempimento 1 è identica prima e dopo, sia in esecuzione seriale sia parallela. Confronto diretto dei 178.072 byte e SHA-256 `50fded6ce118f2c95b742161a84c307ff6d714b0229fb71deeee4ce9e9550112`.
- Verifica stretta con `checkBody` senza errori, nessuna curva parametrica mancante e nessuna faccia fallita nella tassellazione. Proiezione indipendente di 257 punti per ciascuno dei sei bordi, 1.542 su 1.542 entro le tolleranze originali. Distanza massima di proiezione 6,01905 × 10⁻⁶ mm. Sono verifiche campionate.
- Rimane l'avviso preesistente sui bordi tolleranti. Lo scarto a pari parametro al livello finale di 96 campate è circa 1,25 × 10⁻⁵ mm, sopra l'obiettivo di 10⁻⁶ mm. La misura di tangenza resta 0,048° e quella di curvatura trasversale 0,081 mm⁻¹. La distanza di proiezione minima e lo scarto a pari parametro sono misure diverse.
- `kernel/tests/test_fill.cpp` controlla la priorità della prima griglia accettabile e il rifiuto di una piega interna su un contorno con archi verticali e supporto cilindrico G2.

- Superati i 45 gruppi CTest selezionati su Linux Release, 26 della vista e 19 del kernel. Le 20 prove di Riempimento sono state eseguite anche con il vecchio e il nuovo `fk_fill.cpp`, registrando in un programma di prova ogni B-Rep prodotta. Tutte le 38 coppie sono identiche byte per byte.
- Verificati gli stessi risultati per le 16 B-Rep e la mesh visibile di Fionda (35.978 triangoli) e per le 38 B-Rep e la mesh visibile di exhaustMainfold rigenerato (73.926 triangoli). Il controllo `--audit-sheet-history` restituisce lo stesso resoconto su Fionda, con zero problemi sui 16 corpi.

App e runner Release ricompilati. Vista architetturale aggiornata e verificata su 977 file e 14.518 relazioni, senza diagnostica. Controllo delle differenze Git superato.

## Ripetere la misura

```sh
export QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion
export FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$DIR/Fionda.prt"
forgecad-release/forgecad_view_tests --individual-fill
forgecad-release/kernel/forgekernel_surface_tools_tests Fill
```

`DIR` indica la cartella della copia di prova. Il profilo per lavorazione è scritto sul canale degli errori. Le sonde per la singola funzione, il confronto seriale, le proiezioni aggiuntive e l'acquisizione dei fotogrammi sono programmi locali usati fuori dal repository.

# SurfaceModellingExample219 · Svuota 1 e Solido cucito 40

22 dicembre 2026. Questa seconda serie parte dalla build successiva al [primo intervento sulle superfici](velocita-219.md). La versione iniziale di questa tabella contiene già le ottimizzazioni di quel rapporto.

## Risultati

| Documento e misura | Prima, tre prove (s) | Dopo, tre prove (s) | Mediana prima (s) | Mediana dopo (s) | Variazione |
|---|---:|---:|---:|---:|---:|
| 219 · Svuota 1 | 10,752 · 10,747 · 10,891 | 7,993 · 8,064 · 8,048 | 10,752 | 8,048 | −25,1% |
| 219 · Solido cucito 40 | 9,105 · 9,308 · 9,471 | 6,897 · 7,028 · 6,731 | 9,308 | 6,897 | −25,9% |
| 219 · somma dei due tempi | 19,857 · 20,055 · 20,362 | 14,890 · 15,092 · 14,779 | 20,055 | 14,890 | −25,8% |
| 219 · ricostruzione | 38,747 · 39,036 · 40,302 | 33,097 · 33,474 · 32,878 | 39,036 | 33,097 | −15,2% |
| Fionda · Svuota 1 | 1,477 · 1,639 · 1,647 | 1,479 · 1,610 · 1,596 | 1,639 | 1,596 | −2,6% |
| Fionda · Solido cucito 19 | 0,025 · 0,025 · 0,023 | 0,023 · 0,023 · 0,022 | 0,025 | 0,023 | −8,0% |
| Fionda · ricostruzione | 2,781 · 2,970 · 2,957 | 2,882 · 2,908 · 2,900 | 2,957 | 2,900 | −1,9% |
| exhaustMainfold · ricostruzione | 8,786 · 8,631 · 8,688 | 8,773 · 8,617 · 8,576 | 8,688 | 8,617 | −0,8% |

La ricostruzione del 219 risparmia 5,939 s in mediana (−15,2%). I due tempi presi insieme scendono di 5,165 s (−25,8%). Anche la prova più lenta della nuova versione è più veloce della migliore del riferimento su entrambe le funzioni. La differenza fra i tempi del riferimento e il rapporto precedente deriva dalle nuove misure, eseguite sulle due versioni nella stessa serie. Su Fionda la mediana dello svuotamento scende di 43 ms, con intervalli di tempo sovrapposti. Su exhaustMainfold il tempo totale scende di 71 ms in mediana. Con tre prove per versione e differenze inferiori al 2% sui due documenti di controllo, i dati non dimostrano un guadagno stabile sul CAD nel suo insieme.

La somma delle due durate è calcolata in ciascuna prova prima di prendere la mediana. Il tempo complessivo è misurato dal programma e comprende anche il resto della storia e le mesh visibili. Le lavorazioni indipendenti possono sovrapporsi.

## Come ripetere la misura

Linux x86-64, Intel Xeon W-10885M, 16 processori logici, CMake Release. Per ogni documento si usano una copia e un nuovo processo per ogni prova. La sequenza è prima/dopo, dopo/prima, prima/dopo. Si confrontano i valori `costruzione` del profilo e il campo `open_seconds` del risultato JSON. Sono esclusi avvio dell'applicazione e primo fotogramma interattivo.

```sh
export QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion
export FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$COPIA" --rebuild
```

Per il 219 è stata usata la versione da 176.177 byte in `Documenti/Cad_Example`, SHA-256 `9c245711884cc92c0d42b65eec3e80af1306fd42ad2bb4b15163b1ae91b8670b`. Il programma ricostruisce anche Fionda ed exhaustMainfold con la stessa opzione. I tempi delle prove strumentate e di quelle concorrenti con le compilazioni sono esclusi dalle mediane.

## Interventi nel kernel

- **Offset e cuciture**. Sul 219 un solo bordo con 140 campate iniziali richiedeva circa 2,55 s in una prova strumentata di Svuota 1. In `kernel/fk_offset.cpp` i thread già attivi si dividono anche un singolo bordo lungo. Il percorso riguarda le funzioni interne di offset con appoggi immutabili, tra 32 e 4.096 campate. I blocchi di quattro campate hanno campioni privati, derivate unilaterali, passo calcolato sul dominio originale e un unico limite di 32.768 visite. Poli e nodi vengono ricomposti nell'ordine del bordo. Il calcolo seriale resta disponibile e le funzioni di valutazione fornite dal chiamante seguono il percorso precedente.
- **Verifica dei bordi**. In `kernel/fk_mass.cpp` e `kernel/fk_pcurve_checks.h` il limite superiore continuo del residuo di Bernstein è separato dal massimo campionato dell'assemblaggio. Serve quando un bordo dello svuotamento riappare nella cucitura. Il riuso richiede gli stessi oggetti spline vivi per curva 3D, traccia UV e superficie, gli stessi estremi e un limite che soddisfi la tolleranza corrente. La tabella usa riferimenti deboli, conserva al massimo 4.096 voci e termina con la ricostruzione. Nessuna modifica al formato del documento.
- **Orientamento dei gusci**. Su reti molto allungate, invertire un punto 3D su un bordo approssimato impediva talvolta di scegliere l'asse corto per l'integrale di Green. Ora, quando sull'asse corto c'è una sola campata, è ammessa una guida spline i cui poli restano nella prima o nell'ultima campata dell'altro asse. Il calcolo inverte ancora i punti sulla superficie originale e controlla che i risultati, compresi quelli della quadratura adattiva, restino nella campata prevista. Se la guida manca, la verifica fallisce o la quadratura è inconcludente, si ripetono i calcoli sugli assi originali. Nel controllo preliminare sulle NURBS non periodiche di grado elevato si riusa la contrazione della base anche lungo poche campate. Restano le soglie esistenti, la seconda verifica per i gusci sottili e il calcolo completo delle proprietà di massa.
- **Basi e arrotondamento**. In `kernel/fk_bspline_basis.cpp` ogni thread può riusare l'ultima riga per ciascun ordine da zero a tre sui gradi da 8 a 64, confrontando i 2p nodi locali e il parametro bit per bit e verificando grado e modalità di arrotondamento. In `kernel/fk_surface_bound_math.h` gli estremi finiti su binary64 sono spostati di un valore rappresentabile verso l'esterno, compresi i passaggi tra zero, numeri subnormali e normali. Sulle altre rappresentazioni resta `std::nextafter`.

## Precisione e copertura

Compilati l'applicazione e il programma di prova Release Linux. Superati i 75 gruppi CTest selezionati. Le prove del 219 hanno elaborato 41 voci della storia, zero corpi e mesh recuperati dalla cache e zero stadi differiti. Le impronte SHA-256 dei 28 B-Rep e delle due mesh visibili (54.674 triangoli) coincidono in tutte le sei prove. La stessa verifica è stata eseguita per i 16 corpi e la mesh di Fionda (35.978 triangoli) e per i 38 corpi e la mesh del collettore (73.926 triangoli). Aggiornate le descrizioni in `tools/generate_architecture.py`, rigenerata e verificata la vista con 977 file e 14.546 relazioni. Controllate anche le chiamate nelle due direzioni tra moduli interessati e test.

La suite autonoma del kernel è passata integralmente, 631 prove su 631. Le nuove prove in memoria di `kernel/tests/test_shell.cpp`, `test_mass.cpp` e `test_bspline.cpp` verificano l'identità binaria dell'offset seriale e parallelo su una scatola con spigoli a 37 campate, il volume analitico di una calotta razionale con inversione di due bordi e la sostituzione dei nodi nel medesimo vettore. Il gruppo separato `test_surface_curve_bounds.cpp` controlla gli estremi numerici e il rinnovo del certificato quando una curva viene sostituita. Durante lo sviluppo di quest'ultima prova il filtro iniziale non selezionava alcuna faccia della scatola. La prova corretta usa la faccia superiore e controlla che il vecchio riferimento debole scada. Entrambi i nuovi test del gruppo sono passati.

Una sonda esterna al repository ha confrontato 36.480 righe di basi e derivate con la versione iniziale su gradi da 8 a 64, quattro modalità di arrotondamento e vettori di nodi distinti. Un'altra verifica ha confrontato entrambi gli estremi di 999.508 intervalli con `std::nextafter`. Tutti i risultati sono identici bit per bit.

Il valore numerico preliminare usato per scegliere il verso può variare nelle ultime cifre quando cambia l'asse d'integrazione. Su una copia strumentata della build finale, il guscio di 33 facce ha restituito 514.006,6812857405 mm³ sia prima sia dopo. Su quello di 91 facce il flusso è passato da 39.366,013016086444 a 39.366,013016086240 mm³. La differenza relativa è circa 5,2 × 10⁻¹⁵ e il verso è lo stesso. Questi sono controlli di orientamento, distinti dal comando per le proprietà di massa.

## Applicabilità

Le condizioni dipendono da geometria e carico di lavoro. Possono beneficiarne gli svuotamenti con bordi lunghi, gli offset di superfici libere, la chiusura di gusci NURBS e le ricostruzioni che conservano gli stessi bordi tra lavorazioni. I corpi semplici, i bordi brevi, gli assi periodici e le curve modificate possono seguire i percorsi precedenti. L'intervento non cambia salvataggio, lettura delle cache sul disco, rotazione o zoom delle mesh. Le misure sono riferite alla CPU Linux. Restano da misurare gli altri sistemi operativi e l'interazione grafica.

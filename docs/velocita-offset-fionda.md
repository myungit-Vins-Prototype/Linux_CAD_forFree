# Offset di Svuota 1 di Fionda

22 dicembre 2026 · Linux x86-64, Xeon W-10885M, 16 processori logici, Release.

## Risultato

Il riferimento è la [versione che ha già ottimizzato la cucitura e il contenimento](velocita-svuota.md). La misura diretta dell'offset parte dalla B-Rep di `Solido cucito 19`. La misura della funzione completa e quella dell’apertura partono dalla copia originale di `Fionda.prt` di 4.217 byte, SHA-256 `202d67b1206f53422f0ad669a6f6f7ad61944fe751a4c3a92da7998ce2758365`.

**L'offset passa da 1,595 a 0,888 s** in mediana, con una riduzione del 44,3%. Lo svuotamento complessivo risparmia 656 ms e l’apertura 666 ms. Il precedente rapporto usava sonde per fase e una singola misura isolata di circa 1,70 s. Per il confronto attuale ho rimisurato anche la versione precedente senza sonde interne.

| Misura | Prima (ms) | Dopo (ms) | Mediana prima → dopo (ms) | Riduzione |
|---|---:|---:|---:|---:|
| Offset isolato | 1595 / 1546 / 1588 / 1595 / 1603 | 884 / 888 / 898 / 889 / 888 | 1595 → 888 | 44,3% |
| Svuota 1 | 2139 / 2156 / 2130 | 1494 / 1483 / 1456 | 2139 → 1483 | 30,7% |
| Riempimento 1 | 1838 / 1831 / 1844 | 1829 / 1877 / 1862 | 1838 → 1862 | -1,3% |
| Raccordo 21 | 100 / 97 / 99 | 94 / 109 / 95 | 99 → 95 | 4,0% |
| Apertura Fionda | 4259 / 4256 / 4243 | 3590 / 3656 / 3588 | 4256 → 3590 | 15,6% |
| Preparazione selezione in background | 279 / 276 / 323 | 282 / 285 / 290 | 279 → 285 | -2,2% |
| Durata processo di apertura | 4570 / 4561 / 4594 | 3904 / 3974 / 3913 | 4570 → 3913 | 14,4% |

I tempi sono arrotondati al millisecondo. Una riduzione negativa indica un aumento. La mediana di Riempimento 1 cresce di 24 ms e quella della selezione di 6 ms. Gli intervalli delle misure si sovrappongono. Riempimento 1 è adesso la lavorazione più lenta.

Nel processo di prova isolato, inclusa la serializzazione di confronto, la mediana dei picchi di memoria residente passa da 313,5 a 285,2 MiB. Il massimo osservato passa da 313,6 a 320,7 MiB. I fit simultanei rendono il picco variabile. Il tempo CPU utente mediano dello stesso processo scende da 15,71 a 8,62 s.

### Come sono misurati i tempi

- Per l'offset isolato ho eseguito cinque coppie di prove in processi nuovi, alternando l’ordine delle versioni. Il cronometro racchiude solo `offsetJoinedFaces`, dalla chiamata al ritorno della lamina con la sua storia. Lettura, serializzazione di confronto e successiva cucitura sono escluse. L'input ha impronta SHA-256 `b15eb33e6321c38ab9d1991f70aa3fa999ea5356b18c85f317570a2db294c35a`. Le tre aperture del modello restano a distanza zero e le altre otto facce si spostano di 0,5 mm verso l'interno. La risoluzione lineare è 10⁻⁷ mm.
- Ho confrontato le due build Release su tre coppie di aperture complete di Fionda, sempre in processi nuovi. L’ordine è prima/dopo, dopo/prima, prima/dopo. La misura di apertura include lettura, costruzione e preparazione delle mesh visibili. Il tempo del processo include anche la preparazione asincrona della selezione e la chiusura. Qt è fuori schermo, CUDA è disattivata e il primo fotogramma interattivo non è misurato.
- Le misure isolate e quelle della storia completa sono prove separate. Le mediane non sono direttamente sommabili e possono variare con il carico della macchina.

## Dove si risparmia

La profilazione iniziale ha mostrato due superfici bicubiche da 458 × 304 celle e quattro NURBS razionali che attraversano sette griglie prima del risultato di Hermite. Per queste ultime le griglie incontrate dal fit C2 e da quello di Hermite coincidevano. La costruzione della superficie, le curve di cucitura e la verifica degli scarti erano i costi dominanti.

- `kernel/fk_offset.cpp` calcola per asse le basi e le derivate della sorgente ai quarti e le riusa lungo la griglia. Per le istanze trasforma punto e derivate dopo il calcolo nella base. Le superfici periodiche, di grado superiore a sette, con più di 65.536 poli o su griglie sotto 128 celle usano il valutatore diretto.
- Ogni riga dei nodi è assegnata a un solo esecutore. Si conserva il lato di ciascun nodo multiplo e il primo incremento usato per le derivate unilaterali. Le facce più costose condividono il gruppo di lavoro. Quando più di due superfici di partenza raggiungono 4.096 poli si mantengono al massimo quattro fit simultanei.
- I confronti sono organizzati in blocchi da 8 × 8 celle. I lati comuni si riusano soltanto se i parametri calcolati coincidono. Una suddivisione invalida l’intero tratto di interpolazione interessato e i due adiacenti. Una cella può conservare il controllo precedente solo se entrambi gli assi rimangono in tratti invariati. I campioni dell’offset teorico passano da C2 a Hermite soltanto con griglie coincidenti. I due interpolanti vengono verificati separatamente. La memoria dedicata a questo passaggio è limitata a 40.000 celle per superficie, circa 19 MiB di campioni.
- Le proiezioni di cucitura riusano le derivate del passo accettato. Durante i dimezzamenti del passo sulle spline basta il primo ordine per scartare i tentativi senza miglioramento. I passi accettati vengono rivalutati con il secondo ordine. Le verifiche delle curve parametriche piane sono indipendenti, con errori restituiti nell'ordine originario.
- `kernel/fk_bspline_basis.cpp` specializza il calcolo delle basi fino al grado sei per gli ordini di derivazione più frequenti. `kernel/fk_bspline_surface.cpp` accumula insieme numeratore e peso per le derivate razionali fino al terzo ordine. Restano le coordinate locali, le somme nello stesso ordine e la ricorrenza generale per gli ordini superiori.

## Verifiche geometriche

Ho letto la lamina prodotta e ho valutato nuovamente tutti i 21 punti di controllo per cella, più quattro posizioni indipendenti date dal prodotto delle frazioni U (0,137 e 0,638) e V (0,357 e 0,883). La verifica ricalcola punto e normale tramite il percorso generale delle derivate di ordine quattro della superficie di origine. Li confronta con il punto della superficie risultante agli stessi parametri, includendo il verso della faccia e la distanza nominale. I conteggi comprendono i lati comuni.

| Verifica sulle otto facce | Confronti | Scarto massimo (mm) | Oltre 10⁻⁷ mm |
|---|---:|---:|---:|
| 21 campioni per ciascuna delle 346.048 celle | 7.267.008 | 9,9051 × 10⁻⁸ | 0 |
| 4 posizioni ulteriori per cella | 1.384.192 | 8,2589 × 10⁻⁸ | 0 |

La B-Rep dell'offset è identica byte per byte al riferimento anche forzando il calcolo seriale. Sono 41.154.384 byte, SHA-256 `18cec966035301d5cb16b369731d17bf8e253715eae9602298bba7288bd2b15f`. Dopo la cucitura, `Svuota 1` restituisce le stesse 19 facce, SHA-256 `19624e36358e475053e5d6ec9d59e15dc9746586808cc28f219eb2bdbe14ea65`. Nessun errore di `checkBody`, nessuna curva parametrica mancante, nessuna faccia fallita nella triangolazione e 1.224 proiezioni sui bordi entro i rispettivi limiti.

Su 626 punti interni ripartiti fra le otto pareti lo scarto massimo dalla distanza di 0,5 mm è 3,21 × 10⁻⁸ mm. La rotazione di 0,42 radianti dà lo stesso massimo. Con scala uniforme 2,5 e spessore di 1,25 mm lo scarto massimo è 8,02 × 10⁻⁸ mm, con e senza rotazione. Le verifiche a campione non sono una certificazione continua dello scarto su ogni punto delle superfici.

## Test e ripetizione

`kernel/tests/test_offset.cpp` confronta nodi e poli di superfici ruotate polinomiali e razionali con il valutatore diretto. `kernel/tests/test_bspline_surface.cpp` confronta bit per bit le derivate degli ordini da uno a tre con il metodo di ordine quattro anche ai nodi e controlla concorrenza, limiti dei buffer e cancellazione.

- In tutte le aperture di Fionda coincidono le impronte delle 16 B-Rep e della mesh visibile di 35.978 triangoli. Zero corpi o mesh caricati dalla cache e zero stadi differiti. L'originale è invariato. La ricostruzione di controllo di `exhaustMainfold.prt` conserva le 38 B-Rep e la mesh visibile di 73.926 triangoli.
- Applicazione e runner Release ricompilati. Superati i 185 casi della selezione kernel con confronto OCCT. Superati i 19 gruppi CTest della vista. Dei 37 gruppi CTest del kernel, 36 sono passati al primo tentativo. `forgekernel_blend_profile_tests` ha raggiunto il limite di 60 secondi durante la compilazione e i test in parallelo. Il gruppo ripetuto singolarmente ha superato la prova in 27,77 s con lo stesso limite.
- Mappa aggiornata tramite `tools/generate_architecture.py`, 977 file e 14.518 relazioni. Controllati i collegamenti in ingresso e uscita di svuotamento, offset, basi, superfici e test. Controlli della vista e del diff superati.

Per ripetere l’apertura con il profilo per lavorazione, impostare `DIR` sulla cartella dei modelli.

```sh
export QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion
export FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$DIR/Fionda.prt"
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$DIR/exhaustMainfold.prt" --rebuild
```

I programmi per la misura isolata e la verifica punto per punto sono stati usati fuori dal repository. Il runner dell’applicazione espone il tempo complessivo della lavorazione.

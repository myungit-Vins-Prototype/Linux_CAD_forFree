# Distribuzione dinamica di svuotamento e cucitura

Priorità 16 · 21 dicembre 2026 · SurfaceModellingExample219 · Linux x86-64, Xeon W-10885M, build Release, Wayland e OpenGL.

**La geometria diventa selezionabile in 82,70 s contro 96,87 s.** La riduzione media del picco RSS è di 373,04 MiB. Il confronto usa come riferimento la build con la priorità 15 già integrata.

## Risultati

| Grandezza | Prima | Dopo | Variazione |
|---|---:|---:|---:|
| Svuota 1 | 32,66 s | 29,37 s | -10,10% |
| Raccordo 27 | 7,14 s | 6,73 s | -5,82% |
| Solido cucito 40 | 30,16 s | 20,51 s | -32,01% |
| Lettura e ricostruzione | 96,65 s | 82,52 s | -14,62% |
| Primo fotogramma acquisito | 96,83 s | 82,64 s | -14,65% |
| Prima selezione esatta | 96,87 s | 82,70 s | -14,63% |
| CPU utente + sistema del processo | 463,38 s | 472,66 s | 2,00% |
| Picco RSS del processo | 3828,48 MiB | 3455,43 MiB | -9,74% |

| Ordine di esecuzione | Fino alla selezione | Picco RSS |
|---|---:|---:|
| 1 · prima | 97,21 s | 3778,57 MiB |
| 2 · dopo | 83,45 s | 3447,89 MiB |
| 3 · dopo | 81,94 s | 3462,98 MiB |
| 4 · prima | 96,54 s | 3878,39 MiB |

I tempi di apertura partono dalla lettura delle definizioni e comprendono ricalcolo, costruzione delle mesh, inquadratura, acquisizione del primo fotogramma e prima selezione esatta riuscita. Il tempo CPU somma tutti i thread dell’intero processo, incluse le verifiche delle firme effettuate dopo la selezione. Le singole funzioni possono sovrapporsi.

## Memoria

Il monitor esterno ha campionato la RAM residente ogni 50 ms, associando le letture all’ultima funzione completata. I valori per fase sono stime temporali dell’intero processo. Il picco globale in tabella viene dal massimo RSS riportato dal sistema operativo per ciascun processo.

- Al termine di «Svuota 1» la RAM campionata passa da 1562,96 a 1423,90 MiB.
- In tutte le aperture il campione più alto si colloca tra la fine di «Svuota 1» e la fine di «Raccordo 27». La media dei massimi campionati in quella fase scende da 3813,02 a 3451,49 MiB.
- Durante «Solido cucito 40» il massimo campionato passa da 2840,02 a 2740,83 MiB.

La riserva esatta della griglia Bézier e dei poli elimina sovrallocazioni e spostamenti di intere reti. Durante lo svuotamento ogni jet ha una sola destinazione e la griglia C2 riutilizza le celle invariate spostandole a ritroso nel buffer. I controlli si limitano agli intervalli della griglia corrente. La riduzione RSS è complessiva e non quantifica separatamente il contributo di ciascuna modifica.

## Distribuzione del lavoro

Due facce cubiche da 78 × 1.294 poli hanno bordi con 6.732 e 6.736 campate. Quando le facce ancora da assegnare terminano, i worker liberi partecipano ai calcoli interni già attivi. Per i grandi offset possono intervenire appena si raggiunge il limite di quattro fit simultanei. Il gruppo è locale all’operazione e usa al massimo 12 thread, incluso il chiamante. Il lavoro già annidato procede sul worker corrente.

- La cucitura divide i bordi B-spline con almeno 128 campate indipendenti in blocchi da otto. Ogni lotto conserva al massimo 8.192 risultati, poi somma e controlla gli errori in ordine originale. Gli intervalli indivisibili mantengono la quadratura a budget comune. Ogni worker riusa fino a 3 MiB di basi V.
- Lo svuotamento con almeno otto facce e un supporto B-spline da almeno 4.096 poli da spostare limita i fit attivi e condivide i blocchi di 16 celle o nodi nelle fasi da almeno 128 elementi. Punto e normale provengono dallo stesso jet primo con il controllo di singolarità originale.
- Nelle prove esplorative a 12 e 16 thread il tempo di caricamento era rispettivamente 82,43 e 81,87 s. I tempi CPU del processo erano 478 e 544 s. La variante a 12 ha riusato anche il jet già disponibile nel calcolo locale del bordo. Il confronto fra varianti è orientativo.

## Metodo e integrità geometrica

Due esecuzioni per versione in processi distinti e in ordine inverso nella seconda coppia. Una copia locale dello stesso documento con 41 funzioni, 15 schizzi, zero corpi e zero mesh salvati in cache. Il sistema operativo può mantenere il file in memoria. Qualità 1, vista 1000 × 800, zero coppie GPU e zero punti CUDA rilevati. Il percorso dell’applicazione è stato verificato nella vista di test, escludendo l’avvio di Qt e i menu.

In tutte le aperture coincidono le firme SHA-256 dei 28 corpi e delle due mesh visibili, comprese normali, bordi e identificatori. Il modello ha 54.672 triangoli visibili e nessuna funzione in errore. La selezione esatta al pixel (500, 400) raggiunge sempre il corpo 39, «Solido cucito 40».

```bash
QT_QPA_PLATFORM=wayland FORGECAD_RENDERER=opengl FORGECAD_PROFILE=1 \
  forgecad-release/forgecad_view_tests --document-mesh-benchmark "$COPIA_219" --usable
```

## Verifiche

Il confronto su una superficie densa controlla flusso, proprietà di massa, identità binaria dell’offset seriale e parallelo e conservazione dell’originale. I test del gruppo verificano distribuzione una sola volta, limite sui proprietari, precisione, annullamento, errore di un aiutante e assenza di ulteriore parallelismo in un worker annidato. Gli otto test mirati passano sui moduli strumentati con ThreadSanitizer e con AddressSanitizer e UndefinedBehaviorSanitizer. Le quattro unità del kernel compilano con MinGW-w64 per Windows x64.

La build Release di ForgeCAD, dei test e dell’anteprima ribbon è completata. Dei 204 test dell’applicazione, 203 sono passati in CTest e quello dell’overlay saltato nella sessione senza finestra è passato su Wayland. Superati i 74 test autonomi del kernel e il confronto con Open CASCADE, con 618 verifiche su 618. Sono quindi coperti tutti i 279 test registrati. Tre cicli nativi con Quadro RTX 3000 hanno verificato cache e overlay OpenGL, navigazione e anteprime Vulkan.

La mappa aggiornata contiene 974 file e 14.464 relazioni. Per il gruppo di worker libclang mostra le inclusioni da massa e offset e le chiamate risolte dal test. Le chiamate dipendenti dai parametri dei template sono state controllate anche nei sorgenti e nei simboli dei due moduli compilati.

## Limiti

I tempi e la memoria si riferiscono a questo modello e a questa macchina. Due ripetizioni per versione documentano la variazione osservata. Restano da verificare altri assiemi e i tempi nativi su macOS e Windows.

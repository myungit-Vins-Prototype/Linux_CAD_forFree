# Flessi tra i campioni nelle sezioni NURBS

## Uso

In **Analisi → Curvatura** scegli la sezione X, Y, Z oppure obliqua. Attiva **Verifica flessi NURBS tra i campioni** per misurare anche le inversioni della curvatura che cadono fra due denti. La densità del pettine regola il disegno. Su ogni faccia verificata le crocette magenta seguono gli zeri interni con cambio di segno. Il rapporto distingue il numero verificato dai cambi di segno campionati e dà la minima distanza 3D fra i punti della faccia, misurata in linea retta. I punti sul bordo o fuori dai rifili sono esclusi con il classificatore UV.

**Flessi indeterminati** conserva l'indicazione campionata. Uno zero della curvatura da solo non implica un flesso. Anche un risultato di zero flessi lascia aperta la possibilità di ondulazioni senza inversioni di segno. Per la valutazione estetica servono anche riflessi, [massimi](massimi-sezioni.md) e sezioni in più direzioni.

## Come agisce la regolarizzazione

Per le [fasce](fasce-oblique.md) il conteggio è controllato su ogni piano scelto e anche sul piano mediano fra i due estremi collegati. Il controllo si applica al supporto delle campate interessate, prima dei rifili. Una prova con più flessi o esito incerto su uno dei piani viene scartata. Restano i controlli su picchi, energia, estremi e vincoli di bordo. È un vincolo sul numero per piano, che permette lo spostamento di un flesso. Non garantisce la stessa distribuzione locale o il conteggio su tutti gli infiniti tagli intermedi.

Il Match stabilisce il giunto prima della regolarizzazione. Se le file protette non lasciano poli mobili, il rapporto confronta anche la superficie originale con quella dopo il Match. In questo caso la segnalazione di nuovi flessi permette di valutare l'altra direzione di accoppiamento. Il comando non cambia la guida selezionata.

## Prove su copie del 1 gennaio 2027

Ogni terna elenca i risultati alle tre quote, comprese le sezioni mediane. Per mouse2 il confronto parte dal pezzo prima del Match. Negli altri casi parte dal giunto già costruito.

| Studio | Azimut / elevazione | Quote in mm | Prima | Dopo | Poli regolarizzati |
|---|---|---|---|---|---:|
| mouse2, Loft 6, E1, F1 mobile | 30° / 88° | 8, 10, 12 | 1, 1, 1 | 3, 3, 3 | 0 |
| mouse2, Loft 6, E1, F0 mobile | 30° / 88° | 8, 10, 12 | 1, 1, 1 | 1, 1, 1 | 0 |
| Hook, F6, E3 | 5° / 0° | −3, −1,5, 0 | 2, 2, 2 | 0, 0, 2 | 550 |
| Bottle, Loft 3 | 30° / 88° | 155, 157,5, 160 | 0, 0, 0 | 0, 0, 0 | 520 |
| SurfaceModellingExample219, Loft 11 specchiata prima della cucitura | 90° / 20° | 26, 28, 30 | 0, 0, 0 | 0, 0, 0 | 1.015 |

Su mouse2, F1 mobile, i due flessi più vicini distano 1,99, 5,30 e 8,36 µm alle tre quote. A 8 mm il pettine a 200 intervalli rileva un solo cambio di segno. Invertendo il Match il picco di curvatura aumenta, come descritto nella [prova dei massimi](massimi-sezioni.md). Su Hook a quota zero restano due flessi distanti 23,42 µm. Il pettine a 200 intervalli li perde entrambi.

Controllo indipendente del segno della curvatura ai lati dei punti trovati e confronto delle derivate fino al terzo ordine sul bordo in 4.097 posizioni per studio. La regolarizzazione ha lasciato invariate tutte le derivate confrontate. Sul 219 la prova usa la regolarizzazione dei poli dopo il Match. Verifiche Qt fuori schermo sulle cinque copie di studio.

## Metodo e limiti numerici

- `kernel/fk_section_bounds.h` raccoglie le operazioni comuni con il controllo dei massimi. Le campate vengono convertite in forma di Bézier omogenea. Si valutano intervalli con arrotondamento verso l'esterno.
- `kernel/fk_section_inflection.cpp` cerca simultaneamente l'intersezione col piano e l'annullamento del numeratore della curvatura. La prova di Newton per intervalli con determinante separato da zero isola un attraversamento regolare. Si ricontrollano i punti sulle linee di suddivisione in riquadri sovrapposti, evitando di fondere radici vicine in base alla distanza.
- Alcuni contatti senza inversione si escludono con il segno dei coefficienti di Bernstein. I casi degeneri irrisolti, le singolarità, gli zeri non isolabili sui nodi e l'esaurimento del budget danno esito indeterminato. La classificazione rispetto ai rifili resta numerica.
- `kernel/tests/test_surface_tools.cpp`, `tests/test_shape_analysis.cpp` e `tests/test_viewport.cpp` coprono fra gli altri una coppia nascosta, NURBS razionali trasformate, contatti allo zero, sezioni lungo un nodo, fori, densità del pettine e protezione del bordo.

## Regressione Linux rispetto a c211c41

- Applicazione Release ricompilata. 739/739 prove del kernel e 54/54 CTest selezionati superati. Mappa rigenerata e verificata, 511 unità senza diagnostiche.
- 35 PRT ricostruiti, 1.366 lavorazioni e zero errori nominali. Distanze di estrusione variate una alla volta di ±3%. Riuscite 148/154 prove sui 33 pezzi, 8/10 su PompaGhisa e 9/10 su mouse2. Stesse nove variazioni in errore, stesse dipendenze in errore. Nessun controllo di massa nell'audit dei PRT.
- Ripetuti entrambi i Match e tutte le variazioni di mouse2 anche sul salvataggio delle 9:14. Il solo byte diverso dopo decompressione corrisponde alla visibilità di Curva estratta 3D 5. Stessi esiti. Originali letti senza riscrittura.
- Rapporti locali in `forgecad-release/verifica-flessi-01/`. Il confronto usa la revisione storica di mouse2 per parità di input. I file `latest/` e `current/actual.json` includono il nuovo salvataggio. I tempi per lavorazione e gli aumenti oltre il 20% sono registrati, con carico concorrente variabile durante compilazione e prove.

# Sezioni oblique e controllo fra piani paralleli

## Provare una fascia

1. Apri **Match Surface** o **Modifica poli NURBS**. Scegli la superficie mobile nella vista. Nel Match indica la guida e scegli G3.
2. In **Analisi → Curvatura → Sezione obliqua**, imposta azimut ed elevazione della normale. L’azimut parte da X verso Y. L’elevazione parte dal piano XY verso Z. La quota d è la proiezione con segno del punto sulla normale unitaria, misurata dall’origine del modello in mm.
3. Attiva **Quota fissa nel modello** e inserisci la prima quota. Con il pettine visibile premi **Usa questo piano per regolarizzare**. Se avevi bloccato il confronto, sbloccalo. Cambia solo la quota e ripeti sul secondo taglio.
4. In **Parametri** attiva **Controlla la fascia fino al piano successivo** fra i due piani. Il rapporto mostra l’energia prima e dopo e il massimo campionato di |κ|. Con **Mostra** torni allo stesso taglio in Analisi. Puoi cambiare la quota fra i due valori per esaminare l’interno. Modificare la sola visualizzazione non sposta i vincoli.
5. Con **Confronta con questa sezione** puoi fissare un profilo, tornare ai parametri e cambiare la regolarizzazione. Verifica sia la fascia sia le altre giunzioni della superficie prima della conferma.

Sono possibili fino a sei tagli e cinque collegamenti consecutivi, anche in ordine decrescente. Un collegamento richiede quote distinte e la stessa impostazione di orientamento sui due piani. Anche i tagli X, Y o Z si possono collegare. Rimuovere un piano scollega le fasce che terminavano o iniziavano lì. I tagli senza collegamento restano controlli singoli.

## Che cosa misura il kernel

Sulla superficie S, i tagli della famiglia sono i livelli di F = n · S. La direzione parametrica w = (Fᵥ, −Fᵤ) è tangente al livello. Posti T = dS(w) e N = Sᵤ × Sᵥ, la curvatura con segno del taglio è κ = N · d²S(w,w) / |T|³ a meno dell’orientamento della superficie. Per derivarla si valutano anche le derivate di w e le parziali della NURBS fino al terzo ordine.

Per una fascia di estremi a e b, posto t = (F − a)/(b − a), il criterio è

**E = ∫ [4t(1 − t)]² |∇ₛκ|² dA**, per 0 < t < 1.

Il gradiente intrinseco include sia le variazioni lungo il taglio sia quelle passando da una sezione all’altra. Il peso è massimo a metà fascia e si annulla con derivata nulla ai bordi. Ai bordi restano i due [controlli dei pettini](piani-curvatura.md) a 100 e 200 intervalli per tratto. L’energia sulla superficie è in mm⁻². Quella di un singolo taglio è in mm⁻³. Per confrontare due soluzioni occorre mantenere gli stessi piani.

- `fk_section_strip.cpp` considera le campate con poli modificabili interne alla faccia. I supporti che toccano rifili sono già protetti. L’inviluppo delle proiezioni delle pezze di Bézier razionali permette di scartare quelle esterne. Si suddivide in coordinate omogenee anche se una fascia stretta sfugge ai nodi iniziali.
- La quadratura di Gauss prodotto 3×3 e 5×5 usa la differenza fra gli integrali per il raffinamento locale. Il ritaglio consuma un budget distinto. Una sezione tangente rilevata, una singolarità o il superamento del budget di valutazione bloccano la misura iniziale o scartano il candidato.
- `fk_plane_fairing.cpp` aggiunge alle stazioni dei pettini un punto interno rappresentativo per pezza raggiunta. La scelta del passo conserva i controlli U/V e i vincoli di ogni piano, esclude aumenti dell’energia o del picco campionato in ciascuna fascia e considera la diminuzione relativa delle energie. Le quattro file di bordo protette, i rifili, i pesi e i poli manuali rimangono fermi. Se manca un miglioramento accettabile, la regolarizzazione non sposta i poli.
- Il pannello, l’anteprima e il formato degli extra di superficie condividono orientamento, quota e collegamento. Lo schema 22 aggiunge azimut, elevazione e flag di collegamento ai record che ne hanno bisogno. Gli altri piani restano leggibili nel formato a due valori. Senza fasce si evita la quadratura.

La misura è un integrale numerico di un campo continuo nelle zone regolari. Un guadagno complessivo può convivere con un aumento locale. Al picco campionato della quadratura si affianca ora un [intervallo per il massimo tra campioni](massimi-sezioni.md) su ogni piano e fascia. Le prove qui sotto descrivono la versione precedente a questa aggiunta. G3 riguarda il bordo scelto. Gli altri giunti e la qualità di Classe A dell’intero pezzo richiedono verifiche distinte.

## Esempi modificabili

I tre PRT locali sono studi ricavati dalle lavorazioni iniziali dei modelli, senza cache e con identità propria. Le lavorazioni successive dei pezzi completi sono escluse. Le riduzioni confrontano la superficie dopo il Match G3 con quella dopo la regolarizzazione.

| Studio | Operazione da aprire | Azimut / elevazione | d in mm | Energia di fascia prima → dopo in mm⁻² | Riduzione | Poli mossi | Corsa max della regolarizzazione |
| --- | --- | --- | --- | --- | ---: | ---: | ---: |
| Hook | Match G3 con fascia obliqua, Loft 3 E3 | 5° / 0° | −3 → 0 | 0,330813 → 0,309516 | 6,44% | 550 | 0,002812 mm |
| Bottle | Match G3 con fascia obliqua, Loft 3 E1 | 30° / 88° | 155 → 160 | 0,0000362799 → 0,0000318494 | 12,21% | 520 | 0,006069 mm |
| SurfaceModellingExample219 | Poli NURBS con fascia obliqua, Loft 11 | 90° / 20° | 26 → 30 | 0,00306781 → 0,00303900 | 0,94% | 1.015 | 0,039400 mm |

Su Hook la selezione riguarda F6 verso F0 e su Bottle F0 verso F1. Il secondo esempio riguarda Loft 3. E1 di Offset 18 resta limitato a G0. Nel 219 intervenire dopo Cucitura 18 separerebbe uno spigolo condiviso. L’esempio usa una copia specchiata di Loft 11 come guida visibile indipendente sul piano di simmetria. Il Match protegge la prima campata, che qui non offre sufficiente libertà. Una lavorazione Poli NURBS successiva interviene più all’interno.

Dopo riapertura e ricostruzione senza cache, controllo della B-rep e verifica di 4.097 stazioni per bordo, estremi inclusi. Confrontando con il solo Match, le differenze di posizione e di tutte le parziali fino all’ordine tre sono nulle nelle stazioni verificate. Il controllo interno del Match per campata resta attivo. Il picco campionato di |Δ(dκ/ds)| nel rapporto del Match è rispettivamente 7,484 × 10⁻¹⁰, 1,892 × 10⁻⁷ e 1,208 × 10⁻¹³ mm⁻².

## Prove

Il test del cilindro parabolico confronta l’integrale con la formula indipendente per κ = 2/(1 + 4u²)³ᐟ² anche su una fascia larga 1/256 del dominio. Un’altra prova muove un polo centrale lasciando piani i tagli estremi e verifica che la fascia rilevi l’ondulazione. Le altre prove riguardano il rispetto delle file di bordo, il taglio obliquo di una sfera, la persistenza e il rifiuto di orientamenti e collegamenti non validi.

Una verifica aggiuntiva sui tre esempi riaperti usa 17 quote equidistanti per pezzo, incluse le due estremità, con 400 intervalli per tratto. L’energia del singolo taglio diminuisce in tutte le 51 prove. Su Hook le riduzioni vanno dal 2,98% all’11,37%, su Bottle dal 9,47% al 18,27% e sul 219 dallo 0,71% allo 0,97%. Non aumentano i picchi, gli estremi né i cambi di segno. Il conteggio dipende dalla densità. Per esempio a d = 0 mm su Hook si rilevano ancora due cambi di segno a 400 intervalli dopo la regolarizzazione, mentre il rapporto a 200 ne indica zero.

Nella build Linux Release, le prove Qt fuori schermo hanno selezionato le facce di Hook e Bottle dal viewport, creato e collegato due piani obliqui, bloccato e richiamato la sezione, verificato l’anteprima e ricostruito senza cache. Sui tre PRT di esempio è stato inoltre riaperto il pannello di modifica, con entrambe le quote richiamate tramite **Mostra** e conferma invariata. Nella cartella locale `ForgeCAD_Sezioni_G3` la guida interattiva `Confronto-G3.html` legge le 51 misure incorporate. L’archivio ZIP contiene anche il CSV e i tre PRT. Gli esempi non vengono pubblicati nel repository.

### Ricostruzione e confronto con 2fc1d57

Build Linux Release. Le prove sono eseguite su copie senza ricalcolo delle proprietà di massa, con distanze di estrusione variate una alla volta del +3% e del −3%. Gli SHA-256 dei 34 originali coincidono. A quote nominali coincidono i dati confrontati per tutte le 1.325 lavorazioni, esclusi i tempi.

| Gruppo | PRT senza errori | Lavorazioni | Varianti riuscite |
| --- | ---: | ---: | ---: |
| Raccolta | 33/33 | 1.294 | 148/154 |
| PompaGhisa | 1/1 | 31 | 8/10 |
| Totale | 34/34 | 1.325 | 156/164 |

Nessuna variazione negli esiti e nei messaggi. Le otto prove già in errore sono Esercizio269 (Estrusione 2 e 6, +3%), PompaGhisa (Estrusione 7, ±3%), Valvola_recuperata (Estrusione 1, −3% ed Estrusione 2, +3%) ed exhaustMainfold (Estrusione 3, +3% ed Estrusione 14, −3%). Nei tre modelli completi usati per gli studi G3 passano 2/2 varianti su Hook, 4/4 su Bottle e 6/6 sul 219.

Il rapporto segnala 522 tempi di lavorazione oltre il +20%. Compilazioni, altri test e analisi del codice erano in esecuzione sulla stessa macchina. Questi tempi non permettono di isolare l’effetto della modifica. Per i casi senza fasce il nuovo integratore non viene chiamato.

### Verifiche Linux

Applicazione Release e prove del viewport ricompilate. Superati 732 test kernel su 732 e 54 CTest selezionati su 54. Il primo passaggio di cinque prove Qt si fermava sul conteggio precedente di sette voci del menu. Il test condiviso adesso verifica le otto voci, il nome della nuova modalità, l’orientamento della sezione, il blocco degli angoli durante il confronto e il ritorno al taglio assiale. Restano da provare il mouse sul desktop, macOS e Windows.

Rapporti di questa sessione in `forgecad-release/verifica-fasce-oblique-01`, inclusi `sezioni.csv` per gli studi, `current/h-varianti.csv` per le quote e `current/h-oltre-20.csv` per i tempi. Nessun esempio viene scritto nella raccolta originale.

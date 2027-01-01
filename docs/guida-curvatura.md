# Regolarizzazione guidata dalla curvatura

## Uso

In **Superfici → Match Surface** fai clic prima sulla faccia mobile e poi sulla guida. Scegli **G3**, attiva **Regolarizza i poli interni** e lascia selezionata **Guida con la curvatura delle sezioni**. La casella diventa operativa con la regolarizzazione. Togliendo la spunta si può confrontare la soluzione basata sulle [differenze della rete dei poli](match-g3.md). Il limite di corsa rimane quello del Match.

In **Poli NURBS** lo stesso comando agisce anche senza Match. Il suo limite riguarda la sola regolarizzazione. I poli spostati a mano restano fermi durante il calcolo automatico. Se la superficie ha poli liberi ma nessun passo utile, l'anteprima indica che le sezioni sono rimaste invariate. La funzione può ancora intervenire in seguito a una modifica a monte.

La guida è preselezionata per una nuova regolarizzazione. Il formato degli extra di superficie passa a **schema 20** per le sezioni automatiche e **schema 21** per i [piani scelti in Analisi](piani-curvatura.md). Le lavorazioni con regolarizzazione già salvate nello schema 19 conservano il metodo precedente. La chiave dell'anteprima distingue le due opzioni.

Per giudicare il risultato usa **Analisi** e [Confronta con questa sezione](ondulazioni.md). Fissa piano e scala prima del cambio di metodo. Le sezioni piane X, Y, Z o [oblique](fasce-oblique.md) attraversano le facce visibili. Il valore riportato dal solutore riguarda invece i profili locali sulla parte della NURBS interessata. Con le sole sezioni automatiche un'energia minore può coesistere con un picco più alto in un singolo taglio. Premi **Usa questo piano per regolarizzare** per controllare anche il pettine su quel taglio.

## Che cosa misura il kernel

In ogni stazione considera il piano che contiene la normale della superficie e la tangente nella direzione U oppure V. La curvatura firmata di questa sezione normale si ottiene direttamente dalle derivate NURBS in doppia precisione. Per esempio in U vale κ = (n · Sᵤᵤ) / |Sᵤ|². Il piano segue la normale al variare della stazione. La sequenza delle curvature forma un profilo per campata.

`fk_section_fairing.cpp` somma (κᵢ₊₁ − κᵢ)² / Δsᵢ, con Δsᵢ misurato sulla corda fra stazioni consecutive. Questa quantità approssima l'integrale del quadrato della variazione di curvatura rispetto alla lunghezza. La percentuale in anteprima confronta la stessa griglia prima e dopo l'intervento. Non è confrontabile con la percentuale dell'energia della rete.

1. `fk_surface_fairing.cpp` fissa i pesi, le modifiche esplicite, le file che determinano il valore e le prime tre derivate sul perimetro, i passaggi interni sotto C2 e i supporti che incontrano i rifili. Sul bordo naturale del Match rimangono liberi solo poli il cui supporto è contenuto nella prima campata trasversale. Una giunzione già ottenuta viene così conservata durante la regolarizzazione.
2. Nella direzione trasversale del Match, oppure nella direzione con meno campate attive per Poli e rifili, si costruisce una proposta locale ai minimi quadrati. La linearizzazione usa le derivate della base razionale e mantiene fisso il riferimento locale durante la proposta. La diagonale di smorzamento è proporzionale alla scala del sistema. Le correzioni vengono distribuite nella direzione ortogonale con una funzione B-spline larga sui nodi esistenti o una finestra breve per pochi poli. Limitare la corsa di ciascuna finestra evita di troncare separatamente spostamenti contigui vicino ai nodi addensati.
3. I gruppi con supporti disgiunti possono accettare passi diversi. Si ricalcolano le curvature effettive della superficie proposta su una griglia di controllo, con 17 profili principali e 11 ortogonali per campata della rispettiva famiglia in ogni fascia. Le stazioni sono più fitte agli estremi. Si richiede una riduzione dell'energia principale e della somma delle energie rapportate al numero di linee di ciascuna famiglia. In ogni fascia, per entrambe le direzioni, il massimo di |κ|, il totale degli estremi e quello dei cambi di segno non possono crescere. Si prova il passo intero, la metà e un ottavo. Se tutti falliscono la fascia rimane ferma.
4. Si conservano i controlli di orientamento, corpo e giunzione di Match. Si scartano correzioni complessivamente sotto la risoluzione lineare. La nuova modalità gestisce gradi fino a 64. I valori sono campionati sul supporto NURBS, anche oltre i rifili. Le guide di costruzione prive di un vincolo rappresentato nel B-rep o nella rete dei poli richiedono un controllo separato. Non è una certificazione di Classe A.

## Prove su Hook e Bottle

Linux Release, Qt fuori schermo. Su copie ricostruite fino a **Loft 3**, la sonda seleziona le due facce nel viewport, sceglie G3 e attiva la regolarizzazione per sezioni. Verifica anteprima, pettine, sovrapposizione, giunzioni, conferma, salvataggio senza cache e riapertura. Il riferimento per l'energia è lo stesso Match G3 prima della regolarizzazione. Gli estremi e i cambi di segno sono i totali dei profili principali.

| Misura | Hook, E3 F6 → F0 | Bottle, E1 F0 → F1 |
| --- | ---: | ---: |
| Profili principali | 204 | 68 |
| Poli modificati dalla regolarizzazione | 4.925 | 4.320 |
| Corsa massima della regolarizzazione | 0,0030691 mm | 0,0095285 mm |
| Corsa massima complessiva | 0,021339 mm | 0,43106 mm |
| Riduzione dell'energia di variazione di κ | 5,88% | 0,0684% |
| Estremi interni | 482 → 463 | 217 → 217 |
| Cambi di segno | 167 → 153 | 0 → 0 |
| Campioni indipendenti in Giunzioni | 10.912 | 6.628 |
| Massimo Δ(dκ/ds) dopo riapertura | 7,74 × 10⁻¹⁰ mm⁻² | 1,95 × 10⁻⁷ mm⁻² |

Sono risultati validi anche i quattro cambi di influenza ammissibili sul Loft di Hook e le quattro variazioni ±3% dei piani 1 e 2 di Bottle. Due ulteriori aumenti da 1 a 1,03 su Hook eccedono il massimo consentito e sono esclusi. Le otto prove associative sono distinte dalla variazione delle distanze di estrusione sull'archivio originale.

### Confronto sui tagli piani

| Taglio e misura | Loft iniziale | G3 senza regolarizzazione | G3 con rete, schema 19 | G3 con sezioni, schema 20 |
| --- | ---: | ---: | ---: | ---: |
| Hook X = −3,5022 mm, picco assoluto in mm⁻¹ | 0,142373 | 0,161978 | 0,153745 | 0,158069 |
| Hook X, estremi | 16 | 19 | 19 | 19 |
| Hook X, cambi di segno | 2 | 4 | 4 | 2 |
| Hook Z = 31 mm, estremi | 18 | 23 | 23 | 23 |
| Hook Z, cambi di segno | 2 | 2 | 4 | 2 |
| Bottle Z = 86 mm, estremi | 8 | 10 | 10 | 10 |
| Bottle Z, picco assoluto in mm⁻¹ | 0,0367244 | 0,0367244 | 0,0367244 | 0,0367244 |

Il picco X su Hook rimane superiore a quello della regolarizzazione della rete. I due cambi di segno aggiuntivi sulla Z del metodo precedente scompaiono. Sul taglio centrale Z di Bottle il miglioramento locale è troppo piccolo per modificare gli indicatori riportati. Il bordo rifilato di **Offset 18** rimane un caso separato, in precedenza verificato solo in G0.

Con **Poli NURBS** applicato direttamente al Loft originale di Hook, i movimenti proposti sono sotto la risoluzione e la superficie è rimasta invariata. Su Bottle sono stati spostati 2.150 poli con una corsa massima di 0,00051871 mm e una riduzione dello 0,00147%. Entrambe le lavorazioni si sono rigenerate dopo la riapertura.

### Verifica delle derivate al bordo

Una prova separata parte dal G3 senza regolarizzazione, confronta il G3 con guida per sezioni e applica poi **Poli NURBS** al risultato guidato. In questa sequenza il secondo intervento muove 195.927 poli di Hook entro 0,003225 mm e 8.427 di Bottle entro 0,000520 mm. I corpi superano i controlli. Nei tre stati, nodi, pesi e prime e ultime quattro file di poli nelle due direzioni sono identici.

Su E3 di Hook sono state confrontate 16.038 stazioni e su E1 di Bottle 9.933, con 33 valutazioni per campata. Le differenze di posizione e delle derivate parametriche fino all'ordine tre, incluse le miste, sono nulle valutando dal lato del giunto. Lo scarto geometrico aggiuntivo di variazione trasversale dopo **Poli NURBS** è nullo su Hook e 6,1 × 10⁻¹⁶ mm⁻² su Bottle.

Su Bottle è importante la direzione di valutazione. Calcolando dall'estremità lontana del blocco attivo, sulle microcampate razionali si osservano differenze fino a 312,4 nelle derivate parametriche grezze di terzo ordine. Ripetendo il confronto sull'intera superficie con la trasformazione esatta U → −U e le file in ordine inverso, queste differenze si annullano. Il fenomeno è coerente con quello documentato per [la misura G3](match-g3.md). La prova usa anche il controllo geometrico del Match sulle superfici nella parametrizzazione originale. Il valutatore generale e le soglie del kernel sono invariati.

## Controlli di regressione

Linux Release, applicazione e test della vista ricompilati. Il kernel ha superato 727 prove su 727. I 54 CTest mirati sono passati in 69,66 s, inclusi i controlli del pannello, della persistenza degli schemi 19 e 20 e delle anteprime. I test in memoria in `kernel/tests/test_surface_tools.cpp` comprendono la riduzione di una gobba seguita da un Match G3 nelle due direzioni, il confronto delle derivate fino al terzo ordine sul perimetro e al nodo centrale, un piano, un rifilo interno, un limite di 0,002 mm e un polo spostato manualmente. La mappa locale rigenerata e verificata conta 1.055 file e 16.065 relazioni.

Una seconda prova sul pannello di Match ha disattivato e riattivato la guida in anteprima su entrambi i modelli, senza cambiare selezione o livello. I risultati si aggiornano a ogni passaggio e coincidono con quelli dei due metodi. In seguito è stato confermato anche il ritorno al G2 senza regolarizzazione. Restano da verificare mouse fisico, macOS e Windows.

### Archivio PRT

Confronto con `2bf54f3` su copie temporanee, senza calcolo delle proprietà di massa. Si varia una distanza di estrusione alla volta del +3% e del −3% quando applicabile. Due processi di confronto si sono interrotti prima di concludere. Sono stati mantenuti solo i rapporti completi e ripetuti i modelli mancanti, limitando la concorrenza a tre e separando la compilazione dei test della vista. Un'interruzione ha coinvolto anche quella compilazione con codice 143. La causa non è stata accertata.

| Gruppo | PRT ricostruiti | Lavorazioni nominali | Variazioni senza errori |
| --- | ---: | ---: | ---: |
| Gruppo di riferimento | 33/33 | 1.294 | 148/154 |
| PompaGhisa | 1/1 | 31 | 8/10 |
| Totale | 34/34 | 1.325 | 156/164 |

Tutte le impronte SHA-256 degli originali coincidono. Le lavorazioni nominali conservano stato e numero di facce. Nessuna variazione respinta. Coincidono gli esiti e le 72 segnalazioni incluse le dipendenze nelle otto variazioni note.

| Modello | Variazioni già in errore | Prima lavorazione in errore |
| --- | --- | --- |
| Esercizio269 | Estrusioni 2 e 6, entrambe a +3% separatamente | Raccordo 18 |
| Valvola_recuperata | Estrusione 1 −3%, Estrusione 2 +3% | Filettatura 3 |
| exhaustMainfold | Estrusione 3 +3%, Estrusione 14 −3% | Raccordo 45 |
| PompaGhisa | Estrusione 7 ±3% | Estrusione 13 |

Si contano 260 misure di tempo sopra +20%, di cui 132 differiscono per meno di 1 ms. Due scarti superano 1 s. Taglio 41 di Ciotola passa da 2,014 a 3,490 s. Svuota 1 di ComplexSurfaceLofting passa da 3,589 a 4,665 s. Il carico concorrente è diverso tra le prove, quindi servono misure a parità di carico per stabilire se vi sia un rallentamento ripetibile.

L'archivio locale `forgecad-release/verifica-sezioni-g3-31/` contiene i rapporti, i log, le schermate e i CSV delle variazioni, delle lavorazioni e dei tempi oltre la soglia del 20%.

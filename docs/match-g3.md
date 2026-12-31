# Match G3 e regolarizzazione delle superfici

Per la nuova opzione preselezionata con la regolarizzazione consulta [Guida con la curvatura delle sezioni](guida-curvatura.md). Le prove di questa pagina riguardano il metodo dello schema 19, disponibile togliendo la spunta alla guida per curvatura.

## Come usarli

Apri **Superfici → Match Surface**, clicca nella vista prima la faccia mobile e poi la guida. Se il programma non trova un unico bordo condiviso, indica i due bordi. Seleziona **G3 · Variazione della curvatura**. Controlla in anteprima lo spostamento dei poli e gli scarti. **Regolarizza i poli interni** è facoltativo e viene ricalcolato automaticamente a ogni rigenerazione. Si può usare anche con G0, G1 e G2.

In **Poli NURBS** puoi attivare la stessa opzione senza spostare manualmente i poli. In questo pannello scegli il limite per la sola regolarizzazione, inizialmente 0,1 mm. In Match il limite iniziale di 1 mm si applica al risultato complessivo. Una variazione di peso può cambiare la forma indipendentemente dallo spostamento cartesiano dei poli.

Usa [Analisi](analisi-superfici.md) per controllare i riflessi e [confrontare i pettini](ondulazioni.md) prima e dopo alla stessa quota. Controlla le altre giunzioni, soprattutto agli estremi del bordo. Il colore di **Giunzioni** in anteprima segue le soglie G0–G2. Il valore G3 è nel messaggio del Match e nella misura facoltativa della variazione trasversale di **Giunzioni**.

## Che cosa conserva la regolarizzazione

La regolarizzazione parte dal risultato del Match o dalla griglia dopo le modifiche esplicite ai poli. Il Match modifica intenzionalmente la giunzione scelta. L'eventuale semplificazione della griglia è una lavorazione approssimata distinta, soggetta al proprio limite.

- Rimangono fermi i pesi, i poli modificati a mano, le file che determinano valore e derivate fino al terzo ordine sul perimetro e sui nodi interni di continuità inferiore a C2. I nodi più lisci conservano la continuità imposta dalla base.
- Per i contorni rifilati si bloccano i poli il cui supporto incontra gli inviluppi conservativi della traccia UV. Se la traccia non è delimitabile, l'operazione fallisce. Con pochi poli può non esserci alcun grado di libertà.
- Nel Match naturale si lavora nella fascia del giunto. Nell'editor Poli si considerano gli interni liberi delle facce scelte. Le curve di costruzione non rappresentate da bordi, nodi protetti o poli fissati non sono vincoli ricostruibili dal solo B-rep.

`fk_surface_fairing.cpp` calcola la somma dei quadrati delle differenze terze della rete cartesiana nelle due direzioni. I coefficienti tengono conto dei nodi e sono normalizzati per riga. I passi di discesa sono limitati dalla corsa ammessa e dal 15% della distanza dal polo adiacente più vicino. La correzione è accettata solo se riduce questa misura. Se cambia l'orientamento al centro di una campata, la corsa viene dimezzata e verificata di nuovo. Restano attivi i controlli del corpo. L'energia della rete è un indicatore numerico. La sua riduzione non garantisce meno estremi in ogni sezione, né certifica una superficie di Classe A.

## Metodo di accoppiamento

**Bordi naturali.** Se servono basi comuni, il kernel costruisce l'unione dei nodi normalizzati sui due lati, tenendo conto del verso. Inserisce i nodi mancanti e, in presenza di gradi diversi, eleva esattamente i tratti di Bézier omogenei. L'eventuale modifica di base della guida riguarda solo una copia di calcolo. Nella direzione trasversale si può elevare il grado della mobile per mantenere il lato opposto. Per il G3 su una sola campata di grado almeno 8, si inserisce un nodo a metà con molteplicità pari al grado meno tre. Questo conserva la superficie iniziale e limita l'estensione delle prime file. La corsa si misura rispetto alla rete equivalente prima di imporre il giunto.

Le prime quattro file del G3 soddisfano le condizioni sulle derivate omogenee con un solo rapporto di velocità. Gli ordini dispari cambiano segno attraversando il giunto. Per la verifica si confrontano posizione, piani tangenti, tensori di curvatura e derivata della curvatura lungo la sezione normale trasversale. Il calcolo compensa la parte tangenziale dell'accelerazione e usa lo stesso orientamento sui due lati. Le [soglie del Match](match-surface.md) si applicano anche ai rifili. Gli scarti pubblicati sono massimi campionati. Una singolarità o una verifica non superata impediscono la pubblicazione.

**Rifili UV.** `fk_match_trim.cpp` lavora sulle due curve parametriche del B-rep. Le suddivide ai cambi di tratto e localizza gli attraversamenti dei nodi dei supporti. A pesi fissi, le derivate della base razionale forniscono i coefficienti delle equazioni di posizione e delle condizioni normali fino al terzo ordine. Il calcolo tiene libere le componenti tangenziali della riparametrizzazione, incluso il termine misto del terzo ordine. La linearizzazione viene aggiornata con il suo Jacobiano. Il sistema sparso è risolto a minimi quadrati senza costruire la matrice delle equazioni normali.

La verifica usa una griglia più fitta di quella di costruzione, controlli di orientamento e la ricostruzione delle curve 3D del corpo. Restano limiti di rappresentabilità, di parametrizzazione e di costo. Il calcolo rifiuta i casi oltre 32.768 suddivisioni o circa 500.000 contributi dei poli, limita le iterazioni sui rifili lunghi e non promette convergenza per ogni coppia. Una corrispondenza dei parametri incompatibile può richiedere un intervento sulla costruzione a monte.

**Precisione e persistenza.** Sul lato alto di una NURBS razionale, il primo polo della campata può essere lontano dal bordo. Una prima prova di centratura limitata alle derivate di ordine almeno tre rompeva la coerenza bit per bit tra gli ordini di valutazione. Una seconda versione, comune a tutti gli ordini, ha superato i cinque test B-spline ma ha fatto fallire Raccordo 31 su Bottle variando Estrusione 6 del ±3%. In entrambi i casi lo scarto nell’angolo era circa 0,123 mm contro 0,011 mm ammessi.

Il codice definitivo lascia invariato il valutatore generale. Con questa soluzione il documento completo Bottle passa tutte le 33 lavorazioni e le quattro variazioni di estrusione, compreso Raccordo 31 con Estrusione 6 a ±3%. Per la sola misura G3 `sectionJet` estrae i poli e i nodi del blocco attivo. Sul lato alto di una NURBS razionale aperta riflette il parametro e i nodi con un cambio di segno, inverte le file e ripristina il segno delle derivate dispari. La valutazione parte così dalla fila del giunto, senza cambiare la costruzione delle altre lavorazioni.

Lo schema 19 salva le opzioni e la chiave di anteprima le distingue. Gli extra precedenti mantengono disattivata la regolarizzazione.

## Verifica su copie dei PRT

Linux Release, eventi di selezione nel viewport Qt fuori schermo. Su ciascuna copia è stato ricostruito il prefisso fino a **Loft 3**, inserito il Match, salvato e riaperto il documento in memoria senza cache. Il caso nominale completo di ciascun PRT è controllato separatamente. La verifica indipendente usa **Giunzioni** con la variazione trasversale attiva.

| Giunto del Loft | Corsa max | Poli regolarizzati | Riduzione energia rete | Δκ max | Δ(dκ/ds) max dopo riapertura |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hook F6 → F0, E3 | 0,021339 mm | 6.970 | 47,6% | 1,99 × 10⁻¹¹ mm⁻¹ | 7,74 × 10⁻¹⁰ mm⁻² |
| Bottle F0 → F1, E1 | 0,43106 mm | 7.000 | 12,9% | 5,59 × 10⁻⁵ mm⁻¹ | 1,95 × 10⁻⁷ mm⁻² |

Sulla stessa build, ripetendo il Match in G2 senza regolarizzazione, la differenza delle derivate di curvatura è 12,2656 mm⁻² su Hook e 0,0174132 mm⁻² su Bottle. Dopo la riapertura, la distanza massima è inferiore a 3 × 10⁻¹⁴ mm su 10.912 campioni di Hook e 6.628 di Bottle. La prima prova di Bottle senza suddivisione trasversale avrebbe richiesto 1,94 mm di corsa. Il limite è rimasto a 1 mm.

Su Hook la sezione X centrale passa da un picco di 0,161978 a 0,153745 mm⁻¹ con la regolarizzazione del Match G3. Il numero di estremi resta 19. A Z = 31 mm restano 23 estremi, ma i cambi di segno passano da 2 a 4. Su Bottle, a Z = 86 mm, il picco resta 0,0367244 mm⁻¹ e gli estremi restano 10. Rispetto alle superfici prima del Match, entrambe le sezioni Z hanno più estremi, rispettivamente 18 e 8 all'origine. È quindi utile esaminare le sezioni anche quando il giunto supera G3.

**Offset 18 di Bottle.** E1 sul corpo rifilato ha 673 e 1.025 tratti sulle due facce. Su questa geometria il controllo G0 passa senza modifiche, con scarto massimo di 4,12 × 10⁻⁸ mm. G1, G2 e G3 vengono rifiutati dalla verifica del giunto. Il risultato riguarda i limiti del solutore su questi supporti. Non dimostra un errore nella costruzione del pezzo. Il G3 della tabella si riferisce al Loft a monte.

### Prove associative aggiuntive

Dopo la riapertura, ogni variazione parte di nuovo dalla copia iniziale con G3 e regolarizzazione attivi. Le otto prove ammissibili conservano il giunto. Lo spostamento riguarda il punto medio parametrico dello spigolo a monte.

| Modello e parametro | Variazione | Spostamento in mm | Δ(dκ/ds) dopo il ricalcolo in mm⁻² |
| --- | ---: | ---: | ---: |
| Hook, influenza iniziale | −3% | 0 | 7,74 × 10⁻¹⁰ |
| Hook, influenza finale | −3% | 0,004959 | 1,06 × 10⁻⁸ |
| Hook, influenza finale | +3% | 0,004959 | 2,09 × 10⁻⁹ |
| Hook, influenza delle guide | −3% | 2,06078 | 5,27 × 10⁻⁹ |
| Bottle, Piano 1 | +3% | 2,58247 | 2,20 × 10⁻⁷ |
| Bottle, Piano 1 | −3% | 2,57332 | 6,42 × 10⁻⁸ |
| Bottle, Piano 2 | +3% | 0,171028 | 1,19 × 10⁻⁷ |
| Bottle, Piano 2 | −3% | 0,213224 | 7,28 × 10⁻⁹ |

Su Hook le influenze iniziale e delle guide partono da 1. Il tentativo di portarle a 1,03 esce dal dominio [0, 1] accettato da `fk_loft.cpp` e si ferma prima del Match. Con l'influenza finale ridotta del 3%, il Loft passa da sette a sei facce. Il controllo che cercava ancora F6 ha segnalato un'assenza. Ripetendo la misura sulla coppia risolta dal riferimento associativo si ritrova E3 sulla faccia rinumerata F5.

Anche **Poli NURBS** con sola regolarizzazione, salvato e riaperto senza cache, si ricostruisce sui due Loft. Lo spostamento massimo è 0,0000503 mm su Hook e 0,000211 mm su Bottle. L'energia della rete scende dell'8,19% su Hook e dello 0,00212% su Bottle. Su Hook da solo questo intervento porta da 16 a 20 gli estremi della sezione X. Queste prove sono distinte dalle variazioni delle distanze di estrusione sui PRT originali.

## Controllo della build Linux Release

Confronto con `1b103f6` su copie temporanee senza calcolo delle proprietà di massa. Il controllo varia una distanza di estrusione alla volta del +3% e del −3% dove applicabile. Tutte le 1.325 lavorazioni nominali conservano stato e numero di facce. Le 164 prove di variazione restituiscono gli stessi esiti e messaggi della versione precedente. Nessuna variazione è stata respinta.

| Archivio | PRT ricostruiti | Lavorazioni nominali | Variazioni senza errori |
| --- | ---: | ---: | ---: |
| Gruppo di riferimento | 33/33 | 1.294 | 148/154 |
| PompaGhisa | 1/1 | 31 | 8/10 |

Le otto variazioni già in errore producono ancora 72 segnalazioni incluse le dipendenze.

| Modello | Distanza variata | Prima lavorazione in errore |
| --- | --- | --- |
| Esercizio269 | Estrusioni 2 e 6, +3% separatamente | Raccordo 18 |
| Valvola_recuperata | Estrusione 1 −3%, Estrusione 2 +3% | Filettatura 3 |
| exhaustMainfold | Estrusione 3 +3%, Estrusione 14 −3% | Raccordo 45 |
| PompaGhisa | Estrusione 7, ±3% | Estrusione 13 |

In 543 lavorazioni il tempo misurato supera del 20% quello della prova precedente. Di questi scarti, 152 sono sotto 1 ms e 27 superano 1 s. Il maggiore è Offset 18 di Bottle, da 67,54 a 109,20 s. Quattro ricostruzioni simultanee, test del kernel e generazione della mappa hanno condiviso la macchina. Per attribuire un aumento al codice occorrono misure ripetute a parità di carico.

L'applicazione Linux Release è stata ricompilata. Il kernel ha superato 725 test su 725, inclusi G3 tra basi differenti anche in verso inverso, rifilo curvo da G0 a G3 e conservazione dei poli e delle derivate al bordo. La mappa architetturale rigenerata e verificata contiene 1.053 file e 16.050 relazioni.

Alla prima esecuzione dei 54 CTest mirati, sotto carico, due prove hanno superato i limiti di tempo. Ripetendo l'intero gruppo a carico ridotto, con le stesse scadenze, sono passate tutte e 54 in 71,51 s. Il test dei pannelli è passato da 7,60 a 1,81 s e quello della mappatura nel kernel da 120,39 a 21,30 s. Le verifiche grafiche hanno usato eventi Qt sintetici su Linux. Mouse fisico, macOS e Windows restano da verificare.

I file originali hanno conservato le impronte SHA-256. L'archivio locale `forgecad-release/verifica-g3-31/` contiene i risultati di confronto, i registri, le schermate e le misure per lavorazione. I CSV `h-varianti.csv`, `h-lavorazioni.csv` e `h-oltre-20.csv` riportano rispettivamente le prove di quota, tutte le lavorazioni e i soli avvisi di tempo.

# Controllo delle ondulazioni interne

Per intervenire sulla superficie dopo la misura, vedi [Match G3 e regolarizzazione a vincoli invariati](match-g3.md).

31 dicembre 2026 · Terza tappa del [percorso verso le superfici di Classe A](roadmap.md#superfici-di-classe-a).

## Confrontare due forme nella vista

1. Apri **Analisi** mentre costruisci o modifichi una superficie. Attiva **Anima riflessi** per ruotare le strisce della zebra. Disattiva la casella per fermarti all’angolo corrente. Puoi regolare direzione e densità a mano.
2. In **Curvatura** scegli **Sezione X**, **Y** o **Z**. La lettera indica la normale al piano nel modello. Con **Sezione obliqua** orienta la normale con azimut ed elevazione. La quota è la proiezione con segno lungo questa direzione. Scorri **Posizione** tra l’1% e il 99% dell’ingombro indicativo delle facce visibili. Il rapporto mostra la coordinata effettiva. Per piani, cilindri ed estrusioni il cursore usa punti del contorno, perché il box conservativo degli archi sovrastimava l’ingombro lungo il loro asse. Con **Quota fissa nel modello** puoi immetterla direttamente in mm.
3. Il profilo e il pettine sono ciano. L’arancione indica un massimo o minimo della curvatura con segno. Il magenta indica un cambio di segno. Regola la densità e la scala per distinguere una piccola oscillazione da un singolo massimo voluto. Usa **Mostra anche le linee nascoste** per vedere il lato opposto del pezzo.
4. Attiva **Confronta con questa sezione** e torna a **Parametri**. Modifica ad esempio l’influenza iniziale di un Loft. La sezione ricalcolata usa il piano, la densità richiesta e la scala della prima. Profilo e inviluppo precedenti rimangono in verde. In **Analisi** puoi confrontare anche i valori. Per spostare il piano togli la spunta. Cambiare lettura, disattivare l’analisi o chiudere il pannello elimina il confronto.
5. Con **Giunzioni tra facce** controlla i bordi condivisi in anteprima. È particolarmente utile sulle reti. Il rosso segnala uno scarto di posizione oltre 0,00001 mm o un angolo oltre 0,1°. L’arancione indica un salto di curvatura oltre 0,001 mm⁻¹. Verde e grigio indicano rispettivamente un controllo entro soglia nei campioni e una verifica incerta. Il testo riporta il conteggio e il bordo prioritario. Il confronto riguarda facce dello stesso corpo visibili in anteprima. Una superficie singola può avere nodi interni e nessun bordo condiviso.

Con **Verifica flessi NURBS tra i campioni** puoi [isolare i cambi di segno](flessi.md) e vedere le crocette anche tra due denti consecutivi.

Con **Verifica massimi NURBS tra i campioni** puoi confrontare il picco del pettine con un [intervallo per il massimo assoluto](massimi-sezioni.md) sul supporto NURBS di ciascuna faccia misurata. La lettura comprende anche le zone esterne ai rifili.

I controlli sono disponibili nelle anteprime che già usavano la [scheda Analisi](analisi-superfici.md), incluse quelle di Loft e Sweep solidi. La visualizzazione è temporanea. In Match Surface e Poli NURBS il comando [Usa questo piano per regolarizzare](piani-curvatura.md) aggiunge il piano alla lavorazione. Puoi collegare due piani paralleli per [controllare la fascia interna](fasce-oblique.md).

## Variazione della curvatura al giunto

Sul corpo costruito scegli **Analisi della forma → Giunzioni — semaforo → Variazione di curvatura trasversale (G3)**. La casella è facoltativa. Aggiunge i nodi B-spline interni C2 da esaminare e, per i giunti con controlli G0–G2 completi ed entro soglia, mostra il massimo campionato di |Δ(dκ/ds)| in mm⁻² e la sua posizione. Le soglie e il colore del semaforo riguardano G0–G2.

La direzione di misura giace nel piano tangente ed è perpendicolare alla tangente del bordo. Su ogni lato si valuta la derivata della curvatura della sezione normale lungo l’ascissa curvilinea. Si allineano le normali, si usa velocità unitaria e si compensa l’accelerazione tangenziale introdotta dalla parametrizzazione UV. Un salto può restare anche con posizione, tangenza e curvatura concordi.

È una diagnosi locale campionata. Un valore basso richiede comunque la verifica delle altre direzioni, delle zone tra i campioni e della forma interna. Non certifica la Classe A e non impone un vincolo G3 a Match Surface.

## Cosa mostrano le prove di costruzione

Le prove in memoria di `tests/test_shape_analysis.cpp` illustrano tre decisioni di modellazione.

- **Loft**. Sulla volta con due sezioni complanari e uscite G1, a X = −3 mm, passando da 0,35 a 1 di influenza iniziale il picco di |κ| passa da 0,07295 a 0,05133 mm⁻¹. Gli estremi interni restano tre. La prova controlla la sovrapposizione alla stessa quota e scala. La scelta dell’influenza va verificata sulla forma specifica.
- **Riempimento**. Su un quadrato piano di lato 10 mm, la guida centrale rettilinea produce un taglio piano. Con la guida parabolica alta 1 mm il taglio a Y = 4 mm presenta un massimo interno di circa 0,11337 mm⁻¹, senza inversioni di segno.
- **Rete**. Con gli stessi contorni e la stessa curva centrale alta 1 mm, due celle di Coons hanno tratti di sezione rettilinei e un salto di tangenza di 22,62° al centro del bordo comune. Con curva centrale rettilinea il giunto è entro soglia. Se interessa una transizione continua e la curva può essere una guida, in questo caso il Riempimento offre un’alternativa alla rete. Le due costruzioni impongono vincoli diversi.

Match Surface e Poli NURBS ora offrono la [regolarizzazione per curvatura delle sezioni normali](guida-curvatura.md) con i vincoli ricavabili dal corpo e dai poli manuali. In particolare la rete conserva la costruzione C0 tra celle. Un intervento sui poli deve verificare esplicitamente le guide, le sezioni, gli orli rifilati e i raccordi da mantenere.

## Hook e Bottle

Copie in memoria fino al **Loft 3**, densità 5, tre piani al 50% dell’ingombro prima e dopo [Match G2](match-surface.md). I conteggi sono per singolo tratto interno, sommati sul taglio. Le variazioni del conteggio aiutano a scegliere dove ingrandire la vista. Da sole non classificano una forma come difettosa.

| Pezzo e piano | Tratti | Estremi prima → dopo | Cambi di segno prima → dopo | Picco di \|κ\| prima → dopo (mm⁻¹) |
| --- | ---: | ---: | ---: | ---: |
| Hook X ≈ −3,5022 mm | 12 | 16 → 20 | 2 → 2 | 0,14237 → 0,19390 |
| Hook Y ≈ 0 mm | 3 | 3 → 3 | 6 → 6 | 0,01613 → 0,01613 |
| Hook Z = 31 mm | 14 | 18 → 23 | 2 → 2 | 0,19893 → 0,19893 |
| Bottle X ≈ 0 mm | 2 | 8 → 8 | 4 → 4 | 0,30243 → 0,30243 |
| Bottle Y ≈ 0 mm | 2 | 8 → 8 | 4 → 4 | 0,30233 → 0,30233 |
| Bottle Z = 86 mm | 8 | 8 → 10 | 0 → 0 | 0,03672 → 0,03755 |

La sonda Qt seleziona le due facce nel viewport, attiva la zebra animata e la sezione Z, ferma la rotazione, conserva il riferimento G2, passa a G1 e verifica la sovrapposizione, poi torna a G2 e controlla le giunzioni. Il risultato viene riaperto in memoria da PRT senza cache.

La seconda prova usa un contesto OpenGL Qt sotto X11, con finestre fuori schermo. Su entrambi i pezzi sono stati acquisiti fotogrammi diversi a vista ferma durante la rotazione della zebra. Il primo disegno dei pettini copriva parte delle sezioni. La versione verificata distanzia i denti disegnati e mantiene tutti i punti dell’inviluppo. Le crocette indicano anche i flessi con dente di lunghezza nulla. Nelle zone coincidenti il tratto ciano può coprire quello verde. Su Match il giallo indica la selezione.

- **Hook**. Sul bordo E3 il salto di curvatura massimo campionato è 1,99 × 10⁻¹¹ mm⁻¹. La variazione trasversale raggiunge 12,2656 mm⁻² vicino a (−58,332, 13,978, −32,471) mm. In anteprima due giunti su sette sono entro soglia. Il salto di tangenza maggiore è su E17, circa 1,569°.
- **Bottle**. Sul bordo E1 il salto di curvatura è 0,000131 mm⁻¹. La variazione trasversale raggiunge 0,01766 mm⁻² vicino a (10,005, −40,086, 0,104) mm. Un giunto su otto è entro soglia. Il salto di tangenza maggiore è su E14, circa 0,282°.

La priorità su Hook è verificare il riflesso presso il massimo di E3 e il picco sulla sezione X. L’accettazione estetica dipende dalla zona visibile, dalle discontinuità volute e dai limiti assegnati al pezzo.

### Tempi delle sezioni

Mediana di tre calcoli dopo una prima serie di riscaldamento, ruotando l’ordine degli assi. Misura Linux sulle B-rep del Loft 3 già ricostruite, prima di Match, con le funzioni di analisi compilate in Release. Il cronometro include intersezione, proiezioni, campionamento e produzione dei segmenti. Esclude il caricamento, la rigenerazione, l’attesa di 65 ms del pannello e il disegno. Risultati indicativi con altri test attivi.

| Superficie | Sezione X | Sezione Y | Sezione Z |
| --- | ---: | ---: | ---: |
| Hook | 305 ms | 431 ms | 316 ms |
| Bottle | 104 ms | 104 ms | 156 ms |

## Metodo e limiti

- `forgeCad2026_dialogs_inspection.cpp` gestisce la scheda condivisa. La zebra ruota a 30°/s secondo il tempo trascorso. La rotazione aggiorna la vista senza cambiare la generazione della geometria né le linee. La zebra dipende dalla tessellazione. Il ritmo dei fotogrammi dipende dalla macchina e dal carico.
- `forgeCad2026_viewport_preview.cpp` calcola sezioni e giunti su un lavoro annullabile. Controlla che la revisione sia ancora quella attiva. Il confronto conserva solo i segmenti grafici, la quota e la scala.
- `cad_section_comb.cpp` usa le intersezioni rifilate `bodySectionCurvesWithOrigins`. Condivide con il solutore il calcolo in `fk_section_comb.cpp` della curvatura di sezione dal tensore della superficie e dall’inclinazione del piano. Le tangenzialità, le coincidenze e i punti non valutabili possono interrompere il pettine. Un piano esterno, coincidente o tangente può richiedere un’altra posizione.
- Il campionamento per lunghezza di corda cumulata è più fitto agli estremi. Ci sono fino a 20 × densità intervalli per tratto con un budget di 8.192 valutazioni. Il primo tentativo esauriva il budget sui nodi del fit e lasciava incompleta la sezione di Hook. Il rapporto segnala riduzioni e omissioni. Picchi stretti tra i campioni possono sfuggire. Un giunto tra tratti va controllato con **Giunzioni**.
- Per evitare falsi flessi e ingrandimenti del rumore su tratti rettilinei, i marcatori usano una fascia locale pari al maggiore fra 10⁻⁵ del picco del tratto e 8 volte la risoluzione lineare diviso il quadrato della lunghezza campionata. L’autoscala evita di amplificare una freccia sotto risoluzione. Il picco riportato resta quello misurato.
- `cad_joint_analysis.cpp` usa le derivate fino al terzo ordine. Una cubica troncata con nodo C2 dà il salto atteso di 6 mm⁻². Due grafici della stessa parabola a velocità diverse e con UV invertite danno un residuo di circa 7 × 10⁻¹⁵ mm⁻². Aggiungendo il termine cubico di prova si misurano 3 mm⁻².
- Altri controlli automatici coprono il cilindro alto 8 mm tagliato al 25% a Z = 2 mm, la sfera di raggio 5 mm tagliata a Z = 3 mm con curvatura di sezione 0,25 mm⁻¹, una cubica con due estremi e un flesso e un foro che interrompe il profilo.

## Ricostruzione dei modelli

Linux Release, confronto con il controllo di `40902d3`. Sonde sulle copie e variazione di una distanza di estrusione per volta, senza verifica delle proprietà di massa. L’audit ha lavorato in parallelo con le ultime modifiche alla visualizzazione. Non è cambiato il percorso di costruzione dei corpi. Gli hash dei 34 file originali sono invariati a fine prova.

| Gruppo | PRT senza errori | Lavorazioni | Prove ±3% riuscite |
| --- | ---: | ---: | ---: |
| Gruppo storico | 33/33 | 1.294 | 148/154 |
| PompaGhisa | 1/1 | 31 | 8/10 |

Coincidono gli stati e i conteggi delle facce per lavorazione e gli esiti delle 164 variazioni, inclusi i 72 errori con le dipendenze. Restano le otto variazioni note.

| Modello | Variazione | Prima lavorazione in errore |
| --- | --- | --- |
| Esercizio269 | Estrusioni 2 e 6, +3% | Raccordo 18 |
| Valvola_recuperata | Estrusione 1 −3%, Estrusione 2 +3% | Filettatura 3 |
| exhaustMainfold | Estrusione 3 +3%, Estrusione 14 −3% | Raccordo 45 |
| PompaGhisa | Estrusione 7, ±3% | Estrusione 13 |

I 412 avvisi oltre +20% includono 183 scarti inferiori a 1 ms e sei superiori a 1 s. La contemporaneità con le compilazioni e il diverso carico tra le prove impediscono di attribuire questi scarti a una regressione. Nel percorso locale `forgecad-release/verifica-ondulazioni-31/` si trovano confronto CSV, rapporti JSON e fotogrammi della prova. Le verifiche grafiche sono limitate a Linux Qt/OpenGL con eventi sintetici.

## Verifiche finali

Applicazione e test della vista ricompilati in Linux Release. Superati 51 CTest mirati, inclusi i controlli grafici Qt, le prove di analisi, Loft, Riempimento, reti, poli, Sweep e riferimenti. La mappa locale rigenerata e verificata comprende 1.049 file e 16.005 relazioni. Non sono stati verificati mouse fisico, altri sistemi operativi, scambio STEP o continuità globale.

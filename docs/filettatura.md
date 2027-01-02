# Filettatura e preforo metrico

## Uso

### Tutti i punti di uno schizzo

1. Crea uno schizzo 2D sul piano della faccia da forare. Con lo strumento **Punto** inserisci un punto per ogni centro. Puoi usare linee di costruzione per posizionarli. Gli estremi dei segmenti, gli incroci e i centri dei cerchi da soli non generano fori.
2. Chiudi lo schizzo, selezionalo nell’albero e apri **Filettatura**. Puoi anche selezionarlo nell’albero mentre il comando attende i centri, oppure scegliere **Centri → Tutti i punti · nome (n)**. L’elenco comprende anche gli schizzi nascosti con punti.
3. Controlla **Corpo** e i centri numerati. Il comando cerca la faccia piana coincidente con lo schizzo. Tutti i punti devono ricadere sulla stessa faccia e lasciare spazio per i filetti.
4. Imposta misura, passo, classe, diametro del preforo, profondità e angolo della punta, poi premi **Conferma**. Il gruppo condivide i parametri e occupa una sola voce nella storia.

Per aggiornare il gruppo, modifica e chiudi lo schizzo. Spostando, aggiungendo o eliminando un punto sposti, aggiungi o elimini anche il relativo foro filettato. Eliminando l’ultimo punto, la lavorazione resta nella storia e il pezzo torna alla forma precedente. Puoi salvare, riaprire e aggiungere altri punti allo stesso schizzo. Eliminare lo schizzo stesso rompe il collegamento.

Per lavorare su un sottoinsieme passa a **Punti singoli** e rimuovi i centri che vuoi escludere. I punti rimasti continuano a seguire gli spostamenti, ma i punti aggiunti in seguito allo schizzo non entrano automaticamente nel gruppo.

### Punti singoli e intersezioni

1. Rendi visibile lo schizzo con le posizioni dei fori. Apri **Filettatura** e fai clic all’interno della faccia piana. La faccia stabilisce il corpo e la direzione di foratura, lungo la normale entrante.
2. Porta il mirino su un punto dello schizzo, un estremo o punto medio di segmento oppure sull’incrocio di due segmenti dello stesso schizzo. Il mirino verde conferma l’aggancio. Si possono scegliere anche punti di controllo delle curve e nodi di uno schizzo 3D visibile sul piano. Se fai clic senza aggancio, il centro è **Libero** e mantiene la posizione impostata.
3. Fai clic sugli altri centri della stessa faccia, anche da schizzi diversi. Non serve tenere premuto Ctrl. L’elenco e i mirini numerati identificano le posizioni. Un anello arancione indica nel modello il centro selezionato nell’elenco. Il tipo indicato per ciascun centro permette di controllare gli agganci. Un secondo clic sulla stessa posizione segnala il duplicato.
4. Premi **Fine selezione** o **Esc** per interrompere la raccolta. Con **Aggiungi centri…** puoi riprenderla. Seleziona una riga e usa **Sostituisci** per riposizionare solo quel centro, oppure **Rimuovi** per eliminarlo.
5. Scegli misura metrica ISO, passo, classe D1 e verso. Il preforo è automatico. Seleziona **Diametro manuale** per impostare il tuo valore. Regola **Profondità foro**, **Profondità filetto** e **Angolo punta**. Lo schema vettoriale mostra insieme queste quote, il passo, il diametro e la profondità totale.
6. Premi **Conferma** anche direttamente durante la selezione. Tutti i centri condividono i parametri e formano una sola lavorazione nella storia. Per parametri diversi o altre facce crea una seconda lavorazione.

### Modificare lo schizzo

Spostando un punto associato e confermando lo schizzo, foro e filetto si spostano insieme. Un’intersezione viene ricalcolata sulle due entità originali, anche se cambia l’indice di un segmento. Se l’incrocio coincide con il punto medio, ha priorità l’intersezione. Per curve con più intersezioni si sceglie quella più vicina alla posizione precedente.

La perdita di un riferimento, un punto esterno alla faccia o due fori che interferiscono interrompono la costruzione del gruppo. Correggi lo schizzo. Per i punti singoli puoi anche aprire **Modifica filettatura**, selezionare la riga indicata e usare **Sostituisci**. I centri dei file in formato 103 conservano la posizione fissa. Per associarli usa **Sostituisci** sul punto o sull’incrocio desiderato.

### Profondità e punta

La profondità foro misura il tratto cilindrico dalla superficie di ingresso. La profondità filetto parte dalla stessa superficie e deve rientrare nel cilindro. La punta aggiunge (Ø preforo / 2) / tan(angolo / 2). Per esempio M6 × 1 in 6H propone Ø 5,035 mm. Con foro da 12 mm, filetto da 8 mm e punta da 118°, la profondità totale è circa 13,513 mm. Imposta 180° per il fondo piano. La punta di un foro cieco deve rimanere dentro il pezzo.

Con **Foro passante** il programma misura lo spessore fino alla prima uscita, che richiede un piano parallelo a quello d’ingresso. Lo spessore mostrato è quello al primo centro. L’uscita viene calcolata per ciascun foro. La profondità filetto resta regolabile e deve essere compatibile con tutti i centri. I controlli di distanza da bordi, altre lavorazioni e pareti possono respingere anche centri vicini a geometrie complesse.

### Cilindro esistente

Scegli la superficie interna di un foro per filettarlo oppure quella esterna di un albero. Per il foro metrico la proposta di misura confronta il diametro rilevato con D − P delle voci del catalogo. Verifica misura e passo, soprattutto se il foro può corrispondere a più filetti. L’opzione **Imposta il preforo ISO sul foro selezionato** cambia il diametro su tutta la faccia. Disattivala per conservare il cilindro esistente. Scegli anche l’estremità di partenza e la lunghezza filettata. Il solido precedente rimane disponibile nella storia.

### Foro cieco esistente con punta conica

Seleziona la parete cilindrica. Il comando riconosce la punta coassiale sul fondo e mostra nello schema il suo angolo, la lunghezza cilindrica e la profondità totale. La filettatura parte dall’imbocco anche se l’asse del cilindro è orientato verso l’esterno. Se vuoi lasciare un tratto liscio all’imbocco, attiva **Parti dal fondo conico** e imposta una lunghezza inferiore a quella del cilindro.

Il preforo automatico o manuale mantiene l’angolo della punta e la lunghezza cilindrica. La quota dell’apice cambia con il diametro. Per esempio, un foro Ø 6,8 mm con punta a 118° e profondità cilindrica di 12 mm può ricevere un filetto M8 × 1,25 in 6H. Con il diametro proposto di 6,7795 mm, l’apice arretra di circa 0,006 mm. Per conservare il diametro originale, disattiva **Imposta il preforo ISO sul foro selezionato**.

### Classe e modifica manuale

Il programma propone 6H o un grado disponibile per il passo scelto. La tabella copre i gradi da 4H a 8H dove definiti. Al cambio di passo si aggiornano intervallo e valore automatico. Le classi metriche si applicano ai filetti interni ISO M.

Con **Diametro manuale** il valore rimane impostato anche cambiando classe. Disattiva la casella per tornare al centro del campo. Se il valore esce dai limiti compare un avviso. Il programma rifiuta diametri incompatibili con il profilo. Con un passo fuori tabella usa il valore manuale.

## Come si ottiene il diametro

Il diametro minore di base è D − (5√3/8) P, arrotondato al micrometro. La posizione H ha scostamento inferiore nullo. Si aggiunge la tolleranza TD1 del grado scelto per ottenere il limite superiore. Il centro dell’intervallo è la proposta del programma. I dati dei gradi provengono dalla tabella 2 della [ISO 965-1, edizione 2013](https://www.finesz.com/pic/ISO965-1.pdf#page=10), consultabile anche nelle [tabelle metriche Accu](https://www.accu.co.uk/p/134-iso-metric-thread-tolerances).

| M10 × 1,5 | Minimo D1 (mm) | Massimo D1 (mm) | Proposta (mm) |
| --- | ---: | ---: | ---: |
| 5H | 8,376 | 8,612 | 8,494 |
| 6H | 8,376 | 8,676 | 8,526 |
| 7H | 8,376 | 8,751 | 8,5635 |

La classe riguarda D1 del filetto finito. Il centro campo è una scelta CAD. La selezione della punta dipende anche dal processo. Il modello usa fianchi rettilinei e un profilo triangolare semplificato, senza garantire diametro medio, troncamenti, raggi al fondo o conformità dell’accoppiamento.

## Costruzione e compatibilità

In `cad_thread.cpp` la quota assiale di ogni fianco è z = t P/(2π) + w, con t angolo percorso e w posizione nel profilo. La variazione di raggio con w è lineare. Tre eliche interpolate insieme con lo stesso vettore di nodi danno le due superfici rigate B-spline. Il rifilo sui piani terminali è affine in UV. Le sezioni intermedie sono rettilinee e condivise. Il tratto fra le spire resta cilindrico. Si conservano i riferimenti alle entità copiate e si dichiara la genealogia delle nuove entità. Il risultato passa i controlli del kernel su geometria, contorni e topologia prima della pubblicazione.

La costruzione diretta dei profili triangolari cilindrici ISO M, UNC, UNF e BSPP richiede una regione solida e due anelli circolari completi. Ogni anello può essere formato da più archi, purché condividano lo stesso contorno adiacente. Le estremità possono essere piani perpendicolari all’asse o, per un foro, un fondo conico coassiale chiuso. L’eventuale gola a contatto con la punta termina sul piano di giunzione. Il cono conserva il legame con la faccia originale.

Quando gli ingombri si sovrappongono, per le facce piane, cilindriche e sferiche il calcolo verifica la distanza dalle facce rifilate. Suddivide il volume in tratti coperti da sfere e controlla separatamente la punta. Se il controllo non dimostra lo spazio necessario, il cambio di diametro viene respinto. Restano esclusi dal ridimensionamento locale i fori con parete interrotta da altri tagli, gli imbocchi obliqui e le svasature coniche aperte. Con diametro invariato resta disponibile lo sweep generale. I filetti conici, trapezoidali e ACME mantengono lo sweep.

Per un nuovo foro sul piano si inserisce direttamente il contorno di ingresso e, per il passante, quello di uscita. Il fondo del foro cieco è conico o piano. La costruzione evita sia la booleana separata di foratura sia quella del filetto.

Per un gruppo di fori la funzione copia il corpo di partenza una sola volta, inserisce i contorni e le superfici di tutti i fori e verifica il solido risultante una sola volta. I centri usano i riferimenti di schizzo di ForgeCAD, le identità persistenti di segmenti e curve e gli identificatori di nodo per gli schizzi 3D. Il grafo delle dipendenze rende la lavorazione sensibile alle modifiche di tutte le sorgenti. La ricerca dell’intersezione in rigenerazione considera soltanto la coppia scelta.

Il formato FCAD/FASM 105 memorizza il riferimento allo schizzo intero. A ogni rigenerazione il programma legge i punti attuali e usa i loro identificativi per mantenere i nomi delle facce dei fori rimasti, anche quando si elimina un punto precedente nell’elenco.

Il formato FCAD/FASM 104 aggiunge l’elenco dei centri e i riferimenti associativi. Il formato 103 registra posizione, profondità, modalità passante, angolo della punta, classe, nominale, eventuale valore manuale e modalità di costruzione. Per file precedenti al 103 si mantiene il profilo storico. In modifica, disattivare **Mantieni il profilo storico dello sweep** o attivare il preforo per usare la costruzione nuova. Controllare i riferimenti a valle dopo la conversione. Il profilo storico era orientato nel piano normale all’elica e usava una sovrapposizione per la booleana. I nuovi fianchi sono definiti in sezione assiale e terminano ai piani richiesti. Volumi e suddivisione delle facce possono quindi cambiare.

## Verifiche su Linux Release

Il 31 dicembre 2026 la prova in memoria su un foro di rivoluzione Ø 6,8 × 12 mm con punta a 118° e una spalla vicina ha coperto diametro ISO e manuale, bordi interi e divisi in archi, filetto destro e sinistro, partenza dai due lati e lunghezza piena o parziale. Controlli su volume, apice, angolo, chiusura del solido, triangolazione, integrità del predecessore e conferma dal pannello Qt offscreen. Una parete laterale troppo sottile e una punta che avrebbe oltrepassato il fondo sono state respinte.

Sulla copia di `PompaGhisa.prt` l’errore era riproducibile in tutti e quattro i fori Ø 6,8 mm. La copia salvata aveva una lunghezza cilindrica di circa 12,957 mm. Con M8 × 1,25 in 6H sono stati verificati i 12 mm richiesti e la lunghezza completa, da entrambe le estremità. I 16 risultati hanno superato la verifica del solido e della mesh. Nella sonda Linux Release la mediana delle 16 costruzioni singole sul corpo iniziale è stata di 6,89 ms per filetto, da 6,11 a 7,87 ms, esclusi caricamento, triangolazione e visualizzazione. Sono passati i 39 test CTest selezionati.

Sono state inoltre confermate dal pannello Qt quattro lavorazioni consecutive da 12 mm sullo stesso pezzo. Le 264 facce sono state triangolate. Il volume asportato di 174,17526 mm³ coincide con il calcolo analitico entro 0,00001 mm³. La rigenerazione del PRT senza cache ha restituito lo stesso volume. Il formato del documento rimane invariato.

Lo scambio STEP in memoria ha restituito un solido valido con tutte le 264 facce. Su ogni foro sono stati confrontati diametro, quota dell’apice lungo l’asse e angolo. Scarti inferiori a 10⁻⁷ mm e 10⁻⁷ gradi. La prova aggiuntiva sul volume STEP ha superato la soglia sperimentale di 0,001 mm³. Lo scarto era +0,130845 mm³ sul pezzo originale e +0,139736 mm³ dopo le quattro lavorazioni, con una differenza di +0,008892 mm³. Il convertitore STEP è rimasto invariato.

Le prove integrate di `tests/test_thread_edges.h` coprono il clic vicino a un incrocio e a un estremo, il foro cieco con punta a 118°, 135° o fondo piano, il passante, il rifiuto di profondità eccessive, il pannello Qt offscreen, cambio classe e misura, modalità manuale, limiti D1, valori impossibili, file PRT, B-rep serializzata, diametro sulla faccia risultante, volume analitico, lunghezze intere e parziali, inversione, sinistrorsa, predecessore invariato, triangolazione e bordi visibili. Il volume previsto si ottiene integrando il quadrato del raggio della sezione lungo un passo.

Nella sonda supplementare in memoria sono state costruite le 278 combinazioni di misura e grado D1 disponibili per le 62 voci ISO del catalogo. Anello inclinato con altezza 3,51 passi e foro iniziale D − P, lunghezza piena o 1,55 passi. Nessun errore di costruzione o di volume. Verifica delle facce della mesh anche per il grado 6 ove disponibile. Quattro scambi STEP in memoria su profili interni ed esterni da 6 e 15 mm hanno restituito un solido ciascuno e gli stessi volumi alla precisione stampata. La prova del formato storico ha conservato modalità e impronta della tavola. La modifica del solo diametro manuale cambia l’impronta.

La prova dello schizzo intero nel formato 105 controlla la preselezione e la scelta dall’albero durante il comando. Due punti e due segmenti incrociati generano due fori. La prova conta i fori nel solido dopo l’aggiunta di un punto e dopo le eliminazioni, verifica il nome del foro superstite, salva e ricarica il gruppo senza punti e crea un nuovo foro aggiungendo un punto. Verifica anche che un altro schizzo allo stesso indice non sostituisca quello originale.

In una prova aggiuntiva con soli punti, un foro ha mantenuto il suo nome dopo lo spostamento. Eliminando tutti i punti si è potuto riaprire il pannello sullo schizzo completamente vuoto e ricaricare il PRT con cache. Con applicazione e runner Linux Release, Qt offscreen, sono passati tutti i 37 test CTest selezionati. La misura di costruzione di 16 centri M6 in gruppo ha dato 54,31 ms.

Nel formato 104, la prova di associatività parte dal pannello senza preselezione e raccoglie più centri con clic nel viewport. Copre duplicati, rimozione e sostituzione, spostamento simultaneo di un punto autonomo e di un incrocio, rigenerazione del B-rep, salvataggio e ulteriore spostamento dopo la riapertura. Controlla la perdita dell’incrocio, le sovrapposizioni e la sostituzione di un’entità cancellata con una nuova allo stesso indice. La prova su 16 fori verifica la validità del solido, il volume rimosso e la triangolazione di tutte le facce. Sono passati i 34 test CTest selezionati su filettatura, schizzi, riferimenti, storia, documenti, anteprime e vista.

In una seconda sonda Qt offscreen, aprendo il pannello senza preselezione e inviando pressione e rilascio del mouse vicino all’incrocio, si ottengono le coordinate esatte e la proposta M6 × 1 in 6H. Dopo il cambio a 5H e la conferma il solido contiene la nuova lavorazione. Su una piastra inclinata sono stati aggiunti sei fori in successione, tre ciechi e tre passanti. Un settimo foro sovrapposto è stato respinto. Mesh completa e scambio STEP con un solo solido e scarto sul volume inferiore a 0,001 mm³.

## Prestazioni

Per il formato 104 una sonda in memoria sulla piastra da 40 × 40 × 20 mm ha confrontato 16 fori ciechi M6 × 1 in 6H in un solo gruppo e 16 lavorazioni singole consecutive. Interasse 10 mm, profondità foro 13 mm, filetto 9,75 mm e punta 118°. Su cinque prove dopo il riscaldamento la mediana della sola costruzione è stata 55,5 ms in gruppo e 307,2 ms in sequenza. I volumi coincidono entro 0,0001 mm³. La sonda ha verificato anche Annulla, Ripristina, PRT con cache e il passaggio STEP del gruppo con un solo solido e scarto inferiore a 0,001 mm³. Il benchmark integrato riporta la misura del gruppo alla riga `16 centri M6`.

Misure locali del 25 dicembre 2026 sul formato 103 con applicazione e test Linux Release, Qt offscreen. Profondità filettata 30 mm, passo 1,5 mm, 20 spire. Il foro iniziale misura Ø 8,5 mm in un cilindro Ø 20 mm. Con preforo automatico la misura è M10 × 1,5 in 6H, Ø 8,526 mm. L’albero iniziale misura Ø 10 mm. Ogni colonna riporta la mediana su cinque prove. Il totale è calcolato per ciascuna prova prima della mediana.

| Caso | Costruzione (ms) | Triangolazione (ms) | Totale (ms) |
| --- | ---: | ---: | ---: |
| Foro esistente, sweep storico | 284,59 | 56,09 | 340,74 |
| Foro esistente, fianchi diretti | 6,38 | 26,02 | 32,40 |
| Foro esistente, preforo automatico | 6,33 | 24,19 | 30,64 |
| Da punto, foro passante e filetto | 6,50 | 26,91 | 33,13 |
| Albero, sweep storico | 278,87 | 56,53 | 333,19 |
| Albero, fianchi diretti | 6,59 | 28,43 | 34,95 |

A parità di foro di partenza e senza cambio diametro, la costruzione è stata 44,6 volte più veloce e il calcolo inclusa la triangolazione 10,5 volte più veloce. Il confronto riguarda i due profili descritti sopra. La geometria del pezzo e il numero di lavorazioni possono incidere sul risultato. Sono passati i 16 test CTest selezionati su filettatura, vista, pannelli, elica, riuso anteprima, storia, topologia, documenti, tavole e inventario dei sorgenti geometrici.

Per ripetere le misure dopo la compilazione di `forgecad_view_tests` eseguire il comando seguente.

```sh
QT_QPA_PLATFORM=offscreen FORGECAD_THREAD_BENCH=1 forgecad-release/forgecad_view_tests --thread-edges
```

Le righe `thread` indicano pezzo, modalità, millisecondi di costruzione e millisecondi di triangolazione a qualità 1. La modalità 0 usa lo sweep storico, la 1 il nuovo profilo sulla faccia originale, la 2 il nuovo profilo con preforo automatico 6H. Il caso `centro` comprende la creazione del foro passante da un punto. Un passaggio di riscaldamento è escluso per ogni modalità. Le misure riguardano il calcolo locale senza i tempi di selezione, attesa dell’anteprima, ricostruzione delle funzioni successive o disegno a schermo.

## Spazio attorno al preforo, 2 gennaio

La verifica dell’ingombro usa la proiezione anche su toro, cono e superficie B-spline. Se il punto cade fuori dal rifilo di queste superfici o la suddivisione non conclude, si interseca il corpo con l’inviluppo di rivoluzione, comprese le punte. Le curve della sezione conservano la provenienza delle facce. Un punto interno controlla anche le facce contenute senza intersezioni. Le tolleranze geometriche sono invariate.

Il secondo controllo allarga solo il volume di prova di un quarto di passo. È una soglia di avviso scelta per segnalare pareti sottili o spazio aggiuntivo non dimostrato. Non è un criterio di resistenza. La segnalazione passa per l’avviso della lavorazione.

Linux Release, filettatura_limiti su D40×20 con M6×1. Sul disco vivo e sui raccordi R1 e R3 il foro asporta 443,455 mm³. Sul raccordato R3 con preforo Ø5 e adeguamento automatico a Ø5,035 asporta 50,756 mm³. Solidi validi anche sui residui 0,50, 0,10 e 0,01 mm. Copia Girante_Doppia con Estrusione 2 al 97%, zero errori sia dopo rigenerazione sia appena aperta.

## Foro passante da superficie curva

Nel pannello Filettatura selezionare la faccia nel punto voluto e attivare **Foro passante dal punto scelto**. Su un cilindro o un cono il comando conserva anche la modalità di filettatura della superficie esistente. Per un ingresso piano basta indicare il centro e selezionare **Foro passante**. La profondità **Tutto** segue lo spessore. Una profondità positiva limita il tratto filettato.

Il clic sul supporto curvo viene proiettato sulla superficie risolta e verificato sul contorno. L’asse predefinito è la normale locale. Si può scegliere un asse X, Y o Z, oppure la normale a un piano principale, a un piano costruito o a uno schizzo precedente. La direzione viene orientata verso il materiale. Una direzione tangente o un riferimento perso blocca la lavorazione. La direzione viene salvata dal formato 114 e partecipa alla storia, al calcolo delle dipendenze e all’anteprima.

Su una coppia di superfici non parallele o curve il primo punto di uscita individua la parete da oltrepassare. L’utensile filettato si estende oltre le due aperture e viene sottratto in una booleana con storia. È costruito con gli stessi fianchi del percorso diretto. Anche lo sweep metrico interno corrente mantiene il profilo nella sezione assiale e prolunga i fianchi sotto il preforo. I vecchi filetti con sweep esplicitamente storico conservano il profilo originario.

Prove Linux Release con M6×1 e preforo Ø5,035, verifiche B-rep e masse.

- Tondo R20, da −20 a +20 mm, asportati 884,877 mm³. Sul tondo già forato il filetto asporta 90,026 mm³ contro i precedenti 86,716. Differenza tra i volumi finali dei due percorsi inferiore a 0,01 mm³.
- Mezzo tondo, da −20 a +5 mm, asportati 553,302 mm³. Incidenza obliqua su tondo a 5 mm dall’asse, foro lungo Z, solido valido.
- Pannello Qt offscreen con asse Z, asse tangente rifiutato, normale a schizzo, perdita del riferimento e salvataggio/lettura della direzione verificati in memoria.
- Prove supplementari con mantello conico e con quattro fianchi piani rappresentati da B-spline, 443,455 mm³ asportati e solido valido. La prova B-spline non copre tutte le superfici a doppia curvatura.

Il passante su superfici curve è singolo. Occorrono un ingresso interno e una prima uscita isolabile, senza altre pareti entro l’ingombro dell’utensile. I gruppi di punti e i ciechi conservano l’ingresso piano. Il supporto curvo conserva il punto 3D del clic, non un vincolo parametrico a una quota di schizzo.

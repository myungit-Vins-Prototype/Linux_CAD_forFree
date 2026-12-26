# Raggio e selezione dei bordi

Le schede **Costante**, **Conico** e **Variabile** condividono la lista. **Rimuovi** o **Canc** elimina le righe selezionate con Ctrl o Maiusc. **Svuota** azzera l’intera selezione, comprese le facce scelte per contorno. In modifica rimane visibile la base su cui scegliere i nuovi spigoli. Per annullare la modifica usa **Annulla**.

## Estendi

A ogni clic che cambia la selezione degli spigoli nella vista, **Gruppi di bordi** si apre accanto al puntatore con le proposte per l’ultimo bordo scelto. Togliendo un bordo, le proposte si riferiscono all’ultimo rimasto. Se la selezione è vuota o non ci sono gruppi disponibili, il menu rimane chiuso. Il menu è flottante. Trascinalo per il titolo per liberare la vista del pezzo.

Le miniature sono disposte in una sola colonna. Ogni immagine inquadra il bordo attivo in azzurro e gli spigoli proposti in ambra, mantenendo l’orientamento della vista. Un gruppo locale mostra il dettaglio del foro o della tasca. Per un gruppo esteso l’inquadratura si allarga fino a comprendere tutti i bordi proposti. Le selezioni precedenti in altre zone rimangono in elenco senza ridurre l’ingrandimento. Oltre cinque proposte puoi scorrere in verticale. Passa il puntatore su una miniatura per leggere il nome del gruppo e il numero di bordi da aggiungere, indicato con il segno +. Se manca la mesh per le immagini, il menu usa le etichette di testo.

![Menu flottante con gli spigoli della tasca e del corpo](images/forgecad-gruppi-bordi.png)

Passa il puntatore su una proposta per vedere gli spigoli in ambra sul modello. Un clic sulla proposta aggiorna l’elenco. Puoi anche continuare a scegliere a mano nella vista. Con la X del menu o Esc nella vista chiudi le proposte lasciando attivo Raccordo. **Estendi** riapre lo stesso menu a partire dalla riga attiva o, in mancanza di una riga attiva, dall’ultimo riferimento. In modifica i riferimenti già salvati restano nella lista e puoi scegliere subito un altro bordo. Un clic nel vuoto, un’azione sul pannello, una rotazione o lo zoom chiudono il menu senza richiedere un secondo clic. Il trascinamento del titolo e lo scorrimento delle proposte lo lasciano aperto.

- **Spigoli del foro** raccoglie gli spigoli vivi che collegano i due contorni interni della stessa apertura passante. Funziona anche se gli spigoli divergono su un fondo curvo o su pareti sformate. Occorrono due anelli identificabili senza ambiguità. Se i paralleli aggiungono esattamente gli stessi bordi, compare una sola proposta.
- **Paralleli sul profilo** raccoglie gli spigoli rettilinei paralleli di pari lunghezza tra gli stessi due contorni. Per esempio, scegliendo lo spigolo fra una parete piana e una curva di una tasca puoi selezionare insieme tutti gli spigoli analoghi tra il fondo e l’apertura.
- **Paralleli sul corpo** estende la ricerca all’intero corpo quando sono presenti altri spigoli compatibili, anche su profili separati. Le giunzioni lisce fra pareti tangenti sono escluse.
- **Catena tangente** segue gli estremi comuni in entrambe le direzioni. Si ferma agli angoli e alle diramazioni ambigue.
- **Contorno della faccia** considera l’anello che contiene il bordo su ciascun lato. Gli altri fori della faccia restano esclusi.
- **Bordi comuni** cerca gli altri tratti condivisi dalle due facce adiacenti al bordo.
- **Contorno dell’incavo** estende la selezione ai contorni chiusi riconosciuti sulle cavità estruse.
- **Bordi del vertice** aggiunge gli altri spigoli che convergono sull’estremo indicato.

Le giunzioni lisce fra facce tangenti, come i due bordi di contatto di un raccordo, sono escluse dal clic e dalle proposte. Un clic su una giunzione lascia intatta la selezione. Un clic sulla faccia prende soltanto i bordi utilizzabili del suo contorno. Restano disponibili le catene di spigoli vivi che si incontrano con la stessa direzione.

Per isolare l’intersezione di due facce, selezionale nella vista e usa **Estendi → Solo bordi comuni**. Questa voce sostituisce i due contorni con gli spigoli condivisi. Gli eventuali bordi selezionati singolarmente rimangono in lista. Occorre un’intersezione già rappresentata da bordi nella topologia dello stesso corpo. Due superfici indipendenti che si attraversano richiedono prima un’operazione che crei gli spigoli comuni.

L’anteprima del menu descrive la selezione esplicita. **Propaga lungo i bordi tangenti** può estendere ulteriormente il raccordo. Per verificare la forma e la fattibilità del raggio scelto usa **Calcola** o l’anteprima automatica.

## Implementazione e verifiche

Durante la modifica, la selezione della storia e il suo calcolo asincrono potevano restare attivi. Svuotando la lista o disattivando l’anteprima tornava anche il corpo raccordato sovrapposto alla base. Il pannello mantiene ora la scena di ingresso fino alla chiusura, come Taglia superficie. La scelta dei bordi annulla l’evidenziazione della storia. Annulla ripristina la visibilità del documento.

forgeCad2026_dialogs_fillet allinea la lista a 8 pixel logici dall’etichetta Bordi in tutte e tre le schede. forgeCad2026_fillet_suggestions usa FunctionDialogPanel compatto, creato solo alla prima risposta. Il ribbon conserva i pulsanti del comando principale. Le proposte sono calcolate in background e scartate se cambia la selezione o si chiude il pannello. La proiezione e l’illuminazione dei triangoli della mesh sono condivise tra le proposte. Ogni miniatura ha un centro, una scala e un buffer di profondità propri, così anche i particolari piccoli sono disegnati alla risoluzione della miniatura. In assenza di mesh restano disponibili le voci testuali.

cad_fillet_paths usa i riferimenti topologici della base. fk_blend_paths condivide le regole di continuità con il raccordo variabile senza integrare la lunghezza di tutte le curve. Il passaggio sulle voci aggiorna solo i riferimenti di visualizzazione. La conferma usa i riferimenti ordinari del raccordo. Le aggiunte sono esplicite e la regola del menu non viene memorizzata. Formato file invariato.

Il confronto sulle interazioni ha riguardato il [riscontro al passaggio del mouse in SOLIDWORKS](https://help.solidworks.com/2025/English/SolidWorks/sldworks/c_FilletXpert_Overview.htm?format=P&value=), le [regole di selezione di Onshape](https://cad.onshape.com/help/Content/Home/create_selection.htm) e la [scelta fra catene in Creo](https://support.ptc.com/help/creo/creo_pma/r2027/usascii/fundamentals/fundamentals/To_Construct_a_Chain.html).

### Verifiche Linux del 26 dicembre 2026

L’applicazione è stata compilata in Release. Solo il file tests/test_viewport.cpp del programma di prova è stato compilato con -O0. Sono passati 74 CTest, compresa la suite di 59 prove del kernel sui raccordi. La prova di conferma durante il calcolo ha rilevato che il contesto storico poteva impedire il caricamento della mesh del risultato. La chiusura del pannello ora prepara i corpi tornati visibili. Superata la ripetizione della prova singola e della serie completa.

Qt fuori schermo ha verificato Svuota in tutte le schede con bordi, Rimuovi su tre righe, Canc, anteprima senza modifiche e due facce con sette bordi complessivi ridotte al solo spigolo comune. Controllati anche un bordo diviso in due, il contorno tangente chiuso a otto tratti e l’arresto ad angolo. Su KWin virtuale è passata la prova OpenGL di selezione e conferma. Nella versione precedente con menu a tendina, in XWayland è stato verificato il fotogramma del menu aperto con tre bordi suggeriti in ambra. Con Wayland nativo il menu aperto programmaticamente senza clic si richiudeva subito nella prova prolungata. Da verificare con mouse reale e su altri sistemi.

### Menu flottante

Su Linux Release, prova con due tasche costruite in memoria e passate anche tramite STEP. Il primo profilo alterna quattro archi e quattro segmenti. Il secondo è rettangolare e alla stessa profondità. Al primo clic sulle pareti del primo profilo compaiono le proposte +7 e +11. Il passaggio sulla prima evidenzia sette spigoli e il clic porta la lista a otto. La seconda seleziona i dodici spigoli complessivi. Si tratta di una geometria analoga alla figura dell’utente. Il riconoscimento locale richiede che gli estremi condividano i due anelli topologici, quindi suddivisioni aggiuntive di fondo o apertura possono richiedere la ricerca sull’intero corpo o una scelta manuale.

Su KWin virtuale con XWayland sono stati controllati il clic in vista, la miniatura, il trascinamento reale tramite eventi del mouse, la chiusura, la riapertura con Estendi, l’applicazione e la distanza fra etichetta ed elenco. Verificati Conferma e Annulla nella barra superiore e i sette spigoli proposti nel framebuffer OpenGL. Il menu inizialmente creato insieme al comando interferiva con la ricerca del pulsante di chiusura nel test di annullamento. La creazione su richiesta ha risolto entrambi i test di selezione e annullamento pendente. Passata anche la prova di selezione con Esc su Wayland nativo virtuale. Con l’anteprima automatica attiva, Conico e Variabile hanno entrambi selezionato tutti e dodici gli spigoli e mantenuto la distanza di otto pixel logici fra etichetta e lista. Svuota premuto durante il calcolo ha impedito la riapertura di proposte superate. Ripetuta la serie completa con esito positivo su 74 test. Restano da verificare il pezzo originale, il desktop fisico, macOS e Windows.

### Clic successivi e giunzioni tangenti

Il menu era limitato al passaggio da zero a un bordo. Ora la selezione viene confrontata per corpo, ruolo e identificatore del riferimento. Le azioni esterne annullano anche le richieste in corso. Il clic nel vuoto non riapre il menu. In XWayland virtuale il gruppo locale è passato da +7 a +6 dopo il secondo clic e di nuovo a +7 togliendo il secondo spigolo. Un clic sul controllo dell’anteprima ha chiuso il menu e modificato il controllo. Confermata anche la cancellazione prima della consegna delle miniature.

Il controllo precedente sulle normali a metà bordo era limitato ai paralleli. La selezione usa adesso il criterio di fk_blend sui tre punti interni del bordo, con le normali orientate delle facce e la stessa tolleranza del kernel. Il controllo del puntatore avviene sul bordo visibile più vicino. La giunzione respinta non ricade sulla faccia sottostante. Lo stesso criterio vale per i gruppi, la catena tangente e la rigenerazione dei contorni di faccia di Raccordo. Non cambia la selezione di Smusso, Elica o Estendi superficie.

Su un blocco già raccordato, la prova di selezione ha verificato il passaggio, il clic diretto, le proposte sul bordo adiacente e il ripristino del contorno della faccia con tre spigoli vivi. Passati i 74 CTest, altre sette prove del kernel sui raccordi e la prova grafica Wayland su KWin virtuale. In XWayland verificata anche la chiusura con rotella, tasto e clic nel vuoto. Mappa aggiornata e verificata.

### Apertura su fondo curvo e menu compatto

Il file salvato Cesto.prt termina a Spessore 1. Ricostruito in memoria Raccordo 14 da 2 mm sull’apertura centrale, E244–E247 sono spigoli lunghi 1 mm tra gli anelli 22 e 70. Il filtro dei paralleli li scartava per la variazione della direzione sul fondo curvo. In cad_fillet_paths.cpp il verso delle curve parametriche distingue gli anelli interni dal perimetro esterno. Il nuovo gruppo confronta gli anelli agli estremi, senza modificare le tolleranze. Da ciascuno dei quattro spigoli propone gli altri tre. Con due già scelti propone i due mancanti. Verificata anche l’apertura E248–E251, separata dalla precedente. Raccordo di 1 mm su E244–E247 riuscito con zero errori al controllo del corpo. Nessuna modifica al documento.

In forgeCad2026_fillet_suggestions.cpp il bordo scelto si distingue in azzurro anche quando la proiezione degli spigoli è molto corta. Nella precedente versione a due colonne, cinque proposte occupavano 208 × 227 pixel logici su Cesto con KWin virtuale e XWayland. Verificati suggerimento +3, passaggio del mouse e clic con risultato esatto E244–E247. L’immagine della guida mostra invece le due tasche costruite in memoria. Sulle tasche verificati anche trascinamento, variazioni +7, +6 e +7, chiusura e applicazione nelle tre schede. Aggiunte prove in tests/test_fillet_selection_review.h per due fori sformati e per la griglia, il nome accessibile e il conteggio.

Linux Release, 74 CTest superati in due gruppi da 39 e 35 e prova OpenGL Wayland su KWin virtuale superata. Solo la compilazione di tests/test_viewport.cpp nel runner di verifica è stata eseguita a -O0 dopo interruzioni a -O3. Restano da verificare il desktop fisico, macOS e Windows.

### Dettagli per gruppo in una colonna

Su Linux Release con KWin virtuale, il menu con cinque proposte su Cesto misura 166 × 371 pixel logici e ogni immagine 144 × 56. Il clic sul primo gruppo di E244 sceglie E244–E247. Con E248 già in elenco e poi E244 attivo, la miniatura del foro è identica pixel per pixel a quella senza E248. Il clic conserva anche E248. Verifiche svolte in memoria sullo stesso Raccordo 14 ricostruito, senza cambiare Cesto.prt. Sulle due tasche della guida la sesta proposta è raggiungibile scorrendo in verticale. Controllati anche trascinamento, evidenziazione, chiusura e variazione del gruppo alla selezione successiva.

Il test sui due contorni adiacenti di un blocco verifica centro e ingrandimento anche quando uno si proietta di taglio. La prima verifica perdeva le linee sottili per l’antialiasing a scala 1×. Ora distingue ambra e ciano in base alle differenze fra i canali e controlla anche che i bordi occupino oltre metà altezza. Passati i 73 CTest dell’applicazione, la prova di selezione al 200% e quella OpenGL su Wayland virtuale. Il test kernel dei profili di raccordo aveva superato il limite di 60 s durante la prima serie parallela. Ripetuto da solo è passato in 56,93 s. Applicazione Release, solo tests/test_viewport.cpp compilato a -O0 per il runner. Desktop fisico, macOS e Windows non verificati.

# Raggio 3D su poliedri, superfici curve e tasche

## Come provarlo

Nel comando **Raggio → Costante**, selezionare insieme tutti gli spigoli inclinati di una piramide. La punta si arrotonda e i raccordi terminano sul piano di base. Se si selezionano anche i lati della base, il comando raccorda pure il perimetro inferiore.

Su un parallelepipedo di spessore 4 mm, selezionare tutti e dodici gli spigoli e impostare R2. Una base 10 × 8 mm produce una piastra con bordo semicircolare. Una base 10 × 4 mm produce una capsula, una base 4 × 4 mm una sfera. Con R2,00001 il raccordo completo deve fallire. Il comando conserva il raggio inserito e lascia intatto il corpo di partenza.

## Costruzione

La revisione nasce da 16 errori riproducibili su piramidi di 4, 5, 8 e 12 lati, con due rapporti tra gli assi della base e due selezioni. Il percorso analitico precedente prevedeva una sola sfera fra tre piani. Per una punta irregolare i piani traslati possono incontrarsi in più punti, anche se la punta originale era unica.

1. `fk_blend.cpp` considera il nuovo percorso per almeno tre spigoli con raggio circolare uniforme. Anche le tabelle variabili con valori tutti identici usano il valore effettivo delle tabelle. Restano disponibili le costruzioni locali per le altre selezioni.
2. `fk_blend_convex.cpp` controlla la convessità rispetto ai piani orientati e verifica la selezione. Tutti gli spigoli comuni a due piani da raccordare devono essere selezionati. I piani adiacenti ai bordi scelti arretrano di R. Gli altri sono piani di arresto.
3. `fk_convex_hull.cpp` interseca i semispazi ricostruendo le adiacenze per incidenza. Il calcolo è condiviso con lo sformo, che conserva il vincolo sulle due basi. La ricostruzione può consumare un piccolo smusso o separare un vertice in più centri.
4. Sui lati del nucleo si costruiscono cilindri tangenti. Ai vertici la superficie è sferica e può avere un numero arbitrario di lati. Un arresto obliquo produce un arco ellittico. Gli estremi della proiezione e la distanza minima fra i tagli si controllano sull'intero intervallo angolare.
5. Con tutti gli spigoli scelti il risultato è la somma di Minkowski del nucleo interno e di una sfera di raggio R. Al raggio massimo `fk_blend_limit.cpp` distingue nucleo puntiforme, lineare e poligonale piano. Verifica gli appoggi attivi entro un budget di arrotondamento limitato dalla risoluzione del documento.
6. Il kernel costruisce il B-rep e le curve parametriche, controlla il corpo e poi consegna la genealogia. Il calcolo ordinario compone le origini del nucleo con quelle delle facce finali. Al limite usa i piani attivi, incluso il vertice isolato della sfera. La mesh serve alla visualizzazione e ai test di tassellazione.

## Campo di validità

Il percorso simultaneo richiede un solo guscio solido convesso, facce piane con un contorno e spigoli rettilinei non suddivisi sulla stessa coppia di facce. Con una selezione parziale gli arresti devono mantenere le loro adiacenze e le calotte devono restare lontane dagli arresti. Le selezioni incompatibili tornano ai percorsi locali. Questi limiti possono essere restrittivi vicino a un cambio di topologia. Il costo dell’intersezione dei semispazi nel caso peggiore è cubico nel numero di facce.

## Vertici interni di superfici aperte

Per arrotondare una punta esagonale aperta seleziona i sei spigoli condivisi dalle facce, lasciando fuori il perimetro libero. Scegli **Raggio → Costante** e prova R2. La calotta è tangente ai sei raccordi. Il risultato rimane una lamina. La superficie può essere aperta lontano dalla punta, purché ogni spigolo della stella abbia due appoggi e il ramo possa terminare sulla frontiera disponibile.

Il controllo precedente in `fk_blend_surface.cpp` escludeva tutte le lamine prima di cercare le calotte. Ora la verifica locale in `junctionFans` esclude le stelle incomplete e i vertici su bordi liberi. Il controllo delle interferenze usa la faccia opposta solo quando esiste e verifica anche i bordi liberi delle nuove pezze.

## Giunzioni multiple su solidi

Per provare una giunzione concava, crea una tasca rettangolare larga 20 mm e profonda 15 mm. Scegli insieme uno spigolo verticale e i due spigoli del fondo che si incontrano con quello verticale. In **Raggio → Variabile** assegna ai tre percorsi le coppie di valori 2–2, 1–1 e 0,6–0,6 mm. Il raccordo aggiunge materiale sul fondo. Puoi provare lo stesso comando su una tasca a quarto di cilindro, scegliendo lo spigolo verticale tra la parete piana e quella cilindrica e i due spigoli incidenti alla base.

Il kernel prima separava le catene e rifiutava il contatto fra catene al vertice. Le prove iniziali davano un solo successo in 16 casi su blocco, settore circolare e rispettive tasche. La nuova costruzione in `fk_blend_surface.cpp` considera insieme tutti gli spigoli vivi incidenti selezionati. `fk_blend.cpp` la richiama prima di separare i percorsi analitici da quelli di forma libera.

### Concavità concorde

- Per un vertice tutto convesso o tutto concavo si cerca il centro della sfera tangente a tutti gli appoggi orientati. Newton usa le normali e le distanze firmate. Anche oltre tre appoggi ogni residuo deve rispettare la risoluzione e ogni punto di contatto deve cadere all’interno della propria faccia.
- Con raggi diversi una sfera non può mantenere contemporaneamente tutte le sezioni originali fino al centro del giunto. La convenzione adottata prende il **minimo dei raggi terminali**. Il centro determina il piano normale di taglio di ciascun ramo. Le sezioni dei raccordi diventano gli archi del contorno della calotta, con un solo punto di contatto per appoggio. La superficie sferica segue la normale uscente del materiale, invertita nelle tasche.
- In lunghezza d’arco la transizione usa il peso cubico `h(u) = 3u² − 2u³` tra il raggio comune e la legge originaria. Al taglio la derivata del raggio è nulla. Alla fine della transizione si ritrovano valore e derivata della legge. La lunghezza è il minimo fra due volte il maggiore dei raggi locale e comune, il 40% del tratto rimasto e la distanza dalla prima stazione interna superstite. I valori sul tratto asportato non sono più sezioni del risultato. Le tabelle salvate nel documento restano intatte.
- Si possono raccordare entrambe le estremità dello stesso ramo. La derivata della sezione sul taglio si calcola per differenziazione implicita. Il kernel verifica l’orientamento e la chiusura del contorno e rifiuta i tagli sovrapposti o i raccordi che uscirebbero dalla calotta oltre la risoluzione del documento.

### Un ramo di concavità opposta

Sul bordo superiore della stessa tasca, seleziona lo spigolo verticale e i due spigoli del bordo che lo incontrano. Il raccordo verticale è concavo e gli altri due sono convessi. Nei vertici a tre rami con questo schema, anche a segni invertiti, il primo passaggio raccorda il ramo isolato. Il secondo raccorda gli altri due insieme all’arco generato sul terzo appoggio. La storia del primo passaggio e l’incidenza identificano l’arco. Si richiede un solo percorso tangente. La nuova faccia sul tratto di collegamento deriva dal vertice di partenza. Se selezioni anche tutti gli spigoli sul fondo della tasca, il primo passaggio comprende le calotte concave inferiori. Il gruppo si estende per adiacenza fino ai vertici misti, così ogni giunzione del fondo resta integra.

Nelle giunzioni a tre rami puoi assegnare anche tabelle diverse con raggi variabili. Il kernel conserva le stazioni interne e il verso di ciascun percorso. Nel secondo passaggio le posizioni si riferiscono alla lunghezza dopo il primo rifilo. Gli innesti hanno un breve tratto a raggio costante, seguito da una transizione morbida verso la tabella prima della successiva stazione. Il tratto costante è limitato al 40% della lunghezza disponibile e all’82% della distanza dalla prima stazione. Con due valori diversi il primo e l’ultimo terzo dell’arco di collegamento mantengono i rispettivi raggi e il terzo centrale li raccorda con derivate nulle agli estremi.

### Calotta positiva ai vertici misti

Lascia disattivata la riduzione a zero per raccordare una stella completa di almeno quattro spigoli su appoggi regolari con una direzione di vista comune. I rami possono avere raggi costanti, diversi o variabili. La legge di ciascun ramo viene valutata al taglio e resa stazionaria all’innesto. Le sezioni interne alla zona asportata vengono sostituite dalla calotta. Il tratto occupato da ciascun lato è limitato al 38% del ramo più corto. Il criterio di taglio è euristico e può scartare configurazioni realizzabili.

Gli archi circolari di raggio positivo e i ponti sugli appoggi formano il contorno. Ogni tratto delimita un settore NURBS cubico in direzione radiale. I settori condividono un polo con piano tangente comune e si uniscono con continuità G1. La curvatura della calotta varia. Il raggio impostato riguarda le sezioni dei rami e non implica una sfera unica né una garanzia di curvatura G2. Il segno dei coefficienti di Bernstein del Jacobiano proiettato serve a scartare settori a rischio di pieghe. Se la costruzione fallisce, il kernel non passa in automatico al raggio zero.

### Raggio a zero ai vertici

Nelle schede **Costante** e **Variabile**, la casella **Raggio a zero ai vertici** è sotto il disegno. La scelta è facoltativa e inizialmente disattivata. Il disegno segnala se la selezione esplicita contiene un vertice completo. La conferma geometrica dipende dall’anteprima. La casella ha una sua riga nel pannello, sopra l’elenco Bordi. L’icona mostra quattro fasce che si restringono verso il punto arancione. Il disegno di 172 pixel, lo spazio di 7 pixel e la riga di 32 pixel occupano in totale i 211 pixel precedenti. Nella scheda Costante questa opzione e la chiusura tangente alle estremità si escludono a vicenda.

Seleziona tutti gli spigoli vivi che convergono in un vertice di almeno quattro rami, per esempio sulla punta di una piramide con base stellata. Con la casella attiva il punto originale rimane sul modello. La sezione di ogni raccordo si annulla in quel punto, senza calotta. Anche in modalità Costante il raggio è quindi ridotto localmente. La transizione usa il 40% del ramo o, se più vicina, la prima stazione interna. Con la casella spenta il comando non introduce questa riduzione automatica. Un raggio zero già richiesto in una tabella mantiene il proprio significato.

Nel file dimostrativo `Vertici-misti.prt` le due stelle sono solidi identici. Ciascuna base ha otto punti con raggi alternati di 12 e 5 mm. La punta è a 20 mm dal piano di base. Quattro spigoli convessi e quattro concavi convergono nella punta. Entrambe le funzioni usano R0,3 mm in modalità Costante.

1. Apri la funzione **Raggio 0,3 mm - Punta a zero** della stella di destra. Gli otto spigoli sono già selezionati.
2. Disattiva **Raggio a zero ai vertici** per vedere la calotta come sulla stella di sinistra.
3. Riattiva la casella per mantenere la punta e rastremare gli otto raccordi. Conferma o annulla per lasciare il modello originale.

La casella funziona anche sui vertici tutti convessi o tutti concavi. Per una punta esagonale aperta seleziona i sei bordi condivisi, senza il perimetro libero. La spunta può essere impostata prima della selezione. Se manca un ramo, il pannello ricorda di completare il vertice. La scelta vale per tutti i vertici completi della selezione. In un documento precedente che aveva già la casella attiva, la rigenerazione può quindi conservare anche una punta che prima veniva arrotondata.

La scelta entra nella chiave dell’anteprima e nel formato nativo 100. Il lettore dei formati precedenti la lascia spenta. I file scritti in formato 100 richiedono un lettore aggiornato.

### Interferenze e limiti

Le giunzioni richiedono sezioni circolari e selezione completa al vertice. Su una lamina sono ammessi vertici interni. I rami che terminano sulla frontiera possono prolungare una retta libera rientrante. Le coniche, gli smussi e le chiusure tangenti mantengono le proprie regole. I passaggi in conflitto, i tagli sovrapposti e i raggi che superano lo spazio disponibile possono impedire la costruzione. Per una calotta sferica servono offset regolari, un centro comune compatibile e tagli interni ai rami.

Il kernel verifica i bordi delle nuove pezze contro le facce non adiacenti con box sovrapposti e controlla i punti di intersezione sul dominio rifilato. Verifica anche il verso inverso, dai bordi delle facce preesistenti verso le nuove pezze, per individuare cavità che entrano solo nel loro interno. Per le cavità sferiche intere verifica anche la proiezione del centro sulla pezza, così da trovare interferenze interne prive di incroci sul bordo. Le interferenze rilevate interrompono il comando prima di consegnare corpo e genealogia. Restano possibili intersezioni chiuse interne fra superfici generiche, sovrapposizioni coincidenti e casi di tangenza che questi controlli locali non certificano.

## Verifiche ripetibili

`kernel/tests/test_blend_convex.cpp` è incluso nel runner indipendente da OCCT. Controlla raggio, tangenza, chiusura, genealogia, ripetibilità cambiando ordine e propagazione, salvataggio binario, tassellazione, annullamento e rifiuto dei dati non validi. I volumi di riferimento derivano dalla formula di Steiner per il nucleo di un parallelepipedo e dalla sezione esatta per i prismi regolari al limite. I casi `BlendJunction` includono tratti a raggi diversi, leggi invertite, fianchi cilindrici e B-spline, intersezione di tre sfere e cavità complementare, giunzioni miste, reti con due calotte sullo stesso ramo e controllo del volume di un angolo retto concavo. Le prove in `tests/test_blend_history.h` esercitano creazione, salvataggio PRT con e senza cache e rigenerazione.

```sh
cmake --build forgecad-release --target forgekernel_blend_profile_tests forgecad_view_tests -j 4
./forgecad-release/kernel/forgekernel_blend_profile_tests
ctest --test-dir forgecad-release -R 'forgecad_blend_history_tests' --output-on-failure
```


## Prima revisione del 17 dicembre 2026 sui poliedri

Linux Release, build `forgecad-release`, eseguibile e runner ricompilati. Il confronto iniziale ha riprodotto i 16 errori con il kernel precedente. Tutte le 16 configurazioni e i quattro controlli a tre lati riescono con il percorso nuovo.

| Verifica | Esito |
| --- | --- |
| `forgekernel_blend_profile_tests` | 11/11, di cui cinque nuove prove parametrizzate |
| `forgekernel_tests` con i filtri Blend, Chamfer e ShellCollapsed | 64/64, 7/7 e 5/5 |
| `forgekernel_draft_tests` | 119/119 |
| CTest kernel con filtro `^forgekernel_.*(blend\|nurbs_support\|draft)` | 10/10 suite, comprese le prove su profili e sformo già elencate |
| CTest Qt offscreen | 7/7 al secondo giro, inclusi trascinamento, anteprima, storia, PRT con e senza cache e sformo |
| Mappa architetturale | 948 file, 14.052 collegamenti, zero unità con errori, controllo dei chiamanti e delle dipendenze |

Prova aggiuntiva in un programma temporaneo con la stessa geometria di `pyramid` dei test. Le 864 combinazioni hanno superato la verifica della chiusura del corpo, del volume positivo inferiore all’originale e dei raggi di sfere e cilindri. La matrice incrocia 3, 4, 5, 7, 8, 12, 16 e 24 lati, rapporti 1, 0,75 e 0,46, scale 0,2, 1 e 7, raggi iniziali 0,1 e 1 mm scalati con il pezzo e selezioni dei fianchi o di tutto il corpo. Dopo la rotazione di 0,42 radianti intorno a (1, 2, 3) si applica una traslazione (d, −d, d), con d pari a 0, 1.000 o 100.000 mm.

Il test del pannello si fermava su un’attesa da 36 px superata dal passaggio a 30 px del 5 dicembre (`d9bba9e`). La prova ora richiede 30 px e controlla che i pulsanti di aggancio e chiusura siano visibili, interni all’intestazione e separati. La grafica dell’applicazione è rimasta invariata.

## Seconda revisione del 17 dicembre 2026 sulle giunzioni

Sulla build Linux Release aggiornata di ForgeCAD, i casi iniziali passano da 1/16 a 16/16. Si tratta di quattro geometrie (blocco, tasca rettangolare, settore cilindrico e tasca a settore) con terne 2/2/2, 2/2/0,6, 2/1/1 e 2/1/0,6 mm. I risultati delle prove automatiche e delle sonde aggiuntive sono riassunti di seguito.

| Verifica | Esito |
| --- | --- |
| `forgekernel_blend_profile_tests` | 17/17 inclusi sei nuovi test parametrizzati `BlendJunction` |
| Filtri Blend, Chamfer e ShellCollapsed del runner con OCCT | 64/64, 7/7 e 5/5 |
| CTest kernel con filtro `^forgekernel_.*(blend\|nurbs_support)` | 9/9, profili inclusi |
| CTest Qt offscreen con filtro `forgecad_.*(fillet\|blend)` | 6/6, inclusa rigenerazione PRT con e senza cache di tre leggi sullo stesso vertice |
| Reti su blocco, settore, lenti con pareti cilindriche o B-spline e tasche | 21/21, corpo valido e nessuna faccia persa nella tassellazione |
| Orientamento, scala e ordine dei raggi | 144/144 corpi validi, volume riportato alla scala iniziale coerente entro 0,0001 mm³ |
| Mappa architetturale | 948 file, 14062 relazioni, zero unità con errori |

Per ripetere la prova delle 144 combinazioni si usano le quattro geometrie di `BlendJunctionCorner` e le sei permutazioni di 0,6, 1 e 2 mm. Si applicano le scale 0,25, 1 e 4 anche ai raggi, una rotazione di 0,42 radianti intorno a (1, 2, 3) e una traslazione di (3, −9, 21) mm. Si prova ogni pezzo anche riflesso nel piano passante per (1, 1, 1) con normale (1, 2, −1).

I test di giunzione coprono anche le punte di valenza 4, 6 e 9 a raggi diversi, il bordo di una tasca con o senza fondo selezionato, i risalti, il controllo dei volumi complementari per tre sfere, l'annullamento e il rifiuto atomico se i due tagli su un bordo corto si sovrappongono. Restano i limiti geometrici descritti sopra. Nessuna verifica su macOS o Windows in questa revisione.

## Revisione del 18 dicembre 2026

Il calcolo precedente accettava solo tabelle costanti nei triedri misti. Ora i due passaggi conservano le tabelle e stabilizzano le sezioni agli innesti. La chiusura a zero su una punta mista ad alta valenza richiede una scelta esplicita. Il controllo dei soli contorni non individuava un incrocio con il fianco opposto né una cavità sferica interamente interna. La verifica aggiuntiva in `fk_blend_surface.cpp` impedisce di accettare questi casi. Vicino allo zero il calcolo usa le normali degli appoggi per evitare la perdita di precisione nella differenza punto-centro.

In Linux Release sono stati ricompilati applicazione e test. Il runner dei profili passa 19/19, i filtri Blend, Chamfer e ShellCollapsed passano rispettivamente 64/64, 7/7 e 5/5. CTest passa le otto suite kernel sui raccordi e le dieci suite Qt selezionate. Il test in `tests/test_advanced_fillets.h` verifica il cambio di illustrazione nel pannello, le dimensioni e la persistenza del flag con e senza cache. La mappa locale risulta aggiornata con 948 file, 14.063 relazioni e nessuna unità con errori.

Una sonda aggiuntiva ruota di 0,42 radianti intorno a (1, 2, 3) le piramidi concave di `BlendJunctionSaddle` e prova tutte le valenze da 4 a 12, con raggio interno della stella di 2,8 mm per cinque rami. Tutte e nove le configurazioni superano la prova. Il test di interferenza usa una sfera cava di raggio 0,15 mm dentro un blocco. Con centro (0,29, 0,29, 8) il raccordo R1 viene rifiutato, mentre con centro (2, 2, 8) viene accettato. Verifiche eseguite su Linux con Qt offscreen.

### Loft esagonale basso e calotte miste

Il caso riproducibile di `BlendConvexHexagonLoft` ha base esagonale regolare di lato 40 mm e altezza 10 mm. Si provano i loft lisci e rigati con punta centrata o traslata di 4 mm. Nella variante liscia eccentrica le generatrici rette erano spline e il calcolo locale cercava una sfera comune impossibile. Ora `fk_blend_convex.cpp` verifica allineamento e monotonia dei poli e ammette questi bordi al calcolo per semispazi. Con la sola base ferma i centri dei raccordi possono scendere sotto il piano. Se tutte le normali dei fianchi sono rivolte in senso opposto alla normale della base, il nucleo viene esteso in base alla minima proiezione delle normali e i cilindri vengono tagliati sul piano originale. Il calcolo della lunghezza residua tiene conto dello spostamento assiale.

Con i soli sei spigoli inclinati la prova verifica R2 e R20. Con tutti e dodici gli spigoli verifica R2 e il rifiuto di R20. Una prova aggiuntiva con eccentricità 0, 4 e 14 mm e raggi 1, 2, 4, 5, 10, 20 e 40 mm ha prodotto 42 solidi validi sui sei spigoli. Includendo la base passano R1, R2 e R4. Da R5 la sfera supera il limite del solido di prova.

`BlendJunctionSaddle` controlla la tangenza sulle cuciture, la genealogia delle facce, il raggio a metà ramo e la rilettura binaria. Una prova aggiuntiva su stelle di 4, 6, 8, 10, 12 e 14 rami con rapporti fra gli assi 0,85, 1 e 1,15 ha prodotto 36 solidi validi e tessellabili con leggi costanti e variabili. `BlendJunctionInterference` copre anche il taglio interno di una cavità rettangolare da 0,1 × 0,1 × 1 mm e una seconda posizione senza interferenza.

Verifica finale Linux Release del 18 dicembre. Ricompilati applicazione e test. Sono passati i 20 test sui profili e le giunzioni, 64 Blend, 7 Chamfer, 5 ShellCollapsed, 10 suite CTest Qt e 8 suite CTest kernel. La mappa verificata comprende 948 file, 14.068 relazioni e nessuna unità con errori. Con il viewport Qt offscreen sono stati creati quattro documenti parametrici ricostruiti senza cache, con punta centrata o traslata di 4 mm, R20 sui sei lati inclinati e R2 su tutti i dodici bordi. Il controllo dei corpi riaperti è passato. La schermata originale resta da confrontare sul modello esatto. L’allegato esaminato conteneva una differenza su un corpo cellulare con 10.755 facce e nessun vertice a sei rami.

### Verifica sulla lamina esagonale ritagliata

Il secondo documento fornito contiene sei facce B-spline ottenute per ripetizione e rifilo. Prima della correzione il raccordo dei sei rami al vertice interno falliva per valenza superiore a tre. Con la correzione il viewport Qt offscreen ha creato e rigenerato senza cache quattro varianti a R1, R2, R5 e R10. Tutte mantengono 13 facce, 12 tratti di perimetro liberi, una calotta sferica e nessuna faccia fallita nella tessellazione. L’originale è rimasto identico byte per byte.

Il controllo diretto del kernel ha verificato anche R0,1 e R0,5. Su 99 campioni interni per ogni giunto, la massima distanza rilevata fra curva e superficie è inferiore a 4,7 × 10⁻⁸ mm e la differenza fra normali unitarie resta sotto 8,7 × 10⁻⁸. Passa anche una tabella di raggi 0,75, 1 e 1,5 mm per ciascun ramo. R20 e R40 sono stati rifiutati sul modello reale. La regressione sintetica `BlendSheetHexagonJunction` verifica il loft aperto a sei rami con R1 e R5, i bordi liberi e la rilettura binaria.

Dopo la correzione sulle lamine sono stati ricompilati ForgeCAD Linux Release e i test. Passano 21/21 prove dei profili e giunzioni, 64/64 Blend, 7/7 Chamfer, 5/5 ShellCollapsed e le 18 suite CTest selezionate. Mappa aggiornata e verificata.

### Giunzioni miste su lamine e appoggi curvi

La costruzione in due tempi è disponibile anche sui triedri misti di una lamina, con raggio costante o tabella per percorso. Per gli innesti a derivata nulla il calcolo usa un obiettivo di approssimazione più stretto per contenere lo scarto fra le normali sui tratti corti.

Nelle stelle miste con appoggi curvi il taglio dei rami segue la lunghezza d’arco. Il kernel proietta i ponti sugli appoggi e interpola sia il contorno sia la direzione radiale in base di Bernstein di grado 12. Il termine tangenziale sugli archi rende compatibili le derivate miste agli estremi. La verifica del Jacobiano proiettato continua a usare tutti i coefficienti. Distanza e tangenza sull’appoggio curvo sono controllate in 63 punti interni per ponte, oltre alle verifiche generali sul corpo. Questi controlli campionati non garantiscono ogni superficie libera. Restano possibili rifiuti con pieghe, proiezioni ambigue, singolarità, contatti troppo vicini alla frontiera o senza una vista comune.

Il controllo dei gusci confronta la classificazione prima e dopo il raccordo. Può intercettare anche una cavità che resterebbe interamente nel materiale rimosso. Per i tori interi senza bordi il kernel suddivide il cerchio direttore e confronta la distanza dalla pezza rifilata con il raggio minore. Se il limite di lavoro viene raggiunto senza risolvere la distanza, il comando si interrompe. Le autocollisioni generiche fra superfici rifilate restano un limite.

Sul modello di prova a sei facce B-spline, ottenute per ripetizione e rifilo, R1 e R5 senza spunta generano 13 facce. Con la spunta si ottengono 12 facce e rimane il vertice originale a quota 3,23795 mm. I file di confronto sono salvati senza cache per ripetere il calcolo all’apertura. Le prove sintetiche coprono anche stelle interne a una cavità e lamine con fianchi curvi, raggi variabili e vertici misti.

### Riapertura di un modello creato prima dell’estensione di R0

Su una copia di lavoro del formato 100, una casella già attiva può essere associata a una vecchia geometria con la calotta ancora presente. Il lettore in `cad_document_io.cpp` scarta soltanto i risultati precedenti alla cache 24 dei raccordi con la spunta e delle operazioni che ne dipendono. I check-in storici rimangono invariati. Il salvataggio usa la cache 24 quando è presente questa opzione. Gli altri file continuano a usare le cache 22 o 23.

Prova sulla cronologia di 19 operazioni. Al caricamento la base del raccordo a sei rami resta in cache. Il raccordo R3, il taglio, la superficie planare, la cucitura e il raccordo finale R0,5 si rigenerano. La sequenza spunta attiva, disattiva e riattivata dà rispettivamente 12, 13 e 12 facce sul raccordo R3 e 37, 38 e 37 sul solido finale. Le due varianti salvate e rilette riusano la geometria corretta e superano i controlli del corpo e della tessellazione.

### Appoggi liberi con torsione alternata e cavità rifilate

Se il ponte di Hermite supera la tolleranza o il controllo di Bernstein non certifica la proiezione della calotta curva, il primo percorso di costruzione riparte dalla B-rep di ingresso. Solo sul vertice interessato prova il 55% e poi il 32% della distanza di taglio originaria, con otto nuovi tentativi al massimo per operazione. Queste percentuali riguardano la lunghezza riservata alla calotta lungo gli spigoli. Restano invariati i raggi e le soglie di verifica. Un errore di interferenza non attiva questa riduzione.

In `BlendJunctionOpenMixed` un loft aperto a sei rami attraversa sezioni ruotate di −0,2 e +0,2 radianti prima della punta. Le prove coprono R0, R0,3 costante e una legge a tre valori (0,2 / 0,3 / 0,25 mm). Verificano le curve sulle due facce, le normali, la topologia, la persistenza e la tassellazione. La variante a otto rami con torsione alternata di ±0,2 radianti è ora inclusa. La sezione finale descrive la correzione della corrispondenza automatica.

Per le giunzioni su gusci distinti, oltre alle prove sui bordi, si cercano intersezioni fra supporti curvi entro la sovrapposizione dei box. I punti di contatto e i campioni delle curve devono ricadere dentro entrambe le facce rifilate, entro la risoluzione lineare. Sulle sfere rifilate si verifica anche la tangenza tramite la proiezione del centro. La ricerca dipende dalle componenti individuate dall’intersettore e non certifica l’assenza di ogni possibile autointersezione nello stesso guscio.

In `BlendJunctionTrimmedCavity` una cavità R0,1 mm tagliata dal piano x = 0,51 mm si avvicina alla calotta R1 mm lungo la diagonale. A 0,899 mm fra i centri rimane gioco. A 0,900 mm si ha tangenza e a 0,901 mm compare un cerchio di intersezione interno alle due facce. In entrambi i casi il calcolo fallisce senza modificare il corpo né pubblicare una genealogia parziale.

### Inversioni di concavità lungo uno spigolo

Per i raccordi circolari a raggio costante o variabile il kernel esamina gli spigoli selezionati con almeno un appoggio B-spline, di estrusione o di rivoluzione. In `kernel/fk_blend_surface.cpp`, `inflectionCuts` usa le due curve parametriche dello spigolo per valutare le normali orientate e la derivata del seno del diedro. Cerca cambi di segno fra i nodi delle curve, prova anche gli estremi locali e raffina le radici per bisezione. La ricerca numerica può non individuare tutte le radici molto ravvicinate.

Quando le normali coincidono, la copia del corpo viene divisa al parametro di tangenza. Ogni tratto riceve il proprio verso di raccordo. I due archi si riducono a un punto comune al passaggio, conservando il raggio della legge originale come limite da ciascun lato. Per esempio, con un raggio che cresce da 0,2 a 0,3 mm la progressione non ricomincia dopo il flesso. Tutte le facce generate mantengono come origine lo spigolo selezionato. Il passaggio è automatico e indipendente dalla casella R0 per i vertici.

Se nel loft a otto rami si impone manualmente la cucitura incrociata della versione precedente, le normali diventano opposte in punti isolati e il diedro cambia segno. Il calcolo segnala lo spigolo e rifiuta questa continuazione. Il caso delle normali opposte lungo una cuspide è descritto più avanti.

In `kernel/tests/test_blend_convex.cpp`, `BlendInflectionLoft` verifica una e due inversioni su solido e lamina, R0,3 e legge lineare da 0,2 a 0,3 mm, raggi locali, posizioni dei poli comuni, genealogia, integrità e rilettura. `BlendOppositeNormals` verifica la diagnosi sul loft a otto rami e l’assenza di modifiche al corpo e alla storia. Descrizioni aggiornate in `tools/generate_architecture.py`.

Prima del rifilo terminale descritto sotto, il loft simmetrico a doppia inversione falliva con R0,4 e R0,5 sia su lamina sia su solido (36 risultati validi su 40). Anche la legge 0,2–0,4 mm poteva fallire. Rendere più fine la sola approssimazione della superficie non risolveva il problema.

### Esempi locali per ForgeCAD

Nella cartella locale `docs/esempi` sono disponibili `Raggio-doppia-inversione.prt` (R0,3 costante) e `Raggio-variabile-doppia-inversione.prt` (legge lineare 0,2–0,3 mm). I file .prt sono esclusi da Git. Entrambi contengono tre schizzi a quota 0, 10 e 20 mm, un loft solido e una funzione Raggio modificabile. Per vedere i due cambi di concavità, guarda lo spigolo verticale al centro del lato ondulato e disattiva temporaneamente l’ultima funzione. Riattivandola compaiono tre tratti. Entrambi i file sono salvati senza cache e sono stati riaperti in ForgeCAD Release. Il corpo passa da 7 a 10 facce. Sul primo file è stata verificata anche la modifica da R0,3 a R0,2 e il ritorno a R0,3.


### Cuspidi e rifilo terminale sui loft torti

Su un singolo spigolo aperto con normali contrapposte, i piani tangenti da soli non indicano dove si apre lo spazio per il raccordo. In `kernel/fk_blend_surface.cpp`, `normalTurn` calcola il contributo di ciascun fianco alla variazione della normale nella direzione interna. Se la somma K è diversa da zero, il segno distingue una punta da una gola. La stima iniziale del contatto è 2√(R/|K|). Il solutore cerca poi la sfera tangente sui due appoggi al raggio locale e verifica che entrambi i contatti siano sul lato interno. Una cuspide senza apertura al secondo ordine, un ripiegamento isolato con attraversamento o una richiesta che esaurisce lo spazio utile possono ancora essere rifiutati. Non si applica questa costruzione agli smussi, alle coniche o alle catene chiuse.

Sul loft a doppia inversione il piano di estremità è perpendicolare allo spigolo, ma la torsione del fianco allontana il contatto dalla sezione di estremità. Per i fianchi B-spline o i tratti con estremità tangente si verificano entrambi i contatti sui bordi rifilati. Se uno esce, il calcolo trova separatamente le due uscite e rifila il prolungamento locale del raccordo. L'operazione non autorizza il passaggio a una faccia arbitraria.

In `kernel/tests/test_blend_convex.cpp`, `BlendOpposedCusp` verifica il raggio e la posizione di contatto attesa sul piano per una cuspide esterna e una interna tra piano e cilindro R5. R2 supera lo spazio disponibile e deve fallire senza storia parziale. `BlendTwistedTerminalTrim` ripete i quattro casi falliti e controlla che i vertici restino tra i piani terminali. Descrizioni in `tools/generate_architecture.py`. Prove aggiuntive in Release su 40 loft a raggio costante e 8 a raggio variabile, tutti validi e tassellati.

I file in `docs/esempi` sono modificabili. Per vedere la zona interessata, disattivare temporaneamente l'ultima funzione Raggio e riattivarla. Le cuspidi si vedono bene in pianta, il loft sul lato ondulato fra i due piani terminali.

| Modello locale | Prova |
| --- | --- |
| [Punta esterna](esempi/Raggio-cuspide.prt) | Arco R5 e piano tangenti, R0,5 modificato a R0,2 e ripristinato |
| [Cava passante](esempi/Raggio-cuspide-interna.prt) | Cuspide interna, R0,5 modificato a R0,2 e ripristinato |
| [Punta a raggio variabile](esempi/Raggio-cuspide-variabile.prt) | Da 0,5 a 0,35 mm |
| [Loft simmetrico](esempi/Raggio-rifilo-R05.prt) | Due inversioni, R0,5 modificato a R0,4 e ripristinato |
| [Loft a raggio variabile](esempi/Raggio-rifilo-variabile.prt) | Due inversioni, da 0,2 a 0,4 mm |


### Otto rami con torsione alternata e calotte a dodici rami

**Origine del ripiegamento.** Sul loft di prova le tre sezioni sono a quota 0, 6 e 13 mm. Le sezioni intermedie sono ruotate di −0,2 e +0,2 radianti. Il loft termina a quota 20 mm. La rotazione relativa di 0,4 radianti supera la metà del passo fra vertici (π/8). Scegliere la partenza in base alla sola direzione dal baricentro collegava una punta a una rientranza. Il raccordo incontrava superfici già incrociate.

**Allineamento.** In `kernel/fk_loft.cpp` la funzione `compatibleStarts` riconosce le rotazioni cicliche che conservano la sequenza di svolte positive, negative e tangenti. Fra quelle ammissibili `alignStart` sceglie la direzione più vicina. Il confronto interessa profili piani chiusi con uguale numero di tratti e svolte di entrambi i segni. Se non c’è corrispondenza completa resta il criterio angolare. Le guide, le corrispondenze manuali e i versi invertiti esplicitamente conservano la precedenza. Non si alterano le sezioni, le quote o il valore del raggio.

**Modelli esistenti.** In `cad_document_io.cpp` la cache 25 fa rigenerare, sulle copie di lavoro con cache precedente, i loft automatici con almeno due profili da schizzi interi e i loro derivati. I check-in conservano la geometria storica. Una prova con un file salvato prima della correzione riproduceva l’errore sullo spigolo 1. Dopo la riapertura il loft si rigenera, il raccordo riesce e al salvataggio successivo entrambe le geometrie sono rilette dalla cache.

**Calotta.** In `kernel/fk_blend_surface.cpp` la proiezione della pezza polare richiede un Jacobiano positivo fuori dal polo. Dopo aver estratto il fattore u, si normalizzano i coefficienti di Bernstein di grado (4, 3d−2). Se alcuni coefficienti non sono positivi, si suddivide il dominio con de Casteljau alternando le direzioni. Tutte le sottoparti devono soddisfare la verifica. Un vertice con valore non positivo o l’esaurimento dei limiti (profondità 14 e 512 visite per pezza) interrompe il tentativo. Questo consente di trattare il caso a dodici rami con rotazioni ±0,24 radianti senza aumentare le tolleranze.

**Prove.** In `kernel/tests/test_blend_convex.cpp`, `BlendTwistedStarSolid` esercita i due versi di torsione, `BlendJunctionOpenMixed` controlla la lamina con calotta, punta R0 e legge variabile, `BlendTwelveBranchProjection` verifica la proiezione a dodici rami. `BlendOppositeNormals` impone la vecchia cucitura con corrispondenze manuali per controllare che il kernel rifiuti ancora un attraversamento effettivo senza pubblicare risultati parziali. La modifica non risolve automaticamente intersezioni arbitrarie di superfici importate o fissate dall’utente. Descrizioni aggiornate in `tools/generate_architecture.py`.

**Esempi locali** in `docs/esempi`. Aprire il modello e modificare l’ultima funzione Raggio. Disattivandola temporaneamente si vedono gli spigoli originali. I file sono privi di cache geometrica per consentire il ricalcolo completo.

| Configurazione | Solido | Lamina |
| --- | --- | --- |
| Otto rami, calotta R0,3 | [33 facce](esempi/Otto-rami-solido-calotta.prt) | [32 facce](esempi/Otto-rami-lamina-calotta.prt) |
| Otto rami, punta R0 | [17 facce](esempi/Otto-rami-solido-punta.prt) | [16 facce](esempi/Otto-rami-lamina-punta.prt) |
| Otto rami, raggio 0,2 / 0,3 / 0,25 mm | [33 facce](esempi/Otto-rami-solido-variabile.prt) | [32 facce](esempi/Otto-rami-lamina-variabile.prt) |
| Dodici rami, calotta R0,3 | [49 facce](esempi/Dodici-rami-solido-calotta.prt) | Prova nel kernel |

## 18 dicembre · Incroci selezionati in Raggio → Tra facce

Per superfici importate o disegnate, usa due lamine distinte dello stesso corpo. Con oggetti separati, usa prima **Cuci** con **Crea un solido** disattivato. In **Tra facce** clicca all'interno di ciascuna regione da mantenere. Le porzioni scartate si recuperano tornando prima del raccordo nella storia. Per facce già adiacenti resta il raccordo sul bordo comune.

[Pacchetto con 11 PRT, 6 STEP, schema e guida](esempi/Raggio-incroci.zip) · [Guida](esempi/Guida-incroci.txt) · [Punti di selezione](esempi/Punti-di-selezione.svg)

| Prova | Variante A | Variante B |
| --- | --- | --- |
| Schizzi obliqui, R1 | [Y positivo](esempi/Incrocio-schizzi-obliqui-A.prt) | [Y negativo](esempi/Incrocio-schizzi-obliqui-B.prt) |
| Spline importata, sezione retta, R1 | [A](esempi/Incrocio-STEP-spline-A.prt) | [B](esempi/Incrocio-STEP-spline-B.prt) |
| Spline importata, sezione curva, R1 | [A](esempi/Incrocio-STEP-curvo-A.prt) | [B](esempi/Incrocio-STEP-curvo-B.prt) |
| Tre tagli, R0,15 | [Lobo destro](esempi/Incrocio-STEP-triplo-A.prt) | [Lobo sinistro](esempi/Incrocio-STEP-triplo-B.prt) |
| Otto tagli, R0,15, [stato iniziale](esempi/Incrocio-STEP-otto-tagli-iniziale.prt) | [Centro](esempi/Incrocio-STEP-otto-tagli-A.prt) | [Accanto](esempi/Incrocio-STEP-otto-tagli-B.prt) |

Prima, cad_forge.cpp richiedeva un bordo comune. Per le lamine non adiacenti il nuovo fk_blend_crossing (kernel/CMakeLists.txt) usa splitSheet nelle due direzioni, proietta i clic e classifica i domini discendenti, cuce le porzioni e raccorda i bordi fra le facce scelte con blendSurfaceChains. Il percorso analitico dei volumi in due orientamenti lasciava soltanto le due facce rifilate. La genealogia composta collega la fascia a entrambe le facce. Le altre shell sono conservate. forgeCad2026_dialogs_fillet.cpp spiega i clic. In forgeCad2026_viewport_document.cpp il riuso basato solo sugli spigoli poteva conservare il lobo precedente con clic nuovi. Per Tra facce sulle lamine vale la chiave completa. Descrizioni aggiornate in tools/generate_architecture.py.

Limiti verificati in kernel/tests/test_blend_convex.cpp e su documenti ricostruiti senza cache. Il taglio deve separare entrambe le lamine e le due regioni devono avere un tratto comune. Clic sul taglio, regioni disgiunte o un raggio incompatibile vengono rifiutati nei casi provati. Restano aperti gli autoincroci della stessa shell, le sovrapposizioni e la riparazione automatica di loft forzati con topologia ambigua. Gli otto tagli sono separati, distinti dal caso con otto rami in un vertice.

Gli STEP sono campioni sintetici scritti e riletti con ForgeCAD. Riaperti i dieci risultati e variato R da 1 a 1,5 o da 0,15 a 0,10 mm e ritorno. Controllati B-rep e triangolazione, riaperto il modello iniziale e cambiato il lobo in entrambi i versi a R invariato tramite updateBody. Verificata anche la ricostruzione di Senza nome 2.prt.

Verifiche incroci nella build Release del 18 dicembre. Superati 145 casi distinti nei filtri del kernel e 15 prove applicative più 16 gruppi CTest del kernel, con sovrapposizioni fra le serie. Controllato l'archivio dopo il confezionamento.

## 18 dicembre · Transizione tra manico e bracci di Fionda

Il comando usato è **Funzioni → Superfici → Superficie di riempimento**. In **Scegli il contorno** percorrere l'arco del manico, il fianco esterno sinistro, l'arco del braccio sinistro, il tratto centrale della forcella, l'arco del braccio destro e il fianco destro. In **Scegli le facce** indicare le tre superfici curve e le tre facce dell'estrusione sottostante, poi impostare Tangenza (G1). Per il confronto misto selezionare Curvatura (G2) solo per i tre supporti degli archi. Il riempimento è una lamina modificabile separata.

Il piano medio proiettava i tre archi sui fianchi. Il calcolo si fermava anche senza vincoli. In kernel/fk_fill.cpp e fk_fill.h si prova un secondo dominio per contorni di almeno quattro tratti con vertici complanari, senza guide o controllo direzionale. Gli archi in piani ortogonali devono avanzare lungo la corda. Questa serve da coordinata parametrica. I bordi 3D restano quelli originali. Ai vertici la coppia delle tangenti determina il differenziale. L'energia di variazione della curvatura regolarizza il fit vettoriale. Restano attive le verifiche di sovrapposizione e del determinante interno. Aggiunto FillRaisedArches in kernel/tests/test_fill.cpp, prima respinto dalla proiezione media, e aggiornate le descrizioni in tools/generate_architecture.py.

Conservato l'originale in Documenti/Cad_Example. Create e riaperte due copie native senza cache, verificando B-rep, triangolazione e 257 punti per bordo. In Fionda-transizione-G1.prt lo scarto di bordo riportato è 0,0000091 mm, quello angolare campionato indipendentemente 0,0062°. In Fionda-transizione-mista.prt il rapporto indica 0,000012 mm, 0,048° e 0,081 mm⁻¹ di scarto di curvatura trasversale. Sono approssimazioni misurate. Le seconde forme dei supporti differiscono ai sei vertici. G2 su tutto il contorno viene rifiutata per ripiegamento e conserva la precedente G1. Provata la modifica da G1 a mista e ritorno. Superati 42 test dello strumento superfici e 30 casi del filtro Fill con sovrapposizioni. Anteprima ottenuta dalla triangolazione della copia G1.

### Fionda · Riduzione dell'avvallamento

Il solo vincolo G1 lascia libertà di forma interna. Provate dieci distribuzioni delle influenze con la Release già compilata. In Documenti/Cad_Example, Fionda-G1-profilo-dolce.prt usa influenza 1,80 sulle tre facce di Estrusione 10 e 1,00 sui tre archi, tutte G1. Salvata anche Fionda-confronto.png. Nessuna modifica al kernel o alle superfici di partenza in questa prova.

Riaperti il precedente G1 e la variante e verificati B-rep e triangolazione. Con vista ortografica da (−0,88, 0,36, 0,28), simile alla foto, la differenza di quota proiettata fra la sommità dell'arco del braccio e la sella interna passa da 1,638 a 0,264 mm. Calcolo sulla superficie tramite annullamento delle derivate della quota proiettata e verifica nel dominio rifilato. Curvatura del profilo apparente nel punto da 0,241 a 0,185 mm⁻¹. A 2,30 la depressione è minore ma la curvatura locale risale a 0,307 mm⁻¹. La nuova variante riporta 0,0061° di scarto di tangenza e 0,0000092 mm sul bordo. Le viste delle due schermate dell'utente non sono allineate e manca la geometria del secondo modello.

## 18 dicembre · Lembi ripiegati e giunzioni a T

Estensione del comando **Raggio → Tra facce**. In precedenza entrambi i supporti dovevano essere separati dal taglio e appartenere a due gusci distinti. Ora si possono indicare anche due facce non adiacenti della stessa lamina che si attraversano, oppure il lembo di una T che termina esattamente sul supporto da rifilare.

[Otto PRT, quattro STEP, schema e guida](esempi/Raggio-lembi.zip) · [Punti di selezione](esempi/Raggio-lembi.png) · [Guida](esempi/Guida-lembi.txt)

- [Ripiegamento su B-spline, partenza](esempi/Ripiegamento-spline-incrocio-iniziale.prt) e [raccordo](esempi/Ripiegamento-spline-incrocio.prt). Selezionare le zone ancora collegate ai due fianchi.
- [T da schizzi, partenza](esempi/Giunto-T-destra-iniziale.prt), [lato destro](esempi/Giunto-T-destra.prt) e [lato sinistro](esempi/Giunto-T-sinistra.prt). Cambia solo il punto sulla traversa.
- [Lembi piani passanti](esempi/Ripiegamento-piano-incrocio.prt), [T piana](esempi/Ripiegamento-piano-T.prt) e [T su B-spline](esempi/Ripiegamento-spline-T.prt).

In kernel/fk_blend_crossing.cpp e .h per la stessa lamina si isolano le due facce con genealogia, si rifilano le regioni indicate e si ricuciono le facce intermedie. Si controllano connessione e molteplicità dei bordi fra coppie di facce di origine prima del raccordo. Nella T il lembo già delimitato resta integro prima dell'arrotondamento. La classificazione sul bordo comune distingue il lato rifilato da quello già delimitato. Almeno una delle due facce deve dividersi. Se esiste già un bordo condiviso rimane il comportamento precedente. Non si risolvono autointersezioni interne a una singola faccia, sovrapposizioni estese o casi che richiedono la rimozione di facce intermedie.

Nuove prove in kernel/tests/test_blend_convex.cpp e descrizioni in tools/generate_architecture.py. Riaperti gli otto file senza cache, variati i sei risultati da R1 a R1,5 e ritorno. Controllati B-rep e triangolazione, cambio lato della T e rifiuto della scelta che scollega i fianchi con mantenimento dello stato precedente. Riaperti gli undici PRT degli incroci precedenti e Senza nome 2.prt.

Build Release completata. Superati 147 casi distinti nei filtri del kernel, 15 test applicativi e 16 gruppi CTest del kernel (serie in parte sovrapposte). Verificati archivio e mappa delle chiamate.

## 18 dicembre · Autoincrocio di una faccia e ricostruzione delle fasce

In **Raggio → Tra facce**, su una singola lamina estrusa da una spline piana aperta che si attraversa una volta, scegliere i due rami esterni. Il cappio interno viene scartato. In presenza di fasce rettangolari complanari allineate nello stesso guscio scegliere un lato della fascia e la faccia trasversale. Le fasce sovrapposte vengono unite sul dominio coperto. Una cucitura interna senza sovrapposizione resta se il raccordo diretto riesce.

[Pacchetto con 8 PRT e 9 STEP](esempi/Raggio-autoincroci.zip) · [Punti di selezione](esempi/Raggio-autoincroci.png) · [Guida](esempi/Guida-autoincroci.txt)

| Caso | Prima | Dopo |
| --- | --- | --- |
| Un solo incrocio della spline | [Partenza](esempi/Autoincrocio-spline-iniziale.prt) | [R1](esempi/Autoincrocio-spline.prt) |
| Sovrapposizione di 6 mm | [Partenza](esempi/Fasce-sovrapposte-iniziale.prt) | [R3](esempi/Fasce-sovrapposte.prt) |
| Cucitura a 1 mm dal taglio | [Partenza](esempi/Raggio-oltre-cucitura-iniziale.prt) | [R3](esempi/Raggio-oltre-cucitura.prt) |
| Tre fasce inclinate, centrale invertita | [Partenza](esempi/Fasce-inclinate-iniziale.prt) | [R8](esempi/Fasce-inclinate.prt) |

Prima cad_forge.cpp rifiutava sempre una coppia di riferimenti alla stessa faccia. Ora inoltra i due punti sulle lamine. forgeCad2026_dialogs_fillet.cpp indica i rami esterni. In kernel/fk_blend_crossing.cpp e .h si separano i tratti di Bézier in intervalli monotoni, si intersecano in 2D e si isolano i rami mediante inserimento di nodi. Il caso singolo richiede un supporto di estrusione a profilo planare con dominio rettangolare completo, quattro bordi parametrici rettilinei e un incrocio trasversale interno. Due clic sullo stesso ramo o sul cappio non definiscono la transizione.

La ricostruzione verifica i contorni rettangolari, le estensioni lungo l'asse dell'intersezione dei due piani e la continuità degli intervalli trasversali. La genealogia della fascia comprende le facce di origine. Si controllano i collegamenti residui prima di raccordare. Restano aperti cappi multipli, sovrapposizioni di forme libere, rifili con fori e ricostruzioni fra supporti non complanari. Due superfici coincidenti da sole non definiscono un raggio positivo.

Aggiunti BlendCrossingSingleFace e BlendCrossingRebuiltStrips in kernel/tests/test_blend_convex.cpp, aggiornate le descrizioni in tools/generate_architecture.py. STEP sintetici creati e riletti con ForgeCAD, PRT riaperti senza cache. Verificati B-rep, triangolazione, inversione dei clic e modifica del raggio a 0,5 e al 125% del valore iniziale con ritorno. Nella prova con cucitura il risultato ha sei facce a R0,5 e cinque a R3. Provate tre scale e due orientamenti della fascia centrale nel caso inclinato. Riaperti anche i 19 esempi di incroci e lembi e Senza nome 2.prt.

Release ricompilata. Superati 149 casi distinti nei filtri del kernel, 15 test applicativi e 16 gruppi di regressione CTest del kernel, con serie in parte sovrapposte. Verificati mappa, archivio e git diff --check.

### 18 dicembre · Cappi separati e fasce NURBS

In **Raggio → Tra facce**, su una sola lamina estrusa da spline piana aperta selezionare il ramo prima del primo incrocio e quello dopo l'ultimo. Con questi due clic si eliminano tutti i cappi separati. Il pannello lo indica nel suggerimento. Sulle fasce curve si selezionano la faccia da conservare e la trasversale. Il file iniziale contiene già la cucitura.

[Guida grafica](esempi/Raggio-cappi-nurbs.png) · [Punti di selezione](esempi/Guida-cappi-nurbs.txt) · [Archivio con STEP e PRT](esempi/Raggio-cappi-nurbs.zip)

| Caso | Iniziale | Modificabile |
|---|---|---|
| Due cappi | [PRT](esempi/Due-cappi-iniziale.prt) | [R1](esempi/Due-cappi.prt) |
| Otto cappi | [PRT](esempi/Otto-cappi-iniziale.prt) | [R1](esempi/Otto-cappi.prt) |
| Fasce sovrapposte su una B-spline a doppia curvatura | [PRT](esempi/Fasce-NURBS-sovrapposte-iniziale.prt) | [R2](esempi/Fasce-NURBS-sovrapposte.prt) |
| Cucitura a 1 mm dal piano trasversale | [PRT](esempi/Cucitura-curva-iniziale.prt) | [R2](esempi/Cucitura-curva.prt) |
| Due patch distinte tangenti | [PRT](esempi/Patch-distinte-G1-iniziale.prt) | [R2](esempi/Patch-distinte-G1.prt) |

In kernel/fk_blend_crossing.cpp, profileCrossings ordina le coppie di parametri degli incroci trasversali e rifiuta intervalli annidati o intrecciati. Il taglio per inserimento di nodi conserva i tratti intermedi. Il raccordo agisce su tutte le giunzioni insieme, con una faccia di raccordo per ogni cappio. La ricerca ha un limite di 256 tratti monotoni. Le superfici libere generiche con autointersezioni interne restano aperte.

Per le NURBS non periodiche, curvedStrip riconosce rettangoli UV sul medesimo supporto con unione rettangolare. Per due patch intere con basi distinte usa joinTangentNurbs, controllando il bordo condiviso e il verso delle normali. In assenza di sovrapposizione prova prima a mantenere la suddivisione. La ricostruzione conserva la provenienza delle facce e verifica le adiacenze esterne. Rimangono esclusi i contorni a gradino, le sovrapposizioni con parametrizzazioni arbitrarie e le discontinuità angolari.

Il caso a otto cappi mostrava una retta nella vista iniziale perché i quarti dell'intervallo cadevano su nodi allineati. In kernel/fk_tessellate.cpp si verifica anche la freccia a metà delle campate attraversate prima di accettare la corda. In kernel/tests/test_blend_convex.cpp, BlendCrossingMultipleLoops verifica anche la presenza delle estremità visibili di ciascun cappio e BlendCrossingCurvedStrips copre i tre casi curvi. Aggiornata la mappa delle chiamate.

Prova supplementare con 3, 5, 7, 9, 12, 16 e 20 cappi a R1. Un solo profilo a 20 cappi produce 41 facce senza errori B-rep o di triangolazione. Verificati anche l'ordine opposto di selezione sulla sovrapposizione e i rifiuti di una fascia a gradino e del raggio eccessivo R30.

Release ricompilata. Passati 188 test distinti nei filtri del kernel e 15 suite applicative più 16 suite kernel in CTest, con copertura parzialmente sovrapposta. Riaperti i dieci nuovi PRT e 27 precedenti. Modifiche R1 → R1,25 → R1 e R2 → R2,5 → R2 verificate dopo la riapertura senza cache, con controllo B-rep e triangolazione. Verificati archivio, mappa e git diff --check.

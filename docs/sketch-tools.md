# Strumenti e riferimenti dello schizzo

## Dividi in parti uguali

1. Apri uno schizzo e scegli **Schizzo → Modifica entità → Dividi in parti uguali**.
   Nella barra dello schizzo trovi lo stesso comando accanto a **Spezza**.
2. Clicca su un segmento, un cerchio, un arco, una spline o una NURBS dello schizzo.
   Puoi anche selezionare la curva prima di aprire il comando.
3. Imposta **Numero di parti** da 2 a 1000. Il pannello mostra la lunghezza di
   ogni tratto e i punti arancioni indicano i tagli. Premi **Conferma**.

Per cambiare la quantità, fai clic destro sulla curva e scegli **Modifica divisione**.
Puoi anche selezionarla e riaprire **Dividi in parti uguali**. Il pannello ripropone
il numero salvato per quella curva. Puoi annullare una modifica con **Ctrl+Z**.

Per esempio, un segmento di 60 mm diviso in 4 parti produce tratti da 15 mm.
Portando la quota a 80 mm ottieni 4 tratti da 20 mm. Cambiando il numero a 5
ottieni 5 tratti da 16 mm.

La sorgente conserva quote, vincoli e controlli. Modifica la curva come prima,
anche trascinando le maniglie della spline o cambiando i pesi della NURBS.
I tagli si aggiornano per lunghezza lungo la curva. Sul cerchio il primo taglio
segue il punto che definisce il raggio. Solo i tratti risultanti entrano nel profilo,
salvo il caso di geometria di costruzione. Una divisione si seleziona e si elimina
come gruppo nello schizzo.

Il legame viene salvato dal formato 106. Le divisioni già salvate come pezzi
indipendenti dalle versioni precedenti non contengono la sorgente originale.
I riferimenti esterni associativi si modificano alla sorgente. Se i tratti sono
troppo piccoli per la precisione dello schizzo, riduci il numero di parti.

## Spline ponte in Schizzo 3D

In **Nuovo schizzo 3D** o **Modifica schizzo 3D**, premi
**Spline ponte**. Per ogni estremo ci sono quattro modi di selezione.

- **Bordo → vertice vicino**. Clicca sul bordo. Il ponte si attacca
  al suo vertice più vicino al clic e usa quel bordo per la tangenza.
- **Vertice → bordo tangente**. Clicca prima sul vertice, poi lungo
  uno dei bordi che vi terminano. Il vertice resta evidenziato
  durante la scelta del bordo.
- **Punto sul bordo**. Clicca lungo il tratto per un attacco
  interno. **Posizione sul tratto** indica la percentuale del
  dominio parametrico. Lo snap aggancia un estremo vicino.
- **Nodo**. Aggancia la posizione di un punto già esistente.

Il bordo di riferimento è evidenziato in giallo con contorno scuro
durante la scelta e resta marcato nel pannello del ponte.

Per ogni estremo su una curva puoi impostare **Tangenza** e
**Continuità di curvatura (C2)**. C2 comprende la tangenza e conserva
i primi due jet dopo una riparametrizzazione affine locale.
Con **Inverti tangente** cambi il verso della connessione. Trascina
la freccia azzurra per l’inizio o quella ambra per la fine.
L’influenza misura la lunghezza della maniglia rispetto alla
distanza tra gli estremi. Puoi anche modificarla nel pannello.

La spline è una Bézier quintica esatta. Le sorgenti esterne e le
curve locali precedenti restano associate allo schizzo e vengono
rilette a ogni rigenerazione. Il formato .prt 79 salva gli
estremi, la continuità e le maniglie, anche senza cache geometrica.
Riapri lo schizzo e scegli **Spline ponte** nell’elenco delle entità
per ritoccare un ponte già creato.

Su Linux Release sono verificati lo snap su segmento e nodo, il
parametro esatto di uno spigolo, le derivate C2, il trascinamento
con Undo/Redo, la rigenerazione dai riferimenti e il salvataggio
senza cache. Su Wayland/OpenGL l’anteprima e i due punti di presa
sono presenti nel framebuffer. Il controllo preesistente di
inquadratura delle curve 3D fallisce anche con il runner precedente.

La prova dei bordi incidenti fissa il vertice anche quando il clic
successivo è più vicino all'altro estremo. Un bordo estraneo, anche
se appartiene a un corpo coincidente, viene scartato. Sono verificati
entrambi i flussi nel pannello, il posizionamento interno e il
trascinamento con Undo/Redo. Su Wayland/OpenGL sono visibili le
frecce e i bordi gialli sui corpi azzurri.

In una copia di `Ciotola.prt`, il selettore acquisiva lo spigolo
`B3:E1` ma il riferimento veniva poi risolto come `E2` o `E3`.
I quattro bordi della lamina condividono lo stesso nome topologico.
Per un segmento visualizzato con due punti, il vecchio riferimento
conservava uno dei vertici condivisi. Il selettore comune conserva
ora un punto interno sulla curva esatta. Il cursore continua a
determinare l'attacco e l’eventuale snap del ponte. Verificati due
clic su `B3:E1` in **Punto sul bordo**, **Bordo → vertice vicino**,
come guida e come sezione di Loft. Il file originale è rimasto
identico per hash. Superati i runner mirati per Schizzo 3D,
Loft da bordi, corrispondenze Loft, Sweep ed Estrazione curva.

## Polilinea, cerchio e arco per tre punti

**Polilinea** sostituisce **Linea** in menu, ribbon e toolbar: ogni clic dopo il primo
aggiunge un segmento collegato e prosegue dal suo estremo. Esc termina il disegno;
resta disponibile la linea di costruzione. I vecchi comandi personalizzati Linea
attivano la Polilinea. I valori dei tipi nei documenti esistenti non cambiano.

**Cerchio per tre punti**, accanto al cerchio da centro e raggio, usa tre punti
distinti sulla circonferenza. Dopo il secondo punto mostra l'anteprima; se il terzo
e' allineato ai primi due, resta in attesa di un punto valido. Il risultato e' un
cerchio analitico ordinario, quotabile ed estrudibile; Undo/Redo agiscono sull'intero
cerchio. Il centro calcolato non riceve vincoli automatici.

L'anteprima di **Arco per tre punti** non mostra il segmento di raggio ne' la misura R;
restano angolo e lunghezza dell'arco. Le quote di raggio aggiunte esplicitamente
alle geometrie restano disponibili.


I comandi **Asola** e **Punto** si trovano in **Schizzo → Strumento geometrico**,
nella scheda Schizzo della ribbon e nella toolbar di disegno.

## Ellisse per estremi

In **Schizzo → Strumento geometrico → Ellisse per estremi**, scegli i due estremi
opposti del primo asse, poi un estremo del secondo asse. Il terzo clic viene
proiettato sulla perpendicolare passante per il punto medio del primo asse;
il quarto estremo si ricava per simmetria. L’anteprima mostra assi e quattro punti.
Il comando resta attivo per disegnare altre ellissi; **Esc** annulla la costruzione
in corso.

I quattro estremi sono punti effettivi dello schizzo: con **Quota** puoi scegliere
un estremo e un riferimento per assegnare distanze, comprese le coordinate X/Y.
In **Selezione**, usa **Ctrl + clic** sugli estremi e il pannello **Vincoli** per
coincidenze, allineamenti e Fisso. Il doppio clic sulla curva attiva Quota.
Il centro deriva dai punti opposti e si aggiorna con quote, vincoli e trascinamenti.
Le coppie conservano lo stesso punto medio e gli assi restano perpendicolari;
queste relazioni lasciano cinque gradi di libertà all’ellisse libera.

La modalità **Ellisse** dal centro rimane disponibile. La nuova definizione e i
riferimenti ai quattro estremi sono conservati nei documenti nativi dal formato 70;
i documenti precedenti restano leggibili. Taglia/Spezza usano la conica esatta e
rappresentano gli archi risultanti come NURBS razionali.

## Asola rettilinea

1. Scegli il centro della prima estremità.
2. Scegli il centro della seconda: la loro distanza definisce l'interasse e la direzione.
3. Sposta il cursore lateralmente e clicca per scegliere la larghezza.

La larghezza è due volte la distanza perpendicolare del terzo punto dalla
retta dei centri; la lunghezza totale è interasse più larghezza. L'anteprima
mostra queste misure. Centri coincidenti e larghezza nulla non creano entità.
Esc annulla l'asola in corso.

La conferma crea due segmenti e due semicirconferenze esatte, con coincidenze,
tangenze e raggi uguali. Un solo Undo annulla tutta l'asola. La forma può
essere ruotata liberamente, usata come profilo di estrusione e modificata con
gli strumenti di quota e vincolo già presenti: una quota di raggio su un arco
regola metà della larghezza; i centri degli archi permettono di quotare
l'interasse. Le entità restano modificabili singolarmente.

## Aree racchiuse

In Selezione un clic dentro un contorno chiuso, anche formato da tratti che si
incrociano, ne sceglie l'area per l'estrusione o la rivoluzione. Lo stesso
schizzo può così servire a più funzioni. [Guida](aree-schizzo.md).

## Punto autonomo

Ogni clic inserisce un punto nel piano dello schizzo, usando gli snap correnti.
Selezione permette di trascinarlo; i comandi di quota e vincolo agiscono sul
punto, anche rispetto all'origine o ad altre entità. Un punto libero ha due
gradi di libertà. Il punto viene mostrato come una piccola croce e non
partecipa ai contorni né alle estrusioni.

Il formato `.prt` 52 conserva i punti autonomi. I formati precedenti restano
leggibili; le versioni dell'app che leggono al massimo il formato 51
rifiutano i nuovi file, evitando di perdere i punti. L'asola è salvata come
segmenti e archi ordinari, senza un nuovo tipo di profilo nel kernel.


## Dare la prima misura a uno schizzo

Disegna il profilo a proporzione libera, attiva **Quota**, scegli il lato e
inserisci la misura reale. Un rettangolo abbozzato di 4 × 2 mm diventa
40 × 20 mm se assegni 40 mm al lato lungo. Puoi iniziare anche da una distanza
orizzontale o verticale, da un raggio o da un diametro. Il pannello **Vincoli**
chiede il valore quando aggiungi la prima quota lineare.

La scala si applica anche alla geometria di costruzione. Gli angoli si
conservano e un singolo punto fisso può fare da centro. Con la base agganciata
alla traccia di un piano passante per l’origine, gli estremi scorrono sulla
traccia e tutto il profilo cambia scala. I riferimenti proiettati conservano
la posizione originale. Se gli agganci impediscono la scala uniforme o ci
sono già misure imposte, interviene il risolutore ordinario. Le quote successive e le modifiche a quote già
inserite seguono i vincoli del profilo. **Annulla** ripristina in un solo
passaggio sia la geometria sia le quote precedenti.

## Quote della geometria di costruzione

Per quotare la lunghezza di una linea di costruzione, attivare **Quota**,
cliccare sul tratto e poi nel vuoto per posizionare la quota. Restano
possibili le quote fra i due estremi e gli orientamenti orizzontale,
verticale o allineato. Una linea coincidente con un piano standard o un
asse, anche passante per l'origine, mantiene la precedenza sui riferimenti
automatici nascosti. Le geometrie convertite associative si modificano
invece dalla sorgente; possono essere riferimenti per le quote delle
entità locali.


## Normali dei piani

La freccia **N** mostra la normale durante la creazione o modifica del piano.
**Visualizza → Normali dei piani al passaggio del mouse** abilita o disabilita
la freccia in hover sui piani esistenti. La scelta viene ricordata; la normale
nell'anteprima di definizione resta disponibile anche con l'opzione disattivata.


## Riferimenti associativi al modello

Durante il disegno gli snap possono usare direttamente estremi, vertici, punti
medi, centri, quadranti e punti sulle curve delle parti e degli schizzi visibili
che precedono lo schizzo attivo nella storia. Sono disponibili anche le
inferenze di parallelo e perpendicolare ai bordi esterni. Non occorre avviare
Converti prima di disegnare: il collegamento si crea alla conferma del punto.
Il passaggio del mouse e la semplice selezione non modificano il documento. I riferimenti scelti restano temporanei finché non sono usati da geometria o vincoli confermati; Escape e annullamento non aggiungono Undo. Quando viene eliminato l’ultimo utilizzo, la cache automatica viene rimossa. Le conversioni esplicite e i riferimenti usati da altre funzioni vengono conservati.

I corpi aggiuntivi di una ripetizione sono disponibili se la
ripetizione precede lo schizzo. La verifica dell’ordine usa la riga
della funzione, mentre il collegamento conserva il corpo effettivo e
lo spigolo selezionato. In una copia di `Ciotola.prt`, **Schizzo 4**
rifiutava `B8:E2` con un falso errore di dipendenza circolare, perché
**Ripetizione 8 — corpo 2** condivide la riga di **Ripetizione 8**.
Ora la proiezione associativa si crea e mantiene `B8:E2` dopo la
riapertura con e senza cache dei corpi.

Per una quota scegli il punto o il bordo esterno con lo strumento **Quota**,
insieme all'entità dello schizzo da quotare, quindi posiziona la quota. Per
coincidenza, tangenza, parallelismo e gli altri vincoli, seleziona le entità
normalmente; **Ctrl + clic** sceglie un punto. Piani e assi visibili sono
riferimenti utilizzabili anche dall'albero. L'origine del modello viene
proiettata correttamente anche su schizzi con sistema locale traslato.

I suggerimenti associativi compaiono soltanto durante un comando attivo:
Polilinea, Spline, Cerchio e gli altri strumenti mostrano la sorgente dello
snap; **Quota** mostra la proiezione del bordo o la sezione della faccia con
il piano dello schizzo. In **Selezione** il solo passaggio del mouse non
propone né evidenzia riferimenti associativi. Se hai già scelto un punto o un elemento
locale, elenca i vincoli compatibili. Il clic mantiene la selezione locale e
sceglie un solo riferimento; applica poi il vincolo dal pannello **Vincoli**.
**Ctrl + clic** permette anche di scegliere il centro di un cerchio. Le entità
locali visibili hanno priorità quando sono sovrapposte alla geometria esterna.
Per regolare una spline in **Selezione**, trascina la punta della freccia
viola anche quando si trova sopra un bordo o una faccia. Per scegliere il
riferimento sottostante, fai clic sul bordo o sulla faccia lontano dalla punta.
Il riferimento scelto viene evidenziato; il passaggio del mouse non crea
vincoli. Se la faccia non produce una sezione utilizzabile, il badge ne indica
la ragione. La scelta esplicita è disponibile anche con gli snap disattivati.

Sulle parti raggiate puoi usare anche il **contorno apparente**: il bordo estremo
visibile della superficie curva, anche dove non esiste uno spigolo reale. Si
proietta sul piano dello schizzo lungo la normale del piano, anche quando
il piano è esterno al corpo. Non richiede un'intersezione tra piano e faccia.
In Polilinea e negli altri comandi di disegno passa sul bordo estremo per
agganciarlo; in **Quota** scegli l'entità locale e il contorno proiettato.
Il badge riporta **Contorno apparente della faccia F… di …**, con la sorgente.
Il collegamento segue le variazioni della faccia, compreso il raggio, e usa
un solo riferimento per la stessa faccia e lo stesso ramo. Il formato `.prt`
**69** conserva questa distinzione; le versioni precedenti restano leggibili.
Sono supportati cilindri, coni e sfere. In vista laterale si possono agganciare
anche i meridiani dei tori e delle superfici di rivoluzione con profilo in un
piano passante per l'asse, comprese le spline. I contorni apparenti di
superfici libere generiche e le viste oblique di questi meridiani restano esclusi.

Con lo snap geometrico attivo, durante **Polilinea**, **Spline** o **Arco per
tre punti** il tratto agganciato si illumina e un anello indica il punto di
aggancio. Fai clic senza Ctrl. Alla conferma lo schizzo vincola gli estremi
e i punti della spline al riferimento. Il terzo clic dell'arco ne determina
la curvatura. In **Selezione** le maniglie della spline mantengono la priorità.

Gli attraversamenti degli spigoli con il piano dello schizzo forniscono punti
**Pierce** esatti. Resta disponibile **Pierce su superficie** per vincolare un
punto alla sezione di una faccia. **Converti** e **Sezione** conservano ora
il collegamento rispettivamente alla geometria scelta e al corpo sezionato.

I riferimenti usati restano interni: non aggiungono tratti, curve o punti
ausiliari visibili nello schizzo, anche quando riguardano piani, assi e origine.
La geometria originale resta visibile secondo le sue impostazioni. I riferimenti
seguono le modifiche della sorgente e del piano dello schizzo, rimangono costanti
per il risolutore e conservano quote e vincoli locali, senza un vincolo **Fisso**.
La costruzione disegnata dall'utente e le geometrie ottenute con **Converti
spigoli e curve** e **Sezione** restano visibili, anche con l'opzione **Di
costruzione** attiva, mentre lo schizzo è in modifica. Fuori dalla modifica puoi mostrarla o nasconderla con **Visualizza → Mostra linee di costruzione**.
La scelta viene ricordata tra le sessioni e riguarda gli schizzi già visibili. Con l'opzione spenta
la costruzione è esclusa anche da selezione e inquadratura; durante la modifica resta visibile.
Le cache associative automatiche rimangono nascoste. Il comando cambia soltanto la visualizzazione,
senza modificare geometria, vincoli, Undo o il documento salvato. La costruzione non fa parte delle sezioni loft: selezionando lo schizzo intero viene usato soltanto il profilo. La visibilità delle conversioni è distinta dai riferimenti
automatici ed è salvata nel formato nativo 60. Si modificano dalla sorgente;
salvataggio, riapertura e Undo/Redo conservano collegamento e visibilità.
Per recuperare una conversione di costruzione nascosta salvata nei formati
57–59, selezionare nuovamente la stessa sorgente con **Converti**: il riferimento
esistente torna visibile senza duplicare la geometria o perdere i vincoli. Un vertice coincidente inizialmente con l'origine
segue la scelta del badge: con snap Origine attivo usa soltanto l'origine locale;
con Origine disattivato conserva il collegamento alla parte.

Il badge indica la sorgente e il ruolo del riferimento (per esempio centro,
quadrante o punto medio), con nome della funzione/schizzo e identificatore
dell'entita'. Alla conferma si assegna un solo aggancio al punto mostrato:
l'origine locale ha precedenza su centri ed estremi sovrapposti. Per scegliere
esplicitamente una sorgente sovrapposta all'origine si puo' disattivare lo snap
Origine. Uno snap **Intersezione** conserva invece le due curve necessarie.

Se una sorgente viene eliminata o diventa irrisolvibile, l'errore elenca il nome
conservato della sorgente e i numeri/tipi dei vincoli coinvolti. La storyboard
segnala lo schizzo e mostra il dettaglio nel suggerimento; nel pannello Vincoli
le voci interessate sono segnate **ROTTO**, distinguibili da quelle sane. Si
possono selezionare ed eliminare soltanto quei vincoli per ricrearli. Il formato
`.prt` **68** conserva i nomi anche dopo salvataggio e riapertura; legge i
formati precedenti. Per riferimenti gia' eliminati in file precedenti senza
nome conservato, resta disponibile l'identita' persistente della sorgente.

Un riferimento deve precedere lo schizzo nella storia. La cancellazione
della sorgente, una sorgente non disponibile o un cambio di topologia che
non permette di conservare le entità vincolate producono un errore esplicito
e impediscono di rigenerare le lavorazioni dipendenti usando una copia vecchia.
Il grafo della storia mostra anche le dipendenze dei riferimenti associativi.

Il formato `.prt` 57 conserva sorgenti persistenti e cache geometriche; i
formati precedenti restano leggibili. Le vecchie copie già salvate con
**Fisso** non contengono la loro sorgente: per renderle associative occorre
ricrearle scegliendo nuovamente la geometria nel modello.

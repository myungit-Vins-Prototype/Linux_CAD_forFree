# Sformo con cambi di topologia

## Svuota, collasso parziale del raccordo triangolare

[Il caso 3285 e le prove a cavallo delle soglie](svuota-3285.md)
del 29 dicembre coprono le due direzioni di variazione del raggio.
Rimangono limiti alla coincidenza esatta con i raggi estremi.

## Parallela triangolare di Svuota, seme 3449

[Costruzione e prove](svuota-3449.md) del 29 dicembre. La parallela
usa la guida esterna e riduce i raggi delle sfere. La verifica del
piano al piede copre anche la retta parametrica ottenuta per inversione.
I rifiuti interni alla fascia di collasso sono stati risolti con il 3285.

## Riferimento dei 140 svuotamenti con raggi diversi

[Metodo e verifica per seme](volumi-140.md) del 29 dicembre. Controllati
prima e dopo Svuota tutti i 140 successi prima senza riferimento.
La verifica delle normali ha individuato due difetti di tangenza,
corretti anticipando la costruzione esatta dei canali.

## Raccordi rientranti del 29 dicembre

### Raggio dopo il raccordo superiore

Sul riferimento c7c11bc la L 60×60 con bracci da 20 e altezza 22
dava 31 volumi errati in 36 tentativi. Il problema si manifestava
anche con un solo contorno per faccia. Il punto medio della pezza
poteva trovarsi già oltre il piano di arresto. Usarlo per orientare
la ricerca faceva prendere la seconda intersezione. Senza sformo,
il percorso analitico per archi aggiungeva invece una cresta.

| Prova sulla L | Costruiti | Rifiutati |
| --- | ---: | ---: |
| A, prima uscita del contatto | 36 | 0 |
| B necessario nella matrice ordinaria | 0 | 0 |
| B imposto in una controprova separata | 36 | 0 |

In A si orienta il piano con la normale uscente della faccia di
arresto, si cerca il passaggio da dentro a fuori sul tratto reale
e si raffina sulla pezza definitiva a partire dai contatti della
palla. Il rifilo segue le sezioni fino alla cucitura tangente.
La finestra della curva del bordo è distinta dall'intervallo
del moto della palla. Anche gli archi rientranti fra piano e
cilindro con questa disposizione passano per il raccordo locale.

B interviene se la costruzione diretta fallisce, compreso il
controllo del contorno. Un prisma locale prolunga il piano della
parete. La guida si identifica dalla coppia di facce progenitrici.
Dopo la propagazione il taglio ripristina la quota del piano e
si compongono le storie delle operazioni. La zona di taglio deve
essere libera sul corpo di ingresso. Appoggi ambigui e ostacoli
possono impedire questo recupero.

Il test in memoria usa gli angoli 0, 0,5, 1, 3, −1 e −3 gradi,
R0 di 1 e 3 e R di 1, 2 e 4 mm. Ripete la costruzione su un
ingresso ruotato e riletto e rilegge l'uscita. Controlla quota
massima 22, spigoli tangenti ai due appoggi, validità, volume
entro 0,0005 mm³ e volume della triangolazione entro 4×10⁻⁵
relativo con freccia 0,005 mm. La mesh serve solo al confronto.
In B forzato le 36 uscite passano il controllo completo
e hanno un’origine dichiarata per ogni faccia.

Il volume indipendente somma l'integrale delle aree della L, la
sottrazione del segmento circolare superiore e il materiale
aggiunto. Per quest'ultimo si integra il flusso del campo
`(x−20+z tan(a), 0, 0)`, a divergenza unitaria. Sulle pareti di
partenza e sui piani di chiusura il flusso è nullo. Si parametrizza
il raccordo con i centri della palla e le normali interpolate fra
i due appoggi, limitando la quota a 22. Con 16 e 64 suddivisioni
l'integrazione concorda entro 10⁻⁹ mm³ nei casi provati.
A −3°, R0 3 e R 4, la quadratura iniziale di prol2 riportava
47073,52247 e anche B se ne discostava di 0,00051. Il flusso dà
47073,522977137 e il kernel 47073,522977148 mm³. Le soglie di
accettazione restano invariate.

La sonda U con il raccordo superiore prima dello sformo passa 32 casi su 32.
Ulteriori confronti A/B su braccio lungo, U dal lato opposto,
due angoli obliqui, piano superiore inclinato e pareti con sformi
diversi. I test ripetono questi sei casi in seconda posa. Il
controllo opzionale dei contorni confronta anche tratti distinti
dello stesso loop. Per i tratti incidenti distingue il vertice
e le tangenze da un nuovo attraversamento con il cambio di lato.
Sui vecchi corpi con un solo loop ricava le tracce UV mancanti
temporaneamente. Rimane escluso il caso di un cappio interamente
interno a una sola curva di bordo.

### Sformo con anello superiore

La modalità **Conico** recupera gli appoggi tramite adiacenza e
ricostruisce i raccordi longitudinali prima di sformarli. Poi
riapplica il bordo trasversale. **Raggio costante** sforma prima
i supporti e ripristina poi i raggi verticali e trasversali in
quest'ordine. Per la L, Rv 5, Rt 3 e +1°, i volumi sono
42162,7259 e 42111,4777 mm³ rispettivamente.

Sui 151 semi rifiutati di stampati, inclusi 78 con risalto, il
conico riesce in 144 casi in entrambe le pose. Il volume è
verificato integrando `A − P d + π d²` per l'arretramento della
sezione alla quota z, con la correzione per l'eventuale risalto.
Lo scarto massimo misurato è inferiore a 3,3×10⁻¹⁰ mm³.

Per il piano superiore a quota H e neutro a zero, il raggio
del percorso dei centri al vertice convesso è
`Rv − (H−Rt) tan(a) − Rt/cos(a)`. Nei semi 700029, 700040,
700245, 700362, 700420, 700435 e 700557 è negativo. Il rifiuto
riguarda la continuazione conica regolare con gli stessi appoggi.
Non esclude una soluzione con cambio di topologia. Il messaggio
propone di ridurre Rt o scegliere esplicitamente Raggio costante.
Questa seconda opzione riesce nei sette casi in entrambe le pose.

Con Rv e Rt pari a 3 e +1° vale lo stesso limite conico. La
controprova con sformo iniziale e un solo spigolo superiore selezionato
dà 42721,9335 mm³ perché il raccordo si ferma sul cilindro obliquo.
Restano cinque lati superiori vivi. Per ricostruire **l'intero
anello** a raggio costante, le sfere ai vertici sono costruite insieme
ai tre spigoli incidenti sui piani già sformati. Si ottengono
42403,5783156 mm³. La costruzione indipendente che raccorda per
primo il solo verticale rientrante e poi gli spigoli rimanenti dà
lo stesso volume. I test contano anche i lati rimasti vivi.

Un anello con mitre fra lati privi di raccordo verticale non è una
catena tangente unica. Nel seme 677 della serie rb una ricostruzione
parziale passava i controlli del corpo. La verifica di incidenza dei
raccordi verticali e delle coppie di appoggi impedisce di perdere
silenziosamente tratti della cintura. Rimane il rifiuto iniziale.

Con Rv 3 e Rt 4
la selezione iniziale aveva prodotto un solo cilindro superiore,
senza cintura completa. La ricostruzione in ordine decrescente
dei raggi invertiva l'ordine iniziale e dava 42640,5517.
Ricostruendo prima i verticali si ottengono 42645,1621 mm³,
come con lo sformo eseguito per primo.

### Svuota della nervatura forata

L'intaglio cilindrico iniziale è delimitato da due archi sui
due piani dello stesso spigolo. Con lo spessore di 1,5 mm il
foro interno maggiorato raggiunge anche la parete opposta.
La ricostruzione ripristina la retta fra gli appoggi, controlla
il taglio originale, costruisce la cavità e le sottrae il
cilindro maggiorato. Verifica una sola pezza cilindrica che
conservi entrambi gli appoggi, storia, volume e validità del
risultato. Questa procedura richiede la configurazione locale
a due archi e due tratti rettilinei contrapposti.

Risultato 29395,8123437 mm³. Il riferimento integra i segmenti
ellittici del foro obliquo sulla nervatura esterna e interna.
In due pose rilette si provano 1 e 1,5 mm e i valori a ±0,001
mm dal primo incontro con la terza parete. Si controllano
entrambi i raggi e la loro provenienza. A 2 e 2,5 mm i piani
interni della nervatura larga 3,6 mm si invertirebbero. Il
kernel continua a rifiutare quella costruzione.

### Verifiche Linux del 29 dicembre

La prova automatica su Wayland usa il pannello Sformo con la L,
Rv 5, Rt 3 e +1°. Il comando parte in Conico e produce
42162,725903089 mm³. Selezionando Raggio costante si ottengono
42111,477690321 mm³. Sul pannello Svuota è stata verificata la
modifica del raggio della vaschetta con annullamento, ripristino
e rilettura in memoria. Il caso con nervatura e foro inclinato
è verificato nel kernel. Non è stata fatta una prova manuale
su quel pezzo.

Il controllo dei contorni ha evidenziato anche questi casi.

- Sul Flacone e sul loft con offset un incontro UV poteva ricadere
  ancora nel vertice comune. Il controllo limita l'intero tratto 3D
  usando le lunghezze e le tolleranze già dichiarate. Un secondo
  attraversamento fra bordi consecutivi resta un errore.
- Ai colli di ordine elevato si verifica la separazione dei poli
  di Bézier rispetto alla tangente comune quando l'intersezione
  sul piano esaurisce le suddivisioni.
- Sulle cuciture dell'Applicatore la chiusura di Hermite poteva
  formare un piccolo cappio. Se il controllo rileva l'incrocio
  nel tentativo sui bordi, si riparte dai supporti originali con
  la derivata unilaterale interna. Il risultato deve superare
  di nuovo gli stessi controlli.
- Due superfici del test di mappatura avevano una cubica perturbata
  che attraversava il lato rettilineo. Le pendenze iniziali dx/dy
  sono 7/8 e 5/6 contro 4/5 del lato. Gli incroci misurati sono
  (0,05421072, −0,68223660) e (0,00790397, −0,74012004).
  Il test esige il rifiuto delle due sagome originali. Per la prova
  di copertura si sposta il solo vertice esterno da x=0,6 a x=0,75.
  Le curve, i pesi, le perturbazioni, le due direzioni di confronto
  e i punti di verifica della fessura restano invariati.

- Una terza sagoma razionale aveva pendenza iniziale 9/8.
  Per la prova di copertura il vertice esterno passa da 0,625 a
  0,75. Nella quarta il polo spostato supera la diagonale. Si
  chiude il contorno all'esterno con due lati paralleli agli assi.
  Anche qui le due sagome originali sono controllate in negativo.

La tabella distingue l'esito dei primi interventi dal successivo
lavoro sulle [booleane tangenti](booleane-tangenti.md).

| Matrice | Confronto prima della modifica alle booleane |
| --- | --- |
| 4.200 Sformo e due serie da 3.000 Svuota | 10.200 esiti e volumi stampati invariati |
| 1.176 anelli | Stessi dati nelle tre pose rilette |
| 6.552 catene in cinque pose | 4.612 completate, 1.940 rifiutate come prima |
| 198 pezzi in due pose | 3.210 volumi di stadio invariati |

Nelle tre serie di vaschette ci sono 7.793 esiti esatti, 1.075
classificati validi, 802 rifiuti, 138 sorgenti non idonee e 10
esclusioni. Restano 382 segnalazioni di volume già presenti
(37, 43 e 302). Nelle catene coincidono i dati numerici di
115.890 stadi completati, inclusi volumi, baricentri e aree.
La motivazione riportata nel messaggio cambia in 2.220 registrazioni.

### Controlli finali del 29 dicembre

Dopo la correzione delle booleane le vaschette guadagnano
12 esecuzioni esatte, tutte prima ferme sulla sorgente.
In rb sono i semi 28, 1933, 2861 e 3796. In entrambe le serie
sh2 e sh5 sono 863, 1847, 1933 e 2593. Si arriva a 7.805
esiti esatti e 126 sorgenti non idonee. Nessuna perdita di casi
esatti, nessuna variazione delle 382 segnalazioni di volume.
Anelli, catene e 198 pezzi restano concordi. Le matrici di anelli
e catene sono state ripetute dopo le booleane, prima dell'ultimo
intervento sul controllo dei colli.

La verifica dei colli di ordine elevato esamina i poli di Bézier
rispetto alla tangente comune. Una campata vicina al vertice può
restare interamente nella fascia di risoluzione e allontanarsi
comunque dall'altra curva. In ogni campata significativa si cerca
un estremo oltre l'intero inviluppo opposto. È richiesta anche
un'escursione globale sopra la risoluzione. Questo controllo
interviene quando l'intersezione UV ordinaria non si risolve.

CTest è stato eseguito per gruppi durante il lavoro. Dei 210 test
applicativi, 209 passati fuori schermo e l'overlay OpenGL passato
separatamente su Wayland. Eseguiti i 128 test del kernel e aggiunta
la regressione della flangia 621. Il profilo dei raccordi è andato
una volta oltre i 60 secondi sotto carico. Ripetuto entro lo stesso
limite. La prova aggregata intermedia ha rilevato un problema in
`DraftHighOrderNecks`. Dopo la correzione, la suite aggregata
completa è passata (705/705), così come le ripetizioni mirate di
mappatura, flangia, raccordo e booleane. I gruppi non sono stati
rieseguiti tutti da zero sull'ultimo eseguibile.

L'audit finale dei 23 PRT su 382 lavorazioni ha prodotto un JSON
identico byte per byte a `verifica-vaschette/current23.json`.
Per Flacone3 è stata usata la copia storica con la stessa impronta.
Restano i 10 errori di Flacone3 e i 3 di “prova con loft”.
Nessun errore di massa. I log locali sono conservati in
`forgecad-release/verifica-rientranti/`.

### Riesame dei volumi delle vaschette

Le [382 segnalazioni di volume](volumi-382.md) corrispondono a 369 geometrie.
Il nuovo riferimento per sezioni e flusso spiega già gli scarti dei
risultati precedenti. Nel kernel sono stati corretti separatamente la
derivata dell’azimut e il campionamento vicino all’apice. I vecchi
registri sono mantenuti come confronto storico.

### Limiti delle prove

La ricerca A suddivide in 32 intervalli e raffina il cambio
di segno per bisezione. Più uscite e rientri nello stesso
intervallo non sono garantiti. B richiede una catena propagata
di almeno due bordi. Si attiva durante la costruzione locale,
prima delle verifiche globali di interferenza. È stata verificata
l'origine delle facce, senza una verifica esaustiva di tutti i
riferimenti a spigoli e vertici.


La sonda esterna comprendeva ulteriori prove esplorative sulle
torrette. Fuori dalla matrice della U restano tre rifiuti di
divisione booleana e un raccordo che raggiunge un altro contorno.
Nelle tre prove chiuse con foro R4 vicino alla parete, lo svuotamento
rifiuta il contorno che interseca l'altro bordo. Nell'ordine inverso,
con foro a 4 mm dalla parete, la sonda segnala un problema sul
risultato della booleana successiva. Questi casi non sono conteggiati
come recuperi del foro obliquo sulla nervatura.

Le prove di questa modifica sono locali su Linux. Non sono stati
eseguiti compilazione, test o prove grafiche su macOS o Windows.

## Contatti automatici e più campate NURBS del 28 dicembre

In **Riempimento** o **Superficie tra curve** lasciare il contorno
vuoto e scegliere tre facce dello stesso corpo. Impostare G1 su tutte
e tre, influenza naturale 1, senza guide o faccia di forma. Il pannello
mostra gli scarti e indica se ha ricavato i tre contatti. La feature
conserva i riferimenti delle facce e ricalcola le curve in rigenerazione.
Il risultato è una superficie separata. Il comando lascia intatte le
facce originali, anche quando il contatto è interno. L'eventuale rifilo
e cucitura dei supporti restano operazioni distinte.

### Come si sceglie il contorno

La tangenza da sola non determina tre linee univoche. Si usano due
costruzioni, in ordine di priorità.

1. Un ciclo di tre bordi liberi, uno per supporto. Gli estremi devono
   coincidere per incidenza topologica e le normali orientate devono
   concordare ai vertici. Aperture multiple richiedono un contorno
   esplicito.
2. In assenza di quel ciclo compatibile si cercano tangenze isolate
   interne sulle tre giunzioni comuni. Lungo ogni giunzione parametrizzata
   da C si isolano gli zeri del prodotto misto (N₁ × N₂)·C′ in Bernstein,
   eliminando i denominatori positivi. Si ricontrollano le normali
   orientate in 3D. Su ciascuna faccia si uniscono i due parametri di
   contatto con un segmento UV. La curva spaziale si ottiene componendo
   esattamente il segmento con la superficie razionale su ogni campata.
   Si verificano l'attraversamento unico di ciascuna delle due giunzioni
   e la separazione dagli altri rifili. Una coordinata costante sui poli
   della curva UV viene conservata direttamente.

La corda UV è una scelta di forma esplicita, dipende dalla
parametrizzazione del supporto e in generale non è una geodetica.
Nessun riconoscimento fra corpi diversi in base alle distanze.
L'operazione non specifica un raggio costante di rotolamento.

### Vincoli su più campate

Il bordo spaziale, il suo rifilo UV e le intersezioni con U=k e V=k
determinano la partizione del parametro. Per esempio, un nodo U=k si
trova isolando gli zeri di U−kW nelle coordinate omogenee del rifilo.
Le normali derivano dalle due derivate parziali del supporto, ristrette
alla curva. La procedura vale anche per i contatti espliciti del
risolutore precedente.

Siano (X,W) la curva omogenea e (Y,D) la restrizione della nuova rete
al bordo. Si impongono W Y−D X=0 e (W N,−N·X)·∂(Y,D)=0, con ∂ trasversa
al bordo. Si risolvono insieme i coefficienti dei tre lati sulla rete
tensoriale C1, con nodi interni di molteplicità grado meno uno. Si prova
prima una campata, poi la griglia dei cateti e, se serve, si aggiungono
i nodi della diagonale. I vincoli della diagonale restano attivi in tutti
i tentativi. Una riflessione inverte le fin. Ordinare i tre spigoli per
indice e riportare le curve UV al ciclo originario mantiene la stessa
diagonale nel cambio di posa.

Il rango numerico serve a proporre una rete. Dopo la conversione in
coordinate modello si ricontrollano tutti i tratti sui poli memorizzati,
compresi i due lati dei nodi. Si limitano il divario di posizione e
l'angolo tra i piani tangenti tramite coefficienti di Bernstein.
La stessa proiezione affine verifica l'iniettività locale e globale
della pezza sul triangolo, con un controllo sufficiente di monotonia
cella per cella. Calcolo in double. Radici e coefficienti sono numerici,
senza fit di punti o uso della mesh per la costruzione.

### Quando il comando si ferma

- Se gli appoggi impongono piani incompatibili al medesimo vertice,
  una pezza regolare G1 in quel vertice è impossibile. Se le linee sono
  ambigue, occorre indicare il contorno. Non si sceglie il ramo più vicino.
- Il percorso interno usa giunzioni comuni lineari o B-spline, con
  parametrizzazione condivisa, e corde su piani e NURBS non periodiche.
  Non determina contatti su tre superfici disgiunte o senza giunzioni
  topologiche. Resta aperto il caso di tangenza distribuita su un tratto.
- Un certificato inconcludente, una corda ostacolata, un grado troppo
  elevato o l'assenza di una rete entro il budget sono limiti del metodo.
  Le prove non dimostrano impossibilità per altre parametrizzazioni
  o leggi di contatto. Restano esclusi i controlli di collisione globale
  con parti lontane del corpo.
- Massimo 64 tratti di contatto per lato, grado della composizione fino
  a 32, grado della curva spaziale fino a 8. Per più campate, rete fino
  al grado 5, 1.024 poli, 480 incognite e 4.096 righe prima dei vincoli
  di scala. Rimane il percorso triangolare fino al grado 8 per campata unica.

### Prove riproducibili

In `kernel/tests/test_fill.cpp`, `BlendTriangleAcrossKnots` e
`BlendTriangleAsymmetricKnots` chiudono un solido su pianta di area 178.
La quota è k max(0,λ₁−m)³ in coordinate baricentriche, con un vero cambio
di derivata terza al nodo m. Posto L=1−m, il contributo sopra il piano è
178 k L⁵/10. Per le pareti radiali, H=kL⁴/4 e D=3H+(m−1/3)kL³.
Il volume completo è 178 [8+kL⁵/10+16·11/12+(4/3)(11H/12+D/4)].
Si verificano 18 volumi, B-rep, mesh, storia e normali dopo rilettura.

`BlendTriangleInteriorContacts` prolunga le pareti prima della tangenza,
senza bordo né nodo nel punto di tangenza cercato. Confronta in 24
configurazioni il flusso di z lungo la verticale con l'integrale esatto,
le tre nuove curve con i supporti e le normali in 17 parametri per lato.
`BlendTriangleContactLimits` copre anche il passaggio da −0,001 a +0,001
nel parametro meridiano, corpi distinti, riferimenti duplicati, variazioni
incompatibili e tre cilindri reali. Posa originale, rotazione a distanza
di metri e riflessione, tolleranza relativa di volume 1e-7.

Controprove locali in `forgecad-release/verifica-contatti/Rapporto.md`.
I nodi in otto posizioni hanno fatto emergere otto rifiuti su 48 nella
prima versione b175e4e, tutti recuperati conservando il riferimento
parametrico e separando i vincoli della diagonale dalla scelta dei nodi.
Altri 96 casi su rifili obliqui attraversano entrambe le famiglie di nodi.

## Raccordo tangente a tre supporti del 28 dicembre

`blendThreeSupports` chiude tre bordi liberi su facce distinte, con
la stessa incidenza, le stesse curve 3D e la genealogia dei tre spigoli.
La condizione prescritta è G1 lungo ogni linea di contatto. Non determina
un raggio costante o una sfera unica. In Riempimento, tre contatti G1
naturali associati alle stesse curve e intervalli, senza guide o pesi
personalizzati, usano lo stesso risolutore per generare la sola pezza.

Per una curva omogenea (X,W) con campo normale N la prima fila interna
deve appartenere al piano mobile (WN,−N·X). Il prodotto in Bernstein dà
equazioni lineari simultanee sui tre lati, anche ai vertici condivisi.
Si cerca dal grado 2 all'8 e si privilegia la rete più vicina a quella
affine. La pezza triangolare si riscrive come NURBS tensoriale rifilata
sulla diagonale. Dopo la conversione si limitano lo scarto di posizione
e il seno dell'angolo fra normali lungo i lati tramite i coefficienti.
La positività della parte simmetrica del differenziale della proiezione
affine è una condizione sufficiente di iniettività sulla pezza.

* Supporti con normale razionale verificabile su una campata NURBS,
  anche per rifili UV obliqui, oppure piani, sfere, cilindri e coni.
  Composizione UV fino al grado 32. Bordi rettilinei o Bézier razionali
  fino al grado 8. Sulle quadriche anche archi minori di π. L'arco 3D
  resta esatto, la sola conversione di parametro nella pcurve è cubica
  a tratti con errore limitato. I controlli sono in doppia precisione.
* Rifiuti geometrici per ciclo aperto o piani incompatibili. L'assenza
  di una rete certificata entro i limiti di grado, campata o proiezione
  è un limite del metodo. Non è una prova di impossibilità geometrica.
  Restano aperti la scelta automatica delle tre linee di contatto e la
  verifica globale delle collisioni con altre pareti del pezzo.
* `BlendTriangleFreeSupports` integra la quota cubica in baricentriche
  sulla pianta di area 178 e le tre pareti a dilatazione radiale.
  Due parametrizzazioni, tre curvature centrali, difetto di compatibilità
  ±0,001, ciclo errato e ordine di selezione permutato.
  `BlendTriangleCylinders` parte dai tre cilindri reali di Raggio.
  Per la cubica unitaria il flusso di X/3 è 0,523783711881473.
  Le due prove verificano 24 volumi a 1e-7 relativo, normali orientate,
  B-rep, mesh, storia, rotazione, riflessione e rilettura binaria.
  Rispetto a 013baa1 nessuna perdita o variazione di volume stampato
  nei risultati costruiti sui 2.200 rb e 600 semi per ciascuno di sh5 e sh2.

### Rifili obliqui e secondo sformo

Controprova del raccordo G1 con la stessa geometria delle pareti libere
riscritta su NURBS di grado (5,3). Il cambio di variabili è U = u,
V = (v + 1/8 + u/4)·2/3. Le tre parabole attraversano le griglie in
diagonale. La matrice del cambio di base è calcolata in frazioni.
Quattro pesi, otto quote centrali e tre pose danno altri 96 confronti
positivi. La sonda è in `forgecad-release/verifica-tre/oblique.cpp`.

### Calotta tra un cono e due cilindri obliqui

Per lo Sformo di una calotta già raccordata si mantiene la famiglia a
sezioni circolari, che ha un polo comune. Il nuovo risolutore triangolare
richiede tre vertici regolari e non viene usato per il polo. Eliminata la
condizione di perpendicolarità fra i due raggi estremi x e y unitari.
Per γ fra 0 e π, c = x·y, il polo intermedio del settore unitario è
b = (x+y)/(1+c) con peso w = cos(γ/2). Il centro dell'arco si recupera
da P₁ + ((P₀−P₁)+(P₂−P₁))/(2(1−w²)). Il polo comune della calotta si
sposta di δ b nel piano, così entrambi i meridiani restano sui cilindri
mentre il primo parallelo resta sul cono. Restano necessari i controlli
su raggi, assi, orientamento, estensione e regolarità della sezione.

Svuota ricostruisce la parallela S−tN della superficie esterna.
Con n versore radiale e g = b·n−1, l'intervallo di g è [0,1/w−1].
Il quadrato della componente tangenziale di b vale tan²(γ/2)−2g−g².
La stessa espressione entra nel controllo dei minori di I−tK.
Il mancato certificato da solo non prova una piega. Una curvatura
principale superiore a 1/t con l'altra inferiore prova l'inversione
locale. Lo spessore di soglia delle prove viene dal limite di K lungo
il meridiano estremo al polo.

`DraftObliqueThreeSupports` usa prismi con il quarto vertice di base in
(−8,25), (6,25) e (12,25), R2 e angoli 2° e −3°. Tutte e sei le
combinazioni erano rifiutate prima. Si controllano i volumi per sezioni
con correzione di flusso della parallela, le normali, la topologia, la
mesh e la rilettura in tre pose. A 2° le soglie calcolate sono 1,183564,
1,003375 e 0,904427 mm. A 0,001 mm sotto la soglia si ottiene il guscio.
A 0,001 mm sopra il limite si rifiuta in tutte le pose. Il confronto
sui 18 pieni e 27 gusci è ripetuto a parte anche dopo un primo sformo
di −0,01 radianti. Scarto relativo massimo 6,8·10⁻¹² dall'integrale.

## Sformo e Svuota su superfici libere del 28 dicembre

Estensione dopo 51da9f1. I due problemi da distinguere sono la scelta
della parete sformata e la sua parallela interna. La seconda può essere
esatta sulla superficie di ingresso anche quando la prima deriva da un
fit. Per i profili a odografo pitagorico riconosciuti, entrambe le
superfici sono costruite in forma esatta.

### Parallela di un supporto NURBS

In Svuota i vertici e le curve di rifilo vengono già cercati su

    O(u,v) = S(u,v) + d N(u,v)
    N = (Su × Sv) / |Su × Sv|

dove d è orientata secondo il senso della faccia. Sulle basi regolari
riconosciute, il supporto emesso mantiene questa definizione. Una
B-spline razionale generica ha una normale che contiene una radice
quadrata. Forzarne la parallela nella stessa classe può richiedere
un'approssimazione. La rappresentazione procedurale memorizza la
NURBS e la distanza e mantiene anche i domini UV diversi da [0,1].
Il parametro e il supporto sono esatti nel senso geometrico della
costruzione. Restano numerici il calcolo dei rifili, le verifiche di
cucitura e l'integrazione dei volumi.

Il ramo Freeform di CapOffsetSurface condivide le operazioni della
parallela delle calotte. La base deve essere non periodica e priva
di linee di nodo con discontinuità di tangente. La verifica della
calotta con polo rimane separata. In formato binario un tag distinto
identifica la nuova forma e impone di ripeterne i controlli in lettura.
Le trasformazioni improprie invertono il segno orientato della distanza.
STEP usa OFFSET_SURFACE e IGES usa la 140 con supporto 128 e indicatore
di verso al centro del dominio effettivo.

Per ogni campata di Bézier si verificano l'area della base e la
positività della matrice

    Mij = Si · Sj − d (N · Sij).

Le due condizioni sui minori di M garantiscono che entrambi i fattori
1 − d κᵢ siano positivi. Il criterio vale anche con direzioni di
parametro oblique. I limiti delle derivate si ottengono dai poli
omogenei per differenze e regola del quoziente. Gli intervalli sono
arrotondati verso l'esterno a partire dalle pezze estratte in double.
Per il prodotto con N i termini paralleli a Su e Sv si annullano.
La suddivisione alterna le due direzioni in un riferimento locale
ortonormale racchiuso per intervalli. Un esito inconcludente dopo
24 livelli o 32 768 celle non è una prova di ripiegamento.

La valutazione di O e delle derivate usa i coefficienti di Taylor
del prodotto vettoriale, la divisione per la norma e l'identità
N · N = 1. I limiti per le intersezioni usano i poli di tutta la
base e, sulle celle regolari, un inviluppo delle normali. Gli offset
successivi sommano le distanze orientate sulla stessa base.

### Intersezioni trasversali

Il richiamo al seme stabilizza gli incontri quasi tangenti ma introduce
uno scarto sulle intersezioni trasversali distanti. Nello svuotamento
con almeno un supporto spline, si controlla il rango delle normali.
Per un bordo si include il piano trasversale già assegnato alla sezione.
Quando il passo con richiamo si arresta a rango pieno, la seconda fase
smorza l'incremento senza spostare la soluzione verso il seme. Si
conservano parametri UV, raggio di ricerca, numero massimo di iterazioni
e controllo del residuo tridimensionale. La seconda fase è uniforme sul
tratto trasversale. Attivarla solo al superamento di uno scarto locale
introduceva un salto che impediva il raffinamento di una curva.
Il controllo preliminare già usato per scegliere la stabilizzazione
viene applicato anche ai bordi cuciti di spline con tolleranza propria.
Se uno dei 17 campioni indica una quasi tangenza, il richiamo al seme
rimane attivo su tutto il bordo. Il controllo locale del rango resta
attivo durante le iterazioni. Il test ShellStitchedTolerantTangencies
copre questa distinzione con guscio aperto e chiuso a 0,5 e 1 mm.

### Parete sformata esatta

Per una campata C=P/W, con asse di tiro unitario Z, si formano

    T = P′W − PW′
    B = T × Z
    L² = B · B.

Si ricava L per convoluzione in Bernstein dal primo coefficiente.
La verifica usa tutti i coefficienti di L² e la positività dei pesi.
Il controllo del quadrato è relativo alla risoluzione angolare del
kernel. Fra le quote di base h₀ e h₁ la superficie è

    C + (h − h₀) Z − h σ tan(a) B/L

con σ fissato dal senso del fianco. Il denominatore WL è positivo.
Il controllo sulla derivata proiettata lungo T copre l'intera campata
e basta alle due quote estreme perché il numeratore è affine in h.
La costruzione si applica ai profili Bézier di grado da 3 a 8 con
parametri di giunzione fissi. Le curve e i rifili dei percorsi già
disponibili rimangono utilizzabili quando l'identità non è certificata.

### Regressioni permanenti in memoria

**DraftPythagoreanWall.** Profilo 20 × 25 con un raccordo a curvatura
variabile fra due rette. La derivata della curva è 12(1−u², 2u), la sua
lunghezza 16. L'area iniziale è 480,8 e il perimetro 86. Per
x = z tan(a) + t/cos(a) l'area della sezione è

    480,8 − 86 x + (3 + π/4) x².

Si integra fra t e 12−t per la cavità, fra 0 e 12 per il pieno
con t=0. Si provano entrambe le inclinazioni 0,03 e −0,05 come
tangenti dell'angolo, parete da 0,7 mm, quattro giunzioni G1 con
15 punti interni su ciascuna. La parete razionale 5 × 1 ha 12 poli.
Sul caso di prova il fit precedente di grado 5 × 5 ne usava 246.

**DraftFreeformParallel.** Sformo dei quattro fianchi di una scatola
30 × 25 × 20 contro coperchi a doppia curvatura, con fondo aperto
e chiuso. I volumi sono in mm³.

| Coperchio | tan(a) | t in mm | Pieno | Chiuso | Aperto |
|---|---:|---:|---:|---:|---:|
| Bicubico | 0,03 | 0,7 | 14908,840517480 | 2385,358425302 | 1913,676349929 |
| Spline C2, 36 campate | 0,03 | 0,7 | 14397,600000000 | 2371,799903777 | 1900,117828405 |
| Razionale | 0,03 | 0,7 | 14995,953732923 | 2388,599824956 | 1916,917749583 |
| Razionale asimmetrico | 0,008 | 0,68 | 14715,255719176 | 2360,817674118 | 1900,618860268 |
| Spline C2, 36 campate | 0,03 | 3,999 | 14397,600000000 | 10147,445376947 | 8670,701002890 |

La spline C2 ha una gobba 3 B₃((x−15)/4) B₃((y−12,5)/4), con B₃
cubica cardinale centrata. Al centro entrambe le curvature nel verso
interno valgono 1/4 mm⁻¹. A 3,999 mm la versione iniziale si fermava
sull'intersezione degli appoggi, ora riesce. A 4,001 mm la parallela
si ripiega e la costruzione viene rifiutata. Soglia e tangenze sono
controllate nella posa iniziale, dopo rotazione e dopo riflessione,
con rilettura binaria, verifica B-rep e triangolazione.

I riferimenti numerici sono ottenuti senza le proprietà di massa del
kernel. Per le cupole la quadratura usa le coordinate di sezione
normalizzate rispetto alle quattro pareti inclinate. L'altezza sul
supporto spostato deriva dalle equazioni delle basi cubiche e delle
loro derivate. Si integra in z il prodotto delle due larghezze della
sezione. Per la gobba si integra il contributo rispetto al piano
superiore includendo il determinante della mappa orizzontale
(x,y) ↦ (x,y) + t ∇f / √(1+|∇f|²). Le formule di confronto e i
risultati per posa sono in `forgecad-release/verifica-libere/`.

Un secondo corpo presenta due supporti biquadratici trasversali.
Le facce sono z = −24u(1−u)v(1−v), u = x/20, v = y/25 e la simmetrica
rispetto a x = z. Il tiro è parallelo a (1,0,1). Per una pendenza s
e uno spessore t, il semilato disponibile lungo y è
b = 12,5 − t√(1+2s²) − s(x+z). Su metà corpo si integra b in z
dalla parallela fino a z = x a x e (y−12,5)/b fissati. La simmetria
raddoppia il risultato. Con s = 0,06 il pieno vale 9703,989072044 mm³
e il guscio chiuso di 0,7 mm vale 1727,574669986 mm³. Entrambe le
parallele devono sopravvivere alla rilettura. La sonda indipendente
`pairvolume.py` verifica anche s = 0 e 0,025.

### Limiti aperti

L'esito certificato riguarda la regolarità locale sul rettangolo di
supporto. Un'intersezione globale fra parti distanti richiede ancora
i controlli del corpo. Per i progressi successivi sul problema
di raccordare tre superfici con contatti prescritti si veda la sezione iniziale. La
costruzione polare descritta sotto conserva le proprie ipotesi sugli
appoggi. Non si presume che qualunque sezione neutra abbia una normale
razionale. Per basi periodiche, angoli che richiedono giunti mobili o
certificati inconcludenti resta il percorso precedente con i suoi
controlli di approssimazione o di rifiuto. Un esito di quel percorso
non è classificato come nuova costruzione esatta.


Un limite misurato del certificato è la pezza NURBS di sfera R4
della sonda `sphere.cpp`, trattata come superficie libera. La somma
di due distanze interne di 0,45 e 0,25 mm riproduce il risultato
analitico fino alle derivate di ordine cinque. A 3,999 mm la superficie
è ancora regolare ma il costruttore diretto non riesce a certificarla
entro il budget. Il caso è distinto dalla gobba C2 e dal percorso
analitico nativo delle sfere. A 4 mm la superficie collassa e oltre
4 mm la famiglia ha già attraversato la singolarità.

## Canali con traccia convessa del 28 dicembre

I cinque limiti residui della legge cubica sulla base b29bc2b sono
risolti. Nell'[audit per seme](svuota-275.csv) dei **275 rifiuti iniziali**
si arriva a **24 recuperi e 251 vincoli geometrici** per i contatti e la
topologia richiesti. Sono 235 vincoli sui supporti durante Sformo e 16
parallele interne ripiegate durante Svuota. Le tre righe POSA, esterne
ai 275, restano distinte. Nella serie sh5 completa compaiono perciò
254 rifiuti. Per il 41, risolta l'inversione su un'estremità, l'altra
richiede ancora g₀ negativo. La verifica del vincolo rimane attiva.

### Legge e regolarità

Si mantiene la legge di Hermite esistente quando il certificato in
Bernstein ne garantisce la regolarità. Nei cinque casi un valore
interno negativo del Jacobiano mostrava che la sezione tornava indietro.
Una diversa traiettoria dei centri conserva i quattro contatti. La
soluzione seguente vale localmente per un cono, un piano e due cilindri
sugli appoggi ortogonali riconosciuti da Sformo. La sola tangenza G1
lascia libera la scelta della traiettoria intermedia.

Siano a l'angolo orientato verso la base raccordata, s = sin a,
c = cos a, R il raggio maggiore e r quello minore. L'asse del cilindro
maggiore ha coordinate y = dy, z = dz rispetto all'origine sul cono.
Il piano ha normale A = (c,0,s) e quota L lungo A. I due semiassi
della traccia sul piano sono p = −dy e b = (R−r)c/(1+s).
Con β fra 0 e π/2 poniamo E = (cos β, sin β), X = sin β se p > b,
X = cos β altrimenti, l = min(p,b) e d = l/max(p,b). Definiamo

- h = [d + (1−d²)X²/(d+X)]/l e ρ = 1/h
- P = ((L−R−dz·s)/c, dy, dz) + ρ (1, cos β, (sin β+s)/c)
- g = ρ(1+s sin β)/c e q = R−g.

I raggi estremi della traccia sono p e b. La derivata di h si annulla
a entrambi gli estremi. La tangente di P è assiale al piede e parallela
all'asse del cilindro minore all'uscita. Ogni sezione è il cerchio delle
normali N sulla sfera unitaria per cui P′·N = g′. L'arco collega A alla
normale del cilindro maggiore (0, c cos β, sin β+s)/(1+s sin β).
La superficie è P+qN. Il quarto di cerchio di E e le corde fra le
normali sono razionali, da cui una pezza di Bézier di grado 2 × 16.

La regolarità si dimostra su tutto il dominio. Per f = X²/(d+X)
si ha f+f″ ≥ −d, quindi l(h+h″) ≥ d³ > 0. Nella base tangente
(0,1,0), (−s,0,c), la coordinata stereografica da A è
U = [E + (0,s) + λ(E + h′E′/h)]/c, con λ ≥ 0. Si ricava

    g″ − P″·N = 2ρ [1 + λ(h+h″)/h] / [c(1 + |U|²)].

Il Jacobiano orientato ha il segno di |P′|² − g′² + q(g″ − P″·N).
Il primo termine, |P′|² − g′² = ρ² + ρ′², è strettamente positivo.
L'altro è non negativo fino ad A, raggiunta per λ → ∞. Si controllano
anche positività dei pesi, raggio della sezione e validità della B-rep.

### Parallele e limiti

Per spessore t, L, R e r diminuiscono di t. I centri P restano fissi
e il raggio è q−t. La scelta della legge avviene sulla geometria esterna
anche per il prisma ausiliario e per una sezione troncata. La riduzione
del raggio potrebbe rendere regolare una cubica che all'esterno era
ripiegata. Usarla all'interno cambierebbe la distanza fra le pareti.

Svuota prova la ricostruzione esatta prima del fit generico di una
superficie libera. Il grado serve a selezionare i candidati. La verifica
usa le adiacenze, gli appoggi, tutti i poli e i pesi normalizzati.
Il prisma ausiliario dei canali polari attivi viene costruito in
coordinate locali e verificato nella posa finale. Sul 2042 il rapporto
b/p supera 370 e una rotazione aggiuntiva esauriva il raffinamento
della curva UV sul supporto. Per distribuire i parametri anche dove
la traccia cambia rapidamente, si scala il parametro proiettivo
del quarto di cerchio con b/p e si bilanciano le due corde agli
estremi. La superficie geometrica e le tolleranze restano identiche.

Con un unico zero semplice interno si
rifila la rete alla sezione di raggio nullo. Con esaurimento completo
rimangono gli appoggi. L'apertura interseca la pelle esterna.

**Rifiuti geometrici.** Restano necessari 0 < g₀ < R e r < R per questo
canale. Un raggio di sezione nullo all'interno impedisce di proseguire
la stessa superficie regolare. Un offset che oltrepassa il punto focale
richiede un cambio di topologia.

**Limiti aperti.** La dimostrazione riguarda la regolarità locale.
Rimangono i controlli sulle intersezioni del corpo. Più arresti,
zeri multipli, settori senza pesi positivi certificati, supporti obliqui
o superfici libere generiche restano fuori da questa costruzione.
La chiusura dell'audit riguarda i 275 casi specifici.

### Verifiche indipendenti

`DraftPolarChannels` ricostruisce i cinque solidi, li rilegge e li
svuota in tre pose, compresa una rotazione con centro a diversi metri
dall'origine. Verifica storia, B-rep, triangolazione, volume
relativo entro 10⁻⁷ e normali su 15 punti interni per giunzione G1.
Si esclude dalla tangenza il taglio netto dell'apertura. I volumi
attesi derivano dall'integrazione delle sezioni rettangolari corrette
con segmenti circolari e dal flusso di (x−b(z),0,0) sul canale, con
b(z) dato dal fianco o dal cilindro minore. Il riferimento usa gli
angoli fisici della traccia e del cerchio. Per il 2196 l'arco è diviso
ai contatti con i due piani della cavità. La quadratura indipendente
non legge i poli della spline né la massa del corpo prodotto.

| Seme | Pieno atteso in mm³ | Guscio atteso in mm³ | Guscio misurato in mm³ |
|---:|---:|---:|---:|
| 23 | 13610,560714468 | 3539,397671176 | 3539,397671357 |
| 398 | 22019,219690417 | 8089,418771594 | 8089,418771530 |
| 2042 | 15658,769750592 | 4025,019517577 | 4025,019517374 |
| 2196 | 25605,725667585 | 4746,465855950 | 4746,465855474 |
| 2315 | 11838,019650389 | 4844,540696235 | 4844,540695655 |

`DraftPolarChannelOnPentagonalPrism` controlla un prisma con un quinto
fianco obliquo, in tre pose compresa una riflessione. Con R2, r1,95,
a = 0,04 rad e H = 20 mm prova 0,2 mm e gli spessori a ±0,001 mm da
q₀ ≈ 1,2273966865 e da r. Sono coperti la parallela intera, il polo
di arresto e l'esaurimento. Sul parallelepipedo una prova aggiuntiva
usa ±0,0001 e ±0,0005 rad attorno a g₀ = 0 e g₀ = R in tre pose.
Dodici costruzioni con volume e tangenti verificati e dodici rifiuti
previsti. La controprova include una riflessione dei cinque casi.
Su 40 confronti fra pieni e gusci in quattro pose il massimo scarto
relativo è 1,48 × 10⁻⁸ per eccesso, sul guscio 2042 lontano dall’origine.
Dati e sonde in `forgecad-release/verifica-5/`.


Le sonde della base b29bc2b e della nuova versione concordano sui
risultati già disponibili, sia per l'esito sia per le cifre stampate
del volume. Nei 4 200 sformi di rb si recuperano 23, 532, 711, 1784,
2646, 3618 e 4084, comprese tre tasche. Lo scarto rispetto ai riferimenti
indipendenti è minore di 2,9 × 10⁻¹¹ sulle cifre disponibili. Le due
serie sh5 e sh2 da 3 000 casi recuperano gli stessi cinque gusci,
contati una sola volta nell'audit. Le etichette delle sonde restano
quelle originali. I nuovi volumi sono stati controllati separatamente
perché le sonde classificano i raccordi misti come privi di riferimento.

## Giunzioni triangolari a raggi diversi del 28 dicembre

I sette limiti triangolari dell'audit su af2468a sono recuperati sia in
Sformo sia in Svuota. Il gruppo comprende due raccordi trasversali dello
stesso raggio R e un raccordo assiale minore di raggio r. Il seme 2098
ha due giunzioni sullo stesso pezzo. Il 342 include una fascia che
termina su una sfera. Il 912 arriva a q₀ ≈ 0,04826 mm. Nel 2205 rimane
una giunzione anche sulla parete interna. Al commit 95d6202 il conteggio sui 275
originari era salito a 19 recuperi. I cinque limiti della legge del canale
sono stati poi risolti con la traccia convessa descritta sopra.

### Superficie e condizioni di arresto

La tangenza a tre appoggi non determina una superficie unica. Scegliamo
l'inviluppo della famiglia di sfere che toccano i due cilindri su
meridiani corrispondenti. L'intero cerchio iniziale tocca il cono.
Con angolo nullo si ritrova il raggio costante del raccordatore.

Le coordinate locali hanno origine sull'asse conico alla quota degli
assi trasversali e z verso la base raccordata. Le direzioni radiali
x e y sono ortogonali. Siano a l'angolo orientato verso tale base,
δ la coordinata radiale dei due assi trasversali rispetto al cono,
k = tan((π/2 − a)/2), g₀ = −δ/cos(a) e q₀ = R − g₀. Per v in [0,1]

    α = a + 2 atan(kv)
    D = 2k g₀ tan(a)
    β = D/q₀ per D > 0, altrimenti −D/g₀
    g = g₀ + Dv/(1 + βv)         q = R − g
    P = (δ + g cos α, δ + g cos α, g sin α)
    S = P + qN                  |N| = 1,  P′·N = g′

Le normali (cos α, 0, sin α) e (0, cos α, sin α) appartengono alla
circonferenza caratteristica e coincidono con quelle dei cilindri.
Al piede P′ è assiale e N ha componente z pari a sin(a), come sul
cono. Al polo i due meridiani coincidono. La parametrizzazione razionale
per corde produce una singola pezza di Bézier di grado 2 × 15.
La forma è esatta per questa legge. La verifica della spline d'ingresso
avviene entro la precisione del modello sui coefficienti omogenei
dei tratti di Bézier. Le sole adiacenze individuano gli appoggi.

Si controllano g e q positivi, i pesi, |P′|² − g′² e la regolarità
dell'inviluppo mediante il segno di
|P′|² − g′² + q (g″ − P″·N) in Bernstein. I tre bordi sono
isoparametriche della stessa rete. Si verifica il loro scarto con il
minimo fra il budget di cucitura e quello di fit già esistente.
Altrimenti l'integratore può tentare di reinvertire il polo, perdere
il tratto UV collassato e attribuire area quasi nulla alla faccia.

Con spessore t la parallela regolare è P + (q − t)N. Si verificano
tutti i poli e pesi normalizzati prima e dopo la ricostruzione.
Per la cavità si costruisce il prisma ausiliario nel piano locale
della base. Il neutro provvisorio sceglie un raggio a metà tra
zero e R − t, lontano dai due cambi di topologia. Seguono il ritorno
in posa e il controllo degli appoggi. Sull'apertura il taglio usa
direttamente la pelle esterna. Se il raggio interno è ovunque negativo
la pezza scompare e rimangono gli appoggi.

- **Rifiuti geometrici per la costruzione richiesta.** Oltre gli
  estremi g₀ = 0 e q₀ = 0 viene meno la sezione regolare con questi
  contatti. La prosecuzione della stessa parallela attraverso q = t
  incontra una singolarità.
- **Limiti del kernel.** Quando q − t cambia segno resta da costruire
  la porzione superstite con un nuovo arresto. Anche la mancata
  certificazione di regolarità o di identità della parallela conserva
  il rifiuto. Rimangono fuori dalla costruzione due raggi trasversali
  diversi fra loro, assi obliqui e supporti liberi generici. Queste
  condizioni non dimostrano l'impossibilità di altre costruzioni.

### Riscontri indipendenti

`DraftRollingTriangles` verifica i sette pieni e i sette gusci in due
pose con rilettura, controllo B-rep, triangolazione e normali su 15 punti
interni per ciascuna delle tre giunzioni di ogni pezza. Il volume usa
sezioni analitiche e il flusso del campo (x − b(z), 0, 0) in coordinate
polari sulle sfere, con limite b dato dal cilindro e dall'eventuale
taglio dell'apertura. La quadratura numerica non legge il reticolo NURBS
né usa le proprietà di massa come riferimento. Tolleranza relativa 10⁻⁷.

| Seme | Pieno atteso in mm³ | Guscio atteso in mm³ | Guscio misurato in mm³ |
|---:|---:|---:|---:|
| 75 | 10291,944522749 | 4366,082803806 | 4366,082801556 |
| 342 | 22025,094139326 | 6196,318592795 | 6196,318592334 |
| 403 | 35631,781188055 | 7422,192186246 | 7422,192185757 |
| 912 | 10698,742117892 | 2434,137036964 | 2434,137036627 |
| 2098 | 13167,398740059 | 5032,603339610 | 5032,603339483 |
| 2192 | 21229,891262788 | 6436,244476379 | 6436,244475637 |
| 2205 | 24116,491942509 | 2388,700786306 | 2388,700786286 |

`DraftTriangleOnPentagonalPrism` ripete tre pose compresa la simmetria,
a spessore 0,2 mm e sui due lati degli estremi di q a distanza 0,001 mm.
I due spessori con chiusura parziale verificano anche la diagnosi.
Prova supplementare su 30 × 25 × 20, R2 e r0,75, con scarti angolari
di ±0,0001 e ±0,0005 radianti alle due soglie, in tre pose.
Dodici successi con volume e tangenze verificati e dodici rifiuti previsti.

La controprova su 4 200 sformi recupera anche 232, 2376, 2895, 3836
e 4139. Per questi cinque pieni il confronto indipendente arrotondato
alle sei cifre decimali della sonda dà uno scarto relativo massimo
inferiore a 2,7 × 10⁻⁹. Le due serie di 3 000 svuotamenti recuperano
gli stessi sette semi, senza ulteriori successi persi né variazioni
delle cifre stampate dei volumi precedenti. I riferimenti grezzi privi
di volume atteso restano distinti dai controlli indipendenti. I risultati
per posa sono in `forgecad-release/verifica-7/volumi.csv`.


## Audit dei 275 rifiuti di Svuota del 28 dicembre

Il contatore di sh5 include l'intera catena. Sulla base db41e4c, 259 dei
275 si fermano durante Sformo, anche quando il messaggio viene da offset.
Solo 16 arrivano alla chiamata di Svuota. A parte ci sono 3 righe POSA
(504, 2756 e 2879) con due rifiuti e messaggi diversi.

### Esito storico del campione prima dei recuperi triangolari e polari

[Classificazione per seme](svuota-275.csv) con il primo vincolo dimostrato
o il limite residuo. Se coesistono più vincoli si conta il pezzo una
volta. Si valuta la costruzione con i raggi, i contatti e la topologia
richiesti. Un'altra topologia può definire un pezzo diverso realizzabile.

| Fase iniziale | Esito | Semi |
|---|---|---:|
| Sformo | Anelli o rifili recuperati, Svuota riuscito | 12 |
| Sformo | Raggio maggiore del toro negativo | 72 |
| Sformo | Contatto impossibile nel canale fra i raccordi | 103 |
| Sformo | Cono esaurito al contatto con la calotta | 44 |
| Sformo | Polo della calotta ripiegato | 16 |
| Svuota | Parallela interna ripiegata | 16 |
| Sformo | Limite della legge del canale | 5 |
| Sformo | Giunzione triangolare non supportata | 7 |
| | Totale | **275** |

Per i raccordi trasversali di raggio R con asse a quota z, raggio
assiale V al neutro z₀ e angolo a si valuta
M = V − (z − z₀) tan(a) − R/cos(a) nel caso toroidale.
Nell'ordine inverso il canale richiede
0 < g₀ = (R + (z − z₀) sin(a) − V cos(a))/cos²(a) < R.
Nel campione 55 casi hanno g₀ negativo e 48 hanno q₀ = R − g₀
negativo. Quattordici riscontri riguardano il canale quadrangolare
con sezioni circolari NURBS su cilindro e piano, anche se sul pezzo
esiste un'altra giunzione non supportata. L'esito riguarda lo stesso
schema di contatto, senza assimilare al toro la pezza triangolare.

Sulla calotta si orienta l'angolo b verso la base considerata
(b = a in alto e −a in basso). Il raggio al contatto è
ρ = V − (z − z₀) tan(a) − R sin(b) tan(b).
Per δ = ρ − R cos(b) si controlla che
δ + R (1 − sin(b))/cos(b) superi sia zero sia √2 δ.
Questi criteri riguardano la calotta con i tre lati tangenti.
L'arresto fra cono e cilindro senza calotta richiede il massimo descritto
sotto. Nel CSV q e g dei testimoni di ripiegamento della parallela
indicano la latitudine e cos(φ) + sin(φ) − 1 sulla calotta esterna.

**Limiti risolti.** Per 23, 398, 2042, 2196 e 2315 il moto normale della
sezione del canale si invertiva internamente con la cubica.
Il CSV riporta ora i volumi ottenuti con la legge polare.
Gli esempi di Jacobiano negativo sulla vecchia legge, rispettivamente
−0,179136, −1,936560, −1,978781, −0,745351 e −0,412698,
restano riproducibili dai dati precedenti al recupero.
Nella versione af2468a per 75, 342, 403, 912, 2098, 2192 e 2205 rimaneva una pezza triangolare
fra due raccordi trasversali e uno assiale di raggio diverso. Non è un
rettangolo con guida circolare. La costruzione descritta sopra risolve questi sette casi.

### Parallela interna della calotta

In tutti i 16 casi e nei 3 aggiuntivi la parallela interna regolare della
calotta non è costruibile con lo spessore richiesto. Per una parametrizzazione
S e normale uscente N si considera S − tN. Con le forme fondamentali I e II
(il segno di II è dato da N · Sᵢⱼ), il rapporto orientato delle aree vale
det(I + t II) / det(I). Un valore negativo all'interno prova che si è
superato un punto focale. Ridurre lo spessore oppure cambiare la topologia
della parete. Non è una prova che sia impossibile un guscio con altri rifili.

Il recupero in fk_shell_draft verifica le tre isoparametriche intere e la
rete della calotta prima di cercare il testimone. Un campionamento senza
testimoni non dà mai il via libera. Restano le verifiche di CapOffsetSurface.
DraftShellFoldedCap copre un'inversione interna e una vicina al polo in
due pose rilette. DraftTopCapCurvature verifica entrambi i lati della soglia.

### Anelli di raccordi con sezioni razionali

Recuperati i semi 756, 1575, 1846 e 2360. Sul primo, prima privo di un
volume di riferimento, l'integrazione indipendente di sezioni e flussi dei
quattro canali dà 5 180,941784 mm³ contro 5 180,941781 del guscio.
DraftCircularBandChannels controlla anche le sedici tangenze.
DraftCircularBands verifica due anelli sullo stesso solido e il cambio di
segno del raggio maggiore. I semi 124 e 2101 restano oltre tale limite.

Il percorso per gli anelli in fk_draft_band richiede rettangoli interi su
appoggi incidenti e un anello chiuso fra facce selezionate. Controlla la
sezione razionale, le direzioni e i coefficienti di ogni tratto di Bézier.
Sulla guida curva il polinomio della distanza quadratica dall'asse deve
restare nella fascia della risoluzione lineare esistente. Questo certifica
la rappresentazione entro la precisione del modello, non l'identità
simbolica fra una cubica approssimata e un cerchio. Gli appoggi determinano
cilindri, tori e curve analitiche. Rimangono gli stessi vertici e gli stessi
accoppiamenti. Si rigenerano entrambe le curve UV e si ricontrolla la B-rep.

### Rifili del cono

Recuperati 433, 612, 827, 1171, 1233, 2179, 2682 e 2893. Per il 612 un
arco di arresto così corto da essere rappresentato da un segmento sembrava
una seconda generatrice. In fk_offset si verifica la direzione rispetto
all'asse del cilindro. Per il 1171 e il 2893, quando fallisce il rifilo,
si ricava la sezione circolare dai supporti piano e cilindro ortogonali,
dal verso e dagli estremi. La proiezione della vecchia spline poteva
invertirsi durante il passaggio a una sezione conica molto piccola.

Negli altri casi si orienta l'asse verso l'apice. Siano a il semiangolo
positivo, r il raggio trasversale, R il raggio conico alla quota dell'asse
del cilindro e m il coseno fra le due radiali di contatto. Alla quota
−r sin(u) rispetto a questo asse, il bordo del cilindro ha ascissa
X = R − r/cos(a) + r cos(u) e il raggio del cono è
ρ = R + r sin(u) tan(a). Sul settore utile occorrono ρ > 0 e X > mρ.
Quando il contatto originario supera l'apice, il massimo di X − mρ è

    (1 − m) R − r/cos(a) + r √(1 + m² tan²(a)).

Se il massimo è negativo, nessun bordo di questo settore può sopravvivere.
Se è positivo si verificano le due radici nel dominio, la sezione e gli
appoggi prima di ripristinare il tratto residuo fra le radici. Nel caso
827 i tratti sono due sullo stesso cilindro. La cucitura e i controlli
della B-rep restano obbligatori. Svuota identifica il secondo fianco di
ciascun tratto dal cilindro incidente e dalla doppia tangenza. Il bordo
d'intersezione curva usa il normale fit del kernel alle tolleranze vigenti.
È analitica la scelta del tratto, non la rappresentazione polinomiale di
ogni curva 3D.

DraftConeEndTrims controlla anche la discendenza delle facce. Con
DraftConeEndPentagon il piano obliquo tronca l'estremità opposta del
raccordo. Le verifiche includono due pose rilette, volume per sezioni,
tangenze ai fianchi e raggi ai due lati della soglia. Resta fuori da
questa costruzione l'arresto con un piano aggiuntivo sul vertice obliquo
stesso. Una prova con il raccordo sul vertice a 135° è stata rifiutata.

### Confronti ripetuti per ciascuna delle tre modifiche

In Linux, rispetto a db41e4c, nessun cambio di stato o di volume alle cifre
registrate sui risultati già costruiti da rb [0,4200), sh5 [0,3000) e
sh2 [0,3000). Compresi i casi VOLUME, che i programmi segnalano come
discordanti dal loro integrale. I rifiuti di rb scendono da 319 a 306.
I due programmi di Svuota recuperano gli stessi 12 semi. Ora riportano
266 rifiuti l'uno, cioè i 263 residui della lista più le tre righe POSA
prima contate a parte. Restano separati i 44 casi sorgente e i due esclusi.

| Programma originale | esatto | valido senza riferimento | VOLUME |
|---|---:|---:|---:|
| rb | 3 018 | 783 | 37 |
| sh5 | 2 258 | 128 | 302 |
| sh2 | 2 517 | 128 | 43 |

L'unica nuova riga VOLUME è il 433 in sh5. Il valore stampato è
2 374,908388 mm³ in entrambe le pose. Il programma originale integra
fino a 2 374,909094. Dividendo l'integrale anche al passaggio
fra fianco interno e arco esterno della bocca, a quota
H − R + (R − t) sin(a) + √(t (2R − t)) cos(a), si ottiene
2 374,908388. Anche sh2 lo accetta. Nessun programma originale è stato
modificato. Il confronto aggiuntivo per i 12 recuperi e per i 13 di rb
è in [volumi per seme](svuota-275-volumi.csv). La colonna dello scarto
usa i valori stampati. Lo zero indica accordo alle cifre disponibili.

Su cinque pose con rilettura restano 4 576 successi su 6 480 e 36 su
72 in controprova, senza stadi persi o modificati. Confermati i 198 pezzi
in due pose. I pannelli Qt hanno ricostruito e riletto due anelli da otto
pezze e il successivo guscio chiuso. Stesso volume nel kernel diretto,
dal pannello e dopo riapertura, 8 565,011186274 mm³ contro 8 565,01110809
per sezioni. Scarto relativo 9,13 × 10⁻⁹. Fallisce il controllo assoluto
aggiuntivo di 10⁻⁵ mm³ sul nuovo esempio. La discrepanza resta aperta.
Riusciti anche il controllo del raggio costante e quello del guscio con
modifica del raccordo, annullamento e riapertura.

## Stabilità dei bordi del 27 dicembre

La [verifica per stadio](consolidamento-kernel.md#verifica-per-stadio-del-27-dicembre) descrive le direzioni ricavate dai due supporti piani, la generatrice analitica fra piano e cono e la distinzione fra interferenza e limiti del kernel. I casi su prismi forati o con risalto appartengono alla matrice di consolidamento e non ai 66 svuotamenti della campagna precedente.

Confronto con `80420a5` dopo entrambi gli interventi, per singolo seme e per i due volumi stampati. Nessun successo perso, nessun cambio di diagnosi o di volume. Confermati 1.997 risultati su 2.200 in rb, 534 su 600 in sh, 3.825 su 4.200 in rb esteso e 2.676 su 3.000 in sh5. I totali comprendono casi senza integrale noto e segnalazioni di volume preesistenti. Nelle due serie estese la sonda generica classifica direttamente come esatti 3.013 e 2.248 risultati.

In 68 gusci chiusi cambiano gli estremi stampati per lo spessore stimato dai piani tangenti della mesh. Riverifica su tutti i 110.547 punti tessellati delle facce interne riconosciute dalla sonda. Riportando ogni punto lungo la normale dello spessore richiesto, il massimo scarto dalla superficie di supporto più vicina è 9,5 × 10⁻⁸ mm. Per il seme 997 la stima massima da mesh passa da 0,47049 a 0,47217 mm. Lo scarto sul supporto è 4,4 × 10⁻¹⁰ mm su 1.293 punti. È una verifica campionata, senza certificazione continua delle distanze sulle facce rifilate.

## Verifica dei 66 svuotamenti

Il confronto parte da 4950212. [Tabella dei 66 semi](sformo-svuota-66.csv) con parametri, rifiuto iniziale, riferimento indipendente e volumi rilevati. Le maschere dei bordi alti e bassi seguono x minimo, x massimo, y minimo e y massimo. Per i verticali l'indice è 2i+j con i e j pari a 0 sul minimo e 1 sul massimo. La colonna Controllo ripete la prima posa della prova specchiata. Le sonde emettono i volumi a sei decimali.

| Costruzione interna | Recuperi |
|---|---:|
| Mitra fra cilindri | 18 |
| Canale interamente esaurito, anche con apertura | 23 |
| Canale regolare, anche con apertura | 8 |
| Solo canale sull'apertura | 10 |
| Arresto con settore sul cono | 3 |
| Arresto con settore sul cilindro minore | 4 |
| **Totale** | **66** |

### Arresto lungo il percorso

Il raggio residuo q−t ha una radice semplice interna nei semi 90, 562, 995, 1253, 1497, 2336 e 2483. Oltre lo zero il prolungamento completo della superficie si ripiega. Si divide in coordinate omogenee alla radice isolata della cubica, tenendo solo il settore positivo. Si restringe allo stesso intervallo anche il polinomio che controlla il segno del Jacobiano. Il lato nullo è il polo della pezza, senza bordo di lunghezza zero. Non occorre un nuovo tipo di superficie.

* Se resta il lato del cono, il cerchio di contatto sostituisce la vecchia cucitura fra cono e cilindro. Le due isoparametriche si chiudono sul bordo comune al cilindro e al piano.
* Se resta il lato opposto, si ricostruisce il cilindro minore con i suoi due arresti, oppure con un arresto e un taglio su un altro fianco. Nel seme 995 questo taglio incontra un secondo cono prima di raggiungere il piano. I supporti sono analitici o razionali. Come per le altre mitre, il rifilo non razionale usa il fit alla precisione del kernel. Sul piccolo cilindro interno il budget della curva UV si riduce col raggio per controllare anche la rotazione della normale.

Il controllo di volume integra solo le sezioni di raggio positivo. Raddoppiando gli intervalli da 1.600 a 3.200 la variazione massima sui sette riferimenti è inferiore a 3·10⁻⁸ mm³. Il test permanente include questi sette casi e i due lati della soglia di spessore di 1 mm. Sul prisma pentagonale si sottrae esattamente il cuneo del quinto fianco, integrando il quadrato del cateto affine in quota. Le verifiche di tangenza sulle curve restano campionate. A 0,999 mm si richiedono costruzione, volume e tangenza della parete residua.

### Campagne Linux

| Serie | Prima | Dopo | Successi persi | Volumi precedenti cambiati nei log |
|---|---:|---:|---:|---:|
| rb [0,2200) | 1989 | 1997 | 0 | 0 |
| sh [0,600) | 516 | 534 | 0 | 0 |
| rb [0,4200) | 3803 | 3825 | 0 | 0 |
| sh5 [0,3000) | 2595 | 2676 | 0 | 0 |

Ripetute le due serie brevi dopo ciascun intervento. Sono inclusi i successi che la vecchia quadratura etichetta VOLUME. Per i 22 nuovi sformi e gli 81 nuovi svuotamenti, compresi i 15 che prima si fermavano già a Sformo, si confrontano le due pose e la controprova specchiata con i riferimenti indipendenti per sezioni e flusso. Massimo errore relativo 5,58·10⁻¹¹ su rb e 3,73·10⁻⁹ su sh5, con soglia 10⁻⁷. Per la mitra vale il disco tagliato da entrambe le corde anche quando la sezione successiva raggiunge l'apice.

### Verifica della versione d538f72

* Linux Release, compilazione completa. CTest 304 superati su 305 registrati. Il test OpenGL saltato in modalità senza schermo è passato a parte su Wayland. ASan e UBSan mirati su proiezione, apice e canali. Mappa architetturale rigenerata e verificata.
* Pannelli Qt automatizzati in modalità senza schermo e su Wayland. Sformo con conferma e rilettura, Raccordo 12 sul solo E2 e rigenerazione della sequenza di Mouse fino a Raccordo 14. Taglio 11 produce 25 facce, senza anomalie rilevate da checkBody prima e dopo rilettura senza mesh.
* Audit di 23 copie PRT e 377 funzioni. Confronto con 4950212, 22 documenti invariati, nessuna variazione dei volumi confrontabili. Mouse con riferimenti originali passa da otto errori a quattro, il primo in Spessore 1. L'audit restituisce 1 perché registra anche i miglioramenti come differenze. Gli errori complessivi scendono da 22 a 18. Scatola 17/17. Originali invariati.
* Nessuna verifica nativa su macOS o Windows. I controlli Qt su Linux sono automatizzati.

### Rifiuti e limiti

Il prolungamento a raggio negativo è geometricamente inammissibile. Un arresto con più zeri, un contatto degenere o un insieme di appoggi non riconosciuto resta fuori dalla ricostruzione verificata. I 19 rifiuti di Svuota già presenti prima dei 66 rimangono separati (207, 359, 368, 378, 474, 498, 504, 935, 1105, 1271, 1761, 1816, 1889, 1896, 2138, 2715, 2743, 2756 e 2879). Un errore di convergenza o un controllo inconcludente di regolarità non dimostra l'impossibilità di costruzione.

Su rb 433 il percorso sperimentale esterno a raggio costante restituisce più gusci. Con lo sformo conico il raccordo è assente anche al contatto sulla base larga. Il 28 dicembre il controllo del massimo della sezione ha permesso di sopprimerlo e recuperare il seme nel percorso conico. Non è stato cambiato il significato di Sformo né il suo metodo predefinito.

## Mouse, Taglio 11 dopo il solo E2

Sul documento in memoria con Raccordo 12 limitato a E2 di Taglio 9 (R2, propagazione attiva), il primo campione del tratto non coincide con il punto di entrata. Il controllo della corda usa adesso gli estremi rifiniti e misura ogni intervallo della cubica sullo stesso bordo, con parametro monotono. Al vertice comune a due facce, due pezzi consecutivi dello stesso segmento possono seguire un solo spigolo incidente. Entrambi devono rientrare in edgeTolerance. Nessun punto viene spostato. Il controllo dello scarto resta campionato.

Rigenerazione Qt sulla copia con E2 solo riuscita fino a Raccordo 14 incluso. Spessore 1 rifiuta ancora 1,5 mm sulla faccia 17 per il limite di curvatura segnalato di 0,1166 mm. Il PRT di partenza è rimasto invariato. Test in memoria sul passaggio al bordo a 0,999 e 1,001 µm e controprova del volume della divisione nelle due pose. rb [0,2200) e sh [0,600) invariati sui successi.

## Svuotamento con due cilindri a mitra

Recuperati 18 dei 66 rifiuti. La cavità si ricostruisce dalle intersezioni dei piani arretrati, con associazione dei raccordi alla coppia di supporti di origine. Quando i due cilindri hanno una cucitura diretta, una sfera nel prisma ausiliario introdurrebbe una faccia estranea. Si sceglie la sezione del cono interno con raggio pari al doppio di quello trasversale residuo e si raccordano prima gli spigoli trasversali. Il neutro ausiliario conserva asse e pendenza del cono finale. Il risultato deve superare il controllo dei supporti e dei bordi.

Quando il raggio residuo è negativo alla quota di contatto e la sezione si restringe verso la testa, le due generatrici finiscono all'apice. Fra l'apice e l'inizio della mitra rimane lo spigolo vivo. La bisettrice taglia i cilindri lungo un'ellisse. Si ricostruiscono i due tratti dagli estremi topologici, anche quando il piano di testa intercettava il raccordo iniziale. Si mantiene il rifiuto alla degenerazione del tratto. Resta distinto il caso di un cono assente anche sulla base larga.

Volumi indipendenti per sezioni con disco del cono tagliato da entrambe le corde, confronto nelle due pose. Il test permanente verifica anche i due versi di costruzione, le tangenze, la riflessione e ±0,001 radianti attorno alla soglia esterna e interna. Su rb [0,2200) e sh [0,600) otto successi in più per serie senza perdere o cambiare i volumi riusciti.

## Svuotamento dei canali variabili

Altri 41 recuperi sui 66. Il riconoscimento usa i quattro supporti adiacenti e verifica gradi, nodi, poli e pesi della superficie razionale sulla stessa finestra di parametrizzazione. Per il raggio locale q e lo spessore t, le sfere interne hanno gli stessi centri e raggio q−t. Lo spostamento del neutro ausiliario conserva il cono e porta il suo raggio di riferimento al valore del cilindro minore ridotto. Il cilindro maggiore e quello minore perdono entrambi t. La differenza fra i raggi rimane invariata lungo la traiettoria.

Quando q−t è positivo si verifica la rete completa anche dopo la ricostruzione. Se è sempre negativo, si ricostruiscono gli appoggi residui. Se il raccordo è sull’apertura lo rifila la sottrazione della cavità. I segni si controllano suddividendo i polinomi in base di Bernstein. Per il confronto indipendente si integra il flusso sul cerchio di contatto, limitando la striscia di integrazione ai fianchi e al cono della cavità sulle aperture. Verifica nelle due pose entro 10⁻⁷. Su rb [0,2200) e sh [0,600) nessuna perdita o variazione dei volumi già riusciti e otto nuovi successi di Svuota nella seconda serie.

## Raggi diversi dopo la versione 1e75756

### Esito sui 570 rifiuti

La classificazione riguarda esattamente i 156 limiti con i verticali per primi e i 414 con i trasversali per primi della serie rb [0,4200). I vincoli indicano un impedimento alla costruzione specificata, senza escludere una diversa topologia o una legge diversa del raccordo. I limiti del kernel restano rifiuti.

| Gruppo | Risolti | Vincoli geometrici | Limiti del kernel |
|---|---:|---:|---:|
| Arresto piano | 191 | 10 | 0 |
| Mitra di due cilindri sul cono | 83 | 23 | 0 |
| Toro trasversale | 110 | 108 | 8 |
| Superfici spline già presenti | 0 | 0 | 32 |
| Rifili da ricostruire | 0 | 0 | 5 |
| **Totale** | **384** | **141** | **45** |

* In 10 arresti e 23 mitre il cono termina prima del contatto imposto. Dei 108 canali esauriti, 63 hanno g₀ ≤ 0, 43 hanno q₀ ≤ 0, altri due presentano entrambi i fenomeni in vertici distinti. Verifica diretta dai parametri. Per θ orientato verso la testa e quota del centro del cilindro grande Δz rispetto al neutro, g₀ = (R + Δz sin θ − r cos θ)/cos² θ e q₀ = R − g₀.
* In sette casi (23, 532, 711, 1784, 2646, 3618, 4084) il controllo dell’inviluppo non garantisce la regolarità. Il seme 232 supera il controllo del canale ma ha anche una calotta non riconosciuta. Altre 32 configurazioni coinvolgono superfici già prodotte come B-spline, comprese due catene chiuse (3066 e 4077). Manca una ricostruzione esatta delle generatrici e delle loro tangenze a partire da quelle pezze. Approssimarle con cilindri e tori cambiando i supporti originali non è una soluzione verificata.
* Nei semi 827, 1065, 1233 e 3119 il raggio residuo è negativo alla quota del contatto inferiore. Resta da determinare la porzione del cono che sopravvive al taglio oppure sopprimerla. Il solo segno alla quota di contatto non dimostra l'impossibilità di costruire il pezzo. Nel 3230 si inverte un bordo dell'arresto doppio. Restano cinque limiti di cambio di topologia.
* I sei limiti con raggi uguali del rapporto precedente rimangono fuori dal gruppo dei 570.

### Verifica numerica

Le sonde originali restano invariate. Si confrontano per seme e nelle due pose tutti i successi della base, compresi quelli segnalati come VOLUME dal riferimento precedente. La nuova verifica usa le sezioni e i flussi delle singole costruzioni, senza richiamare l'integrazione di massa del kernel. I confronti sui log usano i sei decimali emessi dalle sonde. I test C++ usano la precisione interna.

| Campagna | Prima | Dopo | Successi persi | Volumi precedenti cambiati |
|---|---:|---:|---:|---:|
| rb [0,2200) | 1784 | 1989 | 0 | 0 |
| sh [0,600) | 490 | 516 | 0 | 0 |
| rb [0,4200) | 3419 | 3803 | 0 | 0 |
| sh5 [0,3000) | 2500 | 2595 | 0 | 0 |

I 161 sformi in più nella controprova sh5 consentono 95 svuotamenti ulteriori. In 66 casi Svuota rifiuta il risultato. Rimangono anche i 19 rifiuti precedenti, quindi 85 in totale. I due nuovi svuotamenti su canali, 232 chiuso e 1320 aperto, sono verificati riducendo il raggio della sfera di contatto dello spessore e mantenendo i centri. I numeri dei semi si riferiscono alla singola campagna.

### Mouse

Per Raccordo 12 è stato selezionato esclusivamente E2, con propagazione tangente. Il raggio è misurato su 99 sezioni di ciascuna delle 16 pezze generate dagli spigoli, isolate con la genealogia. Il cerchio passa per tre punti di ciascuna sezione. A R2, in posizione originale, ruotata e specchiata con rilettura, lo scarto massimo misurato è inferiore a 1,2·10⁻¹⁰ mm. Su 3168 coppie di punti per posa la distanza massima fra i supporti è inferiore a 1,8·10⁻⁹ mm e la differenza in norma fra le normali è inferiore a 1,8·10⁻⁸. Sono misure campionate. Sul nodo di piega vale il settore delle normali descritto sotto.

### Verifiche finali su Linux

* Riferimenti indipendenti per tutti i successi, errore relativo massimo inferiore a 1,15·10⁻⁹ su rb e 5,45·10⁻⁸ su sh5, entro 10⁻⁷. Sulle tre pose dei soli recuperi i massimi sono inferiori a 6,41·10⁻¹⁰ e 1,24·10⁻⁸. Tutti i 384 sformi aggiuntivi e i 95 nuovi svuotamenti riescono anche dopo riflessione e rilettura. Gli altri 66 arrivano a Svuota anche in riflessione.
* Build Release con 10 processi. CTest completo in 652,87 s, 304 superati, zero fallimenti, un solo test saltato. La prova OpenGL `forgecad_overlay_uniform_tests` passa separatamente su Wayland.
* Pannelli Qt provati automaticamente fuori schermo e su Wayland. Raccordo sul solo E2, Sformo su mitra e canale, conferma e rilettura senza mesh salvata. Cinque nuovi test superati anche con Clang ASan, UBSan e rilevamento delle perdite. Mappa rigenerata e verificata, 1016 file, 15384 relazioni.
* Audit di 23 copie con identità SHA-256, 377 lavorazioni. 22 documenti invariati, nessuna variazione di volume dei solidi confrontabili. Il confronto esce con codice 1 per la differenza su Mouse. Gli errori su Mouse passano da 9 a 8, da 23 a 22 nell'insieme dei documenti. Raccordo 12 produce la lamina di 25 facce, il primo errore residuo è Taglio 11 per un tratto di proiezione che segue un bordo solo in parte. Il controllo automatico dei documenti lascia le selezioni salvate inalterate. Scatola 17/17, 19 documenti completi su 23.
* Nessun test nativo su macOS o Windows. Nessuna prova manuale con il mouse fisico.

Nella cartella locale `forgecad-release/verifica-sformo-v9`, `sformo-570.csv` e `controprova-sh.csv` riportano le righe per seme. `class9` rigenera le tabelle dai log e controlla i recuperi specchiati. `checkfinal` confronta le campagne complete e genera `rifiuti-rb.csv` e `rifiuti-sh.csv`. Le cartelle di build non sono versionate.

## Raccordo su una piega del loft

Base `1e75756`. Mouse, Raccordo 12, solo E2 di Taglio 9 a 2 mm, propagazione tangente attiva. In memoria la faccia superiore presenta due salti delle normali al contatto (circa 0,00136 e 0,00142 in norma). Dopo il fallimento delle costruzioni ordinarie si continua la direzione dei piani di sezione sui nodi. Quando Newton attraversa una piega aperta dal lato dell'offset si vincola il contatto al nodo e si cerca la normale fra le due normali unilaterali. Entrata e uscita separano i tratti del fit. Si conserva il raggio. La tangenza sulle falde regolari si estende al settore delle normali sulla piega, dove manca un unico piano tangente. La superficie finale segue le tolleranze originali del fit B-rep.

`BlendInclinedCrease` controlla sezione circolare, contatti, normali e rilettura in tre pose, per due inclinazioni. Rimane il rifiuto della diversa configurazione di `BlendMouseInternalNormalJump`. Il corpo di Taglio 9 è una lamina, priva di volume. A 1,99, 2 e 2,01 mm in tre pose si ottengono 25 facce, senza errori di validità o triangolazione. Ricostruzione Qt su copia con E2 solo, Raccordo 12 riuscito. Il successivo Taglio 11 si arresta su una proiezione che segue il bordo solo in parte. E12 escluso dalla prova. rb [0,2200) e sh [0,600) invariati.

## Arresti piani fra raccordi di raggio diverso

La faccia triangolare o quadrilatera con un arco e una generatrice chiude il secondo raccordo sul primo. La si riconosce solo per incidenza e tangenza al medesimo fianco. Anche se compare nella selezione dei fianchi, resta una chiusura ortogonale all'asse dell'arco. Il nuovo piano passa per il contatto comune fra cono, cilindro e fianco, calcolato direttamente. Occorre un raggio positivo al contatto.

`DraftUnequalPocketStops` prova i due ordini, arresti singoli e doppi, i due lati della quota limite del piano neutro e tre pose rilette. Nella sezione con verticale eseguito per primo, siano ρ il raggio residuo e p,q gli arretramenti trasversali oltre il fianco. Al rettangolo rifilato si somma (p+q)ρ − pq + max(0,p−ρ)max(0,q−ρ) − (1−π/4)ρ². Con i trasversali per primi si sottrae (1−π/4)ρ² solo dalla quota di contatto in su. Integrazione indipendente entro 1e−7 relativo su 191 tasche recuperate fra i 4200 semi. Il vecchio riferimento segnala anche il 1809, dove la sezione con arresto dà 51118,364613 contro 51118,453626 della formula di intersezione diretta. rb [0,2200) +105, sh [0,600) invariato. Nessuna perdita o variazione fra i successi precedenti.

## Mitra di due cilindri sul cono

Su due trasversali uguali la cucitura incontra la bisettrice quando dx + r cos(t) = m ρ(t), con m pari al coseno del semiangolo fra le normali trasverse. La sezione del cono ha raggio ρ. Si valuta la radice con il semiangolo alla partenza tangente e si rifila la curva entro il budget già usato per il raccordo misto. Se la testa interviene prima si chiude con un arco di cerchio sul cono. Nel verso opposto si ripristina l’ellisse fra cilindri. Le estremità sono determinate dai bordi incidenti.

`DraftUnequalConeMitre` verifica entrambi i cambi, a ±0,001 radianti dalla soglia, su tre pose rilette. Controlla le sei generatrici tangenti e il volume per sezioni di disco tagliate da due rette. Sui 4200 semi si recuperano 83 pieni verificati per sezioni. In 23 il cono non raggiunge la generatrice iniziale, per cui la costruzione con i tre raccordi è impossibile. Restano distinti i limiti relativi al cambiamento della topologia. rb [0,2200) +38 e sh [0,600) +25, senza perdite né variazioni sui successi precedenti.

## Toro trasversale e raccordo a raggio variabile

Con il trasversale grande R eseguito per primo, l'altro raggio r può proseguire dal verticale sulla testa. Dopo lo sformo la sezione del cono al contatto impone alla sfera un raggio q₀ che in generale differisce da r. In questo caso un toro a raggio minore costante non garantisce le quattro tangenze.

**Scelta geometrica.** Si conservano il cono, il fianco, entrambi i cilindri e il raggio r sul cilindro minore. Si sostituisce il solo toro intermedio con un inviluppo di sfere. È una scelta di raccordo G1, non univoca. Con origine sul centro neutro del cono e Z verso la testa, il centro P della sfera è all'intersezione delle parallele dei due appoggi. Il gioco g = R − q è una cubica di Hermite con valori g₀ = R − q₀, g₁ = R − r. All'ingresso P′ è assiale, all'uscita è parallelo all'asse del cilindro minore. Si parametrizza l'arco per tangente del semiangolo con rapporto min(g₁/g₀,(g₁/g₀)^(3/4)), attenuando la pendenza in espansione. Questa legge è parte della scelta geometrica.

La seconda intersezione della retta nel piano caratteristico con la sfera unitaria fornisce la normale N. Si sviluppa P+qN esattamente in forma razionale di grado (2,17), senza interpolare campioni. I quattro bordi sono isoparametrici. Si controllano in Bernstein i pesi, g, q, la velocità e il segno di |P′|² − q′² − q(q″+P″·N) per escludere un ripiegamento locale. Il controllo è sufficiente e può respingere un caso regolare.

`DraftCircularChannel` controlla le quattro tangenze e il volume su tre pose rilette, compresi i due lati dell'esaurimento della sezione. Il riferimento integra il flusso sul cerchio caratteristico in coordinate polari, indipendentemente dai poli e dal calcolo di massa del kernel. Sui 226 casi del gruppo si recuperano 110 volumi verificati, incluso il 254 con una calotta su un altro vertice. In 108 si annulla o cambia segno almeno uno dei raggi necessari al contatto. In sette manca la garanzia di regolarità, in uno rimane una calotta non gestita. rb [0,2200) +62, sh [0,600) +1, nessuno dei precedenti successi perso o cambiato.

## Triangolazione del parallelo sul cono

Il seme sh5 2990 arriva a Svuota dopo il recupero della mitra. Nella posa specchiata le oscillazioni ammesse della SP-curve di un arco coassiale creavano in UV un triangolo quasi piatto che scavalcava l'arco in 3D. A parità di B-rep (1628,013995 mm³), il volume della triangolazione era 1645,084743 mm³. Si usa la quota costante del parallelo nel poligono UV solo se coincidono asse e raggio della sezione e ogni campione rispetta la risoluzione. Restano invariati i punti 3D condivisi. La mesh specchiata dà 1627,856189 mm³.

`DraftMitreConicalParallelMesh` riproduce il superamento della freccia prima della correzione. Controlla in tre pose la distanza dei baricentri dal cono, la chiusura del solido e i volumi esatto e triangolato con le soglie originali. Ripetuti rb [0,2200) e sh [0,600), esiti e volumi invariati.

## Verifica delle operazioni successive e dei rifiuti di Sformo

Base di confronto `a30fa6c`. Sonde e risultati per fase nella cartella locale `forgecad-release/verifica-sformo-v8`. Gli intervalli dei semi escludono l’estremo superiore.

### Raggi e classificazione

`RayQuery::resolve` scartava una faccia se l’intersezione o la classificazione falliva. Ora propaga l’errore. La preparazione facoltativa della cache può ancora riprovare il calcolo diretto. La selezione dell’app può segnalare un mancato colpo senza restituire la parete dietro.

La parallela conserva la parametrizzazione della base. Per ogni sottopezza si restringe il polinomio della normale con la polarizzazione quadratica. La massima norma dei coefficienti maggiora la lunghezza, la minima proiezione su un asse unitario la minora. Se la proiezione non è positiva si usa il box della base ampliato di |d|. Le celle di Bézier delimitano la ricerca. Newton usa posizione e derivate della parallela analitica.

`ray.cpp` aperto e chiuso, con e senza sformo, non registra errori di distanza, presenza o classificazione. Prima erano sbagliate 172 distanze su 200 verso l’angolo sformato e fallivano 333 classificazioni su 333 per ciascun guscio. `DraftTrayRayAndClassifier` confronta anche l’ID della faccia e la distanza con bersagli in coordinate fisiche, in posa originale, ruotata e specchiata dopo rilettura. Verifica volume, tangenze e i due lati della parete. Ripetuti rb [0,2200) e sh [0,600) senza perdite né variazioni dei volumi precedenti.

### Booleane e sezioni

La ricerca fra superfici suddivide la base della calotta con limiti sull'intera parallela. Per i punti iniziali conserva le coordinate UV della cella e valuta il supporto esatto. Le curve di intersezione seguono il tracciamento del kernel con il budget ordinario.

Su `ops.cpp` riescono foro verticale e obliquo, tagli a x = 1,7 e z = 1,4 e nervatura diagonale. `ops2.cpp` restituisce 12, 12 e 16 curve sui piani x = 1,6, diagonale e z = 1,4. `DraftTrayCutsAndSections` controlla per entrambe le vaschette, nelle tre pose rilette, che i punti di sezione appartengano a entrambi i supporti. Controlla la somma dei volumi dopo divisione orizzontale e le curve del foro sia sul cilindro sia sulla parete. rb [0,2200) e sh [0,600) invariati.

### Contorni e IGES

Nella vista laterale i meridiani di bordo sono contorni esatti anche per la parallela. La proporzionalità delle colonne dei pesi e la direzione degli scarti dei poli danno un controllo sull’intero lato. Si restituiscono i tratti rifilati, otto su otto nella prova lungo X. Per direzioni arbitrarie il kernel non genera ancora tutte le curve di silhouette. Le tavole usano la mesh per individuare i candidati, poi valutano il supporto per il contorno. Anche le parallele richiedono la precisione delle superfici libere.

[IGES 5.3 §4.146](https://paulbourke.net/dataformats/iges/IGES.pdf#page=549) ammette il supporto 140 per la faccia 510. Scrittura e lettura conservano la base 128, il versore indicatore al centro del dominio e la distanza firmata [§4.30](https://paulbourke.net/dataformats/iges/IGES.pdf#page=184). Sono escluse basi generiche o trasformazioni applicate direttamente all’entità 140. `DraftTrayIgesAndContours` controlla il contorno, il volume, la rilettura nativa nelle due modalità, lo specchio e la rotazione. Ripetuti rb [0,2200) e sh [0,600) invariati.

### Test concorrenti e memoria

I test IGES creano una directory temporanea esclusiva per chiamata. Sedici coppie concorrenti con OCCT hanno superato 32 prove su 32. In BlendTopContourWithSmallerFillet le allocazioni vive erano circa 10–11 MiB. La suddivisione ricorsiva produceva moltissime tracce distinte conservate da ASan. La visita iterativa mantiene ordine, profondità e criteri di arresto. Sul caso isolato con Clang ASan e UBSan il picco RSS passa da 16 400 940 a 1 165 800 KiB. La prima misura termina dopo l’asserzione riuscita con ptrace vietato a LeakSanitizer nel sandbox. La seconda termina regolarmente anche con la ricerca delle perdite. rb [0,2200) e sh [0,600) invariati.

### Spessore delle parallele

Si maggiorano i coefficienti dell'operatore di curvatura per intervalli nella quota angolare e nell'azimut. Se il primo limite non dimostra la regolarità si suddivide il dominio fino a certificarla, altrimenti si rifiuta. Il mancato certificato da solo non prova una singolarità. R2 in alto a 2° supera 0,8 e 1 mm, con limite vicino a 1,092 mm contro 0,794. Per la tangenza dopo STEP la curva parametrica sul cono a contatto con la parallela richiede la precisione del tracciamento.

`DraftTopCapCurvature` e `DraftShellResidualRounds` provano i due lati a ±0,001 mm, anche su 501 e 1043, e conservano i controlli ai vecchi limiti. rb [0,2200) e sh [0,600) invariati.

### Apertura senza sformo

Il ricostruttore dell'utensile di svuotamento ammette pendenza nulla. Distingue i raccordi longitudinali dai trasversali tramite il piano aperto e gli appoggi. Verifica assi, raggi, incidenze e basi prima di prolungare l'utensile. `DraftTrayStraightOpenRounds` copre le quattro reti richieste con tre pose, volume e tangenze a sei spessori da 0,5 a 2,5 mm inclusi 1,999 e 2,001. rb [0,2200) e sh [0,600) invariati.

### Raggio nelle reti miste

Sui solidi, nel percorso di Raggio a sezione circolare costante, l’intersezione degli appoggi traslati determina asse e raggio. Due piani con guida rettilinea producono un cilindro. Piano e cilindro coassiali con la guida circolare producono un toro se il raggio maggiore è positivo. I contatti hanno il parametro della guida. Nessuna ricerca per vicinanza. Il fit locale usato per i giunti non determina il tipo della faccia finale. Restano fuori lamine con parametrizzazione vincolata, leggi variabili, smussi e appoggi generici.

`DraftRollingMitres` controlla volume per sezioni e tangenze nelle tre pose, con uno o due vertici raccordati in una rete di mitre. Il controllo della palla rotolante in `test_blend` verifica almeno due contatti, usando generatrici e paralleli sui supporti analitici e le isocurve originali sulle spline.

rb [0,2200) da 1616 a 1784 riusciti. Per i 18 segnali VOLUME, incluso il 911 già noto, la quadratura con la legge della calotta e la propagazione dei bordi conferma i volumi entro 1e-7. sh [0,600) da 467 a 490, incluso il 455 verificato per sezioni (13448,631851 mm³). Nessuna perdita sui casi precedenti. I nuovi sformi portano anche altri sette casi al rifiuto in Svuota.

### Secondo sformo e motivi di rifiuto

Il secondo sformo ricava il contatto già inclinato del toro dalla latitudine del vecchio cono. Per la calotta verifica la rete razionale, i pesi, l’asse, il raggio, i tre vertici e gli appoggi adiacenti prima di ricostruire la pezza con la nuova inclinazione. `DraftRollingMitres` inverte il segno e confronta ancora con il volume diretto. `DraftTorusMajorLimit` controlla il contatto e i due lati a ±0,0001 rad dalla soglia.

Per la topologia corrente il raggio maggiore deve essere positivo, il cono deve raggiungere il contatto e il polo della calotta deve restare regolare. Sono vincoli sulla costruzione richiesta. Un’altra rete con consumo o sostituzione di facce richiederebbe una regola geometrica ulteriore. Un toro trasversale creato raccordando prima la sommità, una giunzione a raggi diversi con appoggi non coassiali e una pezza libera non certificata sono invece limiti di copertura. Anche fit, mancata convergenza e inversione di un bordo nel rifilo non dimostrano l'impossibilità geometrica. Il messaggio generico del toro non dichiara più esaurito il raccordo. rb [0,2200) e sh [0,600) invariati rispetto al punto 9.

### Caso 2983 emerso nella controprova

Sulla piccola sezione conica interna il bordo rettilineo rispettava lo scarto di posizione ma la normale deviava di circa 8,4e-6. Cambiare soltanto il riferimento della primitiva di Green stabilizzava il volume senza correggere il contatto. Questa variante è stata scartata. Per un'apertura singola si verifica prima che piano e cono abbiano gli assi e la distanza di tangenza. Se la generatrice ha perso la tangenza si prova a ricostruire la cavità dagli appoggi, controllando di nuovo il risultato.

Il volume passa da 1795,976109 e 1795,976315 nelle due pose a 1795,977004 mm³. Il riferimento per sezioni è 1795,977005. `DraftShellSmallConeSection` verifica il volume e la tangenza in tre pose con rilettura, allo spessore originale e a ±0,001 mm dalla scomparsa della sezione sul fondo. Nessun cambiamento nelle sonde rb [0,2200) e sh [0,600).

### Compatibilità dei rifili dopo Raggio

La prima applicazione delle primitive analitiche anche ai contorni lisci cambiava le isocurve di rifilo. Fallivano BlendJunctionSaddle e BlendClosedPlanarTangentContourUsesLocalTrims, cambiavano le dipendenze in Parallelepipedo e la topologia in L407-P3. I rami analitici sono ora circoscritti alle reti con calotte o tagli a mitra. Entrambi i test passano invariati. Le prove mirate sui due PRT ripristinano l’estensione e la topologia precedenti. Ripetuti rb [0,2200) e sh [0,600) senza perdite.

Nel confronto esteso cambia un successo sperimentale, il seme 4077. Era già rifiutato in `a30fa6c`. Con quattro verticali raccordati e il bordo del fondo propagato su un contorno tutto tangente resta un limite di Sformo. La costruzione con supporti analitici è possibile, ma resta da conservare la parametrizzazione dei rifili per questa famiglia.

### Catene con guide analitiche e libere

Su CT0578 il Raccordo 36 di indice 35 contiene una catena chiusa di 18 tratti. Convertire solo i sei rettilinei modifica i rifili comuni con le guide spline. Alla quarta lavorazione interessata lo scarto raggiunge 0,00053731 mm³, oltre il limite dell’audit. La preparazione dei supporti e dei contatti avviene ora per l’intera catena, prima della modifica delle facce. Se una guida non ammette la costruzione analitica si mantengono le isocurve di tutta la catena. Questa scelta riguarda anche il ramo dei raccordi piani.

La ricostruzione mirata ripristina i dati di tutte le 39 lavorazioni. `DraftMitreWithSplineGuideKeepsCommonTrims` usa un prisma con tre lati rettilinei e un lato cubico a velocità variabile. Verifica volume integrato in forma chiusa, otto contatti tangenti e tre pose rilette. Falliva su tutte le pose prima della correzione. rb [0,2200) e sh [0,600) confermati.

### Bilancio delle campagne

I conteggi di Sformo separano i semi scartati o con costruzione di partenza fallita. La colonna dei vincoli riguarda la topologia richiesta e comprende il raggio maggiore non positivo, il cono esaurito al contatto e la calotta ripiegata. La serie da 4200 include quella da 2200.

| Sonda | Sorgenti escluse | Riusciti prima | Riusciti ora | Vincoli geometrici | Limiti del kernel |
|---|---:|---:|---:|---:|---:|
| rb [0,2200) | 25 | 1616 | 1784 | 86 | 305 |
| rb [0,4200) | 56 | 3100 | 3419 | 149 | 576 |
| sh [0,3000), solo Sformo | 46 | 2342 | 2519 | 130 | 305 |

Sui 4200 semi i 461 vecchi errori di superficie si dividono in 319 recuperi, 86 vincoli geometrici e 56 limiti. In totale i vincoli sono 89 tori, 50 coni e 10 poli. Restano 226 configurazioni toroidali, 32 altre superfici o appoggi, 226 mancate convergenze, 81 fit, 10 inversioni di bordo e un rifilo. Sui 3419 risultati di Sformo il massimo scarto relativo per sezioni è 1,15e-9. Nessuna perdita o variazione dei volumi precedenti alla precisione stampata dalle sonde. La prova non garantisce il trattamento di tutte le reti a raggi diversi. Nella serie sh i semi 1575, 1846 e 2360 riuscivano solo nella variante sperimentale che modificava i contorni lisci. Restano fra i limiti del kernel insieme a rb 4077.

**Ordine dei raccordi.** Fra i 4144 ingressi utilizzabili di rb, 570 dei 576 limiti di Sformo riguardano raggi diversi. I gruppi hanno geometrie diverse, quindi la tabella non è un confronto a parità di solido.

| Raggio | Ingressi | Sformi riusciti | Vincoli geometrici | Limiti del kernel |
|---|---:|---:|---:|---:|
| Solo trasversali | 1447 | 1447 | 0 | 0 |
| Insieme, raggio uguale | 1376 | 1310 | 60 | 6 |
| Prima verticali | 700 | 455 | 89 | 156 |
| Prima trasversali | 621 | 207 | 0 | 414 |

Tutti i 226 rifiuti per configurazione toroidale non supportata hanno il trasversale per primo. Gli 89 casi con raggio maggiore esaurito hanno il verticale per primo. Nella serie sh si osserva la stessa distinzione (140 e 70). I 19 rifiuti a valle in Svuota appartengono invece al gruppo con raggi uguali.

Fra le 2519 chiamate a Svuota, 2500 riescono (+158). Le 19 respinte provengono tutte dai nuovi sformi. Per 207, 359, 378, 935, 1105, 1889 e 2715 una valutazione puntuale dell’operatore di curvatura trova un raggio principale inferiore allo spessore. Una parallela regolare non può raggiungere la distanza richiesta senza attraversare un punto focale. I campioni bastano a dimostrare la violazione, mai a certificare la regolarità. Negli altri 12 restano problemi di rifilo o appoggi. Per 504, 2756 e 2879 le due pose vengono respinte con messaggi diversi. Anche il nuovo sformo simultaneo di interno ed esterno del guscio nella sonda ops resta escluso, con e senza sformo iniziale.

**Controllo dei volumi.** Si conservano i risultati grezzi. La sonda rb segnala 33 differenze su 4200 semi. Con NQ=24 la sonda sh5 ne segnala 286 rispetto alla propria quadratura. L’integrazione indipendente per sezioni spezza alle quote di contatto, cambio dell’inviluppo e apice. Per le calotte chiuse integra la correzione di flusso della parallela, per l’apertura considera insieme il taglio del cono interno e della calotta esterna. Il massimo scarto relativo sulle due pose dei 2500 gusci è 5,45e-8, entro 1e-7. L’unico volume precedente cambiato è il 2983, già fuori soglia. In locale, nella cartella indicata sopra, restano le sonde, i dati grezzi, la controprova senza kernel e i due elenchi per seme `rifiuti-rb.csv` e `rifiuti-sh.csv`. Il confronto copre i risultati a sei decimali emessi dalle sonde. Per i solidi delle due serie i valori riportati sono i massimi arrotondati per eccesso.

I CSV riportano i semi scartati e i rifiuti con fase, ordine di Raggio, parametri e messaggi prima e dopo. I quattro bit dopo `m` indicano le selezioni iniziali, prima della propagazione. Sui bordi alti e bassi l’ordine è x minimo, x massimo, y minimo, y massimo. Sui verticali è (min,min), (min,max), (max,min), (max,max). Nelle righe di preparazione fallita l’ordine è quello previsto dal generatore.

**Altre geometrie.** poly sui 240 prismi conferma 238 riusciti e due rifiuti di Svuota (53 e 137). stress4 [63000,63300) passa da 228 a 230 catene complete senza perdite. Recuperati 63239 e 63261. Seconda posa impostata con rotazione di 2,1 rad attorno all’asse (1, 0,4, 0,7) passante per (9, −40, 12). La posa esterna originale non era specificata.

**Linux, Qt.** Prova automatica offscreen e su Wayland con i moduli dell’app. Il pannello Sformo conferma tutti i fianchi a 2° sulle reti da 2, 3, 8 e 12 spigoli, con rilettura, ricostruzione e modifica R2 → R1,5. Nella vaschetta aperta `forgePickFace` seleziona la faccia 24 interna a 19,4535 mm, contro 19,5184 senza sformo. Attivazione della sezione 3D a x=1,6 e acquisizione del framebuffer Wayland 820×570. Le tre sezioni della tavola hanno 12, 12 e 16 curve sui piani attesi. In vista obliqua si ottengono 14 contorni senza avvisi, tre sulle parallele interne. Entrambi gli export IGES dell’app restituiscono un corpo alla rilettura nativa. Il controllo è automatico. Resta da ispezionare visivamente il disegno su una postazione fisica.

**Lettore indipendente.** Su Linux, OpenCASCADE 7.9.3 legge in memoria entrambe le modalità IGES con e senza sformo, in posa originale, ruotata e ruotata con specchio. Le sei letture B-rep danno un solido valido, quelle in modalità superfici danno 35 facce e nessun solido, come previsto. Nelle vaschette sformate conserva quattro Geom_OffsetSurface. Volume del solido 2593,656128 mm³ contro 2593,656134 mm³ in ForgeCAD. Anche gli STEP diretti e specchiati danno un solido valido.

**Altre piattaforme.** Rilanciato il job macOS dello storico e7bec5d (run 52125101530, nuovo job 161209250051). GitHub lo ha annullato senza assegnare un runner arm64. Nessun passo eseguito. Su macOS e su Windows questa revisione non è stata compilata né provata.

**Mouse.prt.** Sformo 2 e Taglio 9 si ricostruiscono. Il primo errore è Raccordo 12, R2 su due riferimenti di Taglio 9. Sulla copia in memoria, il primo da solo riproduce la mancata sezione durante l’avanzamento del raccordo. Il secondo da solo corrisponde a un bordo libero della lamina, escluso da `forgeBlend`. Il mancato avanzamento non dimostra che R2 sia geometricamente impossibile. Seguendo gli operandi dal Taglio 11 al Raccordo 18 si contano otto errori dipendenti. Nessuna modifica al PRT.

### Esito finale su Linux

Audit su copie bloccate alle 23 impronte di riferimento. Durante il lavoro CT0578 era stato risalvato sul disco. Per il confronto finale è stata usata la copia che coincide con il riferimento SHA-256. Su 377 lavorazioni non cambiano errori, numero di facce, identificativi o stato. Tre differenze numeriche di volume, massimo 4,44e-9 mm³ (3,66e-11 relativo), entro la soglia originaria dell’audit. CT0578 39/39 e Scatola 17/17. Diciannove file puliti. Segnalazioni preesistenti in Flacone3 (10), FlaconeSephora (1), Mouse (9) e prova con loft (3).

Sul kernel finale il test isolato BlendTopContourWithSmallerFillet con Clang ASan, UBSan e rilevamento delle perdite passa con RSS massimo di 1 140 696 KiB. Non è stata eseguita l’intera suite sotto sanitizzatori. Mappa rigenerata e verificata con 1016 file, 15377 relazioni e nessuna unità con diagnostica.

CTest completo in Release, 304 superati, zero falliti e un test OpenGL saltato in modalità senza schermo. Lo stesso eseguibile `forgecad_overlay_uniform_tests` è passato separatamente su Wayland. Nella cartella locale di verifica i risultati finali sono `yrb.all`, `ysh5.all`, `volumi.log`, `audit23.json`, `diff5.log`, `full5` e `gl5.log`. I rapporti con altri nomi conservano le fasi intermedie.

## Svuotamento dei tre casi residui

### Mitra senza cono

Il 746 si fermava nella sottrazione a quota di apertura. Il recupero esigeva almeno un raccordo conico anche se i cilindri trasversali avevano appoggi sufficienti. Ora ricava l’asse dal piano aperto, lo orienta con la normale di un fianco e verifica la conicità comune, le due basi e la convessità prima di prolungare l’utensile. Resta esclusa una pendenza incompatibile.

`DraftShellMitreWithoutCone` verifica il volume 3262,523853 mm³ nelle due pose, la tangenza e le origini. Prova anche ±0,001 mm da t = R e t = R (1 − sin a). Dopo il punto, rb [0,2200) e sh [0,600) invariati. In sh [600,1200) 469 riusciti, +1, nessuna perdita o variazione dei volumi precedenti. Resta il 1043 in questa fase.

### Parallela esatta delle calotte, 501 e 1043

Il 501 chiuso e il 1043 aperto conservano un raccordo sul fondo tra un cono e due cilindri. Il centro delle sezioni circolari della calotta si sposta con la quota. Ridurre il raggio di t produce i bordi corretti ma dà uno scarto interno di circa 0,000483 mm nel 501.

**Costruzione.** `CapOffsetSurface` conserva la biquadratica razionale S e la distanza orientata d. Valuta S + d N con N normale unitaria della base. Con q latitudine, a latitudine di contatto, n = (cos φ, sin φ), e = (1,1) e δ scostamento del centro al polo, poniamo C = δ (1 − cos(q − a))/(1 − sin a). Nel riferimento locale la calotta è

    S = (C e + (R cos q + δ − C) n, R sin q)
    P = (R cos q n, R sin q − C′ (e·n − 1))

Il verso di P segue la parametrizzazione. Cancellato il raggio della sezione dal prodotto vettoriale, P resta utilizzabile anche al polo. Il numeratore di P nei parametri razionali è biquadratico. Le identità P = L N e N·N = 1 danno per ricorrenza le derivate di L e N. Il kernel non campiona una nuova spline e non salva una mesh. La lettura verifica anche i nodi tripli, i nove poli e i pesi.

Sui due cilindri e sul cono le curve di bordo coincidono con quelle della calotta di raggio ridotto. La sottrazione usa questa chiusura provvisoria. Il risultato riceve il supporto esatto solo per facce intere identificate in modo univoco dalla storia della sottrazione. Si verificano la rete ridotta, le tre isoparametriche complete e la corrispondenza uno a uno. Nessun riaggancio per vicinanza. Il calcolo usa le adiacenze del prisma convesso e ammette più vertici raccordati su entrambe le basi.

**Quando fermarsi.** Si controllano il raggio residuo, la lunghezza della normale prima della normalizzazione e i minori principali di I − tK, con maggiorazioni su tutto il dominio della matrice di curvatura K. Il limite è sufficiente per escludere una piega locale. Superarlo non dimostra che la geometria sia impossibile. Restano fuori dal metodo le calotte tagliate dall’apertura, le reti arbitrarie, i profili concavi e le combinazioni di raggi incompatibili con i supporti. Restano validi i rifiuti geometrici per fianchi invertiti o spessore senza materiale residuo.

**Scambio.** Il formato binario aggiunge il tipo in coda, senza rinumerare i precedenti. I vecchi lettori non riconoscono i nuovi supporti. STEP conserva base e distanza tramite `OFFSET_SURFACE`. La conversione esatta a NURBS generica resta esclusa per queste parallele non razionali, con conseguenze anche per i percorsi IGES e le operazioni che richiedono quella conversione.

**Prove permanenti in memoria.** `DraftShellResidualRounds` confronta il volume per sezioni corretto con la differenza di flusso di (0,0,z) fra le due pezze, usando gli angoli fisici. Controlla la tangenza sui tre bordi, il polo, la posizione e la normale su una griglia 13×12, le origini, la seconda posa riletta e il ritorno da STEP. Le soglie conservative iniziali di 1,9890885415 mm e 1,4388580747 mm sono state superate. I nuovi controlli a ±0,001 mm usano 2,04582455 mm e 1,80274862 mm. `DraftShellParallelCaps` aggiunge otto calotte simultanee, dodici spigoli raccordati, piano neutro interno e copia specchiata riletta.

**Controllo esterno.** Per questi due semi `sh.cpp` indica volume ignoto. La verifica indipendente `cap-sections.cpp` nella cartella locale delle campagne ricava q a quota costante e integra l’area del taglio con la formula di Green. Con 64 e 128 suddivisioni angolari e `-DCOUNT=4096` si ottengono gli stessi valori a otto decimali. La tabella riporta il confronto a 128 suddivisioni. Tolleranza relativa invariata di 10⁻⁷.

| Seme | Sezioni indipendenti (mm³) | B-rep (mm³) |
|---|---:|---:|
| 501 | 6291,310373057 | 6291,310373057 |
| 1043 | 4577,184850733 | 4577,184850732 |

**Prova aggiuntiva in memoria.** `series9.cpp` nella cartella locale ripete il caso a otto calotte su un corpo 33×24×15 mm con piano neutro a 6 mm e R2,6. Superate tutte le 12 combinazioni di ±0,015, ±0,035 e ±0,055 radianti con spessori 0,28 e 0,5 mm. Per ciascuna si verificano due pose, la copia specchiata riletta, i volumi e le tangenze.

### Campagne dopo i due interventi

| Campagna | Esatti della sonda | Verificati a parte | Totale riusciti | Arresti a monte | Sorgenti inutilizzabili |
|---|---:|---:|---:|---:|---:|
| rb [0,2200) | 1515 | 101 | 1616 | 559 | 25 |
| sh [0,600) | 443 | 24 | 467 | 126 | 7 |
| sh [600,1200) | 447 | 23 | 470 | 122 | 8 |

Nessun rifiuto a Svuota sui 937 corpi arrivati all’operazione. I 248 arresti a Sformo restano distinti dai 15 casi inutilizzabili. Nessun successo precedente perso e nessuna variazione dei volumi stampati nelle due pose. Fra i 101 aggiuntivi di rb è incluso il 911 segnalato dalla sonda e verificato separatamente. Gli scarti relativi massimi per i volumi aggiuntivi sono 3,48·10⁻¹¹ su rb, 6,88·10⁻⁹ su sh e 8,94·10⁻⁹ sulla controprova, arrotondati per eccesso.

### Verifica Linux dei tre casi residui

Build Release completa con 10 processi. Ripetute le tre campagne con la libreria definitiva. Su CTest 304 test superati e zero fallimenti in 648,74 s. Il 305º test OpenGL, saltato in offscreen, è passato separatamente su Wayland. Mappa rigenerata e controllata in entrambi i versi.

Audit su copie dei 23 PRT con verifica SHA-256. I rapporti coincidono integralmente con i precedenti sulle 377 lavorazioni. Scatola 17/17, 19 documenti senza errori, 23 errori preesistenti in quattro documenti.

La prova automatica ha selezionato tutti i fianchi e confermato il pannello Sformo a 2° in Qt offscreen e su Wayland. Per 2, 3, 8 e 12 spigoli ha riletto e rigenerato il documento e modificato R2 in R1,5. Prima e dopo la modifica ha eseguito Svuota tramite `shellBody`. A 2,5 mm sono passati tutti i 16 confronti con il volume per sezioni. A 0,25 mm ha riletto i gusci con 1, 4 e 8 calotte verificando 81 punti interni su ciascuna. Nessuna prova manuale con il mouse o tramite il pannello Svuota. Restano da verificare nativamente su macOS e su Windows la build, le sonde, CTest, i PRT e l’interfaccia.

## Verifica esterna del 27 dicembre, seguito

Le campagne `rb.cpp` [0,2200) e `sh.cpp` [0,600) partono da `30e9d74`. Controllo per seme delle due pose, dei volumi stampati e dell'esito. I conteggi «validi» riguardano casi privi di riferimento indipendente nella sonda, separati dagli «esatti». Prove permanenti in memoria in [test_draft.cpp](../kernel/tests/test_draft.cpp), con seconda posa trasformata, serializzata e riletta, controllo del corpo e volume per sezioni a errore relativo massimo 1e-7.

### 1. Tre raccordi concorrenti

Risolti i tre esempi R2 a 2° (3, 8, 12 spigoli). `DraftThreeRounds` confronta il volume con l'integrale delle aree trasversali e le normali orientate lungo ogni giunzione. Il vincolo G1 non individua una superficie unica. Per un triedro ortogonale con una calotta sferica e tre cilindri analitici dello stesso raggio R, la scelta è una patch razionale biquadratica a sezioni circolari. Conserva il cono e i due cilindri trasversali. Una sfera di raggio R con centro all'incrocio degli assi trasversali in generale non è coassiale al cono.

Nel riferimento locale della sfera, z va verso la base e x e y sono le radiali estreme. Con a inclinazione locale e ρ raggio del cono alla quota R sin(a), si pone δ = ρ − R cos(a). Le tre righe meridiane hanno quote R sin(a), R, R, raggi ρ, m = δ + R (1 − sin(a))/cos(a), 0 e pesi 1, cos((π/2 − a)/2), 1. Solo l'ultimo centro trasla di δ(x+y). La prima derivata segue la generatrice del cono. Sui due lati la proiezione normale all'asse del cilindro descrive l'arco di raggio R e la tangente trasversale è parallela all'asse. Al polo il piano limite è quello della base. Gli archi di bordo derivano dagli stessi poli e pesi.

Rifiuto se la sezione è esaurita o se m non supera max(0,√2 δ), per evitare il ripiegamento al polo. Prove a atan(2/20) ± 0,0001 rad. Restano aperti i raccordi su supporti spline generici, i triedri obliqui e le transizioni che richiedono un'altra topologia. Prima campagna 1515 esatti più 4 validi, 386 svuotamenti esatti.

### 2. Svuotamento con raccordi misti

Risolti i 24 casi aperti e chiusi della matrice R2 a 2°, 5° e 6,2°, t = 0,5 / 1 / 1,5 / 2,5. `DraftMixedCavitySections` controlla per sezioni anche i due lati della transizione a 2° e la tangenza sulle generatrici. Il raggio residuo è R − z tan(a) − t/cos(a) per il piano neutro a zero. La sezione della cavità aperta è tagliata dal cilindro esterno, quella chiusa dal cilindro interno di raggio R − t finché positivo.

- Se l'apertura elimina il cilindro tangente, la contrazione della diagonale può lasciare un cono attivo a entrambe le estremità. Si ricostruiscono le due generatrici e i due archi sui piani di appoggio. Restano distinti il triangolo che termina all'apice e l'estinzione completa.
- Sui raccordi già conici si rifilano le generatrici inclinate. Il calcolo alternativo su supporti analitici ammette contrazioni e mantiene la distanza per le facce contratte. Si può cambiare sezione di riferimento del cono senza cambiarne il supporto. Per decidere l'estinzione completa serve un piano di appoggio verificato sul corpo.
- Se un apice è già presente si evita di traslarne la normale singolare. I semi 3, 35, 223 tornano esatti. Non è garantita la ricostruzione di ogni rete con più arresti, né la chiusura di ogni sottrazione booleana.

Campagne dopo il punto 2, 1515 esatti più 4 validi e 425 svuotamenti esatti (+39). Dei 56 rifiuti originari ne restano 17, di cui 15 misti. Il seme 596 resta rifiutato in entrambe le pose con diagnostiche diverse.

### 3. Verticale R4 poi superiore R2

Raggio produce un **toro** di raggio maggiore 2 e minore 2 che collega il verticale, due cilindri trasversali e la base. Il cerchio dei centri resta alla quota H − r. Per raggio verticale R, neutro a zero e tiro verso la base superiore, il suo nuovo raggio è M = R − (H − r) tan(a) − r/cos(a). La fascia v tra a e π/2 è regolare anche se M < r perché M + r cos(v) resta positivo. Non si utilizza il resto del toro. Le quattro giunzioni sono archi isoparametrici. `DraftUnequalRollingRadii` controlla le normali, il volume per sezioni a 2° e il limite M = 0 dai due lati. Per M non positivo il contorno a quattro lati non esiste più. Rimangono fuori da questa costruzione i raccordi variabili e i supporti non riconosciuti.

La sonda invariata `rb.cpp` segnala **VOLUME al seme 911**. Si tratta di una tasca prima rifiutata. L'oracolo applica l'intersezione di raccordi indipendenti anche se Raggio ha propagato un unico raccordo toroidale. Lo scarto sulla sorgente è inferiore al suo filtro relativo 1e-6. Con b arretramento comune sul fondo, la sezione perde (1 − π/4)(Rv − b)². Integrando questa sezione si ottengono 75174,179537 sulla sorgente e 72025,459191 dopo lo sformo, in accordo con entrambe le pose. Il riferimento generico dà 72025,433661. `DraftRollingPocket911` riproduce il caso con dimensioni e formula indipendenti. Rimane separato dagli esatti di rb. Dopo il punto 3, 1515 esatti più 100 validi su rb e 425 esatti più 11 validi su sh. I nuovi rifiuti di guscio su sorgenti ora sformabili restano limiti aperti.

### 4. Tasca senza raccordo trasversale

Il trattamento dell'apice si attiva anche per un cono sostitutivo da solo. Serve ancora la verifica delle due generatrici, dei piani tangenti e della base. `DraftPocketAxialTip` controlla la tasca nel blocco 50×45×28 con R1 e R2,5 a −3°, −6°, −9°, −12° e a ±0,0001 rad dalla soglia in modulo atan(R/20). Il termine di volume del raccordo termina alla prima quota fra H e R/tan(|a|).

Campagne dopo il punto 4 invariate rispetto al punto 3, compreso il rilievo 911.

### 5. Apice vicino all'inizio del raccordo

Confermata la deduzione. Per il caso R2 l'apice è a z = 2/tan(a). Il contatto del cilindro superiore con il fianco è a z = 18 + 2 sin(a). La soglia è 6,2648458014°, mentre l'asse è raggiunto a 6,3401917459°. La decisione usa la distanza con segno del contatto ricostruito dall'apice. Per evitare perdita di precisione angolare vicino al polo, si trasformano i poli della curva nel riferimento del cono prima di valutarla. `DraftTipAtMovedContact` verifica il volume e la presenza o assenza dell'apice su entrambi i lati delle due quote (±0,00001 rad), oltre a 6,28°, 6,31° e 6,34°.

Dopo il punto 5, rb invariato rispetto al punto 3 e sh a 426 esatti più 11 validi.

### 6. Secondo sformo e riapertura del raccordo

`t3.cpp` passa da 133 a 150 confronti uguali su 150. Se il secondo sformo esaurisce un cono già presente, una generatrice rappresentata come spline è ammessa solo dopo il controllo dei poli sulla retta e dell'inclinazione. Se il secondo sformo riapre il raccordo, si segue lo spigolo comune ai due piani fino all'arresto. Si ripristina l'arco sulla base oppure si ricostruiscono la giunzione col cilindro e il relativo arco di arresto. Le incidenze della B-rep stabiliscono gli estremi anche dopo rilettura. `DraftReopenCone` copre le due direzioni di attraversamento della soglia, il cambio di segno e il confronto col risultato diretto.

Il controllo della mesh su sh 596 ha intercettato un apice a z ≈ 24,631 oltre il piano interno a z ≈ 24,196. Il volume della B-rep da solo non rilevava il difetto alla precisione richiesta. La quota effettiva del piano di arresto decide se conservare la sezione circolare. `DraftMixedCavityMovedPlane` verifica gli estremi sulla cavità, il volume per sezioni e il volume della triangolazione nelle due pose.

### Esiti delle campagne

Ogni riga corrisponde a entrambe le campagne complete. Per gli esatti della versione precedente, nessun passaggio a rifiuto e nessuna differenza nei volumi stampati (sei decimali). Gli esatti delle sonde originarie sono distinti dai riusciti che richiedono un altro calcolo per sezioni.

| Passaggio | rb esatti | rb aggiuntivi | sh esatti | sh aggiuntivi |
|---|---:|---:|---:|---:|
| Iniziale | 1515 | 0 | 386 | 0 |
| 1 | 1515 | 4 | 386 | 0 |
| 2 | 1515 | 4 | 425 | 0 |
| 3 | 1515 | 101 | 425 | 11 |
| 4 | 1515 | 101 | 425 | 11 |
| 5 | 1515 | 101 | 426 | 11 |
| 6 | 1515 | 101 | 427 | 11 |
| Svuota | 1515 | 101 | 443 | 23 |

**Volumi verificati.** Nei 101 sformi aggiuntivi rientrano i 100 `valido` e il 911. Due calcoli separati, compilati con la sola libreria standard, rigenerano i parametri dai semi. Per Raggio verticale seguito dal trasversale, i lati raccordati si propagano lungo le tangenti del profilo. Nelle sezioni che interessano il toro si sottrae il settore mancante di raggio Rv − b. Nelle calotte si ricava il parametro meridiano dalla quota e si usa il raggio della sezione razionale. Per lo svuotamento si sottrae l'integrale della cavità. Massimo scarto relativo sulle due pose stampate per gli aggiuntivi, 3,48·10⁻¹¹ su rb e 6,88·10⁻⁹ su sh. I sorgenti di queste verifiche e le campagne per punto sono conservati localmente in `forgecad-release/verifica-sformo-v5`. I test in memoria restano in Git.

**Rifiuti geometrici.** Si rifiutano una falda invertita, un arco degenere, una calotta ripiegata o una sezione prevista positiva ma esaurita senza una transizione valida. Sono condizioni sulla costruzione richiesta. Un arresto di fit o di convergenza da solo non dimostra l'impossibilità geometrica.

### Svuotamento dopo Sformo

Risultati intermedi della revisione `0709a49`, precedenti alla soluzione dei tre casi riportata in apertura.

**Risolti 28 dei 29 rifiuti di Svuota della revisione `ad7e749`.** Recuperati gli ultimi 16 dei 56 originari e 12 dei 13 corpi arrivati a Svuota dopo le correzioni di Sformo. La campagna sh passa da 438 a 466 svuotamenti verificati. Rimangono un limite di Svuota, 126 rifiuti a monte in Sformo e 7 sorgenti inutilizzabili. Su rb restano 559 rifiuti e 25 casi non utilizzabili.

| Gruppo | Semi recuperati |
|---|---|
| Originari, cilindri misti, apici e sottrazione sul bordo dell'apertura | 87, 89, 106, 117, 176, 198, 362, 364, 422, 453, 456, 464, 517, 550, 560, 587 |
| Nuovi, raccordi propagati con tori | 131, 249, 255, 273, 285, 376, 493, 520, 585 |
| Nuovi, calotta razionale riconosciuta e contratta | 159, 353, 444 |

**Costruzione.** [fk_shell.cpp](../kernel/fk_shell.cpp) conserva l'offset cucito e usa [fk_shell_draft.cpp](../kernel/fk_shell_draft.cpp) se il rifilo fallisce. In un guscio chiuso controlla anche le normali sulle giunzioni toro-cilindro approssimate da spline. Una curva entro risoluzione lineare può dare un errore angolare apprezzabile su raggi residui molto piccoli. Il recupero ripristina gli archi meridiani analitici.

Si riconoscono le due basi parallele, l'inclinazione comune dei fianchi, le coppie di appoggi tangenti e le adiacenze effettive. Il profilo convesso può avere più di quattro lati. Il calcolo esclude le facce con fori, le conicità incompatibili e le aperture multiple. La storia dell'estrusione identifica i piani. Le incidenze identificano i raccordi. Ogni supporto finale è ricontrollato contro il parallelo della sua origine. Per il toro si conserva il raggio maggiore. Per contrarre una calotta si controllano anche i poli e i pesi della rete di Sformo.

Con z dalla base larga alla stretta, a positivo e ρ₀ raggio esterno alla quota di riferimento, il cono interno ha raggio ρ₀ − z tan(a) − t/cos(a). Se un cilindro trasversale sopravvive, il profilo temporaneo per le mitre si costruisce dove questo raggio vale R − t. Si creano così i raccordi in una sola operazione. Se il raccordo gira sul vertice formando un toro, si costruisce prima il profilo assiale sulla base larga e poi il raccordo trasversale. Il metodo richiede raggi compatibili in ciascuna operazione. Per l'apertura si prolunga l'utensile di t oltre il piano esterno, evitando una base coincidente. La sottrazione rifila la parete sul bordo esterno reale.

**Arresto doppio.** Nel 364 il raggio conico alla quota di tangenza col cilindro è già negativo. Il cono resta visibile tra due arresti sulla stessa generatrice. Nella sezione normale all'asse del cilindro, X = dx + r cos(u) e ρ = ρc + r tan(a) sin(u), con r raggio residuo del cilindro e ρc raggio del cono alla quota dell'asse. Se m è il prodotto scalare delle due normali trasverse, si trovano le due radici di X − mρ = 0 e si controllano dominio e falda. Fra le radici il bordo comune usa Y = √((ρ − X)(ρ + X)), con la formula di semiangolo per la prima differenza. I supporti sono analitici. La curva d'intersezione usa `fitCurve` con il budget ordinario di marcia. Si divide il solo arco cilindro-piano individuato dalle adiacenze. Senza questa costruzione il solo confronto del volume a 1e-7 non rileverebbe l'assenza delle tre piccole facce coniche.

**Rifiuti geometrici.** Si rifiutano una cavità che inverte i fianchi o non lascia materiale e le transizioni che richiedono la falda opposta. Un raggio negativo sul piano neutro esterno, da solo, non prova l'estinzione del raccordo.

**Diagnosi iniziale del 501.** La calotta G1 ha R = 2,1481420111 mm e t = 1,9205608900 mm. Il raccordo interno sopravvive. Poiché il centro delle sezioni si sposta (δ ≈ −0,06602418 mm), la normale unitaria della pezza contiene in generale una radice non razionale. La stessa rete biquadratica con raggio ridotto non realizza l'offset. Per esempio a u = v = 1/2, in coordinate locali rispetto al piano degli assi dei cilindri, il punto spostato lungo la normale ha quota 0,14977670 mm e coordinata radiale sulla bisettrice 0,09774389 mm. Alla stessa quota la rete ricostruita con R − t dà 0,09822691 mm. Lo scarto è circa 0,000483 mm. La nuova superficie parallela descritta a inizio pagina risolve questo limite. Rimangono da trattare anche profili concavi, raggi indipendenti non compatibili con la ricostruzione e pezze libere arbitrarie.

**Prove permanenti.** `DraftShellResidualRounds` ricrea in memoria tutti i 29 casi. Verifica le sezioni, la tangenza sui raccordi, le curve sui due supporti, le origini delle facce, la tessellazione, la seconda posa riletta e, in questa revisione, il messaggio del 501. Sul 364 prova ±0,001 mm dalle due soglie di comparsa e scomparsa del tratto residuo e conta esplicitamente le tre facce. Sul 249 prova R ± 0,001 mm. `DraftShellBevelledPolygon` aggiunge un prisma a sei lati con due smussi, due tratti conici residui e un secondo spessore oltre il collasso. Un esperimento separato su un esagono regolare con tutti i verticali raccordati e propagazione sulla base si arresta già in Sformo per superficie non supportata.

**Controprova su altri 600 semi.** Su sh [600,1200) a parità di sorgente, i successi passano da 433 a 468 (446 esatti e 22 controllati per sezioni). Recuperati 35 dei 37 rifiuti a Svuota, senza perdite né cambi nei volumi stampati dei precedenti successi. Il 656 ora coincide nelle due pose. Restavano il 746, mitra senza cono con sottrazione non chiusa, e il 1043, calotta razionale attiva. Entrambi risolti nel seguito descritto a inizio pagina. Questi semi non entrano nella tabella principale.

Nel caso aperto 811, la calotta esterna raggiunge l'angolo interno prima delle due pareti. Il confronto che applicava la calotta solo dopo il contatto su entrambi i lati dava uno scarto relativo di 8,77·10⁻⁴. Per ogni quota si integra il massimo dei due tagli circolari (calotta esterna e cono interno) rispetto al rettangolo residuo. Con 256, 1.024 e 4.096 suddivisioni si ottengono 6.288,748320 mm³ contro 6.288,748336 mm³ nelle due pose. Scarto relativo 2,51·10⁻⁹. Il massimo tra i 22 volumi aggiuntivi è 8,94·10⁻⁹ arrotondato per eccesso. La verifica indipendente è in `open-sections.cpp` nella cartella locale delle campagne, con `-DCOUNT=4096`.

**Verifica finale di Svuota su Linux.** Compilati kernel, app e test Release con 10 processi. Ripetute le due campagne anche con la libreria definitiva. Su CTest 304 test superati e zero fallimenti in 652,06 s. Il 305º test, `forgecad_overlay_uniform_tests`, saltato in offscreen, ha superato la prova separata su Wayland. Mappa aggiornata e verificata in entrambi i versi. L'audit su copie con SHA-256 confermato restituisce rapporti identici a quelli dei primi sei punti per i 23 PRT e tutte le 377 lavorazioni, compresi i 23 errori preesistenti in quattro documenti. Scatola 17/17.

La prova automatica del pannello Sformo in Qt offscreen e su Wayland ha eseguito selezione di tutti i fianchi e conferma su configurazioni da 2, 3, 8 e 12 spigoli a 2°. Dopo rilettura e rigenerazione, `shellBody` ha svuotato i risultati con t = 2,5 mm sia a R2 sia dopo modifica a R1,5. Superati tutti i 16 confronti con il volume per sezioni. Nessuna prova manuale con il mouse o dal pannello Svuota. Su macOS e su Windows restano da provare compilazione, suite, sonde, PRT e interfaccia.

### Verifica Linux dei primi sei punti

- Build Release completa con 10 processi. CTest definitivo in 652 s, 304 test superati su 305, nessun fallimento. `forgecad_overlay_uniform_tests` saltato da Qt offscreen e superato separatamente con Qt Wayland. Il test NURBS che non era partito durante una ricompilazione preliminare è passato sulla build completa.
- Audit dei PRT su copie controllate con SHA-256. I 23 rapporti e tutte le 377 lavorazioni coincidono con la verifica esterna. Scatola 17/17. Restano 23 errori preesistenti in quattro documenti, ripartiti fra Flacone3 (10), FlaconeSephora (1), Mouse (9) e prova con loft (3).
- Pannello Sformo automatizzato con Qt offscreen e su Wayland. Scatola 30×25×20, R2, 2°, 2/3/8/12 spigoli. Selezione di tutti i fianchi e conferma dal pannello, codifica e rilettura in memoria, rigenerazione, confronto del volume e modifica a R1,5. Otto esecuzioni riuscite. Nessuna prova manuale con il mouse.
- Mappa architetturale rigenerata e verificata. Nessuna prova nativa su macOS o Windows, incluse compilazione, suite, documenti e pannello.

## Intersezioni tra sformo e raccordi misti

Il campione di partenza contiene 410 sequenze che si fermavano con l'errore di mancata convergenza. In 360 l'arresto avveniva durante Sformo e in 50 durante Svuota, dopo uno sformo riuscito. In 227 dei 360 casi il calcolo chiedeva a due piani, un cono e un cilindro di condividere ancora un vertice. Dopo la variazione dell'angolo le due generatrici di tangenza possono raggiungere lo spigolo in punti distinti. In questa situazione aumentare le iterazioni non risolve il vincolo.

### Costruzione geometrica

- [fk_offset.cpp](../kernel/fk_offset.cpp) riconosce le generatrici sul piano comune e i due appoggi all'estremo opposto. Segue le adiacenze del B-rep anche quando un arco di arresto separa già i due vertici. Nella sezione normale al cilindro, `x = dx + r cos(t)`. Sul cono la seconda coordinata soddisfa `y² = (ρ − x)(ρ + x)`, dove ρ è il raggio alla quota corrente. La forma al semiangolo per il primo fattore evita la cancellazione numerica presso la tangenza. Il ramo termina sulla base o sul meridiano di contatto con l'altro fianco. La curva spaziale è approssimata entro il budget geometrico con una B-spline, mentre i supporti rimangono analitici.
- Se il raggio si esaurisce, le due generatrici arrivano all'apice. Si elimina l'arco oltre l'apice e si inserisce il tratto vivo fino alla base o al raccordo trasversale. Il parametro angolare di ciascuna generatrice resta costante anche nell'apice. Si chiudono i contorni solo attraverso i nuovi bordi dichiarati, con rifiuto dei collegamenti ambigui.
- [fk_shell.cpp](../kernel/fk_shell.cpp) riconosce il bordo di un'apertura tangente a un cilindro convesso. Il cilindro interno di raggio ridotto non arriva al piano di apertura. Si prolunga il fianco interno e si lascia che la sottrazione lo rifili sul raccordo esterno. Il bordo utile può quindi trovarsi sotto il piano di apertura. Si considerano anche i raccordi trasversali che scompaiono accanto a un cono. Se l'offset ordinario fallisce su supporti analitici con giunzione mista e senza contrazioni, si riprova il rifilo con i supporti spostati esplicitamente.
- Nessuna modifica alle tolleranze, ai formati, alla cache o al salvataggio delle mesh. Le verifiche di validità e incrocio restano attive. I test usano la tessellazione come controllo indipendente.

### Prove ripetibili sui raccordi misti

```sh
cmake --build forgecad-release --parallel 10 --target forgekernel_draft_tests
forgecad-release/kernel/forgekernel_draft_tests DraftMixed
forgecad-release/kernel/forgekernel_draft_tests DraftRoundedOpening
```

[tests/test_draft.cpp](../kernel/tests/test_draft.cpp) contiene tre regressioni in memoria.

- `DraftMixedRoundIntersection` controlla prismi con angolo acuto, retto e ottuso e un profilo a L. Usa R1, altezza 20 mm, angoli −3°, 2°, 5° e 12°. Ripete ogni prova dopo rotazione e rilettura binaria. Verifica genealogia delle facce, numero di facce, volume, tessellazione, appartenenza della curva ai due supporti oppure posizione dell'apice.
- `DraftRoundedOpening` controlla per entrambi i segni dell'angolo che il piano interno disti 1 mm dal fianco e tagli il raccordo esterno R2 prima dell'apertura.
- `DraftMixedShell` verifica il raccordo interno di una cavità che termina all'apice e uno svuotamento successivo allo sformo con contrazioni adiacenti.

### Risultati sui 410 arresti

Ripetute le stesse operazioni con gli stessi semi in posizione originale e dopo trasformazione rigida e rilettura binaria. La sonda controlla il B-rep, il volume positivo, la riduzione di volume dopo Svuota e la tessellazione. Confronta il volume della triangolazione entro l'1% e cerca incroci tra triangoli non adiacenti come controllo supplementare. Fra pose confronta anche lo stadio raggiunto, il numero di facce e il volume relativo entro 10⁻⁶. Queste prove sono mirate a rifiuti storici e non stimano la percentuale di successo su modelli generici.

| Sequenza | Casi | Superano Sformo | Completano la sequenza | Ancora senza convergenza |
|---|---:|---:|---:|---:|
| Raggio, Sformo | 142 | 138 | 138 | 4 |
| Raggio, Sformo, Svuota | 185 | 181 | 152 | 21 |
| Svuota, Raggio, Sformo | 60 | 16 | 16 | 27 |
| Raggio, Svuota, Sformo | 23 | 7 | 7 | 0 |
| Totale | 410 | 342 | 313 | 52 |

- Dei 360 arresti iniziali durante Sformo, 292 superano l'operazione e 263 completano la catena. Tutti i 50 arresti iniziali a Svuota sono risolti.
- Dei 97 rifiuti residui, 68 avvengono a Sformo e 29 a Svuota. La mancata convergenza resta in 35 sformi e 17 svuotamenti. Gli altri 45 rifiuti riguardano soprattutto inversioni, incroci e collassi incompatibili con i supporti. Il solo cambio di diagnostica non conta come successo.
- Otto rifiuti dopo il solo Raggio riguardano profili a L. Tra le configurazioni ancora aperte vi sono contatti puntuali tra un raccordo convesso e uno concavo, che non hanno la curva comune richiesta da questa costruzione. Per 45 dei 58 rifiuti a Sformo su corpi già aperti, la stima `spessore − 2 × quota × tan(angolo)` è non positiva. È un'indicazione per fianchi piani opposti alla quota riportata dal generatore, non una dimostrazione di collisione sul contorno effettivo.
- Nell'intero gruppo storico di 1.254 casi, 954 superano Sformo (prima 614), 916 completano tutte le operazioni (prima 557). Conservati tutti i successi precedenti, anche al solo Sformo. Due casi fuori dai 410, semi 40001 e 42820, superano ora il fit dello sformo e si fermano all'intersezione nello svuotamento successivo. Si contano quindi 54 mancate convergenze sull'intero gruppo. Nessuna discordanza di esito fra pose o errore di validazione nella sonda.
- Registri locali e sorgenti delle sonde in `forgecad-release/verifica-intersezioni-27/`, esclusi da Git. `analisi.tsv` riporta i 410 casi e `release.tsv` tutti i 1.254. Nessun esempio CAD scritto su disco.

### Verifica della build Linux

Ricompilati il kernel, l'applicazione e i runner Linux Release. Superati 653/653 test di `forgekernel_tests` e 34/34 CTest mirati, in parte sovrapposti. Gli 11 CTest dell'applicazione sono stati ripetuti dopo il collegamento finale di `forgecad_view_tests`, tutti superati. Rigenerata e verificata la mappa architetturale, 485 unità senza diagnostica. Ripetute anche le 48 configurazioni native e STEP e i 256 profili nelle due pose descritti nella prima verifica. Su cinque prismi con inclinazioni diverse del fianco, le 30 combinazioni con angoli −3°, −1°, 1°, 2°, 5° e 12° hanno restituito corpi validi e tessellabili in entrambe le pose. Nessuna verifica su desktop fisico, macOS o Windows in questa sessione.

## Sformo dopo Raggio

27 dicembre 2026, Linux Release. Con **Tutti i fianchi**, un raccordo cilindrico trasversale tra due piani segue le pareti sformate e mantiene il raggio. Si può anche selezionare il raccordo con il fianco interessato. Il piano neutro definisce la traccia fissa delle pareti. Il punto in cui il raccordo tocca la base può scorrere sulla base stessa. I fianchi cilindrici paralleli al tiro continuano a seguire la costruzione conica.

### Costruzione

In [fk_draft.cpp](../kernel/fk_draft.cpp) il vecchio controllo sull’asse respingeva anche i cilindri tangenti alle basi. Ora il kernel cerca due piani adiacenti con generatrici di contatto rettilinee. Controlla la posizione rispetto all’asse, il verso della normale uscente e la distanza con segno. Almeno un appoggio deve essere selezionato. Trasla i due piani risultanti del raggio verso l’asse, tenendo conto della concavità. La loro intersezione determina il nuovo asse. Il calcolo usa coordinate relative al cilindro e conserva il verso della parametrizzazione.

In [fk_offset.cpp](../kernel/fk_offset.cpp) il rifilo usa rette di contatto, cerchi ed ellissi. Due cilindri incidenti di uguale raggio ammettono sezioni nei piani bisettori. Si controllano gli estremi per individuare il ramo. Dove due raccordi si incontrano su due pareti, il vertice comune risulta dall’intersezione delle generatrici di contatto. La fase locale della curva UV evita di proiettare sul ramo opposto quando il vecchio punto supera il nuovo asse. Restano attivi i controlli di orientamento, chiusura, incroci e genealogia. Tolleranze e formato dei documenti invariati.

### Prove ripetibili

Le regressioni [DraftAfterTransverseRound e DraftAfterTransverseRoundProfiles](../kernel/tests/test_draft.cpp) si eseguono dalla radice.

```sh
cmake --build forgecad-release --parallel 10 --target forgekernel_draft_tests
./forgecad-release/kernel/forgekernel_draft_tests DraftAfterTransverseRound
```

- Parallelepipedo 40 × 30 × 20 mm, otto spigoli trasversali presi singolarmente, R1 e R2, 2° e 5°. Tutti i 32 rifiuti originari sono risolti. Si controllano i piani tangenti, il raggio, le curve di rifilo, la genealogia, l’integrità dell’operando e il volume rispetto a Sformo seguito da Raggio. L’equivalenza di volume riguarda questi spigoli trasversali.
- Intero perimetro superiore, prisma pentagonale, profilo concavo a L e solido forato. Due angoli di segno opposto e due pose con rotazione e rilettura binaria. Controllo della tassellazione e del volume. Un foro trasversale senza piani tangenti resta escluso senza alterare operando o storia.

### Verifiche aggiuntive locali

Ricompilati applicazione e test Linux Release. Superati 649/649 test di `forgekernel_tests` e 34 CTest mirati, in parte sovrapposti. La mappa è stata rigenerata e verificata. Desktop fisico, macOS e Windows non provati in questo intervento.

Le prove seguenti usano sonde esterne, separate dai test permanenti. Nessun file CAD generato. Sorgenti e registri locali in `forgecad-release/verifica-sformo-raggio-27/`, esclusi da Git. La tabella `esiti.tsv` riporta il singolo esito dopo le ripetizioni.

- Ripetuti i 12 spigoli, due raggi e due angoli in entrambi gli ordini. 48/48 in ciascun ordine. Qt offscreen, comando Sformo con Tutti i fianchi su un bordo o quattro, sopra o sotto. Quattro conferme, salvataggio senza cache in memoria, riapertura, ricostruzione e modifica a monte da R1 a R1,5 riusciti.
- 48 configurazioni con tasca a fondo raccordato (uno o quattro bordi), perimetro esagonale completo e bordo singolo su prisma rettangolare, R0,3 e R1,5, −5°, 3° e 7°, piano neutro a Z = 5 mm. Controllati anche dopo passaggio STEP in memoria, con numero di cilindri, raggio, validità, volume positivo e tessellazione.
- 256 profili convessi da 3 a 9 lati con quote e scala variabili, un bordo o un perimetro, piano neutro interno. In tutte le coppie, prima e dopo rotazione e rilettura binaria, verificati raggi e numero dei raccordi, corpo valido e volumi concordi entro 10⁻⁷ relativo.
- Ripetuti i 1.254 casi della [campagna di 10.000 sequenze](consolidamento-kernel.md#nuovi-semi-e-pose-di-controllo) che si arrestavano per l’asse della faccia curva. Usati gli stessi semi e pose, con rilettura. Il campione è selezionato per errore e non rappresenta una percentuale generale di successo.

| Sequenza | Casi | Superano Sformo | Completano la sequenza |
|---|---:|---:|---:|
| Raggio, Sformo | 447 | 258 | 258 |
| Raggio, Sformo, Svuota | 455 | 265 | 208 |
| Raggio, Svuota, Sformo | 147 | 36 | 36 |
| Svuota, Raggio, Sformo | 205 | 55 | 55 |
| Totale | 1.254 | 614 | 557 |

Tre esecuzioni oltre 40 s sotto carico (43955, 47678 e 48394) ripetute con limite diagnostico di 180 s. Le prime due riescono e la terza viene rifiutata. Nessuna divergenza di esito fra pose e nessun errore di validazione segnalato dalla sonda alla fine delle ripetizioni.

### Limiti della prima verifica, prima della correzione delle intersezioni

La costruzione richiede due appoggi piani tangenti riconoscibili e un rifilo compatibile con le adiacenze. Non copre in generale raccordi variabili, supporti liberi, vertici con calotte o cambi di topologia simultanei. Nella prova mista con un raccordo trasversale e uno verticale R1 su altezza 20 mm, 2° e −3° riescono. A 5° e 12° il raggio del fianco conico si esaurisce prima della base alta e la combinazione resta rifiutata. Dei 1.254 casi storici 640 si fermano ancora a Sformo e 57 al successivo Svuota. Un rifiuto non prova l’impossibilità della costruzione.

## Prove riproducibili

Usare le unità del documento in millimetri. Per le prove sui solidi estrudere lungo Z e usare il piano XY come piano neutro, salvo dove indicato. Gli esempi sono definiti in [test_draft.cpp](../kernel/tests/test_draft.cpp).

| Prova | Geometria e selezione | Risultato da controllare |
|---|---|---|
| DraftSeparatedSolids | Due quadrati di lato 8 uniti da un ponte di larghezza 2 e lunghezza 6. Altezza 4, piano neutro a Z = −6, tutti i fianchi con tangente dell’angolo 0,2 | Il ponte si chiude a Z = −1, prima della base. Rimangono due solidi di uguale volume. Invertendo il verso e portando il piano a Z = 10 si ottiene lo stesso volume. |
| DraftConcaveNurbsSplit | Stesso ponte, un lato esterno NURBS, altezza 5 | A 22° con la base fissa il fianco si divide in due fasce. Con piano a Z = −6 e tangente 0,2 si ottengono due solidi. |
| DraftMovingSplineContact | Due fianchi opposti, uno spline cubico e uno razionale, altezza 5, tangente 0,3 | Una cresta comune e due regioni sulla base finale. Le normali orientate rispettano l’angolo su entrambi i lati della cresta anche invertendo il verso. |
| DraftDoubleSplineContact | Due fianchi di quarto grado con due colli, altezza 5, tangente 0,212 | Tre facce sulla base finale. La base iniziale mantiene il solido connesso. |
| DraftNeutralTurn | Lamina quadratica in U e lineare in V | La traccia si ripiega all’interno della lamina. La prova controlla cinque punti fissi, compreso il punto di inversione. |
| DraftNeutralSaddle | Pezza bilineare con quote alternate +1 e −1, anche con pesi razionali | Quattro estremi e nodo centrale restano sul piano. Otto facce condividono tracce e creste. Si verifica l’angolo in entrambi i versi. |
| DraftNeutralNetwork | Pezza biquadratica razionale con due radici per direzione | Le quattro intersezioni interne e gli otto estremi restano sul piano. Si ottengono 24 facce. |
| DraftNonIsoNurbsSolid | Bombare la parete NURBS tra basi a Z = 0 e 5. Spostare due poli interni in quota di −1,5 e +1,5. Piano neutro centrale, anche inclinato. | I punti della traccia restano sulla parete iniziale. La normale risultante verifica l’angolo anche invertendo il tiro. |
| DraftPeriodicNurbsSheet | Anello ellittico con estremità a quote variabili, periodico in U e poi in V | La cucitura resta chiusa, la sezione neutra rimane fissa e il modello si riapre. |
| DraftOverlappingNurbsRows | Pezza biquadratica a pesi variabili, con sovrapposizione delle quote di file vicine | Il confronto a parità di parametro riconosce le intersezioni uniche in entrambi gli orientamenti. |
| DraftExteriorRuledPatch | Lamina rigata con piano esterno, a Z = −2 e 11 | Prolungando le rette dopo lo sformo si ritrovano gli stessi punti neutri. |
| DraftArcAutomaticChain | Profilo con raccordo circolare di raggio 2, anche con piano inclinato | La selezione dell’arco coinvolge le due pareti piane tangenti. |
| DraftFourVariableFilletsRotated | Blocco 18 × 14 × 5 su asse (2, −3, 1), quattro raccordi variabili e tangente 0,6. Provare le basi e una sezione interna a quota 2 selezionando un solo raccordo per verificare la propagazione. | Quattro raccordi conici con origine sul piano neutro e semiangolo richiesto, anche invertendo il tiro. |
| DraftTripleJunction | Estrusione alta 5. Due spline da (−8, −4) a (8, −4) si incontrano in (x, −1), con x = 0 o 0,65. Di fronte usare una spline oppure due spline speculari e invertire il tiro. Tangente 0,3. | Un vertice con tre spigoli per ciascuna confluenza distinta. Nel caso simmetrico coincidono in un vertice con quattro spigoli. Ogni fianco mantiene i propri estremi neutri e un discendente. |
| DraftExtendedJunction | Ripetere DraftTripleJunction con x = 0,85 e il riferimento ruotato di DraftFourVariableFilletsRotated. Provare entrambi i versi, con uno e due spigoli. | Il prolungamento incontra il fianco adiacente. Gli estremi neutri e i riferimenti restano invariati. |
| DraftRadialFamily | Pezza quadrata 8 × 8, telaio ruotato, centro spostato di 0 o 0,35, due o tre tracce circolari di raggi 1 e 3 oppure 1, 2 e 3. Tiro nei due versi. | Una cresta di raggio 2 o due di raggi 1,5 e 2,5. Area totale 64 / sin(0,4). |
| DraftSingularGrid | Pezza bicubica con quota u²v(1 + 0,4uv) per u e v fra −1 e 1. | La traccia doppia incrocia quella semplice. La rete ha otto settori. |
| DraftRingNetwork | Cerchio di raggio 3 e da uno a quattro cerchi interni disgiunti o annidati, su lamina ruotata. | I punti delle creste sono equidistanti dalle due tracce più vicine. Quattro cerchi simmetrici di raggio 0,5 producono un nodo quadruplo e quattro tripli. |
| DraftAtlasRidges | Dividere in U o V la pezza con cerchi in (−1, 0) e (1, 0), raggi 0,65 e 0,7. Selezionare entrambe le pezze. | Tre facce coniche discendono dal supporto unito. Provare sia la lamina con curvatura discontinua sia la calotta sul solido. |
| DraftCurveBase | Calotta con raggi 1 e 3, decentramento 0 o 0,4 e base cilindrica o biquadratica. | A 0,4 radianti un solido, a 0,06 due. Verificare anche la storia della base e la riapertura binaria. |
| DraftSolidRidges | Calotta sopra una base 8 × 8 a quota −12. Selezionare solo la faccia superiore. | Due coni o otto piani, rispettivamente per la calotta anulare e quella con incrocio singolare. Conservare la base e i fianchi nei due versi. Volume 768 mm³ per la seconda. A 0,06 e 0,08 radianti la gola anulare attraversa la base e separa due solidi. Per la rete singolare restano sei facce superiori e un solido. |
| DraftHighOrderNecks | Profili opposti con y = ±(1 + (x/6 − δ)ⁿ), n pari da 4 a 8, altezza 5, δ fra −0,17 e 0,19. | Alla tangente 0,2 un vertice comune in (6δ, 0, 5). Per δ nullo verificare anche 0,199, 0,201, 0,22 e 0,25. |
| DraftClipRound | Profilo 3 × 3 o 3 × 8, raccordo di raggio 2 nel vertice inferiore destro. Estrusione 4. Selezionare il raccordo e il lato sinistro, anche quello superiore nel quadrato. | Alle tangenti 0,25, 0,251, 0,3 e 0,35 il cono conserva un discendente analitico. Controllare le facce di taglio e il volume nei due versi e con riferimento ruotato. |
| DraftClipVariableRound | Stessa prova 3 × 8 con legge dei raggi 2, 1,5 e 2, tangente 0,3. | Un cono residuo in entrambi i versi e discendenti delle due facce selezionate. |
| DraftPerforatedNetwork | Da tre a cinque pareti cubiche su base ruotata. Primo contatto tangente simultaneo, isola centrale forata, nodo sulla base, fori sui bracci, foro centrale e fori attraversati. | Al primo contatto e con l’isola resta una regione in più rispetto ai bracci. Verificare su quale regione rimane ogni foro e la genealogia dei cilindri. |
| DraftFiveBores | Due spline opposte e cinque fori di raggio 0,4 in asse o spostati di 0,2. Altezza 5, tangente 0,4. | Dodici facce residue. Ogni cilindro ha discendenti. |
| DraftArcThroughHoles | Tre fori di raggio 0,4 a distanza 1 dalla parete. Altezza 4. Selezionare il raccordo tangente oppure la parete del prisma senza raccordo. | Alle tangenti 0,15 e 0,35 controllare tre vertici di contatto sulla base finale. A 0,25, 0,45 e 0,6 controllare un solo contorno finale e la sopravvivenza dei cilindri. |
| DraftThreeBoresTouch | Tre fori di raggio 2 a interasse 6. Altezza 5, tangente 0,2. | Quattro contorni sulla base neutra e due su quella finale. I fori si uniscono alle due tangenze. |
| DraftConcavePole | Profilo a L con e senza foro rettangolare. Due raccordi circolari o parabolici, raggi 0, 1,5 e 0. | Invertire base neutra e segno. Nel verso convergente entrambe le punte spariscono, in quello divergente restano due facce coniche. |
| DraftAsymmetricConic | Estrusione alta 5 su riferimento ruotato. Poli (−a, 0), (0, 0), (0, 1), con a = 0,7 o 1,3 e peso centrale 0,25 o 1. Avanzamenti 0,8, 1,2, 1,8 e −1,8. | Verificare gli estremi neutri e i discendenti della faccia. Nel caso parabolico verificare anche la quota di chiusura e il vertice dei piani oltre il raccordo. |
| DraftZeroRadius | Blocco ruotato 12 × 10 × 5. Raggi 0, 1,5 e 0,8 oppure 0, 1,5 e 0. Sezione circolare o parabolica, piano su ciascuna base e a metà, tangente ±0,035. | Se la traccia è un punto, il vertice resta fisso e la storia registra la scomparsa o la sopravvivenza della faccia. Per una traccia aperta controllare anche il punto centrale della sezione neutra. |
| DraftMultipleJunctions | Da quattro a sei pareti come in DraftIndependentJunction. Per la parete i spostare la distanza centrale da 1 a 1 + 0,035 cos(2,7 i), lasciando fissi gli estremi. | Per n pareti si ottengono n − 2 vertici di grado tre, tutti interni anche rispetto agli altri fianchi. Provare entrambi i versi. |
| DraftConicCollapse | Blocco ruotato 18 × 14 × 5. Raccordo variabile di raggi 1, 1,5 e 0,8. Provare ρ = 0,20, 0,50 e 0,56 e tangenti 0,165, 0,20, 0,35 e −0,35. | Verificare gli estremi neutri e le coordinate di inizio cresta e apice. Quando il raccordo finisce prima della base, i due piani continuano sullo spigolo comune. |
| DraftIndependentJunction | Da tre a sei spline cubiche radiali separate da segmenti, altezza 5 e tangente 0,25. Entrambi i versi e una variante con pesi razionali. | Un solo vertice interno con uno spigolo per parete, una regione finale per braccio e un discendente per ogni fianco. Nel caso simmetrico il vertice è sull’asse a distanza 4 dal piano neutro. |
| DraftTrimmedConicEnds | Quattro raccordi variabili su blocco ruotato, ρ = 0,20, tangente +0,035, piano su ciascuna base e interpolazione lineare o liscia. | Su tutti e quattro i fianchi la corda neutra conserva la sua lunghezza. Sulla base opposta i punti di contatto arretrano rispetto agli estremi ripiegati. |
| DraftVariableConicFillet | Blocco 12 × 10 × 5, raggi 1, 1,5 e 0,8. Usare ρ = 0,33, 0,5 e 0,56. Piano a Z = 0, 2,5 o 5 e tangente ±0,035. | Tre punti della conica neutra appartengono alla nuova superficie spline. Controllare anche validità, tassellazione e rilettura binaria. |
| DraftVariableFillet | Raccordare uno o due spigoli verticali del blocco 12 × 10 × 5 con raggi 1, 1,5 e 0,8. Provare interpolazione lineare e liscia, piano neutro alle due basi o a metà altezza. | La sezione neutra determina il raggio iniziale del cono. Il raccordo termina alla distanza raggio diviso tangente dal piano neutro. |
| DraftSplitMovingCurves | Dividere uno o entrambi i fianchi spline del collo a metà parametro. Provare pesi razionali e unitari, anche con un foro cilindrico laterale. | La cresta attraversa le giunzioni tangenti, mantiene l’angolo sui due lati e conserva il foro. |
| DraftSimultaneousMovingChains | Due spline di grado 4 divise ciascuna a 0,25 e 0,75. Invertire il verso di estrazione. | Le sei facce contribuiscono al risultato. Con il piano sulla base si chiudono due colli, con il piano esterno di 52 e tangente 0,0195 si formano tre solidi. |
| DraftVanishingRound | Estrudere di 5 un rettangolo 10 × 8 con raccordo di raggio 1. Tangente 0,25 sul raccordo oppure su tutti i fianchi. | A quota 4 il cono termina e i due piani proseguono con uno spigolo. Con il piano neutro esterno di 6 il raccordo scompare. Verificare anche il volume e la genealogia. |
| DraftRoundTransitions | Due raccordi di raggio 1 e 1,5 su profili convessi e concavi. Estrusione di 5 e tangente 0,2, 0,3 o 0,4. | Ogni raccordo termina alla quota raggio diviso tangente, anche quando questa coincide con la base. |
| DraftObliqueMixedChamfer | Profilo con NURBS e smusso 1 × 1. Normale (0,03 · 0,04 · 1), tangente 0,45. | Lo smusso termina in un vertice interno all’altezza dell’estrusione. |
| DraftTrimAdjacentSpline | Inclinare un piano tra uno smusso e una spline corta, anche razionale. Provare entrambi i versi. | Con tangente 0,4 il taglio supera i due vertici a quota 2,5. Con 0,2 li raggiunge sulla base finale. Ripetere con piano esterno di 1 e tangente 0,15. Nessun vertice rimane dal lato asportato. |
| DraftClosedSplineCorners | Estrudere di 5 una spline chiusa a quattro campate, con due cambi di tangente. Ripetere con pesi razionali, angolo ±0,05 radianti. | Il fianco resta unico e periodico, il bordo neutro non si sposta, il volume cambia nel verso previsto. |
| DraftObliqueMixedProfile, DraftPeriodicAndPlane, DraftTrimmedExtrusion | Inclinare la normale lungo (0,1 · 0,05 · 1) e provare entrambi i versi | Verificare l’angolo sulle pareti selezionate, la chiusura dell’ellisse e la posizione della traccia neutra sulla lamina rifilata. |
| DraftSphereOffAxisCircle | Fascia sferica completa di raggio 5 tra latitudini 0,25 e 1,3 radianti. Piano di normale (0,8 · 0 · 0,6) e distanza 3 o 4 dal centro. | Il cerchio neutro passa sul polo o non circonda l’asse. La parte visibile resta sulla sfera in entrambi i versi. Sono rifiutati il piano tangente e il cono che non si chiude sulle basi. |
| DraftObliqueClippedMeridian | Lamina di rivoluzione con meridiano spline, NURBS, spline rifilata, arco circolare o ellittico. Inclinare il piano con normale (0,16 · −0,08 · 1). | La traccia esce dal fianco per parte del giro. Le quote dei due bordi restano invariate e la parte visibile della traccia rimane sul supporto originale. |
| DraftObliqueClippedBranches | Solido a base anulare unica, meridiano NURBS o toroidale. Usare la normale (0,13 · −0,04 · 1). | Una delle due tracce esce dalla base. Le due fasce conservano una sola cresta comune. Il segno divergente viene rifiutato. |
| DraftObliqueBranches | Piano inclinato su un toro o un meridiano NURBS a due intersezioni. Provare solidi e lamine a 360°, 90° e −270°. | Due facce e una cresta condivisa. Le tracce rimangono sulla superficie originale. Il segno divergente viene rifiutato. |
| DraftObliqueThreeBranches | Ruotare una spline cubica attorno a un asse traslato e ruotato. Invertire insieme tiro e angolo. | Tre fasce e due creste in entrambi i versi. Se una traccia scompare durante il giro, il comando segnala l’errore. |
| DraftObliqueRevolution, DraftObliqueExternalPlane | Rivoluzioni di 360°, 90° e −270° con normale (0,12 · −0,07 · 1). Provare anche un piano esterno su cilindro e cono. | Le basi restano sui piani iniziali. Sui settori i bordi laterali restano sui piani radiali. |
| DraftObliqueNeutralNetwork | Quote normalizzate x² − k y², con k uguale a 1 oppure 0,5 | Le diagonali o le due rette oblique si incrociano nel punto centrale. Gli estremi possono coincidere con i vertici della pezza. |
| DraftExtrusionNeutralTouch e DraftParallelNeutralTouches | Estrusione di una spline con una o due radici doppie | Due oppure quattro facce. Le linee di tangenza restano fisse. Il segno incompatibile con la normale orientata viene rifiutato. |
| DraftSplineCapTouch e DraftDoubleSplineContact | Uno o due colli, altezza 5 e tangente 0,2 | A ogni tangenza corrisponde un vertice condiviso. Con il piano esterno, le varianti passanti producono due e tre solidi rispettivamente. |
| DraftSplineCapBores | Due fori di raggio 0,3 ai lati del collo | Una volta divisa la base finale, ciascuna regione ha un solo foro. |
| DraftRotatedSplineThreshold | Profilo simmetrico, altezza 5, avanzamento da 0,99 a 1,01, asse Z e asse (1,2,3), entrambi i versi | Su 44 combinazioni il volume decresce con l’angolo e rimane invariato con la posa. A quota di contatto la base passa da una a due regioni. |
| DraftUnequalNecks | Piano a Z = −62,5 e tangente 0,016 | Un collo si chiude prima della prima base e uno durante lo sformo. Due solidi, undici facce anche invertendo il verso e specchiando il profilo. |
| DraftBoreThroughSplineRidge | Foro cilindrico centrale o decentrato e fianchi spline opposti | Il foro incontra la nuova cresta. Rimane una parete riconducibile al foro originale in entrambi i versi di estrazione. |
| DraftNestedProfiles | Profilo esterno misto spline e NURBS con foro circolare, foro misto o due fori circolari | Un foro può aprirsi sulla parete curva. Due fori in espansione possono produrre una sola apertura. |
| DraftThreeObliqueLines | Quota (x − c)(y² − x²/4), c uguale a 0 oppure 0,35 | Tre rette incidenti in un punto generano 12 facce. Con tre incroci distinti le facce sono 18. |
| DraftCircularNeutralBowl | Paraboloide con sezione neutra di raggio 2 e proiezione 8 × 6 | In entrambe le concavità il cerchio resta invariato. L’area è 48 diviso il seno dell’angolo. |
| DraftRevolvedNurbs | Asse inclinato, meridiano spline o NURBS, giri di 360°, 90° e −270° | Su lamina e solido cavo, il raggio originale alla quota neutra e l’angolo sulle pareti vengono verificati nei due versi. Il comando rifiuta l’inversione dei bordi della base. |
| DraftRevolvedBranches | Meridiano NURBS ad arco con due paralleli neutri | Due fasce coniche condividono una cresta circolare anche nei settori. Si conservano i riferimenti di origine. |
| DraftObliqueTorusSeam | Archi sferici e toroidali tra −0,6 e 0,6 radianti, giro intero e settori 90° e −270° | Il piano inclinato mantiene la sezione sul ramo esterno anche quando i parametri attraversano la cucitura. |
| DraftToroidalBranches | Arco di toro oltre mezzo giro, raggio maggiore 6 e minore 2. Usare Z = 0 e Z = 2 su lamina e solido. | Il primo piano conserva due paralleli di raggi 4 e 8, il secondo è tangente e conserva il parallelo di raggio 6. Le due fasce condividono la cresta. |
| DraftRevolvedTangent e DraftRevolvedArc | Meridiano tangente al piano, oppure arco sferico o toroidale tra due paralleli | La tangenza resta la cresta comune. Gli archi trasversali conservano il raggio neutro. |

La prova Qt **forgecad_draft_tests** usa il pannello **Sformo** e il comando **Tutti i fianchi**. Per la spline chiusa e il profilo misto prova anche uno schizzo inclinato con origine a Z = −2 e normale (0, 0,1, √0,99). Il piano neutro rimane XY. La selezione deve escludere entrambe le basi. Per la spline chiusa usa i punti (0, 0), (16, 0), (20, 12), (2, 14), (0, 0), estrusione 5 e angolo 3°. Ripete la prova scollegando le maniglie nel secondo e terzo punto e spostando le uscenti a (18, 3) e (14, 17). Dopo la riapertura senza cache verifica le tre facce e la tassellazione. Per la separazione crea lo schizzo a Z = 6, estrude di 5 e applica 11°. Salva il PRT, lo riapre senza cache e controlla che i due risultati siano solidi distinti con le rispettive identità. Per il foro sulla NURBS usa una circonferenza di raggio 0,5 centrata in (5, 0,8), estrude di 5 e applica 10° a tutti i fianchi. Dopo la riapertura verifica la presenza del cono e della parete spline e il contorno unico della base superiore.

## Prove aggiuntive sui fianchi mobili e sui raccordi variabili

- **64 confluenze in un riferimento ruotato.** Ripetere DraftTripleJunction con il riferimento di DraftFourVariableFilletsRotated. Per entrambi i versi di estrazione, uno e due spigoli e pesi unitari o razionali, impostare x a −0,65, −0,35, −0,10, 0, 0,10, 0,35, 0,65 e 0,85. Prima fallivano gli otto casi con x = 0,85. Ora passano tutti e 64 senza spostare i poli. Ripetendo le stesse combinazioni per x = −0,85, −0,75, 0,75, 0,90, 0,95 e 1 passano anche le 48 prove aggiuntive.
- **Limite di curvatura.** Ripetendo le 36 configurazioni qui sotto con ρ = 0,20, 0,25, 0,30, 0,40, 0,45, 0,55, 0,60, 0,65 e 0,70 si ottengono 108 solidi validi su 108. A ρ = 0,20, con piano neutro su una delle basi e tangente +0,035, entrambe le interpolazioni davano collasso locale. Il rifilo degli estremi elimina il ripiegamento. Verificate anche 96 combinazioni con ρ = 0,16, 0,20, 0,25 e 0,30, interpolazione lineare e liscia, tangente +0,035, +0,06, +0,10 e +0,15 e tre quote del piano neutro. Sei combinazioni coincidono per ciascuno dei tre valori di ρ comuni alle due serie.
- **36 configurazioni con quattro raccordi conici.** Ripetere DraftFourVariableFilletsRotated con ρ = 0,33, 0,5 e 0,56, raggi 1, 1,5 e 0,8, interpolazione lineare e liscia, tangente ±0,035. Usare le due basi e il piano interno a quota 2. Sul piano interno selezionare un solo raccordo. Verificare chiusura, tassellazione e rilettura binaria, senza richiedere superfici coniche di rivoluzione.

Queste combinazioni sono state provate separatamente dalla suite permanente. Per ogni risultato sono stati controllati la validità del corpo, la triangolazione e i riferimenti alle facce di partenza.

- **128 catene con divisioni sfalsate.** Riprendere il profilo di DraftSplitMovingCurves nel riferimento con origine (10, 3, −8), asse (2, −3, 1) e riferimento X. Suddividere il primo fianco in n tratti, con n da 2 a 5, ai parametri interni (i − 0,06)/n. Sul secondo usare da 1 a 4 tratti con divisioni (i + 0,08)/n. Provare entrambi i versi, con pesi unitari o razionali sul primo fianco, selezionando le curve oppure tutti i fianchi.
- **144 combinazioni su blocchi con quattro raccordi variabili.** Usare DraftFourVariableFilletsRotated sia con asse Z sia con asse (2, −3, 1). Spostare il piano neutro da 0 a 5 a passi di 1, con entrambi i versi e interpolazione liscia o lineare. Ripetere selezionando un solo raccordo, i quattro raccordi o tutti i fianchi.

### Controllo dell’inclinazione sui supporti spline

Per ciascuna delle 112, 144 e 96 prove precedenti, campionare il dominio parametrico di ogni superficie spline risultante. Usare le frazioni U = 0,02, 0,08, 0,23, 0,39, 0,61, 0,77, 0,92 e 0,98 e V = 0,05, 0,17, 0,48, 0,75 e 0,95. Confrontare il prodotto scalare tra normale unitaria orientata e direzione unitaria di estrazione con il seno dell’angolo richiesto. Lo scarto assoluto massimo misurato su Linux è inferiore a 8 × 10⁻⁹ nelle confluenze e a 5,2 × 10⁻⁸ nei raccordi. È una misura puntuale sul supporto, inclusi i tratti fuori rifilo. Non certifica il massimo teorico fra i campioni.

## Collasso e confluenze senza catena comune

Prove aggiuntive eseguite su Linux. In ciascuna serie si controllano la validità del solido, la tassellazione e la rilettura binaria.

- **120 prove con quattro raccordi.** Ripetere DraftFourVariableFilletsRotated con interpolazione lineare e liscia, ρ = 0,20, 0,33, 0,50, 0,56 e 0,67, quote neutre 0, 2,5 e 5, tangenti +0,17, +0,35, +0,70 e −0,70. Tenere fissa la direzione di estrazione e selezionare tutti i fianchi. Con angolo negativo la base di riferimento e la quota di chiusura sono distinte.
- **27 profili estrusi.** Costruire una Bézier razionale quadratica con poli (−b, −1), (0, 0), (−b, 1) e pesi 1, w, 1. Chiudere il profilo con i due segmenti tangenti fino a (−8b, ±8) e il segmento fra questi ultimi punti. Per b = 0,6, 1 e 1,4 e w = 0,25, 1,15 e 1,6, estrudere di 5 e selezionare il fianco curvo. Posto c = 1/√(1+b²), l’avanzamento di chiusura d vale 1/(bc) quando w > c e b/((1+w)(1/c−1)) altrimenti. Impostare la tangente a fd/5 con f = 0,9, 1 e 1,25. Per f ≥ 1 controllare l’apice in (−d/c, 0, 5/f).
- **12 reti simmetriche.** Ripetere DraftIndependentJunction con tre, quattro, cinque, sei, sette e otto bracci, pesi unitari ed entrambi i versi. Il volume rimane uguale nei due versi entro le cinque cifre decimali confrontate. La prova permanente aggiunge una variante asimmetrica a tre bracci.
- **Inclinazione.** Usando la griglia di 40 punti per supporto descritta sopra e confrontando l’arcoseno del prodotto scalare con l’angolo richiesto, lo scarto massimo campionato è inferiore a 0,000028° sui quattro raccordi, a 0,000103° sui profili estrusi e a 0,000000082° sulle reti. Sono 30 040 valutazioni, comprese porzioni esterne ai rifili e supporti condivisi. Gli apici singolari non hanno una normale univoca.

## Coniche asimmetriche, raccordi a punta e reti con più vertici

Prove aggiuntive su Linux. In tutte le serie sono state controllate la validità del solido, la tassellazione e la rilettura binaria.

- **122 coniche asimmetriche.** Ripetere DraftAsymmetricConic sul piano XY, con a = 0,7 o 1,3, pesi centrali 0,25, 0,50, 0,75, 1 e 1,4 e avanzamenti 0,6, 0,8, 1, 1,2 e 1,6. Poi ruotare il blocco come nella prova permanente, porre il piano neutro sulla base superiore e usare a = 0,45, 0,9, 1,1 e 1,6, aggiungere il peso 2 e provare gli avanzamenti −0,65, −1,1 e −1,8.
- **48 configurazioni a raggio zero.** Ripetere DraftZeroRadius nel riferimento XY nei due versi della legge dei raggi. La legge con entrambe le punte a zero è simmetrica, quindi i due versi descrivono la stessa sezione.
- **48 reti.** Ripetere DraftMultipleJunctions da quattro a otto bracci, sostituendo 2,7 nella formula con 1,1, 1,9, 2,7 e 3,8. Poi, da cinque a otto bracci, spostare di 0,035 solo la distanza centrale della prima parete, lasciando tutte le altre a 1. In questi ultimi casi si combinano un vertice triplo e una confluenza di ordine superiore. Usare entrambi i versi.
- **Inclinazione.** Sulla stessa griglia di 40 punti per supporto spline usata sopra, 20 280 valutazioni hanno dato uno scarto massimo campionato di 0,000206° circa. Questa misura esclude le superfici analitiche e comprende zone del supporto esterne ai rifili.
- **Limiti.** Il calcolo della conica asimmetrica usa la campata quadratica completa a tre poli fra due piani tangenti. Il calcolo dei nodi multipli richiede che, proseguendo da una confluenza alla successiva, resti un solo ciclo di pareti da elaborare. Un foro passante può interrompere le creste e l’isola centrale può avere un contorno interno. Il caso di una cresta chiusa sulla calotta senza foro è descritto sotto. Per le reti non concentriche e le diramazioni fra carte tangenti vedere la sezione seguente.

## Reti eccentriche, giunzioni e basi curve

Le prove usano un quadrato di lato 8 centrato nell’origine. Per ogni cerchio di centro C e raggio R la quota ha un fattore |P − C|² − R² con P nel piano neutro. In DraftRingNetwork il prodotto è diviso per 10 elevato al numero di cerchi.

- **Riconoscimento.** In fk_draft_sections.cpp le curvature sulle sezioni forniscono i cerchi candidati. Dopo aver diviso i fattori noti si cerca anche un eventuale fattore quadratico residuo. Questo passaggio recupera il cerchio di raggio 0,035 centrato in (0,45, 0,15). Su ciascuna campata si controllano la proiezione affine e l’identità della quota su una griglia legata al grado. È ammesso un moltiplicatore biquadratico con coefficienti di Bernstein di segno concorde. Una verifica numerica entro la tolleranza non certifica qualsiasi pezza NURBS.
- **Diramazioni.** Il confine con il cerchio padre ha somma delle distanze dai centri costante. Fra cerchi fratelli è costante la differenza. Il primo incontro lungo ciascuna direzione determina il bordo della cella. I cambi del limite attivo individuano le confluenze. Le curve 3D comuni sono archi razionali di grado due. Per i nodi multipli si eliminano gli eventi inattivi e i tratti collassati entro la risoluzione. In fk_draft_profile.cpp il percorso ordinario richiede che il kernel riconosca la tangenza G1 e che le facce selezionate confluiscano tutte nella stessa carta senza coinvolgere le altre. La prova su lamina moltiplica le due quote per 1 + 0,15(1 − t)² e 1 + 0,35t² con t locale ortogonale alla giunzione.
- **Rifilatura.** La base viene prolungata dell’1% del dominio del contorno per evitare coincidenze con i fianchi. I parametri periodici vengono riportati sullo stesso ramo lungo il contorno. Sul cilindro il taglio usa un arco NURBS limitato per evitare la proiezione sul lato opposto. La superficie cilindrica può quindi essere memorizzata come NURBS. Il comando compone la storia del solido provvisorio con quella del taglio.
- **Volume.** A 0,4 radianti la quota superiore integra sul quadrato il termine r − 3 e una correzione pari a π(16 − e²)^(3/2)/12, dove e è il decentramento del cerchio interno di raggio 1. Dividere per la tangente dell’angolo e sottrarre l’integrale della base. Le basi sono z = −12 ± 0,4(x² + y²)/16 oppure z = −22 + √(100 − x²).
### Controlli supplementari sulla build Linux

Le tre prove permanenti sono in [test_draft.cpp](../kernel/tests/test_draft.cpp). Le 421 configurazioni seguenti sono estensioni locali eseguite separatamente e non fanno parte del conteggio CTest.

- **108 reti.** Alle otto configurazioni di DraftRingNetwork aggiungere tre cerchi allineati di raggio 0,4 con ascisse −1,25, 0 e 1,25 dentro il cerchio esterno. Usare rotazioni 0,7 e −1,2 intorno a (1, 1, 0), traslazione (12, −7, 31), due versi e angoli assoluti 0,12, 0,4 e 0,7 radianti. Prima della gestione degli archi collassati sei prove con il nodo quadruplo fallivano.
- **162 pose lontane.** Ripetere le nove reti con traslazione (1210, −700, 3100) e rotazioni 0, 0,7 e −1,2. Quando la superficie conserva una posa, il riconoscimento ora riporta il piano neutro nel riferimento nativo e riconverte centri e raggi al termine. Prima di questa modifica fallivano le 18 prove con quattro rami confluenti.
- **Quattro carte.** Suddividere il supporto di DraftAtlasRidges prima in U e poi in V o viceversa, senza alterare la quota. Provare sia la lamina sia il solido. Nei quattro casi ciascuna faccia iniziale ha tre discendenti.
- **21 soglie.** Con decentramento 0,4 provare 0,065, atan(1/15), 0,07, 0,08, 0,09, atan(0,1) e 0,101 radianti su base piana orizzontale, biquadratica positiva e cilindrica. Sul piano a quota −12 restano due solidi fino ad atan(1/15) compreso. A 0,07 ne resta uno solo.
- **54 volumi.** Alle due calotte di DraftCurveBase aggiungere quella con due cerchi interni di raggi 0,65 e 0,7 e centri (−1, 0) e (1, 0). Provare le tre basi del test a 0,4 e 0,06 radianti. Aggiungere quattro basi a quota −12 più o meno 0,3x oppure 0,8(xy/16 + 0,4x/4 − 0,3y/4), con entrambi i segni. Su queste quattro basi includere anche 0,085 radianti. Integrare sul quadrato la parte positiva della differenza fra calotta e base. La quota superiore è il massimo fra r − 3 e i termini Rᵢ − rᵢ dei cerchi interni, diviso per la tangente dell’angolo. La quadratura indipendente ai punti medi con 16384 suddivisioni per lato ha dato uno scarto massimo sotto 0,0000048 mm³. L’estrapolazione con il calcolo a 8192 suddivisioni ha dato meno di 0,00000008 mm³. Si tratta di scarti misurati sui casi di prova.
- **72 pose.** Ripetere i primi 18 volumi nelle due rotazioni e nei due versi delle prove sulle reti. I 24 casi cilindrici che fallivano con la cucitura angolare ora mantengono lo stesso numero di solidi del riferimento. Sui 72 casi la differenza di volume osservata è inferiore a 0,00000006 mm³.

### Contatti, tracce non circolari e basi ripiegate del 17 dicembre

- **DraftCircleContacts e DraftRingNetwork.** Per due cerchi esterni il cambio di parete segue la differenza delle distanze dai centri. Se i cerchi si intersecano, la somma delle distanze delimita la lente. A tangenza esterna restano due facce senza lente degenere. Le prove controllano la distanza firmata sui bordi, la genealogia e la chiusura del solido. Nelle reti annidate sono inclusi il contatto interno con il cerchio padre e quello fra due figli, anche dopo rotazione e traslazione.
- **DraftObliqueContacts.** Una retta doppia incrocia una traccia semplice o doppia, con e senza moltiplicatore positivo. Due griglie sfalsate permettono di verificare anche una diagonale passante per i vertici. Si controllano le quote dei vertici sulle bisettrici.
- **DraftSharpRidges.** Per due carte con lo stesso bordo ma pendenze diverse si conserva la discontinuità nel nodo della spline temporanea. La modalità C0 è locale allo sformo e richiede bordi e pesi compatibili, un unico supporto per la selezione e una rete riconosciuta. La normale unione tangente continua a rifiutare le stesse carte.
- **DraftEllipse.** Per semiassi a > b, la cresta va da −L a L con L = a − b²/a. Il punto lungo la normale è (L cos t, 0) + k (b cos t, ±a sin t). Il piano neutro corrisponde a k = b/a. Con quota moltiplicata per 1 + x/8 si ricostruisce la conica da tre corde parallele e si verifica il prodotto su ogni campata. Le superfici sono approssimate con spline di grado cinque. Si controllano le estremità della cresta e il foro sul fondo. Il primo contatto puntuale a spessore nullo è rifiutato. Con a = 3, b = 2 e fondo a −12, la quadratura indipendente integra analiticamente in k con Jacobiano a(L sin² t + kb), poi usa 500000 intervalli per semielisse. Su 16 combinazioni di rotazione (0 e 0,35), decentramento (0 e 0,4) e angolo (0,12, 0,16, 0,17 e 0,4 radianti) lo scarto osservato è inferiore a 4 × 10⁻⁸ mm³.
- **DraftFoldedBase.** La base ha x = 44u³ − 66u² + 30u − 4, z = −13 + 2u, con due inversioni in x. A 0,4 radianti si riutilizza il supporto originale. A 0,06 il taglio dà due gusci. Il riferimento numerico integra lo spessore positivo rispetto alla base moltiplicato per dx/du con il suo segno.
- **Verifica Linux.** 103 test di sformo in Release e con ASan/UBSan sulle unità modificate collegate alla libreria Release. Superate 10 suite CTest, comprese interfaccia e giunzioni. Le 136 configurazioni locali supplementari comprendono 80 coppie di cerchi (distanze 1,5, 1,99, 2, 2,01 e 2,5 con raggi 1 ± 0 oppure 1 ± 0,2, due orientamenti, due angoli, lamina e solido), 16 ellissi su fondo piano, 8 angoli sul fondo ripiegato e 32 casi con quota variabile in posa traslata (1210, −700, 3100) e ruotata di 0,7 radianti intorno a (1, 1, 0), nei due versi di estrazione.

### Estensione alle reti multiple del 17 dicembre

- **DraftIntersectingRings e DraftRotatedRingFamilies.** Le sezioni in U e V restituiscono i cerchi candidati. In presenza di zeri multipli, prima di interpolare un fattore variabile si prova un fattore costante calcolato sul vertice di quota massima in valore assoluto. Si verifica l’identità su tutte le campate. Le prove coprono 16 reti su lamina e solido, più 48 varianti di posizione e raggio da tre a sei cerchi. Per nove solidi il volume di confronto deriva dalla quadratura a punti medi 4096 × 4096 sul quadrato, sommando alla quota 12 la distanza dalla circonferenza più vicina divisa per tan(0,4), con segno negativo dentro un numero dispari di cerchi.
- **Costruzione delle celle.** In coordinate polari centrate nel cerchio i, per ciascuna coppia di circonferenze si cercano i due rami di equidistanza. L’inverso della distanza dal centro i è affine in coseno e seno. L’intersezione con il perimetro, il cambio di segno della quota e la confluenza con una terza traccia suddividono i rami. Si conservano solo gli intervalli di distanza minima. La divisione agli estremi del denominatore mantiene positivi i pesi delle coniche. I bordi sono raggruppati per arco neutro generatore, compresi i contorni interni.
- **DraftOvals e DraftOvalIslands.** Le radici delle sezioni parallele vengono accoppiate per inclusione. Ogni ovale è un’ellisse verificata sul prodotto delle quote. La corrispondenza delle normali esterne N e M nei punti P e Q soddisfa P − Q = d(N + M). La costruzione parte dall’asse mediale più interno e risale verso il perimetro. I supporti risultanti sono approssimati mediante spline. I test includono da due a quattro ovali, con rotazioni relative, traslazioni e tagli su base piana. Le gole interamente passanti separano le regioni del fondo. Nei tagli parziali si usa il rifilo generale. A 0,025 radianti la traslazione dell’isola isolata conserva il volume entro 10⁻⁶ mm³. A 0,01 radianti il caso a quattro ovali produce tre gusci.
- **DraftUnequalCharts.** In modalità C0 la concatenazione omogenea inserisce i nodi mancanti e uniforma i gradi lungo la giunzione. Il confronto dei coefficienti del bordo resta obbligatorio. Le prove su lamina e solido nelle due direzioni usano gradi 6 e 8 e un nodo aggiuntivo a 0,37. La fusione tangente ordinaria rimane separata.
- **DraftRepeatedFolds.** La direttrice di grado cinque usa ascisse di controllo −4, 12, −18, 18, −12, 4 e quote da −13 a −11. Si inseriscono nodi nei punti di inversione della proiezione prima di prolungare il supporto di taglio. La versione razionale usa pesi 1,05 elevato all’indice del polo lungo la direttrice. Il numeratore della derivata è H′W − HW′. A 0,07 e 0,06 radianti entrambe le rappresentazioni producono due gusci e lo stesso volume entro 10⁻⁵ mm³.
- **Build Linux Release.** Applicazione ricompilata. Passano 109 test dello sformo e tre suite Qt su comando, manipolatore e revisione 3D. Sulla libreria finale passano anche i controlli su supporti NURBS (6), cuciture e curve UV (217), giunzioni di lamine (33) e forma dei loft (11 gruppi). ASan e UBSan hanno coperto nove prove mirate dello sformo con le unità modificate strumentate e il resto della libreria Release.
- **Controlli supplementari Linux.** Le 184 configurazioni locali comprendono 48 ulteriori reti di tre, quattro, cinque o sei circonferenze, 76 prove di posa con entrambi i versi di tiro (36 reti circolari e 40 ellittiche) e 60 volumi su cinque reti ellittiche ruotate. Nelle prove di posa la rotazione è di 0,7 radianti intorno a (1, 1, 0) e la traslazione vale (1210, −700, 3100). I volumi sono stati confrontati a 0,01, 0,02, 0,025, 0,03, 0,035, 0,04, 0,045, 0,05, 0,055, 0,06, 0,085 e 0,12 radianti. La quadratura indipendente calcola la distanza minima da ciascuna ellisse tramite il moltiplicatore di Lagrange, determina il segno per parità e integra la parte positiva dello spessore. Con 4096 suddivisioni per lato lo scarto massimo osservato è inferiore a 0,000451 mm³. L’estrapolazione con il calcolo a 2048 suddivisioni dà uno scarto sotto 0,000024 mm³. Queste misure non sono limiti teorici di errore.
- **Limiti.** La verifica delle reti richiede una proiezione affine regolare e tracce interne al perimetro. Possono sfuggire ovali piccoli fra le sezioni esplorative. Il controllo di inclusione è conservativo.

## Anteprima e ripresa della modifica

Con i parametri invariati, Sformo riprende il B-rep e la mesh del risultato alla qualità corrente. Mostra le facce semitrasparenti e sovrappone le isoparametriche UV. Se le curve sono già in cache le riusa. Una mesh assente o di qualità diversa richiede la normale tessellazione. Cambiare l’angolo richiede un nuovo risultato. Il test Qt controlla il riuso anche dopo la riapertura di un PRT e verifica che le curve rimangano fuori dalla geometria salvata.

## Ovali polinomiali, intersezioni e basi a doppia piega

- **DraftEgg.** Su una pezza di Bézier con proiezione rettangolare, il kernel riconosce le tracce Y² = F(X) anche scambiando U e V. Richiede due radici interne, un massimo e coefficienti di Bernstein di F″ strettamente fra −2 e 0 nel tratto compreso fra le radici. Le normali dei due rami si incontrano in X + F′(X)/2. Le prove controllano gli estremi della cresta e il volume a quattro angoli. Per tagliare il fondo piano si isola su ogni ramo il punto in cui F + (F′/2)² raggiunge il quadrato della profondità normale. Si coprono così anche le aperture che superano uno o entrambi gli estremi della cresta.
- **DraftNonlinearChart.** Sono ammesse trasformazioni di Möbius indipendenti in U e V con pesi in progressione geometrica. Per una composizione polinomiale separabile si ricava il parametro dal bordo e si verifica su tutte le file di poli. I coefficienti della derivata del parametro devono essere positivi. Il test combina due carte quadratiche con i pesi razionali e confronta il volume con la versione affine.
- **DraftCrossOval.** La traccia è il prodotto di due ellissi congruenti con centro comune, assi maggiori ortogonali e semiassi b < a < 2b. Il kernel verifica il prodotto sulla superficie, calcola le bisettrici attraverso le normali e controlla lo scarto fra bordi 3D e curve UV. Le prove ruotano e traslano la coppia rispetto alle pareti e controllano i quattro vertici neutri, la storia delle facce e il volume di riferimento.
- **DraftDoubleFold.** Gli estremi della proiezione dei bordi di una base spline determinano i nodi da inserire nelle due direzioni UV prima dell’estensione. Le prove sulla stessa base bicubica verificano il passaggio da uno a due gusci al variare dell’angolo e i volumi risultanti.

Verifica Linux Release del 17 dicembre. Superati 113 test di sformo e 16 suite Qt. Dieci test mirati sono stati ripetuti con ASan e UBSan sui moduli di sformo, giunzione e unificazione. Oltre ai test permanenti sono state provate 48 varianti di ellissi secanti, 4 tagli profondi delle ellissi e 32 varianti di ovali asimmetrici. Gli otto tagli su fondo piano che producevano solidi aperti a 0,1 e 0,075 radianti ora superano i controlli. Per i volumi di riferimento si è integrata la distanza con segno dalla traccia neutra, limitando la quota a quella del fondo. La quadratura al punto medio con griglie da 1024 a 4096 per lato e l’estrapolazione sulle ultime due griglie danno rispettivamente circa 1191,75926 e 1356,55039.

## Estensione delle sezioni neutre e delle pieghe interne

Il calcolo è in `kernel/fk_draft_sections.cpp`. Le regressioni in `kernel/tests/test_draft.cpp` verificano anche la validità dei corpi prodotti.

- **DraftObliqueEllipses.** Il kernel ricava centro, direzioni delle bisettrici e semiassi dalla quartica e verifica il prodotto sulla superficie originale. Nei quattro settori collega le normali delle due tracce, calcola i cambi di parete e condivide la partizione fra i settori adiacenti. Le prove controllano i quattro vertici neutri anche con centro traslato. Le ellissi possono avere assi maggiori obliqui. Servono ancora centro comune, congruenza e semiassi b < a < 2b.
- **DraftRationalWidth e DraftOvalDegree.** La traccia ha equazione Y² = F(X)/W(X). Si controllano positività dei coefficienti di W, due radici interne di F, un massimo e i limiti sulla derivata seconda del rapporto. Una pezza biquadratica può descrivere un ovale non conico. Dopo un’elevazione di grado si recupera la quadratica trasversale e la si verifica su tutte le file di poli. Le prove scambiano U e V, verificano gli estremi della cresta e ripetono i tagli a profondità diverse.
- **DraftCoupledChart.** In una carta rettangolare di Bézier, X e Y possono dipendere entrambe da U e V. I bordi devono restare sui quattro lati e le derivate devono fornire un limite strettamente positivo sul determinante. Il kernel ricostruisce una quota polinomiale di grado massimo sei per direzione dalle potenze di X e Y. Verifica il residuo sull’intero rettangolo con nodi di Chebyshev in numero dipendente dal grado della composizione. Le prove confrontano il volume con la carta affine, anche dopo trasformazioni di Möbius.
- **DraftHiddenFold e DraftNarrowFold.** In ogni campata trasversale si usano le isoparametriche a un quarto, metà e tre quarti. Si aggiungono le sezioni che passano per gli estremi negativi della distanza orientata fra file di controllo adiacenti. Una prova ha l’inversione a un terzo della campata e segno regolare a un quarto e a metà. Lungo ciascuna sezione si isolano le radici del determinante omogeneo della proiezione con polinomi di Bernstein, anche con pesi razionali. Si inseriscono i nodi prima di estendere la base per il taglio. La prova verifica il cambio di segno interno, i volumi e il passaggio da uno a due gusci.

Verifiche Linux Release del 17 dicembre. Superati i 119 test del kernel per Sformo, 16 suite Qt e 16 prove mirate con ASan e UBSan sui moduli interessati. Una serie separata ha eseguito 114 varianti di ellissi e 16 tagli su basi ripiegate. Per quattro coppie di ellissi, due ovali a larghezza razionale e quattro tagli su pieghe, lo scarto massimo fra volume del kernel e quadratura indipendente estrapolata è risultato inferiore a 2 × 10⁻⁷ unità cubiche. Per le basi ripiegate l’integrale usa il Jacobiano con segno e griglie fino a 16384 per lato. Lo scarto osservato riguarda questi dieci modelli.

Restano aperte le ellissi secanti con centri o dimensioni diversi, le reti arbitrarie di ovali senza asse di simmetria e le carte accoppiate generiche. Pieghe molto localizzate possono sfuggire alle isoparametriche interne. I test non certificano la copertura universale.

## Creste chiuse, nodi singolari e tagli conici

Le prove usano il piano neutro come quota zero. Invertendo la normale di una calotta si inverte anche il segno dell’angolo.

- **Anelli interni.** Il calcolo ricava il centro dalle normali proiettate e verifica sulla griglia di ciascuna campata sia la proiezione affine sia la derivata angolare nulla. Isola le radici su un raggio e controlla che nessuna traccia tagli il bordo. Costruisce i coni fra cerchi successivi e conserva le creste come spigoli circolari. Nelle 20 prove aggiuntive, ripetere DraftRadialFamily con spostamenti −0,8, −0,4, 0,15, 0,65 e 0,85 e angolo assoluto 0,25 radianti.
- **Incroci e colli.** Quando la quota omogenea non è separabile, le isoparametriche candidate devono essere neutre e rettilinee. Il segno dei coefficienti di Bernstein nelle celle verifica che la rete sia compatibile con il profilo. Fra due pareti mobili molto piatte, il calcolo cerca una tangente di appoggio comune e verifica gli estremi delle quote di entrambe le curve prima di accettare il vertice. Un tratto coincidente resta ambiguo.
- **Posizione e pesi.** Ripetere DraftSolidRidges con rotazioni di 0, 0,7 e −1,2 radianti intorno a (1, 1, 0), traslazioni (12, −7, 31) e (1210, −700, 3100) e i due versi del tiro a ±0,4 radianti. Per la bicubica usare pesi w^(i−j) con w pari a 1, 1,2, 0,9 o 1,5. Per la calotta anulare usare pesi unitari. Nelle 60 prove controllare la genealogia e la chiusura del solido. Una radice doppia può apparire come più zeri per arrotondamento. Si riconducono allo stesso estremo solo quando anche gli estremi intermedi sono numericamente nulli.
- **Taglio alla base.** Si prolungano i fianchi sotto la calotta, si chiude il solido provvisorio e lo si taglia a quota −12. Il test permanente verifica 36 tagli in tre orientamenti. Per t = tan(|α|), con 0 < t < 1/12, il volume della rete è 768 + 2(4 − 12t)³/(3t). Per gli anelli vale 768 + [I + 4π(1 − 12t)²]/t. I è l’integrale di |r − 2| − 1 sul quadrato, con r distanza dal centro, e vale 256(√2 + asinh(1))/3 − 192 + 16π/3. Le correzioni integrano le parti della calotta sotto il piano di taglio.
- **Passaggio di soglia.** In DraftSolidRidges sostituire gli angoli di rifilatura con atan(f t₀), dove t₀ è 1/12 per gli anelli e 1/3 per la rete. Usare f = 0,1 · 0,3 · 0,5 · 0,75 · 0,9 · 0,99 · 0,999 · 1 · 1,001 · 1,01 · 1,1. Nelle 198 configurazioni controllare il volume (azzerare la correzione per f ≥ 1) e i discendenti della calotta. A f = 1 il contatto circolare senza spessore separa due regioni, mentre nella rete restano sei facce superiori. Per f > 1 rimangono un solido e rispettivamente due o otto facce.
- **Più gole.** Sul quadrato della stessa prova costruire la quota come prodotto di r² − (i d)² per i da 1 a N, diviso per un fattore positivo. Usare una campata di grado 2N in ciascuna direzione. Per N = 3 usare d = 1, divisore 1000, ascisse del centro 0 e 0,35, rotazioni 0 e 0,7 e tangenti 0,02 · 0,04 · 0,05 · 0,08 · 0,09 · 0,2. Per N = 4 e 5 usare d = 0,65, divisore 10^(N+1) e tangenti 0,02 · 0,04 · 0,2. Per N = 6 e 7 usare d = 0,5, divisore 26^(N−2) e tangenti 0,015 · 0,035 · 0,16. Da quattro anelli in poi usare il centro del quadrato e rotazione nulla. Con sette anelli e tangente 0,015 restano quattro solidi e sette facce coniche. Nelle 36 prove lo scarto massimo del volume è inferiore a 0,00000002 mm³. Per il confronto integrare sul quadrato la quota residua max(0, 12 + h(r)/t), con h(r) uguale alla distanza dal cerchio più vicino, presa con il segno del prodotto iniziale.
- **Tagli successivi.** Il calcolo costruisce prima il raccordo conico fra i piani tangenti, poi lo rifila con i piani di appoggio indipendenti e compone la storia. Nel controllo supplementare di DraftClipRound, provare le tangenti 0,25, 0,251, 0,255, da 0,26 a 0,35 a passi di 0,01, 0,352 e 0,353. Alle 120 combinazioni confrontare il volume con l’integrale numerico delle sezioni su 4096 intervalli. Alla quota z l’avanzamento è d = z tan(α), il raggio è 2 − d e il centro è (1, 2). Intersecare la sezione raccordata con x ≥ d e, nel quadrato, anche con y ≤ 3 − d. Lo scarto massimo osservato è inferiore a 0,000000004 mm³.
- **Limiti.** Il raccordo richiede una traccia circolare e tagli da piani di appoggio. Per la calotta occorrono fianchi piani paralleli al tiro e una sola faccia di base. Per i tagli sulla base curva valgono i limiti descritti sopra.

## Anelli e tangenze esatte

- **120 configurazioni.** In DraftArcThroughHoles combinare tre riferimenti, due versi del tiro, due profili e dieci valori della tangente dell’angolo. La parete avanza di quattro volte tale valore. Gli estremi del foro distano 0,6 e 1,4 dalla parete. I valori 0,149, 0,15 e 0,151 verificano entrambi i lati della prima soglia. Ripetere con 0,349, 0,35 e 0,351 per la seconda. I valori 0,25, 0,45, 0,5 e 0,6 comprendono l’esaurimento del raccordo di raggio 2.
- **Controllo supplementare dei volumi.** Per il profilo rettangolare senza raccordo sottrarre dal volume 320 − 80 s tre volte l’integrale sul disco di raggio 0,4 e centro a ordinata 1 dell’altezza residua min(4, y/s), con s tangente dell’angolo. Sulle 60 configurazioni piane lo scarto massimo misurato è inferiore a 0,00000004 mm³. Su entrambe le forme lo scarto fra riferimenti e versi a parità di angolo è inferiore a 0,00000007 mm³.
- **Reti più estese.** Ripetere le sei configurazioni di DraftPerforatedNetwork con sei, sette e otto bracci. Nelle 18 prove supplementari le regioni e gli anelli superstiti rispettano gli stessi conteggi. Ripetere poi le 36 configurazioni da tre a otto bracci, usando la base opposta come piano neutro e invertendo il tiro. I conteggi restano invariati.
- **80 profili concavi.** Ripetere DraftConcavePole con entrambi i segni e valori assoluti della tangente 0,035, 0,2, 0,38, 0,42 e 0,55. In presenza del foro, l’avanzamento della parete supera la distanza di 2 mm alle ultime due inclinazioni. Verificare chiusura del solido, triangolazione, rilettura e discendenti delle due punte.
- **Verifica Linux.** Il gruppo dello sformo comprende 89 test. Oltre alla build Release è stato eseguito con AddressSanitizer e UndefinedBehaviorSanitizer sui test e sulle unità di sformo, profilo, fronte, contatti e collisioni. La restante libreria è quella Release. Controlli complementari su raccordi, deviazione e curve parametriche delle facce, 34 + 9 test.
- **Criterio di unione.** Il calcolo verifica che i due contorni piani abbiano un solo punto comune con tangenti opposte. Affina la radice doppia usando la tangenza e la coincidenza, anche oltre la cucitura di un periodo completo. Una conica chiusa può spostare la cucitura sul contatto solo se nessun altro spigolo usa quel vertice. Più intersezioni distinte fra gli stessi due anelli richiedono un taglio effettivo, non una fusione in un punto.

## Prove aggiuntive sui tagli verso l’interno

- **144 rettangoli raccordati.** Estrudere un rettangolo 18 × 12 di 5 con quattro raccordi uguali di raggio 0,5, 1 o 2. Usare entrambi i versi, con piano neutro sulla base o esterno di 1 e tangente 0,1, 0,2, 0,3, 0,4, 0,5 o 0,65. Ripetere su asse Z e su asse (2, −1, 3). Confrontare il volume con l’integrale dell’area del rettangolo ridotto, sottraendo (4 − π) volte il quadrato del raggio residuo finché è positivo.
- **72 smussi obliqui.** Usare DraftObliqueMixedChamfer con spline razionale e polinomiale, asse (2, −1, 3), tangente 0,385, 0,45 o 0,5. Nel riferimento locale usare le normali (x, y, ±1) con x tra −0,06, 0 e 0,04 e y pari a −0,03 o 0,065. Verificare l’angolo sui fianchi.
- **72 tagli di spline adiacenti.** Usare DraftTrimAdjacentSpline con i due versi, spline razionali e polinomiali, piano sulla base o esterno di 1 o 3. Provare le tangenti 0,15, 0,2, 0,3, 0,4, 0,5 e 0,65. Controllare i vertici rispetto al semispazio conservato.

## Prove aggiuntive sulle rivoluzioni oblique

Il 16 dicembre 2026 sono state verificate in Release su Linux anche queste combinazioni fuori dalla suite permanente. Per ogni corpo sono state controllate la validità topologica e la triangolazione.

- **120 combinazioni con Tutti i fianchi.** Usare i poli (3, −1), (5, 2), (7, 2), (9, −1) nel piano raggio-quota. Provare la cubica con pesi unitari e con pesi (1, 0,85, 1,1, 1). Per il solido chiudere il meridiano con un segmento orizzontale. Ruotare di 0,3, −0,4, 1,1, −3,3, 5,9 e 2π radianti. Usare un piano per l’origine con normale (0,8t, −0,6t, 1) per t pari a 0,001, 0,04, 0,07, 0,095 e 0,105. Applicare −0,6 radianti sulla lamina e +0,6 sul solido. La selezione deve contenere il solo fianco curvo.
- **72 combinazioni con tracce parziali o prolungate.** Ripetere la prima prova sostituendo i cinque valori di t con 0,115, 0,13 e 0,15. Il piano può oltrepassare il bordo di raggio 9.
- **10 lamine con quattro fino a otto tracce.** Per ogni grado n da 4 a 8 usare una Bézier con poli di raggio 4 + 8i/n e quota (−1)^(i+1) × binom(2n, 2i) / binom(n, i), per i da 0 a n. Ruotare di 90° e 360°. Applicare −0,6 radianti con piano per l’origine e normale (0,015, −0,01, 1). Verificare che il numero di fasce sia n.

## Criteri e limiti

- Per un singolo fianco NURBS con traccia non isoparametrica il calcolo deriva la curva di intersezione direttamente dalla superficie. Richiede estremità isoparametriche sulle basi e una radice trasversale per ogni linea della famiglia scelta. La verifica delle quote usa i pesi positivi e confronta le file sulle pezze di Bézier. Se non può dimostrare l’ordine, il comando può ancora rifiutare una pezza valida.
- La selezione automatica riconosce due basi parallele, la base anulare unica di un meridiano che torna alla quota iniziale e le due chiusure radiali dei settori coassiali. Se non riesce a ricavare una direzione comune, esclude solo le facce piane parallele al piano neutro. In questi casi controllare la selezione prima di confermare.

- [fk_draft_collision.cpp](../kernel/fk_draft_collision.cpp) tratta i contatti tra due fianchi spline sul contorno esterno. Per le creste sulla stessa base usa l’avanzamento medio normalizzato dei due parametri. Per quelle passanti abbina gli intervalli sui due fianchi e segue la quota. Verifica entrambe le curve UV contro il bordo 3D. Se il contatto attraversa una giunzione tangente di un profilo estruso, il calcolo può riunire le campate di Bézier del contorno esterno e ripetere il taglio. La faccia riunita eredita le origini di tutte le campate. Le divisioni interne alla catena possono sparire. Per due fianchi curvi consecutivi selezionati con la stessa pendenza e tangenti distinte, il calcolo suddivide la cresta 3D e i due rifili UV al passaggio sul nodo. Ripristina la generatrice fra la base e il punto di contatto, divide la faccia e ricalcola i riferimenti per incidenza. Due confluenze speculari possono condividere il vertice. La propagazione automatica della selezione si ferma ancora allo spigolo. Anche senza una catena comune, se i fianchi mobili formano un ciclo sul contorno esterno e ogni coppia consecutiva ha due intersezioni sulla base, il calcolo verifica l’ordine dei tagli. Dai piani tangenti di tre pareti ricava un candidato. Se le altre non convergono sullo stesso vertice, cerca le confluenze di tre pareti consecutive. Procede da quella più distante dalla base tagliata, chiude due creste e ne apre una fra le pareti superstiti. Riutilizza i vertici coincidenti entro tolleranza. Conserva le creste verso i punti esterni e scarta le intersezioni oltre la fine del materiale. Questa costruzione richiede una base senza fori. Restano limitanti le reti con cicli interni o prive di un ordine di riduzione regolare, le sovrapposizioni estese e le creste che tornano più volte sulla stessa generatrice.
- [fk_draft_contact.cpp](../kernel/fk_draft_contact.cpp) estrae i contorni passanti delle estrusioni a basi piane, inverte le pareti interne e applica lo sformo con il segno opposto al volume del foro. Se i contorni delle basi si incontrano o perdono il loro annidamento, sottrae i volumi e compone la genealogia. Restano necessari contorni chiusi, tagli booleani validi e almeno una porzione di entrambe le basi.
- [fk_draft_revolution.cpp](../kernel/fk_draft_revolution.cpp) richiede bordi circolari e, per i settori, chiusure radiali. Se il piano attraversa un bordo circolare, il calcolo obliquo cerca il prolungamento necessario agli estremi della proiezione radiale. Usa il tratto terminale di Bézier per le spline e le NURBS, oppure continua il cerchio o l’ellisse. Sul meridiano prolungato occorre un numero costante di intersezioni trasversali. Questa costruzione esclude le fusioni interne e i prolungamenti con pesi non positivi. Sulle fasce sferiche a giro completo il calcolo usa direttamente il cerchio neutro attorno alla direzione di estrazione, anche quando due intersezioni sullo stesso meridiano si fondono. I tagli del cono sulle basi devono essere chiusi e restare sulla stessa falda. Il calcolo cerca la quota di ciascuna cresta uguagliando i raggi delle due fasce nello stesso semipiano radiale. Rifiuta creste degeneri, inversioni e attraversamenti dell’asse. Su cilindri e coni la generatrice si può prolungare fino a un piano esterno senza attraversare il vertice. Su un toro usa il verso dei bordi per ricostruire il tratto di meridiano anche se attraversa la cucitura. Sono necessari due bordi circolari distinti.
- [fk_draft_profile.cpp](../kernel/fk_draft_profile.cpp) usa l’asse del prisma per rifilare i fianchi e la normale al piano neutro per calcolare l’angolo. Con piano obliquo uno smusso piano può esaurirsi se il poligono delle corde è convesso e i fianchi curvi conservano le adiacenze. Con tiro assiale un raccordo convesso circolare inferiore a 180° tra due piani tangenti può terminare nel vertice del cono. Il calcolo usa la velocità della corda per individuare la quota di chiusura e ripristina gli archi sulle sezioni superstiti. Per i raccordi NURBS a raggio variabile su due piani tangenti cerca una sezione isoparametrica circolare sul piano neutro e verifica il raggio sui tratti razionali con polinomi di Bernstein. Servono due basi e due bordi laterali distinti. Se la traccia è una spline razionale piana tangente a entrambi i piani, la costruzione può estrudere direttamente la traccia e sformare la parete risultante. Se la sezione razionale quadratica ha tre poli e si ripiega a un estremo, il calcolo cerca una seconda intersezione con il piano adiacente. Divide la freccia per 1 − coseno eliminando la radice doppia all’estremo. Inserisce la quota critica nella superficie e rifila il bordo di entrambe le facce. Per una conica simmetrica con tre poli e pesi estremi uguali, il primo collasso può avvenire al centro. Il calcolo usa la simmetria per trovare i punti di contatto, suddivide il raccordo in due facce e inserisce un vertice dove inizia la cresta. Il bordo di divisione prosegue sul tratto liscio fino alla base. Alla chiusura completa i due piani tangenti si incontrano oltre l’apice. La ricostruzione richiede tiro assiale, pendenze uguali e poligono delle corde convesso. Per una quadratica asimmetrica il calcolo cerca il minimo del raggio di curvatura nel parametro originale. Se il collasso nasce all’interno, la sezione si divide in due rami. Dopo la fine del ramo corto il piano adiacente rifila il ramo lungo fino all’apice. Per un collasso dagli estremi si determina invece l’ultimo parametro ammesso dai due piani.
- Una sezione neutra non nulla può richiedere la riapertura di una o due punte nel prisma temporaneo. La storia collega i nuovi vertici e bordi agli apici originali. Se il piano neutro passa per una punta, la traccia vincola un solo punto. Su un corpo convesso a facce piane o su un prisma concavo anche con fori poligonali e fianchi piani, l’angolo costante determina un cono nel verso divergente e uno spigolo fra piani nel verso convergente. Questa scelta vale anche per un raccordo iniziale a sezione non circolare. Il fronte concavo usa una corda inizialmente nulla solo se le estremità si separano. I tagli diretti sul cono che nasce da una punta restano distinti dai tagli su un raccordo di raggio neutro positivo. Ai nodi con tangenti distinte prolunga separatamente le due campate di Bézier e ne cerca l’intersezione a ogni quota. Se due spline con uguale pendenza non si incontrano con il prolungamento naturale e la velocità parametrica cala verso l’esterno, il calcolo ritenta con una correzione tangenziale di quinto grado oltre l’estremo. La correzione conserva le prime quattro derivate al bordo. Una cuspide singolare o una campata esaurita possono ancora impedire lo sformo.
- [fk_draft_sections.cpp](../kernel/fk_draft_sections.cpp) riconosce quote omogenee separabili in un prodotto di due funzioni e controlla che le tracce e i bordi proiettati siano rettilinei. Per le reti di rette oblique verifica la proporzionalità della quota al prodotto delle distanze con segno dalle rette su ogni campata. Le facce della rete hanno normali distinte lungo le creste. Per le sezioni circolari di un paraboloide verifica la legge quadratica sulla superficie prima di ricostruire i bordi sul cono. La costruzione delle reti rettilinee richiede un contorno rettangolare in UV con proiezione regolare. Non copre diramazioni curve arbitrarie o porzioni interamente coincidenti con il piano neutro.
- In [fk_draft_front.cpp](../kernel/fk_draft_front.cpp) il calcolo segue il profilo anche tra il piano neutro esterno e la base iniziale. Il documento salva l’indice di ciascuna componente. Se il ricalcolo elimina una componente richiesta, la funzione segnala che manca. Una modifica che cambia l’ordine delle componenti richiede una verifica dei riferimenti.

### Anelli e cavità dopo operazioni booleane

[Classificazione, formule e comandi di verifica](consolidamento-kernel.md#recupero-delle-sequenze-originali). Dopo ciascuna delle tre correzioni sono stati ripetuti `rb.cpp` sui semi 0–2199 e `sh.cpp` su 0–599. Stessi esiti e campi di volume dei registri precedenti in tutti i 2.800 casi, comprese le segnalazioni pregresse di volume (19 e 1). In `rb` si contano 1.566 esatti e 412 validi senza certificazione indipendente del volume. In `sh` sono rispettivamente 476 e 57. Nessun caso esatto perso. Le prove permanenti in memoria comprendono un prisma a cinque lati con due fori, prima e dopo Svuota, soglie dell’apice e seconda posa riletta. Per due raggi diversi si aggiungono 36 combinazioni in tre pose, anche a distanza di metri. Su Linux i tre test e le tre suite mirate di confronto, stress e rilettura sono passati con ASan e UBSan.

### Sformo a raggio costante

Il pannello offre **Conico** (predefinito anche sui documenti precedenti) e **Raggio costante**. La seconda scelta richiede il formato 110, partecipa alla chiave di anteprima e segue la modifica della funzione. Il raggio è misurato nel piano normale alla guida. La sezione di un cilindro inclinato tagliato da un piano orizzontale è in genere ellittica.

`draftConstantRadius` riconosce le due facce piane tangenti a un raccordo, incluse le sezioni razionali riconosciute da Svuota. Contrae i raccordi con offset nullo, cuce gli appoggi, sforma le facce originali superstiti e cerca ciascuna guida con la coppia di origini delle facce. Riapplica Raggio in ordine decrescente. Due guide candidate con gli stessi appoggi vengono rifiutate. Nessun recupero per distanza e nessun ritorno automatico a un raccordo conico. Questa prima implementazione è limitata a solidi con un guscio, raccordi con appoggi piani ricostruibili e chiusure che il raccordatore sa riprodurre. Non copre raccordi a raggio variabile né appoggi liberi generici.

Linux, 20 casi con 1, 2, 4, 8 e 12 raccordi, due segni e due pose con rilettura. Verifiche di raggio, storia delle facce, tangenza e volume. Per le sole verticali il riferimento sottrae al volume del prisma sformato le aree asportate nei piani normali alle guide, moltiplicate per la loro lunghezza. Altri quattro casi con R4 e R2 verificano volume e numero di facce rispetto allo sformo seguito dai due raggi. Prova Qt automatica su Wayland e fuori schermo con selezione nel pannello, conferma e rigenerazione dei quattro R6 dopo rilettura.

## Vaschette inclinate con anelli di fondo

Con i verticali raccordati dopo lo sformo la sezione orizzontale è
ellittica. Quando un verticale si esaurisce, le pezze contigue del fondo
possono lasciare suddivisioni senza vincolo fra gli stessi due piani.
Si riuniscono solo attraverso nodi bivalenti per incidenza. Lo spigolo
conserva come origini tutte le pezze interessate. Rimane il controllo
contro l'inversione degli spigoli della cavità.

Con i verticali raccordati prima dello sformo la sezione ha raggio
variabile. Attraversato il toro che si contrae si usa il piano opposto
del quadrilatero per stabilire l'intervallo residuo del cono. Il raggio
alla quota h è R + h tan(a) − t/cos(a). Un raggio negativo nel
riferimento originale non esclude un tratto positivo. In questo caso si
restituiscono le generatrici e l'arco sulla base superstite. Il prolungamento
del cono concavo oltre un apice preesistente può richiedere una diversa
topologia. Il caso ad angolo uniforme è descritto sotto.
Nessuno scambio di lavorazioni nella costruzione.

La campagna ripetibile usa il target forgekernel_ring_cases e
`python3 tools/run_ring_cases.py forgecad-release/kernel/forgekernel_ring_cases --series matrix --output matrix.tsv`.
Le alternative sono review per i 264 casi esterni e reserved per la
controprova. Le righe di rifiuto rendono non nullo il codice di uscita.
Rapporti fra raggio verticale e spessore 0,3 / 0,5 / 0,95 / 1 / 1,05 /
1,5, angoli ±0,5°, ±1°, ±3°, entrambi gli ordini dei verticali, raggi
uniformi o misti, gusci aperti e chiusi, rettangoli, L e pentagoni.
Sulla L della matrice si tiene R5 al concavo. Tre pose con rilettura.

Per i coni il riferimento integra le sezioni arretrate, troncando
sia i raggi convessi sia quelli concavi al loro annullamento. Per i
cilindri inclinati con fondo interno vivo si confronta il volume
asportato con l'integrale delle sezioni interne. Si proietta la
differenza fra il settore e il cuneo dal piano normale all'asse del
cilindro. L'ordine inverso costituisce anche una seconda verifica
quando il fondo si esaurisce. Lo scarto relativo ammesso resta 1e-7.

## Proprietà di massa sulle campate brevi

Sul prisma a L il fit con eventi di contatto produceva intervalli di
parametro di circa 3·10⁻¹⁴. Le derivate alle estremità arrivavano a
invertire le normali della pezza 28. Quando l'intervallo aggiunto è
sotto entrambe le soglie già usate per il fit e per la risoluzione della
guida, si scarta quel tentativo. Si ripete il fit sulla guida originale,
con le verifiche di errore esistenti. Svuota riconosce anche le sezioni
circolari NURBS che chiudono il cono. La riparametrizzazione del cono
con riferimento negativo è circoscritta al fondo che si contrae.

Su Mouse 110, impronta c9ffe9ddff3d30daa2d2ab9642417f75e5deb368356e96f0adffa0c8fd96c5df,
la faccia 42 è già presente in Spessore 1. Dopo Raccordo 16 il suo
rifilo comprende il bordo 145. La curva spaziale e la carta del supporto
hanno partizioni diverse. Con la tolleranza predefinita sono coinvolte
anche altre facce. Non si assimila un rifilo approssimato a uno esatto.

Se la quadratura vettoriale esaurisce le suddivisioni su una NURBS, la
ripresa contrae la rete per colonne locali e divide i tratti invertiti
anche ai passaggi di campata delimitati dai campioni di inversione.
Per ogni componente si sommano gli errori assoluti di Gauss–Kronrod
sulla fin, tenendo conto dei tratti già accettati. Stesso limite 30,
stessa tolleranza relativa e stesso criterio di arrotondamento.
La stima di quadratura non è una prova dell'errore geometrico del modello.
I limiti di risoluzione restano errori se il budget è superato.

## Svuota con un fondo di raggio appena superiore allo spessore

Si conserva il risultato ordinario quando riesce. Un limite di fit
o un dominio toroidale singolare permettono di riprovare con le
carte circolari, mantenendo le stesse tolleranze.

Sui supporti paralleli il cerchio di contatto conserva il parametro.
La carta viene ricavata dalla stessa fin. Su ciascuna faccia si controllano
i tre coefficienti vettoriali di C + X cos(t) + Y sin(t) sia sulla sorgente
sia sulla parallela. La somma degli scarti limita l'errore sull'intero
intervallo. Sul toro le fasi consecutive si riportano allo stesso giro
solo se l'anello lineare si chiude. Restano i controlli di regolarità.
Il seme 2070 conserva il volume 11585,470297 mm³ anche nelle pose rilette.

Sul contatto cilindro–NURBS del seme 2032 la ricerca dell'intersezione
perde rango. Esaurito il fit, si può estrarre il bordo isoparametrico
della pezza parallela a sezioni circolari. Il residuo radiale sul
cilindro si limita in coordinate omogenee su ogni campata cubica.
Restano i controlli della pezza e dei rifili. Il limite sul bordo non
certifica tutta la superficie libera.

La prova indipendente con raccordi cilindrici e fondo superstite integra
l'area orientata delle sezioni per angolo della normale. Per ciascun
piano tangente l'integrale in altezza comprende un arco circolare e
un tratto lineare. Con R di fondo maggiore dello spessore, invertire
l'ordine delle operazioni omette il raccordo interno e cambia il volume.
La prova di soglia comprende R 1,99, 1,999, 2, 2,001 e 2,01 su spessore
2 in entrambi i versi. Si confrontano anche le normali orientate dei
bordi toroidali in ciascuna posa.

## Apici multipli e contorno concavo

Le pareti divise in fasce da più apici si possono riunire per la sola
cavità quando i supporti adiacenti coincidono e ciascun gruppo ha
un'unica condizione di apertura. Si trasportano tutte le origini attraverso
la fusione e l'offset. L'esterno conserva le sue suddivisioni.
Sui semi 18, 19 e 429 la quadratura impediva prima di raggiungere
questo secondo problema. Per il confronto con l'ordine inverso si
ritenta anche il riferimento conico esterno al tronco, a fondo vivo.

Con un apice concavo, una sola apertura e un anello di fondo interamente
contratto, si prolungano le generatrici incidenti fino al piano di base.
Il profilo deriva dalla faccia opposta di ciascuna pezza. Si verifica il
solido esterno ricostruito prima di traslare il piano neutro di t/sin(a).
La cavità viene sottratta dal corpo originale. Rimangono obbligatori
il controllo di chiusura e il bilancio di volume. L'operazione richiede
sformo uniforme, contorno semplice, tratti rettilinei e archi minori.
Fuori da queste ipotesi il prolungamento resta un limite del metodo.
I semi 2039 e 2079 comprendono la scomparsa del raccordo concavo.
Nelle sezioni di controllo si arresta anche il contributo concavo
all'apice.

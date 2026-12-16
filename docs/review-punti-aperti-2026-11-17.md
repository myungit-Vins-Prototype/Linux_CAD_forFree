# Punti ancora aperti della review — 17 novembre 2026

## Stato al 4 dicembre 2026

**Regressioni CI del 3 dicembre.** Il Loft G1 e il giunto
booleano che fallivano su Linux e macOS passano nelle prove
locali. [Diagnosi e verifiche](#regressioni-ci-su-loft-e-giunto-booleano).

**K10.6, sezioni senza corrispondenza proiettiva.** Il Wrap
restringe l’intersezione con una sezione monotona anche quando i
parametri proiettati delle due tracce non possono essere allineati.
[Venti configurazioni](#k106--sezioni-senza-corrispondenza-proiettiva).

**K10.6, attraversamenti multipli della stessa sezione.** Il Wrap
verifica che il punto testimone resti fuori dal rifilo confrontato
anche quando la sezione mediana lo attraversa più volte.
[Dieci configurazioni](#k106--attraversamenti-multipli-della-stessa-sezione).

**K10.6, riparametrizzazione proiettiva e sezioni uniche.** Il Wrap
allinea una proiezione comune e distingue i rifili anche quando
essa cambia verso lontano dalla sezione esaminata.
[Venti configurazioni](#k106--riparametrizzazione-proiettiva-e-sezioni-uniche).

**K10.6, proiezione monotona su basi razionali diverse.** Il Wrap
dimostra l’identità di una proiezione monotona e separa le tracce
anche con gradi diversi o pesi non proporzionali.
[Dieci configurazioni](#k106--proiezione-monotona-su-basi-razionali-diverse).

**K10.6, coordinata monotona comune.** Il Wrap multifaccia
distingue rifili che condividono tre punti interni quando i poli
di una coordinata monotona e la base razionale sono comuni.
[Dieci configurazioni](#k106--coordinata-monotona-comune).

**K10.6, quarti della campata e separazioni strette.** Il Wrap
multifaccia distingue tracce che condividono il punto a metà e
conclude separazioni che esaurivano le suddivisioni.
[Venti configurazioni](#k106--quarti-della-campata-e-separazioni-strette).

**K10.6, confronto delle tracce con stessi estremi e derivate.**
Il certificatore può escludere una coppia quando il punto a metà
di un rifilo cade fuori dall’intera traccia opposta.
[Dieci configurazioni](#k106--confronto-delle-tracce-con-stessi-estremi-e-derivate).

**K10.6, rifili con curvatura comune nel Wrap multifaccia.** Il
certificatore confronta la variazione della curvatura lungo
l’arco agli estremi regolari.
[Dieci configurazioni](#k106--rifili-con-curvatura-comune-nel-wrap-multifaccia).

**K10.6, rifili con tangenti comuni nel Wrap multifaccia.** Il
certificatore esclude le coppie con curvatura incompatibile agli
estremi regolari. [Dieci configurazioni](#k106--rifili-con-tangenti-comuni-nel-wrap-multifaccia).

**K10.6, rifili con estremi comuni nel Wrap multifaccia.** Il
certificatore esclude le coppie con tangenti incompatibili,
anche quando la derivata all’estremo è nulla.
[Configurazioni verificate](#k106--rifili-con-estremi-comuni-nel-wrap-multifaccia).

**K10.6, inviluppi sovrapposti nel Wrap multifaccia.** Il confronto
spline usa il budget aritmetico dopo aver verificato gli estremi
opposti. Cinque giunzioni parziali passano con 52–56 appoggi dai
rifili sovrapposti. [Dieci configurazioni](#k106--inviluppi-sovrapposti-nel-wrap-multifaccia).

**K10.6, appoggi distanti nel Wrap multifaccia.** Il certificatore
planare conserva il budget per le giunzioni effettive anche con
54 appoggi distanti. [Dieci configurazioni](#k106--appoggi-distanti-nel-wrap-multifaccia).

**K10.6, copertura continua dei trim piani.** L’estrazione delle
campate B-spline fino al grado dodici usa il budget aritmetico del
certificatore. Passano giunzioni parziali e fori con rifili interni.
[Prove di copertura](#k106--copertura-continua-dei-trim-piani).

**K10.6, rifili dal decimo al dodicesimo grado.** Otto geometrie
valide sono certificate e due intrusioni respinte. La suddivisione
esatta di Bernstein recupera un distacco quasi tangente che supera
il budget dei resti. [Dieci casi e confronto](#k106--rifili-dal-decimo-al-dodicesimo-grado).

**K10.6, rifili di grado nove e ricerca dei vuoti.** Otto geometrie
valide sono certificate. Due intrusioni sono escluse e il Wrap
pubblico respinge il foro che prima sfuggiva alla scansione.
[Dieci casi e confronto](#k106--rifili-di-grado-nove-e-ricerca-dei-vuoti).

**K10.6, rifili di grado otto e crescita dei resti.** Otto geometrie
valide sono certificate e due intrusioni respinte. La prova riduce
anche i coefficienti su più componenti quando ne verifica i rapporti
esatti. [Dieci casi e confronto](#k106--rifili-di-grado-otto-e-crescita-dei-resti).

**K10.6, molteplicità delle radici dei rifili.** Il Wrap multifaccia
certifica otto ulteriori casi di grado sette con contatti pari
oppure zeri agli estremi. Due intrusioni con attraversamenti interni
sono verificate come rifiuti. [Dettagli](#k106--molteplicità-delle-radici-dei-rifili).

**K10.6, dieci casi con rifili di grado sette.** Otto casi validi di
restrizione, giunzione e fattorizzazione ora ottengono il certificato
nel Wrap multifaccia. Due intrusioni restano escluse dalla prova.
[Esiti](#k106--dieci-casi-sui-rifili-di-grado-sette).

**Dieci punti su appoggi cubici, inversione e quadratura.** Otto
correzioni, una verifica di rifiuto geometrico e un limite riprodotto
sulle campate quadratiche in V. [Esiti e riproduttori](#dieci-punti-su-appoggi-cubici-inversione-e-quadratura).

**K10.6, appoggi densi.** Verificati il grado due in U oltre 256
celle e gli appoggi inclinati con 1.025 campate a pesi non fattorizzabili.
[Prove e limiti](#k106--appoggi-quadratici-e-quote-affini-su-griglie-dense).

**Dieci punti su Wrap, inversione e quadratura.** Cinque correzioni,
tre verifiche di rifiuto geometrico e due limiti riprodotti.
[Esiti e perimetro](#dieci-punti-su-wrap-inversione-e-quadratura).

**Wrap, K10.6 e K10.2.** La prova di regolarità accetta le carte
bilineari razionali accoppiate oltre 256 campate quando i pesi sono
fattorizzabili. Il certificatore fra piani copre le immagini di grado
sette. [Prove e limiti](#k106-e-k102--carte-accoppiate-e-grado-sette-fra-piani).

**Dieci passi su Spessore, Wrap, quadratura e anteprime.** Sette
correzioni e tre verifiche di perimetro, comprese le chiavi
genealogiche di Raccordo, Elica e Filettatura.
[Riscontri](#dieci-passi-su-spessore-wrap-quadratura-e-anteprime).


**K10.5, ritagli e grado in Spessore.** La prova dei bordi supera 32
ritagli e accetta tracce curve fino al grado otto entro il limite di
composizione. [Verifiche](#k105--ritagli-annidati-e-gradi-di-spessore).


**K10.5, pelle di Spessore istanziata.** Il controllo continuo del foro
usa la posa relativa al supporto anche con pelli trasformate.
[Verifica e perimetro](#k105--pelle-istanziata-di-spessore).


**K10.6 e altri dieci punti.** Il Wrap su due appoggi razionali da
257 campate passa con una prova globale della regolarità. Seguono
sette correzioni e tre verifiche di perimetro su Wrap, Spessore,
quadratura e inversione periodica.
[Dettagli](#k106--carte-razionali-a-257-celle-e-dieci-punti-successivi).


**Dieci verifiche su quote, periodi e limiti numerici.** Correzioni nel
modello di quota, nella tangenza multifaccia, nel Wrap periodico, nei
pesi razionali e nelle tolleranze di massa e area.
[Esiti e limiti](#dieci-verifiche-su-quote-periodi-e-limiti-numerici).

**Popup, picker, cache e risorse transitorie.** Il checkpoint aggiorna i
menu contestuali delle schede e dei pannelli, il picker di Ripetizione,
la chiave dell’estrusione associativa e il rilascio di anteprime e
reticolo. Per K10.3 sono verificate una giunzione tra basi spline
diverse e una tangenza sestica con quoziente a segni misti.
[Interfaccia e viewport](#popup-picker-anteprime-e-durata-del-viewport) ·
[Wrap multifaccia](#k103-con-basi-spline-diverse-e-quoziente-di-tangenza).

**Nove punti di review.** Curve UV periodiche, verifica dei contorni,
quadratura e corrispondenza delle pelli razionali sono trattate nel
[checkpoint seguente](#nove-punti-su-fasi-uv-contorni-quadratura-e-spessore).

**K10.6.** Il Wrap riusa la certificazione delle curve UV dopo aver
verificato che l'assemblaggio conservi le stesse fin e gli stessi
operandi. [Misure e perimetro](#k106--riuso-della-prova-sulle-fin). Il
certificatore multifaccia salta le campate lontane quando Y = V e
usa un'origine locale. [Budget e misure](#k106--campate-attive-e-budget-del-wrap-multifaccia). Per i
pannelli complanari, la prova continua lavora sulle campate
dell'immagine. [Prova del piano comune](#k106--piano-comune-con-campate-attive).
La stessa via certifica appoggi che condividono una quota quadratica e
le immagini dense dei pannelli complanari. [Prove](#k106--griglia-densa-e-quota-quadratica-comune).
La prova dai poli copre ora anche le [carte affini](#k106--griglia-densa-con-carte-affini).
Nelle immagini con dominio più ampio, conta i soli
[poli attivi nella finestra UV](#k106--poli-attivi-nella-finestra-uv).
La [scansione lineare dei poli](#k106--scansione-lineare-delle-griglie-attive)
estende la prova alle finestre più fitte del budget adattivo.
Il percorso per sorgente piana copre anche le
[quote sestiche su carte razionali adiacenti](#k106--quote-sestiche-su-carte-razionali-adiacenti).
Sulle carte polinomiali con ordinate monotone la visita restringe
la fascia di campate V anche con X accoppiata a V.
[Prove sul Wrap completo](#k106--selezione-delle-campate-su-carte-accoppiate).

**Raccordo e storyboard.** Il nuovo comando apre sul risultato attivo.
Il riordino ricalcola le dipendenze cambiate fino alla maniglia.
[Causa e prove](#raccordo-e-riordino-della-storyboard).

**K10.5.** Spessore verifica il residuo della pelle anche lungo
rette UV oblique e spline UV polinomiali o razionali fino al sesto
grado sui supporti B-spline nativi o trasformati, anche a pesi
variabili fino al bicubico. Gli estremi sul bordo del dominio
sono verificati dai poli attivi sulle spline e con limiti numerici
diretti sulle rette oblique e isoparametriche supportate.
[Prove e limiti](#spessore-lungo-tracce-uv-oblique-e-curve).
La Cucitura conserva le SP-curve fino al grado dodici nelle mappe
sestiche provate. Il residuo usa prodotti fino al grado 84 e
recupera un caso a pesi variabili che esauriva il budget.
[Checkpoint di Cucitura](#k105--mappa-sestica-cucitura-razionale-e-recupero-del-budget) ·
[Dieci riscontri successivi](#dieci-verifiche-dopo-il-checkpoint-sestico).

**K10.5.** Spessore verifica lungo i bordi isoparametrici supportati
la corrispondenza con la superficie originale spostata lungo la
normale. [Prove e limiti](#corrispondenza-dei-fori-con-la-pelle-a-distanza).

**K10.5.** Il controllo degli incroci usa l'inviluppo delle SP-curve
per escludere coppie. Rileva tangenze e attraversamenti fra i campioni
UV su spline quadratiche polinomiali e razionali.
[Prove e limiti](#tangenze-e-incroci-fra-campioni-uv).

**K10.4 e K10.5.** Il riporto vicino ai poli verifica lo scarto sul
ramo periodico restituito. Il controllo del B-rep rileva gli incroci
fra contorni in rami periodici distanti.
[Prove e limiti](#fasi-periodiche-estreme-e-incroci-dei-contorni).

**K10.4.** Il fit delle SP-curve distingue i punti regolari vicini a un
polo e recupera l'azimut limite dagli UV del ramo adiacente.
[Prove e limiti](#k104--fit-delle-sp-curve-vicino-ai-poli).

**Tavola 2D.** La freccia di aggiornamento accetta il modello cambiato con
schizzi associativi anche quando il confronto con un'impronta formato 53
non è applicabile. [Causa e verifica](#aggiornamento-tavola-2d-con-schizzi-associativi).

**K10.4.** L'inversione recupera un ramo sul lato della stima anche
quando Newton converge sul ramo opposto della B-spline piegata.
[Prove e limiti](#k104--ramo-vicino-dopo-newton).

**K10.4.** L'inversione conserva gli UV già esatti sui punti singolari.
[Prove e perimetro](#k104--continuità-degli-uv-nei-punti-singolari).

**Ripresa della review.** K10.3 resta a copertura parziale. Il riepilogo
individuava già le famiglie problematiche del Wrap multifaccia. I contatti
a `21/65` e `1/√3` sono riproduttori emersi durante le prove della famiglia
delle tangenze. La review passa a K10.4 e mantiene i casi residui di Wrap
nel registro. [K10.4 sui piccoli paralleli](#k104--minimo-sui-piccoli-paralleli).

**Ultimo checkpoint K10.3.** Il Wrap multifaccia riconosce la tangenza
a `21/65` sulla cubica e a `1/√3` sulla quartica riparametrizzata.
[Prove e limiti](#tangenze-razionali-e-irrazionali-nei-rientri)

**Avanzamento K10.3.** Verificati un contatto tangente con distanza
sestica, le giunzioni con restrizioni intervallari su domini affini,
le quote comuni sestiche e razionali di ordine superiore e le sorgenti
inclinate su tasselli curvi anche con giunzione a T.
[Prove e limiti](#copertura-k103-su-trim-e-appoggi-di-grado-superiore)


**Avanzamento K10.3 sul bordo curvo.** La prova della distanza quartica
riconosce il contatto al parametro `1/3` e rifiuta il caso che mantiene
lo stesso contatto ma scopre materiale attorno al punto.
[Prove e perimetro](#tangenza-curva-con-distanza-quartica)


**Avanzamento K10.3.** Verificati il contatto del disco al parametro
`1/3`, le giunzioni con un fattore omogeneo positivo variabile e
l'allineamento dei nodi tra domini parametrici affini.
[Prove e perimetro](#tangenza-a-13-fattori-omogenei-e-domini-affini)

**Avanzamento K10.3.** Verificati il disco tangente a un rientro
obliquo, i contatti spline al nodo e all'interno della campata e due
cambi di parametro non affini. [Prove e perimetro](#contatti-curvi-e-giunzioni-riparametrizzate)


**Aggiornamento K10.3.** Passano i nuovi riproduttori su contatto tangente
con sorgente poligonale convessa, estremi spline al nodo semplice e a
parametro normalizzato non binario, giunzioni equivalenti con un nodo
inserito o con elevazione di grado. [Criteri e limiti](#correzione-del-contatto-tangente-degli-estremi-e-delle-giunzioni)

1. **K10.3, Wrap multifaccia (copertura parziale).** Restano i contatti in cui il segno della
   distanza o la separazione dall'inviluppo spline sono inconcludenti entro
   il budget. Per estremi e giunzioni mancano le equivalenze senza prova
   esatta tra basi differenti. Sugli appoggi curvi rimangono le quote comuni
   oltre il sestico, i rapporti con numeratore oltre il quartico o denominatore
   oltre il cubico e le proiezioni generiche per cui la copertura o il residuo
   sono inconcludenti. [Copertura e casi residui](#copertura-k103-su-trim-e-appoggi-di-grado-superiore).
2. **Resto di K10.** K10.1 riguarda rappresentabilità e quadrature difficili.
   K10.2 certifica la proiezione di sorgenti B-spline a più campate,
   polinomiali e razionali, anche inclinate, non cartesiane o collocate
   per similitudine. Gli appoggi verificati comprendono B-spline,
   piani, cilindri, coni, sfere, tori, estrusioni di spline o coniche
   e rivoluzioni con meridiani rettilinei, conici o spline. Il Wrap singolo
   include anche le sorgenti periodiche in U e V. Certifica risultati
   di grado misto fino al quinto per asse. Verifica i risultati razionali
   su piani, B-spline, cilindri, estrusioni coniche e spline, rivoluzioni
   canoniche e con meridiano esplicito. Certifica anche risultati
   periodici o istanziati per similitudine e ritaglia le campate di
   estrusioni spline con proiezioni di grado superiore. Restano le
   composizioni oltre il budget. La suddivisione segue i vincoli di
   ritaglio, le cuciture con identico dominio condividono il riporto e
   il residuo canonico razionale ammette il grado 21 nel prodotto finale.
   [Ritagli, cuciture e grado](#ritagli-tangenti-cuciture-coincidenti-e-residuo-di-grado-21).
   [Rilievo sorgente nel Wrap](#k102--rilievo-sorgente-nel-wrap-a-faccia-singola).
   K10.4 ha corretto la ricerca del minimo sui piccoli
   paralleli e la perdita degli UV già esatti nella singolarità.
   Recupera anche il ramo vicino dopo la proiezione globale o Newton
   nei casi verificati. Il fit vicino ai poli è corretto sui casi
   riprodotti e il riporto periodico controlla gli UV effettivi.
   Rimangono le ambiguità entro metà dominio.
   K10.5 rileva gli incroci fra contorni separati da più periodi e
   usa inviluppi UV conservativi per i tipi supportati. Rimangono le
   intersezioni fra curve generiche, le fasi dei contorni con più
   avvolgimenti. La corrispondenza dei bordi dei fori di Spessore
   ha una prova continua per rette e spline UV polinomiali e
   razionali fino al grado sei sui supporti B-spline nativi o
   trasformati, anche a pesi variabili fino al bicubico. Sui casi
   di grado elevato usa un cono orientato e un prodotto fino al
   grado 168 quando serve conservare la correlazione con la normale.
   Mantiene anche la correlazione con i denominatori della SP-curva
   quando i pesi variano lungo la stessa geometria. Anche la prova
   bordo/carrier della cucitura copre rette e spline UV fino al sesto
   grado per i bordi cubici e i supporti compatibili. Il residuo
   razionale di cucitura conserva la correlazione fra i denominatori
   del bordo e della traccia UV. La suddivisione si adatta
   quando una traccia razionale con pesi sbilanciati attraversa
   campate diverse vicino a un estremo. La prova può restringere
   la controimmagine di ciascuna campata con formule affini o
   inviluppi Bernstein per tracce curve polinomiali e razionali.
   La composizione per differenze dei poli certifica anche i casi
   riprodotti su campate UV molto strette, con supporti polinomiali
   e a pesi variabili. La prova può anche delimitare la distanza
   con i poli attivi o, sui supporti razionali, con le curve
   di controllo trasversali. Copre i casi riprodotti con campate
   strette contemporaneamente in U e V. Restano aperti i gradi
   superiori, le altre famiglie di supporti e le verifiche
   inconcludenti entro il budget quando gli inviluppi dei poli
   e delle curve trasversali risultano troppo larghi.
   K10.6 elimina la doppia verifica delle fin NURBS, salta le campate V
   disgiunte quando Y = V e riusa una quota affine o quadratica comune.
   Il limite dai poli copre le immagini dense su appoggi complanari
   con carte affini o non lineari, anche oltre il budget adattivo.
   La prova è estesa ad appoggi con quote polinomiali distinte
   fino al sesto grado nei casi verificati, con impronte rettangolari
   che coprono la sorgente e giunzioni a quota e gradiente continui.
   Restano le giunzioni e le griglie per cui la copertura, la
   cancellazione esatta o il residuo sono inconcludenti.
   [Griglia densa](#k106--scansione-lineare-delle-griglie-attive),
   [giunzioni quadratiche](#k106--quote-quadratiche-distinte-su-appoggi-adiacenti),
   [giunzioni cubiche](#k106--quote-cubiche-su-carte-razionali-adiacenti),
   [giunzioni quartiche](#k106--quote-quartiche-su-carte-razionali-adiacenti),
   [giunzioni quintiche](#k106--quote-quintiche-e-grado-effettivo).
3. **Pannelli, anteprime e temi.** I popup delle schede e dell’aggancio
   usano il menu comune. Corretti il picker di direzione di Ripetizione
   al cambio sorgente e la chiave del riferimento nell’estrusione associativa.
   Taglia ed Estendi condividono il controllo dello snapshot alla conferma.
   In Ripetizione la variazione su un corpo unito usa gli antenati della
   sorgente anche nel pannello. Nell’editor del cartiglio un errore già visibile
   segue ora il tema. Restano le altre politiche di avvio e riuso da confrontare.
   [Verifiche dei pannelli e del PDF](#interfaccia--ripetizione-variabile-cartiglio-ed-esportazione-multifoglio).
4. **Memoria e GPU.** Misurare apertura e chiusura ripetuta di più documenti,
   annullamento di preview, cache di B-rep e risorse GPU. Distinguere memoria
   trattenuta e perdite effettive. In Wayland con Quadro RTX 3000 si è verificato
   il rilascio dei B-rep e dei VBO. È ancora da attribuire la crescita di RSS
   su 192 cicli di rendering rispetto al controllo Qt. M1 e M2 hanno correzioni mirate.
5. **Orfane e analisi statica.** Rimosso il wrapper interno
   `boundSweepSurfaceProjection`, assente dai chiamanti correnti.
   Il progetto distribuisce l'applicazione e il target kernel è
   statico, con questa dichiarazione nel namespace `detail`.
   Le calotte usano `SweepSurfaceQuery::projection`. Continua la validazione manuale
   delle segnalazioni Cppcheck. [Triage](review-generale-2026-11-20.md#copertura-e-interpretazione-delle-prove).
6. **Modellazione libera e configurazioni.** Restano i limiti nelle
   famiglie generali di raccordo, sformo, guscio e contorno apparente. La
   verifica visiva nativa macOS e i carichi prolungati su backend GPU sono
   campagne distinte. I riscontri su Cesto e Supporto si riferiscono agli
   esemplari identificati nei rapporti. Windows è lavoro di porting.

### Riepilogo review del 28 novembre

I difetti riprodotti sulle campate UV strette di K10.5
dispongono di regressioni. Il collasso di un intervallo
a un solo parametro rappresentabile resta un limite numerico.
K10.5 rimane aperto per contorni generici, avvolgimenti
multipli e famiglie fuori dalla verifica continua.

Per K10.2 sono verificate la proiezione inclinata delle sorgenti
polinomiali a più campate e cinque estensioni del Wrap a faccia
singola, oltre a sei appoggi di rivoluzione verificati nel
seguito. Restano le famiglie di appoggi e immagini escluse e le
verifiche che eccedono i limiti di composizione o suddivisione. Nel
Wrap multifaccia restano le giunzioni e le coperture dei trim
senza prova, oltre alle composizioni fuori dai limiti attuali.
Le sorgenti periodiche sono verificate con tredici suite Linux.
I risultati di grado misto aggiungono un ciclo di sette suite,
con entrambi i casi Shower Head. Tra le verifiche trasversali
restano le anteprime dei comandi elencati sopra, i popup
delle schede e dei pannelli, la profilazione della memoria/GPU,
il triage statico e le verifiche visive native su macOS.

### K10.2 — Rilievo sorgente nel Wrap a faccia singola

Una lamina spline con contorno piano aveva un rilievo interno
di 45/131072 mm nel punto verificato. La quota della sorgente
si annulla sui campioni usati per controllare il fit bicubico.
Nel riproduttore il Wrap a faccia singola pubblicava una lamina
che perdeva il rilievo con una tolleranza di 0,000001 mm.

La verifica continua riconosce sorgenti Bézier polinomiali con
coordinate X e Y identiche ai parametri, fino al grado otto per
asse. Usa il rilievo della sorgente nella quota lungo la normale
del supporto e mantiene la mappa UV affine. Si applica a una
faccia B-spline di destinazione con piano sorgente allineato
all'asse del rilievo. La verifica delle coordinate usa fino a
sedici termini esatti. Il riconoscimento condiviso con il Wrap
multifaccia conserva il limite di grado cinque per la sorgente
in quel percorso.

Il test usa il punto analitico e i campioni del fit come riscontri
indipendenti. La perdita del rilievo viene respinta prima della
pubblicazione della genealogia o della deviazione. Il controllo
positivo con rilievo biquadratico produce una lamina valida e
certificata con la normale sorgente nei due versi.
Passa anche la prova esplorativa su un appoggio B-spline
parabolico. Le regressioni mirate di mappatura su una faccia
e su più facce passano con ASan, UBSan e LeakSanitizer.
ForgeCAD Release Linux ricompilato. Passano sei suite CTest,
compresa Spessore con entrambi i casi Shower Head. Mappa
architetturale aggiornata e verificata.

#### Sorgente a più campate

Il nuovo riproduttore confina lo stesso rilievo alla cella
centrale di una sorgente con tre campate in ciascuna
direzione. Il Wrap precedente pubblicava una deviazione
di circa 2,68e-10 mm e perdeva 0,000343 mm di rilievo nel
punto analitico. Il nuovo controllo respinge il risultato
prima di aggiornare genealogia e deviazione.

Il certificatore usa l'unione dei nodi sorgente ed emessi,
limitata alla finestra di prova. Su ciascun rettangolo
compone il rilievo dai poli attivi della campata sorgente,
compresi gli estremi condivisi. Si usano i limiti di lavoro
e la tolleranza della verifica esistente. Le sorgenti sono
B-spline polinomiali native non periodiche e cartesiane,
fino al grado otto per asse. La prova riguarda il Wrap a
faccia singola quando il rilievo modifica la quota normale.

La regressione verifica nodi ripetuti nel caso negativo e
nodi semplici nel controllo positivo. Il controllo positivo
passa sia nel Wrap sia con una superficie emessa avente una
griglia diversa e con una finestra interna. Il tratto piatto
che termina sul nodo d'ingresso del rilievo viene certificato.
Passano tre regressioni sul rilievo con ASan, UBSan e
LeakSanitizer. ForgeCAD Release Linux ricompilato. Passano
sei suite CTest, compresa Spessore con entrambi i casi
Shower Head. Mappa architetturale aggiornata e verificata.

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressioni del Wrap](../kernel/tests/test_mapping_global_validation.cpp).

#### Sorgenti razionali a una o più campate

Due riproduttori con pesi variabili perdono circa 0,000343 mm
di rilievo. Il Wrap precedente dichiarava una deviazione di circa
1,35e-10 mm su una campata e 2,68e-10 mm su tre campate per asse.
La prova continua ora respinge entrambi prima di aggiornare
genealogia e deviazione.

La prova estende il caso cartesiano a B-spline native non periodiche
a pesi positivi, entro il grado otto per asse. Su ogni campata verifica
l'identità omogenea XW=UW e YW=VW sui coefficienti originali.
Usa i nodi della sorgente e dell'immagine per isolare i poli attivi.
Nel residuo compone i denominatori della sorgente e della faccia di
destinazione. Può usare il residuo proiettato per seguire una normale
variabile. La proiezione inclinata con contributo del rilievo alle
UV è descritta nella sezione seguente.

I controlli positivi usano un rilievo razionale, pesi variabili
in entrambi gli assi e destinazioni B-spline piana, razionale e
parabolica. Un caso con coordinate alterate resta fuori dal
certificatore cartesiano. Nella Release Linux passano sei suite
CTest, compreso Spessore con entrambi i casi Shower Head.
Passano anche le tre regressioni mirate sul rilievo con il
certificatore compilato con ASan e UBSan e con LeakSanitizer
attivo. Mappa architetturale aggiornata e verificata.

#### Proiezione inclinata di sorgenti razionali

Il riproduttore su tre campate per asse perde circa 0,000343 mm
di rilievo con il solo fit campionato. Con il piano sorgente
inclinato e ruotato, la perdita produce uno scarto superiore a
0,00001 in ciascuna delle due UV al punto di controllo. Il Wrap ora
respinge il risultato prima di aggiornare genealogia e deviazione.

La verifica proietta i poli omogenei attivi, centrati sul piano
sorgente, nelle due coordinate UV e nella quota normale. Usa
i rapporti Bernstein per individuare tutte le campate di
destinazione interessate e compone le funzioni Cox con lo stesso
denominatore della sorgente. La prova combina il residuo con la
normale naturale dell'appoggio. Vale anche quando i parametri
della sorgente differiscono dalle coordinate cartesiane.

I controlli positivi coprono uno spostamento e una rotazione
del piano di riferimento, nodi interni nella sorgente e
nell'appoggio piano, e appoggi parabolico e razionale. La prova
richiede sorgenti B-spline native non periodiche a pesi positivi
e un appoggio B-spline. Il limite di grado dei prodotti e il
budget di suddivisione possono lasciare inconcludente una
composizione. Il seguito aggiunge le sorgenti polinomiali inclinate
e altre famiglie di appoggi.

ForgeCAD Release Linux ricompilato. Passano le sei suite CTest,
inclusi entrambi i casi Shower Head. Le quattro regressioni sul
rilievo passano con il certificatore compilato con ASan e UBSan e
LeakSanitizer attivo. Mappa architetturale aggiornata e verificata.

#### Sorgenti polinomiali inclinate e cinque estensioni

Il riproduttore polinomiale confina un rilievo di circa 0,000343 mm
alla campata centrale di una griglia con tre campate per asse. Il piano
inclinato fa cambiare anche entrambe le UV. Il Wrap precedente accettava
il risultato del fit, mentre la prova continua ora lo respinge prima di
aggiornare genealogia e deviazione. Passa il controllo con un rilievo
biquadratico su nodi semplici e con la proiezione che attraversa le
campate dell'appoggio.

La prova usa lo stesso reticolo per le due UV e la quota. Per le
sorgenti polinomiali il denominatore è uno. Le sorgenti razionali
conservano i pesi positivi. I rettangoli della prova seguono i nodi
della sorgente e dell'immagine. La normale usata è quella naturale
dell'appoggio.

| Punto successivo | Verifica |
| --- | --- |
| Carte non cartesiane con piano allineato | Il Wrap certifica la proiezione dei poli, sia con pesi unitari sia con pesi variabili. Una vecchia immagine con poli sorgente spostati è respinta. |
| Sorgenti collocate per similitudine | La prova legge i poli della base e applica il collocamento in intervalli. Passano sorgenti polinomiali e razionali riflesse, ruotate, traslate e scalate. |
| Appoggio piano analitico | Passano sorgenti polinomiali e razionali con piano inclinato e destinazione ruotata. Il residuo conserva la quota normale. |
| Cilindro | Una sorgente polinomiale inclinata attraversa la giunzione a 2π. La posizione del risultato è confrontata con la formula del cilindro. |
| Estrusione con generatrice spline | Una sorgente polinomiale inclinata attraversa un nodo della generatrice quadratica. La posizione è confrontata con la formula della generatrice e con la quota normale. |

Restano aperte le sorgenti periodiche e le sorgenti razionali su
cilindri ed estrusioni. Il seguito tratta le sorgenti polinomiali
su appoggi di rivoluzione. I prodotti Bernstein e il budget di suddivisione
limitano le combinazioni certificabili. La prova della posizione
è distinta dalla verifica topologica del corpo.

ForgeCAD Release Linux ricompilato. Passano le sei suite CTest
mirate, incluse le cinque suite di mappatura e Spessore con
entrambi i casi Shower Head. Le dieci regressioni sul Wrap a
faccia singola passano con il certificatore compilato con ASan
e UBSan e LeakSanitizer attivo. Mappa architetturale verificata.

#### Sei appoggi di rivoluzione nel Wrap a faccia singola

La prova usa le due coordinate UV ottenute dai poli della sorgente
polinomiale inclinata. Adatta l'ordine dello sviluppo di seno e coseno
per rispettare il limite di grado dei prodotti Bernstein e mantiene un
resto intervallare a ogni ordine. Per cono, sfera e toro fattorizza il
raggio con segno nella normale naturale. Quando l'asse è esattamente
unitario può ruotare il prodotto vettoriale calcolato sul meridiano e
conservare un solo fattore angolare. La prova controlla la regolarità
rispetto alle derivate naturali nelle due rappresentazioni.

| Appoggio | Nuova verifica |
| --- | --- |
| Cono | Passano i due lati dell'apice, su finestre regolari con raggio di segno opposto. |
| Sfera | Passa il confronto con posizione e normale a latitudine diversa da zero. |
| Toro | Passa una sorgente che attraversa entrambe le giunzioni con parametri da negativi a positivi. |
| Meridiano rettilineo | Passa la rivoluzione di una retta inclinata rispetto all'asse. |
| Meridiano ellittico | Passa un arco ritagliato, con confronto indipendente delle derivate del meridiano. |
| Meridiano spline | Passa la transizione attraverso il nodo interno del meridiano quadratico. |

Nei sei casi i controlli valutano l'operazione pubblica, confrontano
un punto con la formula geometrica e richiedono la prova continua su
una finestra interna. Nel percorso precedente mancava la prova su
queste sorgenti. Una variante del toro con fase prossima a 2π
restava aperta. Il massimo misurato sulle sonde era circa 1,974e-8 mm
con budget 2e-8 mm, mentre il limite continuo era inconcludente
e il fit di recupero esauriva la griglia. La correzione è descritta
nella sezione seguente.

ForgeCAD Release Linux ricompilato. Passano le sei suite CTest
mirate, incluse le cinque suite di mappatura e Spessore con
entrambi i casi Shower Head. Le 16 regressioni sul Wrap a faccia
singola passano con il certificatore compilato con ASan e UBSan
e LeakSanitizer attivo. Mappa architetturale aggiornata e verificata.

#### Fasi del toro e sorgenti razionali su estrusione

Il riproduttore riapre il Wrap sul toro con entrambe le fasi
prossime a 2π. Lo stesso appoggio con fasi prossime a zero
riusciva, mentre vicino a 2π il fit di recupero esauriva la
griglia. Una prova a fase fissa con differenze finite meno
ravvicinate recupera il risultato. Il Wrap sul toro usa ora il
passo dello 0,5% della campata per le derivate del fit, con gli
stessi budget del fit e della verifica continua. La regressione
passa con la fase iniziale prossima a 2π e con un riscontro
geometrico indipendente oltre entrambe le giunzioni.

Per una sorgente B-spline razionale su un'estrusione con generatrice
B-spline, la prova compone le basi Cox con il numeratore e il peso
della UV sorgente. Posizione, coordinata assiale e quota normale
condividono il denominatore composto nel residuo. La direzione
d'estrusione è costante. La prova usa il suo prodotto vettoriale
con la tangente della generatrice e conserva il fattore positivo
nella verifica della regolarità.

Passano le generatrici quadratiche a pesi unitari e variabili,
con curvatura e attraversamento di un nodo interno. Entrambi i
controlli confrontano il punto prodotto con un calcolo indipendente
sui poli e richiedono il limite continuo. Il seguito tratta le
sorgenti razionali su cilindri ed estrusioni di coniche.
Continuano ad applicarsi i limiti di grado e suddivisione.

ForgeCAD Release Linux ricompilato. Passano tutte le sei suite CTest
mirate, inclusi entrambi i casi Shower Head. Le 18 regressioni sul
Wrap a faccia singola passano con ASan e UBSan sui due moduli
modificati e LeakSanitizer attivo. Mappa architetturale verificata.

#### Sorgenti razionali su cilindri ed estrusioni di coniche

Con una fase razionale A/W, la prova sviluppa seno e coseno
attorno al centro di ciascun intervallo e porta i termini e il
resto intervallare a una potenza comune di W. La coordinata
assiale e la quota sono portate allo stesso denominatore.
Per la normale naturale usa la tangente della generatrice
e la direzione d'estrusione. Il fattore positivo del peso
rientra nella verifica della regolarità.

Passano il cilindro con attraversamento della giunzione per
fasi prossime a zero e a 2π, e un'estrusione ellittica riflessa
con direzione obliqua. L'ellisse è ritagliata su un periodo
e la proiezione lo attraversa con pesi che variano nelle due
direzioni della sorgente. I controlli confrontano il risultato
con una formula indipendente e richiedono la prova continua
anche su una finestra interna. Nel percorso precedente le
geometrie erano prodotte con il solo controllo campionato
del fit interno.

Il seguito tratta le sorgenti razionali su cono, sfera e toro.
Continuano ad applicarsi i limiti di grado e di suddivisione.

ForgeCAD Release Linux ricompilato. Passano tutte le sei suite CTest
mirate, inclusi entrambi i casi Shower Head. Le 20 regressioni sul
Wrap a faccia singola passano con il certificatore compilato con
ASan e UBSan e LeakSanitizer attivo. Mappa architetturale verificata.

#### Sorgenti razionali su cono, sfera e toro

Il certificatore compone le coordinate angolari con i pesi
della sorgente e porta posizione, quota e tangenti naturali
allo stesso denominatore positivo. La formula fattorizzata della
normale conserva il segno del raggio, così verifica anche i
rami a raggio radiale negativo. Il peso delle tangenti rientra
nel controllo di regolarità senza alzare il limite di grado.

Passano entrambi i lati regolari del cono, la sfera a latitudine
non nulla e l'attraversamento delle due giunzioni del toro
con fasi prossime a zero e a 2π. Passa anche il ramo interno
del toro fusiforme. Le regressioni confrontano il risultato
con formule geometriche indipendenti e richiedono la prova
continua su una finestra interna. Il percorso precedente
produceva queste geometrie con il controllo campionato del
fit interno.

Il riproduttore sul ramo del cono a raggio negativo metteva in
difficoltà il fit di recupero. Estendere al cono lo stesso passo
di differenziazione dello 0,5% già verificato sul toro recupera
il risultato al budget originale. Il caso delle rivoluzioni con
meridiano è trattato nel seguito.

ForgeCAD Release Linux ricompilato. Passano tutte le sei suite
mirate, inclusi entrambi i casi Shower Head. Le 24 regressioni
del Wrap a faccia singola passano con ASan e UBSan sui due moduli
modificati e LeakSanitizer attivo. Mappa architetturale verificata.

#### Sorgenti razionali su rivoluzioni con meridiano

Il certificatore porta rotazione, meridiano, quota e residuo a un
denominatore positivo comune. Compone ciascuna campata del meridiano
spline con la proiezione razionale e controlla le tangenti naturali
con la stessa scala positiva. Con asse esattamente unitario usa la
normale fattorizzata del meridiano. Per gli altri assi usa il prodotto
delle tangenti sul residuo omogeneo, con il cono come ripiego.

Le regressioni verificano un meridiano rettilineo oltre la giunzione
angolare a 2π, un meridiano ellittico ritagliato, un meridiano
spline con attraversamento di un nodo interno e uno rettilineo
trasformato attorno a un asse inclinato. Il meridiano spline è
provato con pesi unitari e variabili. Le prove confrontano posizioni
e normali con formule indipendenti e richiedono il certificato
continuo entro il budget originale del Wrap.

I casi di sorgente periodica sono trattati nel seguito. Restano le
composizioni per cui il grado o la suddivisione superano il budget di prova.

ForgeCAD Release Linux ricompilato. Passano le sei suite mirate,
inclusi entrambi i casi Shower Head. Le 28 regressioni del Wrap
a faccia singola passano con ASan e UBSan sul certificatore
modificato e LeakSanitizer attivo. Mappa architetturale verificata.

#### Sorgenti periodiche nel Wrap a faccia singola

Il certificatore compone il reticolo omogeneo della sorgente anche
con periodicità in U, in V o su entrambi gli assi. Usa la partizione
comune di sorgente e immagine e mantiene gli estremi esatti del
dominio nativo. Fuori dominio include l'errore di arrotondamento
del riporto e valuta ciascuna campata sul suo intervallo raggiungibile.
Il limite fisico del residuo e il budget adattivo restano quelli
del Wrap a faccia singola.

Il riproduttore pubblico su un cilindro, con una sorgente razionale
e periodo iniziale di 0,7, falliva con «campata numericamente degenere».
Il fit riceveva due rappresentanti della stessa giunzione, calcolati
dagli estremi opposti di due periodi e separati da un ULP. La griglia
usa ora un solo rappresentante per giunzione, conserva l'estremo nativo
e distingue i nodi interni effettivamente diversi. Un secondo riproduttore
rifiutava una superficie corretta al nodo interno di una campata
traslata. Valutare il residuo separatamente sulla porzione raggiungibile
di ciascuna campata elimina quello scarto artificiale.

| Punto esaminato dopo l'estensione del certificatore | Esito |
| --- | --- |
| 1. Partizione passata al fit | Corretta la doppia giunzione per periodi non binari, anche a fase negativa. |
| 2. Nodi interni e molteplicità | Conservati i nodi distinti anche se adiacenti nella rappresentazione double. Corretto il rifiuto sulla campata interna traslata. |
| 3. Intervalli chiusi e discontinuità | Verificati entrambi gli estremi nativi. Un salto presente solo al primo parametro richiesto provoca il rifiuto. |
| 4. Selezione del ramo | Verificate le traslazioni positive e negative, il periodo non binario e una base ciclica a nodi non clamped. |
| 5. Assi e partizione tensoriale | Verificati U, V e l'incrocio di due giunzioni a fasi diverse. |
| 6. Pesi e composizione | Verificati pesi variabili e proiezione effettivamente razionale su appoggio B-spline. |
| 7. Collocamento | Verificata un'istanza razionale riflessa, ruotata, scalata e traslata. |
| 8. Residuo e topologia nel comando | Lamina riaperta dal codec e avvolta sul cilindro oltre la giunzione del target, con quota non nulla. Confronto analitico, B-rep e genealogia validi, sorgente intatta. Una candidata fuori tolleranza è rifiutata. |
| 9. Limiti di calcolo e rappresentabilità | Le fasi senza indice distinguibile e un intervallo con troppi periodi restituiscono `Failed`. Il costo della partizione è controllato prima di generare i nodi. |
| 10. Annullamento | L'eccezione di annullamento arriva al chiamante e la stessa prova riesce alla ripetizione. |

ForgeCAD Release Linux ricompilato. Passano 13 suite mirate,
compresi entrambi i casi Shower Head. I 45 test del Wrap a
faccia singola e la regressione della griglia periodica passano
con ASan e UBSan sui due moduli modificati e LeakSanitizer attivo.
Mappa architetturale verificata.

Rimangono aperte le composizioni fuori dal limite Bernstein e la
periodicità della sorgente nel Wrap multifaccia. Le immagini con
gradi diversi dal bicubico sono trattate nel seguito. Le prove del
residuo del carrier restano distinte dalla verifica topologica del corpo.

#### Risultati polinomiali di grado misto nel Wrap e in Spessore

Il certificatore del Wrap singolo accetta risultati B-spline polinomiali
nativi e non periodici con grado da uno a cinque per asse. Cerca le
campate con i nodi e i gradi effettivi del risultato. Per le rivoluzioni
usa lo stesso limite di grado dei prodotti Bernstein e include il
grado effettivo del risultato nella scelta del resto angolare.
Il Wrap singolo continua a produrre una bicubica nel percorso ordinario.
La regressione quintica usa l'uscita del fit Hermite del kernel.

La verifica di Spessore su una traccia rettilinea usa lo stesso
perimetro di gradi, sia lungo una coordinata UV sia in direzione
obliqua. Prima una pelle di grado 5×2 rientrava nella verifica
campionata e poteva passare con uno scarto di circa 0,000032 mm tra
i cinque punti usati. Il riproduttore ora viene rifiutato in entrambi
i versi e per entrambe le direzioni. Passa la pelle entro tolleranza.

Verificati anche domini traslati ed estremi, campate su nodi interni
diversi nei due assi, pesi costanti, il limite al quinto grado e una
candidata quintica attraverso la giunzione del cilindro con quota
normale. Restano aperti i risultati con pesi variabili, quelli periodici
o istanziati, le tracce spline con risultati non bicubici e le immagini
del Wrap multifaccia diverse dalle bicubiche polinomiali.

ForgeCAD Release Linux ricompilato. Passano tutte le sette suite
mirate, inclusi entrambi i casi Shower Head. Passano 95 test del
residuo con ASan, UBSan e LeakSanitizer sul certificatore.
Mappa architetturale verificata.

#### Risultati a pesi variabili su piani e B-spline

Su un piano o un appoggio B-spline, il certificatore del Wrap singolo
esprime il risultato razionale attraverso i suoi poli omogenei.
Porta il residuo e la quota normale a un denominatore positivo comune
alla candidata, all'appoggio e alla proiezione sorgente. Il controllo
usa i gradi e le campate effettive del risultato, con le stesse soglie
fisiche e gli stessi limiti sui prodotti.

Passano una candidata quadratica con pesi che variano in U e V,
una candidata con scala dei pesi diversa dall'appoggio e una
composizione con tutti e tre i denominatori variabili. Passa anche
il controllo dell'offset su una porzione cilindrica rappresentata
da una B-spline razionale, dove la normale cambia direzione.
Le candidate con uno scarto oltre la soglia vengono rifiutate.

Spessore usa il denominatore nativo della pelle sulle tracce
rettilinee. La regressione di grado 5×2 nascondeva uno scarto tra
i cinque campioni su appoggi polinomiali e razionali, nei due versi
dello spessore e su tracce isoparametriche oppure oblique.
Il controllo continuo respinge lo scarto in tutte le otto combinazioni
e accetta la pelle entro tolleranza.

Gli appoggi analitici curvi e i risultati periodici o istanziati
sono trattati nel seguito. Restano aperti il Wrap multifaccia con
immagini razionali e la composizione lungo tracce UV spline. Il fit ordinario
del Wrap produce una bicubica polinomiale.

ForgeCAD Release Linux ricompilato. Passano sette suite mirate,
inclusi entrambi i casi Shower Head, e 100 test con ASan, UBSan
e LeakSanitizer sul certificatore.
Mappa architetturale verificata.

#### Risultati razionali su cilindri e rivoluzioni canoniche

Il certificatore incorpora il peso della superficie risultante nella
posizione attesa e nella quota normale. Il numeratore del risultato
viene portato allo stesso denominatore dei termini angolari, con
resti intervallari. La scala delle tangenti naturali dipende solo
dall'appoggio e dalla sua parametrizzazione. Il bilancio dei gradi
tiene conto della candidata, della posizione e della normale.

Verificati il cilindro con quota, l'estrusione ellittica a quota zero,
il cono con proiezione sorgente razionale, la sfera ruotata e il ramo
interno del toro fusiforme con raggio radiale negativo. Su cilindro
ed ellisse gli archi NURBS hanno gli estremi esatti e una
parametrizzazione interna diversa da quella angolare. Passano entro
il limite di 10⁻⁷ mm e vengono respinti quando il limite scende a
10⁻⁸ mm. Il caso cilindrico è verificato alle fasi zero e 2π e
respinge la quota con segno invertito.

Le estrusioni a generatrice B-spline e le rivoluzioni con meridiano
esplicito sono trattate nel seguito. Restano aperte le composizioni
oltre il limite Bernstein e il Wrap multifaccia con risultati
razionali. Le immagini periodiche o istanziate sono trattate nel seguito.
Nel caso di sfera e toro
con due angoli accoppiati di grado quattro e candidata di grado cinque,
il prodotto con la normale può raggiungere il grado 21, appena oltre
il limite 20 del certificatore.

ForgeCAD Release Linux ricompilato. Passano sette suite mirate,
inclusi i due casi Shower Head, e 103 test con ASan, UBSan
e LeakSanitizer sul certificatore.
Mappa architetturale verificata.

#### Risultati razionali con generatrice B-spline o meridiano esplicito

Il peso del risultato si combina con quello della generatrice,
della proiezione sorgente e della rotazione. Nelle estrusioni
anche la componente assiale viene portata al denominatore comune.
La scala delle tangenti naturali è determinata dal solo appoggio,
compreso il quadrato del peso del meridiano spline dove necessario.

Il riproduttore di estrusione attraversa un nodo C0 della generatrice
razionale. La prova precedente estendeva entrambi i tratti oltre il
nodo, producendo uno scarto artificiale anche se la normale coincideva.
Nell'estrusione non periodica con candidata razionale il certificatore
restringe ora le valutazioni alle controimmagini dei tratti. Usa i
vincoli omogenei lineari lungo un asse della sorgente e restringe con
de Casteljau posizione, pesi e quota sullo stesso rettangolo. Mantiene
entrambi i limiti al nodo, anche quando la porzione raggiungibile si
riduce a una linea. Passano i due segni dello spessore su carta
piana e razionale. Una perturbazione interna e il segno opposto
vengono respinti.

Nella rivoluzione passano una retta inclinata e ritagliata, un
meridiano ellittico ritagliato con fase oltre la giunzione a 2π e
un meridiano B-spline a pesi variabili con nodo interno assente
nella candidata. Vengono respinti un errore di quota interno e
una finestra oltre il meridiano ritagliato.

Il ritaglio per proiezioni di grado superiore e i risultati periodici
o istanziati sono trattati nel seguito. Restano le composizioni oltre
il limite Bernstein, il Wrap multifaccia con risultati razionali e le
tracce UV spline di Spessore con risultati razionali.

ForgeCAD Release Linux ricompilato. Passano sette suite mirate,
inclusi i due casi Shower Head, e 107 test con ASan, UBSan
e LeakSanitizer sul certificatore.
Mappa architetturale verificata.

#### Ritaglio di grado superiore e risultati periodici o istanziati

Nelle estrusioni con generatrice B-spline non periodica e risultato
razionale, i vincoli omogenei che delimitano ogni campata accettano
anche proiezioni di grado superiore. Per ogni asse il certificatore
proietta la parte non negativa dell'inviluppo convesso dei coefficienti
di Bernstein. La proiezione racchiude i parametri raggiungibili e
conserva i contatti al nodo. Posizione, pesi e quota vengono ristretti
allo stesso rettangolo. Le regressioni attraversano
un nodo C0 con proiezioni quadratiche polinomiali e razionali e
respingono uno scarto interno oltre la tolleranza.

Nel Wrap singolo si certificano immagini B-spline periodiche anche
quando la sorgente è periodica. Si combinano i nodi di sorgente e
immagine in U e V e si verificano tutte le campate raggiungibili con
il riporto, inclusi gli estremi esatti del dominio nativo. Le immagini
istanziate per similitudine conservano i pesi e i poli nativi.
Il confronto usa numeratori centrati e conserva scarti locali persi
quando i poli si arrotondano nelle coordinate globali. Le regressioni
coprono periodi negativi e positivi, riporto sui due assi con immagine
razionale istanziata, riflessione, scala e quota normale.

Restano le composizioni oltre i limiti di grado, le controimmagini
non rettangolari per cui l'inviluppo risulta troppo largo e le
cuciture discontinue coincidenti per cui la prova può confrontare
campate incompatibili. Il Wrap multifaccia con risultati razionali
resta aperto. La verifica di Spessore sulle tracce UV spline con
pelle razionale è trattata nel checkpoint successivo.
Il fit ordinario del Wrap continua a produrre una bicubica
polinomiale.

ForgeCAD Release Linux ricompilato. Passano sette suite mirate,
inclusi i due casi Shower Head, e 129 test con ASan, UBSan e
LeakSanitizer. Mappa architetturale verificata.

#### Ritagli tangenti, cuciture coincidenti e residuo di grado 21

Il ritaglio delle campate di un'estrusione non periodica si applica
anche ai risultati polinomiali. Se il limite di errore resta
inconcludente e il rettangolo attivo si estende fuori campata, le
differenze dei coefficienti di Bernstein dei vincoli guidano la
suddivisione lungo la direzione che li fa variare di più. La prova
mantiene la suddivisione ordinaria ogni quattro livelli e gli stessi
limiti di lavoro e profondità. Il riproduttore tocca un nodo C0 a
parametro 1/3. Passa con un limite di 2 × 10⁻¹¹ mm per immagini
polinomiali e razionali e respinge sia una perturbazione interna
sia la prosecuzione della campata sbagliata oltre il nodo.

Quando sorgente e immagine sono periodiche e gli estremi dei domini
nativi coincidono esattamente sull'asse esaminato, il riporto è comune.
La prova associa solo le campate compatibili nel parametro nativo e
conserva il valore all'estremo chiuso. Passano domini identici con
nodi interni diversi e periodi non binari. Le regressioni respingono
scarti reali sulla giunzione e un caso con domini nativi diversi.

Nelle rivoluzioni canoniche razionali il prodotto finale del residuo
proiettato sulla normale ammette il grado 21 per asse. Il limite
generale e quello dei prodotti intermedi restano 20. La regressione
combina proiezioni angolari quartiche accoppiate e immagine razionale
quintica. Passa su una sfera ruotata e sul ramo a raggio negativo
del toro fusiforme. Entrambi respingono una quota dal verso errato
e uno scarto interno.

Restano le controimmagini per cui la suddivisione esaurisce il budget,
i riporti con domini diversi per i quali la prova rimane inconcludente
e le composizioni oltre i limiti locali di grado.

ForgeCAD Release Linux ricompilato. Passano sette suite del kernel,
inclusi i due casi Shower Head, e 134 test con ASan, UBSan e
LeakSanitizer. Mappa architetturale aggiornata e verificata.

### Nove punti su fasi UV, contorni, quadratura e Spessore

1. **K10.4, estrazione affine.** Una retta equivalente alla SP-curva
   perdeva la fase per cancellazione dell'origine su ritagli a ±10⁸.
   Se il controllo di deviazione respinge quella retta, il segmento
   B-spline affine ancorato ai due estremi viene verificato con lo
   stesso budget.
2. **K10.4, avvolgimento del fit.** Il margine agli estremi della
   partizione assorbiva interi quadranti. Sul parallelo sferico a
   fase 10¹⁴ il fit passa da 6,867 a 32 radianti di escursione.
   Passa anche il tratto di 256 radianti in fase negativa.
3. **K10.4, ramo dopo proiezione.** La ricerca per metà dominio
   poteva cambiare ramo quando la stessa stima veniva traslata di
   periodi interi. Le regressioni sulla B-spline periodica piegata
   mantengono U = 0,4 più il numero di periodi della stima.
4. **K10.5, contorni avvolti.** Si considerano tutte le traslazioni
   intere compatibili con gli inviluppi delle SP-curve entro il
   budget della coppia. La prova sul cilindro rileva gli incroci
   di una striscia elicoidale di dieci giri anche a ±20 periodi.
   Il controllo con un'apertura disgiunta resta libero.
5. **K10.5, intersezione inconcludente.** Quando la verifica
   opzionale esaurisce la ricerca, segnala il contatto non
   verificabile. Nel riproduttore a tangenza quartica il solver
   resta inconcludente. Una separazione reale rimane chiara e
   un attraversamento viene segnalato come incrocio.
6. **K10.1, riscalamento.** I termini subnormali residui in somme
   dello stesso segno erano respinti benché non incidessero alla
   risoluzione del valore accumulato. Riprodotto su una cubica
   nativa di lunghezza 2 mm, anche usando la cache. La guardia
   resta attiva per somme di segno misto.
7. **K10.1, larghezza subnormale.** Per larghezze di tre, cinque
   e sette minimi subnormali la semiampiezza arrotondata alterava
   la misura anche con integrando costante. Il dimezzamento
   nell'esponente conserva la larghezza nel prodotto scalato.
8. **K10.1, pannello indivisibile.** Un tratto razionale fra due
   parametri adiacenti restituiva 0,5 mm anziché 1 mm. La regola
   usa i due estremi e rifiuta la stima se la variazione risulta
   inconcludente. Per il tratto rettilineo di controllo le
   derivate valutate dal lato interno danno 1 mm.
9. **K10.5, pelle razionale.** Il certificatore compone il peso
   nativo della pelle bicubica con la traccia UV, anche a pesi
   variabili. Il test accetta la pelle corretta e respinge lo
   scarto nascosto tra i cinque campioni, nei due versi dello
   spessore e con supporto polinomiale o razionale.

Le quadrature sui pannelli indivisibili restano stime numeriche.
Le coppie di contorni oltre il budget o con traslazione troppo
incerta sono segnalate come inconcludenti. La prova continua per
le tracce spline conserva i suoi limiti di grado.

ForgeCAD Release Linux ricompilato. Passano 17 suite del kernel,
inclusi i due casi Shower Head e le tre pose di Svuotamento.
Passano 50 test mirati con ASan, UBSan e LeakSanitizer, oltre
al runner dei contorni. Mappa architetturale aggiornata e verificata.

### Popup, picker, anteprime e durata del viewport

1. **Menu delle schede.** Il clic contestuale usa il popup comune con
   la palette dell’applicazione. Le due azioni conservano lo spostamento
   delle schede e la relativa preferenza.
2. **Menu dei pannelli.** L’aggancio laterale e l’altezza intera usano
   il medesimo popup. Rimane selezionata una sola posizione di aggancio.
3. **Ripetizione.** Il cambio sorgente dall’elenco annulla il picker di
   direzione. Nel riproduttore il pannello avanzava ai parametri mentre
   la vista continuava a intercettare la selezione.
4. **Estrusione associativa.** La chiave dell’anteprima comprende il
   nome genealogico del riferimento. Cambiare il solo nome passa
   correttamente dalla faccia a Z = 4 mm a quella a Z = 6 mm, come la
   conferma.
5. **Anteprima annullata in coda.** Il viewport possiede i dati in
   attesa e il worker acquisisce il riferimento al dispatch. Con il
   pool bloccato, annullare o chiudere il documento libera il B-rep
   senza attendere lo sblocco. Se il worker è già in calcolo, conserva
   i dati immutabili fino al checkpoint di cancellazione.
6. **Reticolo tra documenti.** Il caricamento scarta il contorno e
   le due mesh del test reticolo. Il riproduttore riutilizza lo stesso
   indice corpo nel nuovo file.

ForgeCAD Release Linux ricompilato. Passano 18 suite mirate,
incluse le verifiche di Taglia ed Estendi. Il runner tema conta
1.679 controlli per schede 3D/2D e 1.008 per le sole tavole.
Su Wayland isolato con Mesa software passano i 1.008 controlli,
il ciclo di rilascio OpenGL e la sostituzione del documento a
viewport nascosto.

Sul modello congelato con SHA256 95bdb2d2d27f il ciclo di qualità
riporta la mesh a 333.656 byte, con B-rep e firma della mesh
identici al punto iniziale. Dopo il ritorno all’impostazione
iniziale, lo svuotamento delle pagine libere riduce l’RSS da
53,71 a 49,53 MB con heap in uso stabile a circa 5,35 MB.
Il dato riguarda la memoria dell’allocatore per quel campione.
Restano aperte la misura prolungata delle perdite dell’app e la
verifica della VRAM su un dispositivo fisico.

### K10.3 con basi spline diverse e quoziente di tangenza

7. **Giunzioni spline con basi diverse.** Quando la prova diretta
   dai dati nativi è inconcludente, si confrontano i coefficienti
   polari omogenei ricavati sui tratti ristretti, conservandone i
   denominatori esatti. Passa la stessa quadratica su una campata
   ritagliata a parametro non binario e sulla base con nodo semplice
   inserito. Il confronto conserva il rifiuto della fessura.
8. **Tangenza con quoziente a segni misti.** Dopo aver diviso il
   polinomio per il quadrato del fattore di contatto, il certificatore
   può suddividere i coefficienti Bernstein del quoziente. Passa
   una distanza sestica il cui quoziente quartico ha segni misti
   sull’intervallo intero e coefficienti positivi su ciascuna metà.
   Una perturbazione apre una fessura e la copertura viene respinta.

I due riproduttori positivi producono corpi Wrap validi. Restano
inconcludenti i prodotti omogenei non dimostrabili con l’aritmetica
disponibile e le tangenze oltre il limite di suddivisione.

La suite Wrap passa con ASan, UBSan e LeakSanitizer. Mappa
architetturale aggiornata e verificata per tutti gli interventi.

### Anteprime di Taglia ed Estendi, contorni UV e controlli statici

1. **Taglia, cucitura fallita.** Le regioni restano selezionabili,
   il messaggio riporta l’errore del kernel e Conferma si riattiva
   quando le parti scelte producono un risultato valido.
2. **Taglia, precisione.** Suddivisione e cucitura usano la precisione
   del documento. La verifica della fascia larga 0,0000005 mm vede
   una regione a 10⁻⁷ mm e due a 10⁻⁹ mm.
3. **Taglia, conferma.** La funzione riusa il B-rep mostrato quando
   definizione e snapshot coincidono. Un cambio di contesto scarta
   l’anteprima superata. Confermare il taglio multiplo evita di
   ripetere una cucitura già calcolata.
4. **Estendi, picking.** Hover, selezione dello spigolo e scelta
   del contorno usano i bordi liberi. Le cuciture interne non
   diventano riferimenti dell’estensione.
5. **Estendi, annullamento.** Esc e chiusura del pannello mantengono
   distanza e modalità proposte all’apertura successiva. I nuovi
   valori diventano predefiniti dopo una conferma riuscita.
6. **Estendi, conferma.** Usa lo stesso controllo dello snapshot
   delle altre funzioni e registra la genealogia. Il test verifica
   l’identità del B-rep in creazione e modifica, oltre a Undo/Redo.
7. **K10.5, SP-curve mancanti.** Il controllo richiesto degli
   incroci dei contorni dichiara l’esito inconcludente se manca
   una SP-curva. Gli incroci provati conservano precedenza.
8. **K10.5, tratti rettilinei coincidenti.** Il controllo rileva
   una sovrapposizione di lunghezza positiva su un appoggio
   periodico anche quando entrambe le estremità sono comuni.
   Il singolo vertice legittimo resta ammesso.
9. **Funzioni orfane.** Rimossi `modelBodyFeatures` e il getter
   `constraintsVisible`, privi di chiamanti. Resta il setter
   usato dall’interfaccia.
10. **Ripetizione, robustezza numerica.** Il costruttore rifiuta
    passi attivi e angoli non finiti o posizioni in overflow.
    Nessuna trasformazione parziale esce dall’operazione. Il passo
    della seconda direzione è ininfluente con una sola riga.

Eseguibile Release Linux ricompilato. CTest 16/16 sui percorsi
interessati. Taglia ed Estendi verificati anche in Wayland isolato,
inclusi picking, conferma, annullamento e Undo/Redo. Il runner mirato
per i contorni K10.5 passa con ASan, UBSan e LeakSanitizer sui file
del controllo e del test. La mappa architetturale è aggiornata e
verificata con 837 file e 12.488 collegamenti.

[Aggiornamento K10.5](#k105--sovrapposizioni-spline-e-raffinamento-in-cucitura)
sulle sovrapposizioni NURBS e sul raffinamento della cucitura piana.
Per memoria e GPU resta la misura prolungata dell’intera applicazione.

### K10.5 — Sovrapposizioni spline e raffinamento in Cucitura

Il controllo stretto poteva ignorare un arco NURBS comune a due
contorni quando i loro due vertici erano condivisi. Le proiezioni
propongono la corrispondenza affine fra parametri. Il controllo
verifica la distanza UV su tutto il tratto candidato, allineando
le campate in base di Bernstein e limitando il residuo omogeneo
con pesi positivi. Per contorni periodici riserva parte della
tolleranza all’errore di traslazione. Un tratto provato fra punti
distinti produce `LoopsCross`. La segnalazione campionata priva di
prova produce `LoopCrossingUnresolved` in assenza di un incrocio
rilevato. Il comportamento ordinario di `intersectCurves` è
conservato.

Le regressioni coprono la stessa NURBS razionale con nodo aggiunto,
intervallo e verso diversi, elevazione di grado e fase a cinque
periodi sul cilindro. Il caso con una deviazione concentrata fra
due campioni resta inconcludente. Passano i controlli con i soli
estremi condivisi. Il [passo successivo](#k105--contorni-chiusi-corrispondenze-proiettive-e-cucitura-rifilata)
tratta le corrispondenze proiettive e i contorni chiusi.

Due lamine piane con una giunzione NURBS e rapporto fra pesi pari
a un milione esaurivano il raffinamento cubico in entrambi gli
ordini. Se il fit arriva a quel limite, il kernel prova una
SP-curva con gli stessi grado, nodi, pesi e parametro del bordo
razionale nativo. Per la base comune, i residui di posizione
sono combinazioni convesse dei residui dei poli. Il kernel misura
con limiti intervallari lo scarto dalla proiezione e quello
dall’effettivo bordo 3D, in millimetri. L’assemblaggio verifica
di nuovo la SP-curva emessa con il budget già assegnato.
Restano inconcludenti le famiglie non supportate dalla base
comune e i ritagli per i quali l’inviluppo di tutti i poli è
troppo largo.

La regressione produce una shell con due facce e sei bordi liberi
nei due ordini. Verifica anche un piano con assi scalati e obliqui,
rifiuta la modifica di poli e pesi e conserva il rifiuto del
residuo oltre il budget.

Le due nuove regressioni falliscono prima delle correzioni e
passano dopo. Eseguibile ForgeCAD Release Linux ricompilato.
Passano nove suite CTest del kernel, comprese Cucitura,
contorni rifilati, Wrap, giunzioni e validazione delle SP-curve.
I runner mirati passano con ASan, UBSan e LeakSanitizer sui
moduli modificati, con 91 casi di Cucitura superati. La mappa
architetturale è verificata con 837 file e 12.490 relazioni.

### K10.5 — Contorni chiusi, corrispondenze proiettive e cucitura rifilata

Alle corrispondenze affini si aggiungono le mappe proiettive
monotone del parametro. La proiezione interna propone la mappa.
Il certificato restringe le campate sulla griglia allineata,
compone i coefficienti omogenei con il denominatore della mappa
e verifica il residuo lungo tutto il tratto, nel budget UV
esistente. Le regressioni includono inversione e inserimento di
un nodo. Una deviazione superiore a 0,004 in UV sfugge alle nove
proiezioni ma lascia l’esito inconcludente anche dopo
riparametrizzazione.

Su una curva chiusa le due proiezioni possono selezionare lo
stesso parametro di giuntura. Il kernel prova gli estremi
dell’altra curva in entrambi i versi. Un punto interno di
campata, con distanza dal vertice dimostrata, attesta
l’estensione del tratto anche con estremi coincidenti. Il
residuo resta verificato su tutta la corrispondenza. Due contorni
chiusi sovrapposti in senso opposto producono `LoopsCross`.
Due contorni che condividono il solo vertice di giuntura
superano il controllo.

Per la cucitura piana il recupero dopo il limite del fit cubico
mantiene la base NURBS anche sotto rifilo e trasformazioni
affini. Il certificato applica le matrici originali verso
l’esterno e usa solo i poli la cui base può contribuire
all’intervallo dell’edge. Conserva i contatti agli estremi
del ritaglio. Nella regressione le due lamine si cuciono in
entrambi gli ordini anche con una campata fuori piano a 0,01
mm oltre il ritaglio. La verifica della SP-curva emessa
respinge i poli attivi alterati e mantiene il budget fisico
già assegnato.

Eseguibile Release Linux ricompilato. Passano nove suite CTest
del kernel, tra cui contorni rifilati, Cucitura, Wrap e giunzioni.
La versione precedente fallisce le regressioni per sovrapposizione
proiettiva, contorno chiuso e cucitura con bordo trasformato.
Passano ASan, UBSan e LeakSanitizer sui moduli modificati e sui
runner mirati, con 92 casi di Cucitura superati. Mappa verificata
con 837 file e 12.490 relazioni.

Il [passo successivo](#k105--corrispondenze-quadratiche-ritorni-alla-giuntura-e-cucitura-curva)
estende le corrispondenze e verifica una famiglia di appoggi curvi.

### K10.5 — Corrispondenze quadratiche, ritorni alla giuntura e cucitura curva

Il controllo dei contorni prova anche la corrispondenza
quadratica monotona `q(x) = x + r x(1−x)`, con `|r| ≤ 1`
e destinazione in una sola campata. Un punto interno propone
il coefficiente. La composizione Cox in coordinate omogenee
e i rapporti tra coefficienti Bernstein limitano il residuo
su tutta la corrispondenza. Il kernel prova anche a scambiare
le due curve, poiché l’inversa in generale non è quadratica.
La soglia UV e il limite di tentativi restano invariati.
Passano archi polinomiali e razionali, ruoli scambiati e
verso inverso. Un rilievo concentrato fra due campioni
lascia il risultato inconcludente.

Per i contorni chiusi il numero di punti interni candidati
dipende dal grado delle campate. Le sonde precedenti a
1/4, 1/2 e 3/4 possono ricadere tutte sulla giuntura.
Solo una distanza dal vertice dimostrata per intervalli
attesta l’estensione. Un contorno di grado sei che torna
alla giuntura in tutti e tre i parametri ora produce
una sovrapposizione certificata. Il budget di lavoro resta
quello precedente.

Per la Cucitura su supporti NURBS curvi, una generatrice
isoparametrica rettilinea permette di proporre una SP-curva
riusando grado, nodi, pesi e parametro del bordo cubico
rappresentativo. Il limite continuo sul residuo fisico
decide se usare il candidato. Il kernel controlla di nuovo
la fin emessa e il budget assegnato dopo l’assemblaggio.
Nel riproduttore le due lamine si cuciono in entrambi gli
ordini. La curva più compressa conserva quattro poli.
Con una parametrizzazione del supporto che rende inadeguata
la proposta, la costruzione precedente resta disponibile.

La Release Linux è ricompilata. Passano nove suite CTest
del kernel. Sul kernel precedente falliscono le regressioni
per corrispondenza quadratica, ritorno alla giuntura e forte
compressione del bordo su appoggio curvo. Il residuo massimo
verificato sulla fin curva emessa è 1,98 × 10⁻¹⁴ mm nei
quattro abbinamenti di verso e ordine, con budget 10⁻⁷ mm.
Passano ASan, UBSan e LeakSanitizer sui moduli modificati
e sui runner mirati, con 97 casi di Cucitura superati. La
mappa è verificata con 837 file e 12.498 relazioni.

Il controllo può restare inconcludente con corrispondenze
oltre le famiglie provate, tratti più piccoli della soglia
o con lavoro esaurito. La cucitura certificata di questa
estensione riguarda le generatrici e le famiglie NURBS
supportate dal limite continuo. Il
[passo successivo](#k105--corrispondenze-cubiche-e-cucitura-su-isoparametriche-curve)
estende queste due prove.

### K10.5 — Corrispondenze cubiche e cucitura su isoparametriche curve

Due punti interni propongono i coefficienti di una
corrispondenza cubica monotona in base di Bernstein.
Il certificato restringe la mappa alla campata attiva e usa
la composizione omogenea già usata per il caso quadratico.
L’accettazione richiede l’inviluppo del residuo su tutto il
tratto. Si possono scambiare le due curve o invertire il
verso, con la stessa tolleranza e lo stesso limite di tentativi.
La prova cubica copre la destinazione su una sola campata.
Le regressioni usano archi polinomiali e razionali. Una
deviazione di oltre 0,006 in UV fra le sonde resta inconcludente.

Su un’isoparametrica curva, il rapporto tra le velocità 3D
normalizzate all’estremo orientato propone una mappa proiettiva.
Il candidato mantiene fissa la coordinata UV ereditata e
rappresenta quella variabile con una SP-curva razionale di
grado uno. Il controllo continuo verifica l’effettivo bordo
cubico sul supporto NURBS prima e dopo l’assemblaggio. La
tolleranza fisica resta 10⁻⁷ mm nel riproduttore. Sono
verificati entrambi i versi del bordo e gli ordini delle
lamine, conservando la geometria e la genealogia delle facce.
Nel verso inverso la derivata iniziale è presa dal lato
interno al ritaglio quando l’estremo è un nodo C0.

Con compressione 10⁻⁶ il fit precedente falliva per limite di
raffinamento. Il nuovo risultato ha due poli e il residuo
certificato resta sotto 9,4 × 10⁻¹⁵ mm. Sul riproduttore con
compressione 10⁻⁵ la SP-curva passa da 1.183 a due poli.

Release Linux ricompilata e nove suite CTest del kernel
superate. Con il kernel precedente falliscono la
regressione cubica e i quattro abbinamenti della cucitura
curva a forte compressione. ASan, UBSan e LeakSanitizer
passano sui moduli modificati e sui runner mirati, con
101 casi di Cucitura superati. Mappa architetturale
verificata con 837 file e 12.498 relazioni.

Il blocco successivo estende queste prove alle mappe
quartiche, alle destinazioni multicampata e a una classe
di isoparametriche con corrispondenza non proiettiva.

### K10.5 — Mappe quartiche, destinazioni multicampata e cuciture non proiettive

Le sovrapposizioni spline ammettono una mappa monotona
di quarto grado. Tre proiezioni interne propongono i
coefficienti in base di Bernstein e il limite continuo
sul residuo decide l’esito. La prova copre pesi razionali
positivi e versi opposti con lo stesso limite di grado
per la composizione. Una deviazione interna di oltre
0,006 in UV fra le sonde resta inconcludente.

Per le destinazioni multicampata, il certificatore
delimita la controimmagine di ogni nodo con bisezioni
intervallari. Verifica le estensioni delle campate
adiacenti attraverso gli intervalli che contengono
il passaggio, nelle due direzioni. Passano una mappa
quartica con nodo interno a controimmagine non diadica
e un bersaglio a due campate con cambio di pendenza.
La perturbazione di una sola campata viene respinta.

Per la Cucitura di isoparametriche curve su supporti
NURBS non periodici di grado 2 o 3 in ciascuna direzione,
il rapporto delle velocità orientate propone una SP-curva
quadratica di tre poli per il bordo rappresentativo di
quarto grado. La coordinata UV fissa e il parametro del
bordo sono conservati. La verifica usa il residuo continuo
sulla fin prima e dopo l’assemblaggio. La tolleranza del
riproduttore resta 10⁻⁷ mm. Il residuo certificato massimo
è 1,16 × 10⁻¹⁴ mm nei quattro abbinamenti fra versi del
bordo e ordini delle lamine. Il fit precedente usava
quattro poli senza questo certificato. Una perturbazione
interna di 10⁻⁵ mm su un polo del bordo, a estremi e
derivata iniziale invariati, viene respinta. L’abilitazione
del bordo quartico è esplicita nelle chiamate di Cucitura.

ForgeCAD Release Linux ricompilato, nove suite CTest
del kernel superate. ASan, UBSan e LeakSanitizer passano
nei riproduttori di contorni e Cucitura con i moduli
modificati strumentati. La suite Cucitura copre 105 casi.
Mappa architetturale verificata con 837 file e
12.498 relazioni.

Il blocco successivo estende la prova al quinto grado,
riduce il costo dei nodi e copre tracce UV affini oblique.

### K10.5 — Mappe quintiche, budget dei nodi e cuciture oblique

Quattro proiezioni interne propongono i coefficienti di una
mappa monotona di quinto grado. I candidati cubici, quartici
e quintici condividono il sistema di Bernstein con pivot
parziale. L’accettazione richiede il limite continuo del
residuo, entro i limiti preesistenti di grado della composizione,
tolleranza e lavoro. Il controllo dei contorni riconosce la mappa
quintica in entrambi i versi, a ruoli scambiati e con pesi
razionali su una destinazione con nodo interno. Una deviazione
di oltre 0,008 in UV fra le sonde resta inconcludente.

Nella prova multicampata si ordinano gli inviluppi esterni dei
tagli e si visitano solo le coppie che possono sovrapporsi.
Le due bisezioni che racchiudono la controimmagine di ogni
nodo riusano la valutazione quando il punto medio coincide.
La prova conserva entrambe le campate quando l’ordine dei
tagli è incerto. La regressione con 4.352 campate e cambi di
pendenza si conclude entro il budget in entrambi i versi.
L’applicazione isolata di ciascuna ottimizzazione rimane
insufficiente nel riproduttore. La variante con 4.608 campate
raggiunge ancora il limite di lavoro. Una campata perturbata viene
respinta. I limiti di lavoro e la tolleranza restano invariati.

Cucitura conserva anche segmenti UV obliqui di supporti NURBS
non periodici di grado 2 o 3 in entrambe le direzioni. A partire
dagli estremi della traccia affine, il rapporto delle velocità
orientate propone una SP-curva proiettiva per un bordo cubico
o quadratica per un bordo quartico. Il residuo continuo va verificato
prima della fusione e sulla stessa fin assemblata. Nei quattro
casi proiettivi a forte compressione il fit precedente esauriva
il raffinamento. Nei quattro casi quadratici emetteva una
SP-curva generica. I nuovi risultati usano due o tre poli,
rispettivamente. Nei due versi e ordini delle lamine il residuo
certificato massimo è 1,35 × 10⁻¹⁴ mm su un budget di
10⁻⁷ mm. La perturbazione di un polo interno viene respinta.

ForgeCAD Release Linux ricompilato, dieci suite CTest del
kernel superate. Il runner di Cucitura passa 113 casi.
ASan, UBSan e LeakSanitizer passano sui runner di contorni,
limiti continui e Cucitura con i moduli modificati strumentati.
Mappa architetturale verificata con 837 file e
12.498 relazioni.

Il passaggio successivo estende la prova oltre il quinto
grado, riprende le 4.608 campate e affronta una traccia curva in UV.

### K10.5 — Mappe fino all’ottavo grado, 4.608 campate e cucitura curva in UV

Il controllo dei contorni propone mappe polinomiali
monotone di grado sei, sette e otto con il sistema di
Bernstein già usato per i gradi inferiori. L’accettazione
richiede il limite continuo del residuo. Il caso di ottavo
grado passa anche nel verso inverso e con pesi razionali
su una destinazione multicampata. Una deviazione di oltre
0,007 in UV fra le sonde resta inconcludente. Restano
invariati il limite di grado della composizione, la
tolleranza e il numero massimo di prove.

Le bisezioni riusano le valutazioni identiche sui nodi
consecutivi, conservando al massimo due valori per livello.
Nel riproduttore da 4.608 campate il riuso risparmia 182.703
unità del contatore di lavoro in entrambi i versi. Il
certificatore conclude con 181.706 unità ancora disponibili.
Nel caso perturbato raggiunge l’ultima campata e respinge lo
scarto per residuo, con budget disponibile. Restano invariati
gli intervalli certificati e il limite di 48 iterazioni.

Cucitura conserva anche una traccia curva in UV, nel caso
di una Bézier quadratica polinomiale sull’intero intervallo
e un bordo rappresentativo cubico. I poli UV ereditati
mantengono la traccia. Il rapporto tra le velocità orientate
propone i pesi della riparametrizzazione proiettiva. Il
certificatore verifica il residuo sul supporto NURBS non
periodico di grado due o tre per direzione, prima della fusione
e sulla stessa fin assemblata. Il fit precedente
esauriva il raffinamento nei quattro casi. Con il nuovo
percorso passano entrambi i versi e ordini delle lamine con
tre poli e residuo massimo di 2,05 × 10⁻¹⁴ mm su un budget
di 10⁻⁷ mm. La prova respinge una perturbazione interna
che lascia invariati estremi e derivata iniziale.

ForgeCAD Release Linux ricompilato, dieci suite CTest
del kernel superate. Il runner di Cucitura passa 117 casi.
ASan, UBSan e LeakSanitizer passano sui tre runner mirati,
con i moduli modificati strumentati. Mappa architetturale
verificata con 837 file e 12.498 relazioni.

Il passaggio seguente usa il limite di composizione per le
mappe di grado più alto, riduce il costo sulle campate curve e
estende Cucitura alle tracce UV quadratiche rifilate.

### K10.5 — Limite di composizione, campate curve e cucitura con traccia rifilata

Il grado massimo della mappa polinomiale dipende dai gradi
delle due curve. Il prodotto omogeneo del residuo resta
limitato al grado 39. Durante la ricerca, i candidati oltre
l’ottavo grado si fermano anche al grado della sorgente. È il
limite utile per un riparametrizzazione polinomiale esatta di una
destinazione non costante. Le regressioni del controllo dei
contorni passano con mappe di nono grado anche nel verso
inverso, a ruoli scambiati e con pesi razionali su più campate.
Il certificatore accetta una mappa di grado 19 con residuo
di grado 39 e respinge una perturbazione interna. Un altro
caso esatto con residuo di grado 40 supera il limite di
composizione.

Nella sovrapposizione multicampata si riusano i controlli
Bernstein di tre campate della destinazione. Le controimmagini
incerte possono richiedere di verificare la stessa campata
in celle adiacenti. Il costo della conversione viene addebitato
quando viene eseguita. Il riproduttore con 2.144 campate
quadratiche di curvatura alternata ora passa in entrambi i versi
entro il budget originale. Si arriva fino alla campata finale
anche con una perturbazione interna, respinta con residuo
5,71 × 10⁻⁴ in UV su tolleranza 10⁻⁸.

Prima di costruire i pesi proiettivi di una traccia curva in UV,
Cucitura ricava i poli della Bézier quadratica polinomiale sul
solo intervallo effettivo della fin. Si riusano inserimento dei
nodi ed estrazione delle campate. Il controllo continuo prima
e dopo l’assemblaggio usa lo stesso budget fisico. Nei quattro
casi di regressione, con due versi e due ordini delle lamine,
il fit precedente esauriva il raffinamento. Ora la fin conserva
tre poli e il residuo massimo certificato è 2,05 × 10⁻¹⁴ mm
entro 10⁻⁷ mm. La perturbazione interna del bordo cubico resta
respinta e le sorgenti e la genealogia sono preservate.

ForgeCAD Release Linux ricompilato e dieci suite CTest del
kernel superate. Il runner di Cucitura passa 121 casi. Le prove
mirate dei contorni, del limite continuo e di Cucitura passano
con ASan, UBSan e LeakSanitizer sui moduli modificati. La mappa
architetturale è verificata con 837 file e
12.515 relazioni.

Le composizioni oltre il grado residuo 39, le ricerche inconcludenti
entro il budget e la cucitura con tracce UV curve razionali o con più
campate sono riprese nel checkpoint seguente.

### K10.5 — Residuo UV fino al grado 78, preimmagini dei nodi e cucitura razionale

Il limite del prodotto Bernstein per sovrapposizioni UV è ora 78,
pari alla somma di due gradi 39. Il certificatore riusa i coefficienti
binomiali racchiusi in intervalli anche sopra il grado 48 e addebita
le composizioni più larghe al budget esistente. Il limite della
verifica fisica fra bordo e supporto resta distinto. Nel controllo
dei contorni, una mappa di decimo grado fra archi razionali su più
campate viene ora riconosciuta come sovrapposizione. La prova
diretta passa al grado residuo 40 e al grado 78 con una
rappresentazione composta di grado 52. La perturbazione interna
viene respinta e il caso di grado 80 supera il limite.

Se i numeri di campate coincidono, i nodi sorgente propongono un
intervallo iniziale più stretto per l'inversione dei nodi di
destinazione. Due valutazioni intervallari verificano che il nodo
sia racchiuso tra le immagini degli estremi. La bisezione mantiene
la griglia di 48 bit e riparte dall'intero intervallo quando
la proposta fallisce. Nel caso a 2.600 campate di curvatura alternata
la versione precedente esauriva il budget. La verifica lascia
37.517 unità in entrambi i versi e respinge la deformazione finale
con residuo UV superiore a 5,71 × 10⁻⁴ su una soglia di 10⁻⁸.
Verificato anche il ripiego con lo stesso numero di campate e nodi
senza corrispondenza. Il riproduttore a 2.700 campate esaurisce ancora
il budget.

Cucitura ritaglia la spline UV quadratica sulla fin e rimappa nodi
e pesi nel parametro del bordo cubico rappresentativo. Il rapporto
delle velocità 3D orientate propone la trasformazione proiettiva.
La fin viene certificata prima e dopo l'assemblaggio con il budget
fisico esistente. Passano 12 casi che fallivano nella baseline, fra
tracce razionali a una campata, multicampata e multicampata con
continuazione C0 fuori rifilo, in entrambi i versi e ordini delle
lamine. Il massimo certificato è 3,58 × 10⁻¹² mm con soglia 10⁻⁷ mm.
Le prove verificano anche i nodi interni rimappati, il rifiuto di
un bordo perturbato e l'immutabilità delle sorgenti.

ForgeCAD Release Linux ricompilato e dieci suite CTest del kernel
superate. Cucitura passa 133 casi. Le verifiche mirate su contorni,
residui continui e cucitura passano con ASan, UBSan e LeakSanitizer sui
tre moduli del kernel modificati. Mappa architetturale verificata
con 837 file, 12.515 relazioni e zero unità con diagnostica.
Le chiamate a `insertKnot` dipendenti dal tipo nel template di
rifilatura sono state verificate nell'oggetto compilato.

Il caso da 2.700 campate, i residui oltre il grado 78 e le
corrispondenze non proiettive sono ripresi nel checkpoint seguente.

### K10.5 — Budget delle campate, residui UV fino a 168 e cucitura non proiettiva

Per due curve polinomiali senza mappa proiettiva, entrambi i
denominatori valgono uno. Il certificatore confronta i coefficienti
Bernstein delle coordinate per differenza, con elevazione al grado
comune quando serve. Mantiene il calcolo omogeneo quando
l’elevazione costa più dei prodotti. La regressione a 2.700
campate di curvatura alternata passa in entrambi i versi e
lascia 812.307 unità sul budget di 2 milioni. Arriva alla campata
finale anche nel negativo e respinge la perturbazione interna.
Il riproduttore con 4.000 campate passa nei due versi, con 240.307
unità residue. Anche lì viene respinta la perturbazione finale.

Il confronto omogeneo delle sovrapposizioni UV può usare prodotti
Bernstein fino al grado 168. Le composizioni più larghe addebitano
al budget anche il costo delle elevazioni e delle somme dei
coefficienti. Il controllo dei contorni riconosce una sovrapposizione
razionale multicampata con residuo di grado 80. Le prove dirette
raggiungono 168 nei due versi e rifiutano un bordo perturbato e
una rappresentazione da 183. A parità di grado 168, una costruzione
della base di Cox più costosa viene fermata dal budget. La stessa
geometria è certificabile usando la rappresentazione di grado
inferiore.

Cucitura può comporre una traccia UV quadratica con una mappa
polinomiale quadratica monotona proposta dal rapporto delle
velocità orientate. Viene usata una sola campata attiva, anche
rifilata. La traccia ottenuta è quartica e resta associata al bordo
quartico rappresentativo. Le otto prove sui versi, sugli ordini
delle lamine e sugli intervalli rifilati verificano la fin emessa
prima e dopo l’assemblaggio. Nella versione precedente la fin aveva
una rappresentazione diversa. Il massimo residuo certificato è
2,65 × 10⁻¹⁴ mm sul budget di 10⁻⁷ mm. Una perturbazione interna che
conserva posizioni e tangenti agli estremi viene respinta. Le
cuciture di regressione usano tracce polinomiali. La composizione
dei pesi positivi è verificata separatamente con 204 identità
razionali esatte.

ForgeCAD Release Linux ricompilato. Passano dieci suite CTest
del kernel, con 77 prove sui residui e 141 prove di Cucitura.
Contorni, residui e Cucitura passano le prove mirate con ASan,
UBSan e LeakSanitizer sui moduli coinvolti. La mappa architetturale
è verificata con 837 file, 12.515 relazioni e zero unità con
diagnostica.

Le cuciture non proiettive con più campate attive e con mappe
di grado superiore sono riprese nel checkpoint seguente.

### K10.5 — Cucitura non proiettiva multicampata e mappa cubica

La rimappatura ritaglia la traccia UV quadratica sul tratto della
fin ed estrae le campate Bézier attive. Per ogni nodo interno cerca
la controimmagine nella mappa monotona. Restringe la derivata della
mappa con il blossom e integra i coefficienti Bernstein per ricavare
la mappa sul singolo tratto. La composizione usa coordinate omogenee
e le campate condividono il polo e il peso di giunzione. Il risultato
mantiene un nodo per ciascuna campata attiva, anche quando la
molteplicità usata per assemblare i tratti è maggiore di quella minima.

Con la mappa quadratica passano le quattro combinazioni di verso e
ordine delle lamine su due campate con forme diverse e tangenti
distinte al nodo. Il massimo residuo certificato è 2,90 × 10⁻¹⁴ mm.
La perturbazione interna della seconda campata viene respinta.

Per il bordo sestico, le velocità orientate ai due estremi propongono
i controlli interni della mappa cubica. È richiesta una sequenza
monotona dei controlli. La composizione di una traccia UV quadratica
produce una fin sestica. Le 16 regressioni includono una e due
campate attive, versi e ordini diversi, tracce intere e rifilate.
Il massimo residuo certificato è 4,08 × 10⁻¹⁴ mm. Le verifiche
geometriche usano tracce polinomiali e supporti biquadratici.
Un controllo separato verifica 714 identità omogenee esatte
per i due gradi di mappa su tre campate con pesi variabili.

Le fin assemblate vengono ricontrollate sul budget fisico di
10⁻⁷ mm. I 20 casi nuovi fallivano la verifica della rappresentazione
emessa dalla versione precedente. Il limite di grado 39 del
certificatore fisico si applica anche alla composizione sestica,
a cui viene addebitato il costo degli ordini più alti.

ForgeCAD Release Linux ricompilato. Passano dieci suite CTest
del kernel, con 161 prove di Cucitura e 77 prove sui residui.
Le verifiche mirate su contorni, residui e Cucitura passano con
ASan, UBSan e LeakSanitizer sui moduli coinvolti. La mappa
architetturale è verificata con 837 file, 12.517 relazioni
e zero unità con diagnostica.

La mappa di quarto grado e le combinazioni razionali oltre il
limite fisico sono riprese nel checkpoint seguente.

### K10.5 — Mappa quartica di Cucitura e residuo fisico fino a 56

Le velocità orientate agli estremi determinano i due controlli
Bernstein interni più vicini agli estremi della mappa quartica.
La regola della catena al secondo ordine fornisce una stima del
controllo centrale dalla componente tangenziale. Una sequenza
monotona propone la mappa. Il certificatore decide sulla fin
effettiva lungo tutto il bordo rappresentativo. La composizione
con la traccia UV quadratica emette una SP-curva di grado otto.

Le 16 regressioni coprono una e due campate, rifili, versi e ordini
delle lamine. Verificano la posizione del nodo rimappato, il ramo
UV e la fin assemblata. Il massimo residuo certificato è
5,50 × 10⁻¹⁴ mm sul budget fisico di 10⁻⁷ mm. La perturbazione
interna del bordo è respinta.

Il certificatore fisico gestisce prodotti fino al grado 56, dato
da 6 × 8 per un supporto bicubico lungo una traccia di grado otto,
più il grado otto del bordo razionale. Le convoluzioni oltre il
vecchio limite 39 consumano unità del budget esistente. La coppia
di grado otto è abilitata esplicitamente per la Cucitura. Una
prova indipendente con bordo, traccia UV e supporto bicubico
tutti razionali certifica i casi che raggiungono i gradi 42 e 56
e respinge le perturbazioni interne. Il test razionale esercita
il certificatore fisico direttamente. Le regressioni di Cucitura
quartica esercitano tracce polinomiali su supporti biquadratici.
Sulla baseline i 16 casi non conservavano la rappresentazione
della fin e il test razionale non certificava le nuove combinazioni.

ForgeCAD Release Linux ricompilato. Passano dieci suite CTest
del kernel, con 177 prove di Cucitura e 78 sui residui.
Contorni, residui razionali e Cucitura passano le verifiche
mirate con ASan, UBSan e LeakSanitizer sui moduli coinvolti.
La mappa architetturale è verificata con 837 file,
12.517 relazioni e zero unità con diagnostica.

Il checkpoint seguente affronta la mappa quintica. Restano le
sovrapposizioni UV che superano il grado 168 o il relativo budget.

### K10.5 — Mappa quintica di Cucitura e residuo fisico fino a 70

Le velocità e le accelerazioni orientate ai due estremi
determinano i quattro controlli interni della mappa quintica.
Si richiede una sequenza monotona. La composizione ritaglia
la traccia UV quadratica sulle campate attive, rimappa i nodi
nel parametro del bordo rappresentativo ed emette una
SP-curva di grado dieci. Il residuo fisico continuo è
ricontrollato dopo l’assemblaggio.

La Cucitura abilita esplicitamente la coppia bordo/SP-curva
di grado dieci. I prodotti raggiungono il grado 70 con un
supporto bicubico razionale, una traccia di grado dieci e un
bordo razionale di grado dieci. Il costo continua a consumare
lo stesso budget di lavoro. Le tolleranze geometriche sono
invariate.

Nel riproduttore le derivate seconde della mappa sono
`1/2` e `8`, confermate con frazioni esatte. Il kernel
precedente cuciva usando la riproiezione nelle 16 combinazioni
di verso, ordine, rifilo e numero di campate. Falliva anche
la prova diretta del residuo per la coppia razionale di grado
dieci. Le regressioni comprendono perturbazioni interne
che conservano le derivate ai due estremi. Le 16 fin emesse
rispettano il budget di 10⁻⁷ mm, con limite massimo certificato
di 6,99 × 10⁻¹⁴ mm.

ForgeCAD Release Linux ricompilato. Passano dieci suite CTest
del kernel, incluse 193 prove di Cucitura e 78 sui residui.
Le due suite mirate passano anche con ASan, UBSan e
LeakSanitizer sui moduli di Cucitura e del residuo.
Mappa architetturale verificata con 837 file, 12.517 relazioni
e zero unità con diagnostica.

Il checkpoint seguente affronta le mappe sestiche,
le tracce quintiche razionali e il budget del residuo.

### K10.5 — Mappa sestica, cucitura razionale e recupero del budget

La mappa sestica completa le velocità e accelerazioni orientate agli
estremi con la derivata terza iniziale. La proposta richiede controlli
di Bernstein monotoni. La composizione della traccia UV quadratica
emette una SP-curva di grado dodici. La verifica dopo l'assemblaggio
abilita esplicitamente la coppia bordo/SP-curva di grado dodici e
i prodotti fino al grado 84 su un supporto bicubico razionale.

Sedici riproduttori sestici comprendono una e due campate, rifili
e inversioni di bordo e operandi. Sul kernel precedente usavano la
riproiezione e fallivano il controllo della traccia ereditata. Otto
casi quintici con bordo e SP-curva razionali su due campate attive
passano già sulla versione precedente. Includono un prolungamento
inattivo oltre il rifilo, nodi rimappati e uno scarto interno oltre
tolleranza che lascia intatte le derivate agli estremi. Gli appoggi
di queste otto prove sono biquadratici polinomiali.

Con una SP-curva polinomiale il limite separato del numeratore e
dei pesi poteva consumare quasi tutto il budget in suddivisioni.
Quando quel limite è inconcludente, il certificatore forma il
denominatore comune e confronta le coppie di coefficienti Bernstein.
Il rapporto richiede coefficienti di peso positivi. Le stime di costo
già comprendono il prodotto aggiuntivo. Il riproduttore ha un bordo
razionale di grado dieci a otto campate, pesi alternati da 1 a 256
e un supporto bicubico razionale. Il prototipo strumentato passa da
16.381 unità esaurite a 800 unità e certifica uno scarto di
4 × 10⁻⁸ mm entro 10⁻⁷ mm. Lo scarto di 1,01 × 10⁻⁷ mm
rimane respinto con lo stesso budget.

Passano 217 varianti di Cucitura e 79 prove sui residui, per un
totale di dieci suite kernel. ForgeCAD Release Linux ricompilato.
I residui certificati arrivano a 8,39 × 10⁻¹⁴ mm per le sestiche
e a 4,10 × 10⁻¹⁴ mm per le quintiche razionali.

Il limite esatto di esclusione delle campate adiacenti resta
di grado otto in questo checkpoint. Restano le mappe di grado
superiore al sesto e i casi ancora inconcludenti entro budget.

### Dieci verifiche dopo il checkpoint sestico

| Punto | Riscontro e perimetro |
| --- | --- |
| 1. K10.5, esclusione esatta delle celle | La separazione esatta si fermava al grado otto anche con campate compatibili. Usa ora il blossom con un limite di grado dodici per l’esclusione. Le regressioni sui gradi dieci e dodici controllano entrambi i segni e il contatto con il nodo. Restano i limiti sugli esponenti e sul costo. [Predicato](../kernel/fk_predicates.cpp), [regressioni](../kernel/tests/test_surface_curve_rational_pcurves.cpp). |
| 2. K10.1, intervallo subnormale minimo | Il calcolo della semiampiezza precedeva il trattamento dei pannelli indivisibili e rifiutava un integrale finito di 2⁻⁵¹. Il kernel ora tratta prima gli estremi, nelle versioni scalare e vettoriale. Una variazione irrisolvibile nel pannello continua a essere respinta. [Quadratura](../kernel/fk_quadrature.h), [regressioni](../kernel/tests/test_quadrature_validation.cpp). |
| 3. K10.3, tangenza di un rientro | Un contorno con distanza `b(5t³−2)²` e coordinata trasversa `0,5+5t³/8` tocca esattamente a `t³=2/5`. La copertura risulta inconcludente nei due ordini degli appoggi. La distanza quadratica arriva al grado 12, oltre il limite 8 del riconoscimento del fattore ripetuto. [Certificatore dei contatti](../kernel/fk_mapping_trim_witness.cpp). [Verifica successiva](#dieci-verifiche-su-quote-periodi-e-limiti-numerici). |
| 4. K10.4, ramo entro mezzo periodo | Due rami UV coincidono in 3D a U=0,4 e U=0,9. Con stima 0,75 il ripiego globale sceglieva 0,4. Cerca ora rami fisicamente ammissibili in finestre vicine alla stima e conserva la scelta originale in caso di parità. Le prove traslano la stima di periodi interi. [Inversione](../kernel/fk_surface_algo.cpp), [regressione](../kernel/tests/test_invert_point_validation.cpp). |
| 5. K10.2, immagini periodiche con molti giri | Sorgente e immagine condividono la stessa spline periodica su appoggio piano. Il certificato passa a 90 giri e termina senza prova a 256 e 300. L’enumerazione delle celle traslate raggiunge il limite anche per immagini coincidenti. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp). [Verifica successiva](#dieci-verifiche-su-quote-periodi-e-limiti-numerici). |
| 6. K10.6, campate attive con Y diverso da V | La visita può ora escludere in anticipo le campate fuori dalla fascia sorgente sulle carte polinomiali con ordinate monotone comuni. Il caso con X accoppiata a V passa anche tramite il comando Wrap. [Prove e limiti](#k106--selezione-delle-campate-su-carte-accoppiate). |
| 7. K10.6, origine nella ricerca della quota | Con `X=2⁻⁵⁴+u/4`, `Y=v/2`, `Z=u²/1024`, la legge di quota locale è esattamente rappresentabile. La somma esatta `2⁻⁵⁴+1` usata per creare il riferimento non è rappresentabile e blocca la proposta prima delle equazioni. Il caso originale ha motivato la separazione fra origine e scala. [Modello di quota](../kernel/fk_surface_mapping_bounds.cpp). [Verifica successiva](#dieci-verifiche-su-quote-periodi-e-limiti-numerici). |
| 8. Chiave anteprima delle facce | Due riferimenti con campi geometrici identici e nomi genealogici diversi potevano risolvere facce diverse con la stessa chiave. Le facce di Offset, Sformo, Spessore e Guscio includono ora il nome in chiave. La prova verifica due facce distinte sullo stesso corpo. [Generatore della chiave](../forgeCad2026_feature_preview.cpp). |
| 9. Durata delle evidenziazioni in coda | I lavori di selezione storica trattenevano B-rep e mesh dopo una richiesta superata. Il viewport possiede i dati in attesa e li libera al cambio di selezione, sostituzione o chiusura. Il worker che ha già iniziato mantiene i dati fino a un checkpoint di cancellazione. La prova blocca il pool e controlla le tre modalità. [Selezione](../forgeCad2026_viewport_selection.cpp), [prova di durata](../tests/test_document_lifetime.h). |
| 10. Cppcheck e corrispondenze Loft | Il test di rilettura accedeva alla seconda riga anche se una regressione del codec avesse restituito meno dati pur dichiarando successo. Ora valida le cardinalità prima di leggere la riga. [Regressione Loft](../tests/test_loft_correspondence.h). |

Passano quattro suite CTest kernel nel secondo passaggio, con
217 prove di Cucitura, 80 sui residui, 13 sull’inversione e 21
sulla quadratura. I quattro runner strumentati passano con
ASan, UBSan e LeakSanitizer nei moduli kernel modificati.
Le tre prove viewport passano offscreen con il runner collegato
agli oggetti della Release Linux. La prova di durata riproduce
il rilascio delle richieste in coda con il pool bloccato. Questo
perimetro misura la durata dei dati del viewport durante le azioni
testate. La mappa architetturale è aggiornata e verificata con
837 file, 12.520 relazioni e zero unità con diagnostica.

### K10.6 — Selezione delle campate su carte accoppiate

Quando le ordinate di controllo sono crescenti e condivise da
tutte le righe U, ciascuna campata V resta nell'inviluppo dei
propri poli. Due ricerche binarie restringono la visita usando
l'intervallo chiuso della sorgente in coordinate fisiche. Le
disuguaglianze strette mantengono i contatti ai nodi. Il residuo,
il testimone interno e la copertura conservano i budget precedenti.

La regressione usa due appoggi polinomiali con `X=U+V/4`,
`Y=3V/2+1/8` e `Z=V²/2²⁸`, ciascuno con due campate U e
9.004 campate V. L'aritmetica razionale conferma che il filtro
conserva quattro campate V per appoggio. La visita completa
avrebbe richiesto almeno 36.016 unità, contro 16.384 disponibili
per la prova adattiva. Sulla baseline il certificato continuo
restava inconcludente in entrambi gli ordini degli appoggi.

La prova accetta l'immagine corretta e respinge la quota
perturbata oltre 2 × 10⁻⁸ mm. Il comando Wrap restituisce
una lamina valida e il residuo della superficie emessa è
certificato nel riferimento fisico del suo ancoraggio.

ForgeCAD Release Linux ricompilato. Passano cinque suite
CTest del kernel, inclusi 209 test di mapping globale.
Il nuovo riproduttore passa con ASan, UBSan e LeakSanitizer
sul modulo del certificatore. Mappa architetturale verificata
con 837 file, 12.520 relazioni e zero unità con diagnostica.

Restano le carte razionali con troppe celle per la prova di regolarità.
Il riferimento locale di quota è trattato nel
[checkpoint successivo](#dieci-verifiche-su-quote-periodi-e-limiti-numerici).

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressione](../kernel/tests/test_mapping_global_validation.cpp).

### Dieci verifiche su quote, periodi e limiti numerici

| Punto | Riscontro e perimetro |
| --- | --- |
| 1. K10.6, riferimento della quota | **Corretto.** L’origine fisica e la scala vengono conservate separatamente. Il riferimento unitario con origine 2⁻⁵⁴ non richiede più la somma non rappresentabile 1 + 2⁻⁵⁴. Il certificatore accetta la quota comune su due appoggi e respinge un’immagine perturbata oltre 2 × 10⁻⁸ mm. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp), [regressione](../kernel/tests/test_mapping_global_validation.cpp). |
| 2. K10.2, Wrap periodico su piano | **Corretto.** Quando collocazione e dati spline coincidono esattamente, la prova di residuo nullo verifica le fasi agli estremi senza visitare tutti i periodi. La regressione copre 360 giri con spline polinomiali e razionali, anche con una discontinuità identica alla cucitura. Continua a respingere la fase irrisolvibile, la cucitura modificata e la mappa spostata. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp), [regressione](../kernel/tests/test_mapping_global_validation.cpp). |
| 3. K10.3, tangenza al trim sestico | **Corretto.** La distanza quadratica fino al grado dodici può riconoscere un fattore cubico ripetuto. La divisione esatta e il segno Bernstein del quoziente restano obbligatori. La regressione copre il contatto rientrante in entrambi gli ordini degli appoggi e un punto oltre un varco reale. [Certificatore](../kernel/fk_mapping_trim_witness.cpp), [regressione](../kernel/tests/test_surface_mapping.cpp). |
| 4. K10.6, regolarità della proiezione razionale | **Aperto.** Due carte razionali con Y diverso da V passano a 256 celle di verifica della regolarità e risultano inconcludenti a 257 anche con una finestra sorgente piccola. Serve separare la verifica globale della proiezione dal costo di visita delle celle attive. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp). [Verifica successiva](#k106--carte-razionali-a-257-celle-e-dieci-punti-successivi). |
| 5. K10.2, grado nominale dell’immagine nativa | **Limite riprodotto.** Lo stesso piano espresso con una spline immagine di grado cinque passa. Con grado nominale sei il percorso restituisce `Unsupported`. Estendere la famiglia richiede una prova sul grado effettivo o sul residuo continuo. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp). [Verifica successiva](#k106--carte-razionali-a-257-celle-e-dieci-punti-successivi). |
| 6. K10.5, grado nominale della traccia di Spessore | **Limite riprodotto.** Su una pelle bicubica parallela a distanza 1/16 mm, la stessa retta UV obliqua passa con grado nominale sei e restituisce `Unsupported` al grado sette. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp). [Verifica successiva](#k106--carte-razionali-a-257-celle-e-dieci-punti-successivi). |
| 7. K10.4, parità esatta fra rami periodici | **Verificato.** Due rami coincidenti nello spazio restano equidistanti dalla stima. La scelta canonica è identica con traslazioni di 0, ±32 e ±1.024 periodi, con errore fisico entro 10⁻¹⁰ mm. [Inversione](../kernel/fk_surface_algo.cpp). |
| 8. K10.1, tolleranze di massa e area | **Corretto.** Entrambe le API respingono tolleranze relative negative, infinite o NaN prima dei percorsi analitici e numerici. La prova controlla anche massa e area con tolleranza zero. [Massa e area](../kernel/fk_mass.cpp), [regressione](../kernel/tests/test_quadrature_validation.cpp). |
| 9. K10.5, scala comune dei pesi | **Corretto.** Il blossom esatto normalizza i pesi piccoli con una potenza di due. Per le campate razionali di grado dieci e dodici, la separazione e il contatto danno lo stesso esito con pesi alternati 1 e 2 e con la riscalatura comune di 2⁻⁹⁰⁰. [Predicato](../kernel/fk_predicates.cpp), [regressione](../kernel/tests/test_surface_curve_rational_pcurves.cpp). |
| 10. Cache della mappa architetturale | **Costo riprodotto.** In una configurazione isolata con due unità, aggiungere o rimuovere un log nella directory di build causa 0 riusi su 2 con grafo identico. La cache conserva la regola prudente sulle modifiche dei percorsi, che protegge gli include condizionali e i file generati. Passa anche il test completo di cache isolata. [Generatore](../tools/generate_architecture.py), [test](../tests/test_architecture_cache.py). |

ForgeCAD Release Linux ricompilato e avviato per il controllo
di collegamento. Passano sei suite CTest del kernel, con
211 prove di mapping globale, 80 sui residui bordo-superficie,
22 su quadratura e massa e 13 sull’inversione. Il Wrap multifaccia
restituisce una lamina con B-rep valida nella prova di tangenza.
La prova sul riferimento di quota verifica direttamente il
certificatore del residuo continuo. Le cinque regressioni mirate
passano con ASan, UBSan e LeakSanitizer sui quattro moduli modificati.
I cinque riproduttori numerici di audit passano con la Release ricompilata.
La mappa verifica 837 file e 12.527 relazioni, senza diagnostica
C++ e con i collegamenti dei percorsi cambiati controllati nei due versi.

### K10.6 — Carte razionali a 257 celle e dieci punti successivi

**Caso iniziale.** La verifica della regolarità esauriva a 257 celle
il limite del certificatore generale, prima ancora di confrontare
l'immagine con gli appoggi. Per carte lineari in U e V con pesi
indipendenti da U, X funzione di U e Y/Z funzioni di V, ora verifica
in separata sede ogni tratto U e V. I pesi positivi riparametrizzano
ciascun segmento V con una funzione frazionaria lineare. Il kernel
certifica la pendenza, la normale e il verso anche nelle campate
esterne alla finestra del Wrap. Con poli Y condivisi e ordinati
il successivo controllo del residuo visita solo le campate il cui
inviluppo interseca la finestra sorgente. Il caso a 257 campate per
appoggio passa nei due ordini e il comando completo restituisce una
lamina valida. Il certificatore respinge l'immagine perturbata oltre
2 × 10⁻⁸ mm e non certifica la carta con una piega lontana
dall'impronta. Il budget da 256 celle si applica
ancora alla prova generale per le carte fuori da questa famiglia.
[Certificatore](../kernel/fk_surface_mapping_bounds.cpp) ·
[Regressione](../kernel/tests/test_mapping_global_validation.cpp).

| Punto | Esito e verifica |
| --- | --- |
| 1. K10.6, contatto vicino al bordo di una carta | **Corretto.** Con X=U dimostrato, restringe anche la campata U al proiettato della sorgente. Nel caso con un rialzo lontano dall'impronta, le sonde interne al contatto ora possono dimostrare l'esistenza della sovrapposizione. La prova per campate certifica il residuo entro 2 × 10⁻⁸ mm. [Regressione](../kernel/tests/test_mapping_global_validation.cpp). |
| 2. K10.2, immagine di grado sei fra piani | **Corretto.** Il caso piano-piano ammette un'immagine sestica. Passano sia la spline polinomiale sia quella razionale a pesi variabili con offset 1/16 mm. Entrambe respingono un rilievo interno fuori tolleranza. [Regressione](../kernel/tests/test_mapping_global_validation.cpp). |
| 3. K10.2, riscalatura dei pesi periodici | **Corretto.** Quando i pesi differiscono per una potenza di due esatta e reversibile, la stessa superficie periodica su piano conserva la prova a 360 giri nei due versi del confronto. Modificando un peso solo, il certificato non passa. [Regressione](../kernel/tests/test_mapping_global_validation.cpp). |
| 4. K10.5, traccia affine oltre il sesto grado | **Corretto.** Una singola Bézier polinomiale di grado sette o otto con poli esattamente affini si riduce al primo grado mantenendo il parametro. Rileva la pelle spostata e non riduce una traccia perturbata di un ULP. [Regressione](../kernel/tests/test_surface_mapping_bounds.cpp). |
| 5. K10.1, tolleranze vettoriali assolute e relative | **Corretto.** Un budget negativo o non finito è respinto prima di invocare l'integrando, anche nel percorso relativo su partizione vuota. La prova include il budget zero. [Regressione](../kernel/tests/test_quadrature_validation.cpp). |
| 6. K10.1, coefficiente di arrotondamento | **Corretto.** I tre ingressi vettoriali respingono coefficienti negativi o non finiti prima del campionamento. Un coefficiente zero resta valido. [Regressione](../kernel/tests/test_quadrature_validation.cpp). |
| 7. K10.1, overflow nel budget delle componenti | **Corretto.** Il prodotto della tolleranza relativa per l'integrale della grandezza può eccedere il massimo double. Il percorso vettoriale singolo respinge l'overflow in una componente controllata. Le componenti passive restano valutate senza applicare quel budget. [Regressione](../kernel/tests/test_quadrature_validation.cpp). |
| 8. K10.5, ritagli annidati di una traccia | **Verificato.** La misura su una pelle bicubica parallela viene certificata con 32 ritagli della stessa retta. Il 33º e una richiesta fuori intervallo producono `Failed`. Era il limite della versione in prova. [Correzione successiva](#k105--ritagli-annidati-e-gradi-di-spessore). |
| 9. K10.5, pelle di Spessore istanziata | **Aperto.** Una pelle bicubica traslata ha la stessa geometria della versione con poli già traslati. Il certificatore accetta quella nativa e restituisce `Unsupported` per l'istanza. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp). [Correzione successiva](#k105--pelle-istanziata-di-spessore). |
| 10. K10.4, inversione ad alte fasi su due assi | **Verificato.** Su una spline biperiodica i due UV in fase vengono recuperati a ±2⁴⁸ periodi. A ±2⁵¹ il passo del double non rappresenta le coordinate richieste e l'API segnala il fallimento, con riproduttori per entrambe le polarità. [Inversione](../kernel/fk_surface_algo.cpp). |

ForgeCAD Release Linux ricompilato e avviato per il controllo di
collegamento. Passano tutte le sette suite CTest mirate, incluse
215 prove di mapping globale, 25 di quadratura, 80 sui residui
bordo-superficie e 13 sull'inversione. Le sette nuove regressioni
passano con ASan, UBSan e LeakSanitizer nel certificatore e nel
runner della quadratura. I tre audit di perimetro sono confermati
contro la Release finale. La mappa architetturale è verificata
con 837 file, 12.527 relazioni e 424 unità senza diagnostica C++.

### K10.5 — Pelle istanziata di Spessore

Il certificatore per tracce UV oblique e spline legge i nodi,
i pesi e i poli della base della pelle, quindi confronta la sua posa
con quella del supporto. Sottrae le traslazioni comuni prima di
applicare le coordinate locali. Con una traccia razionale, anche il
termine di traslazione di una pelle polinomiale è moltiplicato per
il denominatore composto. La normale orientata è quella del supporto.

Sulla versione precedente la pelle istanziata restituiva
`Unsupported`. In un caso riprodotto il ripiego accettava tutti
i cinque campioni perché il difetto nativo di 2⁻²⁰ mm era più piccolo
dell'ULP della coordinata mondo a 2⁴⁴ mm. Il difetto eccedeva il
budget di 2 × 10⁻⁸ mm. Ora il percorso del foro rifiuta quella pelle.
La regressione verifica anche pelli e supporti polinomiali o
razionali, composizione delle istanze, riflessione, scala uniforme,
offset di entrambi i segni e tracce rettilinee oblique e razionali.

L'estensione usa le similitudini supportate dalle istanze B-spline.
A quel checkpoint restavano i limiti di grado e di lavoro,
inclusa la profondità dei ritagli annidati.
[Estensione successiva](#k105--ritagli-annidati-e-gradi-di-spessore).
[Certificatore](../kernel/fk_surface_mapping_bounds.cpp) ·
[Regressione](../kernel/tests/test_open_offset.cpp).

La Release Linux è stata ricompilata e avviata per il controllo
di collegamento. Passano quattro suite CTest mirate. Le 19 prove
di Offset e Spessore includono entrambi i casi Shower Head, la
lamina con tre asole e la nuova regressione. Passano anche le
215 prove di mapping globale, le 6 di Offset e le 6 di Spessore planare.
La nuova regressione passa con ASan, UBSan e LeakSanitizer sul
certificatore strumentato. Mappa verificata con 837 file, 12.527
relazioni e zero unità con diagnostica.

### K10.5 — Ritagli annidati e gradi di Spessore

Il certificatore percorre i `TrimmedCurve` senza ricorsione e
confronta l'intervallo richiesto con ciascun dominio. Ogni
passaggio consuma un'unità del budget di verifica esistente.
La regressione certifica la stessa traccia con 32, 33 e 96
ritagli. Un estremo tollerato dal costruttore del ritaglio
esterno rimane escluso se cade fuori dal dominio interno.
La verifica con 96 ritagli passa anche dal percorso del foro di Spessore.

La composizione Bernstein usa il limite appropriato per le basi
di supporto e pelle. Per una traccia di grado p e un supporto o
una pelle di gradi U e V, richiede p × (U + V) ≤ 48 per entrambe
le superfici. Accetta tracce curve di grado sette e otto e
superfici fino al quinto grado per asse nel relativo perimetro.
Le tracce affini esatte continuano a poter essere ridotte.
Sulle tracce razionali il peso della pelle polinomiale viene
elevato al suo grado complessivo. Se i denominatori hanno gradi
diversi, il residuo usa la promozione esatta oppure il prodotto
incrociato. Oltre il grado 168 dei prodotti proiettati il ramo
razionale usa il limite a cono e può suddividere la traccia
entro il budget esistente.

Le prove coprono tracce di grado sette e otto, polinomiali e
razionali, sulla pelle di un cilindro a normale variabile e nei
due versi di Spessore. Verificati supporti quartici e quintici,
pelli di grado due, quattro e cinque e pelli istanziate. Una
pelle fuori tolleranza viene respinta. Una traccia realmente
di grado nove e la combinazione di traccia sestica con pelle
biquintica restano fuori dal perimetro.
[Certificatore](../kernel/fk_surface_mapping_bounds.cpp) ·
[Regressioni](../kernel/tests/test_open_offset.cpp).

Passano quattro suite CTest della Release, con 22 prove di Offset
e Spessore, comprese le tre nuove regressioni ed entrambi i casi
Shower Head, 6 prove di Offset, 6 di Spessore planare e 215 di
mapping globale. La Release Linux finale è stata ricollegata alla
libreria verificata e avviata. Le tre regressioni passano anche con
ASan, UBSan e LeakSanitizer sul certificatore strumentato. La mappa
architetturale è aggiornata con 837 file e 12.527 relazioni,
senza diagnostica.

### Dieci passi su Spessore, Wrap, quadratura e anteprime

| Punto | Esito e prova |
| --- | --- |
| 1. K10.5, traccia polinomiale affine di grado 16 | **Corretto.** Una Bézier a campata singola con parametrizzazione esattamente affine può ora essere ridotta oltre il grado otto. Il grado dichiarato resta irrilevante dopo aver provato l'identità dei coefficienti. Il test certifica lo spessore corretto, respinge la pelle spostata e lascia fuori una traccia con un polo alterato. [Regressione](../kernel/tests/test_surface_mapping_bounds.cpp). |
| 2. K10.5, traccia affine di grado 9 a pesi variabili | **Corretto.** Il prodotto della legge affine per il denominatore viene confrontato con il numeratore omogeneo elevato di grado. Il test usa pesi 2 agli estremi e 1 all'interno. Cambiare un peso elimina l'identità. L'aritmetica e il budget possono ancora rendere la riduzione inconcludente. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp). |
| 3. K10.2, riferimenti cartesiani coincidenti nel Wrap periodico | **Corretto.** La prova di identità su 360 giri ammette un sistema traslato e un sistema cartesiano verticale con asse negativo. Il confronto richiede la stessa origine e gli stessi assi esatti. Un riferimento spostato e una fase irrisolvibile restano esclusi. [Regressione](../kernel/tests/test_mapping_global_validation.cpp). |
| 4. K10.1, tolleranza assoluta scalare non finita | **Corretto.** NaN e le due infinità vengono respinti prima di valutare l'integrando. Verificati anche lo zero e il valore legacy −1. [Regressione](../kernel/tests/test_quadrature_validation.cpp). |
| 5. Anteprima Raccordo e Smusso | **Corretto.** Il nome genealogico dello spigolo o della faccia entra nella chiave. La prova confronta due spigoli con la stessa firma geometrica e indicizzazione salvata, risolti da nomi diversi. [Chiave](../forgeCad2026_feature_preview.cpp) · [regressione](../tests/test_viewport.cpp). |
| 6. Anteprima Elica | **Corretto.** Cambiare il nome della faccia di riferimento invalida l'anteprima anche se punto, indice e tipo sono uguali. La prova riproduceva la collisione con la chiave precedente. [Chiave](../forgeCad2026_feature_preview.cpp). |
| 7. Anteprima Filettatura | **Corretto.** La chiave comprende il nome genealogico della faccia selezionata. La prova distingue due riferimenti differenti con tutti gli altri campi uguali. [Chiave](../forgeCad2026_feature_preview.cpp). |
| 8. K10.6, regolarità con carte accoppiate | **Corretto per pesi fattorizzabili.** Il certificatore generale restituiva `Unsupported` a 257 campate per appoggio. [Estensione e perimetro](#k106-e-k102--carte-accoppiate-e-grado-sette-fra-piani). |
| 9. K10.4, periodo non diadico | **Verificato.** Su una spline periodica con dominio U da 0,2 a 0,9, l'inversione conserva il residuo entro 10⁻⁸ mm a ±2¹⁸ giri. A ±2⁵⁰ respinge la fase irrisolvibile in entrambi i versi. [Inversione](../kernel/fk_surface_algo.cpp). |
| 10. K10.2, immagine nominale di grado sette fra piani | **Corretto.** La certificazione di grado sette ora copre immagini polinomiali e razionali. [Verifiche](#k106-e-k102--carte-accoppiate-e-grado-sette-fra-piani). |

La Release Linux è ricompilata e si avvia con il profilo Qt offscreen
di CTest. Passano tutte le otto suite mirate. Le quattro suite del
kernel comprendono 22 prove Offset/Spessore, 13 di inversione, 26 di
quadratura e 217 di mapping globale. Le quattro suite Qt verificano
selezione facce, Smusso, Elica e Filettatura. La chiave aggiornata
viene usata anche nelle prove con riferimenti risolti sul modello.
Le nuove regressioni numeriche e i tre audit isolati passano
anche con ASan, UBSan e LeakSanitizer sui percorsi strumentati.
Mappa aggiornata e verificata con 837 file, 12.527 relazioni
e zero unità con diagnostica.

Nel caso accoppiato K10.6 il bordo comune resta a X=0. Sul bordo
esterno di ciascuna carta X varia di V/16. Le ordinate dei poli
sono 3V/2 + 1/8 e i pesi alternano 1 e 1,125 lungo V, con fattore
1,0625 sul bordo esterno. La finestra sorgente è [−1/8, 1/8] per asse.
Il passaggio da 256 a 257 campate divide l'ultimo intervallo del
supporto e lascia la modifica lontana dalla finestra.

### K10.6 e K10.2 — carte accoppiate e grado sette fra piani

In K10.6 i prodotti incrociati dei pesi devono coincidere esattamente
su ogni cella bilineare. I parametri locali si separano in due leggi
razionali monotone. Con Y condivisa tra le colonne, i limiti intervallari
sui lati della cella provano la monotonia di Y in V e di X in U,
oltre ai limiti di regolarità e orientamento della normale. La scansione
include le campate fuori dalla finestra del Wrap e resta lineare nel
numero di poli. In questo checkpoint le carte con fattorizzazione
inconcludente conservavano il budget della prova generale.
[Estensione successiva](#dieci-punti-su-wrap-inversione-e-quadratura).

La regressione certifica due appoggi a 257 campate ciascuno in entrambi
gli ordini e due appoggi a 1.025 campate ciascuno entro 2 × 10⁻⁸ mm.
Controlla anche la lamina del Wrap completo a 257 campate, il rifiuto
di un'immagine spostata e l'esclusione di una piega e di pesi non
fattorizzabili lontani dalla sorgente.

In K10.2 l'immagine sino al grado sette entra nella prova quando
sorgente e destinazione sono piani analitici. Il residuo omogeneo
raggiunge al massimo il grado otto prima della norma. La prova
regressiva verifica immagini polinomiali e razionali ai gradi sei e
sette con scostamento normale di 0,0625 mm e respinge la perturbazione
di un polo in entrambi i casi.

La Release Linux è stata ricompilata e avviata in modalità offscreen.
Sono passate cinque suite mirate del kernel, inclusi i 218 casi del
mapping globale. Le due regressioni passano con ASan, UBSan e
LeakSanitizer sul modulo e sul runner strumentati. La mappa è
aggiornata e verificata con 837 file, 12.527 relazioni e zero unità
con diagnostica.

### Dieci punti su Wrap, inversione e quadratura

| Punto | Riscontro |
| --- | --- |
| 1. K10.6, pesi bilineari non fattorizzabili | **Corretto.** Nella prova continua si usa Y fisica per interpolare le due curve razionali lungo U, mantenendo la derivata incrociata nel limite sulle tangenti. Una variazione di peso fuori finestra a 257 campate bloccava il certificato. Passa ora anche la variazione dei rapporti dei pesi dentro la finestra, con 1.025 campate per appoggio, nei due ordini e con scarto certificato entro 2 × 10⁻⁸ mm. |
| 2. K10.6, piega con pesi non fattorizzabili | **Verificato.** Invertire il verso X di una campata fuori dall’impronta impedisce la certificazione anche con rapporti dei pesi variabili. |
| 3. K10.6, livello Y duplicato | **Verificato.** Una campata con le due ordinate uguali perde il rango della proiezione e continua a essere respinta, anche se è fuori dalla finestra. |
| 4. K10.6, proiezione quasi tangente | **Verificato.** Un rialzo locale sul bordo esterno porta la normale quasi perpendicolare alla direzione del Wrap. La prova continua resta inconcludente anche se il rialzo è lontano dalla finestra. |
| 5. K10.6, grado due in U | **Corretto per U quadratico e V lineare a livelli Y condivisi.** Verificati il caso a 257 campate e due campate U per 257 V. [Correzione](#k106--appoggi-quadratici-e-quote-affini-su-griglie-dense). |
| 6. K10.6, appoggi inclinati con griglia densa | **Corretto per quota affine comune.** Verificati i due appoggi da 1.025 campate e i pesi non fattorizzabili. [Correzione](#k106--appoggi-quadratici-e-quote-affini-su-griglie-dense). |
| 7. K10.2, immagini oltre il grado sette tra piani | **Corretto.** L’immagine di grado otto o nove, polinomiale o razionale, passa con offset 0,0625 mm e respinge un polo perturbato. Il limite di grado deriva dal prodotto massimo ammesso nel certificatore e mantiene il grado dieci fuori dal perimetro verificato. |
| 8. K10.4, ramo periodico dopo Newton | **Corretto.** Partendo da 0,1875, Newton arrivava al ramo 0,875 anziché al più vicino 1/3. Dopo un salto maggiore di un quarto di periodo si riproietta nella finestra vicina alla stima, riportata nel dominio nativo. Verificati il periodo centrale e gli spostamenti di ±3 giri. Su una seconda spline chiusa lungo V con periodo 0,67, le fasi a ±2¹⁸ mantengono il residuo entro 10⁻⁸ mm, mentre quelle a ±2⁵⁰ sono respinte. |
| 9. K10.1, riscalamento con contributi quasi opposti | **Corretto.** La divisione per il campione massimo alterava di circa l’11% la differenza fra due valori adiacenti in double dopo il ripiego per overflow. La scala binaria conserva la differenza nella prova scalare e vettoriale. |
| 10. K10.1, cancellazione della quadratura | **Corretto.** Un’operazione già annullata non invoca l’integrando. Se il token cambia mentre il pannello è in corso, la decisione adattiva interrompe il calcolo prima di accettare il risultato, sia in scalare sia in vettoriale. |

[Wrap](../kernel/tests/test_mapping_global_validation.cpp) ·
[Inversione](../kernel/tests/test_invert_point_validation.cpp) ·
[Quadratura](../kernel/tests/test_quadrature_validation.cpp).

La Release Linux è stata ricompilata e avviata in modalità offscreen.
Passano nove suite CTest del kernel, incluse 218 prove di mapping globale,
15 di inversione e 28 di quadratura. I sei riproduttori passano con
ASan, UBSan e LeakSanitizer nei percorsi strumentati. Mappa aggiornata e
verificata con 837 file, 12.528 relazioni e zero unità con diagnostica.

### K10.6 — Appoggi quadratici e quote affini su griglie dense

Per supporti razionali di grado due in U e uno in V con livelli Y
allineati, la prova estrae i coefficienti omogenei univariati per
campata U e confronta coppie di righe adiacenti. A Y fisica costante
verifica monotonia, regolarità e orientamento anche fuori dall’impronta.
La scansione è lineare nella griglia dei poli. Restano applicabili il
controllo generale entro 256 celle per carte fuori da questa famiglia
e i controlli ordinari di contatto e copertura.

Il riproduttore da 257 campate V certifica in entrambi gli ordini
lo scarto entro 2 × 10⁻⁸ mm e respinge l’immagine spostata. La variante
realmente quadratica con un nodo semplice in U verifica 514 celle,
produce una lamina valida con il comando Wrap e respinge una piega
aggiunta fuori dall’impronta.

Per gli appoggi inclinati il modello affine candidato viene verificato
con un’identità esatta su tutti i poli cartesiani. La relazione passa
alla superficie razionale attraverso la combinazione dei poli e
fornisce anche la normale del grafico. La stessa verifica determina
la coincidenza nelle zone proiettate sovrapposte.

Passano in entrambi gli ordini gli appoggi da 1.025 campate ciascuno
con Z=Y/16 e pesi non fattorizzabili, entro 2 × 10⁻⁸ mm. Passano il
comando Wrap completo e la sovrapposizione con la stessa quota.
Una quota diversa nella sovrapposizione e uno scarto eccessivo
dell’immagine sono respinti. Le quote non affini e le identità che
l’aritmetica esatta non riesce a stabilire usano le prove generali.

Release Linux ricompilata e avviata offscreen. Passano sei suite
mirate del kernel e la regressione K10.6 con ASan, UBSan e
LeakSanitizer sul modulo e sul runner strumentati. La mappa è
aggiornata e verificata con 837 file,
12.528 relazioni e zero unità con diagnostica.

### Dieci punti su appoggi cubici, inversione e quadratura

| Punto | Esito e prova |
| --- | --- |
| 1. K10.6, U cubico su griglia densa | **Corretto.** Su U cubico e V lineare con livelli Y condivisi, la prova riusa le derivate Bernstein univariate. Due campate U per 513 V danno 1.026 celle per appoggio. Passano entrambi gli ordini entro 2 × 10⁻⁸ mm, con una lamina valida dal comando completo. L’immagine spostata oltre tolleranza viene respinta. |
| 2. K10.6, appoggi cubici inclinati e sovrapposti | **Corretto.** La verifica dai poli della quota affine ora copre anche la sovrapposizione di carte cubiche con pesi non fattorizzabili. Entrambi gli ordini passano con Z=X/32+Y/16. Una quota diversa nella sovrapposizione impedisce la certificazione. |
| 3. K10.6, piega in una campata cubica lontana | **Verificato.** Un polo di U nella penultima riga V inverte la derivata X fuori dall’impronta del Wrap. La scansione globale continua a impedire la certificazione. |
| 4. K10.6, V quadratico | **Superato nel passo successivo.** Il confronto iniziale passava a 34 celle e restituiva `Unsupported` a 514. [Correzione e limiti](#k106-carte-quadratiche-e-cubiche-in-v-e-misura-con-nodi-ripetuti). |
| 5. K10.4, ingressi non validi dell’inversione | **Corretto.** Un budget infinito consentiva un risultato distante 100 mm dalla superficie. Punto, stima, tolleranza e scala sono ora controllati prima della valutazione. Restano ammessi tolleranza e scala zero per una soluzione esatta. |
| 6. K10.4, cancellazione prima di Newton | **Corretto.** Con il token già annullato il vecchio percorso poteva invocare la superficie prima di fermarsi. La nuova verifica interrompe prima della prima valutazione e controlla il token anche durante le iterazioni e prima del risultato. |
| 7. K10.1, quadratura di un intervallo puntuale | **Corretto.** La versione scalare e quella vettoriale restituiscono zero senza invocare l’integrando, anche con un estremo finito al massimo double. |
| 8. K10.1, nodi duplicati e budget di quadratura | **Corretto.** I tratti di ampiezza zero non diluiscono più il budget. La prova con un ultimo intervallo indivisibile restituisce lo stesso valore e la stessa grandezza con o senza nodi duplicati. |
| 9. K10.1, nodi non finiti della partizione | **Corretto.** Tutti gli estremi vengono controllati prima di qualsiasi campionamento. Il caso di una partizione percorsa a ritroso conserva il segno atteso. |
| 10. K10.1, tolleranza della lunghezza puntuale | **Corretto.** NaN e le due infinità vengono rifiutati prima dell’integrazione e dell’accesso alla cache. La tolleranza finita legacy −1 conserva il comportamento precedente. |

[Wrap](../kernel/tests/test_mapping_global_validation.cpp) ·
[Inversione](../kernel/tests/test_invert_point_validation.cpp) ·
[Quadratura](../kernel/tests/test_quadrature_validation.cpp) ·
[Lunghezza](../kernel/tests/test_arc_length_validation.cpp).

La Release Linux è stata ricompilata e avviata offscreen. Passano dieci
suite mirate del kernel. Passano anche le sette regressioni con ASan,
UBSan e LeakSanitizer sui moduli e sul runner strumentati. La mappa è
aggiornata e verificata con 837 file, 12.530 relazioni e zero unità
con diagnostica.

Tre revisioni indipendenti hanno ricontrollato Wrap, inversione e
quadratura. Nel percorso di lunghezza d’arco e nella relativa cache,
i nodi ripetuti entrano ancora nel divisore del budget, anche se i
tratti nulli vengono saltati. Il rilievo viene dalla lettura del codice
ed è stato poi riprodotto e corretto con due curve di prova.
[Lunghezza diretta](../kernel/fk_curve_algo.cpp) ·
[Cache](../kernel/fk_curve_length_cache.h).

### K10.6, carte quadratiche e cubiche in V e misura con nodi ripetuti

Sulla versione precedente, gli appoggi razionali U3/V2 con 2 × 257 celle danno una prova inconcludente su due carte piane e inclinate. Il comando pubblico riesce già a costruire la lamina nel riproduttore. Sulla curva a velocità esponenziale i nodi ripetuti cambiano il numero di valutazioni e impediscono il riuso dei due intervalli in cache.

La correzione verifica cella per cella le due derivate della superficie razionale e il determinante della proiezione. Con Y costante lungo ciascuno dei due bordi in V e derivata Y positiva, ogni colonna incontra una sola volta un dato livello Y. Su quel livello il determinante positivo garantisce che X cresca lungo U. Il kernel usa prima intervalli sulle derivate omogenee centrate nella cella, poi i coefficienti Bernstein. La verifica completa conserva il limite di 256 celle. La scansione meno costosa ha un proprio budget e addebita di più le celle cubiche.

Su due appoggi U3/V2, poi U3/V3, di 2 × 257 celle ciascuno, la prova passa nei due ordini con errore massimo certificato entro 2 × 10⁻⁸ mm. Il comando pubblico restituisce una lamina valida a una faccia per ciascun grado. Passa anche la variazione di un polo interno di Y. Una piega con determinante negativo lontano dalla sorgente impedisce la certificazione. Un'immagine traslata di quattro volte il budget viene respinta. La sovrapposizione U3/V2 inclinata con Z=X/32+Y/16 passa nei due ordini e la quota incompatibile viene respinta. Alla prima verifica la variazione di un polo del bordo esterno in Y restava inconcludente. [Correzione sul bordo a 514 celle](#k106-wrap-con-bordi-esterni-a-y-variabile).

Lunghezza d’arco e cache del Loft condividono ora la validazione dei nodi e la ripartizione del budget sui soli intervalli di ampiezza positiva. La regressione esponenziale controlla l’oracolo analitico, il risultato bit per bit, il numero di valutazioni e il riuso dei due integrali. Una seconda curva con ultimo intervallo indivisibile veniva respinta per una duplicazione del nodo. Ora misura 3 con la tolleranza ammessa e rifiuta ancora la richiesta più stretta. Entrambe le riproduzioni usano il contratto virtuale delle curve. La lettura dei tipi nativi non ha individuato un documento CAD valido che produca lo stesso difetto.

Passano sette suite Release del kernel, comprese Loft, quadratura, lunghezza e le verifiche locali e globali del Wrap. Le tre regressioni sono passate anche con ASan, UBSan e LeakSanitizer sui moduli modificati e sul runner. La Release Linux è stata ricollegata e avviata offscreen. Mappa verificata su 837 file e 12.531 relazioni, senza diagnostica.

### K10.6, Wrap con bordi esterni a Y variabile

Sulla versione precedente la regressione con due campate in U e 257 in V resta inconcludente per V quadratico e cubico nei due ordini delle facce. La prova più economica era riservata ai bordi a Y costante e il percorso generale esauriva il limite di 256 celle.

A quota Y fissata, il certificatore segue il livello nella colonna parametrica. Dove il livello esce dalla colonna, prosegue lungo il bordo esterno. Nel primo tratto dimostra che X cresce dal determinante della proiezione e dalla derivata di Y rispetto a V. Nel secondo verifica la crescita di X sul bordo interessato. Per la verifica più stretta usa solo la riga dei coefficienti Bernstein che descrive quel bordo. Restano il budget della scansione e il limite di 256 verifiche complete.

La regressione copre U3/V2 e U3/V3, entrambe da 514 celle per appoggio, nei due ordini di selezione. L’errore massimo certificato rientra in 2 × 10⁻⁸ mm e il comando pubblico produce una lamina valida a una faccia. Un’immagine spostata di quattro volte la tolleranza viene respinta. Anche con forte inclinazione trasversale, dove il criterio precedente sulla parte simmetrica del Jacobiano è inconcludente, passa la prova di regolarità. Una piega fuori dalla finestra impedisce la certificazione. Con la sorgente dentro il rettangolo d’ingombro ma parzialmente oltre il bordo effettivo, il comando pubblico rifiuta il Wrap per mancato contatto.

Una prova interna verifica anche una carta con due punti coincidenti e determinante strettamente positivo. Le coordinate, a meno di un fattore di scala 3, sono X=u−2u³+3ut e Y=1−u²+t, con t=2v/(1+v). A u=±3/4 e t=1/24 i due punti coincidono. La prova rifiuta la carta e accetta il controllo iniettivo con X proporzionale a u, a parità di Y e pesi.

Passano le quattro suite Release di Wrap, UV, sorgenti non piane e validazione globale. La regressione passa sul modulo e sul runner strumentati con ASan, UBSan e LeakSanitizer. La Release Linux è stata ricompilata e avviata offscreen. Verificati descrizione e collegamenti della mappa aggiornata. Il prossimo limite distinto per K10.6 riguarda la certificazione del residuo su appoggi non affini rifilati. La richiesta di dominio rettangolare completo esclude anche un foro lontano dalla finestra. Nella prova su due appoggi, la carta integra riceve il certificato. Con un foro centrato a X=1,65402 mm oltre la finestra sorgente [−1,1] mm il Wrap produce una lamina valida e riporta una deviazione di 5,39 × 10⁻¹⁰ mm, mentre la prova continua del residuo restituisce Unsupported. Spostando il foro a X=0,5625 mm il Wrap rifiuta la costruzione e localizza il contatto mancante. La verifica successiva del foro lontano è riportata qui sotto.

### Dieci verifiche su fori nel Wrap, curve proiettate e quadratura

Prove sulla versione precedente: il certificatore restituiva Unsupported con un foro esterno all’area sorgente. La catena di schizzo restituiva giunzioni inesistenti in un intervallo esteso. Nella quadratura vettoriale, una variazione quartica locale di integrale esatto 1/60 produceva circa 0,002327 sia nella componente che comandava la suddivisione sia in una seconda componente controllata.

| Punto | Esito della revisione |
| --- | --- |
| 1 | Su un appoggio B-spline razionale a proiezione non affine, il residuo del Wrap si può certificare anche con un foro rettangolare UV esterno all’impronta. Si limita la proiezione dell’intera regione forata con i coefficienti omogenei. I lati possono essere segmenti nativi o B-spline non razionali rettilinee di grado uno a campata singola. In entrambe le rappresentazioni, per il foro centrato a X=1,65402 mm, la prova diretta sul piano restituisce lo stesso limite superiore di 2,54 × 10⁻¹⁴ mm. |
| 2 | Più fori possono essere esclusi lungo assi diversi. La regressione combina tre fori, uno dei quali dista circa 0,00176 mm dal bordo della sorgente. |
| 3 | La ricerca delle campate incidenti al foro comprende entrambi i lati dei nodi estremi. La prova supera il caso da 16.385 campate senza aumentare il budget. |
| 4 | Un foro tangente all’impronta lascia inconcludente il certificatore. Quando manca materiale all’interno, il comando rifiuta il Wrap e conserva i valori in uscita precedenti all’errore. |
| 5 | Su due appoggi scambiati d’ordine, una superficie traslata di quattro volte la tolleranza della verifica viene respinta. Il Wrap valido produce una lamina con genealogia corretta. |
| 6 | Una catena proiettata restituisce solo le giunzioni vere. Il lavoro resta limitato al numero di tratti anche per richieste oltre il dominio e intervalli in cui sommare uno non cambia più il parametro. |
| 7 | L’indice del tratto viene limitato prima della conversione intera. I parametri non finiti vengono respinti e l’estrapolazione continua sul tratto terminale. |
| 8 | La valutazione dei tratti diretti e inversi e l’intersezione con un piano usano gli estremi originali esatti. Una regressione verifica le derivate unilaterali in corrispondenza di una giunzione. |
| 9 | La quadratura riconsidera anche una componente inizialmente accettata quando un’altra richiede di suddividere l’intervallo. Recupera l’integrale 1/60 nella prova a due componenti. |
| 10 | Quando il primo intervallo mostra solo rumore ma una metà rivela una variazione reale nella stessa componente, la quadratura continua a suddividere. Il criterio di arresto sul rumore richiede errori compatibili anche dopo la suddivisione. |

Il nuovo certificato richiede il contorno esterno rettangolare coincidente col dominio nativo, fori rettangolari interni con lati isoparametrici e separazione stretta dimostrabile nelle coordinate proiettate. Rimangono aperti i fori con lati obliqui o spline curve e quelli geometricamente esterni per cui gli intervalli proiettati non dimostrano la separazione.

La Release Linux ricompilata si avvia fuori schermo. Superate le 11 suite mirate di Wrap, proiezione, Loft, isolinee, lunghezza e quadratura, più 11 prove di massa, una di area e una di arresto sul rumore. I moduli modificati e i relativi test sono stati eseguiti anche con ASan e UBSan, inclusi il controllo delle conversioni in intero e il rilevamento delle perdite. Superati due casi sul Wrap, uno sulla quadratura e tutti i 22 gruppi di proiezione. Verificati la mappa architetturale rigenerata, le descrizioni e i collegamenti tra le funzioni modificate.

### K10.6 — Fori obliqui e curvi a contatto con l’impronta

Nel kernel di partenza il Wrap produceva una lamina sui casi validi, ma la prova continua restituiva `Unsupported` anche con il foro interamente esterno. Riprodotto con due facce, una delle quali a proiezione non affine, usando un triangolo, un rombo e una parabola. La sola esclusione degli inviluppi chiusi non distingueva il contatto esatto dallo sconfinamento. Il caso razionale con la stessa parabola riparametrizzata ha mostrato anche il limite di una suddivisione a metà del parametro.

| Punto | Esito sul kernel |
| --- | --- |
| 1 | Nel triangolo con un segmento UV obliquo nativo si usano gli estremi dimostrati della retta. Il foro esterno lascia invariato il residuo ammissibile del Wrap. |
| 2 | Per i poligoni con lati Bézier lineari si controllano chiusura, verso e separazione tra i lati. Il rombo è stato provato nei due ordini degli appoggi. |
| 3 | Per un arco Bézier polinomiale l’inviluppo usa anche la suddivisione della curva. La parabola distante 1/256 mm dall’impronta viene certificata anche se il suo polo centrale entra nella zona sorgente. |
| 4 | I pesi positivi entrano nell’inviluppo dei lati razionali. La stessa parabola riparametrizzata con pesi 1, 2, 4 conserva la geometria e riceve lo stesso esito. |
| 5 | Sul foro rettangolare il contatto lungo un lato intero lascia disponibile il bordo. L’identità locale della coordinata consente di verificarlo anche all’interno di una campata razionale. |
| 6 | Sul rombo il solo vertice inferiore tocca l’impronta. Il certificatore accetta il contatto puntuale dopo aver escluso l’intero interno del foro. |
| 7 | Sulla parabola il contatto avviene in mezzo all’arco. È certificato sia per il parametro polinomiale 1/2 sia per il parametro razionale 1/3 della stessa geometria. |
| 8 | Uno sconfinamento di 1/512 mm dei bordi rettilinei o parabolici lascia la prova continua inconcludente. Il comando pubblico rifiuta i casi verificati e conserva la genealogia e la deviazione in uscita precedenti all’errore. |
| 9 | Sul supporto a 16.385 campate il contatto esatto su un nodo passa; spostare il foro di un solo valore rappresentabile verso l’interno lascia il certificatore inconcludente. Budget di calcolo invariato. |
| 10 | Nei due ordini degli appoggi il Wrap valido restituisce una lamina con genealogia coerente. Il certificatore respinge la superficie traslata di quattro volte il budget di errore. Le verifiche dei fori e il ritaglio delle campate riusano lo stesso inviluppo proiettato della sorgente. |

La prova riguarda contorni semplici con almeno tre lati rettilinei o Bézier a campata singola. Richiede una coordinata monotona per lato, chiusura e verso dimostrabili e, sul supporto non affine, la separazione dell’interno del foro lungo X o Y in ciascuna campata attraversata. I contatti sono decisi sulle parti aperte delle campate e sui nodi interni senza allargare la tolleranza. Il certificato del residuo e la verifica pubblica di copertura restano distinti.

Resta riprodotto un foro triangolare oltre l’angolo della sorgente. Tutto il triangolo soddisfa X+Y ≥ 2,25 mm, mentre l’impronta quadrata soddisfa X+Y ≤ 2 mm. I rettangoli che li contengono si sovrappongono in entrambe le coordinate. Il Wrap pubblico produce una lamina valida in entrambi gli ordini degli appoggi. In entrambi la prova continua è ancora inconcludente. Restano fuori anche i contorni generici multicampata privi di una scomposizione certificata.

Verifica integrata Linux: sei suite Release su Wrap, carte UV, supporti, diagonali, sorgenti non piane e validazione globale. Le tre regressioni sui fori passano anche col certificatore e i test strumentati con ASan, UBSan e controllo perdite. Release collegata e avviata fuori schermo. Verificata la mappa rigenerata delle chiamate e delle dipendenze.

### K10.6 — Separazione obliqua dei fori agli angoli dell’impronta

Caso iniziale riprodotto su due appoggi, con una carta a proiezione non affine. Su tutto il triangolo vale X+Y ≥ 2,25 mm. La sorgente soddisfa X+Y ≤ 2 mm e gli intervalli delle due coordinate si sovrappongono. Il Wrap produceva già la lamina, mentre la prova del residuo restava inconcludente. Le nuove regressioni sulla libreria di partenza riproducono il limite in entrambi gli ordini.

| Punto | Esito |
| --- | --- |
| 1 | Il triangolo originale ottiene il certificato lungo X+Y. La prova racchiude l’intera regione del foro e valuta le celle rimanenti del supporto. |
| 2 | Un triangolo presso l’angolo opposto richiede una pendenza diversa da 45°. Le normali delle corde forniscono direzioni candidate e il segno viene verificato con limiti omogenei di Bernstein. |
| 3 | La riparametrizzazione razionale dei lati del primo triangolo conserva l’esito. Il test usa curve UV e bordi 3D con la stessa trasformazione. |
| 4 | Un lato obliquo Bézier curvo e interamente esterno conserva il contatto a disposizione della sorgente. |
| 5 | A parità di vertici, spostando un polo del lato curvo si sottrae materiale. Il comando rifiuta il Wrap e conserva le uscite precedenti. |
| 6 | Traslando il triangolo diritto di −3/8 sui due assi, il punto UV (13/16, 13/16) cade dentro il foro e l’impronta. La prova resta inconcludente e il comando segnala il contatto mancante. |
| 7 | Il solo vertice in X=511/512 mm, Y=1 mm tocca l’angolo sorgente. Per la proiezione Bézier separabile e concava, il minimo sui poli del contorno dimostra la separazione stretta dell’interno aperto. |
| 8 | Lo stesso contatto passa anche con lati razionali di grado uno. Le operazioni esatte sui valori rappresentabili mantengono l’uguaglianza al vertice senza introdurre tolleranza. |
| 9 | Estendendo l’impronta verso il foro di un passo rappresentabile a partire dal vertice, la prova ritorna inconcludente. Questo caso riguarda il certificatore continuo, con uno spostamento inferiore alla tolleranza del comando pubblico. |
| 10 | Con gli appoggi invertiti i casi validi conservano genealogia e topologia della lamina. Il certificato respinge anche il risultato traslato di quattro volte il budget. |

La prova usa le proiezioni cartesiane esistenti e aggiunge separatori diagonali e normali alle corde. Le suddivisioni chiuse conservano i bordi interni e usano al massimo 256 celle per foro entro il budget comune. Il controllo a margine zero richiede la concavità di una proiezione Bézier polinomiale separabile e resta inconcludente quando tale proprietà o il segno ai poli non sono dimostrati. Restano aperti in particolare contatti obliqui su appoggi razionali generici e contorni con separazione mascherata dagli inviluppi convessi.

Un secondo riproduttore verifica il triangolo esterno anche su un supporto con pesi variabili 1, 1, 2. L’appoggio razionale passa con margine positivo e la traslazione che porta il triangolo dentro l’impronta resta inconcludente. Il contatto obliquo a margine zero resta aperto e ha un riproduttore distinto. Con t=U/2, X=(t+3t²)/(1+t²), Y=V, il triangolo UV con vertici (1, 1), (11/8, 3/4), (3/4, 3/2) tocca l’angolo in (1, 1). L’identità X−1=(U−1)(1+t)/(1+t²) e il rapporto fra 1 e 5/4 dimostrano che tutto l’interno ha X+Y>2. Il comando pubblico crea la lamina nei due ordini e la prova continua restituisce `Unsupported`.

Linux Release ricompilata e avviata fuori schermo. Passano sei suite mirate del kernel, la regressione obliqua e le tre prove precedenti sui fori con ASan, UBSan e controllo perdite. Le prove sui pesi variabili sono state eseguite separatamente contro la stessa libreria Release. La mappa architetturale rigenerata conferma i collegamenti del certificatore, dei separatori e del test.

### K10.6 — Contatto obliquo razionale e fori con lati multicampata

Il triangolo con vertice UV (1, 1) del checkpoint precedente ora ottiene la prova continua. Per ciascuna direzione diagonale candidata il kernel costruisce il numeratore omogeneo della distanza con segno dall’angolo dell’impronta. Controlla il valore al vertice e limita entrambe le derivate su un rettangolo che contiene tutti i poli del contorno. Il segno della derivata lungo ogni direzione uscente dimostra la separazione su tutto l’interno. Sul riproduttore iniziale due limiti inferiori calcolati indipendentemente con frazioni esatte sono 67/1024 e 1/64.

Per le curve di rifilo con nodi interni il controllo percorre le campate nell’ordine della fin. Un nodo di molteplicità piena espone direttamente i poli Bézier. Per un nodo quadratico semplice si ricostruiscono il punto condiviso e il peso con operazioni controllate in coordinate omogenee. Ogni pezzo entra nelle verifiche di chiusura, verso e separazione del contorno. Tolleranze e budget comuni del kernel sono invariati.

| Caso | Geometria e prova | Esito osservato |
| --- | --- | --- |
| 1 | Triangolo su supporto razionale con pesi 1, 1, 2 e contatto esatto all’angolo | Lamina e residuo certificato |
| 2 | Stesso triangolo spostato verso l’esterno di 1/64 mm in V | Lamina e residuo certificato |
| 3 | Stesso triangolo spostato verso l’interno di 1/64 mm | Punto interno mancante, comando rifiutato |
| 4 | Tutti i pesi del supporto moltiplicati per otto | Contatto esatto certificato |
| 5 | Lato uscente dal vertice incurvato verso l’esterno | Contatto esatto certificato |
| 6 | Il foro attraversa due campate del supporto e il vertice tocca il nodo V=1 | Contatto esatto certificato |
| 7 | Nodo V=1/2 e contatto all’interno della campata, al parametro locale 1/3 | Contatto esatto certificato tramite l’identità Y=V della riga |
| 8 | Carta razionale obliqua con tutti i vertici su o oltre X+Y=2, ma un punto interno al foro proietta in (0,990172; 0,926943) mm | Il supporto pieno passa, il comando con il foro viene rifiutato |
| 9 | Rombo con lati lineari divisi in due campate e vertice sul bordo | Contatto puntuale certificato |
| 10 | Parabola con nodo doppio, separazione 1/256 mm | Residuo certificato |
| 11 | Stessa parabola con minimo esattamente sul bordo | Contatto al nodo certificato |
| 12 | Stessa parabola con sconfinamento di 1/512 mm | Comando rifiutato |
| 13 | Parabola riparametrizzata con pesi variabili, nodo doppio, margine di 1/256 mm | Residuo certificato |
| 14 | Stesso tipo di rifilo razionale con il foro dentro l’impronta | Comando rifiutato |
| 15 | Parabola con nodo semplice e margine di 1/256 mm | Giunzione ricostruita, residuo certificato |
| 16 | Stesso nodo semplice sul minimo a contatto | Contatto certificato |
| 17 | Stesso nodo semplice sul minimo sconfinante di 1/512 mm | Comando rifiutato |
| 18 | Nodo semplice razionale con ascissa esatta 13/24 nella geometria di riferimento | Il comando crea la lamina. La prova continua resta inconcludente quando la ricostruzione richiede arrotondamenti |
| 19 | Variante razionale più larga, nodo semplice con ascissa 9/16, foro esterno | Giunzione omogenea ricostruita, residuo certificato |
| 20 | Stessa variante più larga, foro interno | Comando rifiutato |

Le 20 configurazioni vengono provate anche invertendo gli appoggi. Nei casi di sconfinamento si controllano lo storico e il valore di deviazione lasciati al chiamante. Per i cinque contatti razionali esatti, estendere l’impronta di un solo valore rappresentabile lascia la prova inconcludente. Un’immagine spostata di quattro volte il budget viene respinta nei casi certificati. Sul kernel precedente, a parità di regressioni, i controlli falliti erano 20 per i contatti razionali e 28 per i lati multicampata.

Rimangono aperti la giunzione razionale con arrotondamenti del caso 18, i rifili di grado superiore con nodi di molteplicità parziale e i contatti obliqui su appoggi razionali con più campate in U o con più campate non lineari in V. La prova per derivate richiede ancora un semipiano separatore dimostrabile sull’inviluppo completo dei poli. Nel calcolo della concavità, per gradi superiori al quadratico la verifica ora limita ogni polo all’intervallo sul quale è stato provato il segno della derivata seconda. Il percorso pubblico polinomiale di questo comando arriva già al grado due.

Verifica integrata su Linux Release. Passano le sei suite su Wrap, validazione globale, carte UV, supporti, diagonali e sorgenti non piane. L’eseguibile dell’applicazione è stato ricollegato. I cinque test sui fori e quello sulla separazione diagonale passano anche con il certificatore e le regressioni strumentati con AddressSanitizer, UndefinedBehaviorSanitizer e controllo perdite. La mappa rigenerata comprende i collegamenti del certificatore e delle regressioni.

Il prossimo caso sulle campate del supporto ha un riproduttore. Inserendo nel supporto originario il nodo semplice U=1, i poli X diventano [0, 1/4, 3/2, 2] e i pesi [1, 1, 3/2, 2]. La carta razionale è la stessa. Su questa rappresentazione il comando crea la lamina nei due ordini e il residuo continua a restituire `Unsupported`.

### K10.6 — Contatto obliquo attraverso i nodi del supporto e giunzioni di rifilo arrotondate

Nel Wrap multifaccia l’inserimento del nodo semplice U=1 ora conserva il certificato della stessa carta razionale. La verifica valuta in coordinate omogenee il segno della separazione nel punto di contatto, poi racchiude le derivate su ciascuna campata attiva in U e V. Quando una sola stima sulle derivate è troppo larga, si suddividono le celle. Lungo i segmenti dal contatto all’inviluppo del foro, ogni cella deve avere separazione strettamente positiva oppure crescita dimostrata nella direzione del segmento. La continuità fra campate permette di concludere anche per il contatto all’interno della campata che termina a U=1,25. La suddivisione aggiuntiva dispone di al massimo 128 delle 256 celle già previste per il foro.

Per il caso 18 soprastante il nuovo percorso usa i poli e i pesi della spline memorizzata. Ogni campata contribuisce un inviluppo in coordinate omogenee. La monotonia stretta lungo un asse comune dimostra la semplicità del lato. Si possono così trattare nodi di molteplicità parziale anche quando, nella geometria di riferimento, l’ascissa della giunzione è 13/24. Nel confronto fra due lati adiacenti multicampata si controllano anche i poli intermedi per escludere un tratto iniziale coincidente.

| Casi | Geometria | Esito nei due ordini degli appoggi |
| --- | --- | --- |
| 1–3 | Nodo U semplice al vertice del foro, contatto e traslazioni di ±1/64 mm in V | Contatto e foro esterno certificati, sconfinamento respinto dal Wrap |
| 4–6 | Nodo U doppio, anche con nodo in V, lato curvo e pesi moltiplicati per otto | Due contatti certificati, sconfinamento respinto |
| 7–9 | Nodo U=1,25 attraversato dal foro, contatto a U=1 all’interno della prima campata, lati con pendenze −2/3 e −2 | Contatto e foro esterno certificati, sconfinamento respinto |
| 10–12 | Nodo U semplice e campate quadratiche in V con nodo a 0,5 o 1, anche con lato curvo e pesi riscalati | Due contatti certificati, sconfinamento respinto |
| 13–14 | Rifilo quadratico razionale con nodo semplice, caso 18 e variante sconfinante di 1/512 mm | Foro esterno certificato, sconfinamento respinto |
| 15–16 | Rifilo cubico polinomiale, margine di 1/256 mm, nodo semplice o doppio | Entrambi certificati |
| 17–18 | Rifilo cubico razionale, nodo semplice e margine di 1/256 mm, oppure nodo doppio e sconfinamento di 1/512 mm | Foro esterno certificato, sconfinamento respinto |
| 19–20 | Due lati cubici si separano al vertice oppure condividono tutta la prima campata | Lamina certificata nel primo caso. Sul contorno non semplice il certificatore diretto restituisce `Unsupported` |

Totale di 13 certificati, sei intrusioni con un punto interno mancante rifiutate dal comando e un contorno non semplice escluso dalla prova diretta. Nei sei contatti esatti sui supporti razionali si è allargata l’impronta di un solo valore rappresentabile in X e la verifica ha restituito `Unsupported`.

La prima integrazione è passata sulle sei suite Linux di Wrap e delle carte. Sono passati undici test con il certificatore e le regressioni strumentati per memoria, comportamento indefinito e perdite. Un confronto indipendente con la base di Cox–de Boor calcolata in frazioni esatte ha verificato 1.200 intervalli di valutazione, con gradi da uno a quattro, nodi ripetuti e scale da 10⁻⁸⁰ a 10⁸⁰.

### Interfaccia — Ripetizione variabile, cartiglio ed esportazione multifoglio

- **Ripetizione del corpo intero.** Una serie di un’estrusione unita con distanza variabile presentava «Istanza 1: Schizzo sorgente mancante» già nel pannello. Il calcolo sullo storico completo riusciva. Il job ora acquisisce le definizioni e le geometrie precedenti necessarie alla rigenerazione delle istanze, senza le tassellazioni. Sul riproduttore, anteprima e conferma danno quattro corpi per 1.126,73 mm³ complessivi. Prima di OK lo storico conserva i due elementi iniziali. Un calcolo già in corso può trattenere i B-rep condivisi del prefisso fino al punto di cancellazione. [Anteprima](../forgeCad2026_viewport_preview.cpp)
- **Editor del cartiglio.** Portare un elemento fuori foglio genera l’errore usato nella prova. Il messaggio visibile ora segue il cambio di tema e torna al colore normale dopo la correzione della posizione. Sulle palette chiara e scura della prova il rapporto di contrasto misurato è rispettivamente 6,45:1 e 7,83:1. Verificato sia in Fusion offscreen sia in una sessione Wayland isolata. [Editor](../cad_drawing_template_editor.cpp)
- **PDF multifoglio.** L’esportazione prepara, rende e rilascia la scena stampabile pagina per pagina. Anche l’editor temporaneo delle pagine inattive viene rilasciato prima della successiva. Il titolo del documento resta quello del primo foglio. Orientamento e dimensioni seguono ciascuna pagina. Una prova con errore alla terza pagina, dopo il rendering delle prime due, conserva il PDF precedente byte per byte e gli avvisi del chiamante. [Contenitore](../cad_drawing_window.cpp) · [Esportazione](../cad_drawing_editor.cpp)
- **Durata dei viewport.** In 48 cicli nello stesso processo i due documenti hanno rilasciato i riferimenti ai corpi, l’annullamento ha liberato gli input dell’anteprima e la cache VBO è tornata a zero. Su Wayland isolato il renderer ha identificato la Quadro RTX 3000. Negli otto campioni del PID grafico la VRAM è passata da 50 MiB con il contesto vivo a 1 MiB dopo la distruzione dei due viewport.
- **RAM ancora da spiegare.** Su 192 cicli, dal quarto all’ultimo, la somma di RSS da `/proc/self/smaps` è aumentata di 7.488 KiB nel percorso CAD e di 212 KiB con due widget OpenGL Qt vuoti sullo stesso renderer. Nel CAD 5.620 KiB della differenza sono nella mappatura `/dev/nvidiactl` e 1.648 KiB nell’heap. La lettura separata da `/proc/self/status` ha registrato +13.104 KiB nel CAD e +148 KiB nel controllo. In un’ulteriore esecuzione il rilascio delle pagine libere dell’allocatore ha restituito 988 KiB al ciclo finale. Il dato delimita il percorso da profilare, ma non attribuisce una perdita al kernel CAD o al driver.


### K10.6 — Tangenza dei rifili cubici con nodo interno

Dopo gli interventi sull’interfaccia, il confronto su quattro ulteriori varianti distingue un contatto esatto da una piccola intrusione prodotta dall’arrotondamento dei poli memorizzati. Per una coordinata razionale N/W, il kernel verifica per coefficienti se N′W−NW′ è il prodotto del peso W per una funzione affine. In quel caso si controllano gli estremi della campata e l’unico eventuale punto critico interno, mantenendo il parametro come rapporto di due valori esatti. Se il criterio algebrico è inconcludente resta disponibile il limite precedente.

Sono certificati il trim cubico polinomiale con nodo semplice o doppio e il cubico razionale con nodo semplice. Allargando l’impronta in V di un solo valore rappresentabile, tutti e tre perdono correttamente il certificato. Sul cubico razionale con nodo doppio il certificatore restituisce `Unsupported`. Valutando i poli effettivamente memorizzati con frazioni esatte si ottiene (N−W)(1/3)=0, ma (N−W)′(1/3)=3/2⁵³ e (N−W)(1/3−2⁻⁶⁰)<0. Il diverso esito corrisponde a un attraversamento del bordo. Restano aperti i rifili con estremi interni che la verifica sulle derivate e gli inviluppi di campata non riescono ancora a delimitare entro il budget. [Regressione delle 35 varianti](../kernel/tests/test_mapping_global_validation.cpp)

Le 15 suite di questa integrazione Linux Release passano sul checkout finale, sei per il kernel e nove per l’interfaccia. L’applicazione è ricompilata. Passano anche gli undici controlli strumentati sui fori e sulla separazione diagonale, inclusa la matrice con le quattro nuove varianti cubiche. Nella prova automatica di esportazione la versione precedente fallisce il vincolo di un solo editor temporaneo. La versione aggiornata lo soddisfa. Le tre pagine prodotte prima e dopo sono identiche pixel per pixel a 120 dpi, inclusa la terza con formato diverso. La mappa dei sorgenti è aggiornata e sono verificate le chiamate dei percorsi modificati.

### K10.6 — Fori cubici a contatto interno con il bordo dell’impronta

Il Wrap multifaccia verificava alcuni rifili cubici tramite fattorizzazione della derivata. Su un foro con tangenza interna a un terzo della campata, la costruzione pubblica riusciva ma il controllo continuo del residuo restava inconcludente. Il nuovo controllo prova il segno di N−bW sull’intera campata nativa, dove N/W è la coordinata del rifilo e b è un possibile limite. Esamina gli estremi e l’eventuale minimo interno della cubica. Quando un’operazione intermedia non è esatta o i limiti finali si sovrappongono, resta disponibile l’inviluppo precedente. La mappa del supporto deve comunque dimostrare la separazione fisica. [Certificatore](../kernel/fk_surface_mapping_bounds.cpp)

La matrice comprende dodici configurazioni in entrambi gli ordini degli appoggi. Sette contatti e due fori separati ricevono il certificato. Tre intrusioni restano escluse. Per i sette contatti, traslare l’impronta verso il foro di un ULP in entrambi gli ordini fa perdere il certificato. Sono compresi pesi variabili, nodi semplici e doppi e due casi sul bordo inferiore con senso del rifilo invertito. Nel caso razionale riflesso il punto di contatto è a quattro quinti della campata. Un confronto separato con un oracolo razionale di Sturm su 39.447 polinomi non ha rilevato attestazioni di segno errate. Restano aperti i rifili il cui estremo non si riesce a delimitare con la fattorizzazione, con un limite candidato provabile o con gli inviluppi disponibili entro il budget. [Regressione](../kernel/tests/test_mapping_global_validation.cpp)

### Interfaccia — Conferma dell’estrusione e memoria di visualizzazione

In modifica, un’estrusione «Fino alla faccia» da quota 6 a quota 4 mostrava l’anteprima giusta e confermava un solido alto 4 mm, ma conservava nella definizione la distanza precedente di 6 mm. Ora la conferma di un’estrusione a limite geometrico ricalcola anche i parametri e i riferimenti associativi. La prova verifica il limite del corpo, la distanza registrata e il nuovo nome di faccia risolto. Il costo è un ulteriore calcolo alla conferma di una modifica con limite geometrico. [Conferma](../forgeCad2026_viewport_document.cpp) · [Test del pannello](../tests/test_extrusion_next_body_gui.h)

Su Linux con Qt 6.12.1 e Wayland, le misure di memoria residente qui sotto sono differenze fra i cicli 4 e 192. Il confronto usa un compositore isolato. Con la Quadro RTX 3000 il percorso CAD completo aumenta di 6.040 KiB nella somma delle mappature residenti del processo, di cui 5.616 KiB in `/dev/nvidiactl`. Sostituendo il solo disegno con una cancellazione dello schermo, la crescita totale scende a 520 KiB, di cui 4 nella mappatura NVIDIA. Sugli assi isolati le sole linee producono +12 KiB nella mappatura NVIDIA, le sole punte triangolate +1.520 KiB. Una sonda Qt separata, con linee e triangoli senza documenti CAD, riproduce parte del fenomeno (+496 KiB). Anche riusando lo stesso viewport CAD, con ricarica del corpo e due ridisegni per ciclo, la mappatura può crescere (+12.784 KiB). Il diverso carico di quest’ultima prova impedisce un confronto diretto fra i due totali.

In una scena vuota senza antialias multisample e senza testo, la memoria residente cresce di 5.952 KiB con NVIDIA e di 28.848 KiB con Mesa llvmpipe. Con Mesa, l’aumento dei blocchi indicati come in uso da glibc è di circa 248 KiB. Le misure circoscrivono il problema al percorso grafico e mostrano un comportamento diverso dei due backend. Estendendo la prova NVIDIA a 1.024 cicli con un viewport vuoto, la mappatura passa da 6.276 KiB al ciclo 4 a 15.988 KiB al ciclo 384 e conserva questo valore fino alla fine. Negli ultimi 640 cicli la memoria residente complessiva cresce di 28 KiB. I blocchi segnalati in uso da glibc continuano a crescere di circa 5,9 kB per ciclo, nella stessa arena. Una seconda esecuzione con profilazione degli stack e allocatore tcmalloc registra 525.602 byte netti in più fra i cicli 4 e 1.024. Di questi, 282.588 sono attribuiti a NVIDIA e 243.006 a Qt. Due degli stack Qt provengono dalla cache dei glifi usata per disegnare le etichette del viewport. Gli stack che allocano direttamente nel CAD non hanno una crescita netta nella seconda prova. Il diverso allocatore ha cambiato l’entità del fenomeno. Resta aperta l’attribuzione dei circa 5,96 MB netti segnalati da glibc nella prima prova.

Nel disegno degli assi, i contesti OpenGL Core *forward compatible* di NVIDIA e Mesa annunciavano una larghezza massima maggiore di un pixel ma rifiutavano la richiesta di due pixel con `GL_INVALID_VALUE`. Gli steli ora usano il disegno nativo quando supportato, altrimenti il renderer espande i tre segmenti colorati in un’unica passata. Nelle quattro combinazioni di renderer e profilo, il confronto sul framebuffer conferma steli larghi due pixel. Nei due contesti che già li supportavano, le immagini prima e dopo sono identiche pixel per pixel. La sonda di 192 creazioni di viewport vuoti NVIDIA, con MSAA ed etichette attivi, dà la stessa crescita di 5.616 KiB in `/dev/nvidiactl` prima e dopo questa correzione grafica. [Renderer](../cad_overlay_renderer.cpp) · [Assi](../forgeCad2026_scene_renderer.cpp)

Il test generale del Guscio confrontava il corpo con un’anteprima già chiusa dalla pubblicazione. Ora cattura il B-rep ricevuto al termine del calcolo, verifica che sia quello confermato e controlla che il viewport abbia rilasciato l’anteprima. La prova mirata ha riprodotto il vecchio fallimento con e senza la correzione dell’estrusione. In entrambi i casi il B-rep pubblicato è quello atteso e il volume è 10,128 mm³. [Test del viewport](../tests/test_viewport.cpp)

La prova generale di tassellazione di Applicatore assumeva che la lettura del file restituisse già il B-rep finale. Il modello di prova in formato 50 contiene una cache versione 7, con hash della definizione valido, e lavorazioni di Ripetizione e Raccordo che richiedono la rigenerazione secondo le regole del lettore. Il test esegue ora l’apertura ordinaria. Su una copia identica al modello, le nove funzioni si rigenerano e la verifica conserva i controlli UV originali: 33 facce, zero facce non tassellate e 1.033 campioni interni validi. [Test del modello](../tests/test_viewport.cpp)

Le sei suite Linux di Wrap e delle carte sono passate. La suite globale è stata rieseguita dopo l’aggiunta dei due casi inferiori. Passano undici test sui fori e uno sulla separazione diagonale con il certificatore e il file delle regressioni strumentati per gli accessi alla memoria, il comportamento indefinito e le perdite.

### Raccordo congiunto del Flacone e calcolo delle curve UV

La prova generale del viewport arrivava al raccordo da 0,3 mm fra l’elica e il termine del filetto del Flacone. Sulla geometria fissa di *Differenza 19* il raccordo singolo, i bordi inferiore e superiore e la cucitura del collo riuscivano. Le due selezioni congiunte fallivano anche escludendo la modifica al Wrap. Il bordo E47 appartiene alla pezza triangolare che chiude il raccordo. Dal lato F32 coincide con il bordo della superficie. Su F31 la vecchia stima, basata su campioni, dichiarava 0,000114991 mm. Il massimo misurato sulla traccia è circa 0,000121 mm. Un punto del bordo supera la vecchia stima anche cercando la proiezione migliore su F31.

Il kernel conserva la traccia UV usata per costruire i due lati nuovi di questa pezza. Se manca una sola delle due curve sulla superficie, tenta la verifica continua su entrambe le facce. Controlla gli estremi del bordo e la somma delle tolleranze di bordo e fin prima di pubblicare il risultato. Il tentativo resta entro il minore fra due volte la stima precedente e il limite originario della costruzione, pari a 0,003 mm sul modello di prova. Il limite continuo pubblicato sul bordo è 0,000218 mm arrotondato. Una traccia volutamente incompatibile viene ancora respinta. Il recupero conserva i poli della pezza e riguarda i soli lati creati da questa chiusura. [Costruzione e verifica](../kernel/fk_blend_surface.cpp)

Entrambi i raccordi congiunti danno un solido con 35 facce e 50 bordi. La prova verifica la posizione dello spigolo, le due curve UV, lo scarto sul tratto critico e una triangolazione non vuota per tutte le 35 facce. Nelle prove comparative un raffinamento dei nodi sul lato difettoso migliorava l’aderenza locale, ma la variante che manteneva la precisione sugli altri lati richiedeva 49 × 49 poli contro 25 × 25. [Regressione del Flacone](../tests/test_viewport.cpp)

La validazione ha fatto emergere anche un errore indipendente in `fitPCurve`. Un limite esterno positivo infinito arrivava all’inversione numerica dei punti, che richiede una tolleranza finita, e impediva di ricostruire perfino curve esatte su un piano. In questo caso il fit ora usa la precisione numerica ordinaria e controlla che lo scarto finale misurato sia finito. Se la misura trabocca, il fit fallisce e conserva il valore di uscita del chiamante. Il confronto con il programma di test ricompilato passa da 9/10 a 10/10. [Fit](../kernel/fk_pcurve.cpp) · [Test numerico](../kernel/tests/test_pcurve_deviation_validation.cpp)

Sulla build Linux integrata sono passate tutte le 28 suite selezionate, 10 del CAD e 18 del kernel. In esecuzioni separate sono passati 28 casi con i moduli interessati strumentati per controllare memoria e comportamento indefinito. Sotto Wayland sono passate anche le verifiche degli assi con NVIDIA e Mesa e della conferma dell’estrusione in modifica. La mappa dei sorgenti è stata rigenerata e sono state controllate 19 chiamate nei punti modificati.

### K10.6 — Arrotondamento nel confronto finale dei rifili e conferma delle estrusioni

Nei fori cubici del Wrap multifaccia, due prodotti distinti possono arrotondarsi allo stesso valore proprio nel confronto che distingue un contatto interno da un attraversamento. Se gli intervalli finiti si sovrappongono, il kernel recupera le parti arrotondate dei prodotti con FMA e verifica il segno della loro differenza. Accetta lo zero esatto e un residuo positivo dimostrabile. Per quest’ultimo confronta la componente positiva con un limite superiore alla somma delle altre in valore assoluto. I limiti di lavoro e di tolleranza restano quelli della funzione. Quando la base o un coefficiente intermedio non sono rappresentabili esattamente il controllo può ancora restare inconcludente. [Calcolo dei limiti](../kernel/fk_surface_mapping_bounds.cpp)

La matrice passa da 12 a 19 configurazioni, ciascuna provata in entrambi gli ordini delle facce. Prima della correzione cinque nuovi contatti fallivano sia la verifica del risultato piano sia il controllo del risultato volutamente spostato. Passano anche un nuovo distacco e una nuova intrusione. In una seconda geometria la differenza tra i prodotti è positiva e vale circa 0,0011 unità dell’ultima cifra binaria del confronto. Abbassare di una unità il termine costante del polinomio, prima della scalatura, porta il foro dentro l’impronta. Il controllo distingue le due geometrie in entrambi gli ordini. Un confronto indipendente con frazioni e sequenze di Sturm su 49.264 polinomi non ha rilevato falsi certificati. In 347 casi il segno strettamente positivo è dimostrabile anche dove la sola uguaglianza era inconcludente. [Regressioni](../kernel/tests/test_mapping_global_validation.cpp)

Il pannello di estrusione dispone ora, assieme al B-rep pronto, della distanza risolta, del piano dello schizzo, dei corpi candidati al limite e dell’esito dei riferimenti. La chiave continua a identificare la richiesta originale. In creazione e modifica il risultato passa al documento solo se corrispondono richiesta, contesto e dati risolti. La conferma anticipata e la ricerca automatica dei corpi da unire conservano la costruzione ordinaria. Quando uno stadio soppresso condivide il corpo del predecessore, la provenienza registrata alla conferma coincide con quella di una rigenerazione sul documento completo. [Anteprima](../forgeCad2026_viewport_preview.cpp) · [Conferma](../forgeCad2026_viewport_document.cpp) · [Prova dal pannello](../tests/test_extrusion_next_body_gui.h)

### K10.6 — Coefficienti dei rifili e contatti quartici, 1 dicembre

Il certificatore ora prova il segno del numeratore omogeneo del rifilo rispetto al bordo dell’impronta anche quando i coefficienti intermedi o i rapporti fra nodi non sono rappresentabili in binary64. Quando il percorso cubico già disponibile non riesce a costruire i coefficienti esatti, si tenta una prova continua in base Bernstein con arrotondamento verso l’esterno e al massimo 16 inviluppi condivisi fra i due limiti. Se il segno resta incerto, de Boor costruisce i poli omogenei della campata usando lo stesso denominatore positivo per tutti i coefficienti. Le espansioni di double conservano i termini che si perderebbero in un singolo valore. La prova finale verifica il segno all’estremo interno per le cubiche e l’identità con un quadrato per i numeratori quartici. I polinomi rappresentati al quarto grado ma di grado effettivo inferiore riusano il criterio cubico. La prova tramite espansioni è addebitata al budget esistente e ha guardie per gli esponenti. [Rifili](../kernel/fk_surface_mapping_bounds.cpp) · [Predicati](../kernel/fk_predicates.cpp)

Sono state aggiunte 26 configurazioni geometriche, ciascuna provata nei due ordini delle facce. La matrice cubica sale a 30 casi, con 11 nuovi fra cui il nodo a 2 su un dominio da 0 a 3, coefficienti omogenei razionali non rappresentabili e tangenze riflesse. La matrice quartica copre 15 configurazioni con contatti interni, nodi semplici e multipli, pesi razionali, grado elevato, distacchi e intrusioni. Nei casi tangenti l’impronta più estesa di un solo incremento rappresentabile perde correttamente il certificato. Nei casi positivi si verifica anche che un risultato deliberatamente spostato fuori tolleranza venga respinto. Con frazioni esatte e sequenze di Sturm sono state confrontate 20.511 campate cubiche per ciascuna via di prova e 4.755 campate quartiche, comprese 471 tangenti di grado effettivo inferiore. Nessun falso certificato è emerso in questi confronti. [Regressioni](../kernel/tests/test_mapping_global_validation.cpp)

Restano aperte le tangenze quartiche con numeratore non riconducibile a un quadrato e senza un segno dimostrabile tramite gli inviluppi, le curve di grado superiore, le restrizioni che terminano all’interno di campate senza una prova del contorno e i casi che eccedono il budget. Il kernel conserva il suo esito inconcludente in questi casi.

Sulla versione precedente, con le stesse geometrie, falliscono 32 controlli della matrice cubica e 44 di quella quartica. La build Linux Release finale include l’applicazione. Passano tutte le otto suite CTest del kernel selezionate e 14 prove con i due moduli modificati strumentati per memoria, perdite e comportamento indefinito. La vista architetturale è aggiornata e comprende i collegamenti verificati tra inviluppi, estrazione omogenea e prova del segno.

### K10.6 — Dieci verifiche su tangenze, rifili parziali e contorni suddivisi

| Punto | Esito |
| --- | --- |
| 1. Quartica non quadrata con contatto interno | Il kernel propone una radice doppia con pseudo-resti e verifica esattamente il fattore al quadrato e il segno del cofattore quadratico su tutta la campata. Passano contatti interni a 1/3 e 1/2. |
| 2. Contatto simultaneo all’estremo e all’interno | Il cofattore della quartica si annulla all’estremo. Entrambi i contatti sono certificati dopo l’inserimento di un nodo. |
| 3. Quartica razionale riflessa con nodo | La prova vale sul numeratore omogeneo delle due campate. La riflessione inverte il lato dell’impronta senza cambiare il segno fisico del distacco. |
| 4. Contatto apparente che lascia un’intrusione | Il cofattore negativo fa perdere il certificato anche se la radice doppia resta esatta. Un controllo distinto sposta un solo polo di un incremento rappresentabile e distingue la penetrazione dal distacco di un ULP. |
| 5. Quintica con due contatti irrazionali | Il kernel verifica il quadrato di un fattore quadratico e il segno del cofattore affine. Passano polinomiale e razionale con nodo in entrambi gli ordini. Se il cofattore cambia segno, il certificato viene rifiutato. |
| 6. Due estremi del rifilo dentro una campata | Il kernel ricava i controlli Bézier dall’intervallo attivo, con identità omogenee esatte. Si accetta il tratto che lascia fuori entrambe le intrusioni e si rifiuta quello che ne conserva una. |
| 7. Rifilo parziale attraverso un nodo | Passano la restrizione attraverso un nodo semplice, la restrizione allineata al nodo e il caso con nodo di molteplicità piena e verso invertito. |
| 8. Estremi sulle curve razionali | La restrizione passa nei due versi quando coordinate e pesi locali sono rappresentabili. Se l’estremo cartesiano vale esattamente 11/12, resta inconcludente. |
| 9. Foro esteso su 16.385 campate | La prova riusa X=U stabilito per la carta. Salta le celle del foro sia al distacco sia al contatto sul bordo e non certifica l’intrusione di un ULP. |
| 10. Rettangoli con lati divisi | Il perimetro esterno, con o senza fori, accetta più spigoli collineari consecutivi. I fori usano la stessa verifica di quattro svolte, verso e chiusura esatta. Una fessura di un ULP nel perimetro resta esclusa. |

Le matrici aggiungono nove casi quartici, cinque quintici e nove restrizioni parziali. In baseline falliscono rispettivamente 16, 12 e 28 controlli. Nei riproduttori sui fori estesi e sui lati divisi la baseline fallisce otto controlli per ciascuna famiglia, compresi i perimetri esterni divisi con e senza fori. I casi positivi conservano anche il rifiuto dell’immagine di prova spostata fuori tolleranza. Il confronto indipendente con frazioni e sequenze di Sturm non ha trovato falsi certificati su 7.719 campate quartiche e 8.877 quintiche. [Predicati](../kernel/fk_predicates.cpp) · [Rifili degli appoggi](../kernel/fk_surface_mapping_bounds.cpp) · [Prove](../kernel/tests/test_mapping_global_validation.cpp)

La restrizione a estremi interni arriva al grado quattro e richiede coefficienti, pesi ed estremi verificabili esattamente, entro il budget. Restano aperti gli estremi non rappresentabili, le restrizioni di grado superiore, le quintiche senza un fattore quadratico al quadrato dimostrabile e i distacchi troppo piccoli per gli inviluppi disponibili quando manca un fattore esatto.

Sullo stesso insieme di prove la versione precedente fallisce 72 controlli. ForgeCAD Release Linux è stato ricompilato e supera le otto suite CTest selezionate. Il runner di mapping passa 236 test. I due moduli modificati, strumentati per controllare memoria, perdite e comportamento indefinito, superano 17 prove mirate. La mappa dei sorgenti è aggiornata e sono verificate le chiamate delle operazioni modificate.

### K10.6 — Rifili quintici con estremi interni

La restrizione esatta di una campata ora comprende il quinto grado. La ricostruzione delle ordinate Bézier omogenee usa il denominatore comune 10 e mantiene la verifica sui coefficienti effettivamente memorizzati. Nella verifica del fattore quadratico doppio, una guardia stimava il bit meno significativo come se tutte le mantisse avessero 53 cifre significative. Questo rifiutava alcune espansioni che avevano zeri finali, fra cui i resti delle quintiche ritagliate. Quando la stima scende sotto il limite, il predicato verifica se il termine è un multiplo intero dell’unità binaria richiesta. Il limite di esponente per i prodotti resta lo stesso. [Rifili](../kernel/fk_surface_mapping_bounds.cpp) · [Predicati](../kernel/fk_predicates.cpp)

Sei configurazioni, ciascuna provata nei due ordini delle facce, coprono due estremi interni, un nodo attraversato, pesi razionali, verso riflesso e una quintica il cui cofattore cambia segno fuori o dentro il tratto attivo. I cinque casi validi sono certificati e una geometria che conserva la parte intrusiva resta inconcludente. Su tutti i positivi si verifica anche il rifiuto dell’immagine spostata fuori tolleranza. Con la stessa regressione la baseline fallisce 20 controlli. Frazioni esatte verificano la rappresentabilità dei sei contorni locali, e una prova indipendente con sequenze di Sturm su 7.719 campate quartiche e 8.877 quintiche non ha rilevato falsi certificati. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Passano quattro suite su una build Linux isolata del kernel, inclusi 237 test nel runner di mapping, e 16 prove con i due moduli interessati strumentati per memoria, perdite e comportamento indefinito. Con CMake, viewport e generatore architetturale in lavorazione nell’altra chat, la verifica si è fermata al kernel isolato. Restano aperti gli estremi che richiedono coordinate non rappresentabili, i rifili parziali oltre il grado cinque e le quintiche senza un fattore dimostrabile dalle prove disponibili.

### K10.6 — Cinque tangenze e un’intrusione nei rifili di grado sei

Nel Wrap multifaccia la verifica del semipiano arriva al grado sei quando il residuo omogeneo è il quadrato esatto di una cubica. Il kernel ricava i coefficienti del possibile quadrato dalle quattro potenze più alte e verifica le tre identità rimanenti con espansioni esatte. Se il termine di grado sei si annulla, si applica la prova di grado inferiore. La conversione dalle ordinate di Bernstein usa un’unica ricorrenza per le differenze finite dal grado tre al sei. Anche le campate di grado sei ritagliate possono essere ristrette esattamente quando pesi e poli locali sono rappresentabili. [Predicati](../kernel/fk_predicates.cpp) · [Rifili](../kernel/fk_surface_mapping_bounds.cpp)

Sono certificati il trim polinomiale con tre contatti, il trim con due estremi interni e un nodo attraversato, il razionale con nodo semplice, il razionale riflesso e ritagliato, e la quintica memorizzata al grado sei. L’intrusione di un foro razionale viene respinta dal comando pubblico. Tutti i casi sono esercitati con entrambi gli ordini delle facce. Nei casi validi il certificatore respinge anche lo spostamento della sorgente di un’unità all’ultima cifra binaria verso il foro e classifica come fuori tolleranza l’immagine spostata in quota. La baseline fallisce 20 controlli. Frazioni esatte verificano fattorizzazioni e dati delle campate. Il confronto indipendente con sequenze di Sturm su 4.856 campate rileva 724 certificazioni e zero falsi positivi. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Passano quattro suite Linux del kernel isolato, inclusi 238 test nel runner di mapping, e 17 prove mirate con i due moduli strumentati per memoria, perdite e comportamento indefinito. Il lavoro concorrente sul rendering ha tenuto fuori da questa verifica l’applicazione e la rigenerazione della vista architetturale condivisa. Restano aperti i rifili con estremi che richiedono coordinate non rappresentabili, i residui sestici senza una fattorizzazione dimostrabile dai predicati disponibili e i gradi superiori.

### K10.6 — Rifili razionali con poli interni non rappresentabili

Nel Wrap multifaccia la costruzione esatta delle campate ritagliate poteva fermarsi alla divisione omogenea di un polo interno. Per questi rifili il kernel prova ora la continuità fra campate e una direzione strettamente monotona comune con intervalli esterni. Le scatole dei poli racchiudono la curva per le verifiche di separazione, mentre i due estremi del fin sono calcolati e verificati esattamente contro i lati vicini. La prova del semipiano usa il residuo omogeneo sulle sole porzioni di campata attive. Il percorso copre i gradi fino al sei e conserva il budget e i punti di cancellazione. [Rifili](../kernel/fk_surface_mapping_bounds.cpp) · [Predicato](../kernel/fk_predicates.cpp)

Sono certificati tre casi prima inconcludenti, nei due ordini delle facce: una campata razionale ritagliata, due campate con nodo interno dalla coordinata esatta 10373/10368 e le stesse campate invertite. Il foro realmente intrusivo viene respinto dal Wrap, e la prova esatta rifiuta l’intrusione di un’unità all’ultima cifra binaria. Il caso preesistente con un estremo esterno coincidente solo dopo arrotondamento resta inconcludente. La regressione precedente alla correzione fallisce 12 controlli. Confrontando 4.856 sottocampate con de Boor e sequenze di Sturm in frazioni esatte si ottengono 721 certificazioni senza falsi positivi. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Passano quattro suite Linux del kernel isolato, inclusi 239 test di mapping e 18 prove mirate con AddressSanitizer, LeakSanitizer e UndefinedBehaviorSanitizer. L’applicazione e la mappa architetturale condivisa restano fuori dalla verifica mentre prosegue il lavoro concorrente sul rendering. La prova sui rifili parziali resta da estendere alle giunzioni esterne che coincidono esattamente in coordinate razionali non rappresentabili in binary64, ai contorni privi di una direzione monotona comune e ai gradi superiori.

### K10.6 — Giunzioni esatte tra tratti contigui di una spline razionale

Un bordo del foro suddiviso in più fin poteva essere respinto quando il punto comune non era rappresentabile in binary64, anche se le fin erano restrizioni della stessa curva. Se la prova per singoli tratti si interrompe, il Wrap multifaccia può ora verificare insieme i tratti consecutivi della stessa spline continua. La prova richiede intervalli contigui nello stesso verso, SP-curve esatte e identità dei nodi e dei poli. I pesi di due copie possono differire per una scala comune dimostrata con prodotti esatti. Il raggruppamento riguarda soltanto la prova e funziona anche attraverso la fine del ciclo. [Rifili](../kernel/fk_surface_mapping_bounds.cpp)

La regressione copre sei configurazioni, ciascuna provata nei due ordini delle facce. Passano la curva condivisa, le copie con pesi triplicati e una catena invertita che attraversa la prima fin del ciclo. Restano respinti il salto di un’unità all’ultima cifra binaria nel parametro, il polo alterato e il foro intrusivo. Un calcolo in frazioni conferma la coordinata esatta 10373/10368 del primo giunto e dimostra che entrambi i controesempi numerici differiscono davvero al punto di giunzione. Il kernel precedente fallisce 12 controlli sulla stessa regressione. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Passano quattro suite Linux del kernel isolato, inclusi 240 test di mapping e 19 prove mirate con i sanitizzatori. La verifica dell’app e la rigenerazione della vista architetturale condivisa restano separate dal lavoro parallelo sul rendering. Restano aperte le giunzioni tra parametrizzazioni diverse e quelle con un estremo esterno coincidente solo in coordinate omogenee.

### K10.6 — Giunzioni tra parametrizzazioni affini

Il Wrap multifaccia riconosce ora le restrizioni contigue di una stessa spline quando i nodi sono riparametrizzati per traslazione, riscalatura o inversione del verso. La prova confronta con prodotti incrociati esatti tutti i nodi nella corrispondenza ancorata alla giunzione. Verifica anche l’identità dei poli, la proporzionalità dei pesi e la rappresentabilità esatta dell’intervallo ricondotto alla parametrizzazione iniziale. Il rapporto fra le larghezze dei domini può quindi essere non rappresentabile, come 1/3, se i prodotti e gli estremi necessari sono esatti. [Rifili](../kernel/fk_surface_mapping_bounds.cpp)

Sono stati verificati sei casi con entrambi gli ordini delle facce. Passano la scala tre con traslazione, la variante a parametro invertito e la catena mista attraverso l’inizio del ciclo. Restano esclusi un salto di un’unità all’ultima cifra binaria, un nodo cambiato della stessa quantità e il foro realmente intrusivo. Un calcolo in frazioni conferma l’identità delle parametrizzazioni al punto comune e la differenza dei due controesempi numerici. Il kernel precedente fallisce 12 controlli sulla stessa regressione. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Quattro dichiarazioni del modulo usavano variabili catturate da lambda dopo una scomposizione strutturata, sintassi standard dal C++20. Sono ora dichiarazioni compatibili con C++17. Clang con `-Werror=c++20-extensions` rilevava 14 errori prima della correzione e accetta entrambi i file finali. Con gli avvisi ordinari, Clang su Linux compila il sorgente precedente con 14 avvisi in C++17 e zero in C++20. Il sorgente corretto compila in C++17 senza avvisi nel modulo. Tre dichiarazioni sono attribuite a `c2f6257` e una a `fd11c13`. I due commit configurano C++17 anche su macOS e il workflow macOS usa la configurazione comune. La cronologia non indica la piattaforma di sviluppo e la verifica non include una compilazione AppleClang.

Passano quattro suite Linux del kernel isolato, inclusi 241 test di mapping e 20 verifiche mirate con i sanitizzatori. La verifica dell’app e la rigenerazione della vista architetturale condivisa restano separate dal lavoro parallelo sul rendering. Restano aperte le giunzioni tra curve con nodi inseriti, gradi diversi o corrispondenza non affine, oltre agli estremi esterni che richiedono una prova omogenea.

### K10.6 — Giunzioni con nodi aggiuntivi o grado diverso

Il Wrap multifaccia può unire due restrizioni della stessa curva anche se le loro spline hanno gradi o numeri di poli diversi. Dopo aver verificato la corrispondenza affine del parametro, suddivide il tratto da sostituire usando i nodi di entrambe le spline. Su ogni campata confronta le coordinate omogenee con le identità (X_A W_B = X_B W_A) e (Y_A W_B = Y_B W_A). I coefficienti sono ricavati dalle spline memorizzate, con calcoli esatti. La prova riguarda il tratto percorso e può trattare la seconda spline in verso inverso. La prova è limitata al grado sei e al budget esistente. [Rifili](../kernel/fk_surface_mapping_bounds.cpp)

Sono stati verificati dieci casi in entrambi gli ordini delle facce.

1. Inserimento di un nodo semplice.
2. Partizione con due nodi aggiuntivi.
3. Elevazione dal grado quattro al cinque con un denominatore razionale diverso.
4. Elevazione al grado sei insieme a una suddivisione in campate.
5. Suddivisione con traslazione e scala del parametro.
6. Suddivisione con inversione del parametro attraverso l’inizio del ciclo.
7. Polo alterato nella prima campata percorsa, con rifiuto.
8. Prima campata identica e polo alterato nella seconda, con rifiuto.
9. Polo alterato fuori dal tratto percorso, con certificazione.
10. Foro che invade l’impronta, con rifiuto anche dal comando Wrap.

Il sorgente precedente fallisce 28 controlli. La prova indipendente in frazioni conferma l’identità delle sei rappresentazioni su ogni intervallo comune, il giunto di ordinata esatta 188683/163840 e la distinzione tra modifiche attive e inattive. Passano quattro suite Linux del kernel isolato, inclusi 242 test di mapping e 21 verifiche con i sanitizzatori. Entrambi i file passano il controllo rigoroso C++17 con Clang. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Restano aperte le riparametrizzazioni non affini, le giunzioni con uguale grado e numero di poli che richiedono un confronto tra basi diverse, le celle che richiedono coefficienti non rappresentabili e gli estremi esterni da confrontare in coordinate omogenee. La verifica dell’app e la rigenerazione della vista architetturale condivisa restano separate dal lavoro parallelo sul rendering.

### K10.6 — Giunzioni fra spline con basi diverse a parità di grado e poli

Il Wrap multifaccia confronta ora anche spline con lo stesso grado e numero di poli quando nodi, pesi o poli memorizzati non dimostrano l’identità direttamente. La prova passa sui tratti attivi, separati dai nodi di entrambe le rappresentazioni. Se i coefficienti in potenze richiedono un’operazione arrotondata, il kernel elimina i denominatori durante de Boor e confronta i prodotti in forma di Bernstein con espansioni esatte. Il fattore omogeneo positivo è comune a tutti i coefficienti di ciascuna curva. Il verso della campata resta parte del confronto. La prova rimane limitata al grado sei, alle guardie di esponente e al budget esistente. [Predicato](../kernel/fk_predicates.cpp) · [Rifili](../kernel/fk_surface_mapping_bounds.cpp)

Sono stati verificati dieci casi con entrambi gli ordini delle facce.

1. Un nodo a metà del dominio contro un nodo a tre quarti.
2. Un nodo a un quarto contro un nodo a metà, con la rappresentazione opposta come riferimento.
3. Basi di grado sei con lo stesso numero di poli e nodi in posizioni diverse.
4. Due suddivisioni distinte con tre nodi nell’unione delle partizioni.
5. Basi diverse con traslazione e scala del parametro.
6. Basi diverse con parametro invertito attraverso l’inizio del ciclo.
7. Polo alterato nella prima campata attiva, con rifiuto.
8. Prima campata identica e polo alterato nella successiva, con rifiuto.
9. Polo alterato fuori dal tratto percorso, con certificazione.
10. Foro intrusivo, con rifiuto anche dal comando Wrap.

Il sorgente precedente fallisce 28 controlli. La prova indipendente con frazioni esatte confronta 1.631 campate. Le 928 coppie equivalenti sono certificate e le 703 coppie perturbate sono respinte. Passano quattro suite Linux del kernel isolato, inclusi 243 test di mapping e 22 verifiche con i sanitizzatori. Il controllo rigoroso C++17 con Clang passa sui file modificati. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Restano aperte le riparametrizzazioni non affini, le corrispondenze fra nodi che non si possono esprimere negli intervalli richiesti dal confronto e le giunzioni esterne da provare in coordinate omogenee. La verifica dell’app e la rigenerazione della vista architetturale condivisa restano separate dal lavoro parallelo sul rendering.

### K10.6 — Giunzioni rettilinee con parametro non affine

Il Wrap multifaccia riconosce sequenze di tratti rettilinei descritti da spline razionali con parametrizzazioni diverse. Quando il confronto delle curve parametrizzate non risolve il bordo, verifica i giunti con prodotti incrociati esatti fra coordinate omogenee. Per ciascuna campata attiva controlla anche la collinearità e l’ordine stretto dei controlli di Bernstein nella direzione del segmento. La prova può così usare la corda fra gli estremi rappresentabili, senza modificare le fin o la topologia del modello. Il percorso copre spline fino al grado sei e usa il budget del certificatore. [Predicato](../kernel/fk_predicates.cpp) · [Rifili](../kernel/fk_surface_mapping_bounds.cpp)

Sono stati verificati dieci casi con entrambi gli ordini delle facce.

1. Due spline lineari razionali con trasformazioni di Möbius diverse.
2. Due rappresentazioni con gradi due e sei.
3. Un segmento attivo che attraversa un nodo semplice.
4. Verso invertito con giunto all’inizio del ciclo.
5. Traslazione e scala del dominio di una delle due curve.
6. Tre tratti consecutivi con entrambi i giunti non rappresentabili.
7. Salto di un’unità all’ultima cifra binaria del parametro, con rifiuto.
8. Tratto piegato con gli stessi estremi esatti, con rifiuto.
9. Ritorno all’indietro lungo la retta, con rifiuto.
10. Foro intrusivo, con rifiuto anche dal comando Wrap.

Il sorgente precedente fallisce 24 controlli. La verifica indipendente in frazioni conferma i giunti esatti `(57/160, 347/320)` e `(291/544, 1277/1088)`. Conferma anche che i controesempi con salto, piega o ritorno sono distinzioni esatte. Passano quattro suite Linux del kernel isolato, inclusi 244 test di mapping e 23 verifiche con i sanitizzatori. Il controllo rigoroso C++17 con Clang passa sui file modificati. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Restano aperte le riparametrizzazioni non affini su tracce curve, le catene senza estremi esterni rappresentabili e le giunzioni che richiedono un certificato di monotonia più generale. La verifica dell’app e la rigenerazione della vista architetturale condivisa restano separate dal lavoro parallelo sul rendering.

### K10.6 — Giunzioni curve con riparametrizzazione di Möbius

Il Wrap multifaccia riconosce le restrizioni contigue di una stessa curva anche quando le spline razionali a campata singola la percorrono con trasformazioni di Möbius diverse. Verifica la progressione geometrica dei pesi e confronta i polinomi Bézier cartesiani per identità di coefficienti, anche a gradi diversi. I rapporti dei parametri al giunto si confrontano per prodotti incrociati esatti. Il tratto viene esteso solo quando si ricava esattamente il nuovo estremo nella parametrizzazione scelta. La prova lavora fino al grado sei, con arrotondamento al più vicino e nei limiti del budget. [Rifili](../kernel/fk_surface_mapping_bounds.cpp)

Sono stati verificati dieci casi con entrambi gli ordini delle facce.

1. Due quadratiche razionali con tangenza esatta all’impronta.
2. Una quartica e una quadratica.
3. Una quadratica e una sestica.
4. Una sestica e una quartica.
5. Verso invertito con giunto all’inizio del ciclo.
6. Dominio di una curva traslato e riscalato.
7. Tre tratti con giunti ai parametri canonici `2/5` e `14/17`.
8. Salto di un’unità all’ultima cifra binaria del parametro, con rifiuto.
9. Controlli alterati nel tratto attivo a parità di estremi, con rifiuto.
10. Foro intrusivo, con rifiuto anche dal comando Wrap.

Il sorgente precedente fallisce 28 controlli. La verifica indipendente in frazioni conferma i due giunti, l’estensione intermedia a `1/8` in un’altra rappresentazione e la differenza effettiva dei controesempi con salto o controlli alterati. Passano quattro suite Linux del kernel isolato, inclusi 245 test di mapping e 24 verifiche con i sanitizzatori. Il controllo rigoroso C++17 con Clang passa sui file modificati. [Prove](../kernel/tests/test_mapping_global_validation.cpp)

Restano aperte le curve razionali con pesi privi della progressione richiesta, le tracce su più campate e le estensioni per cui l’intervallo nativo non si può rappresentare esattamente. La verifica dell’app e la rigenerazione della vista architetturale condivisa restano separate dal lavoro parallelo sul rendering.

### K10.6 — Contatti con rifili di grado sette

Prima della correzione, quattro fori validi restituiscono Unsupported
nella prova continua. I sedici controlli falliti riguardano il
certificato del risultato e il rifiuto dell'immagine traslata nei
due ordini degli appoggi. Il Wrap pubblico costruisce già la lamina
nei casi validi.

Il certificatore ora usa i coefficienti omogenei della campata al
settimo grado. Se il coefficiente più alto è esattamente nullo,
riusa la prova del sestico. Se un estremo è esattamente sul limite
dell'impronta, divide il numeratore per il fattore parametrico
dell'estremo. Inverte il parametro per trattare nello stesso modo
l'estremo finale. Il sestico residuo deve avere segno dimostrabile
sulla campata chiusa. Il budget resta quello della prova esistente.

Passano quattro configurazioni positive, fra cui il verso riflesso,
la curva razionale e il sestico elevato di grado. L'intrusione
geometrica e quella di un ULP sul polo interno restano escluse dalla
prova. La seconda conserva esattamente il contatto all'estremo.
Ciascun caso è verificato nei due ordini. Confermati con frazioni
esatte gli oracoli della fattorizzazione, dell'elevazione e del segno
negativo in mezzeria con il polo perturbato. Le restrizioni parziali
di grado sette e i cofattori generici restano aperti.

Build Linux Release completa. Passano il runner globale (246/246),
la suite UV (21/21) e la suite del comando Wrap. [Predicato](../kernel/fk_predicates.cpp) ·
[Inviluppi](../kernel/fk_surface_mapping_bounds.cpp) ·
[Regressione](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Dieci casi sui rifili di grado sette

Sono stati esercitati dieci casi in entrambi gli ordini degli appoggi.

1. Rifilo polinomiale con un estremo iniziale sul limite e un estremo interno. Certificato.
2. Rifilo riflesso con il contatto all’estremo finale. Certificato.
3. Rifilo con entrambi gli estremi interni e tre contatti tangenti. Certificato anche usando la campata nativa.
4. Rifilo razionale con riparametrizzazione di Möbius e dominio parziale. Certificato.
5. Rifilo a due campate con nodo semplice e grado effettivo sei. Certificato.
6. Giunzione non rappresentabile in cartesiane fra un rifilo razionale e un suo raffinamento esatto. Certificata con il confronto omogeneo.
7. Quadrato di una cubica moltiplicato per un fattore affine strettamente positivo. Certificato.
8. Stesso tipo di fattorizzazione con una restrizione che esclude il tratto in cui il cofattore diventa negativo. Certificata.
9. Restrizione più ampia che include il tratto a cofattore negativo. Prova rifiutata.
10. Intrusione di un ULP su un polo, con il contatto all’estremo conservato. Prova rifiutata.

Si conserva il collegamento al tratto nativo anche quando la restrizione
è rappresentabile esattamente con poli locali. Se la prova sulla
restrizione è inconcludente, quella sulla campata nativa è sufficiente
a certificare il sottointervallo. Entrambi i tentativi sono conteggiati
nel budget esistente. Alle giunzioni si verifica la rappresentazione
con meno poli prima di usarla. Il controllo dei cofattori affini
riusa i resti senza divisione del quintico e verifica esattamente
l’identità dei coefficienti. Le riscalature binarie dei resti e del
quadrato conservano un margine esplicito sugli esponenti.

Nei casi validi si verifica anche il rifiuto dell’immagine traslata
oltre tolleranza e della sorgente spostata di un ULP verso il foro.
Il caso di un ULP sul polo è verificato a livello di certificatore,
sotto la tolleranza del comando pubblico. Resta aperto il segno dei
polinomi generici di settimo grado fuori da queste fattorizzazioni o
dagli intervalli dimostrabili nel budget.

Con i due moduli precedenti, i campioni finali riproducono 32
controlli falliti sugli otto casi validi. Passano tutte le quattro
suite selezionate in Linux Release. Il runner globale passa 248/248
casi. Le identità dei campioni, il raffinamento e l’intrusione di un
ULP sono stati controllati anche con frazioni esatte. I due moduli
modificati passano 27 prove sui fori con AddressSanitizer,
LeakSanitizer e UBSan. La mappa architetturale locale è aggiornata.
[Predicati](../kernel/fk_predicates.cpp) ·
[Inviluppi](../kernel/fk_surface_mapping_bounds.cpp) ·
[Regressioni](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Molteplicità delle radici dei rifili

Dieci configurazioni passano nei due ordini degli appoggi.

1. Due tangenze irrazionali con cofattore cubico positivo.
2. Lo stesso profilo come razionale riflesso con pesi variabili.
3. Contatto di ordine quattro con cofattore cubico.
4. Contatto di ordine sei con cofattore affine.
5. Zero all’estremo finale e tangenza interna.
6. Zeri ai due estremi e tangenza interna.
7. Sestico privo di fattorizzazione come quadrato, memorizzato al grado sette.
8. Contatto di ordine quattro su due campate con entrambi gli estremi rifilati.
9. Rifiuto di un’intrusione fra due radici semplici con tangenza interna separata.
10. Rifiuto di un’intrusione fra una radice tripla e una semplice.

La nuova prova usa resti di Sturm a scala positiva e i segni
unilateri alle estremità. Ogni catena conta le radici distinte
nell’intervallo aperto e termina nel massimo comune divisore con
la derivata. La somma alternata di questi conteggi distingue i
contatti di ordine pari dagli attraversamenti. Il segno positivo
dall’interno agli estremi e l’assenza di radici interne di ordine
dispari certificano il semipiano chiuso. L’eliminazione di un
fattore intero comune riduce la crescita dei resti quando tutti i
coefficienti sono esattamente rappresentabili sulla stessa scala.
I casi troppo estesi per il limite degli esponenti rimangono
inconcludenti. Il grado massimo resta sette.

Il kernel precedente riproduce 32 controlli falliti sugli otto casi
validi. Ogni positivo conserva il rifiuto della sorgente spostata
verso il foro di un ULP e dell’immagine spostata fuori tolleranza.
Un oracolo indipendente con frazioni esatte e decomposizione in
fattori a radici semplici trova 3.370 campane valide su 7.500.
Sul medesimo campione il predicato esatto passa da 723 a 1.763
certificazioni, senza falsi certificati o certificazioni perse.
Sono passate quattro suite del kernel in Linux Release, fra cui il
runner globale con 249 casi. Il modulo dei predicati ha superato 28
prove sui fori con AddressSanitizer, LeakSanitizer e UBSan. Mappa
architetturale locale aggiornata e verificata.
[Predicati](../kernel/fk_predicates.cpp) ·
[Regressioni](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Rifili di grado otto e crescita dei resti

Dieci configurazioni sono esercitate nei due ordini degli appoggi.

1. Rifilo polinomiale con due tangenze irrazionali e cofattore quartico.
2. Rifilo razionale riflesso con le stesse due tangenze.
3. Contatto di ordine quattro con cofattore quartico.
4. Contatto di ordine otto.
5. Zeri ai due estremi con tangenza interna.
6. Rifilo su due campate con un nodo semplice e due estremi interni.
7. Settimo grado effettivo nella rappresentazione di grado otto.
8. Rifilo con peso comune a significando lungo e coefficienti omogenei su più componenti.
9. Rifiuto del tratto intrusivo fra due radici di ordine dispari.
10. Rifiuto dell’intrusione di un ULP su un polo.

L’estrazione delle restrizioni, il confronto delle tracce e il
certificato di Sturm arrivano al grado otto. Per contenere la
crescita dei resti, le frazioni continue propongono rapporti fra
coefficienti omogenei. Si sostituiscono le espansioni solo se tutti
i prodotti incrociati coincidono esattamente e il denominatore
comune non supera 2²². Se la ricostruzione fallisce,
si continua con le espansioni esatte entro il limite esistente.
I gradi superiori e i casi oltre i limiti aritmetici rimangono
inconcludenti.

La baseline riproduce 32 controlli falliti sugli otto casi validi.
I casi certificati rifiutano anche l’immagine spostata fuori
tolleranza e l’impronta spostata verso il foro di un ULP. L’oracolo
a frazioni esatte confronta 9.000 campane, 4.500 per grado.
Sul settimo grado le certificazioni salgono da 1.000 a 1.091.
All’ottavo grado, il solo aumento del limite ne ottiene 635,
che salgono a 976 con la riduzione dei resti. Nel campione non
si osservano certificazioni errate o perse. Il caso con peso a
significando lungo richiede questa riduzione anche quando il limite
di grado è già otto.

Quattro suite del kernel passano in Linux Release. Il runner globale
passa 250/250 casi. I due moduli modificati passano 29 prove sui fori
con AddressSanitizer, LeakSanitizer e UBSan. Mappa architetturale
locale aggiornata e verificata.

[Predicati](../kernel/fk_predicates.cpp) ·
[Inviluppi](../kernel/fk_surface_mapping_bounds.cpp) ·
[Regressioni](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Rifili di grado nove e ricerca dei vuoti

Dieci configurazioni sono esercitate nei due ordini degli appoggi.

1. Rifilo polinomiale con due tangenze irrazionali e cofattore di quinto grado.
2. Rifilo razionale riflesso con pesi geometrici e le stesse tangenze.
3. Contatto all’estremo finale con due tangenze interne.
4. Contatti a entrambi gli estremi con tangenza interna.
5. Tangenza di ordine otto con cofattore affine.
6. Rifilo su due campate con nodo semplice e due estremi interni.
7. Ottavo grado effettivo nella rappresentazione di grado nove.
8. Rifilo con peso comune a significando lungo.
9. Rifiuto del foro con attraversamento dell’impronta fra due zeri interni, anche nel comando pubblico.
10. Rifiuto di un’intrusione di un ULP a livello di certificatore.

La prova rimuove i fattori esatti agli estremi prima di contare le
radici interne, poiché questi fattori sono positivi nell’intervallo
aperto. Nei resti completi tenta la riduzione del contenuto prima
di applicare il limite di esponente sul prodotto fra coefficienti.
Per una Bézier razionale intera con pesi geometrici, la trasformazione
di Möbius è biunivoca e il segno si prova sui poli cartesiani con
pesi unitari. Il controllo esatto della progressione è condiviso con
il confronto delle tracce alle giunzioni. La scansione pubblica dei
vuoti usa il limite di grado dello stesso certificatore e mantiene
i limiti di lavoro esistenti.

La baseline aveva 34 controlli falliti, fra cui il rifiuto del foro
nel Wrap pubblico in entrambi gli ordini. I casi validi continuano a
rifiutare l’immagine spostata fuori tolleranza e l’impronta spostata
verso il foro di un ULP. Su 12.000 campane confrontate con un oracolo
a frazioni esatte non risultano certificazioni errate o perse. Nei
4.000 casi di grado nove, il solo aumento del limite certifica
1.223 campane e la versione completa arriva a 1.340. Restano aperti
i gradi superiori e i casi oltre il budget aritmetico.

Passano quattro suite del kernel in Linux Release. Il runner globale
passa 251/251 casi e i tre moduli modificati superano 30 prove sui
fori con AddressSanitizer, LeakSanitizer e UBSan.

[Predicati](../kernel/fk_predicates.cpp) ·
[Inviluppi](../kernel/fk_surface_mapping_bounds.cpp) ·
[Ricerca dei vuoti](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Rifili dal decimo al dodicesimo grado

Dieci configurazioni sono esercitate nei due ordini degli appoggi.

1. Rifilo di grado dieci con tangenza doppia e cofattore di grado otto.
2. Lo stesso profilo come razionale riflesso con pesi geometrici.
3. Rifilo di grado dieci su due campate con un nodo semplice e due estremi interni.
4. Rifilo di grado undici con contatti ai due estremi e una tangenza di ordine otto.
5. Grado nove effettivo nella rappresentazione di grado undici.
6. Tangenza di ordine dodici.
7. Tangenza di ordine dodici su rifilo razionale riflesso.
8. Rifilo di grado dodici con distacco positivo di 2⁻⁴⁴ nella carta.
9. Rifiuto del foro di grado undici che attraversa l’impronta, anche nel comando pubblico.
10. Rifiuto dell’intrusione di un ULP su un polo di grado dodici.

Il limite raggiunge il grado dodici, quello già previsto per il
blossom omogeneo. L’estrazione delle restrizioni, il confronto delle
tracce e la ricerca pubblica dei vuoti adottano lo stesso limite.
La nuova prova controlla il segno con suddivisioni esatte di Bernstein
a metà campata su un massimo di 16 nodi e quattro livelli. Se la
suddivisione resta inconcludente, si usa Sturm con i limiti aritmetici
esistenti. Nel caso 8 il solo aumento del grado lascia inconcludente
il predicato esatto, mentre le sottocampate dimostrano il distacco.

Su 9.000 campane confrontate con un oracolo a frazioni esatte il solo
aumento del limite certifica 3.828 casi. Con la suddivisione esatta
si arriva a 5.107, senza perdere certificazioni né produrre falsi
certificati nel campione. Restano aperti i gradi oltre il limite
del blossom e le geometrie che superano il budget aritmetico.

Passano quattro suite del kernel in Linux Release. Il runner globale
passa 252/252 casi. I tre moduli strumentati superano 31 prove sui
fori con AddressSanitizer, LeakSanitizer e UBSan. Mappa
architetturale locale aggiornata e verificata.

[Predicati](../kernel/fk_predicates.cpp) ·
[Inviluppi](../kernel/fk_surface_mapping_bounds.cpp) ·
[Ricerca dei vuoti](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Copertura continua dei trim piani

Il certificatore planare aveva ancora un limite di nove poli per
l’estrazione del trim. La scansione di fin e poli condivideva le
512 unità con l’estrazione delle campate, che già da dieci poli ne
richiede 1.000. La regressione con una giunzione rifilata di grado
nove riproduce il risultato inconcludente prima della correzione.

Estrazione, confronto omogeneo e winding condividono il limite
impiegato dal predicato esatto, pari a dodici. La scansione di fin
e poli mantiene il cap di 512 unità. L’estrazione addebita il lavoro
aritmetico alla prova di copertura, che dispone di 65.536 unità.
La verifica indipendente degli estremi e i limiti delle prove di
tangenza a fattori ripetuti restano in vigore.

Le dieci configurazioni di giunzione combinano cinque basi con una
traccia coincidente e una fessura a estremi comuni per ciascuna.

| Grado | Base della giunzione |
| --- | --- |
| 9 | Polinomiale |
| 10 | Razionale, fattore comune fra i pesi |
| 11 | Polinomiale, nodo semplice inserito |
| 12 | Razionale, fattore comune fra i pesi |
| 12 | Polinomiale, nodo semplice inserito |

La copertura vale nei due ordini degli appoggi. I punti di prova
delle fessure sono interni alla sorgente e fuori da entrambi gli
appoggi. Due fori razionali di grado nove e dodici, delimitati da
un arco rifilato e dalla sua corda, sono identificati dal winding.
Un appoggio supplementare che li riempie certifica la copertura.
Il Wrap pubblico emette una pezza valida sugli appoggi razionali
di grado dodici e segnala il foro dello stesso grado prima di
pubblicare il residuo.

Passano sei suite del kernel in Linux Release. Il runner di
Wrap passa anche con il modulo del certificatore strumentato
con AddressSanitizer, LeakSanitizer e UBSan. Mappa architetturale
locale aggiornata e verificata.

Restano aperti i gradi oltre il limite del blossom e i casi che
esauriscono il budget aritmetico.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Appoggi distanti nel Wrap multifaccia

Il caso di grado nove con 42 appoggi distanti restituiva copertura
inconcludente. Il confronto delle coppie di rifili esauriva il budget
aritmetico prima di allineare la campata condivisa.

Il certificatore raccoglie gli inviluppi chiusi dai poli nativi o dai
poli rifilati racchiusi in intervalli. I pesi positivi garantiscono
l’inclusione della curva nell’inviluppo. Solo le coppie che possono
incontrarsi passano alla verifica geometrica. Lo stesso elenco guida
il confronto diretto, la suddivisione e l’allineamento dei rifili.
La scansione topologica limita il numero di inviluppi.

| Grado | Base | Appoggi distanti |
| --- | --- | ---: |
| 9 | Polinomiale | 42 |
| 10 | Razionale | 44 |
| 11 | Polinomiale con nodo semplice | 46 |
| 12 | Razionale | 48 |
| 12 | Polinomiale con nodo semplice | 54 |

Per ogni riga la giunzione valida certifica la copertura. Nella
variante con fessura a estremi comuni, il punto di prova cade fuori
da entrambi gli appoggi attivi e la copertura resta non certificata.
Le prove invertono
l’ordine dei due appoggi attivi e spostano gli appoggi distanti
dall’inizio alla fine dell’elenco. Nel caso da 56 appoggi complessivi
gli inviluppi lasciano una coppia candidata su 1.540. Il comando
Wrap pubblico produce una faccia valida nel caso razionale di
grado dodici con 48 appoggi distanti selezionati.

Passano sei suite del kernel in Linux Release. Il runner globale
passa 252/252 casi. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sul certificatore modificato. La mappa
architetturale locale è aggiornata e verificata.

Restano aperti i gruppi densi con inviluppi sovrapposti che superano il
budget e i rifili oltre il grado dodici.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Inviluppi sovrapposti nel Wrap multifaccia

I rifili degli appoggi aggiuntivi hanno inviluppi sovrapposti e
estremi distinti. La prova prima consumava il budget sulle coppie
di fin anche quando falliva la verifica degli estremi. Il confronto
addebita il costo dei poli dopo aver accertato che entrambe le fin
sono spline e che gli estremi corrispondono in ordine inverso.
La prova successiva verifica l’identità della traccia, anche quando
gli stessi estremi delimitano curve diverse.

| Grado | Base della giunzione | Appoggi aggiuntivi |
| --- | --- | ---: |
| 9 | Polinomiale | 52 |
| 10 | Razionale | 53 |
| 11 | Polinomiale con nodo semplice | 54 |
| 12 | Razionale | 55 |
| 12 | Polinomiale con nodo semplice | 56 |

Le cinque giunzioni valide sono inconcludenti prima della modifica
e certificate dopo, nei due ordini degli appoggi. Le cinque
varianti con fessura a estremi comuni restano senza certificato.
Il comando pubblico produce una faccia valida nel caso razionale di
grado dodici con 55 appoggi aggiuntivi.

Passano sei suite del kernel in Linux Release e 252/252 casi nel
runner globale. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sul certificatore modificato. La mappa
architetturale locale è aggiornata e verificata.

Restano aperti i gruppi numerosi con molti estremi coincidenti e
tracce distinte, oltre ai rifili sopra il grado dodici.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Rifili con estremi comuni nel Wrap multifaccia

I rifili degli appoggi aggiuntivi condividono gli estremi in ordine
inverso, ma seguono archi diversi. Prima delle verifiche omogenee,
il certificatore calcola la direzione del primo polo cartesiano
distinto dall’estremo. Con pesi positivi questa è la direzione
limite della curva anche se la derivata all’estremo è nulla.

La coppia viene esclusa se l’intervallo del determinante delle due
direzioni è distinto da zero. Per i poli dei rifili estratti si
usano gli inviluppi cartesiani. Le direzioni compatibili o
inconcludenti passano alla prova di identità della traccia.

| Grado | Base della giunzione | Appoggi aggiuntivi |
| --- | --- | ---: |
| 9 | Polinomiale | 40 |
| 10 | Razionale | 42 |
| 11 | Polinomiale con nodo semplice | 44 |
| 12 | Razionale | 45 |
| 12 | Polinomiale con nodo semplice | 46 |

Le cinque giunzioni valide sono inconcludenti prima della modifica
e certificate dopo, nei due ordini degli appoggi. Le cinque
varianti con fessura a estremi comuni restano senza certificato.
Gli appoggi aggiuntivi includono archi a pesi variabili, derivate
nulle agli estremi e una tangente comune a uno dei due estremi. Il
Wrap pubblico produce una faccia valida nel caso razionale di grado
dodici con 45 appoggi aggiuntivi. Una riparametrizzazione quadratica
con velocità iniziale nulla conserva inoltre la giunzione esatta.

Passano sei suite del kernel in Linux Release e 252/252 casi nel
runner globale. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sul certificatore modificato. La mappa
architetturale locale è aggiornata e verificata.

Restano aperti i gruppi numerosi con gli stessi estremi e tangenti
compatibili, oltre ai rifili sopra il grado dodici.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Rifili con tangenti comuni nel Wrap multifaccia

I rifili degli appoggi aggiuntivi condividono estremi e direzioni
tangenti, con curvature di segno opposto oppure dello stesso segno
e modulo diverso. Prima del confronto omogeneo, il certificatore
misura la curvatura orientata verso l’interno di ciascuna campata
Bézier. Il confronto include i pesi razionali e gli inviluppi
cartesiani dei poli estratti. Quando i due intervalli sono disgiunti
si può escludere la coppia. Gli estremi stazionari e gli intervalli
inconcludenti conservano la prova di coincidenza precedente.

| Grado | Base della giunzione | Appoggi aggiuntivi |
| --- | --- | ---: |
| 9 | Polinomiale | 40 |
| 10 | Razionale | 42 |
| 11 | Polinomiale con nodo semplice | 44 |
| 12 | Razionale | 45 |
| 12 | Polinomiale con nodo semplice | 46 |

Le cinque giunzioni valide sono inconcludenti prima della modifica
e certificate dopo, nei due ordini degli appoggi. Le cinque
varianti con fessura a estremi comuni restano senza certificato.
Il comando pubblico produce una faccia valida nel caso razionale
di grado dodici con 45 appoggi aggiuntivi.

Passano sei suite del kernel in Linux Release e 252/252 casi nel
runner globale. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sul certificatore modificato. La mappa
architetturale locale è aggiornata e verificata.

Restano aperti i gruppi numerosi con gli stessi estremi e intervalli
di curvatura sovrapposti, oltre ai rifili sopra il grado dodici.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Rifili con curvatura comune nel Wrap multifaccia

I rifili degli appoggi aggiuntivi condividono estremi, direzioni
tangenti e curvatura. La variazione della curvatura lungo l’arco
distingue le loro tracce. Il certificatore la racchiude in un
intervallo usando i primi quattro poli e i pesi della campata Bézier
regolare. Con intervalli disgiunti esclude la coppia prima della
prova completa. Le campate di grado inferiore a tre, gli estremi
stazionari e gli intervalli sovrapposti seguono la prova di
coincidenza. La formula ridotta coincide con la valutazione diretta
delle prime tre derivate razionali in 1.496 confronti a frazioni esatte.

| Grado | Base della giunzione | Appoggi aggiuntivi |
| --- | --- | ---: |
| 9 | Polinomiale | 36 |
| 10 | Razionale | 38 |
| 11 | Polinomiale con nodo semplice | 40 |
| 12 | Razionale | 41 |
| 12 | Polinomiale con nodo semplice | 42 |

Le cinque giunzioni valide sono inconcludenti prima della modifica
e certificate dopo, nei due ordini degli appoggi. Le cinque
varianti con fessura a estremi comuni restano senza certificato.
Il comando pubblico produce una faccia valida nel caso razionale
di grado dodici con 41 appoggi aggiuntivi nel runner mirato.

Dopo il riavvio passano sei suite del kernel in Linux Release,
compresa la regressione cubica razionale con riparametrizzazione
proiettiva. Il runner globale passa 252/252 casi. La suite Wrap
passa anche con AddressSanitizer, LeakSanitizer e UBSan sul
certificatore modificato. La mappa architetturale locale è
aggiornata e verificata dopo l’analisi incrementale di 18 unità.

Restano aperti i gruppi numerosi con gli stessi estremi e intervalli
sovrapposti anche per la variazione di curvatura, oltre ai rifili
sopra il grado dodici.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Confronto delle tracce con stessi estremi e derivate

Gli appoggi aggiuntivi condividono estremi, direzioni tangenti,
curvatura e variazione di curvatura. Il controllo usa un inviluppo
del punto a metà di una campata Bézier e prova che l’intera campata
opposta evita quell’inviluppo. Lo fa verificando il segno dei
numeratori omogenei lungo almeno una coordinata su ogni sottocampata.
La suddivisione riusa de Casteljau e si ferma dopo un massimo di
dodici suddivisioni per confronto.

Il controllo certifica soltanto l’esclusione di una coppia.
L’identità della traccia continua a richiedere la prova completa.
Il punto può avere un parametro diverso lungo la curva opposta,
come nelle riparametrizzazioni proiettive e non affini già coperte
dalle regressioni. Il limite di scansione topologica resta di 512
unità, ed è distinto dal limite del confronto geometrico.

| Grado | Base della giunzione | Appoggi aggiuntivi |
| --- | --- | ---: |
| 9 | Polinomiale | 28 |
| 10 | Razionale | 30 |
| 11 | Polinomiale con nodo semplice | 32 |
| 12 | Razionale | 34 |
| 12 | Polinomiale con nodo semplice | 35 |

Le cinque giunzioni valide sono inconcludenti prima della modifica
e certificate dopo, nei due ordini degli appoggi. Le cinque
varianti con fessura a estremi comuni restano senza certificato.
Il comando pubblico produce una faccia valida nel caso razionale
di grado dodici con 34 appoggi aggiuntivi.

Passano sei suite del kernel in Linux Release e 252/252 casi nel
runner globale. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sul certificatore modificato. La mappa
architetturale locale è aggiornata e verificata.

Restano aperte le tracce distinte che attraversano l’inviluppo
del punto a metà o richiedono più suddivisioni e i rifili oltre
il grado dodici.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Quarti della campata e separazioni strette

Nella prima serie, i rifili degli appoggi aggiuntivi condividono i
contatti agli estremi e il punto a metà. Il confronto verifica anche
i punti a un quarto e a tre quarti del parametro. Un caso razionale
condivide sia la metà sia un quarto, con tracce distinte al terzo
punto. Ogni tentativo verifica l’intera traccia opposta con un
massimo di dodici suddivisioni.

Nella seconda serie, le tracce quasi coincidenti hanno scarti
nei poli centrali a incrementi di 2⁻⁴⁰ mm. Dopo la suddivisione,
una coordinata può toccare la finestra del testimone all’estremo
della sottocampata. Un segno debole su tutti i poli e stretto su
almeno uno esclude il contatto nell’intervallo aperto. I due
estremi sono verificati separatamente su entrambe le coordinate.
Questo passaggio conclude la separazione entro il limite esistente.

| Grado | Base della giunzione | Appoggi con metà comune | Appoggi quasi coincidenti |
| --- | --- | ---: | ---: |
| 9 | Polinomiale | 26 | 28 |
| 10 | Razionale | 28 | 30 |
| 11 | Polinomiale con nodo semplice | 30 | 32 |
| 12 | Razionale | 31 | 34 |
| 12 | Polinomiale con nodo semplice | 32 | 35 |

Ciascuna riga esercita due giunzioni valide e due varianti con
fessura, per venti configurazioni. Le dieci giunzioni valide sono
inconcludenti prima della modifica e certificate dopo in entrambi
gli ordini di selezione. Le dieci fessure restano senza certificato
di copertura. Il comando Wrap pubblico produce una faccia valida
nei due gruppi razionali di grado dodici.

Passano sei suite del kernel Linux Release sulla copia isolata
costruita da main con i soli file destinati al commit. Il runner
globale passa 252/252 casi. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sui tre moduli del certificatore. La mappa
architetturale locale è aggiornata e verificata.

Restano aperte le tracce distinte che attraversano tutti e tre
gli inviluppi, i casi oltre il budget di suddivisione e i gradi
superiori al dodicesimo.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Coordinata monotona comune

I rifili degli appoggi aggiuntivi condividono estremi, direzioni
tangenti, curvatura, variazione di curvatura e i tre punti interni
già usati dal certificatore. La differenza fra i numeratori
omogenei ha zeri a un quarto, a metà e a tre quarti del parametro,
anche con pesi razionali e percorsi in verso opposto.

Il filtro allinea le direzioni e verifica i pesi positivi
proporzionali. Se una coordinata ha gli stessi poli ordinati e
estremi distinti, è strettamente monotona sull’intera campata anche
con poli ripetuti. Questa coordinata identifica lo stesso parametro
su entrambe le curve. Un intervallo cartesiano disgiunto per un
polo dell’altra coordinata dimostra che le tracce sono distinte.
I pesi non proporzionali, le coordinate costanti e i confronti
intervallari inconcludenti seguono le verifiche di coincidenza
esistenti.

| Grado | Base della giunzione | Appoggi con tre punti in comune |
| --- | --- | ---: |
| 9 | Polinomiale | 24 |
| 10 | Razionale | 25 |
| 11 | Polinomiale con nodo semplice | 26 |
| 12 | Razionale | 27 |
| 12 | Polinomiale con nodo semplice | 28 |

Le cinque giunzioni valide sono inconcludenti prima della modifica
e certificate dopo nei due ordini di selezione. Le cinque
varianti con fessura restano senza certificato di copertura.
Si esercitano entrambe le coordinate del piano, i pesi scalati
di un fattore tre e i poli con ordinata ripetuta. Il comando
pubblico produce una faccia valida nel caso razionale di grado
dodici con 27 appoggi aggiuntivi. Una giunzione rettilinea con
coordinata costante e velocità diverse conserva il certificato.

Passano sei suite del kernel in Linux Release e 252/252 casi nel
runner globale. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sul certificatore modificato. La mappa
architetturale locale è aggiornata e verificata.

Restano aperte le tracce distinte che attraversano i tre campioni
e hanno basi razionali diverse o proiezioni comuni con ritorni,
oltre ai gradi superiori al dodicesimo.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Proiezione monotona su basi razionali diverse

Gli appoggi aggiuntivi condividono una proiezione strettamente
monotona e gli stessi tre punti interni di prova. Il filtro
confronta i prodotti incrociati tra numeratori e pesi dopo aver
allineato i versi delle campate. Se il residuo della coordinata
monotona ha tutti i coefficienti esattamente nulli, la proiezione
identifica lo stesso parametro in entrambe le rappresentazioni.
Un coefficiente della coordinata trasversale con intervallo
separato dallo zero dimostra che le tracce sono distinte.

Le prove costruiscono archi di grado undici e le loro
rappresentazioni razionali di grado dodici, moltiplicando i
polinomi omogenei per fattori lineari positivi. Usano anche due
fattori diversi a grado uguale, entrambi i versi e una rotazione
nel piano per scambiare le coordinate del controllo.

| Grado | Base della giunzione | Appoggi con basi diverse |
| --- | --- | ---: |
| 9 | Polinomiale | 24 |
| 10 | Razionale | 25 |
| 11 | Polinomiale con nodo semplice | 26 |
| 12 | Razionale | 27 |
| 12 | Polinomiale con nodo semplice | 27 |

Le cinque giunzioni valide sono inconcludenti prima della modifica
e certificate dopo nei due ordini di selezione. Le cinque
varianti con fessura restano senza certificato di copertura.
Il comando pubblico produce una faccia valida nel caso razionale
di grado dodici con 27 appoggi aggiuntivi.

Passano sei suite del kernel in Linux Release e 252/252 casi nel
runner globale. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sul certificatore modificato. La mappa
architetturale locale è aggiornata e verificata.

Restano aperte le proiezioni che cambiano verso e le basi che
descrivono la stessa proiezione con parametri effettivamente
diversi, oltre ai rifili sopra il grado dodici.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Riparametrizzazione proiettiva e sezioni uniche

Il rapporto delle derivate della proiezione al primo estremo
fornisce il fattore candidato di una riparametrizzazione di
Möbius. Il certificatore applica il fattore alle ordinate
omogenee e verifica l’identità della proiezione con prodotti
incrociati. In una coordinata monotona, una differenza dimostrata
nell’altra coordinata esclude l’identità delle tracce.

Nella seconda serie la proiezione cambia verso a entrambi gli
estremi. Il certificatore controlla la sezione passante per il
punto a metà del parametro. Una sola variazione di segno nei
coefficienti omogenei Bernstein e segni stretti ai due estremi
garantiscono che la sezione incontri ciascun rifilo una sola volta.
La separazione delle ordinate trasversali sulla sezione prova
che le tracce differiscono.

| Grado | Base della giunzione | Appoggi con parametro proiettivo | Appoggi con ritorni |
| --- | --- | ---: | ---: |
| 9 | Polinomiale | 28 | 26 |
| 10 | Razionale | 30 | 27 |
| 11 | Polinomiale con nodo semplice | 32 | 28 |
| 12 | Razionale | 34 | 29 |
| 12 | Polinomiale con nodo semplice | 35 | 30 |

Le dieci giunzioni valide sono inconcludenti prima della modifica
e certificate dopo in entrambi gli ordini di selezione. Le dieci
varianti con fessura restano senza certificato di copertura.
Il comando pubblico produce una faccia valida nei due gruppi
razionali di grado dodici.

Passano sei suite del kernel in Linux Release e 252/252 casi nel
runner globale. La suite Wrap passa con AddressSanitizer,
LeakSanitizer e UBSan sul certificatore modificato. La mappa
architetturale locale è aggiornata e verificata.

Restano aperte le proiezioni con più attraversamenti alla sezione
esaminata, le riparametrizzazioni non proiettive e i rifili sopra
il grado dodici.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### K10.6 — Attraversamenti multipli della stessa sezione

Quando la proiezione comune è verificata con prodotti incrociati,
il residuo della coordinata proiettata è esattamente nullo nel
punto a metà del parametro. Per escludere un incontro con il
punto testimone, il certificatore suddivide qui i residui omogenei
delle due coordinate, conserva lo zero dimostrato e usa i limiti
Bernstein sulle due metà. Verifica tutto l’intervallo del rifilo,
compresi gli altri attraversamenti. Il limite resta di dodici
suddivisioni, inclusa quella iniziale.

La sezione mediana delle spline di disturbo ha almeno tre
attraversamenti. Tutti i casi condividono la proiezione tramite
una riparametrizzazione di Möbius, con variazioni trasversali
separate a partire da 2⁻⁴⁰ mm nei poli. La giunzione valida è
inconcludente in cinque configurazioni prima della modifica.
Dopo la modifica tutte e cinque passano in entrambi gli ordini
degli appoggi e le cinque varianti con fessura restano escluse
dal certificato di copertura.

| Grado della giunzione | Base della giunzione | Appoggi aggiuntivi |
| --- | --- | ---: |
| 9 | Polinomiale | 28 |
| 10 | Razionale | 30 |
| 11 | Polinomiale con nodo semplice | 32 |
| 12 | Razionale | 34 |
| 12 | Polinomiale con nodo semplice | 35 |

Il Wrap pubblico emette una faccia valida nel caso razionale di
grado dodici. Una prova diretta su una cubica con tre radici esatte
conserva i tre contatti e respinge un punto separato di 2⁻⁴⁰ mm.
Passano sei suite del kernel in Linux Release, con 252/252 casi
nel runner globale. AddressSanitizer, LeakSanitizer e UBSan
passano sul certificatore modificato nella suite Wrap e nella
prova diretta. Mappa architetturale aggiornata e verificata.

Restano inconcludenti le sezioni dove i limiti
Bernstein non separano il punto entro il budget, le proiezioni
senza corrispondenza proiettiva provata e i rifili oltre il grado 12.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### Regressioni CI su Loft e giunto booleano

La CI del commit `b7b9c88` compila su Linux e macOS. Falliscono
`forgekernel_boolean_seam_tests` e l’unico caso del runner OCCT
`LoftG1SingleUlpSpanKeepsDistinctCollocationPoints` su entrambe le
piattaforme. I due fallimenti sono riprodotti in Linux Release.
[Run GitHub Actions 47200580696](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/runs/47200580696).

La lunghezza d’arco del Loft ora integra una campata B-spline
nativa indivisibile come Bézier sul dominio unitario. Curva,
pesi e tolleranza assoluta sono conservati. La cache del Loft
usa la stessa routine. La nuova regressione include un quarto
di cerchio razionale con estremi adiacenti e verifica anche la
restrizione 3D e il riuso della cache. La quadratura generica
continua a rifiutare i pannelli indivisibili fuori budget.

Sul giunto booleano, le derivate polinomiali U/V sono centrate
sulla colonna o sulla riga nella direzione differenziata. Le
isolinee polinomiali mantengono il peso omogeneo esatto uno e
la sua derivata nulla. Così la variazione trasversale non
contamina la derivata sulle campate strette. La prova analitica
verifica la derivata nei due assi e il percorso a U fisso.

Al nodo singolare, se la normale lascia una proiezione nulla
della tangente, la booleana ricava il piano tangente dalla
stessa faccia sul lato interno del tratto uscente. Se un taglio
lascia una campata indivisibile sul bordo, la massa ripartisce
l’errore relativo sull’intera fin e conserva il controllo sulle
sole componenti di area e massa. Il test di giunzione originario
conferma chiusura, massa, mesh, STEP, genealogia, entrambi gli
ordini degli operandi e riproducibilità in parallelo.

In Linux Release passano cinque suite mirate e tutti i 494 casi
nel runner del kernel con OCCT. Il gruppo Loft supera 44 casi,
la lunghezza d’arco 10, le isolinee 5 e la quadratura 32.
Clang con AddressSanitizer, LeakSanitizer e UBSan conferma la
cucitura, la lunghezza d’arco, le isolinee e la quadratura, con
cinque moduli del kernel strumentati. Mappa architetturale
aggiornata e verificata.

Il checkpoint successivo a `b7b9c88` raccoglie queste correzioni
su `main`. I rifili K10.6 con derivata a segno incerto restano
il punto di ripresa della revisione.

### K10.6 — Sezioni senza corrispondenza proiettiva

Dopo il limite di dodici suddivisioni, se i segni agli estremi
e l’inviluppo Bernstein della derivata provano un unico zero
di un residuo omogeneo, il certificatore restringe il suo parametro
con Newton intervallare. Ogni contrazione segue dal teorema del
valor medio e usa limiti esterni per il valore e la derivata.
Fino a otto iterazioni per coordinata verificano se il residuo
trasversale esclude lo zero sull’intero intervallo del contatto.

Gli appoggi aggiuntivi hanno gli stessi estremi e derivate
proiettate che determinano la sola riparametrizzazione di Möbius
candidata. Dopo aver annullato quella riparametrizzazione, un polo
interno oppure un peso interno differiscono. I poli trasversali
variano a partire da 2⁻⁴⁰ mm. Le due serie usano la stessa matrice
per la giunzione valida e per la variante con fessura.

| Grado della giunzione | Base della giunzione | Appoggi aggiuntivi per serie |
| --- | --- | ---: |
| 9 | Polinomiale | 28 |
| 10 | Razionale | 30 |
| 11 | Polinomiale con nodo semplice | 32 |
| 12 | Razionale | 34 |
| 12 | Polinomiale con nodo semplice | 35 |

Le dieci giunzioni valide sono inconcludenti prima della modifica
ed entrambe le selezioni passano dopo. Le dieci varianti con
fessura restano escluse dalla certificazione di copertura. Il
Wrap pubblico emette una faccia valida nei due casi razionali di
grado dodici. Un confronto con frazioni esatte conferma che la
corrispondenza imposta dalle derivate non allinea le proiezioni.

Passano sei suite del kernel in Linux Release, con 252/252 casi
nel runner globale. AddressSanitizer, LeakSanitizer e UBSan
passano sul certificatore modificato nella suite Wrap. Una prova
diretta conserva il contatto esatto a parametro 1/3 ed esclude due
punti separati trasversalmente di 2⁻⁴⁰ mm, con verifica anche a
parametro inverso. Mappa architetturale aggiornata e verificata.

Restano aperte le proiezioni con derivata a segno incerto nelle
ultime campate, le sezioni che non si contraggono entro il limite
e i rifili oltre il grado 12.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

### Revisione del 5 dicembre su kernel, pannelli e renderer

Base `e7b7948` su `main`. Esaminati i tre commit dopo `0d07f88` e il
registro locale. Le modifiche al kernel di `e7b7948` aggiungono include
espliciti per `std::array` e le utility degli iteratori. La CI di
[`0d07f88`](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/runs/47281423139)
di [`d9bba9e`](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/runs/47516103532)
e di [`e7b7948`](https://github.com/myungit-Vins-Prototype/Linux_CAD_forFree/actions/runs/47548557501)
è passata su Linux e macOS. Separato il giro di correzioni dei pannelli
funzione dalla revisione statica del renderer, su cui lavora un'altra chat.

| Punto | Verifica ed esito |
| --- | --- |
| 1. Vincoli aperto fuori schizzo | Riprodotto con finestra da 960 a 520 px. Dopo la chiusura del comando, Vincoli rimaneva invisibile. Ora il pannello sospeso riappare e mantiene la propria geometria preferita. La guardia resta attiva per i pannelli aperti durante uno schizzo già terminato. [Ciclo dei pannelli](../forgeCad2026_dialogs_common.cpp) · [Regressione](../tests/test_function_panels.h). |
| 2. Focus al ritorno dello spazio | Restringere e riallargare la finestra ripristina Vincoli. Il campo del comando conserva il focus per effetto del blocco dello stesso workspace. Prova Qt offscreen. |
| 3. Pannello compatto | Form lungo in 380 × 260 px, area scorrevole e pulsanti nel riquadro visibile. Prova Qt offscreen. |
| 4. Conferma fallita e ripetuta | Una conferma fallita riapre il pannello con un solo messaggio. La seconda conferma riuscita lo chiude e rilascia il blocco. Prova Qt offscreen. |
| 5. Fallimento bgfx dopo la sonda | Il widget reale alloca risorse e importa la texture in un secondo momento. Un errore lascia la scheda in stato `failed_` e il ridimensionamento non la recupera. Priorità alta, rilievo statico. [Superficie bgfx](../cad_bgfx_viewport.cpp#L846). |
| 6. Risorse per il singolo frame | Anche un errore temporaneo di allocazione del draw usa il blocco permanente. Distinguere il recupero del frame dall'inizializzazione della superficie. Rilievo statico. [Draw](../cad_bgfx_viewport.cpp#L907). |
| 7. Sonda Vulkan | Verifica l'avvio e il colore del fondo con frame vuoto a MSAA 1. La pipeline di profondità usata dall'anteprima resta fuori dalla prova. [Sonda](../cad_bgfx_startup.cpp#L34). |
| 8. Prova workspace bgfx | Il seriale usato dalla prova avanza durante la costruzione CPU. Serve verificare anche la consegna o i pixel del frame di anteprima. [Test](../tests/test_bgfx_workspace.h#L28). |
| 9. Identità del renderer nei benchmark | Con bgfx escluso e QRhi attivo, richieste bgfx Metal o D3D11 possono produrre dati QRhi etichettati come backend richiesto. Rilievo statico. [Banco](../cad_performance_benchmark.cpp#L321). |
| 10. Cattura del viewport | Il percorso bgfx può leggere la texture prima del completamento delle mesh programmato dal normale render. La preparazione sincrona esiste nel percorso QRhi. Rilievo statico. [Cattura](../forgeCad2026_viewport_surface.cpp#L293). |
| 11. Anteprima di esportazione | Il percorso QRhi ereditato da bgfx usa lo stile del corpo per triangoli e quadrangoli. In Solo bordi può perdere le facce dell'anteprima. Rilievo statico. [Scena](../forgeCad2026_viewport_rhi_scene.cpp#L328). |
| 12. Contesto delle misure | Il CSV usa dimensioni, MSAA e modello correnti all'esportazione anche per i campioni acquisiti prima di una modifica. Il test di `RenderMetrics` passa su contatori, input e buffer circolare da 4096 campioni. Rilievo statico limitato al CSV. [Inspector](../cad_performance_inspector.cpp#L179) · [Test](../tests/test_render_metrics.cpp). |
| 13. Perimetro CI grafica | La configurazione esclude i test viewport e omette l'SDK bgfx. Il job macOS verifica anche il Metal del progetto con questo perimetro. Vulkan Nvidia, bgfx Metal e D3D11 richiedono le prove native documentate. [Workflow](../.github/workflows/ci.yml#L86) · [Prove precedenti](viewport-performance.md). |

Al punto 14 è stato verificato staticamente il ciclo dell'anteprima
nei pannelli. Il footer riceve anche un messaggio creato dopo l'apertura
ed elimina il callback alla chiusura del contesto di anteprima.
[Gestione anteprima](../forgeCad2026_dialogs_common.cpp#L1323).

I punti grafici 5–12 sono osservazioni di codice. La verifica nativa
su nuovi riproduttori resta aperta. Il test Qt offscreen riguarda il
ciclo dei widget e il layout.

#### K10.6 — Campate con derivate stazionarie

Quando i tre test intervallari falliscono, un punto medio della prima
campata diventa un testimone algebrico rispetto all'intera seconda campata.
Le due coordinate proiettate producono numeratori omogenei in `t/(1−t)`.
I coefficienti sono diadici esatti. Se il grado di entrambi si conserva
modulo un primo e il massimo comune divisore è costante, il risultante
esatto è diverso da zero. La campata opposta esclude quindi il testimone,
anche se le derivate non permettono la contrazione di Newton. Il controllo
usa solo coefficienti esatti, resta entro il grado 12 e lascia invariati i
limiti di topologia, suddivisione e confronto.

| Punto | Grado e tipo della giunzione valida | Campate vicine stazionarie |
| --- | --- | ---: |
| 15 | 9 polinomiale | 28 |
| 16 | 10 razionale | 30 |
| 17 | 11 polinomiale con nodo semplice | 28 |
| 18 | 12 razionale | 30 |
| 19 | 12 polinomiale con nodo semplice | 30 |

Le cinque unioni valide passano da inconcludenti a coperte in entrambi gli
ordini. Le dieci selezioni con una fessura reale restano escluse dalla
certificazione. Nel caso razionale di grado 12, il Wrap pubblico emette
una faccia valida. L'audit con frazioni esatte conferma due possibili
parametri per il contatto nella sezione e che nessuno dei due coincide con
il punto testimone. Restano aperti i casi con coefficienti intervallari,
il grado perso modulo il primo e le campate oltre il grado 12.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressioni](../kernel/tests/test_surface_mapping.cpp).

#### Taglia nello schizzo — contatti degli estremi

Prima del fix, Taglia perdeva l’identità dell’elemento che aveva prodotto
l’intersezione. Il nuovo estremo poteva coincidere geometricamente con
l’interno di un’altra entità e risultare libero per il risolutore. Il
comando ora conserva il riferimento di intersezione. Quando incontra un
punto esistente dell’entità usa **Coincidente**. All’interno del tratto
crea **Punto sull’entità** sulla geometria limitata, compresi i lati di un
poligono. Le coincidenze escludono i poli interni delle NURBS. L’opzione
di snap non influenza i vincoli creati da Taglia.

La riproduzione geometrica usa quattro cerchi di diametro 200 mm con
centri a 90 mm dall’origine. I contatti riguardano il nuovo arco e le due
curve adiacenti. La serie mista di cerchi e archi ricade nel limite
preesistente della ripetizione associativa quando cambia il tipo di una
sua entità. La prova verifica separatamente il contatto e la sua
persistenza nel `.prt`. Nei test della stessa area è stata aggiornata
l'asserzione sul formato corrente dell'ellisse a quattro estremi. Le
prove storiche usano i dati realmente codificati nei formati 69 e 70.

Build Linux Release dell'app e del runner completate. Passano tutte le
nove suite mirate, comprese le tre di mapping del kernel, RenderMetrics,
pannelli, strumenti e riferimenti di schizzo, Taglia dell'ellisse ed
ellisse a quattro estremi. La prova dei pannelli usa Qt offscreen.
Mappa architetturale rigenerata e verificata con 881 file e 12.850
relazioni, senza errori AST.

[Comando](../cad_sketch_edit.cpp) · [Risolutore](../cad_constraints.cpp) ·
[Prove di schizzo](../tests/test_viewport.cpp).

#### Taglio ripetuto e contorno esterno di `taglio.prt`

Il file contiene quattro cerchi Ø200 mm in una ripetizione circolare e
un segmento di costruzione. Dopo tagli successivi, un contatto esatto
tra l’interno di un arco e l’estremo di un altro risultava presente in
un solo ordine degli operandi. La rappresentazione razionale poteva
perdere la radice all’estremo dopo l’arrotondamento. Il kernel verifica
ora gli estremi anche sulle curve del tratto originale, con la stessa
tolleranza geometrica. La regressione verifica i due ordini e il rifiuto
di un estremo separato oltre tolleranza.

La stessa sequenza ha mostrato che una ripetizione mista poteva riattivare
il vincolo quando tutte le entità diventavano archi, spostando i tratti
rifilati. Un taglio locale sgancia la copia modificata. Un taglio della
sorgente libera le sue copie, preservando eventuali altre sorgenti della
stessa serie. La riproduzione sul documento arriva al contorno esterno in
22 tagli, con tutti i passaggi accettati dal risolutore.

La copia `taglio-contorno-esterno.prt` contiene un unico contorno chiuso
di quattro archi e nessun foro. Mantiene la ripetizione simmetrica e il
segmento preesistente come costruzione. Riapertura ed estrusione di
prova a 1 mm producono un solido a sei facce. L’area del contorno è
88.485,406 mm². L’originale è identico alla copia di ingresso congelata.

[Intersezione](../kernel/fk_intersect.cpp) · [Taglia](../cad_sketch_edit.cpp).

#### Altri dieci punti dopo `taglio.prt`

| Punto | Esito |
| --- | --- |
| 1. Clic esatto all’incrocio | Rilevata l’eliminazione dell’intero segmento con un solo incrocio. Anteprima e conferma ora scelgono il tratto nel verso crescente del parametro. |
| 2. Quota sull’estremo conservato | Quando restano due pezzi, il riferimento all’estremo finale segue il secondo tratto. Resta da valutare se le due porzioni di un arco debbano condividere anche centro e raggio. |
| 3. Contatto sul supporto diviso | Taglia e Spezza aggiornano un vincolo Punto sull’entità al secondo pezzo quando il primo non lo soddisfa e il secondo lo contiene. |
| 4. Asse di Rivoluzione eliminato | La rimozione dell’asse esplicito conserva la sentinella di riferimento mancante. Gli assi del piano scelti esplicitamente conservano il loro significato. |
| 5. K10.6, giunto polinomiale di grado 9 | Tracce vicine stazionarie con un residuo di grado ridotto modulo il primo. La giunzione valida passa in entrambi gli ordini. La fessura resta esclusa. |
| 6. K10.6, giunto razionale di grado 12 | Stesso esito per entrambi gli ordini. Il Wrap pubblico costruisce una faccia valida. |
| 7. K10.6, giunto di grado 12 con nodo | Stesso esito per supporto con nodo semplice e carta ruotata. |
| 8. Indici delle curve e riferimenti esterni | Rilievo aperto da sorgente. Taglia compattando le curve restituisce soltanto la mappa dei segmenti. Un riferimento associativo può leggere l’indice di una curva vicina. Sono coinvolti anche percorsi espliciti Sweep/Loft, sorgenti della Spline ponte ed Elica. |
| 9. Ruolo dei punti dopo una conversione | Rilievo aperto da sorgente. Con Ellisse → NURBS il punto 0 può diventare un estremo al posto del centro, anche quando la curva conserva il suo indice. Serve una corrispondenza esplicita dei ruoli o la diagnosi del riferimento mancante. |
| 10. Genealogia dei fianchi di estrusione | Rilievo aperto da sorgente. Eliminare una costruzione può cambiare i nomi `side.Ln` lasciando il profilo invariato. Il risolutore può riagganciare il nome a un altro fianco planare. |

Il controllo K10.6 usa i due residui come forme omogenee. Se almeno un
coefficiente direttivo si conserva, esclude il punto all’infinito e
verifica che i polinomi ridotti siano coprimi nella carta finita.
Restano inconcludenti la perdita di grado di entrambi i residui e i
coefficienti disponibili soltanto come intervalli. Le prove isolate
conservano anche i contatti esatti a 0, 1, 1/3 e 2/3.

Build Release Linux e sette suite distinte passate in questo giro,
inclusa la nuova regressione agli estremi delle coniche. Mappa
architetturale aggiornata e ricontrollata. La sequenza sul file reale
termina anche sulla build finale con un solo contorno di area identica.

[Editing schizzo](../cad_sketch_edit.cpp) · [Asse di rivoluzione](../forgeCad2026_viewport_sketch.cpp) ·
[Certificatore K10.6](../kernel/fk_mapping_trim_witness.cpp) ·
[Genealogia](../cad_forge.cpp) · [Risoluzione per nome](../cad_topology_ref.cpp).

#### Dieci verifiche sui riferimenti a valle dello schizzo

| Punto | Esito |
| --- | --- |
| 1. Compattazione delle curve con Taglia | La mappa vecchio→nuovo segue le curve superstiti e marca le rimosse. Il commit del viewport la applica insieme alla mappa dei segmenti. |
| 2. Scomposizione del poligono | Taglia compone la mappa dell’esplosione con quella del lato eliminato. Estendi e Spezza riportano la mappa delle curve al chiamante. |
| 3. Modifica di una ripetizione di curve | Le nuove copie compaiono dopo la rinumerazione delle entità preesistenti. Il viewport distingue il ricalcolo parametrico dal rifacimento delle istanze anche negli schizzi senza segmenti. |
| 4. Proprietario stabile e riferimenti Ponte | Si usa lo `storyId` quando presente e si riallinea l’indice operativo. I visitatori coprono anche le sorgenti della Spline ponte 3D e quelle degli strumenti di superficie. |
| 5. Catena Sweep esplicita | Gli indici conservati vengono traslati. Se manca un componente, il percorso resta una selezione esplicita mancante. Anche il pannello e l’anteprima aspettano una nuova selezione. |
| 6. Guida Loft esplicita | Un’interruzione mantiene la voce e lo schizzo proprietario nell’ordine delle guide, così il risolutore segnala il percorso mancante. Vale anche per il sottoinsieme usato dalla diagnostica. |
| 7. Base Elica e pulizia dei riferimenti | La base esplicita da schizzo è protetta dalla pulizia, viene rinumerata e segnala l’eliminazione. La scelta automatica è ancora rappresentata dai valori legacy negativi. I riferimenti mancanti usano gli interi già presenti nel `.prt`. |
| 8. K10.6, doppia perdita modulare nel grado 9 | Con il secondo primo la giunzione valida passa in entrambi gli ordini. La fessura resta esclusa. |
| 9. K10.6, doppia perdita nel grado 12 razionale | Stessi controlli sui due ordini, più una faccia valida dal Wrap pubblico. |
| 10. K10.6, doppia perdita nel grado 12 con nodo | Stessi controlli con nodo semplice e carta ruotata. |

Il sottoinsieme esplicito con un indice eliminato usa una sola sentinella
nel vettore del tipo mancante. Anche i lettori che saltano gli indici
invalidi evitano così di costruire su uno schizzo intero o su una catena
parziale. Il ritorno alla selezione automatica richiede una nuova scelta.
Restano aperti i cambi di ruolo dei punti nello stesso indice di curva e
la genealogia B-rep dei fianchi quando gli indici sorgente scivolano.

Il certificatore riprova con il primo 1.000.033 soltanto dopo la perdita
simultanea dei coefficienti direttivi modulo 1.000.003. Il secondo
calcolo deve certificare autonomamente l’assenza di radici comuni. I
contatti esatti e i coefficienti disponibili soltanto come intervalli
conservano il comportamento conservativo. La prova isolata confronta
1.740 riduzioni con frazioni esatte.

Passano le sette suite integrate di schizzo, mapping e compatibilità dei
riferimenti e la suite separata Sweep. Nei due giri sono passate dieci
suite distinte. Il round-trip conferma le sentinelle nel `.prt` corrente.
La mappa finale è verificata con 881 file e 12.853 relazioni, senza
errori AST.

[Editor](../cad_sketch_edit.cpp) · [Commit dello schizzo](../forgeCad2026_viewport_sketch.cpp) ·
[Pulizia e rimappatura](../cad_sketch_reference_usage.cpp) ·
[Certificatore K10.6](../kernel/fk_mapping_trim_witness.cpp).

### Memoria del viewport su Wayland e cambi di scheda

Sulla Quadro RTX 3000 con Qt 6.12.1, l’interposizione su glibc attribuisce 5.998.352 dei 6.030.112 byte di crescita tra il quarto e il 1.024° ciclo di creazione e distruzione di un viewport in una finestra indipendente. Sono 5.552.240 byte netti nelle librerie Qt e 446.160 nel driver NVIDIA. Restano 31.760 byte al di fuori della contabilità del tracciatore. Il principale sito Qt coincide con il percorso della cache dei glifi usata per il testo OpenGL. Un widget Qt indipendente con i due font delle etichette riproduce una crescita di 5.892.624 byte. La tabella di tracciamento occupa 8 MiB fissi. Queste misure descrivono blocchi ancora allocati nel processo. Non misurano la raggiungibilità dopo la chiusura dell’applicazione.

Le schede 3D caricano i documenti sul medesimo viewport. La prova ha alternato due documenti in memoria con un parallelepipedo (12 triangoli) e una sfera (4.360 triangoli). In 1.024 cambi di documento sono rimasti lo stesso contesto OpenGL e una sola voce nella cache di disegno. Dopo i due fotogrammi di avvio è stato verificato un fotogramma per cambio. Tra i cambi 384 e 1.024 la mappatura NVIDIA residente resta a 24.204 KiB. Due esecuzioni danno rispettivamente +1.640 e +412 KiB di memoria residente del processo e +523.072 e +559.584 byte di blocchi glibc in uso. Il principale sito di allocazione in Wayland pesa circa 440 kB in entrambe, seguito dal driver. Nella replica due secondi di normale ciclo eventi senza ridisegni lasciano invariata la memoria residente e liberano 272 byte dell’heap. La durata del residuo oltre la vita del viewport e il comportamento su altri driver restano da verificare. [Gestione delle schede](../forgeCad2026_gui.cpp)

Sono state provate due alternative nello stesso ambiente. Disegnare le sei etichette di assi e piani da immagini raster porta la crescita dell’heap da 5.941.968 a 312.976 byte, ma la memoria residente finale passa da 240.816 a 242.456 KiB e alcune lettere si spostano di circa un pixel. La condivisione globale dei contesti conserva l’immagine nei confronti al 100% e al 150%, ma nelle finestre indipendenti al ciclo 1.024 la VRAM residua passa da 1 a 13 MiB. L’applicazione mantiene la modalità di disegno precedente. [Etichette del viewport](../forgeCad2026_viewport_render.cpp)

La build Linux Release finale comprende applicazione e test. Sono passate tutte le 16 suite selezionate, dieci del CAD e sei del kernel, e 13 prove mirate con i moduli del Wrap strumentati per controllare memoria, perdite e comportamento indefinito. Il pannello è stato esercitato anche su Wayland con OpenGL. Il confronto con la versione precedente riproduce quattro ricostruzioni evitabili del B-rep e la differenza di provenienza fra due stadi che condividono la geometria. Nella versione integrata l’identità del solido, la risoluzione e i nomi delle facce coincidono con gli esiti attesi. La mappa dei sorgenti è aggiornata e sono state verificate 16 chiamate dei percorsi interessati.

### Aggiornamento tavola 2D con schizzi associativi

La freccia **Aggiorna dal .prt salvato** rilegge il modello e verifica
l'impronta della definizione. Se il modello è cambiato, il confronto
prova anche le impronte storiche. L'ultimo tentativo con il formato 53
propagava al comando il rifiuto dell'encoder per i riferimenti
associativi degli schizzi, disponibili dal formato 57.

L'impronta corrente rimane obbligatoria. Un tentativo storico
inapplicabile equivale a un'impronta diversa. Per la copia di lavoro,
l'aggiornamento può quindi ricalcolare la geometria della tavola e
salvare la nuova impronta. La verifica dell'UUID e dell'impronta di
uno snapshot archiviato continuano a essere applicate.

Il test apre una tavola con una quota da 10 mm, salva sul modello
temporaneo una dimensione di 14 mm e aggiunge un riferimento
associativo da uno schizzo all'altro. La stessa azione della freccia
riproduce il messaggio del formato 53 con il codice precedente.
Con la correzione misura 14 mm, permette di salvare e riaprire la
tavola e verifica che il file sorgente conservi i suoi byte.

[Confronto delle impronte](../cad_drawing_file.cpp),
[regressione della freccia](../tests/test_linked_drawing.h).

### Raccordo e riordino della storyboard

Dopo la modifica di un raccordo intermedio, la riga resta selezionata.
Il nuovo Raccordo o Smusso risolve quella riga al risultato attivo del
corpo alla maniglia. La modifica di una lavorazione esistente riapre
la sua base storica. La regressione verifica tre raccordi, la scena
all'apertura, il predecessore dell'anteprima e il riuso del B-rep alla conferma.

Il riordino ricollega le basi implicite, invalida gli stadi spostati
e propaga le variazioni degli operandi. In una prova con un B-rep
ancora marcato come riutilizzabile, il riordino precedente conservava
la geometria che includeva già il raccordo passato a valle. La prova
misura il volume dello stadio spostato, controlla il ricalcolo del
terzo raccordo, la conservazione di un corpo indipendente e l'Undo.
Con maniglia anticipata, i raccordi coinvolti dopo di essa si calcolano
quando l'utente la avanza. Release Linux ricompilata e 11 regressioni
mirate superate, oltre alla prova nel viewport Wayland. La prova
separata di conferma mentre l'anteprima è
ancora in corso riproduce un fallimento già presente nel codice precedente.

Il file del Desktop «Senza nome.prt» riproduce un secondo difetto con
raccordi adiacenti. Raccordo 3 da 0,5 mm era già collegato a Raccordo 4
da 0,3 mm. La propagazione tentava di raccordare anche la continuazione
tra i fianchi cilindrici più piccoli. Al fallimento la costruzione
ripartiva da Raccordo 2 e invertiva le due operazioni. Il kernel ora
arresta la propagazione automatica al collasso dell'offset cilindrico
e ritaglia sul corpo corrente il raccordo dello spigolo scelto.
Il volume passa da 43,783233 mm³ nell'ordine 2 → 3 → 4 a 43,792565 mm³
nell'ordine 2 → 4 → 3. Riaprendo il file precedente, la cache geometrica 20
permette di rigenerare solo Raccordo 3. Dopo un nuovo salvataggio e la
riapertura, portare solo Raccordo 4 a 0,25 mm cambia il volume finale in
43,852723 mm³. Il kernel verifica un unico solido valido in entrambi i casi.
Passano le nove regressioni mirate su raccordi, smussi, storia e cache.

La successiva verifica locale sullo stesso documento ha individuato una
faccia piana triangolare (F20) alla stazione Y = −5,501678 mm. Il controllo
di chiusura e il volume sopra riportati ammettevano quella linguetta. Il
bordo da 0,3 mm arriva a Y = −5,801678 mm. Per uno spigolo rettilineo
convesso tra piani il kernel ora individua il piano tangente comune ai
fianchi cilindrici terminali e rifila il nuovo raccordo contro di essi.
Controlla l'ingombro del solo tratto aggiunto rispetto alle altre facce.

Nell'ordine 2 → 4 → 3 rimangono 21 facce, con due intersezioni tra i
cilindri da 0,5 e 0,3 mm. Il volume è 43,787244 mm³. A Y = −5,52 mm
il punto (X = −1,04, Z = 0,12) passa dal materiale al vuoto e il punto
adiacente (X = −0,98, Z = 0,13) resta nel materiale. Riaprendo il file
del Desktop o la sua copia cache 20 si rigenera soltanto Raccordo 3.
La copia cache 21 riusa il risultato. Con Raccordo 4 a 0,25 mm il volume
diventa 43,847912 mm³. Entrambi hanno una sola shell, controlli geometrici
e incroci dei loop superati e zero facce non triangolate.
Il caso di riferimento 1476/B175 ha anche rivelato che il blocco della
propagazione a raggio uguale troncava un contorno di 46 spigoli. Se
l'arco tra cilindro e piano normale ha lo stesso raggio del raccordo,
il centro è fisso e la superficie generata è sferica. La catena ora
prosegue lungo questo arco. Il controllo del volume asportato con
raggi di 4 e 7 mm passa sul corpo di riferimento. La suite filtrata
`Blend` è stata rieseguita sulla build finale, con 63 test su 63 superati.

[Raccordo e Smusso](../forgeCad2026_viewport_selection.cpp),
[riordino](../forgeCad2026_viewport_document.cpp),
[regressione](../tests/test_fillet_selection_review.h).

### K10.6 — Riuso della prova sulle fin

In `mapBody`, ogni fin NURBS certificata veniva verificata una seconda
volta dopo l'assemblaggio, con lo stesso bordo 3D, la stessa superficie,
la stessa SP-curve, lo stesso intervallo e lo stesso budget. La
certificazione iniziale contribuisce già allo scarto massimo dichiarato.
Ora la pubblicazione verifica l'identità degli oggetti, le tolleranze,
l'intervallo, il verso, la genealogia e la cardinalità delle fin. Per le
fin planari rimane la verifica alla tolleranza effettiva del B-rep.

Misure Linux Release, mediane di cinque esecuzioni alternate per caso.
Le chiamate di verifica esterne al comando nei test sono incluse nei
tempi e nei conteggi totali. Il conteggio della colonna centrale indica
solo le chiamate eseguite dal Wrap.

| Appoggio | Certificazioni nel Wrap | Tempo nelle certificazioni del test | Tempo totale del test |
| --- | ---: | ---: | ---: |
| Cilindrico | 96 → 48 | 135,75 → 80,78 ms | 151,04 → 96,01 ms |
| Quadratico | 96 → 48 | 4,15 → 2,53 ms | 348,65 → 335,89 ms |
| Razionale | 16 → 8 | 2,25 → 1,37 ms | 9,67 → 8,68 ms |

Si sono confrontati il B-rep serializzato, tutte le origini della
genealogia e lo scarto in formato esadecimale. I sei file risultano
identici prima e dopo. Le verifiche indipendenti sui B-rep emessi
coprono 24, 24 e 4 fin. Il controllo che rifiuta la fin affine oltre
budget conserva l'esito. Release Linux ricompilata e 8 suite CTest
mirate superate, incluse le prove multifaccia.

[Codice del Wrap](../kernel/fk_surface_mapping.cpp),
[verifica delle fin emesse](../kernel/tests/test_mapping_nonplane_validation.cpp).

### K10.6 — Campate attive e budget del Wrap multifaccia

Il ramo non lineare addebitava tutte le campate V prima di filtrare
quelle lontane dalla proiezione. Per un appoggio con Y = V verificato,
una ricerca binaria limita ora l'iterazione alla proiezione della
sorgente. Le campate ai due lati di un nodo coincidente con il limite
rimangono incluse. Il residuo usa un polo della campata corrente come
origine comune. Nel caso di prova, il primo polo della superficie era
a circa 9 m dal contatto e allargava gli intervalli anche dopo avere
escluso le campate estranee.

Su due pannelli piani da 9.002 campate V ciascuno, il limite di 16.384
unità veniva esaurito anche se l'immagine bicubica rispettava il
budget geometrico di 0,00000002 mm. La sola selezione delle campate
attive esauriva ancora il lavoro. Con l'origine locale, l'immagine
piana viene certificata con 136 unità in entrambi gli ordini dei
pannelli, anche quando la proiezione si chiude sui nodi. L'immagine
traslata di due volte il budget viene rifiutata con un testimone
all'interno della campata. Il budget resta 16.384. La Release Linux
è stata ricompilata e passano 6 suite CTest di Wrap, Offset e Spessore.

Nelle due suite strumentate prima della correzione sono state eseguite
330 prove continue multifaccia, di cui 137 dal comando pubblico e le
altre direttamente dai test. Nessuna esauriva il budget. Fra le 137
chiamate del comando, 86 risultavano certificate, 36 arrivavano al
controllo campionato e 15 restituivano `Failed`. Di questi 15 esiti,
13 avevano un testimone oltre tolleranza e tutti attivavano un nuovo fit.
Questi conteggi riguardano le due suite, non la frequenza nei documenti
degli utenti.

Un caso pubblico aggiuntivo usa due pannelli razionali piani con tutti
gli intervalli V attivi. Con 60 campate per pannello sono state
addebitate 15.480 unità e l'immagine è certificata. Con 64 campate per
pannello si esauriscono tutte le 16.384 unità e il Wrap passa al controllo
campionato, che ammette il modello planare della prova. La nuova
verifica del piano comune risolve questo caso.

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressione con campate lontane](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Piano comune con campate attive

Quando gli appoggi hanno proiezione regolare e tutti i poli sono sullo
stesso piano di quota, il punto richiesto per una sorgente piana è
affine in coordinate fisiche. Il calcolo riusa il verificatore diretto
sulla griglia dell'immagine. La prova verifica almeno un contatto
interno certificato. Per rifiutare un residuo serve un testimone dentro
l'appoggio. La verifica separata della copertura continua a gestire i
vuoti e i rifili. Se il limite sull'immagine è inconcludente, il kernel
prosegue con il controllo delle campate degli appoggi e lo stesso
budget rimanente.

La regressione usa due pannelli razionali con 64 campate V attive
ciascuno e quota comune di 0,375 mm. Con offset 0, +0,25 e −0,25 mm,
prima la prova raggiungeva il limite di 16.384 unità e il comando
passava ai campioni. Ora il comando restituisce la certificazione
continua con 5 unità per caso. Le unità misurano il lavoro del
certificatore, oltre al quale rimane la validazione degli appoggi.
Su queste tre esecuzioni strumentate il tempo della prova continua
è passato da 36–53 ms a circa 2,2 ms. Un'immagine traslata di due volte
il budget viene rifiutata con un testimone, mentre lo spostamento
che porta tutta la sorgente fuori dagli appoggi resta senza certificato.

ForgeCAD Linux ricompilato. Passano la nuova regressione e 5 suite
CTest. Resta lo studio dei casi in cui appoggi curvi o una griglia
d'immagine molto fitta esauriscono il limite. Il chiamante distingue
ancora soltanto gli esiti di certificato, fallimento e non supportato.

[Verifica diretta](../kernel/fk_surface_mapping_bounds.cpp),
[prova delle 64 campate](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Griglia densa e quota quadratica comune

Sui pannelli complanari riconosciuti nel ramo non lineare, il punto
fisico richiesto dipende in modo affine dalle coordinate UV della
sorgente. Per un'immagine bicubica densa, i poli della mappa affine
nella stessa base sono le immagini delle ascisse di Greville. La
convessità della norma e la partizione dell'unità della base
permettono di limitare lo scarto con la massima differenza fra poli.
Le differenze sono calcolate con intervalli orientati verso
l'esterno. Un polo con scarto grande interrompe la prova dai poli e
lascia al percorso per campate la ricerca di un punto reale fuori
tolleranza.

Su appoggi curvi con sorgente piana, il passaggio diretto riusa
l'identità omogenea esatta di quota quadratica in coordinate fisiche.
La sostituzione viene verificata su tutte le campate di tutti gli
appoggi prima di controllare il risultato. La verifica richiede
ancora un contatto interno e la ricerca del residuo lavora sulla
superficie emessa. Le verifiche della copertura restano separate.

| Caso | Unità della prova prima | Unità della prova dopo |
| --- | ---: | ---: |
| Immagine ruotata a 128 × 64 campate, appoggi complanari | 16.378 | 8.781 |
| Due appoggi razionali con quota Y²/512, 64 campate per pannello | 16.384 | 5 |

I conteggi riguardano il residuo e vanno letti separatamente dalla
verifica delle carte e dell'identità di quota. In entrambi i casi è
stata verificata anche un'immagine con scarto doppio della tolleranza.
La prova curva verifica il comando Wrap su una lamina, il B-rep emesso
e lo scarto dichiarato. Le due regressioni falliscono sulla baseline.
ForgeCAD per Linux è stato ricompilato e 5 suite CTest sono passate.

Per le sole carte affini si applica anche la prova descritta
nel passo del 26 novembre. Restano le carte senza quota quadratica
comune e i casi senza prova dalla rete di controllo entro il budget.

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressioni](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Griglia densa con carte affini

Il percorso delle carte affini riusa la prova dai poli per una sorgente
piana rettangolare e appoggi complanari regolari su tutto il dominio
rifilato. Le coordinate fisiche X e Y vengono dalle carte già provate.
La prova richiede almeno un punto interno all'appoggio e un'immagine
che contenga l'intervallo da verificare. Se un coefficiente supera il
budget, il kernel prova il residuo sulla superficie effettiva in
quel punto. Il limite superiore su un coefficiente serve solo per la
certificazione e non per dichiarare uno scarto geometrico.

La regressione costruisce un'immagine bicubica con 128 × 64 campate.
Con sole carte affini, la baseline esauriva il budget per l'immagine
esatta, sia con offset normale di −0,25 mm sia a quota zero con
rotazione di 0,125 rad. Ciascuna delle due prove viene ora certificata
con 8.781 unità. Lo scarto doppio della tolleranza viene dimostrato
sulla superficie emessa con 6 unità. Le prove con una mappa non lineare verificano
gli stessi risultati nello stesso esercizio.

ForgeCAD Linux ricompilato. Passano la regressione e 5 suite CTest.
Il controllo rapido richiede appoggi planari con una quota comune.
Il passo successivo restringe il confronto ai poli attivi.
Restano gli appoggi curvi privi di una legge quadratica comune e le
finestre in cui i soli poli attivi esauriscono il lavoro.

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressione](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Poli attivi nella finestra UV

Il limite dai coefficienti del residuo ora considera solo le funzioni
base che sono attive nell'intervallo in U e in V. Una ricerca binaria
trova la prima campata a destra dell'estremo inferiore e l'ultima a
sinistra di quello superiore. La continuità posizionale della bicubica
validata consente di includere anche gli estremi della finestra.
Il costo viene stimato sul prodotto dei soli indici attivi.

Il riproduttore contiene 51.541 poli e 9.801 influenzano la finestra.
I poli esterni cambiano quota di 0,001 mm senza influenzare il tratto
verificato. La baseline esaurisce 16.384 unità. Il certificatore ora
completa la prova con 9.805 unità, comprese le verifiche del contatto.
La prova include nodi tripli ai due margini in V e controlla la quota
anche sugli estremi. Un rilievo sulla prima colonna di poli attivi
produce un residuo fuori tolleranza e viene rifiutato. Un confronto
aggiuntivo su 5.000 finestre a nodi semplici e ripetuti ha verificato
gli indici contro il criterio di intersezione dei supporti B-spline.

ForgeCAD Linux ricompilato. Passano la regressione e 5 suite CTest.
Il passo successivo gestisce anche la finestra attiva più fitta del budget adattivo.

[Limite dai poli](../kernel/fk_surface_mapping_bounds.cpp),
[regressione](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Scansione lineare delle griglie attive

Per appoggi piani a quota comune, i contributi in U e V vengono
precalcolati una volta per indice. Si scorre la rete di controllo
attiva accumulando il massimo scarto quadratico con intervalli
arrotondati verso l'esterno. Il limite finale usa una sola radice.
La scansione lineare usa il limite già previsto di 100.000 poli
dell'immagine. Il budget adattivo di 16.384 unità conta le ricerche
di contatto, le prove puntuali e le operazioni per campata.

La regressione ruota una sorgente piana e applica un offset di
−0,25 mm su due appoggi complanari. I 25.545 poli sono tutti attivi.
Prima il percorso per campate richiedeva più del budget e si fermava
dopo 16.375 unità. Ora la prova continua scorre
25.545 poli e usa 4 unità adattive per trovare
un contatto interno. Il controllo con uno scarto doppio della
tolleranza viene rifiutato sulla superficie. Un rilievo sull'ultimo
polo viene rifiutato dopo 7 unità adattive,
valutando lo scarto in un punto interno al suo supporto.

ForgeCAD Linux ricompilato. Passano la regressione e 5 suite CTest.
Restano fuori dal percorso diretto le griglie senza una prova dai
coefficienti e gli appoggi curvi privi di una quota quadratica comune.

[Scansione dei poli](../kernel/fk_surface_mapping_bounds.cpp),
[regressione](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Quote quadratiche distinte su appoggi adiacenti

Con sorgente piana, il percorso diretto riusa la prova dei tasselli
polinomiali anche quando una sola legge quadratica non descrive
tutti gli appoggi. Verifica le impronte rettangolari, la copertura,
la quota e il gradiente alle giunzioni. La proiezione affine delimita
la parte di ogni campata dell'immagine che può ricadere nella
rispettiva impronta. I box inconcludenti vengono suddivisi in locale.
La continuità verificata alla giunzione estende il limite ai bordi
comuni. Un tassello che tocca una campata soltanto sul bordo non
richiede suddivisioni. Il tentativo diretto ha un proprio budget. Se è inconcludente, il controllo per campate dei
carrier riparte con il budget ordinario.

La regressione usa due parabole con coefficienti diversi, tangenti
sul bordo comune, e carte razionali con 256 campate in V sui
pannelli interi. Verifica la giunzione semplice, quella a T e
l'inversione dell'ordine degli appoggi. Nelle quattro combinazioni
il percorso precedente esauriva il budget dopo 16.366–16.376
unità. La prova diretta ora certifica l'immagine in 18–28
unità e rifiuta la curvatura alterata tramite un punto interno in
16–25 unità. I conteggi si riferiscono al residuo e
alle verifiche delle impronte e delle giunzioni nel percorso diretto.

Su una variante con una sola campata per appoggio, il comando Wrap
produce una lamina con una faccia e B-rep valido. Il carrier generato
è certificato con limite superiore 1,36e−08 mm su un budget
di 2e−08 mm in 460 unità. Il risultato
riporta uno scarto complessivo di 4,95e−08 mm.

ForgeCAD Linux ricompilato. Passano la regressione e 5 suite CTest.
Il passo seguente estende la famiglia a [leggi di quota cubiche](#k106--quote-cubiche-su-carte-razionali-adiacenti).
Restano le giunzioni per cui il ritaglio rettangolare conservativo
è troppo largo.

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressione](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Quote cubiche su carte razionali adiacenti

Per sorgenti piane, la prova diretta ammette una legge cubica
comune oppure leggi cubiche distinte su appoggi adiacenti. La
ricostruzione della legge fisica ammette carte native cubiche
entro il limite esistente dei prodotti omogenei. La legge deve
superare la sostituzione esatta in ogni campata. Per le leggi
distinte si applica anche il controllo di copertura e di
continuità della quota e del gradiente alle giunzioni.

La regressione usa due appoggi con Z proporzionale a X³, con
coefficienti diversi e 256 campate in V per appoggio. La carta
razionale riparametrizza X. Provati entrambi gli ordini di
selezione. La versione precedente esaurisce il budget della
prova continua dopo 16.375–16.377 unità
nei due casi validi. Il percorso diretto certifica entrambi in
16 unità e dimostra lo scarto
della curvatura alterata in 16–17
unità. Questi conteggi si riferiscono al residuo e alla prova delle
impronte e delle giunzioni.

Con una campata per appoggio, il comando Wrap genera una lamina
con una faccia e B-rep valido. Il limite certificato sulla superficie
generata è di 1,2e−09 mm, entro il budget di
2e−08 mm. ForgeCAD Release Linux ricompilato
e 5 suite CTest del kernel superate.

Il passo seguente estende la prova alle [leggi quartiche](#k106--quote-quartiche-su-carte-razionali-adiacenti).
Restano le giunzioni per cui impronta, copertura o residuo sono inconcludenti.

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressione](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Quote quartiche su carte razionali adiacenti

Il certificatore per sorgenti piane ora prova anche una legge
fisica del quarto grado, comune o distinta fra gli appoggi. La
sostituzione esatta su ogni campata e il controllo di copertura e
continuità riusano le operazioni del caso cubico. Il limite dei
prodotti omogenei e il budget di suddivisione restano quelli
del kernel.

La regressione usa una quota proporzionale a X²Y², con coefficienti
diversi tra i due appoggi. Le carte razionali hanno grado 2 sui
due assi e 256 campate in V per appoggio. Il grado totale quattro
deriva dal prodotto delle due coordinate quadratiche. L'immagine
bicubica può quindi rappresentare la legge ovunque. Nei due ordini
di selezione, il percorso precedente esauriva il budget dopo
16.376–16.380 unità. Il percorso diretto
certifica entrambi in 22 unità e
rifiuta la variante fuori tolleranza in
20–21 unità.

Con una campata per appoggio, il comando Wrap genera una lamina
con una faccia e B-rep valido. Il certificatore verifica la superficie
generata con un limite superiore di 8,14e−09 mm, entro il
budget di 2e−08 mm, in 26 unità.
ForgeCAD Release Linux ricompilato. Passano 5 suite CTest del kernel.

Il passo seguente copre le [leggi quintiche](#k106--quote-quintiche-e-grado-effettivo).
Restano le giunzioni per cui il residuo o la copertura non sono dimostrabili.

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressione](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Quote quintiche e grado effettivo

Per una sorgente piana il percorso diretto riconosce anche
leggi di quota del quinto grado. Le coordinate omogenee
riducono il grado soltanto dove i coefficienti superiori sono
esattamente nulli. Il sistema include tutte le potenze presenti
sui due lati dell'identità. Il limite di grado 12 per asse nei
prodotti omogenei resta invariato.

La verifica di ogni campata costruisce i termini effettivamente
presenti nella legge ricavata. Prima venivano sviluppati anche
termini con coefficiente nullo. Su una griglia fitta, alcuni di
questi prodotti non erano rappresentabili esattamente in double
e bloccavano la prova prima che venissero moltiplicati per zero.

La regressione usa due appoggi adiacenti con quote proporzionali
a X³Y² e coefficienti diversi. Le carte hanno grado nativo 3 × 2,
256 campate in U e una riparametrizzazione razionale in V. Il
controllo esatto si ferma al budget con il codice precedente nei
due ordini, dopo 16.359–16.380 unità adattive.
Ora usa 24 unità nei casi validi e
trova lo scarto effettivo della variante errata in
22–23 unità adattive. Questi conteggi
riguardano il residuo e la giunzione dopo il riconoscimento delle
carte, a cui si aggiunge la verifica algebrica delle campate.

Con una campata per appoggio il comando Wrap genera una lamina
valida a faccia unica. Il limite di scarto certificato sulla
superficie emessa è 8,8e−10 mm, entro il budget di
2e−08 mm, con 20 unità adattive.
ForgeCAD Release Linux ricompilato. Passano 5 suite CTest del kernel.

Rimane il limite dei prodotti effettivi e possono restare
inconcludenti la copertura o lo scarto delle giunzioni. Per il
caso successivo, vedere la [prova sestica](#k106--quote-sestiche-su-carte-razionali-adiacenti).

[Certificatore](../kernel/fk_surface_mapping_bounds.cpp),
[regressione](../kernel/tests/test_mapping_global_validation.cpp).

### K10.6 — Quote sestiche su carte razionali adiacenti

Il limite diretto per la sorgente piana ora usa lo stesso massimo
algebrico del modello di quota. Nelle carte Möbius cubiche
`X`, `Y` e `W` possono condividere il fattore positivo
`F = w₀(1+kt)²`, mentre la quota omogenea `Z` può non contenerlo.
La divisione polinomiale verifica esattamente i resti. La prova
riduce solo la proiezione e reinserisce `F` nell'identità di
quota verificata su ogni campata. Il limite dei prodotti omogenei
resta 12 per asse e il budget fisico della prova resta 2e−8 mm
nel riproduttore.

Due appoggi razionali adiacenti hanno leggi distinte proporzionali
a X³Y³ e 256 campate per appoggio. Prima della correzione la
regressione falliva sei verifiche. Ora certifica la superficie
corretta in entrambi gli ordini e rifiuta la perturbazione
oltre il budget. Con una campata per appoggio il comando
genera una lamina valida a faccia unica, con residuo certificato
entro la tolleranza. La Release Linux è ricompilata. Passano
le cinque suite mirate: mapping globale, UV, diagonale, non piano
e Sweep. La mappa conferma la chiamata attiva delle calotte a
`SweepSurfaceQuery::projection` dopo la rimozione del wrapper.
Restano le carte senza divisione esatta e le giunzioni fuori dal
perimetro di copertura.

### Spessore lungo tracce UV oblique e curve

La prova precedente a cinque campioni accettava sia la retta
obliqua sia la spline cubica UV con uno scarto di `2e-6 mm`
fra i campioni, a fronte di un budget di `1e-6 mm`. La regressione
ripete il picco anche nei due segni dell'offset e conserva il
controllo dei bordi isoparametrici.

La pelle e il supporto originale sono composti con la stessa
traccia UV. Le derivate naturali del supporto forniscono la
normale. La stima proiettata conserva la correlazione fra le
coordinate e limita il residuo con prodotti Bernstein univariati
fino al grado 48 per le cubiche e 64 per le quartiche. Il limite
di grado dei prodotti del certificato
di Wrap resta a 20. La regressione accetta una retta rifilata e
una spline rifilata corrette sul bordo pur con uno scarto di
oltre `0,09 mm` fuori traccia.

Quando un intervallo incontra troppe campate, il controllo
suddivide il parametro del bordo e confronta soltanto le coppie
di celle i cui intervalli nativi si sovrappongono. Un offset
esatto su 300 campate, rifiutato dalla prima versione, passa
entro il budget di lavoro.

Per le SP-curve razionali con pesi positivi la verifica conserva il
denominatore durante la composizione e usa un limite inferiore per
riportare lo scarto nelle coordinate fisiche. Riprodotto lo stesso
picco nascosto con una SP-curva quadratica a pesi disuguali. Verificata
anche una riparametrizzazione razionale esatta con supporto biquadratico
e pelle bicubica. Restano le SP-curve oltre il grado quattro,
i supporti fuori dalla famiglia e le prove che esauriscono il budget. Per le
famiglie non supportate rimane operativo il controllo campionato.

Una quartica UV polinomiale e una razionale lasciavano passare un
errore della pelle superiore a `1e-6 mm` fra i cinque campioni per
entrambi i segni dell'offset. La prova continua ora compone fino al
grado 24 e limita il residuo proiettato fino al grado 64. Il costo
per coppia di campate delle quartiche è doppio rispetto alle cubiche
entro il budget esistente. Il controllo riporta i coefficienti
binomiali oltre la precisione esatta di binary64 in intervalli.
La regressione respinge entrambi gli scarti e conserva i risultati
entro la tolleranza. Passa anche un offset esatto lungo una quartica
razionale rifilata con supporto biquadratico e pelle bicubica.
Un oracolo a frazioni esatte ha verificato 2.145 coefficienti
binomiali e 65 coefficienti di un prodotto Bernstein di grado 64,
con la sonda C++ compilata con UBSan. Superate le quattro suite
CTest di Spessore, riporto UV, limiti curva-superficie e Wrap.
ForgeCAD Release Linux ricompilato.

Su supporti a pesi variabili, il controllo campionato lasciava
passare lo stesso scarto fra campioni. Il certificatore mantiene
sia il denominatore della superficie di origine sia quello della
SP-curva. Compone la differenza in coordinate omogenee e ricava
la normale dalle derivate naturali con la regola del quoziente.
La prova richiede un limite positivo per i denominatori su
ciascun sottointervallo esaminato. La prima estensione richiedeva
un grado massimo `(4 + 5s)p`, con `s` somma dei gradi UV del
supporto e `p` grado della traccia. Entro il limite di 64 rientravano
rette su supporti fino al bicubico, quadratiche con `s <= 5`,
cubiche con `s <= 3` e quartiche su supporti bilineari.

La regressione verifica un supporto bilineare razionale con
retta obliqua e quartica razionale e un supporto biquadratico
curvo con traccia quadratica razionale. Nei due segni dell'offset
accetta i risultati entro la tolleranza e respinge lo scarto
nascosto ai cinque campioni. Superate quattro suite CTest su
Spessore, riporto UV, limiti curva-superficie e Wrap. ForgeCAD
Release Linux ricompilato.

Il prodotto vettoriale dei numeratori delle due derivate contiene
un fattore positivo pari al denominatore del supporto. La normale
usa il prodotto senza tale fattore. Il controllo di regolarità
applica comunque il limite inferiore del fattore al confronto con
le derivate naturali. Per uno spessore non nullo il grado massimo
scende a `(4 + 4s)p` per il prodotto proiettato. Questo prodotto
rientra nel limite di 64 per quadratiche fino al supporto bicubico,
cubiche con `s <= 4` e quartiche con `s <= 3`.

Nuove regressioni con tracce razionali su un biquadratico curvo
e una cubica UV, un supporto 2×1 e una quartica UV e un bicubico
curvo con una quadratica UV. Nei due versi lo scarto nascosto
viene respinto e passano gli offset entro tolleranza. L'identità
del prodotto vettoriale è stata verificata anche su 1.000 insiemi
di coefficienti razionali esatti. Passano quattro suite CTest
su Spessore, riporto UV, limiti curva-superficie e Wrap. ForgeCAD
Release Linux ricompilato.

Per le combinazioni in cui il prodotto proiettato supera 64,
il certificatore prova prima a racchiudere la normale in un cono orientato.
Mantiene la differenza fra pelle e supporto composta lungo la
stessa traccia e aggiunge una stima della variazione della normale
nell'intervallo. Il residuo e la normale richiedono separatamente
gradi al più 48 e 64. Rientrano quindi cubiche e quartiche anche
su supporti bicubici nativi non periodici a pesi positivi, con
pelle bicubica polinomiale. L'ampiezza del cono può richiedere
ulteriori suddivisioni quando la normale varia lungo il bordo.

Il vecchio controllo accettava scarti fra campioni per una cubica
e una quartica razionali su un supporto bicubico curvo. La nuova
regressione respinge gli scarti in entrambi i versi dello spessore,
conserva gli offset entro la tolleranza e include una normale
variabile lungo una quartica. Superate quattro suite CTest su
Spessore, riporto UV, limiti curva-superficie e Wrap. ForgeCAD
Release Linux ricompilato.

Con una quartica razionale sul supporto bicubico di un arco
cilindrico, la normale ruota di circa 2° lungo il bordo. La
versione con il solo cono respingeva una pelle entro tolleranza.
Quando il cono è insufficiente, la proiezione conserva la
correlazione fra pelle e normale e limita il residuo con
un prodotto fino al grado 112. I coefficienti binomiali sopra
grado 64 usano la ricorrenza di Pascal con arrotondamento verso
l'esterno. Il prodotto esteso è riservato a questa fase di
Spessore e viene addebitato al budget di lavoro esistente.
Restano possibili prove inconcludenti entro il budget.

La regressione accetta gli offset di +0,5 e −0,5 mm con
tolleranza di `1e-6 mm` e respinge la pelle perturbata.
La verifica con frazioni esatte e UBSan ha controllato 6.441
coefficienti binomiali e i 113 coefficienti di un prodotto
Bernstein di grado 112. Passano quattro suite CTest di Spessore,
riporto UV, limiti curva-superficie e Wrap. ForgeCAD Release
Linux ricompilato.

Con una quartica razionale su un arco cilindrico più ampio, la
normale ruota di circa 7°. Il limite proiettato precedente non
riusciva a dimostrare una pelle conforme. Il kernel verifica il
verso dell'offset con il prodotto scalare e separa lo scarto
trasversale da quello lungo la normale. Il primo è limitato
dal prodotto vettoriale fra spostamento e normale. Il secondo
usa il residuo tra le lunghezze al quadrato e un limite inferiore
alla proiezione assiale. Entrambi i prodotti restano entro il
grado 112 e usano il budget di lavoro esistente. La proiezione
precedente rimane disponibile nei casi inconcludenti.

La prova da circa 7° accetta gli offset di +0,5 e −0,5 mm con
tolleranza di `1e-6 mm` e rifiuta la pelle perturbata o nel verso
opposto. L'identità e il limite delle due componenti sono stati
verificati anche su 3.000 casi con frazioni esatte. Superate quattro
suite CTest di Spessore, riporto UV, limiti curva-superficie e Wrap,
oltre al controllo mirato del verso. ForgeCAD Release Linux
ricompilato.

La stessa quartica da circa 7° può essere percorsa con una
riparametrizzazione frazionaria che porta il rapporto fra i pesi
estremi a 131.072. Il limite precedente respingeva la stessa pelle
conforme in entrambi i versi. La nuova prova racchiude i rapporti
fra coefficienti di Bernstein dello stesso grado. Usa il
denominatore dello spostamento e una componente positiva della
normale per limitare lo scarto trasversale e il quadrato del
denominatore per lo scarto delle lunghezze. Gradi massimi e budget
restano quelli della prova precedente.

La regressione verifica la coincidenza del percorso in UV e
accetta gli offset di +0,5 e −0,5 mm a tolleranza di `1e-6 mm`.
Rifiuta la pelle perturbata anche con la parametrizzazione a pesi
molto diversi. Una prova esplorativa sullo stesso arco ruotato
conferma entrambi i versi anche con pesi più estremi. Un controllo
indipendente con frazioni esatte ha verificato verso e limiti
delle componenti su 2.720 punti. Superate quattro suite CTest del
kernel. ForgeCAD Release Linux ricompilato.

La verifica continua copre ora anche tracce di quinto e sesto
grado su supporti B-spline nativi fino al bicubico e pelle
bicubica polinomiale. La composizione per asse richiede grado
al più `3p` per una traccia di grado `p`, entro il limite 20
della base di Cox usata qui. Il residuo e la normale usano
prodotti fino al grado 96, la verifica finale fino al grado 168.
I prodotti più grandi hanno un costo crescente nel budget
esistente. La tolleranza geometrica resta quella del chiamante.

Il percorso precedente accettava una deformazione locale
tra i cinque campioni sulla quintica polinomiale e su quella
razionale. Le regressioni respingono lo scarto intermedio sulle
quintiche e sulla sestica razionale e accettano le pelli entro
`1e-6 mm` in entrambi i versi. La sestica razionale verifica
anche gli offset di ±0,5 mm con normale che ruota di circa 7°.
Il controllo con frazioni esatte e UBSan copre 14.365 coefficienti
binomiali e tutti i 169 coefficienti di un prodotto di grado 168.
Superate le quattro suite CTest di Spessore, riporto UV,
limiti curva-superficie e Wrap. ForgeCAD Release Linux ricompilato.

Il certificatore ricadeva sui cinque campioni per le copie
B-spline trasformate. Il percorso di Spessore escludeva inoltre
questi supporti ancora prima, durante il riconoscimento dei fori,
e la lamina riflessa si fermava con l'errore di spigolo vivo.
La prova continua riusa la base nativa e applica la trasformazione
ai coefficienti centrati e alle derivate con aritmetica intervallare.
Il prodotto vettoriale delle tangenti nel sistema finale mantiene
il verso naturale anche dopo una riflessione. Per il supporto
razionale la trasformazione agisce sulle componenti spaziali del
numeratore e delle derivate omogenee.

Le regressioni combinano riflessione, scala uniforme e traslazione
su un supporto polinomiale e uno razionale. Nei due versi
dello spessore accettano la pelle conforme e respingono lo scarto
tra i campioni, a tolleranza di `1e-6 mm`. La prova riguarda la
pelle risultante bicubica polinomiale nativa e i supporti
B-spline non periodici già coperti. Il riconoscimento delle
aperture accetta ora il supporto originale trasformato. La
regressione completa a 2 mm su una lamina riflessa con un bordo
UV cubico produce un solo solido a 23 facce, con tre aperture
passanti e controlli topologici e geometrici superati. Passano
quattro suite CTest del kernel. Eseguibile ForgeCAD Release Linux
ricompilato con il riconoscimento e il certificatore aggiornati.

Il ripristino dei fori richiede anche il limite continuo sul
residuo fra il bordo 3D e il supporto percorso lungo la SP-curva.
Prima il comando si fermava con un errore di cucitura su una
lamina riflessa anche con una traccia sestica conforme. Il
certificatore bordo/carrier ora copre tutti i gradi UV da uno
a sei, con prodotti di grado massimo 39, anche con bordo
cubico, traccia UV o supporto a pesi positivi. Il costo per
intervallo e per campata cresce oltre il terzo grado entro il
budget esistente. La costruzione privata del candidato conserva
le famiglie precedenti. Le nuove tracce sono verificate nella
parametrizzazione originale.

Le prove mirate accettano le tracce razionali conformi di grado
due, quattro, cinque e sei con un bordo cubico razionale e
respingono le tracce perturbate. La lamina riflessa con un
bordo UV sestico si ispessisce a 2 mm in un unico solido, conserva
la traccia sestica sulle due pelli e mantiene le tre aperture
passanti. Passano sette suite CTest, comprese Spessore, Cucitura,
giunzioni e Wrap. Eseguibile ForgeCAD Release Linux ricompilato.

Una riparametrizzazione frazionaria comune al bordo 3D e alla
SP-curva lasciava invariata la loro coincidenza ma poteva
esaurire le suddivisioni della prova di cucitura. Il residuo
usava un massimo per il numeratore e un minimo indipendente
per il denominatore. Il nuovo limite racchiude i rapporti
fra coefficienti omogenei corrispondenti nella stessa base di
Bernstein. Il calcolo per la selezione delle campate interseca
anche i rapporti UV con gli inviluppi già provati. In assenza
di coefficienti del denominatore strettamente positivi sul
sottointervallo, resta disponibile la stima della campata attiva.

Il riproduttore accetta lo stesso bordo riparametrizzato con
rapporto di pesi estremi pari a `2^121`, anche su un supporto
con più campate. La regressione respinge una deviazione
concentrata vicino all'estremo, invisibile ai cinque campioni
e superiore di oltre dieci volte alla tolleranza di
`8e-8 mm`. I limiti di lavoro e la tolleranza restano quelli
del chiamante. Passano sette suite CTest di Spessore, Cucitura,
riporto UV, giunzioni, limiti curva-superficie e Wrap. ForgeCAD
Release Linux ricompilato.

Con campate del supporto che hanno polinomi diversi, una
SP-curva razionale può attraversare la giunzione in un intervallo
di parametro troppo stretto per la suddivisione a metà. Sul
riproduttore conforme la bisezione si fermava alla profondità
24, pur spendendo soltanto 50 e 98 unità di lavoro nei due versi.
Il nuovo tentativo ricava dai pesi agli estremi una stima della
lunghezza parametrica in cui la curva lascia l'estremo meno
pesato. La stima sceglie il taglio. Entrambi gli intervalli
devono ancora superare il controllo continuo, con la stessa
tolleranza, profondità massima e dotazione di lavoro.

Con due campate quadratiche distinte e una traccia razionale
cubica, la prova raggiunge profondità 6 e usa 27 unità
di lavoro in ciascun verso. La regressione certifica lo
scarto entro `8e-8 mm` e respinge quello oltre il limite
anche quando i cinque campioni non lo rilevano. Passano sette
suite CTest mirate e ForgeCAD Release Linux è stato ricompilato.

Una campata stretta poteva far esaurire la suddivisione
anche per una SP-curva affine. Il suo polinomio veniva esteso
all'intero intervallo di parametro, molto più largo della
controimmagine della campata. Se quella prova è inconcludente,
il kernel inverte con intervalli le coordinate affini con
pendenza di segno dimostrato. Interseca i due limiti con
l'intervallo corrente e verifica il bordo, i suoi pesi e
la SP-curva sullo stesso intervallo ridotto. Scarta solo le
controimmagini dimostrate vuote e conserva i contatti puntuali.
Le sottrazioni esatte evitano di allargare inutilmente le
campate nel verso di percorrenza inverso.

Sul riproduttore con una campata di larghezza UV `2^-36`,
la bisezione arrivava alla profondità 24 dopo 119 unità di
lavoro e si fermava. Il ritaglio certifica in entrambi i versi
con 5 unità di lavoro e senza suddividere il tratto. La regressione
copre il bordo cubico polinomiale e razionale e respinge un
rilievo oltre la tolleranza di `1e-6 mm` anche quando i cinque
campioni lo mancano. Passano sette suite CTest del kernel e
ForgeCAD Release Linux è stato ricompilato.

Per le tracce UV non affini, il limite per campata usa le
disuguaglianze di ciascuna coordinata, moltiplicate per il
denominatore positivo nel caso razionale. L'inviluppo dei
coefficienti Bernstein delimita i parametri compatibili con
ciascuna disuguaglianza. Il loro intervallo comune racchiude
tutti gli attraversamenti, anche quando il tratto torna sulla
stessa campata. Il kernel restringe il parametro del bordo
e della traccia prima di ripetere la verifica del residuo. Se
l'intervallo resta troppo largo, la suddivisione separa i
passaggi. Il lavoro dei restringimenti viene addebitato al
budget esistente.

Su una campata larga `2^-26` in UV, passano nei due versi
una cubica polinomiale, una con due attraversamenti e una
razionale. La prova termina a profondità zero o uno e usa
da 12 a 33 unità di lavoro. La bisezione precedente arrivava
a profondità 24 dopo 97–119 unità. La regressione respinge
anche un rilievo oltre `1e-6 mm` soltanto al secondo passaggio,
invisibile ai cinque campioni. Su questi riproduttori passa
anche la larghezza `2^-27`. Con `2^-28` restano inconcludenti
la razionale e la traccia con due attraversamenti. Verificati
anche 23.760 punti con frazioni esatte per l'inclusione
nell'inviluppo. Passano sette suite mirate del kernel. ForgeCAD
Release Linux ricompilato.

Su supporti polinomiali con campate molto strette, i grandi
termini comuni dei poli si cancellavano troppo tardi nella
composizione e allargavano il limite del residuo. La composizione
ora usa la partizione di unità su ciascun asse. In omogenee la
somma delle basi è la potenza del denominatore UV. Il contributo
dei poli di riferimento si calcola con queste somme, mentre
le basi della singola campata moltiplicano le differenze dei
poli. Questo primo intervento riguardava i supporti polinomiali.

La regressione a larghezza UV `2^-36` respingeva tutti e sei
i casi conformi prima della correzione. Ora passano le tracce
polinomiali a uno e due attraversamenti e la razionale, ciascuna
nei due versi. Gli scarti oltre `1e-6 mm` restano respinti,
anche se compaiono solo al secondo passaggio e sfuggono ai cinque
campioni. La prova esplorativa sugli stessi casi passa anche a
`2^-48`. A `2^-50` le tracce razionali e quelle con due
attraversamenti restano inconcludenti in entrambi i versi.
Passano sette suite CTest, comprese le verifiche di Cucitura,
Wrap, booleane e Spessore con entrambi i casi Shower Head.
ForgeCAD Release Linux ricompilato e mappa architetturale verificata.

Per i supporti razionali si usa la stessa espansione anche
per il denominatore del supporto. Si calcolano le differenze
sulle coordinate omogenee e sui pesi originali. La positività
del denominatore nella campata attiva continua a seguire
dal minimo dei pesi originali. Nella regressione a larghezza
UV `2^-36` la verifica precedente rifiutava il bordo conforme
in entrambi i versi, con SP-curva cubica polinomiale e razionale.
Le quattro combinazioni ora passano. Il controllo rifiuta anche
un rilievo oltre `1e-6 mm` sulla campata attiva, verificato
sulla traccia e invisibile ai cinque campioni. La prova
esplorativa passa sullo stesso supporto anche a `2^-50`
e su un supporto con pesi non separabili a `2^-36`.
La variante in cui il fattore del peso lungo U passa da 5
a 2 entro la campata larga `2^-36` restava inconcludente in
tutti e quattro i casi conformi. L'identità algebrica è stata
verificata con frazioni esatte su 4.096 componenti omogenee.
Passano sette suite CTest, inclusi entrambi i casi Shower Head.
ForgeCAD Release Linux ricompilato e mappa architetturale verificata.

Sulla controimmagine ritagliata di una campata razionale,
se il residuo diretto è inconcludente, il kernel prova a
limitarlo sulle curve di controllo trasversali. Il punto
della superficie è una combinazione convessa di queste curve
sulla campata attiva. Le basi non negative dell'asse stretto,
moltiplicate per i denominatori positivi delle curve, danno
i coefficienti prima della normalizzazione. Se tutti i limiti
rispettano la tolleranza, la combinazione la rispetta. Ogni
curva usa aritmetica intervallare ed è addebitata al budget
esistente. Se il limite non basta, resta la suddivisione.

Il riproduttore con passaggio da 5 a 2 entro `2^-36` passa
sia lungo U sia lungo V, con SP-curve polinomiali e razionali
e nei due versi. Le otto perturbazioni oltre `1e-6 mm` restano
respinte anche quando i cinque campioni le mancano. Il caso
conforme usa da 14 a 16 unità di lavoro e le prove esplorative
passano anche con larghezza UV `2^-50`. Con il passaggio di
peso su entrambe le campate larghe `2^-36` e una traccia
diagonale che le attraversa simultaneamente, il certificato
restava inconcludente. Verificate con frazioni esatte 1.024
combinazioni convesse nei due assi. Le due regressioni mirate
passano con ASan, UBSan e LeakSanitizer sul modulo modificato.
Passano sette suite CTest, inclusi entrambi i casi Shower Head.
ForgeCAD Release Linux ricompilato e mappa architetturale verificata.

Quando entrambe le direzioni della campata sono strette, anche
la valutazione trasversale può amplificare gli arrotondamenti.
Il nuovo tentativo usa l'inviluppo cartesiano dei poli attivi.
Sulla campata il punto del supporto è una loro combinazione
convessa, anche con pesi variabili positivi. Il kernel confronta
quell'inviluppo con l'intervallo del bordo, conservando il
rapporto tra numeratore e denominatore per i bordi razionali.
Si usa il parametro ritagliato quando disponibile. Il tentativo
è addebitato al budget esistente.

Passano il riproduttore diagonale che attraversa le due campate
larghe `2^-36` e il tratto interamente interno alla loro
intersezione, con SP-curva polinomiale e razionale nei due
versi. Il rilievo oltre `1e-6 mm` all'incrocio, invisibile
ai cinque campioni sul bordo intero, resta respinto anche
sul sottointervallo. Passano le prove esplorative con campate
di larghezze diverse su una traccia obliqua e con due campate
di larghezza `2^-46` sulla diagonale. A `2^-50` restava
inconcludente il solo sottointervallo della traccia razionale
nei due versi. Il calcolo con frazioni esatte conferma che i
suoi estremi sono interni, con margini ai nodi di circa 4–6 ULP.
Le 12 prove sui supporti razionali passano con ASan, UBSan
e LeakSanitizer sul modulo modificato.
Passano sette suite CTest, inclusi entrambi i casi Shower Head.
ForgeCAD Release Linux ricompilato e mappa architetturale verificata.

Il ritaglio di un tratto dipende da interpolazioni di intervalli.
Quando il parametro è in `[0,1]`, gli estremi dell'interpolazione
usano gli estremi corrispondenti dei due coefficienti. Il segno
della pendenza sceglie un estremo del parametro per ciascun limite.
La valutazione combina il prodotto e la somma in una FMA e
arrotonda verso l'esterno. Le differenze della normalizzazione
del parametro conservano gli scarti esatti quando rappresentabili.
Le due operazioni servono anche all'estrazione delle campate
spline. Per un intervallo del parametro esteso oltre `[0,1]`
si usa l'aritmetica intervallare generale.

Ora passa il sottointervallo razionale sulla diagonale a larghezza
UV `2^-50` nei due versi. L'intervallo UV iniziale è più stretto
e continua a includere le celle adiacenti in questo riproduttore.
La verifica completa certifica il caso conforme e respinge
il rilievo oltre `1e-6 mm`. Verificati con frazioni esatte
128.000 vertici degli intervalli di interpolazione. Le 12 prove
sui supporti razionali passano anche con Clang su Linux.
Le 12 prove e la regressione sulla spline con nodi non serrati
passano con ASan, UBSan e LeakSanitizer sul modulo modificato.
A `2^-51` e `2^-52` alcuni tratti conformi restavano
inconcludenti e il campione sul rilievo non misurava sempre
uno scarto oltre tolleranza.
Passano sette suite CTest, inclusi entrambi i casi Shower Head.
ForgeCAD Release Linux ricompilato e mappa architetturale verificata.

Quando la prova intervallare lascia una cella adiacente
inconcludente, il confronto esatto può dimostrare che l'intero
sottointervallo della SP-curva è strettamente da un lato del
nodo. La valutazione polare di de Boor usa le espansioni
binarie già disponibili e conserva il denominatore comune
positivo. Il segno di ogni polo omogeneo rispetto al nodo
deve concordare. Il contatto partecipa alla verifica della
cella. Si tenta il confronto esatto entro il budget esistente,
quando un coefficiente intervallare non ha già escluso la
possibilità di separazione.

Nello stress precedente alcuni intervalli inversi collassavano
a un solo parametro rappresentabile. La nuova regressione usa
estremi distinti, verificati con frazioni esatte. Passano il
tratto razionale diretto a `2^-52` e quello inverso a
`2^-51`. In entrambi i casi una superficie perturbata
produce uno scarto oltre `1e-6 mm` confermato dalla
valutazione analitica del rilievo, e il certificatore la respinge.
Confrontate con frazioni esatte 512 sottocampate di grado
1–6, inclusi contatti con il nodo. Coincidono i 339 segni
dimostrati e 79 lati stretti restano inconcludenti. Passano
18 prove sui predicati e sui supporti razionali con ASan,
UBSan e LeakSanitizer. Passano nove suite CTest, inclusi
entrambi i casi Shower Head. ForgeCAD Release Linux
ricompilato e mappa architetturale verificata.

Una traccia conforme poteva risultare fuori dal dominio quando un
suo estremo coincideva con il bordo del supporto. Lo scarto in UV
era dovuto all'arrotondamento verso l'esterno dell'intervallo.
La selezione delle campate ora interseca tale intervallo con
l'inviluppo dei poli della campata della SP-curva. I pesi positivi
garantiscono questo secondo limite anche per le razionali.
Il certificato mantiene la tolleranza originale e la verifica del
residuo su tutta la traccia. La regressione usa un offset esatto
di 1 mm e controlla anche un estremo spostato di `1e-8` in UV
oltre il supporto e il sottointervallo valido della stessa curva.
Il test falliva con il kernel precedente. Passano la regressione e
quattro suite CTest, incluse Spessore con entrambi i casi Shower Head,
validazione Offset, riporto delle curve UV e certificazione Wrap.
ForgeCAD Release Linux ricompilato con il certificatore aggiornato.

Il caso rettilineo obliquo usava intervalli arrotondati verso
l'esterno anche quando prodotto e somma dell'estremo UV erano
esatti. Ora i due coefficienti di Bernstein della retta mantengono
un valore puntuale solo se entrambe le operazioni sono dimostrate
esatte. Se il prodotto è esatto, il segno del residuo della somma
determina da quale lato estendere l'intervallo. Negli altri casi una
moltiplicazione-addizione fusa e l'arrotondamento verso l'esterno
delimitano il valore reale.
La regressione passa sui due lati del dominio, falliva prima
della correzione e respinge anche un estremo appena fuori che il
calcolo arrotondato fa coincidere con il bordo. Passano tre suite
CTest su Spessore, riporto delle curve UV e certificazione Wrap.
Build Release Linux ricompilata.

ForgeCAD Release Linux ricompilato. Per le tracce polinomiali
superate cinque suite CTest, inclusi Shower Head, il fondo curvo
con tre asole e l'asola con bordo cubico. Per l'estensione razionale
superate quattro suite e cinque casi mirati della suite Offset.
ASan, UBSan e rilevamento perdite superati sulle prove polinomiali
con i moduli offset e mapping strumentati. Mappa e collegamenti verificati.

[Certificato della traccia](../kernel/fk_surface_mapping_bounds.cpp),
[controllo dei fori](../kernel/fk_open_offset.cpp),
[regressioni](../kernel/tests/test_open_offset.cpp).

### Corrispondenza dei fori con la pelle a distanza

Al ripristino dei fori, Spessore confrontava il carrier rifilato
con la superficie originale spostata lungo la normale ai due
estremi e al punto medio di ogni bordo. Una deformazione locale
del carrier può risultare invisibile a quei parametri. La regressione
bicubica concentra uno scarto di circa `2e-6 mm` nel tratto
`[1,08; 1,20]`, con un budget di `1e-6 mm`. Anche i due campioni
ai quarti sono fuori dal supporto locale della deformazione. La
prova controlla entrambe le direzioni UV, i due segni dell'offset
e un caso entro il budget.

Per le rette UV isoparametriche, il kernel riusa il certificatore
a intervalli del mapping con mappa identità e quota pari allo
spessore orientato. Il rettangolo contiene l'intero bordo e
include una fascia di un ULP per lato lungo la coordinata fissa,
limitata ai domini dei supporti. Il budget geometrico è quello
già in uso. Una prova fallita su carrier supportato interrompe
la costruzione prima del fit del bordo. Le verifiche sui trim e
sul residuo bordo/carrier restano attive. Il
[checkpoint successivo](#spessore-lungo-tracce-uv-oblique-e-curve)
estende la prova alle rette oblique e alle spline polinomiali.

Il calcolo del rettangolo isoparametrico espandeva per arrotondamento
anche l'estremo variabile esattamente sul bordo del dominio. Il
certificatore respingeva così un offset esatto di 1 mm. Ora la somma
dell'origine e dello spostamento estende il limite solo dal lato
indicato dall'errore di arrotondamento. La stessa aritmetica è usata
per le rette oblique quando il prodotto è esatto. La regressione
copre U e V, percorsi nei due versi e un parametro fisso sul bordo.
Accetta gli estremi esatti e appena interni e respinge quelli
appena esterni, anche quando il valore arrotondato è identico
nei tre casi. Il confronto indipendente con frazioni esatte
ha verificato l'intervallo su 24.004 somme binarie. Passano quattro
suite CTest su Spessore, riporto UV, limiti delle curve sulla
superficie e certificazione Wrap. Build Release Linux ricompilata.

Nella prova sul fondo curvo con tre asole, tutti i dodici bordi
isoparametrici sono verificati e le tre aperture sono preservate.
La Cucitura 11 disponibile in `Cesto.prt` ha 44 facce e include
Raccordo 13. A 2 mm il controllo di curvatura della faccia 21
interrompe il calcolo prima del ripristino dei fori anche con il
kernel precedente alla modifica. È un caso distinto dalla
Cucitura 11 storica a 36 facce.

ForgeCAD Release Linux ricompilato e cinque suite CTest superate.
ASan, UBSan e rilevamento perdite sulle tre prove mirate con il
modulo offset strumentato. Mappa e collegamenti verificati.

[Controllo dei fori](../kernel/fk_open_offset.cpp),
[regressione](../kernel/tests/test_open_offset.cpp).

### Tangenze e incroci fra campioni UV

Nel controllo opzionale di `checkBody`, i box ricavati da 17
campioni più il margine potevano scartare due contorni prima
dell'intersezione. Il riproduttore usa un foro con un picco
quadratico il cui supporto parametrico è compreso fra
`0,5034` e `0,5040`. Le quote del picco sono 9, 10 e 11 mm
rispetto a un contorno esterno a 10 mm. L'intersezione diretta
distingue foro interno, tangenza e attraversamento in due punti.
Il vecchio `checkBody` accettava tutti e sei i casi nelle due
varianti, polinomiale e razionale.

Il filtro riusa l'inviluppo UV di `faceBox` per rette, coniche e
spline nel loro dominio, comprese le curve rifilate. Se una coppia
è priva di inviluppo conservativo, passa al solutore disponibile.
La tolleranza e la stima dei rami periodici restano quelle del
controllo precedente. Dopo la modifica, i due fori interni
passano e gli altri quattro casi ricevono `LoopsCross`. Per la
tangenza il solutore restituisce tre candidati numerici e il
controllo emette una sola segnalazione. Rimangono
da coprire i tipi senza solutore adatto e la ricerca esaustiva
delle fasi per contorni con più avvolgimenti.

Per Spessore, il certificato del rail controlla che questo
segua il carrier rifilato. La corrispondenza con la superficie
originale spostata lungo la normale è trattata nel
[checkpoint del 25 novembre](#corrispondenza-dei-fori-con-la-pelle-a-distanza).

ForgeCAD Release Linux ricompilato, otto suite CTest superate.
ASan, UBSan e controllo perdite passati sui due moduli modificati
e sulla regressione mirata. Mappa e collegamenti verificati.

[Controllo B-rep](../kernel/fk_body_check.cpp),
[inviluppo UV](../kernel/fk_classify.cpp),
[regressione](../kernel/tests/test_trimmed_face_bounds.cpp),
[bordi dei fori](../kernel/fk_open_offset.cpp).

### Fasi periodiche estreme e incroci dei contorni

**K10.4.** Su un parallelo regolare a circa `0,0005` mm dal polo di
una sfera unitaria, la proiezione iniziale ha scarto zero. Nel
riproduttore del nodo Hermite, il riporto a fasi di modulo
`1e12`, `1e16` e `1e20` radianti poteva accumulare uno scarto fino a
`4,58e-4` mm con tolleranza `1e-10` mm. Il nodo verifica ora
finitezza e scarto sul ramo effettivo. Le sei fasi fuori tolleranza
sono respinte e le otto fasi entro tolleranza sono accettate. La
prova delle fasi estreme inietta una stima nel nodo interno. La
regressione dell'API pubblica controlla invece che il fit conservi
256 giri del parallelo, in un intervallo positivo e in uno negativo,
con scarto entro `1e-10` mm su ogni giro verificato.

**K10.5.** Il controllo opzionale degli incroci fra contorni della
stessa faccia confrontava la SP-curva originale e le copie a un
periodo di distanza. Un foro che attraversava il contorno esterno
di un cilindro sfuggiva al controllo a cinque periodi. Il controllo
stima lo spostamento relativo dai box dei tratti UV, prova i rami
vicini a quello spostamento e conserva la ricerca preesistente.
La regressione usa cilindro e toro, con fori interni validi e fori
che attraversano il bordo, da zero a 64 periodi in entrambi i
versi. Sul toro varia contemporaneamente la fase di U e di V.
Questo checkpoint usava box campionati. Il
[checkpoint successivo](#tangenze-e-incroci-fra-campioni-uv)
sostituisce il filtro e mantiene da verificare i contorni con più
avvolgimenti.

ForgeCAD Release Linux ricompilato, sette suite CTest superate.
ASan, UBSan e controllo perdite superati sui moduli modificati e
sulle prove mirate. Mappa architetturale e collegamenti verificati
nelle quattro unità interessate.

[Fit Hermite](../kernel/fk_pcurve.cpp),
[verifica B-rep](../kernel/fk_body_check.cpp),
[regressione SP-curve](../kernel/tests/test_pcurve_deviation_validation.cpp),
[regressione contorni](../kernel/tests/test_trimmed_face_bounds.cpp).

### K10.4 — Fit delle SP-curve vicino ai poli

Una curva esatta della sfera raggiunge il polo con velocità nulla e
attraversa la giunzione U. Il fit precedente poteva rifiutarla. Nel fit
Hermite il controllo del polo usava l'intera tolleranza geometrica e
sostituiva V con la quota del polo anche in punti regolari. L'azimut
all'estremo, estrapolato da campioni più lontani, era inoltre spostato
di `0,125` radianti nel riproduttore con azimut variabile.

Il riconoscimento del polo nel fit Hermite ora si limita al margine di
arrotondamento, al massimo pari alla tolleranza richiesta. Agli estremi
singolari usa il valore e la derivata U del campione regolare adiacente
per stimare il limite. I campioni vicini ma regolari conservano i loro
UV. La regressione comprende distacco lineare o quadratico, percorrenza
in entrambi i sensi, estremi sul polo o leggermente discosti e rifiuto
di una curva fuori tolleranza.

La batteria sulle curve esatte passa da 85/120 a 120/120 successi.
Sulle 85 curve riuscite in entrambe le versioni i poli complessivi
scendono da 3.274 a 1.135. Sulle curve entro tolleranza ma leggermente
scostate dalla superficie il fit passa da 104/144 a 144/144. La misura
separata sui 276 riporti periodici registra uno scarto entro tolleranza
in tutti i campioni, con incremento massimo inferiore a `2e-19` mm.
Le fasi estreme sono trattate nel
[checkpoint successivo](#fasi-periodiche-estreme-e-incroci-dei-contorni).

ForgeCAD Release Linux ricompilato e sette suite del kernel superate.
ASan, UBSan e controllo perdite superati con il modulo SP-curve
strumentato. Mappa e chiamate delle due unità C++ verificate.

[Fit Hermite](../kernel/fk_pcurve.cpp),
[regressione](../kernel/tests/test_pcurve_deviation_validation.cpp).

### K10.4 — Ramo vicino dopo Newton

Sulla stessa B-spline piegata, a `V=0,4` l'arrotondamento lascia una
derivata U piccola ma non nulla. Partendo da `U=0,5`, per un punto a
`X=-0,249` Newton converge direttamente a `U≈-0,9996` con uno scarto
di circa `5,6e-17` mm. La correzione restituisce `U≈0,4740`, con uno
scarto di circa `7,9e-17` mm. Anche il caso `X=-0,24` recupera il ramo
nella metà positiva.

Il controllo esistente della metà che contiene la stima ora si applica
anche dopo la convergenza di Newton. Interviene per salti oltre metà
dominio su una coordinata non periodica con una stima nel dominio.
Adotta il ramo locale soltanto entro la stessa tolleranza fisica.
Su una B-spline piana con un'unica soluzione a `U=0,875` e stima a
`U=0,125`, conserva la soluzione lontana.

I due controlli aggiunti falliscono con il codice precedente. Dopo la
correzione passano i 12 test di inversione, inclusi quelli con Jacobiano
singolare già presenti. ForgeCAD Release Linux ricompilato, sei suite
pertinenti superate. ASan, UBSan e controllo perdite passano nella
suite di inversione con il proiettore strumentato. Mappa aggiornata
e chiamate delle due unità C++ verificate. La ricerca non certifica
l'inversione globale e resta limitata ai salti maggiori di metà dominio.
Il [checkpoint sulle SP-curve](#k104--fit-delle-sp-curve-vicino-ai-poli)
documenta i riporti periodici esercitati.

[Inversione](../kernel/fk_surface_algo.cpp),
[regressioni](../kernel/tests/test_invert_point_validation.cpp).

### K10.4 — Ramo vicino dopo la proiezione globale

Sulla B-spline cubica con `X=u³−3u/4` il Jacobiano è singolare
a `u=±0,5`. Per punti con più soluzioni, il proiettore globale
restituiva `u=±0,875` sul lato opposto alla stima anche se esisteva
un ramo valido sul lato iniziale.

Quando l'inversione usa la proiezione globale e il salto supera metà
del dominio non periodico, ripete il controllo nella metà che contiene
la stima. Adotta il risultato locale entro la tolleranza richiesta e
ricontrolla il residuo degli UV finali. I due versi della piega passano
con un budget di `1e-9` mm, mentre un punto senza soluzione resta
rifiutato. Il caso quasi singolare con convergenza diretta sul ramo
lontano è trattato nel [checkpoint successivo](#k104--ramo-vicino-dopo-newton).
Il riporto `nearPole` nelle SP-curve resta da verificare.

ForgeCAD Release Linux ricompilato e otto CTest pertinenti superati,
compresi tavole collegate, revisioni, fogli multipli e inversione UV.
Mappa e collegamenti verificati sulle quattro unità coinvolte.

[Inversione](../kernel/fk_surface_algo.cpp),
[regressione della piega](../kernel/tests/test_invert_point_validation.cpp).

### K10.4 — Continuità degli UV nei punti singolari

Il ripiego alla proiezione globale poteva cambiare le coordinate di una
stima con residuo già nullo. Al vertice di un cono la stima
`(1,234; 0)` diventava `(0; 0)`, con lo stesso punto restituito. La
regressione riproduce 13 salti su cono, toro a corno, toro fusiforme,
superficie di rivoluzione e lato collassato di una B-spline. Le superfici
periodiche sono provate anche con stime traslate di più giri.

Se il Jacobiano non consente il passo di Newton, l'inversione conserva gli
UV finiti quando le coordinate non periodiche sono nel dominio e lo
scarto è zero su tutte le componenti. Seguono il riporto periodico e il
controllo finale del residuo. Il controllo con un punto a distanza di
`1e-9` mm dall'apice verifica che l'inversione trovi ancora l'azimut
determinato, anche quando la stima iniziale è già entro tolleranza.
Una stima fuori dal dominio di una B-spline viene riportata sul dominio.

ForgeCAD Release Linux ricompilato, sei suite CTest del kernel superate.
La suite d'inversione passa 10 test, inclusi ASan, UBSan e controllo
perdite sul proiettore strumentato. Le due unità C++ modificate sono
state rianalizzate e i collegamenti della mappa verificati. La selezione
fra intersezioni distinte e il riporto `nearPole` nel fit delle
SP-curve restano da verificare.

[Inversione](../kernel/fk_surface_algo.cpp),
[regressioni](../kernel/tests/test_invert_point_validation.cpp).

### K10.4 — Minimo sui piccoli paralleli

Il proiettore con dominio UV limitato poteva perdere il minimo su un
parallelo troppo piccolo per essere rappresentato come `Circle`. Il
ripiego campionava il bordo in tre punti e restituiva il primo se le
distanze fra i punti erano sotto la risoluzione. Nel riproduttore sul cono
lo scarto saliva da `2e-8` a `2,77e-8` mm e l'angolo passava da `0,8` a
`0,2` radianti. Il caso riguarda il contratto del minimo di `projectPoint`.

Su cono, sfera, toro e superficie di rivoluzione, la prima e la seconda
derivata angolare ricostruiscono le direzioni radiali del parallelo. Il
proiettore valuta il minimo analitico nell'intervallo U e confronta
entrambi gli estremi, mantenendo V sul bordo. Il ramo a raggio firmato
negativo e l'apice di raggio zero sono coperti dalle prove. Verificate
finestre a quota fissa e con intervallo V non nullo, anche con U traslato
di un giro. Il controllo include la scelta dell'estremo quando l'angolo
del minimo non rientra nel ritaglio.

La regressione pubblica fallisce con la baseline e passa sul modulo
corretto. ForgeCAD Release Linux ricompilato e sette suite CTest del
kernel superate. ASan, UBSan e controllo perdite passano per gli otto
test di inversione con il proiettore strumentato. La mappa è stata
aggiornata analizzando le due unità modificate e riproducendo prima i
loro collegamenti precedenti. Restano da isolare le inversioni su più
rami e il riporto manuale `nearPole` nel fit delle SP-curve.

[Proiettore](../kernel/fk_surface_algo.cpp),
[regressione](../kernel/tests/test_invert_point_validation.cpp).

### Ripresa di K10.3 sul contatto tangente

Nel kernel Release corrente una lamina quadrata attraversa la giunzione
fra due appoggi piani con contorni razionali. Il fondo del rientro tocca
il lato destro della lamina in `(-1/8, 3/4)` mm. Il controllo continuo dà
`Inconclusive` con entrambi gli ordini degli appoggi, mentre il wrap
pubblico produce una faccia con zero rilievi al checker. Arretrando la
lamina di `2^-10` mm il controllo continuo dà `Covered`. Avanzandola, i
controlli di ripiego rifiutano tutte le distanze provate da `2^-10` fino
a `2^-24` mm. A `2^-25` mm il wrap riesce. In quest'ultimo caso il
semispessore della zona scoperta è inferiore alla precisione locale
di `2e-8` mm. Il risultato lascia aperta la prova del contatto tangente.

Per riprodurre, usare la costruzione di `checkContinuousReentrantSplineSeam`
con il polo della giunzione a X = `-5/8`. Sull'appoggio sinistro porre
il polo del rientro a `(-3/8, 3/4)` con peso `1/2`. Il quadrato è centrato
in `(-7/16, 9/16)` e ha semilato `5/16`. Ponendo `s=t(1-t)`, la X del
rientro è `(-3/8)s/(1-s)` e assume il minimo a `s=1/4`. Verificata con
frazioni esatte la posizione del testimone di scopertura a metà dello
spostamento sul lato destro. Passano i tre CTest Release
`forgekernel_surface_mapping_tests`, `forgekernel_mapping_global_validation_tests`
e `forgekernel_quadrature_validation_tests`.
[Casistica di partenza](../kernel/tests/test_surface_mapping.cpp#L996), [chiamante del controllo](../kernel/fk_surface_mapping.cpp#L775).

### Correzione del contatto tangente, degli estremi e delle giunzioni

- **Contatto tangente.** Per una sorgente poligonale convessa il certificato
  prova che il contorno residuo non entra nell’interno. I coefficienti
  Bernstein del numeratore del semipiano possono essere esattamente nulli.
  L’avvolgimento positivo verificato su un punto interno vale su tutto
  l’interno e la chiusura delle facce assicura la copertura del contorno.
  La lamina tangente è certificata in entrambi gli ordini. La lamina spostata
  di `2^-24` mm rimane fuori dalla copertura provata.
- **Estremi spline.** Le espansioni calcolano un prodotto comune dei
  denominatori a ogni livello de Boor. Si prova l’uguaglianza esatta con
  le coordinate cartesiane dell’estremo. Le regressioni verificano la
  cubica razionale al nodo semplice e il parametro normalizzato `1/3`.
  Il confronto separato a frazioni esatte su 1.440 ingressi conferma tutte
  le 430 coppie cartesiane pubblicate dal predicato. In 559 ingressi il
  risultato esatto era rappresentabile in binary64.
- **Giunzioni.** L’estrazione allinea le campate in un dominio parametrico
  comune. Il confronto omogeneo ammette elevazione di grado e pesi
  proporzionali quando i coefficienti coincidono esattamente. Passano la
  coppia con un nodo semplice inserito e la coppia quadratica/cubica, in
  entrambi gli ordini. Spostando un polo si conserva la fessura.
  Rimangono inconcludenti le parametrizzazioni generiche senza corrispondenza
  dimostrata e le estrazioni i cui coefficienti restano solo intervallari,
  salvo il caso già provato a dati nativi identici.

Con i due moduli precedenti collegati al resto della stessa libreria
Release, falliscono i quattro gruppi nuovi e passa il controllo sulla
campata satura già supportata. Con le modifiche passano tutti e cinque
i gruppi e gli otto CTest mirati. La Release Linux di ForgeCAD è
ricompilata. ASan, UBSan e controllo delle perdite passano sui due
moduli modificati e sul runner dei cinque riproduttori, collegati
al resto della libreria Release. Una seconda verifica con frazioni
conferma la coincidenza omogenea di entrambe le giunzioni e il punto
scoperto nei due controlli negativi. La mappa aggiornata contiene
837 file e 12.389 relazioni, con 424 unità analizzate. Verificate
le chiamate del wrap e del certificatore nelle posizioni effettive.

[Predicato](../kernel/fk_predicates.cpp), [certificatore](../kernel/fk_mapping_trim_witness.cpp),
[regressioni](../kernel/tests/test_surface_mapping.cpp).

### Contatti curvi e giunzioni riparametrizzate

- **Disco.** Il certificatore limita il segno della distanza quadratica
  del contorno residuo dal centro del disco in coordinate omogenee.
  Moltiplica i Bernstein senza dividere per coefficienti binomiali,
  preservando gli zeri esatti. Il rientro tangente obliquo è coperto
  in entrambi gli ordini. L'aumento del raggio lascia un punto
  scoperto e la copertura rimane inconcludente.
- **Sorgente spline.** I semipiani certificati sui poli ammettono il
  contatto sul bordo dell'inviluppo. Se l'inviluppo originale supera la
  tangente, il kernel prova quello delle due metà Bézier dopo una
  suddivisione, con divisioni esatte quando rappresentabili. Passano il
  contatto al nodo e quello all'interno della campata. Lo spostamento
  della sorgente di `2^-12` mm lascia almeno un punto scoperto in ciascun
  controllo negativo. Il wrap pubblico restituisce una lamina valida
  in tutti e tre i casi positivi di contatto curvo.
- **Giunzioni.** Per i cambi proiettivi, i poli corrispondono e i
  rapporti fra pesi seguono una progressione geometrica positiva.
  Per un bordo con una coordinata affine, il kernel ricava il parametro
  dalla stessa coordinata monotona dell'altro bordo e prova l'identità
  della seconda coordinata dopo la composizione. I casi verificati
  usano `u = 2t/(1+t)` e `u = (t+t²)/2`, entrambi con fessure
  dimostrate nei controlli negativi. Il limite del confronto composto è
  il grado 20. Rimangono aperte le parametrizzazioni che non ammettono
  queste prove e i contatti oltre il budget o con segno inconcludente.

I cinque riproduttori passano con il certificatore aggiornato. Con quello
precedente collegato alla stessa libreria, tutti e cinque falliscono al
controllo di copertura. Il riscontro indipendente a frazioni esatte conferma
le coordinate dei contatti, i segni sul disco dopo la suddivisione,
l'inviluppo spline più stretto e le identità delle due riparametrizzazioni
nei rispettivi coefficienti.
La Release Linux di ForgeCAD è ricompilata. Passano otto CTest mirati
e ASan, UBSan e il controllo delle perdite sui cinque riproduttori
collegati al certificatore strumentato e al resto della libreria Release.
Mappa aggiornata e verificata su 837 file, 12.389 relazioni e 424 unità,
con riscontro delle chiamate dal wrap e delle quattro nuove prove.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp), [regressioni](../kernel/tests/test_surface_mapping.cpp).

### Tangenza a 1/3, fattori omogenei e domini affini

- **Disco contro parete rettilinea.** Quando il polinomio della
  distanza quadratica omogenea ha grado due, il kernel limita il
  discriminante usando i limiti inferiori dei tre coefficienti.
  La prova ammette uno zero interno senza cercarlo con bisezioni.
  Il disco tangente alla parete obliqua al parametro `1/3` è
  coperto in entrambi gli ordini. Allargandolo si trova un punto
  scoperto e la copertura rimane inconcludente. Il wrap del caso
  positivo restituisce una lamina valida.
- **Rapporti omogenei.** Dopo avere orientato due campate Bézier
  sul parametro unitario, il certificatore confronta nel continuo
  i prodotti incrociati `X₁W₂ = X₂W₁` e `Y₁W₂ = Y₂W₁`.
  Passa la giunzione fra la quadratica razionale e la cubica
  ottenuta moltiplicando i coefficienti omogenei per `1+2t`
  a meno di una scala costante. La fessura con un polo spostato
  non viene certificata.
- **Domini affini.** Quando gli estremi nativi proiettati
  coincidono, i nodi candidati sono trasferiti esattamente fra
  gli intervalli. Le singole campate si eliminano dal perimetro
  solo dopo la prova di coincidenza. È verificato il nodo
  inserito in `4` su `[2,6]` in corrispondenza di `1/2` su
  `[0,1]`, con controllo negativo a polo perturbato.

I tre riproduttori passano nel kernel aggiornato e falliscono con
il certificatore precedente collegato alla stessa libreria. Il riscontro
a frazioni verifica il discriminante nullo, i coefficienti del fattore
comune e la corrispondenza dei nodi. Restano aperte le tangenze con
polinomi di grado superiore il cui segno è inconcludente, le estrazioni
con soli intervalli quando i dati nativi differiscono e i domini
senza una corrispondenza esatta dei nodi.

Release Linux ricompilata, otto CTest del kernel superati. I tre
riproduttori passano con ASan, UBSan e controllo perdite sul
certificatore strumentato. Mappa aggiornata e verificata con 837 file,
12.389 relazioni e riscontro delle chiamate nei sorgenti.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp), [regressioni](../kernel/tests/test_surface_mapping.cpp).

### Tangenza curva con distanza quartica

Il disco tocca la parete parabolica al parametro locale `1/3`.
La curva attraversa il semipiano tangente al disco pur restando
sul suo esterno. Per i coefficienti Bernstein scalati della
distanza, la sostituzione `z=t/(1-t)` porta a un polinomio quartico
su `z≥0`. Il kernel parte dai limiti inferiori dei coefficienti,
riduce un fattore comune con la derivata tramite pseudodivisione
intera e certifica la divisione esatta per il quadrato del fattore.
La prova pubblica la copertura solo se il quoziente è non negativo
nel continuo. Le operazioni intere sono limitate in ampiezza e
la prova viene tentata una volta per campata prima della suddivisione.

Nella regressione la distanza contiene il fattore `(2z−1)²`
e ha quoziente positivo. Il wrap certifica il disco in entrambi gli
ordini e restituisce una lamina valida. Aumentando il raggio si
lascia materiale scoperto. Aumentando invece la curvatura della
parete si conserva lo stesso zero doppio, con quoziente negativo
e un punto scoperto verificato all'interno del disco. Anche questo
caso rimane fuori dalla copertura certificata.

Il riproduttore del contatto positivo fallisce col certificatore
precedente e passa con quello aggiornato. Il controllo indipendente
su 4.096 quartiche con fattori costruiti esattamente certifica
1.943 delle 2.167 non negative. Le altre 224 rimangono inconcludenti.
Tutti i 1.929 quozienti negativi e tutte le 4.096 perturbazioni
negative nel punto di contatto rimangono esclusi. Restano aperte
le quartiche che superano i limiti interi e le distanze di grado
superiore senza prova di segno mediante suddivisione.

Release Linux ricompilata, otto CTest del kernel superati. Il
riproduttore geometrico e la batteria sui coefficienti passano con
ASan, UBSan e controllo perdite sul certificatore strumentato.
Mappa e chiamate verificate su 837 file e 12.389 relazioni.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp), [regressioni](../kernel/tests/test_surface_mapping.cpp).

### Tangenze razionali e irrazionali nei rientri

Una lamina circolare attraversa la giunzione fra gli appoggi e tocca
un bordo del rientro in due riproduttori distinti. Con il certificatore
precedente restano inconcludenti una distanza al quadrato di grado sei
con contatto a `21/65` e una di grado otto con contatto a `1/√3`, ottenuta
con il cambio di parametro `s=t²` di una parete quadratica.

Il polinomio limite inferiore con coefficienti diadici viene ridotto
prima di applicare il limite intero. Per le sestiche i convergenti dei
punti stazionari propongono fattori razionali. Per il grado otto si
possono ricostruire fattori lineari e quadratici dal massimo comune
divisore della distanza e della sua derivata modulo un primo. Il massimo
comune divisore in interi può verificare anche un fattore cubico. Ogni
percorso richiede la divisione esatta per il quadrato del fattore e la
prova del segno del quoziente.

I due contatti passano in entrambi gli ordini degli appoggi e il comando
Wrap genera lamine con topologia valida. Due varianti conservano lo stesso
punto di contatto e lasciano una zona del disco scoperta. Entrambe
rimangono escluse dalla prova di copertura. Restano inconcludenti i casi
che eccedono il budget o per cui divisione o segno del quoziente restano
senza prova. Il percorso tratta le distanze al quadrato fino al grado otto.

ForgeCAD Release Linux ricompilato e otto suite CTest mirate superate.
ASan, UBSan e controllo perdite passano sul certificatore strumentato
con le regressioni geometriche. La batteria algebrica certifica 512/512
sestiche e 512/512 polinomi di grado otto non negativi. Rimangono esclusi
tutti i 2.048 casi negativi, con un quoziente negativo o un coefficiente
ridotto di un ULP sul contatto. Mappa e chiamate verificate su 837 file
e 12.389 relazioni.

Con il solo massimo comune divisore intero passavano 10 dei 512 casi
di grado otto. Il confronto con interi senza limite ha identificato
500 resti intermedi oltre il limite e due fattori cubici. La
ricostruzione modulare recupera i primi 500 casi e la divisione per
il quadrato di un fattore cubico recupera gli altri due. La regressione
irrazionale fallisce anche con la variante priva di ricostruzione modulare.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp),
[regressioni](../kernel/tests/test_surface_mapping.cpp).

### Copertura K10.3 su trim e appoggi di grado superiore

| Filone | Caso verificato | Limite residuo |
| --- | --- | --- |
| Contatto tangente e rientri | Un disco attraversa due appoggi con un rientro obliquo. Il tratto cubico è tangente all'interno della campata e la distanza quadratica dal centro ha grado sei. Il fattore doppio e il segno del quoziente sono verificati con aritmetica intera. Entrambi gli ordini degli appoggi passano. Un disco più grande che scopre materiale resta escluso dalla prova di copertura. Il wrap del disco tangente produce una topologia valida. | La ricerca limitata dei fattori razionali e il segno del quoziente possono restare inconcludenti. Rimangono i rientri fuori dal budget di separazione. |
| Estremi e giunzioni spline | Le restrizioni omogenee intervallari coincidono quando poli, pesi proporzionali, nodi e intervalli locali corrispondono esattamente anche in domini affini diversi. Passano il bordo intero e quello parziale. Un'estremità modificata di un ULP e gli intervalli con un vuoto non sono certificati. | Restano i casi con basi o estremi diversi per cui le verifiche esatte già disponibili non dimostrano la coincidenza. |
| Appoggi curvi sovrapposti | Quota polinomiale comune sestica con carte diverse. Verificati anche un rapporto con numeratore quartico e denominatore quadratico, e un rapporto con denominatore cubico su una carta razionale cubica. Per i sistemi più grandi una stima può proporre i coefficienti. L'accettazione richiede la sostituzione esatta su ogni campata delle due carte e un denominatore strettamente positivo. Le prove perturbano un appoggio per verificare il rifiuto. | Restano le quote oltre il sestico, i rapporti di grado superiore o senza una prova del denominatore e le proiezioni che eccedono il limite algebrico. |
| Sorgenti inclinate su appoggi curvi | Verificate una sorgente quartica e una cubica senza contrazione dimostrata su grafici cubici con curvature distinte, anche in una giunzione a T. Le giunzioni richiedono uguaglianza esatta di quota e gradiente e si prova la copertura dell'impronta rettangolare della sorgente. Verificata anche una sorgente di quinto grado su due appoggi quartici con proiezione accoppiata. Le prove coprono il rilievo perso, fessure, pieghe e appoggi perturbati. | Per quote distinte rimangono le impronte non rettangolari, le proiezioni non riconducibili ai grafici verificati e le composizioni oltre il limite Bernstein esistente. |

Gli otto nuovi casi riproducono il limite del certificatore con i due
moduli precedenti e passano con quelli aggiornati. ForgeCAD Release
Linux ricompilato e otto suite CTest mirate superate. La suite dei trim
e i sei nuovi casi del residuo passano con ASan, UBSan e controllo delle
perdite sui due moduli strumentati. Mappa e chiamate dal comando Wrap
verificate su 837 file e 12.389 relazioni.

[Certificatore dei trim](../kernel/fk_mapping_trim_witness.cpp),
[certificatore del residuo](../kernel/fk_surface_mapping_bounds.cpp),
[prove sui trim](../kernel/tests/test_surface_mapping.cpp),
[prove sugli appoggi](../kernel/tests/test_mapping_global_validation.cpp).

**21 novembre.** Completate le sei priorità di semplificazione, comprese le pareti spline e la cache di analisi. Chiusi anche i rilievi sui parametri privati dell’offset e sul timestamp concorrente STEP/IGES. La copertura geometrica K10 rimane quella descritta nei filoni sotto. [Ultimo intervento e verifiche](review-generale-2026-11-20.md#pareti-spline-cache-di-analisi-offset-ed-export-concorrente-21-novembre)

**Aggiornamento del 20 novembre.** La [review trasversale](review-generale-2026-11-20.md) documenta la correzione dello scambio STEP/IGES sul cubo traslato e delle cavità STEP. Verificato anche l'orientamento delle shell disgiunte e annidate in Cucitura. La review documenta i casi del wrap a pesi variabili, a gradi misti, periodico e su estrusione a profilo aperto o chiuso. Riporta anche le correzioni a Undo delle tavole e runner, la semplificazione del solver e le nuove priorità per ridurre duplicazioni e costi. Ricontrollate anche le versioni correnti di Supporto e Cesto, con 13 e 12 B-rep rigenerati identici all'apertura con cache. Il conteggio storico dei 35 rilievi sotto si riferisce al precedente checkpoint.

Inventario consolidato su richiesta dell’utente, dopo le correzioni numeriche K10 e la segnalazione del sottomenu della cache. I rapporti precedenti conservano fotografie storiche: un punto descritto come aperto il 16 novembre può essere già risolto nel seguito. Questo elenco distingue lavoro tecnico residuo, lacune di verifica e miglioramenti proposti; non assegna nuovi ID di bug senza riproduzione.

Il conteggio passa a **35 rilievi funzionali corretti**. Ai 34 del 17 novembre si aggiunge PRE9, lo stato della scelta nella vista che restava attivo nel pannello Proiezione dopo un cambio di modalità. K10 è un punto ampio ancora parziale: i 24 siti iniziali hanno ricevuto interventi almeno parziali, ma questo non significa 24 percorsi integralmente certificati. I successivi casi K10 non sono conteggiati come altrettanti nuovi rilievi indipendenti.

## K10 — sei filoni ancora aperti

| Ordine di lavoro proposto | Punto | Stato effettivo e criterio per chiuderlo |
| --- | --- | --- |
| 1 | Quadratura: criteri residui e rappresentabilità | Overflow e prodotti pesati subnormali/azzerati recuperati e verificati su scalare, vettore, B-spline nativa e cache; le scale miste ancora non risanabili sono rifiutate. Anche la profondità massima ora segnala il fallimento se i criteri non sono soddisfatti: corretto il falso risultato su un segmento razionale di1mm. Restano arrotondamenti della normalizzazione, underflow finale non rappresentabile, criterio legacy del rumore e supporto delle parametrizzazioni difficili. I due Shower Head ora passano. La stima per orientare la cucitura usa trim verificati lungo tutto il bordo entro il suo budget. [Prove](review-cesto-spessore-2026-11-18.md#correzione-shower-head-in-produzione). La quadratura resta una stima numerica. [Nuove prove](review-k10-underflow-2026-11-17.md). |
| 2 | Superficie costruita rispetto all’intera mappa richiesta | Il controllo continuo dei bordi non dimostra che l’interno della superficie rispetti la trasformazione voluta. Il fit controlla ancora sonde finite. Riprodotto pubblicamente un rilievo NURBS C2 interno perso nel wrap di un solido: residuo1e-4mm con tolleranza1e-6. 18/11: limite continuo per Plane a quota affine, anche se tocca o attraversa zero, UV separabili e target polinomiali nativi di grado 2/3. Box inclinato e lamina con rilievo perso rifiutati, controlli piatti riusciti. Il rango uno con una UV costante e una affine lungo un solo asse è verificato. La lamina verticale piatta passa e il wrap che perde il rilievo è rifiutato. Il caso diagonale con entrambe le UV attive sullo stesso asse ora rifiuta il wrap che perde il rilievo di 1e-4 mm e accetta il target piatto. Il controllo copre ora UV affini oblique con determinante di segno incerto o zero. Per il target polinomiale istanziato legge la base nativa e applica il collocamento in intervalli. Il controllo omogeneo per pesi variabili positivi rifiuta il rilievo perso di 1e-4 mm e accetta il piatto anche su mappe oblique. Verificati anche i gradi misti 1×3, 4×3 e 5×3. Per i target B-spline il limite dei polinomi composti può ancora causare rifiuti conservativi. [Prove](review-k10-quota-zero-toro-2026-11-18.md). |
| 3 | Famiglie geometriche ancora senza controllo continuo | Nel wrap di facce piane il controllo comprende anche i target B-spline periodici e di grado misto, entro i limiti di calcolo. Restano da esaminare i target analitici e procedurali, le sorgenti non piane e le immagini costruite diverse dalla bicubica polinomiale. Corretto il rilievo perso di 0,0001 mm su estrusione aperta con generatrice B-spline, anche ritagliata. Corretto anche il caso a profilo chiuso che attraversa la giunzione, compresi i ritagli con un periodo proprio. Coperte anche le generatrici B-spline trasformate, con ritagli e collocamenti annidati. Verificata la deviazione di cilindri ed estrusioni di cerchi ed ellissi, inclusi gli archi e le facce generate da Estrusione. Verificate anche riflessioni, scale non uniformi e trasformazioni annidate delle generatrici circolari ed ellittiche. Coperte le rivoluzioni con meridiano rettilineo, conico o B-spline e le forme canoniche. Nel multifaccia sono corretti il riferimento UV obliquo e il passaggio di un bordo sopra una fessura proiettata. Verificati fori interni piani, coperture parziali e bordi rientranti in fessure separabili. Per più grafici B-spline cartesiani è verificato il residuo continuo dove esiste il contatto, anche con proiezione affine obliqua o di rango incerto. [Prova obliqua con nodi disuguali](review-generale-2026-11-20.md#k103--proiezione-obliqua-fra-appoggi-curvi-21-novembre). Restano le carte di proiezione generiche e i limiti della copertura dei trim. Il seguito dettaglia i test sulle aperture degli appoggi curvi. [Residuo fra due appoggi curvi](review-generale-2026-11-20.md#k103--residuo-fra-appoggi-curvi). [Prove su fori e bordi rientranti](review-generale-2026-11-20.md#k103--fori-interni-e-bordi-rientranti-nel-wrap-multifaccia). [Prove e perimetro](review-generale-2026-11-20.md#k103--rivoluzioni-e-wrap-su-più-facce). [Misure sulle coniche trasformate](review-generale-2026-11-20.md#k10--riflessione-e-scala-non-uniforme-delle-coniche-estruse). [Prove sulle coniche](review-generale-2026-11-20.md#k10--estrusioni-di-cerchi-ed-ellissi). [Prove sulle trasformazioni](review-generale-2026-11-20.md#k10--estrusione-con-generatrice-trasformata). [Prove sulla giunzione](review-generale-2026-11-20.md#k10--giunzione-dei-profili-estrusi-chiusi). [Prova](review-generale-prove-2026-11-20/estrusione-wrap.cpp.txt). Identificare per ogni chiamante il comportamento `Unsupported`, aggiungere provider mirati o un rifiuto esplicito quando necessario. |
| 4 | Newton, inversioni e scelta del ramo | Controllare il residuo finale non dimostra convergenza globale o scelta del ramo desiderato. Il ramo interno del toro fusiforme è ora incluso nella proiezione e nel recupero dopo Newton. Corretti anche il minimo sui paralleli sotto risoluzione e la perdita degli UV esatti nei punti singolari. [Prove sui paralleli](#k104--minimo-sui-piccoli-paralleli), [prove sugli UV](#k104--continuità-degli-uv-nei-punti-singolari). Verificato il riporto nei casi di [fit polare](#k104--fit-delle-sp-curve-vicino-ai-poli). Restano le fasi estreme. Le guardie aggiunte a invertPoint e alla lunghezza delle estensioni restano valide e non vengono riaperte come difetti. |
| 5 | Geometria finale dopo costruzione, ritaglio e unificazione | L’uguaglianza bordo/superficie nel parametro correlato non certifica appartenenza alla regione ritagliata, topologia, iniettività o assenza di autointersezioni. Restano da verificare i casi fuori dai registri di genealogia già supportati, incluse ricostruzioni o riparametrizzazioni successive. |
| 6 | Rifiuti conservativi e costo dei casi complessi | Limiti di lavoro, catene di wrapper lunghe e riparametrizzazioni non supportate possono rifiutare geometrie valide. Sono limiti dichiarati, non automaticamente errori. Migliorare supporto, diagnosi e costo su casi misurati, mantenendo i budget geometrici originari. |

Fonti aggiornate: [quadratura](review-k10-quadratura-2026-11-17.md), [fit finito](review-k10-mapping-fit-finiti-2026-11-17.md), [wrapper e perimetro attuale](review-k10-wrapper-curve-2026-11-17.md), [Mapping nonPlane](review-k10-mapping-nonplane-2026-11-17.md), [inversione periodica](review-k10-inversione-periodica-2026-11-17.md), [lunghezza delle estensioni](review-k10-estensione-lunghezza-2026-11-17.md).

Il certificatore bordo/carrier copre bordi cubici e SP-curve fino al sesto grado a pesi positivi variabili. I supporti sono B-spline non periodici di grado due o tre per asse, nativi o istanziati, con ritagli di bordo e SP-curva e trasformazioni affini del bordo fino al limite di 32 collegamenti. Il certificatore di mapping copre anche supporti periodici nelle famiglie documentate.

## Altri punti della review

| Punto | Cosa rimane | Classificazione |
| --- | --- | --- |
| Pannelli e anteprime | Completare il confronto fra funzioni per patch/corpo completo, avvio manuale/automatico e riuso alla conferma; rendere esplicite le differenze giustificate dal costo. PRE1–9 e i runner già migrati coprono i rispettivi perimetri. PRE9 sincronizza pulsanti, picker e messaggi al cambio modalità in Proiezione. [Taglia ed Estendi](#anteprime-di-taglia-ed-estendi-contorni-uv-e-controlli-statici) verificano lo snapshot alla conferma. | Uniformazione residua; non una nuova lista di bug dimostrati. |
| Stili e menu | Corretto UI11 in questo intervento: sottomenu cache e overflow ribbon usano CadMenu. Resta il confronto complessivo dei pannelli e degli altri stili, senza presumere altre regressioni. | Segnalazione concreta dell’utente; altre incoerenze richiedono riscontro prima di essere dichiarate bug. |
| Memoria e GPU | Profilazione prolungata con apertura/chiusura di documenti, annullamenti e carichi GPU; verifica delle perdite dell’intera app. M1/M2 sono corretti e i sanitizer mirati non sostituiscono questa campagna. | Lacuna di verifica: nessun leak permanente dell’app dimostrato. |
| Modellazione libera | Restano limitati ai casi verificati raccordi liberi, sformo generale, collasso dei raccordi nello svuotamento e alcune geometrie di contorno apparente. Le reti U/V sono Coons G0, non Gordon globale G1/G2. | Limiti funzionali generali, distinti dai riproduttori già corretti. |
| Configurazioni e rilascio | Verifica visiva nativa macOS e stili desktop non provati; GPU/hardware e Windows fuori dal perimetro certificato. Checkpoint18d0adc: build Linux/macOS PASS, test FAIL su profilo/pose. Riparazioni pubblicate in78d7268, CI44142011489 Linux121/121 e macOS124/124 PASS; il recupero underflow/arresto resta locale. | [Stato CI e checkpoint](review-checkpoint-push-2026-11-17.md); verifica visiva nativa separata. |
| Documenti aggiornati | Supporto/K11 è verificato sulla versione congelata e sulla copia consegnata; l’originale successivo con SHA 70e4ec5c… è diverso e non eredita quei PASS. Ricontrollarlo se è la versione ancora interessata dal problema. | Ricontrollo condizionato alla versione, non K11 automaticamente riaperto. |

Fonti: [pannelli e anteprime](review-preview-unification-2026-11-16.md), [UI9/UI10](review-ui-colori-api-2026-11-16.md), [memoria e copertura](code-review-2026-11-15.md#funzioni-orfane-e-memoria), [Supporto](supporto-booleana-2026-11-16.md), [booleane e tema](review-boolean-order-tabs-2026-11-17.md), [registro](../CLAUDE.md).

La creazione di Booleana dal menu reale è verificata: una costruzione in anteprima, riuso alla conferma e ricalcolo dopo la modifica di un operando. Verificati anche Parallelepipedo e Scala; per Estrusione la promozione riguarda i casi a distanza con operandi espliciti. [Prove e genealogia](review-generale-2026-11-20.md#k103-aperture-di-spessore-e-conferma-della-booleana-21-novembre)

### Unione dei corpi 3, 4 e 5 in Senza nome.prt

La copia di diagnosi del 27 novembre (SHA-256 `22e46059…`) contiene
Loft 6, Specchio 8 e Spostamento 10. I tre solidi superano i controlli
geometrici. Loft 6 e Specchio 8 condividono una faccia piana con area
positiva. Le facce interne vengono scartate correttamente. La cucitura
del Loft divide però il contorno a `1,31e-6 mm` dal vertice del secondo
corpo. La preparazione degli archi può fondere i due punti prima del
montaggio degli spigoli.
Il risultato aperto fa fallire la coppia in entrambi gli ordini.

Se la costruzione dell'Unione resta aperta dopo aver trovato archi
su supporti coincidenti, il kernel riparte dagli operandi originali.
Nel secondo calcolo conserva i tagli distinti oltre la tolleranza
della booleana ed esclude gli archi coincidenti dall'accorpamento
usato per le intersezioni tangenti. Verifica anche gli incroci dei loop
del risultato. Il recupero opera sulla geometria B-rep esistente.

L'Unione del file originale completa la storia con un solido chiuso
di otto facce, senza bordi liberi e con volume di 3458,2482815 mm³.
La copia con la funzione Unione si riapre e riproduce la stessa B-rep
rigenerando tutta la storia senza cache. È stata verificata anche una
copia parametrica con rimozione delle facce interne e Cucitura a
`1e-7 mm`. Il file sul Desktop è rimasto identico. La regressione
sintetica fallisce con il kernel precedente. Ora passa nei due ordini
e con uno e quattro thread, verificando anche volume e genealogia.
Cinque suite mirate superate e ForgeCAD Release Linux ricompilato.

### Massa e raccordi dopo Unione 12 in Senza nome.prt

Il successivo documento del Desktop (SHA-256 `73256602…`) contiene
quattro coppie di corrispondenze nel Loft 6 e le operazioni Unione 11
e Unione 12. Il corpo finale ha dieci facce e 22 spigoli. Il ricalcolo
senza cache riproduceva la stessa B-rep e lo stesso errore di quadratura.
Il problema nasce già nel Loft 6. Una campata del bordo è larga
`7,95e-8` in parametro. L'arrotondamento dell'inversione UV entra
nella derivata del bordo attraverso il Jacobiano del supporto.

Il kernel include questa sensibilità nel termine di arrotondamento
della quadratura sulle B-spline con inversione UV. Sul corpo unito
il calcolo predefinito restituisce 3458,2459739 mm³ e 1812,3029630 mm².
Il budget relativo richiesto resta `1e-12`. Una regressione sintetica
riproduce lo stesso errore precedente e verifica la misura sulle
campate strette di un giunto analogo. Sul Loft 6 isolato la quadratura
stretta resta inconcludente.

Verificato R0,5 sui due archi semicircolari della testata verso
X positivo (E20 e E21 della diagnosi) nella stessa operazione.
Il risultato è un unico solido chiuso da 3455,7552242 mm³.
Sull'arco E1 della testata opposta passa R0,5 disattivando la
propagazione. L'altro arco E3 e i bordi longitudinali E11/E12
restano aperti. I giunti tra facce tangenti non richiedono raccordo.
La copia parametrica con R0,5 sui due archi conserva il Loft e le
due Unioni, si riapre e rigenera senza cache la stessa B-rep.
Verificati anche il raccordo locale E1 dal comando e le proprietà
di massa prima e dopo il raccordo. ForgeCAD Release Linux
ricompilato. Passano tre suite mirate e tredici test di massa,
area e quadratura.

### Raccordi longitudinali in Senza nome.prt

Sullo stesso documento (SHA-256 `73256602…`) i due bordi
raccordabili del Loft isolato fallivano dopo la seconda Unione. Il
rifilo finale incontrava microspigoli sui giunti. Le due altre
cuciture erano già tangenti. Una corrispondenza nel Loft era a
0,0666287 mm dal vertice e altre erano spostate di pochi milionesimi
di millimetro.

Allineando ai quattro vertici esatti di ciascun profilo, la booleana
falliva leggendo il jet del tratto adiacente all'estremo alto di una
curva spline. Quando la direzione proiettata è nulla, il kernel rifà
l'ordinamento angolare della sola faccia usando la derivata unilaterale
interna ai tratti. Il recupero sistematico in entrambi i versi era
regressivo sul caso delle campate strette e resta condizionato. La
prova sintetica con il centro e una testata prima falliva in entrambi
gli ordini e con la correzione produce un unico solido.

La copia parametrica conserva i due profili e le due Unioni. I
riferimenti del Loft sono riallineati ai vertici. Dopo Unione 12 il
solido ha 10 facce e 16 spigoli. I quattro longitudinali accettano
R0,5 e il raccordo si propaga anche sui semicerchi delle testate.
Il risultato ha 18 facce e 32 spigoli, un'unica shell chiusa e volume
3445,9462911 mm³. La copia è stata riaperta e ricalcolata senza cache
confrontando la B-rep esatta con ForgeCAD Release ricompilato.
Sui riferimenti iniziali è stato riprodotto il fallimento del
raccordo anche con il nuovo kernel. I cinque gruppi di test mirati
passano. L'originale sul Desktop è rimasto identico.

### Snap dei punti di allineamento del Loft

Il file corrente del Desktop (SHA-256 `35177474…`) usa una sola
Unione con tre corpi. Quattro valori delle corrispondenze erano
ancora a uno o due milionesimi di millimetro dai vertici, invisibili
nell'arrotondamento del pannello. Lo snap del viewport cerca entro
10 pixel gli estremi del profilo e gli angoli interni delle spline
estratte sulla sola sezione in modifica. Registra la loro ascissa
sulla geometria esatta e mostra un quadrato sul punto agganciato.
Alt all'avvio del trascinamento esclude lo snap per quel gesto.
Esc ripristina il valore di partenza.

Sul documento reale i quattro drag hanno memorizzato esattamente
`0,875` a sinistra e `0,375`, `0,875` e `0,5` a destra.
La modifica di Loft 6 ha rigenerato Unione 11. Il volume è
3458,2482585 mm³. Un solo raccordo da 0,5 mm sui quattro bordi
longitudinali produce un unico solido valido da 3445,9462911 mm³.
La copia risultante è stata riaperta e ricalcolata senza cache
con la stessa B-rep. Passano le due suite dei controlli Loft e delle
sezioni puntuali. Verificato il bypass con Alt anche sul file reale.
ForgeCAD Release Linux ricompilato.

### Propagazione tangente dello Smusso

Il pannello espone «Propaga lungo i bordi tangenti» per distanza
uguale, due distanze e distanza con angolo. L'opzione è attiva
per impostazione predefinita. La chiave di anteprima e la costruzione
usano la stessa impostazione, persistita nel flag già presente
nel formato 58. Il kernel limita la catena alla selezione esplicita
quando l'utente disattiva la propagazione.

Su un prisma estruso con angoli arrotondati, lo smusso singolo
di 0,5 mm toglie 0,875 mm³ con la propagazione disattivata e
3,5471976 mm³ con la propagazione attiva. Con due distanze da
0,5 e 0,3 mm toglie rispettivamente 0,525 e 2,1283185 mm³.
Le quattro varianti superano il controllo topologico e geometrico.
Passano tre regressioni mirate del kernel. Nel pannello reale, 114
controlli superati su tre modalità, compresi aggiornamento
dell'anteprima, conferma e rilettura del flag dal documento.
ForgeCAD Release Linux ricompilato.

Su «Senza nome.prt» (SHA-256 `15e1ddf6…`), lo smusso locale degli
spigoli longitudinali di Loft 6 falliva dopo Unione 11. A ciascuna
estremità i due fianchi incontrano due facce terminali distinte.
Il kernel ora usa le due cuciture complanari per definire il piano
di arresto, rifila lo smusso e conserva i tratti di cucitura fino al
vertice originale. Le facce di chiusura riusano quei bordi con
genealogia dichiarata. Il percorso riguarda gli spigoli convessi
con propagazione disattivata. Le giunzioni lisce eventualmente
incluse nella selezione non vengono trattate come spigoli da smussare.

Sulla copia rigenerata del file, ciascuno dei quattro spigoli
longitudinali accetta uno smusso simmetrico di 0,5 mm. La conferma
simultanea dei quattro spigoli riesce con distanza uguale di 1 mm,
con due distanze di 0,5 e 0,3 mm e con distanza di 0,5 mm e angolo
di 35°. In tutti e tre i casi si ottiene un solido chiuso con 22 facce
triangolabili e le quattro continuazioni curve sono conservate.
Verificata la rilettura senza cache e la rigenerazione con lo stesso
volume. Sette test mirati del kernel superati e Release Linux
ricompilata. Il file originale è identico alla copia in ingresso.

### Chiusura tangente dello Smusso

Con la propagazione disattivata si può attivare «Chiusura tangente
alle estremità». Il tratto selezionato conserva le quote nominali.
Su un arco tangente fra un piano e un cilindro convesso, lo smusso
prosegue fino alla stazione in cui la freccia dell'arco rispetto
alla tangente iniziale uguaglia la distanza nominale sul piano.
Sul tratto aggiunto le due larghezze si riducono con una cubica
a derivata nulla agli estremi. Al termine i due contorni incontrano
il bordo originale con la sua tangente e il resto dell'arco rimane
disponibile. Funziona sia con piano comune sia con due fianchi
suddivisi da una coppia di cuciture tangenti. Il kernel rifiuta
gli archi troppo corti e le chiusure sovrapposte.

Il pannello mantiene distinte propagazione a quota costante, arresto
locale e chiusura tangente. La nuova scelta parte disattivata, entra
nella chiave di anteprima e si salva nel formato 77. I documenti
precedenti conservano la configurazione originale. Le tavole senza
questa opzione mantengono l'impronta 76.

Verifica geometrica su «Senza nome.prt» (SHA-256 `15e1ddf6…`).
Quattro spigoli longitudinali insieme, distanza uguale 0,5 mm:
un solido chiuso da 22 facce, senza rilievi topologici e interamente
triangolabile. I giunti tra il tratto nominale e le chiusure hanno
scarto nullo e differenza delle normali al centro sotto 0,000002°.
Una regressione su una piastra arrotondata verifica al punto di
chiusura la tangente di entrambi i contorni e del bordo residuo.
Sette test mirati del kernel superati. Nel pannello reale Qt
offscreen, avviare la chiusura sui quattro spigoli di Unione 11
riesce con 0,5 mm, con 0,5 × 0,3 mm e con 0,5 mm a 35°. Per
tutti e tre: un solido da 22 facce, anteprima, conferma e
rigenerazione senza cache verificate. L'impronta delle tavole
usa il formato 76 prima dell'aggiunta e il 77 quando la
chiusura entra nella definizione. Originale intatto. Release
Linux ricompilata. Passano i CTest di anteprima Smusso, lettura
documento e tavole collegate. Il test multifoglio falliva anche
con il formato 76: la fixture retrodatava l'intestazione della
cache a 15 e lasciava il contatore introdotto dalla cache 19.
La fixture ora verifica che il contatore delle feature soppresse
sia zero e lo rimuove prima di scrivere la versione 15.
L'intera prova multifoglio riesce in Qt offscreen con gli oggetti
della Release, inclusi migrazione selettiva, impronte, revisioni,
annullamenti e PDF. Il lettore di produzione è lo stesso.

### Chiusura tangente su spline e raccordi

Smusso e Raccordo costante condividono il calcolo della chiusura
tangente. La misura nominale resta sullo spigolo selezionato.
Sul tratto aggiunto la distanza o il raggio scende a zero con
derivata nulla ai due estremi. Le sezioni generiche usano gli
appoggi esatti, anche se il bordo tangente è una B-spline.
Lo smusso generico risolve la distanza orientata verso l'interno
del supporto, evitando il salto sull'altro lato dello spigolo.
Nel raccordo il peso della sezione circolare usa le normali per
evitare perdita di precisione a raggio quasi nullo.

Per spline, rette tangenti e raccordi il tratto automatico
ha lunghezza pari a quattro misure nominali, limitata al 45%
del bordo adiacente. Lo smusso circolare piano/cilindro conserva
la regola della freccia. Il punto di chiusura deve essere regolare
con una tangente comune sui due lati. Il formato 78 salva anche
l'opzione di Raccordo costante. Le impronte delle tavole
continuano a usare 76 o 77 quando bastano a rappresentare
la definizione.

Le regressioni verificano raggio costante, smusso simmetrico e
smusso a due distanze su un profilo con raccordi spline.
Le due tracce e il bordo residuo condividono la tangente nel
punto finale, e la quota nominale rimane sul tratto selezionato.
Una prova aggiuntiva seleziona una parte di una spline e controlla
le transizioni verso l'altra parte e la retta tangente.

Sei regressioni mirate del kernel superate. Sul profilo spline
importato da STEP, i pannelli reali in Qt offscreen confermano
Raccordo costante e le tre modalità di Smusso. Ciascun risultato
è un unico solido, con anteprima, salvataggio FCAD78 e
rigenerazione senza cache verificati. Su «Senza nome.prt»,
stadio Unione 11, Raccordo a raggio 0,4 mm sui quattro
longitudinali verificato con lo stesso flusso. Release Linux
ricompilata e mappa aggiornata.

## Punti da non considerare ancora da correggere

- **Orfane iniziali:** 22 candidate tutte classificate; 16 rimosse, 6 query/cataloghi conservati intenzionalmente. Non rimangono 17 API legacy da decidere. Una nuova ricerca più estesa è attività di review, non prova di altre orfane. [Esito finale](review-legacy-api-2026-11-16.md).
- **Tema schede:** UI8–10 corretti, schede e tema Wayland ricontrollati con PASS il 17 novembre. Resta la copertura visiva di altri sistemi; i timeout storici non sono una regressione corrente dimostrata.
- **K2:** in produzione e verificato, non lasciato sperimentale. **Ellisse per estremi:** implementata con quattro estremi quotabili/vincolabili.
- **Superfici scala/posa:** riproduttore corretto nei casi documentati. **Flacone3 inverso:** fallimento storico non riprodotto sugli stessi record; resta esplicita la connessione tollerante, non una nuova patch da fare senza un caso negativo.
- **K11 Supporto:** correzione e copia unita verificate sulla versione delle prove; distinguere il file successivo indicato sopra.

## Ordine di prosecuzione

Il controllo globale K10 è esteso alla quota affine e alle mappe UV separabili, diagonali e oblique anche a rango incerto. Sono compresi i target B-spline a pesi positivi nativi o istanziati e le estrusioni a profilo aperto o chiuso con generatrice B-spline anche ritagliata o trasformata. Sono compresi anche i cilindri e le estrusioni di coniche anche ritagliate, riflesse o scalate in modo non uniforme. Nel multifaccia restano la copertura continua del materiale e il residuo fra facce curve con proiezione diversa dai grafici cartesiani verificati. La prosecuzione riguarda le famiglie escluse, i rami di Newton e la verifica del B-rep finale. Il lavoro numerico rimane sui casi residui del filone 1. Test pertinenti alle modifiche, compilazioni e analisi seriali.

Per K10.3 il checkpoint corrente copre i trim intervallari in domini
affini, il contatto di distanza sestica, le quote comuni sestiche e
razionali di grado superiore e le sorgenti inclinate su appoggi curvi
con giunzioni a T. [Prove e limiti](#copertura-k103-su-trim-e-appoggi-di-grado-superiore).

La [roadmap funzionale generale](roadmap.md) contiene anche nuovi strumenti e miglioramenti (saldature strutturate, pacchetto autonomo di rilascio, ulteriori casi HLR, prestazioni e budget GPU). Sono sviluppi separati, non bug pendenti di questa review.

Checkpoint18d0adc e riparazioni78d7268 pubblicati su richiesta dell’utente; CI44142011489 verde Linux/macOS. Il successivo lavoro numerico e il controllo globale del carrier a quota affine di segno stretto restano locali, con prove mirate e app completa aggiornate. Nessun CAD originale ricontrollato in questo passo e nessuna modifica alle prove precedentemente sigillate.

Il perimetro già supportato delle fin E/S/Q non equivale a quello dell’intero carrier: il provider globale copre target polinomiali e razionali a pesi positivi anche periodici e a gradi misti entro il budget algebrico, nativi o istanziati, quota affine anche con cambio di segno e UV affini anche oblique a rango incerto. Il controllo comprende anche estrusioni a profilo aperto o chiuso con generatrice B-spline anche ritagliata o trasformata. Sono compresi anche i cilindri e le estrusioni di coniche anche ritagliate, riflesse o scalate in modo non uniforme. Le altre famiglie globali restano nel filone2/3.

### Riferimenti ai punti dello schizzo e genealogia dei fianchi

1. Il centro e gli assi dell’ellisse classica perdono il proprio ruolo quando Taglia la converte in NURBS. Un riferimento esplicito ora segnala il punto mancante.
2. I quattro estremi che definiscono un’ellisse per estremi ricevono lo stesso trattamento. Il riferimento alla curva intera sopravvive.
3. Il centro del cerchio resta disponibile dopo la conversione in arco. Il punto usato per definire il raggio viene ritirato.
4. Taglia su una NURBS trasferisce soltanto i punti terminali originali ancora presenti. I poli ricostruiti non ereditano gli indici dei poli precedenti.
5. Spezza segue gli estremi originari di segmenti e spline e trasferisce i nodi conservati. Una maniglia segue la propria campata solo se questa resta integra.
6. Gli identificatori dei fianchi accompagnano segmenti e curve quando si eliminano costruzioni o riferimenti automatici. La sintassi dei nomi già pubblicati resta compatibile con le definizioni storiche.
7. I fianchi conservano il nome dopo uno spostamento parametrico. Quando il fianco viene eliminato e il risultato conserva nomi della stessa estrusione, il risolutore segnala la faccia mancante anche in presenza di geometria coincidente.
8. Il formato .prt 83 conserva la genealogia nella definizione, anche con cache B-rep disattivata. Il codec verifica i limiti e l’unicità degli identificatori in lettura e scrittura.
9. Undo e Redo ripristinano l’associazione con i tratti e conservano il massimo identificatore emesso. La firma della Tavola 2D usa i tratti vivi.
10. Una Serie ricostruita conserva gli identificatori delle copie rimaste. La corrispondenza della griglia segue sorgente, riga e colonna.

Rimangono i riferimenti composti a spigoli e vertici che derivano da un fianco ritirato, i risultati a valle che hanno perso tutti gli alias dell’estrusione di origine e i riferimenti parametrizzati lungo l’intero tratto, come la posizione frazionaria di un estremo Ponte. La variazione di cardinalità di una Serie continua a rimuovere i vincoli locali delle copie ricostruite.

[Modifica dello schizzo](../cad_sketch_edit.cpp) ·
[Genealogia dell’estrusione](../cad_forge.cpp) ·
[Risoluzione delle facce](../cad_topology_ref.cpp) ·
[Formato nativo](../cad_document_io.cpp) ·
[Prove di estrusione](../tests/test_extrusion_history.h).

Build Linux Release dell’app e del runner. Tutte le 16 suite CTest selezionate sono passate con le fixture isolate in una directory temporanea di /var/tmp. Nella prima esecuzione le suite 2D ereditavano il workspace condiviso /tmp/.forgecad e cercavano model check-in e pendenti nell’archivio sbagliato. La controprova con il codec 82 riproduceva il problema. La fixture delle revisioni native ora controlla intestazione FCC2 e schema minimo, così l’aumento della versione della cache geometrica resta compatibile con il test. Le prove hanno coperto la riapertura di una tavola da un check-in e il recupero del pendente.

La mappa di questo intervento ha superato il controllo su 881 file e 12.859 relazioni. Sono stati verificati i collegamenti dal viewport allo schizzo, dallo schizzo alla definizione persistente e dal costruttore e dal risolutore ai nomi topologici.

### Venti controlli successivi su riferimenti, anteprime e K10.6

1. Uno spigolo con nome composto leggibile ora segnala il fianco ritirato se il nome composto è scomparso.
2. Lo stesso controllo vale per la risoluzione di un vertice composto. I nomi ancora presenti continuano a essere la prima scelta.
3. Il risolutore cerca la provenienza anche fra gli operandi di una booleana che ha assorbito interamente uno dei corpi.
4. Le variazioni del conteggio usano le mappe di Serie per segmenti e curve, incluse le copie che cambiano indice nella griglia.
5. Con due Serie nello stesso schizzo, ogni variazione parte dagli indici risultanti dalla variazione precedente.
6. La variazione rimappa anche i tratti usati da Sweep, guide Loft ed Elica. La perdita di un tratto effettivamente usato produce un errore specifico.
7. Nelle ripetizioni variabili un appoggio nominato deve risolversi con la stessa regola dello schizzo principale.
8. Una tavola da un modello senza cache verifica l’appoggio prima di ricostruire il corpo e riporta il profilo sul piano nominato.
9. Modifica Taglia ripristina la regione a partire dal punto salvato sulla geometria, anche se cambia molto l’area della regione.
10. Modifica Taglia richiede una nuova scelta quando il corpo da tagliare è mancante.
11. Un utensile storico mancante richiede una nuova scelta anche se nell’elenco sono disponibili un corpo diverso o un piano fisso.
12. Le prove GUI di Taglia e degli strumenti di superficie usano il pulsante di conferma comune del pannello.
13. In Estendi a riferimento è stato verificato il ricalcolo dei parametri pendenti prima della conferma.
14. La pubblicazione delle regioni annulla la validità dei worker di anteprima appartenenti alla generazione precedente.
15. Le chiavi di anteprima distinguono i gruppi di regioni, il rifilo reciproco, il modo e il verso di proiezione.
16. K10.6 ripete la prova con il secondo primo se il peso omogeneo del testimone si annulla modulo il primo.
17. Lo stesso secondo tentativo copre un fattore comune affine introdotto dalla riduzione modulare.
18. L’uguaglianza dei rapporti dei pesi lungo campate native usa il prodotto arrotondato e il suo residuo FMA.
19. Lo stesso confronto vale per gli intervalli locali. Per gli importi molto piccoli resta il percorso precedente che richiede prodotti esattamente rappresentabili.
20. È stato controllato il caso della lamina estrusa da un solo segmento. I suoi spigoli e vertici possono condividere nomi composti. Per distinguere rami coincidenti serve una provenienza topologica aggiuntiva.

Restano aperti i nomi composti abbreviati in hash, il riaggancio di rami omonimi e la migrazione degli appoggi anonimi. Nel kernel restano il testimone razionale al primo quartile, il fattore fuori dominio introdotto dall’elevazione di grado e il costo delle scansioni iniziali delle coppie. Una fessura larga un solo ULP può essere provata senza un punto interno rappresentabile da mostrare nella diagnostica.

[Risoluzione topologica](../cad_topology_ref.cpp) ·
[Serie variabile](../cad_pattern_variation.cpp) ·
[Preparazione della tavola](../cad_drawing_file.cpp) ·
[Pannello Taglia](../forgeCad2026_dialogs_trim.cpp) ·
[Certificatore K10.6](../kernel/fk_mapping_trim_witness.cpp).

Verifica Linux Release completata con 25 suite CTest, inclusi i controlli di copertura, il Wrap pubblico, Taglia nel kernel e le revisioni delle tavole. La prova separata di picking ha verificato il ripristino asimmetrico della parte e gli operandi storici mancanti. Le fixture applicative sono state eseguite con una directory temporanea isolata.
La mappa finale è aggiornata e verificata su 881 file e 12.882 relazioni.

### Venti controlli su Spline di ponte, appoggi legacy e rifili di Wrap

1. **Spezza su segmento.** La posizione frazionaria segue il pezzo iniziale.
2. **Ramo finale.** Lo stesso riferimento si sposta al pezzo finale quando il punto si trova oltre la divisione.
3. **Estremo comune.** Il parametro esatto di divisione conserva il lato di valutazione richiesto dal Ponte.
4. **Taglia su segmento.** La porzione sopravvissuta conserva l’attacco. Un punto eliminato lascia una sorgente mancante.
5. **Cerchio.** Il Ponte segue il parametro angolare lungo l’arco che sostituisce il cerchio.
6. **Cucitura periodica.** Il riferimento in fondo al periodo rimane sullo stesso punto, anche quando il nuovo dominio attraversa la cucitura.
7. **Arco.** Le posizioni frazionarie restano valide su entrambe le parti prodotte da Spezza.
8. **Ellisse.** Il parametro angolare viene convertito nel parametro Bézier razionale del pezzo conservato.
9. **Ellisse per estremi.** Si usa la stessa conversione con i quattro punti della definizione.
10. **Spline a più campate.** Si conserva la posizione anche quando il pezzo contiene nodi interni prima del taglio.
11. **NURBS razionale.** L’estremo segue la riparametrizzazione proiettiva imposta dalla normalizzazione dei pesi del pezzo.
12. **NURBS di grado uno.** Si aggiorna anche l’indice di campata e si distingue ciascun lato di una piega.
13. **Storia e codec.** Taglia, Undo, Redo e riapertura mantengono sia il riferimento sopravvissuto sia quello diventato mancante.
14. **Inserimento di un nodo spline.** Vincoli, maniglie, sorgenti puntuali esterne e centro associativo di Serie seguono il nodo conservato. Una frazione di campata senza provenienza dimostrabile richiede una nuova selezione.
15. **Schizzo 3D locale.** Rimuovere una riga cambia l’indice dei nodi successivi conservandone l’identità. Undo e Redo locali ripristinano geometria e mappa.
16. **Dipendenti dello schizzo 3D.** La mappa raggiunge gli altri schizzi e le funzioni. Il riferimento a un nodo rimosso rimane distinto da un riferimento esplicito all’estremo della curva e sopravvive come mancante nel file.
17. **Appoggio planare legacy.** All’apertura per modifica, il B-rep verificato permette di nominare l’appoggio prima che il piano venga spostato dalla rigenerazione.
18. **Appoggi dubbi.** Il caso sul bordo, la lettura senza cache, l’anteprima del file e i percorsi di tavole e revisioni conservano la definizione storica.
19. **K10.6, testimoni ai quartili.** Il confronto modulare si estende alle due sezioni ai quartili. Sono esercitati entrambi i versi delle prove di copertura e di fessura, incluso un Wrap pubblico di grado dodici.
20. **K10.6, basi elevate.** Il confronto elimina il fattore fuori dal dominio associato all’elevazione quando il grado effettivo è provato dagli intervalli e la divisione è esatta modulo il primo.

Rimangono i nomi di spigoli e vertici condivisi su alcune lamine da un solo segmento e gli alias storici abbreviati in hash. Il primo caso richiede di distinguere i ruoli dei rami nella genealogia. Il secondo può richiedere il B-rep storico. Restano da trattare anche le posizioni frazionarie su uno schizzo selezionato per intero e il costo delle scansioni iniziali delle coppie di rifili.

[Mappe dello schizzo](../cad_sketch_edit.cpp) ·
[Schizzo 3D](../forgeCad2026_dialogs_sketch.cpp) ·
[Riferimenti dei dipendenti](../forgeCad2026_viewport_document.cpp) ·
[Lettura dei documenti](../cad_document_io.cpp) ·
[Certificatore di Wrap](../kernel/fk_mapping_trim_witness.cpp).

La build Linux Release e tutte le 16 suite CTest mirate sono passate. Le prove includono schizzo 2D e 3D, Undo/Redo, nuova apertura del .prt, carte del Wrap e rifili, genealogia dell’estrusione, cache, tavole collegate e revisioni native. Le fixture applicative sono state eseguite con una directory temporanea isolata.
La mappa architetturale verifica 881 file e 12.886 relazioni. Sono stati controllati i collegamenti in ingresso e in uscita per la rimappatura del Ponte, l’aggiornamento dello schizzo 3D, l’apertura con cache e il certificatore dei rifili.

### K10.6 — Scansione delle coppie di rifili

Per gli appoggi sparsi, il certificatore ordina gli inviluppi chiusi
sull’asse con meno sovrapposizioni proiettate. Conserva le coppie che
si toccano anche in un solo punto e le passa alla prova nell’ordine
della selezione, così il budget geometrico viene consumato come prima.
Per gruppi piccoli, inviluppi non finiti o molte sovrapposizioni
proiettate usa la scansione diretta.

Il confronto con la scansione esaustiva restituisce le stesse coppie
nello stesso ordine su 4.000 insiemi generati, inclusi inviluppi
degeneri e non finiti. Con 56 inviluppi sparsi e una coppia candidata,
la sola scansione scende da 7,9–8,1 µs a circa 1,3 µs in una prova
isolata su Linux. La regressione sposta 54 appoggi distanti lungo Y
e verifica sia la copertura della giunzione valida sia il rifiuto
della fessura, invertendo l’ordine degli appoggi.

L’eseguibile Linux Release è stato ricompilato. Passano sei suite
CTest, inclusi i 252 casi di validazione globale. La mappa
architetturale è aggiornata e verificata. Restano aperti i gruppi densi che esauriscono
il budget geometrico.

[Certificatore](../kernel/fk_mapping_trim_witness.cpp) ·
[Regressione Wrap](../kernel/tests/test_surface_mapping.cpp).

### Spline di ponte — Schizzo selezionato per intero

Rilievo riprodotto in Linux Release con tre segmenti consecutivi.
L’estremo del Ponte parte da (4, 2), a metà del secondo segmento.
Dopo Spezza a (2, 0) sul primo segmento, lo stesso riferimento
restituisce (3, 0), sulla seconda metà del segmento spezzato.
Se il riferimento identifica direttamente il secondo segmento,
l’estremo rimane a (4, 2).

Il percorso dello schizzo intero concatena di nuovo le entità a
ogni rigenerazione. Prima della correzione il Ponte riutilizzava l’indice del tratto
nel nuovo percorso. La mappa di Spezza copriva i riferimenti a entità.
La correzione conserva l’entità che ha generato il tratto e il verso
usato dal percorso.

[Risoluzione del Ponte](../cad_spatial_sketch.cpp) ·
[Composizione del percorso](../cad_features.cpp) ·
[Rimappatura](../forgeCad2026_viewport_sketch.cpp).

La modifica dello schizzo conserva il percorso precedente fino alla
rimappatura dei due estremi. Ogni tratto del profilo porta l’origine
nella geometria dello schizzo e il verso di percorrenza. Il Ponte usa
questa origine per individuare il tratto dopo Spezza e mantiene il
parametro frazionario sull’intervallo sopravvissuto. Se la catena viene
percorsa al contrario, si conserva il verso geometrico della tangente.
Al nodo di una polilinea si usa il riferimento diretto se serve per
valutare la campata dal lato originale. Se il tratto risulta rimosso
o il nuovo percorso non lo identifica, il riferimento viene segnalato
come mancante. La correzione è compatibile con le definizioni .prt esistenti.

1. Spezza sul primo segmento della catena di tre tratti. L’attacco
   rimane a (4, 2), e il suo indice passa da 1 a 2.
2. Il secondo estremo, memorizzato con il solo indice dello schizzo,
   segue il terzo segmento dal tratto 2 al tratto 3.
3. Una seconda divisione prima dell’attacco conserva il punto.
4. Spezza su un segmento successivo conserva l’attacco precedente.
5. Spezza sul segmento agganciato conserva la frazione sul primo
   frammento quando il punto è prima del taglio.
6. Sul punto di divisione viene scelto il lato originale di valutazione.
7. L’attacco oltre il taglio segue il secondo frammento.
8. Spezza prima di un segmento percorso al contrario conserva punto
   e orientamento della tangente.
9. Spezza sul segmento agganciato e percorso al contrario conserva
   l’attacco sul frammento corretto.
10. L’eliminazione del primo segmento può invertire l’intera catena.
    La tangente geometrica del Ponte mantiene il proprio verso.
11. Un contorno chiuso riorientato dal costruttore del profilo conserva
    il tratto agganciato.
12. Un attacco G2 su una spline successiva alla divisione conserva
    posizione, tangente e curvatura.
13. Sul nodo di una polilinea resta disponibile la campata entrante.
14. Sullo stesso nodo resta disponibile la campata uscente, con la sua
    tangente distinta.
15. La rimozione della sorgente produce un riferimento mancante.
    Il riferimento resta mancante anche dopo un’altra divisione.
16. Undo e Redo ripristinano l’indice corrispondente al rispettivo percorso.
17. Alla riapertura di un .prt senza cache il Ponte si rigenera con
    l’attacco nella posizione verificata.

[Prove del viewport](../tests/test_viewport.cpp) ·
[Rimappatura del Ponte](../cad_spatial_sketch.cpp) ·
[Origini del percorso](../cad_features.cpp).

Release Linux ricompilata. Tutti i 17 punti e le 12 suite CTest
mirate sono passati in Qt offscreen. Mappa architetturale
aggiornata e verificata.

### Lamine estruse — Identità di spigoli e vertici

Su una lamina da un segmento, i quattro bordi avevano lo stesso nome
composto. Invertendo un’estrusione da +3 a −3 mm, il riferimento
alla fine tornava erroneamente sul piano di partenza a quota 0.
La costruzione dichiara ora il tratto sorgente, il livello di estrusione
e l’estremo del tratto. L’identità del montante condiviso include le
origini da entrambi i lati. I riferimenti topologici dichiarati seguono
questi ruoli. Quando il ruolo scompare, ForgeCAD segnala il riferimento
mancante anche in presenza di geometria coincidente.

1. I quattro spigoli della lamina elementare hanno nomi distinti.
2. I quattro vertici della stessa lamina hanno nomi distinti.
3. Il cambio di segno conserva inizio, fine e montanti.
4. Anche i riferimenti ai quattro vertici seguono il cambio di segno.
5. Il cambio di altezza conserva gli attacchi della fine.
6. L’estrusione simmetrica conserva i ruoli alle due quote.
7. Le due distanze indipendenti conservano i ruoli ai due livelli.
8. I nomi composti storici identificano ancora le entità
   nella geometria originale mediante il punto salvato.
9. Il montante tra due segmenti registra entrambi gli estremi sorgente.
10. L’eliminazione del primo tratto, con inversione di percorrenza,
    conserva montante e vertice del tratto rimanente.
11. L’alias del tratto eliminato risulta mancante anche sul montante
    condiviso fisicamente conservato.
12. Un segmento coincidente aggiunto dopo la rimozione riceve una
    provenienza distinta.
13. Catene disgiunte producono lamine con nomi indipendenti.
14. Sul profilo curvo aperto, il bordo mantiene la provenienza dell’arco.
15. Una trasformazione a valle eredita i ruoli di spigoli e vertici.
16. I ruoli passano attraverso un risultato intermedio quando si
    registra la genealogia della funzione finale.
17. La cache .prt ripristina ruoli dichiarati e nomi composti.
18. L’apertura senza cache ricostruisce le stesse tabelle dei nomi.
19. La cache precedente con sole etichette delle facce resta leggibile.
    La successiva rigenerazione assegna i ruoli nuovi.
20. La cache con un ruolo duplicato o con un indice di vertice
    inesistente viene scartata. La definizione parametrica si riapre.

La correzione è compatibile con le definizioni .prt esistenti. Lo schema 3 del
record opzionale di genealogia aggiunge tabelle per spigoli e vertici
e continua a leggere gli schemi 1 e 2. Gli alias storici abbreviati in
hash rimangono un punto della revisione.

[Origini del kernel](../kernel/fk_extrude.cpp) ·
[Nomi e genealogia](../cad_element_names.cpp) ·
[Prove di estrusione](../tests/test_extrusion_history.h).

Release Linux ricompilata. Passano i 20 controlli mirati e le
12 suite CTest in Qt offscreen. Mappa architetturale aggiornata
e verificata.

### Alias topologici compatti — 20 verifiche del riferimento storico

La prova iniziale salva il nome compatto di una faccia e rigenera
una faccia coincidente con lo stesso indice e un nome diverso.
Il risolutore precedente agganciava la seconda faccia per indice.
Ora segnala l’alias mancante. I riferimenti con un nome compatto
tuttora presente seguono la genealogia. In presenza di più
candidati con lo stesso nome, un solo candidato deve contenere il
punto scelto entro la tolleranza già usata dal risolutore.

Un alias storico si può recuperare sul B-rep letto da una cache
verificata quando la ricostruzione dei nomi della sola funzione
lo associa a un’unica entità. Devono concordare anche indice,
tipo, contesto e punto salvato. Il salvataggio .prt aggiorna
il riferimento quando il nome genealogico di quella stessa
entità è univoco. La codifica usata per l’impronta delle tavole
preserva il riferimento storico.

1. Un hash effettivamente generato per una faccia viva si risolve per nome.
2. Un hash effettivamente generato per uno spigolo vivo si risolve per nome.
3. Un hash effettivamente generato per un vertice vivo si risolve per nome.
4. La faccia coincidente con provenienza diversa viene respinta.
5. Lo spigolo coincidente con provenienza diversa viene respinto.
6. Il vertice coincidente con provenienza diversa viene respinto.
7. L’hash della faccia sopravvive a traslazione e perdita dell’indice salvato.
8. L’hash dello spigolo sopravvive alla stessa modifica.
9. L’hash del vertice sopravvive alla stessa modifica.
10. Un tipo geometrico incompatibile impedisce la risoluzione nei tre casi.
11. Fra sei facce con lo stesso hash, la sola faccia che contiene
    il punto risolve il riferimento.
12. Un punto comune a più facce omonime produce un esito ambiguo.
13. Un punto esterno a tutte le facce omonime produce un esito ambiguo.
14. Un nome con una sequenza estranea al formato esadecimale mantiene
    il percorso ordinario di risoluzione.
15. La geometria rigenerata priva di cache verificata lascia mancante
    l’alias storico assente dalla genealogia corrente.
16. La cache .prt verificata consente di riconoscere l’alias storico univoco.
17. Un’altra base o un proprietario diverso rendono inapplicabile
    il recupero tramite cache.
18. Indice, contesto o punto incongruente impediscono il recupero.
19. La definizione codificata per l’impronta della tavola conserva
    il nome storico del riferimento.
20. Il salvataggio .prt senza cache promuove il nome verificato.
    La successiva rigenerazione risolve il riferimento con quel nome.

Per i documenti privi della geometria storica, un hash scomparso resta
da riparare manualmente. Gli alias e il formato della definizione .prt
mantengono la compatibilità con i file esistenti.

[Risoluzione topologica](../cad_topology_ref.cpp) ·
[Genealogia da cache](../cad_element_names.cpp) ·
[Regressioni](../tests/test_extrusion_history.h).

Release Linux ricompilata. Passano i 20 controlli e le 12 suite
CTest in Qt offscreen. Mappa architetturale aggiornata e verificata.

## Spline di ponte e riferimenti storici alle lamine

Nei documenti precedenti i quattro spigoli di una lamina estrusa
rettilinea possono condividere il nome `E(...)`. Lo stesso vale
per i quattro vertici con il nome `V(...)`. Quando l’estrusione
passa da +3 a −5 mm, il punto salvato sul profilo finale può
risultare più vicino al bordo sul piano dello schizzo e il
ponte può cambiare bordo.

All’apertura e durante il salvataggio nativo il riferimento
riceve il ruolo univoco se il B-rep verificato conferma indice,
tipo, contesto, punto e fianco di origine. Per una vecchia cache
con le sole etichette delle facce, il codec recupera i ruoli di
un’estrusione rettilinea a distanza quando il B-rep rigenerato
coincide byte per byte con quello salvato e le etichette delle
facce coincidono. I record storici senza questa prova restano
utilizzabili con l’alias originale. Il codec per l’impronta
sulle tavole usa almeno il formato 79 quando la definizione
include una Spline di ponte e conserva i nomi ricevuti.

Le regressioni coprono apertura, salvataggio senza cache,
inversione prima del primo salvataggio e Annulla, sia con le
etichette complete sia con le sole etichette delle facce.
Verificano entrambi gli estremi del ponte e la conservazione
della frazione d’attacco. Coprono inoltre il bordo di Estendi
superficie e i casi inconcludenti per angolo condiviso, punto
fuori dal tratto, indice, contesto, proprietario, cache assente
e B-rep diverso.

Release Linux ricompilata. Passano 20 suite CTest in Qt offscreen.
Vista architetturale aggiornata e verificata.

[Codec e recupero dei ruoli](../cad_document_io.cpp) ·
[Prova topologica e migrazione](../cad_topology_ref.cpp) ·
[Regressioni](../tests/test_extrusion_history.h).


## Spline di ponte dopo la disconnessione dello schizzo

Eliminando il tratto centrale di una catena, il percorso
intero non era più disponibile e i due estremi del ponte
risultavano mancanti anche se i loro tratti esistevano ancora.
La rimappatura riprende il tratto e il parametro nativi già
individuati per ciascun estremo. Se la catena non è più
percorribile, conserva l’attacco diretto quando rappresenta
lo stesso lato del nodo e corregge il verso della tangente.
Se il tratto è stato eliminato o il nuovo riferimento non
può rappresentare la derivata unilaterale, segnala la sorgente
mancante.

La prova mirata riproduce il problema sul codice precedente.
Dopo la correzione verifica i due estremi con entrambi i
versi del percorso, Annulla/Ripeti e la riapertura del `.prt`
senza cache. Su una polilinea conserva la campata uscente.
Su una spline quadratica percorsa al contrario distingue
l’attacco di posizione dalla derivata del lato sinistro.

Release Linux ricompilata. Passano 14 suite CTest in Qt offscreen.
Vista architetturale aggiornata e verificata.

[Rimappatura](../cad_spatial_sketch.cpp) · [Regressioni](../tests/test_viewport.cpp).


## Spline di ponte dopo il disegno di nuove entità

La conferma di un nuovo segmento poteva cambiare l’ordine
del percorso o renderlo disgiunto mentre gli estremi del ponte
conservavano indici riferiti alla disposizione precedente.
La conferma dei comandi di disegno acquisisce lo schizzo
prima della modifica e rimappa i soli riferimenti dei ponti
che puntano allo schizzo intero. Se la catena resta unica,
ogni estremo segue il proprio tratto nell’ordine aggiornato.
Se la nuova entità forma una catena distinta, il riferimento
viene conservato sul tratto originario quando il suo lato è
rappresentabile. La stessa rimappatura si applica alla
conferma di archi, curve, contorni primitivi, rettangoli e asole.

La prova riproduce il difetto con due clic su Polilinea.
Sono verificati il prolungamento della catena, una linea di
costruzione, un cerchio separato, l’uscita dallo schizzo,
Annulla/Ripeti e la riapertura di un `.prt` senza cache.

Release Linux ricompilata. Passano 18 suite CTest in Qt offscreen.
Vista architetturale aggiornata e verificata.

[Eventi di disegno](../forgeCad2026_viewport_interaction.cpp) ·
[Conferma e rimappatura](../forgeCad2026_viewport_sketch.cpp) ·
[Regressioni](../tests/test_viewport.cpp).


## Spline di ponte dopo Ripetizione, Offset e Sposta nello schizzo

Ripetizione, Offset e Sposta confermano le modifiche attraverso
un comando condiviso. Una copia disgiunta o un tratto spostato
potevano separare la catena e lasciare al ponte gli indici
precedenti. La conferma confronta ora i due stati dello schizzo
usando le mappe dell’operazione e conserva il tratto sorgente.
La modifica del passo rimappa il percorso dopo il risolutore
anche quando il numero delle copie e i loro indici restano uguali.

La regressione riproduce la perdita degli agganci con una
ripetizione lineare e controlla anteprima, conferma respinta,
Annulla/Ripeti e rigenerazione. Verifica inoltre Offset con
geometria provvisoria, Sposta con e senza copia e una ripetizione
che da connessa diventa disgiunta cambiando il passo. In
quest’ultimo caso il ponte segue l’istanza spostata.

Release Linux ricompilata. Passano 20 suite CTest in Qt offscreen.
Vista architetturale aggiornata e verificata.

[Conferma delle modifiche](../forgeCad2026_viewport_sketch.cpp) ·
[Regressioni](../tests/test_viewport.cpp).


## Spline di ponte dopo il passaggio a costruzione

Un segmento passato a costruzione esce dal percorso dello
schizzo intero. Gli indici del percorso potevano scorrere e
spostare il ponte su un tratto diverso o rendere l’ultimo
estremo irrisolvibile. Costruzione e Asse di simmetria
confrontano ora il percorso prima e dopo il cambio di ruolo.
Gli agganci ai tratti superstiti conservano punto e verso.
Quando il percorso resta unico, un tratto escluso dal percorso
è segnalato come mancante per il riferimento allo schizzo intero.
Un aggancio diretto allo stesso segmento continua a risolversi.

La regressione riproduce il salto escludendo il primo tratto.
Verifica il reinserimento nel profilo e il caso della curva
di collegamento che passa a costruzione. Copre anche la
rimozione del solo ruolo di asse, la rigenerazione, Annulla/Ripeti
e la riapertura di un `.prt` senza cache.

Release Linux ricompilata. Passano 20 suite CTest in Qt offscreen.
Vista architetturale aggiornata e verificata.

[Comandi di ruolo](../forgeCad2026_viewport_sketch.cpp) ·
[Regressioni](../tests/test_viewport.cpp).

## Spline di ponte dopo Converti spigoli e curve e Sezione nel piano dello schizzo

Il difetto si riproduceva con una Spline di ponte agganciata in due punti
a uno schizzo selezionato per intero. Convertire in geometria di profilo
uno spigolo disgiunto già presente come costruzione, oppure aggiungere
la sezione disgiunta di una superficie, interrompeva il percorso unico.
I due estremi del ponte conservavano gli indici del vecchio percorso e
perdevano il tratto sorgente.

Entrambi i comandi ora usano la geometria dello schizzo precedente alla
modifica per risalire al tratto di ciascun aggancio. Nel caso disgiunto
ogni estremo conserva un riferimento diretto al proprio segmento.
Se lo spigolo viene convertito come costruzione, il ponte della prova
continua a riferirsi allo schizzo intero.

Le due regressioni hanno riprodotto il difetto sui comandi del viewport.
Verificano posizione, verso della tangente e curvatura per entrambi gli
estremi. Per Converti coprono anche la rigenerazione all’uscita dallo
schizzo, Annulla/Ripeti e la riapertura di un documento senza cache.

Release Linux ricompilata. Passano tutte le 22 suite CTest mirate in Qt offscreen.
Mappa architetturale aggiornata e collegamenti dei due comandi verificati.

[Comandi](../forgeCad2026_viewport_sketch.cpp) · [Regressioni](../tests/test_viewport.cpp).

## Venti controlli sugli agganci della Spline di ponte

La revisione prosegue dai comandi Converti e Sezione. I controlli 1–15 seguono le modifiche della geometria di schizzo nel viewport. I controlli 16–20 verificano la costruzione del ponte su curve 3D esterne.

### Vincoli e quote nello schizzo

1. **Vincolo Orizzontale.** Su tre segmenti a contatto, aggiungere Orizzontale al primo poteva separarlo dagli altri due. Riprodotto e corretto il distacco degli estremi del ponte dai due segmenti superstiti.
2. **Prima quota lineare.** Portare la lunghezza da 4 a 8 mm scala l’intera catena. Il ponte mantiene entrambi i riferimenti allo schizzo intero. I punti di attacco passano a (2, 0) e (14, 8) mm.
3. **Modifica di una quota.** Portare lo stesso tratto da 8 a 12 mm senza coincidenze esplicite separa il percorso. Riprodotta e corretta la perdita degli agganci. Un estremo segue il segmento allungato al 25%, l’altro resta fermo. Verificati anche Annulla, Ripeti e rigenerazione.
4. **Quota in conflitto con Fissa.** Il comando respinge la quota incompatibile. Restano il solo vincolo originale, le due posizioni e le direzioni di attacco.
5. **Quota con coincidenze esplicite.** Portare il primo tratto da 4 a 6 mm mantiene il percorso unico. Il ponte conserva il primo e l’ultimo segmento nelle rispettive posizioni relative del 25% e 75%.

### Trascinamento nel viewport

6. **Trascinamento di un estremo.** Separando con il mouse un segmento da una curva convertita, il rilascio conserva il punto e il verso di entrambi gli agganci. Verificati anche la rigenerazione, Annulla/Ripeti e la riapertura senza cache.
7. **Trascinamento dell’intero segmento.** Traslando il segmento dalla sua parte centrale, il ponte segue i tratti sorgenti anche quando il percorso si separa.
8. **Riferimento temporaneo prima dei tratti di profilo.** La copia per Annulla elimina la cache inutilizzata e compatta gli indici. Il rilascio usa gli indici dello schizzo all’inizio del gesto e conserva il segmento corretto.
9. **Disconnessione transitoria.** Riportare l’estremo sulla curva prima di rilasciare il mouse conserva entrambi gli agganci allo schizzo intero.
10. **Chiusura di un contorno orario.** Trascinare l’ultimo estremo sul primo cambia ordine e verso del percorso. Entrambi gli agganci conservano il punto e la direzione originari sui rispettivi segmenti.

### Proiezioni e sezioni associative

11. **Allungamento della sorgente proiettata.** La rigenerazione mantiene il percorso unico e porta l’aggancio a tre quarti del tratto da (4, 3) a (4, 6) mm.
12. **Spostamento della proiezione.** Se il segmento proiettato si separa dal segmento locale, il primo estremo resta sul segmento locale e il secondo segue la proiezione fino a (8, 7) mm. Il caso falliva prima della correzione.
13. **Sorgente mancante e ripristino.** La rimozione della sorgente segnala l’errore sullo schizzo e sul ponte. Ripristinare la medesima sorgente permette di rigenerare il ponte.
14. **Spostamento della lamina sezionata.** Traslare la lamina di 3 mm porta con sé solo l’aggancio alla sua sezione. Il caso falliva prima della correzione.
15. **Riapertura senza cache.** Una curva proiettata procedurale di grado zero riacquista la sua geometria durante la lettura del documento. Il ponte rigenerato conserva entrambi gli estremi entro 1e-8 mm.

### Continuità su NURBS con domini parametrici estremi

Per i punti 16–19 la sorgente è una curva 3D esterna. Il controllo cambia il dominio parametrico mantenendo fermi i poli della sorgente. Con la correzione i sei poli del ponte coincidono con quelli calcolati sul dominio [0, 1] entro 1e-11 mm.

16. **Tangente G1 su dominio contratto.** Su una NURBS quadratica con dominio da 0 a 2⁻⁵²⁰ il ponte accetta la tangente finita che prima segnalava come indefinita.
17. **Tangente G1 invertita.** Sulla stessa curva con dominio da 0 a 2⁵⁵⁰ e verso invertito, la maniglia conserva orientamento e lunghezza. In precedenza la costruzione falliva.
18. **Curvatura G2.** Con dominio da 0 a 2⁵³⁵ e derivata seconda subnormale, la correzione elimina uno scostamento di circa 0,000321 mm su un polo.
19. **Retta con richiesta G2.** Il ponte si costruisce anche con dominio da 0 a 2¹⁰²², velocità subnormale e accelerazione nulla. In precedenza la costruzione falliva.
20. **Estremo stazionario.** Su una quadratica con i primi due poli coincidenti, la tangente veramente nulla produce una diagnosi. Sullo stesso punto il solo vincolo di posizione resta valido.

Una prova numerica supplementare ha confrontato le derivate ai due estremi in 72 combinazioni di scala fisica, verso, influenza e dominio. Tutte sono passate. La correzione opera sulle derivate rappresentabili in `double` restituite dalla curva sorgente.

La Release Linux e il runner sono stati ricompilati. Tutte le 31 suite CTest selezionate passano in Qt offscreen. Una prova preesistente del pannello Proiezione leggeva le istruzioni di selezione per verificare un errore di conferma. La prova ora verifica il messaggio visibile nel campo dedicato prima e dopo il cambio di modalità. La mappa architetturale è aggiornata e verificata su 919 file e 13.205 relazioni.

Le regressioni sono nel [runner del viewport](../tests/test_viewport.cpp), nelle [prove di trascinamento](../tests/test_sketch_interaction.h), nei [riferimenti collegati](../tests/test_sketch_linked_refs.h) e nelle [prove di riapertura delle proiezioni](../tests/test_projected_curve_references.h).

## Punti 21–40 della revisione della Spline di ponte

### Quote dal pannello dell’entità

21. **Rotazione di un segmento.** Impostare 90° separa il segmento da una curva convertita rigida. Dopo la correzione il ponte segue il segmento fino a (0, 2) mm e conserva il secondo attacco sulla curva.
22. **Raggio di un arco.** Passare da 4 a 6 mm separa l’arco di quarto di cerchio dalla curva convertita. L’attacco a metà arco segue il raggio lungo la bisettrice, l’altro conserva posizione, tangente e curvatura.
23. **Il secondo semiasse dell’ellisse diventa maggiore.** Portarlo da 2 a 6 mm spostava gli agganci di un quarto di giro. La correzione conserva il primo sul semiasse X a (4, 0) mm e il secondo sul semiasse Y a (0, 6) mm. La prova copre sia il riferimento allo schizzo intero sia quello diretto all’ellisse.
24. **Il primo semiasse torna maggiore.** Portarlo da 4 a 7 mm conserva il quadrante e il verso di entrambe le tangenti anche nel passaggio inverso. Verificati Annulla e Ripeti.
25. **Centro e diametro di un cerchio.** Portare il diametro a 12 mm e il centro a (2, 3) mm conserva la posizione angolare degli attacchi, che seguono il cerchio fino a (2, 9) e (−4, 3) mm.

### Applicazione del vincolo Pierce

26. **Faccia piana.** Portare il giunto da (4, 0) a (6, 0) mm con Pierce separa due segmenti privi di coincidenza. Il ponte resta associato ai due tratti.
27. **Faccia rifilata.** Il limite della faccia porta il giunto a (6, 3) mm. L’attacco sul secondo segmento rimane a (4, 3) mm.
28. **Curva 3D trasversale.** Il punto di intersezione è (6, 1) mm. L’attacco al 25% del segmento spostato segue il giunto fino a (1,5; 0,25) mm. La prova verifica i versi delle tangenti, Annulla/Ripeti e la riapertura senza cache.
29. **Coincidenza esplicita.** Lo stesso vincolo su due segmenti con estremi coincidenti muove il giunto comune mantenendo i riferimenti allo schizzo intero.
30. **Curva complanare.** Il comando respinge la sorgente priva di un punto di attraversamento univoco. Geometria dello schizzo e agganci rimangono quelli precedenti.

### Modifica dei nodi dall’editor della spline

31. **Inserimento di un nodo prima dell’attacco.** La posizione relativa al percorso cambia, mentre la campata identificata dagli stessi due nodi conserva punto e tangente. La prova copre l’aggancio diretto, lo schizzo intero, Annulla/Ripeti e la riapertura senza cache.
32. **Eliminazione di un nodo.** Il ponte conserva l’estremo su una campata superstite e segnala come mancante quello sulla campata eliminata.
33. **Nodo angoloso percorso al contrario.** La direzione di percorrenza distingue la campata entrante da quella uscente. Se la modifica conserva un solo lato, resta valido l’attacco su quel lato.
34. **Estremo divenuto nodo interno.** L’aggancio di sola posizione continua a seguire il nodo. L’aggancio diretto G2 resta segnalato come mancante perché la derivata del nuovo lato è diversa.
35. **Inserimento di un polo NURBS.** I poli di controllo di una NURBS generica non identificano le campate come i nodi di una spline interpolante. I due riferimenti privi di corrispondenza restano segnalati come mancanti.

### Selezione di una campata NURBS stretta in parametro

36. **Clic sulla curva esterna.** In una quadratica con una campata fra 0,321 e 0,322, la selezione raggiunge la sommità che il campionamento uniforme saltava. Una scansione di 201 posizioni verifica anche il tratto vicino a un secondo ramo, con soglia di 0,005 mm sul modello di prova.
37. **Snap su un punto interno.** Con lo snap attivo, un clic sul fianco della campata individua il punto richiesto entro 0,001 mm.
38. **Traccia evidenziata.** La traccia disegnata include la sommità della campata stretta. La prova verifica le coordinate della traccia generata dal viewport.
39. **Scelta tra due sorgenti locali.** Con una retta vicina alla sommità, il clic seleziona la NURBS sotto il cursore.
40. **Estremo di un intervallo rifilato.** Lo snap restituisce esattamente la frazione zero sul limite iniziale del rifilo, anche quando il limite cade fra due nodi.

I 201 clic hanno dato uno scarto massimo di 0,00157 mm sulla curva di prova. Il controllo riguarda la scelta in coordinate schermo su rami distinguibili in proiezione.

Release Linux e runner ricompilati. Tutte le 35 suite CTest selezionate passano in Qt offscreen. Mappa architetturale aggiornata e collegamenti tra pannelli, selezione, campate e rimappatura verificati.

[Prove di quota e selezione](../tests/test_viewport.cpp) · [Modifica dei nodi](../tests/test_sketch_interaction.h) · [Pierce](../tests/test_sketch_tools_refs.h).

## Punti 41–60 della revisione della Spline di ponte

### Estendi nello schizzo

41. **Fine del segmento.** Allungando da 8 a 16 mm un segmento orizzontale, l’attacco dello schizzo intero a 2 mm passava a 4 mm. Estendi ora registra i limiti del nuovo tratto nel parametro originario. La prova controlla entrambi gli estremi del ponte, compreso quello con tangente invertita.
42. **Inizio del segmento.** Prolungando il segmento da 0 a −8 mm, gli attacchi interni conservano posizione e verso. Annulla ripristina le frazioni originarie e Ripristina ricostruisce la posizione fisica.
43. **Fine dell’arco.** Un arco di raggio 8 mm prolungato oltre lo zero angolare conserva posizione, tangente e curvatura nel punto interno del percorso. Anche l’attacco diretto sul vecchio limite angolare rimane in quel punto.
44. **Inizio dell’arco.** Il prolungamento in senso orario fino al semiasse negativo cambia l’origine dell’intervallo. Entrambi gli attacchi ritrovano la loro posizione sul semicerchio risultante.
45. **Estensione rifiutata.** Senza geometria da raggiungere sulla semiretta scelta, la prova verifica lo stesso estremo del segmento, la frazione del ponte e le condizioni al bordo.

### Identità della sorgente nella storia

46. **Ordine fisico degli schizzi.** Scambiando due schizzi nella collezione, il ponte seguiva le righe sbagliate pur avendo salvato entrambi gli identificatori. Il costruttore ora ritrova per identità sia il punto sul percorso sia il vertice dell’altro schizzo.
47. **Riapertura e modifica.** Il caricamento del documento riallinea gli indici dei due riferimenti. Allungando la sorgente giusta da 8 a 12 mm, l’attacco parametrico al 25% passa da 2 a 3 mm e il vertice sull’altro schizzo rimane fisso.
48. **Schizzo sorgente mancante.** Se l’identificatore registrato è assente, il costruttore segnala il riferimento irrisolto anche quando il vecchio indice è ancora occupato. Un nuovo schizzo con geometria identica riceve un altro identificatore. L’assegnazione salta anche lo zero e gli identificatori ancora citati quando raggiunge il massimo a 64 bit.
49. **Documento precedente agli identificatori.** Quando è disponibile soltanto l’indice, il caricamento lo usa per assegnare ai due estremi l’identità dei rispettivi schizzi. La prova verifica geometria e identificatori nel successivo stato da salvare.
50. **Soppressione e riattivazione.** Sopprimere il creatore dello spigolo rende il ponte irrisolto. Riattivandolo, l’estremo torna al punto medio dello stesso spigolo e l’altro resta nella posizione attesa.

### Raccordo e Smusso nello schizzo

51. **Raccordo sui due lati.** Dopo un raccordo di raggio 2 mm, gli attacchi diretti dei due segmenti restano rispettivamente a (5, 0) e (10, 6) mm.
52. **Smusso con segmenti invertiti.** Uno smusso di 2 mm conserva posizione e verso dei due attacchi al percorso intero anche quando i segmenti sono memorizzati in ordine inverso.
53. **Limite esatto dello smusso.** Sul primo segmento la frazione 0,8 diventa 1. Sul secondo segmento, il valore rappresentabile immediatamente inferiore al limite 0,2 cade nel tratto asportato e il riferimento viene segnalato come mancante.
54. **Tratto dopo il raccordo.** L’inserimento dell’arco cambia l’indice del tratto successivo nel percorso. I due agganci restano verificabili dopo rigenerazione, Annulla, Ripristina e riapertura del documento senza cache.
55. **Smusso fra segmenti disgiunti.** Il primo clic seleziona il lato. Con il secondo il comando prolunga i due segmenti fino allo smusso. Gli attacchi rimangono a (2, 0) e (10, 7) mm.

### Verso delle tangenti nel pannello Schizzo 3D

56. **Scelta automatica dei versi.** Con due curve locali orientate lungo +X e −X e una corda (8, 4, 0), il pannello mantiene il verso della prima curva e inverte quello della seconda. La prova verifica le maniglie in anteprima.
57. **Primo verso impostato a mano.** Dopo l’inversione del primo estremo, scegliere il secondo bordo conserva sia la spunta sia il verso della freccia iniziale.
58. **Riselezione e cronologia del pannello.** Riselezionare lo stesso bordo conserva il verso manuale. Annulla e Ripristina aggiornano insieme il controllo e la punta della maniglia.
59. **Tangente con componenti molto grandi.** Su una retta NURBS con dominio lungo 2⁻¹⁰¹⁹, i prodotti usati per orientare la freccia andavano in overflow con segni opposti. La prova controlla la freccia generata dal pannello dopo aver ridimensionato i vettori di un fattore potenza di due.
60. **Proiezione negativa molto piccola.** Con un dominio lungo 2¹⁰²², la componente che decide il verso si arrotondava a zero nel prodotto. Il pannello sceglie ora la direzione verificata in anteprima. Le due prove numeriche usano derivate finite e non costituiscono una certificazione del segno per ogni possibile cancellazione.

Release Linux, runner del viewport e test dei riferimenti ricompilati. Tutte le 42 suite CTest selezionate sono passate in Qt offscreen. Mappa architetturale rigenerata e verificata sui collegamenti di Estendi, Raccordo, Smusso, storia e pannello 3D.

[Estendi e pannello 3D](../tests/test_viewport.cpp) · [Raccordo e Smusso](../tests/test_sketch_interaction.h) · [Sorgenti nella storia](../tests/test_storyboard_review.h).

## Punti 61–80 della revisione della Spline di ponte

### Scomposizione del poligono nello schizzo

61. **Spezza sul lato del poligono.** Gli attacchi diretti al 25%, 50% e 75% passano ai segmenti risultanti. Quello sul lato opposto mantiene posizione e verso invertito.
62. **Attacco allo schizzo intero.** Dopo Spezza, il riferimento al vertice conserva la tangente dello stesso lato. Anche l’attacco interno al percorso chiuso conserva posizione, tangente e curvatura.
63. **Taglia sul lato del poligono.** Taglia conserva l’attacco nel tratto superstite e segnala quello nella metà asportata. Rimuovendo l’intero lato, anche il riferimento a quel lato viene segnalato come mancante.
64. **Estendi sul lato del poligono.** Il prolungamento fino alla linea di costruzione conserva la posizione dell’attacco sul tratto originario. Il lato adiacente rimane la sorgente dell’altro estremo.
65. **Vertice esplicito, cronologia e riapertura.** Il vertice a (10, 0) mm passa all’estremo del lato adiacente. Annulla ripristina il riferimento al poligono. Dopo Ripristina e riapertura senza cache, il vertice e l’aggancio sul lato diviso mantengono le coordinate.

### Ponti concatenati e storia delle feature

66. **Dipendenza del primo ponte.** Con un indice sorgente superato, la modifica della componente 12 da Y=8 a Y=10 ora rigenera entrambi i ponti fino agli attacchi (2, 10) e (6, 10) mm.
67. **Dipendenza del secondo ponte.** Al caricamento, il secondo ponte ritrova la componente 22 del primo tramite l’identità della feature. La modifica della curva estranea che occupava il vecchio indice non rigenera il ponte finale.
68. **Inserimento al cursore della storia.** Una curva indipendente inserita prima della sorgente sposta i due indici da 1 e 2 a 2 e 3. Gli estremi restano nelle stesse posizioni.
69. **Ordine delle componenti nello schizzo 3D.** Scambiando la componente ponte e una retta sovrapposta, l’attacco segue ancora la componente 22.
70. **Componente intermedia eliminata.** Il secondo ponte segnala la sorgente mancante anche riaprendo il documento senza cache. Annulla recupera l’aggancio e Ripristina riproduce la diagnosi. Creazione e importazione di geometria identica riservano l’identità della fonte eliminata. La normalizzazione salta zero e gli identificatori citati anche al limite dei 64 bit.

### Modifica delle polilinee nel pannello Schizzo 3D

71. **Eliminazione prima dell’attacco.** Tolto il primo nodo della polilinea aperta, l’attacco passa dalla campata 2 alla 1 e conserva il punto (7, 4, 0) mm, la frazione 0,5 e la tangente.
72. **Eliminazione del nodo che delimitava la campata.** L’attacco diventa mancante. Annulla lo recupera, Ripristina riproduce la perdita e il picker permette di scegliere esplicitamente il nodo a (4, 4, 0) mm.
73. **Cucitura di una polilinea chiusa.** Rimuovere un nodo interno sposta la cucitura dalla campata 4 alla 3 e conserva l’attacco a (5, 4, 0) mm. Aprire la curva rende mancante la cucitura. Annulla la recupera.
74. **Aggiunta in coda alla polilinea chiusa.** La vecchia cucitura diventa mancante senza trasferire l’aggancio al nuovo lato. Un tentativo di aggiungere un duplicato dopo Annulla lascia attivo Ripristina.
75. **Modalità del picker dopo Annulla e Ripristina.** Dopo avere sostituito un attacco su bordo con un nodo, Annulla torna a Punto sul bordo e il picker richiede una curva. Ripristina chiude la selezione in corso e torna alla modalità Nodo.

### Scala fisica, continuità e precisione della Spline di ponte

76. **Distanza minima fra gli estremi.** Il ponte G0/G0 rifiuta il valore esattamente alla tolleranza del documento e il valore rappresentabile immediatamente inferiore. Accetta quello immediatamente superiore, sia a 10⁻⁷ mm sia a 10⁻¹⁰ mm.
77. **G1 su un ponte corto traslato.** Con una corda lunga 9,313225746 × 10⁻¹⁰ mm a circa (400000, 400000, 0) mm, influenza 0,005 e verso invertito, la derivata richiesta è −0,025 volte la corda. Il calcolo in coordinate locali conserva la derivata ed entrambi gli estremi esatti. Un secondo ponte usa quella stessa tangente anche dopo riapertura con e senza cache.
78. **G2 sulla stessa scala fisica.** Con influenza 4, la derivata seconda all’estremo finale conserva la componente Y pari a 800 volte il quadrato della corda. Prima la componente si perdeva. La prova verifica anche gli estremi e la tangente. Con influenza 0,04 su una sorgente rettilinea è stata eliminata anche un’accelerazione artificiale di −20 unità nell’ultima cifra rappresentabile.
79. **Corda di 200000 mm.** Con G2 a entrambi gli estremi, influenza 4 e verso invertito, le prove confrontano le due derivate con la soluzione analitica.
80. **Scambio dell’estremo G2 con quello G0.** Con influenze 0,005 e 4, 17 parametri campionati danno la stessa geometria percorsa al contrario dopo lo scambio degli estremi e del verso.

La prova aggiuntiva verifica la selezione del ponte corto a parametro 0,375, la traccia del viewport e la scrittura wireframe STEP e IGES. La punta della maniglia può coincidere visivamente con la base quando la distanza è inferiore alla risoluzione delle coordinate mondo. STEP espande i poli in coordinate mondo e una componente inferiore a un’unità nell’ultima cifra rappresentabile può andare persa nello scambio.

Release Linux, runner Qt e test dei riferimenti ricompilati. Tutte le 48 suite CTest selezionate passano in Qt offscreen. I casi riprodotti in precedenza passano con le correzioni e la mappa architetturale verifica i collegamenti del poligono, della storia, del pannello e del costruttore. La chiamata dal pannello al costruttore è stata verificata nel sorgente, mentre la mappa espone quella al risolutore delle derivate.

[Prove di modifica e scala](../tests/test_viewport.cpp) · [Test di storia](../tests/test_storyboard_review.h).

## Punti 81–100 della revisione della Spline di ponte

### Agganci fra schizzi 3D distinti

81. **Eliminazione prima della campata esterna.** Dopo avere rimosso il primo nodo, l’indice passa da 2 a 1. L’attacco a (10, 4, 0) mm conserva la frazione 0,5, la tangenza invertita e la curvatura.
82. **Nuovo nodo in coda alla polilinea chiusa.** L’attacco alla vecchia cucitura diventa mancante. Annulla la recupera e Ripristina la rende di nuovo mancante, anche alla riapertura di un documento senza cache.
83. **Apertura e nuova chiusura.** Aprire la polilinea rende orfano il riferimento alla sua cucitura. Richiudendola, l’identità dell’aggancio rimosso resta distinta dalla nuova cucitura.
84. **Intervallo globale di una spline interpolante.** Aggiungere un nodo in coda sposta la frazione da 0,375 a 0,3. L’attacco alla campata interna conserva posizione, tangente e derivata seconda.
85. **Vecchio estremo diventato nodo interno.** Dopo la chiusura, l’attacco G1 mantiene il punto al parametro normalizzato 0,8. Quello G2 che richiede la derivata del lato sinistro resta orfano, perché il nodo interno viene valutato dal lato destro.

### Scelta della campata, cucitura e anteprima

86. **Campate locali sovrapposte in vista.** Dopo avere scelto il vertice, una campata non incidente a 1 px dal cursore poteva prevalere sul bordo incidente a 3 px. Ora la distanza usata per la scelta è quella della campata che tocca il vertice.
87. **Seconda fase del selettore esterno.** Il selettore rifiuta sia la campata che non tocca il vertice sia la selezione di un nodo al posto del bordo. Accetta la campata incidente.
88. **Cucitura su due cilindri coincidenti.** Scelto il vertice del secondo cilindro, il selettore conserva la sua identità e distingue le frazioni 0 e 1 ai due lati della cucitura.
89. **Snap vicino al lato finale.** Sia Estremo del bordo sia Punto sul bordo con snap restituiscono la frazione 1 quando il cursore si trova dal lato finale.
90. **Anteprima e riapertura.** Un cambio dal 100% al 90% lasciava la traccia a (5, 0, 0) mm. Ora passa a circa (4,04508, −2,93893, 0) mm e torna al punto iniziale al 100%. Nove variazioni della definizione invalidano la chiave e il documento riaperto senza cache conserva sorgente e frazione 1.

### Scambio STEP e IGES delle curve libere

91. **Quintica STEP su corda da 1 mm.** Un lettore OCCT trasferisce un bordo per ciascuno degli schemi AP203, AP214 e AP242. Su 17 campioni lo scarto massimo della posizione è zero, quello della derivata prima è 2,33 × 10⁻¹¹ e quello della seconda 1,86 × 10⁻¹⁰.
92. **Quintica STEP su corda da 2⁻³⁰ mm.** OCCT trasferisce ancora il bordo. Intorno a 400000 mm, la componente di 3,469 × 10⁻¹⁷ mm di un polo si arrotonda a zero nel file e lo scarto massimo campionato è un’unità nell’ultima cifra rappresentabile, circa 5,821 × 10⁻¹¹ mm.
93. **Quintica molto corta in IGES.** IGES salva i poli locali e la trasformazione rigida nella matrice 124. OCCT legge il polo locale con componente 3,469 × 10⁻¹⁷ mm e la matrice di posizionamento.
94. **Rifilo e trasformazioni concatenate.** Sul dominio [0,25; 0,75], la catena di traslazione, rotazione e ritraduzione conserva poli e limiti locali. Il lettore indipendente ricostruisce le coordinate mondiali e trasferisce anche un bordo di scala ordinaria.
95. **Intervallo degenere.** La scrittura IGES rifiuta il tratto di lunghezza parametrica nulla.

La rilettura di curve libere è verificata con OCCT. L’importazione di ForgeCAD raccoglie solidi e lamine.

### Agganci alle spline interpolanti nello Schizzo 3D

96. **Eliminazione prima della campata interna.** Il ponte mantiene la campata delimitata dalla stessa coppia di nodi. Il parametro globale viene rinormalizzato e le prove confrontano punto e tangente.
97. **Eliminazione di un nodo della campata.** L’attacco diventa mancante. Annulla recupera la campata e Ripristina la rende di nuovo mancante.
98. **Aggiunta in coda e chiusura.** Le modifiche dell’intervallo globale conservano l’attacco su una campata interna superstite.
99. **Apertura della spline chiusa.** L’attacco interno alla campata di cucitura resta orfano. Annulla e Ripristina aggiornano insieme geometria e stato del riferimento.
100. **Conversione fra interpolante e polilinea.** Nei due versi di conversione l’attacco mantiene la coppia di nodi e la sua frazione locale. Il controllo aggiuntivo verifica il lato G2 al nodo e il parametro rappresentabile immediatamente precedente al nodo.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 50 suite selezionate in Qt offscreen e la suite nativa di robustezza dello scambio. Con OCCT 7.9 passano tre prove mirate e undici prove IGES, comprese due delle tre prove mirate. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura, selezione e anteprima](../tests/test_viewport.cpp) · [IGES](../kernel/tests/test_iges.cpp) · [STEP](../kernel/tests/test_step.cpp).

## Punti 101–120 della revisione della Spline di ponte

### Scrittura e rilettura delle definizioni 3D

101. **Componenti con identificatore duplicato.** La scrittura accettava una definizione che il lettore rifiutava. Ora restituisce un errore e conserva byte per byte il documento valido già presente su disco.
102. **Prossimo identificatore già occupato.** La scrittura rifiuta il prossimo ID uguale a quello di un ponte esistente. Il buffer di destinazione mantiene i byte precedenti.
103. **Coordinata non finita sulla sorgente.** Il codec rifiuta un nodo 3D con coordinata NaN prima di scrivere la definizione. La copia precedente rimane disponibile.
104. **Riapertura con e senza cache.** Gli ID 2 e 5, il prossimo ID 6 e la frazione 0,625 sulla campata 1 sopravvivono al ciclo. Il ponte G2 invertito con influenza 0,375 si rigenera con l’inizio a (4, 3,75, 0) mm.
105. **Impronta delle tavole e aggancio orfano.** Il formato dell’impronta conserva la definizione. La firma legacy precedente al ponte la rifiuta. Un aggancio orfano resta serializzabile e diagnostica la sorgente mancante dopo la riapertura.

### Genealogia dei bordi e dei vertici B-rep

106. **Scatola ridimensionata.** Passando da 4 × 5 × 6 a 13 × 17 × 19 mm, il ponte conserva verso e frazione 0,375 sullo spigolo nominato. L’attacco va a (4,875, 0, 0) mm.
107. **Cilindro ridimensionato.** Con raggio da 4 a 12 mm e altezza da 5 a 15 mm, l’estremo a frazione 0,875 conserva tangenza e curvatura. Si rigenera a circa (8,48528, −8,48528, 0) mm.
108. **Spigoli nominati eliminati dal raccordo.** Spostando un raccordo da 0,6 mm da un bordo al suo opposto, cinque riferimenti nominati si riagganciavano ad altri spigoli. Ora risultano mancanti.
109. **Vertici nominati eliminati dal raccordo.** Lo stesso cambio di bordo poteva trasferire sei agganci puntuali a vertici diversi. Ora tutti e sei vengono segnalati come mancanti.
110. **Aggancio legacy senza nome.** Il ridimensionamento della scatola conserva la risoluzione storica quando il record non ha un nome, con indice e frazione verificati sul bordo atteso.

### Spline di ponte come sorgente di lavorazioni

111. **Sweep sulla seconda componente.** Lo Sweep usa la componente identificata come ponte e produce un B-rep valido con volume 8π mm³.
112. **Loft guidato.** La guida proveniente dal ponte produce un B-rep valido. La prova verifica anche che l’identificatore della guida mancante dia errore.
113. **Taglio trasversale su ponte molto corto.** Con corda 2⁻³⁰ mm vicino a (400000, 400000, 0) mm e precisione di calcolo 10⁻¹⁰ mm, Estrai curva chiamava sovrapposizione l’incrocio a metà. Con la precisione del documento conserva l’intervallo [0; 0,5].
114. **Proiezione di un ponte G2 rifilato.** Sul dominio [0,125; 0,875] la composizione della posa con il piano conserva il parametro e l’ordinata centrale 1,0842 × 10⁻¹⁷ mm. Prima l’ordinata si arrotondava a zero.
115. **Estrai curva dopo rimozione della sorgente.** Eliminando il ponte, la curva estratta perde la sorgente. Annulla recupera il punto a Z=4 mm e Ripristina riporta la diagnosi.

### Riparazione e modifica nel pannello Schizzo 3D

116. **Due ponti orfani nello stesso schizzo.** La riparazione del secondo può selezionare la curva indipendente dopo il primo orfano. La prova include Esc durante la selezione del bordo, riparazione a (5, 4, 0) mm con G2 e verso invertito, Annulla e Ripristina. Conferma richiede la riparazione di entrambi gli agganci.
117. **Eliminazione con inserimento punti attivo.** Eliminando la curva in modifica, il pannello passa al ponte e termina la modalità di inserimento punti.
118. **Eliminazione con cambio di ponte.** Passando da un ponte agganciato al tratto a uno agganciato al nodo, il selettore passa alla modalità Nodo e richiede un riferimento puntuale.
119. **Annullamento del trascinamento provvisorio.** Esc riporta l’aggancio alla frazione 0,2 senza creare un’azione Annulla. Cambiare entità interrompe il trascinamento e non trasferisce lo stato provvisorio all’altra entità.
120. **Frazione molto vicina all’inizio.** Il campo percentuale mostra nove decimali. Cambiando il valore a 0,00024% il punto passa a X=0,000024 mm. Annulla seguito da Conferma conserva il valore originale in doppia precisione.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 56 suite applicative in Qt offscreen e 4 suite native di scambio, tolleranza e proiezione. Per le suite di Quota sono state adattate due fixture alla conferma nel pannello incorporato. Mappa architetturale rigenerata e verificata.

[Prove di scrittura](../tests/test_document_read.h) · [Prove sui bordi, le lavorazioni e il pannello](../tests/test_viewport.cpp).

## Punti 121–140 della revisione della Spline di ponte

### Agganci di sola posizione ai nodi superstiti

121. **Inizio di una campata eliminata.** Dopo avere rimosso il nodo successivo di una polilinea 3D esterna, il riferimento G0 al primo nodo della campata resta a (4, 2, 0) mm. Il riferimento alla curva diventa un riferimento esplicito al nodo superstite.
122. **Fine di una campata eliminata.** Tolto il nodo iniziale, il riferimento G0 all’estremo finale segue il suo nuovo indice e resta a (8, 2, 0) mm.
123. **Nodo esatto e punto immediatamente successivo.** Nella spline interpolante, l’attacco G0 al nodo interno con frazione 0,5 sopravvive alla rimozione della campata uscente. La frazione rappresentabile immediatamente maggiore resta segnalata come mancante.
124. **Cucitura aperta.** Aprendo una polilinea chiusa, il riferimento G0 alla fine della cucitura resta sul primo nodo. Annulla ripristina il riferimento al tratto, Ripristina e riapertura senza cache recuperano il nodo.
125. **Campata G1 e nodo locale.** Il riferimento G1 alla campata rimossa resta mancante. Per un aggancio G0 nello stesso schizzo, la mappa conserva il nodo superstite e segnala quello effettivamente rimosso.

### Bordi di Dividi superficie con proiezione

126. **Due tagli nella stessa faccia.** Due tagli a X=−2 e X=+2 mm ricevevano lo stesso nome. Ora ogni tratto che genera un solo bordo riceve un nome distinto. Il ponte sulla prima divisione conserva la frazione 3/8, Y=−1,25 mm e tangente verso +Y.
127. **Spostamento di un solo taglio.** Dopo avere spostato il primo taglio da X=−2 a X=−1 mm, il ponte segue quel taglio anche riaprendo il .prt senza cache.
128. **Riordino dei tratti.** Scambiando l’ordine dei due segmenti e dei rispettivi identificatori nelle righe, l’attacco segue ancora il primo taglio originario.
129. **Eliminazione con un altro taglio superstite.** Togliendo il primo taglio, il ponte segnala un aggancio mancante. Nel modello iniziale, portare il primo taglio fuori dalla lamina faceva migrare l’attacco al secondo.
130. **Riapertura con e senza cache.** I nomi distinti, la posizione e la tangente sopravvivono ai due cicli di salvataggio e riapertura.

La provenienza nuova è verificata per una divisione proiettata con un solo bordo per tratto. La divisione passante, i nomi storici generici e i tratti con più frammenti o provenienze coincidenti conservano la risoluzione precedente. In quei casi resta il rischio di ambiguità al variare dei tagli.

### Arrotondamento parziale dei poli in coordinate mondo

131. **G1 e G0.** Su una corda di 128 unità nell’ultima cifra rappresentabile a 400000 mm, il passo della maniglia da 1,2 unità si arrotondava a 1. La derivata calcolata passa da 5 al valore richiesto di 6 unità con la costruzione in coordinate locali.
132. **G2 e G1.** La componente Z della derivata seconda iniziale passa da 20 a 28,125 unità nell’ultima cifra rappresentabile. Quella della derivata prima finale è −6 unità.
133. **G0 e G2.** La componente Y della derivata seconda finale passa da −20 a −25 unità nell’ultima cifra rappresentabile.
134. **Doppio G2 asimmetrico.** Con influenze 0,015625 e 4, i contributi di curvatura sui diversi assi sono conservati. Entrambi gli estremi restituiscono le coordinate originali esatte.
135. **Inversione del percorso.** Le derivate prima e seconda e le coordinate a 17 parametri sono confrontate con la quintica analitica in coordinate locali. Lo scarto campionato della posizione rimane entro un’unità nell’ultima cifra rappresentabile.

Il probe confronta le differenze dei poli memorizzati con le derivate richieste. Sul caso traslato con precisione del documento 10⁻¹⁰ mm, 20 delle 26 asserzioni fallivano prima della correzione. Ora passano tutte.

### Trascinamento delle maniglie in vista inclinata

136. **Spostamento lungo l’asse sullo schermo.** Con eventi mouse in vista inclinata, l’influenza iniziale passa da 0,2 a 0,3 in anteprima e a 0,35 al rilascio. Lo spostamento trasversale e la seconda influenza restano invariati.
137. **Limiti e cronologia.** Il trascinamento raggiunge i limiti 0,005 e 4. Produce una sola voce Annulla/Ripristina e al termine ripristina il cursore.
138. **Continuità e verso.** I movimenti delle diverse maniglie mantengono G0, G1 e G2 e il verso invertito. La ricostruzione finale verifica le derivate prima e seconda.
139. **Ritorno alla punta iniziale.** Tornando alla posizione di partenza, il trascinamento non registra una modifica e lascia disponibile Ripristina per l’operazione precedente.
140. **Evento di rilascio mancante.** Il primo movimento senza pulsante annulla la modifica provvisoria, libera il cursore e permette di trascinare e confermare la seconda maniglia.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 59 suite applicative in Qt offscreen e 5 suite native di scambio, tolleranza, superfici e proiezione. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura, continuità e trascinamento](../tests/test_viewport.cpp) · [Dividi superficie e Spline di ponte](../tests/test_bridge_projected_partition.h).

## Punti 141–160 della revisione della Spline di ponte

### Rimappatura ai nodi di una spline cubica di schizzo

141. **Aggancio G0 diretto.** Riducendo le campate da 32 a 22, nessuna frazione in doppia precisione restituisce esattamente il nodo 15. Il ponte si aggancia all’identità del nodo superstite, anche dopo aver riletto il documento senza cache.
142. **Aggancio G0 allo schizzo intero.** Lo stesso ridimensionamento del percorso conserva la posizione esatta sul nodo 15. La rimappatura registra il riferimento puntuale allo schizzo.
143. **Aggancio G2 diretto.** Riducendo le campate da 64 a 49, la frazione immediatamente superiore a 1/49 restituisce esattamente il nodo 1. Il ponte mantiene la posizione e le derivate prima e seconda del lato originario.
144. **Aggancio G2 senza una frazione esatta.** Sul nodo 15 con 22 campate, l’attacco segnala il riferimento mancante. La conversione a nodo di sola posizione perderebbe la condizione G2.
145. **Aggancio G2 allo schizzo intero.** Con 49 campate, la rimappatura conserva la frazione esatta quando il dominio del tratto coincide con quello della campata considerata. Verificati nodo, tangente e curvatura.

### Bordi di Dividi superficie con taglio passante

146. **Due tagli nella stessa faccia.** Le divisioni a X=−2 e X=+2 mm ora ricevono nomi distinti quando la genealogia individua un solo bordo condiviso per tratto. L’attacco sulla prima divisione conserva frazione 3/8, Y=−1,25 mm e tangente verso +Y.
147. **Spostamento di un solo taglio.** Dopo avere spostato il primo taglio da X=−2 a X=−1 mm, il ponte segue lo stesso tratto e conserva verso e frazione.
148. **Riordino dei tratti.** Scambiando le righe dello schizzo con i rispettivi identificatori persistenti, il ponte resta sul primo taglio originario.
149. **Eliminazione con un altro taglio superstite.** Togliendo il primo tratto, il ponte segnala il riferimento mancante mentre rimane valido il secondo taglio. Ripristinando il primo tratto si recupera l’attacco.
150. **Riapertura e genealogia ambigua.** I nomi, la posizione e la tangente si conservano riaprendo il .prt con e senza cache. Un tratto che genera due frammenti mantiene i nomi generici. Per un bordo generato da due taglienti coincidenti, il kernel registra entrambe le provenienze.

I nomi storici generici restano in uso sui documenti esistenti. La nuova denominazione è disponibile per gli agganci a bordi con provenienza univoca. Un profilo chiuso rettangolare è stato verificato anche con una prova indipendente.

### Traccia delle curve rifilate e trasformate

151. **Rifilo esterno.** Due nodi nativi distinti si arrotondano alla stessa frazione globale. La traccia li campiona nel parametro nativo e mostra il colmo a Y=12 mm, dove prima il massimo visualizzato era 2 mm.
152. **Trasformazione esterna.** Invertendo l’ordine di rifilo e trasformazione, la traccia restituisce gli stessi punti e lo stesso colmo.
153. **Estremi del rifilo.** Il primo e l’ultimo punto della traccia coincidono con gli estremi valutati della curva.
154. **Selezione su una campata rifilata.** Quando la campata coincide con il dominio selezionato, il colmo si può agganciare alla frazione 0,5. La precisione della frazione persistente continua a delimitare le posizioni selezionabili.
155. **Derivate ai due lati del nodo.** Sul bordo comune a due rifili adiacenti, la prova controlla separatamente le derivate prima e seconda di sinistra e di destra dopo la trasformazione.

### Sezioni associative dopo la rigenerazione

156. **Segmento di sezione fuori piano.** Spostando la lamina sorgente fuori dal piano dello schizzo, l’aggancio diretto segnala la sezione mancante anche in anteprima. Le coordinate memorizzate restano disponibili per riparare lo schizzo.
157. **Vertice della sezione mancante.** L’aggancio G0 al vertice della stessa sezione restituisce la diagnosi della sorgente.
158. **Percorso intero e cursore della storia.** Il cursore rinvia la rigenerazione di sezione e ponte. Avanzando, la sezione mancante invalida l’aggancio al percorso che la comprende.
159. **Segmento locale indipendente.** Anteprima e rigenerazione conservano l’attacco diretto sul segmento locale a X=2 mm. La prova usa un segmento privo di vincoli verso la sezione. Un errore di appoggio invalida anche tale attacco.
160. **Recupero e riapertura.** Quando la lamina torna a intersecare il piano a X=7 mm, il ponte recupera l’attacco sulla sezione traslata. È verificata la riapertura del .prt senza cache B-rep.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 59 suite applicative in Qt offscreen e 8 suite native di scambio, tolleranza, superfici, proiezione, genealogia e booleane. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura e traccia](../tests/test_viewport.cpp) · [Dividi superficie passante](../tests/test_bridge_through_partition.h) · [Sezioni associative](../tests/test_bridge_section_refresh.h).

## Punti 161–180 della revisione della Spline di ponte

### Nodi nelle spline dello Schizzo 3D

161. **Aggancio esterno G0.** Riducendo la spline da 32 a 22 campate, nessuna frazione restituisce esattamente il nodo 15. Il ponte memorizza l’identità del nodo e vi resta dopo Annulla, Ripristina e riapertura del .prt senza cache.
162. **Aggancio locale G0.** Lo stesso caso nello Schizzo 3D conserva il nodo 15 come riferimento puntuale. Un secondo intervento elimina il primo nodo: l’attacco segue il nodo superstite al nuovo indice 14.
163. **Frazione adiacente con G2.** Da 64 a 49 campate, il valore rappresentabile immediatamente superiore a 1/49 restituisce esattamente il nodo 1. La prova verifica posizione, verso e prime due derivate.
164. **Nodo privo di frazione esatta con G2.** Con 22 campate, l’attacco G2 al nodo 15 risulta mancante. In precedenza veniva accettato un punto interno alla campata.
165. **Punto subito dopo il nodo.** Inserendo quattro nodi in testa alla spline, un contatto appena dopo il nodo 1 resta strettamente interno alla campata 5. La prova confronta anche la posizione e la derivata seconda.

Quattro dei cinque casi fallivano con gli oggetti della Release precedente. La nuova rimappatura supera tutti e cinque.

### Nodi su un percorso di schizzo invertito

166. **G2 sul lato nativo sinistro.** Con 9→7 campate e attacco al nodo 6, il complemento della frazione iniziale alterava la scelta del lato. La rimappatura legge il parametro orientato e conserva la posizione e le derivate.
167. **Frazione G1 nel dominio invertito.** Con 4→3 campate, il nodo 1 richiede 2/3 sul dominio [−3, 0]. Il calcolo nel dominio di valutazione conserva la tangente.
168. **Nodo rappresentabile solo nel dominio invertito.** Con 24→22 campate, la frazione 7/22 raggiunge il nodo 15 dal lato corretto e conserva le derivate G2. Il riferimento diretto non dispone di una frazione equivalente.
169. **G0 quando manca una frazione invertita esatta.** Riducendo da 8 a 5 campate, il ponte sul nodo 1 passa al riferimento puntuale e mantiene la posizione.
170. **G2 quando il riferimento diretto cambierebbe lato.** Nella stessa modifica, il riferimento rimane diagnosticabile come mancante. La riapertura senza cache conserva l’esito di ognuno dei cinque casi.

### Sezioni di costruzione e vincoli

171. **Costruzione indipendente.** Perdendo una sezione di costruzione priva di vincoli verso il profilo, il percorso intero resta risolto a X=5 mm e il ponte si rigenera.
172. **Aggancio esplicito alla costruzione persa.** La stessa sezione restituisce la diagnosi della sorgente quando è selezionata direttamente.
173. **Vincolo Coincidente diretto.** Se la sezione determina un segmento locale, la perdita della sorgente invalida l’aggancio a quel segmento e al suo vertice. La rigenerazione restituisce la stessa diagnosi.
174. **Dipendenza tramite una seconda costruzione.** Due vincoli Coincidente trasmettono la dipendenza al profilo attraverso un segmento di costruzione. Il percorso e il ponte vengono segnalati come irrisolti.
175. **Ritorno della sezione.** Quando la lamina torna a intersecare il piano, i tre scenari recuperano il percorso e la curva del ponte.

Il controllo attraversa le entità coinvolte nei vincoli. Può segnalare anche un punto della stessa entità che il vincolo lascia libero.

### Selezione delle campate molto strette

176. **Colmo visibile.** La traccia mostra il colmo quando i nodi della campata si arrotondano alla stessa frazione globale.
177. **Sorgente sotto il cursore.** Il picker locale individua il lobo visibile anche quando vicino al colmo passa una seconda curva selezionabile.
178. **Campata senza frazioni interne.** Se la campata visibile è la più vicina entro 8 pixel e nessuna frazione ne raggiunge l’interno, il clic restituisce una diagnosi. Lo snap attivo non trasferisce il contatto su un estremo lontano.
179. **Frazione comune utilizzabile.** Quando la frazione comune ricade all’interno della campata, il ponte usa quella frazione e riproduce esattamente il colmo.
180. **Snap e modalità Estremo.** Lo snap ordinario sul nodo conserva la frazione zero. In modalità Estremo, il clic in prossimità della campata può scegliere l’estremo più vicino.

La diagnosi si applica al clic sul riferimento già individuato. La ricerca iniziale delle curve esterne usa la tassellazione del viewport.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 59 suite applicative Qt offscreen e 8 suite native. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura e selezione](../tests/test_viewport.cpp) · [Sezioni associative e vincoli](../tests/test_bridge_section_refresh.h).

## Punti 181–200 della revisione della Spline di ponte

### Agganci interni dopo la modifica di una spline di schizzo

181. **G0 subito dopo il nodo.** Inserendo quattro nodi all’inizio della spline, l’arrotondamento portava l’attacco sul nodo 5 della nuova curva. Ora il parametro resta strettamente tra i nodi 5 e 6 della stessa campata sorgente.
182. **G2 sulla stessa campata.** La stessa modifica conserva punto, tangente, curvatura e verso sul percorso intero.
183. **G2 prima del nodo su percorso invertito.** Il parametro resta tra i nodi 4 e 5. La prova verifica il lato precedente al nodo e le due derivate dopo la rimappatura nel dominio invertito.
184. **G1 dopo il nodo su percorso invertito.** Il parametro resta tra i nodi 5 e 6 e conserva la tangente.
185. **Disconnessione dello schizzo.** Se il segmento di collegamento resta separato, l’attacco G2 passa al riferimento diretto alla spline e segue la stessa campata. Annulla, Ripristina e riapertura senza cache sono verificati nei cinque casi.

### Selezione delle campate delle curve esterne

186. **Limite della tassellazione.** La prova riproduce una campata NURBS il cui colmo è fuori dal raggio di selezione delle corde di visualizzazione. Il picker ordinario non la intercetta.
187. **Selezione per il ponte.** Per una curva esterna visibile con identità determinabile, il picker del ponte valuta la distanza proiettata sulla curva nativa e individua la campata.
188. **Curva concorrente.** In presenza di una seconda curva visibile vicino al cursore, la campata nativa più vicina ottiene la selezione.
189. **Parametro dell’attacco.** La frazione scelta ricade all’interno della campata e risolve l’attacco sulla curva nativa.
190. **Curva nascosta.** Nascondendo la sorgente della campata, il picker seleziona la concorrente visibile.

Il controllo della distanza usa la ricerca locale del ponte. Le prove riguardano corpi curva esterni con campate esplicite e identità determinabile.

### Sezione associativa persa con un segmento fissato

191. **Anteprima del tratto.** Quando entrambe le estremità del segmento coincidono con le posizioni registrate da Fissa, la perdita della sezione collegata lascia disponibile l’aggancio a X=5 mm.
192. **Anteprima del vertice.** Il vertice dello stesso segmento resta agganciabile a X=7 mm.
193. **Percorso intero.** Lo schizzo intero resta risolto a X=5 mm sul segmento interamente fissato.
194. **Rigenerazione del ponte.** La ricostruzione dell’estremo mantiene X=5 mm anche dopo la perdita della sezione di costruzione.
195. **Un solo estremo fissato.** Il secondo estremo può ancora dipendere dalla sezione persa. Tratto, vertice, percorso intero e ponte segnalano la sorgente mancante. Il ritorno della sezione recupera il ponte.

Il controllo riguarda il vincolo Fissa applicato a un segmento intero e verifica esattamente entrambe le posizioni. Le combinazioni di vincoli e le curve richiedono una verifica distinta.

### Frammenti di Dividi superficie passante

196. **Due facce sorgenti.** Dividendo due lamine con lo stesso tratto, ciascun bordo riceve un nome dalla coppia univoca tra tratto e faccia. Il ponte parte a 3/8 del frammento scelto, a Y=−7,75 mm.
197. **Spostamento del tratto.** Muovendo il tagliente da X=0 a X=1 mm, il ponte segue lo stesso frammento e conserva frazione e tangente verso +Y.
198. **Scomparsa dell’altro frammento.** Accorciando il tratto, resta un solo bordo condiviso. L’alias di faccia permette al ponte di risolvere ancora il bordo già scelto.
199. **Sostituzione nella stessa posizione.** Un tagliente con geometria identica e un nuovo identificatore lascia il ponte orfano. Con il nome precedente, legato alla sola faccia, il ponte si riagganciava.
200. **Riapertura con e senza cache.** Il .prt recupera i nomi di entrambi i frammenti, la posizione e la tangente del ponte.

L’alias richiede un nome di faccia univoco e un solo bordo per coppia tratto/faccia. Il caso con nomi generici dei punti 146–150 è esteso qui ai frammenti distinguibili. Restano da verificare la migrazione dei riferimenti salvati con nomi generici e il passaggio da proiettata a passante.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 59 suite applicative Qt offscreen e 8 suite native. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura e selezione](../tests/test_viewport.cpp) · [Sezioni associative e vincoli](../tests/test_bridge_section_refresh.h) · [Dividi superficie passante](../tests/test_bridge_through_partition.h).

## Punti 201–220 della revisione della Spline di ponte

### Agganci diretti alle campate di una spline di schizzo

201. **G0 subito dopo il nodo.** Inserendo quattro nodi in testa, il punto diretto appena dopo il nodo 1 si arrotondava sul nuovo nodo 5. Ora la frazione resta strettamente tra i nodi 5 e 6 della stessa campata sorgente.
202. **G2 sulla stessa campata.** La stessa modifica conserva verso e lato dell’aggancio. La prova confronta la posizione e le derivate prima e seconda con quelle originarie.
203. **G1 appena prima del nodo.** Il punto interno resta nella campata tra i nodi 4 e 5. La tangente conserva il lato di partenza.
204. **Arrotondamento nella normalizzazione.** Aggiungendo una campata in coda, il parametro appena minore di 1 si arrotondava al nodo nel ciclo di divisione e moltiplicazione per 3. La frazione adiacente conserva la posizione interna e il G2.
205. **Eliminazione di un estremo della campata.** Il contatto G0 interno segnala il riferimento mancante dopo la rimozione del nodo 2. Sono verificati Annulla, Ripristina e riapertura senza cache nei cinque casi.

### Frammenti di Dividi superficie proiettato

206. **Due facce sorgenti.** La proiezione dello stesso tratto su due lamine produce due nomi distinti. Il ponte si aggancia a 3/8 del frammento scelto, a Y=−7,75 mm.
207. **Spostamento del tratto.** Da X=0 a X=1 mm, il ponte segue lo stesso frammento e conserva frazione e tangente verso +Y.
208. **Perdita di un frammento.** Se scompare l’altro bordo, il ponte resta sul proprio. Se scompare il bordo scelto, il ponte segnala il riferimento mancante.
209. **Sostituzione nella stessa posizione.** Un nuovo tratto coincidente, con identificatore distinto, lascia il ponte orfano.
210. **Riapertura con e senza cache.** Il .prt recupera entrambi i nomi, la posizione e la tangente.

L’alias richiede due facce risultanti distinte riconducibili alla stessa faccia sorgente, con nome e coppia tratto–faccia univoci. Una prova aggiuntiva con due facce omonime verifica che la divisione produca quattro facce valide senza alias di frammento. La migrazione dei riferimenti storici generici e il caso geometrico di un bordo sul giunto restano da verificare.

### Selezione degli spigoli B-rep rifilati

211. **Limite della tassellazione.** Su una lamina importata, il colmo dello spigolo rifilato resta fuori dal raggio di selezione delle corde di visualizzazione. La prova di controllo lo verifica con il picker ordinario.
212. **Selezione per il ponte.** Per lo spigolo nominato e visibile, il picker valuta la curva nel suo intervallo rifilato e la preferisce alla curva concorrente più distante.
213. **Aggancio interno G2.** Il parametro selezionato cade nella campata rifilata. Il punto e le derivate vengono valutati sulla curva nativa.
214. **Incidenza in modalità Estremo.** Il picker seleziona l’estremo incidente al vertice richiesto e respinge un vertice estraneo.
215. **Corpo nascosto.** Nascondendo la lamina, il picker sceglie la concorrente visibile.

La prova riguarda gli spigoli B-rep nominati ed esposti nel viewport con campate esplicite nel rifilo. La ricerca della distanza proiettata è locale.

### Sezione associativa persa e due vincoli Fissa

216. **Anteprima del tratto.** Due vincoli Fissa applicati a estremi distinti e coincidenti con le posizioni salvate conservano l’aggancio a X=5 mm quando scompare la sezione collegata.
217. **Anteprima del vertice.** Il vertice del segmento resta agganciabile a X=7 mm.
218. **Percorso intero.** L’aggancio all’intero schizzo mantiene X=5 mm.
219. **Rigenerazione del ponte.** Il ponte si rigenera con l’estremo esatto a X=5 mm.
220. **Vincoli incompleti o discordanti.** Due Fissa sul medesimo estremo mantengono la diagnosi della sezione mancante. Anche una posizione memorizzata discordante mantiene la diagnosi in anteprima. Ripristinando la sezione, il ponte si rigenera.

La verifica riguarda i segmenti fissati per intero o per estremi. In tutti i casi l’aggancio diretto alla sezione persa segnala la sorgente mancante.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 59 suite applicative Qt offscreen e 8 suite native. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura e selezione](../tests/test_viewport.cpp) · [Dividi superficie proiettato](../tests/test_bridge_projected_partition.h) · [Sezioni associative e vincoli](../tests/test_bridge_section_refresh.h).

## Punti 221–240 della revisione della Spline di ponte

### Passaggio da percorso invertito a curva diretta

221. **Nodo G0 dopo la disconnessione.** Cancellando il segmento di collegamento, il ponte passa dalla catena invertita alla spline diretta. La frazione 1/3 sul dominio invertito raggiungeva esattamente il nodo 6, mentre il suo complemento arrivava appena oltre. La conversione conserva il parametro del nodo.
222. **G1 appena prima del nodo.** Su 13 campate, l’attacco immediatamente precedente al nodo 9 resta nella campata 8–9 e mantiene la tangente.
223. **G2 appena dopo il nodo.** Su 6 campate, il riferimento diretto resta nella campata 3–4. La prova confronta posizione e derivate prima e seconda tenendo conto del verso.
224. **G2 esatto su un nodo con discontinuità.** Quando il riferimento diretto cambierebbe il lato della valutazione, il ponte segnala l’aggancio mancante.
225. **Nodo parametrico NURBS senza frazione diretta esatta.** Il nodo 15 è raggiungibile nel dominio invertito di 22 campate. Il passaggio alla curva diretta segnala il riferimento mancante perché nessuna frazione restituisce quel parametro esatto. Annulla, Ripristina e riapertura senza cache sono verificati nei cinque casi.

### Selezione delle campate strette nello schizzo 2D

226. **Limite della cache di visualizzazione.** A forte zoom, il picker ordinario manca il colmo di una NURBS quadratica con nodi espliciti e cache prodotta dal campionatore dello schizzo.
227. **Selezione per il ponte.** Il picker valuta la curva nativa nello schizzo e seleziona la NURBS davanti al segmento concorrente che passa a 4 pixel.
228. **Aggancio interno G2.** Il parametro resta nella campata. La prova confronta posizione, tangente e derivata seconda sulla curva nativa.
229. **Incidenza in modalità Estremo.** Il vertice dello schizzo incidente impone l’estremo corretto. Un vertice estraneo esclude la curva.
230. **Visibilità.** Nascondendo lo schizzo o la costruzione, il picker sceglie il segmento concorrente visibile.

La modifica riguarda spline e NURBS 2D con campioni visibili. Le prove sono eseguite su Qt offscreen con ricerca proiettata locale.

### Cerchio interamente fissato e sezione associativa persa

231. **Gradi di libertà del cerchio.** Per un cerchio ordinario definito da centro e punto del raggio, il solver verifica zero gradi di libertà con Fissa integrale o due Fissa distinti. Fissare il solo centro lascia libero il raggio.
232. **Aggancio G2 diretto.** Quando scompare la sezione collegata, posizione e prime due derivate del cerchio fissato restano esatte.
233. **Vertice del raggio e percorso intero.** Il punto del raggio conserva X=7 mm. Il riferimento all’intero schizzo restituisce le stesse condizioni G2 della curva diretta.
234. **Rigenerazione e recupero.** Il ponte sul cerchio conserva il suo estremo. L’aggancio diretto alla sezione persa segnala la sorgente mancante. Al ritorno della lamina, gli agganci alla sezione si risolvono di nuovo.
235. **Fissa parziale, posizione discordante e appoggio.** Un solo centro fissato mantiene la diagnosi in anteprima e rigenerazione. Una posizione del raggio discordante mantiene la diagnosi in anteprima. Un errore di appoggio prevale anche con il cerchio interamente fissato.

Il controllo riguarda i cerchi ordinari con due punti salvati e verifica la corrispondenza esatta delle coordinate di Fissa.

### Dividi superficie proiettato su un giunto cucito

236. **Giunto a 45° e frammenti distinti.** La prova combina una lamina piegata e due lamine disgiunte. La divisione produce sette facce valide. Il giunto conserva il nome originario senza ricevere un alias di proiezione. Ogni frammento riceve un alias con la propria faccia sorgente. Entrambi gli agganci sono provati a 3/8.
237. **Scomparsa del frammento lontano.** Il ponte sul frammento vicino mantiene l’attacco a Y=8,25 mm e quello sul giunto conserva l’aggancio.
238. **Scomparsa del frammento scelto.** Accorciando il tratto in modo che segua soltanto il giunto, l’aggancio al frammento segnala la sorgente mancante. Il ponte sul giunto conserva posizione e verso.
239. **Sostituzione del tratto.** Un nuovo identificatore riproduce i frammenti nella stessa posizione. Il ponte sul frammento resta orfano e quello sul giunto conserva l’aggancio.
240. **Riapertura con e senza cache.** Il .prt recupera entrambi i ponti e mantiene distinti i nomi del frammento e del giunto.

Le guardie già presenti hanno superato tutti i cinque casi sul giunto. È stata aggiunta la prova di regressione.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 59 suite applicative Qt offscreen e 8 suite native. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura e selezione](../tests/test_viewport.cpp) · [Sezioni associative e vincoli](../tests/test_bridge_section_refresh.h) · [Dividi superficie proiettato](../tests/test_bridge_projected_partition.h).

## Punti 241–260 della revisione della Spline di ponte

### Inversione della percorrenza con lo schizzo ancora connesso

241. **G0 sul nodo dopo il cambio di ruolo.** Passando il segmento di collegamento a costruzione, la spline torna al proprio verso diretto. L’aggancio G0 resta esattamente sul nodo 6. Il complemento della frazione iniziale lo arrotondava oltre il nodo.
242. **G2 al nodo discontinuo.** Lo stesso cambio di percorrenza rende il riferimento irrisolto se la curva diretta valuterebbe il lato opposto. Prima l’arrotondamento poteva aggirare il controllo del nodo.
243. **G1 appena prima del nodo.** Su una spline di 13 campate, l’aggancio resta nella campata 8–9 e mantiene la tangente quando il percorso cambia verso.
244. **G2 da percorso diretto a invertito.** Togliendo al segmento il ruolo di costruzione, l’aggancio passa dal percorso intero alla curva diretta per conservare le derivate del lato originario.
245. **G0 senza frazione esatta nel percorso invertito.** Il ponte mantiene l’aggancio diretto al nodo 1 su una spline di cinque campate. Annulla, Ripristina e riapertura senza cache sono verificati nei cinque casi.

### Selezione delle NURBS proiettate nello schizzo

246. **Limite della visualizzazione.** Una curva proiettata con Converti produce una NURBS con un colmo che il selettore ordinario manca con la cache predefinita.
247. **Selettore del ponte.** La valutazione della curva nativa individua il colmo e sceglie la campata davanti al segmento concorrente che passa a 6 pixel.
248. **Aggancio interno G2.** Il riferimento resta all’interno della campata nella parametrizzazione della proiezione. Sono confrontate posizione, tangente e derivata seconda sul colmo.
249. **Incidenza in modalità Estremo.** Il vertice incidente impone l’estremo corretto. Un vertice estraneo esclude la curva.
250. **Visibilità.** Nascondendo lo schizzo o la geometria di costruzione, il segmento concorrente visibile torna selezionabile.

La correzione riguarda le curve convertite in NURBS con grado positivo. Il riproduttore parte da una proiezione effettiva e usa la ricerca locale in Qt offscreen.

### Arco interamente fissato e sezione associativa persa

251. **Gradi di libertà dell’arco.** Per un arco definito da centro, inizio e fine, il solver verifica zero gradi di libertà con Fissa integrale o tre Fissa puntuali. Fissando soltanto centro e inizio resta libero l’angolo finale.
252. **Aggancio G2 diretto.** Quando scompare la sezione collegata, l’aggancio all’arco interamente fissato conserva esattamente posizione e prime due derivate. La prova falliva prima della correzione.
253. **Estremo e percorso intero.** L’estremo conserva X=7 mm. L’aggancio sul percorso intero restituisce le stesse condizioni G2 della curva diretta.
254. **Rigenerazione e recupero.** Il ponte sull’arco conserva il suo estremo. L’aggancio diretto alla sezione persa mantiene la diagnosi e si risolve al ritorno della lamina.
255. **Fissa parziale, posizione discordante e appoggio.** Un vincolo parziale mantiene la diagnosi anche in rigenerazione. Una posizione finale discordante mantiene la diagnosi in anteprima. Un errore di appoggio prevale anche con l’arco interamente fissato.

### Identità della faccia per un taglio inizialmente singolo

256. **Estensione della divisione proiettata.** Allungando un tratto che inizialmente divide una sola lamina, il ponte appena creato segue il frammento della faccia scelta anche quando appare un secondo frammento.
257. **Estensione della divisione passante.** Lo stesso scenario conserva frazione e tangente in modalità passante. Prima della correzione, entrambi i modi perdevano l’aggancio alla riapertura senza cache dopo l’estensione.
258. **Resta soltanto l’altra faccia.** Portando il tratto sulla sola lamina opposta, il riferimento alla prima faccia segnala l’aggancio mancante.
259. **Riapertura con e senza cache.** Il .prt conserva l’alias tratto–faccia e ricostruisce l’aggancio prima e dopo l’estensione del tagliente.
260. **Riferimento storico al solo tratto.** Il .prt continua a risolvere il nome storico quando il tratto individua un bordo univoco. La prova copre entrambe le modalità di divisione.

Il picker del ponte sceglie l’alias tratto–faccia soltanto quando è dichiarato per lo stesso bordo e lo individua univocamente. Il comportamento di un riferimento storico al solo tratto dipende dall’univocità di quel nome.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 59 suite applicative Qt offscreen e 8 suite native. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura e selezione](../tests/test_viewport.cpp) · [Sezioni associative e vincoli](../tests/test_bridge_section_refresh.h) · [Dividi superficie](../tests/test_bridge_projected_partition.h).

## Punti 261–280 della revisione della Spline di ponte

### Nodo interpolante al cambio di percorso

261. **Disconnessione dopo la cancellazione.** Su una spline invertita di 22 campate, la frazione del nodo 15 è rappresentabile soltanto nel verso invertito. Dopo la disconnessione l’aggancio G0 passa al punto esplicito, conservando esattamente la posizione.
262. **Percorso ancora connesso.** Passando il segmento di collegamento a costruzione, la spline torna al proprio verso diretto. Anche in questo caso il ponte conserva il punto G0.
263. **Rinumerazione del nodo.** Eliminando il primo nodo con una seconda modifica, l’aggancio segue lo stesso punto dall’indice 15 al 14. Annulla, Ripristina e riapertura senza cache conservano l’identità.
264. **Nodo di una NURBS.** Una NURBS di grado due con la stessa frazione di partenza resta irrisolta dopo l’inversione. Il suo nodo parametrico non identifica un polo.
265. **Aggancio G2.** Quando la percorrenza cambia lato al nodo, l’aggancio G2 resta irrisolto. Annulla ripristina l’attacco originario. Il salvataggio senza cache mantiene l’esito di ciascuno dei cinque casi.

### Selezione delle proiezioni implicite convertite

266. **Doppia proiezione.** Converti conserva la curva procedurale di grado zero. La selezione ordinaria basata sulla cache perde il colmo nel riproduttore.
267. **Selettore del ponte.** La distanza proiettata sulla curva procedurale permette di scegliere il colmo davanti al segmento concorrente che passa a circa sei pixel.
268. **Aggancio interno G2.** Sul colmo si ottengono il punto esatto, la tangente verso −X e la derivata seconda prevista dalla proiezione.
269. **Incidenza in modalità Estremo.** Il vertice incidente impone l’inizio della curva. Un vertice estraneo la esclude.
270. **Visibilità.** Nascondendo lo schizzo o la sua geometria di costruzione, il segmento concorrente torna selezionabile.

### Ellisse interamente fissata e sezione associativa persa

271. **Gradi di libertà dell’ellisse.** Con Fissa integrale o tre Fissa puntuali su centro e semiassi restano zero gradi di libertà. Fissando soltanto centro e punto del semiasse maggiore ne resta uno.
272. **Aggancio G2 diretto.** Quando scompare la sezione collegata, l’aggancio all’ellisse fissata conserva esattamente posizione e prime due derivate.
273. **Punto del semiasse minore e percorso intero.** Il punto conserva X=7 mm. Sul percorso intero si ottengono le stesse condizioni G2 della curva diretta.
274. **Rigenerazione e recupero.** Il ponte sull’ellisse si rigenera. Il riferimento alla sezione persa mantiene la diagnosi e si risolve al ritorno della lamina.
275. **Fissa parziale, posizione discordante e appoggio.** Un vincolo parziale mantiene la diagnosi in anteprima e rigenerazione. Una posizione discordante mantiene la diagnosi in anteprima. Un errore d’appoggio prevale anche con l’ellisse fissata.

La correzione riguarda l’ellisse definita da centro e semiassi.

### Riparazione su una copia di Dividi superficie

276. **Divisione proiettata.** Dopo la riparazione sul bordo di una copia creata con Sposta, l’estensione del tagliente conserva l’attacco e la tangente sulla faccia scelta.
277. **Divisione passante.** Lo stesso flusso conserva l’attacco e la tangente in modalità passante.
278. **Scomparsa della faccia scelta.** Quando la divisione resta soltanto sull’altra faccia, il ponte segnala che l’aggancio è mancante.
279. **Riapertura con e senza cache.** Il .prt conserva l’alias del tratto sulla faccia e l’identificatore della copia prima e dopo l’estensione.
280. **Nome storico al solo tratto.** Il riferimento esistente resta leggibile quando individua un bordo univoco.

Il picker salva l’alias della faccia quando una singola copia Sposta dichiara la genealogia dello spigolo e i due nomi identificano univocamente lo stesso bordo su ogni B-rep.

Release Linux, runner Qt e test dei riferimenti ricompilati. Passano 59 suite applicative Qt offscreen e 8 suite native. Mappa architetturale rigenerata e verificata.

[Prove di rimappatura e selezione](../tests/test_viewport.cpp) · [Ellisse e sezione associativa](../tests/test_bridge_section_refresh.h) · [Riparazione su copia Sposta](../tests/test_bridge_projected_partition.h).

## Punti 281–300 della revisione della Spline di ponte — 15 dicembre 2026

Il blocco 261–280 si concludeva con nodi, curve implicite, ellissi e copie Sposta.
Le prove precedenti sulle traslazioni costruivano direttamente le curve di appoggio.
Qui si parte dai punti dello schizzo 3D e si verifica anche la cubica che fornisce
al ponte le derivate. La mappa collega la costruzione in
[cad_spatial_sketch.cpp](../cad_spatial_sketch.cpp) all’editor e alla rigenerazione.
Tutti i casi sono in [spatialBridgeSourceReview](../tests/test_viewport.cpp).

### Interpolazione e continuità

A una coordinata di 2^40 mm un passo di rappresentazione verso l’alto vale 2^-12 mm.
Sommare un terzo della tangente direttamente al nodo arrotondava i poli.
Per ciascun asse con perdita significativa, se la sottrazione è esatta per tutti i nodi,
la cubica viene costruita localmente e traslata. Il confronto usa una copia all’origine,
verifica i nodi esatti e confronta separatamente le derivate.

281. Tangente iniziale della spline aperta.
282. Tangente finale della spline aperta.
283. Tangente condivisa al primo nodo interno.
284. Derivata seconda da destra al secondo nodo interno.
285. Derivata seconda nella campata centrale a parametro 1,375.
286. Tangenti ai due lati della cucitura chiusa.
287. Derivata seconda in uscita dalla cucitura.
288. Derivata seconda in ingresso, distinta da quella in uscita.
289. Tangente iniziale del ponte agganciato alla cubica aperta.
290. Derivata seconda iniziale dello stesso ponte G2.
291. Tangente finale del ponte agganciato al lato entrante della cucitura.
292. Derivata seconda finale del ponte G2 sulla cucitura.

### Scala e integrità delle sorgenti

293. Lunghezza della retta (3, −4, 0) × 10^180 con norma calcolata per scala quando il quadrato trabocca.
294. Versore (0,6, −0,8, 0) della stessa retta.
295. Rifiuto con diagnosi della polilinea con differenza XYZ non rappresentabile.
296. Stesso controllo sul solo segmento di chiusura.
297. Ponte chiuso rifiutato già durante la costruzione, come nel codec PRT.
298. Ponte con nodi espliciti rifiutato anche in memoria.
299. Un ponte orfano saltato in modifica mantiene riservato il proprio ID.
300. Una sorgente indipendente successiva resta selezionabile per la riparazione. La rigenerazione continua a rifiutare il riferimento in avanti.

Il formato del documento resta invariato. Le scale estreme sono prove numeriche del costruttore.
La traslazione locale richiede che tutti i nodi dell’asse superino il controllo di sottrazione esatta.

**Verifica Linux Release.** Con il costruttore precedente la suite si ferma al punto 281.
Dopo la correzione, ricompilati applicazione e runner, passano tutti i 20 controlli
nella suite dello schizzo spaziale. Passate 63 suite del runner Qt offscreen.
Il primo giro non ha potuto avviare la prova di profondità locale per eseguibile mancante.
Ricompilate entrambe le prove di sezione, superate 2/2 (65 suite distinte complessive).
Mappa rigenerata con le nuove descrizioni in tools/generate_architecture.py e verificata
su 931 file, 13.650 relazioni, 452 unità senza diagnostica. Controllate le chiamate
da cad_feature_build e dialogs_sketch, la funzione spatialHermiteOrigin e i collegamenti
a cad_datum e Transform3::translation. Nessuna prova interattiva desktop o su altre piattaforme.

## Punti 301–320 della revisione della Spline di ponte — 15 dicembre 2026

Il blocco 281–300 verificava la costruzione delle sorgenti. Qui si segue il secondo
clic di **Vertice poi bordo**, dal [selettore](../forgeCad2026_viewport_selection.cpp)
alla [scelta della campata](../forgeCad2026_viewport_sketch.cpp).
Il solo confronto XYZ confondeva occorrenze diverse dello stesso punto. Sulla stessa
entità 3D il primo clic conserva l’indice del nodo. Una curva aperta che torna
all’origine ha due estremi distinti. Una curva chiusa riconosce le due campate della
cucitura grazie a un flag nelle sorgenti temporanee di cad_spatial_sketch.
Tra entità 3D diverse resta ammesso il contatto geometrico già previsto.
La modalità continua a richiedere un estremo della campata selezionata.

### Nodi locali

301. Sul nodo iniziale, il ramo che parte da un ritorno successivo è escluso.
302. Il primo tratto rimane selezionabile dal lato iniziale.
303. Sul nodo di ritorno, il primo tratto è escluso.
304. Selezione del ramo entrante al ritorno, con frazione finale.
305. Selezione del ramo uscente dal ritorno, con frazione iniziale.
306. La derivata della sorgente scelta è (0, −8, 0).
307. Il nodo zero della polilinea chiusa accetta la campata finale.
308. Lo stesso nodo accetta la campata iniziale dal lato opposto.
309. La spline aperta con estremi coincidenti conserva l’inizio se il primo nodo è vincolato.
310. La stessa spline conserva la fine se il nodo vincolato è l’ultimo.

### Riferimenti orfani ed esterni

311. Un nodo mancante impedisce il secondo clic libero.
312. La conversione diretta restituisce una diagnosi e azzera la candidatura con distanza infinita.
313. Disattivando il vincolo è di nuovo possibile scegliere un punto sulla curva.
314. Il primo tratto non entra nel raggio di selezione del nodo esterno di ritorno.
315. L’ID persistente della curva esterna corregge l’indice obsoleto.
316. Il nodo esterno consente l’aggancio alla fine del tratto entrante.
317. Consente anche l’aggancio all’inizio del tratto uscente.
318. L’estremo iniziale esterno rimane distinto dal nodo interno con le stesse coordinate.
319. Un vertice successivo al proprietario nella storia non diventa un aggancio libero.
320. Su due cilindri coincidenti, indici obsoleti del vertice e del bordo conservano il secondo corpo e il lato finale della cucitura.

[Prove di selezione](../tests/test_viewport.cpp) in spatialBridgeNodeIncidence e
spatialBridgePickerSeam. [referenceBody](../cad_datum.cpp) è condivisa fra risoluzione e
selezione per evitare criteri diversi dopo il riordino. Nessun campo nuovo nel formato PRT.

**Verifica Linux Release.** Ricompilati forgecad e forgecad_view_tests.
Suite spaziale con i 20 nuovi casi superata. Regressione Qt offscreen 66/66
(inclusa la suite spaziale), più forgecad_topology_label_tests, 67 suite distinte.
Mappa rigenerata e verificata su 931 file, 13.650 relazioni e 452 unità senza
diagnostica. Controllate le chiamate dal pannello, dal selettore e dai test verso
la viewport e da questa verso referenceBody. git diff --check superato.
Nessuna prova manuale desktop o su altre piattaforme.

## Punti 321–340 della revisione della Spline di ponte — 15 dicembre 2026

Il blocco 301–320 proteggeva la scelta del nodo. Qui si segue l’aggancio nel
[pannello dello schizzo 3D](../forgeCad2026_dialogs_sketch.cpp) durante più modifiche
consecutive. La mappa mostra due chiamanti di remapSpatialBridgeCurveEnd: il pannello
rimappava gli agganci locali dopo ogni gesto, mentre il documento rimappa quelli
esterni dalla definizione iniziale alla conferma.

Nel pannello una campata temporaneamente assente diventava la base della modifica
successiva. Anche tornando alla forma iniziale si poteva perdere il riferimento o
cambiare il lato della tangente. Il pannello conserva ora, per ID del ponte e lato,
la sorgente al momento della scelta e la corrispondenza fra i nodi. Il calcolo
riparte da questi dati. La scelta di un altro riferimento o una posizione esplicita
sostituiscono la scelta precedente. Le informazioni temporanee seguono Annulla e
Ripristina e non sono scritte nel PRT.

### Modifiche transitorie

321. Aprendo una polilinea chiusa scompare l’aggancio alla campata di chiusura.
322. Richiudendola senza cambiare i nodi si recupera l’aggancio.
323. Annullando la richiusura si torna alla campata assente.
324. Ripristinando si recupera il ponte senza una seconda selezione.
325. Rimossa una riga precedente, la chiusura passa dalla campata 3 alla 2 a frazione 0,5.
326. Aggiungendo e poi rimuovendo un nodo in coda si recupera la chiusura originale.
327. Un aggancio G0 temporaneamente ridotto a nodo torna al tratto iniziale.
328. La spline aperta recupera il lato finale G2 dopo chiusura e riapertura.
329. Dopo polilinea → spline → polilinea il nodo G1 conserva il lato entrante.
330. Il lato sinistro G2 non rappresentabile sulla cubica resta indisponibile.
331. Riducendo la continuità a G1 il nodo torna utilizzabile già nel pannello.

### Scelte esplicite, identità e persistenza

332. La posizione manuale al 25% resta valida attraverso due cambi di tipo.
333. L’inversione della tangente sopravvive al recupero del tratto.
334. L’influenza impostata a 0,375 viene conservata.
335. Una nuova scelta di nodo sostituisce il vecchio aggancio alla curva.
336. Eliminare e ricreare un nodo alle stesse coordinate non ripristina la sua identità.
337. Riapertura PRT senza cache e rigenerazione del ponte al punto (0, 3, 0).
338. Stessa verifica con cache.
339. Due estremi dello stesso ponte sulla stessa curva mantengono provenienze separate.
340. Un ponte creato al posto di una curva salvata e svuotata riceve un nuovo ID.
Il segnaposto di una nuova sessione di disegno può ancora cedere il suo ID.

[Prove nel pannello](../tests/test_viewport.cpp) in spatialBridgeReversibleEdits.

**Verifica Linux Release.** Con il pannello precedente la suite si ferma al
punto 322. Dopo la correzione sono passati tutti i 20 controlli. Separata anche
l’inizializzazione della finestra dal controllo dell’unità per eliminare l’avviso
di indentazione. Ricompilati forgecad e forgecad_view_tests, suite spaziale
superata e 67/67 suite di regressione Qt offscreen (inclusa quella spaziale).
Aggiornato tools/generate_architecture.py e rigenerata la mappa, 931 file,
13.650 relazioni, nessuna diagnostica. Verificate le chiamate dalla GUI e dai
test al pannello, da LocalAttachment::apply alla rimappatura condivisa con il
documento e git diff --check. Nessuna prova desktop interattiva o su altre piattaforme.

## Punti 341–360 della revisione della Spline di ponte — 15 dicembre 2026

Il blocco 321–340 seguiva gli agganci locali durante l’editing. Qui si verifica
la conferma di una modifica della sorgente nel documento tramite
[updateBody](../forgeCad2026_viewport_document.cpp). La mappa dei nodi è
indicizzata per ID dell’entità e associa a ogni vecchia riga la nuova riga
oppure −1 per una cancellazione. Le prove invocano direttamente questa API.
Il pannello non ha un nuovo comando di inversione.

La [rimappatura](../cad_spatial_sketch.cpp) riconosce una campata invertita
solo se la sequenza completa dei nodi è invertita, con uguale numero di nodi
e medesimo stato di chiusura. Sui cicli è ammesso un cambio di origine.
Una coppia di nodi vicini o due punti coincidenti non provano il cambio di verso.
La frazione è complementare e il verso della maniglia compensa quello della
sorgente. La cubica continua a richiedere il lato corretto per la derivata seconda.

### Inversione e persistenza

341. Una polilinea aperta invertita porta la campata 1 al 25% sulla campata 2 al 75%.
342. La tangente della sorgente cambia segno e la maniglia mantiene il verso fisico.
343. Confronto della posizione del ponte prima e dopo l’inversione in cinque parametri.
344. Annulla ripristina campata, frazione e verso precedenti.
345. Ripristina riapplica l’inversione.
346. Riapertura PRT senza cache con punto d’attacco e verso conservati.
347. Riapertura PRT con cache, con gli stessi controlli.
348. Una seconda inversione recupera la definizione iniziale nel caso al 25%.
349. Spline aperta, da 0,375 a 0,625 senza spostare il punto.
350. Derivata prima opposta e seconda invariata nella campata cubica.
351. Al nodo interno, se il G2 richiederebbe il lato sinistro indisponibile, il ponte segnala il riferimento mancante.
352. Al medesimo nodo resta utilizzabile la tangente condivisa G1.
353. La chiusura della polilinea con nodo zero fisso passa all’inizio della prima campata.
354. La cucitura della cubica chiusa conserva il G2 passando dal parametro finale a quello iniziale.
355. Vicino a entrambi i nodi il parametro nativo resta interno anche se il complemento o la somma con l’indice si arrotondano a un estremo.

### Controlli prima di modificare la storia

356. Rifiuto di una mappa con meno righe della sorgente.
357. Rifiuto di un indice di destinazione oltre l’ultimo nodo.
358. Rifiuto di due righe assegnate alla stessa destinazione.
359. Rifiuto di un indice negativo diverso da −1.
360. Rifiuto di un ID assente dalla definizione di partenza.

[Prove in spatialBridgeExternalTopology](../tests/test_viewport.cpp).
Le cinque richieste respinte devono lasciare immutati sorgente e ponte e
non consumare un passo di Annulla. Il formato PRT resta invariato.

**Verifica Linux Release.** Con i nuovi test il codice precedente si fermava al
341. Ricompilati forgecad e forgecad_view_tests, passano i 20 punti e 67/67 suite
Qt offscreen, inclusa quella spaziale. Secondo giro 67/67 dopo l’estensione del
355 ai due estremi. Generatore aggiornato e mappa verificata su 931 file, 13.650
relazioni e 452 unità senza diagnostica. Controllate le chiamate dalla GUI e dai
test a updateBody, da questo alla validazione e dal pannello e documento alla
rimappatura e al controllo del verso. git diff --check superato. Nessuna prova
manuale desktop o su altre piattaforme.

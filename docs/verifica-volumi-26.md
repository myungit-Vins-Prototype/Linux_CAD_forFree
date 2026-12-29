# Controprova dei 26 volumi cambiati

## Risultato

Il confronto della [campagna di massa](massa-nurbs.md) isolava 26 variazioni
fra `2773c6a` e `f856fe3`, su 249 volumi di 23 documenti. Le copie hanno
le stesse impronte SHA-256 della campagna precedente. Ho congelato ciascun
corpo intermedio in formato binario B-rep e ho confrontato i contributi di
tutte le facce sullo stesso corpo, senza rigenerazioni fra una misura e
l'altra. I volumi storici sono riproducibili con i due integratori originali.

- **26 su 26** superavano la soglia dell'audit con il calcolo di `2773c6a`.
  La variazione segnalava un problema reale di integrazione. Il valore
  registrato dal programma precedente era una base di confronto storica.
- **15 su 26** erano già entro soglia con `f856fe3`. **11** avevano ancora
  un errore del kernel sopra soglia, nelle righe 01–03, 05–09 e 12–14.
  Il massimo relativo era 6,91 × 10⁻⁶ nella riga 08.
- **26 su 26** concordano dopo le correzioni usando la stessa definizione
  di flusso agli estremi. Tutte le 6.059 occorrenze di faccia sono incluse,
  comprese le facce comuni a più stadi. Nessuna sezione aperta rilevata.
  `checkBody` con i tre controlli attivi è pulito sui 26 corpi.
- **Tre casi richiedono attenzione alla chiusura del riferimento**.
  Chiudere ogni discontinuità con un nuovo segmento UV cambia le righe 14,
  24 e 25 oltre la soglia di audit. I casi 24 e 25 superano anche 10⁻⁷
  in relativo con questa scelta. Sono differenze di definizione
  già comprese nelle 26 righe della tabella.

La soglia dell'audit è il massimo fra 10⁻⁶ mm³ e 10⁻⁸ relativo.
Si conserva anche il controllo geometrico a 10⁻⁷ relativo. Nessuna
modifica a tolleranze, geometria, riferimenti dei modelli o valori attesi.

## Correzioni al calcolo di massa

Quando l'integratore proietta lo spigolo 3D sul supporto, la velocità
del piede della proiezione dipende dalla curvatura. Detta S la superficie,
C la curva e q = C − S, la derivata dei parametri risolve il sistema

```text
Hᵢⱼ = Sᵢ · Sⱼ − q · Sᵢⱼ
H p′ = (Su · C′, Sv · C′)
```

Per una coordinata bloccata al limite della superficie si risolve nella
direzione libera. Il termine con le derivate seconde mancava per sfere,
tori, rivoluzioni ed estrusioni generiche. Ora segue la stessa regola
delle superfici libere. Cilindri e coni conservano la derivata analitica
dell'azimut. Un bordo con curva parametrica già ammessa usa la sua derivata.

Il secondo problema era il passaggio da proiezione libera a vincolata.
Un bordo può entrare e uscire più volte da un lato anche tra due campioni
della curva 3D. Si cercano gli estremi in entrambe le coordinate, anche
in assenza di nodi interni. Dopo i tagli alle campate del supporto si
esaminano anche l'interno e i due limiti di ogni intervallo. Il cambio
delle componenti vincolate viene separato per bisezione prima della
quadratura. La riga 12 ne è un esempio. Sulle facce 277 e 345 il solo
intervento sul differenziale lasciava rispettivamente circa 9,49 × 10⁻⁶
e 4,44 × 10⁻⁶ mm³ di errore.

[Prove analitiche in memoria](../kernel/tests/test_mass.cpp) su fasce
sferiche e toroidali anche come rivoluzioni generiche, estrusioni di
cerchi, contatto interno a una campata quartica e bordo rettilineo su
una o otto campate quadratiche, con posa ruotata e riletta. Per quest'ultimo
test il limite del supporto è A − C(t − h)². La perdita di area complessiva
è 4A√(A/C)/3 e la perdita di volume del cubo unitario è un sesto di tale
area. Il test intercetta anche un algoritmo che trova solo il primo
contatto. Le quattro nuove prove si aggiungono alle 19 di massa già presenti.

## Verificatore indipendente e suoi limiti

[Codice delle sezioni](../kernel/tests/volume_sections.cpp). La quadratura
esterna interseca le tracce dei bordi con rette nella carta parametrica
e conta gli attraversamenti orientati. La quadratura interna integra
(S − O) · (Su × Sv)/3 sulle strisce con il verso di faccia. Sui piani
si usano i contributi orientati delle curve rispetto all'origine del piano.
L'origine O è comune per confrontare anche i singoli flussi. Il calcolo
per sezioni è indipendente dalla primitiva di Green, dalle regole di
quadratura della massa e dalla mesh. Condivide topologia, valutatori di curve
e superfici, curve parametriche ammesse e la proiezione globale per
inizializzazione o ripresa. Per le superfici libere la proiezione locale
usa iterazioni proprie e la ricerca degli estremi usa posizioni, senza
derivare il sistema del piede.

Anche la prima controprova aveva errori. Su un toro della riga 05 scegliere
il ramo separatamente a ogni sezione produceva circa 0,035 mm³ di errore.
Serve un unico numero di avvolgimento di riferimento sulla carta. Su un piano
della riga 15 sfuggiva una svolta molto vicina a un nodo. I piani ora usano
direttamente le curve e si considerano i limiti unilaterali nelle sezioni.
Sul cubo analitico l'estremo può essere un intero intervallo. Occorre un
campione interno all'intervallo e vanno cercati entrambi i cambi di regime.
Sul test più stretto, con l'asse sfavorevole, servono 48 nodi esterni
per rispettare 10⁻¹² sul cubo. Verificati anche 64, 96 e 128.

Per le 6.059 facce ho confrontato 18 × 14 e 24 × 18 nodi. La convergenza
numerica e le prove analitiche non certificano la completezza della ricerca
di tutti gli estremi su qualunque NURBS. Un contatto più stretto di quelli
individuati o una proiezione non univoca restano limiti. L'analisi riguarda
il volume della B-rep fornita, senza certificare che l'intero modello
importato sia il solido ideale desiderato.

Lo scarto relativo massimo fra i due ordini è 1,48 × 10⁻¹¹.
Fra il kernel e le sezioni 24 × 18 il massimo relativo è 4,05 × 10⁻¹²
(riga 05) e il massimo assoluto è 3,31 × 10⁻⁸ mm³ (riga 22). Per evitare
che errori opposti si nascondano nel totale, ho anche sommato i valori
assoluti delle differenze per faccia. Questa somma divisa per il volume
arriva al massimo a 4,15 × 10⁻¹².

### Prova del guscio cucito

La prima modifica ha esposto una mancata convergenza di
`ShellStitchedTolerantTangencies` e della prova di similitudine in scala.
La faccia estrusa 18 interna ha due transizioni ai parametri 79,513076925
e 79,759296687 su un bordo con intervallo [0, 80]. Ripartire il budget
sullo stesso insieme di campate non bastava. Quando la quadratura
non converge sulle estrusioni, rivoluzioni, sfere e tori, si riprende
con la ricerca dei passaggi e il controllo dell'errore cumulato per
componente sull'intero bordo, come sulle superfici a più campate.
Restano uguali tolleranze e limite di profondità. La procedura è attiva
solo dopo l'errore di risoluzione della quadratura. Il controllo nelle
due direzioni sulle facce estruse 0 e 18 del guscio chiuso di spessore
0,5 mm dà 3072,177634216 e 3072,177634218 mm³ contro 3072,177634212 mm³
del kernel per il contributo combinato. Questi sono flussi parziali.

## Chiusura e tabella in mm³

La sezione diretta chiude i vuoti fra due estremi successivi. Il termine
ΔV misura a parte il contributo di chiusura che la convenzione di massa
omette. È calcolato dalla geometria della striscia fino alla quota della
prima fin, prima del confronto col kernel. Il riferimento confrontabile è
il volume chiuso meno ΔV. Per recuperare il volume chiuso sommare ΔV alla
colonna Sezioni. Su piano, cilindro e cono il controllo considera il
contorno chiuso. Sulle NURBS non periodiche la chiusura diretta è ammessa
quando entrambi i piedi e il punto medio parametrico rientrano nella sfera
del vertice già tollerante.

Per esempio, nella riga 25, faccia 17, due piedi distano fino a 0,01137 mm
e lo sconfinamento dalla sfera del vertice arriva a 0,01134 mm. Chiudendo
comunque tutti i vuoti si ottiene 21227,595648317 mm³. La differenza
complessiva di −0,317711980 mm³ rimane visibile. Nessuna ricucitura
automatica del documento è stata effettuata.

Indici di lavorazione a partire da zero. Errore relativo calcolato prima
dell'arrotondamento delle colonne.

| N. | PRT [indice] · lavorazione | Facce | 2773c6a | f856fe3 | Sezioni | Corretto | Errore rel. | ΔV |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 01 | AP0730 [0] · AP073 | 336 | 126.429486253 | 126.428936361 | 126.428589957 | 126.428589957 | 2.16e-14 | +0 |
| 02 | AP0730 [1] · Estrusione 2 | 315 | 125.486075112 | 125.485533931 | 125.485186691 | 125.485186691 | 1.90e-14 | +3.776789858e-12 |
| 03 | AP0730 [2] · Raccordo 3 | 319 | 125.453746347 | 125.453215225 | 125.452865444 | 125.452865444 | 2.16e-14 | +3.821466599e-12 |
| 04 | Applicatori Mary [0] · App1_Out of Scale | 26 | 420.615438223 | 420.615718675 | 420.615718696 | 420.615718696 | 4.05e-15 | -3.133841282e-11 |
| 05 | Applicatori Mary [1] · D260322 | 26 | 185.090993995 | 185.089958924 | 185.090458231 | 185.090458230 | 4.05e-12 | +1.179576991e-06 |
| 06 | Applicatori Mary [2] · D260325 | 134 | 183.199198851 | 183.196548649 | 183.196789547 | 183.196789547 | 4.81e-15 | -7.828404192e-12 |
| 07 | Applicatori Mary [3] · D260323 | 26 | 150.171754700 | 150.171706188 | 150.171525208 | 150.171525208 | 1.51e-15 | +0 |
| 08 | Applicatori Mary [4] · D260332 | 26 | 173.255204411 | 173.240100685 | 173.241298152 | 173.241298152 | 5.17e-14 | -1.162512933e-11 |
| 09 | Applicatori Mary [15] · Solido cucito 16 | 17 | 272.729199568 | 272.729130856 | 272.728837329 | 272.728837328 | 2.79e-12 | +0 |
| 10 | CT0578 [35] · Raccordo 36 | 352 | 2707.993434930 | 2707.993205277 | 2707.993205277 | 2707.993205277 | 1.26e-14 | +6.097096833e-07 |
| 11 | CT0578 [38] · Raccordo 39 | 370 | 2711.140897509 | 2711.135918209 | 2711.135918209 | 2711.135918209 | 1.02e-14 | -6.399745321e-10 |
| 12 | FlaconeSephora [0] · D170266-05 | 385 | 5941.726605233 | 5941.765606246 | 5941.764474332 | 5941.764474331 | 2.05e-13 | -2.431948812e-12 |
| 13 | FlaconeSephora [8] · Solido cucito 10 | 358 | 6111.313887333 | 6111.378884058 | 6111.377733760 | 6111.377733759 | 1.98e-13 | -2.429894835e-12 |
| 14 | FlaconeSephora [9] · Raccordo 11 | 409 | 6111.745430407 | 6111.807394292 | 6111.806231318 | 6111.806231316 | 2.09e-13 | +8.138405636e-05 |
| 15 | L407-P3 [0] · L407-P3 | 484 | 16379.188615206 | 16379.193204760 | 16379.193279091 | 16379.193279085 | 3.45e-13 | -1.411137764e-12 |
| 16 | L407-P3 [1] · Raccordo 2 | 486 | 16376.275815791 | 16376.280452156 | 16376.280526985 | 16376.280526979 | 3.52e-13 | -1.409109295e-12 |
| 17 | L407-P3 [2] · Estrusione 3 | 441 | 15956.808078048 | 15956.812213629 | 15956.812269784 | 15956.812269779 | 3.24e-13 | -5.266768745e-08 |
| 18 | L407-P3 [3] · Raccordo 4 | 445 | 15952.028677951 | 15952.032841055 | 15952.032897485 | 15952.032897480 | 3.26e-13 | +6.971984176e-08 |
| 19 | L407-P3 [4] · Raccordo 5 | 449 | 15949.360809874 | 15949.364994145 | 15949.365050815 | 15949.365050810 | 3.31e-13 | -1.038401635e-08 |
| 20 | Mouse [14] · Spessore 1 | 130 | 20363.213135662 | 20363.180533070 | 20363.180533044 | 20363.180533070 | 1.27e-12 | -6.060922691e-06 |
| 21 | Mouse [15] · Raccordo 16 | 132 | 20363.262187963 | 20363.229633929 | 20363.229633897 | 20363.229633930 | 1.62e-12 | +1.122457167e-05 |
| 22 | Mouse [16] · Estrusione 17 | 136 | 20205.572665623 | 20205.540019361 | 20205.540019328 | 20205.540019361 | 1.64e-12 | -4.805710954e-05 |
| 23 | Mouse [17] · Raccordo 18 | 138 | 20206.220995326 | 20206.188264944 | 20206.188264911 | 20206.188264944 | 1.64e-12 | -4.840208138e-05 |
| 24 | flacone [20] · Raccordo 21 | 34 | 21229.765829247 | 21229.491672441 | 21229.491670429 | 21229.491670428 | 5.83e-15 | +0.0112775977 |
| 25 | flacone [21] · Raccordo 22 | 37 | 21228.464186594 | 21227.913362353 | 21227.913360297 | 21227.913360297 | 8.91e-15 | -0.3177119798 |
| 26 | mouse2 [38] · Spessore 1 | 48 | 14253.213687744 | 14253.216820853 | 14253.216820848 | 14253.216820844 | 2.63e-13 | +4.401210002e-09 |

## Come ripetere la verifica

Il programma opzionale legge il corpo binario prodotto da
`writeBodyBinary`. Non occorrono Qt o un visualizzatore. Le copie e i
corpi intermedi rimangono nella cartella locale di verifica, esclusa
dal repository.

```sh
cmake --build forgecad-release --parallel 10 --target forgekernel_volume_sections
cd forgecad-release
kernel/forgekernel_volume_sections verifica-26/bodies/12.b 2 24 18
kernel/forgekernel_volume_sections verifica-26/bodies/12.b 2 18 14
kernel/forgekernel_volume_sections verifica-26/bodies/12.b 1 48 24 277 345
```

Dopo il file si indicano l'asse esterno (0 per U, 1 per V, 2 automatico),
i due ordini di Gauss e, facoltativamente, gli indici delle facce. Con un
solo periodo la sezione segue il periodo. Con il filtro il totale è parziale.
Il programma restituisce un codice diverso da zero su errori o sezioni aperte.

```text
FACE id tipo volumeChiuso areaChiusa asse sezioniAperte gap3D eccessoSulVertice valutazioni esito dV dA nonSemplice
TOTAL volumeChiuso areaChiusa nFacce nFallite dV dA
```

La colonna finale di ciascuna faccia misura la presenza di molteplicità
anomale sulla carta. Il controllo sulle sezioni aperte è distinto da un
controllo generale di autointersezione. Un esito OK non garantisce da solo
la regolarità del modello.

## Costo del controllo dei contatti

La ricerca di un estremo si ferma se una coordinata non periodica
raggiunge esattamente il limite che si sta cercando. Nessun altro punto
può superarlo. Il confronto con la ricerca prolungata fino all'ultimo
parametro rappresentabile ha dato gli stessi contributi di volume e area
su tutte le facce.

Tempi CPU in secondi di un passaggio per corpo binario a 10⁻⁸, con sonda
diagnostica per faccia. Misure sotto carico variabile, da usare come ordine
di grandezza. Sono escluse ricostruzione e lettura. Non sono tempi di apertura
dell'applicazione.

| Corpo | f856fe3 | Con i nuovi controlli | Dopo l'arresto al limite |
|---|---:|---:|---:|
| AP0730 [0] | 2,43 | 6,71 | 4,34 |
| FlaconeSephora [0] | 14,05 | 27,95 | 21,21 |
| Mouse [14] | 85,44 | 126,94 | 84,41 |
| mouse2 [38] | 128,45 | 184,55 | 139,61 |

Resta un costo aggiuntivo sulle reti che richiedono molti controlli delle
transizioni. Non è stato ridotto il numero di nodi della quadratura né
allentata la precisione.

## Controlli di regressione

- Sui 23 PRT coincidono tutte le impronte e i campi diversi dal volume
  delle 382 lavorazioni. Su 249 misure cambiano oltre soglia rispetto
  a `f856fe3` solo gli 11 casi della tabella. Zero errori di massa.
  Restano i 10 errori di ricostruzione di Flacone3 e i 3 di prova con loft.
- Nelle 10.200 prove di Sformo e Svuota le classificazioni coincidono.
  Le 9.262 righe misurabili sono state confrontate in entrambe le pose,
  con scarto relativo massimo 1,06 × 10⁻⁹. Il valore stampato a sei
  decimali cambia per i semi 158, 1421, 1575, 1754, 2360, 2554, 2683 e
  2854 nelle due serie di Svuota. Per tutti e otto si avvicina al
  riferimento indipendente. Per esempio, sul seme 2360 si passa da
  2062,762786 a 2062,762782 mm³ contro 2062,762781506 mm³.
- Sulle 382 righe (369 geometrie) lo scarto relativo massimo è
  6,21 × 10⁻¹⁰. Sulle 140 righe di Svuota (141 geometrie) è
  2,30 × 10⁻¹⁰. Nessuna perdita di stadi o modifica rispetto alla base
  nelle 6.480 catene e nelle 72 di controllo in seconda posa riletta.
  Tutti i 1.176 casi sugli anelli concordano con il riferimento.
- La prima esecuzione delle catene è stata interrotta da una
  ricompilazione concorrente del programma di prova. Il confronto
  riportato usa una nuova esecuzione integrale. Le matrici sono state
  avviate prima dell'ultima ripresa su errore di quadratura del guscio
  cucito. Quella modifica non cambia il percorso già convergente.
- I 198 pezzi comuni concordano nelle due pose. I quattro gusci cuciti
  inizialmente rifiutati convergono nella libreria finale. Per spessore
  0,5 mm si ottengono 17532,959337 e 10750,085666 mm³ (chiuso e aperto).
  Per 1 mm si ottengono 34654,767177 e 21305,936773 mm³.
- Sui 23 PRT l'audit ripetuto con il programma finale conferma le 249
  misure. Tra il valore finale ricalcolato nel documento e quello
  registrato sul corpo isolato, lo scarto massimo per le 26 righe è
  9,10 × 10⁻¹³ mm³.
- Compilati applicazione e test Linux in `forgecad-release`. Passati
  715/715 controlli di `forgekernel_tests`. Negli altri 339 test CTest,
  338 passano e uno è saltato perché CTest imposta la piattaforma Qt
  offscreen. Lo stesso eseguibile `forgecad_overlay_uniform_tests` passa
  direttamente su Wayland e OpenGL. I quattro superamenti di tempo
  della prima esecuzione sotto carico (220, 265, 291, 305) e il guscio
  in scala (284) passano al secondo giro, senza modifiche ai limiti.
  Nessuna prova nativa macOS o Windows in questa campagna.
- Dati di riscontro locali in `forgecad-release/verifica-26`, inclusi
  i risultati delle due integrazioni, i contributi per faccia e gli
  audit delle copie. Nessun esempio CAD aggiunto al repository.

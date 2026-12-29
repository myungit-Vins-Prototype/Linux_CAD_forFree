# Proprietà di massa sulle superfici a più campate

Prove locali del 29 dicembre 2026 sul calcolo successivo a
[Raccordo 39](raccordo-39.md). Base di confronto `2773c6a`.
Il kernel continua a integrare la geometria della B-rep in doppia precisione.
L'operazione non scrive la mesh, non modifica i documenti e non cambia la
tolleranza degli spigoli o dei vertici.

## Perché il volume di Fionda cambiava

Una regola adattiva decide se suddividere un intervallo confrontando
due stime. Se nessuno dei due insiemi di ascisse incontra un piccolo
rilievo fra nodi NURBS, le stime possono coincidere anche quando
l'integrale è sbagliato. Abbassare la tolleranza da 10⁻⁸ a 10⁻¹²
lasciava lo stesso errore su F3 e F7.

In `kernel/fk_mass.cpp` la quadratura ora riceve fin dal primo tentativo
i passaggi sui nodi del supporto. Per le curve parametriche affini si
interpolano gli estremi. Per una campata Bézier razionale a pesi
positivi si isolano le radici del polinomio di Bernstein di coefficienti
`wᵢ (uᵢ − k)`, con k riportato nella carta della curva. Lo stesso vale
per v. Una singola campata può entrare e uscire dalla zona interessata.

Senza una curva parametrica utilizzabile, il kernel inverte i punti del
bordo sul supporto. Cerca anche i cambi di verso indicati dalle tangenti
fra campioni e verifica le coordinate dell'estremo per inversione. La
bisezione individua i passaggi tra i campioni così ottenuti. Questa
ricerca non certifica che tutte le oscillazioni siano state trovate
quando nello stesso intervallo ci sono più inversioni di verso.

Il secondo errore riguardava il differenziale della proiezione. Dove
il piede è regolare, derivando le due condizioni di ortogonalità
`(C − S) · Sᵢ = 0` si ottiene

```text
Hᵢⱼ = Sᵢ · Sⱼ − (C − S) · Sᵢⱼ
H (u′, v′)ᵀ = (C′ · Sᵤ, C′ · Sᵥ)ᵀ
```

Per le spline e le parallele libere si usa questo sistema quando è
definito positivo e risolvibile. Se il residuo si annulla si ritrova
la prima forma fondamentale. La correzione tiene conto della curvatura
quando il bordo è ammesso entro la precisione locale della faccia.

Quando il piede è vincolato a un lato della superficie finita si
risolve invece l'equazione sul lato. Per esempio con u bloccato si
ha `u′ = 0` e `v′ = (C′ · Sᵥ) / Hᵥᵥ`. Oltre alla coordinata al limite
si verifica la direzione del residuo. Alla transizione osservata tra
due campioni si separano i tratti di quadratura.

Infine, due bordi consecutivi dello stesso vertice tollerante possono
terminare su punti diversi nella carta della faccia. Sulle spline e
parallele non periodiche il calcolo completa il contorno col segmento
UV fra i due piedi. Il vertice è quello già condiviso nella topologia.
Si controllano i due estremi e il punto medio rispetto alla tolleranza
locale preesistente. È una convenzione per l'integrazione sul vertice,
senza riagganci o modifiche della B-rep. Il controllo in tre punti
non è una certificazione continua per supporti ripiegati. Il contributo
con `du = 0` è nullo nella formula di Green.

## Verifica per sezioni

Copia di Fionda con SHA-256
`0a3478c1c202869262b3a709a9a4424a2052dde38ba1ea6ffff599a8b0487ca1`.
Sul corpo 19 il confronto usa sezioni a U costante e a V costante.
Si ordinano gli attraversamenti e si integra all'interno con Gauss–Legendre.
Il riferimento condivide le superfici e le proiezioni del kernel. Calcola
gli integrali senza la primitiva di Green e senza la triangolazione.
I numeri per faccia sono contributi orientati nello stesso riferimento
del corpo, espressi in mm³.

| Faccia | Sezioni U | Sezioni V |
|---|---:|---:|
| F3 | 1292,744638828482 | 1292,744638828591 |
| F7 | 1292,744638828572 | 1292,744638828681 |
| F14 | −1124,180908328815 | −1124,180908328583 |
| F18 | −1124,180908328795 | −1124,180908328563 |

Su F14 e F18 ci sono sei discontinuità per faccia. La più ampia
misura 0,00009647 mm. Sul corpo completo le chiusure contribuiscono
per −0,017262934 mm³. La somma dei contributi misurati separatamente
prevede 2276,005712406816 mm³ e 9160,853292001697 mm².
La valutazione integrata dà 2276,005712406799 mm³ e
9160,853292001702 mm², sia a 10⁻⁸ sia a 10⁻¹².
Prima si ottenevano 2276,024395115593 mm³ e 9160,849885044829 mm².

## Altri riscontri sui bordi

Su `flacone.prt` le tre facce 16, 17 e 18 del corpo 21 hanno tratti
terminali vincolati. Nel confronto diagnostico con la derivata sul
lato e i tagli alle transizioni la loro somma dà 1445,762840125838 mm³
con asse scambiato e 1445,762840125544 mm³ con asse originale.
Per confrontare le sezioni chiuse si sottrae il contributo dei segmenti
che non rientrano nella tolleranza del vertice. Sulla faccia 17 questo
termine vale −0,327501493865 mm³. Le convenzioni agli estremi contano
più del rumore numerico su queste superfici importate.

Su `Mouse.prt` la scansione a U costante della faccia 42 del corpo 17
dà −15780,95245234 mm³. Nella verifica del vincolo sul bordo lo
scarto passa da 0,07395 a 0,0000454 mm³ includendo le differenze
di chiusura. Su otto facce di `FlaconeSephora.prt` la differenza
massima della variante con vincolo e asse corto rispetto alla scansione
diretta è 1,13 × 10⁻⁷ mm³. Queste verifiche locali non costituiscono
un riferimento analitico del volume di tutti i documenti.

## Costo sul collettore

Il lavoro dominante sulle grandi reti allungate era la ripetizione
della quadratura interna su molte campate per ogni ascissa del bordo.
Per le proprietà complete si traspone la rete non periodica quando
ha più di 24 poli in V, almeno otto volte quelli in U e al massimo
300.000 poli complessivi. Si conservano gradi, pesi, nodi e posa.
La tabella delle basi vive quanto la rete temporanea. La scelta vale
anche per il calcolo dell'area della singola faccia. Per il solo
orientamento dei gusci rimane la soglia precedente di 256 poli.

Su un contorno chiuso il cambio di primitiva di Green non modifica
l'integrale. Per eventuali estremi non coincidenti il termine di
bordo è la differenza degli integrali su due rettangoli con origine
comune. Si integrano direttamente le due strisce della differenza
per evitare cancellazioni. Se la quadratura nella carta trasposta
fallisce per errore di dominio, si riprova nella carta originale
alla stessa precisione.

Su 38 solidi intermedi riletti dalla stessa copia del collettore
`b3a2e0c7cd6ae5fdcb4f20227a477e0da19a788d44eb669bb07b39b4571e47d6`
il confronto con le stesse correzioni e asse originale forzato dà
questi massimi a 10⁻⁸.

| Grandezza | Massimo scarto assoluto |
|---|---:|
| Volume | 9,32 × 10⁻⁹ mm³ |
| Area | 2,33 × 10⁻¹⁰ mm² |
| Singola coordinata del baricentro | 1,01 × 10⁻¹² mm |
| Componente del tensore baricentrico | 2,29 × 10⁻⁴ mm⁵ |

Lo scarto relativo massimo sul volume fra le due direzioni è
8,25 × 10⁻¹⁵. Rispetto alla versione iniziale, includendo i cambi
geometrici nell'integrazione, il massimo è 2,12 × 10⁻⁹.
Il volume finale a R2,2 passa da 1130156,082598877 a
1130156,083042232 mm³.

## Intervalli non divisibili

La prima versione della partizione rifiutava la cucitura di
`Applicatori Mary.prt` e Spessore 1 di `Mouse.prt`. Il flusso usato
per orientare i gusci poteva richiedere la bisezione di un intervallo
senza punti rappresentabili al suo interno. La ripresa mantiene i
tagli e controlla la somma degli errori assoluti rispetto al budget
della componente sull'intero bordo anche per il solo volume. Se è
la primitiva interna a esaurire la risoluzione, sulle reti ammissibili
si può tentare la direzione opposta. Nessuna sostituzione del risultato
con una misura sulla mesh.

## Regressioni in memoria

Le nuove prove in `kernel/tests/test_mass.cpp` usano la seconda posa
ruotata, traslata e riletta. Coprono un rilievo di volume ±0,00005 mm³,
il piede su quarti di cilindro razionali e parallele, due attraversamenti
nella stessa campata parabolica con e senza curva parametrica, e le
undici componenti su una scatola con scarti agli estremi. Si controllano
anche la validità dei corpi e l'immutabilità della scatola.
Si provano anche nodi a distanza da 10⁻¹² a 10⁻¹⁵ in parametro e una
curva quadratica esterna al coperchio di 7,5 × 10⁻⁸ mm al massimo.
La seconda deve proiettarsi sul lato. Prima del vincolo faceva crescere
l'area di 5 × 10⁻⁸ mm².

Il filtro `forgekernel_tests Mass` esegue 19 prove, comprese le sei
nuove. Altre due sonde locali generano ciascuna 144 corpi in memoria
con controllo della posa riletta. Variando gradi, pesi e numero di
poli attorno alle soglie, gli scarti assoluti delle proprietà dal
cubo unitario restano sotto 4 × 10⁻¹¹ nelle rispettive unità.
Variando la separazione dei nodi da 10⁻⁷ a 10⁻¹⁵ il massimo su area
e volumi è 3,81 × 10⁻¹¹.

## Verifiche Linux e confronto con i documenti

La prova su copie di 23 PRT confronta gli SHA-256 e tutte le 382
lavorazioni con il rapporto di Svuota 3285. Nessun errore di massa.
Restano dieci errori di ricostruzione in Flacone3 e tre in prova con
loft, già presenti. I campi dell'audit diversi dal volume, compresi
identificativi e numero di facce, coincidono. Il rapporto non confronta
le B-rep punto per punto.

Su 249 misure, 26 differenze superano il criterio dell'audit
(tolleranza relativa 10⁻⁸, assoluta 10⁻⁶ mm³). Di queste, 25 superano
anche 10⁻⁷ in relativo. Si conserva il confronto con la base originale.
Le colonne dei due massimi possono riferirsi a lavorazioni diverse.

| PRT | Differenze | Massimo assoluto in mm³ | Massimo relativo |
|---|---:|---:|---:|
| AP0730 | 3 | 0,000550 | 4,35 × 10⁻⁶ |
| Applicatori Mary | 6 | 0,015104 | 8,72 × 10⁻⁵ |
| CT0578 | 2 | 0,004980 | 1,84 × 10⁻⁶ |
| FlaconeSephora | 3 | 0,064997 | 1,07 × 10⁻⁵ |
| L407-P3 | 5 | 0,004637 | 2,84 × 10⁻⁷ |
| Mouse | 4 | 0,032731 | 1,62 × 10⁻⁶ |
| flacone | 2 | 0,550825 | 2,60 × 10⁻⁵ |
| mouse2 | 1 | 0,003134 | 2,20 × 10⁻⁷ |

I 10.200 casi delle matrici di sformo e svuotamento conservano
le classificazioni e i volumi registrati. I 9.262 risultati misurabili
nelle due pose concordano con i riferimenti aggiornati entro
2,18 × 10⁻⁹ in relativo. Ripetendo le 382 righe e le 140 righe di
Svuota con le rispettive 369 e 141 geometrie, i massimi sono
6,21 × 10⁻¹⁰ e 2,30 × 10⁻¹⁰.

Nessuno stadio perso o modificato nelle 6.480 catene e nelle 72
di controllo. I 198 pezzi comuni concordano nelle due pose e i
1.176 casi sugli anelli concordano con il riferimento. Verificati
anche i 20 raggi da 2,21 a 2,40 mm a passo 0,01 su copia in memoria
del collettore, con 54 lavorazioni completate per ogni raggio.
A R2,3 il volume subito dopo Raccordo 39 è 1140329,949525 mm³.

### Stabilità dei volumi cambiati

Ripetendo il calcolo a 10⁻¹⁰ su nove risultati, compresa la massima
variazione assoluta di ogni PRT, lo scarto relativo massimo rispetto
a 10⁻⁸ è 3,05 × 10⁻¹¹. Gli indici partono da zero. Le nuove misure
riguardano AP0730 [0], Applicatori Mary [2, 4], CT0578 [38],
FlaconeSephora [8], L407-P3 [1], Mouse [17], flacone [21] e
mouse2 [38]. La ripetibilità a precisione più stretta verifica la
convergenza numerica. La successiva [verifica indipendente dei 26
volumi](verifica-volumi-26.md) confronta tutte le facce, distingue
le chiusure dei bordi tolleranti e corregge 11 scarti ancora oltre soglia.

Su mouse2 [38] è emerso un problema anche nella ripresa della
quadratura. Sulle facce 3 e 10, un contributo ormai indivisibile
superava da solo il budget della componente. L'errore dei pannelli
accettati è una somma di moduli e può solo aumentare. Dividerne altri
con un budget negativo portava a suddividere anche i contributi a
errore nullo, fino al limite di 65.536 intervalli. Ora il kernel
rileva subito il superamento e prova l'altra direzione di integrazione.
A 10⁻⁸ e 10⁻¹⁰ si ottengono rispettivamente 14253,216820852730
e 14253,216820847634 mm³.
A 10⁻¹², precisione predefinita dell'API del kernel, si ottengono
14253,216820849686 mm³ e 28570,256353457466 mm². Lo scarto relativo
in volume tra le tre misure rimane sotto 3,58 × 10⁻¹³.

La campagna sui 20 raggi precede il cambio di asse in caso di
esaurimento del budget. Dopo questa correzione sono stati ripetuti
i 10.200 casi, le altre matrici, l'audit dei 23 PRT e il confronto
delle 11 componenti di massa su 40 solidi di Fionda e del collettore.
I due file JSON dell'audit sono identici e le 440 componenti
coincidono alle dodici cifre decimali registrate.

Linux Release, 339 voci CTest passate in modalità fuori schermo,
compresa la suite kernel da 711 prove. Il test OpenGL saltato fuori
schermo è passato eseguendolo su Wayland. Mappa dell'architettura
verificata. Nessuna prova nativa macOS o Windows in questa campagna.

## Misure di tempo

Stesso protocollo della [prova precedente](raccordo-39.md#protocollo-delle-misure).
Due esecuzioni per documento e per versione, ordine invertito alla
seconda ripetizione, dopo le prove automatiche. Il confronto usa
la versione di partenza del calcolo delle masse e l'eseguibile di
misura collegato alla libreria finale. I secondi di caricamento
comprendono la prima costruzione. La ricostruzione esplicita viene
cronometrata separatamente. La colonna delle masse include tutti i
solidi intermedi, 38 per il collettore e 15 per Fionda, a 10⁻⁸.
L'ultima colonna riporta i secondi di CPU di questa sola fase,
sommati su tutti i thread. Tempi medi in secondi.

| Modello e versione | Caricamento | Ricostruzione | Masse | Totale | CPU masse |
|---|---:|---:|---:|---:|---:|
| Collettore R2,2 prima | 17,543 | 18,538 | 57,388 | 93,469 | 671,710 |
| Collettore R2,2 dopo | 13,935 | 14,132 | 20,161 | 48,228 | 214,650 |
| Fionda prima | 4,080 | 4,197 | 4,111 | 12,387 | 41,777 |
| Fionda dopo | 4,365 | 4,374 | 3,323 | 12,062 | 36,036 |

Sul collettore le sole masse richiedono il 64,9% di tempo in meno.
I due valori iniziali sono 57,04 e 57,74 s, i finali 19,73 e 20,59 s.
La prima ricostruzione di confronto ha richiesto 22,61 s contro
14,46 s alla seconda esecuzione. Il miglioramento della media di
ricostruzione va quindi interpretato con cautela.

Su Fionda il tempo delle masse cala del 19,2%. La ricostruzione
esplicita richiede in media 0,18 s in più e il totale cala di
0,33 s. Due misurazioni per versione non bastano per stabilire
una variazione affidabile del tempo di apertura.

In una precedente sessione di misura, prima della modifica al
budget su mouse2, le masse del collettore erano passate da 85,34
a 30,15 s. Su Fionda erano passate da 4,73 a 5,20 s. I tempi CPU
e reali della stessa versione oscillavano fra le sessioni. Per
questo il confronto in tabella usa solo la coppia di esecuzioni
per versione della campagna finale. Gli originali di entrambi
i PRT hanno conservato il loro SHA-256.

I log e le sonde locali sono in `forgecad-release/verifica-massa-29`.
Le misure finali sono in `tempi/finale`. I test in memoria sono
riproducibili con `forgecad-release/kernel/forgekernel_tests Mass`.

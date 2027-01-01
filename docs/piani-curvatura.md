# Regolarizzazione sui piani di sezione

## Uso in Match Surface e Poli NURBS

1. Seleziona le facce nella vista. Per un nuovo giunto di terzo ordine scegli **G3** in **Match Surface**. In **Poli NURBS** puoi regolarizzare anche una faccia già raccordata.
2. Nella scheda **Analisi**, scegli **Sezione X**, **Y**, **Z** o **Sezione obliqua**. Nel caso obliquo orienta la normale con azimut ed elevazione. Sposta il cursore oppure attiva **Quota fissa nel modello** e inserisci la coordinata in mm. Attendi il pettine.
3. Per confrontare le due forme sulla stessa scala, attiva prima **Confronta con questa sezione**. Premi **Usa questo piano per regolarizzare**. Si attivano anche la regolarizzazione e la guida per curvatura. Controlla il profilo precedente in verde e quello proposto in ciano.
4. Per aggiungere altri piani sblocca il confronto, scegli il nuovo taglio e ripeti. In **Parametri** modifica la quota, torna all’analisi con **Mostra** oppure premi **Rimuovi**. Fra due tagli paralleli attiva **Controlla la fascia fino al piano successivo** per [misurare anche le ondulazioni interne](fasce-oblique.md). Togliendo tutti i piani torni alla [guida automatica sulle sezioni normali](guida-curvatura.md). Verifica il limite di spostamento prima di confermare.

Il confronto visivo è temporaneo. La lavorazione conserva fino a sei piani in coordinate del modello. Anche se usi il cursore, viene salvata la coordinata effettiva del taglio. Dopo una variazione a monte il piano resta fermo. Lo schema 21 degli extra di superficie registra asse e quota e li distingue nella chiave di anteprima. Lo schema 22 aggiunge angoli e collegamento quando si utilizzano piani obliqui o fasce. Senza piani si conserva il formato precedente.

Il rapporto della lavorazione riguarda la faccia mobile e riporta per ogni piano l'energia di variazione della curvatura, il picco assoluto, gli estremi e i cambi di segno. Il pettine di Analisi comprende tutte le facce visibili alla densità indicata. Per questo i numeri possono differire. Se nessun passo soddisfa i controlli la regolarizzazione lascia invariata la forma. Un piano esterno, tangente, coincidente o non misurabile sulla faccia va corretto o rimosso. Con più facce selezionate in Poli, ogni piano deve tagliare ciascuna faccia da regolarizzare.

## Calcolo

- `fk_plane_fairing.cpp` isola la faccia rifilata dopo il Match o le modifiche esplicite dei poli. La interseca con i piani scelti e conserva le coordinate UV delle stazioni misurate. `fk_section_comb.cpp` condivide con Analisi il campionamento per lunghezza di corda, la curvatura ricavata dalla superficie e dall’inclinazione del piano, e l’identificazione di flessi ed estremi.
- In `fk_section_fairing.cpp` si considerano le finestre di poli liberi il cui supporto incontra le stazioni del taglio. La coordinata trasversale media di quelle stazioni guida l’interpolazione delle correzioni locali. Restano attive le verifiche di regolarità in U e V. Nodi, pesi, quattro file di bordo, poli manuali e supporti dei rifili restano protetti.
- Si provano tre ampiezze della correzione, intera, metà e un ottavo. Con più piani, se la media delle stazioni non produce un miglioramento accettabile, si provano le direzioni calcolate per ciascun piano anche a un quarto e un sedicesimo del passo. Tutti i tagli restano vincolanti a ogni tentativo. Si riuniscono le fasce ammissibili per ciascuna ampiezza e si ricalcola l’intersezione sulla superficie ottenuta. Il numero di tratti deve restare uguale. Per ciascun piano si somma sui tratti l'energia discreta ∑(Δκ)²/Δs in mm⁻³, senza collegare le estremità separate da un foro.
- A 100 e 200 intervalli per tratto non possono crescere energia, picco assoluto, numero di estremi o cambi di segno su nessun piano scelto. Fra le proposte valide vince la maggior somma delle riduzioni relative dell’energia a 200 intervalli, con miglioramento su almeno un piano. Si applicano ancora i controlli di orientamento, validità del corpo e continuità del Match.

Ai controlli campionati si aggiunge un [limite sul massimo tra stazioni](massimi-sezioni.md) per ciascun piano sulle campate mobili. Con le fasce si controllano anche il massimo e l’integrale numerico della variazione di curvatura sulla zona modificabile tra i piani. La modalità non certifica la Classe A e non trasforma in G3 un giunto inizialmente insufficiente. Per esempio il rifilo E1 di Offset 18 di Bottle è ancora limitato a G0.

## Prove su Hook e Bottle

Copie in memoria fino a **Loft 3**. Confronto della stessa faccia mobile dopo Match G3, prima e dopo l'intervento sui poli interni. I valori nella tabella si riferiscono a 200 intervalli per tratto.

| Misura | Hook, E3 F6 → F0 | Bottle, E1 F0 → F1 |
| --- | ---: | ---: |
| Piano in mm | X = −3,5022 | Z = 160 |
| Energia prima → dopo in mm⁻³ | 0,201134 → 0,185773 | 0,0000127215 → 0,0000103502 |
| Riduzione | 7,64% | 18,64% |
| Picco di \|κ\| in mm⁻¹ | 0,165058 → 0,161871 | 0,0354313 → 0,0354313 |
| Estremi | 6 → 6 | 5 → 5 |
| Cambi di segno | 2 → 0 | 0 → 0 |
| Poli mossi dalla regolarizzazione | 550 | 520 |
| Massimo spostamento aggiuntivo in mm | 0,00282312 | 0,0120619 |
| Stazioni sul giunto | 16.038 | 9.933 |

Una sonda indipendente ha confrontato il bordo del Match G3 iniziale con quello della superficie regolarizzata e con un ulteriore passaggio di Poli NURBS. In entrambi i modelli la differenza massima misurata per posizione e derivate parziali fino all'ordine tre è zero. Verificati anche i nodi, i pesi e le prime e ultime quattro file in entrambe le direzioni. Sul piano Z = 86 mm di Bottle la correzione è rimasta nulla.

### Più tagli e confronto in vista

Su Hook si possono scegliere insieme X = −3,5022 mm e Z = 31 mm. Le energie scendono rispettivamente del 7,64% e del 6,66% con 2.295 poli mossi. Sul giunto le derivate restano invariate. Su Bottle i tagli Z = 155 e 160 mm attraversano la stessa fascia. La proposta iniziale congiunta viene scartata. Sul taglio a 155 mm, la correzione scelta per il solo piano a 160 mm introduce due estremi aggiuntivi. La soluzione per il solo piano a 155 mm fa crescere il picco a 160 mm di circa 1,3 × 10⁻¹⁵ mm⁻¹ a 200 intervalli. Anche questo piccolissimo scarto numerico basta a respingerla.

Il secondo tentativo trova un passo più corto che soddisfa entrambi i tagli senza cambiare le soglie. Muove 520 poli di un massimo di 0,002465 mm e lascia invariate le derivate sul giunto.

| Piano di Bottle | Energia prima → dopo in mm⁻³ | Riduzione | Estremi | Cambi di segno |
| --- | ---: | ---: | ---: | ---: |
| Z = 155 mm | 0,00000969873 → 0,00000881376 | 9,12% | 5 → 5 | 0 → 0 |
| Z = 160 mm | 0,0000127215 → 0,0000121426 | 4,55% | 5 → 5 | 0 → 0 |

Linux Release, Qt fuori schermo. La prova del pannello seleziona entrambe le facce nel viewport, blocca il pettine, trasferisce il taglio alla lavorazione, controlla il profilo sovrapposto e riapre il PRT senza cache. Alla densità predefinita sull'intero modello si osservano questi valori.

| Piano | Tratti | Estremi | Cambi di segno | Picco prima → dopo in mm⁻¹ |
| --- | ---: | ---: | ---: | ---: |
| Hook X = −3,5022 mm | 12 | 19 → 19 | 4 → 2 | 0,161978 → 0,158272 su F6 |
| Bottle Z = 160 mm | 8 | 12 → 12 | 0 → 0 | 0,0379166 → 0,0379166 su F7 |

Su Bottle il picco globale è su un'altra faccia. La riduzione dell'energia su F0 non elimina gli estremi presenti. La verifica indipendente della variazione trasversale di curvatura sul giunto scelto riporta 7,73554 × 10⁻¹⁰ mm⁻² su E3 di Hook e 1,95129 × 10⁻⁷ mm⁻² su E1 di Bottle. Altri bordi del modello possono avere discontinuità.

Provati anche il salvataggio e la riapertura di **Poli NURBS** e otto variazioni a monte del Match. Sono passati i quattro cambi ammissibili delle influenze di Loft 3 di Hook e le quattro variazioni ±3% delle distanze dei piani 1 e 2 di Bottle. Due aumenti da 1 a 1,03 delle influenze di Hook sono fuori dominio e sono esclusi dal conteggio. Le prove non coprono il mouse fisico, altri sistemi operativi o lo scambio STEP.

## Controlli di regressione

Linux Release, applicazione e test della vista ricompilati. Superati 729 test del kernel su 729 e 54 CTest selezionati su 54. I test su superfici sintetiche verificano il G3 in entrambe le direzioni, il limite di spostamento, i poli manuali, due piani contemporanei, un foro con due tratti di sezione, tagli non validi e superfici già regolari. Il test di interazione blocca il confronto, trasferisce una sezione Y a quota 4,5 mm, cambia la quota e rimuove il piano. I test di persistenza verificano il passaggio fra gli schemi 19, 20 e 21 e il rifiuto di riferimenti malformati.

Nel primo controllo del pannello il confronto bloccato disabilitava il trasferimento. La traccia ora rimane disponibile finché il viewport non chiede un nuovo calcolo. Il primo eseguibile di prova della vista conteneva ancora una compilazione precedente del pannello. Il test è passato dopo la ricompilazione, senza modificarne le condizioni.

Il grafo architetturale aggiornato comprende 508 unità analizzate senza diagnostica. Controllati i collegamenti in ingresso e in uscita del calcolo dei pettini, delle proposte di regolarizzazione e dei pannelli.

### Ricostruzione dell'archivio PRT

Confronto con `54952eb` su copie temporanee, variando una distanza di estrusione alla volta del +3% e del −3% dove applicabile. Escluso il calcolo delle proprietà di massa. Una prima esecuzione e una compilazione si sono interrotte con codice 143, senza causa accertata. Una seconda esecuzione provvisoria è stata fermata al cambio del solutore. I risultati qui sotto provengono da una nuova esecuzione completa sulla build definitiva.

| Gruppo | PRT nominali senza errori | Lavorazioni | Variazioni senza errori |
| --- | ---: | ---: | ---: |
| Riferimento | 33/33 | 1.294 | 148/154 |
| PompaGhisa | 1/1 | 31 | 8/10 |
| Totale | 34/34 | 1.325 | 156/164 |

Gli SHA-256 degli originali coincidono. A quote nominali coincidono tutti i campi confrontati delle lavorazioni, compreso il numero di facce, esclusi i tempi. Nessuna variazione respinta. Restano le stesse otto variazioni in errore con le stesse 72 segnalazioni, comprese le dipendenze.

| Modello | Quote variate singolarmente | Primo errore |
| --- | --- | --- |
| Esercizio269 | Estrusioni 2 e 6 a +3% | Raccordo 18 |
| PompaGhisa | Estrusione 7 a ±3% | Estrusione 13 |
| Valvola_recuperata | Estrusione 1 a −3%, Estrusione 2 a +3% | Filettatura 3 |
| exhaustMainfold | Estrusione 3 a +3%, Estrusione 14 a −3% | Raccordo 45 |

Il controllo ha registrato 592 tempi di lavorazione oltre il +20%. Compilazione, analisi del codice e test erano in esecuzione in parallelo su questa macchina. La misura con carico variabile non permette di attribuire gli aumenti alla modifica. Rapporti e schermate sono in `forgecad-release/verifica-piani-01/` nella build locale. I CSV in `current/` distinguono lavorazioni, variazioni e tempi oltre la soglia.

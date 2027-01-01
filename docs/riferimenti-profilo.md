# Riferimenti dopo la modifica del profilo

Verifica Linux Release su copie. Il confronto parte da `e799702`. I test sintetici usano il profilo a L direttamente in memoria, senza PRT nel repository.

## 1. Spigolo scomparso

**Causa.** Dopo uno smusso o un raccordo 2D i due segmenti originali possono ancora esistere senza incontrarsi. In questo caso controllare la sola presenza dei due fianchi non basta. Il risolutore accettava l'indice riusato con tipo e contesto compatibili. In assenza di quel candidato poteva restituire un ID anche in caso di parità geometrica. Lo stesso algoritmo serve facce e vertici.

**Correzione.** Se il corpo ha una nomenclatura, un nome completo richiede conferma. Un riferimento ambiguo produce un ID invalido anche nella diagnostica. L'errore indica la lavorazione da correggere. I documenti senza nomi mantengono il percorso storico. Gli alias compatti mantengono la verifica sul nome o sulla cache di origine. Un falso digest non autorizza il recupero per indice. Non sono cambiate le tolleranze.

Per i vecchi nomi `iN:ruolo` e `fN:Fk` si risale alla lavorazione indicata attraverso la genealogia delle facce. Per i bordi occorrono gli appoggi, il tipo di curva, il contesto e la presa nel tratto. L'identità verificata si aggiorna dopo il successo. Le pareti interna ed esterna possono condividere il nome. Si confrontano i contorni orientati del gruppo completo. Per una presa storica da triangolazione fuori dalla superficie, la proiezione deve ricadere all'interno di una sola faccia omonima con contesto compatibile. Le parità restano irrisolte.

**Verifica.** Prima dell'intervento 11 raccordi passavano a un altro bordo per indice e uno per ambiguità. Lo smusso di (40, 0) trasferiva R1 a (0, 0). Dopo l'intervento i 12 casi segnalano la perdita. I test coprono anche un nome assente con indice valido su faccia e vertice, una presa nel vuoto tra due facce e la parità al vertice di una scatola.

## 2. Selezioni dopo copia, cucitura e ripetizione

**Causa.** Un solo vicino cambiato rendeva diverso l'alias `~` completo. Per alcune istanze solide la booleana conservava la provenienza delle facce ma non quella degli spigoli. Sul profilo di prova solo 18 dei 54 spigoli ricevevano l'alias.

**Correzione.** Si conserva il nome storico univoco. Per gli omonimi si memorizzano alias e nome storico nello stesso campo, separati da `:base=`, senza cambiare il formato PRT. Si cerca l'alias completo, poi la chiave di operazione, copia, operandi e nomi sorgente. Il nome storico può restringere questo insieme. Non può riaprire la ricerca su una copia diversa. La stessa estrazione della chiave funziona per gli alias già salvati senza suffisso. Restano disponibili i testimoni del gruppo di omonimi. Nelle unioni delle ripetizioni la provenienza mancante si completa soltanto per una curva riutilizzata da un solo spigolo degli operandi, con lo stesso intervallo. Una curva ricostruita o condivisa non dà questa prova.

| Selezioni nuove | Prove | Perse prima | Errate prima | Perse dopo | Errate dopo |
|---|---:|---:|---:|---:|---:|
| Estrusione | 108 | 0 | 6 | 6 | 0 |
| Copia facce | 108 | 30 | 0 | 6 | 0 |
| Cucitura | 108 | 30 | 0 | 6 | 0 |
| Ripetizione | 324 | 42 | 0 | 18 | 0 |

Sono persi solo i verticali dei sei angoli rimossi, uno per istanza. Con i nomi storici lo stesso confronto passa da 6 sostituzioni errate per ciascuna delle prime tre righe a zero. La ripetizione conserva le 18 perdite giustificate. Il test di repository rilegge le selezioni col codec PRT, verifica il punto medio originale sul bordo risultante e sopprime una copia. Le sonde indipendenti eseguono anche il raccordo dopo ogni modifica.

## Modelli reali e limiti

* **exhaustMainfold.** Nel secondo Raccordo 39 quattro prese ricadevano su bordi estranei a 11,37233 mm. I punti originali appartengono ancora a entrambi i supporti. Una faccia è stata rifilata da Raccordo 42. La sua transizione, generata sul bordo di due facce di Rivoluzione 31, è ancora adiacente alla faccia rifilata. Il nuovo bordo è l'unico fra quella transizione e la faccia di sweep che contiene la presa. Il controllo esclude il raccordo che consuma la stessa giunzione. Il modello arriva a Smusso 56.
* **Example1.** La presa di Filettatura 1 a z positivo, proiettata sul cilindro, cade nella faccia 27. Prima veniva scelta la 26 dal lato opposto. La ricostruzione completa riesce anche con il lato corretto.
* **Piastra.** Raccordo 6 da 0,3 mm consuma il bordo superiore `E(f1:cap.end|f3:side.C1.0)` richiesto da Raccordo 9. Il risultato contiene facce `f6:G(E(f1:cap.end|f3:side.C1.0))`. La vecchia scelta E62 sul fondo ha nome `E(f3:cap.end|f3:side.C1.0)`. La presa (59 / 28,5 / 14) dista 9,055385 mm dal punto (60 / 28,5 / 5) di quel cerchio. Il raccordo cambierebbe appoggio e manca la giunzione superiore. Occorre decidere quale bordo raccordare e modificare esplicitamente la selezione o la lavorazione a monte.

### Variazioni di Piastra

La sonda sulla versione precedente ha registrato il nome e la distanza del bordo effettivamente scelto. Queste variazioni, prima senza errori, ora segnalano Raccordo 9. La numerazione è quella del CSV indipendente.

| Righe | Scelta precedente | Distanza in mm |
|---|---|---:|
| 79, 83, 84, 87, 88, 90, 91, 93, 94 | E62 sul fondo | 9,055385 |
| 80 | E62 sul fondo | 8,012646 |
| 85 | E62 sul fondo | 8,360024 |
| 86 | E62 sul fondo | 10,099629 |
| 92 | E82 sul fondo | 9,055856 |
| 95 | E49 su un altro fianco, `f4:side.C2.0` | 9,055385 |

Da aperto, le righe 79, 80, 84, 85, 86, 87, 90, 93 e 94 producono un errore in Raccordo 9. Nelle righe 83 e 91 si modifica proprio Raccordo 9. `updateBody` rifiuta l'aggiornamento e conserva il modello precedente. La sola colonna degli errori del documento, pari a zero in queste due prove, non rileva il rifiuto.

## Verifica finale prima del push

Linux Release. Il test `forgecad_topology_selections_tests` comprende anche il vertice finale di un cilindro aperto dopo variazioni del 3%. I due estremi hanno lo stesso nome storico. La direzione del contorno, la faccia e gli spigoli entrante e uscente distinguono le incidenze. La corrispondenza deve essere univoca nel gruppo completo.

| Campagna | Base e799702 | Dopo la correzione |
|---|---:|---:|
| PRT nominali con errori, 36 più mouse2 | 0/37 | 1/37 |
| Variazioni indipendenti con errori dopo ricostruzione | 35/138 | 49/138 |
| Variazioni con errori da aperto | 5/51 | 14/51 |
| Modifiche respinte da aperto | 1/51 | 3/51 |
| Estrusioni a ±3% con errori | 10/180 | 14/180 |

* Tutti gli aumenti sono su Piastra. Sui 36 PRT della cartella principale passano 35 modelli. Anche mouse2 passa. Gli originali conservano le impronte iniziali. Nessuna modifica di esempio o di tolleranza.
* Estrusione 1 e 3 di Piastra, entrambe le direzioni, portavano al cerchio E62 del fondo a distanze comprese fra 8,608 e 9,503 mm. Sullo stesso contenuto dei PRT attuali il riferimento precedente ha 10 varianti in errore. Il precedente totale di 9 usava un'altra versione di Girante_Doppia. Il confronto a ±3% usa l'impronta `203a3d03…` per entrambi i programmi. La campagna indipendente usa la propria copia storica `a7d96764…`.
* Nel primo giro, il rifiuto delle ambiguità bloccava anche i vertici omonimi di ProvaTrapunta e FondoCoca e la faccia limite di Scatola. Dopo la verifica delle incidenze dei vertici e del contorno orientato delle facce, passano tutte le otto variazioni di questi tre file. Per una vecchia presa priva di testimone serve prima una ricostruzione che ne confermi l'identità. Una topologia cambiata senza una prova univoca può richiedere una nuova selezione.
* Le 189 esecuzioni dei due programmi concordano su numero e primo errore. Dove il numero di errori è rimasto invariato, la prima lavorazione in errore non cambia. Alcuni testi ora includono il nome della lavorazione. La verifica indipendente usa il CSV su 22 modelli, un campione non uniforme. Il controllo del repository si arresta sui nominali in errore. Per Piastra le 18 variazioni sono state quindi lette direttamente da `--audit-dimensions prova`, compresa la risposta di `updateBody`.
* Il 219 completa 41 lavorazioni, con 31, 62 e 66 facce dopo Raccordo 25, Svuota 1 e Raccordo 27. La controprova con i moduli `fk_blend` e `fk_blend_surface` di `47e7b15` riproduce 33, 66 e 67 facce e 13 errori. Schizzo 13 segnala E36 perso senza scegliere E28. Il controllo delle varianti non misura la massa. I conteggi non costituiscono una verifica visiva di tutte le geometrie.
* Build completa e CTest finale senza errori, 340 prove superate e una prova OpenGL saltata offscreen, poi superata su X11. Il test dei volumi raccordati, scaduto nel giro preliminare con più campagne concorrenti, è passato in 34,36 s isolato e in 100,69 s nella suite finale con limite invariato a 180 s. Mappa verificata.

I dati locali sono in `forgecad-release/riscontri-riferimenti-01/`. I confronti sono in `confronto.csv`, `prt.csv` ed `estrusioni.csv`. Le sonde esterne, i PRT e i loro dati rimangono fuori da Git.

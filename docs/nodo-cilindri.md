# Nodi di taglio e vertici coincidenti nelle booleane

## Riproduzione

Un cilindro verticale di raggio 10 mm e altezza 40 mm è attraversato da uno orizzontale di raggio 5 mm e altezza 40 mm. La distanza fra gli assi è 5 mm. Le superfici sono tangenti internamente in un solo punto. La curva di intersezione passa due volte per quel punto con direzioni diverse.

Il volume risultava corretto già prima della modifica. Il controllo approfondito `checkBody(body,{true,true,true})` rilevava però un incrocio fra due contorni della stessa faccia, anche disabilitando l'unificazione. Nella serie a cilindri incrociati il difetto riguardava 12 casi su 168, tutti e soli i casi di tangenza interna esatta fra raggi diversi.

## Due errori di topologia

1. Nel percorrere il contorno, `BooleanBuilder::buildSubFacesOnce` tagliava il ciclo alla seconda visita del punto comune. In unione e in intersezione si perdevano i due angoli che collegano i lobi. Ora il ciclo resta unico quando due archi chiusi, contigui sulla stessa curva, formano un nodo interno a quattro uscite distinte. Restano esclusi gli archi ripercorsi al contrario e le direzioni tangenti.
2. Durante l'assemblaggio, `splitVertices` raggruppava gli angoli per coppia vertice e spigolo. Su uno spigolo chiuso questo confondeva l'inizio con la fine. La nuova chiave è la coppia spigolo ed estremo. In ciascuna sottrazione i due settori locali separati conservano due vertici distinti nella stessa posizione. In unione e intersezione resta un solo vertice.

Entrambe le modifiche sono in `kernel/fk_boolean.cpp`. Le curve geometriche, la tolleranza della booleana e i controlli di validità restano invariati. Il riconoscimento del doppio lobo si limita al ciclo di due tratti sullo stesso supporto di curva. Nodi multipli, lobi frammentati e oscillazioni al limite della risoluzione richiedono prove distinte.

## Scambio STEP

La scrittura conserva due vertici topologici. Alla rilettura di una sottrazione, per una spline chiusa non periodica, le due proiezioni potevano dare lo stesso parametro. Il lettore scartava il corpo per «edge di lunghezza nulla». `assembleBody` in `kernel/fk_exchange.cpp` considera l'intero dominio solo per una B-spline finita senza intervallo esplicito, con proiezioni uguali, vertici esattamente coincidenti, entrambi gli estremi sul punto entro la risoluzione lineare e punto medio fuori da essa. Il controllo esclude una curva collassata. I vertici non vengono saldati. Per la sottrazione inversa STEP restituisce i due solidi separatamente.

## Verifiche

`kernel/tests/test_boolean_seams.cpp` copre le tre operazioni in entrambi gli ordini, assi ortogonali e inclinati, con e senza unificazione. Controlla topologia, numero di vertici al nodo, serializzazione binaria, volume, triangolazione e ritorno STEP delle sottrazioni.

Per gli assi ortogonali il volume comune si ottiene integrando da 0 a 10 il prodotto delle corde dei cilindri, pari a `4 (10−y) √(y (10+y))`. Il risultato è circa 1.270,66448 mm³. Inclinando il secondo asse di 0,48 radianti rispetto alla posizione iniziale, il volume si divide per il coseno dell'angolo finché le basi non intervengono nella zona comune. La verifica aggiuntiva usa anche la quadratura numerica per gli assi spostati.

### Risultati Linux, 1 gennaio 2027

- Cilindri incrociati, 168/168 dopo la correzione, 156/168 prima. Tangenze esatte in entrambi gli ordini e in pose diverse, 48/48. Prove aggiuntive con assi inclinati e scostamenti ±0,001 mm, riapertura binaria e triangolazione, 144/144. Ritorno STEP, 24/24. Le serie includono casi in comune.
- Cilindri paralleli e cilindro contro parallelepipedo, 864/864 prima e dopo con controllo dei contorni e del volume, per sovrapposizioni fino a 0,00002 mm.
- Applicazione Release ricompilata. 739/739 prove del kernel, 57/57 CTest selezionati. Mappa rigenerata e verificata, 511 unità senza diagnostiche.
- Confronto con b0c8894. 35/35 PRT nominali, zero errori su 1.366 lavorazioni. Variando una distanza di estrusione alla volta di ±3% restano 148/154 prove riuscite sui 33 PRT, 8/10 per PompaGhisa e 9/10 per mouse2. Stessi errori, nessuna variazione degli originali. I volumi sono stati controllati sulle prove geometriche specifiche. Il controllo dei PRT esclude la misura delle masse.
- Rapporti e programmi locali in `forgecad-release/verifica-nodo-01/`. I confronti temporali per lavorazione includono segnalazioni oltre il 20%. Il carico concorrente è variabile e non consente di attribuire i tempi alla singola modifica.

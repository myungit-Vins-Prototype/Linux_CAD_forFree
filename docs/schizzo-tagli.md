# Taglia, Spezza e riferimenti sovrapposti nello schizzo

## Come usarli

Dopo un taglio si modifica la quota esistente. Per esempio, con un cerchio Ø80
centrato nell'origine e due rette fisse a x = ±10 mm, togliendo i due archi
centrali si ottengono due archi completamente vincolati. Cambiando la quota in
Ø100, entrambi passano a R50. Con Spezza, il punto di separazione può ancora
scorrere sul supporto se nessun altro vincolo ne fissa la posizione.

Con il destro senza trascinare si possono distinguere centri, estremi, punti,
origine e curve sovrapposti. Il passaggio sulla voce evidenzia in vista il
bersaglio. Un clic sceglie, Ctrl aggiunge. La scelta è disponibile anche per
Vincoli e Quota. Con un solo bersaglio si omette la lista. Restano disponibili
i comandi contestuali di spline, NURBS e divisioni. Il destro trascinato ruota.

Per agire su un pezzo quando ce ne sono diversi sotto il puntatore, sceglierlo
prima nella lista e riaprire il menu. In modalità selezione si può usare
**Scollega dall'originale**. Le proprietà comuni passano al gruppo superstite.
Restano gli eventuali vincoli espliciti sui punti del pezzo staccato. Annulla e
Ripeti comprendono il cambio di gruppo.

Su uno schizzo precedente usare **Ricollega archi** o **Ricollega segmenti**.
La finestra mostra gli scarti e consente di scegliere i pezzi prima della
conferma. Per gli archi si valutano distanza fra i centri e differenza dei raggi.
Per i segmenti si misurano le distanze dei quattro estremi dalla retta opposta e
l'angolo fra le direzioni, ammettendo anche versi opposti. Ho scelto una soglia
di proposta di 0,0001 mm e, per la direzione, lo stesso scarto trasversale
su 1 mm. Vale solo per l'elenco. Il risolutore conserva la precisione ordinaria.
Un gruppo già esistente va confermato per intero. Se risultassero due quote di
raggio o diametro si chiede di conservarne una prima di procedere.

## Regola geometrica e persistenza

- Un gruppo di n archi usa n−1 coppie di relazioni Concentrico e Uguale.
  Un gruppo di n segmenti usa n−1 Collineare. I tagli successivi estendono lo
  stesso gruppo. Il risolutore genera queste relazioni anche per rango e
  trascinamento. Non si copiano le quote né Orizzontale o Verticale.
- Cancellando il portatore, il primo superstite riceve le proprietà del
  supporto, fra cui centro, raggio, diametro, tangenze e orientamento della
  retta. Il verso è considerato nel trasferimento dell'angolo. Un estremo
  rimosso o una lunghezza dell'intero segmento non descrivono il nuovo pezzo.
  La barra di stato segnala i vincoli rimossi e il valore delle quote perse.
- Un arco di ellisse diventa una NURBS razionale esatta. Spline e NURBS
  conservano la restrizione della curva al momento del taglio. Restano i
  riferimenti rimappabili a punti conservati, come estremi o poli invariati,
  e le coincidenze applicabili. Le parti non condividono una successiva
  modifica di assi, centro dell'ellisse o poli interni. Il comando Ricollega
  opera solo su archi circolari e segmenti.
- Il formato PRT 111 registra i gruppi e, separatamente, gli identificativi
  dei lati suddivisi. I file precedenti si aprono senza dedurre legami dalla
  posizione. Per creare legami su vecchi pezzi occorre confermare la proposta.
- Estrusione e Rivoluzione conservano la discendenza anche dopo Scollega e
  rinumerazione. Fra i discendenti dichiarati deve esistere un unico lato che
  contiene il punto salvato. Una giunzione ambigua, un tratto asportato o un
  vertice artificiale di cucitura con incidenza cambiata possono richiedere
  una nuova selezione. Non si sceglie il vicino più prossimo. Non è stata
  dimostrata la copertura di ogni altra funzione o di nomi storici opachi.

## Verifiche Linux del 29 dicembre 2026

Il riproduttore originario dava 0 → 0 → 2 gradi di libertà e raggi 50 e 40 mm.
Ora dà 0 → 0 → 0 e due raggi di 50 mm. La prova dell'angolo passa da 30° a
40° su entrambi i pezzi.

- [Prove sui pezzi](../tests/test_sketch_pieces.h) per Taglia e Spezza su
  2, 3 e 4 archi e su 2 e 3 segmenti, cancellazioni a turno, centro trascinato,
  quota, tangenza, scollegamento, riconnessione e rilettura in memoria.
- [Prove sui riferimenti](../tests/test_sketch_support_refs.h) con lati
  rettilinei e circolari, rimozione, seconda divisione e rivoluzione.
- [Prove sul menu](../tests/test_sketch_overlap_menu.h) insieme alle 28 prove
  precedenti di annullamento. I due gruppi di esecuzione sono
  `forgecad_view_tests --sketch-editing` e `forgecad_view_tests --sketch-menu-cancel`.
- Prova aggiuntiva in un'istanza visibile dell'applicazione su Wayland e OpenGL
  con eventi Qt simulati. Dieci aperture del menu con passaggio e clic,
  Ctrl, Vincoli, Quota, conferma, Scollega, Annulla e Ripeti su una copia di
  Esercizio269 e una seconda scheda in memoria con estremi coincidenti, punto
  all'origine e segmento incrociato. L'originale non è stato modificato.
  Sui tre archi di Schizzo 4 gli scarti massimi iniziali misurati erano
  0,00005048 mm sul centro e 0,00003388 mm sul raggio. Dopo la conferma,
  un solo Ø80 e tre R40. Rilettura del documento v110 e del gruppo salvato
  in memoria in v111. Nessuna prova fisica col mouse, su macOS o Windows.

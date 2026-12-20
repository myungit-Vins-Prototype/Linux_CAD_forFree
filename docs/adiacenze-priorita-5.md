# ForgeCAD · Priorità 5 · Adiacenze vertice–spigoli

20 dicembre 2026 · Linux · Release · Base locale `main` a partire da `5fba53e` con le priorità 1–4 già applicate.

Il kernel ora sceglie fra scansione diretta, riuso di una risposta piccola e indice compresso durante le operazioni di raccordo. Sulla girante le visite agli spigoli diminuiscono del 95,9%. La ricostruzione completa comprende anche il lavoro geometrico, di gran lunga prevalente. Sui due documenti le differenze nei tempi complessivi, nei tempi dei raccordi e nel picco RSS restano entro la variabilità delle prove.

## Come cambia il kernel

Lo studio nello ZIP, `ForgeCAD_studio_rappresentazioni_adattive.md`, suggerisce di scegliere la rappresentazione in funzione dell’uso osservato e della memoria. I valori numerici seguenti sono scelte locali per questa prova. Il formato del documento, gli ID, le tolleranze e la geometria esatta rimangono invariati.

- `kernel/fk_vertex_edges.h` e `.cpp` introducono `detail::VertexEdges`. A ogni richiesta si visitano direttamente gli spigoli vivi finché conviene. Fino a quattro ID stanno nel risultato stesso. Risposte più grandi usano un vettore. L’ultima risposta piccola è riutilizzabile senza nuova scansione.
- La quarta scansione completa rileva il numero di incidenze e il massimo ID di vertice toccato. Alla successiva richiesta non riusabile il kernel può preparare un indice CSR con i limiti di ogni riga e gli ID degli spigoli in ordine originale. Gli spigoli chiusi figurano una volta sola. Ogni preparazione richiede due visite complete, una per i conteggi e una per il riempimento.
- La preparazione richiede almeno 64 incidenze e al massimo due posizioni di vertice per incidenza. Il fabbisogno dei due vettori deve rientrare in 4 MiB per oggetto. Con ID troppo dispersi, spazio insufficiente o allocazione dell’indice fallita si prosegue per scansione. Il tetto riguarda l’indice facoltativo. Restano separati il contesto da 152 byte in questa build, gli eventuali risultati diretti ad alto grado, l’allocatore e gli altri contesti attivi.
- `kernel/fk_blend.cpp` usa le adiacenze nella propagazione tangente. In `kernel/fk_blend_surface.cpp` le usano catene, giunti, estremità, cuciture e genealogia. Il controllo dei cicli di cucitura termina al primo spigolo già presente, evitando un conteggio preliminare. L’indice vive sullo stack del chiamante con i suoi vettori dinamici. Ogni contesto legge un solo corpo immutato. Le due direzioni di ogni spigolo prima dei tagli sono esaminate localmente. Il corpo dopo i tagli e il risultato ricostruito usano contesti distinti. I worker concorrenti non modificano un indice condiviso.
- Aggiornati `kernel/CMakeLists.txt`, `kernel/tests/test_adaptive_faces.cpp` e `tools/generate_architecture.py`. Le sonde per il profilo restano fuori dal programma.

## Quanto lavoro viene evitato

Le due versioni interrogano esattamente le stesse sequenze di vertici per fase, anche nell’ordine. Le visite comprendono la costruzione degli indici. I tempi in millisecondi sono la somma delle mediane di nove repliche per fase sugli stessi corpi, con verifica ordinata delle risposte. La replica di riferimento materializza il vettore della vecchia ricerca. Nella propagazione originaria il filtro era in linea, quindi questi tempi isolano il costo della ricerca e sono indicativi. L’ultima colonna è il massimo di un singolo indice.

| Documento | Fasi | Richieste | Visite prima → dopo | Riduzione | Ricerca in ms | Byte massimi |
|---|---:|---:|---:|---:|---:|---:|
| Piastra | 8 | 416 | 35.648 → 3.552 | −90,0% | 0,306 → 0,038 | 1.604 |
| girante | 33 | 4.246 | 666.407 → 27.396 | −95,9% | 5,109 → 0,267 | 3.540 |

Nella fase più ripetitiva della girante si interrogano 24 vertici 760 volte su 234 spigoli. Le visite della ricerca scendono da 177.840 a 1.404. Il conteggio esclude le operazioni geometriche, la verifica delle firme e il conteggio preliminare eliminato nelle cuciture.

## Ricostruzione dei documenti

Dodici coppie per documento, ordine alternato. Ogni processo esegue il runner Release ordinario con ricostruzione forzata e profilo, in ambiente temporaneo Qt offscreen. I tempi sono mediane in millisecondi. L’apertura viene rilevata dal runner. I raccordi sono la somma dei tempi delle relative lavorazioni per esecuzione. Il picco RSS in MiB di `/usr/bin/time` comprende anche mesh e verifiche delle firme. Corpi, firme, lavorazioni e triangoli coincidono con il riferimento nelle 48 aperture.

| Documento | Raccordi in ms | Apertura in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra.prt | 124,50 → 123,00 | 183,26 → 182,21 | 105,20 → 104,22 |
| girante.prt | 2207,50 → 2203,00 | 2875,72 → 2886,60 | 267,47 → 267,65 |

Intervalli indicativi al 95% della differenza fra mediane, dopo meno prima, con 20.000 ricampionamenti delle coppie. Se l’intervallo comprende zero, il campione non distingue il cambiamento dalla variabilità.

| Documento | Apertura in ms | Raccordi in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra | [-3,89 … 5,13] | [-4,00 … 5,00] | [-3,47 … 1,69] |
| girante | [-27,94 … 104,38] | [-25,50 … 33,50] | [-4,55 … 8,06] |

## Memoria dopo la mesh

Sei ulteriori coppie per documento con gli stessi oggetti applicativi strumentati e la libreria kernel di ciascuna versione. Mediane in MiB. `mallinfo2().uordblks` misura la memoria che glibc contabilizza come occupata, incluse eventuali cache di thread. `fordblks` è lo spazio libero nelle arene. La colonna RSS viene da `/proc/self/status` allo stesso istante. Nessuna chiamata a `malloc_trim`. Le prove di memoria si sono sovrapposte alle regressioni e sono escluse dal confronto dei tempi.

| Documento | Occupata | Libera nelle arene | RSS |
|---|---:|---:|---:|
| Piastra.prt | 23,001 → 23,000 | 33,85 → 34,42 | 93,32 → 94,63 |
| girante.prt | 78,413 → 78,420 | 130,87 → 132,85 | 242,11 → 242,58 |

La memoria occupata varia di meno di 0,01 MiB sulle due mediane. Le arene libere e le pagine residenti hanno una variabilità maggiore. Rimane da misurare il comportamento in sessioni lunghe con più documenti e anteprime.

## Quando conviene costruire l’indice

Prismi con griglia di fori passanti, richieste distribuite ciclicamente sui vertici, nove repliche alternate per combinazione. Tempi in microsecondi per sequenza, inclusi costruzione e rilascio del contesto, esclusa la generazione del corpo. L’ultima colonna è il tempo precedente diviso per quello attuale. Valori sotto uno indicano un rallentamento.

| Spigoli | Richieste | Byte indice | Prima | Dopo | Rapporto |
|---:|---:|---:|---:|---:|---:|
| 12 | 1 | 0 | 0,11 | 0,12 | 0,92× |
| 12 | 8 | 0 | 1,00 | 1,01 | 0,99× |
| 60 | 2 | 0 | 0,98 | 1,10 | 0,90× |
| 60 | 5 | 644 | 2,42 | 3,25 | 0,74× |
| 60 | 6 | 644 | 2,89 | 3,28 | 0,88× |
| 60 | 8 | 644 | 3,86 | 3,28 | 1,18× |
| 60 | 128 | 644 | 61,71 | 3,92 | 15,72× |
| 780 | 2 | 0 | 11,44 | 12,75 | 0,90× |
| 780 | 5 | 8.324 | 32,19 | 38,68 | 0,83× |
| 780 | 6 | 8.324 | 34,26 | 39,22 | 0,87× |
| 780 | 8 | 8.324 | 46,74 | 39,28 | 1,19× |
| 780 | 128 | 8.324 | 740,94 | 39,93 | 18,56× |
| 12.300 | 2 | 0 | 180,69 | 193,77 | 0,93× |
| 12.300 | 5 | 131.204 | 469,67 | 621,65 | 0,76× |
| 12.300 | 6 | 131.204 | 563,59 | 628,61 | 0,90× |
| 12.300 | 8 | 131.204 | 766,55 | 634,02 | 1,21× |
| 12.300 | 128 | 131.204 | 11998,77 | 619,99 | 19,35× |

Con cinque e sei richieste distinte il costo iniziale supera il risparmio sui tre prismi indicizzati. Con otto richieste il vantaggio si vede su tutti e tre. Sui corpi da 12 e 24 spigoli il kernel mantiene la scansione, con un piccolo costo aggiuntivo in diversi casi. La scelta online non conosce in anticipo la lunghezza della sequenza. Quattro scansioni di attesa evitano di costruire una tabella nelle ricerche più brevi. L’ultima risposta piccola può bastare da sola per richieste ripetute dello stesso vertice.

## Verifiche

- Ricompilati ForgeCAD, runner e anteprima ribbon. CTest in due gruppi disgiunti sulla stessa libreria. La suite generale supera 615 prove interne. Dei restanti 277 test, 276 superano l’esecuzione offscreen e il test grafico saltato in offscreen supera la prova su Wayland. In totale 278 test distinti verificati. Le impronte dei tre documenti esterni controllati restano identiche.
- 17 prove adattive superate in 32 ripetizioni. 42 prove mirate con AddressSanitizer e UndefinedBehaviorSanitizer sulle unità interessate, ripetute con verifica delle perdite. Confrontati 36 corpi B-rep e relative genealogie prima e dopo, con contenuto identico byte per byte.
- Prove supplementari fuori dal prodotto su 250 alberi topologici, 150.000 confronti con scansione e tre budget. Iniettato un errore di allocazione in ciascuno dei due vettori dell’indice. Su una stella con 349.524 spigoli l’indice usa 4.194.296 byte. Con uno spigolo in più richiederebbe 4.194.308 byte e rimane disattivato. Verificata anche una lamina con quattro spigoli di bordo.
- Mappa rigenerata e verificata su 468 unità di compilazione, 958 file e 14.266 relazioni, senza errori diagnostici. Controllati i collegamenti tra i chiamanti e il modulo, gli include e le dipendenze topologiche. Le patch sono state applicate e rimosse su una copia di prova.

Il prossimo punto dell’indice è la gestione globale delle cache facoltative. Il tetto locale introdotto qui non coordina i consumi simultanei di altri indici, classificatori, mesh o anteprime.

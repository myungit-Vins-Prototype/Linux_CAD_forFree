# Parti compatte e immagini HDRI

Intervento del 22 dicembre 2026 su ForgeCAD Linux. Attivando **Opzioni → Salva nel documento i corpi calcolati**, al successivo salvataggio di una parte si ottiene la cache compatta. L'opzione è attiva per impostazione iniziale. Disattivandola si conserva la sola definizione, con ricostruzione all'apertura. I documenti esistenti si aggiornano quando vengono salvati. Una versione precedente di ForgeCAD può rifiutare i nuovi file in formato 101.

## Che cosa cambia

| Operazione | Dati utilizzati |
| --- | --- |
| Apertura con cache valida | B-Rep esatte dei risultati, anche nascosti manualmente, e mesh disponibili dei corpi visibili. Le curve e i piani procedurali visibili vengono preparati con le dipendenze necessarie. |
| Rotazione e zoom | Mesh residenti. Il cambio di qualità può richiedere una nuova tassellazione. |
| Selezione e misura | Indici di selezione e geometria esatta in doppia precisione. |
| Nuova operazione | Risultato già residente e riferimenti richiesti. |
| Modifica | Recupero a ritroso degli operandi mancanti, quindi aggiornamento in ordine di storia del ramo interessato. |
| Rollback | Si riutilizza lo stadio in memoria o si recuperano le dipendenze fino al risultato richiesto. Il ritorno in fondo riusa il risultato salvato se ancora valido. |

La parte conserva parametri, schizzi, vincoli e sorgenti importate. Gli utensili consumati da altre operazioni sono intermedi. I prototipi condivisi delle istanze, le basi di passaggio degli stadi soppressi e gli operandi privi di una genealogia autosufficiente possono richiedere geometria aggiuntiva. Gli assiemi mantengono la propria strategia di salvataggio.

In **Rendering → Sfondo e HDRI** la casella **Incorpora HDRI nel documento** è deselezionata per un nuovo ambiente. Un ambiente incorporato rimane tale fino a una modifica esplicita. Confermando il passaggio a un collegamento, se manca il percorso originale, si sceglie dove esportare i byte senza ricodificarli. Annullando il pannello non viene scritto alcun file. Il percorso assoluto resta invariato con Salva con nome. Se l'immagine viene spostata, la parte si apre comunque e si può usare **Carica…** per ripristinare il collegamento. Per trasmettere una parte autosufficiente conviene incorporare l'ambiente. Il risparmio riguarda il documento, l'immagine esterna occupa ancora spazio su disco.

## Formato e recupero

- In `cad_document_io.cpp` la definizione FCAD/FASM 101 conserva il collegamento nel blocco RND5. I byte di un ambiente collegato, anche quando sono in memoria, vengono esclusi da RND1. Il lettore della definizione non apre percorsi esterni. Il pannello e l'avvio del rendering richiedono l'immagine al viewport, con limite di 64 MiB e validazione del contenuto. Gli sfondi fotografici restano incorporati.
- La cache 26 distingue gli stadi recuperabili (record 3) da una cache mancante o obsoleta. La lettura verifica l'impronta della definizione, gli identificatori, i limiti e la coerenza con le dipendenze. Si recupera dalla definizione se la cache è danneggiata, incompatibile o supera il limite di lettura. La verifica preliminare della sola definizione interrompe la lettura senza acquisire l’intera cache.
- Lo schema 4 di genealogia conserva le dimensioni delle tabelle degli operandi, le origini dichiarate e inferite e i nomi già risolti di facce, spigoli e vertici. `cad_element_names.cpp` li registra anche senza le geometrie intermedie. `cad_datum.cpp` recupera gli appoggi su porzioni omonime di un piano traslato solo quando il piano orientato è unico e la proiezione individua una sola faccia.
- Sui B-Rep di almeno 4 MiB la cache compatta può raggruppare i byte delle coordinate prima di Zstandard (record 4). Si provano quattro blocchi e si applica il riordino solo se il campione si riduce di oltre il 10%. La trasformazione è reversibile. `kernel/fk_body_io.cpp` conserva i bit degli assi già ortonormali di rette e coniche dopo la validazione del costruttore.
- `forgeCad2026_viewport_document.cpp` distingue la geometria valida differita da quella da rigenerare dopo un cambiamento. La normalizzazione della storia, la scelta dei corpi candidati, l'apertura delle tavole e la validazione delle revisioni tengono conto di questa distinzione. Un semplice risalvataggio lascia gli stadi differiti.

## Misure sulla workstation Linux

Xeon W-10885M, build Release, CPU, Qt offscreen, qualità 1, senza ricostruzione forzata. Ogni colonna procede dal riferimento alla variante compatta. Le dimensioni sono in MB decimali. I tempi sono mediane di sette prove in millisecondi.

| Parte | MB | Riduzione | B-Rep lette | Lettura | Apertura | Codifica |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Piastra | 2,69 → 1,38 | 48,48% | 7 → 1 | 27,13 → 23,18 | 28,79 → 24,20 | 77,55 → 62,31 |
| Bullone | 4,90 → 3,81 | 22,27% | 4 → 1 | 56,68 → 57,24 | 57,26 → 57,89 | 85,18 → 103,38 |
| Bocchello | 12,64 → 7,21 | 43,00% | 18 → 1 | 319,40 → 265,58 | 1115,54 → 266,95 | 473,62 → 199,28 |
| Cesto | 11,88 → 9,86 | 17,03% | 12 → 1 | 426,93 → 410,81 | 670,20 → 413,40 | 592,41 → 405,93 |
| Hook | 60,94 → 44,36 | 27,20% | 12 → 2 | 436,52 → 186,69 | 3985,15 → 188,32 | 1772,00 → 959,23 |

- Per l'apertura sono stati alternati gli originali e i nuovi documenti in RAM, in processi separati dello stesso runner. L'apertura comprende la lettura e il caricamento nel viewport. Sono esclusi avvio del processo, accesso al disco fisico e primo fotogramma. Su Hook e Bocchello le cache precedenti richiedevano anche di completare parte della storia. Il vantaggio dipende dallo stato del file di partenza.
- Per isolare la codifica è stata usata una sonda temporanea con le stesse sorgenti e lo stesso modello già valutato. Si è alternata la cache di tutti gli stadi con quella compatta, scartando una prima prova per modalità. I tempi includono la compressione ed escludono la scrittura fisica. Il riferimento simula la politica precedente sulla stessa geometria. Le dimensioni in tabella restano quelle dei file originali e di quelli risalvati. Su Bullone si guadagna spazio a costo di circa 18 ms di codifica. La differenza nell'apertura è inferiore a 1 ms.
- Le firme delle mesh visibili e dei corpi visualizzati coincidono. In due cicli di salvataggio e rilettura per parte sono stati confrontati anche B-Rep residenti, nomi, alias e visibilità. Hook conserva due risultati, uno nascosto. Il valore di 5,52 MB della simulazione precedente perdeva quest'ultimo.
- Per ripetere una prova usare `forgecad-release/forgecad_view_tests --document-mesh-benchmark <copia.prt>`. L'opzione `--roundtrip` verifica il risalvataggio in un file temporaneo. In un processo separato con un contesto grafico valido, `--usable` misura anche il fotogramma e la prima selezione esatta.

### Primo fotogramma e prima selezione esatta

Mediane in millisecondi dall'inizio della lettura su copie in RAM. Sette aperture per variante su Wayland virtuale con OpenGL software e viewport di 1000 × 800 pixel. Le selezioni hanno individuato lo stesso corpo allo stesso pixel in tutte le prove.

| Parte | Primo fotogramma | Prima selezione esatta |
| --- | ---: | ---: |
| Piastra | 95,62 → 91,10 | 96,34 → 92,51 |
| Bullone | 127,34 → 128,37 | 143,35 → 142,19 |

## Effetto del collegamento HDRI

Su `exhaustMainfold.prt`, già senza cache geometrica, si passa da 16.401.251 a 10.432 byte con un percorso di prova. Il file EXR esterno originale occupa 17.346.475 byte. La lunghezza effettiva del percorso può cambiare il totale di qualche byte.

Su altre sei parti sono state codificate entrambe le modalità con la stessa geometria compatta. Dopo la rilettura della versione collegata sono stati verificati il percorso, l'assenza di byte nell'ambiente del documento e la coincidenza binaria delle B-Rep residenti. Il caricamento effettivo dell'immagine è stato provato separatamente con l'EXR 4K e con un HDR di prova.

| Parte | Originale in MB | Compatta e incorporata in MB | Compatta e collegata in MB |
| --- | ---: | ---: | ---: |
| Bicchiere | 16,907 | 16,506 | 0,117 |
| Flower | 19,608 | 19,600 | 0,171 |
| Part23 | 32,231 | 22,180 | 5,792 |
| ProvaTrapunta | 23,703 | 21,749 | 2,317 |
| Ciotola | 42,928 | 36,297 | 19,902 |
| ComplexSurfaceLofting | 76,301 | 70,760 | 51,326 |

## Verifiche e limiti

Compilati in Release `forgecad` e `forgecad_view_tests`. Superati 58 CTest selezionati su cache, lettura, precisione, storia, soppressione, ripetizioni, riferimenti, assiemi, tavole e revisioni. Pannello nativo provato su Wayland virtuale con bgfx Vulkan. La prova dei materiali copre anche il collegamento mancante, il salvataggio con nome in un'altra cartella, il ripristino dell'immagine, Annulla e Ripeti. Mappa rigenerata e verificata su 974 file e 14.472 relazioni.

- In una catena di 20 stadi con un secondo corpo nascosto, 19 stadi restano differiti dopo apertura, misura, risalvataggio e nuova operazione sul risultato. Il rollback a 5 recupera i primi cinque e il secondo rollback riusa lo stesso corpo. Una modifica a monte conserva il ramo indipendente. Una cache danneggiata recupera il volume dalla definizione.
- Su Piastra sono stati provati i sei rollback e una variazione di 0,1 mm sulla prima estrusione, anche modificando direttamente dopo l'apertura. I tre schizzi e le sette lavorazioni restano senza errori, incluso l'appoggio di Schizzo 3. Su Cesto mostrare la curva estratta nascosta recupera le dipendenze senza sostituire il risultato finale. Verificati anche Annulla e Ripeti.
- Una copia consumata di una ripetizione può richiedere la tabella delle copie anche se la madre è ancora residente. Il recupero ricostruisce la tabella e mantiene la B-Rep originale della madre. Le prove delle vecchie cache usano record completi compatibili con il formato simulato.
- Le misure sui cinque modelli precedono l'ultima correzione del rollback delle copie. I test grafici e i 58 CTest si riferiscono alla build finale. La ricognizione iniziale di 30 file non costituisce una convalida dell'intero archivio. Onion2 e KnifeHandle hanno superato il limite esplorativo di 55 secondi per l'intero ciclo e sono esclusi dalle misure. Una piccola parte con pochi intermedi può anche crescere di qualche centinaio di byte per i riferimenti. Nessun esempio originale è stato riscritto.

## Confronto con SolidCraft

Confronto dei sorgenti al commit [b032f63](https://github.com/tangency-labs/solidcraft/commit/b032f63bd3680039de31c9007abf45d7b62f460d), senza tempi comparati fra applicazioni. Mancano modelli parametrici equivalenti nei due formati.

| Aspetto | SolidCraft | ForgeCAD |
| --- | --- | --- |
| Salvataggio | Contenitore ZIP `.sc` con definizione JSON, dati condivisi e cache del modello corrente. Di norma memorizza lo stato dopo ogni lavorazione, condividendo corpi, nomi e schizzi invariati. | Definizione compressa separata dalla cache dei risultati, con i riferimenti necessari per recuperarne la storia. |
| Visualizzazione | Il salvataggio desktop richiede anche un'anteprima se le mesh sono già pronte e rientrano nei limiti. L'anteprima è separata dai dati misurabili. | Le mesh visibili nella cache si usano direttamente nel viewport con la geometria esatta. |
| Apertura | Riusa gli stati validi quando chiave e impronte coincidono. Se supera il budget conserva prima lo stato finale, poi gli stadi più lenti. In apertura completa gli stadi omessi. | Il costo degli intermedi mancanti è rinviato alla prima operazione che ne ha bisogno. La prima modifica lontana dal risultato può quindi richiedere più tempo. |
| Recupero | Una cache incompatibile richiede una nuova valutazione. Alcuni cambi di versione consentono una vista provvisoria durante il ricalcolo. | La cache può essere riutilizzata tra compilazioni compatibili. La definizione parametrica permette la rigenerazione. |

Per i valori iniziali fanno fede [Save e Save As](https://github.com/tangency-labs/solidcraft/blob/b032f63bd3680039de31c9007abf45d7b62f460d/crates/engine/src/cmd/file.rs#L4695-L4756) e [l'interfaccia desktop](https://github.com/tangency-labs/solidcraft/blob/b032f63bd3680039de31c9007abf45d7b62f460d/crates/ui-egui/src/save_job.rs#L166-L177). Il motore abilita la cache e lascia l'anteprima disattivata, la finestra richiede anche l'anteprima. La [guida utente](https://github.com/tangency-labs/solidcraft/blob/b032f63bd3680039de31c9007abf45d7b62f460d/docs/book/src/guide/files.md#L443-L451) indica ancora la cache disattivata di default. La scelta qui riportata coincide con il [formato del modello](https://github.com/tangency-labs/solidcraft/blob/b032f63bd3680039de31c9007abf45d7b62f460d/crates/doc/src/model_cache.rs#L1-L11) e la [specifica di apertura](https://github.com/tangency-labs/solidcraft/blob/b032f63bd3680039de31c9007abf45d7b62f460d/docs/design-container.md#L247-L322). I [limiti dell'anteprima](https://github.com/tangency-labs/solidcraft/blob/b032f63bd3680039de31c9007abf45d7b62f460d/docs/design-container.md#L82-L92) sono 8 MiB, 1.024 corpi e 100.000 triangoli.

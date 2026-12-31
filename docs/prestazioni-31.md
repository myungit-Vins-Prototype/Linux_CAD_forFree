# Tempi di ricostruzione e intersezioni parzialmente coincidenti

31 dicembre 2026 · Linux Release, Qt offscreen. Le prove usano copie dei file.

Per gli interventi successivi su Part23, Hook, Bottle e collettore e i nuovi esiti delle varianti, vedi [Interferenze, offset e riferimenti del collettore](interferenze-offset-collettore.md).

## Dove è cambiato il tempo

Il 25 dicembre è rappresentato da `b11b1c4` con il solo cronometro per lavorazione e il lettore dei risultati di oggi. Il punto di partenza è `a7add41` con le modifiche locali già presenti. Entrambi gli eseguibili usano il percorso di ricostruzione del documento. Due passaggi per versione in ordine A, B, B, A sulla stessa macchina, invertendo anche l'ordine dei pezzi. Media delle somme di `build_ms` in secondi. Sono esclusi avvio, lettura, triangolazione, disegno e misura finale di massa. Lavorazioni indipendenti possono sovrapporsi. La somma misura il lavoro delle funzioni e può differire dal tempo di attesa davanti al CAD.

| PRT | 25/12 | Prima dell'intervento | Variazione | Differenza principale |
| --- | ---: | ---: | ---: | --- |
| Part23 | 0,694 | 1,562 | +125% | Controlli delle interferenze dopo i raccordi |
| Hook | 8,790 | 10,450 | +18,9% | Raccordo 15 da 0,526 a 1,600 s, 184 → 182 facce |
| Cesto | 3,395 | 1,320 | −61,1% | Spessore 1 da 2,600 a 0,499 s |
| Shower Head | 5,704 | 2,460 | −56,9% | Spessore 1 da 5,350 a 1,998 s |
| Superfici_Riv_Tut | 4,103 | 3,818 | −7,0% | Spessore 2 da 3,609 a 3,220 s |

Il tempo di processo comprende l'avvio del runner e la lettura del documento. La prova offscreen non misura il tempo fra il clic e il primo fotogramma sul monitor. Fra le 86 lavorazioni cronometrate, 27 aumentano oltre il 20%. Di queste, 11 aggiungono più di 50 ms.

| PRT | Processo 25/12 | Processo prima dell'intervento | Variazione |
| --- | ---: | ---: | ---: |
| Part23 | 1,805 s | 3,578 s | +98,3% |
| Hook | 11,012 s | 14,022 s | +27,3% |
| Cesto | 4,260 s | 2,262 s | −46,9% |
| Shower Head | 5,919 s | 2,763 s | −53,3% |
| Superfici_Riv_Tut | 8,375 s | 7,835 s | −6,4% |

Su Part23 le facce dei raccordi 22, 23, 25 e 26 sono invariate. I tempi passano rispettivamente da 55, 64, 91 e 40 ms a 170, 168, 247 e 162 ms. Una sonda separata conta 22 chiamate a `checkFaceCrossings`, 96.184 ricerche fra pezze spline e 8.698 ricerche fra piano e pezze spline. I tempi dei singoli worker si sovrappongono. Su Hook, oltre al diverso Raccordo 15, Solido cucito 12 cresce da 76 a 371 ms e Raccordo 14 da 625 a 830 ms. Il profilo di Loft 3 è costoso in assoluto, ma il confronto con dicembre attribuisce l'aumento soprattutto alle lavorazioni successive. La [diagnosi del 30 dicembre](regressioni-219.md) descrive le differenze costruttive e i controlli aggiunti.

Sono rimasti sperimentali il riuso dei limiti dei poli nella proiezione (−1,3% su Hook, −2,4% su Valvola e −0,7% su Part23) e il riuso dei punti delle sezioni fra supporti immutati. Differenze troppo piccole rispetto alla variabilità per giustificare la complessità. Restano da ridurre i tempi di Raccordo 15 di Hook e della serie di raccordi di Part23.

## Cucitura con una sola shell

Su ProvaTrapunta il profilo indica la quadratura del flusso sulle isolinee NURBS per orientare il guscio. In `kernel/fk_sew.cpp`, se il guscio è unico, contiene spline e serve solo il verso, si prova la semiretta già usata per lo spessore. Il punto iniziale deve essere interno al rifilo di un piano. La normale al piano lo incontra solo all'origine. Per accettare il verso si deve dimostrare che il percorso verso l'esterno è libero da tutte le altre facce, tenendo conto anche degli scarti delle curve di bordo. Se le verifiche sono inconcludenti resta l'integrazione del volume. Le cavità e il contenimento tra più gusci conservano il percorso precedente.

| Prova alternata, due esecuzioni per versione | Prima | Dopo |
| --- | ---: | ---: |
| ProvaTrapunta, somma delle lavorazioni | 54,701 s | 9,148 s |
| Solido cucito 34, 338 facce | 46,743 s | 2,314 s |
| Processo completo senza misura finale di massa | 59,645 s | 13,418 s |

Il confronto riguarda la sola modifica a `fk_sew.cpp`. La prima misura di riferimento si sovrappone in parte a un'altra verifica. Anche prendendo il miglior riferimento e la peggiore misura nuova, Solido cucito 34 scende da 45,484 a 2,318 s. Il corpo finale dopo Scala 35, serializzato con `writeBodyBinary`, è identico byte per byte nei due eseguibili (20.435.955 byte). Il test `SewSplineOrientationWithAndWithoutPlane` ricuce un solido ruotato in entrambi gli ordini, con supporti misti e con sole NURBS, e controlla il volume positivo di 24 mm³.

## Collettore

Con Estrusione 14 variata di ±3% in `exhaustMainfold.prt`, due tubi coincidono su parte del percorso e poi divergono. Sul bordo della zona comune le normali sono parallele su un'intera regione. La condizione di tangenza da sola non determina dove finisca la curva trasversale. In una delle prove il tracciamento arrivava a Z = 201,0448048 mm e il bordo si trovava a Z = 201,0449325 mm. Il taglio restava aperto, con tre usi dello stesso spigolo.

In `kernel/fk_marching.cpp` il ramo può raggiungere l'estremo di una linea di nodo della coincidenza. Servono un candidato univoco davanti alla tangente, riscontro sui due supporti, normali parallele e la verifica esistente del tratto 3D e delle due curve parametriche. In caso di ambiguità o verifica fallita resta il calcolo differenziale. Nessuna modifica alle tolleranze. Il test `MarchingPartialCoincidenceKnotEnd` usa le superfici z = ±0,1 max(u,0)² (v−h) nei due ordini. Verifica sia il nodo esatto sia il ramo vicino che deve restare distinto.

| Modifica | Facce in ordine diretto / inverso | Spigoli | Volume in mm³ | Area in mm² |
| --- | ---: | ---: | ---: | ---: |
| +3% | 106 / 106 | 324 / 324 | 6.727.744,293463 | 540.258,798825 |
| −3% | 102 / 101 | 324 / 323 | 6.722.577,550277 | 540.047,838704 |

Le quattro unioni isolate passano `checkBody` con geometria, contorni e attraversamenti. A −3% l'ordine degli operandi influisce ancora sulla suddivisione topologica. Le facce NURBS 65 e 66 dell'ordine diretto misurano 11.874,358272 e 2.900,381762 mm². La faccia 11 nell'ordine inverso misura 14.774,740034 mm². I vertici sono 204 in entrambi i casi. La concordanza di area e volume non garantisce la stessa genealogia. Il controllo degli attraversamenti non certifica l'assenza di tutte le possibili autointersezioni.

Nel documento completo, la prima funzione Ripetizione 15 riesce. L'unione automatica di Estrusione 14 ingloba Sweep 12. Dopo la ripetizione mancano i tre corpi separati richiesti dalla storia. I due casi rimangono in errore a valle. I dettagli sulla [selezione degli operandi e sulle dipendenze](dodici-variazioni.md) restano pertinenti. Nessuna modifica degli operandi salvati o dei riferimenti.

## Verifica finale

La Release Linux comprende applicazione, runner dei PRT e kernel. Passano 720/720 test del kernel, inclusi i due nuovi, più 218 controlli delle curve di cucitura, 46 prove di posa e il test della griglia di intersezione fitta. La mappa architetturale riporta 1.042 file, 15.866 relazioni e nessuna unità con diagnostica.

Sono stati ricostruiti 33 PRT con `tools/audit_prt.py`, opzioni `--expect-count 33 --skip-mass --variants --jobs 3`. La base è il rapporto precedente dei 33 PRT. Per Bicchiere, Bocchello ed exhaustMainfold, risalvati nel frattempo, il riferimento è stato ricalcolato con il runner precedente su copie degli stessi file. Tutti gli hash corrispondono. Il confronto esclude un ricalcolo generale delle proprietà di massa.

- 33/33 nominali, zero errori su 1.294 lavorazioni. I campi registrati coincidono a parte il cronometro.
- 154 variazioni singole di ±3% con Annulla, nessuna respinta. 147 riuscite, 7 ancora in errore. Nessun nuovo errore. Il conteggio delle lavorazioni in errore, incluse le dipendenze, scende da 94 a 92.
- Il confronto restituisce codice 1 per le differenze sulle due variazioni del collettore. In entrambe recupera l'ID 15 e cambia lo strumento citato nella diagnosi dell'ID 19. Il confronto dei risultati non registra altre differenze funzionali.

| Pezzo | Variazione | Primo ostacolo rimasto | Errori per prova |
| --- | --- | --- | ---: |
| Esercizio269 | Estrusioni 2 e 6, +3% | Raccordo 18, incrocio dei contorni | 2 |
| Valvola_recuperata | Estrusione 1 −3% ed Estrusione 2 +3% | Filettatura 3, profondità oltre il tratto utile | 6 |
| exhaustMainfold | Estrusione 3 +3% | Raccordo 45, chiusura sul gradino da 0,30 mm | 10 |
| exhaustMainfold | Estrusione 14 ±3% | Ripetizione 15, corpi dipendenti mancanti | 33 |

La campagna parallela ha generato 295 avvisi di tempo oltre il 20%. Il carico delle altre prove e il parallelismo non sono uguali fra le campagne. Per questo gli avvisi servono a scegliere le verifiche isolate.

## Ripetizione isolata sul kernel finale

Ho ripetuto i dieci casi con un avviso oltre il 20% e oltre un secondo di aumento. Ho aggiunto Hook e Part23 per controllare i rallentamenti storici. Un solo processo alla volta, un'esecuzione per versione sullo stesso documento, alternando la versione iniziale fra un pezzo e l'altro. I valori sono le somme dei tempi di lavorazione in secondi. Le differenze di pochi punti percentuali non permettono conclusioni su una singola coppia.

| Modello | Prima | Dopo | Differenza |
| --- | ---: | ---: | ---: |
| SurfaceModellingExample219 | 26,563 | 19,609 | −26,2% |
| Bottle | 60,251 | 59,918 | −0,6% |
| KnifeHandle | 18,090 | 17,725 | −2,0% |
| exhaustMainfold | 20,240 | 19,738 | −2,5% |
| Scatola | 12,070 | 12,395 | +2,7% |
| Hook | 10,263 | 10,573 | +3,0% |
| Part23 | 1,566 | 1,549 | −1,1% |

Nessuno dei dieci aumenti maggiori si ripresenta oltre il 20%. Fra le 374 righe delle sette ricostruzioni isolate, 52 superano il 20% con un incremento individuale massimo di 4,97 ms. La verifica non copre tutti i 295 avvisi della campagna parallela.

Nel 219 Solido cucito 40 passa da 7,090 a 0,296 s, sempre con 91 facce. Il corpo di Solido cucito 40 è identico byte per byte dopo la serializzazione (143.450.050 byte). Anche la successiva Sfera 41 è invariata. Svuota 1 passa da 9,354 a 9,261 s. L'intero processo passa da 51,811 a 38,127 s. Su Bottle, Offset 18 richiede 28,402 e 28,219 s. È la lavorazione più costosa fra queste sette ricostruzioni. Il profilo iniziale mostra lavoro sulla costruzione della parallela e sulla valutazione delle superfici. Resta da attribuire il costo delle singole fasi.

I rapporti locali sono in `forgecad-release/verifica-prestazioni-31/`. I CSV `tempi-cmp` e `tempi-q` contengono le due prove per versione del confronto storico e della sola ottimizzazione della cucitura. `tempi-isolati` contiene le sette coppie finali. `segnalazioni-33` riporta gli avvisi del controllo parallelo e le misure isolate dove disponibili. `varianti` raccoglie i 154 risultati con la prima diagnosi per caso.

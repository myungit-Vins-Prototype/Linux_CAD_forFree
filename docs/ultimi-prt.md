# Girante e Onion, le ultime due ricostruzioni

Prove Linux Release del 30 dicembre 2026. Seguito della [prima indagine sui cinque PRT](varianti-prt.md). I due errori nominali hanno cause diverse. I raggi, i riferimenti e i vincoli contenuti nei PRT rimangono invariati.

## girante.prt — Raccordo 10

**Difetto del kernel nella verifica di un bordo prolungato.** E35 ed E49 sono le selezioni corrette. Il raccordo da 2,5 mm si propaga fino a E39. La chiusura deve prolungare E40 verso il piano obliquo. Il varco di 2,70444 mm misurato nel primo controllo è l'effetto del rifiuto di quel prolungamento.

La causa è all'altro estremo di E40. Dopo l'ultimo nodo resta la campata da 11,028251876076832 a 11,028251876076837, larga tre passi fra numeri rappresentabili. Il calcolo della derivata per la cubica ausiliaria perde precisione. La suddivisione non riesce a certificare la conservazione del tratto originale.

In `kernel/fk_blend_section_curve.cpp`, se la corda è già corta, `requireCurveAgreement` prova a confrontare entrambe le curve con la stessa cubica costante. I due limiti sull'intero intervallo valgono 1,04412 × 10⁻¹² e 5,02983 × 10⁻¹³ mm. La somma arrotondata per eccesso è sotto il limite già in uso di 2 × 10⁻⁹ mm. La cubica serve unicamente alla verifica. La forma del bordo resta quella della curva. Se la prova non basta rimane il percorso precedente.

- Nel test su una scatola traslata il prolungamento falliva prima della correzione. Ora riesce, con tolleranza invariata. Un secondo test verifica che un ritorno della curva su tre passi con estremi coincidenti conservi lo scostamento interno superiore a 0,1 mm.
- Girante passa da 96 facce e 234 spigoli prima del raccordo a 138 facce e 340 spigoli dopo. Nessuna anomalia nel controllo del corpo. Volume finale 817.290,70371 mm³.

## Onion.prt — Raccordo 25

**La causa primaria è nel risolutore dei vincoli dello schizzo.** Il controllo del raccordo rilevava un'inversione reale sulle superfici ricevute. L'inversione nasceva già nel profilo di Loft 3 e veniva replicata lungo le 18 giunzioni. Non occorre ridisegnare il loft o ridurre i raggi.

In Schizzo 5 i due estremi dell'arco sono vincolati a riferimenti fissi. Le tangenze sono alle rette dei segmenti 7 e 9, circa 0,02274 mm prima del loro inizio. È una costruzione sensibile perché il contatto avviene sui prolungamenti. Gli estremi dell'arco distano dalle rette meno di 4 × 10⁻¹² mm. A quella configurazione lo scarto fra distanza del centro dalla retta e raggio è quadratico rispetto all'errore lungo la tangente.

| Misura | Prima | Con la correzione |
|---|---:|---:|
| Ordinata del centro in mm | −15,2313894334444 | −15,2313991782862 |
| Seno orientato del diedro alla base | −6,85 × 10⁻⁶ | −1,96 × 10⁻¹³ |
| Quota del cambio di segno in mm | 0,000250893 | circa 7 × 10⁻¹² |

Il risolutore accettava il centro salvato a zero iterazioni, con scarti scalari di 1,20 e 1,68 × 10⁻¹¹ mm. I piedi delle perpendicolari distavano ancora circa 9,60 × 10⁻⁶ mm dagli estremi. Cambiando solo l'ordinata del centro in memoria di circa 9,745 × 10⁻⁶ mm il raccordo riesce. Ripristinando il risolutore precedente il problema si ripete anche moltiplicando tutti i raggi delle leggi variabili per 0,5 oppure 0,14.

In `cad_constraints.cpp` il risolutore, a convergenza raggiunta e senza trascinamento, considera gli archi con centro libero, estremi legati a punti fissi e due tangenze esplicite. Per ciascuna retta richiede un solo estremo incidente con errore inferiore al residuo di tangenza. Interseca le normali solo se coprono entrambi gli estremi. Accetta un centro vicino, equidistante dagli estremi e con residuo massimo minore fra le equazioni interessate. Nessun nuovo vincolo. I test coprono l'ordine dei riferimenti, il centro fissato, i due metodi di soluzione e una seconda rigenerazione.

### Differenza fra i settori

Il PRT contiene **17 leggi da 0,5 → 0,2 → 0 mm e una da 0,7 → 0,2 → 0 mm**. Il valore generale 0,7 non descrive da solo il raccordo variabile. Con i dati salvati, i due punti di contatto alla base del diciottesimo percorso si trovano a 13,39115 mm dall'asse, contro 13,57474 mm negli altri. Portando solo quel raggio iniziale a 0,5 in una prova in memoria, tornano a 13,57474 mm. La differenza fra i settori dipende quindi dalla definizione salvata e può essere intenzionale. Il calcolo finale la conserva.

### Calcolo del volume

Un secondo difetto del kernel emerge solo dopo la riuscita del raccordo. Le superfici triangolari della punta hanno un lato parametrico collassato. Su quel lato l'inversione puntuale della curva nello spazio perde una coordinata. Le tracce parametriche disponibili, con scarto intorno a 4,8 × 10⁻⁸ mm, superano il limite di 10⁻⁸ mm dell'integratore. L'inversione produceva aree discordanti e un campione di quadratura non valido.

In `kernel/fk_pcurve.cpp` e `kernel/fk_pcurve_checks.h` si riconoscono gli estremi su lati degeneri. In `kernel/fk_mass.cpp` l'integratore prova una traccia temporanea più precisa sul supporto originale, prima dell'eventuale scambio di assi. La usa solo se lo scarto misurato è entro 10⁻⁹ mm. Il B-rep e la sua tolleranza restano invariati. La verifica del segno delle cavità segue il suo percorso dedicato.

- Test in `kernel/tests/test_mass.cpp` su una superficie triangolare rifilata. Per l'area analitica 5/12 lo scarto scende da 5 × 10⁻⁸ a circa 4 × 10⁻¹⁴. La curva parametrica del corpo rimane la stessa.
- Controllo del corpo risultante senza anomalie, 37 facce e 72 spigoli. Volume 10.152,95108628 mm³. La prova indipendente con centro impostato analiticamente in memoria concorda entro 2 × 10⁻⁹ mm³.

## Prove aggiuntive per i sei PRT senza estrusioni a distanza libera

La modalità `--variants` del controllo comune copre le estrusioni a distanza libera. Per i sei file che ne sono privi una seconda prova Qt senza schermo riapre ogni volta la stessa copia, rigenera, modifica una sola quota del documento aperto e legge il risultato. Sono usati `updateBody` per le lavorazioni e `setConstraintValue` in modalità schizzo per conchiglia. I dati dei PRT restano intatti. La colonna precedente usa gli oggetti CAD della campagna precedente a queste ultime due correzioni, sostituendo il risolutore e la libreria kernel. Le altre correzioni del 219 e dei riferimenti sono comuni.

| Documento | Quota in mm | −3% | +3% | Prima | Adesso |
|---|---|---:|---:|---|---|
| girante | Raccordo 10, raggio 2,5 | 2,425 | 2,575 | Entrambe respinte | 2/2 |
| Onion | Raccordo 25, raggio iniziale del percorso 18, 0,7 | 0,679 | 0,721 | Entrambe respinte | 2/2 |
| Onion2 | Raccordo 25, raggio 0,05 | 0,0485 | 0,0515 | 2/2 | 2/2 |
| Flower | Piano 1, distanza −70 | −67,9 | −72,1 | 2/2 | 2/2 |
| conchiglia | Schizzo 1, raggio 45 | 43,65 | 46,35 | 2/2 | 2/2 |
| Sphere_deformed | Spostamento 4, traslazione X di 8 | 7,76 | 8,24 | 2/2 | 2/2 |

In tutti e sei i casi la rappresentazione binaria del corpo finale cambia fra quota originale, aumento e riduzione. Il confronto serve a scartare prove che lasciano il corpo invariato. Da solo non certifica la correttezza delle forme variate.

In un esperimento distinto, alterare direttamente i dati di Flower **prima** di aprire il documento e senza ricostruire prima le identità fa perdere un riferimento su Cucitura 14 in entrambe le versioni. Scrivere direttamente un numero in conchiglia non aggiorna nemmeno la geometria dello schizzo. Per questo la prova di modifica usa i normali comandi CAD dopo l'apertura. I due esperimenti rimangono separati nei log locali.

## Verifica completa prima del commit

Build CMake Linux Release di `forgecad` e `forgecad_view_tests`. Controllo Qt senza schermo, su copie temporanee. Le 33 impronte SHA-256 sono identiche fra originali e campagne. Il controllo comune usa `--skip-mass` come il riferimento precedente. Una ripetizione separata con il calcolo della massa attivo su Girante e Onion conferma tutti i 12 volumi solidi finiti.

| Prova | Risultato |
|---|---|
| PRT originali | **33/33**, nessun errore su 1.292 lavorazioni, compreso il 219 con 41/41 |
| Estrusioni su 27 PRT, +3% e −3% | 142/154 pulite, 0 modifiche respinte |
| Altre quote sui sei PRT rimanenti | 12/12 pulite |
| Tutte le modifiche di quota | **154/166** pulite, 12 con errori preesistenti |
| Suite del kernel | 716/716 |
| CTest mirati | 22/22 |
| Mappa architetturale locale | 1.042 file, 15.840 relazioni. Generazione e controllo riusciti |

Il confronto fra la campagna completa e `verifica-varianti-30/dopo.json` ha restituito codice 1 per le sole differenze di esito su girante e Onion, entrambe recuperate. Le altre lavorazioni conservano esito e numero di facce. Su tutte le varianti di estrusione coincidono quota, ID delle lavorazioni ed eventuali messaggi. Le [dodici variazioni ancora in errore](varianti-prt.md#le-dodici-varianti-ancora-in-errore) riguardano sette modelli e producono 130 segnalazioni contando anche le dipendenze. Sono modifiche ipotetiche. I 33 documenti originali si ricostruiscono tutti.

### Tempi delle lavorazioni

Il confronto parallelo ha emesso 296 avvisi oltre il 20%. Le campagne avevano carichi concorrenti diversi. Per i due aumenti assoluti maggiori fra le operazioni già funzionanti e per i due raccordi si è ripetuto il controllo senza altre prove in parallelo. Stesso ingresso Qt con `auditRebuild`, un processo per volta, due misure per versione in ordine precedente, attuale, attuale, precedente.

| Lavorazione | Media precedente | Media attuale |
|---|---:|---:|
| Bocchello, Solido cucito 18 | 844 ms | 797 ms |
| Bocchello, Differenza 19 | 549 ms | 561 ms |
| Cesto, Riempimento 1 | 549 ms | 517 ms |
| girante, Raccordo 10 | 3.257 ms fino all'errore | 1.027 ms riuscito |
| Onion, Raccordo 25 | 52 ms fino all'errore | 1.004 ms riuscito |

Le tre lavorazioni che già riuscivano restano entro la soglia nella ripetizione isolata. I due raccordi prima si fermavano senza produrre il corpo. Le altre segnalazioni di tempo non sono state rimisurate singolarmente.

I dati locali sono in `forgecad-release/verifica-ultimi-30/`. Il file `nominal.json` contiene le lavorazioni e le 154 modifiche alle estrusioni. In `nomlog` sono presenti i tempi segnalati e le differenze di esito. Le prove aggiuntive sono in `supplement` e nei log `change.*`, le prove preliminari in `verify.*`. Le ripetizioni isolate sono in `timing.*.json`. Le prove non coprono l'interazione su un desktop fisico né altri sistemi operativi.

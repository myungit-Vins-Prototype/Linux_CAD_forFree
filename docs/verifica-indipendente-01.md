# Verifica indipendente del 1° gennaio 2027

## Raccordi

La composizione iniziale di tutte le carte tangenti poteva eliminare giunzioni estranee alla selezione. Su una copia di SurfaceModellingExample219, dare sempre priorità alla composizione completa ha lasciato 63 facce dopo Raccordo 27 e 13 errori. Limitare la composizione alle carte adiacenti alla selezione ne ha lasciate 65 e ancora 13 errori. Per il caso di carte estranee, ora si anticipa la composizione circoscritta solo quando la selezione interessa più carte dello stesso supporto. Restano disponibili il percorso locale e il ripiego sul corpo composto completo.

Nel percorso locale la radice del passaggio tangente coincideva con il limite del tratto. L'estensione creata dopo il controllo della catena aveva entrambi gli estremi a 0,10151524068295692. Il fit cubico senza campate produceva una fila di un solo polo. L'eccezione di costruzione della B-spline usciva dal percorso che recupera gli errori geometrici. Ora quell'estensione non consuma il bordo e un fit privo di campate segnala un errore geometrico prima della costruzione. Nessuna modifica alle tolleranze o al test.

Su Linux Release, da errore a modo 0 e raggio 0,3 a 7/7 nella suite NURBS. Il 219 conserva 31 facce a Raccordo 25, 62 a Svuota 1 e 66 a Raccordo 27, con zero errori.

## Pannelli

L'analisi di anteprima introduce caselle e il menu della curvatura. I test ora selezionano `extendCompleteContours` e verificano l'assenza del solo `offsetBody` in Elimina facce. I tre ingressi Qt inizialmente bloccati hanno raggiunto la fine in modalità offscreen.

## Campagna ripetibile

La suite completa si esegue dalla radice dopo avere compilato tutti gli eseguibili. Conservare il manifesto CSV e i PRT fuori dai sorgenti. Il programma cerca le copie storiche in `prt/` accanto al manifesto se le impronte nella directory principale sono cambiate.

```sh
cmake --build forgecad-release --parallel 4
QT_QPA_PLATFORM=offscreen QT_STYLE_OVERRIDE=Fusion ctest --test-dir forgecad-release --no-tests=error --output-on-failure --parallel 2
python3 tools/audit_prt.py forgecad-release/forgecad_view_tests "$PRT" "$OUT/nominale.json" --variants --jobs 3
python3 tools/audit_dimensions.py forgecad-release/forgecad_view_tests "$PRT" "$OUT/quote.csv" --manifest "$CSV" --jobs 3
```

Per una nuova campagna completa omettere `--manifest "$CSV"`. Lo stesso CSV di uscita serve come riferimento per la prossima esecuzione. Il codice 1 segnala differenze, anche miglioramenti, e il codice 2 una verifica incompleta. Le categorie automatiche descrivono il primo sintomo e richiedono un controllo geometrico.

La verifica indipendente usa 138 variazioni distinte su 22 documenti. Le 51 prove da aperto ripetono le sole modifiche di lavorazioni tramite `updateBody`. Il campione privilegia i documenti rapidi e non è una stima generale. PompaGhisa è assente dal CSV. Per Girante_Doppia la campagna storica usa la copia con l'impronta indicata nel CSV.

## Identità di spigoli e facce

Le ripetizioni mantengono l'istanza mentre il corpo attraversa trasformazioni, raccolta delle lamine e booleane. Gli alias aggiuntivi di Cucitura, Copia facce e Ripetizione riportano l'ID persistente dell'operando, il numero di copia prima delle esclusioni e il lato naturale della carta di origine, se dimostrabile. Sugli altri rifili si conservano la faccia e i vicini orientati. Si usa il nuovo alias solo se univoco. I nomi storici restano disponibili. Una copia eliminata non può essere sostituita dal corpo iniziale.

Per i riferimenti storici si costruisce una testimonianza transitoria alla rigenerazione riuscita. Il confronto richiede stessa cardinalità e classi omogenee per tipo della curva di base, contesto, facce di appoggio e vicini. Per ogni classe si elimina la traslazione del baricentro e si confrontano i due estremi e il punto a metà parametro, consentendo il verso inverso. La distanza massima fra i tre campioni deve essere minore di metà della separazione dal concorrente più vicino sia prima sia dopo. Ciascun membro deve avere un solo corrispondente e nessuna destinazione può essere assegnata due volte. La regola è sufficiente ma conservativa. Rotazioni grandi, tratti coincidenti o cambi di topologia possono richiedere una nuova selezione. Restano separati i controlli di appartenenza al tratto e di trasporto dei coperchi.

Per lo schizzo su facce piane con lo stesso nome si confrontano i contorni nominati dell'intero gruppo, senza dipendere dall'ordine delle facce. La prima implementazione conservava la presa anche se il chiamante ne aveva cambiato le coordinate, errore rilevato da `forgecad_storyboard_review_tests`. Ora la presa iniziale deve appartenere alla faccia scelta o essere confermata alla rigenerazione dello schizzo. Le coordinate fanno parte della registrazione della presa. Se cambia la presa nel riferimento si rifà la verifica, mentre se cambia la geometria a monte si confrontano i contorni. Il punto nel vuoto tra i due coperchi viene rifiutato dal test originale. Il formato del documento non cambia. Per una vecchia presa priva di testimonianza iniziale occorre una ricostruzione che la riconosca.

Il controllo negativo, con i due moduli dei raccordi di `47e7b15` collegati a una sonda separata, produce 33, 66 e 67 facce e 13 errori. Il primo segnala la perdita di E36 di Raccordo 27 nello Schizzo 13. E28 non viene scelto.

### Le 18 varianti inizialmente bloccate da riferimenti

I numeri sono le righe del manifesto. Le colonne prima e dopo contano lavorazioni in errore per singola prova, comprese le dipendenti.

| Righe | Pezzo | Prima | Dopo | Riscontro |
|---|---|---:|---:|---|
| 1, 3, 9 | Bicchiere | 4 | 0 | Recuperata la coppia di bordi di Copia facce 9 anche variando Spessore 1 |
| 25 | Esercizio269 | 4 | 4 | Il nome di E171 passa da due a quattro tratti. Raccordo 17 richiede una nuova selezione |
| 30 | Fionda | 11 | 10 | Ritrovato E2. Il riempimento si ripiega, con Jacobiano proiettato fino a −0,0111. Limite della costruzione sul piano medio, non prova dell'impossibilità di una superficie diversa |
| 31 | Fionda | 4 | 0 | Ritrovato il bordo di Cucitura 15 |
| 37, 42 | Flower | 2 | 0 | Ritrovati gli spigoli omonimi di Cucitura 14 |
| 81 | Piastra | 4 | 3 | Ritrovata la faccia di Schizzo 3. Il bordo usato in Raccordo 5 si divide in tre tratti |
| 89 | Piastra | 4 | 4 | Due proiezioni cambiano da cerchi a due punti ad archi a tre punti. La struttura dei vincoli non è più la stessa |
| 92 | Piastra | 4 | 0 | I fianchi sul contorno distinguono i quattro coperchi |
| 96, 97 | Raccordo | 5 | 5 | Il bordo di Ripetizione 10 viene risolto. In entrambe le prove gli estremi si separano di 1,76505 mm, contro 0,000056356 mm di tolleranza |
| 125–128 | conchiglia | 8 | 0 | Ripristinati gli estremi del ponte. In due prove una trasformazione è assorbita nei poli della curva successiva |
| 131 | girante | 2 | 0 | I tre bordi della ripetizione seguono il cambio di raggio. Risolto anche da aperto |

### Esito delle varianti

Il riproduttore indipendente ricompilato sugli oggetti di `4e6e198` ritrova 189 conteggi su 189 e i primi errori disponibili. Per il confronto si tengono presenti l'ID della lavorazione assente dai vecchi log, la virgola decimale e i messaggi storici troncati a 170 caratteri o alla barra verticale di un nome topologico. Un log troncato permette di verificare solo il prefisso.

| Parametro | Prove | Con errori prima | Con errori dopo |
|---|---:|---:|---:|
| Distanze ×1,07 o ×0,93 | 27 | 2 | 2 |
| Raggi ×1,08 o ×0,85 | 22 | 5 | 4 |
| Spessori ×1,10 o ×0,90 | 2 | 2 | 0 |
| Quote di schizzo ×1,04 o ×0,96 | 87 | 38 | 29 |
| Totale dopo ricostruzione | 138 | 47 | 35 |
| Ripetizioni da documento appena aperto | 51 | 8 | 5 |

Le distanze conservano la classificazione del manifesto, comprese le lavorazioni denominate Unione. Nel sottoinsieme storico rispetto a `b11b1c4` la verifica ricevuta confrontava 62 variazioni distinte (21 con errori allora e 20 nella base di gennaio) e 22 ripetizioni da aperto (5 e 3). La tabella usa la base di gennaio per tutte le righe.

In totale le lavorazioni in errore, comprese le dipendenti, passano da 232 a 172 dopo ricostruzione e da 21 a 11 da aperto. Da aperto si risolvono le righe 3, 9 e 131. Alla riga 111 di Testata, già su `4e6e198`, `updateBody` rifiuta l'aumento dell'8% di Raccordo 7 e conserva il modello precedente senza errori. La colonna del rifiuto permette di distinguerlo da una modifica riuscita. La ricostruzione completa della stessa variante riporta un errore.

Il programma indipendente ricompilato e il nuovo controllo del repository hanno dato gli stessi conteggi e gli stessi primi errori sulle 189 esecuzioni. Rispetto alla base, 17 conteggi migliorano e nessuno peggiora. In altre quattro righe cambia la prima diagnosi a parità di conteggio. Le righe 47 e 48 spiegano i bordi liberi di FondoCoca. Le righe 96 e 97 di Raccordo raggiungono il riempimento. Anche la generazione di una campagna senza manifesto è stata verificata su Bicchiere, con 10 variazioni e 18 esecuzioni concordi alla rilettura del CSV.

### Controlli nominali e distanze al ±3%

Le 36 copie richieste e mouse2 si ricostruiscono senza errori. Il confronto delle 180 variazioni di estrusione con le stesse impronte non cambia i risultati. Restano 9 varianti con errori, due per ciascuno di Esercizio269, PompaGhisa, Valvola_recuperata ed exhaustMainfold e una per mouse2. I tempi per lavorazione oltre il +20% vengono segnalati separatamente. La campagna concorrente con le compilazioni non è adatta a misurare regressioni di tempo.

Girante_Doppia ha tre revisioni distinte. Per il manifesto è stata usata l'impronta `a7d96764`, per le 37 copie iniziali `c095e9f4`. Il documento nella cartella originale è cambiato durante la prova. Una nuova copia `203a3d03` risulta a zero errori su entrambe le versioni del programma. Su questa revisione, una delle sei variazioni al ±3% fallisce già nella base. Riducendo Estrusione 2 del 3%, il centro del foro di Filettatura 1 risulta troppo vicino ad altri bordi o superfici. Il controllo aggiuntivo non è conteggiato nel campione a impronte costanti.

### Diagnosi delle 35 variazioni ancora in errore

| Righe | Numero | Primo ostacolo dopo la modifica |
|---|---:|---|
| 25, 81, 89 | 3 | Riferimenti a topologia cambiata, descritti sopra |
| 35, 41, 68, 70, 72, 99, 133–136 | 10 | La guida del loft non incontra più la sezione. Verificare che il punto di passaggio sia vincolato alla sezione anche al variare della quota |
| 23, 78, 82, 110, 111, 122 | 6 | Lo spazio sul bordo vicino è insufficiente per il raggio richiesto |
| 47, 48, 96, 97 | 4 | Il contorno si apre dopo lo spostamento. Scarti misurati su FondoCoca e Raccordo |
| 67, 71, 73, 74 | 4 | Onion. In due casi la cucitura produce più di due usi sullo stesso bordo, negli altri due rimangono 36 bordi liberi. Da isolare il contributo delle superfici di partenza e della cucitura |
| 6, 30 | 2 | Limiti delle costruzioni correnti. Il kernel non completa il rifilo dell'offset di Bicchiere e rifiuta il riempimento ripiegato di Fionda |
| 106, 109, 115, 116 | 4 | Testata. Il profilo di rivoluzione costruito internamente da Raccordo 5 attraversa l'asse. Da verificare se esiste un'altra costruzione ammissibile |
| 113, 121 | 2 | Testata. In Raccordo 7 un tratto viene consumato fra passaggi tangenti oppure il contatto esce dal dominio. Da verificare lo spazio disponibile dopo la modifica a monte |

Le diagnosi geometriche riguardano il parametro variato da solo. Non dimostrano che il modello nominale sia errato. In particolare i messaggi di un algoritmo di raccordo o di offset non bastano a provare che la forma richiesta sia impossibile.

## Altre verifiche geometriche

**Onion2.** A Raccordo 25 il valore della quadratura era finito e la stima dell'errore era infinita. Il pannello misurava un solo intervallo di macchina. La derivata della carta in V era nulla. La stima usava l'inversa della metrica anche dove V era già dato dalla curva parametrica. Su un dominio finito in quel caso si usa la scala della carta. Il volume calcolato è 1.475,816061 mm³. La quadratura continua a rifiutare i campioni non finiti.

**FondoCoca, righe 47 e 48.** La lamina nominale ha 7 facce, 16 spigoli e un solo bordo libero. Dopo le due modifiche resta di 7 facce ma passa a 21 spigoli e 11 bordi liberi. Le cinque coppie di fianco coincidono agli estremi e si discostano all'interno. Su 17 punti per tratto si osservano scarti fino a 0,15392 mm e 0,12123 mm contro 0,02538 mm di cucitura. Le pareti di spessore si incontrano quattro volte sullo stesso bordo. Il messaggio indica ora di controllare i bordi liberi della superficie di partenza. Restano due lavorazioni in errore per prova. Non si può chiudere questo spessore aumentando la tolleranza senza alterare la geometria richiesta.

**Ciotola.** Sullo stesso originale copiato, con il budget della cache a zero e nessuna geometria letta si ottengono 43 errori. Il primo è la fine del ponte di Schizzo 3D 1, con presa storica E(|f4:side.L1). Con la geometria salvata sono presenti 49 risultati e gli errori sono zero. Salvando quest'ultima ricostruzione con un altro nome e riaprendola si ottengono zero errori sia con la cache sia con il budget a zero. Il file originale resta dipendente dai dati salvati.

## ASan e UBSan

Nel gruppo 3/3 Quantize è scaduto dopo 1.501,1, 1.500,5 e 1.500,5 s nelle esecuzioni 52849330885, 53048173900 e 53096811578, senza segnalazioni dei sanitizer. Altre esecuzioni hanno richiesto 1.247–1.458 s contro 582 s su `c7c11bc`. In locale la suite aggregata prima dell'ottimizzazione ha superato 26/26, con 1.758 s di CPU utente e 1.979 s trascorsi. Il carico incide ma da solo non spiega il costo.

Su `RevolvedCellularFollowsToroidalCaps` in Release, tenendo fissi gli altri oggetti e variando solo `fk_body_check.cpp`, il tempo CPU è passato da 6,86 s con il controllo del 28 dicembre a 28,91 s con quello di gennaio. I controlli fra tratti dello stesso contorno richiedevano 116.144 intersezioni fra spline per passaggio sul reticolo da 16.916 facce. I due passaggi hanno assorbito insieme circa 22 s di CPU.

Ora, per due Bézier complete a pesi positivi, si verifica se i poli diversi dal vertice comune stanno in semipiani aperti opposti. La proprietà dell'inviluppo convesso esclude altri incroci. Servono lo stesso vertice topologico, il medesimo polo UV e la verifica del punto 3D. Le altre fasi periodiche, le coppie incerte e i rifili parziali mantengono l'intersezione completa. Risultato strumentato sullo stesso caso, 16.160 coppie residue per passaggio e 8,47 s di CPU complessivi.

Per evitare che la somma dei tempi esaurisca il limite di un singolo processo, il runner dei sanitizer enumera i casi di Quantize dopo la suddivisione in gruppi e li esegue a coppie separatamente dalle altre suite. Conserva il limite di 1.500 s e controlla ogni processo per errori e diagnostica.

In locale la versione finale ha completato Quantize con ASan e UBSan in 26 processi su 26. Il caso più lungo ha richiesto 95,28 s, quello toroidale 44,56 s e 8,81 s in Release senza strumentazione. Anche la suite NURBS ha completato 7/7 con i sanitizer in 567,58 s.

## Costi di ricostruzione

Sono state confrontate le versioni `b11b1c4` e corrente su Linux Release con gli stessi documenti, separando lettura, caricamento e ricostruzione. Il 25 dicembre è stato ricompilato su CPU senza i componenti opzionali del renderer. I cronometri di lavorazione sono stati aggiunti solo alla copia storica. I seguenti numeri di diagnosi sono tempi di CPU su un solo core e comprendono anche il caricamento, che può rigenerare il documento. Le fasi sono strumentate su copie dei sorgenti. Non vanno sommate ai tempi di parete della tabella.

* **Part23**. I 22 controlli di interferenze fra facce dopo raccordi e smussi costano 5,74 s. Gli incroci tra tratti del contorno passano da 0,009 a 1,16 s. Le verifiche geometriche salgono da 81 a 145 chiamate. Fra le singole lavorazioni spiccano Raccordo 25 e Raccordo 26. Resta il costo della maggiore copertura geometrica.
* **Example1**. Le sette filettature usano lo sweep elicoidale seguito dalla booleana. Fra apertura e ricostruzione si contano 14 passaggi. La booleana passa da 21,37 a 23,39 s, la costruzione dell'utensile da 8,28 a 9,90 s. I controlli fra facce richiedono 0,02 s.
* **Bullone**. Un solo passaggio dello stesso tipo. Lo sweep passa da 1,52 a 1,64 s, la booleana da 2,25 a 2,34 s. I due documenti non percorrono il ramo di costruzione diretta del filetto.
* **FondoCoca**. La fase dominante di Spessore 1 è la superficie a distanza. In una ricostruzione strumentata a un core cresce da 4,41 a 5,21 s di parete mentre la cucitura finale scende da 4,67 a 0,45 s. Il risultato dipende dal parallelismo. In due confronti alternati il consumo CPU dell'intero processo scende da 19,21 a 12,03 s. Questo dato non dimostra lo stesso guadagno sul tempo trascorso con più core.

La localizzazione delle fasi costose non identifica un solo commit responsabile. L'ottimizzazione dei contorni mira soprattutto ai reticoli con molti tratti consecutivi. I controlli di interferenza e le tolleranze di costruzione restano attivi.

### Confronto a macchina scarica

Due ricostruzioni per versione con i core disponibili, senza gli altri lavori di verifica in parallelo. Media di parete della sola ricostruzione delle lavorazioni. I valori assoluti dipendono dalla configurazione, dal documento e dall'operazione cronometrata.

| Modello | 25 dicembre | Corrente | Differenza |
|---|---:|---:|---:|
| Part23 | 0,779 s | 1,406 s | +81% |
| Example1 | 2,002 s | 2,136 s | +7% |
| Bullone | 0,445 s | 0,490 s | +10% |
| FondoCoca | 1,133 s | 0,822 s | −27% |

In questa configurazione si riproduce il rallentamento soprattutto su Part23. FondoCoca migliora rispetto al 25 dicembre. Due misure non sono sufficienti per attribuire differenze piccole a una singola modifica.

## Verifica locale conclusiva

Linux Release con applicazione ed eseguibili di prova ricompilati. CTest ha eseguito 340 controlli, con 339 superati e uno saltato perché il plugin Qt offscreen non offre il contesto OpenGL. Lo stesso eseguibile `forgecad_overlay_uniform_tests` ha superato la prova sul display X11 con framebuffer fuori schermo. Risultano coperti gli 81 eseguibili di test del kernel registrati. Eseguiti a parte anche il benchmark di selezione e lo strumento di volume per sezioni su un parallelepipedo 10 × 5 × 4, con 25 intersezioni su 25 sia con indice sia senza, volume 200 e area 220. Il controllo della mappa architetturale ha verificato 1.069 file e 16.212 relazioni.

I dati dei PRT restano locali. Nella directory di verifica ignorata da Git `forgecad-release/riscontri-01-01/`, `confronto.csv` riporta le 189 esecuzioni, `campagna.csv` consente di ripetere le 138 variazioni con entrambi i modi, `conferma.json` contiene le ricostruzioni e le variazioni al ±3% e `tempi.csv` separa le misure di lettura, caricamento e ricostruzione. Per riusare il manifesto serve anche la copia storica di Girante_Doppia con l'impronta corrispondente.

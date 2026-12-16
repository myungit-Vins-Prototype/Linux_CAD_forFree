# Ambiente Assieme

**File → Nuovo assieme** crea un documento vuoto. Se lavori in una parte `.prt`, anche **Ambiente → Assieme** apre un nuovo documento separato e lascia intatto il modello corrente. Il menu e il pannello **Assieme** compaiono solo nell’ambiente dedicato. **Ambiente → Modello** ripristina gli strumenti di modellazione mantenendo il tipo di documento.

**Salva** propone un file `.asm`. L’assieme usa la firma FASM e si riapre direttamente nel proprio ambiente. Il formato nativo 99 aggiunge la selezione esplicita di due facce planari e il fissaggio. Per riaprire i nuovi salvataggi usa una versione aggiornata di ForgeCAD. I nuovi collegamenti usano il blocco FBR3. Le pose locali usano FBR4. Per rigenerarli serve una versione aggiornata di ForgeCAD.

## Inserire e aggiornare le parti

1. Salva la parte come `.prt`. Nell’assieme scegli **Inserisci solidi da file** e seleziona la parte. Ripeti il comando per creare altre istanze. Ogni inserimento include tutti i solidi risultanti della parte.
2. Applica i vincoli a ciascuna istanza. Nel pannello compare il nome del file sorgente. Passa il puntatore sulla voce per vedere il percorso completo.
3. Fai clic destro sul componente nella vista 3D oppure sul suo nome o su un suo vincolo nel pannello. **Apri in modifica** apre la sorgente `.prt` o `.asm` in una scheda, oppure riattiva quella già aperta. Una copia collegata usa la sorgente del padre. Per un corpo interno o importato da STEP/IGES il comando passa a **Modello** e seleziona il corpo nello stesso documento. Il doppio clic sul vincolo continua a modificarne i parametri.
4. Modifica e salva il file sorgente. L’assieme controlla le modifiche anche in una scheda in secondo piano e alla riapertura. Il controllo si sospende durante le modifiche interattive, in sola lettura o con il cursore prima della fine della storia.
5. Verifica la nuova posizione e salva l’assieme. **Annulla** ripristina insieme le istanze aggiornate dallo stesso file. **Aggiorna collegamenti** forza una nuova lettura, anche dopo un annullamento.

L’assieme conserva il percorso assoluto, le identità della parte e di ciascun corpo e una copia della geometria esatta. Se la parte manca, è stata sostituita da un altro documento, un corpo è stato rimosso o il calcolo dei vincoli fallisce, il pannello segnala il problema e conserva l’ultimo risultato valido per quel file. Una modifica della topologia di un solido con dipendenze può richiedere la revisione dei riferimenti. Ripristina la sorgente al percorso originale e scegli **Aggiorna collegamenti** per riprovare.

## Sottoassiemi collegati

Scegli **Assieme → Inserisci solidi da file** e apri un `.asm`. Il pannello mostra una sola istanza, inizialmente **Rigido**. Puoi selezionare facce, spigoli e vertici dei suoi membri e trascinarli insieme. Inserisci nuovamente lo stesso file per posizionare e vincolare una seconda istanza in modo indipendente.

Nella colonna **Movimento** scegli **Flessibile** per la singola istanza. Attiva **Trascina componenti** e afferra una faccia del componente interno. Usa **Maiusc** per ruotare. Il movimento segue i gradi di libertà del componente. Per le catene chiuse il trascinamento orizzontale cambia l’angolo motore. Gli appoggi liberi usati come riferimenti interni restano fissi. La selezione attraversa tutti i livelli flessibili e si ferma al primo gruppo rigido, che si sposta come unità.

### Muovere un meccanismo annidato

1. Nel file del modulo, scegli **Flessibile** per l’istanza del meccanismo e salva il modulo. Ripeti per ogni livello intermedio che vuoi attraversare.
2. Nell’assieme principale imposta il modulo su **Flessibile**. Con **Trascina componenti** afferra direttamente una faccia dell’asta o del cursore. Se una faccia esterna lo copre, ruota la vista per esporre quella interna.
3. Il movimento viene calcolato nelle coordinate locali del componente. Il programma risolve i vincoli del meccanismo e poi quelli di ciascun livello fino all’assieme principale. Un livello incompatibile annulla l’intero gesto.
4. Salva l’assieme principale. La posa resta associata al percorso di quella specifica istanza, anche se altri moduli usano lo stesso file. I trascinamenti non modificano le sorgenti. Per riaprire pose multilivello usa una versione che supporta l’estensione annidata di FBR4.

Il trascinamento richiede il file sorgente disponibile. Il padre ricalcola i vincoli interni e poi quelli esterni. Se il calcolo fallisce, conserva l’ultima posa valida. **Esc** annulla l’anteprima. **Annulla** ripristina un gesto intero. Tornando a **Rigido** blocchi la posa raggiunta e puoi spostare il gruppo insieme. Salva il padre per conservare modalità e posa di ogni istanza. Le quote e i riferimenti dei vincoli si modificano nel sottoassieme. Se un membro spostato viene rimosso o cambia tipo di vincolo, l’aggiornamento si ferma.

Per modificare la configurazione di origine, apri il sottoassieme e salvalo. Il padre ricalcola i vincoli interni in memoria e conserva quelli impostati sull’istanza. Segue anche le modifiche salvate alle parti annidate quando i file intermedi sono chiusi. Non scrive nei file di origine. Rifiuta l’inserimento di un assieme in sé stesso e i riferimenti circolari indiretti. La profondità massima è di 32 documenti, incluso il padre.

## Riferimenti dopo una modifica

Il collegamento conserva per ogni entità il componente di origine e, quando disponibile, il nome topologico. Un cambio di indice da solo non elimina il vincolo. Se una faccia si divide in più frammenti, il punto selezionato permette di riconoscere quello voluto. Se il punto cade nel materiale asportato o su un confine condiviso e il frammento resta ambiguo, l’aggiornamento si ferma e il pannello indica il riferimento da verificare. Vale anche per spigoli e vertici. Una lavorazione di modellazione a valle può richiedere una verifica manuale.

I vecchi collegamenti FBR2 alle parti restano leggibili. Le copie incorporate senza collegamento restano indipendenti dalla sorgente. Puoi anche importare STEP e IGES o scegliere **Crea solido**.

## Copia rapida

1. In **Assieme** scegli **Copia rapida** e indica una faccia, un bordo o un vertice del solido padre.
2. Scegli il riferimento di destinazione. Il menu al puntatore propone i vincoli a due riferimenti compatibili. Per due facce piane regola **Distanza** e **Normali opposte**. Per due assi puoi invertire il verso.
3. Per inserire più istanze attiva **Ripeti sulla prossima destinazione** prima di scegliere il vincolo. Il riferimento del padre rimane selezionato. **Esc** termina la serie. Ogni inserimento ha il proprio **Annulla**.

Per una serie di viti scegli la faccia cilindrica del gambo e il foro, poi **Copia · Coassiale**. Per portare la testa a battuta usa **Vincoli rapidi** sulle due facce della copia e della piastra. Per la vite e madrevite il passo iniziale è 1 mm per giro. Modifica i parametri con doppio clic sul vincolo. Camma e asola richiedono tre riferimenti e si aggiungono con i comandi dedicati.

La copia dipende dallo stadio del padre selezionato nella storia. Condivide la geometria di origine e la mesh di rendering. Ha un'identità distinta e vincoli locali. I vincoli del padre non vengono duplicati. La configurazione interna di un sottoassieme flessibile segue il padre, mentre il gizmo della copia agisce sulla posa esterna. Il salvataggio conserva la posa rigida nella cache 23. La memoria aggiuntiva comprende topologia, coordinate per la selezione e cronologia.

## Vincoli rapidi

Nel pannello **Assieme** scegli **Vincoli rapidi** oppure fai **Ctrl+clic** sul primo elemento. Seleziona un vertice, un bordo o una faccia di un secondo componente. Il menu accanto al puntatore propone i comandi geometricamente compatibili. Il primo componente è quello mobile, salvo indicazione «muovi il secondo». Maiusc mantiene la selezione multipla ordinaria. Esc annulla la scelta.

Due facce planari propongono **Facce coincidenti**. Due vertici propongono coincidenza o asola. Due assi rettilinei propongono il vincolo coassiale o la vite. Un punto e un piano propongono il punto su piano. La camma e l’asola richiedono un terzo riferimento. I riferimenti scelti sono già compilati nel pannello, dove il solver verifica i vincoli precedenti prima della conferma.

## Posizionare un componente

Scegli un vincolo nel pannello o nel menu **Assieme**. Seleziona prima la geometria del corpo da spostare e poi i riferimenti fissi. Controlla l’anteprima e premi **Conferma**. Per modificare la posizione fai doppio clic sul vincolo sotto il componente. La rigenerazione risolve i riferimenti sulla geometria esatta.

| Comando | Riferimenti e comportamento |
| --- | --- |
| Facce coincidenti | Scegli esplicitamente **Faccia mobile** e **Faccia di appoggio** su due componenti diversi. Il campo **Distanza** è modificabile. Zero fa coincidere i piani, un valore con segno imposta la separazione. **Normali opposte** inverte il verso. Il vincolo da solo lascia due traslazioni nel piano e una rotazione. |
| Fissa / Sblocca componente | Seleziona il componente nella vista o nell’albero e apri **Vincoli di posizionamento**. Fisso blocca le sei libertà rispetto alla posa raggiunta nella storia e nasconde il gizmo. Ripeti il comando per sospendere il blocco. Se devi collocare un vertice in un punto preciso, applica prima **Punti coincidenti** e poi fissa il componente. |
| Facce e piani | Faccia piana mobile e faccia piana, piano di costruzione o piano principale fisso. A distanza zero i piani coincidono. Le normali sono opposte per impostazione iniziale. La distanza ha il segno della normale fissa. |
| Punti coincidenti | Sposta un vertice su un altro vertice, un punto di schizzo o l’origine. Conserva l’orientamento. |
| Punto su piano | Proietta il vertice sul piano fisso e aggiunge la distanza con segno. |
| Coassiale | Allinea due assi conservando la posizione longitudinale del riferimento mobile. Usa una faccia cilindrica o conica oppure uno spigolo rettilineo. Puoi usare anche un asse principale fisso. |
| Vite e madrevite | Come Coassiale, con rotazione e avanzamento lungo l’asse fisso. Lo spostamento assiale è lo scostamento iniziale più il passo per giro moltiplicato per i gradi divisi per 360. Un passo di 1,5 mm e 720° danno 3 mm. Il passo negativo inverte l’avanzamento. |
| Asola rettilinea | Il vertice mobile segue il segmento fra due punti fissi. Seleziona i centri di fine corsa, per esempio due punti di schizzo. Il 50% porta a metà corsa. |
| Camma eccentrica | Seleziona il vertice della punteria, l’asse fisso e un punto fuori asse. Il punto determina la quota assiale e il verso della guida radiale. Con raggio 10 mm ed eccentricità 2 mm la distanza dall’asse passa da 12 mm a 0° a 8 mm a 180°. |

## Vincoli simultanei e gradi di libertà

Applica i vincoli uno alla volta scegliendo sempre il risultato mobile precedente. Il solver risolve insieme i vincoli consecutivi sul componente. Per esempio, tre facce ortogonali di un parallelepipedo possono appoggiare sui tre piani principali. Dopo il primo appoggio rimangono due traslazioni e una rotazione. Dopo il secondo rimane una traslazione lungo l’intersezione. Il terzo blocca la posa.

Il pannello mostra i **gradi di libertà (GDL)** locali. Un punto coincidente lascia tre rotazioni attorno al punto. Un asse coassiale lascia una traslazione lungo l’asse e una rotazione attorno all’asse. Il conteggio delle rotazioni include i moti che richiedono anche una traslazione per conservare gli appoggi.

Un vincolo ripetuto può risultare ridondante. Il solver conta le condizioni scalari dipendenti, senza sottrarre due volte la stessa libertà. Una posa incompatibile o un calcolo che non converge impediscono la conferma. In tal caso controlla distanze, versi delle normali e riferimenti della catena.

## Gizmo di spostamento e rotazione

Nell’ambiente **Assieme** seleziona un componente nella vista 3D o nell’albero. Il gizmo compare automaticamente sul punto selezionato o al centro del componente scelto dall’albero. Per raggiungere un membro interno di un gruppo flessibile, selezionane una faccia nella vista.

- Trascina una freccia lungo X (rosso), Y (verde) o Z (blu). Gli assi sono quelli dell’assieme principale. In vista frontale, una freccia obliqua consente di spostare il componente in profondità.
- Trascina un anello per ruotare intorno all’asse dello stesso colore. Le maniglie attive diventano gialle. Per i componenti liberi il centro del gizmo è il centro di rotazione.
- Il solver applica solo i movimenti compatibili con i vincoli. Gli appoggi bloccati restano fermi. Usa **Esc** per annullare o rilascia per confermare.

### Prestazioni

Durante il gesto la vista accorpa gli eventi del mouse e usa la posizione più recente. Per un movimento indipendente riutilizza le mesh già disponibili. Nei gruppi flessibili separa una volta sola le facce e gli spigoli mobili dai membri fermi. Se il movimento può modificare altri vincoli o lavorazioni, oppure la mesh non identifica i membri in modo univoco, viene ricalcolata l’anteprima completa. Al rilascio si rigenera la geometria esatta.

Per misurare il tempo CPU della sola preparazione delle anteprime esegui `QT_QPA_PLATFORM=offscreen FORGECAD_GIZMO_BENCH=500 forgecad-release/forgecad_view_tests --closed-chain`. La prova usa 120 aggiornamenti su istanze sovrapposte della stessa guida flessibile con una slitta vincolata a un piano. Riporta separatamente la preparazione del gesto e la conferma. Non misura gli FPS della vista 3D.

### Misura della fluidità nella finestra 3D

Con la sessione grafica sbloccata e la finestra visibile, esegui dalla radice del progetto

```sh
FORGECAD_PERFORMANCE_GPU=1 forgecad-release/forgecad --benchmark-gizmo /tmp/gizmo.csv 64 5
```

I due numeri indicano il lato della griglia (da 3 a 64) e la durata del movimento in secondi (da 2 a 60). Con 64 si ottengono 4.096 sottoassiemi flessibili, ciascuno con una slitta vincolata a un piano e un supporto. La prova genera un file temporaneo, seleziona la slitta centrale, trascina la freccia X con eventi del mouse e verifica che sia cambiata la posa di una sola istanza. Non usa i documenti aperti. Il comando restituisce errore se il gesto non viene confermato, se il renderer segnala risorse insufficienti o se mancano i campioni.

La traccia CSV registra gli intervalli fra i frame inviati al compositore, i tempi CPU e GPU disponibili, le chiamate di disegno e le tassellazioni. Sul terminale trovi anche la durata della conferma, la RAM residente del processo Linux (KiB), le dimensioni dei buffer e il budget del dispositivo, se disponibile. Una finestra coperta o una sessione bloccata possono falsare la misura. Gli intervalli del compositore non misurano il tempo di risposta del pannello fisico.

Con bgfx, i corpi fermi degli assiemi grandi condividono buffer per gruppi di feature. Il colore e le normali sono conservati per vertice. Le parti in anteprima sono separate dai gruppi statici e le maschere di sezione restano distinte per solido. La conferma del trascinamento flessibile rigenera solo il ramo modificato e le sue dipendenze. I risultati della prova di sviluppo sono nella [scheda GPU](assiemi-gpu.md).

## Trascinamento nella vista 3D

1. Attiva **Assieme → Trascina componenti**. Premi il tasto sinistro su una faccia per leggere i GDL nella barra di stato.
2. Trascina per spostare il componente nel piano dello schermo. Il solver conserva la parte dello spostamento consentita dai vincoli. Per un movimento visto di taglio cambia prima l’orientamento della vista.
3. Tieni premuto **Maiusc** all’inizio del gesto per ruotare. Se resta un solo asse libero, trascina orizzontalmente per azionarlo. Su un corpo libero i movimenti orizzontale, verticale e diagonale ruotano rispettivamente attorno a Z, X e Y passanti per il punto afferrato.
4. Rilascia per confermare con un solo passo di Annulla, oppure premi **Esc** per scartare l’anteprima. Disattiva la voce di menu per tornare alla selezione normale.

Se l’ultimo vincolo è meccanico, trascina lungo l’asola per cambiarne la posizione tra 0 e 100%, oppure orizzontalmente per cambiare l’angolo della vite o della camma di un grado per pixel. I GDL mostrati sono quelli residui **a parametro impostato**. La vite può quindi mostrare zero GDL ed essere azionata cambiando l’angolo. Per modificare un comando meccanico precedente riapri la relativa funzione.

## Catena chiusa

1. Inserisci un telaio e da 3 a 12 aste libere, ciascuna come solido distinto. Porta il cursore alla fine della storia.
2. Scegli **Assieme → Catena chiusa**, il numero di aste mobili e il piano XY, XZ o YZ. Seleziona due perni sul telaio, poi i due perni di ogni asta, in ordine di percorrenza dal primo perno del telaio al secondo.
3. Usa vertici o facce cilindriche con asse normale al piano. Se il pannello copre un perno, spostalo trascinandone il titolo. Il calcolo allinea le proiezioni dei perni nel piano e conserva la quota di ciascuna asta lungo la normale.
4. Regola gli angoli delle prime aste rispetto alla linea tra i perni del telaio. Le ultime due si posizionano automaticamente. **Altra configurazione di chiusura** cambia ramo. Al punto morto i due rami coincidono. Se la chiusura è impossibile, la conferma rimane disabilitata.
5. Con **Trascina componenti**, trascina orizzontalmente un’asta motrice per cambiarne l’angolo di un grado per pixel. Le ultime due aste comandano il primo angolo. Un solo **Annulla** ripristina il gruppo.

Con N aste mobili la catena ha N−2 angoli indipendenti in configurazione regolare. Un quadrilatero articolato ha tre aste mobili e un solo angolo motore. Mantieni disponibili tutti i risultati della catena senza lavorazioni successive o altri vincoli dipendenti per poterla azionare.

## Ambito e compatibilità

Per i vincoli singoli gli appoggi sono fissi durante il trascinamento. Il calcolo riguarda un componente mobile alla volta e segue la catena delle operazioni di assieme. Una lavorazione di modellazione interposta inizia un nuovo tratto della storia. Per spostare un corpo già vincolato che ha subito una lavorazione successiva, modifica la funzione di assieme nella storia.

I vincoli salvati nel formato 95 mantengono la posa diretta originale. Quando confermi una modifica o uno spostamento, lo stadio modificato usa il solver simultaneo fino al primo stadio precedente rimasto in modalità diretta, incluso. Il formato 96 salva anche la posa preferita nei gradi liberi. La rigenerazione la adatta ai riferimenti correnti.

Il filetto è un accoppiamento cinematico senza creazione dei fianchi. La camma è circolare, con eccentricità inferiore al raggio e contatto puntiforme. L’asola richiede i punti di fine corsa. Restano aperti le catene spaziali e i meccanismi con più anelli accoppiati, i profili di camma liberi, i rulli, le collisioni e il movimento indipendente dei membri di un sottoassieme nel padre.

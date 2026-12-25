# Verso della tangenza nelle superfici

Durante il comando, le frecce **azzurre** indicano G1 e quelle **ambra** G2. La lunghezza sullo schermo resta costante allo zoom. Un cerchio con un punto indica la direzione verso l'osservatore, una croce il verso opposto. Per distinguere due profili sovrapposti nella vista, ruotare il modello.

| Comando | Lettura delle frecce |
| --- | --- |
| Loft e Superficie rigata | Dal primo e dall'ultimo profilo verso la pezza. **Inverti normale** cambia il verso sul solo profilo interessato. Con appoggio su una faccia o su un piano, la freccia giace nel piano tangente locale. |
| Guide del Loft | Verso dalla prima all'ultima sezione, indipendente dal verso in cui è stata disegnata la guida. La condizione trasversale ha una propria freccia. |
| Riempimento | Proseguimento tangente della faccia adiacente sul bordo riconosciuto. La continuità specificata per la faccia prevale su quella comune. |
| Estendi superficie, anche fino a riferimento | In modalità lineare tangente, verso esterno dal bordo libero. |
| Modifica poli NURBS | Doppia punta attraverso il giunto tangente fra facce o sulla linea interna vincolata. Il verso è bilaterale perché il comando conserva un raccordo esistente. |

G0 e influenza nulla non producono frecce. Le frecce mostrano il **verso richiesto** in punti rappresentativi. Con influenza parziale, più guide o corrispondenze complesse la derivata finale può variare. Per controllare la continuità raggiunta usare le verifiche geometriche del comando. I simboli non cambiano la selezione, il modello o i dati salvati.

## Implementazione

Il viewport proietta campioni 3D del kernel come annotazioni temporanee condivise fra OpenGL e bgfx. Le direzioni normali usano la preparazione della costruzione, incluse le intersezioni delle guide. Per gli appoggi la direzione è proiettata localmente prima del fit. Riempimento usa lo stesso riconoscimento del bordo del risolutore. Modifica poli conserva le coordinate UV dei giunti e aggiorna le direzioni alla consegna dell'anteprima. Le linee collassate prive di verso univoco sono escluse. Le frecce sovrapposte sono diradate.

## Prove del 25 dicembre 2026

Build Linux Release in `forgecad-release`, eseguibile e runner ricompilati. Superate 25 prove CTest, 16 dell'app e 9 del kernel. Pannelli Qt offscreen e verifica del raster in memoria. Nessuna prova interattiva su desktop, Windows o macOS.

- Loft e Rigata con inversioni indipendenti, influenza nulla, G0, G1, G2, tangenze a facce inclinate e punta su piano.
- Guide di schizzo, catene e bordi in ordine misto, percorso inverso e aggiornamento asincrono.
- Riempimento con contatti espliciti ed ereditati, rimozione e aggiunta di appoggi, anteprima nuova e riusata.
- Estensione lineare e ritorno al prolungamento della stessa superficie.
- Giunti fra facce e interni, inclusa una sfera deformata. Verifica delle posizioni sulla geometria modificata e scomparsa passando a G0.

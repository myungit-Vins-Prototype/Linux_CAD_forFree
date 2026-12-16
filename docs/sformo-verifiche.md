# Sformo con cambi di topologia

## Prove riproducibili

Usare le unità del documento in millimetri. Per le prove sui solidi estrudere lungo Z e usare il piano XY come piano neutro, salvo dove indicato. Gli esempi sono definiti in [test_draft.cpp](../kernel/tests/test_draft.cpp).

| Prova | Geometria e selezione | Risultato da controllare |
|---|---|---|
| DraftSeparatedSolids | Due quadrati di lato 8 uniti da un ponte di larghezza 2 e lunghezza 6. Altezza 4, piano neutro a Z = −6, tutti i fianchi con tangente dell’angolo 0,2 | Il ponte si chiude a Z = −1, prima della base. Rimangono due solidi di uguale volume. Invertendo il verso e portando il piano a Z = 10 si ottiene lo stesso volume. |
| DraftConcaveNurbsSplit | Stesso ponte, un lato esterno NURBS, altezza 5 | A 22° con la base fissa il fianco si divide in due fasce. Con piano a Z = −6 e tangente 0,2 si ottengono due solidi. |
| DraftMovingSplineContact | Due fianchi opposti, uno spline cubico e uno razionale, altezza 5, tangente 0,3 | Una cresta comune e due regioni sulla base finale. Le normali orientate rispettano l’angolo su entrambi i lati della cresta anche invertendo il verso. |
| DraftDoubleSplineContact | Due fianchi di quarto grado con due colli, altezza 5, tangente 0,212 | Tre facce sulla base finale. La base iniziale mantiene il solido connesso. |
| DraftNeutralTurn | Lamina quadratica in U e lineare in V | La traccia si ripiega all’interno della lamina. La prova controlla cinque punti fissi, compreso il punto di inversione. |
| DraftNeutralSaddle | Pezza bilineare con quote alternate +1 e −1, anche con pesi razionali | Quattro estremi e nodo centrale restano sul piano. Otto facce condividono tracce e creste. Si verifica l’angolo in entrambi i versi. |
| DraftNeutralNetwork | Pezza biquadratica razionale con due radici per direzione | Le quattro intersezioni interne e gli otto estremi restano sul piano. Si ottengono 24 facce. |
| DraftObliqueNeutralNetwork | Quote normalizzate x² − k y², con k uguale a 1 oppure 0,5 | Le diagonali o le due rette oblique si incrociano nel punto centrale. Gli estremi possono coincidere con i vertici della pezza. |
| DraftExtrusionNeutralTouch e DraftParallelNeutralTouches | Estrusione di una spline con una o due radici doppie | Due oppure quattro facce. Le linee di tangenza restano fisse. Il segno incompatibile con la normale orientata viene rifiutato. |
| DraftSplineCapTouch e DraftDoubleSplineContact | Uno o due colli, altezza 5 e tangente 0,2 | A ogni tangenza corrisponde un vertice condiviso. Con il piano esterno, le varianti passanti producono due e tre solidi rispettivamente. |
| DraftSplineCapBores | Due fori di raggio 0,3 ai lati del collo | Una volta divisa la base finale, ciascuna regione ha un solo foro. |
| DraftRotatedSplineThreshold | Profilo simmetrico, altezza 5, avanzamento da 0,99 a 1,01, asse Z e asse (1,2,3), entrambi i versi | Su 44 combinazioni il volume decresce con l’angolo e rimane invariato con la posa. A quota di contatto la base passa da una a due regioni. |
| DraftUnequalNecks | Piano a Z = −62,5 e tangente 0,016 | Un collo si chiude prima della prima base e uno durante lo sformo. Due solidi, undici facce anche invertendo il verso e specchiando il profilo. |
| DraftBoreThroughSplineRidge | Foro cilindrico centrale o decentrato e fianchi spline opposti | Il foro incontra la nuova cresta. Rimane una parete riconducibile al foro originale in entrambi i versi di estrazione. |
| DraftNestedProfiles | Profilo esterno misto spline e NURBS con foro circolare, foro misto o due fori circolari | Un foro può aprirsi sulla parete curva. Due fori in espansione possono produrre una sola apertura. |
| DraftThreeObliqueLines | Quota (x − c)(y² − x²/4), c uguale a 0 oppure 0,35 | Tre rette incidenti in un punto generano 12 facce. Con tre incroci distinti le facce sono 18. |
| DraftCircularNeutralBowl | Paraboloide con sezione neutra di raggio 2 e proiezione 8 × 6 | In entrambe le concavità il cerchio resta invariato. L’area è 48 diviso il seno dell’angolo. |
| DraftRevolvedNurbs | Asse inclinato, meridiano spline o NURBS, giri di 360°, 90° e −270° | Su lamina e solido cavo, il raggio originale alla quota neutra e l’angolo sulle pareti vengono verificati nei due versi. Il comando rifiuta l’inversione dei bordi della base. |
| DraftRevolvedBranches | Meridiano NURBS ad arco con due paralleli neutri | Due fasce coniche condividono una cresta circolare anche nei settori. Si conservano i riferimenti di origine. |
| DraftRevolvedTangent e DraftRevolvedArc | Meridiano tangente al piano, oppure arco sferico o toroidale tra due paralleli | La tangenza resta la cresta comune. Gli archi trasversali conservano il raggio neutro. |

La prova Qt **forgecad_draft_tests** usa il pannello **Sformo** e il comando **Tutti i fianchi**. Per la separazione crea lo schizzo a Z = 6, estrude di 5 e applica 11°. Salva il PRT, lo riapre senza cache e controlla che i due risultati siano solidi distinti con le rispettive identità. Per il foro sulla NURBS usa una circonferenza di raggio 0,5 centrata in (5, 0,8), estrude di 5 e applica 10° a tutti i fianchi. Dopo la riapertura verifica la presenza del cono e della parete spline e il contorno unico della base superiore.

## Criteri e limiti

- [fk_draft_collision.cpp](../kernel/fk_draft_collision.cpp) tratta i contatti tra due fianchi spline sul contorno esterno. Per le creste sulla stessa base usa l’avanzamento medio normalizzato dei due parametri. Per quelle passanti abbina gli intervalli sui due fianchi e segue la quota. Verifica entrambe le curve UV contro il bordo 3D. Una sovrapposizione estesa o una confluenza ambigua possono impedire la costruzione.
- [fk_draft_contact.cpp](../kernel/fk_draft_contact.cpp) estrae i contorni passanti delle estrusioni a basi piane, inverte le pareti interne e applica lo sformo con il segno opposto al volume del foro. Se i contorni delle basi si incontrano o perdono il loro annidamento, sottrae i volumi e compone la genealogia. Restano necessari contorni chiusi, tagli booleani validi e almeno una porzione di entrambe le basi.
- [fk_draft_revolution.cpp](../kernel/fk_draft_revolution.cpp) richiede assi paralleli alla direzione di estrazione, bordi circolari e, per i settori, chiusure radiali. Il calcolo a più fasce usa meridiani di rivoluzione non periodici. Non tratta superfici chiuse prive di paralleli di estremità, assi obliqui rispetto alla direzione di estrazione o raccordi arbitrari tra fianchi.
- [fk_draft_sections.cpp](../kernel/fk_draft_sections.cpp) riconosce quote omogenee separabili in un prodotto di due funzioni e controlla che le tracce e i bordi proiettati siano rettilinei. Per le reti di rette oblique verifica la proporzionalità della quota al prodotto delle distanze con segno dalle rette su ogni campata. Le facce della rete hanno normali distinte lungo le creste. Per le sezioni circolari di un paraboloide verifica la legge quadratica sulla superficie prima di ricostruire i bordi sul cono. La costruzione delle reti rettilinee richiede un contorno rettangolare in UV con proiezione regolare. Non copre diramazioni curve arbitrarie o porzioni interamente coincidenti con il piano neutro.
- In [fk_draft_front.cpp](../kernel/fk_draft_front.cpp) il calcolo segue il profilo anche tra il piano neutro esterno e la base iniziale. Il documento salva l’indice di ciascuna componente. Se il ricalcolo elimina una componente richiesta, la funzione segnala che manca. Una modifica che cambia l’ordine delle componenti richiede una verifica dei riferimenti.

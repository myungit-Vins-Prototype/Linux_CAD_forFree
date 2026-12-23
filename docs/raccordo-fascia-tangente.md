# Raccordo su una fascia di superfici tangenti

23 dicembre 2026 · ForgeCAD Release Linux

## Bottle2

Con Raccordo 9 da 3 mm già presente, scegliere **B8:E1**, abilitare la propagazione tangente e impostare **5 mm**. Il contorno completo comprende E1 ed E0. La selezione esplicita di entrambi produce la stessa costruzione. Il modello rimane una lamina.

Prima della modifica il calcolo si interrompeva nella ricerca delle sezioni. Anche provando R5 subito dopo Cucitura 8, prima del raccordo da 3 mm, il contatto usciva dal loft. Nel modello con R3 la curva di contatto passa dal loft alle superfici tangenti del raccordo esistente, poi torna sul loft. Seguire solo la coppia di facce del vecchio bordo porta fuori dalla parte utilizzabile del fianco.

## Costruzione

Dopo i tentativi ordinari, `kernel/fk_blend_surface.cpp` e `kernel/fk_blend_band.cpp` ripartono dalla lamina originale. Il nuovo percorso considera un anello convesso a raggio costante, con appoggio comune cilindrico o di rivoluzione e fianchi B-spline. La propagazione e la selezione degli spigoli restano quelle del comando Raccordo.

1. Sui bordi dei fianchi si cerca dove la sfera di centro P − R n(P) tocca l’appoggio comune. Si attraversano soltanto le cuciture tangenti raggiunte dal contatto.
2. Sulla singola pezza la coordinata U del fianco guida il calcolo delle sezioni fra i due attraversamenti. Il risolutore uguaglia i centri sui due supporti traslati e controlla la regolarità degli offset. Sulle sezioni circolari razionali di un raccordo precedente si ricava la normale radiale da corda e freccia, verificandola contro il supporto. Questo evita di amplificare le discontinuità numeriche delle derivate longitudinali ai nodi ravvicinati.
3. I due lati della cucitura devono concordare sullo stesso arco. Si rifilano i bordi mantenuti, si ricostruisce il contorno sull’appoggio comune e si dichiarano le origini delle nuove facce, dei bordi e dei vertici. Prima di accettare il risultato si verificano curve UV, orientamento, normali e validità del corpo, incluso il controllo fra contorni.

La costruzione richiede una sola entrata e una sola uscita sul contorno di ciascun fianco attraversato. Sono esclusi fianchi consumati interamente, transizioni multiple sulla stessa faccia e cambi di appoggio attraverso spigoli vivi. Le verifiche campionate di tangenza e di appartenenza alle facce non dimostrano l’assenza globale di autointersezioni. Le tolleranze del kernel restano invariate.

## Verifiche

Sulla copia del documento, `CadViewport::createBlend` con E1 e con E1+E0 ha creato Raccordo 10. Verificati Annulla, Ripeti e riapertura dalla sola definizione, con ricostruzione delle 18 facce e dei 36 spigoli. Nessun errore di `checkBody` con controllo dei contorni, nessuna faccia esclusa dalla triangolazione. Prova Qt offscreen. Il file originale aperto è rimasto identico byte per byte.

Sulle cinque nuove pezze sono state valutate 28.835 sezioni, includendo i nodi condivisi per ciascun intervallo. Il centro viene ricavato da tre punti della sezione e la distanza controllata in cinque posizioni. Scarto massimo campionato da 5 mm pari a 1,04 × 10⁻⁹ mm, da 3 mm sulle quattro superfici preesistenti pari a 1,55 × 10⁻⁹ mm, arrotondando per eccesso. Differenza massima campionata fra le normali unitarie sui bordi delle nuove pezze pari a 2,0 × 10⁻⁷.

Il test `BlendCrossesTangentBand` in `kernel/tests/test_blend_transitions.cpp` costruisce in memoria un anello separato da una cucitura ondulata. Verifica entrambi i bordi di partenza, il raggio, la genealogia, la triangolazione, il rifiuto di una selezione incompleta e di un raggio eccessivo nel nuovo percorso, oltre all’integrità della sorgente.

Build Release Linux aggiornata. Superate 15 suite CTest su 15, incluse le verifiche di anteprima e cronologia e i 638 casi del runner generale del kernel. Mappa verificata in entrambi i versi, 979 file e 14.633 relazioni.

## Due raccordi separati nella stessa operazione

Su una copia successiva di Bottle2, B8:E1 e B8:E6 riuscivano separatamente a 5 mm. Insieme falliva la ricerca della sezione. In `fk_blend.cpp` i raccordi a raggio costante raggruppano le selezioni per vertici condivisi dopo l'eventuale propagazione tangente. Ogni gruppo riparte dai suoi spigoli selezionati e sceglie il proprio metodo. Il passaggio successivo accetta soltanto un discendente dichiarato e univoco senza fusione. La composizione delle storie è pubblicata a operazione completa. Se i gruppi interferiscono resta il tentativo simultaneo sul corpo iniziale. Smussi e chiusure tangenti mantengono i percorsi precedenti.

Dopo E1 con il suo tangente E0, E6 diventa E9. Con entrambe le selezioni in un solo Raccordo 10, anche in ordine inverso, verificati 20 facce, 41 spigoli, Annulla, Ripeti, controllo dei contorni, triangolazione e riapertura senza cache. Sette nuove pezze, 33.955 sezioni misurate come sopra, scarto massimo da R5 inferiore a 1,04 × 10⁻⁹ mm. `BlendDisjointBandAndCap` usa una lamina costruita in memoria con una fascia e un fondo. Il modello di prova è rimasto fuori dal progetto.

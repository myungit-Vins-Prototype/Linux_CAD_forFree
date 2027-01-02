# Riscontri di disegno del 2 gennaio

## Appoggio dello schizzo

Il raggio di selezione può avere direzione non unitaria. Si usa il suo parametro per ricostruire il clic e proiettarlo sul piano. Il sistema di coordinate dello schizzo conserva l’origine e gli assi precedenti. In apertura con geometria e alla ricostruzione il rinnovo del contorno verifica il nome. Se il punto proiettato è esterno, cerca un punto interno e lo riclassifica prima di memorizzarlo. Non modifica gli altri riferimenti alle facce.

Linux Release, copia di EndHousing della verifica indipendente. Con appoggio originario ambiguo restano due errori. Per scegliere esplicitamente la porzione voluta usare **Cambia piano di riferimento** su Schizzo 8. La prova appoggio_faccia_divisa conferma spostamento nullo di origine e asse X. Clic su F0 e F1, identità del contorno presente, Estrusione 10 con 42 facce, zero errori dopo riapertura e con Estrusione 9 a −31,5 e −38,5 mm.

## Tasche alla stessa quota sul toro

Su EndHousing, stadio 13, F52, una sonda locale ha contato 292 vertici e 278 triangoli iniziali in Media. Servivano 290 triangoli. La triangolazione generica scavalcava campioni quasi allineati. Le diagonali rimaste con un solo vicino sfuggivano al raffinamento. I primi triangoli non erano ancora invertiti. Ora si controllano il numero di triangoli incluse le isole interne e il segno delle aree in UV. In caso di errore si ripete il taglio delle orecchie controllando tutti i vertici anche lungo le diagonali. Se il secondo tentativo è incompleto la faccia viene segnalata tra i fallimenti.

Linux Release, mesh_toro_tasche con la copia EndHousing_rivoluzione13, da 10 a 0 anomalie su 40, 40 mesh prodotte. Test in memoria con tre tasche alla stessa quota e sottrazione cilindrica su un settore di rivoluzione, 20 coppie angolo/freccia. Tessellate 16/16. Nessun intervento sulla booleana.

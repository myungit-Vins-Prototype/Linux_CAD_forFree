# Riscontri di disegno del 2 gennaio

## Appoggio dello schizzo

Il raggio di selezione può avere direzione non unitaria. Si usa il suo parametro per ricostruire il clic e proiettarlo sul piano. Il sistema di coordinate dello schizzo conserva l’origine e gli assi precedenti. In apertura con geometria e alla ricostruzione il rinnovo del contorno verifica il nome. Se il punto proiettato è esterno, cerca un punto interno e lo riclassifica prima di memorizzarlo. Non modifica gli altri riferimenti alle facce.

Linux Release, copia di EndHousing della verifica indipendente. Con appoggio originario ambiguo restano due errori. Per scegliere esplicitamente la porzione voluta usare **Cambia piano di riferimento** su Schizzo 8. La prova appoggio_faccia_divisa conferma spostamento nullo di origine e asse X. Clic su F0 e F1, identità del contorno presente, Estrusione 10 con 42 facce, zero errori dopo riapertura e con Estrusione 9 a −31,5 e −38,5 mm.

## Tasche alla stessa quota sul toro

Su EndHousing, stadio 13, F52, una sonda locale ha contato 292 vertici e 278 triangoli iniziali in Media. Servivano 290 triangoli. La triangolazione generica scavalcava campioni quasi allineati. Le diagonali rimaste con un solo vicino sfuggivano al raffinamento. I primi triangoli non erano ancora invertiti. Ora si controllano il numero di triangoli incluse le isole interne e il segno delle aree in UV. In caso di errore si ripete il taglio delle orecchie controllando tutti i vertici anche lungo le diagonali. Se il secondo tentativo è incompleto la faccia viene segnalata tra i fallimenti.

Linux Release, mesh_toro_tasche con la copia EndHousing_rivoluzione13, da 10 a 0 anomalie su 40, 40 mesh prodotte. Test in memoria con tre tasche alla stessa quota e sottrazione cilindrica su un settore di rivoluzione, 20 coppie angolo/freccia. Tessellate 16/16. Nessun intervento sulla booleana.

## Strisce e raccordi toroidali

Il raffinamento non può spezzare un lato imposto dal bordo condiviso. Con una freccia globale paragonabile all’altezza della striscia, il campionamento iniziale poteva già rendere impossibile seguirne la curvatura. Ora per entrambi i lati del bordo si usa il minimo tra la freccia richiesta e quella dell’arco meridiano di angolo dato, pari a 2r sin²(angolo/4). Si considerano i due vicini anche quando si visualizza una sola faccia. La soglia di controllo sull’area della mesh è il 5% dell’area integrata dalla B-rep. Una faccia incoerente viene contata tra quelle fallite.

Linux Release, Girante_Doppia, Unione 6, F33–F38. Scarto massimo campionato a metà di ogni lato e nel baricentro di ogni triangolo. Le tre prove dedicate con le frecce indicate danno gli stessi risultati delle qualità del visualizzatore.

| Qualità | Limite in mm | Scarto in mm prima | Scarto in mm dopo | Area mesh / esatta dopo |
| --- | ---: | ---: | ---: | ---: |
| Bassa | 0,91 | 1,943 | 0,08378 | 0,995628 |
| Media | 0,23 | 0,487 | 0,02282 | 0,999138 |
| Alta | 0,045 | 0,030 | 0,00461 | 0,999821 |

EndHousing, Rivoluzione 13. F46 ha rapporti 1,003263, 1,001490 e 0,999839. F52 ha rapporti 0,999291, 0,999851 e 0,999621. Volume 1 826 669,482599801 mm³, zero errori con gli incroci tra facce e tra contorni attivi.

La prima scansione delle copie ha evidenziato altri due casi.

- Bicchiere aveva cinque scarti in Media fino a 0,01997 mm contro 0,01927 mm. I punti medi dei lati erano corretti. Su un toro a doppia curvatura occorre verificare anche il baricentro 3D del triangolo alla convergenza e inserire il punto di superficie corrispondente al baricentro UV.
- Hook, stadio di indice 14, F180 e F181. La scorciatoia sui segmenti corti rispetto alla freccia accettava un arco di 90° senza verificare le normali. In Bassa il controllo di area ha segnalato due facce con rapporto 0,889615. Verificando anche l’angolo, entrambe sono a 0,995112, scarto massimo campionato 0,0921 mm.

Test in memoria TessellateTorusCentroids, TessellateTorusSmallFillet e TessellateNarrowTorusStrip, insieme a TessellateTorusLevelPockets. Gruppo Tessellate 19/19. I controlli discreti non costituiscono un limite matematico continuo sull’intera superficie.

### Scansione delle copie

Tutti i 37 PRT della raccolta sono stati aperti e rigenerati senza errori nominali, con la geometria salvata disponibile dove presente. La scansione percorre tutti gli stadi con B-rep e richiede le sole facce toroidali in Bassa, Media e Alta. Il limite viene calcolato con meshDeflection sulla diagonale dell’indice delle facce. Nei 16 modelli con tori si contano 413 coppie stadio e faccia, 1 239 mesh e 4 465 826 triangoli. Zero facce fallite, zero inversioni rispetto alle normali e nessuno scarto campionato oltre il limite. Rapporti di area da 0,973230 a 1,005171. In questa raccolta EndHousing è allo stadio 13. Il file con Schizzo 8 ambiguo è una prova separata.

Una verifica successiva ha individuato in Cad_Example una versione di EndHousing arrivata a Estrusione 17, con impronta iniziale c6bbcb85. Una nuova copia verificata col runner finale ha 17 lavorazioni senza errori, 16/16 variazioni ±3% valide, 138 mesh toroidali senza anomalie e volume finale 1 353 118,9881 mm³. Queste prove sono riportate separatamente per evitare di contare due volte lo stesso modello.

## Filettature e variazioni

Il [rapporto sulle filettature](filettatura.md) descrive i controlli di spazio, la scelta della direzione, il profilo e il formato 114. La prova filettatura_limiti ora restituisce 16 solidi validi. Per i vecchi file e i passanti curvi singoli valgono i limiti indicati nel rapporto.

### Ripetizione della verifica indipendente

189 prove su copie. La versione di Piastra del 2 gennaio ha impronta iniziale 471fe5f4 e Raccordo 6 da 0,4 mm. La ripetizione del CSV usa Girante_Doppia con impronta a7d96764 come specificato dal file di prova. Il controllo aggiuntivo al −3% usa la versione più recente 203a3d03. Le due esecuzioni del CSV hanno restituito identico esito riga per riga. Le 51 prove appena aperte sono state ripetute registrando anche l’esito di updateBody. In caso di rifiuto la modifica non viene applicata e il documento può restare privo di errori.

| Campione | Prove | Riuscite | Con errori | Modifiche rifiutate |
| --- | ---: | ---: | ---: | ---: |
| Dopo ricostruzione, esclusa Piastra | 120 | 89 | 31 | 0 |
| Appena aperto, esclusa Piastra | 38 | 34 | 3 | 1 |
| Piastra dopo ricostruzione | 18 | 12 | 6 | 0 |
| Piastra appena aperta | 13 | 10 | 2 | 1 |

I 31 casi includono 10 guide che non incontrano una sezione di loft. In apertura i tre errori iniziano in Esercizio269, Raccordi 18 e 17, e Testata, Raccordo 7. La prova 111 su Testata è inoltre respinta. I problemi residui riguardano anche raccordi, riferimenti, spessore, riempimento e cucitura. Non sono state introdotte sostituzioni di riferimenti per vicinanza.

Su Piastra le prove 78, 82, 84 e 92 si fermano a Raccordo 6. La 81 perde una selezione di Raccordo 5. La 89 perde il riferimento al bordo di Estrusione 3 nello Schizzo 3. In apertura rimangono errori per 78 e 82, mentre la 84 viene rifiutata. Una scansione locale fra +1% e +8% ha già fallito a 0,404 mm. Il raggio nominale resta 0,400 mm. Nessuna riduzione automatica del raggio.

### Distanze libere al ±3%

L’audit separato verifica la rigenerazione dei 37 modelli, 1 367 lavorazioni, con calcolo delle masse disabilitato. 174 modifiche su 182 senza errori, nessuna respinta. I primi errori delle otto varianti aperte sono i seguenti.

- Esercizio269, Estrusione 2 e 6 al +3%, incrocio dei contorni nel Raccordo 18.
- PompaGhisa, Estrusione 7 in entrambe le direzioni, contorno aperto per Estrusione 13. Confermato anche con il runner finale.
- exhaustMainfold, Estrusione 3 al +3% e 14 al −3%, Raccordo 45 supera E39.
- Valvola_recuperata, Estrusione 1 al −3% e 2 al +3%, filetto passante da 8 mm più lungo della parte disponibile. In memoria, con profondità **Tutto** sul passante M16, le 20 prove del modello riescono. I volumi nominali dei 20 stadi con corpo coincidono alle nove cifre significative stampate. La scelta sulla profondità resta dell’utente.

Girante_Doppia, Estrusione 2 al −3%, zero errori appena aperta e dopo rigenerazione. Le sonde non scrivono sui documenti originali.

### Ciotola

La copia originale senza geometria salvata produce 43 errori. Il primo è la fine del ponte di Schizzo 3D 1, con il riferimento ambiguo `E(|f4:side.L1)`. Con i 49 corpi salvati disponibili la ricostruzione riesce. Dopo il salvataggio su un nuovo percorso e la riapertura con cache disabilitata risultano zero corpi precaricati e zero errori. È un recupero su copia e richiede ancora la geometria integra della sorgente per il primo passaggio.

### Materiale locale

In `forgecad-release/verifica-disegno-02-01/`, esclusa da Git, si trovano `Ciotola_rigenerata.prt`, `variazioni-02.csv`, `tori.csv`, il rapporto delle prove ±3% e gli esiti delle sonde. Nessun esempio viene versionato.

## Integrazione Linux Release

Compilazione completa di applicazione e test. Nella prima esecuzione nove test di workspace e revisione hanno fallito, incluso un arresto del test di recupero catalogo. Nella cartella temporanea era già presente un workspace padre in /tmp/.forgecad. La ricerca del workspace risale le directory. I dati della prova di catalogo volutamente corrotto si sono quindi trovati in uno spazio condiviso. I residui prodotti da CTest sono stati separati conservando il marcatore di workspace esistente. Resta opportuno isolare TMPDIR dai workspace reali quando si ripetono queste prove.

I nove test ripetuti in una directory temporanea dedicata sono passati. La seconda esecuzione completa nello stesso ambiente isolato ha dato 340 superati e un test OpenGL saltato in modalità offscreen. Il test forgecad_overlay_uniform_tests è passato separatamente con QT_QPA_PLATFORM=xcb. Gruppo generale del kernel 743/743. Invariati i test preesistenti di geometria e i criteri di accettazione. Mappa rigenerata e verificata con --check, 1 070 file e 16 265 relazioni. Controllate le chiamate entranti e uscenti rispetto agli include. Non provati macOS, Windows o il puntamento manuale sul desktop.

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

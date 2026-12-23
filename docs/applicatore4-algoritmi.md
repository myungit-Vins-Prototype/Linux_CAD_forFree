# Applicatore4 in Documenti · Come il kernel sceglie il calcolo

23 dicembre 2026. Si riparte dalla [versione con mediana di 2,375 s](velocita-applicatore4-documenti.md). Ho lavorato su una copia di `Documenti/File_Esempio/Applicatore4.prt`, senza modificare il file, il formato PRT o il codice TPMS. La versione sul Desktop è esclusa.

**Mediana di 2,088 s e minimo osservato di 2,038 s** per il ricalcolo completo con preparazione della vista. Nella stessa sessione la build di partenza ha impiegato 2,426 s di mediana. Il risparmio è di 337 ms (13,9%), calcolato prima degli arrotondamenti. Rispetto alla mediana della sessione precedente di 2,375 s la riduzione è del 12,1%. Il minimo indica la prova più rapida su questa macchina.

Il guadagno più grande è su Sweep 4, da 379 a 225 ms. Raccordo 22 e Rivoluzione 19 rimangono i costi maggiori, rispettivamente 390 e 331 ms. Differenza 6 passa da 175 a 176 ms, entro la dispersione delle prove. Ripetizione 5 rimane a 17 ms. Ogni esecuzione aggiornata ha impiegato meno tempo complessivo della più rapida della build iniziale.

## Cosa determina la scelta

Le regole sono scritte nel kernel. Dipendono dal tipo geometrico, dalla forma della rete, dai limiti di errore e dal lavoro da distribuire. I confronti cronometrici servono in sviluppo per scegliere le strategie. In uso il CAD applica direttamente le regole, senza addestramento o gare di velocità a ogni ricostruzione. Il nome del documento e il numero della funzione non intervengono.

### Sweep 4

1. [Il generatore della sweep](../kernel/fk_sweep.cpp) esamina ogni tratto del percorso. Senza torsione aggiunta, una retta ammette una traslazione e un arco di cerchio ammette una rotazione con orientamento diverso da `Fixed`. Negli altri casi usa il trasporto generale. La traccia di questo documento conferma il percorso generale.
2. [La verifica delle teste](../kernel/fk_sweep_caps.cpp) confronta la superficie laterale con ciascuna testa. U segue il profilo e V il percorso. Nella sweep misurata tre reti hanno 2 × 771 poli e una ha 7 × 771 poli. Tagliare presto in U duplicava il lavoro su numerosi tratti di percorso lontani dalla testa.
3. Con almeno otto volte più poli in V che in U e almeno dieci livelli di profondità ammessi, i primi quattro livelli dividono in V. Al centro si alternano gli assi, negli ultimi quattro si recuperano le divisioni in U. La griglia massima rimane la stessa. Sulle altre reti si alternano gli assi fin dall’inizio.
4. La scelta dell’asse è un criterio di efficienza. Ogni regione deve ancora superare il controllo di separazione o di contatto consentito sul bordo. Esauriti i limiti senza prova, il controllo restituisce `Unresolved` e la costruzione non viene accettata. Cambiando ordine, a parità di budget, può cambiare la profondità raggiunta su altri modelli.

Una prova strumentata a parte ha cambiato soltanto l’ordine dei tagli rispetto al kernel aggiornato. In entrambi i casi sono state certificate entrambe le teste.

| Verifica sulle due teste | Alternanza originaria | Priorità iniziale a V |
|---|---:|---:|
| Celle conteggiate | 164 + 6.132 = 6.296 | 36 + 404 = 440 |
| Visite conteggiate | 3.571 + 125.363 = 128.934 | 709 + 8.117 = 8.826 |
| Profondità massima osservata | 17 | 13 |

Il calo del 93% delle celle riguarda questo controllo. Il tempo della sweep comprende anche la costruzione, le curve di rifilo e la verifica delle superfici. In [quest’ultima verifica](../kernel/fk_sweep_surface_validation.cpp) la suddivisione di de Casteljau riusa la riga di lavoro per la metà destra ed evita la griglia dei pesi unitari per i numeratori delle derivate. Il tetto passa da 8 a 16 worker, entro le risorse disponibili e quelle riservate alla lavorazione. Restano il limite di memoria e il ripiego seriale se il budget ripartito non basta.

### Raccordi e rifili UV

[Il calcolo delle curve sulla faccia](../kernel/fk_pcurve.cpp) cerca prima una rappresentazione esatta, ad esempio la proiezione sul piano o una relazione affine fra il parametro del bordo e le coordinate UV. Verifica lo scarto in 3D. Se necessario, inverte i punti a partire dal centro e costruisce una cubica di Hermite, raffinando dove lo scarto lo richiede. Se il fit fallisce, il kernel può provare una spezzata UV sulle superfici prive di poli. Anche questo risultato deve superare la verifica dello scarto. Le misure a campioni hanno la stessa densità di prima e non costituiscono una prova continua su tutto il bordo.

Quando è disponibile un gruppo di lavoro e curva e superficie sono B-spline native, da 257 parametri le due inversioni di Newton procedono dal centro in direzioni opposte. Ogni lato conserva la sequenza originale dei punti. Fra 256 e 16.384 intervalli il fit cubico può distribuirsi a blocchi di 64. I blocchi condividono il limite di 16.384 chiamate di raffinamento e si ricompongono in ordine di parametro. Nel controllo su tre B-spline native si evita di rivalutare un estremo appena misurato solo quando il parametro coincide, compreso il segno dello zero.

La traccia del ricalcolo ha contato **311 soluzioni esatte e 168 cubiche** nel calcolo dei rifili delle facce. Il fit a blocchi si è attivato 86 volte. Nessun tentativo lineare in questa esecuzione. Questi contatori descrivono le chiamate complessive e comprendono anche lavorazioni diverse dai raccordi.

### B-spline e proiezioni nelle booleane

- [Basi B-spline](../kernel/fk_bspline_basis.cpp). Da 32 poli, ogni thread conserva un suggerimento sull’ultimo intervallo. Lo verifica sui nodi correnti, prova i successivi più probabili e torna alla ricerca binaria se serve. L’intervallo include l’estremo sinistro ed esclude il destro, così i nodi multipli mantengono il verso corretto. Per gradi da 2 a 5, valori e prime derivate usano un percorso specializzato quando il tratto è Bézier. Gli altri casi conservano le ricorrenze esistenti.
- [Polinomi di Bernstein](../kernel/fk_bernstein.cpp). Durante le proiezioni, la bisezione riusa memoria locale fino al grado 32. Entro lo stesso grado complessivo i coefficienti binomiali del prodotto sono tabulati esattamente. Per gradi superiori resta il calcolo dinamico. L’elevazione di grado procede a ritroso con una sola allocazione. Restano invariati ordine delle somme, criterio di arresto e tolleranze.
- Ho scartato il riuso dei figli delle pezze nella ricerca dei semi di intersezione. L’esperimento non dava un vantaggio ripetibile su Differenza 6 e richiedeva memoria aggiuntiva.

## Come leggere le misure

Cinque processi per versione, in sequenza alternata, sulla stessa CPU Intel Xeon W-10885M. La tabella usa la mediana dei cinque tempi di ogni versione. La colonna percentuale viene omessa sotto 10 ms iniziali. Le singole lavorazioni possono sovrapporsi e i loro tempi non vanno sommati. Il totale principale comprende la rigenerazione e la preparazione della mesh visibile, esclude la lettura del file e il primo fotogramma a schermo. Le impronte sono calcolate a cronometro fermo. Le build temporanee strumentate per i contatori sono escluse.

```sh
QT_QPA_PLATFORM=offscreen QT_QPA_OFFSCREEN_NO_GLX=1 QT_STYLE_OVERRIDE=Fusion \
FORGECAD_PROFILE=1 FORGECAD_EAGER_MESH=0 FORGECAD_GPU_BROAD_PHASE=0 CUDA_VISIBLE_DEVICES=-1 \
forgecad-release/forgecad_view_tests --document-mesh-benchmark "$copia" --rebuild
```

## Tempi per lavorazione

| Lavorazione o misura | Prima, cinque prove (s) | Dopo, cinque prove (s) | Mediana prima (s) | Mediana dopo (s) | Variazione |
|---|---:|---:|---:|---:|---:|
| Lettura e ricalcolo | 2,399 · 2,426 · 2,393 · 2,792 · 2,454 | 2,075 · 2,120 · 2,038 · 2,089 · 2,120 | 2,426 | 2,089 | −13,9% |
| Ricalcolo e preparazione vista | 2,398 · 2,426 · 2,392 · 2,791 · 2,454 | 2,074 · 2,119 · 2,038 · 2,088 · 2,119 | 2,426 | 2,088 | −13,9% |
| Raccordo 22 | 0,433 · 0,439 · 0,435 · 0,558 · 0,450 | 0,387 · 0,390 · 0,390 · 0,389 · 0,392 | 0,439 | 0,390 | −11,2% |
| Rivoluzione 19 | 0,384 · 0,362 · 0,355 · 0,500 · 0,380 | 0,324 · 0,331 · 0,328 · 0,337 · 0,340 | 0,380 | 0,331 | −12,9% |
| Sweep 4 | 0,379 · 0,380 · 0,379 · 0,370 · 0,375 | 0,239 · 0,246 · 0,199 · 0,217 · 0,225 | 0,379 | 0,225 | −40,6% |
| Raccordo 23 | 0,249 · 0,256 · 0,246 · 0,313 · 0,256 | 0,217 · 0,222 · 0,224 · 0,224 · 0,225 | 0,256 | 0,224 | −12,5% |
| Differenza 6 | 0,167 · 0,175 · 0,167 · 0,219 · 0,181 | 0,176 · 0,178 · 0,162 · 0,174 · 0,185 | 0,175 | 0,176 | +0,6% |
| Raccordo 20 | 0,158 · 0,176 · 0,179 · 0,175 · 0,175 | 0,144 · 0,144 · 0,144 · 0,162 · 0,161 | 0,175 | 0,144 | −17,7% |
| Raccordo 17 | 0,105 · 0,105 · 0,103 · 0,098 · 0,097 | 0,102 · 0,097 · 0,099 · 0,092 · 0,100 | 0,103 | 0,099 | −3,9% |
| Raccordo 14 | 0,080 · 0,077 · 0,077 · 0,076 · 0,079 | 0,073 · 0,074 · 0,074 · 0,074 · 0,073 | 0,077 | 0,074 | −3,9% |
| Estrusione 16 | 0,068 · 0,070 · 0,071 · 0,079 · 0,077 | 0,061 · 0,074 · 0,061 · 0,067 · 0,062 | 0,071 | 0,062 | −12,7% |
| Raccordo 16 | 0,055 · 0,057 · 0,055 · 0,056 · 0,058 | 0,051 · 0,051 · 0,051 · 0,049 · 0,051 | 0,056 | 0,051 | −8,9% |
| Rivoluzione 9 | 0,054 · 0,063 · 0,054 · 0,071 · 0,055 | 0,050 · 0,061 · 0,051 · 0,050 · 0,051 | 0,055 | 0,051 | −7,3% |
| Raccordo 15 | 0,054 · 0,055 · 0,055 · 0,055 · 0,055 | 0,052 · 0,053 · 0,052 · 0,052 · 0,052 | 0,055 | 0,052 | −5,5% |
| Raccordo 13 | 0,047 · 0,048 · 0,050 · 0,045 · 0,049 | 0,045 · 0,045 · 0,045 · 0,046 · 0,045 | 0,048 | 0,045 | −6,2% |
| Estrusione 11 | 0,044 · 0,048 · 0,047 · 0,046 · 0,047 | 0,041 · 0,040 · 0,040 · 0,040 · 0,041 | 0,047 | 0,040 | −14,9% |
| Ripetizione 5 | 0,017 · 0,017 · 0,017 · 0,024 · 0,017 | 0,017 · 0,017 · 0,017 · 0,017 · 0,016 | 0,017 | 0,017 | +0,0% |
| Raccordo 24 | 0,015 · 0,015 · 0,015 · 0,015 · 0,015 | 0,014 · 0,014 · 0,014 · 0,014 · 0,014 | 0,015 | 0,014 | −6,7% |
| Lettura | 0,001 · 0,001 · 0,001 · 0,001 · 0,001 | 0,001 · 0,001 · 0,001 · 0,001 · 0,001 | 0,001 | 0,001 | — |
| Rivoluzione 1 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 3 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Elica 2 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |
| Piano 1 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 · 0,000 · 0,000 · 0,000 · 0,000 | 0,000 | 0,000 | — |

## Verifiche

- Modello di 11.594 byte, SHA-256 `6045d8ee94c11ca98fb387d0fd26fbe0e2b6effc089e1108359e5bf7522174ea`.
- Casi aggiunti in memoria per intervalli con nodi multipli e vettori modificati, equivalenza di nodi e poli fra fit seriale e a blocchi, contatto interno o passaggio libero su una superficie allungata e limite di profondità.
- Prova numerica separata, con seme fisso 975419. Confrontati 60.000 parametri di B-spline di dieci gradi fra 1 e 64 e 1.000 coppie di polinomi di Bernstein. I 22.629.656 byte di intervalli, basi, prime derivate, coefficienti, radici e valutazioni coincidono con la versione precedente.
- Le impronte SHA-256 dei 17 corpi B-Rep e della mesh visibile di 109.752 triangoli coincidono in tutte le dieci prove. Sono state ricalcolate le 20 voci, senza corpi o mesh caricati dalla cache, errori o stadi rinviati.
- Anche le copie di Fionda, exhaustMainfold e SurfaceModellingExample219 conservano tutte le impronte di riferimento delle B-Rep (rispettivamente 16, 38 e 28) e delle mesh visibili. Su questi tre documenti ho controllato la geometria. Le prove sono state eseguite durante la compilazione e non misurano il guadagno di velocità.
- Release compilata per applicazione e runner. Superati 635/635 test del kernel e 82/82 test CTest selezionati. Vista architetturale rigenerata e verificata, con controllo delle descrizioni e di dieci relazioni di chiamata in entrambi i versi.

# Massimi di curvatura fra i campioni

## Come leggere un massimo

1. In **Analisi → Curvatura** scegli Sezione X, Y, Z oppure Sezione obliqua. Imposta la quota e attiva **Verifica massimi NURBS tra i campioni**. Il calcolo aggiuntivo è disattivato all’apertura. La densità modifica il pettine e il picco campionato.
2. Leggi nella stessa anteprima l’intervallo in mm⁻¹ per ciascuna faccia NURBS con tratti misurati. Il primo numero è un limite inferiore del massimo di |κ|, il secondo è un limite superiore. Per questa lettura si considera tutto il supporto NURBS rettangolare, anche fuori dai rifili. Un punto del pettine è riferito al profilo visibile e può avere un valore sensibilmente diverso.
3. Per usare il controllo nella lavorazione, trasferisci i [piani a quota fissa](piani-curvatura.md) in Match Surface o Modifica poli NURBS. La regolarizzazione per piani controlla automaticamente il massimo. Non occorre attivare la casella di anteprima. Con **Controlla la fascia fino al piano successivo** si aggiunge il massimo su [tutte le quote comprese fra i due piani](fasce-oblique.md), estremi inclusi.
4. In Match il confronto della regolarizzazione parte dalla superficie con il giunto già imposto. I limiti riguardano le campate mobili. Se non ce ne sono, il rapporto mostra il massimo sul supporto intero. Quando il supporto iniziale è una NURBS, confronta anche prima e dopo il Match ed evidenzia un aumento certo sulla faccia mobile. Il programma mantiene la scelta di faccia fissa dell’utente.

Se il kernel non riesce a delimitare il massimo, scrive **massimo indeterminato**. Un confronto incerto impedisce lo spostamento aggiuntivo. Restano attivi il Match, i vincoli sui poli manuali e i controlli di validità del corpo. La geometria va valutata anche in altre direzioni. Mantenere il massimo globale non impedisce aumenti locali o nuovi flessi fra campioni. Gli estremi locali restano campionati. Per i cambi di segno è disponibile anche il [controllo dei flessi](flessi.md). Da soli questi controlli non certificano la Classe A.

## Prove su copie

Gli studi utilizzano la storia fino alla lavorazione interessata. Le prove sul 219 riprendono il [Match sulla simmetria](fasce-oblique.md) fra Loft 11 e la sua copia specchiata, seguito da Poli NURBS prima della cucitura. Su Bottle il bordo è E1 di Loft 3. E1 di Offset 18 resta limitato a G0.

| Studio | Azimut / elevazione | d in mm | Massimo di fascia prima, mm⁻¹ | Dopo, mm⁻¹ | Poli regolarizzati |
| --- | --- | --- | --- | --- | ---: |
| Hook F6, E3 | 5° / 0° | −3 … 0 | [0,16995694 – 0,16995798] | [0,16464600 – 0,16464765] | 550 |
| Bottle F0, E1 | 30° / 88° | 155 … 160 | [0,03544135 – 0,03544167] | [0,03544135 – 0,03544158] | 520 |
| SurfaceModellingExample219 F0 | 90° / 20° | 26 … 30 | [0,09410836 – 0,09410892] | [0,09410836 – 0,09410892] | 1.015 |

**Hook.** Alla quota iniziale di −3 mm, il massimo a 200 intervalli era circa 0,16861 mm⁻¹ e a 400 circa 0,16976 mm⁻¹. La ricerca indipendente individua 0,16995704 mm⁻¹. Dopo la regolarizzazione il massimo della fascia diminuisce del 3,125% circa. Il valore 0,16464603 mm⁻¹ a d ≈ −2,857 mm supera i limiti superiori di entrambi i tagli estremi, rispettivamente 0,16464197 e 0,16275561 mm⁻¹. Il massimo si trova quindi all’interno.

**Bottle e 219.** Il massimo resta sul bordo protetto, rispettivamente a d = 160 e 30 mm. La verifica del bordo permette di accettare una diminuzione dell’energia di fascia del 12,21% e dello 0,94% anche quando gli intervalli si sovrappongono. Su Hook l’energia diminuisce del 6,44%.

### mouse2, Loft 6, E1

Il giunto ha due facce adiacenti. Il Match G3 riesce nei due versi. I gradi 6 × 5 e la distribuzione dei nodi non lasciano file interne libere dopo il blocco dei bordi e dei passaggi protetti. Per entrambe le alternative la regolarizzazione aggiuntiva muove zero poli. I dati seguenti riguardano perciò l’effetto del **Match**. Il confronto usa i supporti NURBS a 30° / 88°, fra d = 8 e 12 mm.

| Configurazione | Massimo F0 in mm⁻¹ | Massimo F1 in mm⁻¹ | Massimo dei due, circa |
| --- | --- | --- | ---: |
| Loft iniziale | [0,09599826 – 0,09599854] | [0,07031756 – 0,07031822] | 0,09600 |
| F0 mobile, F1 guida | [0,16122402 – 0,16122510] | invariato | 0,16122 |
| F1 mobile, F0 guida | invariato | [0,09600030 – 0,09600057] | 0,09600 |

Con **F0 mobile**, a d = 8 mm il pettine a 200 intervalli legge 0,09319 mm⁻¹. La verifica indipendente trova 0,16122414 mm⁻¹ presso (10,74283, −24,72565, 8,11171) mm, circa 7,2 µm da E1. Il classificatore UV colloca questo punto all’interno della faccia. Il picco nasce dal Match. La verifica di G3 al giunto non lo esclude.

Con **F1 mobile**, il massimo dei due supporti aumenta solo di circa 0,000002 mm⁻¹. Su F1 però la curvatura cambia segno due volte in pochi micrometri su ciascuno dei tagli a 8, 10 e 12 mm. A 8 mm la zona negativa si trova fra circa 16 e 18 µm dal giunto. I profili sono campionati con un passo in U di 0,000004 e quota risolta in V, normale locale orientata verso −Y e ascissa cumulata sulla poligonale. Un confronto estetico richiede anche il controllo dei riflessi.

## Metodo e limiti

- `kernel/fk_section_strip.cpp` condivide con l’integratore le campate che hanno almeno un polo libero e centro classificato interno. La protezione dei rifili e delle file di bordo precede la selezione. I limiti si applicano alle campate intere selezionate, senza ritagliare i domini UV. I pettini precedenti rimangono sulla faccia rifilata.
- `kernel/fk_section_peak.cpp` parte dai poli e pesi della NURBS, incluse le trasformazioni. Estrae le pezze di Bézier in coordinate omogenee con aritmetica per intervalli arrotondata verso l’esterno. Le reti delle derivate fino al terzo ordine sono calcolate prima delle bisezioni. Le operazioni esatte sui punti medi consentono di riconoscere anche tagli coincidenti con una linea di nodo.
- Per F = n · S, w = (Fᵥ, −Fᵤ), T = dS(w) e N = Sᵤ × Sᵥ, il valore cercato è il modulo di κ = ‖n‖ N · d²S(w,w) / ‖T‖³. L’inviluppo delle proiezioni esclude le celle esterne. Si intersecano il limite diretto e quelli ottenuti col teorema del valor medio per κ e per κ − λF. Un vertice nella fascia o un attraversamento provato di un lato fornisce un minorante.
- Un massimo può trovarsi sul contorno della campata, sui tagli estremi con derivata tangenziale nulla o all’interno con gradiente nullo. Si conservano i limiti unilaterali sui nodi. I lati introdotti dalla bisezione non sono bordi della campata. Se la velocità si può annullare occorre ancora suddividere.
- `kernel/fk_plane_fairing.cpp` confronta il maggiorante nuovo con il minorante precedente solo dopo i filtri su pettini, energia e picchi campionati. Un possibile massimo rimasto su un bordo a molteplicità piena con base, pesi e prime tre file identici conserva le stesse derivate fino all’ordine due. L’eccezione richiede che gli altri possibili massimi siano esclusi o delimitati. La protezione G3 continua a bloccare le prime quattro file. Nessuna tolleranza del Match cambia.
- Risoluzione dell’intervallo pari al maggiore fra 10⁻¹⁰ mm⁻¹ e 10⁻⁵ del limite inferiore. Questa risoluzione non ammette un aumento nel confronto. Oltre 24.000 celle visitate, profondità 48, grado 32, singolarità irrisolte o assenza di intersezione dimostrata il risultato resta indeterminato. La raccolta dell’intero supporto ha un limite di 500.000 campate. Le prove di non aumento incerte possono richiedere ulteriore suddivisione fino al livello 39 prima di scartare il passo.
- La casella in `forgeCad2026_dialogs_inspection.cpp` è temporanea. `cad_section_comb.cpp` calcola un intervallo per ogni supporto NURBS distinto per faccia attraversata. `cad_surface_tools.cpp` mostra il confronto della lavorazione. Nessuna modifica al formato dei PRT.

## Controlli ripetibili

I test in `kernel/tests/test_surface_tools.cpp` includono un cilindro parabolico con massimo fra due stazioni che passa da 300 a 1.000 mm⁻¹ mentre la lettura campionata diminuisce. Si verificano anche un massimo interno di fascia, una sezione singolare, una NURBS razionale trasformata e la protezione del bordo. Le prove in `tests/test_shape_analysis.cpp` e `tests/test_viewport.cpp` verificano il rapporto e l’attivazione del controllo.

Una seconda ricerca numerica usa il tensore di curvatura in coordinate mondo, intersezioni per bisezione e affinamento locale. Sui primi tre pezzi verifica i due tagli estremi e la fascia prima e dopo la regolarizzazione. Sul quarto controlla F0 dopo il Match. Tutte le 21 stime rientrano negli intervalli. Questa ricerca è un riscontro numerico indipendente, non la dimostrazione dei limiti.

### Verifica delle giunzioni

Gli esempi si trovano fuori dal repository nella cartella locale `Documenti/ForgeCAD_Massimi_G3` e nello ZIP omonimo. La pagina `Massimi-G3.html` confronta le tre sezioni di mouse2 con 16.925 punti complessivi, disponibili nel CSV. Le prove usano i modelli originali in lettura e copie senza cache. Controllati il caricamento, la rigenerazione, la visibilità, i riferimenti, i due piani, la validità della B-rep e la conferma nel pannello Qt fuori schermo.

Per ciascuno dei cinque casi, confronto fra Match da solo e risultato della regolarizzazione. Nessuna differenza rilevata nelle posizioni e nelle derivate parziali fino all’ordine tre in 4.097 stazioni per bordo. Nodi, pesi e prime e ultime quattro file restano identici. Le colonne riportano gli scarti massimi campionati fra le due facce dopo la lavorazione.

| Giunto | G0 in mm | G1 in gradi | G2 in mm⁻¹ | G3 in mm⁻² |
| --- | ---: | ---: | ---: | ---: |
| Hook | 2,84 × 10⁻¹⁴ | 7,97 × 10⁻¹² | 1,89 × 10⁻¹¹ | 3,53 × 10⁻¹⁰ |
| Bottle | 2,87 × 10⁻¹⁴ | 1,61 × 10⁻¹¹ | 7,14 × 10⁻¹⁰ | 1,59 × 10⁻¹³ |
| 219 | 1,48 × 10⁻²⁸ | 6,09 × 10⁻¹³ | 4,53 × 10⁻¹⁴ | 5,24 × 10⁻¹³ |
| mouse2 F0 mobile | 3,55 × 10⁻¹⁵ | 5,10 × 10⁻¹¹ | 9,67 × 10⁻¹⁰ | 7,47 × 10⁻⁷ |
| mouse2 F1 mobile | 3,55 × 10⁻¹⁵ | 1,71 × 10⁻¹¹ | 1,64 × 10⁻¹⁰ | 5,77 × 10⁻⁸ |

## Regressione Linux rispetto a 8b147ff

Il controllo aggiuntivo su 12 superfici sintetiche di gradi diversi, sei razionali, con nodi non uniformi e ripetuti ha concluso 24/24 misure su tagli e fasce. Nessuno dei 575.566 valori puntuali calcolati con il tensore di curvatura ha superato il rispettivo limite superiore.

Ricompilati ForgeCAD e il programma di prova del viewport in Release. Superati 735/735 test del kernel e 54/54 CTest selezionati. Mappa architetturale rigenerata e controllata, incluse le chiamate entranti e uscenti del calcolo dei massimi. Il sistema ha interrotto un primo gruppo di prove. Dopo il riavvio delle verifiche, i quattro documenti avviati prima del completamento dell’avviso per il Match sono stati ricostruiti nuovamente con il nuovo eseguibile.

| PRT in copia | Nominali senza errori | Lavorazioni | Varianti riuscite |
| --- | ---: | ---: | ---: |
| Raccolta | 33/33 | 1.294 | 148/154 |
| PompaGhisa | 1/1 | 31 | 8/10 |
| mouse2 | 1/1 | 41 | 9/10 |
| Totale | 35/35 | 1.366 | 165/174 |

Ogni distanza di estrusione è stata variata singolarmente del ±3%. SHA-256 dei 35 originali invariati. Coincidono tutti i dati nominali confrontati esclusi i tempi e tutti gli esiti delle varianti, inclusi ID e messaggi. Hook passa 2/2, Bottle 4/4 e il 219 6/6. Restano le [otto variazioni già in errore](fasce-oblique.md) e quella di mouse2, Estrusione 6 da 10 a 9,7 mm. Il vincolo Pierce di Schizzo 7 cade fuori dalla superficie. Il primo errore su Piano 3 e i 25 successivi sono già presenti nel confronto iniziale.

Rapporti locali in `forgecad-release/verifica-massimi-01`. `giunti.csv` riassume i cinque bordi. `current/h-varianti.csv` contiene le varianti e `current/h-oltre-20.csv` segnala 517 tempi oltre il +20%. I tempi sono influenzati da compilazioni, test e altre ricostruzioni eseguite in parallelo. La prova non isola le differenze di prestazione e non ricalcola le proprietà di massa. Restano da verificare l’interazione fisica sul desktop, macOS e Windows.

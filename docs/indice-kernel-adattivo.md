# Indice delle ottimizzazioni adattive di ForgeCAD

## Raccordi su più carte, masse e incroci dei contorni · 01/01/2027

[Verifica indipendente](verifica-indipendente-01.md). Le catene su più carte possono usare un appoggio composto circoscritto alla selezione. Nei calcoli di massa si usa il dominio V al polo con curva parametrica esplicita. In fk_body_check.cpp due Bézier complete con pesi positivi e poli separati ai lati del vertice comune evitano l’intersezione UV completa su quella sola fase periodica. Sul reticolo toroidale le coppie di spline da intersecare scendono da 116.144 a 16.160 per passaggio.

## Booleane al nodo di tangenza · 01/01/2027

[Contorni e vertici dei cilindri](nodo-cilindri.md). `fk_boolean.cpp` separa gli angoli per estremo dello spigolo, con indice diretto, e preserva il giro dei due lobi. Nel recupero degli intervalli di scambio `fk_exchange.cpp` verifica la chiusura solo per proiezioni coincidenti.

## Flessi delle sezioni · 01/01/2027

[Isolamento degli zeri](flessi.md). `fk_section_inflection.cpp` scarta le campate fuori piano e usa intervalli e suddivisione locale su quelle rimaste. Limiti di 48.000 visite e 56 livelli per ricerca. In regolarizzazione il filtro si applica ai piani scelti e mediani. In anteprima è facoltativo e usa il supporto completo con classificazione dei punti nei rifili.

## Massimi di curvatura · 01/01/2027

[Controllo tra campioni](massimi-sezioni.md). `fk_section_peak.cpp` suddivide le campate di Bézier in coordinate omogenee. Scarta celle per proiezione e condizioni necessarie di massimo. In regolarizzazione il confronto segue i filtri campionati e può escludere un passo incerto. In anteprima la misura sul supporto NURBS è facoltativa. Il budget è di 24.000 celle visitate per misura, oltre alla selezione delle campate.

## Piani obliqui e fasce · 01/01/2027

[Controllo fra sezioni parallele](fasce-oblique.md). In Match e Poli la misura sul campo di curvatura è facoltativa. `fk_section_strip.cpp` seleziona le campate mobili, scarta quelle esterne per inviluppo delle proiezioni di Bézier e integra il gradiente con quadratura adattiva. `fk_plane_fairing.cpp` scarta i passi che peggiorano i singoli tagli, l’energia di una fascia o il suo picco campionato. Il costo della fascia è limitato a un milione di stazioni di quadratura per valutazione.

## Piani di sezione scelti in Analisi · 01/01/2027

I [piani a quota fissa](piani-curvatura.md) di Match e Poli guidano la scelta delle finestre e del passo. `fk_plane_fairing.cpp` misura la sola faccia mobile rifilata prima e dopo ogni proposta ammissibile. `fk_section_comb.cpp` calcola il pettine condiviso con Analisi. Senza piani scelti si evita il costo delle intersezioni.

## Regolarizzazione per curvatura · 31/12/2026

La [guida per sezioni](guida-curvatura.md) in `fk_section_fairing.cpp` calcola la curvatura normale sulle derivate NURBS. La stessa maschera di `fk_surface_fairing.cpp` protegge giunti e rifili. Ogni fascia indipendente conserva lo stato precedente quando il controllo nelle due direzioni rifiuta il passo.

## Match Surface associativo · 31/12/2026

[Match Surface](match-surface.md) usa un cambio di base esatto sui bordi naturali, oppure risolve le condizioni direttamente sui rifili UV. [G3 e regolarizzazione](match-g3.md) descrive i controlli in doppia precisione, la protezione dei poli vincolati e le prove su Hook e Bottle. Per il solo G3 si valuta un blocco locale sul bordo alto razionale. La valutazione NURBS generale rimane invariata.

## Interferenze, offset e collettore · 31/12/2026

[Misure e verifiche](interferenze-offset-collettore.md) su Part23, Hook e Bottle. Ambito della fusione automatica, riferimenti dei coperchi traslati e limite della chiusura su un gradino di 0,30 mm. Confronto tra controllo topologico e proprietà di massa.

## Orientamento delle cuciture e intersezioni · 31/12/2026

[Misure e verifiche](prestazioni-31.md). Per una sola shell con spline, `fk_sew.cpp` prova una semiretta uscente da un punto interno a un rifilo piano. Se il passaggio non è dimostrabile resta il volume orientato. Le cavità conservano il confronto dei volumi. Solido cucito 34 di ProvaTrapunta scende da 46,74 a 2,31 s con lo stesso corpo finale serializzato. In `fk_marching.cpp` il completamento al contatto può usare l'estremo univoco di una linea di nodo comune verificato sui due supporti. Restano le prove sulla curva 3D e sulle due tracce UV.

## PompaGhisa · 31/12/2026

Il taglio di Sweep 33 lascia due facce NURBS rifilate nella cavità. Su una copia di `PompaGhisa.prt` la verifica della B-rep passa, ma la triangolazione collega punti lontani dello stesso arco. La coordinata costante dell’isoparametrica oscilla nel fit UV e l’estremo viene dalla curva successiva, approssimata separatamente. La piccola piega UV può diventare una grande superficie spuria in 3D.

In `kernel/fk_tessellate.cpp`, `splineIsoline` verifica i poli della curva parametrica e accetta l’allineamento solo se ogni campione modificato, compreso il vertice finale, riproduce il punto 3D entro la risoluzione lineare. Restano invariati i campioni 3D condivisi e le curve esatte. Su una punta conica delimitata da un solo contorno avvolto, `legalize` preferisce la diagonale che riduce le inversioni 3D, come ai poli sferici.

Sulle facce 173 e 174 della copia, dopo la conversione per il display Linux Release, le inversioni sono state misurate rispetto alla somma delle normali ai tre vertici. Lo scarto è la massima distanza fra il punto medio di un lato e la superficie valutata al punto medio dei parametri UV, in double.

| Qualità | Invertiti prima → dopo | Scarto in mm prima → dopo | Segmenti di contorno conservati |
| --- | ---: | ---: | ---: |
| Bassa | 1.389 → 0 | 81,743 → 0,622 | 308/308 |
| Media | 4.365 → 0 | 75,436 → 0,149 | 360/360 |
| Alta | 14.523 → 0 | 66,017 → 0,037 | 480/480 |

Tutte e sei le triangolazioni hanno caratteristica di Eulero 1 e ogni lato interno appartiene a due triangoli. CPU e CUDA concordano sulle inversioni. La B-rep serializzata è identica prima e dopo la ricostruzione. Prove in memoria in `kernel/tests/test_tessellate.cpp` su semicilindro rifilato e punta a 118°. Prima fallivano rispettivamente orientamento, area e scarto, e orientamento al polo.

La punta del foro sulla faccia 102 aveva già prima dello sweep un triangolo invertito di 0,0025 mm² in Alta, ora corretto. In Bassa sulle facce 31 e 32 rimangono due triangoli quasi degeneri da 5,2 × 10⁻⁷ mm² ciascuno che cambiano verso nella conversione a float, invariati rispetto alla versione precedente. Nelle prove aggiuntive su 112 combinazioni di cono e qualità restano inversioni in 16 casi a semiangolo 20° e 30°, contro 37 casi complessivi iniziali. La preferenza locale fra diagonali non garantisce la soluzione di ogni configurazione.

## Altri interventi

31/12/2026 · [Filettatura di fori ciechi esistenti](filettatura.md#foro-cieco-esistente-con-punta-conica). Punta coassiale, bordi ad archi e controllo della distanza dalle facce rifilate quando i soli ingombri si sovrappongono. Prova su PompaGhisa.

30/12/2026 · [Smusso](smusso.md). Sezione rettilinea, distanza conica in lunghezza d’arco o variabile per percorso, chiusura sui vertici. Verifiche geometriche nel rapporto.

30/12/2026 · [Raccordo 18 di Esercizio269](raccordo-18.md). Spazio sui due appoggi, limiti del raggio e diagnosi degli incroci dei contorni.

30/12/2026 · [Le dodici variazioni](dodici-variazioni.md). Diagnosi per quota, appoggi di Scatola, tangenze, offset, limiti geometrici di Valvola e del collettore.

30/12/2026 · [Girante e Onion](ultimi-prt.md). Prolungamento di un bordo rifilato, doppia tangenza nello schizzo e integrazione delle superfici con un lato collassato.

30/12/2026 · [Varianti dei 33 PRT](varianti-prt.md). Identità dei contorni, migrazione dei loft guidati, raccordi e prove di rigenerazione a ±3%.

30/12/2026 · [Svuota e raccordi del 219](regressioni-219.md). Fit adattivo sulle grandi reti, cuciture dei fianchi, riferimenti storici, tempi per lavorazione e controllo sui 33 PRT.

29/12/2026 · [Verifica indipendente dei 26 volumi](verifica-volumi-26.md). Sezioni di 6.059 facce, differenziale della proiezione sui supporti curvi e contatti brevi alle estremità delle campate.

29/12/2026 · [Proprietà di massa sulle NURBS](massa-nurbs.md). Verifica per sezioni di Fionda, chiusure nei vertici tolleranti e scelta della direzione di integrazione sul collettore.

29/12/2026 · [Collettore e Fionda](raccordo-39.md). Classificazione ai vertici periodici, precisione ereditata dei raccordi, quadratura e proprietà di massa.

29/12/2026 · [Svuota 3285](svuota-3285.md). Il kernel limita la parallela al tratto a raggio positivo, conserva i contatti e ricostruisce il triangolo o la lente sulla mitra dei due cilindri.

29/12/2026 · [Svuota 3449](svuota-3449.md). fk_draft passa la profondità alla giunzione triangolare. fk_draft_triangle conserva i centri delle sfere nella parallela e verifica il piano del bordo al piede.

29/12/2026 · [Svuota sui 140 casi con raggi diversi](volumi-140.md). fk_shell prova la parallela esatta delle tre famiglie di canali prima del fit generico. Riferimento per sezioni e inviluppi di sfere.

29/12/2026 · [Verifica dei 382 scarti di volume](volumi-382.md). fk_mass integra la derivata dell’azimut del bordo 3D su coni e cilindri e ripartisce le campate vicine all’apice. Prove indipendenti per sezioni e flusso.

29/12/2026 · [Booleane tra impronte tangenti](booleane-tangenti.md). fk_boolean conserva il nodo comune tra foro e perimetro e ripete le costruzioni con contatti distinti quando la cucitura cancella una lente o un lato corto.

29/12/2026 · [Raccordi rientranti](sformo-verifiche.md#raccordi-rientranti-del-29-dicembre). fk_blend_surface segue la prima uscita del contatto. fk_blend prolunga la parete localmente al bisogno. fk_body_check verifica anche i tratti di un singolo contorno. fk_draft_constant ripristina le due famiglie di raccordi secondo la modalità richiesta. fk_shell ricalcola il taglio del foro obliquo sulla cavità.

28/12/2026 · [Contatti automatici e più campate](sformo-verifiche.md#contatti-automatici-e-più-campate-nurbs-del-28-dicembre). fk_blend_triangle ricava le linee dai cicli liberi o dalle tangenze isolate lungo giunzioni comuni. fk_fill risolve la rete G1 anche attraverso nodi di bordo e di superficie. Le due funzioni di superficie accettano tre appoggi senza contorno.

28/12/2026 · [Calotte oblique](sformo-verifiche.md#calotta-tra-un-cono-e-due-cilindri-obliqui). fk_cap_sector rende comuni a Sformo e Svuota le grandezze del settore. fk_cap_offset controlla le curvature anche fuori dal quarto di cerchio.

28/12/2026 · [Raccordo G1 a tre supporti](sformo-verifiche.md#raccordo-tangente-a-tre-supporti-del-28-dicembre). fk_blend_triangle risolve i piani tangenti simultanei su tre contatti assegnati. fk_fill lo usa per tre vincoli naturali.

28/12/2026 · [Sformo e Svuota su superfici libere](sformo-verifiche.md#sformo-e-svuota-su-superfici-libere-del-28-dicembre). fk_draft_profile riconosce le tracce con normale razionale. fk_cap_offset conserva le parallele delle NURBS regolari, fk_offset rifinisce gli incontri trasversali. Rilettura binaria, STEP e IGES. Le verifiche coprono supporti liberi e profili tangenti. Per i successivi sviluppi su tre appoggi si veda la voce precedente.

28/12/2026 · [Sformo e Svuota, canali a traccia convessa](sformo-verifiche.md#canali-con-traccia-convessa-del-28-dicembre). fk_draft_channel conserva la legge cubica certificata e costruisce la traccia polare quando il certificato fallisce. fk_shell_draft mantiene la legge esterna nella cavità. Recuperati gli ultimi cinque limiti dell'audit su 275 casi.

28/12/2026 · [Sformo a raggio costante](sformo-verifiche.md#sformo-a-raggio-costante). Ricostruzione delle guide dai due appoggi originali in fk_draft_constant.

28/12/2026 · [Svuota su anelli di raccordi](consolidamento-kernel.md#svuota-su-anelli-di-raccordi). Sezioni razionali, contrazione topologica e storia in fk_shell, fk_offset e fk_sew.

27/12/2026 · [Sformo, contorni chiusi e apici nelle cavità](consolidamento-kernel.md#recupero-delle-sequenze-originali). `fk_draft_profile` e `fk_draft` conservano gli anelli tramite i supporti e la storia delle facce. `fk_offset` verifica sui poli le rette di contatto dopo Svuota e ricava dagli assi la fase degli archi vicini all’apice. Recuperate 76 catene e 2 indipendenti in cinque pose. Nessun aumento delle tolleranze. Le cavità isolate o senza sezione restano escluse.

27/12/2026 · [Consolidamento per stadio](consolidamento-kernel.md#verifica-per-stadio-del-27-dicembre). Misure B-rep nelle cinque pose, stabilità dei bordi piani e conici, classificazione dei rifiuti.

27/12/2026 · [Svuotamento dopo Sformo](sformo-verifiche.md#verifica-dei-66-svuotamenti). Mitre oltre l’apice, arresto dei canali variabili e controllo della proiezione sui bordi di Taglio 11.

27/12/2026 · [Sformo con raggi diversi](sformo-verifiche.md#raggi-diversi-dopo-la-versione-1e75756). Arresti piani, mitre, canali razionali e paralleli conici.

27/12/2026 · [Raccordo sulle pieghe del loft](sformo-verifiche.md#raccordo-su-una-piega-del-loft). Contatto della sfera sul settore delle normali.

27/12/2026 · [Sformo e operazioni successive](sformo-verifiche.md#verifica-delle-operazioni-successive-e-dei-rifiuti-di-sformo). Intersezione diretta delle parallele, selezione e classificazione.

27/12/2026 · [Svuotamento dei tre casi residui](sformo-verifiche.md#svuotamento-dei-tre-casi-residui). Mitre senza cono e parallela analitica delle calotte a sezioni circolari.

27/12/2026 · [Svuotamento dopo Sformo](sformo-verifiche.md#svuotamento-dopo-sformo). Ricostruzione dalla sezione neutra, controllo dei supporti e dei tratti conici residui su profili convessi.

27/12/2026 · [Intersezioni tra sformo e raccordi misti](sformo-verifiche.md#intersezioni-tra-sformo-e-raccordi-misti). Rifilo cono-cilindro con cambio di arresto, apici e aperture tangenti. Completate 313 delle 410 sequenze, 52 mancate convergenze residue. Sui 1.254 casi storici 954 superano Sformo e 916 completano la sequenza.

27/12/2026 · [Sformo dopo Raggio](sformo-verifiche.md#sformo-dopo-raggio). Riposizionamento dei raccordi cilindrici fra due piani tangenti, rifili analitici e giunzioni a mitra. Risolti 32/32 casi iniziali. Sui 1.254 rifiuti storici per asse, 614 superano Sformo e 557 terminano la sequenza.

27/12/2026 · [Sweep, rivoluzione e pose lontane](consolidamento-kernel.md#verifica-successiva-alla-revisione-esterna). Scale locali su griglie complete, verifica analitica delle soglie, raccordi e svuotamenti dopo rilettura. Il [piano Excel](consolidamento-kernel.xlsx) distingue prove integrate e campagne esterne.

27/12/2026 · [Verifica su documenti e pose lontane](consolidamento-kernel.md#verifica-del-27-dicembre-su-documenti-e-pose-lontane). Tolleranza del bordo comune nei controlli NURBS, generatrici tangenti nello sformo e negli offset, cucitura periodica del toro. Confronto di copie locali tramite [audit_prt.py](../tools/audit_prt.py) e [piano Excel](consolidamento-kernel.xlsx).

27/12/2026 · [Interferenze NURBS e confronto fra sistemi](consolidamento-kernel.md) e [piano Excel](consolidamento-kernel.xlsx). fk_body_check e fk_surface_poles verificano gli incroci decentrati e le coppie di pezze, con conferma sui rifili prima di pubblicare la genealogia. Limiti di ricerca e soglie analitiche nella sezione 8.18. Il token di annullamento MinGW ha una definizione unica.

26/12/2026 · [Stress geometrico](consolidamento-kernel.md) e [piano Excel](consolidamento-kernel.xlsx). Sul campione storico a 0,42 rad e semi 0–11999, dopo rilettura, i successi passano da 8.004 a 8.104 senza scarti di posa. Quattro trasformazioni nel runner. Cilindri, raccordo del flacone, rifilo dei coni e sformo delle cavità. Per i 511 rifiuti iniziali sono disponibili la diagnosi per seme e i limiti della costruzione nel rapporto.

26/12/2026 · [Raggio e selezione dei bordi](raggio-selezione.md). Menu flottante di sole miniature a ogni variazione della selezione e da Estendi. Spigoli anche divergenti dello stesso foro riconosciuti dai due contorni interni. Annullamento delle risposte superate e controllo delle giunzioni G1 sul bordo più vicino, condiviso con il kernel. Paralleli sul B-rep. Miniature in colonna con zoom per gruppo, proiezione e illuminazione dei triangoli condivise in un solo passaggio sulla mesh. Catene tangenti senza misurare tutte le lunghezze e anteprima al passaggio del mouse senza ricostruire il corpo.

26/12/2026 · [Taglia superficie](taglia-superficie.md). In modifica il pannello riusa la scena precedente senza caricare per il rifilo i corpi successivi. Uno strumento su più corpi. Nel rifilo reciproco soltanto lo strumento viene diviso da tutti gli altri. A suddivisione invariata Conserva ed Elimina riusano le parti B-rep. Alla rigenerazione Elimina ricalcola il complemento dopo il taglio. Cucitura interna a ciascun corpo e raccolta dei risultati con storia, alla precisione del documento.

26/12/2026 · [Riflessi della Loft](loft-corrispondenze-2026-11-04.md). Media e Alta controllano la normale interpolata sulla corda delle superfici NURBS. Riuso delle derivate per punto e normale. Su Cucitura 9 diminuisce lo scarto del riflesso con una mesh più fitta. Bassa ed esportazione invariate.

26/12/2026 · [Ponte e chiusura G1/G2](loft-corrispondenze-2026-11-04.md). Recupero dell’estremo per unico supporto omonimo e del contorno per incidenza. Due bordi Bézier compatibili con una faccia adiacente usano direttamente le derivate delle righe di poli. Verifica continua dei bordi fino al grado 9. G1 e influenza per ogni curva, anche il ponte libero. La direzione automatica si ricava dalla faccia o dai poli delle campate. Gli altri casi con vincoli usano il riempimento con rapporto degli scarti.

25/12/2026 · [Loft aperta e superficie tra curve](loft-corrispondenze-2026-11-04.md). Gli estremi mobili limitano la catena orientata. Per quattro lati Bézier polinomiali dello stesso grado 4 o 5 la pezza di Coons usa i poli originali ritagliati, con controllo continuo dei bordi finali. Su conchiglia la pezza quintica passa da 1048 × 868 a 6 × 6 poli.

25/12/2026 · [Frecce di tangenza G1 e G2](frecce-tangenza.md). Le anteprime condividono la preparazione dei profili, il riconoscimento dei contatti e i giunti dei poli con il kernel. Nessuna modifica alle condizioni geometriche.

25/12/2026 · [Filettatura e preforo metrico](filettatura.md). Foratura multipla da punti e intersezioni associativi o da uno schizzo intero che segue anche aggiunte ed eliminazioni di punti. Schema quotato unico e classi ISO D1. Costruzione B-rep locale dei fianchi cilindrici in cad_thread, con controllo delle interferenze e sweep generale per i casi esclusi a diametro invariato.

24/12/2026 · [Deforma corpo su superficie, Bottle2 e KnifeHandle](velocita-deforma.md). Gerarchia dei box di campata, decisioni di distanza senza cercare il minimo, prova delle SP-curve sulle sole celle attraversate, worker condivisi fra corpi e dentro i corpi, riuso della mappa.

24/12/2026 · [Seconda analisi di stabilità su Linux](stabilita-kernel.md#seconda-analisi-del-24-dicembre-2026-linux). Limiti a tempo e memoria della mesh su bordi corrotti, contatti dei contorni senza confronto di tutte le coppie, lettori STEP e IGES. Mesh identiche al bit.

24/12/2026 · [Stabilità del kernel e ottimizzazioni adattive](stabilita-kernel.md). Sanitizer sul kernel e correzione delle SP-curve con nodi a un ulp. Nessuna nuova ottimizzazione.

23/12/2026 · [Raccordo R1 sui rilievi di Bottle2 e confronto con la versione precedente alle ottimizzazioni](bottle2-deformazione.md#raccordo-r1-sui-rilievi).

23/12/2026 · [Bottle2, piegatura di 49 corpi e conteggio di solidi e superfici](bottle2-deformazione.md).

23/12/2026 · [Bottle2, Spessore e Svuota da 1 mm](bottle2-spessore.md). [Orientamento nella cucitura finale di Spessore](bottle2-spessore.md#tempi-della-cucitura-di-spessore-1).

23/12/2026 · [Raccordo su fascia tangente e scelta del metodo per bordi separati, Bottle2 R5 dopo R3](raccordo-fascia-tangente.md).

23/12/2026 · [Applicatore4 in Documenti, Raccordo 22 e Rivoluzione 19](applicatore4-raccordo-rivoluzione.md).

23/12/2026 · [Applicatore4 in Documenti, criteri di scelta degli algoritmi e nuovo confronto](applicatore4-algoritmi.md).

23/12/2026 · [Applicatore4 in Documenti, sweep, raccordi, booleane e limiti delle facce](velocita-applicatore4-documenti.md).

22/12/2026 · [Applicatore4, ricalcolo della storia, sweep, intersezioni e reticolo TPMS](velocita-applicatore4.md).

22/12/2026 · [SurfaceModellingExample219, ricostruzione delle superfici e del solido](velocita-219.md). [Secondo intervento su Svuota 1 e Solido cucito 40](velocita-219-gusci.md). [Raccordo 27, Riempimento 1, Taglio 32 e Loft 36](velocita-219-raccordo-taglio-loft-riempimento.md).

22/12/2026 · [Riempimento 1 di Fionda, anteprima U/V, Cholesky G2 e griglie](velocita-riempimento-fionda.md).

22/12/2026 · [Offset di Svuota 1, griglie e derivate NURBS](velocita-offset-fionda.md).

22/12/2026 · [Svuota 1 di Fionda, offset e verifiche della cavità](velocita-svuota.md).

22/12/2026 · [Fionda per lavorazione, raccordo 37 e filettatura 1 del collettore](velocita-fionda.md).

22/12/2026 · [Ricostruzione del collettore, profilo per lavorazione e riuso delle verifiche](velocita-collettore.md).

22/12/2026 · [Raccordi 38 e 39, scelta dei supporti e verifica delle distanze](velocita-raccordi.md).

22/12/2026 · [Velocità delle sweep e anteprima U/V](velocita-sweep.md).

22/12/2026 · [Cache parti e conservazione degli assi delle curve](cache-prt.md).

Indice operativo richiesto il 20 dicembre 2026. Consultare e aggiornare questa tabella prima di procedere con le ottimizzazioni successive. La [prima integrazione](kernel-adattivo.md) descrive le tre ottimizzazioni di base, l’indice di proiezione, il BVH, FaceLoops e i classificatori per operazione. Riferimenti nello ZIP di contesto del 19 dicembre, studio `ForgeCAD_studio_rappresentazioni_adattive.md` e prove in `ForgeCAD_prove` e `kit`. Base locale `main` a partire da `5fba53e` più le modifiche della prima integrazione.

| Ordine | Intervento e criterio | Stato |
|---|---|---|
| 1 | Calcolare i limiti UV per le sole direzioni periodiche che li richiedono. Conservare bordi, poli e intersezioni esatte. | Integrato e verificato |
| 2 | Contenitori compatti per i classificatori. Confrontare memoria PMR, allocazioni e costo a ogni accesso anche sui casi misti con spline. | Integrato e verificato |
| 3 | Visite senza allocazioni di facce, spigoli e fin. Conservare le istantanee per modifiche, accesso casuale e dati da trattenere. | Integrato e verificato |
| 4 | Profilare e ottimizzare i raccordi. Separare riferimenti, costruzione, intersezioni, validazione e genealogia. Studiare riuso locale e operazioni sulle sole zone coinvolte. | Integrato e verificato. [Tempi, RAM e test](raccordi-priorita-4.md) |
| 5 | Indici di adiacenza adattivi. Usare visite dirette per poche richieste e indici solo quando si ripagano su un corpo immutabile. | Integrato e verificato. [Tempi, RAM e test](adiacenze-priorita-5.md) |
| 6 | Gestione globale delle cache facoltative. Considerare RAM disponibile, memoria occupata, frequenza di uso e costo di ricostruzione. Ridurre e rilasciare le cache quando serve. | Integrato e verificato. [Tempi, RAM e test](memoria-priorita-6.md) |
| 7 | Condivisione della topologia tra revisioni mediante copia alla scrittura. Misurare Undo/Redo, anteprime, cronologia e assiemi. Verificare ID stabili, concorrenza, isolamento delle revisioni e genealogia. | Integrato e verificato nei percorsi selezionati. [Misure iniziali](revisioni-priorita-7.md) e [assiemi e costo dei metadati](assiemi-metadati.md) |
| 8 | Misurare il costo delle decisioni, del campionamento RAM e della concorrenza. | Analisi Linux completata. Varianti solo sperimentali. |
| 9A | Riutilizzare la lettura RAM nelle proiezioni brevi e aggiornare sotto pressione. | Integrata. [Misure e verifiche](campionamento-ram.md). |
| 9B | Ridurre la contesa nel riuso dei classificatori senza duplicarli per thread. | Integrata. [Misure e verifiche](contesa-classificatori.md). |
| 9C | Stimare il lavoro residuo prima di costruire BVH e indici di adiacenza. | Integrata. [Misure e verifiche](costo-indici.md). |
| 9D | Grandi assiemi. Raffinamento delle mesh in double, costo in byte dei lotti e numero di worker. | Integrata. [Misure sul 2550 e verifiche](grandi-assiemi-9d.md). |
| 10 | Ridurre il picco di RAM e VRAM della cache OpenGL nei grandi assiemi. | Integrata. [Misure sul 2550 e verifiche](picco-opengl-10.md). |
| 11 | Tarare i lotti di tassellazione sugli assiemi oltre il 2550. | Integrata. [Misure e verifiche](lotti-assiemi-11.md). |
| 12 | Estendere la copia alla scrittura ai risultati riutilizzati di modellazione e assieme. | Integrata. [Verifiche e misure](cow-e-tassellazione-2550.md). |
| 13 | Adattare la memoria temporanea del tassellatore e misurarla su più cicli nello stesso processo. | Integrata. [Verifiche e misure](memoria-temporanea-13.md). |
| 14 | Limitare la frammentazione delle arene e restituire la RAM dopo le grandi transizioni. | Integrata. [Verifiche e misure](arene-mesh-14.md). |
| 15 | Apertura di SurfaceModellingExample219 senza cache geometrica. | Integrata. [Misure e verifiche](apertura-219.md). |
| 16 | Ripartire le campate di cucitura e le celle di svuotamento fra i worker liberi e limitare la memoria delle griglie. | Integrata. [Misure e verifiche](distribuzione-219.md). |

## Come scegliere il prossimo intervento

Tenere un’unica B-rep esatta in double, tolleranze, ordine e formato invariati. Scegliere la rappresentazione in funzione del lavoro effettivo, della frequenza di riuso e della memoria. Per ogni fase conservare una base ripetibile, confrontare separatamente i tempi con la RAM del processo e i byte delle cache, verificare gli esiti geometrici e segnalare anche i casi sfavorevoli.

Nella prova preliminare esterna, sulla piastra sintetica con 256 fori, il solo intervento 1 ha ridotto il tempo da 73,54 a 48,21 µs per raggio e il budget utilizzato da 397.824 a 248.640 byte. Sulla griglia a 384 facce da 2,094 a 1,739 µs. Sullo STEP AP0730 il tempo era quasi invariato. Verificate 28 serie di raggi e 53 prove mirate.

Le cinque aperture con ricostruzione forzata della prima integrazione assegnavano ai raccordi il 78,16% su Piastra.prt e il 78,87% su girante.prt. La sola lavorazione Raccordo 10 della girante richiedeva 1.359 ms mediani. Le quote comprendono anche lavoro accessorio. Dimezzare il costo complessivo dei raccordi darebbe in teoria circa il 39% di risparmio sulle due aperture a parità di tutto il resto. È una stima condizionale.

## Risultato delle priorità 1–3

1. **Limiti UV.** In `fk_classify.cpp` il percorso diretto campiona la curva solo quando deve determinare le copie periodiche nella direzione del lancio. La preparazione evita i 33 campioni per fin e l’intera tabella dei limiti sulle superfici aperte in entrambe le direzioni. Sui supporti periodici restano gli stessi campioni, le stesse operazioni e le stesse tolleranze.
2. **Classificatori compatti.** `PreparedFace` ordina i dati per posizione nel percorso dei contorni. I limiti periodici sono contigui. Solo le spline occupano una posizione nel vettore degli inviluppi, letto con un cursore locale a ciascun tentativo. I box dei bordi e gli inviluppi prenotano la capacità in base al numero effettivo di elementi. Rimangono attivi il budget PMR per operazione e il limite condiviso.
3. **Visite topologiche.** `fk_topology.h/.cpp` espone `Body::faceIds()`, `edgeIds()` e `finCycle()` senza allocazioni. ID e ordine restano stabili anche con entità eliminate. Un ciclo con collegamenti errati genera un errore. `counts()` conta direttamente le entità vive. Le visite sono usate in `fk_classify.cpp`, `fk_ray_batch.cpp`, `fk_pcurve.cpp`, `fk_blend.cpp` e `fk_blend_surface.cpp`. Le API vettoriali rimangono disponibili. Serve mantenere il corpo vivo e la topologia immutata durante la visita. Le operazioni che richiedono un’istantanea o accesso per indice conservano il vettore.

### Tempo per raggio in microsecondi

Confronto incrementale. La prima colonna di tempi usa la build precedente, la seconda aggiunge il punto 1, la terza comprende 1 e 2, l’ultima comprende tutti e tre gli interventi. Mediana di quattro rotazioni dell’ordine dei processi, ognuno con nove serie e riscaldamento. La preparazione e la distruzione del lotto sono incluse. L’indice lineare era già costruito. Le misure definitive sono state ripetute dopo le regressioni per evitare la contesa con altri test.

| Caso | Thread | Base | + UV | + Vettori | + Visite | Variazione totale |
|---|---:|---:|---:|---:|---:|---:|
| Cubo | 1 | 0,558 | 0,508 | 0,518 | 0,517 | -7,3% |
| Griglia 384 facce | 1 | 2,097 | 1,676 | 1,777 | 1,675 | -20,1% |
| Griglia 384 facce | 4 | 0,741 | 0,615 | 0,705 | 0,615 | -17,0% |
| Griglia 6.144 facce | 1 | 6,773 | 6,442 | 6,417 | 6,509 | -3,9% |
| Cilindro | 1 | 1,259 | 1,211 | 1,225 | 1,238 | -1,6% |
| Piastra sintetica 256 fori | 1 | 73,967 | 51,595 | 51,577 | 53,180 | -28,1% |
| Piastra sintetica 256 fori | 4 | 20,962 | 14,573 | 14,304 | 14,563 | -30,5% |
| STEP AP0730 | 1 | 443,908 | 441,410 | 442,955 | 443,317 | -0,1% |
| STEP AP0730 | 4 | 128,872 | 128,916 | 127,990 | 128,579 | -0,2% |

### RAM dei classificatori e picco del processo

Byte richiesti dalla cache del lotto a un thread, rilevati nel riscaldamento. Il picco RSS comprende l’intero processo, il modello, l’indice e la verifica di riferimento. Le due grandezze hanno significati diversi.

| Caso | Base, B | + UV, B | + Vettori, B | + Visite, B | Picco RSS base → finale, MiB |
|---|---:|---:|---:|---:|---:|
| Cubo | 5.088 | 3.360 | 3.072 | 3.072 | 6,00 → 5,77 |
| Cilindro | 1.488 | 1.344 | 1.120 | 1.120 | 6,06 → 6,03 |
| Griglia 384 facce | 0 | 0 | 0 | 0 | 6,99 → 6,78 |
| Piastra sintetica 256 fori | 397.824 | 248.640 | 134.112 | 134.112 | 9,01 → 8,88 |
| STEP AP0730 | 63.192 | 54.120 | 37.128 | 37.128 | 23,14 → 23,43 |

### Visita completa degli ID

Visita di spigoli, facce e fin dei contorni su un corpo già costruito. Il risultato include solo l’attraversamento e il calcolo di una firma ordinata. La misura delle allocazioni intercetta new e new[] non allineati.

| Caso | Tempo base → finale, µs | Variazione | Allocazioni base → finale | Byte base → finale |
|---|---:|---:|---:|---:|
| Cubo | 0,374 → 0,130 | -65,3% | 27 → 0 | 352 → 0 |
| Griglia 384 facce | 19,704 → 8,532 | -56,7% | 1.173 → 0 | 23.032 → 0 |
| Griglia 6.144 facce | 314,697 → 160,803 | -48,9% | 18.461 → 0 | 368.632 → 0 |
| Cilindro | 0,128 → 0,038 | -70,4% | 9 → 0 | 56 → 0 |
| Piastra sintetica 256 fori | 78,377 → 43,062 | -45,1% | 4.651 → 0 | 92.320 → 0 |
| STEP AP0730 | 19,029 → 9,789 | -48,6% | 1.138 → 0 | 24.912 → 0 |

### Apertura dei documenti nativi con ricostruzione forzata

Dieci processi per documento e versione. Due serie da cinque coppie con ordine alternato e partenza invertita. Copie di lavoro, CPU, Qt offscreen. Il tempo include apertura, ricostruzione e preparazione delle mesh. Piastra.prt è distinta dalla piastra sintetica dei raggi.

| Documento | Base, ms | Finale, ms | Variazione | Picco RSS base → finale, MiB |
|---|---:|---:|---:|---:|
| Piastra.prt | 281,66 | 282,38 | +0,3% | 98,15 → 103,90 |
| girante.prt | 3.356,98 | 3.360,20 | +0,10% | 260,86 → 266,91 |

Le mediane di apertura native differiscono di meno dello 0,3%. Il picco RSS mediano sale di 5,74 MiB sulla Piastra e 6,05 MiB sulla girante. Su entrambe le parti le due serie concordano sulla direzione dell’aumento, pur con variabilità tra processi. L’indagine alla priorità 4 separa la memoria occupata da quella libera nelle arene e dal costo del banco di prova. Il punto 6 include la verifica in sessioni lunghe.

Il profilo confronta lotti con riuso compatibile. A parità di accessi sulla piastra sintetica, le nuove strutture riducono la memoria PMR occupata dai sei classificatori e dalla tabella da 397.824 a 134.112 byte (−66,3%). Il grosso del risparmio viene dai limiti UV omessi sui piani e dalla capacità delle tabelle dei bordi calcolata in anticipo. Sulle griglie disperse il selettore evita già la preparazione. Il costo dei singoli raggi riguarda anche intersezioni e scansione dei candidati. Le percentuali delle fasi non si sommano.

Sulla piastra sintetica a un thread il grosso del guadagno per raggio arriva già dal punto 1. Il punto 2 abbassa soprattutto il numero di byte. Nello stesso caso il punto 3 costa il 3,1% rispetto al punto 2 nella misura dei raggi, pur riducendo del 45,1% il tempo della visita completa rispetto alla base. Sullo STEP, il −0,13% dei raggi a un thread non consente di concludere che la classificazione del pezzo sia più veloce. Il picco RSS del processo in quel caso sale di 296 KiB anche se la cache occupa meno byte.

**Controllo supplementare.** Con `MALLOC_ARENA_MAX=2` limitato ai processi di prova, su altre cinque coppie per documento, i picchi passano da 85,66 a 90,86 MiB sulla Piastra e da 202,71 a 212,78 MiB sulla girante. Il limite riduce il picco assoluto di entrambe le versioni rispetto alle esecuzioni ordinarie, aumenta i tempi e non elimina la differenza tra le build. Questo primo esperimento da solo non individua la causa. Nessuna impostazione dell’allocatore è stata cambiata nell’applicazione o nel sistema. Alla priorità 6 estendere le misure per fase a sessioni lunghe e assiemi.

## Priorità 4 · Profilo iniziale dei raccordi

Tre ricostruzioni per documento con sonde in una copia separata dell’eseguibile di prova. In ogni processo si sommano le fasi delle lavorazioni di raccordo. I tempi sono esclusivi sul thread coordinatore, includono eventuali attese dei worker e restano separati dalle misure della build ordinaria. Le mediane dei singoli tempi possono non sommarsi al totale.

| Misura mediana in ms | Piastra, tutti | Girante, tutti | Girante, Raccordo 10 |
|---|---:|---:|---:|
| Totale | 222,51 | 2.617,63 | 1.296,17 |
| Box e precontrolli | 1,45 | 102,15 | 20,70 |
| Risoluzione dei riferimenti | 3,06 | 91,63 | 21,48 |
| Selezione dei percorsi | 20,97 | 133,73 | 39,15 |
| Catene e modello iniziale | 0,97 | 187,15 | 68,53 |
| Inizializzazione delle sezioni | 0,45 | 3,32 | 1,71 |
| Divisione dei tratti | 1,13 | 491,76 | 264,85 |
| Estremi e giunzioni iniziali | 0,24 | 210,30 | 113,74 |
| Approssimazione delle superfici B-spline | 11,77 | 191,58 | 171,48 |
| Rifinitura delle intersezioni ai giunti | 0,01 | 13,90 | 7,18 |
| Contatti, giunti ed estremi finali | 0,28 | 105,49 | 57,61 |
| Curve parametriche | 10,92 | 441,84 | 310,30 |
| Verifica degli scarti | 14,56 | 122,26 | 59,22 |
| Booleane, calcolo dei tagli | 84,12 | 0,00 | 0,00 |
| Booleane, divisione e classificazione | 7,91 | 0,00 | 0,00 |
| Booleane, ricostruzione del risultato | 5,24 | 0,00 | 0,00 |
| Validazione geometrica | 50,71 | 341,40 | 92,59 |
| Incroci tra contorni | 0,47 | 0,04 | 0,01 |
| Registrazione della storia | 0,03 | 1,02 | 0,00 |
| Genealogia della lavorazione | 0,03 | 0,07 | 0,01 |

La Piastra spende circa 84 ms sui 223 ms dei raccordi nella determinazione dei tagli booleani. Nella girante le divisioni dei tratti e le curve parametriche occupano rispettivamente circa 492 e 442 ms su 2.618 ms. Il solo Raccordo 10 richiede circa 1.296 ms, di cui 310 ms per le curve parametriche e 265 ms per i tratti. Le misure suggeriscono di trattare separatamente i due casi.

### Piano di misura iniziale, eseguito nella priorità 4

- **Piastra.prt.** Studiare per prime le coppie inviate a `BooleanBuilder::computeCuts` in `fk_boolean.cpp`. Contare le coppie eliminate dai filtri attuali, quelle che arrivano all’intersezione esatta e quelle che determinano un taglio. Verificare in parallelo i costi della validazione in `fk_body_check.cpp`.
- **girante.prt.** In `blendSurfaceChainsWithGuide` di `fk_blend_surface.cpp`, misurare quante curve parametriche sono nuove e quante riguardano spigoli rimasti invariati dopo un raccordo. Confrontare i due passaggi di `computePCurves` e la gestione delle divisioni dei tratti. Qualunque riuso dovrà verificare supporto, curva, intervallo, orientamento, precisione e budget geometrico, oltre a preservare la genealogia. Il blocco denominato divisione comprende il trattamento dei giunti e delle inversioni prima del fitting.
- **Verifica.** Tenere separati i due esperimenti, includere geometrie sintetiche, operazioni adiacenti, tangenti, cambi di raggio, annullamento, lettura e ricostruzione delle copie dei documenti. Le sonde restano esterne. Prima di questo intervento le modifiche ai raccordi erano limitate alle visite del punto 3.

### Collaudo Linux Release delle priorità 1–3

- In `kernel/tests/test_adaptive_faces.cpp` sono presenti quattro nuove prove su periodicità, curve miste e inviluppi sparsi, entità cancellate, collegamenti invalidi e cicli che non richiudono. Tutte le 11 prove del gruppo sono passate per 32 esecuzioni consecutive.
- 36 prove con AddressSanitizer, UndefinedBehaviorSanitizer e LeakSanitizer sui moduli interessati, classificazione, I/O, proiezioni e test. Il resto della libreria era in Release. Il controllo delle perdite ha richiesto il sistema ospite.
- 14 serializzazioni di corpi e 28 sequenze di impatti con esiti, ID e parametri identici a quelli di partenza. Confronto delle quattro varianti per le sequenze di impatti. Le 40 ricostruzioni con la build ordinaria e le sei con sonde mantengono le firme di corpi e mesh.
- Ricompilati kernel, applicazione, eseguibili di test e ribbon preview. Rimangono avvisi in altri sorgenti, tra cui inizializzatori mancanti nei test dei loft. Mappa rigenerata tramite `tools/generate_architecture.py`, 467 unità analizzate senza diagnostiche, 955 file e 14.233 relazioni. Controllate anche le chiamate delle visite, gli include e il riferimento alla funzione di stima della memoria.
- CTest ha eseguito due gruppi disgiunti, verificati sulle impronte della stessa libreria. La suite generale ha superato 615 prove interne su 615. Fra gli altri 277 test si contano 276 successi e il solo test OpenGL saltato su Qt offscreen. Lo stesso eseguibile OpenGL è passato su Wayland. In totale 278 nomi distinti con esito positivo fra le due piattaforme Qt. I tre modelli esterni controllati hanno conservato le impronte di partenza.
- Verificato su Linux x86-64. Restano da misurare Windows e macOS e un insieme più ampio di STEP e documenti reali. Nessuna modifica al formato dei documenti. Le modifiche sono locali, senza commit o pubblicazione.


## Priorità 4 · Risultati

Il [rapporto su raccordi e consumo di RAM](raccordi-priorita-4.md) descrive i test, i confronti incrementali e i limiti. Integrazione locale del 20 dicembre 2026. Tangenza esatta piano–toro per i tagli, esecuzione adattiva dei lotti con spline, compattazione dei nodi e dimensionamento dei vettori, riuso degli scarti dei fit lunghi nel solo raccordo corrente, senza cambiare le tolleranze. Sulla Piastra sono stati evitati cinque tracciamenti a parità di 79 archi. Sulla girante il controllo ha riusato 114 misure, di cui 32 sul Raccordo 10.

Dodici ricostruzioni per documento e versione. Mediane, tempi in millisecondi, memoria in MiB. Il picco dell’intero processo comprende le verifiche di firma. La colonna della memoria occupata è misurata separatamente con sonde glibc dopo la mesh su sei esecuzioni per documento e versione.

| Documento | Solo raccordi | Apertura | Picco RSS | Memoria occupata dopo mesh |
|---|---:|---:|---:|---:|
| Piastra.prt | 217,00 → 122,50 | 275,20 → 181,58 | 104,06 → 102,01 | 23,31 → 23,00 |
| girante.prt | 2560,00 → 2223,50 | 3251,29 → 2892,32 | 268,91 → 261,02 | 81,33 → 78,42 |

Il +6 MiB storico non si ritrova come crescita della memoria occupata dalle strutture dei punti 1–3. La quantità di pagine libere conservate dall’allocatore varia e la serializzazione per le firme contribuisce al picco. La sonda di restituzione delle pagine resta esterna. Restano da verificare le sessioni lunghe. Superati i 278 test distinti fra Qt offscreen e Wayland, inclusa la suite generale da 615 prove, 39 prove con sanitizzatori e il confronto di 36 corpi e genealogie. Aggiornata la mappa architetturale.

## Priorità 5 · Risultati

Il [rapporto sulle adiacenze vertice–spigoli](adiacenze-priorita-5.md) documenta soglie, casi sfavorevoli, memoria e controlli. Nei raccordi, la ricerca diretta riusa una risposta piccola. Dopo quattro scansioni una nuova richiesta può preparare un indice compresso solo su una topologia stabile e con ID sufficientemente densi. Limite di 4 MiB per indice, nessun dato persistente nel documento. A cinque o sei richieste distinte il costo iniziale può ancora superare il beneficio.

Visite agli spigoli per le stesse richieste, compresi i due passaggi di preparazione. Piastra da 35.648 a 3.552 e girante da 666.407 a 27.396. Indice singolo massimo rispettivamente di 1.604 e 3.540 byte. La riduzione riguarda soltanto la ricerca delle adiacenze. Seguono le mediane di dodici coppie per documento sulle build Release ordinarie.

| Documento | Raccordi in ms | Apertura in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra.prt | 124,50 → 123,00 | 183,26 → 182,21 | 105,20 → 104,22 |
| girante.prt | 2207,50 → 2203,00 | 2875,72 → 2886,60 | 267,47 → 267,65 |

Sui due documenti le differenze nei tempi complessivi, nei tempi dei raccordi e nel picco RSS restano entro la variabilità delle prove. Dopo la mesh, in sei coppie con sonde separate, la memoria mediana che glibc contabilizza come occupata varia di meno di 0,01 MiB. Verificati 278 test distinti con OpenGL su Wayland, 615 prove nella suite generale, 42 con sanitizzatori, 36 corpi e genealogie e 150.000 confronti delle adiacenze. Rigenerata e verificata la mappa architetturale.

## Priorità 6 · Risultati

Il [rapporto sulla memoria condivisa](memoria-priorita-6.md) descrive i limiti, il carico simultaneo e i compromessi. BVH, risorse PMR dei classificatori, adiacenze, anteprime preparate e copie delle viste condividono un tetto adattivo di processo fino a 128 MiB. Le anteprime possono impegnarne fino a tre quarti. Gli indici in uso restano validi. L’applicazione scarta copie ricostruibili, riduce le nuove prenotazioni e riprende gradualmente dopo la pressione. Le strutture attive, la B-rep e la VRAM hanno una contabilità distinta.

**Con dieci viste e anteprime sintetiche pesanti**, la RAM residente mediana a regime passa da 197,19 a 127,44 MiB (-35,4%). Dopo il segnale di pressione simulata scende a 69,77 MiB, con tutte le anteprime attive ancora valide. Nelle 24 coppie per documento i tempi di apertura restano entro la variabilità, ma il picco RSS aumenta di 5,50 MiB sulla Piastra e 12,26 MiB sulla girante. Le letture di Linux attribuiscono circa 6,9 MiB in più alle pagine del runner residenti. Il resto della differenza non ha una causa isolata.

Ventiquattro coppie per documento, mediane prima → dopo.

| Documento | Apertura in ms | Raccordi in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra.prt | 183,11 → 181,93 | 123,00 → 122,00 | 99,54 → 105,04 |
| girante.prt | 2902,83 → 2899,43 | 2231,00 → 2231,00 | 256,05 → 268,31 |

Ricompilati ForgeCAD e anteprima ribbon. 278 prove distinte verificate, inclusi OpenGL su Wayland e profili di raccordo in isolamento dopo un timeout di 60 s in parallelo. Suite generale da 615 prove, 45 con sanitizzatori, 36 corpi e genealogie, 2.400 anteprime su quattro viste. Aggiornata la mappa architetturale.

## Priorità 7 · Risultati

[Copia alla scrittura, misure e limiti](revisioni-priorita-7.md). Da 8 KiB di slot complessivi, un corpo pubblicato può condividere le sette tabelle. Ogni primo accesso mutabile ne duplica una. Gli ID topologici restano stabili e le genealogie rimangono distinte. I corpi in costruzione mantengono le copie private per le tabelle modificabili. Nella prima versione Body passava da 168 a 336 byte. L’estensione successiva lo porta a 192 byte.

Mediane prima → dopo, 16 coppie con risultati mantenuti vivi.

| Caso | Tempo in ms | Heap in MiB | Picco RSS in MiB |
|---|---:|---:|---:|
| AP0730, 64 revisioni di un vertice | 2,490 → 0,047 | 10,683 → 1,167 | 17,99 → 8,85 |
| AP0730, 64 pose rigide | 12,999 → 11,476 | 21,760 → 15,953 | 29,15 → 23,38 |
| Piastra sintetica a 256 fori, 32 revisioni di un vertice | 7,243 → 0,528 | 22,471 → 2,524 | 44,36 → 24,68 |
| AP0730, 64 revisioni con tutte le tabelle scrivibili | 2,453 → 2,507 | 10,683 → 10,734 | 17,98 → 18,09 |

Undo/Redo e le copie delle anteprime condividevano già la geometria. Le ricostruzioni forzate di Piastra e girante non hanno ripubblicato tabelle ereditate. Dodici coppie per documento.

| Documento | Apertura in ms | Raccordi in ms | Picco RSS in MiB |
|---|---:|---:|---:|
| Piastra.prt | 185,20 → 182,65 | 124,50 → 123,50 | 104,83 → 104,66 |
| girante.prt | 2901,12 → 2901,80 | 2236,50 → 2238,50 | 269,09 → 265,08 |

Ricompilati ForgeCAD e anteprima ribbon. Coperte 278 prove distinte, inclusa OpenGL su Wayland. Suite generale da 615 prove, 25 test adattivi ripetuti 32 volte, 50 con sanitizzatori, concorrenza della tabella con TSan e 41 confronti di geometria e genealogia. Mappa aggiornata.

## Estensione della priorità 7 · Assiemi e metadati

[Rapporto completo](assiemi-metadati.md). Un solo riferimento e una maschera per corpo. Body scende da 336 a 192 byte. I metadati aggiuntivi scendono da 168 a 24 byte. Sincronizzazione per corpo di destinazione con un gruppo fisso di mutex. Formato e soglia di 8 KiB invariati.

Mediane prima → dopo rispetto alla prima versione della priorità 7, 16 coppie in processi distinti.

| Caso | Tempo in ms | Heap in MiB | Picco RSS in MiB |
|---|---:|---:|---:|
| 16.384 prismi senza fori | 14,826 → 13,898 | 53,003 → 50,753 | 58,21 → 55,94 |
| 65.536 copie con topologia condivisa | 10,613 → 6,087 | 24,004 → 15,004 | 29,43 → 20,40 |
| 256 pose di AP0730 con otto worker | 12,757 → 11,338 | 63,827 → 63,794 | 72,24 → 71,93 |

Quattro coppie per modello. Apertura con le cache disponibili nel documento.

| Documento | Validi / feature | Cache | Triangoli visibili | Apertura in ms | Picco RSS in MiB |
|---|---:|---:|---:|---:|---:|
| 2550 PRT | 1196 / 1200 | 0 | 11685567 | 11887,80 → 11878,83 | 1611,77 → 1614,48 |
| Astina | 11 / 11 | 11 | 152786 | 638,75 → 635,39 | 892,96 → 892,63 |
| Scatola | 7 / 7 | 7 | 78918 | 268,73 → 271,74 | 454,47 → 455,45 |
| Piastra ASM | 10 / 10 | 10 | 73138 | 172,42 → 170,47 | 184,40 → 184,71 |

Su 2550 i quattro elementi vuoti erano presenti anche prima. Identici esiti, geometrie e mesh. Confrontate anche le firme delle pose costruite in memoria sulle geometrie dei quattro modelli. Le prove generate non rappresentano il numero di componenti salvati nei file.

Il picco RSS delle aperture varia di meno dello 0,3% su ciascuno dei quattro modelli. Il 2550 richiede circa 1,6 GiB di picco in entrambe le versioni e presenta 11,69 milioni di triangoli visibili. Su 1.196 corpi il risparmio diretto di 144 byte per involucro corrisponde a circa 0,16 MiB. La variazione dell’intero processo può facilmente superare questo valore. Quattro coppie per modello non bastano a dimostrare un vantaggio generale di apertura.

Ricompilati ForgeCAD e anteprima ribbon, 278 prove coperte con OpenGL su Wayland e 615 casi nella suite generale. Verificati 128 stati delle tabelle, 27 test adattivi per 32 esecuzioni, 52 con sanitizzatori, TSan sul contenitore e 41 confronti di geometria e genealogia. Mappa aggiornata.

## Estensione alle mesh del 2550

[Analisi, misure e verifiche delle mesh](mesh-2550.md). Per ogni corpo la scena sceglie fra canali diretti, indici a 16 bit e indici a 32 bit. Rimangono invariati i dati geometrici esatti, le tolleranze e il formato documento.

| Qualità intermedia, quattro coppie di aperture | Prima | Dopo |
|---|---:|---:|
| Capacità degli array CPU, MiB | 1.189,13 | 286,77 |
| Picco RSS mediano, MiB | 1.627,74 | 857,13 |
| Apertura mediana, s | 12,22 | 12,26 |
| Conversione nella prova isolata, ms | 747,32 | 565,33 |

Firme identiche per 1.196 corpi validi e 11.685.567 triangoli. Le quattro importazioni senza geometria agli indici 274, 281, 288 e 295 sono preesistenti. Alla qualità massima con 114.164.773 triangoli, la capacità degli array scende da 12.085,71 a 2.889,24 MiB. Il formato dei buffer grafici è invariato. Eseguibile e ribbon ricompilati, 278 prove coperte incluse le verifiche native OpenGL.

## Grandi allocazioni della scena

[Blocchi adattivi del 2550](blocchi-mesh-2550.md). Dal risultato del precedente intervento sulle mesh indicizzate si passa a una decisione sulla capacità di ciascun array. Su Linux i blocchi di almeno 128 KiB per punti, normali e indici usano pagine private con ripiego su Qt. Quando la qualità aumenta, a fine lotto il viewport chiede il rilascio delle pagine già libere dopo 256 MiB di nuovi canali e dopo 64 MiB all’ultimo lotto. Nessun parametro globale di glibc viene modificato.

| Misura | Prima | Dopo | Variazione |
|---|---:|---:|---:|
| RSS alla qualità massima, MiB | 4.150,38 | 3.408,16 | −17,9% |
| RSS al ritorno alla bassa, MiB | 756,05 | 521,46 | −31,0% |
| Picco campionato del ciclo, MiB | 4.150,76 | 4.046,57 | −2,5% |
| Apertura intermedia, s | 13,12 | 13,42 | +2,2% |
| Picco prova di apertura, MiB | 845,28 | 852,36 | +0,8% |

Quattro coppie di cicli di qualità e quattro di aperture. Stesse firme e stesse capacità logiche degli array. Il miglioramento della memoria a regime va distinto dal picco transitorio del cambio qualità. Build Release e ribbon aggiornate. Coperte 278 prove registrate, inclusa la prova grafica sul desktop.

## Estensione · Memoria grafica sul 2550

Il [rapporto sulla VRAM](vram-2550.md) documenta il crash NVIDIA durante la creazione di un buffer Vulkan e le verifiche sull’intero documento. Il renderer bgfx e la cache OpenGL usano direttamente indici a 16 o 32 bit quando i canali hanno lo stesso ordine. Il controllo del budget bgfx lascia una riserva e permette al menu di abbassare la qualità con un avviso.

Su Quadro RTX 3000 con 6.144 MiB, Alta dal menu usa 4.169 MiB per i buffer delle mesh con bordi, il picco di scheda arriva a 4.592 MiB e il ritorno a Bassa riduce i buffer a 189 MiB. La stima del vecchio formato è di 15,31 GiB per le sole facce. Su OpenGL il ciclo completo ha raggiunto 4.894 MiB di picco sulla scheda. Release, ribbon e 203 prove applicative verificate su Linux, compresa la verifica overlay su Wayland.

## Estensione · Memoria multipiattaforma

Il [rapporto di verifica](memoria-multipiattaforma.md) distingue i meccanismi comuni ispirati allo studio sulle rappresentazioni adattive e le misure specifiche del sistema. Pagine private per le mesh con mmap su Linux e macOS e VirtualAlloc su Windows, budget di RAM per cache e proiezioni, stima del processo e limite dei caricamenti su dispositivi unificati. Direct3D 11 usa l’adattatore DXGI della sessione bgfx quando disponibile.

Su macOS M1 compilata l’app Release e superate tre prove, incluso Metal. Su 128 MiB sintetici con i contenitori della mesh, il residuo mediano scende da 136,58 a 0,03 MiB e il tempo sale da 42,77 a 80,41 ms. Nella VM Windows 11 passano RAM e DXGI software. La creazione del device hardware fallisce nella sessione di servizio. Sul 2550 in Vulkan Linux i 2.240 blocchi dedicati in Alta tornano a zero in Bassa con la mesh iniziale identica.

## Estensione · Soglia adattiva delle mesh

Il [rapporto della soglia adattiva](soglia-mesh.md) documenta la scelta comune fra 64, 128 e 256 KiB in base a memoria, volume vivo e riuso misurato. Il 2550 in Alta passa da 2.240 a 2.677 blocchi dedicati. I cicli completati restituiscono tutte le pagine e riproducono la mesh in Bassa.

Linux Vulkan, 68,39 → 66,62 s, picco 4.549,86 → 4.585,52 MiB e ritorno in Bassa 923,23 → 910,15 MiB. Mac CPU, 80,27 → 81,20 s, picco 3.935,66 → 3.940,95 MiB e ritorno in Bassa 1.440,28 → 1.401,77 MiB. I file locali sono diversi.

Linux 279 prove superate. Mac 274 superate, una saltata e un errore geometrico di Applicatore riprodotto anche a soglia fissa. Su Windows passano le prove mirate e Direct3D hardware sul desktop VirtIO. Il servizio non riesce a creare il device hardware.

## Estensione · Transizioni di qualità con poca VRAM

Il [rapporto sulle transizioni](transizione-vram.md) documenta il recupero del budget dopo il ritiro delle mesh e i lotti per Metal e Direct3D unificati. Sul 2550 in Vulkan con budget limitato il riferimento si ferma al ritorno in Bassa. La nuova versione completa il passaggio in 2,77 s con un tentativo supplementare, allo stesso picco di 5.019 MiB della scheda. Sul Mac M1 il caricamento a lotti completa i tre cicli reali. Con 16 MiB utili su 32 corpi resta attivo il ripiego su Media.

Vulkan a budget reale, 85,89 → 86,52 s e 4.512,00 → 4.436,15 MiB di picco RSS. Su Metal, mediana di 80,99 s e 8.853,77 MiB RSS dopo la modifica. Confronti interni a ciascuna piattaforma. Linux 279 prove superate. Mac 274 superate, una saltata e un errore geometrico di Applicatore. Windows verificato su WARP e desktop VirtIO con buffer reali e carico sintetico.

## Priorità 8 · Costo delle decisioni

[Misure e limiti](costo-decisioni.md). 21 dicembre 2026, Linux, base bda227c. Venti scenari di raggi con ripetizione delle scelte. Su un core i due selettori isolati incidono per meno dell’1% nei casi osservati. La lettura della RAM impiega invece il 15,95% della CPU nella proiezione ripetuta di una curva sul cubo e lo 0,91% sullo STEP AP0730. La sonda con riuso per 100 ms riduce il tempo del primo caso del 18,29%. Sullo STEP non emerge un beneficio stabile. Restano da verificare memoria sotto pressione e contesa a più thread prima di integrare qualsiasi modifica.

Quattro cicli completi sul 2550 in Vulkan. Nelle due misure CPU, conteggi e scelta del formato, controllo delle pagine, letture RAM e prenotazioni GPU sommano circa 32 ms per ciclo, compresa la strumentazione. Il carico concorrente suggerisce ulteriori prove sulle cache condivise. Nessun cambiamento alle strategie operative.

## Priorità 9A · Campionamento RAM nelle proiezioni

[Confronto fra le due versioni](campionamento-ram.md). Riuso fino a 100 ms con almeno 4 GiB liberi e fino a 16 ms fra 2 e 4 GiB. Sotto i 2 GiB e oltre 8 curve o 2.048 facce si misura direttamente. Le letture puntuali e le grandi allocazioni di pagine invalidano il campione. Su una curva ripetuta il tempo CPU della proiezione scende del 18,62% sul cubo e del 7,85% sulla griglia a 384 facce. Sullo STEP e nell’intera funzione applicativa i tempi restano nella variabilità. Linux 279 prove superate, incluso OCCT. Superato il test nativo della memoria su Windows. Mac da verificare.

## Priorità 9B · Concorrenza nelle proiezioni

[Confronto con la 9A](contesa-classificatori.md). Undici puntatori atomici per lotto ai classificatori immutabili già preparati. Le collisioni tornano alla mappa protetta. A otto thread la durata su 32 curve scende del 26,25% sul cubo e del 24,33% sulla griglia a 384 facce. Su STEP e piastra forata il vantaggio a otto thread rimane incerto. Picco RSS stabile, 88 byte fissi in più per cache su Linux x86-64. Nessun cambiamento alle soglie di preparazione o alle prenotazioni globali.

## Priorità 9C · Costo di costruzione degli indici

[Confronto con la 9B](costo-indici.md). Margine di costruzione BVH per classi di costo, con 32 raggi residui nei cicli paralleli. Per 34 raggi a un thread sulla griglia da 384 facce il tempo CPU scende del 52,55% con 7.632 byte aggiuntivi. Adiacenze per vertici distinti noti nella genealogia dei raccordi. Su otto vertici della piastra a 64 fori il costo scende del 51,38% a parità di byte. Release Linux 279 prove superate. MinGW x64 compilazione degli oggetti, Windows e macOS nativi da verificare.

## Priorità 9D · Grandi assiemi

[Confronto con la 9C](grandi-assiemi-9d.md). Sul 2550, tre cicli per versione. Preparazione di Alta da 55,34 a 38,95 s (−29,6%), picco RSS da 4.082,7 a 3.982,6 MiB e CPU cumulata del ciclo +1,0%. Sette lotti adattivi con tetto indicativo di 1.536 MiB. Stessi triangoli, UV e normali nelle verifiche. Linux 279/279 e Vulkan superati. Esecuzione nativa Windows e macOS da verificare.

## Priorità 10 · Picco OpenGL

[Confronto con la 9D](picco-opengl-10.md). Sul 2550 il secondo fotogramma in Alta dopo la lettura diagnostica evita 2.476.486.724 byte di caricamenti. Tre cicli per versione sulla Quadro. Picco scheda da 5.258 a 2.932 MiB e RSS da 8.543,4 a 6.274,3 MiB. Nessuna ricarica aggiuntiva senza la lettura nella prova a 32 frame. Linux 279/279. Da approfondire il controllo di pan Vulkan intermittente anche sulla 9D.

## Priorità 11 · Lotti di tassellazione su più assiemi

[Confronto con la 10](lotti-assiemi-11.md). Mediane del passaggio ad Alta su cinque coppie per modello. Astina −31,3%, Scatola +12,4%, Piastra −10,3%, 1476 −28,3%. Su Scatola, ampliando a 20 coppie, Alta scende dell’8,0% con circa 4 MiB di picco in più. Sul 2550 un solo controllo, 48,15 → 47,88 s e +22,7 MiB di picco. Da verificare su macOS e Windows. Linux 279/279, incluse le prove OCCT (616/616).

## Priorità 12 · Copia alla scrittura e successivo intervento sul 2550

[Metodo, misure e verifiche](cow-e-tassellazione-2550.md). Su AP0730, 64 revisioni locali dopo l’estrazione dei gusci passano da 10,71 a 1,16 MiB di heap aggiuntivo. Dopo la 12, sul 2550 il ciclo completo passa da 48,38 a 42,70 s e la CPU cumulata scende dell’11,5%. La capacità cumulata dei vettori intermedi scende del 18,3%. Il picco RSS mediano cala di 37,0 MiB. Al ritorno a Bassa restano 20,4 MiB residenti in più. Superati i 279 test Linux. Una delle tre prove supplementari Vulkan ha mancato il controllo sullo spessore di un bordo.

## Priorità 13 · Memoria temporanea del tassellatore

[Metodo, misure e verifiche](memoria-temporanea-13.md). Sul 2550, tre cicli Alta → Bassa per processo. Tempo totale 114,19 → 114,35 s, picco RSS 4022,7 → 3906,2 MiB, RSS al ritorno 532,2 → 502,1 MiB. Crescite dei vettori di raffinamento −76,0%, capacità cumulata −20,8%. Su sei cicli consecutivi il picco scende di 54,6 MiB, il tempo aumenta dell’1,6% e la RAM al ritorno resta variabile. Linux 279/279. 3/3 prove supplementari Vulkan completate.

## Priorità 14 · Frammentazione e restituzione della RAM

[Metodo, misure e verifiche](arene-mesh-14.md). Due coppie di processi sul 2550 con sei cicli Alta → Bassa per processo. Mediane del tempo totale 204,86 → 203,94 s, del picco RSS 4017,7 → 4011,1 MiB e della RAM al ritorno 540,2 → 557,1 MiB. Al sesto ritorno la mediana scende di 79,0 MiB. Su tutti i ritorni aumenta di 16,8 MiB. Il picco cambia poco e la riduzione della frammentazione resta da dimostrare. Linux 279/279. 3/3 prove supplementari Vulkan completate.

## Priorità 15 · Apertura senza cache

[Metodo, misure e verifiche](apertura-219.md). Su Linux, primo fotogramma e prima selezione esatta in 94,75 s contro 242,43 s (−60,9%). Picco RSS +127,45 MiB. Identiche le firme dei 28 corpi e delle due mesh visibili.

## Priorità 16 · Distribuzione del lavoro sulle superfici dense

[Metodo, misure e verifiche](distribuzione-219.md). Su SurfaceModellingExample219 senza cache, due aperture per versione su Linux. Geometria selezionabile in 82,70 s contro 96,87 s. Picco RSS medio 3455,43 MiB contro 3828,48 MiB. Identiche le firme dei corpi e delle mesh.

**Stato dell’indice.** Misurata la priorità 8 e integrate 9A, 9B, 9C, 9D, 10, 11, 12, 13, 14, 15 e 16. Completati i sette interventi e le estensioni su assiemi, mesh, pagine e transizioni grafiche. Restano prioritari i due punti fuori tolleranza su Applicatore Mac, la build Windows completa con Qt e bgfx, la regressione Windows e il 2550 sul percorso Direct3D. Restano da approfondire il comportamento OpenGL su altre GPU e la stabilità del pan e dello spessore dei bordi in Vulkan. Analizzare il picco dell’ultimo lotto in Alta e la variabilità della RAM in Bassa su altre configurazioni e sessioni più lunghe.

## 2 gennaio · Tori rifilati

[Diagnosi e verifiche](disegno-02-01.md). In fk_tessellate la triangolazione toroidale verifica completezza e verso prima di raffinare. Il controllo aggiuntivo di tutti i vertici sulle diagonali interviene solo in recupero.

Il raggio minore limita il campionamento dei bordi di entrambe le facce incidenti. Il raffinamento controlla la rotazione della normale anche sui lati interni corti del toro. Alla convergenza divide i triangoli il cui baricentro supera la freccia. Oltre il 5% di scarto rispetto all’area integrata la faccia viene segnalata in failedFaces. Nessuna variazione delle tolleranze della B-rep.

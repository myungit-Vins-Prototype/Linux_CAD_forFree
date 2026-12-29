# Verifica dei 382 scarti di volume del 29 dicembre 2026

**Aggiornamento del 29 dicembre.** I 140 svuotamenti allora privi di
riferimento geometrico sono stati [verificati separatamente](volumi-140.md).
Le tabelle qui sotto conservano la situazione alla chiusura dei 382 scarti.

Il riferimento è ricavato dai parametri di costruzione, prima di misurare
il solido. Con la soglia relativa di 10⁻⁷ **tutte le 382 segnalazioni si
spiegano già sui volumi precedenti alla correzione del kernel**.
I due registri di Svuota usano le stesse geometrie e hanno 13 semi
segnalati in comune. Si contano quindi 369 geometrie distinte.

| Serie | Segnalazioni | Causa del confronto errato | Massimo relativo prima¹ | Dopo² |
|---|---:|---|---:|---:|
| rb | 37 | 32 calotte e 5 giunzioni nelle tasche | 2,37 × 10⁻¹⁰ | 3,78 × 10⁻¹¹ |
| sh2 | 43 | Offset della calotta | 2,25 × 10⁻⁹ | 6,21 × 10⁻¹⁰ |
| sh5 | 302 | Cambio di ramo al labbro | 6,33 × 10⁻⁹ | 4,45 × 10⁻¹⁰ |

¹ Due pose dei registri originali, stampati al milionesimo di mm³, confrontate
con il nuovo riferimento. ² Stessi solidi misurati dopo la correzione di
`fk_mass.cpp`, prima di arrotondare i valori per la tabella.
Il [registro per seme](volumi-382.csv) conserva entrambe le misure
precedenti, il vecchio riferimento, il nuovo, i due volumi ricalcolati e
il massimo dei loro scarti relativi. Tutti i volumi sono in mm³.
La colonna della causa identifica la carenza del vecchio confronto.
Una piccola componente di errore del kernel può coesistere.

## Come si ricava il riferimento

[Integrali delle sezioni e delle superfici](../kernel/tests/rounded_volume_reference.h).
Il riferimento usa solo la libreria standard. Integra numericamente
la geometria analitica con regole di Gauss. La verifica di convergenza
è numerica, senza una maggiorazione rigorosa dell'errore per ogni possibile
configurazione. Nessuna mesh o misura del kernel determina la formula
o la propagazione dei raccordi.

- **Sformo.** A quota z il fianco trasla di (z−z₀) tan a. Dall'area
  rettangolare si sottraggono gli angoli delimitati dagli archi e
  dalle intersezioni con i fianchi. Il centro della sezione circolare
  della calotta varia con la quota. Per una tasca si inverte il segno
  dello sformo e si sottrae il vuoto dal blocco. L'ordine di costruzione
  determina se il raccordo prosegue sul fianco adiacente o ne taglia
  il prolungamento. I cinque semi con raggi diversi sono 911, 1809,
  2288, 2411 e 3441. Il vecchio filtro accettava sul pezzo iniziale
  una differenza relativa fino a 10⁻⁶ e poi chiedeva 10⁻⁷ sul risultato.
  Tutti i 37 superavano già 10⁻⁷ con angolo nullo.
- **Svuota e tre raccordi.** La superficie interna si ottiene
  traslando ciascun punto della calotta lungo la sua normale. Un cono
  limitato da due cilindri più piccoli in generale dà un altro volume.
  Si usa il campo a divergenza unitaria (0, y−B(z), 0), con B(z)
  coordinata del fianco cilindrico interno. Il flusso sulle due pareti
  e sui piani orizzontali è nullo. Si integrano quindi solo la calotta
  traslata e le sue derivate analitiche. Il seme sh2 1370 evidenzia
  uno scarto di circa 2,087 mm³ nel riferimento originale.
- **Svuota aperto.** Il limite interno è l'inviluppo del fianco
  traslato e del cilindro esterno. Per spessore t e raggio R la
  radice sul tratto fisico è β = a + arccos(1−t/R) se β < π/2.
  Si separano gli intervalli a z = H−R+R sin β. Con il vecchio
  riferimento sh5, aggiungere questa sola quota risolve tutti i 302
  casi. Aumentare il numero di nodi senza separare i due rami
  lascia la convergenza sensibile alla posizione dell'incrocio.
- **Altri risultati di Sformo.** Quando il verticale minore segue
  il raccordo trasversale, l'integrale del canale usa la famiglia
  di sfere e il suo inviluppo. La scelta tra profilo cubico e polare
  si basa sul segno del Jacobiano ai nodi. È un riscontro numerico.
  Il riferimento copre anche gli 795 successi rb prima senza misura
  indipendente. Per i 140 successi di Svuota con canale interno
  fuori dalle ipotesi il riferimento segnala esplicitamente il limite.
  Questi casi non fanno parte dei 382.

## Correzione del kernel

Su cono e cilindro il piede di proiezione conserva l'azimut del punto
3D, a meno di π sull'altra falda. La derivata della coordinata u vale
(x y′−y x′)/(x²+y²) nel riferimento locale. La precedente soluzione
ai minimi quadrati usava il raggio del piede anche per un bordo 3D
leggermente fuori superficie. La differenza aumenta vicino all'asse.
Si applica la formula esatta quando l'integratore inverte il bordo 3D.
Il percorso con curva parametrica esplicita rimane invariato.

Vicino all'apice del cono entrambe le regole della quadratura potevano
saltare lo stesso picco. Sulle campate con rapporto fra i raggi estremi
maggiore di due si suddivide prima di integrare. La suddivisione si
arresta al polo, dove l'azimut è indeterminato. Senza questa precauzione
la posa ruotata di rb 3656 perdeva circa 0,000161 mm³. In sh 1689,
già entro soglia, lo scarto passa da circa 0,000504 a 0,00000015 mm³.
La correzione riguarda l'integrale di bordo. Non modifica raccordi,
offset, topologia, genealogia o tolleranze geometriche.

Una seconda sonda temporanea ha integrato tre flussi con divergenza
unitaria, uno per asse, invertendo l'ordine dell'integrazione in carta
rispetto al kernel. Sui 764 risultati dei registri la differenza relativa
massima delle 2.292 misure rispetto al volume aggiornato è 1,06 × 10⁻⁹
arrotondata per eccesso. Questa sonda riguarda le carte dei casi provati.

## Riproduzione

Dalla radice del progetto con la configurazione Linux di rilascio

```sh
cmake -S . -B forgecad-release
cmake --build forgecad-release --parallel 10 --target forgekernel_rounded_volumes
ctest --test-dir forgecad-release -R '^forgekernel_rounded_volumes$' --output-on-failure
python3 tools/run_rounded_volumes.py forgecad-release/kernel/forgekernel_rounded_volumes --jobs 2
forgecad-release/kernel/forgekernel_rounded_volumes rb:911 sh:1689
```

[Il test](../kernel/tests/rounded_volume_cases.cpp) genera i pezzi in
memoria. Fissa l'ordine delle estrazioni casuali, richiede una selezione
univoca dei segmenti, misura i contatti tangenti previsti dopo lo sformo
e controlla topologia, numero di gusci e mesh. La seconda posa ruotata
è riletta in binario sia in ingresso che in uscita. La mesh serve solo
al controllo aggiuntivo dell'1% già presente nelle matrici.
Il gruppo CTest include 22 semi, quattro prove a ±0,001 mm dalle due
soglie t = R(1−sin a) e t = R, e 60 confronti con l'offset sferico
in forma chiusa. La modalità `--reference` calcola solo il riferimento
dei semi indicati. Lo [script completo](../tools/run_rounded_volumes.py)
confronta il riferimento ricalcolato con quello archiviato, richiede
entrambe le pose entro 10⁻⁹ e tratta ogni rifiuto come un errore.

## Controlli estesi su Linux

La ripetizione delle prove originali usa i semi da 0 a 4.199 per rb
e da 0 a 2.999 per ciascuna delle due serie sh. La ripartizione degli
esiti resta identica con i riferimenti storici, incluse le vecchie
etichette VOLUME. Applicando il riferimento indipendente a entrambe
le pose si ottiene il seguente confronto.

| Serie | Esatti prima | Scarti spiegati | Nuove verifiche di volumi prima ignoti | Totale entro 10⁻⁷ | Validati senza riferimento esterno | Rifiuti | Sorgenti respinte | Esclusi |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rb | 3.022 | 37 | 795 | 3.854 | 0 | 294 | 46 | 6 |
| sh2 | 2.521 | 43 | 0 | 2.564 | 140 | 254 | 40 | 2 |
| sh5 | 2.262 | 302 | 0 | 2.564 | 140 | 254 | 40 | 2 |
| Totale | 7.805 | 382 | 795 | 8.982 | 280 | 802 | 126 | 10 |

Il massimo relativo sui 3.854 volumi rb stampati è 8,29 × 10⁻¹¹.
Su ciascuna serie di Svuota è 2,18 × 10⁻⁹. Le due serie sh ripetono
lo stesso insieme di corpi. Le 8.982 verifiche riguardano quindi 6.418
geometrie distinte. I rifiuti non sono classificati da questa misura.

### Differenze rispetto ai volumi registrati

Il confronto storico che richiede stringhe identiche a sei decimali
**non passa** dopo la modifica di `fk_mass`. Rispetto ai registri
di partenza cambiano 603 righe rb e 485 in ciascuna serie sh.
Nessuna variazione porta un successo oltre la soglia richiesta.
I registri originali e i criteri di confronto sono rimasti intatti.

Si sono rimisurati anche i corpi prodotti dal vecchio kernel e riletti
in binario, sia con il nuovo integratore sia con i tre flussi indipendenti.
La controprova include tutti i casi che cambiano al sesto decimale,
i 140 casi sh senza riferimento per la costruzione e il controllo
rb 3656, per un totale di 1.174 geometrie in due pose.
Nel seme 232 di entrambe le famiglie la quadratura fissa a 24 nodi
nella direzione u delle NURBS della sonda era insufficiente. Ripetendo
l'integrale con suddivisione adattiva si ottiene concordanza anche lì.
Lo scarto relativo massimo tra i tre flussi e il nuovo volume è
4,75 × 10⁻⁹. Nei 140 casi senza riferimento si controlla così
la misura della B-rep risultante, senza certificare che l'operazione
abbia generato la forma richiesta.

Nei casi rimisurati confrontabili con le sezioni, a precisione completa
il massimo relativo passa da 1,16 × 10⁻⁹ a 7,58 × 10⁻¹¹ per rb
e da 5,45 × 10⁻⁸ a 2,42 × 10⁻⁹ per sh. Quattro misure sh nelle due
pose si allontanano leggermente dal riferimento, con scarto relativo
finale al più 1,48 × 10⁻¹⁰.

### Rete di regressione

- Tutte le 1.176 prove di anelli sono concordi, comprese le 264
  della controprova e le 48 riservate. Nelle 6.480 catene principali
  e 72 riservate si contano 4.576 e 36 successi. Nessuno stadio
  riuscito in precedenza è perso o modificato secondo il comparatore.
  I 198 pezzi comuni sono concordi in due pose.
- Nel primo passaggio CTest, su 340 prove ne sono passate 332.
  Cinque hanno superato il tempo disponibile durante il carico
  parallelo. Sono falliti anche il gruppo dei pannelli e la prova
  sulle pose lontane. L'overlay OpenGL è stato saltato fuori schermo.
  Le sette prove sono passate nella ripetizione in serie, con gli
  stessi limiti. L'overlay è passato direttamente su Wayland.
  Il test aggregato è passato. I controlli sono stati svolti per
  gruppi durante il lavoro, senza una singola esecuzione interamente
  verde della build finale.
- La prova dei tagli obliqui ha richiesto la correzione distinta
  del [lato sorgente corto](booleane-tangenti.md#lato-sorgente-corto-nella-catena-41016).
  La riproduzione con la vecchia misura falliva nello stesso modo.
  Le matrici di anelli e catene sono state avviate dopo la modifica
  delle masse e prima di quella alla booleana. Sulla build finale
  si sono ripetute tutte le 10.200 prove rb, sh2 e sh5. Il confronto
  con la versione con le sole masse corrette dà zero variazioni
  sia degli esiti che dei volumi stampati.
- Applicazione Linux ricompilata. Provati automaticamente i pannelli
  Sformo in entrambe le modalità e Svuota su Wayland.
  Non sono stati verificati i gesti manuali, macOS o Windows.

### Confronto sui documenti

L'audit sui 23 PRT in copia riguarda 382 lavorazioni, un insieme
distinto dalle 382 segnalazioni delle vaschette. Gli errori preesistenti
restano 10 in Flacone3 e 3 in «prova con loft». Nessun errore di massa.
Rispetto a `current23.json` l'audit **segnala 15 differenze di volume**
con soglie invariate di 10⁻⁸ relativo o 10⁻⁶ mm³ assoluto. Gli altri
campi confrontati rimangono invariati. Il riferimento storico non è
stato sovrascritto. La ripetizione sulle 382 lavorazioni dopo la
correzione della booleana produce un rapporto JSON identico byte
per byte a quello ottenuto dopo la sola correzione delle masse.

| Documento | Lavorazioni segnalate | Massima variazione assoluta (mm³) |
|---|---:|---:|
| AP0730 | 3 | 0,0001943 |
| Applicatori Mary | 1 | 0,0009121 |
| FlaconeSephora | 3 | 0,0025423 |
| L407-P3 | 5 | 0,0286322 |
| Parallelepipedo | 3 | 0,00000176 |

Sono stati isolati i contributi di 867 facce cilindriche e 118 coniche
sulle stesse B-rep ricostruite. Una sonda indipendente ha usato una
primitiva analitica in azimut e l'integrazione per parti in dv, senza
la derivata du di produzione. La somma per lavorazione concorda con
il nuovo integratore entro 2,88 × 10⁻¹⁰ mm³. Questi contributi spiegano
tutte le differenze segnalate. Per esempio, nell'estrusione di L407-P3
la variazione è −0,03385888 mm³ sui coni e +0,00522670 mm³ sui cilindri.
La verifica riguarda i bordi proiettati delle superfici presenti nel
file. Nei punti campionati le curve importate distano dai propri
supporti fino a circa 0,00093 mm. La misura non certifica la forma
antecedente all'importazione.

I log numerici locali sono archiviati in
`forgecad-release/verifica-volumi-382/`. Non sono necessari alla
ripetizione delle 382 segnalazioni con il test permanente.

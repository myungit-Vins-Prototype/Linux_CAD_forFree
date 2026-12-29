# Svuota dopo Sformo con raggi diversi

**Aggiornamento del 29 dicembre.** Il limite del seme aggiuntivo 3449,
descritto in fondo al rapporto, è stato [risolto e verificato separatamente](svuota-3449.md).
Anche il [collasso parziale del 3285](svuota-3285.md) è ora risolto.

29 dicembre 2026 · Chiusura dei 140 casi senza riferimento della [verifica dei 382 scarti](volumi-382.md).

## Risultato

Tutti i 140 solidi riusciti hanno ora un riferimento indipendente dal kernel.
I semi di sh2 e sh5 coincidono, quindi le 280 righe dei due registri
rappresentano 140 geometrie. Le due pose sono un controllo ulteriore
per ciascuna geometria. Il [registro per seme](volumi-140.csv) riporta i raggi,
lo spessore, i riferimenti e i volumi in mm³ prima e dopo la correzione.
Il suffisso 0 indica la posa originale, 1 la posa trasformata e riletta.

| Trasversali prima dei verticali | Aperti | Chiusi | Totale |
|---|---:|---:|---:|
| Rv > Rt, cono rifilato | 54 | 23 | 77 |
| Rv < Rt, inviluppo di sfere | 46 | 17 | 63 |
| Totale | 100 | 40 | 140 |

| Confronto in doppia precisione | Scarto relativo massimo | Seme |
|---|---:|---:|
| Sformo prima di Svuota rispetto al riferimento | 5,05 × 10⁻¹¹ | 2613 |
| Svuota su edc6494 rispetto al riferimento | 6,17 × 10⁻¹⁰ | 232 |
| Svuota corretto rispetto al riferimento | 2,30 × 10⁻¹⁰ | 2613 |
| Fra le due pose dopo la correzione | 4,54 × 10⁻¹² | 2042 |
| Riferimento a due livelli di integrazione, 24 e 48 | 3,28 × 10⁻¹² | 1676 |
| Livello 48 contro 96 con intervalli di quota dimezzati | 5,46 × 10⁻¹² | 1676 |

**Due difetti di tangenza erano invisibili al controllo di volume.**
I semi 232 (chiuso) e 1320 (aperto) passavano già la soglia storica di
10⁻⁷. Sulle superfici costruite con il metodo generico la differenza
fra le normali unitarie arrivava rispettivamente a 4,64 × 10⁻⁶ e
1,83 × 10⁻⁵. In entrambi i casi il nuovo test fallisce su edc6494.
Il filtro di Svuota anticipava la costruzione esatta per le sole pezze
polari. Adesso considera anche le cubiche di Hermite e le pezze triangolari.
Il grado della superficie individua i candidati. La costruzione richiede
ancora la corrispondenza di appoggi, incidenze, poli e pesi e la verifica
del risultato. I due casi recuperano il contatto geometrico con scarto
inferiore a 10⁻¹¹. Gli altri 138 conservano i volumi in entrambe le pose
a tutte le cifre stampate (17 significative).

## Geometria del riferimento

Il [calcolo](../kernel/tests/rounded_volume_reference.h) usa i parametri
del grezzo, l'ordine dei raccordi, le selezioni, il piano neutro, lo sformo,
lo spessore e l'apertura. Non consulta la B-rep, la mesh o le proprietà di
massa. Il volume del guscio è la differenza fra pieno e cavità.

- **Cono rifilato.** Alla quota z, con angolo a e spessore t, il fianco
  interno dista (z−z₀) tan a + t/cos a dal fianco di partenza. Il cono
  ha centro fisso nella sezione e raggio Rv meno questa distanza.
  Si integra la porzione del disco delimitata dai due fianchi effettivi,
  compresi i tratti cilindrici. Un trasversale eseguito per primo può
  semplicemente tagliare il cono. Assegnargli la prosecuzione tangente
  del raccordo eseguito per secondo cambierebbe la forma del labbro.
- **Raccordo verticale minore.** La propagazione trasferisce il raggio
  minore lungo le catene tangenti fino a stabilizzazione. Si trattano
  separatamente le due estremità e ogni vertice raggiunto. Nelle zone
  di raccordo si ricavano dai vincoli la guida dei centri P(v) e il raggio
  q(v) della famiglia di sfere. La normale N soddisfa P′·N = −q′.
  Il corpo esterno usa P + qN. Un contatto interno regolare usa gli
  stessi centri e P + (q−t)N. Un raggio interno esaurito non prosegue
  con segno negativo. Sulla parte chiusa si sottrae una sola volta
  il segmento del cilindro minore già escluso dalle sezioni.
- **Apertura.** Il limite è l'inviluppo esterno tagliato dalle pareti
  interne e dal cono. Per ciascun arco si separano i cambi di supporto
  risolvendo le intersezioni con i piani nella forma
  d cos u + e sin u = l. Il flusso della differenza fra ascissa limite e
  ascissa dell'inviluppo integra il volume ancora da sottrarre.
  La sostituzione sin²(u/2) regolarizza le estremità a radice quadrata.

Le equazioni descrivono le superfici analitiche. Il volume è un integrale
numerico adattivo. La scelta della guida usa il segno del Jacobiano
esterno, con massimo analitico sull'arco e controllo numerico lungo la
guida in 513 punti e ai nodi di integrazione. La scelta è comune a
pieno e cavità. Il controllo non costituisce una prova per intervalli.
Il riferimento riguarda vaschette rettangolari con fasce di estremità
separate. Non certifica geometrie libere arbitrarie o casi rifiutati.

## Ripetizione

```sh
cmake --build forgecad-release --parallel 10 --target forgekernel_rounded_volumes
runner=forgecad-release/kernel/forgekernel_rounded_volumes
"$runner"
"$runner" --reference sh:232 sh:1320
python3 tools/run_rounded_volumes.py "$runner" --shell --jobs 2
python3 tools/run_rounded_volumes.py "$runner" --jobs 2
```

Il [test](../kernel/tests/rounded_volume_cases.cpp) riproduce le costruzioni in
memoria. La seconda posa ruota e trasla il grezzo, lo rilegge prima dello
sformo e rilegge anche il risultato di Svuota. Si controllano il volume
intermedio, la validità del corpo, le origini delle facce, il numero di
gusci e la mesh. Per i canali il controllo di tangenza usa 99 punti
interni per bordo e valuta le due normali nello stesso punto geometrico
sull'appoggio adiacente. Il taglio trasversale del labbro non richiede G1.
La proiezione è solo una misura e non modifica riferimenti o bordi.
Confrontando direttamente le due parametrizzazioni di bordo, piccoli
raggi residui possono amplificare lo scarto fra i punti nei semi 90,
1497 e 2336. Resta distinto il controllo di distanza dal bordo 3D.

Il controllo senza argomenti include i due lati del collasso del
cilindro propagato (spessore Rv ± 0,001 mm) e il seme esterno 3211.
Il confronto per registro richiede uno scarto relativo massimo di
10⁻⁹ in entrambe le pose, con riferimento riproducibile entro 10⁻¹⁰.
I 382 confronti storici restano separati e conservano le soglie originali.


## Matrici

Con il riferimento geometrico si ottiene la seguente copertura. Sono
state ripetute le 10.200 costruzioni con i programmi storici. Ogni
esito coincide con il registro finale della verifica dei 382 casi.

| Serie | Costruiti e verificati | Senza riferimento tra i costruiti | Rifiuti | Sorgenti respinte | Esclusi |
|---|---:|---:|---:|---:|---:|
| rb | 3.854 | 0 | 294 | 46 | 6 |
| sh2 | 2.704 | 0 | 254 | 40 | 2 |
| sh5 | 2.704 | 0 | 254 | 40 | 2 |
| Totale | 9.262 | 0 | 802 | 126 | 10 |

Si tratta di 6.558 geometrie distinte riuscite. Sui registri stampati
al milionesimo di mm³, l'errore relativo massimo è 8,29 × 10⁻¹¹
su rb e 2,18 × 10⁻⁹ nelle due serie sh. In ciascuna serie sh il solo
valore stampato che cambia è quello del seme 232, da 1469,948443 a
1469,948444 mm³. I 6.418 riferimenti preesistenti sono riprodotti
entro 1,38 × 10⁻¹⁵ relativo. Con la precisione completa del test
permanente, i 382 confronti precedenti su 369 geometrie distinte
restano entro 6,21 × 10⁻¹⁰.

In una controprova sui canali a raggio verticale minore con semi
da 3000 a 3499, le sette costruzioni riuscite (3092, 3107, 3126,
3175, 3211, 3333 e 3498) passano il controllo in due pose entro
3,64 × 10⁻¹² relativo. Nel campione selezionato restano separati
10 casi respinti alla sorgente, 15 allo sformo e 2 allo svuotamento.
Il conteggio non comporta una classificazione di legittimità dei rifiuti.

Nella verifica iniziale del seme 3285 il raggio dell'inviluppo attraversa lo spessore lungo
il percorso del canale chiuso. L'offset regolare si esaurisce. Nel
3449 il riferimento produce 2623,352349675 mm³ ai tre livelli di
integrazione. Il percorso esatto si ferma nella verifica della rete
triangolare, durante il confronto dei pesi normalizzati in checkNet.
Il tentativo generico incontra una normale singolare. I due casi esterni ai 140 sono stati ripresi nei rapporti indicati in apertura.

## Verifiche finali su Linux

- Le 1.176 prove di anelli concordano con il riferimento, comprese le
  264 della controprova e le 48 riservate. Le 6.480 catene principali
  e 72 riservate conservano 4.576 e 36 successi. Il comparatore non
  rileva stadi riusciti persi o modificati. Concordano anche i 198 pezzi
  comuni in due pose.
- L'audit dei 23 PRT in copia dà un rapporto JSON identico byte per byte
  a quello finale della verifica dei 382 scarti. Nessun errore di massa.
  Restano 10 errori di ricostruzione in Flacone3 e 3 in «prova con loft».
- CTest sulla build finale ha superato 339 prove su 340 senza errori.
  La prova OpenGL saltata fuori schermo è passata separatamente su Wayland.
  Sullo stesso ambiente sono passate le prove automatiche dei pannelli
  Sformo in entrambe le modalità e Svuota. Non sono stati verificati
  i gesti manuali, macOS o Windows.
- Mappa rigenerata e verificata, 1.038 file e 15.755 relazioni.
  I registri locali sono in `forgecad-release/verifica-volumi-140/`.

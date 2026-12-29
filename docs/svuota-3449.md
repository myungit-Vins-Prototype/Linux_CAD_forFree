# Svuota dopo Sformo, giunzione triangolare 3449

**Aggiornamento successivo del 29 dicembre.** I due rifiuti interni alla fascia di collasso e il caso aggiuntivo 3285 sono [risolti in entrambe le pose](svuota-3285.md). I conteggi sotto descrivono la prova precedente.

29 dicembre 2026 · Seguito della [verifica dei 140 svuotamenti](volumi-140.md).

## Riproduzione e risultato

Il seme 3449, esterno alle due matrici originali da 3.000 semi, genera
una vaschetta chiusa. Il verticale di raggio 1,071915983 mm incontra
due raccordi di fondo di raggio 2,701101139 mm. Lo spessore richiesto
è 0,762664301 mm. Prima della correzione la verifica dei pesi della
superficie interna falliva. Il successivo tentativo di approssimazione
falliva a sua volta sulla normale singolare al polo.

| Volume in mm³ | Risultato |
|---|---:|
| Riferimento indipendente | 2623,352349674615 |
| Posa iniziale | 2623,352349738578 |
| Posa trasformata e riletta | 2623,352349738582 |

Lo scarto relativo massimo è 2,44 × 10⁻¹¹. Il riferimento usa i parametri
del pezzo, le sezioni e il flusso attraverso l'inviluppo delle sfere.
I livelli di integrazione 24, 48 e 96 concordano alle cifre riportate.
Nella verifica della tangenza su 99 punti interni per lato lo scarto fra
normali unitarie dopo Svuota è inferiore a 4,15 × 10⁻¹¹ nelle due pose.

## Perché il percorso dei centri deve restare fisso

Sia P(v) il centro della sfera di raggio q(v). Sull'inviluppo la
normale unitaria N soddisfa P′·N = −q′. Sottrarre lo spessore t
dal raggio conserva la derivata. La parallela regolare ha pertanto
la stessa normale e lo stesso centro, con punto P + (q−t)N.

Il prisma ausiliario ha già il raggio trasversale ridotto a R−t.
La distanza fra gli assi resta invariata. Nella legge razionale
g(v) = g₀ + Dv/(1+βv), con q = R−g, per D positivo il coefficiente
β è D/q(0). Calcolarlo con q(0)−t modifica la traiettoria dei centri,
anche se i bordi adiacenti sembrano corretti. Questo spiegava lo
scarto fra i pesi omogenei. Per D negativo il coefficiente dipende
invece da g₀.

[La costruzione](../kernel/fk_draft_triangle.cpp) riceve da
[Sformo](../kernel/fk_draft.cpp) la profondità già usata per gli
altri canali. Ripristina il raggio esterno nella legge dei centri e
sottrae t alle sfere tramite la stessa formula razionale usata dal
verificatore. Restano attive la verifica di regolarità in Bernstein,
la corrispondenza dei poli e dei pesi e la verifica dei supporti.

## Altri vertici e cambio di posa

Una seconda causa di rifiuto è emersa estendendo la prova a più
vertici. Su una pezza estesa, l'inversione può trasformare la curva
al piede in una retta parametrica con ascisse diverse ai due estremi.
Anche in questo caso il bordo 3D può essere una sezione piana.
Al solo piede, già incidente al cilindro minore, si verifica che tutti
i poli della curva B-spline 3D appartengano al piano prescritto.
Con pesi positivi, l'intera curva sta entro la stessa fascia per la
proprietà di inviluppo convesso. Il controllo è lo stesso già usato
per le curve parametriche non lineari. Restano i vincoli agli estremi
della retta, i controlli delle sponde e la verifica della rete sorgente
su ogni campata. Nessun riaggancio di spigoli o aumento di tolleranza.

Sono passate dodici varianti, da uno a quattro vertici interessati,
con fondo raccordato e corpo chiuso, con apertura superiore e in
configurazione invertita (raccordi alla base opposta, angolo e piano
neutro trasformati). Scarto relativo massimo 1,11 × 10⁻¹⁰ in due pose.
La prova riguarda giunzioni fra cono e due cilindri identificabili
su un prisma sformato. Non è una verifica su superfici libere arbitrarie.

## Soglie e prove permanenti

I raggi estremi della famiglia di sfere determinano il primo e
l'ultimo collasso. I valori sono calcolati dai parametri del caso.
I quattro spessori sono verificati anche dopo rotazione e rilettura.

| Spessore in mm | Esito |
|---:|---|
| 0,895589340 | Parallela regolare, volume di riferimento 3048,647018300 mm³ |
| 0,897589340 | Collasso parziale, rifiuto esplicito |
| 1,048824566 | Collasso parziale, rifiuto esplicito |
| 1,050824566 | Triangolo interno esaurito, volume di riferimento 3533,630986703 mm³ |

Il [test in memoria](../kernel/tests/rounded_volume_cases.cpp) verifica
anche le normali e lo spessore di ciascuna pezza interna in 25 punti.
Le facce sono accoppiate tramite la genealogia. Restano i controlli
delle tangenze sui bordi, della validità, del volume del pieno e del
guscio e della coerenza con la mesh. La seconda posa viene riletta
sia prima dello sformo sia a operazione ultimata.

```sh
cmake --build forgecad-release --parallel 10 --target forgekernel_rounded_volumes
runner=forgecad-release/kernel/forgekernel_rounded_volumes
"$runner" --reference sh:3449
"$runner" sh:3449
"$runner"
python3 tools/run_rounded_volumes.py "$runner" --shell --jobs 2
python3 tools/run_rounded_volumes.py "$runner" --jobs 2
```

Senza argomenti si eseguono anche le soglie e le varianti con più vertici.
La soglia relativa di queste prove è 10⁻⁹. Il seme 3285 era ancora
rifiutato prima della [gestione del collasso parziale](svuota-3285.md).


## Controlli su Linux

La prova automatica su Wayland carica in memoria il pieno sformato
del seme 3449 nel pannello Svuota. Si controllano anteprima, conferma,
salvataggio e rilettura in memoria, ricostruzione, validità e volume.
Il campo mostra sei decimali e il valore iniziale viene conservato
se non lo si modifica. Si sono provati entrambi gli spessori.
I due corpi hanno 22 facce e mantengono lo stesso volume dopo la ricostruzione.

| Spessore iniziale (mm) | Riferimento (mm³) | Pannello (mm³) |
|---:|---:|---:|
| 0,76266430099494764 | 2623,352349674615 | 2623,352349738578 |
| 0,762664 | 2623,351376106379 | 2623,351376170341 |

Sono passate anche le prove automatiche abituali dei pannelli Sformo
nelle due modalità e Svuota. Non sono stati verificati i gesti manuali,
macOS o Windows.

- Sulle 10.200 prove delle matrici rb, sh2 e sh5 i risultati coincidono
  con la versione 94718f3 per esito e volume stampato in entrambe le pose.
  Le 6.558 geometrie distinte riuscite conservano il riferimento.
- I registri dei 140 svuotamenti e delle 382 segnalazioni passano
  a precisione completa entro 2,30 × 10⁻¹⁰ e 6,21 × 10⁻¹⁰ relativo.
  Riconfermati anche i sette successi aggiuntivi fra 3000 e 3499.
- Concordano 1.176 prove di anelli. Le 6.480 catene principali e le
  72 riservate conservano 4.576 e 36 successi, senza stadi riusciti
  persi o modificati.
- I 198 pezzi comuni sono concordi nelle due pose. L'audit delle
  copie dei 23 PRT produce un JSON identico byte per byte al precedente.
  Restano 10 errori di ricostruzione in Flacone3 e 3 in «prova con loft».
  Nessun errore di massa.
- CTest sulla build Linux finale ha superato 338 prove su 340 al primo
  passaggio. Il test dei profili di raccordo ha raggiunto il limite
  di 60 secondi ed è passato da solo in 42,06 secondi con lo stesso limite.
  La prova OpenGL saltata fuori schermo è passata su Wayland.
- Applicazione ricompilata in `forgecad-release`. Mappa verificata
  con 1.038 file, 15.755 relazioni e nessuna unità con diagnostica.
  Registri locali in `forgecad-release/verifica-volumi-3449/`.

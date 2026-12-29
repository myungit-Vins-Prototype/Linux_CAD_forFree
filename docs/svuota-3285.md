# Svuota, raccordo triangolare che si esaurisce lungo la guida

29 dicembre 2026 · Seguito di [Svuota 3449](svuota-3449.md).

Nel seme 3285 il guscio è aperto in alto. Il raccordo inferiore fra
un cono e due cilindri perde la sua sezione circolare solo dopo
una parte del percorso. Eliminare l'intero raccordo toglierebbe dalla
cavità appena 0,000013726044 mm³. Anche quel risultato sbagliato
supererebbe un controllo del volume con tolleranza relativa 10⁻⁷.

| Prova | Volume del guscio in mm³ |
|---|---:|
| Sezioni orizzontali indipendenti | 1966,041876083891 |
| Riferimento per flusso e sezioni | 1966,041876083677 |
| Kernel | 1966,041876082939 |
| Rotazione, traslazione e rilettura | 1966,041876082933 |

## Geometria

La guida esterna P(v) resta fissa. Il raggio residuo è
q₀ − t − Dv/(1 + βv), con t spessore e 1 + βv positivo.
Il numeratore è affine. Quando cambia segno, si taglia la rete
razionale con de Casteljau alla radice

    v* = (q₀ − t) / (D − β(q₀ − t)).

Si verifica il segno del criterio di regolarità sul tratto conservato.
Dove il raggio si annulla, i tre poli della sezione coincidono con
il centro della sfera. La cresta che prosegue oltre questo punto
è l'intersezione ellittica dei due cilindri interni.

- Con raggio decrescente rimane il tratto [0, v*], tangente al cono
  lungo il piede e ai cilindri lungo i due lati.
- Con raggio crescente rimane il tratto [v*, 1], una lente con due
  poli e due soli bordi di contatto, entrambi sui cilindri.

La mitra e il suo estremo sono identificati con le adiacenze delle
facce. La proiezione verifica il polo sull'arco così individuato e
determina il parametro di taglio. La nuova faccia eredita l'origine
della giunzione esterna. Il ramo richiede la rete e gli appoggi
riconosciuti della giunzione di Sformo con fianchi ortogonali in pianta.
Restano fuori da questa verifica le superfici libere arbitrarie.

Per il 3285 t = 0,529542323155 mm, q₀ = 0,546754867390 mm,
q₁ = 0,493196142490 mm e v* = 0,299318689502. Il polo cade
a z = 1,066091897538 mm. Lì le normali limite dei cilindri formano
un angolo di 71,78756°. La tangenza G1 vale sui lati regolari.
Se la normale a una riga contratta rimane singolare anche dopo
i campioni interni, si usa il limite lungo il meridiano richiesto,
con direzione ±(Suv × Sv), solo se il prodotto è regolare.

Nessun aumento di tolleranza. In caso di insuccesso del prisma
ausiliario si può riprovare quel passaggio con precisione dieci volte
più stretta, rispettando il minimo del kernel. Con la lente si usa
la risoluzione lineare per distinguere i due bordi nella booleana.
Restano attivi i controlli finali del corpo.

## Controprova indipendente

Per ogni quota e azimut φ si pone B = P′x cos φ + P′y sin φ,
C = P′z, g′ = −q′. La normale ha latitudine
ψ = asin(g′/hypot(B,C)) − atan2(B,C). La bisezione in v determina
la quota di P + (q − t)N. Sia p il vettore dal punto di contatto al
vertice del rettangolo residuo della sezione e sia e = (cos φ, sin φ).
Il taglio d'angolo vale ½ ∫ [(p·e′)² − (p·e)²] dφ.
Per il labbro superiore si interseca il profilo esterno col cono interno
prima di integrare in ordinata. A 48 pannelli si ottengono
23837,005351265369 mm³ esterni e 21870,963475181477 mm³ di cavità.

## Prove permanenti e limiti

Il test in memoria verifica la quota e il vertice topologico del polo,
la corrispondenza tramite genealogia, 25 campioni di posizione e normale
sulla parallela, la tangenza sui bordi regolari, il volume, la mesh e
la validità dopo rilettura nella seconda posa. Comprende i semi 3285
e 3449 sui due lati delle soglie a 0,001 mm, anche a 0,00001 mm
all'interno della fascia decrescente, il verso opposto, il raccordo
in alto, quattro arresti e quattro lenti sullo stesso corpo.

Il pannello Qt Svuota ha superato anteprima, conferma, salvataggio in
memoria e ricostruzione. Con il valore originale si ritrovano 25 facce
e 1966,041876082939 mm³. Con 0,529542 mm si ottengono 1966,040701822687
mm³ rispetto ai 1966,040701823426 mm³ attesi.

Sul prisma pentagonale, in posa iniziale, ruotata e specchiata,
il controllo richiede una lente con due poli distinti fra le soglie.
Verifica tre contatti esterni e due interni, sei prima del primo
collasso e tre dopo quello completo. Il volume sottrae al riferimento
della vaschetta il prisma triangolare obliquo del taglio.

In una prova aggiuntiva con spessori esattamente uguali ai raggi
estremi, sui due semi e nei due versi, solo q₁ del 3285 a raggio
crescente ha superato entrambe le pose. Gli altri sette casi restano
limiti del kernel. Non è dimostrata un'impossibilità geometrica.
Sono distinti dai casi interni a questa fascia.

```sh
runner=forgecad-release/kernel/forgekernel_rounded_volumes
"$runner" sh:3285 sh:3449
"$runner"
python3 tools/run_rounded_volumes.py "$runner" --shell --jobs 2
```

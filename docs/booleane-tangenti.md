# Booleane tra impronte tangenti

## Esercizio269 del 29 dicembre

Il documento originale è rimasto invariato. Si è lavorato su una
copia con impronta SHA-256
`614ff525a19338c10ab9337867c29076db7f577bcc2edc86c86e83276ead019e`.
Tutti i casi di regressione permanenti sono costruiti in memoria.

Al piano z = −21 le due circonferenze si intersecano in due punti.
I due archi racchiudono una piccola regione piana di circa
1,014 × 10⁻⁸ mm². La larghezza massima è circa 9,967 × 10⁻⁷ mm.
La vecchia unione accoppiava gli archi con gli stessi estremi e
falliva il controllo di appartenenza dell'unico bordo rimasto.

È stata confrontata anche la cucitura a 39 facce con un limite
analitico dello scarto su archi e rette. Conservava lo scarto fra
il bordo e il secondo appoggio. La versione adottata conserva invece
entrambi gli archi e la quarantesima faccia. Non modifica
`tolerantEnds`, le tolleranze di connessione ordinarie, quelle
dei file in ingresso o il controllo di validità. La misura
diagnostica su 41 punti per bordo ha dato uno scarto massimo
di circa 4,1 × 10⁻¹⁰ mm. Non è un certificato sull'intervallo
e non interviene nella scelta del risultato.

| Operazione | Facce con fusione | Facce senza fusione | Volume in mm³ |
| --- | ---: | ---: | ---: |
| Estrusioni 3 e 4 unite nei due ordini | 40 | 47 | 65078,127601266 |
| Sottrazione del blocco dopo l'unione | 46 | 53 | 65037,305215780 |

I volumi delle due estrusioni sono 59337,535147103 e
5740,592657491 mm³. La loro somma differisce dal volume ottenuto
di circa 3,3 × 10⁻⁹ mm³. Il volume di confronto per il taglio,
calcolato tagliando la terza estrusione separatamente e integrando
la sezione circolare rimossa dalla quarta, è 65037,30521577974 mm³.

### Taglio dopo l'unione

Il difetto era riproducibile anche sulla sola Estrusione 4 originale.
Il vertice (32, −24) è appena interno al disco. Sul lato y = −24
rimane un tratto reale lungo circa 1,282 × 10⁻⁶ mm. La suddivisione
lo eliminava e il successivo accorpamento degli estremi poteva
cancellarlo anche dopo una suddivisione più stretta.

## Come decide il kernel

1. Si provano le costruzioni ordinarie. Si registra se la
   suddivisione ha soppresso un tratto, se sono stati raggruppati
   estremi distanti, se nessuna delle due curve abbinate rispetta
   entrambi gli appoggi o se è impossibile classificare un frammento
   piano o complanare. Una lente più sottile del passo minimo di
   campionamento può non avere un punto interno classificabile.
2. Quando le prove ordinarie falliscono in questi casi fra solidi,
   `SeparateContacts` riparte dagli operandi con la connessione
   limitata a un decimo della risoluzione lineare. Così anche il
   confronto fra tratti con gli stessi estremi, che usa un fattore
   dieci, resta entro la risoluzione. Si evita la successiva fusione
   di estremi vicini. La storia nasce dalla nuova costruzione.
   Restano attivi i controlli estesi di `checkBody`.
3. Un taglio può anche chiudersi con un volume alterato. Per la sola
   sottrazione con utensile a facce piane, se è stato soppresso un
   intervallo e compare un vertice
   oltre la risoluzione su operandi precisi, si confronta il taglio con
   una ricostruzione separata. La si preferisce solo se conserva il
   numero di gusci e tutti i suoi vertici e bordi rispettano la
   risoluzione lineare. In caso contrario si conserva il risultato
   già valido con la sua storia. L'annullamento si propaga sempre.

Il vincolo sull'utensile riguarda solo la sostituzione di un risultato
già valido. Con un utensile curvo il breve tratto può essere la traccia
numerica di una tangenza. Sulla flangia 621 la sostituzione durante
il raccordo esterno cambiava il volume di appena 2 × 10⁻⁹ mm³ ma
impediva la cava successiva. La regressione permanente controlla
i dodici stadi in due pose. Il volume finale torna a 30436,42110795
mm³. La ricostruzione dopo un rifiuto resta applicabile anche agli
utensili curvi.

Nella tangenza esatta fra il perimetro di una faccia piana e un foro
si mantiene il contorno che passa due volte per lo stesso nodo.
Servono un nodo tangente comune isolato, estremi coincidenti entro
la risoluzione, versi opposti e area residua positiva. La verifica
usa i nodi di suddivisione esistenti. Due fori, due isole o contatti
multipli non ricevono questo trattamento.

## Verifiche Linux in Release

- Operazioni nel kernel con e senza unificazione e nei due ordini.
  Tutti gli otto tagli prima e dopo la rilettura B-rep sono validi.
- Prova con le API Qt di ForgeCAD fuori schermo. Nei due ordini,
  salvataggio del documento dopo unione e dopo taglio con e senza
  cache, otto riaperture e otto rigenerazioni. Controllati anche
  gli stadi caricati su richiesta, le dipendenze, la visibilità,
  i nomi persistenti, le origini di tutte le facce e l'identità
  binaria della B-rep all'interno di ciascun ordine.
- `kernel/tests/test_boolean_seams.cpp` esercita entrambe le pose,
  la seconda ruotata e riletta, e i due ordini. I riferimenti sono
  integrali di segmenti circolari. Per i solidi a solo contatto
  l'intersezione regolarizzata è vuota e la differenza conserva
  il volume del primo operando. La prova esterna R108/R40 verifica
  anche la precisione degli spigoli della lente.
- La sonda estesa confronta retta e cerchio, tangenza interna ed
  esterna fra cerchi, due pose, due ordini e due modalità di fusione.
  Sono 35 valori da −5 × 10⁻⁶ a +10⁻⁵ mm, contando separatamente
  i due zeri con segno. Su 840 unioni, 840 intersezioni, 840
  sottrazioni e 840 tagli successivi, nessun errore. Scarto massimo
  assoluto di volume inferiore a 4,4 × 10⁻¹⁰ mm³.
- La sonda sul taglio del solo cilindro varia il raggio attorno
  a 40 mm in 37 passi, due pose e due impostazioni di fusione.
  Prima si avevano 88 rifiuti, 30 esiti entro 10⁻⁷ mm³ e 30
  volumi con scarti fino a 4,1 × 10⁻⁶ mm³. La separazione dei
  contatti recupera gli 88 rifiuti. La verifica aggiuntiva sui
  tagli già chiusi recupera gli altri 30. Risultato 148 su 148.

Le prove riguardano il kernel e il percorso applicativo automatico
su Linux. Restano fuori la selezione manuale dal pannello, macOS e
Windows. Non si deduce una garanzia per tangenze multiple, superfici
libere arbitrarie o contatti al di sotto della precisione numerica.

## Lato sorgente corto nella catena 41016

Il riesame delle masse ha fatto emergere un rifiuto già riproducibile
con l'integratore precedente nella prova `ExtendedPoseDistantObliqueCuts`.
Durante la sottrazione della cavità un lato di circa 2,39 × 10⁻⁷ mm
era presente prima di suddividere le facce. I due estremi diventavano
lo stesso nodo su due facce senza tagli interni. Il controllo degli
intervalli prodotti dalla divisione non poteva individuarlo.

Se due estremi distinguibili di un lato sorgente finiscono nello stesso
nodo, il costruttore registra il contatto. Solo se l'operazione fallisce
si riparte dagli operandi originali con i contatti separati, compresa
la costruzione della genealogia. Restano invariati i risultati del primo
tentativo riuscito e le soglie. Verificati i sei casi `ExtendedPoseDistant`
e l'intero gruppo `forgekernel_shell_pose_extended_tests`.

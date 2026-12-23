# Apertura senza cache di SurfaceModellingExample219

21 dicembre 2026 · Priorità 15 · Linux x86-64, Xeon W-10885M, build Release, Wayland e OpenGL.

**Primo fotogramma e prima selezione esatta in 94,75 s**. La versione di riferimento impiegava 242,43 s. Il risparmio è di 147,68 s (60,9%). La lettura delle definizioni occupa circa 2 ms.

## Misure

| Fase | Prima | Dopo | Variazione |
|---|---:|---:|---:|
| Lettura del documento | 2,30 ms | 2,27 ms | −0,03 ms |
| Svuota 1 | 83,307 s | 31,817 s | −61,8% |
| Raccordo 27 | 34,692 s | 7,022 s | −79,8% |
| Solido cucito 40 | 93,536 s | 29,453 s | −68,5% |
| Lettura e caricamento incluse mesh e strutture di selezione | 242,239 s | 94,568 s | −61,0% |
| Primo fotogramma acquisito | 242,376 s | 94,714 s | −60,9% |
| Prima selezione esatta riuscita | 242,427 s | 94,748 s | −60,9% |
| CPU utente + sistema dell’intero processo | 948,72 s | 454,12 s | −52,1% |
| Picco RSS dell’intero processo | 3.752,27 MiB | 3.879,72 MiB | +3,4% |

Una coppia di esecuzioni consecutive in processi distinti, prima la base locale bda227c con gli interventi precedenti, poi la nuova build. Entrambe usano la stessa sonda e lo stesso file copiato. I tentativi con profilatori e le prove concorrenti sono esclusi. La variazione di RSS (+127,45 MiB) comprende l’intera prova, inclusi driver e serializzazione per il confronto finale. Il parallelismo sovrappone più aree di lavoro. Questa misura da sola non identifica quale allocazione abbia determinato il picco.

Il documento contiene 41 funzioni e 15 schizzi, con zero corpi e zero mesh salvati in cache. Il sistema operativo può avere le pagine del file in memoria. La misura inizia alla lettura del documento e termina al primo riscontro esatto su una faccia. Include il ricalcolo, le mesh visibili a qualità 1, l’inquadratura e la lettura del framebuffer della vista 1000 × 800. L’avvio di Qt, il tempo dei menu della finestra principale e il calcolo delle firme restano fuori da questo intervallo. I tempi delle singole funzioni possono sovrapporsi. Il conteggio CPU somma i tempi di tutti i thread. Le sonde riportano zero punti CUDA e zero coppie GPU in entrambe le versioni.

## Cosa cambia nel kernel

- Lo svuotamento calcola gli spigoli e poi le facce dell’offset su una topologia di sola lettura. Ogni risultato occupa la posizione assegnata in ordine topologico. I contratti delle curve sul piano e la scelta del primo errore conservano lo stesso ordine. Il fit usa al massimo otto worker per gruppi di almeno otto elementi, con percorso locale se già dentro un worker.
- Per orientare una shell la quadratura controlla il solo flusso che determina il volume con segno. Restano le soglie originali, i controlli sui contorni, la gestione degli avvolgimenti e il secondo passaggio a 1e-12 per i casi sottili o incerti. Le proprietà di massa complete mantengono le undici componenti.
- Sulle isoparametriche NURBS la base V e la derivata prima sono riutilizzabili per gradi da 1 a 5, solo sulla stessa superficie e allo stesso parametro. Ogni integratore di faccia conserva fino a 3 MiB di campioni per i primi 15 nodi di ciascun pannello. Oltre il limite o durante le suddivisioni si calcola direttamente. Tutto il riuso è locale alla singola operazione.
- Per gradi superiori a 5 si calcolano punto e derivata prima con una sola colonna della tabella di base. Per gli ordini successivi resta l’algoritmo completo.
- Nelle giunzioni tangenti G1 il confronto di grado e numero di nodi trasversali precede la copia delle reti di poli. La giunzione di posizione conserva la possibilità di uniformare partizioni diverse.

## Riproduzione

Usare una copia del documento. La finestra temporanea richiede un contesto grafico funzionante. Il comando esistente senza l’opzione aggiuntiva conserva la modalità senza finestra.

```bash
QT_QPA_PLATFORM=wayland FORGECAD_RENDERER=opengl FORGECAD_PROFILE=1 \
  /usr/bin/time -f 'real=%e user=%U sys=%S RSS=%M' \
  forgecad-release/forgecad_view_tests --document-mesh-benchmark \
  "$COPIA_219" --usable > misura.json 2> misura.log
```

Confrontare in JSON i conteggi della cache, le firme e gli errori in `bodies`, `pick`, `frame_seconds` e `usable_seconds`. Il campo RSS nel log usa KiB. La prova lascia intatto il file di origine.

## Verifiche

Le due versioni ricostruiscono senza errori 28 corpi validi e due mesh visibili con 54.672 triangoli. Sono uguali tutte le firme SHA-256 delle B-rep serializzate e delle mesh comprensive di normali, bordi e identificatori. Al centro della vista, pixel (500, 400), la selezione esatta riesce sul corpo 39, «Solido cucito 40».

I dieci test mirati sulle basi, sulle isoparametriche e sulla massa passano con AddressSanitizer e UndefinedBehaviorSanitizer sui moduli modificati. Il test di confronto tra offset seriale e parallelo passa con ThreadSanitizer sul modulo di offset. Le cinque unità del kernel compilano anche con MinGW-w64 per Windows x64. Le prove native di questa iterazione riguardano Linux. Restano da verificare i tempi su Windows e macOS.

La build Release di ForgeCAD, dei test e dell’anteprima ribbon è completata. Tutti i 279 test registrati sono stati verificati. Dei 204 test dell’applicazione, 203 sono passati in CTest e quello dell’overlay saltato nella sessione senza finestra è passato su Wayland. Superati i 74 test autonomi del kernel e il confronto con Open CASCADE, che comprende 618 prove su 618 riuscite. Tre passaggi nativi su Quadro RTX 3000 hanno verificato cache e overlay OpenGL, navigazione e anteprime Vulkan. Il generatore ha verificato la mappa di 972 file e 14.447 relazioni senza diagnostica.

## Prossime misure

«Svuota 1» e «Solido cucito 40» occupano ancora circa 61,27 s. Nel profilo della cucitura due facce cubiche con 78 × 1.294 poli proseguono dopo le altre. Il prossimo confronto utile è distribuire le loro campate tra i worker già disponibili mantenendo l’ordine delle somme e un limite esplicito alla memoria. Verificare anche la variabilità del picco RSS su più processi.

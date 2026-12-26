# Taglia superficie

## Uno strumento, più superfici

1. In **Superfici da tagliare** spunta uno o più corpi oppure cliccali con **Dalla vista**. Un secondo clic li deseleziona. Puoi anche preselezionarli prima di aprire il comando. **Tutte** e **Nessuna** agiscono sulla lista.
2. Scegli lo **Strumento** nella vista o nell’elenco. Può essere un corpo, una superficie, un piano o uno schizzo. Se il corpo scelto era incluso tra le superfici da tagliare, viene escluso automaticamente.
3. Per tagliare anche il corpo usato come strumento, attiva **Rifila anche lo strumento**. Con una sola superficie la stessa opzione si chiama **Rifila entrambi i corpi**. Nel caso di un piano o di uno schizzo lo strumento è solo un riferimento.
4. Scegli **Conserva le parti selezionate** oppure **Elimina le parti selezionate**. Spunta le parti nell’albero o cliccale nella vista. Cambiare modalità lascia ferme le spunte e inverte il risultato. **Mostra** isola una superficie o lo strumento. Passa il puntatore sulle parti per leggere **Da conservare** o **Da scartare**.
5. Conferma. Modifica il taglio nella storia per rivedere le scelte. Annulla ripristina i corpi in un solo passo.

![Due superfici, un solo strumento e otto parti disponibili nell’albero](images/forgecad-taglia-superficie.png)

Ciascuna superficie viene divisa esclusivamente dallo strumento. Con il rifilo dello strumento attivo, tutte le superfici selezionate dividono a loro volta lo strumento. Le sue parti compaiono nell’ultimo gruppo dell’albero. Puoi tenere qualsiasi combinazione che lasci almeno una parte complessiva, anche soltanto parti dello strumento. Tutti i corpi partecipanti vengono sostituiti dal risultato.

Con lo strumento intero, scegli almeno una parte per corpo e lascia almeno una parte di ciascuno. Lo strumento rimane disponibile. Se una superficie non viene divisa, toglila dalla selezione o cambia strumento. Il risultato è una funzione unica con componenti indipendenti, senza cucitura tra corpi diversi. Per i solidi il taglio lavora sulle facce, senza chiudere il volume.

Con uno schizzo, **Taglio passante** offre le regioni. **Proiezione sulla prima faccia incontrata** applica la stessa regola dentro/fuori o di divisione delle facce a ogni corpo.

## Altri tipi di taglio

**Più strumenti, una superficie** conserva la modalità con più strumenti e l’opzione **Rifila tutti i corpi**, in cui ogni corpo taglia tutti gli altri. **Tra due superfici (solidi)** conserva il volume compreso fra le due facce limite. Ogni modalità mostra solo i propri controlli.

## Implementazione

FCAD/FASM 109 consente trimSharedTool e trimBoth insieme. L’ultimo gruppo di trimRegions è lo strumento. Gli altri corrispondono a firstBody e booleanTools. Le selezioni vuote su singoli gruppi sono valide nel rifilo reciproco. cad_forge suddivide lo strumento con tutti i bersagli in ordine stabile, calcola le scelte per gruppo, cuce le parti interne al gruppo e raccoglie i risultati. La modifica di un rifilo a due corpi precedente ripristina i due punti storici nell’albero unificato.

FCAD/FASM 108 salva trimRemove e i punti delle parti selezionate per l’eliminazione. La rigenerazione ricalcola le parti rimanenti sul nuovo taglio. Le eventuali nuove regioni non indicate dai punti restano nel risultato. Le definizioni fino al formato 107 usano Conserva.

FCAD/FASM 107 distingue il taglio con strumento comune tramite trimSharedTool. firstBody e booleanTools indicano i bersagli ordinati. Lo strumento è secondBody, trimPlane o sketchIndex. trimRegions registra un gruppo di punti per bersaglio. La proiezione usa solo la regola di taglio e lascia trimRegions vuoto. In modalità Conserva un solo corpo con una sola parte usa trimKeep. Il rifilo semplice di due corpi usa trimKeep e trimToolKeep in entrambe le modalità. Il lettore continua a interpretare i rifili dei formati precedenti con le rispettive regole.

Il ricalcolo cerca la regione più vicina a ciascun punto sul corpo corrispondente e segnala scelte confluite nella stessa regione. Se cambia la topologia conviene controllare le scelte. Il dialogo riusa le regioni durante la selezione. cad_feature_build e cad_forge ricostruiscono le parti e la storia, cad_feature_dependencies distingue i corpi consumati dallo strumento. cad_document_io, cad_drawing_file, cad_element_names, cad_history_graph, forgeCad2026_feature_preview, gui e viewport_document gestiscono persistenza, dipendenze, anteprima e modifica.

## Modificare un taglio nella storia

Taglia e Dividi superficie mostrano i corpi anteriori alla funzione e il risultato in anteprima. I piani e gli schizzi successivi sono esclusi anche dalla scelta dello strumento. Il contesto dura fino alla chiusura del pannello, compresi i momenti in cui manca lo strumento. Annulla lascia il cursore nella posizione iniziale.

Prima della correzione, durante la modifica di Taglio 4 in Raccordo.prt l’anteprima nascondeva Cucitura 17 e Spessore 1, ma ripristinava anche sei superfici di Ripetizione 10 e Specchio 15 usate dalla cucitura. Accadeva persino con il cursore a 7/21. Il pannello ora memorizza i risultati precedenti una volta sola e conserva sulle righe degli schizzi gli indici del documento. La selezione dalla vista usa gli stessi indici. Nessuna modifica alle geometrie, alla tassellazione o al formato del file.

Verifica Qt fuori schermo sulla versione salvata a 20 passaggi e sulla variante a 21 con Cucitura 3 ricostruita in memoria. Sia subito dopo Taglio 4 sia a fine storia risultano sei regioni con quattro spunte, nessun corpo successivo e solo gli schizzi 1–3 fra gli strumenti. Verificati anche cambio di selezione, rimozione dello strumento, scelta dalla vista e annullamento.

## Prova del rifilo con più superfici e uno strumento

Tre quadrati perpendicolari da 100 mm². Ciascuna delle due superfici viene divisa in due metà. Lo strumento viene diviso in quattro quarti. Nella schermata, una metà per superficie e due quarti dello strumento producono 150 mm². Togliendo le due spunte delle superfici si ottengono 50 mm². Invertendo in Elimina restano 250 mm².

Una prova separata in memoria ha verificato tutte le 255 combinazioni non vuote delle otto parti nel calcolo geometrico, sia con Conserva sia con Elimina. Per ciascun risultato il controllo B-rep è passato e lo scarto assoluto rispetto alla somma delle aree attese è entro 1e-7 mm². Entrambi i casi di risultato vuoto sono stati rifiutati.

Su Linux la prova del comando e del pannello Qt offscreen ha verificato selezione multipla nella vista, preselezione, esclusione dello strumento dai bersagli, ripristino delle spunte, annullamento, modifica e riapertura con e senza cache. Controlli B-rep e 65 CTest superati. App in Release. Dopo due interruzioni della compilazione, solo tests/test_viewport.cpp è stato compilato senza ottimizzazione. Nessuna prova manuale sul desktop fisico o su altri sistemi.

## Verifiche del 26 dicembre 2026

Linux Release, 63 CTest superati. In tests/test_viewport.cpp due superfici perpendicolari da 100 mm² ciascuna, tagliate da una terza, generano due regioni ciascuna. La scelta di tre regioni dà 150 mm². Dopo annullamento, ripristino, salvataggio senza cache e modifica si ottengono 100 mm². Verificata anche la selezione di entrambe le parti prodotte da un piano su un singolo corpo.

Prova aggiuntiva in memoria con due superfici parallele da 10 × 10 mm. Un solo schizzo passante con due rette a ±1 mm divide ogni superficie in tre fasce. Le due esterne della prima e la centrale della seconda danno tre facce per 100 mm². Uno schizzo 4 × 4 mm proiettato su entrambe dà due facce per 32 mm². Aree confermate alla riapertura con e senza cache, nessun errore di validazione B-rep. Prove Qt offscreen, nessuna verifica su desktop fisico, macOS o Windows.

## Verifiche di Elimina

Release Linux, 63 CTest superati. Il test forgecad_solid_trim_tests verifica anche il cambio di modalità con spunte ferme, la selezione nella vista, il blocco se si elimina ogni parte di un bersaglio, annullamento, ripristino e riapertura con e senza cache.

Su tre fasce da 40, 20 e 40 mm², lo stesso clic sulla fascia centrale ha prodotto un’anteprima di 20 mm² con Conserva e 80 mm² con Elimina. Una seconda spunta su una fascia laterale ha lasciato 40 mm². La selezione totale ha bloccato la conferma. Dopo il ripristino della sola spunta centrale, conferma e riapertura senza cache hanno mantenuto modalità, spunta e 80 mm².

Su due superfici parallele, l’eliminazione delle due fasce centrali ha lasciato quattro facce per 160 mm² con e senza cache. Aggiungendo una terza retta allo schizzo di taglio il risultato ha mantenuto tutte e sei le facce esterne, sempre per 160 mm². Allargando la fascia da eliminare il risultato è passato a 140 mm². Due punti di eliminazione confluiti nella stessa parte hanno prodotto una segnalazione.

Altre prove in memoria hanno verificato la lettura della definizione 107 con Conserva e il ricalcolo dopo riapertura del rifilo reciproco di due corpi (100 mm²), del taglio con due strumenti (75 mm²) e del rifilo reciproco di tre corpi (75 mm²). I risultati validi hanno superato il controllo B-rep. Le prove del pannello usano Qt offscreen su Linux.

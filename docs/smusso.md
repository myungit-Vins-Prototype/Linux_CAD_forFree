# Smusso e Raggio

Il pannello di Smusso era separato da quello di Raggio. L’obiettivo è offrire la stessa selezione, i comandi e le quattro schede conservando le misure proprie dello smusso.

## Geometria

In kernel/fk_blend.h e kernel/fk_blend.cpp lo smusso con profilo usa la stessa verifica di percorsi, campi e stazioni del raccordo. In kernel/fk_blend_surface.cpp la distanza è misurata sui due supporti nel piano normale allo spigolo. La prima implementazione della scheda Conico curvava la sezione trasversale e produceva un arrotondamento. La sezione dello smusso ora unisce sempre i punti sulle due facce con un segmento.

In **Conico** la prima quota vale per entrambi gli estremi. La seconda quota vale a metà della lunghezza di ciascun percorso, compresi i tratti tangenti propagati. Il valore iniziale proposto al centro è 1,5 volte la distanza iniziale agli estremi. Per una legge asimmetrica è disponibile **Variabile**, con stazioni indipendenti.

Con lunghezza L e ascissa curvilinea s, si pone x = 2s/L − 1. La distanza è Dcentro + (Destremi − Dcentro) y, dove y è la radice continua da 0 a 1 di

    2 (1 − ρ) y + (2ρ − 1) y² = x²

La conica è ellittica sotto 0,5, parabolica a 0,5 e iperbolica sopra 0,5. Il controllo alternativo specifica il raggio di curvatura del grafico della distanza al centro, R = L² (1 − ρ) / (4 |Destremi − Dcentro|). Le distanze devono essere diverse per imporre un raggio finito. Per più percorsi il raggio deve essere compatibile con la famiglia scelta su ciascuno. Con ρ e due misure uguali il risultato è costante.

La chiusura a zero usa la legge di variazione sui rami di un vertice completo.

cad_forge.cpp risolve le facce e le catene. forgeCad2026_feature_preview.cpp e cad_pattern_variation.cpp usano i parametri del profilo. Il formato 113 in cad_document_io.* impedisce ai vecchi lettori di scambiare i nuovi smussi per smussi costanti. I formati precedenti conservano la propagazione, unico parametro di raccordo usato per gli smussi precedenti.

## Pannello

forgeCad2026_dialogs_fillet.cpp costruisce entrambe le funzioni. Il pannello separato di forgeCad2026_dialogs_solids.cpp è stato rimosso. forgeCad2026_gui.cpp mantiene separate le ultime impostazioni. forgeCad2026_viewport_selection.cpp filtra le giunzioni tangenti, forgeCad2026_fillet_handles.cpp mostra D per le distanze e R per i raggi. Nelle lamine incrociate fk_blend_crossing.* mantiene il tipo richiesto dopo il taglio. forgeCad2026_viewport_document.cpp considera i lati indicati in vista anche quando le due facce sono le stesse.

## Verifiche

La prova geometrica iniziale su dodici casi è riuscita su dieci. Due piramidi con distanza variabile e chiusura a zero fallivano vicino alla punta. Il calcolo ora usa la direzione interna di ogni faccia per evitare che la soluzione attraversi lo spigolo. Ripetizione riuscita sui dodici casi. Le prove BlendChamferProfiles e BlendCrossingSheets in kernel/tests/test_blend_convex.cpp controllano anche volumi di riferimento, vertice, validità e origine delle facce.

Prima prova Qt mirata fuori schermo. Invio nella casella confermava la funzione invece di aggiornare la misura. Corretto il trattamento del tasto. Superati i 162 controlli di tests/test_chamfer_preview_editing.h e le prove di tests/test_advanced_fillets.h e tests/test_fillet_selection_review.h su pannelli, geometria, salvataggio e selezione. Per Conico in Smusso, controllate sette sezioni per famiglia, con distanza su entrambe le facce e punto medio del segmento. Su bordo da 30 mm la parabola con 3 mm agli estremi e 1 mm al centro toglie 47 mm³ in anteprima e dopo conferma. Con 1 mm agli estremi e 3 mm al centro toglie 87 mm³ anche su un bordo diviso al 40%, con entrambi i tratti scelti o con propagazione dal primo.

## Risultati Linux Release

L’eseguibile forgecad è stato ricompilato. Le prove Qt fuori schermo con gli oggetti Release hanno ripetuto i controlli del pannello e l’apertura dal comando della finestra principale. Sulla base 20 × 16 × 30 mm con bordo da 30 mm, la modifica della sola distanza centrale della parabola da 2 a 1 mm ha portato il volume asportato da 83 a 47 mm³. Alla conferma sono rimasti 47 mm³. Lo smusso costante da 2 mm ha tolto 60 mm³, il raccordo da 2 mm ne ha tolti 25,7522. Le prove 2 × 3 mm e 2 mm a 30° hanno dato 90 e 34,641 mm³.

Superate 62 prove di forgekernel_blend_profile_tests. Altri nove casi in memoria hanno verificato corpi validi su bordo circolare chiuso e spigolo rettilineo, con le tre famiglie di coniche. Sullo spigolo rettilineo il controllo per ρ e quello per raggio hanno dato gli stessi volumi. La vista architetturale locale è aggiornata e sono state verificate le chiamate tra pannello, anteprima, modello, kernel e test. Nessuna prova manuale con il mouse fisico o sulle altre piattaforme.

Dopo una prima interruzione con codice 143 durante la compilazione dei test, la build Release di forgecad, forgecad_view_tests, forgekernel_tests e forgekernel_blend_profile_tests è riuscita. Superati anche i sette test filtrati con Chamfer e 38 CTest mirati su selezione, anteprima, misura, pannelli, salvataggio, disegno collegato, storia e rigenerazione. Non è stata eseguita l’intera suite del progetto.

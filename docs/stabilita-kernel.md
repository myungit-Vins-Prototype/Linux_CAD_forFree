# Stabilità del kernel e ottimizzazioni adattive

23 dicembre 2026. Prima della revisione è stato pubblicato `14a0db6` su `origin/main`. Il confronto usa anche `5fba53e`, precedente a `bda227c`. Con “Redis” si intende qui il modello adattivo interno di rappresentazioni e cache, senza un servizio Redis esterno.

## Punto di partenza

23/12 [Bottle2](bottle2-deformazione.md) R5 e [Spessore](bottle2-spessore.md) 23,812→1,816 s. Deforma F0 49 solidi ±lamina, conteggio per regione, fit periodico, piano differito. App e runner Linux, Undo/Redo 31CT/638 kernel OK. Altri due SIGABRT R1 su 32 facce+4 bordi. Quadratura riprodotta anche prima del modello Redis con kernel 5fba53e su stessa B-rep. fk_profile parametro locale, fk_classify box conservativo, test_curve_algo. R1 36/49 con riapertura OK, variante con lamina rifiutata. Release 639/639. 16CT+1 timeout sotto carico passato solo 33,15 s. Indice e generate_architecture, mappa 979/14663 e diff OK.

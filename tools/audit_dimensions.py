#!/usr/bin/env python3
"""Varia una quota per volta su copie PRT e verifica il primo errore.

Senza --manifest genera una campagna completa. Il rapporto prodotto è anche
un manifesto ripetibile, compatibile con il CSV della verifica 01/01.
Codici di uscita: 0 invariato, 1 differenze, 2 campagna incompleta.
"""
import argparse
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
import csv
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from audit_prt import digest

FACTORS = {"distanza": ("1.07", "0.93"), "quota": ("1.04", "0.96"),
           "raggio": ("1.08", "0.85"), "spessore": ("1.1", "0.9")}
PARAMETER = ["genere", "indice", "id_persistente", "nome", "tipo", "campo_o_indice_vincolo",
             "parameterId", "tipo_vincolo", "valore"]
BASE = ["n", "modello", "sha256_prt", *PARAMETER, "fattore", "valore_nuovo"]
MODES = ("ricostruito", "aperto")
FIELDS = BASE + [f"{field}_{mode}" for mode in MODES
                 for field in ("errori", "primo_errore", "categoria", "esito", "rifiuto")]


def category(message):
    """Etichetta il primo sintomo. Non attribuisce automaticamente la causa a chi modella."""
    s = message.casefold()
    if not s:
        return "ok"
    if any(t in s for t in ("riferimento", "spigolo non esiste", "appoggio non risolto",
                            "scelti non esiste", "faccia non esiste")):
        return "riferimento"
    if any(t in s for t in ("non incontra una sezione", "raggio troppo grande", "bordi liberi",
                            "profilo attraversa l'asse", "non formano un contorno chiuso")):
        return "limite geometrico"
    if any(t in s for t in ("body::", "blendedges:", "offset:", "quadratura:", "cucitura:",
                            "riempimento:", "booleanoperation:")):
        return "kernel da verificare"
    return "da verificare"


def same_first(expected, actual):
    # Il programma originale conservava 170 caratteri del messaggio e
    # ometteva l'ID della lavorazione. Non rimuovere ID interni alla diagnosi.
    def normalize(s):
        return re.sub(r"(?<=\d),(?=\d)", ".", s)
    if " [ID " not in expected.partition(":")[0]:
        actual = re.sub(r" \[ID \d+\](?=:)", "", actual, count=1)
        # I log precedenti usavano la barra verticale come separatore
        # anche dentro i nomi topologici, ad esempio "E(|f2:side...)".
        if len(expected.partition(": ")[2]) == 170 or (expected.endswith("E(") and actual.startswith(expected+"|")):
            actual = actual[:len(expected)]
    return normalize(expected) == normalize(actual)


def key(row):
    return tuple(row[k] for k in ("genere", "indice", "campo_o_indice_vincolo"))


def audit(args, name, rows):
    def invoke(*command):
        run = subprocess.run([args.runner, "--audit-dimensions", *command], cwd=folder, text=True,
                             env=dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_STYLE_OVERRIDE="Fusion",
                                      QT_QPA_OFFSCREEN_NO_GLX="1"),
                             check=True, capture_output=True, timeout=args.timeout)
        return [line.split("\t") for line in run.stdout.splitlines() if "\t" in line]

    paths = [args.directory / name]
    if args.manifest:
        paths.append(args.manifest.parent / "prt" / name)
    source = next((p for p in paths if p.is_file() and (not rows or digest(p) == rows[0]["sha256_prt"])), None)
    if not source:
        raise ValueError(f"{name} assente o impronta diversa")
    with tempfile.TemporaryDirectory(prefix="forge-dim-") as folder:
        path = Path(folder) / name
        shutil.copyfile(source, path)
        sha = digest(path)
        fields = {}
        for data in invoke("elenco", path):
            if len(data) != len(PARAMETER):
                raise ValueError(f"{name} elenco non valido")
            item = dict(zip(PARAMETER, data))
            if item["tipo"] not in FACTORS:
                continue
            if item["genere"] == "corpo":
                item["parameterId"] = item["tipo_vincolo"] = ""
            fields[key(item)] = item
        if not rows:
            rows = [dict(p, modello=name, sha256_prt=sha, fattore=f,
                         valore_nuovo=str(float(p["valore"])*float(f)))
                    for p in fields.values() for f in FACTORS[p["tipo"]]]
        command = []
        for r in rows:
            p = fields.get(key(r))
            if (r["sha256_prt"] != sha or not p or any(r[k] != p[k] for k in PARAMETER[:-1])
                    or not math.isclose(float(p["valore"]), float(r["valore"]), rel_tol=1e-14)
                    or not math.isclose(float(r["valore"])*float(r["fattore"]), float(r["valore_nuovo"]), rel_tol=1e-14)):
                raise ValueError(f"{name}, riga {r.get('n')}, parametro o valore non coincidente")
            command.extend((*key(r), r["fattore"]))
        if not rows:
            return []
        results = {}
        for mode, label, count, first, rejected in invoke("prova", path, *command):
            if mode == "nominale" and int(count):
                raise ValueError(f"{name} nominale in errore, {first}")
            if mode == "schizzo_non_risolto":
                mode = "ricostruito"
            results[mode, label] = (count, first, rejected)
        if ("nominale", "-") not in results:
            raise ValueError(f"{name} nominale mancante")
        output = []
        for row in rows:
            out = {k: row.get(k, "") for k in BASE}
            for mode in MODES if row["genere"] == "corpo" else MODES[:1]:
                n, msg, rejection = results[mode, " ".join((*key(row), row["fattore"]))]
                expected = row.get("errori_"+mode, "")
                first = row.get("primo_errore_"+mode, "")
                changed = (n != expected or not same_first(first, msg)
                           or ("rifiuto_"+mode in row and rejection != row["rifiuto_"+mode]))
                out["errori_"+mode] = n
                out["primo_errore_"+mode] = msg
                out["rifiuto_"+mode] = rejection
                out["categoria_"+mode] = category(rejection or msg)
                out["esito_"+mode] = ("diversa" if changed else "uguale") if expected else "nuova"
            output.append(out)
        return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path, help="forgecad_view_tests")
    parser.add_argument("directory", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--manifest", type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--timeout", type=int, default=7200, help="secondi per modello")
    args = parser.parse_args()
    args.runner = args.runner.resolve()
    if args.report.exists() or args.jobs < 1 or args.timeout < 1 or not args.runner.is_file():
        parser.error("specificare un nuovo file CSV, un eseguibile e limiti positivi")
    groups = defaultdict(list)
    if args.manifest:
        with args.manifest.open(newline="", encoding="utf-8-sig") as src:
            for row in csv.DictReader(src):
                if Path(row["modello"]).name != row["modello"]:
                    parser.error("nome del modello non valido")
                groups[row["modello"]].append(row)
    else:
        for path in sorted(args.directory.iterdir()):
            if path.is_file() and path.suffix.lower() == ".prt":
                groups[path.name] = []
    if not groups:
        parser.error("nessun modello")
    counts = defaultdict(int)
    failed = False
    total = 0
    with ThreadPoolExecutor(args.jobs) as pool, args.report.open("x", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, FIELDS)
        writer.writeheader()
        tasks = {n: pool.submit(audit, args, n, rows) for n, rows in groups.items()}
        for name, task in tasks.items():
            try:
                for result in task.result():
                    total += 1
                    if not result["n"]:
                        result["n"] = total
                    writer.writerow(result)
                    for mode in MODES:
                        if "esito_"+mode in result:
                            counts[result["esito_"+mode]] += 1
                stream.flush()
            except (OSError, KeyError, ValueError, subprocess.SubprocessError) as error:
                failed = True
                print(f"{name} prova incompleta, {error}", file=sys.stderr)
    print(total, "variazioni", dict(counts))
    return 2 if failed or not total else int(bool(counts["diversa"]))


if __name__ == "__main__":
    sys.exit(main())

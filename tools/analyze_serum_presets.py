#!/usr/bin/env python3
"""Analyse les presets Serum 1 (.fxp) fournis dans serum_presets/.

Le format FXP contient un chunk zlib ; une fois décompressé, les 299
paramètres VST normalisés (0..1) sont à l'offset 0x3460, dans l'ordre de
SYParameters. Les sources/destinations de la matrice de modulation ne sont
pas exposées dans ce bloc, mais les montants (Mod N amt/out) le sont.
"""
import argparse
import json
import math
import os
import statistics
import struct
import tempfile
import zlib
from collections import Counter, defaultdict

PARAM_OFFSET = 0x3460
PARAM_COUNT = 299

# Indices des paramètres Serum utiles (SYParameters 1.334).
P = {
    "master": 0,
    "a_vol": 1, "a_pan": 2, "a_oct": 3, "a_semi": 4, "a_fine": 5,
    "a_unison": 6, "a_unidet": 7, "a_uniblend": 8, "a_warp": 9,
    "a_wtpos": 11, "a_randphase": 12,
    "b_vol": 14, "b_unison": 19, "b_warp": 22, "b_wtpos": 24,
    "noise_level": 27, "sub_level": 33,
    "env1_atk": 35, "env1_hold": 36, "env1_dec": 37, "env1_sus": 38, "env1_rel": 39,
    "fil_type": 44, "fil_cutoff": 45, "fil_res": 46, "fil_drive": 47,
    "fil_var": 48, "fil_mix": 49, "fil_stereo": 50,
    "env2_atk": 51, "env2_hold": 52, "env2_dec": 53, "env2_sus": 54, "env2_rel": 55,
    "env3_atk": 56, "env3_hold": 57, "env3_dec": 58, "env3_sus": 59, "env3_rel": 60,
    "verb_wet": 81, "verb_size": 82,
    "eq_enable": 161,
    "dist_wet": 96, "dist_drive": 97,
    "flg_wet": 103, "flg_rate": 105, "flg_dep": 106, "flg_feed": 107,
    "phs_wet": 109, "phs_rate": 111, "phs_depth": 112, "phs_freq": 113,
    "cho_wet": 116, "cho_rate": 118, "cho_depth": 121,
    "dly_wet": 124, "dly_time": 129, "dly_feed": 132,
    "comp_thr": 135, "comp_ratio": 136, "comp_att": 137, "comp_rel": 138,
    "hyp_wet": 147, "hyp_rate": 148, "hyp_detune": 149, "hyp_unison": 150,
    "dist_enable": 154, "flg_enable": 155, "phs_enable": 156,
    "cho_enable": 157, "dly_enable": 158, "comp_enable": 159,
    "rev_enable": 160, "eq_enable2": 161, "fxfil_enable": 162,
    "hyp_enable": 163,
    "osc_a_on": 212, "osc_b_on": 213, "osc_n_on": 214, "osc_s_on": 215,
    "filter_on": 216,
    "comp_wet": 269,
}

MOD_AMT_START = 180
MOD_OUT_START = 181
MOD_SLOTS = 32


def read_fxp(path):
    data = open(path, "rb").read()
    if data[:4] != b"CcnK" or data[8:12] != b"FPCh":
        raise ValueError("not an FXP")
    header = struct.unpack(">4sI4sIIII24s4xI", data[:60])
    chunk_size = header[8]
    chunk = data[60:60 + chunk_size]
    dec = zlib.decompress(chunk)
    name = header[7].decode("ascii", "ignore").rstrip("\0")
    return name, dec


def normalized_params(dec):
    if len(dec) < PARAM_OFFSET + 4 * PARAM_COUNT:
        raise ValueError("parameter block missing")
    vals = struct.unpack_from("<%df" % PARAM_COUNT, dec, PARAM_OFFSET)
    # Clamp to the documented normalized range.
    return [min(1.0, max(0.0, float(v))) for v in vals]


def category_of(name):
    if " - " in name:
        prefix = name.split(" - ")[0].strip().upper()
    else:
        prefix = name.split()[0].strip().upper()
    if prefix.startswith("SEQ"):
        return "SEQ"
    if prefix.startswith("ACID"):
        return "ACID"
    return prefix


def cutoff_hz(v):
    # Serum's cutoff is logarithmic; this is an approximation for reporting.
    return 20.0 * math.pow(1000.0, v)


def env_time(v):
    # Approximate the normalized Serum envelope time scale (2 ms .. 20 s).
    return 0.002 * math.pow(10000.0, v)


def summarize(paths):
    rows = []
    errors = []
    for path in paths:
        try:
            name, dec = read_fxp(path)
            p = normalized_params(dec)
        except Exception as e:
            errors.append((path, str(e)))
            continue
        row = {"file": os.path.relpath(path), "name": name, "category": category_of(name)}
        for key, idx in P.items():
            row[key] = p[idx]
        row["a_unison_n"] = round(p[P["a_unison"]] * 16.0)
        row["b_unison_n"] = round(p[P["b_unison"]] * 16.0)
        row["a_wtpos_n"] = 1.0 + p[P["a_wtpos"]] * 255.0
        row["filter_cutoff_hz"] = cutoff_hz(p[P["fil_cutoff"]])
        row["env1_attack_s"] = env_time(p[P["env1_atk"]])
        row["env1_decay_s"] = env_time(p[P["env1_dec"]])
        row["env1_release_s"] = env_time(p[P["env1_rel"]])
        # Modulation: count slots that differ from the default (amt 0.5/out 1).
        active = 0
        amounts = []
        for i in range(MOD_SLOTS):
            amt = p[MOD_AMT_START + 2 * i]
            out = p[MOD_OUT_START + 2 * i]
            norm_amt = (amt - 0.5) * 2.0
            if abs(norm_amt) > 0.02 and out > 0.05:
                active += 1
                amounts.append(abs(norm_amt))
        row["mod_slots_active"] = active
        row["mod_amount_mean"] = statistics.mean(amounts) if amounts else 0.0
        rows.append(row)
    return rows, errors


def report(rows):
    print("Presets analysés:", len(rows))
    cats = Counter(r["category"] for r in rows)
    print("Catégories:", dict(sorted(cats.items())))

    def stat(key, fmt="{:.3f}"):
        vals = [r[key] for r in rows]
        vals = [v for v in vals if isinstance(v, (int, float))]
        if not vals:
            return "n/a"
        vals.sort()
        med = statistics.median(vals)
        return f"med={fmt.format(med)} mean={fmt.format(statistics.mean(vals))} p10={fmt.format(vals[int(len(vals)*0.1)])} p90={fmt.format(vals[int(len(vals)*0.9)])}"

    print("\n=== Paramètres globaux (normalisés 0..1) ===")
    for key in ["a_warp", "b_warp", "a_wtpos", "b_wtpos", "a_unison", "a_unidet",
                "fil_cutoff", "fil_res", "fil_drive", "env1_atk", "env1_dec",
                "env1_sus", "env1_rel", "env2_atk", "env2_dec", "env3_atk",
                "verb_wet", "dly_wet", "cho_wet", "comp_wet", "mod_slots_active"]:
        print(f"{key:16s} {stat(key)}")

    print("\n=== Taux d'activation FX ===")
    for key in ["dist_enable", "flg_enable", "phs_enable", "cho_enable", "dly_enable",
                "comp_enable", "rev_enable", "eq_enable2", "fxfil_enable", "hyp_enable",
                "osc_b_on", "osc_n_on", "osc_s_on", "filter_on"]:
        print(f"{key:14s} {sum(1 for r in rows if r[key] > 0.5) / len(rows) * 100:5.1f}%")

    print("\n=== Par catégorie (médianes) ===")
    by = defaultdict(list)
    for r in rows:
        by[r["category"]].append(r)
    for cat in sorted(by):
        rs = by[cat]
        def med(key):
            return statistics.median([r[key] for r in rs])
        print(f"{cat:6s} n={len(rs):3d} "
              f"warp={med('a_warp'):.2f} wtpos={med('a_wtpos'):.2f} "
              f"uni={med('a_unison_n'):.0f} cut={med('filter_cutoff_hz'):7.0f}Hz "
              f"res={med('fil_res')*100:3.0f}% drv={med('fil_drive')*100:3.0f}% "
              f"A={med('env1_atk'):.2f}/{med('env1_dec'):.2f}/{med('env1_sus'):.2f} "
              f"delay={med('dly_enable'):.0f} rev={med('rev_enable'):.0f} "
              f"comp={med('comp_enable'):.0f} mods={med('mod_slots_active'):.0f}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("root", nargs="?", default=os.environ.get("SERUM_PRESETS_DIR", "serum_presets"))
    ap.add_argument("--json", default=os.path.join(tempfile.gettempdir(), "mitosis_serum_analysis.json"))
    args = ap.parse_args()
    paths = []
    for dirpath, _, filenames in os.walk(args.root):
        for f in filenames:
            if f.lower().endswith(".fxp"):
                paths.append(os.path.join(dirpath, f))
    rows, errors = summarize(sorted(paths))
    os.makedirs(os.path.dirname(args.json), exist_ok=True)
    json.dump({"presets": rows, "errors": errors}, open(args.json, "w"), indent=1)
    report(rows)
    if errors:
        print("\nErreurs:", errors[:5])
    print("\nJSON:", args.json)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Collect AsymptoticLimits results into a JSON readable by PlotLimitJSON.C.

Mass points are taken from the directory names (<prefix>_<MP*100>_<MC*100>,
e.g. SMS_TChiWZ_SMS_30000_29000 -> (300, 290) GeV), not from the combine MASS key.
The JSON key is MP*10000+MC (GeV), as expected by PlotLimitJSON.C.
"""
import argparse
import glob
import json
import os
import re
import sys

import ROOT

ROOT.gROOT.SetBatch(True)

DIR_RE = re.compile(r"_(\d+)_(\d+)$")
QUANTILES = {-1.0: "obs", 0.025: "exp-2", 0.16: "exp-1", 0.5: "exp0", 0.84: "exp+1", 0.975: "exp+2"}


def read_limits(path):
    f = ROOT.TFile.Open(path)
    if not f or f.IsZombie():
        return None
    tree = f.Get("limit")
    if not tree:
        f.Close()
        return None
    res = {}
    for ev in tree:
        for q, name in QUANTILES.items():
            if abs(ev.quantileExpected - q) < 1e-4:
                res[name] = float(ev.limit)
    f.Close()
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("datacard_dir")
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--pattern", default="higgsCombine*AsymptoticLimits*.root")
    args = ap.parse_args()

    out = {}
    for d in sorted(glob.glob(os.path.join(args.datacard_dir, "*"))):
        m = DIR_RE.search(os.path.basename(d))
        if not os.path.isdir(d) or not m:
            continue
        files = glob.glob(os.path.join(d, args.pattern))
        if not files:
            continue
        # cent-GeV -> GeV
        mp = int(round(int(m.group(1)) / 100.0))
        mc = int(round(int(m.group(2)) / 100.0))
        lim = read_limits(files[0])
        if not lim or "exp0" not in lim:
            print("[CollectLimits] skipping %s: no valid limits" % d, file=sys.stderr)
            continue
        out["%d.0" % (mp * 10000 + mc)] = lim

    with open(args.output, "w") as fo:
        json.dump(out, fo, indent=2, sort_keys=True)
    print("[CollectLimits] wrote %d mass points to %s" % (len(out), args.output))


if __name__ == "__main__":
    main()

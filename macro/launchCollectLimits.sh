#!/usr/bin/env bash
# launchCollectLimits.sh
dcdir="${1:-datacards_cascades}"
rundir="${2:-runs/latest}"

dcdir="${dcdir%/}"
echo "[launchCollectLimits] Using datacard directory: $dcdir"

# -------------------
# Collect all limits
# -------------------

shopt -s nullglob
files=( "${dcdir}"/*/higgsCombine*AsymptoticLimits*.root )
shopt -u nullglob

if (( ${#files[@]} )); then
    python3 "$(dirname "$0")/CollectLimits.py" "${dcdir}" -o "${dcdir}_Limits.json"
fi

if (( ${#files[@]} >= 50 )); then
    root -l -b -q "macro/PlotLimitJSON.C++(\"${dcdir}_Limits.json\", false, kTChiWZ, \"${dcdir}_Limits.root\")"
fi

#!/bin/bash
set -euo pipefail

echo "[BFAndLimits.sh] Starting job on $(hostname)"
echo "[BFAndLimits.sh] Working directory: $(pwd)"

BACKGROUND_JSON="$1"
SIGNAL_JSON="$2"
SIGNAL="$3"
WORK_DIR="$(pwd)"

python3 merge_signal_json.py "$BACKGROUND_JSON" "$SIGNAL_JSON" flattened.json
rm -f -- "$BACKGROUND_JSON" "$SIGNAL_JSON"

export SCRAM_ARCH=el9_amd64_gcc12
CMSSW_VERSION=CMSSW_14_1_0_pre4

set +u
source /cvmfs/cms.cern.ch/cmsset_default.sh
set -u

if [ ! -d "$CMSSW_VERSION/src" ]; then
    scram project CMSSW "$CMSSW_VERSION"
fi

tar xzf cmssw_runtime.tgz -C "$CMSSW_VERSION"
rm -f -- cmssw_runtime.tgz
cd "$CMSSW_VERSION/src"
scram b ProjectRename
eval "$(scram runtime -sh)"
export PATH="$CMSSW_BASE/bin/$SCRAM_ARCH:$PATH"

COMBINED_LIMIT_DIR="$CMSSW_BASE/src/HiggsAnalysis/CombinedLimit"
COMBINED_LIMIT_PY="$COMBINED_LIMIT_DIR/python"
if [[ -d "$COMBINED_LIMIT_PY" ]]; then
    pushd "$COMBINED_LIMIT_DIR" >/dev/null
    for entry in "$COMBINED_LIMIT_PY"/* "$COMBINED_LIMIT_PY"/.*; do
        base="$(basename "$entry")"
        [[ "$base" == "." || "$base" == ".." ]] && continue
        [[ -e "$base" ]] && continue
        ln -s "python/$base" "$base"
    done
    popd >/dev/null
fi
export PYTHONPATH="$CMSSW_BASE/src:${PYTHONPATH:-}"

cd "$WORK_DIR"
./BF.x flattened.json datacards/ "$SIGNAL"

CARD="datacards/$SIGNAL/$SIGNAL.txt"
SHAPES="datacards/$SIGNAL/json_shapes_flat.root"
test -s "$CARD"
test -s "$SHAPES"
rm -f -- "$WORK_DIR/flattened.json"

cd "$WORK_DIR/datacards/$SIGNAL"
minimizer_args=()
if [[ "${COMBINE_STRATEGY_ZERO:-0}" == 1 ]]; then
    minimizer_args+=(--cminDefaultMinimizerStrategy 0)
fi
combineTool.py -M AsymptoticLimits \
    -d "$SIGNAL.txt" --there -m 120 -n .limit "${minimizer_args[@]}"
LIMIT_RESULT="higgsCombine.limit.AsymptoticLimits.mH120.root"
test -s "$LIMIT_RESULT"
cp "$LIMIT_RESULT" "$WORK_DIR/"

echo "[BFAndLimits.sh] Finished successfully for $SIGNAL"

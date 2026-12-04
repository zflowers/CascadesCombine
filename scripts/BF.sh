#!/bin/bash
set -euo pipefail

echo "[BF.sh] Starting BF job on $(hostname)"
echo "[BF.sh] Working directory: $(pwd)"

if [ "$#" -eq 4 ]; then
    BACKGROUND_JSON="$1"
    SIGNAL_JSON="$2"
    DATACARDS_DIR="$3"
    SIGNAL="$4"
    python3 merge_signal_json.py "$BACKGROUND_JSON" "$SIGNAL_JSON" flattened.json
    JSON_FILE=flattened.json
elif [ "$#" -eq 3 ]; then
    JSON_FILE="$1"
    DATACARDS_DIR="$2"
    SIGNAL="$3"
else
    echo "[BF.sh] Expected either 3 legacy arguments or 4 split-JSON arguments" >&2
    exit 2
fi

export SCRAM_ARCH=el9_amd64_gcc12
CMSSW_VERSION=CMSSW_14_1_0_pre4

# --- CMS system setup ---
set +u
source /cvmfs/cms.cern.ch/cmsset_default.sh
set -u

# --- Create a local CMSSW project area ---
if [ ! -d "$CMSSW_VERSION/src" ]; then
    echo "[BF.sh] Creating local CMSSW project area"
    scram project CMSSW "$CMSSW_VERSION"
fi

# --- Unpack CombineHarvester + libs at CMSSW root ---
echo "[BF.sh] Unpacking CombineHarvester and libraries"
tar xzf cmssw_runtime.tgz -C "$CMSSW_VERSION"

# --- Setup runtime ---
cd "$CMSSW_VERSION/src"
scram b ProjectRename
eval `scram runtime -sh`
cd "$OLDPWD"

# --- Run ---
echo "[BF.sh] Running: ./BF.x $JSON_FILE $DATACARDS_DIR $SIGNAL"
./BF.x "$JSON_FILE" "$DATACARDS_DIR" "$SIGNAL"

mv datacards/$SIGNAL/$SIGNAL.txt ./
mv datacards/$SIGNAL/json_shapes_flat.root ./

echo "[BF.sh] Job finished successfully"

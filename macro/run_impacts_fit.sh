#!/usr/bin/env bash
# macro/run_impacts_fit.sh
# Condor worker: runs one Impacts nuisance-parameter fit.
# Usage: run_impacts_fit.sh <index> <commands_file>
# Line <index>+1 of <commands_file> is the full `combine ...` command to run.
set -euo pipefail
: "${PYTHONPATH:=}"
WORK_DIR="$(pwd)"

idx="$1"
cmds="$2"
cmd="$(sed -n "$((idx + 1))p" "$cmds")"
if [[ -z "$cmd" ]]; then
    echo "[run_impacts_fit.sh] ERROR: no command at index $idx in $cmds" >&2
    exit 1
fi

export SCRAM_ARCH=el9_amd64_gcc12
CMSSW_VERSION=CMSSW_14_1_0_pre4

set +u
source /cvmfs/cms.cern.ch/cmsset_default.sh
set -u

if [ ! -d "$CMSSW_VERSION/src" ]; then
    scram project CMSSW "$CMSSW_VERSION"
fi
tar -xzf cmssw_runtime.tgz -C "$CMSSW_VERSION/"
cp *.root "$CMSSW_VERSION/src"

cd "$CMSSW_VERSION/src"
scram b ProjectRename
eval `scram runtime -sh`
export PATH="$CMSSW_BASE/bin/$SCRAM_ARCH:$PATH"

echo "[run_impacts_fit.sh] COMMAND: $cmd"
bash -c "$cmd"

shopt -s nullglob
results=(higgsCombine*.root)
if (( ${#results[@]} == 0 )); then
    echo "[run_impacts_fit.sh] ERROR: no higgsCombine output produced" >&2
    exit 1
fi
cp -a "${results[@]}" "$WORK_DIR/"
echo "[run_impacts_fit.sh] Finished"

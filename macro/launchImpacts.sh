#!/usr/bin/env bash
# macro/launchImpacts.sh
source "macro/utils.sh"
# First argument = datacard directory (default datacards_cascades)
dcdir="${1:-datacards_cascades}"
# Second argument = run_dir (default: runs/latest)
rundir="${2:-runs/latest}"
# Third argument = stage: all (default), initial, fits, fitlist, collect
#   fitlist writes impacts_fit_commands.txt (for condor) instead of running the fits
stage="${3:-all}"
want() { [[ "$stage" == "all" || "$stage" == "$1" ]]; }
echo "[launchImpacts] Using datacard directory: $dcdir (stage: $stage)"
if want initial; then
# Run Impacts initial fit for first workspace
for WS in "${dcdir}"/*/*_workspace.root; do
    WSDIR="$(dirname "$WS")"
    WSFILE="$(basename "$WS")"
    echo "[launchImpacts] Running Impacts doInitialFit in $WSDIR for $WSFILE"
    pushd "$WSDIR" > /dev/null || exit 1
    combineTool.py \
      -M Impacts \
      -d "$WSFILE" \
      -m "120" \
      --doInitialFit \
      "${minimizer_args[@]}" \
      --robustHesse 1
    popd > /dev/null || exit 1
    break
done
fi
if want fits; then
# Run Impacts fits for first workspace
for WS in "${dcdir}"/*/*_workspace.root; do
    WSDIR="$(dirname "$WS")"
    WSFILE="$(basename "$WS")"
    echo "[launchImpacts] Running Impacts fits in $WSDIR for $WSFILE"
    pushd "$WSDIR" > /dev/null || exit 1
    combineTool.py \
      -M Impacts \
      -d "$WSFILE" \
      -m "120" \
      --doFits \
      "${minimizer_args[@]}" \
      --robustHesse 1
    popd > /dev/null || exit 1
    break
done
fi
if [[ "$stage" == "fitlist" ]]; then
# List Impacts fit commands (for condor) for first workspace
for WS in "${dcdir}"/*/*_workspace.root; do
    WSDIR="$(dirname "$WS")"
    WSFILE="$(basename "$WS")"
    echo "[launchImpacts] Listing Impacts fit commands in $WSDIR for $WSFILE"
    pushd "$WSDIR" > /dev/null || exit 1
    combineTool.py \
      -M Impacts \
      -d "$WSFILE" \
      -m "120" \
      --doFits \
      --dry-run \
      "${minimizer_args[@]}" \
      --robustHesse 1 \
      | sed -n 's/^\[DRY-RUN\]: //p' > impacts_fit_commands.txt
    popd > /dev/null || exit 1
    break
done
fi
if want collect; then
# Make Impacts results for first workspace
for WS in "${dcdir}"/*/*_workspace.root; do
    WSDIR="$(dirname "$WS")"
    WSFILE="$(basename "$WS")"
    echo "[launchImpacts] Making Impacts json in $WSDIR for $WSFILE"
    pushd "$WSDIR" > /dev/null || exit 1
    combineTool.py \
      -M Impacts \
      -d "$WSFILE" \
      -m "120" \
      -o impacts.json
    popd > /dev/null || exit 1
    break
done
# Plot Impacts results for first workspace
for WS in "${dcdir}"/*/*_workspace.root; do
    WSDIR="$(dirname "$WS")"
    WSFILE="$(basename "$WS")"
    echo "[launchImpacts] Making Impacts plot in $WSDIR for $WSFILE"
    pushd "$WSDIR" > /dev/null || exit 1
    python3 $CMSSW_BASE/src/HiggsAnalysis/CombinedLimit/scripts/plotImpacts.py \
      --sort impact \
      -i impacts.json \
      -o impacts
    popd > /dev/null || exit 1
    break
done
if python3 $CMSSW_BASE/src/HiggsAnalysis/CombinedLimit/scripts/plotImpacts.py --help 2>/dev/null | grep -q "alpha"; then
    for WS in "${dcdir}"/*/*_workspace.root; do
        WSDIR="$(dirname "$WS")"
        WSFILE="$(basename "$WS")"
        echo "[launchImpacts] Making Impacts plot in $WSDIR for $WSFILE"
        pushd "$WSDIR" > /dev/null || exit 1
        python3 $CMSSW_BASE/src/HiggsAnalysis/CombinedLimit/scripts/plotImpacts.py \
          --sort alpha \
          -i impacts.json \
          -o impacts_alpha
        popd > /dev/null || exit 1
        break
    done
fi
fi

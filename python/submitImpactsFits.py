#!/usr/bin/env python3
# submitImpactsFits.py
"""
Submit the per-nuisance-parameter Impacts fits (--doFits) as one condor cluster.

Expects <ws-dir>/impacts_fit_commands.txt, one `combine ...` command per line,
produced by `macro/launchImpacts.sh <dcdir> <rundir> fitlist` (combineTool --dry-run).

Exit codes: 0 = all outputs present (nothing submitted), 2 = jobs submitted,
1 = outputs missing with --check-only, 3 = submission error.
"""
import argparse
import os
import re
import sys
from pathlib import Path
from textwrap import dedent

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from submitCombineJobs import make_cmssw_runtime_tarball, submit_condor_with_retries

COMMANDS_FILE = "impacts_fit_commands.txt"


def expected_output(cmd: str) -> str:
    name = re.search(r"(?:^|\s)-n\s+(\S+)", cmd)
    mass = re.search(r"(?:^|\s)-m\s+(\S+)", cmd)
    return f"higgsCombine{name.group(1) if name else ''}.MultiDimFit.mH{mass.group(1) if mass else '120'}.root"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ws-dir", required=True)
    ap.add_argument("--workspace", default=None, help="workspace file name (default: *_workspace.root)")
    ap.add_argument("--executable", default=f'{os.environ.get("CMSSW_BASE")}/src/CascadesCombine/macro/run_impacts_fit.sh')
    ap.add_argument("--check-only", action="store_true")
    ap.add_argument("--cpus", type=int, default=1)
    ap.add_argument("--memory", default="4GB")
    ap.add_argument("--disk", default="2GB")
    args = ap.parse_args()

    ws_dir = Path(args.ws_dir).resolve()
    cmds_path = ws_dir / COMMANDS_FILE
    cmds = [l.strip() for l in cmds_path.read_text().splitlines() if l.strip()]
    if not cmds:
        print(f"[submitImpactsFits] No commands in {cmds_path}", file=sys.stderr)
        return 3

    missing = [i for i, c in enumerate(cmds) if not (ws_dir / expected_output(c)).is_file()]
    print(f"[submitImpactsFits] {len(cmds) - len(missing)}/{len(cmds)} fit outputs present", flush=True)
    if not missing:
        return 0
    if args.check_only:
        return 1

    ws = args.workspace or next(p.name for p in ws_dir.glob("*_workspace.root"))
    tarball = make_cmssw_runtime_tarball(ws_dir.parent.parent)
    (ws_dir / "impacts_fit_indices.txt").write_text("".join(f"{i}\n" for i in missing))
    sub = dedent(f"""\
        universe                = vanilla
        executable              = {args.executable}
        should_transfer_files   = YES
        when_to_transfer_output = ON_EXIT
        transfer_input_files    = {ws},{COMMANDS_FILE},{Path(tarball).resolve()}
        arguments               = $(Idx) {COMMANDS_FILE}
        request_cpus            = {args.cpus}
        request_memory          = {args.memory}
        request_disk            = {args.disk}
        output                  = impacts_fit_$(Idx).out
        error                   = impacts_fit_$(Idx).err
        log                     = impacts_fits.log
        priority                = 5

        queue Idx from impacts_fit_indices.txt
    """)
    sub_path = ws_dir / "job_impacts_fits.sub"
    sub_path.write_text(sub)
    print(f"[submitImpactsFits] Submitting {len(missing)} fit jobs", flush=True)
    ok = submit_condor_with_retries(str(sub_path), record_dir=str(ws_dir))
    return 2 if ok else 3


if __name__ == "__main__":
    sys.exit(main())

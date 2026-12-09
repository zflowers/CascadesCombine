import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import submitBFJobs
import submitCombineJobs


ROOT = Path(__file__).resolve().parents[1]
STRATEGY = "COMBINE_STRATEGY_ZERO"


class CombineWorkerTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="combine worker ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.bin = self.root / "bin"
        self.bin.mkdir()
        self.env = os.environ.copy()
        self.env.pop(STRATEGY, None)
        self.env["PATH"] = f"{self.bin}:{self.env['PATH']}"
        self.env["LOG"] = str(self.root / "combine.log")
        bash_env = self.root / "bash_env"
        bash_env.write_text(
            'source() { if [[ "$1" != /cvmfs/cms.cern.ch/cmsset_default.sh ]]; '
            'then builtin source "$@"; fi; }\n'
        )
        self.env["BASH_ENV"] = str(bash_env)
        self.mock("scram", """
if [[ "$1" == project ]]; then mkdir -p "$3/src"; fi
if [[ "$1" == runtime ]]; then printf 'export CMSSW_BASE="%s"\\n' "$(dirname "$PWD")"; fi
""")
        self.mock("tar", """
mkdir -p CMSSW_14_1_0_pre4/src/HiggsAnalysis/CombinedLimit/python
printf module > CMSSW_14_1_0_pre4/src/HiggsAnalysis/CombinedLimit/python/mock.py
""")
        self.mock("combineTool.py", """
printf '%s\\n' "$*" >> "$LOG"
case "${TEST_OUTPUT:-success}" in
    missing) ;;
    empty) : > higgsCombine.limit.AsymptoticLimits.mH120.root ;;
    multiple) printf extra > higgsCombine.extra.AsymptoticLimits.mH120.root
              printf result > higgsCombine.limit.AsymptoticLimits.mH120.root ;;
    *) printf result > higgsCombine.limit.AsymptoticLimits.mH120.root ;;
esac
""")

    def mock(self, name, body):
        path = self.bin / name
        path.write_text("#!/usr/bin/env bash\nset -eu\n" + body)
        path.chmod(0o755)

    def run_worker(self, script, args, work, env=None):
        return subprocess.run(
            ["bash", str(ROOT / script), *args],
            cwd=work,
            env=env or self.env,
            capture_output=True,
            text=True,
        )

    def test_combine_collects_in_initial_sandbox_and_rejects_bad_results(self):
        for case in ("success", "multiple", "missing", "empty"):
            with self.subTest(case=case):
                work = self.root / f"sandbox {case}"
                work.mkdir()
                (work / "card.txt").write_text("card")
                (work / "shapes.root").write_text("shapes")
                env = self.env.copy()
                env["TEST_OUTPUT"] = case
                result = self.run_worker(
                    "macro/run_combine.sh",
                    ["card.txt", "120", "AsymptoticLimits", "-n", ".limit"],
                    work,
                    env,
                )
                if case in ("success", "multiple"):
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(
                        (work / "higgsCombine.limit.AsymptoticLimits.mH120.root").read_text(),
                        "result",
                    )
                    if case == "multiple":
                        self.assertEqual(
                            (work / "higgsCombine.extra.AsymptoticLimits.mH120.root").read_text(),
                            "extra",
                        )
                else:
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("[run_combine.sh] ERROR:", result.stderr)

    def test_strategy_propagates_to_fit_launchers_and_workers(self):
        (self.root / "macro").symlink_to(ROOT / "macro", target_is_directory=True)
        cards = self.root / "cards" / "SMS_300_270"
        cards.mkdir(parents=True)
        (cards / "card.txt").write_text("card")
        (cards / "card_workspace.root").write_text("workspace")
        self.mock("python3", "")

        for enabled in (False, True):
            with self.subTest(enabled=enabled):
                env = self.env.copy()
                if enabled:
                    env[STRATEGY] = "1"
                for script in (
                    "macro/launchLimits.sh",
                    "macro/launchSignificances.sh",
                    "macro/launchFitDiagnostics.sh",
                    "macro/launchImpacts.sh",
                ):
                    result = self.run_worker(script, [str(cards.parent)], self.root, env)
                    self.assertEqual(result.returncode, 0, result.stderr)
                lines = Path(env["LOG"]).read_text().splitlines()
                Path(env["LOG"]).unlink()
                self.assertEqual(len(lines), 6)
                for line in lines:
                    expected = "--cminDefaultMinimizerStrategy 0"
                    if "-o impacts.json" in line:
                        self.assertNotIn(expected, line)
                    else:
                        self.assertEqual(expected in line, enabled, line)

                work = self.root / f"worker {enabled}"
                work.mkdir()
                (work / "card.txt").write_text("card")
                (work / "shapes.root").write_text("shapes")
                result = self.run_worker(
                    "macro/run_combine.sh",
                    ["card.txt", "120", "AsymptoticLimits"],
                    work,
                    env,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                line = Path(env["LOG"]).read_text()
                Path(env["LOG"]).unlink()
                self.assertEqual("--cminDefaultMinimizerStrategy 0" in line, enabled)

                bfwork = self.root / f"bf worker {enabled}"
                bfwork.mkdir()
                (bfwork / "background.json").write_text("{}")
                (bfwork / "signal.json").write_text("{}")
                self.mock("python3", "printf '{}' > flattened.json\n")
                bf = bfwork / "BF.x"
                bf.write_text(
                    '#!/usr/bin/env bash\nmkdir -p "datacards/$3"\n'
                    'printf card > "datacards/$3/$3.txt"\n'
                    'printf shapes > "datacards/$3/json_shapes_flat.root"\n'
                )
                bf.chmod(0o755)
                result = self.run_worker(
                    "scripts/BFAndLimits.sh",
                    ["background.json", "signal.json", "signal"],
                    bfwork,
                    env,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(
                    "--cminDefaultMinimizerStrategy 0" in Path(env["LOG"]).read_text(),
                    enabled,
                )
                Path(env["LOG"]).unlink()
                self.mock("python3", "")

    def test_submit_files_snapshot_opt_in(self):
        for value in (None, "0", "1"):
            with self.subTest(value=value), patch.dict(os.environ, {}, clear=False):
                if value is None:
                    os.environ.pop(STRATEGY, None)
                else:
                    os.environ[STRATEGY] = value
                bf_submit = submitBFJobs.make_submit_content(
                    executable="BF.x",
                    signal="signal",
                    output_dir=str(self.root),
                    background_json="background.json",
                    signal_json="signal.json",
                    run_limits=True,
                )
                combine_submit = submitCombineJobs.make_submit_content(
                    signal="signal",
                    method="AsymptoticLimits",
                    mass="120",
                    cmssw_runtime="cmssw_runtime.tgz",
                    executable="run_combine.sh",
                    card="card.txt",
                    shapes="shapes.root",
                    output_dir=str(self.root),
                    logs_dir=self.root,
                    request_cpus=1,
                    request_memory="4GB",
                    request_disk="1GB",
                    extra_args="-n .limit",
                )
                expected = f'environment             = "{STRATEGY}={int(value == "1")}"'
                self.assertIn(expected, bf_submit)
                self.assertIn(expected, combine_submit)


if __name__ == "__main__":
    unittest.main()

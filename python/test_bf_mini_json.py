import gzip
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[0]))

import run_combine
import submitBFJobs
from merge_signal_json import merge_signal_json


class SignalMiniJsonTest(unittest.TestCase):
    def test_writes_compressed_shared_background_and_signal_inputs(self):
        source_data = {
            "bin_one": {
                "background": {"nominal": [10, 4, 2]},
                "data_obs": {"nominal": [11, 5, 2]},
                "SMS_signalA": {"nominal": [1, 0.5, 0.2]},
                "SMS_signalB": {"nominal": [1, 0.4, 0.2]},
                "Cascades_signalC": {"nominal": [1, 0.3, 0.2]},
            },
            "bin_two": {
                "background": {"nominal": [20, 8, 3]},
                "SMS_signalA": {"nominal": [1, 0.6, 0.2]},
                "SMS_signalB": {"nominal": [1, 0.2, 0.1]},
            },
        }

        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            source = root / "flattened.json"
            source.write_text(json.dumps(source_data), encoding="utf-8")
            output_dir = root / "condor_BF"

            background_json, signal_jsons = run_combine.write_signal_job_jsons(
                str(source),
                ["SMS_signalA", "SMS_signalB"],
                str(output_dir),
            )

            self.assertEqual(
                Path(background_json),
                output_dir / "background.json.gz",
            )
            with gzip.open(background_json, "rt", encoding="utf-8") as background_file:
                background_data = json.load(background_file)
            self.assertEqual(list(background_data), list(source_data))
            for bin_name, processes in background_data.items():
                self.assertEqual(
                    processes,
                    {
                        process_name: sample
                        for process_name, sample in source_data[bin_name].items()
                        if not run_combine._is_signal_process(process_name)
                    },
                )

            self.assertEqual(set(signal_jsons), {"SMS_signalA", "SMS_signalB"})
            for signal, path in signal_jsons.items():
                self.assertEqual(
                    Path(path),
                    output_dir / signal / "signal.json.gz",
                )
                with gzip.open(path, "rt", encoding="utf-8") as signal_file:
                    signal_data = json.load(signal_file)

                self.assertEqual(list(signal_data), list(source_data))
                for bin_name, processes in signal_data.items():
                    expected = {
                        signal: source_data[bin_name][signal]
                    } if signal in source_data[bin_name] else {}
                    self.assertEqual(processes, expected)

    def test_worker_merge_reconstructs_one_signal_input(self):
        source_data = {
            "bin_one": {
                "background": {"nominal": [10, 4, 2]},
                "data_obs": {"nominal": [11, 5, 2]},
                "SMS_signalA": {"nominal": [1, 0.5, 0.2]},
                "SMS_signalB": {"nominal": [1, 0.4, 0.2]},
            },
            "bin_two": {
                "background": {"nominal": [20, 8, 3]},
                "SMS_signalB": {"nominal": [1, 0.2, 0.1]},
            },
        }

        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            source = root / "flattened.json"
            source.write_text(json.dumps(source_data), encoding="utf-8")
            background_json, signal_jsons = run_combine.write_signal_job_jsons(
                str(source), ["SMS_signalA"], str(root / "condor_BF")
            )
            output = root / "merged.json"
            merge_signal_json(background_json, signal_jsons["SMS_signalA"], str(output))

            expected = {
                bin_name: {
                    process_name: sample
                    for process_name, sample in processes.items()
                    if not run_combine._is_signal_process(process_name)
                    or process_name == "SMS_signalA"
                }
                for bin_name, processes in source_data.items()
            }
            self.assertEqual(json.loads(output.read_text(encoding="utf-8")), expected)

    def test_combined_submit_transfers_inputs_and_only_the_limit_result(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            submit = submitBFJobs.make_submit_content(
                executable="/tmp/BF.x",
                signal="SMS_signalA",
                output_dir=str(Path(temp_dir) / "datacards"),
                submit_filename="job_SMS_signalA_AsymptoticLimits.sub",
                logs_dir=str(Path(temp_dir) / "condor_BF" / "SMS_signalA"),
                cmssw_tarball="/tmp/cmssw_runtime.tgz",
                background_json="/tmp/background.json.gz",
                signal_json="/tmp/signal.json.gz",
                run_limits=True,
            )

        self.assertIn("executable              = scripts/BFAndLimits.sh", submit)
        self.assertIn("/tmp/background.json.gz, /tmp/signal.json.gz", submit)
        self.assertIn("arguments               = background.json.gz signal.json.gz SMS_signalA", submit)
        self.assertIn(
            "transfer_output_files   = higgsCombine.limit.AsymptoticLimits.mH120.root",
            submit,
        )
        self.assertNotIn("json_shapes_flat.root", submit)
        self.assertIn("request_disk            = 1GB", submit)

    def test_submit_file_accepts_runtime_tarball_path(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            runtime = root / "cmssw_runtime.tgz"
            with patch.object(
                submitBFJobs,
                "make_cmssw_runtime_tarball",
                return_value=runtime,
            ):
                submit_path = submitBFJobs.make_submit_file(
                    signal="SMS_signalA",
                    output_dir=str(root / "datacards"),
                    executable=str(root / "BF.x"),
                    submit_filename=str(root / "job.sub"),
                    logs_dir=str(root / "condor_BF" / "SMS_signalA"),
                    background_json=str(root / "background.json.gz"),
                    signal_json=str(root / "signal.json.gz"),
                    run_limits=True,
                )

            submit = Path(submit_path).read_text(encoding="utf-8")
            self.assertIn(str(runtime), submit)
            self.assertIn("scripts/BFAndLimits.sh", submit)

    def test_checker_accepts_result_in_remapped_output_directory(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            root = Path(temp_dir)
            logs = root / "logs"
            outputs = root / "datacards" / "SMS_signalA"
            logs.mkdir()
            outputs.mkdir(parents=True)
            (logs / "job_SMS_signalA_AsymptoticLimits.out").write_text("")
            (logs / "job_SMS_signalA_AsymptoticLimits.err").write_text("")
            (outputs / "higgsCombine.limit.AsymptoticLimits.mH120.root").write_bytes(b"root")

            import checkJobsCombine

            self.assertTrue(
                checkJobsCombine.check_job_ok(
                    str(logs),
                    "job_SMS_signalA_AsymptoticLimits",
                    "AsymptoticLimits",
                    output_dir=str(outputs),
                )
            )

    def test_combine_checker_ignores_nvidia_driver_lines_but_keeps_real_errors(self):
        import checkJobsCombine

        with tempfile.TemporaryDirectory() as temp_dir:
            err_file = Path(temp_dir) / "job.err"
            err_file.write_text(
                "nvidia-drivers: unable to load driver metadata\n",
                encoding="utf-8",
            )
            self.assertEqual(checkJobsCombine._err_file_ok(str(err_file)), (True, []))

            err_file.write_text(
                "nvidia-drivers: unable to load driver metadata\n"
                "Fatal error: combine failed\n",
                encoding="utf-8",
            )
            self.assertEqual(
                checkJobsCombine._err_file_ok(str(err_file)),
                (False, ["Fatal error: combine failed"]),
            )

    def test_checker_ignores_persisted_resubmit_submit_files(self):
        import checkJobsCombine

        with tempfile.TemporaryDirectory() as temp_dir:
            job_dir = Path(temp_dir) / "condor" / "SMS_signalA"
            job_dir.mkdir(parents=True)
            (job_dir / "resubmit_old_job.sub").write_text("queue 1\n")
            with patch.object(
                sys,
                "argv",
                [
                    "checkJobsCombine.py",
                    "SMS_signalA",
                    "--root-dir",
                    str(job_dir.parent),
                    "--method",
                    "AsymptoticLimits",
                ],
            ):
                self.assertEqual(checkJobsCombine.main(), 0)

    def test_checker_resubmit_uses_submit_directory_for_legacy_jobs(self):
        import checkJobsCombine

        with tempfile.TemporaryDirectory() as temp_dir:
            job_dir = Path(temp_dir) / "condor" / "SMS_signalA"
            job_dir.mkdir(parents=True)
            (job_dir / "job_SMS_signalA_AsymptoticLimits.sub").write_text("queue 1\n")
            with patch.object(
                sys,
                "argv",
                [
                    "checkJobsCombine.py",
                    "SMS_signalA",
                    "--root-dir",
                    str(job_dir.parent),
                    "--method",
                    "AsymptoticLimits",
                ],
            ):
                with patch.object(
                    checkJobsCombine,
                    "submit_condor_with_retries",
                    return_value=True,
                ) as submit:
                    self.assertEqual(checkJobsCombine.main(), 1)

            submit.assert_called_once_with(
                str(job_dir / "resubmit_job_SMS_signalA_AsymptoticLimits.sub"),
                cwd=str(job_dir),
                record_dir=str(job_dir),
            )

    def test_checker_resubmit_keeps_combined_job_working_directory(self):
        import checkJobsCombine

        with tempfile.TemporaryDirectory() as temp_dir:
            job_dir = Path(temp_dir) / "condor_BF" / "SMS_signalA"
            job_dir.mkdir(parents=True)
            (job_dir / "job_SMS_signalA_AsymptoticLimits.sub").write_text(
                "executable = scripts/BFAndLimits.sh\n"
            )
            with patch.object(
                sys,
                "argv",
                [
                    "checkJobsCombine.py",
                    "SMS_signalA",
                    "--root-dir",
                    str(job_dir.parent),
                    "--method",
                    "AsymptoticLimits",
                ],
            ):
                with patch.object(
                    checkJobsCombine,
                    "submit_condor_with_retries",
                    return_value=True,
                ) as submit:
                    self.assertEqual(checkJobsCombine.main(), 1)

            submit.assert_called_once_with(
                str(job_dir / "resubmit_job_SMS_signalA_AsymptoticLimits.sub"),
                cwd=None,
                record_dir=str(job_dir),
            )

    def test_failed_condor_submission_returns_nonzero(self):
        argv = [
            "submitBFJobs.py",
            "--signal",
            "SMS_signalA",
            "--output-dir",
            "datacards",
            "--background-json",
            "/tmp/background.json.gz",
            "--signal-json",
            "/tmp/signal.json.gz",
            "--run-limits",
        ]
        with patch.object(sys, "argv", argv):
            with patch.object(
                submitBFJobs, "make_submit_file", return_value="/tmp/job.sub"
            ) as make_submit:
                with patch.object(
                    submitBFJobs, "submit_condor_with_retries", return_value=False
                ):
                    self.assertEqual(submitBFJobs._cli(), 1)
        self.assertEqual(
            make_submit.call_args.kwargs["background_json"],
            "/tmp/background.json.gz",
        )
        self.assertEqual(
            make_submit.call_args.kwargs["signal_json"],
            "/tmp/signal.json.gz",
        )
        self.assertTrue(make_submit.call_args.kwargs["run_limits"])


if __name__ == "__main__":
    unittest.main()

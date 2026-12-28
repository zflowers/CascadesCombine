import json
import math
import os
import subprocess
import tempfile
import unittest
from pathlib import Path


EXECUTABLE = Path(os.environ.get(
    "MERGE_JSONS_EXE", Path(__file__).resolve().parents[1] / "mergeJSONs.x"
))


class MergeLumiTest(unittest.TestCase):
    def run_merge(self, inputs, per_file=False):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        input_dir = root / "input"
        input_dir.mkdir()
        for index, content in enumerate(inputs):
            (input_dir / f"{index}.json").write_text(json.dumps(content))
        command = [str(EXECUTABLE), str(root / "merged"), str(input_dir)]
        if per_file:
            command.append("--per_file")
        result = subprocess.run(command, capture_output=True, text=True)
        return root, result

    def assertTriple(self, actual, expected):
        self.assertEqual(len(actual), 3)
        for value, reference in zip(actual, expected):
            self.assertAlmostEqual(value, reference)

    def test_years_eras_and_data(self):
        run2_2016 = {
            "lumi_13TeV_2016": 0.010,
            "lumi_13TeV_correlated": 0.006,
        }
        run2_2017 = {
            "lumi_13TeV_2017": 0.020,
            "lumi_13TeV_correlated": 0.009,
            "lumi_13TeV_1718": 0.006,
        }
        run2_2018 = {
            "lumi_13TeV_2018": 0.015,
            "lumi_13TeV_correlated": 0.020,
            "lumi_13TeV_1718": 0.002,
        }
        campaigns = {
            "Summer16_102X": run2_2016,
            "Summer20UL16_106X": run2_2016,
            "Summer20UL16APV_106X_SMS": run2_2016,
            "Fall17_102X": run2_2017,
            "Summer20UL17_106X": run2_2017,
            "Autumn18_102X": run2_2018,
            "Summer20UL18_106X": run2_2018,
            "Summer22_130X": {"lumi_2022": 0.016},
            "Summer22EE_130X": {"lumi_2022": 0.016},
            "Summer23_130X": {"lumi_2023": 0.013},
            "Summer23BPix_130X": {"lumi_2023": 0.013},
            "Summer24_130X": {"lumi_2024": 0.014},
            "Summer25_130X": {},
            "Summer26_130X": {},
        }
        bins = {}
        for campaign in campaigns:
            # The legacy filename deliberately contains Summer24 for 2025/2026.
            file_path = f"/ntuples/{campaign}/sample_Summer24_{campaign}.root"
            bins[campaign] = {"test_sample": {"files": {file_path: [10, 100, 4]}}}
        bins["data_path"] = {
            "test_sample": {"files": {
                "/ntuples/Summer22_130X_Data/MET.root": [10, 100, 4]
            }}
        }
        bins["data_name"] = {
            "data_obs": {"files": {
                "/ntuples/Summer22_130X/observations.root": [10, 100, 4]
            }}
        }
        root, result = self.run_merge([bins], per_file=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        breakdown = json.loads((root / "merged_files.json").read_text())
        for campaign, expected_systs in campaigns.items():
            output = json.loads((root / f"merged_{campaign}.json").read_text())
            sample = output[campaign]["test_sample"]
            self.assertTriple(sample["nominal"], [10, 100, 4])
            if not expected_systs:
                self.assertNotIn("systematics", sample)
                continue
            self.assertEqual(set(sample["systematics"].keys()), set(expected_systs.keys()))
            file_entry = next(iter(breakdown[campaign]["test_sample"].values()))
            self.assertEqual(set(file_entry["systematics"].keys()), set(expected_systs.keys()))
            for syst_name, uncertainty in expected_systs.items():
                variations = sample["systematics"][syst_name]
                self.assertTriple(variations["Up"], [10, 100 * (1 + uncertainty), 4 * (1 + uncertainty)])
                self.assertTriple(variations["Down"], [10, 100 * (1 - uncertainty), 4 * (1 - uncertainty)])
                self.assertEqual(file_entry["systematics"][syst_name], variations)
        for bin_name, sample_name in [("data_path", "test_sample"), ("data_name", "data_obs")]:
            output = json.loads((root / f"merged_{bin_name}.json").read_text())
            self.assertNotIn("systematics", output[bin_name][sample_name])

    def test_run2_correlated_matrix_combination(self):
        file_16apv = "/ntuples/Summer20UL16APV_106X/sample_Summer20UL16APV_106X.root"
        file_16 = "/ntuples/Summer20UL16_106X/sample_Summer20UL16_106X.root"
        file_17 = "/ntuples/Summer20UL17_106X/sample_Summer20UL17_106X.root"
        file_18 = "/ntuples/Summer20UL18_106X/sample_Summer20UL18_106X.root"
        inputs = [{"bin": {"test_sample": {"files": {
            file_16apv: [10, 100, 2],
            file_16: [20, 200, 3],
            file_17: [30, 300, 4],
            file_18: [40, 400, 5],
        }}}}]
        root, result = self.run_merge(inputs, per_file=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        sample = json.loads((root / "merged_bin.json").read_text())["bin"]["test_sample"]
        self.assertTriple(sample["nominal"], [100, 1000, math.sqrt(4 + 9 + 16 + 25)])
        expected_nuisances = {
            "lumi_13TeV_2016",
            "lumi_13TeV_2017",
            "lumi_13TeV_2018",
            "lumi_13TeV_correlated",
            "lumi_13TeV_1718",
        }
        self.assertEqual(set(sample["systematics"].keys()), expected_nuisances)

        # Uncorrelated per-year shifts (2016APV + 2016 move together under lumi_13TeV_2016)
        self.assertTriple(
            sample["systematics"]["lumi_13TeV_2016"]["Up"],
            [100, 100 * 1.010 + 200 * 1.010 + 300 + 400,
             math.sqrt((2 * 1.010) ** 2 + (3 * 1.010) ** 2 + 16 + 25)],
        )
        self.assertTriple(
            sample["systematics"]["lumi_13TeV_2016"]["Down"],
            [100, 100 * 0.990 + 200 * 0.990 + 300 + 400,
             math.sqrt((2 * 0.990) ** 2 + (3 * 0.990) ** 2 + 16 + 25)],
        )
        self.assertTriple(
            sample["systematics"]["lumi_13TeV_2017"]["Up"],
            [100, 100 + 200 + 300 * 1.020 + 400,
             math.sqrt(4 + 9 + (4 * 1.020) ** 2 + 25)],
        )
        self.assertTriple(
            sample["systematics"]["lumi_13TeV_2018"]["Up"],
            [100, 100 + 200 + 300 + 400 * 1.015,
             math.sqrt(4 + 9 + 16 + (5 * 1.015) ** 2)],
        )

        # Full Run 2 correlated nuisance shifts 2016APV, 2016, 2017, and 2018 simultaneously
        self.assertTriple(
            sample["systematics"]["lumi_13TeV_correlated"]["Up"],
            [100, 100 * 1.006 + 200 * 1.006 + 300 * 1.009 + 400 * 1.020,
             math.sqrt((2 * 1.006) ** 2 + (3 * 1.006) ** 2 + (4 * 1.009) ** 2 + (5 * 1.020) ** 2)],
        )
        self.assertTriple(
            sample["systematics"]["lumi_13TeV_correlated"]["Down"],
            [100, 100 * 0.994 + 200 * 0.994 + 300 * 0.991 + 400 * 0.980,
             math.sqrt((2 * 0.994) ** 2 + (3 * 0.994) ** 2 + (4 * 0.991) ** 2 + (5 * 0.980) ** 2)],
        )

        # 2017+2018 correlated nuisance shifts 2017 and 2018 while keeping 2016APV/2016 nominal
        self.assertTriple(
            sample["systematics"]["lumi_13TeV_1718"]["Up"],
            [100, 100 + 200 + 300 * 1.006 + 400 * 1.002,
             math.sqrt(4 + 9 + (4 * 1.006) ** 2 + (5 * 1.002) ** 2)],
        )
        self.assertTriple(
            sample["systematics"]["lumi_13TeV_1718"]["Down"],
            [100, 100 + 200 + 300 * 0.994 + 400 * 0.998,
             math.sqrt(4 + 9 + (4 * 0.994) ** 2 + (5 * 0.998) ** 2)],
        )

        breakdown = json.loads((root / "merged_files.json").read_text())["bin"]["test_sample"]
        self.assertEqual(
            set(breakdown[file_16apv]["systematics"].keys()),
            {"lumi_13TeV_2016", "lumi_13TeV_correlated"},
        )
        self.assertEqual(
            set(breakdown[file_17]["systematics"].keys()),
            {"lumi_13TeV_2017", "lumi_13TeV_correlated", "lumi_13TeV_1718"},
        )
        self.assertEqual(
            set(breakdown[file_18]["systematics"].keys()),
            {"lumi_13TeV_2018", "lumi_13TeV_correlated", "lumi_13TeV_1718"},
        )

    def test_mixed_years_and_repeated_file_contributions(self):
        file_2022 = "/ntuples/Summer22EE_130X/a.root"
        file_2023 = "/ntuples/Summer23BPix_130X/b.root"
        inputs = [
            {"bin": {"test_sample": {"files": {
                file_2022: {"nominal": [5, 40, 3], "systematics": {
                    "other": {"Up": [5, 44, 3], "Down": [5, 36, 3]}
                }},
                file_2023: [8, 200, 4],
            }}}},
            {"bin": {"test_sample": {"files": {file_2022: [5, 60, 4]}}}},
        ]
        root, result = self.run_merge(inputs, per_file=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        sample = json.loads((root / "merged_bin.json").read_text())["bin"]["test_sample"]
        self.assertTriple(sample["nominal"], [18, 300, math.sqrt(41)])
        self.assertTriple(sample["systematics"]["lumi_2022"]["Up"], [18, 301.6, math.sqrt((5 * 1.016) ** 2 + 16)])
        self.assertTriple(sample["systematics"]["lumi_2022"]["Down"], [18, 298.4, math.sqrt((5 * 0.984) ** 2 + 16)])
        self.assertTriple(sample["systematics"]["lumi_2023"]["Up"], [18, 302.6, math.sqrt(25 + (4 * 1.013) ** 2)])
        self.assertTriple(sample["systematics"]["other"]["Up"], [13, 244, 5])
        breakdown = json.loads((root / "merged_files.json").read_text())
        self.assertTriple(breakdown["bin"]["test_sample"][file_2022]["systematics"]["lumi_2022"]["Up"], [10, 101.6, 5.08])

    def test_correlated_2024_and_2025_files(self):
        file_2024 = "/ntuples/Summer24_130X/a_Summer24_130X.root"
        file_2025 = "/ntuples/Summer25_130X/a_Summer24_Summer25_130X.root"
        inputs = [{"bin": {"test_sample": {"files": {
            file_2024: [10, 100, 4], file_2025: [20, 200, 6]
        }}}}]
        root, result = self.run_merge(inputs, per_file=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        sample = json.loads((root / "merged_bin.json").read_text())["bin"]["test_sample"]
        self.assertTriple(sample["nominal"], [30, 300, 10])
        self.assertTriple(sample["systematics"]["lumi_2024"]["Up"], [30, 301.4, 10.056])
        self.assertTriple(sample["systematics"]["lumi_2024"]["Down"], [30, 298.6, 9.944])
        breakdown = json.loads((root / "merged_files.json").read_text())
        self.assertNotIn("systematics", breakdown["bin"]["test_sample"][file_2025])

    def test_existing_lumi_systematic_is_rejected(self):
        for campaign, syst_name in [
            ("Summer22_130X", "lumi_2022"),
            ("Summer20UL17_106X", "lumi_13TeV_correlated"),
        ]:
            inputs = [{"bin": {"test_sample": {"files": {
                f"/ntuples/{campaign}/a.root": {
                    "nominal": [1, 2, 1],
                    "systematics": {syst_name: {"Up": [1, 2.1, 1]}},
                }
            }}}}]
            _, result = self.run_merge(inputs)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(f"Input already contains reserved systematic {syst_name}", result.stderr)


if __name__ == "__main__":
    unittest.main()

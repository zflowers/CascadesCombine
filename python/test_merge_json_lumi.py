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
        campaigns = {
            "Summer16_102X": ("2016", 0.012),
            "Summer20UL16_106X": ("2016", 0.012),
            "Summer20UL16APV_106X_SMS": ("2016", 0.012),
            "Fall17_102X": ("2017", 0.0082),
            "Summer20UL17_106X": ("2017", 0.0082),
            "Autumn18_102X": ("2018", 0.0084),
            "Summer20UL18_106X": ("2018", 0.0084),
            "Summer22_130X": ("2022", 0.016),
            "Summer22EE_130X": ("2022", 0.016),
            "Summer23_130X": ("2023", 0.013),
            "Summer23BPix_130X": ("2023", 0.013),
            "Summer24_130X": ("2024", 0.014),
            "Summer25_130X": (None, 0),
            "Summer26_130X": (None, 0),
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
        for campaign, (year, uncertainty) in campaigns.items():
            output = json.loads((root / f"merged_{campaign}.json").read_text())
            sample = output[campaign]["test_sample"]
            self.assertTriple(sample["nominal"], [10, 100, 4])
            if year is None:
                self.assertNotIn("systematics", sample)
                continue
            variations = sample["systematics"][f"lumi_{year}"]
            self.assertTriple(variations["Up"], [10, 100 * (1 + uncertainty), 4 * (1 + uncertainty)])
            self.assertTriple(variations["Down"], [10, 100 * (1 - uncertainty), 4 * (1 - uncertainty)])
            file_entry = next(iter(breakdown[campaign]["test_sample"].values()))
            self.assertEqual(file_entry["systematics"][f"lumi_{year}"], variations)
        for bin_name, sample_name in [("data_path", "test_sample"), ("data_name", "data_obs")]:
            output = json.loads((root / f"merged_{bin_name}.json").read_text())
            self.assertNotIn("systematics", output[bin_name][sample_name])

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
        inputs = [{"bin": {"test_sample": {"files": {
            "/ntuples/Summer22_130X/a.root": {
                "nominal": [1, 2, 1],
                "systematics": {"lumi_2022": {"Up": [1, 2.1, 1]}},
            }
        }}}}]
        _, result = self.run_merge(inputs)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Input already contains reserved systematic lumi_2022", result.stderr)


if __name__ == "__main__":
    unittest.main()

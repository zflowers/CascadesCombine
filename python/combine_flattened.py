#!/usr/bin/env python3
"""Combine flattened JSON files into a new run directory.

With no input paths, the four default Run2/Run3 data, signal, and background
files are combined. Every bin is included unless filtered, and the result is
written to a timestamped directory under ``runs/``. Missing processes are
added to each bin using their existing nominal/systematics structure with all
numeric values set to zero.

Examples:
    python3 python/combine_flattened.py
    python3 python/combine_flattened.py --exclude-bin-contains Gold
    python3 python/combine_flattened.py input1.json input2.json \\
        --exclude-bin-contains Gold --output-name merged_run

Repeat ``--exclude-bin-contains`` to filter multiple bin-name substrings.
"""

import argparse
from datetime import datetime
import json
import numbers
from pathlib import Path
import sys


REPOSITORY_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_INPUTS = (
    "runs/run_Cascades_234L_CR_Run2Run3_BFI_data_November21_2026_0911/flattened.json",
    "runs/run_Cascades_234L_Run2Run3_AllSysts_BFI_TChiWZ_30000_25000_November24_2026_0907/flattened.json",
    "runs/run_Cascades_234L_Run2_AllSysts_BFI_Bkg_November20_2026_1247/flattened.json",
    "runs/run_Cascades_234L_Run3_AllSysts_BFI_Bkg_November23_2026_1943/flattened.json",
)


def parse_args():
    parser = argparse.ArgumentParser(
        description=(
            "Combine flattened JSON files. With no input paths, the four "
            "Cascades Run2/Run3 data, signal, and background files are used."
        )
    )
    parser.add_argument(
        "inputs",
        nargs="*",
        type=Path,
        help="flattened JSON files to merge (relative paths are from the repository root)",
    )
    parser.add_argument(
        "--exclude-bin-contains",
        action="append",
        default=[],
        metavar="TEXT",
        help="exclude bins whose names contain TEXT; may be supplied more than once",
    )
    parser.add_argument(
        "--output-name",
        help="name of the new directory to create under runs/ (default: timestamped)",
    )
    return parser.parse_args()


def zero_values(value):
    """Return a structurally identical value with numeric entries set to zero."""
    if isinstance(value, dict):
        return {key: zero_values(item) for key, item in value.items()}
    if isinstance(value, list):
        return [zero_values(item) for item in value]
    if isinstance(value, numbers.Number):
        return 0
    return value


def merge_files(input_paths, excluded_substrings):
    """Return a merged bin mapping and the number of bins excluded."""
    merged = {}
    source_by_entry = {}
    excluded_bins = set()
    process_templates = {}

    for path in input_paths:
        try:
            with path.open(encoding="utf-8") as source_file:
                data = json.load(source_file)
        except json.JSONDecodeError as error:
            raise ValueError(f"{path}: invalid JSON: {error}") from error
        except OSError as error:
            raise OSError(f"Could not read {path}: {error}") from error

        if not isinstance(data, dict):
            raise ValueError(f"{path}: expected the top-level JSON value to be an object")

        for bin_name, samples in data.items():
            if not isinstance(bin_name, str) or not isinstance(samples, dict):
                raise ValueError(f"{path}: expected each bin name to map to a sample object")

            for sample_name, sample_data in samples.items():
                process_templates.setdefault(sample_name, sample_data)

            if any(text in bin_name for text in excluded_substrings):
                excluded_bins.add(bin_name)
                continue

            destination_samples = merged.setdefault(bin_name, {})
            for sample_name, sample_data in samples.items():
                entry = (bin_name, sample_name)
                if sample_name in destination_samples:
                    previous_path = source_by_entry[entry]
                    raise ValueError(
                        f"duplicate bin/sample entry {bin_name!r}/{sample_name!r} "
                        f"in {previous_path} and {path}"
                    )
                destination_samples[sample_name] = sample_data
                source_by_entry[entry] = path

    added_entries = 0
    for samples in merged.values():
        for process_name, process_template in process_templates.items():
            if process_name not in samples:
                samples[process_name] = zero_values(process_template)
                added_entries += 1

    return merged, len(excluded_bins), added_entries


def main():
    args = parse_args()
    if any(not text for text in args.exclude_bin_contains):
        print("--exclude-bin-contains requires non-empty text", file=sys.stderr)
        return 2

    input_paths = args.inputs or [Path(path) for path in DEFAULT_INPUTS]
    input_paths = [
        path if path.is_absolute() else REPOSITORY_ROOT / path
        for path in input_paths
    ]

    output_name = args.output_name or (
        "run_merged_" + datetime.now().strftime("%Y%m%d_%H%M%S")
    )
    if output_name in ("", ".", "..") or Path(output_name).name != output_name:
        print("--output-name must be a directory name, not a path", file=sys.stderr)
        return 2

    try:
        merged, excluded_count, added_entries = merge_files(
            input_paths, args.exclude_bin_contains
        )
    except (OSError, ValueError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1

    output_dir = REPOSITORY_ROOT / "runs" / output_name
    try:
        output_dir.mkdir(parents=False, exist_ok=False)
        with (output_dir / "flattened.json").open("w", encoding="utf-8") as output_file:
            json.dump(merged, output_file, indent=2)
            output_file.write("\n")
    except OSError as error:
        print(f"Could not write merged output in {output_dir}: {error}", file=sys.stderr)
        return 1

    print(
        f"Merged {len(input_paths)} files into {output_dir / 'flattened.json'} "
        f"({len(merged)} bins; excluded {excluded_count} bins; "
        f"added {added_entries} zero-valued process entries)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Combine flattened JSON files into a new run directory using disk-backed staging.

With no input paths, the configured Run2/Run3 signal and background files are
combined. Every bin is included unless filtered, and the result is written to
a timestamped directory under ``runs/``. Missing processes are added to each
bin using their existing nominal/systematics structure with all numeric values
set to zero. A temporary SQLite database keeps the merge bounded to one bin at
a time, at the cost of temporary disk space.

Examples:
    python3 python/combine_flattened.py
    python3 python/combine_flattened.py --exclude-bin-contains Gold
    python3 python/combine_flattened.py input1.json input2.json \\
        --exclude-bin-contains Gold --output-name merged_run
    python3 python/combine_flattened.py --output merged_run --overwrite

Repeat ``--exclude-bin-contains`` to filter multiple bin-name substrings.
``--overwrite`` replaces only ``flattened.json`` in an existing output
directory; other files and subdirectories are preserved.
"""

import argparse
from datetime import datetime
from contextlib import closing
import json
import numbers
import os
from pathlib import Path
import sqlite3
import stat
import sys
import tempfile

from flattened_json_stream import iter_json_object


REPOSITORY_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_INPUTS = (
    # "runs/run_Cascades_234L_CR_Run2Run3_BFI_data_November21_2026_0911/flattened.json",
    # "runs/run_Cascades_234L_Run2Run3_AllSysts_BFI_TChiWZ_30000_25000_November24_2026_0907/flattened.json",
    # "runs/run_Cascades_234L_Run2_AllSysts_BFI_Bkg_November20_2026_1247/flattened.json",
    # "runs/run_Cascades_234L_Run3_AllSysts_BFI_Bkg_November23_2026_1943/flattened.json",
    # "runs/run_Cascades_234L_Run2Run3_AllSysts_BFI_TChiWZ_November28_2026_0953/flattened.json",
    "runs/run_Cascades_BFI_Run2Run3_v437_AllSyst_bkg_December09_2026_1548/flattened.json",
    "runs/run_Cascades_234L_Run2Run3_AllSysts_BFI_TChiWZ_50000_45000_December09_2026_1048/flattened.json",
    "runs/run_Cascades_234L_CR_Run2Run3_BFI_data_v2_December06_2026_1219/flattened.json",
)


def parse_args():
    parser = argparse.ArgumentParser(
        description=(
            "Combine flattened JSON files. With no input paths, the configured "
            "Cascades Run2/Run3 signal and background files are used."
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
        "--output",
        dest="output_name",
        help="name of the new directory to create under runs/ (default: timestamped)",
    )
    parser.add_argument(
        "--overwrite",
        action="store_true",
        help="replace flattened.json in an existing output directory, preserving other contents",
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


def merge_files(input_paths, excluded_substrings, output_file):
    """Merge bins through a disk-backed index, writing one bin at a time."""
    process_templates = {}
    excluded_bins = set()
    added_entries = 0
    merged_bins = 0

    with tempfile.TemporaryDirectory(prefix="combine-flattened-") as temp_dir:
        database_path = Path(temp_dir) / "bins.sqlite"
        with closing(sqlite3.connect(database_path)) as database:
            database.execute(
                "CREATE TABLE bins (bin_name TEXT NOT NULL, source TEXT NOT NULL, samples TEXT NOT NULL)"
            )
            database.execute("CREATE INDEX bins_by_name ON bins(bin_name)")

            for path in input_paths:
                try:
                    with path.open(encoding="utf-8") as source_file:
                        for bin_name, samples in iter_json_object(source_file, path):
                            for sample_name, sample_data in samples.items():
                                if sample_name not in process_templates:
                                    process_templates[sample_name] = json.dumps(
                                        zero_values(sample_data),
                                        separators=(",", ":"),
                                        ensure_ascii=False,
                                    )

                            if any(text in bin_name for text in excluded_substrings):
                                excluded_bins.add(bin_name)
                                continue

                            database.execute(
                                "INSERT INTO bins VALUES (?, ?, ?)",
                                (
                                    bin_name,
                                    str(path),
                                    json.dumps(samples, separators=(",", ":"), ensure_ascii=False),
                                ),
                            )
                except OSError as error:
                    raise OSError(f"Could not read {path}: {error}") from error

            database.commit()
            cursor = database.execute(
                "SELECT bin_name, source, samples FROM bins ORDER BY bin_name, rowid"
            )
            current_bin = None
            merged_samples = {}
            source_by_sample = {}

            def write_bin(bin_name, samples):
                nonlocal added_entries, merged_bins
                if merged_bins:
                    output_file.write(",\n")
                output_file.write("  ")
                json.dump(bin_name, output_file, ensure_ascii=False)
                output_file.write(": {\n")

                first_sample = True
                for sample_name, sample_json in samples.items():
                    if not first_sample:
                        output_file.write(",\n")
                    output_file.write("    ")
                    json.dump(sample_name, output_file, ensure_ascii=False)
                    output_file.write(": ")
                    output_file.write(sample_json)
                    first_sample = False

                for process_name, process_template in process_templates.items():
                    if process_name in samples:
                        continue
                    if not first_sample:
                        output_file.write(",\n")
                    output_file.write("    ")
                    json.dump(process_name, output_file, ensure_ascii=False)
                    output_file.write(": ")
                    output_file.write(process_template)
                    first_sample = False
                    added_entries += 1

                output_file.write("\n  }")
                merged_bins += 1

            output_file.write("{\n")
            for bin_name, source, samples_json in cursor:
                if bin_name != current_bin:
                    if current_bin is not None:
                        write_bin(current_bin, merged_samples)
                    current_bin = bin_name
                    merged_samples = {}
                    source_by_sample = {}

                samples = json.loads(samples_json)
                for sample_name, sample_data in samples.items():
                    if sample_name in merged_samples:
                        raise ValueError(
                            f"duplicate bin/sample entry {bin_name!r}/{sample_name!r} "
                            f"in {source_by_sample[sample_name]} and {source}"
                        )
                    merged_samples[sample_name] = json.dumps(
                        sample_data,
                        separators=(",", ":"),
                        ensure_ascii=False,
                    )
                    source_by_sample[sample_name] = source

            if current_bin is not None:
                write_bin(current_bin, merged_samples)
            output_file.write("\n}\n")

    return merged_bins, len(excluded_bins), added_entries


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

    output_dir = REPOSITORY_ROOT / "runs" / output_name
    output_path = output_dir / "flattened.json"
    temporary_path = None
    try:
        if output_dir.exists():
            if not args.overwrite:
                raise FileExistsError(
                    f"{output_dir} already exists; pass --overwrite to replace "
                    "only its flattened.json"
                )
            if not output_dir.is_dir():
                raise NotADirectoryError(f"{output_dir} exists and is not a directory")
        else:
            output_dir.mkdir(parents=False)

        try:
            output_mode = stat.S_IMODE(output_path.stat().st_mode)
        except FileNotFoundError:
            current_umask = os.umask(0)
            os.umask(current_umask)
            output_mode = 0o666 & ~current_umask

        with tempfile.NamedTemporaryFile(
            mode="w",
            encoding="utf-8",
            dir=output_dir,
            prefix=".flattened.",
            suffix=".tmp",
            delete=False,
        ) as output_file:
            temporary_path = Path(output_file.name)
            merged_count, excluded_count, added_entries = merge_files(
                input_paths, args.exclude_bin_contains, output_file
            )
        os.chmod(temporary_path, output_mode)
        temporary_path.replace(output_path)
    except (OSError, ValueError, sqlite3.Error) as error:
        if temporary_path is not None:
            try:
                temporary_path.unlink()
            except FileNotFoundError:
                pass
            except OSError as cleanup_error:
                print(
                    f"Could not remove temporary file {temporary_path}: {cleanup_error}",
                    file=sys.stderr,
                )
        print(f"Could not write merged output in {output_dir}: {error}", file=sys.stderr)
        return 1

    print(
        f"Merged {len(input_paths)} files into {output_dir / 'flattened.json'} "
        f"({merged_count} bins; excluded {excluded_count} bins; "
        f"added {added_entries} zero-valued process entries)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())

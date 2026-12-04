#!/usr/bin/env python3
import argparse
import gzip
import json
from pathlib import Path

from flattened_json_stream import iter_json_object


def _read_bins(path: str):
    with gzip.open(path, "rt", encoding="utf-8") as source:
        yield from iter_json_object(source, path)


def merge_signal_json(background_path: str, signal_path: str, output_path: str) -> None:
    sentinel = object()
    background_bins = iter(_read_bins(background_path))
    signal_bins = iter(_read_bins(signal_path))
    destination = Path(output_path)
    destination.parent.mkdir(parents=True, exist_ok=True)

    with destination.open("w", encoding="utf-8") as output_file:
        output_file.write("{\n")
        first_bin = True
        while True:
            background_bin = next(background_bins, sentinel)
            signal_bin = next(signal_bins, sentinel)
            if background_bin is sentinel and signal_bin is sentinel:
                break
            if background_bin is sentinel or signal_bin is sentinel:
                raise ValueError("background and signal JSON contain different bins")

            background_name, background_samples = background_bin
            signal_name, signal_samples = signal_bin
            if background_name != signal_name:
                raise ValueError(
                    f"background and signal JSON bin order differs: "
                    f"{background_name!r} != {signal_name!r}"
                )
            overlap = background_samples.keys() & signal_samples.keys()
            if overlap:
                raise ValueError(
                    f"sample(s) occur in both JSON inputs for bin "
                    f"{background_name!r}: {', '.join(sorted(overlap))}"
                )

            if not first_bin:
                output_file.write(",\n")
            json.dump(background_name, output_file, ensure_ascii=False)
            output_file.write(": ")
            json.dump(
                {**background_samples, **signal_samples},
                output_file,
                separators=(",", ":"),
                ensure_ascii=False,
            )
            first_bin = False

        output_file.write("\n}\n")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Merge compressed background and signal JSON objects."
    )
    parser.add_argument("background_json")
    parser.add_argument("signal_json")
    parser.add_argument("output_json")
    args = parser.parse_args()
    merge_signal_json(args.background_json, args.signal_json, args.output_json)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

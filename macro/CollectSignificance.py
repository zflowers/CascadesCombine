#!/usr/bin/env python3
import os
import sys
import glob
import ROOT as rt

def get_directories(path):
    """Returns a list of directory names within the specified path."""
    directories = []
    try:
        for entry in os.listdir(path):
            full_path = os.path.join(path, entry)
            if os.path.isdir(full_path):
                directories.append(entry)
    except FileNotFoundError:
        print(f"Error: The path '{path}' was not found.")
    except Exception as e:
        print(f"An error occurred: {e}")
    return directories

# Use first argument as datacard directory, default to datacards_cascades
datacard_dir = sys.argv[1] if len(sys.argv) > 1 else "datacards_cascades"
print(f"[CollectSignificance] Using datacard directory: {datacard_dir}")

datacard_subdir_list = get_directories(datacard_dir)

# Ensure output directory exists
output_dir = sys.argv[2] if len(sys.argv) > 2 else "output/"
os.makedirs(output_dir, exist_ok=True)
output_file = os.path.join(output_dir, f"Significance_{os.path.basename(datacard_dir)}.txt")

with open(output_file, "w") as file:
    for subdir in datacard_subdir_list:
        sig = -1
        pattern = os.path.join(datacard_dir, subdir, "higgsCombine.Test.Significance.mH*.root")
        matches = glob.glob(pattern)
        if not matches:
            print(f"[WARN] No significance file found for {subdir}")
            continue
        fpath = matches[0]
        f = rt.TFile.Open(fpath)
        if not f or f.IsZombie():
            print(f"[WARN] Could not open significance file {fpath}")
            if f:
                f.Close()
            continue
        tree = f.Get("limit")
        if tree:
            for entry in tree:
                sig = entry.limit
        f.Close()
        line = f"{subdir} {sig}\n"
        print(line, end='')
        file.write(line)


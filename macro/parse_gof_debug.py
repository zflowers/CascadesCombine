#!/usr/bin/env python3
"""
Parse a GoodnessOfFit debug file and extract toy test statistics.
Prints mean, standard deviation, and total number of toys.
"""

import sys
import re
from statistics import mean, stdev


def parse_gof_debug(filename):
    """
    Parse a GoodnessOfFit debug file and extract test statistics.
    
    Args:
        filename: Path to the .debug file
        
    Returns:
        Tuple of (test_statistics_list, num_toys)
    """
    test_statistics = []
    
    try:
        with open(filename, 'r') as f:
            for line in f:
                # Look for lines containing "Best fit test statistic: <value>"
                match = re.search(r'Best fit test statistic:\s+([\d.]+)', line)
                if match:
                    test_stat = float(match.group(1))
                    test_statistics.append(test_stat)
    except FileNotFoundError:
        print(f"Error: File '{filename}' not found.", file=sys.stderr)
        sys.exit(1)
    except Exception as e:
        print(f"Error reading file: {e}", file=sys.stderr)
        sys.exit(1)
    
    return test_statistics


def main():
    if len(sys.argv) != 2:
        print("Usage: parse_gof_debug.py <filename>", file=sys.stderr)
        sys.exit(1)
    
    filename = sys.argv[1]
    test_statistics = parse_gof_debug(filename)
    
    if not test_statistics:
        print("Error: No test statistics found in file.", file=sys.stderr)
        sys.exit(1)
    
    num_toys = len(test_statistics)
    mean_stat = mean(test_statistics)
    
    # Calculate standard deviation (sample std if more than 1 toy)
    if num_toys > 1:
        std_stat = stdev(test_statistics)
    else:
        std_stat = 0.0
    
    print(f"Total number of toys: {num_toys}")
    print(f"Mean of test statistic: {mean_stat:.6f}")
    print(f"Standard deviation of test statistic: {std_stat:.6f}")


if __name__ == '__main__':
    main()

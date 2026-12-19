#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the 0.4.5 stereo reference renders using the local syllable-bench."""
import argparse
from pathlib import Path
import re
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=("sp16", "mac-arm64"))
    parser.add_argument("bench", type=Path)
    parser.add_argument("plugin", type=Path, help="CLAP file or Mac bundle")
    parser.add_argument("--sysroot", default="/opt/sp16/sysroot")
    args = parser.parse_args()
    plugin = args.plugin.resolve()
    if plugin.is_dir():
        plugin /= "Contents/MacOS/Syllable"
    command = [str(args.bench.resolve()), str(plugin), "160"]
    if args.platform == "sp16":
        command = ["qemu-arm", "-cpu", "cortex-a9", "-L", args.sysroot] + command

    cases = Path(__file__).with_name("audio-0.4.5.tsv").read_text().splitlines()
    failures = total = 0
    for line in cases:
        if not line or line.startswith("#"):
            continue
        sp16, mac, scene = line.split("\t")
        expected = sp16 if args.platform == "sp16" else mac
        output = subprocess.check_output(command + scene.split(), text=True)
        match = re.search(r"160 blocks, stereo ([0-9a-f]{16})\b", output)
        if not match or match[1] != expected:
            print(f"FAIL {scene} expected {expected}, got {output.strip()}")
            failures += 1
        total += 1
    if failures or not total:
        raise SystemExit(f"{failures} failures in {total} renders")
    print(f"{args.platform} matched all {total} stereo references")


if __name__ == "__main__":
    main()

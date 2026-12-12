#!/usr/bin/env python3
"""Inventory inherited branding in the tracked checkout; no source edits."""
import collections
import os
import pathlib
import re
import stat
import subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
# Match the old product name in identifiers, paths and prose, and the
# old ticker as a separate token. Avoid false hits inside unrelated words.
LEGACY = re.compile(r"yerbas|(?<![A-Za-z0-9])yerb(?![A-Za-z0-9])", re.IGNORECASE)
NOTICE = re.compile(r"copyright|\(c\)|\(©\)|©|SPDX", re.IGNORECASE)


def text_of(data):
    # Handle common Unicode encodings; arbitrary binary assets require
    # human inspection. Never use a lossy decode to claim a clean scan.
    if data.startswith((b"\xff\xfe\x00\x00", b"\x00\x00\xfe\xff")):
        return data.decode("utf-32")
    if data.startswith((b"\xff\xfe", b"\xfe\xff")):
        return data.decode("utf-16")
    if b"\x00" in data:
        return None
    return data.decode("utf-8-sig")


def main():
    tracked = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT)
    names = sorted(os.fsdecode(raw) for raw in tracked.split(b"\0") if raw)
    if not names or len(names) != len(set(names)):
        raise RuntimeError("Expected a complete nonduplicate tracked checkout")
    counts = collections.Counter()
    print("AustraByte tracked branding inventory (counts, not replacements)")
    print("PATH = inherited naming; TEXT = matching lines; NOTICE = possible attribution")
    print("REVIEW = non-text/symlink/submodule or other unscanned tracked item")
    for name in names:
        path = ROOT / name
        counts["tracked"] += 1
        if LEGACY.search(name):
            counts["legacy_paths"] += 1
            print(f"PATH {name!r}")
        # Do not follow symlinks. Missing tracked files are an error,
        # not proof that no legacy branding exists there.
        mode = path.lstat().st_mode
        if not stat.S_ISREG(mode):
            counts["manual_review"] += 1
            print(f"REVIEW nonregular {name!r}")
            continue
        data = path.read_bytes()
        if data.startswith(b"version https://git-lfs.github.com/spec/v1"):
            counts["manual_review"] += 1
            print(f"REVIEW lfs-pointer {name!r}")
            continue
        try:
            text = text_of(data)
        except UnicodeError:
            text = None
        if text is None:
            counts["manual_review"] += 1
            print(f"REVIEW binary-or-unknown-encoding {name!r}")
            continue
        counts["text_files_scanned"] += 1
        references, notices = [], []
        for number, line in enumerate(text.splitlines(), 1):
            if not LEGACY.search(line):
                continue
            (notices if NOTICE.search(line) else references).append(str(number))
        if references or notices:
            counts["matching_text_files"] += 1
            counts["reference_lines"] += len(references)
            counts["possible_notice_lines"] += len(notices)
            if references:
                print(f"TEXT {name!r}: {','.join(references)}")
            if notices:
                print(f"NOTICE {name!r}: {','.join(notices)}")
    print("SUMMARY")
    for field in ("tracked", "legacy_paths", "text_files_scanned",
                  "matching_text_files", "reference_lines", "possible_notice_lines",
                  "manual_review"):
        print(f"{field}={counts[field]}")
    print("NOTICE lines require review; no automatic exemptions. Binary artwork not verified.")
    print("AUSTRABYTE_BRANDING_INVENTORY=1")


if __name__ == "__main__":
    main()

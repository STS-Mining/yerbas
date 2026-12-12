#!/usr/bin/env python3
"""Check canonical private product branding; retain the separate branch inventory."""
import collections
import fnmatch
import hashlib
import os
import pathlib
import re
import stat
import subprocess

ROOT = pathlib.Path(__file__).resolve().parent.parent
LEGACY = re.compile(r"yerbas|(?<![A-Za-z0-9])yerb(?![A-Za-z0-9])", re.I)
PATTERNS = (
    "src/austrabyte*", "src/chainparams_austrabyte.h", "src/consensus/austrabyte*",
    "src/wallet/austrabyte*", "src/qt/austrabyte*", "src/qt/test/austrabyte*",
    "src/qt/res/austrabyte/*", "src/Makefile.austrabyteqt.include",
)
# Exact reviewed attribution, isolation/provenance and shared-opcode references. No blanket
# copyright heuristic and no exemption for a new user-facing legacy label.
REVIEWED = {
    ("src/austrabyted.cpp", "// Independent, private, development-only process. Never starts Yerbas"),
    ("src/austrabyted.cpp", "// Never read Yerbas configuration or use a default data directory."),
    ("src/wallet/austrabyte_development_wallet.h", "// An isolated development keystore, not an inherited Yerbas wallet and"),
    ("src/qt/austrabyteqtplugins.h", "// Copyright (c) 2020 The Yerbas developers"),
    ("src/qt/austrabytedevelopmentwindow.cpp", 'layout->addWidget(plain(tr("Derived from Yerbas, Dash and Bitcoin Core · MIT licence · See COPYING")));'),
    ("src/consensus/austrabyte_native_connect.h", "if (!script.GetOp(pc, op) || op == OP_YERB_ASSET) return false;"),
}
ARTWORK = {"src/qt/res/austrabyte/icon.png": "6653b60ad359af9aea3a2a69c33f2a7ff4bcffcde9608151782d5ef800614875"}
REQUIRED = {
    "src/austrabyted.cpp", "src/austrabyte-cli.cpp", "src/qt/austrabyte.cpp",
    "src/qt/austrabytelocalclient.cpp", "src/qt/austrabytedevelopmentwindow.cpp",
    "src/qt/austrabyte_development.qrc", *ARTWORK,
}


def verify(names):
    paths = sorted(name for name in names if any(fnmatch.fnmatchcase(name, pattern) for pattern in PATTERNS))
    if not REQUIRED <= set(paths):
        raise ValueError("Canonical private product sources or artwork missing")
    seen = collections.Counter()
    for name in paths:
        path = ROOT / name
        if LEGACY.search(name) or not stat.S_ISREG(path.lstat().st_mode):
            raise ValueError("Unexpected canonical product path: " + name)
        data = path.read_bytes()
        if name in ARTWORK:
            if hashlib.sha256(data).hexdigest() != ARTWORK[name]:
                raise ValueError("Private artwork changed; review/render the replacement and update its record")
            continue
        text = data.decode("utf-8")
        for number, line in enumerate(text.splitlines(), 1):
            if not LEGACY.search(line):
                continue
            key = (name, line.strip())
            if key not in REVIEWED:
                raise ValueError(f"Unreviewed private product branding: {name}:{number}: {line}")
            seen[key] += 1
    if set(seen) != REVIEWED or any(count != 1 for count in seen.values()):
        raise ValueError("Attribution/provenance record missing, duplicated or changed; review the exact difference")
    network = (ROOT / "src/consensus/austrabyte_network.h").read_text()
    if "constexpr bool RUNTIME_ENABLED = false;" not in network:
        raise ValueError("Public runtime activation must remain disabled")
    print(f"AUSTRABYTE_PRIVATE_PRODUCT_BRANDING=1 sources={len(paths)} reviewed_exceptions={len(seen)}")
    print("Retained inherited compatibility applications, public ABI, historical docs and fixtures remain in the separate branch-wide inventory.")


def main():
    tracked = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT)
    names = [os.fsdecode(item) for item in tracked.split(b"\0") if item]
    if not names or len(names) != len(set(names)):
        raise ValueError("Require a complete tracked checkout")
    verify(names)


if __name__ == "__main__":
    main()

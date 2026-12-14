import json
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "ci"))
from austrabyte_release_contract import candidate_asset


class ReleaseContractTests(unittest.TestCase):
    def test_all_eight_native_targets(self):
        version = next(line.split("=", 1)[1] for line in (ROOT / "build.properties").read_text().splitlines()
                       if line.startswith("release-version="))
        cases = (
            ("debian13", "Debian 13", "x86_64", "debian-13-x86", ".tar.gz"),
            ("macos15-intel", "macOS 15", "x86_64", "macOS15-x86", ".tar.gz"),
            ("ubuntu22-arm64", "Ubuntu 22.04", "aarch64", "ubuntu-22.04-arm64", ".tar.gz"),
            ("ubuntu22", "Ubuntu 22.04", "x86_64", "ubuntu-22.04-x86", ".tar.gz"),
            ("ubuntu24-arm64", "Ubuntu 24.04", "aarch64", "ubuntu-24.04-arm64", ".tar.gz"),
            ("ubuntu24", "Ubuntu 24.04", "x86_64", "ubuntu-24.04-x86", ".tar.gz"),
            ("ubuntu26", "Ubuntu 26.04", "x86_64", "ubuntu-26.04-x86", ".tar.gz"),
            ("win64", "Windows 64-bit", "x86_64", "win64-x86", ".zip"),
        )
        names = set()
        for target, os_name, arch, label, suffix in cases:
            with self.subTest(target=target):
                actual = candidate_asset(ROOT, target, os_name, arch, suffix)
                self.assertEqual(actual, (version, f"austrabyte-{label}-release-{version}{suffix}"))
                names.add(actual[1])
                with self.assertRaises(ValueError):
                    candidate_asset(ROOT, target, os_name, "wrong-arch", suffix)
        self.assertEqual(len(names), 8)

    def test_reject_malformed_contract(self):
        original = json.loads((ROOT / "doc/austrabyte-release-targets.json").read_text())
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            (root / "doc").mkdir()
            (root / "build.properties").write_text("release-version=4.0.1.7\n")
            path = root / "doc/austrabyte-release-targets.json"
            for kind in ("duplicate", "unsafe", "public", "suffix", "version"):
                with self.subTest(kind=kind):
                    contract = json.loads(json.dumps(original))
                    if kind == "duplicate":
                        contract["platforms"].append(contract["platforms"][0])
                    elif kind == "unsafe":
                        contract["platforms"][0]["asset"] = "../austrabyte-{version}.tar.gz"
                    elif kind == "public":
                        contract["network"] = "public"
                    elif kind == "suffix":
                        contract["platforms"][0]["asset"] = "austrabyte-{version}.zip"
                    else:
                        (root / "build.properties").write_text("release-version=4.0.1.7\nrelease-version=9.9\n")
                    path.write_text(json.dumps(contract))
                    with self.assertRaises(ValueError):
                        candidate_asset(root, "debian13", "Debian 13", "x86_64", ".tar.gz")


if __name__ == "__main__":
    unittest.main()

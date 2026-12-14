import copy
import json
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "ci"))
from austrabyte_release_contract import candidate_asset
from austrabyte_release_evidence import combine, emit_receipt, encoded, digest, write_zip


class ReleaseEvidenceTests(unittest.TestCase):
    def fixtures(self, root):
        inputs = root / "inputs"
        inputs.mkdir()
        rows = json.loads((ROOT / "doc/austrabyte-release-targets.json").read_text())["platforms"]
        for row in rows:
            target = row["id"]
            directory = inputs / target
            directory.mkdir()
            version, name = candidate_asset(ROOT, target, row["os"], row["architecture"], ".zip" if target == "win64" else ".tar.gz")
            binary = directory / name
            binary.write_bytes(b"synthetic archive fixture " + target.encode())
            manifest = dict(target=target, version=version, revision="a" * 40, public_network=False)
            emit_receipt(directory, target, "a" * 40, binary, manifest,
                         {"COPYING": b"test licence", "UPSTREAM-README.md": b"test attribution"})
            binary.unlink()  # The aggregate must work without binaries.
        return inputs

    def test_hosted_source_evidence(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            inputs = self.fixtures(root)
            report = root / "sources.json"
            evidence = dict(schema=1, revision="a" * 40, archives={
                "source-" + "a" * 40 + suffix: dict(sha256="b" * 64, size=123, files=10)
                for suffix in (".zip", ".tar.gz")})
            report.write_bytes(encoded(evidence))
            combine(inputs, root / "combined", "a" * 40, report)
            provenance = json.loads((root / "combined/BUILD-PROVENANCE.json").read_text())
            self.assertTrue(provenance["github_source_archives_verified"])
            self.assertEqual(len((root / "combined/SHA256SUMS").read_text().splitlines()), 12)
            evidence["revision"] = "c" * 40
            report.write_bytes(encoded(evidence))
            with self.assertRaises(ValueError):
                combine(inputs, root / "bad", "a" * 40, report)
            self.assertFalse((root / "bad").exists())

    def test_complete_set(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            inputs = self.fixtures(root)
            output = root / "combined"
            combine(inputs, output, "a" * 40)
            provenance = json.loads((output / "BUILD-PROVENANCE.json").read_text())
            self.assertEqual(len(provenance["targets"]), 8)
            self.assertFalse(provenance["binaries_retained"])
            self.assertFalse(provenance["github_source_archives_verified"])
            lines = (output / "SHA256SUMS").read_text().splitlines()
            self.assertEqual(len(lines), 10)
            for filename in ("BUILD-PROVENANCE.json", "BUILD-NOTICES-4.0.1.7.zip"):
                self.assertIn(digest((output / filename).read_bytes()) + "  " + filename, lines)
            with self.assertRaises(FileExistsError):
                combine(inputs, output, "a" * 40)

    def test_reject_incomplete_stale_or_tampered_evidence(self):
        for kind in ("missing", "duplicate", "revision", "version", "asset", "public", "hash", "notices", "member", "unsafe", "attribution"):
            with self.subTest(kind=kind), tempfile.TemporaryDirectory() as temp:
                root = pathlib.Path(temp)
                inputs = self.fixtures(root)
                path = inputs / "debian13/release-receipt-debian13.json"
                receipt = json.loads(path.read_text())
                if kind == "missing":
                    path.unlink()
                elif kind == "duplicate":
                    (path.parent / "release-receipt-duplicate.json").write_bytes(path.read_bytes())
                elif kind == "notices":
                    (path.parent / receipt["notices"]).write_bytes(b"changed")
                else:
                    if kind == "revision": receipt["revision"] = "b" * 40
                    elif kind == "version": receipt["version"] = "9.9"
                    elif kind == "asset": receipt["asset"] = "wrong.zip"
                    elif kind == "public": receipt["public_network"] = True
                    elif kind == "hash": receipt["sha256"] = "bad"
                    elif kind in ("member", "unsafe", "attribution"):
                        notices = {"COPYING": b"changed", "UPSTREAM-README.md": b"test attribution"}
                        if kind == "unsafe":
                            receipt["notice_files"]["../escape"] = "0" * 64
                        elif kind == "attribution":
                            del receipt["notice_files"]["COPYING"]
                        notice_path = path.parent / receipt["notices"]
                        notice_path.unlink()
                        write_zip(notice_path, notices)
                        receipt["notices_sha256"] = digest(notice_path.read_bytes())
                    path.write_bytes(encoded(receipt))
                with self.assertRaises((ValueError, FileNotFoundError)):
                    combine(inputs, root / "combined", "a" * 40)
                self.assertFalse((root / "combined").exists())


if __name__ == "__main__":
    unittest.main()

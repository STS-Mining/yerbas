"""Reject incomplete optional-build evidence and stale source packages."""
import importlib.util
import contextlib
import io
import pathlib
import tarfile
import tempfile
import unittest
import xml.etree.ElementTree as ET

SPEC = importlib.util.spec_from_file_location(
    "optional_evidence", pathlib.Path(__file__).parents[1] / "verify_austrabyte_optional.py")
VERIFY = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(VERIFY)


class OptionalEvidenceTests(unittest.TestCase):
    def reports(self, root):
        for name, methods in VERIFY.QT_CASES.items():
            suite = ET.Element("testsuite", name=name, tests=str(len(methods)), failures="0", errors="0")
            for method in sorted(methods):
                ET.SubElement(suite, "testcase", name=method)
            ET.ElementTree(suite).write(root / f"qt-{name}.xml")

    def test_qt_complete(self):
        with tempfile.TemporaryDirectory() as name:
            root = pathlib.Path(name)
            self.reports(root)
            with contextlib.redirect_stdout(io.StringIO()):
                VERIFY.verify_qt(root)

    def test_qt_missing_report(self):
        with tempfile.TemporaryDirectory() as name:
            root = pathlib.Path(name)
            self.reports(root)
            (root / "qt-WalletTests.xml").unlink()
            with self.assertRaises(ValueError):
                VERIFY.verify_qt(root)

    def test_qt_invalid_evidence(self):
        for mutation in ("failed", "skipped", "empty", "duplicate", "missing_method", "truncated"):
            with self.subTest(mutation=mutation), tempfile.TemporaryDirectory() as name:
                root = pathlib.Path(name)
                self.reports(root)
                path = root / "qt-WalletTests.xml"
                suite = ET.parse(path).getroot()
                case = suite[0]
                if mutation == "failed":
                    ET.SubElement(case, "failure")
                elif mutation == "skipped":
                    ET.SubElement(case, "skipped")
                elif mutation == "empty":
                    suite.remove(case)
                    suite.set("tests", "0")
                elif mutation == "duplicate":
                    ET.SubElement(suite, "testcase", name=case.get("name"))
                    suite.set("tests", "2")
                elif mutation == "missing_method":
                    case.set("name", "cleanupTestCase")
                ET.ElementTree(suite).write(path)
                if mutation == "truncated":
                    path.write_text("<testsuite")
                with self.assertRaises((ValueError, ET.ParseError)):
                    VERIFY.verify_qt(root)

    def archive(self, root, mutation=""):
        (root / "Makefile").write_text("VERSION = 1.2.3\n")
        archive = root / "austrabyte-development-1.2.3.tar.gz"
        for path in VERIFY.DIST_FILES:
            target = root / path
            target.parent.mkdir(parents=True, exist_ok=True)
            if path.endswith(".qrc"):
                target.write_text('<RCC><qresource><file>res/icons/fixture.png</file></qresource></RCC>')
            else:
                target.write_bytes(path.encode())
        (root / "src/qt/yerbas.qrc").write_text(
            '<RCC><qresource><file>res/icons/fixture.png</file></qresource></RCC>')
        (root / "src/qt/yerbas_locale.qrc").write_text(
            '<RCC><qresource><file>locale/fixture.qm</file></qresource></RCC>')
        for path in ("src/qt/res/icons/fixture.png", "src/qt/locale/fixture.ts"):
            target = root / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b"resource fixture")
        with tarfile.open(archive, "w:gz") as package:
            files = list(dict.fromkeys(list(VERIFY.DIST_FILES) + sorted(VERIFY.resource_sources(root))))
            for index, path in enumerate(files):
                if mutation == "missing:" + path:
                    continue
                if mutation == "missing" and index == 0:
                    continue
                if mutation == "missing_resource" and path.endswith("fixture.png"):
                    continue
                content = (root / path).read_bytes()
                if mutation == "stale:" + path:
                    content = b"stale data"
                if (mutation == "stale" and index == 0) or (mutation == "stale_resource" and path.endswith("fixture.ts")):
                    content = b"stale data"
                prefix = "wrong" if mutation == "root" else "austrabyte-development-1.2.3"
                member = tarfile.TarInfo(prefix + "/" + path)
                member.size = len(content)
                package.addfile(member, io.BytesIO(content))
                if mutation == "duplicate" and index == 0:
                    package.addfile(member, io.BytesIO(content))
        return archive

    def test_distribution_complete(self):
        with tempfile.TemporaryDirectory() as name:
            root = pathlib.Path(name)
            with contextlib.redirect_stdout(io.StringIO()):
                VERIFY.verify_dist(self.archive(root), root)

    def test_included_implementation_is_required(self):
        with tempfile.TemporaryDirectory() as name:
            root = pathlib.Path(name)
            archive = self.archive(root)
            implementation = root / "src/univalue/gen/included-helper.c"
            implementation.write_text("/* included source fixture */\n")
            (root / "src/univalue/gen/gen.cpp").write_text('#include "included-helper.c"\n')
            # Recreate the existing archive entry byte-for-byte while omitting
            # only its newly required implementation. The original layout passes.
            with tarfile.open(archive, "r:gz") as package:
                entries = [(m, package.extractfile(m).read()) for m in package.getmembers()]
            with tarfile.open(archive, "w:gz") as package:
                for member, content in entries:
                    if member.name.endswith("/gen/gen.cpp"):
                        content = (root / "src/univalue/gen/gen.cpp").read_bytes()
                        member.size = len(content)
                    package.addfile(member, io.BytesIO(content))
            with self.assertRaises(KeyError):
                VERIFY.verify_dist(archive, root)

    def test_development_fund_and_genesis_inputs_required(self):
        required = (
            "contrib/austrabyte/development_fund.py",
            "contrib/austrabyte/genesis-development.json",
            "contrib/austrabyte/genesis_candidate.py",
            "contrib/austrabyte/test_development_fund.py",
        )
        for path in required:
            self.assertIn(path, VERIFY.DIST_FILES)
            for mutation in ("missing:", "stale:"):
                with self.subTest(path=path, mutation=mutation), tempfile.TemporaryDirectory() as name:
                    root = pathlib.Path(name)
                    archive = self.archive(root, mutation + path)
                    with self.assertRaises((ValueError, KeyError)):
                        VERIFY.verify_dist(archive, root)

    def test_distribution_invalid(self):
        for mutation in ("missing", "stale", "root", "duplicate", "identity", "missing_resource", "stale_resource"):
            with self.subTest(mutation=mutation), tempfile.TemporaryDirectory() as name:
                root = pathlib.Path(name)
                archive = self.archive(root, mutation)
                if mutation == "identity":
                    archive = archive.rename(root / "wrong.tar.gz")
                with self.assertRaises((ValueError, KeyError)):
                    VERIFY.verify_dist(archive, root)


if __name__ == "__main__":
    unittest.main()

import pathlib
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import verify_austrabyte_report as gate


class ReportGateTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.path = pathlib.Path(self.tmp.name) / "report.xml"
        self.root = ET.Element("TestResult")
        self.master = self.suite(self.root, "Bitcoin Test Suite")
        for suite, cases in gate.REQUIRED.items():
            section = self.suite(self.master, suite)
            for case in cases:
                ET.SubElement(section, "TestCase", name=case, result="passed", assertions_passed="1",
                              assertions_failed="0", warnings_failed="0", expected_failures="0")
        for name in gate.INHERITED:
            self.suite(self.master, name)
        self.first = self.master[0]
        self.case = self.first[0]

    @staticmethod
    def suite(parent, name):
        return ET.SubElement(parent, "TestSuite", name=name, result="passed", assertions_passed="100",
                             test_cases_passed="1", test_cases_failed="0", test_cases_aborted="0",
                             test_cases_timed_out="0")

    def verify(self, suite=None):
        ET.ElementTree(self.root).write(self.path)
        return gate.verify(self.path, suite)

    def test_accept_complete_and_targeted(self):
        count = sum(map(len, gate.REQUIRED.values()))
        self.assertEqual(self.verify(), (count, count))
        self.assertEqual(self.verify(self.first.get("name")), (len(self.first), len(self.first)))

    def test_reject_missing_report_and_truncated_xml(self):
        with self.assertRaises(OSError):
            gate.verify(self.path)
        self.path.write_text("<TestResult><TestSuite>")
        with self.assertRaises(ET.ParseError):
            gate.verify(self.path)

    def test_reject_skipped_or_empty_case(self):
        self.case.set("result", "skipped")
        with self.assertRaises(ValueError):
            self.verify()
        self.case.set("result", "passed")
        self.case.set("assertions_passed", "0")
        with self.assertRaises(ValueError):
            self.verify()

    def test_reject_missing_required_case_or_suite(self):
        self.first.remove(self.case)
        with self.assertRaises(ValueError):
            self.verify()
        self.first.append(self.case)
        self.master.remove(self.first)
        with self.assertRaises(ValueError):
            self.verify()

    def test_reject_duplicate_case(self):
        self.first.append(ET.fromstring(ET.tostring(self.case)))
        with self.assertRaises(ValueError):
            self.verify()

    def test_reject_failed_aborted_or_expected_failure(self):
        self.master.set("test_cases_aborted", "1")
        with self.assertRaises(ValueError):
            self.verify()
        self.master.set("test_cases_aborted", "0")
        self.case.set("assertions_failed", "1")
        with self.assertRaises(ValueError):
            self.verify()
        self.case.set("assertions_failed", "0")
        self.case.set("expected_failures", "1")
        with self.assertRaises(ValueError):
            self.verify()

    def test_full_gate_requires_inherited_suite(self):
        self.master.remove(self.master[-1])
        with self.assertRaises(ValueError):
            self.verify()
        self.assertGreater(self.verify(self.first.get("name"))[0], 0)


if __name__ == "__main__":
    unittest.main()

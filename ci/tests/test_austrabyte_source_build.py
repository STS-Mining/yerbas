"""Exercise exclusive source build directory ownership and cleanup."""
import importlib.util
import os
import sys
import pathlib
import tempfile
import unittest

CI = pathlib.Path(__file__).resolve().parents[1]
if os.name == "nt":
    sys.path.insert(0, str(CI))
    from austrabyte_windows_fixtures import assert_private, private_acl

SPEC = importlib.util.spec_from_file_location("source_build", CI / "verify_austrabyte_source_build.py")
VERIFY = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(VERIFY)

class SourceDirectoryTests(unittest.TestCase):
    def test_stable_path_and_exception_cleanup(self):
        with tempfile.TemporaryDirectory() as name:
            parent = pathlib.Path(name)
            with VERIFY.source_directory(parent, "qt") as first:
                if os.name == "nt":
                    assert_private(first)
                    private_acl(first, broad=True)
                    try:
                        with self.assertRaises(AssertionError):
                            assert_private(first)
                    finally:
                        private_acl(first)
                    assert_private(first)
                else:
                    self.assertEqual(first.stat().st_mode & 0o777, 0o700)
                (first / "object.o").write_bytes(b"temporary build")
            self.assertFalse(first.exists())
            with self.assertRaises(RuntimeError):
                with VERIFY.source_directory(parent, "qt") as second:
                    self.assertEqual(first, second)
                    self.assertFalse((second / "object.o").exists())
                    raise RuntimeError("simulated failed build")
            self.assertFalse(first.exists())

    def test_existing_directory_is_never_removed(self):
        with tempfile.TemporaryDirectory() as name:
            parent = pathlib.Path(name)
            directory = parent / "austrabyte-source-rebuild-qt"
            directory.mkdir()
            sentinel = directory / "existing"
            sentinel.write_bytes(b"preserve")
            with self.assertRaises(FileExistsError):
                with VERIFY.source_directory(parent, "qt"):
                    self.fail("existing directory accepted")
            self.assertEqual(sentinel.read_bytes(), b"preserve")

    def test_existing_symlink_is_never_followed(self):
        with tempfile.TemporaryDirectory() as name:
            parent = pathlib.Path(name)
            target = parent / "unrelated"
            target.mkdir()
            sentinel = target / "existing"
            sentinel.write_bytes(b"preserve")
            link = parent / "austrabyte-source-rebuild-qt"
            link.symlink_to(target, target_is_directory=True)
            with self.assertRaises(FileExistsError):
                with VERIFY.source_directory(parent, "qt"):
                    self.fail("symlink accepted")
            self.assertTrue(link.is_symlink())
            self.assertEqual(sentinel.read_bytes(), b"preserve")

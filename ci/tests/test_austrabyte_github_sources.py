import hashlib
import io
import pathlib
import sys
import tarfile
import tempfile
import unittest
import zipfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from verify_austrabyte_github_sources import verify


class HostedSourcesTests(unittest.TestCase):
    def test_both_formats_and_rejections(self):
        expected = {"script": (True, 4, hashlib.sha256(b"data").hexdigest())}
        for suffix in ("zip", "tar.gz"):
            for kind in ("valid", "missing", "extra", "duplicate", "unsafe", "bytes", "mode", "link", "roots"):
                with self.subTest(format=suffix, kind=kind), tempfile.TemporaryDirectory() as temp:
                    path = pathlib.Path(temp) / ("source." + suffix)
                    names = ["root/script"]
                    if kind == "missing": names = ["root/"]
                    if kind == "extra": names += ["root/extra"]
                    if kind == "duplicate": names *= 2
                    if kind == "unsafe": names = ["root/../script"]
                    if kind == "roots": names += ["other/script"]
                    data = b"evil" if kind == "bytes" else b"data"
                    mode = 0o644 if kind == "mode" else 0o755
                    if suffix == "zip":
                        with zipfile.ZipFile(path, "w") as archive:
                            for name in names:
                                item = zipfile.ZipInfo(name)
                                item.external_attr = ((0o120000 if kind == "link" else 0o100000) | mode) << 16
                                archive.writestr(item, data)
                    else:
                        with tarfile.open(path, "w:gz") as archive:
                            for name in names:
                                item = tarfile.TarInfo(name)
                                item.size, item.mode = len(data), mode
                                if name.endswith("/"): item.type = tarfile.DIRTYPE
                                if kind == "link": item.type, item.linkname = tarfile.SYMTYPE, "script"
                                archive.addfile(item, io.BytesIO(data))
                    if kind == "valid":
                        self.assertEqual(verify(path, expected)["files"], 1)
                    else:
                        with self.assertRaises(ValueError): verify(path, expected)


if __name__ == "__main__":
    unittest.main()

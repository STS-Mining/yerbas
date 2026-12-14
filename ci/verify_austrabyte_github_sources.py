"""Compare hosted source archives to the exact Git commit without extraction."""
import argparse
import hashlib
import io
import json
import pathlib
import re
import subprocess
import tarfile
import zipfile


def tracked(revision):
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError("Require full commit revision")
    entries = subprocess.check_output(["git", "ls-tree", "-rz", revision]).split(b"\0")
    result = {}
    for entry in filter(None, entries):
        meta, name = entry.split(b"\t", 1)
        mode, kind, oid = meta.split()
        if kind != b"blob" or mode not in (b"100644", b"100755"):
            raise ValueError("Unsupported tracked source type")
        data = subprocess.check_output(["git", "cat-file", "blob", oid.decode()])
        result[name.decode("utf-8")] = (mode == b"100755", len(data), hashlib.sha256(data).hexdigest())
    if not result:
        raise ValueError("Empty source tree")
    # Git expands the existing export-subst attribute in this one source.
    # Compare the canonical archive bytes rather than the unexpanded blob.
    archive = subprocess.check_output(["git", "-c", "core.abbrev=8", "archive", revision, "src/clientversion.cpp"])
    with tarfile.open(fileobj=io.BytesIO(archive)) as source:
        data = source.extractfile("src/clientversion.cpp").read()
    result["src/clientversion.cpp"] = (False, len(data), hashlib.sha256(data).hexdigest())
    return result


def verify(path, expected):
    seen, roots = set(), set()
    def member(name, size, executable, read, directory=False):
        parts = name.rstrip("/").split("/")
        if any(p in ("", ".", "..") for p in parts) or "\\" in name or ":" in name:
            raise ValueError("Unsafe source path")
        roots.add(parts[0])
        if len(roots) != 1:
            raise ValueError("Multiple source roots")
        relative = "/".join(parts[1:])
        if directory:
            if relative and not any(n.startswith(relative + "/") for n in expected):
                raise ValueError("Unexpected source directory")
            return
        if relative in seen or relative not in expected:
            raise ValueError("Duplicate or unexpected source member")
        if (executable, size) != expected[relative][:2]:
            raise ValueError("Source mode or size mismatch: " + relative)
        if hashlib.sha256(read()).hexdigest() != expected[relative][2]:
            raise ValueError("Source bytes mismatch: " + relative)
        seen.add(relative)
    if path.name.endswith(".zip"):
        with zipfile.ZipFile(path) as archive:
            for item in archive.infolist():
                mode = item.external_attr >> 16
                if mode & 0o170000 not in (0, 0o040000, 0o100000):
                    raise ValueError("Nonregular source member")
                member(item.filename, item.file_size, bool(mode & 0o111),
                       lambda: archive.read(item), item.is_dir())
    else:
        with tarfile.open(path, "r:gz") as archive:
            for item in archive:
                if not (item.isfile() or item.isdir()):
                    raise ValueError("Nonregular source member")
                member(item.name, item.size, bool(item.mode & 0o111),
                       lambda: archive.extractfile(item).read(), item.isdir())
    if seen != set(expected):
        raise ValueError("Missing source members")
    return {"sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "size": path.stat().st_size, "files": len(seen)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--revision", required=True)
    parser.add_argument("--zip", required=True, type=pathlib.Path)
    parser.add_argument("--tar", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    expected = tracked(args.revision)
    result = {"schema": 1, "revision": args.revision,
              "verification": "exact tracked regular-file bytes and executable bits",
              "archives": {p.name: verify(p, expected) for p in (args.zip, args.tar)}}
    with args.output.open("x", encoding="utf-8") as stream:
        json.dump(result, stream, indent=2, sort_keys=True)
        stream.write("\n")
    print("AUSTRABYTE_GITHUB_SOURCE_ARCHIVES=1 formats=2")


if __name__ == "__main__":
    main()

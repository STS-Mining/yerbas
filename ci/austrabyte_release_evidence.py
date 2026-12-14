"""Combine native package receipts and notices; never retain release binaries."""
import argparse
import hashlib
import json
import pathlib
import re
import zipfile

from austrabyte_release_contract import candidate_asset

ROOT = pathlib.Path(__file__).resolve().parents[1]


def digest(data):
    return hashlib.sha256(data).hexdigest()


def encoded(value):
    return (json.dumps(value, sort_keys=True, indent=2) + "\n").encode()


def safe_name(name):
    path = pathlib.PurePosixPath(name)
    if not name or path.is_absolute() or any(p in ("", ".", "..") for p in name.split("/")) or "\\" in name or ":" in name:
        raise ValueError("Unsafe notice path: " + name)


def write_zip(path, files):
    with zipfile.ZipFile(path, "x", compression=zipfile.ZIP_DEFLATED) as archive:
        for name, data in sorted(files.items()):
            safe_name(name)
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data)


def emit_receipt(output, target, revision, binary, manifest, notices):
    """Called only after real native extraction and runtime verification."""
    contract = json.loads((ROOT / "doc/austrabyte-release-targets.json").read_text())
    row, = [r for r in contract["platforms"] if r["id"] == target]
    suffix = ".zip" if target == "win64" else ".tar.gz"
    version, asset = candidate_asset(ROOT, target, row["os"], row["architecture"], suffix)
    if binary.name != asset or manifest.get("revision") != revision or manifest.get("target") != target or manifest.get("version") != version or manifest.get("public_network") is not False:
        raise ValueError("Package manifest does not match release receipt")
    if not re.fullmatch(r"[0-9a-f]{40}", revision) or not notices.get("COPYING") or not notices.get("UPSTREAM-README.md"):
        raise ValueError("Missing revision or attribution")
    notice_name = "BUILD-NOTICES-" + target + ".zip"
    write_zip(output / notice_name, notices)
    receipt = dict(schema=1, application="AustraByte Development", target=target,
                   version=version, revision=revision, public_network=False,
                   publication="approval_required", extracted_runtime_verified=True,
                   asset=asset, sha256=digest(binary.read_bytes()), size=binary.stat().st_size,
                   manifest_sha256=digest(encoded(manifest)), notices=notice_name,
                   notices_sha256=digest((output / notice_name).read_bytes()),
                   notice_files={n: digest(d) for n, d in sorted(notices.items())})
    with (output / ("release-receipt-" + target + ".json")).open("xb") as stream:
        stream.write(encoded(receipt))


def combine(inputs, output, revision, github_sources=None):
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError("Require complete expected revision")
    contract = json.loads((ROOT / "doc/austrabyte-release-targets.json").read_text())
    expected = {row["id"]: row for row in contract["platforms"]}
    receipts, combined, checksums = {}, {}, {}
    for path in sorted(inputs.rglob("release-receipt-*.json")):
        receipt = json.loads(path.read_text())
        target = receipt.get("target")
        if target not in expected or target in receipts:
            raise ValueError("Unknown or duplicate receipt target")
        row = expected[target]
        version, asset = candidate_asset(ROOT, target, row["os"], row["architecture"], ".zip" if target == "win64" else ".tar.gz")
        if (receipt.get("schema") != 1 or receipt.get("application") != "AustraByte Development"
                or receipt.get("revision") != revision or receipt.get("version") != version
                or receipt.get("asset") != asset or receipt.get("public_network") is not False
                or receipt.get("publication") != "approval_required"
                or receipt.get("extracted_runtime_verified") is not True
                or type(receipt.get("size")) is not int or receipt["size"] <= 0):
            raise ValueError("Invalid or stale package receipt: " + target)
        for field in ("sha256", "manifest_sha256", "notices_sha256"):
            if not re.fullmatch(r"[0-9a-f]{64}", receipt.get(field, "")):
                raise ValueError("Invalid receipt hash")
        notice_name = "BUILD-NOTICES-" + target + ".zip"
        if receipt.get("notices") != notice_name:
            raise ValueError("Unexpected notice archive name")
        notice_path = path.parent / notice_name
        if notice_path.is_symlink() or digest(notice_path.read_bytes()) != receipt["notices_sha256"]:
            raise ValueError("Notice archive hash mismatch")
        notice_files = receipt.get("notice_files", {})
        if not notice_files.get("COPYING") or not notice_files.get("UPSTREAM-README.md"):
            raise ValueError("Missing required attribution")
        with zipfile.ZipFile(notice_path) as archive:
            entries = archive.infolist()
            names = [entry.filename for entry in entries]
            if len(names) != len(set(names)) or set(names) != set(notice_files):
                raise ValueError("Notice member mismatch")
            if sum(entry.file_size for entry in entries) > 64 * 1024 * 1024:
                raise ValueError("Notice archive exceeds bound")
            for entry in entries:
                name = entry.filename
                safe_name(name)
                if entry.is_dir() or (entry.external_attr >> 16) & 0o170000 not in (0, 0o100000):
                    raise ValueError("Non-file notice member")
                data = archive.read(entry)
                if digest(data) != notice_files[name]:
                    raise ValueError("Notice member hash mismatch")
                combined[target + "/" + name] = data
        receipts[target] = receipt
        checksums[asset] = receipt["sha256"]
    if set(receipts) != set(expected):
        raise ValueError("Require exactly all eight native receipts")
    source_evidence = None
    if github_sources is not None:
        source_evidence = json.loads(github_sources.read_text())
        source_names = {"source-" + revision + suffix for suffix in (".zip", ".tar.gz")}
        if (source_evidence.get("schema") != 1 or source_evidence.get("revision") != revision
                or set(source_evidence.get("archives", {})) != source_names):
            raise ValueError("Wrong GitHub source evidence identity")
        for name, record in source_evidence["archives"].items():
            if (not re.fullmatch(r"[0-9a-f]{64}", record.get("sha256", ""))
                    or type(record.get("size")) is not int or record["size"] <= 0
                    or type(record.get("files")) is not int or record["files"] <= 0):
                raise ValueError("Invalid GitHub source evidence")
            checksums[name] = record["sha256"]
    output.mkdir(parents=True, exist_ok=False)
    notices = output / ("BUILD-NOTICES-" + version + ".zip")
    write_zip(notices, combined)
    checksums[notices.name] = digest(notices.read_bytes())
    provenance = dict(schema=1, application="AustraByte Development", revision=revision,
                      version=version, publication="approval_required", public_network=False,
                      verification_scope="native receipts and notice bytes; binary hashes attested by native jobs",
                      binaries_retained=False, github_source_archives_verified=source_evidence is not None,
                      github_source_evidence=source_evidence,
                      targets=receipts, notices_sha256=checksums[notices.name])
    provenance_path = output / "BUILD-PROVENANCE.json"
    provenance_path.write_bytes(encoded(provenance))
    checksums[provenance_path.name] = digest(provenance_path.read_bytes())
    (output / "SHA256SUMS").write_text("".join(value + "  " + name + "\n" for name, value in sorted(checksums.items())), encoding="ascii")
    print("AUSTRABYTE_COMBINED_RELEASE_EVIDENCE=1 targets=8 binaries_retained=false")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inputs", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    parser.add_argument("--revision", required=True)
    parser.add_argument("--github-sources", required=True, type=pathlib.Path)
    args = parser.parse_args()
    combine(args.inputs, args.output, args.revision, args.github_sources)

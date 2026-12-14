"""Resolve an approved private candidate asset from the release target contract."""
import json
import re


def candidate_asset(root, target, native_os, architecture, suffix):
    contract = json.loads((root / "doc/austrabyte-release-targets.json").read_text(encoding="utf-8"))
    if (contract.get("schema") != 1 or contract.get("application") != "AustraByte"
            or contract.get("publication") != "approval_required"
            or contract.get("network") != "private_development_only"):
        raise ValueError("Invalid private release contract")
    rows = [row for row in contract["platforms"] if row["id"] == target]
    if len(rows) != 1:
        raise ValueError("Unknown or duplicated release target: " + target)
    row = rows[0]
    if (row["os"], row["architecture"]) != (native_os, architecture):
        raise ValueError("Native release target mismatch: " + target)
    versions = re.findall(r"^release-version=(.*)$", (root / "build.properties").read_text(encoding="utf-8"), re.M)
    if len(versions) != 1 or not re.fullmatch(r"[0-9]+(?:\.[0-9]+)+", versions[0]):
        raise ValueError("Invalid release version")
    version = versions[0]
    template = row["asset"]
    if template.count("{version}") != 1 or suffix not in (".tar.gz", ".zip"):
        raise ValueError("Invalid release asset template")
    asset = template.replace("{version}", version)
    if not re.fullmatch(r"austrabyte-[A-Za-z0-9._-]+" + re.escape(suffix), asset):
        raise ValueError("Unsafe or unexpected release asset name: " + asset)
    return version, asset

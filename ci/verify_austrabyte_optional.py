#!/usr/bin/env python3
"""Verify actual optional Qt reports or development source archive contents."""
import argparse
import pathlib
import re
import tarfile
import xml.etree.ElementTree as ET

ROOT = pathlib.Path(__file__).resolve().parent.parent
QT_CASES = {
    "AssetViewTests": {"assetManagerSelection", "mainnetIssuanceLock", "contentUrls",
                       "filteringAndSorting", "quantities", "detailsWithoutContent", "imagePreview"},
    "URITests": {"uriTests"},
    "PaymentServerTests": {"paymentServerTests"},
    "RPCNestedTests": {"rpcNestedTests"},
    "CompatTests": {"bswapTests", "pathConversionTests"},
    "WalletTests": {"walletTests"},
    "TrafficGraphDataTests": {"simpleCurrentSampleQueueTests", "accumulationCurrentSampleQueueTests",
                              "getRangeTests", "switchRangeTests", "clearTests",
                              "averageBandwidthTest", "averageBandwidthEvery2EmptyTest"},
    "AustraByteLocalClientTests": {"livePrivateSnapshot", "exactAmountRendering", "privateWindowAndDisconnect", "rejectForeignDirectories",
                                 "rejectIdentityAndPrivilegeChanges", "rejectAmountsAndTipChanges", "rejectBrokenFrames",
                                 "timeoutAndOverlap", "rejectImplicitAndConfigurationPaths"},
}
DIST_FILES = (
    "ci/verify_austrabyte_github_sources.py", "ci/tests/test_austrabyte_github_sources.py",
    "contrib/austrabyte/development_fund.py",
    "contrib/austrabyte/genesis-development.json",
    "contrib/austrabyte/genesis_candidate.py",
    "contrib/austrabyte/test_development_fund.py",
    "README.md", "README.yerbas.md", "COPYING", "configure.ac",
    "src/config/austrabyte-config.h.in", "src/austrabyted.cpp", "src/austrabyte-cli.cpp",
    "src/austrabyte_posix.h", "ci/test_austrabyte_posix.cpp",
    "src/austrabyte_windows.h", "ci/test_austrabyte_windows.cpp",
    "src/austrabyte_windows_private_file.h", "ci/test_austrabyte_windows_private_file.cpp",
    "src/austrabyte_windows_secret_input.h", "ci/test_austrabyte_windows_secret_input.cpp",
    "src/austrabyte_windows_locked_memory.h", "src/austrabyte_windows_local_control.h",
    "src/austrabyte_windows_wallet_io.h", "ci/austrabyte-windows-build.sh",
    "ci/austrabyte_windows_fixtures.py", "ci/package_austrabyte_windows.py",
    "src/austrabyte_private_file.h", "ci/test_austrabyte_private_file.cpp",
    "ci/tests/test_austrabyte_source_build.py", "ci/austrabyte-macos-build.sh",
    "src/austrabyte_local_control.h", "src/austrabyte_loopback_peer.h", "src/austrabyte_wallet_file.h",
    "src/chainparams_austrabyte.h", "src/test/test_austrabyte.cpp", "src/test/test_austrabyte.h",
    "src/test/test_austrabyte_main.cpp", "src/test/test_austrabyte_fuzzy.cpp",
    "src/bench/bench_austrabyte.cpp", "src/bench/data/block813851.raw", "doc/austrabyte-rebranding.md",
    "src/qt/yerbas.qrc", "src/qt/yerbas_locale.qrc", "share/setup.nsi.in",
    "src/univalue/COPYING", "src/univalue/gen/gen.cpp", "src/univalue/lib/univalue_escapes.h",
    "src/Makefile.austrabyteqt.include", "src/qt/austrabyte.cpp", "src/qt/austrabytelocalclient.cpp",
    "src/qt/austrabytelocalclient.h", "src/qt/austrabytedevelopmentwindow.cpp", "src/qt/austrabytedevelopmentwindow.h",
    "src/qt/austrabyteqtplugins.h", "src/qt/austrabyte_development.qrc", "src/qt/res/austrabyte/icon.png",
    "src/qt/res/austrabyte/README.md", "src/qt/test/austrabytelocalclienttests.cpp", "src/qt/test/austrabytelocalclienttests.h",
    "doc/austrabyte-private-qt.md",
    "src/leveldb/LICENSE", "src/crypto/ctaes/COPYING", "src/secp256k1/COPYING",
    "src/crypto/md_helper.c",
    "ci/package_austrabyte_development.py", "ci/verify_private_austrabyte_identity.py",
    "doc/austrabyte-release-platforms.md", "doc/austrabyte-release-targets.json",
    "build.properties", "ci/austrabyte_release_contract.py", "ci/tests/test_austrabyte_release_contract.py",
    "ci/austrabyte_release_evidence.py", "ci/tests/test_austrabyte_release_evidence.py",
    "doc/austrabyte-development-package.md", "doc/screenshots/austrabyte-private-wallet.png",
    "ci/verify_austrabyte_source_build.py",
    "ci/verify_austrabyte_report.py", "ci/verify_austrabyte_optional.py", "ci/test_austrabyte_local_runtime.py",
)


def resource_sources(source):
    resources = set()
    for qrc in sorted((source / "src/qt").glob("*.qrc")):
        for entry in ET.parse(qrc).iter("file"):
            path = (qrc.parent / entry.text).resolve()
            # Translation binaries are generated from distributed sources.
            if path.suffix == ".qm":
                path = path.with_suffix(".ts")
            resources.add(path.relative_to(source.resolve()).as_posix())
    return resources


def verify_qt(directory):
    reports = list(directory.glob("qt-*.xml"))
    if {p.name for p in reports} != {f"qt-{name}.xml" for name in QT_CASES}:
        raise ValueError("Missing or unexpected Qt suite reports")
    total = 0
    for name, required in QT_CASES.items():
        root = ET.parse(directory / f"qt-{name}.xml").getroot()
        if root.tag != "testsuite" or root.get("name") != name:
            raise ValueError(f"Wrong Qt suite identity: {name}")
        for counter in ("failures", "errors"):
            if int(root.attrib[counter]) != 0:
                raise ValueError(f"Qt suite failed: {name}")
        if int(root.get("skipped", "0")) != 0:
            raise ValueError(f"Qt suite skipped cases: {name}")
        cases = root.findall("testcase")
        if int(root.attrib["tests"]) != len(cases) or not cases:
            raise ValueError(f"Incomplete Qt suite: {name}")
        names = [case.attrib["name"] for case in cases]
        if len(names) != len(set(names)):
            raise ValueError(f"Duplicate Qt case: {name}")
        for case in cases:
            if any(case.find(tag) is not None for tag in ("failure", "error", "skipped")):
                raise ValueError(f"Qt case failed or skipped: {name}/{case.get('name')}")
        methods = {re.split(r"[(:\[]", method, maxsplit=1)[0] for method in names}
        if not required <= methods:
            raise ValueError(f"Missing Qt methods: {name}: {sorted(required - methods)}")
        total += len(cases)
    print(f"AUSTRABYTE_QT_REPORTS=1 suites={len(QT_CASES)} cases={total}")


def verify_dist(archive, source=ROOT):
    makefile = (source / "Makefile").read_text()
    version = re.search(r"^VERSION = ([A-Za-z0-9.+-]+)$", makefile, re.M)
    if not version:
        raise ValueError("Missing configured source version")
    prefix = "austrabyte-development-" + version.group(1)
    if archive.name != prefix + ".tar.gz":
        raise ValueError("Wrong source archive identity")
    with tarfile.open(archive, "r:gz") as package:
        members = package.getmembers()
        names = [item.name.rstrip("/") for item in members]
        if len(names) != len(set(names)):
            raise ValueError("Duplicate source archive paths")
        for name in names:
            path = pathlib.PurePosixPath(name)
            if path.is_absolute() or ".." in path.parts or path.parts[0] != prefix:
                raise ValueError("Invalid source archive root or path")
        required = set(DIST_FILES) | resource_sources(source)
        # Textually included implementations are not standalone Automake objects.
        # Verify their sources too, before spending time on a clean rebuild.
        for member in members:
            relative = pathlib.PurePosixPath(member.name).relative_to(prefix)
            if not member.isfile() or relative.suffix not in (".c", ".cpp", ".h", ".hpp", ".mm"):
                continue
            original = source / relative
            if not original.is_file():
                continue
            for include in re.findall(r'^\s*#\s*include\s*"([^"\n]+\.(?:c|cpp|inc))"', original.read_text(), re.M):
                for candidate in (original.parent / include, source / "src" / include,
                                  source / "src/secp256k1" / include, source / include):
                    if candidate.is_file():
                        required.add(candidate.resolve().relative_to(source.resolve()).as_posix())
                        break
        for path in sorted(required):
            member = package.getmember(prefix + "/" + path)
            if not member.isfile() or package.extractfile(member).read() != (source / path).read_bytes():
                raise ValueError("Missing, stale or substituted distribution source: " + path)
    print(f"AUSTRABYTE_SOURCE_DISTRIBUTION=1 files={len(members)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--qt-reports", type=pathlib.Path)
    mode.add_argument("--archive", type=pathlib.Path)
    args = parser.parse_args()
    if args.qt_reports:
        verify_qt(args.qt_reports)
    else:
        verify_dist(args.archive)


if __name__ == "__main__":
    main()

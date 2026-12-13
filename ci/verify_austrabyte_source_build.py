#!/usr/bin/env python3
"""Rebuild the actual source archive with pinned external dependencies, without Git."""
import argparse
import contextlib
import os
import pathlib
import shutil
import subprocess
import tarfile

ROOT = pathlib.Path(__file__).resolve().parent.parent


def execute(arguments, directory, environment):
    print("SOURCE BUILD:", " ".join(map(str, arguments)), flush=True)
    subprocess.run(list(map(str, arguments)), cwd=directory, env=environment, check=True)


@contextlib.contextmanager
def source_directory(parent, profile):
    # Stable compiler working directories allow ccache to reuse verified
    # objects across runs. Creation is exclusive: never reuse or remove an
    # existing directory or symlink, and never cache the extracted build tree.
    directory = parent / ("austrabyte-source-rebuild-" + profile)
    if os.name == "nt":
        from austrabyte_windows_fixtures import make_directory
        make_directory(directory)
    else:
        directory.mkdir(mode=0o700)
    try:
        yield directory
    finally:
        shutil.rmtree(directory)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=pathlib.Path, required=True)
    parser.add_argument("--logs", type=pathlib.Path, required=True)
    parser.add_argument("--site", type=pathlib.Path, required=True)
    parser.add_argument("--prefix", type=pathlib.Path, required=True)
    parser.add_argument("--jobs", type=int, required=True)
    parser.add_argument("--with-qt", action="store_true")
    args = parser.parse_args()
    if args.jobs < 1 or not args.site.is_file() or not args.prefix.is_dir():
        raise ValueError("Require verified dependencies and positive job count")
    archive = args.archive.resolve(strict=True)
    logs = args.logs.resolve(strict=True)
    env = dict(os.environ, CONFIG_SITE=str(args.site.resolve(strict=True)), BITCOIN_GENBUILD_NO_GIT="1")
    for variable, suffix in (("HOME", "home"), ("TMPDIR", "tmp"), ("XDG_CONFIG_HOME", "config"),
                             ("XDG_DATA_HOME", "data"), ("XDG_CACHE_HOME", "cache")):
        isolated = logs / ("source-test-" + suffix)
        isolated.mkdir(mode=0o700)
        env[variable] = str(isolated)
    with source_directory(pathlib.Path("/tmp").resolve(), "qt" if args.with_qt else "headless") as unpacked:
        with tarfile.open(archive, "r:gz") as package:
            members = package.getmembers()
            roots = {pathlib.PurePosixPath(item.name).parts[0] for item in members}
            if len(roots) != 1 or not next(iter(roots)).startswith("austrabyte-development-"):
                raise ValueError("Unexpected source archive root")
            if any(not (item.isfile() or item.isdir()) for item in members):
                raise ValueError("Unexpected nonregular source archive entry")
            package.extractall(unpacked, filter="data")
        source = unpacked / next(iter(roots))
        if (source / ".git").exists() or subprocess.run(["git", "rev-parse", "--is-inside-work-tree"], cwd=source,
                                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
            raise ValueError("Source distribution build must not borrow Git metadata")
        options = ["./configure", "--prefix=" + str(args.prefix.resolve()), "--without-miniupnpc",
                   "--enable-bench", "--enable-wallet", "--enable-tests"]
        if shutil.which("ccache"):
            options.append("--enable-ccache")
        options += ["--with-gui=qt6", "--with-qtdbus=no"] if args.with_qt else ["--with-gui=no"]
        execute(options, source, env)
        if shutil.which("ccache"):
            execute(["ccache", "--zero-stats"], source, env)
        execute(["make", "-j" + str(args.jobs)], source, env)
        if shutil.which("ccache"):
            execute(["ccache", "--show-stats"], source, env)
        report = logs / "source-native-all.xml"
        execute([source / "src/test/test_austrabyte", "--log_level=test_suite", "--report_format=XML",
                 "--report_level=detailed", "--report_sink=" + str(report)], source, env)
        execute(["python3", source / "ci/verify_austrabyte_report.py", report], source, env)
        execute(["python3", source / "ci/test_austrabyte_local_runtime.py"], source, env)
        if args.with_qt:
            evidence = logs / "source-test-results"
            evidence.mkdir()
            execute([source / "src/qt/test/test_austrabyte-qt"], evidence, dict(env, QT_QPA_PLATFORM="minimal"))
            # The inherited runner creates its test-results directory for both suites.
            execute([source / "src/qt/test/test_austrabyte-local-qt", "-o", "-,txt", "-o",
                     "test-results/qt-AustraByteLocalClientTests.xml,junitxml"], evidence,
                    dict(env, QT_QPA_PLATFORM="minimal:enable_fonts"))
            execute(["python3", source / "ci/verify_austrabyte_optional.py", "--qt-reports", evidence / "test-results"], source, env)
        print("AUSTRABYTE_SOURCE_REBUILD=1 qt=" + str(args.with_qt).lower(), flush=True)


if __name__ == "__main__":
    main()

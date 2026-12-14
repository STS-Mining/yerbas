#!/usr/bin/env python3
"""Private Windows x64 ZIP, notices, provenance and native relocation test."""
import argparse
import hashlib
import importlib.util
import json
import os
import pathlib
import platform
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile

import austrabyte_windows_fixtures as fixtures
from austrabyte_release_contract import candidate_asset
from austrabyte_release_evidence import emit_receipt

ROOT = pathlib.Path(__file__).resolve().parent.parent
GENESIS = "d267b92f7d61790d89b75aae8b209ae26d24c249aa3f75cc0beda2c6567862e7"
PROGRAMS = ("austrabyted.exe", "austrabyte-cli.exe", "austrabyte-qt.exe")

def sha(data):
    return hashlib.sha256(data).hexdigest()

def run(program, *args, env=None, input_text=None, check=True, cwd=None):
    return subprocess.run([str(program), *map(str, args)], capture_output=True,
                          text=True, input=input_text, timeout=60, env=env, check=check, cwd=cwd)

def pe(path):
    data = path.read_bytes()
    if len(data) < 64 or data[:2] != b"MZ":
        raise ValueError(f"Not a native executable: {path}")
    offset, = struct.unpack_from("<I", data, 60)
    if data[offset:offset+4] != b"PE\0\0" or struct.unpack_from("<H", data, offset+4)[0] != 0x8664:
        raise ValueError(f"Not a Windows x64 PE: {path}")
    return data

def archive(path, files):
    with zipfile.ZipFile(path, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, data in sorted(files.items()):
            member = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            member.compress_type = zipfile.ZIP_DEFLATED
            member.external_attr = 0o100644 << 16
            z.writestr(member, data)

def verify_zip(path, expected, destination):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        assert len(names) == len(set(names)) and set(names) == set(expected)
        for name in names:
            part = pathlib.PurePosixPath(name)
            assert not part.is_absolute() and ".." not in part.parts and "\\" not in name and ":" not in name
            assert z.read(name) == expected[name]
        z.extractall(destination)
    for name, data in expected.items():
        assert (destination / name).read_bytes() == data

def relocated(directory):
    bindir = directory / "bin"
    # Windows Python canonicalizes environment keys to uppercase. Keep a
    # consistent spelling in the copied mapping used by child processes.
    env = {name.upper(): value for name, value in os.environ.items()}
    for name in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_QPA_FONTDIR",
                 "QML2_IMPORT_PATH", "QML_IMPORT_PATH", "LD_LIBRARY_PATH"):
        env.pop(name, None)
    system_root = env.get("SYSTEMROOT")
    if not system_root:
        raise RuntimeError("Windows SYSTEMROOT missing from the native environment")
    system = pathlib.Path(system_root)
    if not system.is_absolute() or not (system / "System32").is_dir():
        raise RuntimeError("Invalid Windows system directory for relocation test")
    env["PATH"] = os.pathsep.join((str(system / "System32"), str(system)))
    env["QT_QPA_PLATFORM"] = "windows"
    for name in PROGRAMS:
        assert "AustraByte" in run(bindir / name, "-help", env=env, cwd=directory).stdout
    daemon, cli, gui = (bindir / name for name in PROGRAMS)
    with tempfile.TemporaryDirectory(prefix="abyte-relocated-") as temp:
        root = pathlib.Path(temp) / "node"
        fixtures.make_directory(root)
        argument = "-datadir=" + str(root)
        initial = json.loads(run(daemon, argument, "-init", env=env, cwd=directory).stdout)
        assert initial["chain"] == "austrabyte-dev" and initial["genesis"] == GENESIS
        password = "disposable package fixture only\n"
        created = json.loads(run(daemon, argument, "-walletcreate", input_text=password * 2, env=env, cwd=directory).stdout)
        assert created["encrypted"] and created["key_count"] == 1
        wallet = root / "abyte-wallet-v1.dat"
        fixtures.assert_private(wallet)
        before = wallet.read_bytes()
        node = subprocess.Popen([str(daemon), argument, "-walletreadonly"], env=env, cwd=directory,
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        window = None
        try:
            node.stdin.write(password)
            node.stdin.close()
            node.stdin = None
            until = time.monotonic() + 30
            while time.monotonic() < until:
                if node.poll() is not None:
                    raise RuntimeError("Relocated node exited: " + str(node.communicate()))
                result = run(cli, argument, "getdashboardinfo", check=False, env=env, cwd=directory)
                if result.returncode == 0:
                    snapshot = json.loads(result.stdout)
                    break
                time.sleep(0.1)
            else:
                raise RuntimeError("Relocated private control unavailable")
            chain, view = snapshot["chain"], snapshot["wallet"]
            assert chain["genesis"] == chain["bestblockhash"] == GENESIS and chain["blocks"] == 0
            assert chain["development_only"] and not chain["networkactive"] and not chain["mining_enabled"]
            assert not chain["wallet_spending_enabled"] and view["watch_only"] and not view["private_keys_loaded"]
            assert view["addresses"] == created["addresses"] and snapshot["pending"] == []
            assert view["balances_abyte"]["available_confirmed"] == "0.00000000"
            window = subprocess.Popen([str(gui), argument], env=env, cwd=directory,
                                      stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            time.sleep(3.5)
            if window.poll() is not None:
                raise RuntimeError("Relocated GUI failed to start: " + str(window.communicate()))
            run(cli, argument, "stop", env=env, cwd=directory)
            node.communicate(timeout=15)
            assert node.returncode == 0 and wallet.read_bytes() == before
            assert not (root / "wallet.dat").exists()
        finally:
            if window is not None:
                if window.poll() is None:
                    window.terminate()
                window.communicate(timeout=10)
            if node.poll() is None:
                node.kill()
                node.communicate(timeout=10)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--revision", required=True)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    parser.add_argument("--toolchain-packages", required=True, type=pathlib.Path)
    args = parser.parse_args()
    assert os.name == "nt" and struct.calcsize("P") == 8
    assert re.fullmatch("[0-9a-f]{40}", args.revision)
    args.output.mkdir(parents=True, exist_ok=False)
    if platform.machine().lower() not in ("amd64", "x86_64"):
        raise ValueError("Require native Windows x64")
    version, asset = candidate_asset(ROOT, "win64", "Windows 64-bit", "x86_64", ".zip")
    toolchain = pathlib.Path(sys.executable).resolve().parent.parent
    deploy = shutil.which("windeployqt6") or shutil.which("windeployqt")
    if not deploy:
        candidates = list(toolchain.glob("share/qt6/bin/windeployqt.exe"))
        if len(candidates) != 1:
            raise RuntimeError("Native Qt deployment tool not found")
        deploy = candidates[0]
    spec = importlib.util.spec_from_file_location("windows_deploy", ROOT / "contrib/windeploy/package.py")
    deployment = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(deployment)
    with tempfile.TemporaryDirectory(prefix="abyte-package-") as temp:
        staging = pathlib.Path(temp) / "staging"
        bindir = staging / "bin"
        bindir.mkdir(parents=True)
        for relative in ("austrabyted.exe", "austrabyte-cli.exe", "qt/austrabyte-qt.exe"):
            source = deployment.built_executable(ROOT / "src" / relative)
            (bindir / source.name).write_bytes(pe(source))
        subprocess.run([str(deploy), "--release", "--no-translations", "--no-compiler-runtime",
                        "--dir", str(bindir), str(bindir / "austrabyte-qt.exe")], check=True)
        deployment.copy_runtime(toolchain, bindir, "g++", "objdump")
        files = {}
        for path in bindir.rglob("*"):
            if path.is_dir():
                continue
            if path.is_symlink() or path.suffix.lower() not in (".exe", ".dll", ".conf", ".json"):
                raise ValueError(f"Unexpected runtime package entry: {path}")
            if path.suffix.lower() == ".exe" and path.name not in PROGRAMS:
                raise ValueError(f"Unexpected executable: {path}")
            data = pe(path) if path.suffix.lower() in (".exe", ".dll") else path.read_bytes()
            files[path.relative_to(staging).as_posix()] = data
        assert all("bin/" + name in files for name in PROGRAMS)
        assert any(name.lower().endswith("/qwindows.dll") for name in files)
        files["COPYING"] = (ROOT / "COPYING").read_bytes()
        files["README.txt"] = (
            "AustraByte Development private Windows x64 candidate.\n"
            "No public network, real funds, inherited wallet migration or automatic installation.\n"
            "Keep the complete bin directory and Qt plugins together.\n"
            "Unsigned private development bundle, not an approved public release.\n"
            "See BUILD-NOTICES and BUILD-PROVENANCE for licence and source information.\n"
        ).encode()
        manifest = {"application": "AustraByte Development", "profile": "private-windows-x86_64",
                    "revision": args.revision, "version": version, "target": "win64", "public_network": False,
                    "files": {name: sha(data) for name, data in sorted(files.items())}}
        files["manifest.json"] = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode()
        binary = args.output / asset
        archive(binary, files)
        destination = pathlib.Path(temp) / "extracted"
        verify_zip(binary, files, destination)
        print("AUSTRABYTE_WINDOWS_ZIP_CONTENTS=1", flush=True)
        relocated(destination)
        print("AUSTRABYTE_WINDOWS_EXTRACTED_PACKAGE=1", flush=True)
        notices = {"COPYING": (ROOT / "COPYING").read_bytes(),
                   "UPSTREAM-README.md": (ROOT / "README.yerbas.md").read_bytes(),
                   "toolchain/packages.txt": args.toolchain_packages.read_bytes()}
        for name in ("secp256k1/COPYING", "univalue/COPYING", "leveldb/LICENSE", "crypto/ctaes/COPYING"):
            notices["vendor/" + name] = (ROOT / "src" / name).read_bytes()
        for path in (toolchain / "share/licenses").rglob("*"):
            if path.is_file() and not path.is_symlink():
                notices["toolchain/licenses/" + path.relative_to(toolchain / "share/licenses").as_posix()] = path.read_bytes()
        assert any(key.startswith("toolchain/licenses/") for key in notices)
        for recipe in (ROOT / "depends/packages").glob("*.mk"):
            notices["depends/recipes/" + recipe.name] = recipe.read_bytes()
        for source in (ROOT / "depends/sources").iterdir():
            if not source.is_file() or not tarfile.is_tarfile(source):
                continue
            with tarfile.open(source) as tar:
                for entry in tar:
                    name = pathlib.PurePosixPath(entry.name)
                    if (entry.isfile() and 0 < entry.size <= 2 * 1024 * 1024 and
                            ".." not in name.parts and not name.is_absolute() and
                            name.name.lower().startswith(("license", "copying", "copyright", "notice"))):
                        notices["depends/source-notices/" + source.name + "/" + name.as_posix()] = tar.extractfile(entry).read()
        notice_zip = args.output / f"BUILD-NOTICES-{version}.zip"
        archive(notice_zip, notices)
        provenance = dict(manifest, unsigned=True, publication="approval_required",
                          extracted_runtime_verified=True,
                          toolchain_packages_sha256=sha(args.toolchain_packages.read_bytes()),
                          archives={binary.name: sha(binary.read_bytes()), notice_zip.name: sha(notice_zip.read_bytes())})
        provenance_path = args.output / "BUILD-PROVENANCE.json"
        provenance_path.write_text(json.dumps(provenance, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        (args.output / "SHA256SUMS").write_text(
            "".join(f"{sha(path.read_bytes())}  {path.name}\n" for path in (binary, notice_zip, provenance_path)),
            encoding="ascii")
        emit_receipt(args.output, "win64", args.revision, binary, manifest, notices)
        print("AUSTRABYTE_WINDOWS_PRIVATE_PACKAGE=1", flush=True)
        print("AUSTRABYTE_RELEASE_CANDIDATE=1 target=win64 archive=" + binary.name, flush=True)

if __name__ == "__main__":
    main()

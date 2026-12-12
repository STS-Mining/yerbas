#!/usr/bin/env python3
"""Exercise only the new private development binaries in disposable directories."""
import json
import os
import pathlib
import subprocess
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
DAEMON = ROOT / "src" / "austrabyted"
CLI = ROOT / "src" / "austrabyte-cli"
GENESIS = "d267b92f7d61790d89b75aae8b209ae26d24c249aa3f75cc0beda2c6567862e7"


def call(binary, *args, ok=True):
    result = subprocess.run([str(binary), *map(str, args)], capture_output=True,
                            text=True, timeout=30, check=False)
    if (result.returncode == 0) != ok:
        raise AssertionError(f"{binary.name} {args}: {result.returncode}\n"
                             f"{result.stdout}\n{result.stderr}")
    return result


def verify_info(info):
    assert info["chain"] == "austrabyte-dev"
    assert info["ticker"] == "ABYTE"
    assert info["blocks"] == 0
    assert info["bestblockhash"] == info["genesis"] == GENESIS
    assert info["development_only"] is True
    assert info["networkactive"] is False
    assert info["wallet_enabled"] is False
    assert info["mining_enabled"] is False
    assert info["coin_generation"] == 0
    assert info["recovered"] is False


def main():
    # A short absolute path is required by Linux sockaddr_un. Never use
    # the inherited home/data directory, even for negative tests.
    with tempfile.TemporaryDirectory(prefix="abyte-runtime-", dir="/tmp") as name:
        root = pathlib.Path(name).resolve()
        node = root / "node"
        node.mkdir(mode=0o700)
        arg = "-datadir=" + str(node)
        call(DAEMON, ok=False)
        call(DAEMON, arg, "-check", ok=False)
        assert not list(node.iterdir())
        call(DAEMON, arg, "-init", "-listen=1", ok=False)
        assert not list(node.iterdir())
        foreign = root / "foreign"
        foreign.mkdir(mode=0o700)
        sentinel = foreign / "wallet.dat"
        sentinel.write_bytes(b"foreign-data")
        call(DAEMON, "-datadir=" + str(foreign), "-init", ok=False)
        assert set(p.name for p in foreign.iterdir()) == {"wallet.dat"}
        assert sentinel.read_bytes() == b"foreign-data"

        verify_info(json.loads(call(DAEMON, arg, "-init").stdout))
        verify_info(json.loads(call(DAEMON, arg, "-check").stdout))
        call(DAEMON, arg, "-init", ok=False)
        call(CLI, arg, "getblockcount", ok=False)
        for _ in range(2):
            proc = subprocess.Popen([str(DAEMON), arg], stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE, text=True)
            try:
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline:
                    if proc.poll() is not None:
                        stdout, stderr = proc.communicate()
                        raise AssertionError(f"Daemon exited: {stdout}\n{stderr}")
                    check = subprocess.run([str(CLI), arg, "getblockcount"],
                                           capture_output=True, text=True, timeout=5)
                    if check.returncode == 0:
                        assert check.stdout.strip() == "0"
                        break
                    time.sleep(0.1)
                else:
                    raise AssertionError("Private local control socket unavailable")
                verify_info(json.loads(call(CLI, arg, "getblockchaininfo").stdout))
                assert call(CLI, arg, "getbestblockhash").stdout.strip() == GENESIS
                assert "already in use" in call(DAEMON, arg, "-check", ok=False).stderr
                call(CLI, arg, "getblocktemplate", ok=False)
                call(CLI, arg, "sendtoaddress", ok=False)
                call(CLI, arg, "stop")
                stdout, stderr = proc.communicate(timeout=10)
                assert proc.returncode == 0, (stdout, stderr)
                assert not (node / "abyte-control.sock").exists()
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.communicate(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.communicate()
        verify_info(json.loads(call(DAEMON, arg, "-check").stdout))
        assert not (node / "wallet.dat").exists()
        assert not (node / "yerbas.conf").exists()
    print("AUSTRABYTE_STANDALONE_LOCAL_RUNTIME=1")


if __name__ == "__main__":
    main()

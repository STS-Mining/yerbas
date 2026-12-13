#!/usr/bin/env python3
"""Exercise only the new private development binaries in disposable directories."""
import contextlib
import hashlib
import json
import struct
import socket
import socketserver
import threading
import os
import pathlib
import subprocess
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
WINDOWS = os.name == "nt"
EXE = ".exe" if WINDOWS else ""
DAEMON = ROOT / "src" / ("austrabyted" + EXE)
CLI = ROOT / "src" / ("austrabyte-cli" + EXE)
if WINDOWS:
    import austrabyte_windows_fixtures as windows


def private_directory(path):
    if WINDOWS:
        windows.make_directory(path)
    else:
        path.mkdir(mode=0o700)


def private_permissions(path, broad=False):
    if WINDOWS:
        windows.private_acl(path, broad=broad)
    else:
        path.chmod(0o644 if broad else 0o600)


def assert_private_file(path):
    if WINDOWS:
        windows.assert_private(path)
    else:
        assert path.stat().st_mode & 0o777 == 0o600


def control_present(path):
    if WINDOWS:
        return windows.control_present(path)
    return (path / "abyte-control.sock").is_socket()


def control_absent(path):
    if WINDOWS:
        return not windows.control_present(path)
    return not (path / "abyte-control.sock").exists()
GENESIS = "d267b92f7d61790d89b75aae8b209ae26d24c249aa3f75cc0beda2c6567862e7"


def strict_json(text):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            assert key not in result, "Duplicate JSON field: " + key
            result[key] = value
        return result
    return json.loads(text, object_pairs_hook=unique)


def call(binary, *args, ok=True, input_text=None, env=None):
    result = subprocess.run([str(binary), *map(str, args)], capture_output=True,
                            input=input_text, text=True, timeout=30, check=False,
                            env=env)
    if (result.returncode == 0) != ok:
        raise AssertionError(f"{binary.name} {args}: {result.returncode}\n"
                             f"{result.stdout}\n{result.stderr}")
    return result


def verify_info(info):
    assert info["application"] == "AustraByte Development"
    assert info["chain"] == "austrabyte-dev"
    assert info["ticker"] == "ABYTE"
    assert info["blocks"] == 0
    assert info["bestblockhash"] == info["genesis"] == GENESIS
    assert info["development_only"] is True
    assert info["networkactive"] is False
    assert info["wallet_enabled"] is False
    assert info["wallet_readonly_enabled"] is False
    assert info["wallet_spending_enabled"] is False
    assert info["mining_enabled"] is False
    assert info["coin_generation"] == 0
    assert info["recovered"] is False


def main():
    # A short absolute path is required by Linux sockaddr_un. Never use
    # the inherited home/data directory, even for negative tests.
    with tempfile.TemporaryDirectory(prefix="abyte-runtime-", dir=None if WINDOWS else "/tmp") as name:
        root = pathlib.Path(name).resolve()
        node = root / "node"
        private_directory(node)
        arg = "-datadir=" + str(node)
        call(DAEMON, ok=False)
        call(DAEMON, arg, "-check", ok=False)
        assert not list(node.iterdir())
        call(DAEMON, arg, "-init", "-listen=1", ok=False)
        assert not list(node.iterdir())
        foreign = root / "foreign"
        private_directory(foreign)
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
                dashboard = strict_json(call(CLI, arg, "getdashboardinfo").stdout)
                verify_info(dashboard["chain"])
                assert dashboard["wallet"] is None and dashboard["pending"] == []
                assert dashboard["mempool"]["size"] == 0
                assert dashboard["mempool"]["bestblockhash"] == GENESIS
                assert dashboard["peers"]["loopback_only"] is True
                assert dashboard["peers"]["peers"] == []
                assert call(CLI, arg, "getbestblockhash").stdout.strip() == GENESIS
                assert "already in use" in call(DAEMON, arg, "-check", ok=False).stderr
                call(CLI, arg, "getblocktemplate", ok=False)
                call(CLI, arg, "sendtoaddress", ok=False)
                call(CLI, arg, "stop")
                stdout, stderr = proc.communicate(timeout=10)
                assert proc.returncode == 0, (stdout, stderr)
                assert control_absent(node)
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
    print("AUSTRABYTE_PRIVATE_DASHBOARD_RPC=1")
    directory_identity_test()
    rpc_identity_test()
    peer_sync_test()
    print("AUSTRABYTE_PRIVATE_PROCESS_SYNC=1")
    loopback_sync_test()
    print("AUSTRABYTE_LOOPBACK_AUTO_SYNC=1")
    header_rejection_test()
    discovery_test()
    mempool_test()
    transaction_relay_test()
    wallet_test()
    wallet_balance_test()
    wallet_signing_test()
    wallet_readonly_rpc_test()


# Exact pinned first block from successful native GhostRider tests.
# Derive the three other previously verified fixtures, and check all block
# IDs before submission. No nonce search, live mining or public funds.
FIRST = bytes.fromhex(
    "04000000e7627856c6a2ed0bcc753faa49c2246de29a208bae5ab7890d79617d2fb967d20"
    "5a29984de07038bc57d395c608f374e23429eb30b73e758221b8c4adbfea75748f"
    "41b6bff1f00204604000001010000000100000000000000000000000000000000000000"
    "00000000000000000000000000ffffffff025100ffffffff03000c41dd3e0000000151"
    "00d6117e03000000016a00d6117e0300000017a91415fc0754e73eb85d1cbce08786fadb"
    "7320ecb8dc8700000000"
)
FIRST_ID = "9c2fae4bbcf3ab7510d29213d10221f8fb8faefc9a6e9c51b5538035d68322b3"
SECOND_ID = "cd8d36f3bdc8a70f8e408531ffdcfc62765b2979ca687fc6800bd9d0e60e9cf8"
SIBLING_ID = "668058a5aaf2be3d806ee265543ba9c605933c44d0e1b2f6f2c8f9b2fe0d90c7"
THIRD_ID = "4301032ee68ca5a8cf3eaeef1163d7b39ba3a87d04e58e4c38510d8096ecb770"


def hash256(data):
    return hashlib.sha256(hashlib.sha256(data).digest()).digest()


def block_id(block):
    return hash256(block[:80])[::-1].hex()


def child(parent, script, nonce):
    anchor = bytes.fromhex("ffffffff025100ffffffff")
    assert FIRST[81:].count(anchor) == 1
    tx = FIRST[81:].replace(anchor, b"\xff" * 4 + b"\x02" + script + b"\xff" * 4)
    stamp, bits = struct.unpack("<II", parent[68:76])
    return (FIRST[:4] + hash256(parent[:80]) + hash256(tx) +
            struct.pack("<III", stamp + 120, bits, nonce) + b"\x01" + tx)


@contextlib.contextmanager
def running_node(arg, *options, input_text=None, env=None):
    proc = subprocess.Popen([str(DAEMON), arg, *options], stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True,
                            stdin=subprocess.PIPE if input_text is not None else None,
                            env=env)
    try:
        if input_text is not None:
            proc.stdin.write(input_text)
            proc.stdin.close()
            proc.stdin = None
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                stdout, stderr = proc.communicate()
                raise AssertionError(f"Daemon exited: {stdout}\n{stderr}")
            check = subprocess.run([str(CLI), arg, "getblockcount"],
                                   capture_output=True, text=True, timeout=5, env=env)
            if check.returncode == 0:
                break
            time.sleep(0.1)
        else:
            raise AssertionError("Private local control socket unavailable")
        yield
        call(CLI, arg, "stop", env=env)
        stdout, stderr = proc.communicate(timeout=10)
        assert proc.returncode == 0, (stdout, stderr)
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.communicate(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.communicate()


def directory_identity_test():
    # Test only in a disposable simulated home. The name is a convention,
    # not a default-path resolver or an automatic migration of existing data.
    with tempfile.TemporaryDirectory(prefix="abyte-path-", dir=None if WINDOWS else "/tmp") as name:
        home = pathlib.Path(name).resolve()
        legacy = home / ".yerbascore"
        private_directory(legacy)
        foreign_config = legacy / "yerbas.conf"
        foreign_wallet = legacy / "wallet.dat"
        foreign_config.write_bytes(b"unrecognized-foreign-option=1\n")
        foreign_wallet.write_bytes(b"disposable foreign wallet sentinel")
        env = dict(os.environ, HOME=str(home),
                   XDG_CONFIG_HOME=str(home / "config"),
                   XDG_DATA_HOME=str(home / "data"),
                   XDG_CACHE_HOME=str(home / "cache"))
        node = home / ".austrabyte-development"
        arg = "-datadir=" + str(node)
        foreign_arg = "-datadir=" + str(legacy)
        expected_legacy = {foreign_config.name: foreign_config.read_bytes(),
                           foreign_wallet.name: foreign_wallet.read_bytes()}
        def check_foreign():
            assert {p.name: p.read_bytes() for p in legacy.iterdir()} == expected_legacy

        for binary in (DAEMON, CLI):
            help_text = call(binary, "--help", env=env).stdout
            assert ".austrabyte-development" in help_text
            assert "No default directory or configuration file" in help_text
        call(DAEMON, "-init", ok=False, env=env)
        call(DAEMON, "-check", ok=False, env=env)
        call(CLI, "getblockcount", ok=False, env=env)
        call(DAEMON, foreign_arg, "-init", ok=False, env=env)
        call(DAEMON, foreign_arg, "-check", ok=False, env=env)
        call(CLI, foreign_arg, "getblockcount", ok=False, env=env)
        assert not node.exists()
        check_foreign()

        private_directory(node)
        verify_info(json.loads(call(DAEMON, arg, "-init", env=env).stdout))
        assert (node / "abyte-development.identity").is_file()
        assert (node / "abyte-development.lock").is_file()
        assert (node / "abyte-evodb").is_dir()
        assert (node / "abyte-coins-0").is_dir()
        assert not (node / "wallet.dat").exists()
        assert not (node / "abyte-wallet-v1.dat").exists()
        for config_name in ("austrabyte.conf", "yerbas.conf"):
            assert not (node / config_name).exists()

        # Neither configuration spelling is currently a supported input.
        # Invalid options would fail startup if accidentally parsed.
        config_files = {node / "austrabyte.conf": b"invalid-development-option=1\n",
                        node / "yerbas.conf": b"invalid-inherited-option=1\n"}
        for config, content in config_files.items():
            config.write_bytes(content)
            assert "Unsupported or duplicate development option" in call(
                DAEMON, arg, "-check", "-conf=" + str(config),
                ok=False, env=env).stderr
            call(CLI, "-conf=" + str(config), "getblockcount", ok=False, env=env)

        # Even an initialized, conventionally named directory is not an
        # implicit default. The caller must explicitly select it.
        call(DAEMON, "-check", ok=False, env=env)
        call(CLI, "getblockcount", ok=False, env=env)
        verify_info(json.loads(call(DAEMON, arg, "-check", env=env).stdout))
        with running_node(arg, env=env):
            assert control_present(node)
            verify_info(json.loads(call(CLI, arg, "getblockchaininfo", env=env).stdout))
            call(CLI, "getblockcount", ok=False, env=env)
            call(CLI, foreign_arg, "getblockcount", ok=False, env=env)
        assert control_absent(node)
        for config, content in config_files.items():
            assert config.read_bytes() == content
        check_foreign()
    print("AUSTRABYTE_DIRECTORY_IDENTITY=1")


def rpc_identity_test():
    # Inspect the actual same-user socket envelope as well as CLI output.
    # Display names must never replace the pinned chain/protocol identities.
    with tempfile.TemporaryDirectory(prefix="abyte-rpc-", dir=None if WINDOWS else "/tmp") as name:
        node = pathlib.Path(name).resolve() / "node"
        private_directory(node)
        arg = "-datadir=" + str(node)
        verify_info(json.loads(call(DAEMON, arg, "-init").stdout))

        def request(command):
            if WINDOWS:
                return strict_json(windows.pipe_request(node, command))
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
                sock.settimeout(5)
                sock.connect(str(node / "abyte-control.sock"))
                sock.sendall((command + "\n").encode())
                with sock.makefile("rb") as stream:
                    return strict_json(stream.readline())

        with running_node(arg):
            verify_info(request("getblockchaininfo")["result"])
            chain = request("getchain")["result"]
            assert chain["chain"] == "austrabyte-dev" and chain["protocol"] == 1
            assert chain["genesis"] == GENESIS and chain["blocks"] == []
            for command, reason in (
                    ("getblocktemplate", "Unsupported development control command"),
                    ("sendtoaddress", "Unsupported development control command"),
                    ("getwalletinfo", "Development read-only wallet RPC requires -walletreadonly"),
                    ("submitblock invalid", "Invalid or oversized development block encoding")):
                reply = request(command)
                assert set(reply) == {"error"}, reply
                assert reply["error"] == "AustraByte Development: " + reason, reply
                cli = call(CLI, arg, *command.split(), ok=False)
                assert not cli.stdout.strip()
                assert cli.stderr.strip() == "austrabyte-cli: " + reply["error"]
                verify_info(json.loads(call(CLI, arg, "getblockchaininfo").stdout))
            assert request("getblockcount") == {"result": 0}
            assert request("getbestblockhash") == {"result": GENESIS}
            assert request("getrawmempool") == {"result": []}
        verify_info(json.loads(call(DAEMON, arg, "-check").stdout))
    print("AUSTRABYTE_RPC_IDENTITY=1")


def peer_sync_test():
    second = child(FIRST, b"\x52\x00", 802)
    sibling = child(FIRST, b"\x52\x51", 1657)
    third = child(sibling, b"\x53\x00", 1265)
    assert [block_id(b) for b in (FIRST, second, sibling, third)] == [
        FIRST_ID, SECOND_ID, SIBLING_ID, THIRD_ID]
    with tempfile.TemporaryDirectory(prefix="abyte-peers-", dir=None if WINDOWS else "/tmp") as name:
        root = pathlib.Path(name).resolve()
        a, b = root / "a", root / "b"
        for node in (a, b):
            private_directory(node)
            verify_info(json.loads(call(DAEMON, "-datadir=" + str(node), "-init").stdout))
        arg_a, arg_b = "-datadir=" + str(a), "-datadir=" + str(b)

        def info(arg):
            return json.loads(call(CLI, arg, "getblockchaininfo").stdout)

        def submit(arg, block, expected):
            result = json.loads(call(CLI, arg, "submitblock", block.hex()).stdout)
            assert result["switched"] is True
            assert result["bestblockhash"] == expected

        def sync(arg, peer, switched, tip):
            result = json.loads(call(CLI, arg, "syncfrom", str(peer)).stdout)
            assert result["switched"] is switched
            assert result["bestblockhash"] == tip

        with running_node(arg_a), running_node(arg_b):
            submit(arg_a, FIRST, FIRST_ID)
            submit(arg_a, second, SECOND_ID)
            submit(arg_b, FIRST, FIRST_ID)
            submit(arg_b, sibling, SIBLING_ID)
            # Equal work must preserve each node's existing tip.
            sync(arg_a, b, False, SECOND_ID)
            sync(arg_b, a, False, SIBLING_ID)
            call(CLI, arg_a, "syncfrom", str(a), ok=False)
            call(CLI, arg_a, "syncfrom", "127.0.0.1:17420", ok=False)
            call(CLI, arg_b, "submitblock", third[:-1].hex(), ok=False)
            call(CLI, arg_b, "submitblock", (third + b"\x00").hex(), ok=False)
            call(CLI, arg_b, "submitblock", second.hex(), ok=False)
            bad = bytearray(third)
            bad[-5] ^= 1  # Change body while retaining the valid header.
            call(CLI, arg_b, "submitblock", bad.hex(), ok=False)
            assert info(arg_b)["bestblockhash"] == SIBLING_ID
            submit(arg_b, third, THIRD_ID)
            # Explicit pull over the private Unix socket, not shared DBs.
            sync(arg_a, b, True, THIRD_ID)
            sync(arg_b, a, False, THIRD_ID)
            ia, ib = info(arg_a), info(arg_b)
            assert ia["blocks"] == ib["blocks"] == 3
            assert ia["bestblockhash"] == ib["bestblockhash"] == THIRD_ID
            assert ia["chainwork"] == ib["chainwork"]
            assert ia["local_peer_sync"] and ib["local_peer_sync"]
            assert not ia["networkactive"] and not ib["networkactive"]
            chain = json.loads(call(CLI, arg_a, "getchain").stdout)
            assert chain == json.loads(call(CLI, arg_b, "getchain").stdout)
            assert chain["blocks"] == [x.hex() for x in (FIRST, sibling, third)]
        # Fresh processes independently replay the committed reorganisation.
        for arg in (arg_a, arg_b):
            checked = json.loads(call(DAEMON, arg, "-check").stdout)
            assert checked["blocks"] == 3
            assert checked["bestblockhash"] == THIRD_ID
            assert not checked["recovered"]
        with running_node(arg_a), running_node(arg_b):
            sync(arg_a, b, False, THIRD_ID)
            assert info(arg_a)["chainwork"] == info(arg_b)["chainwork"]


def loopback_sync_test():
    second = child(FIRST, b"\x52\x00", 802)
    sibling = child(FIRST, b"\x52\x51", 1657)
    third = child(sibling, b"\x53\x00", 1265)

    class WrongGenesis(socketserver.BaseRequestHandler):
        def handle(self):
            self.request.settimeout(2)
            data = bytearray()
            while True:
                chunk = self.request.recv(4096)
                if not chunk:
                    break
                data += chunk
                assert len(data) <= 65 * 256 + 256
            fields = bytes(data).decode().split()
            assert fields[:3] == ["abyte-dev-v4", "hello", GENESIS]
            reply = {"result": {"protocol": 4, "chain": "austrabyte-dev",
                                "genesis": "00" * 32, "challenge": fields[3],
                                "instance": "ab" * 32, "listen_port": self.server.server_address[1],
                                "capabilities": ["headers-v1", "blocks-v1"], "peer_hints": []}}
            self.request.sendall(json.dumps(reply).encode() + b"\n")
            self.request.shutdown(socket.SHUT_WR)

    with tempfile.TemporaryDirectory(prefix="abyte-tcp-", dir=None if WINDOWS else "/tmp") as name:
        root = pathlib.Path(name).resolve()
        a, b = root / "a", root / "b"
        for node in (a, b):
            private_directory(node)
            call(DAEMON, "-datadir=" + str(node), "-init")
        arg_a, arg_b = "-datadir=" + str(a), "-datadir=" + str(b)
        call(DAEMON, arg_a, "-peerlisten=0.0.0.0", ok=False)
        call(DAEMON, arg_a, "-peerport=8.8.8.8:17420", ok=False)
        call(DAEMON, arg_a, "-check", "-peerlisten=0", ok=False)
        call(DAEMON, arg_a, "-peerlisten=17420", "-peerport=17420", ok=False)
        call(DAEMON, arg_a, "-peerport=17420", "-peerport=17420", ok=False)
        call(DAEMON, arg_a, *[f"-peerport={p}" for p in range(17420, 17425)], ok=False)

        def info(arg):
            return json.loads(call(CLI, arg, "getblockchaininfo").stdout)

        def peers(arg):
            return json.loads(call(CLI, arg, "getpeerinfo").stdout)

        def wait_for(predicate, description):
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                if predicate():
                    return
                time.sleep(0.1)
            raise AssertionError("Timed out: " + description)

        with running_node(arg_a):
            call(CLI, arg_a, "submitblock", FIRST.hex())
            call(CLI, arg_a, "submitblock", second.hex())
            assert peers(arg_a)["listen_port"] is None
            assert info(arg_a)["bestblockhash"] == SECOND_ID

        # Reject an incompatible response even though the peer is local.
        with socketserver.TCPServer(("127.0.0.1", 0), WrongGenesis) as fake:
            worker = threading.Thread(target=fake.serve_forever, daemon=True)
            worker.start()
            try:
                with running_node(arg_a, "-peerport=" + str(fake.server_address[1])):
                    wait_for(lambda: peers(arg_a)["sync_failures"] > 0, "wrong genesis rejected")
                    assert "identity" in peers(arg_a)["last_error"]
                    assert info(arg_a)["bestblockhash"] == SECOND_ID
            finally:
                fake.shutdown()
                worker.join()

        # B listens only on loopback; TCP is a read-only peer protocol,
        # not the protected local administrative control socket.
        with running_node(arg_b, "-peerlisten=0"):
            port = peers(arg_b)["listen_port"]
            assert 1024 <= port <= 65535
            assert peers(arg_b)["loopback_only"]
            call(CLI, arg_b, "submitblock", FIRST.hex())
            call(CLI, arg_b, "submitblock", sibling.hex())
            with socket.create_connection(("127.0.0.1", port), timeout=3) as sock:
                sock.sendall(b"stop\n")
                sock.shutdown(socket.SHUT_WR)
                with sock.makefile("rb") as response:
                    assert "error" in json.loads(response.read())
            assert info(arg_b)["bestblockhash"] == SIBLING_ID
        with running_node(arg_a, "-peerport=" + str(port)):
            wait_for(lambda: peers(arg_a)["sync_failures"] > 0, "unavailable peer retry")
            with running_node(arg_b, "-peerlisten=" + str(port)):
                wait_for(lambda: peers(arg_a)["sync_successes"] > 0, "peer reconnect")
                assert info(arg_a)["bestblockhash"] == SECOND_ID
                assert info(arg_b)["bestblockhash"] == SIBLING_ID
                assert peers(arg_a)["peers"][0]["block_requests"] == 0
                assert peers(arg_a)["peers"][0]["verified_headers"] >= 1
                call(CLI, arg_b, "submitblock", third.hex())
                wait_for(lambda: info(arg_a)["bestblockhash"] == THIRD_ID, "automatic higher-work sync")
                assert info(arg_a)["chainwork"] == info(arg_b)["chainwork"]
                assert not info(arg_a)["networkactive"]
                assert not info(arg_b)["networkactive"]
            # Stop B, let A retry, and restart B with the same listen port.
            failures = peers(arg_a)["sync_failures"]
            wait_for(lambda: peers(arg_a)["sync_failures"] > failures, "peer disconnect detected")
            successes = peers(arg_a)["sync_successes"]
            with running_node(arg_b, "-peerlisten=" + str(port)):
                wait_for(lambda: peers(arg_a)["sync_successes"] > successes, "peer restart detected")
                assert info(arg_a)["bestblockhash"] == info(arg_b)["bestblockhash"] == THIRD_ID
        for arg in (arg_a, arg_b):
            checked = json.loads(call(DAEMON, arg, "-check").stdout)
            assert checked["blocks"] == 3
            assert checked["bestblockhash"] == THIRD_ID
            assert not checked["recovered"]

        # Wire-level assertions: the common ancestor determines the exact
        # returned suffix, and an already-current peer gets zero blocks.
        def request(port, message):
            with socket.create_connection(("127.0.0.1", port), timeout=3) as sock:
                sock.sendall(message.encode())
                sock.shutdown(socket.SHUT_WR)
                with sock.makefile("rb") as response:
                    return json.loads(response.read())

        def hello(port):
            challenge = "cd" * 32
            result = request(port, f"abyte-dev-v4 hello {GENESIS} {challenge}\n")["result"]
            assert result["protocol"] == 4 and result["challenge"] == challenge
            assert result["listen_port"] == port
            assert {"headers-v1", "blocks-v1"} <= set(result["capabilities"])
            return result

        def locator(port, hashes):
            instance = hello(port)["instance"]
            return request(port, f"abyte-dev-v4 getheaders {instance} " + " ".join(hashes) + "\n")

        def bodies(port, ancestor, tip):
            instance = hello(port)["instance"]
            return request(port, f"abyte-dev-v4 getblocks {instance} {ancestor} {tip}\n")

        # A third independent process can catch up while one configured
        # peer persistently returns incompatible chain identity.
        c = root / "c"
        private_directory(c)
        arg_c = "-datadir=" + str(c)
        call(DAEMON, arg_c, "-init")
        with running_node(arg_c):
            call(CLI, arg_c, "submitblock", FIRST.hex())
        with running_node(arg_b, "-peerlisten=0"):
            good_port = peers(arg_b)["listen_port"]
            fork = locator(good_port, [SECOND_ID, FIRST_ID, GENESIS])["result"]
            assert fork["protocol"] == 4 and fork["genesis"] == GENESIS
            assert fork["ancestor"] == FIRST_ID and fork["tip"] == THIRD_ID
            assert fork["headers"] == [sibling[:80].hex(), third[:80].hex()]
            assert "blocks" not in fork
            body = bodies(good_port, FIRST_ID, THIRD_ID)["result"]
            assert body["blocks"] == [sibling.hex(), third.hex()]
            assert "headers" not in body
            assert "error" in bodies(good_port, FIRST_ID, SIBLING_ID)
            assert "error" in bodies(good_port, SECOND_ID, THIRD_ID)
            current = locator(good_port, [THIRD_ID, SIBLING_ID, FIRST_ID, GENESIS])["result"]
            assert current["ancestor"] == current["tip"] == THIRD_ID
            assert current["headers"] == []
            assert locator(good_port, [GENESIS])["result"]["headers"] == [
                FIRST[:80].hex(), sibling[:80].hex(), third[:80].hex()]
            assert "error" in locator(good_port, ["00" * 32])
            assert "error" in locator(good_port, [GENESIS, GENESIS])
            assert "error" in request(good_port, "abyte-dev-v1 getchain\n")
            assert "error" in request(good_port, "abyte-dev-v2 getblocks " + GENESIS + "\n")
            assert "error" in request(good_port, "abyte-dev-v3 getheaders " + GENESIS + "\n")
            assert "error" in request(good_port, "abyte-dev-v4 getheaders " + "00" * 32 + " " + GENESIS + "\n")
            with socketserver.TCPServer(("127.0.0.1", 0), WrongGenesis) as fake:
                bad_port = fake.server_address[1]
                worker = threading.Thread(target=fake.serve_forever, daemon=True)
                worker.start()
                try:
                    with running_node(arg_c, "-persistpeers", f"-peerport={bad_port}", f"-peerport={good_port}"):
                        wait_for(lambda: info(arg_c)["bestblockhash"] == THIRD_ID,
                                 "multi-peer automatic incremental sync")

                        def by_port():
                            return {entry["port"]: entry for entry in peers(arg_c)["peers"]}

                        wait_for(lambda: by_port()[good_port]["sync_successes"] >= 2,
                                 "already-current incremental poll")
                        status = peers(arg_c)
                        entries = {entry["port"]: entry for entry in status["peers"]}
                        assert status["protocol"] == 4 and status["sync_port"] is None
                        assert entries[good_port]["handshake_successes"] >= 2
                        assert entries[bad_port]["handshake_successes"] == 0
                        assert status["persistent_peers"] is True
                        assert entries[bad_port]["sync_failures"] > 0
                        assert "identity" in entries[bad_port]["last_error"]
                        assert entries[good_port]["downloaded_blocks"] == 2
                        assert entries[good_port]["downloaded_hex_bytes"] == 2 * (len(sibling) + len(third))
                        assert entries[good_port]["last_downloaded_blocks"] == 0
                        assert entries[good_port]["last_common_ancestor"] == THIRD_ID
                        assert entries[good_port]["block_requests"] == 1
                        assert entries[good_port]["verified_headers"] == 2
                        assert entries[good_port]["last_verified_headers"] == 0
                        assert entries[bad_port]["block_requests"] == 0
                        assert info(arg_c)["chainwork"] == info(arg_b)["chainwork"]
                        call(CLI, arg_c, "addpeer", str(good_port), ok=False)
                        call(CLI, arg_c, "addpeer", "8.8.8.8:17420", ok=False)
                        call(CLI, arg_c, "removepeer", str(bad_port))
                        assert [p["port"] for p in peers(arg_c)["peers"]] == [good_port]
                    # Saved peers are explicitly opt-in and persist across
                    # restarts; counters reset. Removal is durable.
                    with running_node(arg_c):
                        assert peers(arg_c)["peers"] == []
                        assert not peers(arg_c)["persistent_peers"]
                        call(CLI, arg_c, "addpeer", str(good_port), ok=False)
                    with running_node(arg_c, "-persistpeers"):
                        wait_for(lambda: peers(arg_c)["sync_successes"] > 0, "saved peer reload")
                        assert [p["port"] for p in peers(arg_c)["peers"]] == [good_port]
                        call(CLI, arg_c, "removepeer", str(good_port))
                        assert peers(arg_c)["peers"] == []
                        call(CLI, arg_c, "addpeer", str(good_port))
                        assert [p["port"] for p in peers(arg_c)["peers"]] == [good_port]
                    with running_node(arg_c, "-persistpeers"):
                        assert [p["port"] for p in peers(arg_c)["peers"]] == [good_port]
                        call(CLI, arg_c, "removepeer", str(good_port))
                    with running_node(arg_c, "-persistpeers"):
                        assert peers(arg_c)["peers"] == []
                finally:
                    fake.shutdown()
                    worker.join()
        checked = json.loads(call(DAEMON, arg_c, "-check").stdout)
        assert checked["bestblockhash"] == THIRD_ID and not checked["recovered"]
    print("AUSTRABYTE_INCREMENTAL_MULTI_PEER_SYNC=1")
    print("AUSTRABYTE_PERSISTENT_LOCAL_PEERS=1")


def header_rejection_test():
    """A peer must not obtain a body request for invalid or equal work."""
    sibling = child(FIRST, b"\x52\x51", 1657)
    third = child(sibling, b"\x53\x00", 1265)
    second = child(FIRST, b"\x52\x00", 802)

    class Fake(socketserver.BaseRequestHandler):
        def handle(self):
            self.request.settimeout(2)
            data = bytearray()
            while True:
                chunk = self.request.recv(4096)
                if not chunk:
                    break
                data += chunk
                assert len(data) <= 65 * 256 + 256
            fields = bytes(data).decode().split()
            self.server.requests.append(fields[1])
            instance = "ab" * 32
            result = {"protocol": 4, "chain": "austrabyte-dev", "genesis": GENESIS,
                      "instance": instance}
            if fields[1] == "hello":
                assert fields[2] == GENESIS
                result.update(challenge=fields[3], listen_port=self.server.server_address[1],
                              capabilities=["headers-v1", "blocks-v1"], peer_hints=[])
                if self.server.mode == "missing-capability":
                    result["capabilities"] = ["headers-v1"]
                elif self.server.mode == "wrong-challenge":
                    result["challenge"] = "00" * 32
                elif self.server.mode == "malformed-hints":
                    result["capabilities"].append("peer-hints-v1")
                    result["peer_hints"] = ["8.8.8.8:17420"]
                self.request.sendall(json.dumps({"result": result}).encode() + b"\n")
                self.request.shutdown(socket.SHUT_WR)
                return
            result.update(ancestor=FIRST_ID, tip=THIRD_ID)
            assert fields[2] == instance
            if fields[1] == "getheaders":
                result["headers"] = [sibling[:80].hex(), third[:80].hex()]
                if self.server.mode == "bad-difficulty":
                    wrong = bytearray(third[:80])
                    wrong[72] ^= 1
                    result["headers"][1] = wrong.hex()
                    result["tip"] = block_id(wrong)
                elif self.server.mode == "bad-tip":
                    result["tip"] = SECOND_ID
                elif self.server.mode == "changed-instance":
                    result["instance"] = "ac" * 32
                elif self.server.mode == "equal":
                    result["headers"] = [sibling[:80].hex()]
                    result["tip"] = SIBLING_ID
            else:
                assert fields == ["abyte-dev-v4", "getblocks", instance, FIRST_ID, THIRD_ID]
                assert self.server.mode in ("wrong-body-header", "bad-body")
                bad = bytearray(third)
                if self.server.mode == "wrong-body-header":
                    bad[76] ^= 1
                else:
                    bad[-5] ^= 1
                result["blocks"] = [sibling.hex(), bad.hex()]
            self.request.sendall(json.dumps({"result": result}).encode() + b"\n")
            self.request.shutdown(socket.SHUT_WR)

    with tempfile.TemporaryDirectory(prefix="abyte-headers-", dir=None if WINDOWS else "/tmp") as name:
        node = pathlib.Path(name).resolve() / "node"
        private_directory(node)
        arg = "-datadir=" + str(node)
        call(DAEMON, arg, "-init")
        with running_node(arg):
            call(CLI, arg, "submitblock", FIRST.hex())
            call(CLI, arg, "submitblock", second.hex())
        for mode, expected_error, requests in [
            ("missing-capability", "capability", 0),
            ("wrong-challenge", "challenge", 0),
            ("malformed-hints", "hint", 0),
            ("changed-instance", "identity", 0),
            ("bad-difficulty", "difficulty", 0),
            ("bad-tip", "tip", 0),
            ("equal", "", 0),
            ("wrong-body-header", "differs", 1),
            ("bad-body", "rejected", 1),
        ]:
            with socketserver.TCPServer(("127.0.0.1", 0), Fake) as fake:
                fake.mode = mode
                fake.requests = []
                worker = threading.Thread(target=fake.serve_forever, daemon=True)
                worker.start()
                try:
                    with running_node(arg, f"-peerport={fake.server_address[1]}"):
                        deadline = time.monotonic() + 15
                        while time.monotonic() < deadline:
                            status = json.loads(call(CLI, arg, "getpeerinfo").stdout)["peers"][0]
                            if status["sync_failures"] or status["sync_successes"]:
                                break
                            time.sleep(0.1)
                        else:
                            raise AssertionError("header-first attempt did not complete")
                        if expected_error:
                            assert expected_error in status["last_error"], (mode, status)
                            assert status["sync_failures"] > 0
                        else:
                            assert status["sync_successes"] > 0 and not status["last_error"]
                        assert status["downloaded_blocks"] == 0
                        assert bool(status["block_requests"]) == bool(requests)
                        assert call(CLI, arg, "getbestblockhash").stdout.strip() == SECOND_ID
                    assert "hello" in fake.requests
                    assert ("getheaders" in fake.requests) == (mode not in (
                        "missing-capability", "wrong-challenge", "malformed-hints"))
                    assert ("getblocks" in fake.requests) == bool(requests)
                finally:
                    fake.shutdown()
                    worker.join()
        checked = json.loads(call(DAEMON, arg, "-check").stdout)
        assert checked["bestblockhash"] == SECOND_ID and not checked["recovered"]
    print("AUSTRABYTE_HEADER_FIRST_VALIDATION=1")


def discovery_test():
    with tempfile.TemporaryDirectory(prefix="abyte-discovery-", dir=None if WINDOWS else "/tmp") as name:
        root = pathlib.Path(name).resolve()
        args = []
        for label in ("a", "b", "c"):
            node = root / label
            private_directory(node)
            arg = "-datadir=" + str(node)
            call(DAEMON, arg, "-init")
            args.append(arg)
        a, b, c = args

        def peers(arg):
            return json.loads(call(CLI, arg, "getpeerinfo").stdout)

        def wait_for(predicate, description):
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                if predicate():
                    return
                time.sleep(0.1)
            raise AssertionError("Timed out: " + description)

        with running_node(c, "-peerlisten=0"):
            cport = peers(c)["listen_port"]
            with running_node(b, "-peerlisten=0", "-discoverpeers", f"-peerport={cport}"):
                bport = peers(b)["listen_port"]
                wait_for(lambda: peers(b)["sync_successes"] > 0, "B verifies C")
                # Discovery disabled by default, even if the peer advertises.
                with running_node(a, f"-peerport={bport}"):
                    wait_for(lambda: peers(a)["sync_successes"] > 0, "A verifies B")
                    assert not peers(a)["discovery_enabled"]
                    assert peers(a)["discovered_peers"] == []
                # Opt in, but a hint alone must not open a connection to C.
                with running_node(a, "-discoverpeers", "-persistpeers", f"-peerport={bport}"):
                    wait_for(lambda: bool(peers(a)["discovered_peers"]), "A learns C from B")
                    info = peers(a)
                    assert info["discovered_peers"] == [
                        {"port": cport, "learned_from_port": bport, "verified": False}]
                    assert [p["port"] for p in info["peers"]] == [bport]
                    assert "peer-hints-v1" in info["peers"][0]["capabilities"]
                # Hints are volatile. Only B was saved.
                with running_node(a, "-persistpeers"):
                    assert [p["port"] for p in peers(a)["peers"]] == [bport]
                    assert peers(a)["discovered_peers"] == []
                with running_node(a, "-persistpeers", "-discoverpeers"):
                    wait_for(lambda: bool(peers(a)["discovered_peers"]), "rediscover C")
                    call(CLI, a, "addpeer", str(cport))
                    wait_for(lambda: any(p["port"] == cport and p["sync_successes"] > 0
                                         for p in peers(a)["peers"]), "approved C connects")
                    assert peers(a)["discovered_peers"] == []
                with running_node(a, "-persistpeers"):
                    assert [p["port"] for p in peers(a)["peers"]] == [bport, cport]
    print("AUSTRABYTE_PEER_HANDSHAKE_DISCOVERY=1")


def mempool_test():
    # At height one no spendable mature reward exists. Verify real daemon
    # admission refuses invalid, missing-input and immature transactions.
    # Positive signed/dependent admission is covered by the native suite.
    with tempfile.TemporaryDirectory(prefix="abyte-mempool-", dir=None if WINDOWS else "/tmp") as name:
        node = pathlib.Path(name).resolve() / "node"
        private_directory(node)
        arg = "-datadir=" + str(node)
        call(DAEMON, arg, "-init")

        def pool(tip, persistent=True, found=None):
            info = json.loads(call(CLI, arg, "getmempoolinfo").stdout)
            assert info["bestblockhash"] == tip
            assert info["size"] == info["bytes"] == info["total_fee_atoms"] == 0
            assert not info["relay_enabled"] and info["persistent"] == persistent
            assert info["startup_restore"]["restored"] == 0
            assert info["startup_restore"]["confirmed"] == 0
            assert info["startup_restore"]["rejected"] == 0
            if found is not None:
                assert info["startup_restore"]["snapshot_found"] == found
            assert json.loads(call(CLI, arg, "getrawmempool").stdout) == []
            return info

        def spend(txid):
            # Version 2 normal tx, one input/output, no unlocking script
            # required for the pinned public OP_TRUE reward fixture.
            return (struct.pack("<I", 2) + b"\x01" + txid + struct.pack("<I", 0) +
                    b"\x00" + b"\xff" * 4 + b"\x01" + struct.pack("<Q", 100) +
                    b"\x01\x51" + struct.pack("<I", 0))

        with running_node(arg):
            pool(GENESIS, found=False)
            call(CLI, arg, "sendrawtransaction", "invalid", ok=False)
            call(CLI, arg, "sendrawtransaction", FIRST[81:].hex(), ok=False)
            missing = spend(b"\xaa" * 32)
            result = call(CLI, arg, "sendrawtransaction", missing.hex(), ok=False)
            assert "missingorspent" in result.stderr, result.stderr
            call(CLI, arg, "submitblock", FIRST.hex())
            pool(FIRST_ID)
            immature = spend(hash256(FIRST[81:]))
            result = call(CLI, arg, "sendrawtransaction", immature.hex(), ok=False)
            assert "premature-spend-of-coinbase" in result.stderr, result.stderr
            call(CLI, arg, "sendrawtransaction", (immature + b"\x00").hex(), ok=False)
            pool(FIRST_ID)
            assert call(CLI, arg, "getbestblockhash").stdout.strip() == FIRST_ID
        with running_node(arg):
            assert not pool(FIRST_ID, found=True)["startup_restore"]["stale_tip"]
        # An explicit opt-out does not overwrite the saved snapshot.
        with running_node(arg, "-nopersistmempool"):
            pool(FIRST_ID, persistent=False, found=False)
            second = child(FIRST, b"\x52\x00", 802)
            call(CLI, arg, "submitblock", second.hex())
            pool(SECOND_ID, persistent=False, found=False)
        with running_node(arg):
            assert pool(SECOND_ID, found=True)["startup_restore"]["stale_tip"]
        with running_node(arg):
            assert not pool(SECOND_ID, found=True)["startup_restore"]["stale_tip"]
        # Abrupt process termination, with the persisted empty snapshot
        # already acknowledged. Restart must recover the selected tip and
        # clear the stale Unix socket without requiring a graceful stop.
        proc = subprocess.Popen([str(DAEMON), arg], stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, text=True)
        try:
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                if proc.poll() is not None:
                    raise AssertionError(proc.communicate())
                check = subprocess.run([str(CLI), arg, "getmempoolinfo"],
                                       capture_output=True, text=True, timeout=5)
                if check.returncode == 0:
                    assert json.loads(check.stdout)["startup_restore"]["snapshot_found"]
                    break
                time.sleep(0.1)
            else:
                raise AssertionError("Persistent pool restart did not become ready")
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.communicate(timeout=5)
        with running_node(arg):
            assert not pool(SECOND_ID, found=True)["startup_restore"]["stale_tip"]
    print("AUSTRABYTE_LOCAL_MEMPOOL_RPC=1")
    print("AUSTRABYTE_PERSISTENT_MEMPOOL_RUNTIME=1")


def transaction_relay_test():
    """Real local processes and bounded adversarial relay responses."""
    def request(port, message):
        with socket.create_connection(("127.0.0.1", port), timeout=3) as sock:
            sock.sendall(message.encode())
            sock.shutdown(socket.SHUT_WR)
            with sock.makefile("rb") as response:
                return json.loads(response.read())

    def spend(txid):
        return (struct.pack("<I", 2) + b"\x01" + txid + struct.pack("<I", 0) +
                b"\x00" + b"\xff" * 4 + b"\x01" + struct.pack("<Q", 100) +
                b"\x01\x51" + struct.pack("<I", 0)).hex()

    missing = spend(b"\xaa" * 32)
    immature = spend(hash256(FIRST[81:]))

    class FakeRelay(socketserver.BaseRequestHandler):
        def handle(self):
            self.request.settimeout(2)
            data = bytearray()
            while True:
                chunk = self.request.recv(4096)
                if not chunk:
                    break
                data += chunk
                assert len(data) <= 65 * 256 + 256
            fields = bytes(data).decode().split()
            assert fields[0] == "abyte-dev-v4"
            self.server.requests.append(fields[1])
            instance = "ab" * 32
            result = {"protocol": 4, "chain": "austrabyte-dev", "genesis": GENESIS,
                      "instance": instance}
            if fields[1] == "hello":
                assert fields[2] == GENESIS
                result.update(challenge=fields[3], listen_port=self.server.server_address[1],
                              capabilities=["headers-v1", "blocks-v1", "tx-pull-v1"],
                              peer_hints=[])
                if self.server.mode == "no-capability":
                    result["capabilities"].remove("tx-pull-v1")
            elif fields[1] == "getheaders":
                assert fields[2:] == [instance, FIRST_ID, GENESIS]
                tip = GENESIS if self.server.mode == "behind" else FIRST_ID
                result.update(ancestor=tip, tip=tip, headers=[])
            else:
                assert fields == ["abyte-dev-v4", "gettransactions", instance, FIRST_ID]
                result.update(ancestor=FIRST_ID, tip=FIRST_ID,
                              transactions=[missing, immature])
                if self.server.mode == "wrong-tip":
                    result.update(ancestor=GENESIS, tip=GENESIS)
                elif self.server.mode == "wrong-instance":
                    result["instance"] = "ac" * 32
                elif self.server.mode == "malformed":
                    result["transactions"].append("not-hex")
                elif self.server.mode == "duplicate":
                    result["transactions"].append(missing)
                elif self.server.mode == "oversized":
                    result["transactions"] = ["00" * (16 * 1024 + 1)]
                elif self.server.mode == "too-many":
                    result["transactions"] = [missing] * 65
            self.request.sendall(json.dumps({"result": result}).encode() + b"\n")
            self.request.shutdown(socket.SHUT_WR)

    with tempfile.TemporaryDirectory(prefix="abyte-relay-", dir=None if WINDOWS else "/tmp") as name:
        root = pathlib.Path(name).resolve()
        args = []
        for label in ("a", "b"):
            node = root / label
            private_directory(node)
            arg = "-datadir=" + str(node)
            call(DAEMON, arg, "-init")
            with running_node(arg):
                call(CLI, arg, "submitblock", FIRST.hex())
            args.append(arg)
        a, b = args
        call(DAEMON, a, "-check", "-relaytx", ok=False)

        def peers(arg):
            return json.loads(call(CLI, arg, "getpeerinfo").stdout)

        def wait_for(arg, predicate, message):
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                status = peers(arg)["peers"][0]
                if predicate(status):
                    return status
                time.sleep(0.1)
            raise AssertionError("Timed out: " + message)

        def empty(arg):
            pool = json.loads(call(CLI, arg, "getmempoolinfo").stdout)
            assert pool["size"] == 0 and pool["bestblockhash"] == FIRST_ID
            assert json.loads(call(CLI, arg, "getrawmempool").stdout) == []
            assert call(CLI, arg, "getbestblockhash").stdout.strip() == FIRST_ID

        # Genuine process to process capability negotiation and empty pull.
        with running_node(b, "-peerlisten=0", "-relaytx"):
            port = peers(b)["listen_port"]
            hello = request(port, f"abyte-dev-v4 hello {GENESIS} {'cd' * 32}\n")["result"]
            instance = hello["instance"]
            assert "tx-pull-v1" in hello["capabilities"]
            reply = request(port, f"abyte-dev-v4 gettransactions {instance} {FIRST_ID}\n")["result"]
            assert reply["transactions"] == [] and reply["tip"] == FIRST_ID
            assert "error" in request(port, f"abyte-dev-v4 gettransactions {instance} {GENESIS}\n")
            assert "error" in request(port, f"abyte-dev-v4 gettransactions {'00' * 32} {FIRST_ID}\n")
            assert "error" in request(port, f"sendrawtransaction {missing}\n")
            with running_node(a, f"-peerport={port}"):
                status = wait_for(a, lambda p: p["sync_successes"] > 0, "disabled relay sync")
                assert status["relay_polls"] == 0
                assert not peers(a)["relay_enabled"]
                empty(a)
            with running_node(a, "-relaytx", f"-peerport={port}"):
                status = wait_for(a, lambda p: p["relay_polls"] > 0, "empty relay")
                assert status["relay_failures"] == 0 and status["relay_received"] == 0
                assert peers(a)["relay_enabled"]
                empty(a)

        with running_node(b, "-peerlisten=0"):
            port = peers(b)["listen_port"]
            hello = request(port, f"abyte-dev-v4 hello {GENESIS} {'cd' * 32}\n")["result"]
            assert "tx-pull-v1" not in hello["capabilities"]
            assert "error" in request(port, f"abyte-dev-v4 gettransactions {hello['instance']} {FIRST_ID}\n")
            with running_node(a, "-relaytx", f"-peerport={port}"):
                status = wait_for(a, lambda p: p["sync_successes"] > 0, "peer without relay")
                assert status["relay_polls"] == 0
                empty(a)

        for mode in ("invalid-spends", "wrong-tip", "wrong-instance", "malformed",
                     "duplicate", "oversized", "too-many", "no-capability", "behind"):
            with socketserver.TCPServer(("127.0.0.1", 0), FakeRelay) as fake:
                fake.mode = mode
                fake.requests = []
                worker = threading.Thread(target=fake.serve_forever, daemon=True)
                worker.start()
                try:
                    with running_node(a, "-relaytx", f"-peerport={fake.server_address[1]}"):
                        status = wait_for(a, lambda p: p["sync_successes"] > 0, mode)
                        assert status["sync_failures"] == 0, (mode, status)
                        assert status["relay_accepted"] == 0
                        if mode in ("no-capability", "behind"):
                            assert status["relay_polls"] == 0
                        elif mode == "invalid-spends":
                            assert status["relay_polls"] >= 1 and status["relay_failures"] == 0
                            assert status["relay_received"] >= 2 and status["relay_rejected"] >= 2
                        else:
                            assert status["relay_failures"] > 0 and status["relay_last_error"], (mode, status)
                            assert status["relay_received"] == status["relay_rejected"] == 0
                        empty(a)
                    assert ("gettransactions" in fake.requests) == (mode not in ("no-capability", "behind"))
                finally:
                    fake.shutdown()
                    worker.join()
        checked = json.loads(call(DAEMON, a, "-check").stdout)
        assert checked["bestblockhash"] == FIRST_ID and not checked["recovered"]
    print("AUSTRABYTE_LOOPBACK_TRANSACTION_RELAY=1")


def wallet_test():
    # Public disposable test passphrase only; never include it in argv.
    password = "disposable development test passphrase\n"
    wrong = "different disposable test passphrase\n"
    alphabet = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz"

    def address_check(address):
        value = 0
        for char in address:
            value = value * 58 + alphabet.index(char)
        raw = value.to_bytes((value.bit_length() + 7) // 8, "big")
        assert len(raw) == 25 and raw[0] == 23
        assert raw[-4:] == hashlib.sha256(hashlib.sha256(raw[:21]).digest()).digest()[:4]

    with tempfile.TemporaryDirectory(prefix="abyte-wallet-", dir=None if WINDOWS else "/tmp") as name:
        root = pathlib.Path(name).resolve()
        node = root / "node"
        fresh = root / "fresh"
        backups = root / "backups"
        for directory in (node, fresh, backups):
            private_directory(directory)
        arg = "-datadir=" + str(node)
        restore_arg = "-datadir=" + str(fresh)
        primary = node / "abyte-wallet-v1.dat"
        backup = backups / "encrypted.dat"

        def command(option, secret=password, ok=True, target=arg):
            response = call(DAEMON, target, option, ok=ok, input_text=secret)
            assert password.strip() not in response.stdout + response.stderr
            return json.loads(response.stdout) if ok else response

        command("-walletcreate", password * 2, ok=False)
        call(DAEMON, arg, "-init")
        call(DAEMON, restore_arg, "-init")
        command("-walletcreate", "short\nshort\n", ok=False)
        command("-walletcreate", password + wrong, ok=False)
        assert not primary.exists()
        created = command("-walletcreate", password * 2)
        assert created["operation"] == "created"
        assert created["development_only"] and created["encrypted"]
        assert created["cipher"] == "AES-256-GCM" and created["kdf_rounds"] == 600000
        assert not created["spending_enabled"] and created["key_count"] == 1
        first = created["latest_address"]
        address_check(first)
        assert_private_file(primary)
        old = primary.read_bytes()
        assert old.startswith(b"ABYTEDEVWALLET1")
        command("-walletcreate", password * 2, ok=False)
        command("-walletnewaddress", wrong, ok=False)
        assert primary.read_bytes() == old
        assert command("-walletinfo")["addresses"] == [first]
        added = command("-walletnewaddress")
        second = added["latest_address"]
        address_check(second)
        assert first != second and added["addresses"] == [first, second]
        current = primary.read_bytes()
        assert current != old
        assert command("-walletinfo")["addresses"] == [first, second]

        # Primary and backup are encrypted identically; backup cannot
        # overwrite an existing file, even on a repeated request.
        assert command(f"-walletbackup={backup}")["operation"] == "backup_created"
        assert backup.read_bytes() == current
        assert_private_file(backup)
        command(f"-walletbackup={backup}", ok=False)
        assert backup.read_bytes() == current
        verified = command(f"-walletverifybackup={backup}")
        assert verified["operation"] == "backup_verified"
        assert verified["addresses"] == [first, second]
        command(f"-walletverifybackup={backup}", wrong, ok=False)
        tampered = backups / "tampered.dat"
        damaged = bytearray(current)
        damaged[-1] ^= 1
        tampered.write_bytes(damaged)
        private_permissions(tampered)
        command(f"-walletverifybackup={tampered}", ok=False)
        command(f"-walletrestore={tampered}", ok=False, target=restore_arg)
        assert not (fresh / primary.name).exists()
        linked = backups / "linked.dat"
        linked.symlink_to(backup)
        command(f"-walletverifybackup={linked}", ok=False)
        command(f"-walletbackup={linked}", ok=False)
        private_permissions(backup, broad=True)
        command(f"-walletverifybackup={backup}", ok=False)
        private_permissions(backup)
        command(f"-walletrestore={backup}", ok=False)
        restored = command(f"-walletrestore={backup}", target=restore_arg)
        assert restored["operation"] == "restored"
        assert restored["addresses"] == [first, second]
        assert (fresh / primary.name).read_bytes() == current
        assert command("-walletinfo", target=restore_arg)["addresses"] == [first, second]
        assert primary.read_bytes() == current
        # Older backups are snapshots, not rolling key backups.
        third = command("-walletnewaddress")["latest_address"]
        address_check(third)
        assert third not in (first, second)
        assert command(f"-walletverifybackup={backup}")["addresses"] == [first, second]
        with running_node(arg):
            command("-walletinfo", ok=False)
            call(CLI, arg, "getwalletinfo", ok=False)
            call(CLI, arg, "getnewaddress", ok=False)
            call(CLI, arg, "sendtoaddress", ok=False)
        assert command("-walletinfo")["addresses"] == [first, second, third]
        assert json.loads(call(DAEMON, arg, "-check").stdout)["bestblockhash"] == GENESIS
        assert not (node / "wallet.dat").exists()
        assert not list(node.glob(".abyte-wallet-*"))
        assert not list(backups.glob(".abyte-wallet-*"))
    print("AUSTRABYTE_OFFLINE_ENCRYPTED_WALLET=1")


def wallet_balance_test():
    password = "disposable balance test passphrase\n"
    wrong = "incorrect balance test passphrase\n"
    fields = {"confirmed_total", "immature_coinbase", "mature_confirmed",
              "registered_collateral", "mature_registered_collateral",
              "reserved_confirmed", "reserved_collateral_overlap",
              "available_confirmed", "pending_incoming", "pending_outgoing",
              "pending_unspent", "pending_net", "projected_total"}

    with tempfile.TemporaryDirectory(prefix="abyte-balance-", dir=None if WINDOWS else "/tmp") as name:
        node = pathlib.Path(name).resolve() / "node"
        private_directory(node)
        arg = "-datadir=" + str(node)
        primary = node / "abyte-wallet-v1.dat"

        def balance(tip, height, found, stale):
            result = json.loads(call(DAEMON, arg, "-walletbalance", input_text=password).stdout)
            assert result["operation"] == "balance" and result["ticker"] == "ABYTE"
            assert result["development_only"] and not result["spending_enabled"]
            assert result["bestblockhash"] == tip and result["blocks"] == height
            assert result["coinbase_maturity"] == 50
            assert result["maturity_evaluated_at_height"] == height + 1
            assert result["balance_source"] == "verified_committed_history_replay"
            assert result["pending_source"] == "revalidated_saved_snapshot_not_live_mempool"
            assert result["snapshot_found"] is found and result["snapshot_stale_tip"] is stale
            assert result["snapshot_transactions_restored"] == 0
            assert result["snapshot_transactions_confirmed"] == 0
            assert result["snapshot_transactions_rejected"] == 0
            assert result["confirmed_outputs"] == result["reserved_outputs"] == result["pending_outputs"] == 0
            assert result["balances_atoms"] == {field: 0 for field in fields}
            assert result["balances_abyte"] == {field: "0.00000000" for field in fields}
            assert password.strip() not in json.dumps(result)
            return result

        call(DAEMON, arg, "-init")
        call(DAEMON, arg, "-walletbalance", ok=False, input_text=password)
        created = json.loads(call(DAEMON, arg, "-walletcreate", input_text=password * 2).stdout)
        original = primary.read_bytes()
        assert balance(GENESIS, 0, False, False)["addresses"] == created["addresses"]
        call(DAEMON, arg, "-walletbalance", ok=False, input_text=wrong)
        assert primary.read_bytes() == original
        # Actual valid fixture blocks pay the public OP_TRUE test reward
        # and development fund, neither of which belongs to this wallet.
        with running_node(arg):
            call(DAEMON, arg, "-walletbalance", ok=False, input_text=password)
            call(CLI, arg, "submitblock", FIRST.hex())
            call(CLI, arg, "getbalance", ok=False)
        balance(FIRST_ID, 1, True, False)
        with running_node(arg, "-nopersistmempool"):
            second = child(FIRST, b"\x52\x00", 802)
            call(CLI, arg, "submitblock", second.hex())
        generations = sorted(p.name for p in node.glob("abyte-coins-*"))
        balance(SECOND_ID, 2, True, True)
        # Balance queries never normalize/write the saved snapshot:
        # a repeated query still sees the old snapshot tip.
        balance(SECOND_ID, 2, True, True)
        assert generations == sorted(p.name for p in node.glob("abyte-coins-*"))
        assert primary.read_bytes() == original
        # Recover from committed blocks in memory even when the selected
        # disk coin directory is absent; don't publish another generation.
        assert generations == ["abyte-coins-0"]
        selected = node / generations[0]
        hidden = node / "saved-coins-test"
        selected.rename(hidden)
        try:
            balance(SECOND_ID, 2, True, True)
            assert not list(node.glob("abyte-coins-*"))
        finally:
            hidden.rename(selected)
        with running_node(arg):
            info = json.loads(call(CLI, arg, "getmempoolinfo").stdout)
            assert info["startup_restore"]["snapshot_found"]
            assert info["startup_restore"]["stale_tip"]
        balance(SECOND_ID, 2, True, False)
        checked = json.loads(call(DAEMON, arg, "-check").stdout)
        assert checked["bestblockhash"] == SECOND_ID and not checked["recovered"]
        assert primary.read_bytes() == original
    print("AUSTRABYTE_OFFLINE_WALLET_BALANCE=1")


def wallet_signing_test():
    password = "disposable signing test passphrase\n"
    wrong = "incorrect signing test passphrase\n"

    with tempfile.TemporaryDirectory(prefix="abyte-sign-", dir=None if WINDOWS else "/tmp") as name:
        node = pathlib.Path(name).resolve() / "node"
        private_directory(node)
        arg = "-datadir=" + str(node)
        call(DAEMON, arg, "-init")
        created = json.loads(call(DAEMON, arg, "-walletcreate", input_text=password * 2).stdout)
        address = created["latest_address"]
        primary = node / "abyte-wallet-v1.dat"
        original = primary.read_bytes()

        def reject(option, error, secret=password):
            result = call(DAEMON, arg, option, ok=False, input_text=secret)
            assert error in result.stderr, result.stderr
            assert not result.stdout.strip()
            assert password.strip() not in result.stderr

        for invalid in ("", "0", "1.000000001", "-1", "1e3", "8400000001"):
            reject(f"-walletsign={address},{invalid}", "Invalid development recipient or amount")
        reject("-walletsign=invalid,1", "Invalid development recipient or amount")
        reject(f"-walletsign={address},1,2", "Use -walletsign=ADDRESS,AMOUNT")
        reject(f"-walletsign={address},1", "Wallet authentication failed", wrong)
        reject(f"-walletsign={address},1", "Insufficient available confirmed funds")
        with running_node(arg):
            reject(f"-walletsign={address},1", "already in use")
            call(CLI, arg, "sendtoaddress", ok=False)
            call(CLI, arg, "submitblock", FIRST.hex())
            assert json.loads(call(CLI, arg, "getmempoolinfo").stdout)["size"] == 0
        reject(f"-walletsign={address},1", "Insufficient available confirmed funds")
        result = json.loads(call(DAEMON, arg, "-walletbalance", input_text=password).stdout)
        assert result["bestblockhash"] == FIRST_ID
        assert result["snapshot_found"] and not result["snapshot_stale_tip"]
        assert result["snapshot_transactions_restored"] == 0
        assert result["balances_atoms"]["available_confirmed"] == 0
        assert primary.read_bytes() == original
        assert sorted(p.name for p in node.glob("abyte-coins-*")) == ["abyte-coins-0"]
        with running_node(arg):
            assert json.loads(call(CLI, arg, "getmempoolinfo").stdout)["size"] == 0
    print("AUSTRABYTE_OFFLINE_WALLET_SIGNING_RUNTIME=1")


def wallet_readonly_rpc_test():
    password = "disposable read only rpc passphrase\n"
    wrong = "incorrect read only rpc passphrase\n"

    with tempfile.TemporaryDirectory(prefix="abyte-wrpc-", dir=None if WINDOWS else "/tmp") as name:
        root = pathlib.Path(name).resolve()
        node, peer = root / "node", root / "peer"
        for directory in (node, peer):
            private_directory(directory)
            call(DAEMON, "-datadir=" + str(directory), "-init")
        arg, peer_arg = "-datadir=" + str(node), "-datadir=" + str(peer)
        primary = node / "abyte-wallet-v1.dat"
        call(DAEMON, arg, "-walletreadonly", ok=False, input_text=password)
        assert control_absent(node)
        created = json.loads(call(DAEMON, arg, "-walletcreate", input_text=password * 2).stdout)
        added = json.loads(call(DAEMON, arg, "-walletnewaddress", input_text=password).stdout)
        addresses = [created["latest_address"], added["latest_address"]]
        original = primary.read_bytes()

        for args in (("-walletreadonly", "-check"), ("-walletreadonly", "-walletreadonly"),
                     ("-walletreadonly", "-walletinfo")):
            call(DAEMON, arg, *args, ok=False, input_text=password)
        failed = call(DAEMON, arg, "-walletreadonly", "-peerlisten=0", ok=False, input_text=wrong)
        assert "Wallet authentication failed" in failed.stderr
        assert password.strip() not in failed.stderr
        assert control_absent(node)
        assert primary.read_bytes() == original

        def rpc(command, *extra, ok=True):
            reply = call(CLI, arg, command, *extra, ok=ok)
            if not ok:
                assert not reply.stdout.strip()
                return reply
            assert password.strip() not in reply.stdout + reply.stderr
            return strict_json(reply.stdout)

        def check(height, tip, persistent):
            info = rpc("getwalletinfo")
            assert info == rpc("getbalance")
            assert info["application"] == "AustraByte Development"
            assert info["chain"] == "austrabyte-dev" and info["ticker"] == "ABYTE"
            assert info["operation"] == "watch_only"
            assert info["development_only"] and info["encrypted"] and info["watch_only"]
            assert not info["spending_enabled"] and not info["private_keys_loaded"]
            assert info["wallet_rpc_transport"] == ("same_user_named_pipe" if WINDOWS else "same_user_unix_socket")
            assert info["key_count"] == 2 and info["addresses"] == addresses
            assert info["latest_address"] == addresses[-1]
            assert info["blocks"] == height and info["bestblockhash"] == tip
            assert info["coinbase_maturity"] == 50
            assert info["maturity_evaluated_at_height"] == height + 1
            assert info["balance_source"] == "validated_active_chainstate"
            assert info["pending_source"] == "live_validated_local_mempool"
            assert info["mempool_persistent"] is persistent
            assert info["mempool_transactions"] == 0
            assert info["balances_atoms"]["confirmed_total"] == 0
            assert all(value == 0 for value in info["balances_atoms"].values())
            assert all(value == "0.00000000" for value in info["balances_abyte"].values())
            assert "snapshot_found" not in info
            chain = rpc("getblockchaininfo")
            assert chain["wallet_enabled"] and chain["wallet_readonly_enabled"]
            assert not chain["wallet_spending_enabled"] and not chain["networkactive"]
            dashboard = rpc("getdashboardinfo")
            assert dashboard["wallet"] == info
            assert dashboard["chain"] == chain
            assert dashboard["mempool"]["bestblockhash"] == tip
            assert dashboard["mempool"]["size"] == len(dashboard["pending"]) == 0
            assert dashboard["peers"]["loopback_only"] is True
            return info

        with running_node(arg):
            assert not rpc("getblockchaininfo")["wallet_readonly_enabled"]
            for command in ("getwalletinfo", "getbalance"):
                assert "-walletreadonly" in rpc(command, ok=False).stderr

        with running_node(arg, "-walletreadonly", "-peerlisten=0", input_text=password), running_node(peer_arg):
            check(0, GENESIS, True)
            for command in ("getnewaddress", "sendtoaddress", "dumpprivkey", "walletpassphrase",
                            "walletlock", "walletsign", "backupwallet"):
                rpc(command, ok=False)
            rpc("getbalance", "extra", ok=False)
            call(DAEMON, arg, "-walletinfo", ok=False, input_text=password)
            # The loopback TCP export protocol is not the wallet RPC.
            port = rpc("getpeerinfo")["listen_port"]
            for command in ("getwalletinfo", "getbalance", "getdashboardinfo"):
                with socket.create_connection(("127.0.0.1", port), timeout=5) as sock:
                    sock.sendall((command + "\n").encode())
                    sock.shutdown(socket.SHUT_WR)
                    with sock.makefile("rb") as stream:
                        raw = stream.read()
                response = json.loads(raw)
                assert "error" in response and "result" not in response
                assert all(address.encode() not in raw for address in addresses)
            rpc("submitblock", FIRST.hex())
            check(1, FIRST_ID, True)
            rpc("submitblock", child(FIRST, b"\x52\x00", 802).hex())
            check(2, SECOND_ID, True)
            for block in (FIRST, child(FIRST, b"\x52\x51", 1657)):
                call(CLI, peer_arg, "submitblock", block.hex())
            sibling = child(FIRST, b"\x52\x51", 1657)
            call(CLI, peer_arg, "submitblock", child(sibling, b"\x53\x00", 1265).hex())
            # Real stronger-branch switch must refresh the next query;
            # the cached wallet holds scripts, never stale balances.
            switched = rpc("syncfrom", str(peer))
            assert switched["switched"] and switched["bestblockhash"] == THIRD_ID
            check(3, THIRD_ID, True)

        with running_node(arg, "-walletreadonly", "-nopersistmempool", input_text=password):
            check(3, THIRD_ID, False)
        # Opt-in is not persisted, and the encrypted file is untouched.
        with running_node(arg):
            assert not rpc("getblockchaininfo")["wallet_readonly_enabled"]
            rpc("getbalance", ok=False)
        offline = json.loads(call(DAEMON, arg, "-walletbalance", input_text=password).stdout)
        assert offline["bestblockhash"] == THIRD_ID and offline["addresses"] == addresses
        assert all(value == 0 for value in offline["balances_atoms"].values())
        assert primary.read_bytes() == original
        assert not (node / "wallet.dat").exists()
        assert not list(node.glob(".abyte-wallet-*"))
    print("AUSTRABYTE_READONLY_WALLET_RPC=1")


if __name__ == "__main__":
    main()

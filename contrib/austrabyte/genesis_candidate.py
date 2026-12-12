#!/usr/bin/env python3
"""Independently serialize the provisional Austrabyte genesis, NOT mine GhostRider."""
import argparse
import hashlib
import json
import struct

MESSAGE = "12/Dec/2026 Austrabyte development genesis - zero premine"
TIME = 1796994000
BITS = 0x20001FFF
VERSION = 4
VERIFIED_NONCE = 4365
VERIFIED_ID = "d267b92f7d61790d89b75aae8b209ae26d24c249aa3f75cc0beda2c6567862e7"
MERKLE = "a981a0b52e5e5e500df46c873cbeb7b23c1bc57d2dc8b06a585e802bd09d0349"
UNMINED_ID = "04a02d031aed374b3075dbd8cbbd9ce1f9a62dc94ba87d81ab881ff2ba98bad5"


def hash256(data):
    return hashlib.sha256(hashlib.sha256(data).digest()).digest()


def short_push(data):
    if len(data) > 75:
        raise ValueError("only direct pushes of up to 75 bytes are supported")
    return bytes([len(data)]) + data


def construct(message, output, reward, timestamp, nonce, bits=BITS):
    if not 0 <= nonce <= 0xFFFFFFFF:
        raise ValueError("nonce must be an unsigned 32-bit integer")
    script = short_push(bytes.fromhex("ffff001d")) + short_push(b"\x04")
    script += short_push(message.encode("ascii"))
    # One normal v1 coinbase, null previous outpoint, final sequence, one output.
    tx = struct.pack("<I", 1) + b"\x01" + bytes(32) + struct.pack("<I", 0xFFFFFFFF)
    tx += short_push(script) + struct.pack("<I", 0xFFFFFFFF) + b"\x01"
    tx += struct.pack("<q", reward) + short_push(output) + struct.pack("<I", 0)
    merkle = hash256(tx)
    header = struct.pack("<i", VERSION) + bytes(32) + merkle
    header += struct.pack("<III", timestamp, bits, nonce)
    target = (bits & 0x007FFFFF) << (8 * ((bits >> 24) - 3))
    return {
        "status": "structural candidate; GhostRider proof of work not verified",
        "timestamp": timestamp,
        "message": message,
        "version": VERSION,
        "bits": f"0x{bits:08x}",
        "nonce": nonce,
        "reward_atomic": reward,
        "coinbase_hex": tx.hex(),
        "merkle_root": merkle[::-1].hex(),
        "header_hex": header.hex(),
        "block_id": hash256(header)[::-1].hex(),
        "serialized_block_hex": (header + b"\x01" + tx).hex(),
        "target": f"{target:064x}",
        "ghostrider_pow_hash": None,
    }


def self_test():
    # Independent positive control against the inherited Yerbas constants.
    original_pubkey = bytes.fromhex(
        "04678afdb0fe5548271967f1a67130b7105cd6a828e03909a67962e0ea1f61deb"
        "649f6bc3f4cef38c4f35504e51ec112de5c384df7ba0b8d578a4c702b6bf11d5f"
    )
    old = construct("09/May/2022 Yerbas. The 'Good Shit' coin!",
                    short_push(original_pubkey) + b"\xac", 5000 * 100000000,
                    1652138420, 3397)
    assert old["merkle_root"] == "bfe15871764bf35d6391308fc2dab8846f177ba563d256b1764271987ec99bc0"
    assert old["block_id"] == "eff0bbe5c1bbe1ef8da54822a18f528d6dc58232990bdb86e0a77ab2814ed12c"
    new = construct(MESSAGE, b"\x6a", 0, TIME, 0)
    assert new["merkle_root"] == MERKLE
    assert new["block_id"] == UNMINED_ID
    assert construct(MESSAGE, b"\x6a", 0, TIME, VERIFIED_NONCE)["block_id"] == VERIFIED_ID
    assert len(bytes.fromhex(new["header_hex"])) == 80
    assert new["reward_atomic"] == 0
    assert construct(MESSAGE, b"\x6a", 0, TIME, 1)["merkle_root"] == MERKLE
    assert construct(MESSAGE, b"\x6a", 0, TIME, 1)["block_id"] != UNMINED_ID
    for invalid in (-1, 1 << 32):
        try:
            construct(MESSAGE, b"\x6a", 0, TIME, invalid)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid nonce accepted")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nonce", type=int, default=VERIFIED_NONCE)
    args = parser.parse_args()
    self_test()
    print(json.dumps(construct(MESSAGE, b"\x6a", 0, TIME, args.nonce), indent=2))


if __name__ == "__main__":
    main()

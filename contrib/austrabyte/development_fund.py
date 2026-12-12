#!/usr/bin/env python3
"""Construct a proposed ABYTE development-only 2-of-3 fund from PUBLIC keys.

No private keys are generated, accepted, stored or requested. Output is not
an approved mainnet destination or an active consensus configuration.
"""
import argparse
import hashlib
import json
import re

FIELD = 2**256 - 2**32 - 977
DEVELOPMENT_P2SH_VERSION = 55
ALPHABET = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz"
# Public keys for the widely known test scalars 1, 2 and 3; reject them in CLI.
TEST_KEYS = (
    "0279be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798",
    "02c6047f9441ed7d6d3045406e95c07cd85c778e4b8cef3ca7abac09b95c709ee5",
    "02f9308a019258c31049344f85f89d5229b531c845836f99b08601f113bce036f9",
)


def public_key(text):
    if not re.fullmatch(r"(?:02|03)[0-9a-fA-F]{64}", text):
        raise ValueError("expected a 33-byte compressed secp256k1 PUBLIC key in hex")
    key = bytes.fromhex(text)
    x = int.from_bytes(key[1:], "big")
    if x >= FIELD:
        raise ValueError("public key x coordinate outside secp256k1 field")
    rhs = (pow(x, 3, FIELD) + 7) % FIELD
    y = pow(rhs, (FIELD + 1) // 4, FIELD)
    if pow(y, 2, FIELD) != rhs:
        raise ValueError("public key is not on secp256k1")
    if y == 0 and key[0] == 3:
        raise ValueError("invalid public key parity")
    return key


def hash160(data):
    return hashlib.new("ripemd160", hashlib.sha256(data).digest()).digest()


def base58check(payload):
    raw = payload + hashlib.sha256(hashlib.sha256(payload).digest()).digest()[:4]
    n = int.from_bytes(raw, "big")
    digits = ""
    while n:
        n, remainder = divmod(n, 58)
        digits = ALPHABET[remainder] + digits
    return "1" * (len(raw) - len(raw.lstrip(b"\0"))) + digits


def construct(keys, *, allow_test_keys=False):
    if len(keys) != 3:
        raise ValueError("exactly three compressed public keys are required")
    ordered = sorted(public_key(key) for key in keys)
    # Opposite parities of the same x are related keys, not independent keys.
    coordinates = {key[1:] for key in ordered}
    if len(coordinates) != 3:
        raise ValueError("duplicate or negated public keys are not allowed")
    if not allow_test_keys and coordinates.intersection(bytes.fromhex(k)[1:] for k in TEST_KEYS):
        raise ValueError("known insecure fixture public key; use independently generated keys")
    # BIP67-style lexicographic order, OP_2, three direct pushes, OP_3, CHECKMULTISIG.
    redeem = b"\x52" + b"".join(b"\x21" + key for key in ordered) + b"\x53\xae"
    digest = hash160(redeem)
    return {
        "status": "development-only proposal; not activated or approved for deposits",
        "network": "austrabyte-dev",
        "threshold": 2,
        "key_count": 3,
        "public_keys": [key.hex() for key in ordered],
        "redeem_script": redeem.hex(),
        "script_hash160": digest.hex(),
        "script_pub_key": (b"\xa9\x14" + digest + b"\x87").hex(),
        "development_p2sh_address": base58check(bytes([DEVELOPMENT_P2SH_VERSION]) + digest),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("public_keys", nargs=3, metavar="PUBLIC_KEY")
    args = parser.parse_args()
    try:
        result = construct(args.public_keys)
    except (ValueError, TypeError) as exc:
        parser.error(str(exc))
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()

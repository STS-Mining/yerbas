# AustraByte development fund: 2-of-3 multisignature

## Confirmed policy

The user approved a dedicated **2-of-3 multisignature wallet** for the existing 5% development subsidy. At the initial subsidy the allocation is 150 ABYTE per ordinary block, separate from miner transaction fees. Any two of the three independently controlled signing keys can authorize a spend. One compromised or unavailable key alone cannot authorize a spend or prevent the other two signers from spending.

There is no fund address or real key material configured yet. No real private keys have been created by this change. Keep signing keys, recovery phrases, wallet backups and passphrases entirely outside the repository, chat and shared servers. Distinct public keys alone do not establish independent control. The final public fund signers, key custody, spending approval procedure and immutable consensus script must be reviewed and agreed before launch.

## Development-only public-key construction

The proposed implementation uses compressed secp256k1 public keys in lexicographic order, a canonical 2-of-3 redeem script, and P2SH. The existing development P2SH address version is 55; the final public-chain address encoding is not finalized. The output script is independent of that address version. The native helper and the public-key-only Python utility independently implement the same script format.

From the repository root:

```bash
python3 contrib/austrabyte/development_fund.py PUBLIC_KEY_1 PUBLIC_KEY_2 PUBLIC_KEY_3
```

Replace the placeholders with three 66-character hexadecimal compressed PUBLIC keys (starting 02 or 03). The utility returns sorted public keys, the redeem script, HASH160, scriptPubKey and the proposed development-only address. It does not change the blockchain, register a wallet, generate private keys or send any coins. It rejects malformed, non-curve, duplicate and same-x opposite-parity keys, and the three publicly known insecure fixture keys. It cannot guarantee that arbitrary other keys are secret or independently generated.

Generate the actual keys in three separately controlled, compatible offline wallets or signing environments, preferably using distinct devices and recovery backups. Use fresh keys; never reuse existing production coin keys or the public test vectors. Verify each signer can recover its own key. Share only public keys. Each signer should independently reproduce the same script and back up the redeem script, public keys and derivation information along with its own secret recovery material. Prove all three pair combinations can spend on a disposable development network and prove single signatures fail. Do not deposit real coins to any proposed address or test vector.

The native helper `src/consensus/austrabyte_fund.h` derives scripts using the inherited elliptic curve and script primitives. It does not certify custody, forbid every conceivable insecure key, or replace the requirement to pin and authenticate the actual approved fund script. The existing coinbase validator must continue to receive the fund script from trusted consensus parameters, never from the miner or a mutable configuration file.

## Verification performed

- Executed Python construction suite: 7/7 cases passed, covering the known script vector, all six key permutations, malformed and duplicate/negated keys, insecure fixture rejection and Base58Check encoding. Independently reproduced the test redeem-script HASH160 using OpenSSL.
- Executed the **unmodified upstream Yerbas v4.0.1.7** native multisig suite using the official Ubuntu 24 test executable previously used for genesis verification (source commit 08110fb8d0757bac4661fe240485b93f2c7a1646, artifact 15404627164, SHA256 95d969fb9aa12423106f102c91af3785c062b1543277193f6f11d449f2c79b41): 3/3 cases and 123/123 assertions passed. This validates the inherited multisig primitives, not the newly authored branch.
- Added native AustraByte canonical-script and actual P2SH spending regression cases: each of three two-key combinations succeeds; no signature, one signature or a duplicated signature fails. These new cases are **not yet compiled or executed** against the modified branch.

Reproduce the Python tests:

```bash
python3 -m unittest discover -s contrib/austrabyte -p test_development_fund.py -v
```

After a full native build:

```bash
src/test/test_yerbas --run_test=austrabyte_fund_tests
```

## Remaining gates

Actual development public keys and a reviewed fund script still need to be selected; final mainnet keys and address must be distinct from disposable development fixtures. Pin the approved output script in the appropriate network consensus parameters; validate the exact amount and destination through real blocks and test the spending workflow and wallet restoration. Do not launch the chain or configure real fund payments until this work is complete. The current Yerbas runtime and the verified AustraByte genesis remain unchanged.

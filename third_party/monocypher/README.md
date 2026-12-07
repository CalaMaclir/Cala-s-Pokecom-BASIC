# Monocypher 4.0.3

Upstream: https://github.com/LoupVaillant/Monocypher/tree/4.0.3
Manual: https://monocypher.org/manual/ed25519
Known issues: https://monocypher.org/bugs

Files are unmodified upstream src/monocypher.{c,h},
src/optional/monocypher-ed25519.{c,h} and LICENCE.md. CPB uses the CC0-1.0
license option; full dual-license notices are preserved and packaged.
Only crypto_ed25519_check is reachable in production; signing/key generation
and unrelated algorithms are removed by function-section garbage collection.
The known comparison timing issue reveals a public verification result and
has no secret operand in this use. Firmware never handles private keys.
Native ASan/UBSan protocol tests include OpenSSL-generated signed manifests,
RFC 8032 verification and malformed/tampered inputs. ARM stack/memory evidence
includes these C files. This integration is not an independent cryptographic audit.

SHA-256 of vendored upstream files:

- `LICENCE.md`: `a5781770269d2516e52ba4863f790c10a16da4089a1e81823aee19ff1e9026b0`
- `monocypher-ed25519.c`: `ce0d2f8e32ca8f66398ba5b3456cc74327c3eff14e7b950ce7d57be9025cc453`
- `monocypher-ed25519.h`: `3a3035181f991a158d0e1c7567258f0bae8ba0f1f23c5512b4a1db1b3c9730ce`
- `monocypher.c`: `f1f838cdd483bdebe0df0ff5c5ed60535e496f769c6a2f933ac4c0b114207123`
- `monocypher.h`: `fcaf6ed771358bb4f40fba016f6518ae86ec02b1b877d2cc35ad92d3a26fd7b3`

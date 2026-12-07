# HTTPS trust anchors

Public X.509 root certificates bundled from the system Mozilla CA distribution on 2026-10-14. No private keys. These public certificates are data, not new executable dependencies. Mbed TLS uses the Pico SDK 2.3.1 pinned submodule `0bebf8b8c7f07abe3571ded48a11aa907a1ffb20` (Apache-2.0 option).

Review CA updates against the CA owner/Mozilla before changing this allowlist; never download trust anchors from the update feed. Hosts are independently restricted to GitHub asset hosts.

| Subject | DER SHA-256 |
|---|---|
| DigiCert_Global_Root_G2 | `cb3ccbb76031e5e0138f8dd39a23f9de47ffc35e43c1144cea27d46a5ab1cb5f` |
| DigiCert_Global_Root_G3 | `31ad6648f8104138c738f39ea4320133393e3a18cc02296ef97c2ac9ef6731d0` |
| DigiCert_Trusted_Root_G4 | `552f7bdcf1a7af9e6ce672017f4f12abf77240c78e761ac203d1d9d20ac89988` |
| USERTrust_RSA_Certification_Authority | `e793c9b02fd8aa13e21c31228accb08119643b749c898964b1746d46c3d4cbd2` |
| USERTrust_ECC_Certification_Authority | `4ff460d54b9c86dabfbcfc5712e0400d2bed3fbc4d4fbdaa86e06adcd2a9ad7a` |
| ISRG_Root_X1 | `96bcec06264976f37460779acf28c5a7cfe8a3c0aae11a8ffcee05c0bddf08c6` |

Sources: https://www.digicert.com/kb/digicert-root-certificates.htm , https://www.sectigo.com/knowledge-base/detail/Sectigo-Root-Certificates/kA03l000000c5Tu , https://letsencrypt.org/certificates/ .

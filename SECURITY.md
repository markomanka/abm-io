# Security policy

## Reporting a vulnerability

Report vulnerabilities privately: **Security → Report a vulnerability**
(https://github.com/markomanka/abm-io/security/advisories/new). Please do not open public issues for
security problems. You will get an acknowledgement within 7 days.

## Scope

The decoders are the main attack surface. `abmio::Unpack` (exchange messages) and `abmio::DecodeDelta`
(codec frames) must reject any malformed input without reading or writing outside the given buffer. So must
what reads a checkpoint from disk: the decoding half of the LZ4 filter, and the parsers of the manifest and
of the pointer to the newest checkpoint. All four are fuzzed on every pull request that touches code and
nightly, under AddressSanitizer and UBSan.

## Supported versions

While the project is pre-1.0, fixes go to `main`, and a defect in the newest release may also be corrected by
a patch version of it, as 0.5.1 corrected 0.5.0. Older versions receive no fixes.

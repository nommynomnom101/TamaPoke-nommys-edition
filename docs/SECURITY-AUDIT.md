# Source publication checks

The publication starts from a clean extraction. Each archive path and Git blob was checked against the sanitized source commit. The public repository has independent history and a GitHub no-reply commit identity. Its manifest records hashes of the distributed files. [Source baseline](BASELINE.md) · [File checksums](SHA256SUMS.txt)

The source gate checks personal path patterns, common credential formats, private IP addresses, excluded artifacts and PNG metadata. Additional publication checks cover email and MAC literals, credential assignments, workstation identifiers and reachable commit metadata. Tests use synthetic storage. Only three emulator screenshots are included as binary media. A pattern scan cannot establish that an arbitrary input is secret-free.

To run the repository gate in a clone, use `python tools/check_public_candidate.py --allow-remote`. [Reporting security concerns](../SECURITY.md)

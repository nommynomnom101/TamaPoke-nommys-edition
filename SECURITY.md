# Security and privacy

For routine bugs, use a minimal synthetic fixture. Keep real saves, credentials, serial logs with identifiers, device addresses, NVS dumps and SD backups out of public issues and attachments.

For a sensitive vulnerability, use GitHub’s **Security → Report a vulnerability** when the repository offers it. If unavailable, open a public issue requesting a private reporting channel and withhold sensitive details until the maintainer provides one.

Include the affected version, component and impact. USB/serial and radio peers are trust boundaries. CRC and ownership checks protect save consistency. They do not authenticate a hostile peer. [Storage architecture](docs/SAVE-SYSTEM.md)

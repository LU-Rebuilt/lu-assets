# NetDevil Archive Formats

Asset packaging and compression formats:

| Directory | Format | Description |
|-----------|--------|-------------|
| [pk/](pk/) | PK (.pk) | NDPK packed archives with table of contents |
| [sd0/](sd0/) | SD0 | Segmented zlib compression (used inside PK) |
| [pki/](pki/) | PKI (.pki) | Pack index — CRC-to-pack file mapping |
| [manifest/](manifest/) | trunk.txt, hotfix.txt | Patcher manifests: path, size and MD5 of every file; names pack records, also when two paths share a key |
| [vfs/](vfs/) | — | Reads game paths from a packed (via primary.pki, like the client) or unpacked client |

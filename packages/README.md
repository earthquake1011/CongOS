# CongOS packages

`install NAME` reads `catalogue` from this folder and checks `catalogue.sig`, an Ed25519 signature by the key built into `install`. Every download is then checked against a SHA-256 sum. Rebuild with `tools/mkpackages.sh`.

The first line is `serial N`, which only ever grows, so an old catalogue cannot be replayed. After it come blocks separated by blank lines:

| Key | Meaning |
|---|---|
| `name`, `version`, `about` | What `install -l` shows |
| `needs` | Packages to install first |
| `kind tar` | `url` is a .tar.gz unpacked at `/`, `sha256` its checksum |
| `kind claude` | Claude Code, fetched from Anthropic's own server; the checksum comes from the release manifest there |

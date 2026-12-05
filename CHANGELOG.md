# Changelog

## 1.1.1 (2026-12-05)

- **Faster PS5 package reading:** Kraken decoding is about 26 % faster (995 → 1254 MB/s per thread,
  measured from memory), through the updated [far-ps5pkg](https://github.com/danzig666/far-ps5pkg)
  core (`bcd4434`). This speeds up `l`, `t`, `x` and `conv` from a `.pkg`; output is unchanged:
  - every span of a 38 GB package decodes byte-identically to the previous version;
  - AddressSanitizer found nothing on thousands of corrupted spans.
- **Changelog:** this file, also included in the release zip.

## 1.1.0 (2026-12-01)

- **Convert to a PS5 fake package:** `ps5img conv <image or .pkg> <new.pkg>`:
  - unpacks the source into `<new.pkg>.unpacked`, builds it like `c pkg` with your own
    `prospero-pub-cmd.exe`, then deletes the folder;
  - from a package, its metadata goes back into `sce_sys` first;
  - the `c pkg` options apply; names and path lengths are checked before anything is written;
    `-dry` shows the plan.
- **Help screen:** lists `pkg` among `c`'s formats and `.pkg` among `conv`'s targets, with the image
  and package options shown apart.

## 1.0.0 (2026-12-01)

- **First release** as its own repository. Before this, ps5img was the command-line part of
  [far-ps5pkg](https://github.com/danzig666/far-ps5pkg).
- **`l` / `t` / `x`:** list, test and extract `.pkg`, `.ffpfsc`, `.ffpfs`, `.ffpkg` and `.exfat`.
- **`c`:** create `.ffpfsc`, `.ffpfs`, `.ffpkg` and `.exfat` images from a folder.
- **`conv`:** convert a package or image straight into another image format, with the package
  metadata mapped into `sce_sys`.
- **`a` / `d`:** add, replace and delete files in an image.
- **`c pkg`:** build a PS5 fake package from a folder with your own Sony Publishing Tools.
- **Progress line** with percentage, data done, speed and time left; `--version`; a help screen.

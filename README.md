# ps5img: PS5 package and image tool

`ps5img` is a Windows command-line tool for the files PS5 homebrew and backup loaders use: fake packages
(`.pkg`) and the `.ffpfsc`, `.ffpfs`, `.ffpkg` and `.exfat` images. It can:

- **list, test and extract** packages and images, including 100+ GB PS5 packages, which open in seconds;
- **create** images from a game folder;
- **convert** a package or image straight into another image format, without unpacking it first;
- **edit** images in place: add, replace and delete files;
- **build PS5 fake packages** from a game folder or from another package or image, using your own copy of
  Sony's Publishing Tools.

Long jobs show a progress line with the percentage, data done, speed and estimated time left.

```powershell
ps5img l  game.pkg                     # what's inside
ps5img x  game.pkg D:\games\PPSA01234  # unpack
ps5img conv game.pkg game.ffpfsc       # package -> compressed image for ShadowMountPlus
ps5img c  game.ffpfsc PPSA01234-app\   # folder -> image
ps5img conv game.ffpfsc game.pkg       # image -> PS5 fake package (needs Sony's prospero-pub-cmd.exe)
```

The full guide, with every command, option and recipe, is in **[docs/MANUAL.md](docs/MANUAL.md)**.

## Formats

| Format | Extensions | Read | Write |
|---|---|---|---|
| PS5 fake/debug package ("nwonly", NAPS/Kraken compressed; PFSC or plain inner image) | `.pkg` | yes: game files plus the package metadata (`pkg_metadata\`) | yes: `c pkg` from a folder, `conv` from a package or image, built by Sony's Publishing Tools |
| PS4 fake package | `.pkg` | yes: game files plus metadata | no |
| PFS holding one compressed image (MkPFS / ShadowMountPlus) | `.ffpfsc` | yes: shows the files of the inner exFAT, UFS2 or PFS image | yes: zlib (PFSC) compressed, multithreaded |
| plain PFS image | `.ffpfs`, `.pfs` | yes, including per-file PFSC compression | yes: uncompressed |
| UFS2 image (ShadowMountPlus, PS4 `download0`) | `.ffpkg` | yes | yes: newfs-style, 64 KiB blocks |
| exFAT image | `.exfat` | yes | yes: 64 KiB clusters |

The format is read from the file's contents, so the extension doesn't matter when reading.

- **Packages are read in place.** Only the parts of a PS5 package that a read touches are decompressed,
  in parallel for large reads.
- **Fake/debug only.** Retail packages are encrypted with per-console keys, and ps5img doesn't open them.

## Download

Get `ps5img-<version>-x64.zip` from [Releases](../../releases), unpack it, and run `ps5img.exe` from a
terminal. Put its folder on your `PATH` to run it from anywhere. Windows 10/11 x64; nothing to install.

What changed in each version: [CHANGELOG.md](CHANGELOG.md).

## Build from source

Needs Visual Studio 2022 or its Build Tools, with the C++ workload:

```powershell
git clone --recursive https://github.com/danzig666/ps5img
cd ps5img
.\build.cmd            # -> build\ps5img.exe
```

The format code lives in [far-ps5pkg](https://github.com/danzig666/far-ps5pkg), included as the
`external/far-ps5pkg` submodule. That repo is also a Far Manager / 7-Zip plugin that opens the same
formats like archives. Its [docs](https://github.com/danzig666/far-ps5pkg/tree/main/docs) hold the
byte-level format notes and how each format was verified.

## How it was checked

- **Round trips:** every writable format round-trips: create, list, test, extract and compare, then add,
  replace and delete files and compare again.
- **Independent tools:**
  - MkPFS verifies the generated `.exfat`, `.ffpfs` and `.ffpfsc` images;
  - UFS2Tool `fsck_ufs` passes on the generated `.ffpkg` images;
  - images built by those tools read back byte-identical.
- **PS5 packages:** every compressed block of a 38 GB package decodes byte-identically to an independent
  decoder, and a 216 GB package lists and extracts.
- **`conv`:** converting a package gives exactly the package's files, with `sce_sys` laid out as in a dumped
  game's `.ffpfsc`.
- **`c pkg`:** packages built from small test folders pass Publishing Tools' `img_verify` integrity checks.
- **`conv` to `.pkg`:** packages rebuilt from a package or a `.ffpfsc` hold the same game files.

Nothing has been tested on a console. Test a new image or package on a console you can afford to lose
before relying on it.

## Licence

GPL-3.0-or-later (see [LICENSE](LICENSE)).

`c pkg`'s project rules (which files to leave out, the `param.json` and PlayGo handling, SELF repair,
size classes) are adapted from `create-gp5-from-folder.py` of
[tsuramatsu1/fpkg-builder](https://github.com/tsuramatsu1/fpkg-builder), which states no licence.
ps5img contains no Sony keys or code: `c pkg` runs Sony's own tool, which you supply.

Not affiliated with Sony Interactive Entertainment.

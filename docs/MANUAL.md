# ps5img manual

`ps5img` is a command-line tool for PS5 fake packages and backup images. Run it from a terminal
(PowerShell, cmd or Windows Terminal). Running it with no arguments prints a short summary of the commands.

- [Formats](#formats)
- [Commands at a glance](#commands-at-a-glance)
- [l: list](#l-list) · [t: test](#t-test) · [x: extract](#x-extract)
- [c: create an image](#c-create-an-image) · [a / d: add and delete](#a-and-d-add-replace-and-delete)
- [conv: convert](#conv-convert) (also [to a `.pkg`](#converting-to-a-pkg)) · [c pkg: create a PS5 package](#c-pkg-create-a-ps5-fake-package)
- [Progress display](#progress-display) · [Environment variables](#environment-variables) · [Exit codes](#exit-codes)
- [Recipes](#recipes) · [Troubleshooting](#troubleshooting)

## Formats

| Extension | What it is | Read | Write |
|---|---|---|---|
| `.pkg` (PS5) | fake/debug package, "nwonly" layout (NAPS spans, Kraken compressed) | yes | yes, with Sony's Publishing Tools (`c pkg`, `conv`) |
| `.pkg` (PS4) | fake package | yes | no |
| `.ffpfsc` | PFS image holding one PFSC-compressed image: exFAT (default), UFS2 or PFS | yes | yes |
| `.ffpfs`, `.pfs` | plain PFS v2 image | yes | yes |
| `.ffpkg` | UFS2 image | yes | yes |
| `.exfat` | exFAT image | yes | yes |

**How formats are chosen:**
- When **reading**, the format is detected from the file's contents, so a misnamed file still opens.
- When **writing**, the new file's extension picks the format. You can also name it as the first argument
  of `c`.

**What you see inside:**
- **Packages:** you see the game files plus a `pkg_metadata\` folder. It holds the package's metadata
  entries: `param.json`, icons, `pic*`, trophies, PlayGo tables, licence files and the package headers.
- **`.ffpfsc`:** you see the files of the image inside it.

## Commands at a glance

```
ps5img l <image>                                list files
ps5img t <image>                                read every file (integrity test)
ps5img x <image> <outdir> [path...]             extract everything, or only some files/folders
ps5img c [ffpfsc|ffpfs|ffpkg|exfat|pkg] <image> <srcdir> [options]
                                                create an image or a PS5 package from a folder
ps5img a <image> <srcdir> [destdir]             add or replace files in an image
ps5img d <image> <path>...                      delete files or folders from an image
ps5img conv <image or .pkg> <new image or .pkg> [-dry] [options]
                                                convert to .ffpfsc / .ffpfs / .ffpkg / .exfat / .pkg
ps5img --version
```

Options are written `-name=value` or `-name`, after the file arguments. Paths with spaces need quotes.

## l: list

```powershell
ps5img l game.pkg
```

The first lines name the format and describe the file: content ID, outer and inner file system, number of
compressed spans. After that comes one line per entry:

```
-      582510877      582510877  data\prein\video\credits.mp4
D              0              0  data\prein\video
```

- **Columns:** `D` for a folder or `-` for a file, then the size, the packed size and the path.
- **Last line:** the number of files and their total size.

## t: test

```powershell
ps5img t game.ffpfsc
```

Reads and decompresses every file without writing anything, and reports `test: N errors`. Use it to check
an image or package after copying it, or before deleting its source. It shows a
[progress line](#progress-display).

## x: extract

```powershell
ps5img x game.pkg D:\games\PPSA01234
ps5img x game.pkg D:\out sce_sys eboot.bin "data\movies"
```

- **What it extracts:** everything, or only the paths you list after the output folder.
- **How paths match:** a path matches itself and everything below it, ignoring case, with `\` or `/`.
- **Output:** folders are created as needed; file times come from the image.
- **Long paths:** paths over 260 characters work.
- **Result:** it reports `extract: N errors`.
- **From a package:** you get `pkg_metadata\` next to the game files. To get a folder laid out like a dumped
  game, use [`conv`](#conv-convert) into an image instead, or copy the files you need from
  `pkg_metadata\` into `sce_sys\` yourself.

## c: create an image

```powershell
ps5img c PPSA01234.ffpfsc D:\games\PPSA01234
ps5img c ffpkg game.img D:\games\PPSA01234     # format named explicitly
ps5img c PPSA01234.pkg D:\games\PPSA01234      # a PS5 package: see "c pkg" below
```

With a `.pkg` name, or `pkg` as the format, `c` builds a PS5 fake package; that is described in
[c pkg](#c-pkg-create-a-ps5-fake-package), with its own options. Otherwise it builds a new image from a folder, including every file and subfolder. An existing file of that name is
replaced. The image is written to `<image>.tmp` first and renamed when it's complete.

| Option | Formats | Meaning | Default |
|---|---|---|---|
| `-inner=exfat\|ufs2\|pfs` | `.ffpfsc` | the image inside the `.ffpfsc` | `exfat` |
| `-x=0..9` | `.ffpfsc` | zlib compression level | `6` |
| `-store` | `.ffpfsc` | no compression | off |
| `-mt=N` | `.ffpfsc` | compression threads | all CPU cores |
| `-label=X` | `.exfat`, and exFAT inside `.ffpfsc` | volume label | none |
| `-free=MiB` | `.exfat`, `.ffpkg`, and the image inside `.ffpfsc` | spare space added to the file system | exFAT 0, UFS2 64 |
| `-bs=N` | `.ffpkg` | UFS2 block size in bytes | `65536` |

**Naming inside a `.ffpfsc`:** the inner image is named `<TitleID>.exfat` (or `.ffpkg` / `.ffpfs`), with the
title ID taken from `sce_sys\param.json`. Without one it's `image.exfat`.

## a and d: add, replace and delete

```powershell
ps5img a game.ffpfsc D:\patch                 # add or replace from a folder
ps5img a game.ffpfsc D:\movies data\movies    # put the folder's contents under data\movies
ps5img d game.ffpfsc data\old "sce_sys\pic1.png"
```

- **`a`:** copies a folder's files into the image, replacing files with the same path (ignoring case).
  The optional third argument is the folder inside the image to put them in.
- **`d`:** deletes files, or folders with everything in them.
- **How the change is written:** the image is rewritten into `<image>.tmp`, which then replaces the
  original. You need free space for a second copy; if anything fails, the original is left as it was.
- **Packages** are read-only. Convert one first and change the image.

## conv: convert

```powershell
ps5img conv game.pkg PPSA01234.ffpfsc
ps5img conv game.pkg PPSA01234.ffpfsc -inner=ufs2 -x=9
ps5img conv old.ffpfsc new.exfat
ps5img conv game.pkg PPSA01234.ffpfsc -dry      # only show what would be written
```

Copies every file of a package or image into a new image, reading straight from the source. There is no
temporary folder, so you need free space only for the new image. The new image's extension sets the format,
and all [options of `c`](#c-create-an-image) apply. `conv` doesn't overwrite an existing image.
A `.pkg` target works differently: see [Converting to a `.pkg`](#converting-to-a-pkg).

**From a `.pkg`, the metadata goes back into `sce_sys`.** A package keeps much of what a dumped game has in
`sce_sys` as separate metadata entries; `conv` puts them back:

| Package metadata entry | In the new image |
|---|---|
| `param.json`, `icon0.png`/`.dds`, `pic0`–`pic2` `.png`/`.dds`, `snd0.at9`, `nptitle.dat`, `license.dat`, `license.info`, `playgo-chunk.dat`, `playgo-hash-table.dat`, `playgo-ficm.dat`, `playgo-scenario.json`, `trophy2\*`, `uds\*`, … | `sce_sys\` (same names and subfolders) |
| `fih_header.bin`, `cnt_header.bin`, `imagedigs.dat`, `.digests`, `.entry_keys`, `.image_key`, `.general_digests`, `.metas`, `.entry_names` | left out (package-only), listed as `left out:` |

If the game's own `sce_sys` already has a file of the same name, that copy is kept. The result matches the
`sce_sys` of a `.ffpfsc` made from a dumped game.

`-dry` lists every file of the new image with its size, then stops without writing anything. Use it to
check a big conversion first.

### Converting to a `.pkg`

```powershell
ps5img conv PPSA01234.ffpfsc PPSA01234.pkg -pubcmd="C:\tools\prospero-pub-cmd.exe"
ps5img conv old.pkg new.pkg -level=9          # repack a package
```

A package is built by Sony's Publishing Tools, exactly as [c pkg](#c-pkg-create-a-ps5-fake-package) does,
and that tool reads its input from files on disk. So a `.pkg` target can't be streamed:
1. **Unpack:** the source goes into a temporary folder `<out.pkg>.unpacked` beside the package. From a
   `.pkg` source, the metadata goes into `sce_sys` first, as above.
2. **Build:** the folder is built like `c pkg <out.pkg> <out.pkg>.unpacked`.
3. **Clean up:** the folder is deleted afterwards, even when the build fails. `-keep` keeps it, together with
   `c pkg`'s work folder.

**Space and options:**
- You need free space for the whole unpacked game plus the new package.
- The [options of `c pkg`](#c-pkg-create-a-ps5-fake-package) apply: `-pubcmd`, `-passcode`, `-keystone`,
  `-level`, `-chunks`, `-verify`, `-keep`, `-force`. With `-force` an existing package is replaced.

**What Publishing Tools makes new:** it leaves out and regenerates its own files. That's `pfs-version.dat`,
the `playgo-*.dat` tables, `license.*`, the DDS icons and `aboutight.sprx`, all listed as `left out:`.
The game's `param.json`, PNG icons, `playgo-scenario.json`, trophies and `keystone` are kept.
- **The keystone** only works with the passcode it was made for. Fake packages normally use the all-zero
  default.
- **Unknown passcode:** use `-keystone=new` to make a new keystone for your passcode.

**Checked before anything is unpacked:** file names Publishing Tools refuses, and paths that would be
260 characters or longer inside `<out.pkg>.unpacked`. Each offending path is listed. With `-dry`, ps5img
lists the files and says where it would unpack them, without writing anything.

## c pkg: create a PS5 fake package

```powershell
ps5img c pkg PPSA01234.pkg D:\games\PPSA01234 -pubcmd="C:\tools\prospero-pub-cmd.exe" -verify
```

Builds a PS5 fake package ("nwonly" layout) from a game folder. ps5img doesn't sign or encrypt anything
itself:
- it prepares a Publishing Tools project from the folder;
- it runs **Sony's `prospero-pub-cmd.exe`**, which you must supply (fpkg-builder toolchains include it);
- that tool writes the package.

**Where ps5img finds `prospero-pub-cmd.exe`**, in this order:
- `-pubcmd=<exe or its folder>`;
- the `PS5IMG_PUBCMD` environment variable;
- the folder holding `ps5img.exe`;
- `PATH`.

**What goes into the package** (the folder itself is never changed):
- **Game files:** every file goes into PlayGo chunk 0.
- **Left out:** files Publishing Tools makes itself or refuses. That's `pfs-version.dat`, `playgo-*.dat`,
  `imagedigs.dat`, `license.*`, `about\` and `*.dds` in `sce_sys`, plus the `sce_suppl\`, `sce_sc\` and
  `playgo-languages\` folders. Each one is listed as `left out:`.
- **Keystone:** the folder's own 96-byte `sce_sys\keystone` is used. Without one, or with `-keystone=new`,
  a new keystone is made for the passcode.
- **`param.json`:** goes in with `applicationDrmType: "standard"` and a size class (`attributePub`) chosen
  from the folder size.
- **PlayGo:** `sce_sys\playgo-scenario.json` is used when present, otherwise a single default scenario.
  Each language gets a 1 MiB placeholder file under `playgo-languages\`.
- **SELF files:** ones with the old magic or a misaligned `.sceversion` trailer go in as repaired copies.

| Option | Meaning | Default |
|---|---|---|
| `-pubcmd=<path>` | `prospero-pub-cmd.exe`, or the folder holding it | see above |
| `-passcode=X` | 32-character package passcode | 32 zeros |
| `-keystone=keep\|new` | use the folder's keystone, or always make one | `keep` |
| `-level=0..9` | Kraken compression level | Publishing Tools' default (7) |
| `-chunks=N` | PlayGo chunk count, 1..255 | 100 |
| `-verify` | run `img_verify` (format and integrity checks) afterwards | off |
| `-keep` | keep the work folder (`<out.pkg>.work`) | deleted |
| `-force` | replace an existing package | off |

**Notes on `-verify` and side files:**
- `-verify` prints Publishing Tools' result, but ps5img still exits 0. Homebrew and test folders normally
  fail some content checks, such as missing `pic0.png` or an unsigned `eboot.bin`. The *integrity* errors
  are the ones that matter.
- Publishing Tools also writes `<out.pkg>.naps_metric.json` next to the package; you can delete it.

**Limits:**
- **Package types:** application packages only, no patches or add-ons.
- **Icons:** must already be PNG: `icon0`, `pic0` and `pic1` 8-bit RGB; `pic2` 8-bit RGBA.
- **File names:** must be ASCII, with no `< > ; %` and no `..`. ps5img checks this first and lists every
  offending file.
- **Path length:** source paths must be shorter than 260 characters.
- **Non-ASCII folders** on the way to the game folder are fine; ps5img passes their short (8.3) names.
- **Testing:** tested with the 2.79 `prospero-pub-cmd.exe` of the fpkg-builder toolchain.

## Progress display

Long jobs show one progress line on the console. That covers `t`, `x`, `c`, `a`, `d` and `conv`. The line
shows the percentage, the data done and the total, the speed, and the estimated time left:

```
 37.4%  14.62 GB / 39.10 GB  412.3 MB/s  ETA 1:01
```

When the job ends, the line is replaced by a summary such as `39.10 GB in 1:37 (412.6 MB/s)`. The size
counted is the uncompressed data read from the source.

- **When it's hidden:** the line is drawn only when the output goes to a console window, so it stays out
  of logs and pipes.
- **Overriding:** set `PS5IMG_PROGRESS=1` to always draw it, or `PS5IMG_PROGRESS=0` to never draw it.

## Environment variables

| Variable | Effect |
|---|---|
| `PS5IMG_PROGRESS` | `1` always draws the progress line, `0` never does |
| `PS5IMG_PUBCMD` | path to `prospero-pub-cmd.exe` (or its folder) for `c pkg` |
| `PS5IMG_DLL` | path to far-ps5pkg's `ps5pkg.format`: run everything through that plugin DLL's exports instead of the built-in code (for testing the plugin) |

## Exit codes

| Code | Meaning |
|---|---|
| 0 | success (for `t`/`x`: no errors) |
| 1 | an error, including a wrong command or missing argument: the message is printed; for `t`/`x`, at least one file failed |
| 2 | run with no command at all (the summary is printed) |

## Recipes

**Package → `.ffpfsc` for ShadowMountPlus:**
```powershell
ps5img conv EP9000-PPSA21567_00-0000000000000000-A0118-V0118.pkg PPSA21567.ffpfsc
ps5img t PPSA21567.ffpfsc
```

**Dumped game folder → compressed image:**
```powershell
ps5img c PPSA01234.ffpfsc D:\dumps\PPSA01234
```

**UFS2 instead of exFAT inside the `.ffpfsc`:**
```powershell
ps5img conv game.pkg PPSA01234.ffpfsc -inner=ufs2
```

**Read a package's `param.json` without unpacking the game:**
```powershell
ps5img x game.pkg D:\tmp pkg_metadata\param.json
```

**Replace one file in an image** (e.g. a patched executable):
```powershell
ps5img a PPSA01234.ffpfsc D:\fix          # D:\fix\eboot.bin replaces eboot.bin
```

**Check everything is readable after copying to another drive:**
```powershell
ps5img t E:\PPSA01234.ffpfsc
```

## Troubleshooting

- **`not a supported image`:** the file isn't one of the formats above, or it's a retail (encrypted)
  package.
- **`cannot create ...` during `x`:** the output drive is full, or a path is invalid on Windows.
- **Slow on network drives:** packages are read in place, and every read goes over the network. Copy the
  file to a local drive first for big jobs.
- **`c pkg` fails in `img_create`:** the work folder is kept, and the error from Publishing Tools is
  printed above ps5img's message.
- **`conv` to `.pkg` refuses paths:** the source has names Publishing Tools rejects, or the paths get
  too long inside `<out.pkg>.unpacked`; write the package to a shorter folder such as `D:\pkg\`.
- **`c pkg` names or paths refused:** see its limits above; rename the files or move the folder to a
  shorter path.

## More

- **Format details:** byte layouts and how each format was verified are in far-ps5pkg's
  [docs](https://github.com/danzig666/far-ps5pkg/tree/main/docs).
- **Far Manager and 7-Zip:** [far-ps5pkg](https://github.com/danzig666/far-ps5pkg) is a plugin that opens
  the same formats like archives.

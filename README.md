# 3dt: 3DO Disc Tool

## Features

* list OperaFS content
* list lowlevel disc/OperaFS details
* list ROM tags
* identify discs and ROMs
* rename image based on identification
* unpack disc and ROM OperaFS contents
* pack directories into 3DO disc images
* repack existing images and compact free space
* convert raw disc images to .iso
* supports reading CD-ROM Mode 1 images and 2048 byte/sector ISOs
* sign and re-sign 3DO ISO images
* verify 3DO signatures
* encrypt or decrypt 3DO obfuscation payloads (primarily the boot file)


## Build

Local builds require GNU Make and a C++17-compatible C/C++ toolchain:

```bash
make
make NDEBUG=1
make SANITIZE=1
make check-identify
make clean
```

Cross-release builds use an existing `zig` on `PATH` when available.
Otherwise, `make zig-venv` installs the pinned `ziglang==0.16.0` PyPI
package in `.venv`; virtual-environment activation is not required. The
fallback requires Python 3 with `venv` support and access to PyPI.
Podman is no longer required.

```bash
make zig-venv
make release
```

`make release` cleans `build/` and produces:

* `build/3dt_x86_64-linux-musl`
* `build/3dt_aarch64-linux-musl`
* `build/3dt_x86_64-windows-gnu.exe`
* `build/3dt_aarch64-macos`

Override `PYTHON`, `ZIG_VENV`, or `ZIG` on the Make command line to use a
different Python interpreter, virtual-environment directory, or Zig executable.

### Install release tools into 3do-devkit

```bash
source /path/to/3do-devkit/activate-env
make zig-venv
make install-release
```

`install-release` requires `TDO_DEVKIT_PATH` from the sourced environment.
It runs the full `make release` build, then replaces the devkit's tools with:

* x86-64 Linux: `$TDO_DEVKIT_PATH/bin/tools/linux/3dt`
* x86-64 Windows: `$TDO_DEVKIT_PATH/bin/tools/win/3dt.exe`

The AArch64 Linux and macOS binaries remain in `build/`; the devkit uses the
Linux and Windows tool directories above. `DESTDIR` can stage the installation
without changing the active devkit, for example `make install-release DESTDIR=/tmp/stage`.

### GitHub releases

Commit the version bump and all build inputs, then run:

```sh
tools/release-to-github
```

The script builds all four binaries with `make release`, uses the version in
`src/version.hpp` as the tag (for example, `1.6.0`), pushes that tag, and uploads
a GitHub draft release with generated notes and the four binaries. A missing
local tag is fetched from the remote if it exists there, otherwise created as
an annotated tag. Existing local or remote tags are accepted only if they
point to the source commit; the script never overwrites tags.

Review the draft's notes and assets before publishing. To build, upload, and
immediately publish as the latest release instead:

```sh
tools/release-to-github --publish
```

This requires an authenticated GitHub CLI (`gh auth login`) in addition to the
release-build prerequisites above. `REMOTE` selects the Git remote whose push
URL identifies the GitHub repository (default: `origin`).


## Usage

### --help

```
3dt: 3DO Disc Tool (v1.7.0)


Usage: 3dt [OPTIONS] SUBCOMMANDS

OPTIONS:
  -h,     --help              Print this help message and exit
          --help-all

SUBCOMMANDS:
  version                     print 3dt version
  list                        list disc content
  info                        prints lowlevel info on disc
  identify                    attempt to identify disc image
  unpack                      unpack disc image
  pack                        pack a directory into a 3DO disc image
  repack                      repack a 3DO disc image compacting avatars and empty space
  rename                      rename disc image as identified
  to-iso                      convert a .bin or similar disc image to .iso
  romtags                     print out image romtags
  keys-probe                  diagnose which RSA key signs each disc component
  verify                      verify RSA sigs
  sign                        sign 3DO ISO for retail system use
  sign-file                   sign file with 3DO or APP key
  decrypt-file                decrypt CD-DIPIR boot payload (`src/dipir/cdipir.c`)
  encrypt-file                encrypt CD-DIPIR boot payload (`src/dipir/cdipir.c`)
```

Use `--help` on individual subcommands to get specific subcommand options.


### version

Print the 3dt version.

```
3dt version
```


### list

A `ls` or `dir` style listing of the disc's contents.

```
$ 3dt list ./Escape\ from\ Monster\ Manor\ \(USA\).iso | head
Flags      Size         ID Type Filename
-r-         169 0x3977524c      AppStartup
drf        2048 0x076da54f *dir Attic Level 2
-r-        4219 0x3e9ea1e3      Attic Level 2/FloorPlan
-r-      153048 0x015deb07 loaf Attic Level 2/atticwalls.loaf
-r-      227400 0x2f06c2f1 loaf Attic Level 2/powerups.loaf
drf        2048 0x03afa069 *dir Attic Simple
-r-        4158 0x11bfb126      Attic Simple/FloorPlan
-r-      153048 0x0003d024 loaf Attic Simple/atticwalls.loaf
-r-      226532 0x1e3c48de loaf Attic Simple/powerups.loaf
```

You can choose from a few output formats:

`list` supports `--format=default`, `--format=file-offsets`, and
`--format=block-offsets`. A second positional argument filters output to paths
with that prefix.

```
$ 3dt list --format=block-offsets SHADOW\ -\ War\ of\ Succession\ \(USA\).iso  | head
Flags      Size         ID Type  RecOffset     Avatar Filename
-r-      185064 0x273d2a36 anim 0x00012b0b 0x000024de 30fbl.anim
-r-        1784 0x27fd1ae1 cel  0x00012b0b 0x00002539 3dologo.cel
-r-       66932 0x00902938 FRAM 0x00012b0b 0x0000253a ALVIN.FRAMES
-r-        1100 0x1b218626 AA   0x00012b0b 0x0000255b ALVIN.HEAD.AA
-r-       27566 0x147cc12b MOVE 0x00012b0b 0x0000255c ALVIN.MOVES
-r-       36408 0x148b2e00 out  0x00012b0b 0x0000256a ALVIN.sprites.anim.out
-r-        5984 0x2d1e6785 out  0x00012b0b 0x0000257c ALVIN.sprites.data.out
-r-       82317 0x172bde1c FRAM 0x00012b0b 0x0000257f ANTHONY.FRAMES
-r-        1040 0x09ef093d AA   0x00012b0b 0x000025a8 ANTHONY.HEAD.AA
```


### info

Prints out the disc's "disc label", file count, and total data byte size.
Use `--format=human`, `--format=csv`, or `--format=cheader` to change output.

```
$ 3dt info ./PO\'ed.iso
 - record_type: 0x01
 - volume_sync_bytes: 0x5A
 - volume_structure_version: 0x01
 - volume_flags: 0x00
 - volume_commentary:
 - volume_identifier: CD-ROM
 - volume_unique_identifier: 0x198EEB79
 - volume_block_size: 2048
 - volume_block_count: 204800
 - root_unique_identifier: 0x1F2377CF
 - root_directory_block_count: 2
 - root_directory_block_size: 2048
 - root_directory_last_avatar_index: 6
 - root_directory_avatar_list:
   - 39473
   - 39475
   - 58515
   - 87772
   - 117029
   - 146286
   - 175543
 - file_count: 398
 - total_data_size: 80414372
```

### identify

The internal catalog matches volume identifiers, block count, file count, and
total data size. These metrics are not unique enough to establish every title
or revision. Output distinguishes:

* `verified_matches`: metadata, varying ROMTag fields, normalized image size,
  and content MD5 match a checksum-proven reference.
* `metadata_matches`: legacy catalog metrics match, but content is not verified.
* `partial_matches`: tentative candidates whose catalog metrics or fingerprints
  disagree. Do not treat these as identified titles.

Both `identify` and `info` calculate `total_data_size` from original on-disc
directory-record byte counts, without substituting ROMTag payload sizes.
Extraction still uses ROMTag-adjusted payload sizes.

Content fingerprints cover every 2048-byte sector payload, including trailing
and padding sectors, rather than just `volume_block_count`. Raw Mode 1 BIN
headers and EDC/ECC footers are excluded, so equivalent BIN and ISO images
identify identically. Content is streamed only for matching reference metadata,
ROMTag digest, and physical size; images without reference coverage retain the
legacy metadata-only path. A qualified reference mismatch cannot fall back to
a legacy full match.

Saved ROMTag fingerprints include only fields that varied across the 511
readable images: `type`, `version`, `revision`, `type_specific`, `offset`,
`size`, and `reserved3[0]`. Serialization is four bytes followed by three
big-endian 32-bit words, in on-disc tag order. Invariant `sub_systype`, `flags`,
`reserved1`, `reserved2`, and `reserved3[1..3]` are omitted. Full content hashes
still detect changes to those omitted wire bytes. The low-level `romtags`
diagnostic output remains complete; invariant label fields are not stored in
identification reference records either.

The 66 compiled references in `src/tdo_disc_references.cpp` were admitted by
reconstructing standard Mode 1 raw tracks and matching their size and published
MD5 against the [Redump 3DO DAT](http://redump.org/datfile/3do/), snapshot
`2026-06-09 14-48-47`. The source records the DAT SHA-256 and each published raw
checksum. Labels come from checksum-matched catalog records, never filenames.
Images that do not reproduce a published checksum remain unverified.
MD5 is used for nonadversarial catalog recognition, not authenticity or security;
use `verify` for 3DO signature verification.

Use `--format=human` or `--format=csv`. CSV preserves the original eight columns
(path, volume ID, block count, root ID, file count, total size, match status,
title) and appends `verification`, `romtag_md5`, and `content_md5`.
Verified rows retain the legacy `full` status and have `verification=verified`;
other rows use `metadata_only` or `fingerprint_mismatch`. The content digest is
empty when no content hashing was needed.

For an unknown image, file a [ticket](https://github.com/trapexit/3dt/issues)
with the `identify`, `info`, and `romtags` output.

```
$ 3dt identify "./Storage Manager - Memory Kanri (Japan).iso"
./Storage Manager - Memory Kanri (Japan).iso:
 - volume_unique_identifier: 0x12CA2BE4
 - volume_block_count: 1536
 - root_unique_identifier: 0x33C4471C
 - file_count: 199
 - total_data_size: 1593381
 - romtag_md5: 0fc728a5eab3e94b96879a1b059362a9
 - content_md5: 703a03de69e96933def7249e69ec2ce4
 - verified_matches:
   - Storage Manager - Memory Kanri (Japan)
```


### unpack

This will copy the files from the disc image to your local storage
device. It will create a directory based on the file name with
".unpacked" appended unless the `-o,--output` option is used to change
the directory it unpacks to.
Use `--format=human` or `--format=csv` to change logging output. A
`layout.json` file is written in the unpacked root by default; use `--layout`
to choose another path.
OperaFS names that cannot be represented portably on the host filesystem
(including `/`, `\`, Windows-reserved characters, and non-ASCII byte strings)
are extracted under deterministic `__3dt_...` aliases. `layout.json` records
both the host alias and the original name bytes; pass that layout to `pack` to
restore the original OperaFS names.
Use `--no-system` to omit a case-insensitive top-level `System` entry and all
of its descendants from extracted files, command output, and layout metadata.
Use `--no-metadata` to omit the case-insensitive top-level special files
`Disc label`, `rom_tags`, `signatures`, and `layout.json` from extracted files
and command output, and to disable generated layout metadata. It cannot be
combined with `--layout`; nested files with those names remain ordinary files.
Use `--no-executables` to omit `LaunchMe` and other ARM AIF executables,
identified from their directory-record type or validated file header, from
extracted files, command output, and layout metadata. Use `--only-assets` for
reconstruction exports; it is equivalent to combining `--no-metadata`,
`--no-system`, and `--no-executables`.


```
$ 3dt unpack ./PO\'ed.iso
-r-         334 0x398d91a4 0x20202020 (    ) AppStartup
-r-      153688 0x1e2c6ba5 0x20202020 (    ) BannerScreen
-r-        5406 0x0367a749 0x64656d6f (demo) POed.demo0
-r-        5406 0x278e1e30 0x64656d6f (demo) POed.demo1
-r-        5406 0x291a85ff 0x64656d6f (demo) POed.demo2
-r-        5406 0x0d68b8b8 0x64656d6f (demo) POed.demo3
-r-        5406 0x0169672d 0x64656d6f (demo) POed.demo4
-r-        5406 0x14193b38 0x64656d6f (demo) POed.demo5
-r-        5406 0x0035f235 0x64656d6f (demo) POed.demo6
-r-        5394 0x13a19901 0x64656d6f (demo) POed.demo7
...
```


### rename

Renames an image to the catalog title. Verified content matches take precedence
over legacy metadata-only matches. Images whose qualified reference fingerprints
disagree are not renamed, even with `--take-first`.
Multiple inputs are supported. Multiple candidates are skipped unless
`--take-first` explicitly selects the first candidate.

```
$ 3dt rename ./POed.iso
./POed.iso: renamed to ./PO'ed (USA, Europe).iso
```


### to-iso

This, like many other tools, will take a raw CDROM image such as a .bin file from a .bin/.cue set and create a .iso file.
The output path is optional. Use `--force` to overwrite an existing output file.

```
$ 3dt to-iso ./PO\'ed\ \(USA\,\ Europe\).bin
./PO'ed (USA, Europe).iso: sector 205249 of 205249 written
```


### romtags

Print complete ROMTags, including version/revision, offsets, sizes, and
`reserved1`, `reserved2`, and all four `reserved3` words. Reserved values are
reported without interpreting them as timestamps or other mastering metadata.
Use `--format=human` or `--format=csv` to change output.

Example excerpt:

```
$ 3dt romtags Wolfenstein\ 3D\ \(USA\).iso
Wolfenstein 3D (USA).iso:
  - Offset:      1
    SubSysType:  0x0f
    Type:        0x0d (NEWKNEWNEWGNUBOOT)
    Version:     2
    Revision:    5
    Flags:       0x0
    TypeSpec:    0
    Size:        6448
    Reserved1:   0x00
    Reserved2:   0x00
    Reserved3[0]: 0x00000000
    Reserved3[1]: 0x00000000
    Reserved3[2]: 0x00000000
    Reserved3[3]: 0x00000000
...
```


### keys-probe

Diagnose which RSA key signs each component of a disc image. For the OS,
misc code, boot code (inner and outer), BannerScreen, and the cross-application
signature it reports the MD5 digest and tests the signature against every known
key (`3do`, `app`, `arcade1`, `arcade2`), listing whichever reproduce it. This
is useful for identifying discs whose key layout is not documented, such as the
American Laser Games arcade titles.

```
3dt keys-probe game.iso
```

### pack

Build a 3DO disc image from a source tree.

```
3dt pack /path/to/source --output game.iso
```

Packing ignores `layout.json` by default and signs the image for retail
compatibility. Pass `--layout /path/to/layout.json` to reproduce its recorded
filesystem layout; 3dt first writes that layout, then regenerates the ROMTags
and signatures needed for retail compatibility within the recorded
allocations. Pass `--unsigned` only when an unsigned image is explicitly
required.
For newly allocated layouts, `System/Kernel/boot_code`, `os_code`, and
`misc_code` are placed in their retail slots (blocks 2-5, 6-69, and from 70)
after the ROM-tag block, before OperaFS directories and ordinary payloads.
The XPort ODE depends on these slots: it substitutes its own `boot_code` and a
larger `os_code` that fills the 64-block `os_code` slot.
OperaFS performs ASCII case-insensitive filename lookup, so each directory
must have unique child names under that comparison. `pack` rejects collisions
such as `LaunchMe` with `launchme`, including file-versus-directory conflicts.

Common options:
- `--volume-label` / `--volume-commentary`: set label metadata
- `--volume-unique-id` / `--root-unique-id`: set identifiers
- `--dry-run`: validate layout and allocations without writing the image
- `--mark`: write a 3dt marker into the output image
- `--unsigned`: pack without signing the image
- `--no-banner-romtag` / `--no-rsa-appsplash`: disable RSA_APPSPLASH romtag generation
- `--billstuff-romtag`: enable RSA_BILLSTUFF romtag generation (off by
  default, really has no impact but was set in all original titles)
- `--verbose`: print the full packing, signing, and verification output
  (a one-line summary including the number of files and directories found is
  printed before packing starts otherwise)

By default, `pack` derives the volume unique identifier from the CRC32 of
`BannerScreen` and the root unique identifier from the CRC32 of `LaunchMe`.
If `BannerScreen` is not present, the volume unique identifier is generated
randomly. Passing `--volume-unique-id` or `--root-unique-id` overrides the
derived value; passing `0` explicitly selects a random identifier.


### repack

Rebuild an image while compacting avatars and reclaiming free space.

```
3dt repack game.iso --output game-repacked.iso
```

When `--output` is omitted, repack writes to the input basename with a `.iso`
extension. For example, `3dt repack game.bin` writes `game.iso`.
Repack supports multiple input images. `--output` requires exactly one input.
Repack reads payloads directly from the source image, so OperaFS names that are
not valid host filenames are preserved without using a temporary filesystem
tree.
Repack signs and verifies the compacted image by default. Use `--unsigned` for
the legacy unsigned repack behavior. It also supports `--mark`,
`--no-banner-romtag` /
`--no-rsa-appsplash`, `--billstuff-romtag`, and
`--verbose` (print the full packing/signing/verification output).


### sign

Sign an existing ISO image for retail playback.

```
3dt sign game.iso --output game-signed.iso
```

`--output` requires exactly one input. Useful flags include `--force` for
unusual source layouts, `--mark`, `--no-banner-romtag` /
`--no-rsa-appsplash`, `--billstuff-romtag`, and
`--verbose` (print the full signing/verification output).

Pass `--arcade` to sign with the American Laser Games arcade BIOS key set
instead of the retail 3DO/APP keys. This also re-signs, in place, the existing
64-byte signature slot of every AIF executable that already carries one; files
without a signature slot are left untouched. The result is a disc that boots on
the ALG arcade BIOS. Omit `--arcade` to (re)sign for retail playback.


### verify

Validate signed images and report status.

```
3dt verify --format=csv game.iso
```

Output formats are `human`, `csv`, and `json`; add `--quiet` to print only
per-image verification status. By default `verify` prints only per-image
status; pass `-v,--verbose` for the full verification trace. Verification
checks the required component and cross-application RSA signatures. It does
not interpret historical nonzero block-digest tables. Pass `--arcade` to
verify against the ALG arcade BIOS key set instead of the retail keys.


### sign-file

Sign, verify, or emit signatures for a file payload.
Use `--append` to append a new signature trailer, `--replace` to replace the
existing trailer, `--write` to update the input file, `--signature-output` to
write signature bytes separately, and `--key-name` to choose the signing key
(`app`, `3do`, `arcade1`, or `arcade2`).

```
3dt sign-file --verify boot_code
3dt sign-file --write --append --key-name app boot_code
```

### decrypt-file

Decrypt CD-DIPIR boot payloads. This is mainly used for the boot file
(`system/kernel/boot_code`, sometimes referred to as `boot_file`) when working
with CD-DIPIR-protected images. In practice that is the primary real-world use.
This maps to the Portfolio OS `src/dipir/cdipir.c` boot flow (`DecryptBlock()`).
Re-run `3dt encrypt-file` on the same file once edits are complete.

```
3dt decrypt-file boot_code
```

### encrypt-file

Encrypt CD-DIPIR boot payloads using the same boot-file obfuscation transform.
This is effectively the inverse operation of `decrypt-file` and is used when
you need to restore the encrypted form (typically for `system/kernel/boot_code`).
The inverse transform corresponds to Portfolio OS CD-DIPIR boot-file logic in
`src/dipir/cdipir.c`.

```
3dt encrypt-file boot_code
```


## Links

* https://3dodev.com
* https://github.com/trapexit/3dt
* https://github.com/trapexit/3it
* https://github.com/trapexit/modbin
* https://github.com/trapexit/3do-devkit

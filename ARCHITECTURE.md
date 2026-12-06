# zeroperl architecture

This document explains how the build makes zeroperl, what the module does at run time, and how
shrunk builds differ. See the [README](README.md) for build commands and options.

## Build stages

The [Dockerfile](Dockerfile) runs the scripts in [pipeline/](pipeline) in these stages:

```mermaid
flowchart LR
  Base[base\nToolchain] --> Native[native-perl\nNative Perl and ExifTool]
  Native --> Wasi[wasi-perl\nWASI Perl and its library files]
  Wasi --> Wasm[wasm\nLinked module]
  Wasm --> Final[final\nTests and size report]
  Final --> Last[last stage\nArtifacts only]
```

### base

- Installs the build tools, the WASI SDK and Binaryen.
- Builds zlib, bzip2 and lz4 for WASI ([build-wasi-libs.sh](pipeline/build-wasi-libs.sh)).

### native-perl

- Builds a native Perl in `/build/native/prefix` ([build-native-perl.sh](pipeline/build-native-perl.sh)).
- Installs `Module::ScanDeps` from CPAN. Perl 5.18 and earlier get version 1.31, because later versions need
  a newer `List::Util`.
- If `BUILD_EXIFTOOL=true`, builds ExifTool, minifies it with Debian's perltidy, adds a header with ExifTool's
  notices, and lists the modules it loads in `gen/warmup-inc.txt` ([build-exiftool.sh](pipeline/build-exiftool.sh)).

### wasi-perl

This stage runs three scripts in order.

[regen-wasm-shrink.sh](tools/regen-wasm-shrink.sh) generates the files for a shrunk build. See
[Shrunk builds](#shrunk-builds).

[build-wasi-perl.sh](pipeline/build-wasi-perl.sh) patches, configures and builds Perl for WASI. It applies these
patches:

| Patch | Perl versions | Change |
| --- | --- | --- |
| `patch_glob.pl` | All | Removes `getpwnam` and `getpwuid` from `bsd_glob.c`, because WASI does not have them |
| `patch_mg.pl` | 5.18 and earlier | Adds missing entries to `regen/mg_vtable.pl` |
| `patch_iperlsys.pl` | 5.18 and earlier | Adds type casts to the `setuid` and `setgid` macros |
| `patch_sv_locale.pl` | 5.28 | Puts a use of `lc_numeric_set` inside `#ifdef USE_LOCALE_NUMERIC` |

The script sets `OLD_PERL=1` for Perl 5.18 and earlier. These versions also need other Configure settings, fixes to
`proto.h` and `embed.h`, and a stub `Errno.pm`. The script builds `miniperl` for WASI and then replaces it with the
native one, so that the build can run Perl scripts. For Perl 5.22 and later, the build uses the native `miniperl`
from the start.

[prepare-prefix.sh](pipeline/prepare-prefix.sh) prepares the Perl library files in `/zeroperl`:

1. It copies ExifTool's modules and removes files that zeroperl does not need.
2. It strips the Unicode tables, or removes them for Perl 5.32 and later, which have them built in.
3. It installs replacements for the `POSIX` and `File::Glob` modules if the build did not make them.
4. If `TRIM=true`, it runs perltidy over the modules.
5. It adds a header to each module that steps 2 and 4 changed
   ([add-notice-header.pl](tools/add-notice-header.pl)). The header holds the copyright and license notices of the
   original file and a statement of the change.
6. It checks that the required modules are there ([check-prefix.pl](tools/check-prefix.pl)), because the WASI Perl
   build ignores make failures.
7. It writes the files to embed as `gen/zeroperl.h`, `gen/zeroperl_data.c` and `gen/zeroperl_data.bin`.

The stage then runs the tests of the embedded file system and the unit tests of the build tools. If
`BUILD_EXIFTOOL=true`, it also runs [wasm-smoke.sh](tools/wasm-smoke.sh), which runs ExifTool on sample files with the
native Perl and the WASI library files. It fails the build if a module is missing.

### wasm

[build-wasm.sh](pipeline/build-wasm.sh) makes the module:

1. It compiles `stubs/`, including the time zone support in `stubs/tz`.
2. It links `zeroperl_reactor.wasm` with `libperl.a` and the XS extensions. It passes `-DNO_MATHOMS` for Perl 5.20
   and later only.
3. It runs wasm-opt, which adds asyncify, to make `zeroperl.wasm`.

If `ZEROPERL_EMBED_PREFIX=true`, the stage then runs [wasm-smoke.mjs](tools/wasm-smoke.mjs) on the module. It copies
the build output, `LICENSE` and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) to `/artifacts`.

### final

This stage runs the Node tool unit tests, the Perl unit tests inside the module, and the size report. If
`BUILD_EXIFTOOL=true`, it also runs the ExifTool integration test. It adds the reports to `/artifacts`.

The last stage has no name and holds only `/artifacts`.

## Runtime

[stubs/zeroperl.c](stubs/zeroperl.c) exports the `zeroperl_*` functions that the host calls. It owns one Perl
interpreter and passes calls from Perl to the host.

```mermaid
flowchart LR
  Host[Host program] --> API[zeroperl_* functions]
  API --> Perl[Perl interpreter]
  Perl --> Wrap[File function wrappers]
  Wrap --> SFS[Embedded files]
  Wrap --> Wasi[WASI filesystem]
  Perl --> XS[XS extensions]
```

Wrappers around `open`, `fopen`, `read`, `stat` and similar functions look for paths under `/zeroperl` in the embedded
files first. If a file is not there, they use the WASI filesystem.

At startup, zeroperl appends `/zeroperl/lib/<version>/wasm32-wasi` and `/zeroperl/lib/<version>` to `PERL5LIB` if
they are missing. Perl therefore searches the paths that the host set in `PERL5LIB` first.

[stubs/tz/](stubs/tz) converts local time. It reproduces the C library that `ZEROPERL_TZ_RULES` names, and uses UTC
without that variable. See [Time zones](README.md#time-zones).

## Shrunk builds

`ZEROPERL_SHRINK` is `off` or `full`. With `off`, the build copies all of ExifTool's modules and links every XS
extension. With `full`, it keeps what the steps below select.

1. [trace-zeroperl-deps.pl](tools/trace-zeroperl-deps.pl) runs `exiftool -ver` and records the modules that Perl
   loads from `site_perl`. It also uses `Module::ScanDeps` to find what ExifTool and the modules in
   `TRACE_USE_MODULE` depend on.
2. The tracer adds every `.pm`, `.pl` and `.al` file under the packages it found or was given. ExifTool loads modules
   such as `Image::ExifTool::PNG` only when it needs them, so running it once does not load them.
3. [emit-wasm-xs-bundle.pl](tools/emit-wasm-xs-bundle.pl) writes the list of XS extensions to build and link. The
   list is the traced extensions and those in [wasm-xs-kernel.txt](tools/wasm-xs-kernel.txt).

```mermaid
flowchart TD
  Warm[gen/warmup-inc.txt] --> Trace[trace-zeroperl-deps.pl]
  Allow[gen/extra-paths-allowlist.txt] --> Trace
  Entry[exiftool.min.pl and TRACE_USE_MODULE] --> Trace

  Trace --> Traced[gen/traced-files.txt]
  Trace --> XSList[gen/xs-static-ext.txt]

  XSList --> Emit[emit-wasm-xs-bundle.pl]
  Emit --> Hints[gen/hints-static-ext.fragment]
  Emit --> Libs[gen/wasm-auto-libs.txt]
  Emit --> XSInit[gen/xs_init.inc]

  Traced --> Prefix[prepare-prefix.sh]
  Hints --> WasiHints[build-wasi-perl.sh]
  Libs --> Link[build-wasm.sh]
  XSInit --> Link

  Prefix --> Embedded[gen/zeroperl.h and gen/zeroperl_data.c]
  Embedded --> Link
```

## Embedded files

The embedded file system (SFS) holds the Perl library files inside the module. [sfs.js](tools/sfs.js) generates it.
[sfs_runtime.c](stubs/sfs_runtime.c) and [sfs_compression.c](stubs/sfs_compression.c) read it.

Up to 16 embedded files can be open at once.

### Compression

`ZEROPERL_SFS_COMPRESS=true` stores each file as its own LZ4 frame. It is the default when `ZEROPERL_SHRINK=full`.

The runtime decompresses a file when Perl first opens it and keeps the result in a cache. The cache holds up to 4096
files and 20 MB. The runtime removes the least recently used files to make room, but never a file that is open. A file
that still does not fit gets a temporary buffer.

If decompression fails, the embedded open fails with `EIO`. The wrapper then looks for the same path on the WASI
filesystem. The runtime never returns the compressed bytes as the file's contents.

### Builds without embedded files

`ZEROPERL_EMBED_PREFIX=false` leaves the Perl library files out of the module and turns compression off. The host must:

- provide the files from `perl-wasi-prefix/` on a mounted filesystem;
- set `PERL5LIB` to the versioned library directory and its `wasm32-wasi` directory.

## Tests and CI

[zeroperl-release.yml](.github/workflows/zeroperl-release.yml) runs on each push to `dev`. Run by hand with a tag, it
also publishes a release. It builds Perl 5.16.3 and 5.42.2, each with and without ExifTool.

| Check | What it does |
| --- | --- |
| [wasm-smoke.mjs](tools/wasm-smoke.mjs) | Loads core modules in the module and runs ExifTool on sample files |
| [verify-embedded-inc.mjs](tools/verify-embedded-inc.mjs) | Loads ExifTool from the embedded files alone |
| Unit and integration tests | Runs the same tests as the `final` stage |
| Shrink determinism | Runs the trace twice in the `wasi-perl` image and compares the results |
| Windows time zones | Compares `windows` mode with tables measured in native Windows Perl |
| Linux, macOS and FreeBSD time zones | Compares `linux`, `darwin` and `freebsd` modes with the native C library. FreeBSD 15.0 runs in a VM |

[check-wasm-shrink-determinism.sh](tools/check-wasm-shrink-determinism.sh) runs the trace twice and compares the
results. See [Shrunk builds](README.md#shrunk-builds) for the command.

`build.sh` also runs `wasm-smoke.mjs` on the host. If `ZEROPERL_EMBED_PREFIX=false`, it mounts `perl-wasi-prefix/` for
the test.

## Directories

| Directory | Contents |
| --- | --- |
| [pipeline/](pipeline) | Build scripts |
| [patches/](patches) | Patches for the Perl source |
| [stubs/](stubs) | C runtime, and replacements for functions and headers that WASI lacks |
| [stubs/tz/](stubs/tz) | Time zone support, with one file for each host C library |
| [tools/](tools) | Scripts for shrinking, testing and size reports |
| [wasi-bin/](wasi-bin) | Wrappers that run the compiler, Configure and make for WASI |
| `gen/` | Generated files, which git ignores |
| [tests/smoke/](tests/smoke) | Smoke tests and sample files |
| [tests/sfs/](tests/sfs) | Tests of the embedded file system |
| [tests/unit/](tests/unit) | Unit tests of the Perl build tools |
| [tests/node/](tests/node) | Unit tests of the Node tools |
| [tests/wasm/](tests/wasm) | Perl unit tests that run inside the module |
| [tests/tz/](tests/tz) | Time zone tables measured with native Perl, and tools that compare zeroperl with native C libraries |
| [tests/fixtures/](tests/fixtures) | Sample files for the integration tests |

## Changing the build

- Run `regen-wasm-shrink.sh` before `build-wasi-perl.sh`, because Configure reads the generated settings.
- Run `prepare-prefix.sh` before the link, because the link embeds the files it prepares.
- Keep `ZEROPERL_SHRINK=off` working. It helps find out whether shrinking causes a bug.
- Add new generated shrink files to the artifact step in CI and to `check-wasm-shrink-determinism.sh`.

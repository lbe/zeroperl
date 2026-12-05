zeroperl is an experimental build of Perl 5 as a sandboxed, self-contained WebAssembly module.
It supports Perl **5.16.3** and **5.42.x**. The build scripts reject Perl **5.20.x**, which corrupts
memory under WASI while it loads modules.

Read the [blog post about zeroperl](https://andrews.substack.com/p/zeroperl-sandboxed-perl-with-webassembly).

## Build

The build needs Docker or Apple Container (macOS), and the `zeroperl-ts` submodule. See
[Submodule and Node setup](#submodule-and-node-setup).

With Docker:

```bash
docker build -t zeroperl .
mkdir -p output
docker run --rm -v $(pwd)/output:/output zeroperl cp -r /artifacts/. /output/
```

With Apple Container:

```bash
container build -t zeroperl .
mkdir -p output
container run --rm zeroperl sh -c 'cd /artifacts && tar cf - .' | tar xf - -C output
```

The build writes these files to `./output/`:

| File | Contents |
| --- | --- |
| `zeroperl.wasm` | The module to use |
| `zeroperl_reactor.wasm` | The linked module before wasm-opt adds asyncify |
| `config.h` | Perl's `config.h` for WASI, for debugging toolchain mismatches |
| `perl-wasi-prefix/` | The Perl library files |
| `exiftool.min.pl` | Minified ExifTool, if `BUILD_EXIFTOOL=true` |
| `prefix-size-report.json`, `prefix-size-report.txt` | The sizes of the Perl library files and the module |
| `zeroperl-changes-feedback.md` | The ExifTool integration test results, if `BUILD_EXIFTOOL=true` |
| `LICENSE`, `THIRD_PARTY_NOTICES.md` | The licenses of zeroperl and of the third-party software in the build |

### Build arguments

Pass build arguments with `--build-arg`. For Apple Container, use `container` in place of `docker`:

```bash
docker build --build-arg PERL_VERSION=5.16.3 --build-arg BUILD_EXIFTOOL=false -t zeroperl .
```

<details>
<summary>Build argument reference</summary>

The [Dockerfile](Dockerfile) declares these arguments:

| Argument | Default | Effect |
| --- | --- | --- |
| `PERL_VERSION` | `5.42.2` | Perl version, `5.16.3` or `5.42.x` |
| `EXIFTOOL_VERSION` | `13.55` | ExifTool release tag |
| `BUILD_EXIFTOOL` | `true` | Builds and includes ExifTool |
| `EXIFTOOL_WARMUP_MODE` | `curated` | `full` also runs ExifTool's own tests during the build |
| `TRIM` | `true` | Removes comments and extra white space from the Perl library files |
| `ZEROPERL_SHRINK` | `off` | `full` keeps only the ExifTool modules and XS extensions that the build's trace selects |
| `ZEROPERL_SFS_COMPRESS` | `true` when `ZEROPERL_SHRINK=full`, else `false` | Compresses the embedded files with LZ4 |
| `ZEROPERL_EMBED_PREFIX` | `true` | Embeds the Perl library files in the module |
| `STACK_SIZE` | `8388608` | WebAssembly stack in bytes |
| `INITIAL_MEMORY` | `33554432` | Initial WebAssembly memory in bytes |
| `ASYNCIFY` | `true` | Lets the host suspend Perl during `fd_read` and `call_host_function` |
| `WASM_OPT_FLAGS` | (empty) | Extra flags for wasm-opt |
| `WASI_SDK_VERSION` | `27` | WASI SDK release |
| `BINARYEN_VERSION` | `129` | Binaryen release, which provides wasm-opt |
| `ZLIB_VERSION` | `1.3.2` | zlib release built for WASI |

[tools/regen-wasm-shrink.sh](tools/regen-wasm-shrink.sh) reads the variables below in the `wasi-perl`
stage. Set them in [tools/wasm-shrink.env](tools/wasm-shrink.env). The Dockerfile does not declare
them, so `--build-arg` has no effect on them.

| Variable | Default | Effect |
| --- | --- | --- |
| `TRACE_USE_MODULE` | `Image::ExifTool` when `BUILD_EXIFTOOL=true`, else empty | Comma-separated modules to scan for dependencies |
| `TRACE_EXPLICIT_PACKAGES` | (empty) | Comma-separated modules to keep. Needs `TRACE_EXPAND_EXPLICIT_PACKAGE_TREES=true`. |
| `TRACE_EXPAND_EXPLICIT_PACKAGE_TREES` | `true` | Keeps every `.pm`, `.pl` and `.al` file under the packages named in the two variables above |
| `TRACE_EXPAND_DEPENDENCY_PACKAGE_TREES` | `true` | Keeps every `.pm`, `.pl` and `.al` file under the packages that the trace finds |

</details>

### Embedded files

By default, the module contains the Perl library files.

- `ZEROPERL_SFS_COMPRESS=true` stores each file as an LZ4 frame. The runtime decompresses a file when
  Perl first opens it and caches it. The cache holds up to 4096 files and 20 MB. A file that does not
  fit gets a temporary buffer.
- If the runtime cannot decompress a file, it looks for the same path on the filesystem that the host
  provides. The open fails if the file is not there.
- `ZEROPERL_EMBED_PREFIX=false` leaves the library files out of the module and turns compression off.
  The host must then provide the files from `perl-wasi-prefix/` and set `PERL5LIB`.

### Shrunk builds

`ZEROPERL_SHRINK=full` traces ExifTool to select the modules and XS extensions to keep. The build writes
the results to `/build/repo/gen` in the image.

Builds with `BUILD_EXIFTOOL=true` run ExifTool on the sample files in `tests/smoke/` and fail if a module is
missing. If that happens, add the module to `TRACE_EXPLICIT_PACKAGES` and rebuild.

To check that the trace gives the same result twice, build the `wasi-perl` stage and run the check in it:

```bash
docker build --target wasi-perl --build-arg ZEROPERL_SHRINK=full -t zeroperl:wasi .
docker run --rm zeroperl:wasi /build/repo/tools/check-wasm-shrink-determinism.sh
```

### build.sh

`build.sh` builds the image and replaces `./output` with the result. It then runs the smoke test and the
tests inside the module. If the build includes ExifTool, it also runs the ExifTool integration test.
It sets `WASM_OPT_FLAGS` to optimize the module for size.

The tests need Node.js, npm and make on the host.

```bash
# Perl 5.42.2 with the default settings
./build.sh run

# Perl 5.16.3, shrunk and compressed
PERL_VERSION=5.16.3 ./build.sh run full

# Other versions
PERL_VERSION=5.42.2 ZLIB_VERSION=1.3.2 EXIFTOOL_VERSION=13.55 ./build.sh run full
```

### Changing the C runtime

After a change in `stubs/`, build the `wasm` stage. This skips the tests in the `final` stage:

```bash
docker build --target wasm -t zeroperl .
```

The build reuses the cached native Perl and builds the WASI Perl again. The files are in `/artifacts` in
the image.

## Submodule and Node setup

The image build and the Node tools use the `zeroperl-ts` submodule in `./zeroperl-ts`. They fail without it.

Clone the repository with its submodule:

```bash
git clone --recurse-submodules https://github.com/lbe/zeroperl.git
```

In an existing clone, run:

```bash
git submodule update --init --recursive
```

On Windows, npm creates symbolic links for the submodule. This may need Developer Mode or an elevated
terminal. See
[Enable your device for development](https://learn.microsoft.com/en-us/windows/apps/get-started/enable-your-device-for-development).

## Testing

The `Makefile` runs the tests. `test-unit-wasm`, `test-integration` and `size-report` use the build in
`./output`. For a build with `ZEROPERL_EMBED_PREFIX=false`, add `PREFIX=output/perl-wasi-prefix`.

| Command | Runs |
| --- | --- |
| `make test` | The four test suites below |
| `make test-unit-native` | Unit tests of the build tools, with Perl |
| `make test-unit-node` | Unit tests of the Node tools |
| `make test-unit-wasm` | Perl unit tests inside `zeroperl.wasm`, and tests of its exported functions |
| `make test-integration` | ExifTool integration tests |
| `make size-report` | A size report for the Perl library files |

To check that the module loads ExifTool from its embedded files, run the commands below. The build must
include ExifTool.

```bash
npm --prefix tools ci
node tools/verify-embedded-inc.mjs output/zeroperl.wasm
```

### zeroperl-ts tests

The `zeroperl-ts` tests need [Bun](https://bun.sh). They load `zeroperl-ts/zeroperl.wasm`, so copy a new
build there first. Git tracks that file in the submodule.

```bash
cp output/zeroperl.wasm zeroperl-ts/
cd zeroperl-ts
npm test
```

To contribute to `zeroperl-ts` itself, clone
[its own repository](https://github.com/6over3/zeroperl-ts).

## Usage

Perl opens `/dev/null` when it starts. Some WebAssembly runtimes need a preopen for it.

### Time zones

The guest uses UTC by default. Set `ZEROPERL_TZ_RULES` in the guest environment
to make `localtime`, `POSIX::strftime` and `POSIX::tzset` behave as native Perl
does on a host:

| Value | Reproduces | Zone files the guest reads |
| --- | --- | --- |
| `linux` | glibc | `/etc/localtime` when `TZ` is unset; other names under `$TZDIR`, else `/usr/share/zoneinfo`, including `posixrules` |
| `darwin` | macOS libc | `/etc/localtime` when `TZ` is unset; other names under `/var/db/timezone/zoneinfo` |
| `freebsd` | FreeBSD libc | `/etc/localtime` when `TZ` is unset; other names under `/usr/share/zoneinfo` |
| `windows` | Windows C runtime (UCRT, or msvcrt for Perl 5.16.3) | none |

zeroperl reads `ZEROPERL_TZ_RULES` once, the first time it needs it. It reads
`TZ` as the selected host does. For the Unix modes, the host must make its zone
files visible in the guest at the paths above. Only `linux` mode reads `TZDIR`,
as glibc does.

In `windows` mode with `TZ` unset or empty, the system zone comes from
`ZEROPERL_TZ_WINDOWS`. It holds the fields of Windows'
`GetTimeZoneInformation`, separated by `;`:

```text
Bias;StandardName;StandardBias;StandardDate;DaylightName;DaylightBias;DaylightDate
```

Biases are in minutes, as Windows gives them. Each date is
`wYear,wMonth,wDayOfWeek,wDay,wHour,wMinute,wSecond`. A month of 0 means no
DST. With a year of 0, `wDay` is the week of the month, from 1 to 5, where 5
means the last. US Central time is:

```text
360;Central Standard Time;0;0,11,0,1,2,0,0;Central Daylight Time;-60;0,3,0,2,2,0,0
```

Without `ZEROPERL_TZ_WINDOWS`, or if it is malformed, the C runtime's
default, Pacific time, applies.

[LIMITATIONS.md](LIMITATIONS.md) lists the known differences from native Perl.

## License

zeroperl's own code is under the MIT License in [LICENSE](LICENSE).
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) lists the third-party software in a build, with the notices and
licenses that go with it. The build copies both files to `./output`, and each release includes them.

zeroperl is a modified version of Perl. The changes are in `patches/`, `pipeline/` and `stubs/`. The build also
removes comments and POD from the Perl library files. Each changed file then starts with the copyright and license
notices of the original and a statement of the change. The standard version of Perl is at
<https://www.cpan.org/src/5.0/>.

# zeroperl limitations

Draft covering zeroperl v0.1.0, v0.2.0, and the planned v0.3.0 release. Entries for v0.3.0 describe the current implementation on `dev`. Version numbers prefixed with `v` refer to zeroperl releases. Perl versions appear without that prefix.

**First affected** is the earliest verified release or development build with the behavior. **First recorded** is the release or development work in which it was first documented in the project records. **Corrected in** gives the release that shipped the correction or the planned release for a correction already on `dev`.

## Released limitations

| Description | First affected | First recorded | Corrected in |
| --- | --- | --- | --- |
| **Local time defaults to UTC.** Through v0.2.0, the guest uses UTC even when `TZ` is set, so ExifTool's `-api TimeZone` leaves the offset unchanged. v0.3.0 adds opt-in host-specific rules via `ZEROPERL_TZ_RULES` and keeps UTC as the default. | v0.1.0 | v0.2.0 validation | v0.3.0 (planned) |
| **Partial POSIX support.** The WASI build omits the POSIX XS extension. The shim added in v0.2.0 exposes `strftime` and `tzset`. Other functions and imports, including `POSIX::mktime`, are unavailable. | v0.1.0 | v0.1.0 build configuration | v0.2.0 for the two shim functions. Full POSIX support remains unavailable. |
| **UTC-mode `strftime` differences.** On Perl 5.16.3 the shim computes the weekday from the date, so a conflicting explicit weekday can produce different `%a` and `%A` output. On Perl 5.42 a UTF-8 format in a non-UTF-8 locale can produce a formatted string where native POSIX returns an empty string. On Perl 5.18–5.22 with Time::Piece older than 1.30, the shim can use `yday` when month and day are both nonpositive, while native POSIX ignores it. ExifTool's six-field calls do not supply weekday or `yday`. | v0.2.0 | v0.2.0 shim | Open |
| **`Data::Dumper` on Perl 5.16.3.** The XS dumper can die with `panic: snprintf buffer overflow` under WASI. The smoke and wasm tests skip this specific failure. | v0.2.0 verified. Earlier releases unverified. | v0.2.0 release notes | Open |
| **Perl version support.** The supported lines are 5.16.3 and 5.42.x. The build explicitly rejects 5.20.x because of a wasm32-wasi memory-corruption issue during module loading. | v0.1.0 | v0.1.0 build configuration | Open |
| **Perl extensions and threads.** The build disables threads and dynamic loading. It excludes XS extensions including `Socket`, `Devel::Peek`, `Sys::Syslog`, `B`, `IPC::SysV`, `SDBM_File`, and `File::DosGlob`. | v0.1.0 | v0.1.0 build configuration | Open |
| **Host OS facilities.** The WASI stubs do not provide process execution or spawning, waiting, pipes, descriptor duplication, or C `tmpfile()`. User and group identity, signals, and `umask` have placeholder behavior. `File::Glob` cannot look up user home directories through a host password database. | v0.1.0 | v0.1.0 stubs and glob patch | Open |

Sources include the [v0.1.0 build configuration and stubs](https://github.com/lbe/zeroperl/tree/v0.1.0), the [v0.2.0 release notes](https://github.com/lbe/zeroperl/releases/tag/v0.2.0), and the [POSIX shim](tools/posix-shim.pm).

## Time zone support in v0.3.0

The guest can select Linux, macOS, FreeBSD, or Windows rules. Unix modes depend on the host exposing zone files to the guest. Windows system-zone behavior depends on the host passing `ZEROPERL_TZ_WINDOWS`. The current local verification used Perl 5.16.3 and 5.42.2. The Windows reference for the latter was Strawberry Perl 5.42.3.

The Windows rules were also compared natively, outside WebAssembly, with the C runtimes that Strawberry Perl 5.16.3 (msvcrt) and 5.42.3 (UCRT) link. The comparison covered every `TZ` value in the probe corpus under the system zones Central, AUS Eastern, Pacific SA and China, with the hour-by-hour scan for Central and AUS Eastern. It included `strftime` `%z` and `%Z` for every `tm_isdst` value tried, among them negative values and the struct a failed `mktime` leaves. `localtime` was compared as Strawberry Perl's `time64.c` applies it: Perl hands the C runtime only times from 0 to 2147483647 and converts any other time in a year from 2010 to 2037. All reports were identical. See [the Windows comparison](tests/tz/probe/compare-windows.sh) and [its native reports](tests/tz/probe/windows/).

| Description | First affected | First recorded | Corrected in |
| --- | --- | --- | --- |
| **Zone-file lookup in the Node test host.** The guest filesystem used for conformance testing did not resolve `America/../America/New_York`. It also treated `est5edt` and `EST5EDT` as distinct, while the macOS reference filesystem found the uppercase zone file. The Unix comparisons differ on those rows. | v0.3.0 | v0.3.0 conformance testing | Open |
| **Windows Perl 5.16.3 reference differences.** Strawberry Perl's msvcrt `stat` and `utime` can differ by one hour from the Windows filesystem timestamp. The conformance runner allows that difference on three rows. Strawberry Perl ships Time::Local 1.23, while zeroperl ships 1.20, as native Perl 5.16.3 on Linux, macOS and FreeBSD does. The only change between them: 1.20 rejects a seconds value between 59 and 60, such as 59.5, which 1.23 accepts. ExifTool always passes whole seconds, and the measured `timelocal` results agree. The conformance runner allows the version line on five rows. | v0.3.0 comparison | v0.3.0 conformance testing | Open |
| **Modified zone conversions in `strftime`.** Plain `%z` and `%Z` use the selected host rules. Forms with flags, widths, or `E` or `O` modifiers fall through to wasi-libc. | v0.3.0 | v0.3.0 development | Open |
| **Linux leap seconds in `gmtime`.** Native glibc applies leap seconds in `right/` zones. zeroperl leaves `gmtime` on wasi-libc, which does not apply those corrections. | v0.3.0 development build verified. Earlier releases unverified. | v0.3.0 conformance testing | Open |
| **Windows 5.42 `strftime` with explicit `isdst=0`.** The guest can call `mktime` where native Perl skips it. That can change when a later `TZ` update takes effect in the same process. | v0.3.0 | v0.3.0 development | Open |
| **Unverified formatting coverage.** Non-English Windows zone names may use a Windows code page in native `%Z` output. Intermediate Perl versions use the 5.16.3 formatting path and were outside the local conformance run. | Unverified | v0.3.0 design and conformance testing | Unverified |

Evidence includes the [conformance runner](tools/tz-conformance.mjs), the [native reference tables](tests/tz/golden/), and the [time zone implementation](stubs/tz/tz.c).

## Defects corrected in v0.2.0

| Description | First affected | First recorded | Corrected in |
| --- | --- | --- | --- |
| **Missing `POSIX::strftime`.** ExifTool's `-d` date formatting failed when it needed POSIX. | v0.1.0 | v0.2.0 validation | v0.2.0 |
| **Missing Unicode tables on Perl 5.30 and earlier.** Prefix pruning removed tables needed by `constant.pm`. `Time::Local` was present but could fail to load through this dependency, as could Encode, Compress::Zlib, and other modules. | v0.1.0 | v0.2.0 validation | v0.2.0 |
| **Missing Storable.** On Perl 5.28 and later, including 5.42.2, Encode failed to load because the WASI build omitted Storable. | v0.1.0 | v0.2.0 validation | v0.2.0 |
| **Missing `File::Spec` on Perl 5.42 in full-shrink ExifTool builds.** ExifTool prefix pruning deleted the entire architecture-specific `File` directory, including core modules. | v0.1.0 | v0.2.0 validation | v0.2.0 |
| **ExifTool writes under zeroperl-ts.** The bundled memory filesystem lacked setting file times, rename, and unlink, so ExifTool could not reliably set `FileModifyDate` or replace files. The zeroperl-ts update corrects this for that host. Other WASI hosts must supply these operations. | v0.1.0 | v0.2.0 validation | v0.2.0 |
| **Smoke tests missed required-module failures.** Missing modules could appear as skips, and the host build script did not run the ExifTool smoke test. | v0.1.0 | v0.2.0 validation | v0.2.0 |

See the [v0.2.0 release notes](https://github.com/lbe/zeroperl/releases/tag/v0.2.0) and the [ExifTool integration checks](tools/exiftool-integration.mjs).

## Build environment

| Description | First affected | First recorded | Corrected in |
| --- | --- | --- | --- |
| **Node native add-on compatibility.** An existing `lz4` installation must match the Node version used for host-side build checks. The full build's size report failed with Node 26 and a Node 24 build of the add-on. Both full builds passed with Node 24. | Host dependency mismatch, independent of zeroperl release | v0.3.0 build verification | Resolved for the local builds by using Node 24 |

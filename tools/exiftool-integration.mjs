#!/usr/bin/env node
// Integration test for the ExifTool date handling that go-exiftool-wasm
// needs (tmp/zeroperl-changes.md): POSIX::strftime, `use constant` (the
// Unicode tables), Time::Local, -d formatting, FileModifyDate writes, date
// shifting, the TimeZone option, and Compress::Zlib through a PNG zTXt.
//
// Usage:
//   node tools/exiftool-integration.mjs --wasm <zeroperl.wasm>
//        --exiftool <exiftool.min.pl> [--prefix <perl-wasi-prefix>]
//        [--report <feedback.md>] [--size-json <prefix-size-report.json>]
//
// Prints one PASS/FAIL line per check, writes a Markdown report with the
// results and the corrections the proposal needs, and exits non-zero when
// any check fails.

import { mkdir, readFile, stat, writeFile } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { deflateSync } from "node:zlib";
import { guestMtime, loadContext, readGuestFile, runPerl } from "./zeroperl-harness.mjs";

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const EXIFTOOL = "/work/exiftool.min.pl";
const ZTXT_TITLE = "zeroperl zTXt sample";

// ---------------------------------------------------------------------------
// PNG with a zTXt chunk (built here so no binary fixture is needed)
// ---------------------------------------------------------------------------

const CRC_TABLE = (() => {
  const table = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    table[n] = c >>> 0;
  }
  return table;
})();

export function crc32(bytes) {
  let c = 0xffffffff;
  for (const b of bytes) c = CRC_TABLE[(c ^ b) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

function pngChunk(type, data) {
  const typeBytes = Buffer.from(type, "latin1");
  const out = Buffer.alloc(12 + data.length);
  out.writeUInt32BE(data.length, 0);
  typeBytes.copy(out, 4);
  Buffer.from(data).copy(out, 8);
  out.writeUInt32BE(crc32(Buffer.concat([typeBytes, Buffer.from(data)])), 8 + data.length);
  return out;
}

export function buildZtxtPng(keyword, text) {
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(1, 0); // width
  ihdr.writeUInt32BE(1, 4); // height
  ihdr[8] = 8; // bit depth
  ihdr[9] = 0; // greyscale
  const ztxt = Buffer.concat([
    Buffer.from(keyword, "latin1"),
    Buffer.from([0, 0]), // keyword terminator, compression method 0 (zlib)
    deflateSync(Buffer.from(text, "latin1")),
  ]);
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    pngChunk("IHDR", ihdr),
    pngChunk("zTXt", ztxt),
    pngChunk("IDAT", deflateSync(Buffer.from([0, 0]))),
    pngChunk("IEND", Buffer.alloc(0)),
  ]);
}

// ---------------------------------------------------------------------------

function parseArgs(argv) {
  const opts = { wasm: null, exiftool: null, prefix: null, report: null, sizeJson: null };
  const keys = { "--wasm": "wasm", "--exiftool": "exiftool", "--prefix": "prefix", "--report": "report", "--size-json": "sizeJson" };
  for (let i = 0; i < argv.length; i++) {
    const key = keys[argv[i]];
    if (!key) throw new Error(`unknown argument ${argv[i]}`);
    opts[key] = argv[++i];
  }
  if (!opts.wasm || !opts.exiftool) {
    throw new Error("usage: exiftool-integration.mjs --wasm <file> --exiftool <file> [--prefix <dir>] [--report <md>] [--size-json <json>]");
  }
  return opts;
}

function trimOut(s) {
  return s.replace(/\s+$/, "");
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  const ctx = await loadContext({ wasmPath: opts.wasm, prefixDir: opts.prefix });
  const exiftool = new Uint8Array(await readFile(opts.exiftool));
  const datesJpg = new Uint8Array(
    Buffer.from((await readFile(path.join(repoRoot, "tests", "fixtures", "dates.jpg.b64"), "utf8")).replace(/\s+/g, ""), "base64"),
  );
  const ztxtPng = new Uint8Array(buildZtxtPng("Title", ZTXT_TITLE));

  const checks = [];
  function record(group, id, description, expected, actual, extra = "") {
    const pass = actual === expected;
    checks.push({ group, id, description, expected, actual, pass, extra });
    console.log(`${pass ? "PASS" : "FAIL"} ${id} ${description}`);
    if (!pass) {
      console.log(`  expected: ${JSON.stringify(expected)}`);
      console.log(`  actual:   ${JSON.stringify(actual)}`);
      if (extra) console.log(extra.split("\n").map((l) => `  ! ${l}`).join("\n"));
    }
    return pass;
  }

  async function perlCode(code) {
    const r = await runPerl(ctx, { code });
    return { out: trimOut(r.stdout), err: trimOut(r.stderr) + (r.result.success ? "" : `\n${r.result.error ?? ""}`) };
  }

  async function exif(args, { fileSystem = null, files = {}, env = {} } = {}) {
    const r = await runPerl(ctx, {
      fileSystem,
      files: fileSystem ? files : { [EXIFTOOL]: exiftool, ...files },
      script: EXIFTOOL,
      args,
      env,
    });
    const ok = r.result.success && r.result.exitCode === 0;
    const died = ok ? "" : `exit ${r.result.exitCode}: ${r.result.error ?? ""}`;
    return {
      out: trimOut(r.stdout),
      err: trimOut([r.stderr, died].filter(Boolean).join("\n")),
      ok,
      fileSystem: r.fileSystem,
    };
  }

  // --- environment -----------------------------------------------------------
  const env = await perlCode('printf "%vd", $^V');
  const perlVersion = env.out;
  const ver = await exif(["-ver"]);
  const exiftoolVersion = ver.out;
  console.log(`Perl ${perlVersion}, ExifTool ${exiftoolVersion}`);

  // --- "Verification in the guest" from zeroperl-changes.md --------------------
  let r = await perlCode("require POSIX; print POSIX::strftime('%Y-%m-%d', 0, 0, 0, 15, 0, 124)");
  record("proposal", "V1", "require POSIX; POSIX::strftime('%Y-%m-%d', 0, 0, 0, 15, 0, 124)", "2024-01-15", r.out, r.err);

  r = await perlCode("use constant FOO => 1; print FOO");
  record("proposal", "V2", "use constant FOO => 1 compiles", "1", r.out, r.err);

  r = await perlCode("require Time::Local; print Time::Local::timegm(5, 4, 3, 2, 0, 2020)");
  record("proposal", "V3", "Time::Local::timegm(5, 4, 3, 2, 0, 2020)", "1577934245", r.out, r.err);

  let e = await exif(["-d", "%Y-%m-%d %H:%M:%S", "-DateTimeOriginal", "/work/dates.jpg"], {
    files: { "/work/dates.jpg": datesJpg },
  });
  const v4Value = (e.out.match(/^Date\/Time Original\s*:\s*(.*)$/m) ?? [])[1] ?? e.out;
  record("proposal", "V4", "exiftool -d '%Y-%m-%d %H:%M:%S' -DateTimeOriginal (tag value)", "2024-01-15 12:00:00", v4Value, e.err);
  const v4Raw = e.out;

  // --- integration tests go-exiftool-wasm plans to add -------------------------
  e = await exif(["-s3", "-d", "%a %j %s %z %:z", "-DateTimeOriginal", "/work/dates.jpg"], {
    files: { "/work/dates.jpg": datesJpg },
  });
  record("integration", "I1", "-d with %a %j %s %z %:z (weekday, day of year, epoch, zone)", "Mon 015 1705320000 +0000 +00:00", e.out, e.err);

  e = await exif(["-FileModifyDate=2024:01:15 12:00:00+02:00", "/work/w1.jpg"], {
    files: { "/work/w1.jpg": datesJpg },
  });
  record("integration", "I2a", "write FileModifyDate=2024:01:15 12:00:00+02:00", "1 image files updated", e.out.trim(), e.err);
  const mtime = guestMtime(e.fileSystem, "/work/w1.jpg");
  record("integration", "I2b", "file modification time stored by the WASI host (epoch seconds)", "1705312800", String(mtime));
  e = await exif(["-s3", "-FileModifyDate", "/work/w1.jpg"], { fileSystem: e.fileSystem });
  record("integration", "I2c", "read back FileModifyDate (local time is UTC under WASI)", "2024:01:15 10:00:00+00:00", e.out, e.err);
  e = await exif(["-s3", "-d", "%s", "-FileModifyDate", "/work/w1.jpg"], { fileSystem: e.fileSystem });
  record("integration", "I2d", "read back FileModifyDate as epoch with -d %s", "1705312800", e.out, e.err);

  e = await exif(["-AllDates+=1:30", "/work/w2.jpg"], { files: { "/work/w2.jpg": datesJpg } });
  record("integration", "I3a", "write -AllDates+=1:30", "1 image files updated", e.out.trim(), e.err);
  const shiftedFs = e.fileSystem;
  e = await exif(["-s3", "-DateTimeOriginal", "-CreateDate", "-ModifyDate", "/work/w2.jpg"], { fileSystem: shiftedFs });
  record("integration", "I3b", "DateTimeOriginal, CreateDate, ModifyDate after the shift", "2024:01:15 13:30:00\n2024:01:15 13:30:00\n2024:01:15 13:30:00", e.out, e.err);
  e = await exif(["-s3", "-DateTimeOriginal", "/work/w2.jpg_original"], { fileSystem: shiftedFs });
  record("integration", "I3c", "backup w2.jpg_original keeps the original date", "2024:01:15 12:00:00", e.out, e.err);
  record("integration", "I3d", "no temporary file left behind", "absent", readGuestFile(shiftedFs, "/work/w2.jpg_exiftool_tmp") ? "present" : "absent");

  e = await exif(["-api", "TimeZone=America/New_York", "-s3", "-DateTimeOriginal", "/work/dates.jpg"], {
    files: { "/work/dates.jpg": datesJpg },
  });
  record("integration", "I4a", "-api TimeZone=America/New_York runs and reads the date", "2024:01:15 12:00:00", e.out, e.err);
  record("integration", "I4b", "-api TimeZone=... prints no warning or error", "", e.err);
  // Explicit POSIX rules make this comparison independent of host zone files.
  const tzArgs = ["-api", "TimeZone=EST5EDT,M3.2.0,M11.1.0", "-s3", "-d", "%z", "-DateTimeOriginal", "/work/dates.jpg"];
  const tzFiles = { "/work/dates.jpg": datesJpg };
  e = await exif(tzArgs, { files: tzFiles });
  const tzOffset = e.out;
  record("integration", "I4c", "ExifTool %z stays +0000 in default UTC mode", "+0000", e.err || e.out, e.err);
  e = await exif(tzArgs, { files: tzFiles, env: { ZEROPERL_TZ_RULES: "linux" } });
  const linuxTzOffset = e.out;
  record("integration", "I4d", "ExifTool %z honors TimeZone with Linux rules enabled", "-0500", e.err || e.out, e.err);

  e = await exif(["-s3", "-Title", "/work/ztxt.png"], { files: { "/work/ztxt.png": ztxtPng } });
  record("integration", "I5", "PNG zTXt Title (Compress::Zlib through constant)", ZTXT_TITLE, e.out, e.err);

  // --- report ----------------------------------------------------------------
  const failed = checks.filter((c) => !c.pass);
  if (opts.report) {
    const wasmBytes = (await stat(opts.wasm)).size;
    let sizes = null;
    if (opts.sizeJson) {
      try {
        sizes = JSON.parse(await readFile(opts.sizeJson, "utf8"));
      } catch {
        sizes = null;
      }
    }
    const md = buildReport({ checks, perlVersion, exiftoolVersion, wasmPath: opts.wasm, wasmBytes, sizes, v4Raw, tzOffset, linuxTzOffset, prefix: opts.prefix });
    await mkdir(path.dirname(path.resolve(opts.report)), { recursive: true });
    await writeFile(opts.report, md);
    console.log(`Report: ${opts.report}`);
  }
  console.log(failed.length ? `INTEGRATION_FAILED (${failed.length} of ${checks.length} checks)` : `INTEGRATION_OK (${checks.length} checks)`);
  process.exitCode = failed.length ? 1 : 0;
}

function cell(s) {
  return String(s).replace(/\|/g, "\\|").replace(/\n/g, "<br>") || "(empty)";
}

function kib(n) {
  return `${(n / 1024).toFixed(1)} KiB`;
}

export function buildReport({ checks, perlVersion, exiftoolVersion, wasmPath, wasmBytes, sizes, v4Raw, tzOffset, linuxTzOffset, prefix }) {
  const lines = [];
  const failed = checks.filter((c) => !c.pass);
  lines.push("# zeroperl changes for go-exiftool-wasm: verification report", "");
  lines.push(`Generated by \`tools/exiftool-integration.mjs\` on ${new Date().toISOString()}.`, "");
  lines.push(`- Perl: ${perlVersion}`);
  lines.push(`- ExifTool: ${exiftoolVersion}`);
  lines.push(`- zeroperl.wasm: ${path.basename(wasmPath)}, ${wasmBytes} bytes (${kib(wasmBytes)})`);
  lines.push(`- Perl prefix: ${prefix ? `external (${prefix})` : "embedded in zeroperl.wasm"}`);
  lines.push(`- Result: ${failed.length ? `**${failed.length} of ${checks.length} checks failed**` : `all ${checks.length} checks passed`}`, "");

  for (const [group, title] of [
    ["proposal", "Verification checks from zeroperl-changes.md"],
    ["integration", "Integration tests planned for go-exiftool-wasm"],
  ]) {
    lines.push(`## ${title}`, "", "| ID | Check | Expected | Actual | Result |", "| --- | --- | --- | --- | --- |");
    for (const c of checks.filter((x) => x.group === group)) {
      lines.push(`| ${c.id} | ${cell(c.description)} | ${cell(c.expected)} | ${cell(c.actual)} | ${c.pass ? "pass" : "**FAIL**"} |`);
    }
    lines.push("");
  }

  if (sizes) {
    lines.push("## Size", "");
    lines.push("| Part | Files | Raw | LZ4 |", "| --- | --- | --- | --- |");
    lines.push(`| Unicode tables (unicore) | ${sizes.unicore.files} | ${kib(sizes.unicore.raw)} | ${kib(sizes.unicore.lz4)} |`);
    const posix = sizes.groups.find((g) => /^lib\/\d+\.\d+\.\d+\/\*$/.test(g.group));
    if (posix) lines.push(`| top-level modules (${posix.group}, includes POSIX.pm) | ${posix.files} | ${kib(posix.raw)} | ${kib(posix.lz4)} |`);
    lines.push(`| whole Perl prefix | ${sizes.totals.files} | ${kib(sizes.totals.raw)} | ${kib(sizes.totals.lz4)} |`);
    lines.push("");
    lines.push("Raw is what the embedded SFS holds with `ZEROPERL_SFS_COMPRESS=false`; LZ4 is what it holds with `ZEROPERL_SFS_COMPRESS=true`. The zeroperl.wasm size above includes the embedded prefix.", "");
  }

  lines.push("## Corrections to zeroperl-changes.md", "");
  const corrections = [
    "**Finding 3 (Time::Local).** Time::Local was never missing: `lib/5.16.3/Time/Local.pm` was in the bundled library. It failed to load because it uses `constant`, and `constant.pm` needed the Unicode tables (finding 2). Change 3 needs no build change.",
    "**Finding 2 (Unicode tables), cause and reach.** The zeroperl build deleted `lib/<version>/unicore` (`tools/delete.txt`), and its step to restore `Heavy.pl` read a wrong path. Besides Time::Local, every module that uses `constant` failed to load: Encode, Data::Dumper, Compress::Zlib, IO::Uncompress::*, Time::Piece. zeroperl now keeps the tables for Perl 5.30 and earlier, minus test and source files, with comments stripped (`tools/unicore-strip.pl`); Perl 5.32 and later have the tables built in.",
    "**Change 1 (POSIX).** zeroperl provides `strftime` and `tzset` through `POSIX.pm` (`tools/posix-shim.pm`). The shim uses Time::Piece in default UTC mode and zeroperl's XS functions when a host time zone mode is enabled. These are the two POSIX functions ExifTool 13.55 calls (`lib/Image/ExifTool.pm` lines 2665, 6608 and 6662). Other POSIX functions raise `POSIX::<name> is not supported in zeroperl`.",
    `**Verification, exiftool -d check.** \`exiftool -d '%Y-%m-%d %H:%M:%S' -DateTimeOriginal FILE\` prints the tag name as well as the value (\`${v4Raw.split("\n")[0] ?? ""}\`). Add \`-s3\` to print only \`2024-01-15 12:00:00\`.`,
    `**Time zone behavior.** For the same \`-api TimeZone=EST5EDT,M3.2.0,M11.1.0\` option, \`%z\` gives \`${tzOffset}\` in default UTC mode (I4c). It gives \`${linuxTzOffset}\` with \`ZEROPERL_TZ_RULES=linux\` (I4d). Dates written with an explicit offset are stored as epoch seconds (I2b) and read back in UTC in default mode (I2c).`,
    "**FileModifyDate and date-shift writes need host WASI support.** ExifTool sets file times with `utime` (`path_filestat_set_times`, or `fd_filestat_set_times` through a handle) and replaces files with `rename` and `unlink`. The go-exiftool-wasm WASI host must implement these calls; this report verified them with zeroperl-ts, which needed them added.",
    "**Workarounds in go-exiftool-wasm.** Remove any `POSIX.pm`, `constant.pm`, `Time/Local.pm` or Unicode-table replacements it supplies, so they do not shadow the modules in the zeroperl library.",
    "**Constraint section.** The changes are to zeroperl's own build files (`tools/delete.txt`, `pipeline/prepare-prefix.sh`) plus new files (`tools/posix-shim.pm`, `tools/unicore-strip.pl` rewritten, `tools/check-prefix.pl`). No Perl or ExifTool source file changed.",
    "**zeroperl.dat.** zeroperl does not produce `zeroperl.dat`; wasm2go does, from `zeroperl.wasm`. Measure size changes on `zeroperl.wasm` here and on the wasm2go output in go-exiftool-wasm.",
  ];
  corrections.forEach((c, i) => lines.push(`${i + 1}. ${c}`));
  lines.push("");

  lines.push("## Other findings", "");
  lines.push(
    "- **Data::Dumper on Perl 5.16.3 (known defect, not fixed).** Now that `constant` loads, Data::Dumper's XS code runs and dies under WASI with `panic: snprintf buffer overflow`. ExifTool 13.55 does not load Data::Dumper. The zeroperl smoke and wasm tests report this as a known skip on Perl 5.16 only; any other Data::Dumper failure still fails them.",
    "",
  );

  if (failed.length) {
    lines.push("## Failed checks", "");
    for (const c of failed) {
      lines.push(`### ${c.id}: ${c.description}`, "", "```", `expected: ${c.expected}`, `actual:   ${c.actual}`, c.extra ? `stderr:\n${c.extra}` : "", "```", "");
    }
  }
  return `${lines.join("\n")}\n`;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main().catch((err) => {
    console.error(err instanceof Error ? err.stack : String(err));
    process.exitCode = 1;
  });
}

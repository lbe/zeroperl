#!/usr/bin/env node
// Runs tests/tz/measure/measure.pl's measurements in zeroperl.wasm for one
// time zone mode and compares the output with a golden table measured with
// native Perl (tests/tz/golden).
//
// Usage:
//   node tools/tz-conformance.mjs --wasm <zeroperl.wasm> --exiftool <exiftool.min.pl>
//        --mode linux|darwin|freebsd|windows --golden <tests/tz/golden/X.txt>
//        [--zoneinfo <dir>] [--prefix <perl-wasi-prefix>] [--out <file>]
//
// --zoneinfo is the host copy of the zone directory of the machine the golden
// table was measured on (Unix modes). It is mounted in the guest at the path
// the golden table shows, and its America/Chicago at /etc/localtime, as on
// that machine.
//
// measure.pl runs each script in a new process. Here each one runs in a new
// zeroperl instance, with the same working directory, script paths and
// environment, so that the output can be compared line by line. The four
// header lines (Perl version, libs, system zone, TZ) are not compared.
//
// Windows: measure.pl prints "perl stat N, Windows M", where M is the file
// time that Windows reports. The guest prints "perl stat N" only, and N is
// compared with the golden N. Strawberry Perl 5.16.3's msvcrt utime and stat
// are off by an hour for some files; for that version N may also equal M,
// and the runner says so for each such line. The files w/a.txt and w/b.txt
// get the times M, which native ExifTool reads on Windows. Windows has no
// empty environment variables, so TZ='' runs with TZ unset, as natively.
// Strawberry Perl 5.16.3 ships Time::Local 1.2300, where zeroperl 5.16.3 has
// core Perl's 1.2000, as native Perl 5.16.3 on Unix does. The two differ
// only for seconds between 59 and 60, which ExifTool never passes, so for
// that version the runner also accepts 1.2000 in mk.pl's version lines.

import { readFile, writeFile } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { MemoryFileSystem, loadContext, mountDirectory, runPerl } from "./zeroperl-harness.mjs";

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const MEASURE = path.join(repoRoot, "tests", "tz", "measure");
const EXIFTOOL = "/work/exiftool.min.pl";
const WINDOWS_ZONE =
  "360;Central Standard Time;0;0,11,0,1,2,0,0;Central Daylight Time;-60;0,3,0,2,2,0,0";

function parseArgs(argv) {
  const opts = {};
  for (let i = 0; i < argv.length; i += 2) {
    const key = argv[i].replace(/^--/, "");
    opts[key] = argv[i + 1];
  }
  for (const k of ["wasm", "exiftool", "mode", "golden"]) {
    if (!opts[k]) throw new Error(`--${k} is required`);
  }
  if (opts.mode !== "windows" && !opts.zoneinfo) throw new Error("--zoneinfo is required");
  return opts;
}

// Perl single-quoted string.
function q(s) {
  return `'${s.replace(/\\/g, "\\\\").replace(/'/g, "\\'")}'`;
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  const windows = opts.mode === "windows";
  const golden = (await readFile(opts.golden, "utf8")).replace(/\r/g, "").split("\n");
  const goldenVersion = (golden[0].match(/perl v(\d+\.\d+\.\d+)/) || [])[1];

  // The working directory and zone directory of the golden run.
  let cwd = "/work/run";
  let zonedir = null;
  if (!windows) {
    for (const line of golden) {
      const m = line.match(/^'(\/[^']+)\/tz\.pl'/);
      if (m) cwd = m[1];
      const z = line.match(/^'(\/[^']+)\/America\/New_York'/);
      if (z && !zonedir && !z[1].endsWith("/tzdir")) zonedir = z[1];
    }
    if (!zonedir) throw new Error("no zone directory in the golden table");
  }

  const ctx = await loadContext({ wasmPath: opts.wasm, prefixDir: opts.prefix ?? null });
  const fs = new MemoryFileSystem({ "/": "" });
  if (ctx.prefixDir) await mountDirectory(fs, ctx.prefixDir, "/prefix");
  fs.ensureDir("/work");
  fs.addFile(EXIFTOOL, new Uint8Array(await readFile(opts.exiftool)));
  fs.ensureDir(cwd);
  for (const s of ["tz.pl", "tzx.pl", "mk.pl", "sf.pl"]) {
    fs.addFile(`${cwd}/${s}`, new Uint8Array(await readFile(path.join(MEASURE, s))));
  }
  if (!windows) {
    await mountDirectory(fs, opts.zoneinfo, zonedir);
    fs.ensureDir("/etc");
    fs.addFile("/etc/localtime", new Uint8Array(await readFile(path.join(opts.zoneinfo, "America", "Chicago"))));
  }

  const baseEnv = { ZEROPERL_TZ_RULES: opts.mode };
  if (windows) baseEnv.ZEROPERL_TZ_WINDOWS = WINDOWS_ZONE;

  let out = "";
  const print = (s) => {
    out += s;
  };

  // One "process": Perl code run in cwd with TZ as given (undefined: unset).
  async function proc(code, tz, extraEnv = {}) {
    const env = { ...baseEnv, ...extraEnv };
    if (tz !== undefined && !(windows && tz === "")) env.TZ = tz;
    const r = await runPerl(ctx, {
      fileSystem: fs,
      code: `chdir ${q(cwd)} or die "chdir: $!";\n${code}`,
      env,
    });
    let text = r.stdout;
    if (r.stderr) process.stderr.write(r.stderr);
    if (!r.result.success || (r.result.exitCode ?? 0) !== 0) {
      text += `  (exit status ${r.result.exitCode ?? 255})\n`;
      if (r.result.error) process.stderr.write(`${r.result.error}\n`);
    }
    return text;
  }
  // The shim has no POSIX::mktime; mk.pl gets zeroperl's internal one,
  // which does what POSIX::mktime does natively.
  const script = (name) =>
    (name === "mk.pl" ? "require POSIX; { no warnings; *POSIX::mktime = \\&ZeroPerl::TZ::mktime; }\n" : "") +
    `$0 = ${q(name)}; @ARGV = (); do ${q(`${cwd}/${name}`)}; die $@ if $@;`;
  const exiftool = (args) =>
    `$0 = ${q(EXIFTOOL)}; @ARGV = (${args.map(q).join(", ")}); do ${q(EXIFTOOL)}; die $@ if $@;`;
  const mtime = async (f) => (await proc(`print "perl stat ", (stat ${q(f)})[9];`)).trim();

  const zones = [
    undefined, "", "EST5EDT", "EST5EDT,M3.2.0,M11.1.0", "EST5EDT,M4.1.0,M10.5.0",
    "America/New_York", ":America/New_York", "CET-1CEST", "<+0530>-5:30", "IST-5:30",
    "Bogus/Zone", "EST5", "UTC", " ", "XST5XDT", "EST+5EDT", "est5edt", "EST5EDT4",
    "EST5:30EDT", "AEST-10AEDT",
  ];

  print("\n== localtime table (tz.pl)\n");
  for (const tz of zones) print(await proc(script("tz.pl"), tz));

  print("\n== DST changes (tzx.pl)\n");
  for (const tz of [undefined, "EST5EDT", "CET-1CEST"]) print(await proc(script("tzx.pl"), tz));

  if (!windows) {
    fs.ensureDir(`${cwd}/tzdir/America`);
    fs.addFile(
      `${cwd}/tzdir/America/New_York`,
      new Uint8Array(await readFile(path.join(opts.zoneinfo, "Asia", "Tokyo"))),
    );
    print("\n== zone file lookup (tz.pl)\n");
    for (const tz of [
      "CST6CDT", "GMT0", `${zonedir}/EST5EDT`, `${zonedir}/America/New_York`,
      `:${zonedir}/America/New_York`, `${cwd}/tzdir/America/New_York`,
      "./tzdir/America/New_York", "/nonexistent/Zone", `${cwd}/tz.pl`,
      "America/../America/New_York",
    ]) {
      print(await proc(script("tz.pl"), tz));
    }
    print("-- TZDIR=<cwd>/tzdir\n");
    print(await proc(script("tz.pl"), "America/New_York", { TZDIR: `${cwd}/tzdir` }));
  }

  print("\n== mktime and timelocal (mk.pl)\n");
  for (const tz of [undefined, "America/New_York", "CET-1CEST", "Europe/Berlin", "EST5EDT"]) {
    print(await proc(script("mk.pl"), tz));
  }

  print("\n== strftime with six fields (sf.pl)\n");
  for (const tz of [undefined, "America/New_York", "EST5EDT", "CET-1CEST"]) {
    print(await proc(script("sf.pl"), tz));
  }

  fs.ensureDir(`${cwd}/w`);
  const newFile = (f, epoch) =>
    proc(
      `open my $fh, '>', ${q(f)} or die "${f}: $!"; print $fh "x\\n"; close $fh;` +
        (epoch === undefined ? "" : ` utime ${epoch}, ${epoch}, ${q(f)};`),
    );
  print("\n== exiftool read: files with mtimes A (1705320000) and B (1721044800)\n");
  const fileTime = (f, epoch) => {
    if (!windows) return epoch;
    const m = golden.join("\n").match(new RegExp(`^-- ${f}: perl stat \\d+, Windows (\\d+)$`, "m"));
    return m ? Number(m[1]) : epoch;
  };
  await newFile("w/a.txt", fileTime("w/a.txt", 1705320000));
  await newFile("w/b.txt", fileTime("w/b.txt", 1721044800));
  print(`-- w/a.txt: ${await mtime("w/a.txt")}\n`);
  print(`-- w/b.txt: ${await mtime("w/b.txt")}\n`);
  for (const opt of [undefined, "EST5EDT", "America/New_York", "CET-1CEST", "Bogus/Zone"]) {
    print(`-- ${opt === undefined ? "none" : `-api TimeZone=${opt}`}\n`);
    const api = opt === undefined ? [] : ["-api", `TimeZone=${opt}`];
    print(
      await proc(
        exiftool([...api, "-s3", "-FileModifyDate", "-d", "%Y-%m-%d %H:%M:%S %z %Z", "w/a.txt", "w/b.txt"]),
        undefined,
      ),
    );
  }

  print("\n== exiftool write -FileModifyDate\n");
  for (const [val, opt] of [
    ["2024:01:15 12:00:00", undefined],
    ["2024:01:15 12:00:00", "EST5EDT"],
    ["2024:03:10 02:30:00", undefined],
    ["2024:11:03 01:30:00", undefined],
  ]) {
    const api = opt === undefined ? [] : ["-api", `TimeZone=${opt}`];
    await newFile("w/c.txt");
    print(await proc(exiftool(["-q", ...api, `-FileModifyDate=${val}`, "w/c.txt"]), undefined));
    print(`-- '${val}'${opt === undefined ? "" : ` -api TimeZone=${opt}`}: ${await mtime("w/c.txt")}, read back: `);
    print(await proc(exiftool([...api, "-s3", "-FileModifyDate", "w/c.txt"]), undefined));
    await proc(`unlink 'w/c.txt', 'w/c.txt_original';`);
  }
  print("\n== done\n");

  if (opts.out) await writeFile(opts.out, out);

  // Compare with the golden table, without its four header lines.
  const got = out.split("\n");
  const want = golden.slice(4);
  let diffs = 0;
  let excused = 0;
  const n = Math.max(got.length, want.length);
  for (let i = 0; i < n; i++) {
    let w = want[i] ?? "";
    const g = got[i] ?? "";
    if (windows) {
      const m = w.match(/perl stat (\d+), Windows (\d+)/);
      if (m) {
        w = w.replace(/, Windows \d+/, "");
        if (g !== w && goldenVersion === "5.16.3" && g === w.replace(`perl stat ${m[1]}`, `perl stat ${m[2]}`)) {
          console.log(`excused (5.16.3 msvcrt stat): ${g}`);
          excused++;
          continue;
        }
      }
    }
    if (
      windows &&
      goldenVersion === "5.16.3" &&
      /^TZ=\S+ Time::Local 1\.2300$/.test(w) &&
      g === w.replace(/1\.2300$/, "1.2000")
    ) {
      console.log(`excused (5.16.3 Time::Local 1.2000): ${g}`);
      excused++;
      continue;
    }
    if (g.trimEnd() !== w.trimEnd()) {
      diffs++;
      console.log(`want: ${w}\n got: ${g}`);
    }
  }
  console.log(`${opts.mode} vs ${path.basename(opts.golden)}: ${n} lines, ${diffs} differ, ${excused} excused`);
  process.exitCode = diffs ? 1 : 0;
}

main().catch((e) => {
  console.error(e);
  process.exitCode = 2;
});

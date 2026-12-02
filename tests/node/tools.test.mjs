// Unit tests for the Node test tooling in tools/.
// Run: node --test tests/node   (needs tools/node_modules: npm --prefix tools ci)

import assert from "node:assert/strict";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";
import { test } from "node:test";
import { inflateSync } from "node:zlib";

import { buildReport, buildZtxtPng, crc32 } from "../../tools/exiftool-integration.mjs";
import {
  buildReport as buildSizeReport,
  formatReport,
  groupFor,
  parseArgs,
} from "../../tools/prefix-size-report.mjs";
import { parseTap } from "../../tools/wasm-unit.mjs";

// --- wasm-unit.mjs: parseTap ------------------------------------------------

test("parseTap: all ok with a matching plan passes", () => {
  const tap = parseTap("ok 1 - a\nok 2 - b\n1..2\n");
  assert.equal(tap.passed, true);
  assert.equal(tap.results.length, 2);
  assert.equal(tap.failed.length, 0);
});

test("parseTap: a not ok fails and is reported", () => {
  const tap = parseTap("ok 1 - a\nnot ok 2 - b\n1..2\n");
  assert.equal(tap.passed, false);
  assert.deepEqual(tap.failed.map((f) => f.name), ["b"]);
});

test("parseTap: a missing plan fails", () => {
  const tap = parseTap("ok 1 - a\n");
  assert.equal(tap.planOk, false);
  assert.equal(tap.passed, false);
});

test("parseTap: a plan that does not match the results fails", () => {
  const tap = parseTap("ok 1 - a\n1..2\n");
  assert.equal(tap.planOk, false);
  assert.equal(tap.passed, false);
});

test("parseTap: no results fails even with a plan", () => {
  assert.equal(parseTap("1..0\n").passed, false);
});

test("parseTap: a skip counts as ok and keeps its reason in the name", () => {
  const tap = parseTap("ok 1 - x # SKIP known defect\n1..1\n");
  assert.equal(tap.passed, true);
  assert.match(tap.results[0].name, / # SKIP known defect$/);
});

test("parseTap: diagnostics and other output are ignored", () => {
  const tap = parseTap("perl version\nok 1 - a\n#   got: 'x'\n1..1\n");
  assert.equal(tap.passed, true);
  assert.equal(tap.results.length, 1);
});

// --- prefix-size-report.mjs -------------------------------------------------

test("groupFor: groups files under lib/<version> by first component", () => {
  assert.equal(groupFor("lib/5.16.3/Time/Local.pm"), "lib/5.16.3/Time");
  assert.equal(groupFor("lib/5.16.3/POSIX.pm"), "lib/5.16.3/*");
  assert.equal(groupFor("lib/5.16.3/wasm32-wasi/Image/ExifTool.pm"), "lib/5.16.3/wasm32-wasi");
});

test("groupFor: splits unicore into its subdirectories", () => {
  assert.equal(groupFor("lib/5.16.3/unicore/lib/Perl/Word.pl"), "lib/5.16.3/unicore/lib");
  assert.equal(groupFor("lib/5.16.3/unicore/To/Upper.pl"), "lib/5.16.3/unicore/To");
  assert.equal(groupFor("lib/5.16.3/unicore/Heavy.pl"), "lib/5.16.3/unicore/*");
});

test("groupFor: paths outside lib/<version>", () => {
  assert.equal(groupFor("README"), "*");
  assert.equal(groupFor("bin/exiftool"), "bin");
  assert.equal(groupFor("lib/site_perl/5.16.3/X.pm"), "lib/site_perl");
});

test("parseArgs: reads the prefix and options", () => {
  assert.deepEqual(parseArgs(["p", "--wasm", "w", "--json", "j", "--text", "t"]), {
    prefix: "p",
    wasm: "w",
    json: "j",
    text: "t",
  });
});

test("parseArgs: rejects missing values, unknown options and extra arguments", () => {
  assert.throws(() => parseArgs([]), /missing prefixDir/);
  assert.throws(() => parseArgs(["p", "--wasm"]), /--wasm needs a value/);
  assert.throws(() => parseArgs(["p", "--bogus", "x"]), /unknown option/);
  assert.throws(() => parseArgs(["p", "q"]), /unexpected argument/);
});

test("buildReport/formatReport: sizes, unicore total and wasm size", () => {
  const dir = mkdtempSync(path.join(tmpdir(), "size-report-"));
  try {
    const lib = path.join(dir, "lib", "5.16.3");
    mkdirSync(path.join(lib, "unicore", "lib", "Perl"), { recursive: true });
    mkdirSync(path.join(lib, "Time"), { recursive: true });
    writeFileSync(path.join(lib, "POSIX.pm"), "x".repeat(1000));
    writeFileSync(path.join(lib, "Time", "Local.pm"), "y".repeat(500));
    writeFileSync(path.join(lib, "unicore", "Heavy.pl"), "z".repeat(300));
    writeFileSync(path.join(lib, "unicore", "lib", "Perl", "Word.pl"), "w".repeat(200));
    const wasm = path.join(dir, "z.wasm");
    writeFileSync(wasm, Buffer.alloc(4096));

    const report = buildSizeReport(dir, wasm);
    assert.equal(report.totals.files, 4 + 1);
    assert.equal(report.totals.raw, 1000 + 500 + 300 + 200 + 4096);
    assert.equal(report.unicore.files, 2);
    assert.equal(report.unicore.raw, 500);
    assert.ok(report.unicore.lz4 > 0 && report.unicore.lz4 < 500, "repetitive data compresses");
    assert.equal(report.wasm.bytes, 4096);
    assert.equal(report.groups[0].group, "*", "largest group first");

    const text = formatReport(report);
    assert.match(text, /^lib\/5\.16\.3\/unicore\/lib\s+1\s/m);
    assert.match(text, /^unicore \(all\)\s+2\s/m);
    assert.match(text, /zeroperl\.wasm: 4096 bytes/);
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
});

// --- exiftool-integration.mjs -----------------------------------------------

test("crc32 matches the standard check value", () => {
  assert.equal(crc32(Buffer.from("123456789")), 0xcbf43926);
  assert.equal(crc32(Buffer.alloc(0)), 0);
});

function readChunks(png) {
  const chunks = [];
  let off = 8;
  while (off < png.length) {
    const len = png.readUInt32BE(off);
    const type = png.subarray(off + 4, off + 8).toString("latin1");
    const data = png.subarray(off + 8, off + 8 + len);
    const crc = png.readUInt32BE(off + 8 + len);
    chunks.push({ type, data, crc, expected: crc32(png.subarray(off + 4, off + 8 + len)) });
    off += 12 + len;
  }
  return chunks;
}

test("buildZtxtPng: valid PNG structure with a compressed text chunk", () => {
  const png = buildZtxtPng("Title", "hello zTXt");
  assert.deepEqual([...png.subarray(0, 8)], [0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
  const chunks = readChunks(png);
  assert.deepEqual(chunks.map((c) => c.type), ["IHDR", "zTXt", "IDAT", "IEND"]);
  for (const c of chunks) assert.equal(c.crc, c.expected, `${c.type} CRC`);

  const ihdr = chunks[0].data;
  assert.equal(ihdr.readUInt32BE(0), 1);
  assert.equal(ihdr.readUInt32BE(4), 1);

  const ztxt = chunks[1].data;
  const nul = ztxt.indexOf(0);
  assert.equal(ztxt.subarray(0, nul).toString("latin1"), "Title");
  assert.equal(ztxt[nul + 1], 0, "compression method 0");
  assert.equal(inflateSync(ztxt.subarray(nul + 2)).toString("latin1"), "hello zTXt");

  assert.deepEqual([...inflateSync(chunks[2].data)], [0, 0], "one greyscale scanline");
  assert.equal(chunks[3].data.length, 0);
});

const passing = [
  { group: "proposal", id: "V1", description: "a | b", expected: "x", actual: "x", pass: true, extra: "" },
  { group: "integration", id: "I1", description: "c", expected: "y", actual: "y", pass: true, extra: "" },
];

const sizes = {
  groups: [
    { group: "lib/5.16.3/wasm32-wasi", files: 3, raw: 9000, lz4: 4000 },
    { group: "lib/5.16.3/unicore/*", files: 7, raw: 2048, lz4: 1024 },
    { group: "lib/5.16.3/*", files: 124, raw: 4096, lz4: 2048 },
  ],
  unicore: { files: 873, raw: 2048 * 1024, lz4: 1024 * 1024 },
  totals: { files: 1746, raw: 15 * 1024 * 1024, lz4: 7 * 1024 * 1024 },
};

function report(overrides = {}) {
  return buildReport({
    checks: passing,
    perlVersion: "5.16.3",
    exiftoolVersion: "13.55",
    wasmPath: "/x/zeroperl.wasm",
    wasmBytes: 2048,
    sizes,
    v4Raw: "Date/Time Original              : 2024-01-15 12:00:00",
    tzOffset: "+0000",
    linuxTzOffset: "-0500",
    prefix: null,
    ...overrides,
  });
}

test("buildReport: header, result line and check tables", () => {
  const md = report();
  assert.match(md, /^# zeroperl changes for go-exiftool-wasm: verification report/m);
  assert.match(md, /- Perl: 5\.16\.3/);
  assert.match(md, /- Result: all 2 checks passed/);
  assert.match(md, /- Perl prefix: embedded in zeroperl\.wasm/);
  assert.match(md, /\| V1 \| a \\\| b \| x \| x \| pass \|/, "pipes in cells are escaped");
  assert.match(md, /\| I1 \| c \| y \| y \| pass \|/);
  assert.doesNotMatch(md, /## Failed checks/);
});

test("buildReport: size table uses the lib/<version>/* row, not unicore/*", () => {
  const md = report();
  assert.match(md, /\| Unicode tables \(unicore\) \| 873 \| 2048\.0 KiB \| 1024\.0 KiB \|/);
  assert.match(md, /\| top-level modules \(lib\/5\.16\.3\/\*, includes POSIX\.pm\) \| 124 \| 4\.0 KiB \| 2\.0 KiB \|/);
  assert.doesNotMatch(md, /top-level modules \(lib\/5\.16\.3\/unicore/);
});

test("buildReport: no size section without size data", () => {
  assert.doesNotMatch(report({ sizes: null }), /## Size/);
});

test("buildReport: corrections quote the observed output", () => {
  const md = report();
  assert.match(md, /prints the tag name as well as the value \(`Date\/Time Original\s+: 2024-01-15 12:00:00`\)/);
  assert.match(md, /`%z` gives `\+0000` in default UTC mode/);
  assert.match(md, /gives `-0500` with `ZEROPERL_TZ_RULES=linux`/);
  assert.match(md, /## Other findings/);
});

test("buildReport: failures are counted and detailed", () => {
  const checks = [...passing, { group: "integration", id: "I9", description: "d", expected: "1", actual: "2", pass: false, extra: "boom" }];
  const md = report({ checks, prefix: "/p" });
  assert.match(md, /- Result: \*\*1 of 3 checks failed\*\*/);
  assert.match(md, /\| I9 \| d \| 1 \| 2 \| \*\*FAIL\*\* \|/);
  assert.match(md, /### I9: d\n\n```\nexpected: 1\nactual:   2\nstderr:\nboom\n```/);
  assert.match(md, /- Perl prefix: external \(\/p\)/);
});

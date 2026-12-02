#!/usr/bin/env node
// Report how much each part of a zeroperl Perl prefix adds to the build.
//
// Usage:
//   node tools/prefix-size-report.mjs <prefixDir> [--wasm <zeroperl.wasm>]
//        [--json <out.json>] [--text <out.txt>]
//
// For every group of files the report gives the raw size (what the SFS
// embeds with ZEROPERL_SFS_COMPRESS=false) and the LZ4-frame size (what it
// embeds with ZEROPERL_SFS_COMPRESS=true; same encoder as tools/sfs.js).
// Files under lib/<version>/ are grouped by their first path component,
// except unicore, which is split into its subdirectories so the cost of
// the Unicode tables is visible.

import { mkdirSync, readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import path from "node:path";
import { fileURLToPath } from "node:url";

const require = createRequire(import.meta.url);
const lz4 = require("lz4");

function usage(code) {
  console.error(
    "usage: prefix-size-report.mjs <prefixDir> [--wasm <file>] [--json <file>] [--text <file>]",
  );
  process.exit(code);
}

export function parseArgs(argv) {
  const opts = { prefix: null, wasm: null, json: null, text: null };
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === "--wasm" || arg === "--json" || arg === "--text") {
      const value = argv[++i];
      if (!value) throw new Error(`${arg} needs a value`);
      opts[arg.slice(2)] = value;
    } else if (arg.startsWith("--")) {
      throw new Error(`unknown option ${arg}`);
    } else if (!opts.prefix) {
      opts.prefix = arg;
    } else {
      throw new Error(`unexpected argument ${arg}`);
    }
  }
  if (!opts.prefix) throw new Error("missing prefixDir");
  return opts;
}

function walk(dir, base = dir, out = []) {
  for (const entry of readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) walk(full, base, out);
    else if (entry.isFile()) out.push(path.relative(base, full).split(path.sep).join("/"));
  }
  return out;
}

// Group key for a prefix-relative path such as lib/5.16.3/unicore/lib/Perl/Word.pl.
export function groupFor(relPath) {
  const parts = relPath.split("/");
  if (parts[0] === "lib" && parts.length >= 3 && /^\d+\.\d+\.\d+$/.test(parts[1])) {
    const version = parts[1];
    const rest = parts.slice(2);
    if (rest[0] === "unicore") {
      return rest.length > 2 ? `lib/${version}/unicore/${rest[1]}` : `lib/${version}/unicore/*`;
    }
    if (rest.length === 1) return `lib/${version}/*`;
    return `lib/${version}/${rest[0]}`;
  }
  if (parts.length === 1) return "*";
  return parts.slice(0, Math.min(parts.length - 1, 2)).join("/");
}

export function buildReport(prefixDir, wasmPath) {
  const files = walk(prefixDir).sort();
  const groups = new Map();
  const totals = { files: 0, raw: 0, lz4: 0 };
  const unicore = { files: 0, raw: 0, lz4: 0 };
  for (const rel of files) {
    const raw = readFileSync(path.join(prefixDir, rel));
    const comp = lz4.encode(raw).length;
    const key = groupFor(rel);
    const group = groups.get(key) ?? { group: key, files: 0, raw: 0, lz4: 0 };
    group.files += 1;
    group.raw += raw.length;
    group.lz4 += comp;
    groups.set(key, group);
    totals.files += 1;
    totals.raw += raw.length;
    totals.lz4 += comp;
    if (/^lib\/[^/]+\/(wasm32-wasi\/)?unicore\//.test(rel)) {
      unicore.files += 1;
      unicore.raw += raw.length;
      unicore.lz4 += comp;
    }
  }
  const report = {
    prefix: path.resolve(prefixDir),
    groups: [...groups.values()].sort((a, b) => b.raw - a.raw || a.group.localeCompare(b.group)),
    unicore,
    totals,
  };
  if (wasmPath) report.wasm = { path: path.resolve(wasmPath), bytes: statSync(wasmPath).size };
  return report;
}

function kib(n) {
  return (n / 1024).toFixed(1).padStart(10);
}

export function formatReport(report) {
  const lines = [];
  lines.push(`Prefix: ${report.prefix}`);
  lines.push(`${"group".padEnd(44)} ${"files".padStart(6)} ${"raw KiB".padStart(10)} ${"lz4 KiB".padStart(10)}`);
  for (const g of report.groups) {
    lines.push(`${g.group.padEnd(44)} ${String(g.files).padStart(6)} ${kib(g.raw)} ${kib(g.lz4)}`);
  }
  const u = report.unicore;
  lines.push(`${"unicore (all)".padEnd(44)} ${String(u.files).padStart(6)} ${kib(u.raw)} ${kib(u.lz4)}`);
  const t = report.totals;
  lines.push(`${"total".padEnd(44)} ${String(t.files).padStart(6)} ${kib(t.raw)} ${kib(t.lz4)}`);
  if (report.wasm) lines.push(`zeroperl.wasm: ${report.wasm.bytes} bytes (${kib(report.wasm.bytes).trim()} KiB)`);
  return `${lines.join("\n")}\n`;
}

function main() {
  let opts;
  try {
    opts = parseArgs(process.argv.slice(2));
  } catch (err) {
    console.error(err.message);
    usage(2);
  }
  const report = buildReport(opts.prefix, opts.wasm);
  const text = formatReport(report);
  process.stdout.write(text);
  for (const [file, content] of [
    [opts.json, `${JSON.stringify(report, null, 2)}\n`],
    [opts.text, text],
  ]) {
    if (!file) continue;
    mkdirSync(path.dirname(path.resolve(file)), { recursive: true });
    writeFileSync(file, content);
  }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main();
}

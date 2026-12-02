#!/usr/bin/env node
// Runs the Perl test scripts in tests/wasm/t inside zeroperl.wasm.
//
// Usage:
//   node tools/wasm-unit.mjs <zeroperl.wasm> [--prefix <perl-wasi-prefix>]
//
// --prefix mounts an external Perl prefix for builds made with
// ZEROPERL_EMBED_PREFIX=false. Each script runs in a fresh interpreter with
// tests/wasm/lib (ZTest.pm) on PERL5LIB and must print TAP: "ok N - ...",
// "not ok N - ..." and a final "1..N" plan. A script fails if it exits
// non-zero, reports "not ok", or its plan does not match its results.

import { readdir, readFile } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { loadContext, runPerl } from "./zeroperl-harness.mjs";

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const testDir = path.join(repoRoot, "tests", "wasm", "t");
const libDir = path.join(repoRoot, "tests", "wasm", "lib");

export function parseTap(output) {
  const results = [];
  let plan = null;
  for (const line of output.split("\n")) {
    const m = line.match(/^(not )?ok (\d+)(?: - (.*))?$/);
    if (m) results.push({ ok: !m[1], number: Number(m[2]), name: m[3] ?? "" });
    const p = line.match(/^1\.\.(\d+)$/);
    if (p) plan = Number(p[1]);
  }
  const failed = results.filter((r) => !r.ok);
  const planOk = plan !== null && plan === results.length && results.length > 0;
  return { results, plan, failed, planOk, passed: failed.length === 0 && planOk };
}

function parseArgs(argv) {
  const opts = { wasm: null, prefix: null };
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === "--prefix") opts.prefix = argv[++i];
    else if (!opts.wasm) opts.wasm = argv[i];
    else throw new Error(`unexpected argument ${argv[i]}`);
  }
  if (!opts.wasm) throw new Error("usage: wasm-unit.mjs <zeroperl.wasm> [--prefix <dir>]");
  return opts;
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  const ctx = await loadContext({ wasmPath: opts.wasm, prefixDir: opts.prefix, libDirs: [libDir] });
  const scripts = (await readdir(testDir)).filter((f) => f.endsWith(".pl")).sort();
  if (scripts.length === 0) throw new Error(`no test scripts in ${testDir}`);

  let failures = 0;
  for (const name of scripts) {
    const source = await readFile(path.join(testDir, name));
    const guest = `/work/${name}`;
    const { result, stdout, stderr } = await runPerl(ctx, {
      files: { [guest]: new Uint8Array(source) },
      script: guest,
      env: name === "linux-tzif.pl" ? { ZEROPERL_TZ_RULES: "linux" } : {},
    });
    const tap = parseTap(stdout);
    const ok = tap.passed && result.success && result.exitCode === 0;
    console.log(`${ok ? "PASS" : "FAIL"} ${name} (${tap.results.length - tap.failed.length}/${tap.results.length})`);
    for (const s of tap.results.filter((r) => r.ok && / # SKIP /.test(r.name))) {
      console.log(`  skipped ${s.number} - ${s.name}`);
    }
    if (!ok) {
      failures++;
      for (const f of tap.failed) console.log(`  not ok ${f.number} - ${f.name}`);
      if (!tap.planOk) console.log(`  plan: ${tap.plan ?? "missing"}, results: ${tap.results.length}`);
      if (!result.success || result.exitCode !== 0) {
        console.log(`  exit code ${result.exitCode}${result.error ? `: ${result.error}` : ""}`);
      }
      console.log(stdout.split("\n").map((l) => `  | ${l}`).join("\n"));
      if (stderr.trim()) console.log(stderr.split("\n").map((l) => `  ! ${l}`).join("\n"));
    } else if (stderr.trim()) {
      console.log(stderr.split("\n").map((l) => `  ! ${l}`).join("\n"));
    }
  }
  console.log(failures ? `WASM_UNIT_FAILED (${failures} of ${scripts.length} scripts)` : "WASM_UNIT_OK");
  process.exitCode = failures ? 1 : 0;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main().catch((err) => {
    console.error(err instanceof Error ? err.stack : String(err));
    process.exitCode = 1;
  });
}

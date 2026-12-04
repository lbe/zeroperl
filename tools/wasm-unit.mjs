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
//
// It also tests the exported functions that the scripts cannot reach.

import { readdir, readFile } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { ZeroPerl } from "@6over3/zeroperl-ts";
import { decodeChunk, loadContext, MemoryFileSystem, runPerl } from "./zeroperl-harness.mjs";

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

/** Tests zeroperl_eval's context argument and zeroperl_run_file on embedded files. */
async function testExports(ctx) {
  let stdout = "";
  const perl = await ZeroPerl.create({
    fetch: async () => new Response(ctx.wasm, { headers: { "content-type": "application/wasm" } }),
    fileSystem: new MemoryFileSystem({ "/": "" }),
    env: ctx.prefixDir ? { PERL5LIB: "/none" } : {},
    stdout: (chunk) => {
      stdout += decodeChunk(chunk);
    },
  });
  const errors = [];
  const evalPerl = async (code, context) => {
    stdout = "";
    const ptr = perl.writeCString(code);
    const exitCode = await perl.exports.zeroperl_eval(ptr, context, 0, 0);
    perl.exports.free(ptr);
    perl.flush();
    return { exitCode, stdout };
  };
  const check = (name, actual, expected) => {
    if (actual !== expected) errors.push(`${name}: expected ${expected}, got ${actual}`);
  };
  try {
    for (const [context, name] of ["void", "scalar", "list"].entries()) {
      const r = await evalPerl("print defined wantarray ? (wantarray ? 'list' : 'scalar') : 'void'; (1, 2, 3)", context);
      check(`eval in ${name} context`, r.stdout, name);
      check(`exit code in ${name} context`, r.exitCode, 0);
      check(`die in ${name} context`, (await evalPerl("die 'x'", context)).exitCode, -1);
    }
    if (!ctx.prefixDir) {
      const dir = `/zeroperl/lib/${(await evalPerl("printf '%vd', $^V", 1)).stdout}`;
      // More runs than the 16 embedded files that can be open at once.
      for (let i = 1; i <= 20; i++) {
        const r = await perl.runFile(`${dir}/integer.pm`);
        if (!r.success) {
          errors.push(`run ${i} of embedded integer.pm: ${r.error}`);
          break;
        }
      }
      const missing = await perl.runFile(`${dir}/no-such-file.pl`);
      check("run of a missing embedded file", missing.success, false);
    }
  } finally {
    perl.dispose();
  }
  return errors;
}

async function main() {
  const opts = parseArgs(process.argv.slice(2));
  const ctx = await loadContext({ wasmPath: opts.wasm, prefixDir: opts.prefix, libDirs: [libDir] });
  const scripts = (await readdir(testDir)).filter((f) => f.endsWith(".pl")).sort();
  if (scripts.length === 0) throw new Error(`no test scripts in ${testDir}`);

  const errors = await testExports(ctx);
  console.log(`${errors.length ? "FAIL" : "PASS"} exported functions`);
  for (const e of errors) console.log(`  ${e}`);

  let failures = errors.length ? 1 : 0;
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
  console.log(failures ? `WASM_UNIT_FAILED (${failures} failed)` : "WASM_UNIT_OK");
  process.exitCode = failures ? 1 : 0;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main().catch((err) => {
    console.error(err instanceof Error ? err.stack : String(err));
    process.exitCode = 1;
  });
}

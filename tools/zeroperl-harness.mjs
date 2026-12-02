// Shared helpers for the Node test runners (wasm-unit.mjs and
// exiftool-integration.mjs): load zeroperl.wasm through the local
// @6over3/zeroperl-ts and run Perl in a fresh MemoryFileSystem.

import { readdir, readFile, stat } from "node:fs/promises";
import path from "node:path";
import { MemoryFileSystem, ZeroPerl } from "@6over3/zeroperl-ts";

export { MemoryFileSystem };

const decoder = new TextDecoder();

export function decodeChunk(chunk) {
  if (typeof chunk === "string") return chunk;
  if (chunk instanceof Uint8Array) return decoder.decode(chunk);
  return String(chunk);
}

/** Copies a host directory tree into the memory file system. */
export async function mountDirectory(fileSystem, sourceDir, targetDir) {
  fileSystem.ensureDir(targetDir);
  for (const entry of await readdir(sourceDir)) {
    const sourcePath = path.join(sourceDir, entry);
    const targetPath = path.posix.join(targetDir, entry);
    const st = await stat(sourcePath);
    if (st.isDirectory()) {
      await mountDirectory(fileSystem, sourcePath, targetPath);
    } else if (st.isFile()) {
      fileSystem.addFile(targetPath, new Uint8Array(await readFile(sourcePath)));
    }
  }
}

/** Returns the x.y.z directory under <prefix>/lib, or null. */
export async function findPerlVersion(prefixDir) {
  for (const entry of await readdir(path.join(prefixDir, "lib"))) {
    if (/^\d+\.\d+\.\d+$/.test(entry)) return entry;
  }
  return null;
}

/**
 * Builds the run context: the wasm bytes, an optional external prefix
 * (mounted at /prefix for builds with ZEROPERL_EMBED_PREFIX=false) and
 * extra PERL5LIB directories.
 */
export async function loadContext({ wasmPath, prefixDir = null, libDirs = [] }) {
  const wasm = await readFile(wasmPath);
  let perlVersion = null;
  if (prefixDir) {
    perlVersion = await findPerlVersion(prefixDir);
    if (!perlVersion) throw new Error(`no lib/<version> directory in ${prefixDir}`);
  }
  return { wasm, prefixDir, perlVersion, libDirs };
}

/**
 * Runs Perl once in a fresh instance.
 *   files: { guestPath: string | Uint8Array } added before the run
 *   script: guest path of a script to run with args, or
 *   code: Perl source to eval
 *   fileSystem: a file system returned by an earlier run, to see its writes
 * Returns { result, stdout, stderr, fileSystem }.
 */
export async function runPerl(
  ctx,
  { files = {}, script = null, code = null, args = [], env = {}, fileSystem: reuse = null },
) {
  const fileSystem = reuse ?? new MemoryFileSystem({ "/": "" });
  const inc = [];
  if (ctx.prefixDir) {
    if (!reuse) await mountDirectory(fileSystem, ctx.prefixDir, "/prefix");
    inc.push(`/prefix/lib/${ctx.perlVersion}/wasm32-wasi`, `/prefix/lib/${ctx.perlVersion}`);
  }
  for (const [i, dir] of ctx.libDirs.entries()) {
    const guest = `/testlib${i}`;
    if (!reuse) await mountDirectory(fileSystem, dir, guest);
    inc.push(guest);
  }
  fileSystem.ensureDir("/work");
  for (const [guestPath, content] of Object.entries(files)) {
    fileSystem.addFile(guestPath, content);
  }

  let stdout = "";
  let stderr = "";
  const perlEnv = { ...env };
  if (inc.length) perlEnv.PERL5LIB = inc.join(":");

  const perl = await ZeroPerl.create({
    fetch: async () => new Response(ctx.wasm, { headers: { "content-type": "application/wasm" } }),
    fileSystem,
    env: perlEnv,
    stdout: (chunk) => {
      stdout += decodeChunk(chunk);
    },
    stderr: (chunk) => {
      stderr += decodeChunk(chunk);
    },
  });
  try {
    const result = script ? await perl.runFile(script, args) : await perl.eval(code);
    perl.flush();
    return { result, stdout, stderr, fileSystem };
  } finally {
    perl.dispose();
  }
}

/** Returns the bytes of a file in the memory file system, or null. */
export function readGuestFile(fileSystem, guestPath) {
  const node = fileSystem.lookup(guestPath);
  if (!node || node.type !== "file") return null;
  return node.content instanceof Uint8Array ? node.content : null;
}

/** Returns the modification time in whole seconds, or null. */
export function guestMtime(fileSystem, guestPath) {
  const node = fileSystem.lookup(guestPath);
  if (!node || !node.times) return null;
  return Number(node.times.mtim / 1_000_000_000n);
}

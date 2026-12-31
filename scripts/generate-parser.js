#!/usr/bin/env node
// Generates the parser sources for `binding.gyp`. The command lives here rather than in the gyp action
// because the MSVS generator rewrites each action argument that doesn't look like a flag as a path,
// which turns `generate` into `../generate`.
//
// The CLI defaults to ABI 15, but the `tree-sitter` 0.22 runtime that `peerDependencies` still allows loads only ABI 14
// and older, so the binding keeps generating ABI 14.
const { execFileSync } = require("child_process");
const path = require("path");

execFileSync(
  process.execPath,
  [require.resolve("tree-sitter-cli/cli.js"), "generate", "--abi", "14"],
  { cwd: path.join(__dirname, ".."), stdio: "inherit" }
);

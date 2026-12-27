#!/usr/bin/env node
// Generates the parser sources for `binding.gyp`. The command lives here rather than in the gyp action
// because the MSVS generator rewrites each action argument that doesn't look like a flag as a path,
// which turns `generate` into `../generate`.
const { execFileSync } = require("child_process");
const path = require("path");

execFileSync(
  process.execPath,
  [require.resolve("tree-sitter-cli/cli.js"), "generate", "--no-bindings"],
  { cwd: path.join(__dirname, ".."), stdio: "inherit" }
);

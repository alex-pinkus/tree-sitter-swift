#!/usr/bin/env node
// Rebuilds the binding in a checkout of the repository, so that `npm install` regenerates the parser after
// `grammar.js` changes. Does nothing in an installed package, which ships a generated parser and either a prebuilt
// binding or everything `node-gyp-build` needs to compile one.
const { execSync } = require("child_process");
const fs = require("fs");
const path = require("path");

const root = path.join(__dirname, "..");
if (fs.existsSync(path.join(root, "node_modules", "tree-sitter-cli"))) {
  execSync("node-gyp configure && node-gyp build", { cwd: root, stdio: "inherit" });
}

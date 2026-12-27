#!/bin/bash

# Builds `tree-sitter-swift.wasm` and checks that it runs. This replaces the generated files in `src`.

set -e

# The parser that tree-sitter 0.23 generates makes V8 run out of memory when it optimizes the Wasm module, which kills
# Node 24 and 25 shortly after a parse. https://github.com/nodejs/node/issues/63421
cli=tree-sitter-cli@0.26.9
runtime=web-tree-sitter@0.26.9

npx --yes $cli generate --abi 14
npx --yes $cli build --wasm --output tree-sitter-swift.wasm

runtime_dir=$(mktemp -d)
trap 'rm -rf "$runtime_dir"' EXIT
npm install --prefix "$runtime_dir" --no-save $runtime
node scripts/check-wasm.js "$runtime_dir" tree-sitter-swift.wasm

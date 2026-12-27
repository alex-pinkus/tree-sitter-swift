#!/bin/bash
# Copies the generated parser into the Go module. A Go module download holds only the module's own directory, so
# `bindings/go` cannot reach `src/` at the repository root.

set -e

cd "$(dirname "$0")/.."
rm -rf bindings/go/src
mkdir -p bindings/go/src
cp -r src/parser.c src/scanner.c src/tree_sitter bindings/go/src/

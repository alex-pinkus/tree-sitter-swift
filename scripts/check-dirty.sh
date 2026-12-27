#!/bin/bash

set -e

# The build regenerates `src/grammar.json` and `src/node-types.json`, which are committed. If either changed, the
# committed copy is stale, or was made with a different version of `tree-sitter-cli` than the one in `package.json`.
if ! git diff-index --quiet HEAD --; then
    git status --short
    git diff --stat
    echo 'The build changed committed files. Run `npm install` with the tree-sitter-cli version in package.json, then commit src/grammar.json and src/node-types.json.' >&2
    exit 1
fi

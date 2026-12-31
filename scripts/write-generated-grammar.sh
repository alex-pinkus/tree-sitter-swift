#!/bin/bash

set -e

ref=$1
branch_name=with-generated-files

# Releases are triggered by `release-X.Y.Z` tags, which SwiftPM does not read as versions. The only tags it can
# resolve are then the ones that contain generated code, and those say so in their names.
tag=${ref#refs/tags/}
if [[ $tag != release-?* ]]; then
    echo "Expected a release-X.Y.Z tag, got $tag" >&2
    exit 1
fi
version=${tag#release-}

# Load the branch that contains generated grammar files.
git fetch --all
git checkout -b $branch_name -t origin/$branch_name

# Update our local directory to match the $ref, but then put the HEAD back at the previous commit.
# This will blow away the existing generated grammar. That's OK because this branch is only ever
# updated using this script.
git reset $ref --hard
git reset HEAD@{1}

# Now generate the grammar and validate that it works. Hopefully no one ever creates a tag to a
# commit with a non-working grammar, but the `npm test` protects us against that ever happening.
npm install
npm run test-ci

# Now that we know the parser works generate grammar files explicitly for each relatively recent ABI. Although there are
# no known use cases that still depend on ABI 13, it does no harm to keep it around in case such a use case exists.
# tree-sitter-cli 0.25 and later cannot generate ABI 13, so that one comes from the last CLI that could.
npx --yes tree-sitter-cli@0.23.0 generate --no-bindings --abi 13
mv src/parser.c src/parser_abi13.c
npx tree-sitter generate --abi 14
# Leave the ABI 14 parser in place as the default, since it gives significant speed improvements over ABI 13.
cp src/parser.c src/parser_abi14.c

# Commit everything in the tagged commit plus the generated files, attributing the changes to the primary maintainer of
# this grammar. Staging from `$ref` rather than the working tree leaves out whatever the build above produced or changed.
# `.github` is left alone because `GITHUB_TOKEN` is not allowed to push workflow changes.
git config --local user.email alex.pinkus@gmail.com
git config --local user.name "Alex Pinkus (Bot)"
git restore --staged --source=$ref -- . ':(exclude).github'
git add ./src/*.c --force
git add ./src/tree_sitter/* --force
git add ./src/*.json --force
./scripts/copy-go-sources.sh
git add --force bindings/go/src
git commit -m "Updating grammar files for version $version"
echo "Committing new generated grammar"

# Push the change to github using the secrets from our environment.
gh auth setup-git
git remote add dest "https://$GITHUB_ACTOR:$GITHUB_TOKEN@github.com/$GITHUB_REPOSITORY.git"
git push dest HEAD:$branch_name
tag_name=$version-with-generated-files
git tag $tag_name
git push dest $tag_name
echo "Checkin complete!"

# Pushes made with the default GITHUB_TOKEN do not trigger workflows
# (https://docs.github.com/en/actions/how-tos/writing-workflows/choosing-when-your-workflow-runs/triggering-a-workflow),
# so the push above never starts publish-prebuilt.yml. workflow_dispatch is
# exempt from that restriction, so dispatch the publish explicitly.
gh workflow run publish-prebuilt.yml --ref $branch_name

# Go resolves versions of the module in `bindings/go` only from `bindings/go/vX.Y.Z` tags, which SwiftPM does not
# read as versions. Such a tag must never move, because the Go module proxy caches its contents permanently.
if [[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    git tag bindings/go/v$version
    git push dest bindings/go/v$version
fi

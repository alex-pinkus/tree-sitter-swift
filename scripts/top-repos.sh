#!/bin/bash

set -e

parser_dir="$(pwd)"

. $parser_dir/scripts/common.sh

tree_sitter="$parser_dir/node_modules/.bin/tree-sitter"

if [ -z "$1" ]; then
  repos=$(cat $top_repositories)
  echo "Running on all top repositories."
else
  repos=$(sed "$1q;d" $top_repositories)
  echo "Running on single repository $repos."
fi

# Function to validate that a passed-in git repository can be parsed using this parser.
#
# If the passed-in repository fails to parse in ways that do not match the `known_failures` script
# data, this prints info about the failure and exits the script with a nonzero status code.
function validate() {
  repo=$1; url=$2; tag=$3; part=$4; total=$5

  if [ -z "$part" ] || [ -z "$total" ]; then
    part=0
    total=1
  fi

  data_dir=$tmpdir/.$repo-data-$part
  mkdir -p $data_dir || true

  # Find the start and end of this section based on the passed-in `part` and `total`.
  all_files=$data_dir/all_files.txt
  swift_files_under "$tmpdir/$repo" | LC_ALL=C sort > $all_files
  file_count=$(wc -l < $all_files | tr -d ' ')

  if [ "$file_count" -eq 0 ]; then
    echo "No Swift files found in $repo"
    exit 1
  fi

  # This section covers the files after line `start`, up to and including line `end`.
  start=$((file_count * part / total))
  end=$((file_count * (part + 1) / total))

  failed_files=()
  while IFS= read -r file; do
    status=0
    output=$("$tree_sitter" parse -q "$file" 2>&1) || status=$?
    if [ "$status" -eq 0 ]; then
      continue
    fi

    # A nonzero exit without a syntax error in the output means the parser itself did not run.
    if ! grep -qE '\((ERROR|MISSING)' <<<"$output"; then
      echo "Unable to parse $file (exit status $status):"
      echo "$output"
      exit 1
    fi

    # `known_failures` lists one path per line, relative to the directory holding the checkouts.
    if ! grep -qxF -- "${file#"$tmpdir/"}" "$known_failures"; then
      failed_files+=("$output")
    fi
  done < <(tail -n +$((start + 1)) $all_files | head -n $((end - start)))

  if [ ${#failed_files[@]} -gt 0 ]; then
    echo -n "Unexpected parse failure found in $repo"
    if [ -n "$4" ]; then
      echo -n " block $((start + 1))-$end"
    fi
    echo ":"

    printf '%s\n' "${failed_files[@]}"

    exit 1
  elif [ -z "$4" ]; then
    echo "Parsed $repo successfully ($file_count files)!"
  else
    echo "Parsed $repo files $((start + 1))-$end of $file_count successfully!"
  fi
}

# Run `validate` on every repository in `top-repositories` sequentially.
while read line ; do
    cd $tmpdir
    checkout $line

    cd $parser_dir
    if [ -z "$1" ]; then
        validate $line &
        pids+=($!)
    else
        validate $line
    fi
done <<<"$repos"

if [ -z "$1" ]; then
    for pid in "${pids[@]}" ; do
        wait $pid
    done
fi

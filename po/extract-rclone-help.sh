#!/usr/bin/env bash
# Regenerate src/rclone/option_help_strings.cpp, the list of rclone's option help
# to translate. Name every rclone version the packages bundle, since the text
# differs between versions.
#
# Usage: po/extract-rclone-help.sh [rclone-binary...]   (default: rclone in PATH)

set -euo pipefail

root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." &>/dev/null && pwd)"
[[ $# -gt 0 ]] || set -- rclone

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

"${CXX:-c++}" -std=c++23 -o "$tmp/extract" "$root/po/extract-rclone-help.cpp"

files=()
for rclone in "$@"; do
    file="$tmp/${#files[@]}.json"
    "$rclone" config providers > "$file"
    files+=("$file")
done

"$tmp/extract" "${files[@]}" > "$tmp/strings.cpp"
mv "$tmp/strings.cpp" "$root/src/rclone/option_help_strings.cpp"
echo "Wrote src/rclone/option_help_strings.cpp ($(grep -c '^    N_(' "$root/src/rclone/option_help_strings.cpp") texts)"

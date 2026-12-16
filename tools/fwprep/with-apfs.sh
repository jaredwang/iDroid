#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later

# Run a Go subcommand with the fast APFS reader. The version and checksum are
# pinned in go.mod and go.sum. Keep the shared module cache read-only and allow
# host and Android builds to run at the same time.
set -eu
cd "$(dirname "$0")"
command=$1
shift
module=github.com/blacktop/go-apfs
go mod download "$module"
version=$(go list -m -f '{{.Version}}' "$module")
src=$(go mod download -json "$module@$version" | sed -n 's/^[[:space:]]*"Dir": "\(.*\)",$/\1/p')
test -f "$src/reader.go"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cp -R "$src" "$tmp/apfs"
chmod -R u+w "$tmp/apfs"
# go.mod replaces the module with a copy of our own (apfs_patch: the iPhone19,4 firmware's
# APFS reads): its files go over the release's, which keeps the tests the patch also changes.
local=$(go list -m -f '{{if .Replace}}{{.Replace.Path}}{{end}}' "$module")
case $local in ./* | ../*) cp -R "$local"/. "$tmp/apfs/" ;; esac
patch -s -f -F 0 -d "$tmp/apfs" -p1 < go-apfs.patch
if [ -f go-apfs-owner.patch ]; then
	patch -s -f -F 0 -d "$tmp/apfs" -p1 < go-apfs-owner.patch
fi
# Go records replacements in the executable even with -trimpath. Use a relative
# path so the binary contains neither a local directory nor a random suffix.
mkdir "$tmp/fwprep"
cp -R go.mod go.sum *.go aea "$tmp/fwprep/"
cd "$tmp/fwprep"
go mod edit -replace="$module=../apfs"
go "$command" "$@"

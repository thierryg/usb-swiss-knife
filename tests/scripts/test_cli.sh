#!/usr/bin/env bash
# Commands of the CLI that only read files. No drive and no privilege is needed.
set -uo pipefail
cli="${1:?Usage: test_cli.sh PROGRAM}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
failures=0

check() { # check DESCRIPTION EXPECTED_CODE EXPECTED_TEXT COMMAND...
    local description="$1" code="$2" text="$3" output status
    shift 3
    output="$("$@" 2>&1)"
    status=$?
    if [[ "$status" != "$code" ]] || ! grep -qF -- "$text" <<<"$output"; then
        printf 'FAIL %s (code %s)\n%s\n' "$description" "$status" "$output"
        failures=$((failures + 1))
    fi
}

check "help" 0 "Create a live drive" "$cli" --help
check "version" 0 "1.0.0" "$cli" --version
check "unknown command" 2 "Unknown command" "$cli" frobnicate
check "missing argument" 2 "Usage" "$cli" show
check "file systems" 0 "exfat" "$cli" filesystems
check "unknown drive" 1 "not connected" "$cli" --yes erase /dev/doesnotexist
check "unknown device" 1 "not connected" "$cli" show 99-99
printf 'mail: jane@example.org' >"$work/image"
check "search" 0 "jane@example.org" "$cli" search "$work/image" email
check "search without result" 1 "" "$cli" search "$work/image" nothing
check "unknown format" 1 "not recognized" "$cli" analyze "$work/image"
check "missing file" 1 "Cannot open" "$cli" map "$work/missing"
check "analyze a program" 0 "x86-64" "$cli" analyze "$cli"
head -c 1000000 /dev/zero >"$work/zeros"
check "map of an erased drive" 0 "No readable data" "$cli" map "$work/zeros"
check "compare" 1 "Different" "$cli" compare "$work/image" "$work/zeros"
cat /dev/zero | head -c 5120 | cat - "$cli" >"$work/disk"
check "carve" 0 "1 files" "$cli" carve "$work/disk" "$work/out" --type elf
cmp -s "$work"/out/elf/*.elf "$cli" || { echo "FAIL the carved file is different"; failures=$((failures + 1)); }
printf '%s failures\n' "$failures"
exit "$((failures > 0))"

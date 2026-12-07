#!/bin/sh
# Trailing-arg gate: build the record ICD + probe and run them against a
# built libOpenCL. Usage: run_trailing_test.sh <path-to-libOpenCL.so.1.0.0>
#
# Exit: 0 = every arg arrived (loader forwards full arity), 1 = mismatch,
# 2/3 = setup or gate-self failure.
#
# The probe links the EXACT-filename .so with an rpath: linking the direct
# path instead would embed SONAME libOpenCL.so.1, and ld.so may resolve that
# against a SYSTEM loader at runtime -- the gate would then test the wrong
# library (this fooled both sides of the first behavior-gate attempt). The
# ldd assertion below is the gate guarding the gate.
set -e
LIB_IN="$1"
[ -n "$LIB_IN" ] && [ -f "$LIB_IN" ] || {
    echo "usage: $0 <path-to-libOpenCL.so.1.0.0>" >&2; exit 2; }
LIB="$(cd "$(dirname "$LIB_IN")" && pwd)/$(basename "$LIB_IN")"
HERE="$(cd "$(dirname "$0")" && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
CC="${CC:-gcc}"

echo "== trailing-arg gate against: $LIB"
"$CC" -shared -fPIC -O2 -o "$TMP/record_icd.so" "$HERE/record_icd.c"
printf '%s\n' "$TMP/record_icd.so" > "$TMP/record.icd"
"$CC" -O2 -o "$TMP/probe" "$HERE/trailing_probe.c" \
    -L"$(dirname "$LIB")" -l:"$(basename "$LIB")" -Wl,-rpath,"$(dirname "$LIB")"

resolved="$(ldd "$TMP/probe" | awk '/libOpenCL/ {print $3}')"
# compare REAL paths: .libs holds a libOpenCL.so.1 symlink to the versioned
# file; ldd reports whichever name it walked, and the system-loader case must
# still fail this check (its realpath is outside the tree).
resolved_real="$(readlink -f "$resolved" 2>/dev/null || printf '%s' "$resolved")"
lib_real="$(readlink -f "$LIB")"
case "$resolved_real" in
    "$lib_real") ;;
    *) echo "GATE FAIL: probe resolves libOpenCL to '$resolved_real', expected '$lib_real'" >&2
       exit 3 ;;
esac

: > "$TMP/args.log"
RECORD_ARGS_FILE="$TMP/args.log" OCL_ICD_VENDORS="$TMP" OCL_ICD_FILENAMES= \
    "$TMP/probe"

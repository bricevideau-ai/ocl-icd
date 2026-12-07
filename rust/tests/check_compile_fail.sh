#!/bin/sh
# Compile-fail control: the arity-mismatch program must be REJECTED by rustc
# with E0061. If it ever compiles, the type-safety claim of the typed
# forwarders is false -- fail loudly.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
RUSTC="${RUSTC:-rustc}"

if "$RUSTC" --edition 2021 -o "$TMP/cf" "$HERE/compile_fail_arity.rs" 2> "$TMP/err.txt"; then
    echo "GATE FAIL: 10-arg call against a 14-arg signature COMPILED." >&2
    echo "Type safety is not being enforced -- do not trust the typed forwarders." >&2
    exit 1
fi
if ! grep -q "E0061" "$TMP/err.txt"; then
    echo "GATE FAIL: program rejected, but not with E0061 (arity mismatch):" >&2
    cat "$TMP/err.txt" >&2
    exit 1
fi
echo "compile-fail control: PASS (rejected with E0061, as required)"

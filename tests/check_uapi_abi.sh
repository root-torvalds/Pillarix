#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "[uapi-check] C11 sizeof/offsetof..."
gcc -std=c11 -Wall -Wextra -Werror -I"$ROOT/include" "$ROOT/tests/uapi_abi_check.c" -o "$TMP/uapi_abi_check_c"
"$TMP/uapi_abi_check_c"

echo "[uapi-check] C++20 sizeof/offsetof..."
if command -v g++ >/dev/null 2>&1; then
    g++ -std=c++20 -Wall -Wextra -Werror -I"$ROOT/include" "$ROOT/tests/uapi_abi_check.cpp" -o "$TMP/uapi_abi_check_cpp"
    "$TMP/uapi_abi_check_cpp"
else
    echo "[uapi-check] g++ not found, skipping C++20 check"
fi

echo "[uapi-check] C++20 user/qpa_pillarix/pillarix_sys.h check..."
if command -v g++ >/dev/null 2>&1; then
    g++ -std=c++20 -Wall -Wextra -Werror -fsyntax-only \
        -I"$ROOT/include" -I"$ROOT/user/qpa_pillarix" -x c++ - << 'CPP'
#include "pillarix_sys.h"

static_assert(sizeof(PillarixSys::PxGfxArgs) == 20, "PxGfxArgs size");
static_assert(sizeof(PillarixSys::PxRoundRectArgs) == 32, "PxRoundRectArgs size");
static_assert(sizeof(PillarixSys::PxTextArgs) == 24, "PxTextArgs size");
static_assert(sizeof(PillarixSys::PxVirglUploadArgs) == 40, "PxVirglUploadArgs size");
static_assert(sizeof(PillarixSys::PxVirglBlitArgs) == 36, "PxVirglBlitArgs size");
static_assert(SYS_SHM_ALLOC == 35u, "SYS_SHM_ALLOC");
static_assert(SYS_SHM_MAP == 36u, "SYS_SHM_MAP");
CPP
    echo "[uapi-check] pillarix_sys.h OK"
fi

echo "[uapi-check] SYS_* sync (C vs Rust vs pillarix_sys.h)..."
python3 - "$ROOT" << 'PY'
import re, sys
from pathlib import Path

root = Path(sys.argv[1])
c_defs = {}
for line in (root / "include/uapi/syscall.h").read_text(encoding="utf-8").splitlines():
    m = re.match(r"#define\s+(SYS_\w+)\s+(\d+)u?", line)
    if m:
        c_defs[m.group(1)] = int(m.group(2))

r_defs = {}
for line in (root / "rust/src/syscall/mod.rs").read_text(encoding="utf-8").splitlines():
    m = re.match(r"\s*pub const (SYS_\w+):\s*u64\s*=\s*(\d+);", line)
    if m:
        r_defs[m.group(1)] = int(m.group(2))

diffs = [(k, c_defs.get(k), r_defs.get(k)) for k in sorted(set(c_defs) | set(r_defs)) if c_defs.get(k) != r_defs.get(k)]
if diffs:
    print("SYS_* mismatch (C vs Rust):", diffs, file=sys.stderr)
    sys.exit(1)

qpa_hdr = (root / "user/qpa_pillarix/pillarix_sys.h").read_text(encoding="utf-8")
if 'include "../../include/uapi/syscall.h"' not in qpa_hdr:
    print("pillarix_sys.h does not include ../../include/uapi/syscall.h", file=sys.stderr)
    sys.exit(1)
qpa_refs = set(re.findall(r"\b(SYS_\w+)\b", qpa_hdr))
missing = sorted(qpa_refs - set(c_defs))
if missing:
    print("pillarix_sys.h references unknown SYS_*:", missing, file=sys.stderr)
    sys.exit(1)
if re.search(r"syscall3\(\s*\d+", qpa_hdr):
    print("pillarix_sys.h contains hardcoded numeric syscall3(...) call", file=sys.stderr)
    sys.exit(1)

print(f"[uapi-check] SYS_* OK ({len(c_defs)} constants match, {len(qpa_refs)} QPA refs verified)")
PY

echo "[uapi-check] Real Rust crate ABI check..."
if command -v cargo >/dev/null 2>&1; then
    # Проверяем реальный крейт pillarix_rs (где находятся const assert! для SvcMsg/SvcReq/SvcReply).
    cargo check --manifest-path "$ROOT/rust/Cargo.toml" --target x86_64-unknown-uefi
    echo "[uapi-check] Rust crate ABI OK"
else
    echo "[uapi-check] cargo not found, skipping real Rust crate check"
fi

echo "[uapi-check] ALL CHECKS PASSED"

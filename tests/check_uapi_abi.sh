#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "[uapi-check] C11 sizeof/offsetof..."
gcc -std=c11 -Wall -Wextra -Werror -I"$ROOT/include" "$ROOT/tests/uapi_abi_check.c" -o "$TMP/uapi_abi_check_c"
"$TMP/uapi_abi_check_c"

echo "[uapi-check] C++20 sizeof/offsetof..."
g++ -std=c++20 -Wall -Wextra -Werror -I"$ROOT/include" "$ROOT/tests/uapi_abi_check.cpp" -o "$TMP/uapi_abi_check_cpp"
"$TMP/uapi_abi_check_cpp"

echo "[uapi-check] SYS_* sync (C vs Rust)..."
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
    print("SYS_* mismatch:", diffs, file=sys.stderr)
    sys.exit(1)
print(f"[uapi-check] SYS_* OK ({len(c_defs)} constants match)")
PY

if command -v rustc >/dev/null 2>&1; then
    echo "[uapi-check] Rust compile-time size_of/offset_of..."
    rustc --edition=2024 --crate-type=lib -o "$TMP/uapi_rs.rlib" - << 'RS'
#![no_std]
use core::mem::{offset_of, size_of};

#[repr(C)]
pub struct SvcMsg {
    pub op: u32,
    pub flags: u32,
    pub arg0: u64,
    pub arg1: u64,
    pub arg2: u64,
    pub arg3: u64,
    pub data_ptr: u64,
    pub data_len: u32,
    pub out_cap: u32,
    pub out_ptr: u64,
    pub out_len: u32,
    pub reserved: u32,
}

#[repr(C)]
pub struct SvcReq {
    pub req_id: u32,
    pub op: u32,
    pub arg0: u64,
    pub arg1: u64,
    pub arg2: u64,
    pub arg3: u64,
    pub shm_off: u32,
    pub data_len: u32,
    pub out_cap: u32,
    pub caller_tid: i32,
}

#[repr(C)]
pub struct SvcReply {
    pub ret_val: i64,
    pub out_len: u32,
    pub reserved: u32,
}

const _: () = {
    assert!(size_of::<SvcMsg>() == 72);
    assert!(offset_of!(SvcMsg, arg0) == 8);
    assert!(offset_of!(SvcMsg, data_ptr) == 40);
    assert!(offset_of!(SvcMsg, out_ptr) == 56);
    assert!(offset_of!(SvcMsg, out_len) == 64);
    assert!(offset_of!(SvcMsg, reserved) == 68);

    assert!(size_of::<SvcReq>() == 56);
    assert!(offset_of!(SvcReq, arg0) == 8);
    assert!(offset_of!(SvcReq, shm_off) == 40);
    assert!(offset_of!(SvcReq, caller_tid) == 52);

    assert!(size_of::<SvcReply>() == 16);
    assert!(offset_of!(SvcReply, out_len) == 8);
    assert!(offset_of!(SvcReply, reserved) == 12);
};
RS
    echo "[uapi-check] Rust ABI OK"
else
    echo "[uapi-check] rustc not found, skipping standalone Rust check"
fi

echo "[uapi-check] ALL CHECKS PASSED"

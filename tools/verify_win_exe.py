#!/usr/bin/env python3
"""Verify single-file Douma.exe PE structure, GUI subsystem, and embedded resources."""
import struct
import sys


def main(path: str) -> int:
    data = open(path, "rb").read()
    if len(data) < 4 * 1024 * 1024:
        print(f"FAIL: {path} is too small ({len(data)} bytes); embedded resources missing?", file=sys.stderr)
        return 1
    if data[:2] != b"MZ":
        print("FAIL: missing MZ header", file=sys.stderr)
        return 1
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_off : pe_off + 4] != b"PE\0\0":
        print("FAIL: missing PE signature", file=sys.stderr)
        return 1
    machine, nsec = struct.unpack_from("<HH", data, pe_off + 4)
    if machine != 0x8664:
        print(f"FAIL: expected x86-64 (0x8664), got 0x{machine:x}", file=sys.stderr)
        return 1
    opt_off = pe_off + 24
    opt_size = struct.unpack_from("<H", data, pe_off + 20)[0]
    subsystem = struct.unpack_from("<H", data, opt_off + 68)[0]
    if subsystem != 2:
        print(f"FAIL: expected Windows GUI subsystem (2), got {subsystem}", file=sys.stderr)
        return 1
    rsrc_rva, rsrc_size = struct.unpack_from("<II", data, opt_off + 112 + 2 * 8)
    if rsrc_rva == 0 or rsrc_size < 4 * 1024 * 1024:
        print(f"FAIL: .rsrc directory missing or too small (rva=0x{rsrc_rva:x}, size={rsrc_size})", file=sys.stderr)
        return 1
    print(f"OK: {path} (x86-64, Windows GUI, size={len(data):,} bytes, .rsrc={rsrc_size:,} bytes, sections={nsec}, opt={opt_size})")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("Usage: verify_win_exe.py <path-to-Douma.exe>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))

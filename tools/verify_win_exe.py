#!/usr/bin/env python3
"""Verify single-file Douma.exe PE structure, GUI subsystem, and embedded resources."""
import struct
import sys

RCDATA_ID = 10
MANIFEST_ID = 24
# Resource IDs defined in platforms/windows/host/douma_tray.rc: (label, minimum bytes).
EXPECTED_RCDATA = {
    101: ("douma_service_hook.dll", 10_000),
    102: ("code_table.txt", 1_000_000),
    103: ("aux1.tsv", 1_000),
}


def fail(message: str) -> int:
    print(f"FAIL: {message}", file=sys.stderr)
    return 1


def main(path: str) -> int:
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 0x200 or data[:2] != b"MZ":
        return fail("missing MZ header")
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_off:pe_off + 4] != b"PE\0\0":
        return fail("missing PE signature")
    machine, nsec = struct.unpack_from("<HH", data, pe_off + 4)
    if machine != 0x8664:
        return fail(f"expected x86-64 (0x8664), got 0x{machine:x}")
    opt_size = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    subsystem = struct.unpack_from("<H", data, opt_off + 68)[0]
    if subsystem != 2:
        return fail(f"expected Windows GUI subsystem (2), got {subsystem}")
    rsrc_rva, rsrc_size = struct.unpack_from("<II", data, opt_off + 112 + 2 * 8)
    if rsrc_rva == 0 or rsrc_size == 0:
        return fail(".rsrc directory missing")

    # Section table: map RVAs (resource directory offsets are relative to .rsrc RVA).
    sec_off = opt_off + opt_size
    sections = []
    for i in range(nsec):
        vsize, vaddr, raw_size, raw_ptr = struct.unpack_from("<IIII", data, sec_off + i * 40 + 8)
        sections.append((vaddr, max(vsize, raw_size), raw_ptr))

    def rva_to_off(rva: int) -> int:
        for vaddr, span, raw_ptr in sections:
            if vaddr <= rva < vaddr + span:
                off = raw_ptr + (rva - vaddr)
                if 0 <= off < len(data):
                    return off
        raise ValueError(f"RVA 0x{rva:x} not mapped in any section")

    def res_dir(rel: int) -> dict:
        """Read an IMAGE_RESOURCE_DIRECTORY at .rsrc-relative offset; id -> child word."""
        off = rva_to_off(rsrc_rva + rel)
        named, ids = struct.unpack_from("<HH", data, off + 12)
        entries = {}
        for i in range(named + ids):
            name_or_id, child = struct.unpack_from("<II", data, off + 16 + i * 8)
            if name_or_id & 0x80000000:
                continue  # named entries are not used by douma_tray.rc
            entries[name_or_id] = child
        return entries

    def leaf_size(child: int, label: str) -> int:
        """Follow directory entries down to IMAGE_RESOURCE_DATA_ENTRY and return its size."""
        seen = 0
        while child & 0x80000000:
            sub = res_dir(child & 0x7FFFFFFF)
            if not sub or seen > 8:
                raise ValueError(f"resource {label} has an empty or cyclic directory")
            child = next(iter(sub.values()))
            seen += 1
        off = rva_to_off(rsrc_rva + child)
        data_rva, size = struct.unpack_from("<II", data, off)
        if rva_to_off(data_rva) + size > len(data):
            raise ValueError(f"resource {label} extends past end of file")
        return size

    try:
        top = res_dir(0)
        if MANIFEST_ID not in top:
            return fail("manifest resource (type 24) missing")
        manifest_size = leaf_size(top[MANIFEST_ID], "manifest")
        if manifest_size < 100:
            return fail(f"manifest resource too small ({manifest_size} bytes)")
        if RCDATA_ID not in top:
            return fail("RCDATA resource directory (type 10) missing")
        rdata = res_dir(top[RCDATA_ID] & 0x7FFFFFFF)
        embedded = {}
        for res_id, (label, min_size) in EXPECTED_RCDATA.items():
            if res_id not in rdata:
                return fail(f"RCDATA {res_id} ({label}) missing")
            size = leaf_size(rdata[res_id], label)
            if size < min_size:
                return fail(f"RCDATA {res_id} ({label}) too small ({size} bytes, expected >= {min_size})")
            embedded[label] = size
    except ValueError as exc:
        return fail(str(exc))

    summary = ", ".join(f"{label}={size:,}" for label, size in embedded.items())
    print(
        f"OK: {path} (x86-64, Windows GUI, size={len(data):,} bytes, "
        f".rsrc={rsrc_size:,} bytes, sections={nsec}, opt={opt_size}; {summary})"
    )
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("Usage: verify_win_exe.py <path-to-Douma.exe>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
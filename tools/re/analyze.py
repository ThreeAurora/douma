#!/usr/bin/env python3
"""Static reconnaissance of a Doubao ImeService.exe for route-A hooking.

Reports PE identity, locates upstream native-function prologue signatures, finds
candidate-ranking functions by string cross-reference, and checks whether the old
hook-site signature still appears. Read-only; does not run or modify the binary.

Usage: python3 analyze.py /path/to/ImeService.exe
It only reads the PE headers and sections; no Doubao code is copied or executed.
"""
import sys, os, importlib.util, struct, collections

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("pe", os.path.join(HERE, "pe.py"))
pe_mod = importlib.util.module_from_spec(spec); spec.loader.exec_module(pe_mod)

# Upstream (v1.1.1.12 / v1.0.0.23) function prologues and the detour site bytes.
PROLOGUES = {
    'input_state':     bytes([0x48,0x83,0xec,0x28,0x65,0x48,0x8b,0x04,0x25,0x58,0x00,0x00,0x00]),
    'assign_wide':     bytes([0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x41,0x56,0x41,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0x71,0x18]),
    'build_syllables': bytes([0x48,0x89,0x4c,0x24,0x08,0x41,0x56,0x48,0x83,0xec,0x30,0x48,0xc7,0x44,0x24,0x20,0xfe,0xff,0xff,0xff]),
    'make_phrase':     bytes([0x40,0x53,0x55,0x56,0x57,0x41,0x54,0x41,0x56,0x41,0x57,0x48,0x83,0xec,0x50,0x48,0xc7,0x44,0x24,0x30,0xfe,0xff,0xff,0xff]),
    'insert_candidate':bytes([0x48,0x89,0x5c,0x24,0x08,0x4c,0x89,0x44,0x24,0x18,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0x41,0x08]),
}
HOOK_SITE = bytes([0x45,0x84,0xff,0x75,0x28])
STRINGS = [b'DeepFM local ranking', b'DeepFM local/cloud ranking',
           b'CreateLattice failed (kShuangPin26Key)', b'CommonPhraseDictPack']

def build_xref(pe):
    text = next(s for s in pe.secs if s[0] == '.text')
    _, tvs, tva, trs, tra = text[:5]
    buf = pe.d[tra:tra+tvs]
    xref = collections.defaultdict(list)
    ops = {0x8d,0x8b,0x63,0x89,0x3b,0x39,0x01,0x03,0x2b}
    i, n = 0, len(buf) - 7
    while i < n:
        if 0x48 <= buf[i] <= 0x4f and buf[i+1] in ops and (buf[i+2] & 0xc7) == 0x05:
            disp = struct.unpack_from('<i', buf, i+3)[0]
            xref[tva + i + 7 + disp].append(tva + i)
            i += 7
        else:
            i += 1
    return xref

def main(path):
    pe = pe_mod.PE(path)
    print("machine=%x timestamp=%08x SizeOfImage=%08x base=%x pdata_funcs=%d" %
          (pe.machine, pe.timestamp, pe.size_image, pe.image_base, len(pe.funcs)))
    for name, sig in PROLOGUES.items():
        hits = []
        for r in pe.find_rvas(sig):
            f = pe.func_of(r)
            hits.append("%08x%s" % (r, "*" if f and f[0] == r else ""))
        print("%-16s %d  %s" % (name, len(hits), " ".join(hits[:8])))
    sites = pe.find_rvas(HOOK_SITE)
    print("hook_site_sig %d  %s" % (len(sites), [("%08x in %08x" % (r, (pe.func_of(r) or (0,))[0])) for r in sites]))
    xref = build_xref(pe)
    for s in STRINGS:
        for o in pe.find_all(s):
            r = pe.rva_of(o)
            if r is None:
                continue
            funcs = sorted({(pe.func_of(x) or (0,))[0] for x in xref.get(r, [])})
            if funcs:
                print("str %-40s %08x -> %s" % (s.decode('latin1'), r, [hex(f) for f in funcs]))

if __name__ == '__main__':
    if len(sys.argv) != 2:
        print(__doc__); sys.exit(1)
    main(sys.argv[1])

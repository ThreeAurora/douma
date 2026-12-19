import struct, bisect

class PE:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        d = self.d
        e = struct.unpack_from('<I', d, 0x3c)[0]
        self.e = e
        self.machine, self.nsec, self.timestamp = struct.unpack_from('<HHI', d, e+4)
        opt = e + 24
        self.magic = struct.unpack_from('<H', d, opt)[0]
        self.image_base = struct.unpack_from('<Q', d, opt+24)[0]
        self.size_image = struct.unpack_from('<I', d, opt+56)[0]
        ndir = struct.unpack_from('<I', d, opt+108)[0]
        self.dirs = [struct.unpack_from('<II', d, opt+112+8*i) for i in range(ndir)]
        so = opt + struct.unpack_from('<H', d, e+20)[0]
        self.secs = []
        for i in range(self.nsec):
            name, vs, va, rs, ra = struct.unpack_from('<8sIIII', d, so+40*i)
            ch = struct.unpack_from('<I', d, so+40*i+36)[0]
            self.secs.append((name.rstrip(b'\0').decode('latin1'), vs, va, rs, ra, ch))
        # function starts from .pdata
        self.funcs = []
        for name, vs, va, rs, ra in [s[:5] for s in self.secs]:
            if name == '.pdata':
                n = vs // 12
                for i in range(n):
                    b, en, un = struct.unpack_from('<III', d, ra + 12*i)
                    if b: self.funcs.append((b, en))
        self.funcs.sort()
        self.fstarts = [f[0] for f in self.funcs]

    def off(self, rva):
        for name, vs, va, rs, ra in [s[:5] for s in self.secs]:
            if va <= rva < va + max(vs, rs):
                return rva - va + ra
        return None

    def rva_of(self, off):
        for name, vs, va, rs, ra in [s[:5] for s in self.secs]:
            if ra <= off < ra + rs:
                return off - ra + va
        return None

    def func_of(self, rva):
        # returns (begin,end) runtime function containing rva, else None
        i = bisect.bisect_right(self.fstarts, rva) - 1
        if i < 0: return None
        b, en = self.funcs[i]
        return (b, en) if b <= rva < en else None

    def find_all(self, needle):
        out = []
        i = self.d.find(needle)
        while i != -1:
            out.append(i); i = self.d.find(needle, i+1)
        return out

    def find_rvas(self, needle):
        return [self.rva_of(o) for o in self.find_all(needle) if self.rva_of(o) is not None]

    def exports(self):
        rva, size = self.dirs[0]
        if not rva: return {}
        o = self.off(rva)
        d = self.d
        nf = struct.unpack_from('<I', d, o+20)[0]
        nn = struct.unpack_from('<I', d, o+24)[0]
        afn = struct.unpack_from('<I', d, o+28)[0]
        anm = struct.unpack_from('<I', d, o+32)[0]
        aord = struct.unpack_from('<I', d, o+36)[0]
        res = {}
        for i in range(nn):
            namerva = struct.unpack_from('<I', d, self.off(anm)+4*i)[0]
            no = self.off(namerva)
            nm = d[no:d.index(b'\0', no)].decode('latin1')
            ordi = struct.unpack_from('<H', d, self.off(aord)+2*i)[0]
            frva = struct.unpack_from('<I', d, self.off(afn)+4*ordi)[0]
            res[nm] = frva
        return res

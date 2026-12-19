"""Compare public release manifests without executing or redistributing either app."""
import hashlib
import lzma
import mmap
from pathlib import Path
import re
import sys
import zipfile


def manifest_block(stream):
    header = stream.read(13)
    size = int.from_bytes(header[4:12], 'little')
    if not 9 <= size <= 16 << 20 or header[12] != 1:
        raise ValueError("Unexpected Inno manifest block")
    packed = stream.read(size)
    data = b''.join(packed[i+4:i+4100] for i in range(0, size, 4100))
    if data[:5] != b'\x5d\x00\x00\x20\x00':
        raise ValueError("Unsupported compression")
    reader = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[
        dict(id=lzma.FILTER_LZMA1, dict_size=2097152)])
    result = reader.decompress(data[5:], max_length=32 << 20)
    if not reader.eof:
        raise ValueError("Incomplete manifest")
    return result


def compare(installer, apk):
    with open(installer, 'rb') as stream:
        with mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as view:
            start = view.rfind(b'Inno Setup Setup Data (6.7.0)')
        if start < 0:
            raise ValueError("Expected the official 1.2.0.15 Inno 6.7 installer")
        stream.seek(start + 64 + 53)
        names = manifest_block(stream)
        records = manifest_block(stream)
    paths = set()
    for match in re.findall(rb'(?:[ -~]\x00){10,}', names):
        name = match.decode('utf-16-le').replace('\\', '/')
        if '/files/data/dict/' in name:
            paths.add(name.split('/files/data/dict/')[-1])
    if not paths:
        raise ValueError("Missing dictionary directory")
    print("relative_path,windows_name,android_bytes,android_digest_in_windows_manifest")
    with zipfile.ZipFile(apk) as z:
        assets = {n[len('assets/dict/'):]: n for n in z.namelist()
                  if n.startswith('assets/dict/') and not n.endswith('/')}
        for rel in sorted(paths | assets.keys()):
            size, same = '', False
            if rel in assets:
                with z.open(assets[rel]) as f:
                    digest = hashlib.file_digest(f, 'sha256').digest()
                size = z.getinfo(assets[rel]).file_size
                same = digest in records
            print(f'{rel},{int(rel in paths)},{size},{int(same)}')


if __name__ == '__main__':
    compare(*map(Path, sys.argv[1:]))

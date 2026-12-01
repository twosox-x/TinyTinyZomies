#!/usr/bin/env python3
"""Lists / extracts the data blocks of a non-solid NSIS 3 installer (LZMA or stored) - used by the installer test to
check that Setup.exe carries exactly the packaged files (no Wine / 7-Zip needed).
    nsis_payload.py Setup.exe OUT_DIR    -> OUT_DIR/block_NNN (block 0 is the installer's own header)"""
import lzma, os, struct, sys

def blocks(path):
    d = open(path, "rb").read()
    sig = d.find(b"\xef\xbe\xad\xdeNullsoftInst")
    if sig < 4: raise SystemExit("not an NSIS installer")
    hdr_len, total = struct.unpack("<II", d[sig + 16:sig + 24])
    pos, end = sig + 24, sig - 4 + total - 4      # the installer's CRC32 closes the data
    while pos + 4 <= end:
        n, = struct.unpack("<I", d[pos:pos + 4]); pos += 4
        raw, n = not (n & 0x80000000), n & 0x7FFFFFFF   # bit 31: compressed
        b = d[pos:pos + n]; pos += n
        if raw: yield b; continue
        props = b[:5]
        dec = lzma.LZMADecompressor(lzma.FORMAT_RAW, filters=[{"id": lzma.FILTER_LZMA1, **_props(props)}])
        yield dec.decompress(b[5:])

def _props(p):
    v = p[0]; lc, v = v % 9, v // 9; lp, pb = v % 5, v // 5
    return {"lc": lc, "lp": lp, "pb": pb, "dict_size": struct.unpack("<I", p[1:5])[0]}

if __name__ == "__main__":
    os.makedirs(sys.argv[2], exist_ok=True)
    for i, b in enumerate(blocks(sys.argv[1])):
        open(os.path.join(sys.argv[2], "block_%03d" % i), "wb").write(b)
        print("block %03d %d bytes" % (i, len(b)))

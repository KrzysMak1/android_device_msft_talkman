"""Decompress Windows "system compressed" (WOF) files, pure Python 3 stdlib.

Windows 10 Mobile stores many MainOS files with WOF compression. When 7-Zip
extracts such a file from an NTFS image, the normal file content is empty
(zeros) and the real data is in an alternate stream named
"<file>:WofCompressedData". This module turns that stream back into the
original file.

Only the XPRESS Huffman algorithms (XPRESS4K / 8K / 16K, the Windows
default) are supported. Format: [MS-XCA] 2.1/2.2 "LZ77+Huffman"; chunk table
layout as used by the WOF driver (one 32-bit end offset per chunk except the
first; a chunk whose stored size equals its plain size is stored raw).
"""
import struct

__all__ = ["xpress_huffman_decompress", "wof_decompress", "decompress_file"]


def _build_table(lengths):
    """Canonical Huffman decode table indexed by the next 15 bits."""
    table = [None] * (1 << 15)
    code = 0
    for length in range(1, 16):
        for sym in range(512):
            if lengths[sym] != length:
                continue
            span = 1 << (15 - length)
            start = code << (15 - length)
            if start + span > len(table):
                raise ValueError("xpress: bad Huffman table")
            entry = (sym, length)
            for i in range(start, start + span):
                table[i] = entry
            code += 1
        code <<= 1
    return table


def xpress_huffman_decompress(data, out_size):
    """Decompress one XPRESS Huffman buffer to exactly out_size bytes."""
    out = bytearray()
    pos = 0
    n = len(data)

    def u16(p):
        return data[p] | (data[p + 1] << 8) if p + 1 < n else 0

    while len(out) < out_size:
        if pos + 256 > n:
            raise ValueError("xpress: truncated table")
        lengths = []
        for b in data[pos:pos + 256]:
            lengths.append(b & 15)
            lengths.append(b >> 4)
        table = _build_table(lengths)
        pos += 256
        bits = (u16(pos) << 16) | u16(pos + 2)
        pos += 4
        extra = 16
        block_end = min(out_size, len(out) + 65536)

        def consume(count):
            nonlocal bits, extra, pos
            bits = (bits << count) & 0xFFFFFFFF
            extra -= count
            if extra < 0:
                bits = (bits + (u16(pos) << (-extra))) & 0xFFFFFFFF
                extra += 16
                pos += 2

        while len(out) < block_end:
            entry = table[bits >> 17]
            if entry is None:
                raise ValueError("xpress: invalid code")
            sym, length = entry
            consume(length)
            if sym < 256:
                out.append(sym)
                continue
            sym -= 256
            mlen = sym & 15
            dbits = sym >> 4
            if mlen == 15:
                mlen = data[pos]
                pos += 1
                if mlen == 255:
                    mlen = u16(pos)
                    pos += 2
                    if mlen == 0:
                        mlen = struct.unpack_from("<I", data, pos)[0]
                        pos += 4
                    if mlen < 15:
                        raise ValueError("xpress: bad match length")
                    mlen -= 15
                mlen += 15
            mlen += 3
            if dbits:
                offset = (1 << dbits) | (bits >> (32 - dbits))
                consume(dbits)
            else:
                offset = 1
            if offset > len(out):
                raise ValueError("xpress: match before start")
            start = len(out) - offset
            for i in range(mlen):
                out.append(out[start + i])
    if len(out) != out_size:
        del out[out_size:]
    return bytes(out)


def wof_decompress(stream, size, chunk=4096):
    """Rebuild a file of `size` bytes from its WofCompressedData stream."""
    nchunks = (size + chunk - 1) // chunk
    width = 8 if size > 0xFFFFFFFF else 4
    table_len = (nchunks - 1) * width
    fmt = "<%d%s" % (nchunks - 1, "Q" if width == 8 else "I")
    ends = list(struct.unpack_from(fmt, stream, 0)) if nchunks > 1 else []
    bounds = [0] + ends + [len(stream) - table_len]
    out = bytearray()
    for i in range(nchunks):
        plain = min(chunk, size - i * chunk)
        piece = stream[table_len + bounds[i]:table_len + bounds[i + 1]]
        out += piece if len(piece) == plain else xpress_huffman_decompress(piece, plain)
    return bytes(out)


def decompress_file(path, size=None):
    """Return the real content of `path` if a 7-Zip WOF side stream exists.

    `size` defaults to the size of the (empty) main stream, which 7-Zip
    writes with the original length. Tries chunk sizes 4K, 8K and 16K and
    returns the first result that looks like a PE file; None if no stream.
    """
    import os
    side = path + ":WofCompressedData"
    if not os.path.exists(side):
        return None
    with open(side, "rb") as f:
        stream = f.read()
    if size is None:
        size = os.path.getsize(path)
    last = None
    for chunk in (4096, 8192, 16384):
        try:
            data = wof_decompress(stream, size, chunk)
        except (ValueError, IndexError, struct.error) as e:
            last = e
            continue
        if data[:2] == b"MZ" or not path.lower().endswith((".dll", ".sys", ".exe")):
            return data
    raise ValueError("WOF stream could not be decompressed: %s" % last)


if __name__ == "__main__":
    import sys
    src, dst = sys.argv[1], sys.argv[2]
    data = decompress_file(src)
    if data is None:
        sys.exit("no :WofCompressedData stream next to " + src)
    with open(dst, "wb") as f:
        f.write(data)
    print("%s: %d bytes" % (dst, len(data)))

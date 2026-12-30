#!/usr/bin/env python3
"""Post-link step: puts "dcbst rA,rB" directly before every stwcx. in the linked ELF.

The console's own coreinit does that in OSCompareAndSwapAtomic and OSAddAtomic. The compiler
(-mcpu=750, a single-core CPU) and the prebuilt libraries never do. Each stwcx. becomes a branch to
a pad in sly2StwcxPads (aroma_locks.cpp): dcbst; stwcx.; branch back. From the Scooby port's
patch_stwcx.pl. Running it twice changes nothing.
"""
import struct
import sys

path = sys.argv[1]
d = bytearray(open(path, 'rb').read())
assert d[:6] == b'\x7fELF\x01\x02', 'not a big-endian ELF32'
shoff, = struct.unpack_from('>I', d, 32)
shsize, shnum, shstr = struct.unpack_from('>HHH', d, 46)
sh = [struct.unpack_from('>10I', d, shoff + i * shsize) for i in range(shnum)]


def name(table, offset):
    begin = sh[table][4] + offset
    return bytes(d[begin:d.index(0, begin)])


text = next(s for s in sh if name(shstr, s[0]) == b'.text')
symbols = next(s for s in sh if s[1] == 2)
address, offset, size = text[3:6]
found = {}
for o in range(symbols[4], symbols[4] + symbols[5], 16):
    n, value = struct.unpack_from('>II', d, o)
    if n:
        s = name(symbols[6], n)
        if s in (b'sly2StwcxPads', b'sly2StwcxPadsEnd'):
            found[s] = value
first = (found[b'sly2StwcxPads'] - address) // 4
limit = (found[b'sly2StwcxPadsEnd'] - address) // 4
w = list(struct.unpack_from('>%dI' % (size // 4), d, offset))
pad = first
while pad < limit and w[pad]:
    pad += 3
already = (pad - first) // 3
done = odd = 0
for i, word in enumerate(w):
    if first <= i < limit or word & 0xFC0007FF != 0x7C00012D:
        continue
    ab = word & 0x001FF800
    if not any(w[i - k] & 0xFC1FFFFE == 0x7C000028 | ab for k in range(1, min(i, 24) + 1)):
        odd += 1  # not an atomic sequence we understand: leave it
        continue
    assert pad + 3 <= limit, 'sly2StwcxPads is full'
    w[i] = 0x48000000 | ((pad - i) * 4 & 0x03FFFFFC)
    w[pad:pad + 3] = [0x7C00006C | ab, word, 0x48000000 | ((i + 1 - pad - 2) * 4 & 0x03FFFFFC)]
    pad += 3
    done += 1
struct.pack_into('>%dI' % len(w), d, offset, *w)
open(path, 'wb').write(d)
print(f'patch_stwcx: {done} stwcx. given a dcbst, {already} had one, {odd} left alone')

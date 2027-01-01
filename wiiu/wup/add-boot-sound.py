# python add-boot-sound.py <in.wuhb> <sound.wav> <out.wuhb>
# Puts meta/bootSound.btsnd into a wuhb: wuhbtool has no option for it, Aroma's menu plugin does play it.
# The wav: 48 kHz, stereo, 16 bit. Silence is added at the end and only that is repeated until the game is up.
import struct, sys, wave, array

def h32(parent, name):  # the bucket a name is in
    h = parent ^ 123456789
    for c in name.upper(): h = ((h >> 5) | (h << 27)) & 0xffffffff; h ^= c
    return h

def read(d):
    magic, size, *v = struct.unpack('>4sI9Q', d[:80])
    assert magic == b'WUHB' and size == 80
    names = ('dirhash', 'dirs', 'filehash', 'files')
    t = {n: bytearray(d[v[2*i]:v[2*i] + v[2*i+1]]) for i, n in enumerate(names)}
    t['data'] = v[8]; t['end'] = v[0]
    return t

def entries(b):  # files: offset, parent, sibling, data offset, size, next in bucket, name
    o = 0
    while o < len(b):
        f = struct.unpack('>IIQQII', b[o:o+32]); yield (o,) + f[:5] + (bytes(b[o+32:o+32+f[5]]),); o += 32 + (f[5] + 3 & ~3)

def find(d, t, parent, name):  # as the console looks a file up
    n = len(t['filehash']) // 4; o = struct.unpack_from('>I', t['filehash'], h32(parent, name) % n * 4)[0]
    while o != 0xffffffff:
        p, s, of, size, nxt, l = struct.unpack_from('>IIQQII', t['files'], o)
        if p == parent and bytes(t['files'][o+32:o+32+l]) == name: return d[t['data']+of:t['data']+of+size]
        o = nxt
    return None

def main(src, wav, dst):
    d = open(src, 'rb').read(); t = read(d)
    before = [(e[1], e[6], find(d, t, e[1], e[6])) for e in entries(t['files'])]
    assert all(b is not None for _, _, b in before), 'the hash does not fit'
    for p, nm, o in ((0, b'', 0), (0, b'code', 0x18), (0, b'meta', 0x34)):  # the folders follow the same rule
        q = struct.unpack_from('>I', t['dirhash'], h32(p, nm) % (len(t['dirhash']) // 4) * 4)[0]
        while q not in (o, 0xffffffff): q = struct.unpack_from('>I', t['dirs'], q + 16)[0]
        assert q == o, nm
    meta = next(e[1] for e in entries(t['files']) if e[6] == b'meta.ini')
    name = b'bootSound.btsnd'; assert find(d, t, meta, name) is None, 'it has a sound already'
    w = wave.open(wav, 'rb'); assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (48000, 2, 2)
    frames = w.getnframes(); pcm = array.array('h', w.readframes(frames)); pcm.byteswap()
    quiet = 48000 * 7 // 10; assert frames + quiet <= 48000 * 6, 'at most 6 s'
    sound = struct.pack('>II', 2, frames) + pcm.tobytes() + bytes(quiet * 4)

    body = bytearray(d[:t['end']]); body += bytes(-(len(body) - t['data']) % 16)
    offset = len(body) - t['data']; body += sound; body += bytes(-len(body) % 4)
    new = len(t['files']); n = len(t['filehash']) // 4; bucket = h32(meta, name) % n * 4
    old = struct.unpack_from('>I', t['filehash'], bucket)[0]
    t['files'] += struct.pack('>IIQQII', meta, 0xffffffff, offset, len(sound), old, len(name)) + name + bytes(-len(name) % 4)
    struct.pack_into('>I', t['filehash'], bucket, new)
    last = next(e[0] for e in entries(t['files']) if e[1] == meta and e[2] == 0xffffffff and e[0] != new)
    struct.pack_into('>I', t['files'], last + 4, new)
    v = []
    for k in ('dirhash', 'dirs', 'filehash', 'files'): v += [len(body), len(t[k])]; body += t[k]
    body[:80] = struct.pack('>4sI9Q', b'WUHB', 80, *v, t['data'])
    out = bytes(body); c = read(out)
    for p, nm, b in before: assert find(out, c, p, nm) == b, nm
    assert find(out, c, meta, name) == sound and sum(e[1] == meta for e in entries(c['files'])) == 5
    open(dst, 'wb').write(out); print('all', len(before), 'files the same, sound added:', len(sound), 'bytes, total', len(out))

main(*sys.argv[1:4])

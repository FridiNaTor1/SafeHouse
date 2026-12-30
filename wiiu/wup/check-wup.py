# python check-wup.py <wup folder> <laid out title> : unpacks the package in memory and compares every file and hash.
import sys, struct, os, hashlib
from Crypto.Cipher import AES
W, SRC = sys.argv[1:3]; KEY = bytes.fromhex('1337' * 8)  # the package's own key, NUSPacker's default
dec = lambda b, iv: AES.new(KEY, AES.MODE_CBC, iv).decrypt(b); sha = lambda b: hashlib.sha1(b).digest()
tmd = open(W + '/title.tmd', 'rb').read(); tik = open(W + '/title.tik', 'rb').read()
print('title', tmd[0x18C:0x194].hex(), 'ticket', tik[0x1DC:0x1E4].hex(), 'version', tmd[0x1DC:0x1DE].hex())
n = struct.unpack('>H', tmd[0x1DE:0x1E0])[0]; C = {}; bad = 0
for i in range(n):
    cid, idx, typ, size = struct.unpack('>IHHQ', tmd[0xB04 + 48*i:0xB14 + 48*i]); C[idx] = (cid, typ, size, tmd[0xB14 + 48*i:0xB28 + 48*i])
class Content:
    def __init__(s, idx):
        s.cid, s.typ, s.size, s.hash = C[idx]; s.f = open(f'{W}/{s.cid:08X}.app', 'rb'); s.tree = s.typ & 2; s.k = -1
        assert os.path.getsize(s.f.name) == s.size
        if not s.tree: s.plain = dec(s.f.read(), struct.pack('>H', idx) + bytes(14))
        else:
            h3 = open(f'{W}/{s.cid:08X}.h3', 'rb').read(); assert sha(h3) == s.hash, 'h3'; s.h3 = h3
    def block(s, k):
        if k != s.k:
            s.f.seek(k * 0x10000); b = s.f.read(0x10000); h = dec(b[:0x400], bytes(16)); j = k % 16
            d = dec(b[0x400:], h[j*20:j*20+16]); assert sha(d) == h[j*20:j*20+20], ('h0', k)
            assert sha(h[:320]) == h[320 + k//16%16*20:][:20] and sha(h[320:640]) == h[640 + k//256%16*20:][:20] and sha(h[640:960]) == s.h3[k//4096*20:][:20], ('tree', k)
            s.k, s.d = k, d
        return s.d
    def chunks(s, off, size):
        if not s.tree: yield s.plain[off:off+size]; return
        while size:
            k, o = divmod(off, 0xFC00); d = s.block(k)[o:o+size]; yield d; off += len(d); size -= len(d)
fst = dec(open(f'{W}/{C[0][0]:08X}.app', 'rb').read(), bytes(16)); assert fst[:4] == b'FST\0'
assert sha(fst[:C[0][2]]) == C[0][3], 'fst hash'
unit, nc = struct.unpack('>II', fst[4:12]); e = 0x20 + nc*0x20; total = struct.unpack('>I', fst[e+8:e+12])[0]; names = e + total*16
cache = {}; dirs = [(total, '')]; seen = set()
for i in range(1, total):
    while dirs[-1][0] <= i: dirs.pop()
    t, a, b, fl, ci = struct.unpack('>IIIHH', fst[e+16*i:e+16*i+16]); p = names + (t & 0xffffff); nm = fst[p:fst.index(0, p)].decode(); path = dirs[-1][1] + nm
    if t >> 24 & 1: dirs.append((b, path + '/')); continue
    if ci not in cache: cache[ci] = Content(ci)
    off = a if fl & 4 else a * unit
    ref = open(f'{SRC}/{path}', 'rb'); ok = os.path.getsize(ref.name) == b
    for d in cache[ci].chunks(off, b):
        if ref.read(len(d)) != d: ok = False; break
    seen.add(path); bad += not ok
    if not ok or '/' in path and path.split('/')[0] != 'content': print('OK ' if ok else 'BAD', path, b, 'content', ci, 'flags', hex(fl))
want = {os.path.relpath(os.path.join(r, f), SRC).replace('\\', '/') for r, _, fs in os.walk(SRC) for f in fs}
print(len(seen), 'files compared,', bad, 'wrong; missing:', sorted(want - seen), 'extra:', sorted(seen - want))
print('ticket key is', 'still the placeholder (title.tik needs the common key)' if AES.new(bytes(16), AES.MODE_CBC, tik[0x1DC:0x1E4] + bytes(8)).decrypt(tik[0x1BF:0x1CF]) == KEY else 'set')

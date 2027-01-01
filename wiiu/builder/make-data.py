# python make-data.py <laid-out title> <title.tik> <title.cert> <data.zip>
# Gathers what the builder carries: our program, pictures and texts, the ticket, and the sizes and hashes of the tested
# disc image's parts to compare with. The game itself comes from the player, and so does the start sound.
import sys, os, re, hashlib, struct, zipfile, zlib
G, TIK, CERT, OUT = sys.argv[1:5]; here = os.path.dirname(os.path.abspath(__file__))
z = zipfile.ZipFile(OUT, 'w', zipfile.ZIP_DEFLATED, compresslevel=9)
def put(n, b): i = zipfile.ZipInfo(n, (2026, 1, 1, 0, 0, 0)); i.compress_type = zipfile.ZIP_DEFLATED; z.writestr(i, b)
rd = lambda p: open(p, 'rb').read()
rpx = rd(G + '/code/sly2.rpx'); at, count = struct.unpack('>I', rpx[32:36])[0], struct.unpack('>H', rpx[48:50])[0]
for i in range(count):   # the program must not carry a folder name from the PC it was built on
    _, kind, flags, _, off, size = struct.unpack('>6I', rpx[at + 40*i:at + 40*i + 24]); d = rpx[off:off + size] if kind != 8 else b''
    if flags & 0x08000000: d = zlib.decompress(d[4:])
    found = re.search(rb'[ -~]*[/\\]Users[/\\](?!a\\b\.bin)[ -~]*', d); assert not found, found.group()
for n in ('app.xml', 'cos.xml', 'sly2.rpx', 'glslcompiler.rpl'): put('title/code/' + n, rd(f'{G}/code/{n}'))
for n in ('meta.xml', 'iconTex.tga', 'bootTvTex.tga', 'bootDrcTex.tga', 'bootLogoTex.tga'): put('title/meta/' + n, rd(f'{G}/meta/{n}'))
put('title/meta/bootMovie.h264', rd(here + '/corner.h264')); put('title.tik', rd(TIK)); put('title.cert', rd(CERT)); rows = []
for n in sorted(os.listdir(G + '/content/disc/parts')):
    h = hashlib.sha1(); p = f'{G}/content/disc/parts/{n}'
    with open(p, 'rb') as s:
        for b in iter(lambda: s.read(1 << 22), b''): h.update(b)
    rows.append(f'content/disc/parts/{n}\t{os.path.getsize(p)}\t{h.hexdigest()}')
put('disc-list.txt', '\n'.join(rows).encode()); z.close(); print(len(rows), 'parts listed;', os.path.getsize(OUT) >> 10, 'kB')

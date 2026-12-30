# python make-wup.py <game.wuhb> <folder with the disc's parts 00..> <glslcompiler.rpl> <out folder>
# Lays out the game as an installable title (code, content, meta); from the Scooby and Simpsons ports.
# The game knows it is installed by TITLE (platform/wiiu/fsa_direct.cpp): the disc is read from content, the saves are in the title's save area.
import gzip, os, shutil, struct, sys
TITLE = '0005000010F100F2'; NAME = 'Sly 2: Band of Thieves'; SHORT = 'Sly 2'
AUTHOR = 'SafeHouse Wii U port (unofficial)'; RPX = 'sly2.rpx'; OS = '000500101000400A'
here = os.path.dirname(os.path.abspath(__file__))

def wuhb(path):
    d = open(path, 'rb').read(); v = struct.unpack('>4sI9Q', d[:80]); assert v[0] == b'WUHB'
    files, start, r, o = v[8], v[10], {}, 0
    while o < v[9]:
        _, _, of, size, _, l = struct.unpack_from('>IIQQII', d, files + o)
        r[d[files+o+32:files+o+32+l].decode()] = d[start+of:start+of+size]; o += 32 + (l + 3 & ~3)
    return r

def xml(root, rows):
    out = ['<?xml version="1.0" encoding="utf-8"?>', f'<{root} type="complex" access="777">']
    for n, t, l, v in rows: out.append(v if n is None else f'  <{n} type="{t}" length="{l}">{v}</{n}>')
    return ('\n'.join(out) + f'\n</{root}>\n').encode()

def tga(raw, w, h, bits):  # the frame the menu expects: plain TGA of the exact size, with the footer
    if raw[:2] == b'\x1f\x8b': raw = gzip.decompress(raw)
    assert raw[2] == 2 and struct.unpack('<HH', raw[12:16]) == (w, h) and raw[16] == bits, raw[:18].hex()
    assert raw[17] & 0x30 == 0, 'must be stored bottom up'
    at = 18 + raw[0]; px = raw[at:at + w*h*bits//8]; assert len(px) == w*h*bits//8
    head = bytes((0, 0, 2)) + bytes(9) + struct.pack('<HHBB', w, h, bits, 8 if bits == 32 else 0)
    return head + px + bytes(8) + b'TRUEVISION-XFILE.\0'

def main(src, parts, glsl, out):
    assert not os.path.exists(out) or not os.listdir(out), 'the out folder is not empty'
    for d in ('code', 'content', 'meta'): os.makedirs(os.path.join(out, d))
    def put(p, b): open(os.path.join(out, p), 'wb').write(b)
    w = wuhb(src); rpx = [b for n, b in w.items() if n.endswith('.rpx')]; assert len(rpx) == 1, list(w)
    put('code/' + RPX, rpx[0]); put('code/glslcompiler.rpl', open(glsl, 'rb').read())
    put('code/app.xml', xml('app', [('version','unsignedInt',4,1), ('os_version','hexBinary',8,OS), ('title_id','hexBinary',8,TITLE),
        ('title_version','hexBinary',2,'0000'), ('sdk_version','unsignedInt',4,21213), ('app_type','hexBinary',4,'80000000'),
        ('group_id','hexBinary',4,'0000100F'), ('os_mask','hexBinary',32,'0'*64)]))
    perm = '  <permissions type="complex">\n' + ''.join(
        f'    <p{i} type="complex">\n      <group type="unsignedInt" length="4">{g}</group>\n      <mask type="hexBinary" length="8">{"F"*16}</mask>\n    </p{i}>\n'
        for i, g in enumerate((1, 3, 9, 12, 11, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22))) + '  </permissions>'
    # Sizes: 64 MiB of code as Aroma gives a WUHB, 1 GiB in all.
    put('code/cos.xml', xml('app', [('version','unsignedInt',4,1), ('cmdFlags','unsignedInt',4,0), ('argstr','string',4096,RPX),
        ('avail_size','hexBinary',4,'0'*8), ('codegen_size','hexBinary',4,'0'*8), ('codegen_core','hexBinary',4,'00000001'),
        ('max_size','hexBinary',4,'40000000'), ('max_codesize','hexBinary',4,'04000000'), (None,0,0,perm)] +
        [(f'default_stack{i}_size','hexBinary',4,'0'*8) for i in range(3)] + [(f'default_redzone{i}_size','hexBinary',4,'0'*8) for i in range(3)] +
        [(f'exception_stack{i}_size','hexBinary',4,'00001000') for i in range(3)]))
    langs = 'ja en fr de it es zhs ko nl pt ru zht'.split(); u, hx = 'unsignedInt', 'hexBinary'
    rows = [('version',u,4,1), ('product_code','string',32,'WUP-N-ASL2'), ('content_platform','string',32,'WUP'), ('company_code','string',8,'0001'),
        ('mastering_date','string',32,''), ('logo_type',u,4,0)]
    rows += [(n,hx,4,'0'*8) for n in ('app_launch_type','invisible_flag','no_managed_flag','no_event_log','no_icon_database')]
    rows += [('launching_flag',hx,4,'00000005'), ('install_flag',hx,4,'0'*8), ('closing_msg',u,4,0), ('title_version',u,4,0), ('title_id',hx,8,TITLE),
        ('group_id',hx,4,'0000100F'), ('boss_id',hx,8,'0'*16), ('os_version',hx,8,OS), ('app_size',hx,8,'0'*16),
        ('common_save_size',hx,8,'0000000000800000'), ('account_save_size',hx,8,'0000000000100000'), ('common_boss_size',hx,8,'0'*16), ('account_boss_size',hx,8,'0'*16),
        ('save_no_rollback',u,4,0), ('join_game_id',hx,4,'0'*8), ('join_game_mode_mask',hx,8,'0'*16), ('bg_daemon_enable',u,4,1), ('olv_accesskey',u,4,0),
        ('wood_tin',u,4,0), ('e_manual',u,4,0), ('e_manual_version',u,4,0), ('region',hx,4,'F'*8)]
    rows += [('pc_'+n,u,4,v) for n, v in (('cero',128),('esrb',6),('bbfc',192),('usk',0),('pegi_gen',3),('pegi_fin',192),('pegi_prt',4),('pegi_bbfc',3),
        ('cob',0),('grb',128),('cgsrr',128),('oflc',0),('reserved0',192),('reserved1',192),('reserved2',192),('reserved3',192))]
    rows += [('ext_dev_nunchaku',u,4,1), ('ext_dev_classic',u,4,1), ('ext_dev_urcc',u,4,1), ('ext_dev_board',u,4,0), ('ext_dev_usb_keyboard',u,4,0),
        ('ext_dev_etc',u,4,0), ('ext_dev_etc_name','string',512,''), ('eula_version',u,4,0), ('drc_use',u,4,1), ('network_use',u,4,0), ('online_account_use',u,4,0),
        ('direct_boot',u,4,0)] + [(f'reserved_flag{i}',hx,4,v) for i, v in enumerate(('00010001','0'*8,'0'*8,'0'*8,'0'*8,'0'*8,'00000003','00000001'))]
    rows += [('longname_'+l,'string',512,NAME) for l in langs] + [('shortname_'+l,'string',256,SHORT) for l in langs] + [('publisher_'+l,'string',256,AUTHOR) for l in langs]
    rows += [(f'add_on_unique_id{i}',hx,4,'0'*8) for i in range(32)]
    put('meta/meta.xml', xml('menu', rows))
    def pic(n): return next(b for k, b in w.items() if k.startswith(n))
    put('meta/iconTex.tga', tga(pic('iconTex'), 128, 128, 32)); put('meta/bootTvTex.tga', tga(pic('bootTvTex'), 1280, 720, 24)); put('meta/bootDrcTex.tga', tga(pic('bootDrcTex'), 854, 480, 24))
    # Shown on the start screen: the movie is the corner box (your own bootMovie.h264, or ours), the picture the oval one. Never empty: that shows as black.
    put('meta/bootLogoTex.tga', tga(open(os.path.join(here, 'bootLogoTex.tga'), 'rb').read(), 170, 42, 32)); put('meta/bootMovie.h264', open(next(f for f in (os.path.join(here, 'bootMovie.h264'), os.path.join(here, '..', 'builder', 'corner.h264')) if os.path.exists(f)), 'rb').read())
    if 'bootSound.btsnd' in w: put('meta/bootSound.btsnd', w['bootSound.btsnd'])
    n = size = 0
    os.makedirs(os.path.join(out, 'content/disc/parts'))
    for x in sorted(os.listdir(parts)):
        to = os.path.join(out, 'content/disc/parts', x)
        try: os.link(os.path.join(parts, x), to)
        except OSError: shutil.copyfile(os.path.join(parts, x), to)
        n += 1; size += os.path.getsize(to)
    print(n, 'game files,', size >> 20, 'MB;', [(k, len(v)) for k, v in w.items()])

main(*sys.argv[1:5])

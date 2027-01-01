"""Synthetic, asset-free inputs for the launcher's read-only save importer."""

from pathlib import Path
from struct import pack, pack_into
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile, ZipInfo


def _sly1():
    """Sly 1's record: version, size, sum of the bytes from the play time on; world 2 is the furthest played."""
    data = bytearray(0x1A00)
    pack_into("<f", data, 0x0C, 2520.0)
    for world, seconds in enumerate((600.0, 1200.0, 720.0)):
        pack_into("<f", data, 0x10 + world * 1100 + 1092, seconds)
    pack_into("<5I", data, 0x19D8, 2, 0, 5, 1, 42)
    data[0x1000] = 200  # (a byte above 127: the sum takes them unsigned)
    pack_into("<III", data, 0, 0x12, len(data), sum(data[0x0C:]))
    return bytes(data)


def sly1_slot(record):
    """The same record as the runtime keeps it: slotN.sav."""
    fnv = 2166136261
    for byte in record:
        fnv = (fnv ^ byte) * 16777619 & 0xFFFFFFFF
    return pack("<8s3I", b"PCANESAV", 3, len(record), fnv) + record


def _slot(game, serial=None):
    if game == 1:
        return (serial or "BASCUS-97198") + "YAOTWTD!", _sly1()
    size, time_offset, footer, serial = {
        2: (0x5408, 16, (20632, 2582452), 97316),
        3: (0x6808, 20, (21764, 2978085), 97464),
    }[game]
    data = bytearray(size)
    pack_into("<III", data, 0, 3, 4, 12)  # current episode, best episode, world
    pack_into("<f", data, time_offset, 2520.0)
    pack_into("<II", data, size - 8, *footer)
    return f"BASCUS-{serial}YAOTWTD!", bytes(data)


def _entry(name, length=0, cluster=0, *, parent_index=0, file=False):
    mode = 0x8497 if file else 0x8427
    return pack("<H2xI8xII40x32s416x", mode, length, cluster, parent_index, name.encode())


def _psu(name, data):
    return (_entry(name, 3) + _entry(".") + _entry("..") +
            _entry("save1", len(data), file=True) + data + bytes(-len(data) % 1024))


def _psv(name, data):
    # PS3 directory export with one PS2 file. No artwork or console signature.
    header = bytearray(0xA0 + 60)
    pack_into("<4s52xII", header, 0, b"\0VSP", 0x2C, 2)
    pack_into("<I32xI", header, 0x40, len(data), 1)
    pack_into("<II32s", header, 0x68 + 16, 3, 0x8427, name.encode())
    pack_into("<II32sI", header, 0xA0 + 16, len(data), 0x8497, b"save1", len(header))
    return bytes(header) + data


def _card(name, data, damaged=False):
    # damaged: a first save with a broken chain, which the good one stands behind.
    # Standard 8 MiB geometry. FAT links are relative to the allocation area.
    card = bytearray(8192 * 1024)
    pack_into("<28s12s4H6I", card, 0, b"Sony PS2 Memory Card Format ", b"1.2.0.0",
              512, 2, 16, 0xFF00, 8192, 41, 8135, 0, 1023, 1022)
    card[0x50:0x152] = pack("<I", 8) + b"\xff" * 252 + b"\x02\x52"
    pack_into("<32I", card, 8 * 1024, *range(9, 41))
    card[9 * 1024:41 * 1024] = pack("<I", 0x7FFFFFFF) * 8192
    card[-16 * 1024:] = b"\xff" * (16 * 1024)

    def chain(clusters, payload):
        for i, cluster in enumerate(clusters):
            link = 0xFFFFFFFF if i + 1 == len(clusters) else 0x80000000 | clusters[i + 1]
            pack_into("<I", card, 9 * 1024 + 4 * cluster, link)
            offset = (41 + cluster) * 1024
            chunk = payload[i * 1024:(i + 1) * 1024]
            card[offset:offset + len(chunk)] = chunk

    # Cross a FAT page boundary and ensure a linear read misses the footer.
    count = (len(data) + 1023) // 1024
    slots = [4, *range(300, 300 + count - 1)]
    chain([0, 1], _entry(".", 3) + _entry("..") + _entry(name, 4 if damaged else 3, 2))
    first = [*range(600, 600 + count)]
    chain([2, 3], _entry(".", parent_index=2) + _entry("..") +
          (_entry("save1", len(data), first[0], file=True) if damaged else b"") +
          _entry("save2" if damaged else "save1", len(data), slots[0], file=True))
    chain(slots, data)
    if damaged:
        chain(first, data)
        pack_into("<I", card, 9 * 1024 + 4 * first[2], 0x80000000 | slots[3])
    return card


def _archive(path, members, compression=ZIP_DEFLATED):
    with ZipFile(path, "x") as archive:
        for name, data in members.items():
            archive.writestr(ZipInfo(name), data, compress_type=compression)


def generate(directory, game=2) -> dict[str, Path]:
    """Create independent inputs for one game under a fresh temporary directory."""
    name, data = _slot(game)
    root = Path(directory) / f"sly{game}"
    folder = root / "Folder.ps2"
    (folder / name).mkdir(parents=True)
    paths = {
        "folder": folder, "raw": folder / name / "save1",
        "psu": root / "slot.psu", "psv": root / "slot.psv",
        "ps2": root / "Mcd001.ps2", "ps2_no_spare": root / "bare.ps2",
        "card": root / "VMC0.card", "zip": root / "exports.zip",
        "cycle": root / "cycle.ps2", "bad_fat": root / "bad-fat.ps2",
        "beside": root / "beside.ps2", "traversal": root / "traversal.zip", "bad_crc": root / "bad-crc.zip",
    }
    paths["raw"].write_bytes(data)
    paths["psu"].write_bytes(_psu(name, data))
    paths["psv"].write_bytes(_psv(name, data))
    card = _card(name, data)
    paths["ps2_no_spare"].write_bytes(card)
    paths["card"].write_bytes(card)
    paths["beside"].write_bytes(_card(name, data, damaged=True))
    (folder / "_pcsx2_superblock").write_bytes(card[:512])
    with paths["ps2"].open("xb") as image:
        for i in range(0, len(card), 512):
            image.write(card[i:i + 512] + bytes(16))  # spare area, no ECC
    for key, link in (("cycle", 4), ("bad_fat", 9000)):
        pack_into("<I", card, 9 * 1024 + 4 * 300, 0x80000000 | link)
        paths[key].write_bytes(card)

    _archive(paths["zip"], {f"exports/{paths[k].name}": paths[k].read_bytes()
                            for k in ("psu", "psv")})
    _archive(paths["traversal"], {"../save1": data})
    _archive(paths["bad_crc"], {"save1": data}, ZIP_STORED)
    damaged = bytearray(paths["bad_crc"].read_bytes())
    damaged[damaged.index(data) + 64] ^= 1  # change only an unused byte of the payload
    paths["bad_crc"].write_bytes(damaged)
    return paths

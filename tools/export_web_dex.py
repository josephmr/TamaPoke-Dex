#!/usr/bin/env python3
"""Exports what the online Pokedex (server/) needs to draw a dex, from the same
sources the firmware is built from -- never a second hand-kept copy.

Writes into server/static/dex/:
  dex.json   regions, species names (EN plus the DE/FR the panel shows),
             each gym region's ladder (leader names and types) and the type
             colours, for the badge strip
  sheet.png  every species' 40x40 gallery thumbnail, in dex order, CELL px a
             cell, COLS to a row -- the exact art the board's Pokedex shows
  badges.png the board's gym badges (badges.h), 8 to a row, one row per region
             that HAS art; a region past BADGE_REGIONS gets none, never another
             region's (see badgeArtFor() in TamaPoke.ino)

The thumbnails come from thumbs.bin (format TPTH, see make_thumbs.py). It is
read from tools/sdcard/mons/thumbs.bin if present, else out of the Kanto pack
web/sprites-kanto.pak, where it rides (format TPAK, see pack_bundle.py).

  python3 tools/export_web_dex.py
"""
import json
import os
import re
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..')
OUT = os.path.join(ROOT, 'server', 'static', 'dex')
CELL = 40
COLS = 32

sys.path.insert(0, HERE)
from dex_data import DEX, REGIONS  # noqa: E402

DEX_COUNT = int(re.search(r'#define DEX_COUNT (\d+)', open(os.path.join(ROOT, 'dex.h')).read()).group(1))


# ---------------------------------------------------------------- names ----
def localized_names():
    """names.h -> {'de': [...], 'fr': [...]}, index = dex, None = same as EN."""
    src = open(os.path.join(ROOT, 'names.h'), encoding='utf-8').read()
    out = {}
    for lang in ('DE', 'FR'):
        m = re.search(r'SPECIES_NAME_%s\[[^\]]*\]\s*=\s*\{(.*?)\n\};' % lang, src, re.S)
        if not m:
            raise SystemExit(f'names.h: no SPECIES_NAME_{lang} table')
        vals = []
        for line in m.group(1).splitlines():
            line = line.strip()
            if line.startswith('nullptr'):
                vals.append(None)
            elif line.startswith('"'):
                vals.append(re.match(r'"((?:[^"\\]|\\.)*)"', line).group(1))
        if len(vals) != DEX_COUNT + 1:
            raise SystemExit(f'names.h: {lang} has {len(vals)} entries, expected {DEX_COUNT + 1}')
        out[lang.lower()] = vals
    return out


# ------------------------------------------------------------- trainers ----
def type_enum():
    """dex.h's PkType enum -> {'T_NORMAL': 0, ...}, in declaration order."""
    src = open(os.path.join(ROOT, 'dex.h'), encoding='utf-8').read()
    body = re.search(r'enum PkType : uint8_t \{(.*?)\}', src, re.S).group(1)
    # implicit values only: T_NONE = 255 is a sentinel, not a type
    names = re.findall(r'\b(T_\w+)\s*(?=,|$)', body)
    count = int(re.search(r'#define TYPE_COUNT (\d+)', src).group(1))
    if len(names) != count:
        raise SystemExit(f'dex.h: {len(names)} types in PkType, TYPE_COUNT is {count}')
    return {n: i for i, n in enumerate(names)}


def type_colors(count):
    """types.h TYPE_COL (RGB565) -> ['#rrggbb', ...], indexed by type."""
    src = open(os.path.join(ROOT, 'types.h'), encoding='utf-8').read()
    body = re.search(r'TYPE_COL\[TYPE_COUNT\]\s*=\s*\{(.*?)\};', src, re.S).group(1)
    body = re.sub(r'//[^\n]*', '', body)
    vals = [int(v, 16) for v in re.findall(r'0x[0-9A-Fa-f]+', body)]
    if len(vals) < count:
        raise SystemExit(f'types.h: TYPE_COL has {len(vals)} colours, expected {count}')
    return ['#%02x%02x%02x' % rgb565(v) for v in vals[:count]]


def ladders():
    """trainers.h -> [{region, leaders: [{name, title, type}]}] in TRAINER_SETS order."""
    src = open(os.path.join(ROOT, 'trainers.h'), encoding='utf-8').read()
    gyms = int(re.search(r'#define TRAINER_GYMS (\d+)', src).group(1))
    types = type_enum()
    tables = {}
    for m in re.finditer(r'static const Trainer (TRAINERS_\w+)\[TRAINER_COUNT\]\s*=\s*\{(.*?)\n\};', src, re.S):
        tables[m.group(1)] = [{'name': n, 'title': t, 'type': types[ty]}
                              for n, t, ty in re.findall(r'^\s*\{\s*"([^"]*)",\s*"([^"]*)",\s*(T_\w+)', m.group(2), re.M)]
    sets = re.search(r'TRAINER_SETS\[GYM_REGIONS\]\s*=\s*\{(.*?)\n\};', src, re.S).group(1)
    out = []
    for table, region in re.findall(r'\{\s*(TRAINERS_\w+),\s*"([^"]+)"\s*\}', sets):
        out.append({'region': region, 'leaders': tables[table]})
    return gyms, out


# ----------------------------------------------------------- thumbnails ----
def thumbs_bin():
    p = os.path.join(HERE, 'sdcard', 'mons', 'thumbs.bin')
    if os.path.exists(p):
        return open(p, 'rb').read()
    pak = open(os.path.join(ROOT, 'web', 'sprites-kanto.pak'), 'rb').read()
    if pak[:4] != b'TPAK':
        raise SystemExit('sprites-kanto.pak: bad magic')
    (count,) = struct.unpack_from('<H', pak, 4)
    p, index = 6, []
    for _ in range(count):
        n = pak[p]
        name = pak[p + 1:p + 1 + n].decode()
        (size,) = struct.unpack_from('<I', pak, p + 1 + n)
        index.append((name, size))
        p += 1 + n + 4
    for name, size in index:
        if name.endswith('thumbs.bin'):
            return pak[p:p + size]
        p += size
    raise SystemExit('no thumbs.bin in sprites-kanto.pak')


def rgb565(v):
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


def sheet(buf):
    if buf[:4] != b'TPTH':
        raise SystemExit('thumbs.bin: bad magic')
    (count,) = struct.unpack_from('<H', buf, 4)
    rows = (DEX_COUNT + COLS - 1) // COLS
    W, H = COLS * CELL, rows * CELL
    px = bytearray(W * H * 4)  # RGBA, transparent
    drawn = set()
    for dex in range(1, min(count, DEX_COUNT) + 1):
        (off,) = struct.unpack_from('<I', buf, 6 + 4 * (dex - 1))
        if not off or off + 3 > len(buf):
            continue
        w, h, n = buf[off], buf[off + 1], buf[off + 2]
        pal = [rgb565(struct.unpack_from('<H', buf, off + 3 + 2 * i)[0]) for i in range(n)]
        d = off + 3 + 2 * n
        if w == 0 or h == 0 or d + w * h > len(buf):
            continue
        cx = ((dex - 1) % COLS) * CELL + (CELL - w) // 2
        cy = ((dex - 1) // COLS) * CELL + (CELL - h) // 2
        for r in range(h):
            for c in range(w):
                i = buf[d + r * w + c]
                if i == 0xFF or i >= n:
                    continue
                o = ((cy + r) * W + cx + c) * 4
                px[o:o + 4] = bytes((*pal[i], 255))
        drawn.add(dex)
    return W, H, px, drawn


# ---------------------------------------------------------------- badges ----
def badge_sheet():
    """badges.h -> (BADGE_PX, BADGE_REGIONS, W, H, RGBA): BADGES_ART[region][i] drawn into a
    grid of BADGE_PX cells, 8 to a row. Index 0xFF is transparent."""
    src = open(os.path.join(ROOT, 'badges.h'), encoding='utf-8').read()
    size = int(re.search(r'#define BADGE_PX (\d+)', src).group(1))
    regions = int(re.search(r'#define BADGE_REGIONS (\d+)', src).group(1))
    arrays = {}
    for m in re.finditer(r'static const uint(?:16|8)_t (\w+)\[\d+\]\s*=\s*\{(.*?)\};', src, re.S):
        arrays[m.group(1)] = [int(v, 0) for v in re.findall(r'0x[0-9A-Fa-f]+|\d+', m.group(2))]
    table = re.search(r'BADGES_ART\[BADGE_REGIONS\]\[(\d+)\]\s*=\s*\{(.*?)\n\};', src, re.S)
    per = int(table.group(1))
    rows = re.findall(r'^\s*\{(.*?)\},\s*$', table.group(2), re.M)
    if len(rows) != regions:
        raise SystemExit(f'badges.h: BADGES_ART has {len(rows)} rows, expected {regions}')
    W, H = per * size, regions * size
    px = bytearray(W * H * 4)
    for r, row in enumerate(rows):
        pairs = re.findall(r'\{\s*(\w+_PAL),\s*(\w+_IDX)\s*\}', row)
        if len(pairs) != per:
            raise SystemExit(f'badges.h: region {r} has {len(pairs)} badges, expected {per}')
        for i, (pal_name, idx_name) in enumerate(pairs):
            pal = [rgb565(v) for v in arrays[pal_name]]
            idx = arrays[idx_name]
            if len(idx) != size * size:
                raise SystemExit(f'badges.h: {idx_name} has {len(idx)} pixels, expected {size * size}')
            for y in range(size):
                for x in range(size):
                    v = idx[y * size + x]
                    if v == 0xFF or v >= len(pal):
                        continue
                    o = ((r * size + y) * W + i * size + x) * 4
                    px[o:o + 4] = bytes((*pal[v], 255))
    return size, regions, W, H, px


def write_png(path, W, H, px):
    raw = b''.join(b'\x00' + bytes(px[y * W * 4:(y + 1) * W * 4]) for y in range(H))

    def chunk(t, data):
        c = struct.pack('>I', len(data)) + t + data
        return c + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 6, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(raw, 9)))
        f.write(chunk(b'IEND', b''))


def main():
    os.makedirs(OUT, exist_ok=True)
    names = localized_names()
    by_num = {e[0]: e for e in DEX}
    W, H, px, drawn = sheet(thumbs_bin())
    species = []
    for d in range(1, DEX_COUNT + 1):
        e = by_num.get(d)
        en = e[2] if e else f'#{d}'
        s = {'en': en}
        if d not in drawn:
            s['art'] = False   # no thumbnail: the page shows the number
        for lang in ('de', 'fr'):
            if names[lang][d]:
                s[lang] = names[lang][d]
        species.append(s)
    gyms, ladder = ladders()
    types = type_enum()
    write_png(os.path.join(OUT, 'sheet.png'), W, H, px)
    bpx, bregions, BW, BH, bpix = badge_sheet()
    write_png(os.path.join(OUT, 'badges.png'), BW, BH, bpix)
    data = {
        'dexCount': DEX_COUNT,
        'cell': CELL,
        'cols': COLS,
        'regions': [{'name': n, 'lo': lo, 'hi': hi} for n, lo, hi, _ in REGIONS],
        'gyms': gyms,
        'ladders': ladder,
        'badgePx': bpx,
        'badgeRegions': bregions,
        'typeColors': type_colors(len(types)),
        'species': species,
    }
    with open(os.path.join(OUT, 'dex.json'), 'w', encoding='utf-8') as f:
        json.dump(data, f, ensure_ascii=False, separators=(',', ':'))
    print(f'dex.json: {DEX_COUNT} species, {len(REGIONS)} regions, {len(ladder)} ladders')
    print(f'sheet.png: {W}x{H}, {len(drawn)} thumbnails drawn')
    print(f'badges.png: {BW}x{BH}, {bregions} regions with art of {len(ladder)} ladders')
    if len(drawn) < DEX_COUNT * 0.9:
        raise SystemExit(f'only {len(drawn)}/{DEX_COUNT} thumbnails -- is thumbs.bin stale?')


if __name__ == '__main__':
    main()

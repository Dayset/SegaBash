#!/usr/bin/env python3
"""Build an isolated H40 display test. No gameplay, sound or scene DMA.

Run python3 tools/duel_probe.py out/duel.bin. The first 915 poses are
mirrored pairs. The sprite table reserves empty shadow and glint boxes.
Use --reference for packed RGB24 frames for a BlastEm color comparison.
"""
import argparse
import re
import struct
from pathlib import Path

import check_duel as model


def colors():
    palette = [(1, 1, 2)]*16
    for name in ("red", "limb", "gold"):
        body = model.MAIN.split("pal_"+name+"[16] = {")[1].split("}")[0]
        palette.append((0, 0, 0))
        palette.extend(tuple(map(int, rgb)) for rgb in
                       re.findall(r"VDPCOLOR\((\d),(\d),(\d)\)", body))
    assert len(palette) == 64
    return palette


def build(output, reference, scale):
    # Vectors, header and 68000 program, with a separate DMA command list.
    rom = bytearray(512)

    def word(*values):
        for v in values:
            rom.extend(struct.pack(">H", v & 65535))

    def control(v):
        word(0x32bc, v)

    def wait(line):
        word(0x1012, 0x0c00, line, 0x66f8)

    poses = model.keys()
    frames = len(poses)*len(model.VIEWS)
    word(0x46fc, 0x2700, 0x41f9, 0xc0, 0, 0x43f9, 0xc0, 4, 0x45f9, 0xc0, 8)
    for i, v in enumerate([4, 0x14, 48, 44, 5, 120, 0, 0, 0, 0, 255, 0, 129, 56, 0, 2, 1, 0, 0]):
        control(0x8000+i*256+v)
    control(0x4000)
    control(0)
    word(0x7000, 0x323c, 32767, 0x3080, 0x51c9, -4)  # clear VRAM
    control(0x4000)
    control(0x10)
    word(*[0x3080]*40)
    control(0xc000)
    control(0)
    levels = [0, 49, 87, 119, 146, 174, 206, 255]
    rgb = []
    for r, g, b in colors():
        word(0x30bc, 2*r+32*g+512*b)
        rgb.append(bytes((levels[r], levels[g], levels[b])))
    control(0x8154)
    wait(5)
    wait(225)
    word(0x4df9, 0, 4096, 0x3c3c, frames-1)  # A6 list, D6 frame count
    loop = len(rom)
    control(0x8f02)
    word(*[0x329e]*14)  # SAT, then graphics, seven command words each
    wait(5)
    wait(225)
    control(0x8f06)  # completed-frame marker for the observer
    word(0x51ce, loop-len(rom)-2, 0x60fe)
    assert len(rom) < 4096
    commands = bytearray()
    rom.extend(bytes(0x10000-len(rom)))

    def transfer(block, dest):
        # The DMA source counter wraps at each 128 KiB bank.
        if len(rom) % 131072 + len(block) > 131072:
            rom.extend(bytes(131072-len(rom) % 131072))
        src = len(rom)//2
        count = len(block)//2
        commands.extend(struct.pack(">7H", 0x9300+(count & 255), 0x9400+(count >> 8),
                                    0x9500+(src & 255), 0x9600+((src >> 8) & 255),
                                    0x9700+(src >> 16), 0x4000+(dest & 0x3fff),
                                    0x80+(dest >> 14)))
        rom.extend(block)

    for view in model.VIEWS:
        for i, pose in enumerate(poses):
            if i % 61 == 0:
                order = list(range(31))
            body, shadow = model.fighter(pose, scale, view, order)
            layout, data = model.compact(body, shadow, export=True)
            sprites = [(-32, -32, 4, 4, 0)]
            pixels = {}
            for mirror, origin in enumerate((80, 240)):
                for pal, x, y, w, h, offset in layout:
                    left = origin-x-8*w if mirror else origin+x
                    attr = (pal << 13) | (mirror << 11) | (32+offset+mirror*len(data)//32)
                    sprites.append((left, y+196, w, h, attr))
                y, width, height = shadow
                sprites.append((origin, 196+y, width//8, height//8, 0))
                if reference:
                    for _, x, y, _, _, pal, dots in body:
                        for dx, dy, ink in dots:
                            px = origin-(x+dx)-1 if mirror else origin+x+dx
                            py = 196+y+dy
                            if 0 <= px < 320 and 0 <= py < 224:
                                pixels.setdefault(py*320+px, rgb[pal*16+ink])
            glint = ((model.SUN+16+960-view[0]) & 1023)-32
            if glint < 320:
                sprites.append((glint, 136, 4, 2, 0))
            assert len(sprites) <= 80 and len(data)*2 <= 145*32
            sat = bytearray()
            for j, (x, y, w, h, attr) in enumerate(sprites):
                size = (w-1)*4+h-1
                sat.extend(struct.pack(">4H", y+128, size*256+(j+1)%len(sprites), attr, x+128))
            transfer(sat, 0xf000)
            transfer(data+data, 1024)  # charge both players for all tiles
            if reference:
                frame = bytearray(rgb[0]*(320*224))
                for p, color in pixels.items():
                    frame[3*p:3*p+3] = color
                reference.write(frame)
    assert len(commands) == frames*28 and 4096+len(commands) <= 65536
    rom[4096:4096+len(commands)] = commands
    rom.extend(bytes((1 << (len(rom)-1).bit_length())-len(rom)))
    rom[:8] = struct.pack(">II", 0xfffe00, 512)
    rom[256:512] = b" "*256
    rom[256:272] = b"SEGA GENESIS    "
    rom[288:304] = b"DUEL ROW PROBE  "
    rom[384:398] = b"GM 00000000-00"
    rom[416:432] = struct.pack(">IIII", 0, len(rom)-1, 0xff0000, 0xffffff)
    rom[496] = 85
    rom[398:400] = struct.pack(">H", sum(v[0] for v in struct.iter_unpack(">H", rom[512:])) & 65535)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(rom)
    print(frames, "frames,", len(rom), "ROM bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--scale", type=int, default=128, choices=range(128, 143))
    parser.add_argument("--reference", type=Path)
    args = parser.parse_args()
    if args.reference:
        with args.reference.open("wb") as stream:
            build(args.output, stream, args.scale)
    else:
        build(args.output, None, args.scale)

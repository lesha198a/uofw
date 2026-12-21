"""Relocations of a PSP PRX (program headers 0x700000A0 = Elf32_Rel list, 0x700000A1 = packed "type B").

prx_relocs(data) -> {address: type} with MIPS types 2 (R_MIPS_32), 4 (R_MIPS_26), 5 (HI16), 6 (LO16); addresses are
segment vaddr + offset. Type B decoder ported from prxtool's CProcessPrx::LoadRelocsTypeB (ProcessPrx.C).
"""
import struct


def prx_relocs(data):
    phoff, = struct.unpack_from('<I', data, 0x1C)
    phnum, = struct.unpack_from('<H', data, 0x2C)
    ph = [struct.unpack_from('<8I', data, phoff + 32 * i) for i in range(phnum)]
    out = {}
    for idx, p in enumerate(ph):
        ptype, off, vaddr, _, filesz = p[:5]
        if ptype == 0x700000A0:
            for k in range(0, filesz, 8):
                r_off, info = struct.unpack_from('<II', data, off + k)
                t = info & 0xFF
                out[ph[(info >> 8) & 0xFF][2] + r_off] = {7: 4, 8: 6}.get(t, t)  # X_J26/X_JAL26 -> 26
        elif ptype == 0x700000A1:
            out.update(_type_b(data[off:off + filesz], idx, ph))
    return out


def _type_b(d, nseg, ph):
    part1s, part2s, block1s = d[2], d[3], d[4]
    block1 = d[4:4 + block1s]
    block2 = d[4 + block1s:]
    block2s = block2[0]
    pos = 4 + block1s + block2s
    nbits = 1
    while (1 << nbits) < nseg:
        nbits += 1
    out = {}
    offset = 0
    ofsbase = 0
    while pos < len(d):
        cmd = d[pos] | (d[pos + 1] << 8)
        pos += 2
        t1 = ((cmd << (16 - part1s)) & 0xFFFF) >> (16 - part1s)
        part1 = block1[t1]
        if part1 & 1 == 0:
            ofsbase = (((cmd << (16 - part1s - nbits)) & 0xFFFF) >> (16 - nbits))
            if part1 & 6 == 0:
                offset = cmd >> (part1s + nbits)
            elif part1 & 6 == 4:
                offset, = struct.unpack_from('<I', d, pos)
                pos += 4
            else:
                raise ValueError('bad size')
            continue
        t2 = ((cmd << (16 - (part1s + nbits + part2s))) & 0xFFFF) >> (16 - part2s)
        part2 = block2[t2]
        if part1 & 6 == 0:
            v = cmd - 0x10000 if cmd & 0x8000 else cmd
            offset += v >> (part1s + part2s + nbits)
        elif part1 & 6 == 2:
            v = cmd - 0x10000 if cmd & 0x8000 else cmd
            offset += ((v >> (part1s + part2s + nbits)) << 16) | (d[pos] | (d[pos + 1] << 8))
            pos += 2
        elif part1 & 6 == 4:
            offset, = struct.unpack_from('<I', d, pos)
            pos += 4
        else:
            raise ValueError('bad part1 size')
        offset &= 0xFFFFFFFF
        a = part1 & 0x38
        if a == 0x10:
            pos += 2
        elif a == 0x18:
            raise ValueError('bad addend size')
        t = {2: 2, 3: 4, 6: 4, 7: 4, 4: 5, 1: 6, 5: 6}.get(part2)
        if t:
            out[ph[ofsbase][2] + offset] = t
    return out


if __name__ == '__main__':
    import sys
    from collections import Counter
    r = prx_relocs(open(sys.argv[1], 'rb').read())
    print(len(r), Counter(r.values()))

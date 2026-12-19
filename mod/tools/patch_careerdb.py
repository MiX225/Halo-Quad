#!/usr/bin/env python3
r"""Raise the campaign lobby cap in MCC's careerdb.xml without touching anything else.

Usage: python -I patch_careerdb.py <stock careerdb.xml> <output careerdb.xml> [maxplayers=4] [Halo1 Halo2 ...]

Only the MaxPlayers attribute of the <Campaign> tag inside the listed <HaloN> sections is changed
(default: both Halo1 and Halo2, value 4). Byte-for-byte identical everywhere else (the file is
read and written as bytes so tabs, line endings and encoding survive).
"""
import re
import sys


def main():
    src, dst = sys.argv[1], sys.argv[2]
    rest = sys.argv[3:]
    cap = int(rest[0]) if rest and rest[0].isdigit() else 4
    sections = [s for s in rest if not s.isdigit()] or ['Halo1', 'Halo2']
    data = open(src, 'rb').read()
    changed = 0
    for sec in sections:
        block = re.search(rb'<' + sec.encode() + rb'>.*?</' + sec.encode() + rb'>', data, re.S)
        if not block:
            raise SystemExit('section <%s> not found' % sec)
        new_block, n = re.subn(rb'(<Campaign\b[^>]*?\bMaxPlayers=")\d+(")', rb'\g<1>%d\g<2>' % cap, block.group(0), count=1, flags=re.S)
        print('%s: <Campaign MaxPlayers> -> %d (%d replacement)' % (sec, cap, n))
        changed += n
        data = data[:block.start()] + new_block + data[block.end():]
    if not changed:
        raise SystemExit('no <Campaign MaxPlayers> attribute found')
    open(dst, 'wb').write(data)
    print('written', dst, len(data), 'bytes')


main()

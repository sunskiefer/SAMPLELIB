#!/usr/bin/env python3
"""SAMPLELIB (L'Cronx): the factory pattern bank (plugin/data/factory.txt), 8 patterns for each library (the 17 Citizen DJ ones and the streamed ones).
Each one: an item of that library, a place in it, and a 4-row, 16-step groove (the clips' starts and lengths are the site's own,
as SAMPLELIB's REMIX page sets them). Line format: <name> TAB <state> (SAMPLELIB's own state string, "SL1;...")."""
import os, sys
libdir = sys.argv[1]
out = sys.argv[2]
GROOVES = [  # four rows of 16 steps each, written as 4 groups of 4
    ("BOOM BAP",   ["1000 0000 1010 0000", "0000 1000 0000 1000", "0010 0000 0000 0010", "0000 0010 0100 0000"]),
    ("CHOP SHOP",  ["1001 0010 0100 1000", "0000 1000 0000 1001", "0100 0001 0010 0000", "0010 0100 1000 0100"]),
    ("LAID BACK",  ["1000 0000 0010 0000", "0000 0000 1000 0000", "0000 1000 0000 0010", "0010 0000 0000 1000"]),
    ("STUTTER",    ["1100 0000 1100 0000", "0000 1010 0000 1010", "0011 0000 0011 0000", "0000 0101 0000 0101"]),
    ("DUSTY LOOP", ["1000 1000 1000 1000", "0010 0000 0010 0000", "0000 0010 0000 0010", "0001 0000 0100 0001"]),
    ("HALF TIME",  ["1000 0000 0000 0000", "0000 0000 1000 0000", "0000 1000 0000 0100", "0010 0000 0010 0000"]),
    ("SWING CUT",  ["1000 0010 0000 1000", "0000 1000 0010 0000", "0010 0000 1000 0010", "0000 0001 0000 0001"]),
    ("RUSH",       ["1010 1010 1000 1000", "0000 1000 0000 1010", "0101 0000 0101 0000", "0000 0101 0010 0100"]),
]
GAINS = [-3.0, -4.0, -3.0, -5.0]
lines = []
for line in open(os.path.join(libdir, 'collections.txt'), encoding='utf-8'):
    uid, title = line.rstrip('\n').split('\t')
    items, phrases, samps, remix = [], [], [], []
    for l in open(os.path.join(libdir, uid + '.txt'), encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if f[0] == 'I': items.append(f[1])
        elif f[0] == 'P': phrases.append((int(f[2]), int(f[3])))
        elif f[0] == 'A': samps.append((int(f[1]), int(f[2]), int(f[3]), int(f[4])))
        elif f[0] == 'R': remix.append((int(f[1]), f[2], [int(x) for x in f[3].split(',')]))
    net = any(l.startswith('K\t') for l in open(os.path.join(libdir, uid + '.txt'), encoding='utf-8'))
    if net:
        # a streamed library: each lane names a recording; the plugin streams it and uses its strongest clip
        n = max(len(items), 1)
        short = title.upper()
        for k in range(8):
            gname, rows = GROOVES[(k + len(lines)) % len(GROOVES)]
            st = 'SL1;lib=%s;page=1;item=-1;si=0;sub=-1;note=-1;pmin=0;pmax=100000;cell=-1;px=0;py=0' % uid
            first = None
            for t in range(4):
                it = ((k * 37 + t * 11) * 7919) % n if items else (k * 4 + t)
                if first is None and items: first = items[it]
                st += ';t%d=%s:%.2f:0.0000:0.5000:0:0:-1:2:0:1.000:%d' % (t, rows[t].replace(' ', ''), GAINS[t], 120 if t != 1 else 300)
                st += ';r%d=%d:-1:0' % (t, it)
            name = '%s %d  %s%s' % (short, k + 1, gname, ('  ' + first) if first else '')
            lines.append(name.replace('\t', ' ')[:95] + '\t' + st)
        continue
    if not remix: continue
    short = title.replace('The National Jukebox: ', 'JUKEBOX ').upper()
    for k in range(8):
        ri = (k * len(remix)) // 8
        item, rtitle, sl = remix[ri]
        si = (len(sl) * (k % 4 + 1)) // 5
        gname, rows = GROOVES[(k + len(lines)) % len(GROOVES)]
        st = 'SL1;lib=%s;page=1;item=%d;si=%d;sub=-1;note=-1;pmin=0;pmax=100000;cell=-1;px=0;py=0' % (uid, item, si)
        for t in range(4):
            a = samps[sl[(si + t) % len(sl)]]
            ph = phrases[a[3]]
            cs = (a[1] - ph[0]) / 1000.0 if a[1] > ph[0] else 0.0
            cd = a[2] / 1000.0
            pd = ph[1] / 1000.0
            if cs > pd: cs = pd
            if cs + cd > pd: cd = pd - cs
            st += ';t%d=%s:%.2f:%.4f:%.4f:0:0' % (t, rows[t].replace(' ', ''), GAINS[t], cs, cd)
        name = '%s %d  %s  %s' % (short, k + 1, gname, rtitle)
        lines.append(name.replace('\t', ' ') + '\t' + st)
with open(out, 'w', encoding='utf-8') as f:
    f.write('# SAMPLELIB factory patterns: name TAB state. %d patterns.\n' % len(lines))
    for l in lines: f.write(l + '\n')
print(len(lines), 'factory patterns')

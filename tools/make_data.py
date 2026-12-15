#!/usr/bin/env python3
"""SAMPLELIB (L'Cronx): turn Citizen DJ's own data files (LibraryOfCongress/citizen-dj, Unlicense) into the small text files the
plugin reads. Same rules as the site's code (js/explore.js, js/lib/collections.js):
  - a clip's "context" phrase = the phrase of the same item whose start is the closest one at or before the clip's start
  - remix items = items with more than one sample, sorted by title ("title (year)" when the title doesn't end in ")")
  - the sample pool = the 64 x 64 sprite grid; each cell's brightness comes from the site's own sprite picture
Usage: make_data.py <citizen-dj checkout> <out dir>"""
import json, os, sys
from PIL import Image

src, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
D = lambda kind, uid: json.load(open(os.path.join(src, 'data', kind, uid + '.json')))

def clean(s):
    return ' '.join(str(s).replace('\t', ' ').split())

def expand(d):
    heads = d['itemHeadings']
    groups = d.get('groups', {})
    lists = d.get('lists', [])
    rows = []
    for it in d['items']:
        o = dict(zip(heads, it))
        for k, gl in groups.items():
            if k not in o: continue
            if k in lists: o[k] = [gl[i] for i in o[k]]
            else: o[k] = gl[o[k]]
        rows.append(o)
    return rows

cols = []
for fn in sorted(os.listdir(os.path.join(src, '_collections'))):
    uid = fn[:-3]
    title = None
    for line in open(os.path.join(src, '_collections', fn), encoding='utf-8'):
        if line.startswith('title:'):
            title = line.split(':', 1)[1].strip().strip('"')
            break
    if not os.path.exists(os.path.join(src, 'data', 'spritedata', uid + '.json')): continue
    cols.append((uid, title))
# Inventing Entertainment (loc-edison) first: the page the user started from
cols.sort(key=lambda c: (c[0] != 'loc-edison', c[1].lower()))

with open(os.path.join(out, 'collections.txt'), 'w', encoding='utf-8') as f:
    for uid, title in cols:
        f.write('%s\t%s\n' % (uid, clean(title)))

for uid, title in cols:
    meta = D('metadata', uid)
    mheads = meta['itemHeadings']
    mgroups = meta.get('groups', {})
    mlists = meta.get('lists', [])
    subjects = mgroups.get('subjects', [])
    items = []
    for it in meta['items']:
        o = dict(zip(mheads, it))
        contrib = [mgroups['contributors'][i] for i in o.get('contributors', [])] if 'contributors' in mgroups else []
        items.append({'title': clean(o.get('title', '')), 'filename': str(o.get('filename', '')), 'year': o.get('year', '') or '',
                      'contrib': [clean(c) for c in contrib], 'subjects': o.get('subjects', []) or [], 'url': o.get('url', '') or ''})
    byfile = {it['filename']: i for i, it in enumerate(items)}
    phrases = expand(D('phrasedata', uid))
    ph_by_item = {}
    for pi, p in enumerate(phrases):
        ph_by_item.setdefault(p['itemFilename'], []).append(pi)
    def phrase_for(itemfile, start):
        cands = ph_by_item.get(itemfile)
        if not cands: return -1
        best, bd = cands[0], None
        for pi in cands:
            d = start - phrases[pi]['start']
            if d < 0: d = 999999
            if bd is None or d < bd: best, bd = pi, d
        return best
    samples = expand(D('sampledata', uid))
    sp = []
    for s in samples:
        fnm = str(s['sourceFilename'])
        if fnm not in byfile: continue
        pi = phrase_for(fnm, s['sourceStart'])
        if pi < 0: continue
        sp.append((byfile[fnm], int(s['sourceStart']), int(s['dur']), pi))
    by_item = {}
    for k, s in enumerate(sp):
        by_item.setdefault(s[0], []).append(k)
    remix = []
    for ii, ks in by_item.items():
        if len(ks) > 1:
            it = items[ii]
            t = it['title']
            if it['year'] not in ('', None) and not t.endswith(')'): t += ' (%s)' % it['year']
            remix.append((t, ii, sorted(ks, key=lambda k: sp[k][1])))
    remix.sort(key=lambda r: r[0])
    spr = json.load(open(os.path.join(src, 'data', 'spritedata', uid + '.json')))
    ncol = spr['width'] // spr['cellW']; nrow = spr['height'] // spr['cellH']
    im = Image.open(os.path.join(src, 'img', 'sprites', spr['image'])).convert('L').resize((ncol, nrow), Image.BOX)
    lum = list(im.getdata())
    lo, hi = min(lum), max(lum) or 1
    with open(os.path.join(out, uid + '.txt'), 'w', encoding='utf-8') as f:
        f.write('T\t%s\n' % clean(title))
        f.write('C\t%d\t%d\n' % (ncol, nrow))
        for s in subjects: f.write('S\t%s\n' % clean(s))
        for n in spr['notes']: f.write('N\t%s\n' % n)
        for it in items:
            f.write('I\t%s\t%s\t%s\t%s\t%s\n' % (it['title'], it['year'], '; '.join(it['contrib']),
                                                ','.join(str(x) for x in it['subjects']), it['url']))
        for p in phrases:
            f.write('P\t%s\t%d\t%d\n' % (p['clipFilename'], int(p['start']), int(p['dur'])))
        for s in sp: f.write('A\t%d\t%d\t%d\t%d\n' % s)
        for t, ii, ks in remix: f.write('R\t%d\t%s\t%s\n' % (ii, t, ','.join(str(k) for k in ks)))
        for i, s in enumerate(spr['sprites']):
            itemfile = spr['filenames'][s[4]]
            ii = byfile.get(str(itemfile), -1)
            pi = phrase_for(str(itemfile), s[2]) if ii >= 0 else -1
            b = int(round(100 * (lum[i] - lo) / max(1, hi - lo))) if i < len(lum) else 0
            f.write('G\t%d\t%d\t%d\t%.1f\t%d\t%d\t%d\n' % (ii, int(s[2]), int(s[3]), float(s[5]), int(s[6]), b, pi))
    print(uid, len(items), 'items', len(phrases), 'phrases', len(sp), 'samples', len(remix), 'remix items')

#!/usr/bin/env python3
"""SAMPLELIB: the streamed libraries' files (data/libs/<uid>.txt with a K line) and their lines in collections.txt.

World libraries: from Old Folk Air's published track list (github.com/TheHowardSmith/Old-Folk, release "tracklist",
index.json + shards; the list is CC0). Only recordings that are clearly free to sample are kept:
  - from archives that mark each recording free: Instituto Moreira Salles (public domain in Brazil, by its own
    per-recording public-domain year), the Library of Congress (per-item "no known restrictions"), the Finnish
    Literature Society and the National Library of Finland (free use), the Digital South Asia Library (1913-29), or
  - dated 1925 or earlier (US public domain for sound recordings in 2026).
The "review" shards (doubtful rights) are never used. Recordings longer than 15 minutes are left out.

Other streamed libraries read their recording list on the Force (src/sl_scan.c): the Library of Congress National
Jukebox data package (1900-1922, public domain since 2022), the University of Iowa Musical Instrument Samples (free
to use without restrictions), NASA's historical sounds (not copyrighted).

    python3 tools/make_world.py <folder with index.json and the shards> plugin/data/libs
"""
import json
import os
import sys
import urllib.parse

SAFE_SOURCES = {
    "Instituto Moreira Salles", "Library of Congress", "Finnish Literature Society", "National Library of Finland",
    "Digital South Asia Library (University of Chicago)",
}
US_PD_YEAR = 1925
MAX_SECONDS = 900

WORLD = [  # uid, title, Old Folk map regions
    ("world-latin-america", "World: Latin America & Caribbean", ["latin_america", "caribbean"]),
    ("world-north-america", "World: North American Folk", ["north_america"]),
    ("world-nordic", "World: Nordic", ["nordic"]),
    ("world-eastern-europe", "World: Central & Eastern Europe", ["eastern_europe"]),
    ("world-europe", "World: British Isles, Western & Southern Europe", ["british_isles", "western_europe", "southern_europe"]),
    ("world-pacific", "World: Hawaii & Pacific", ["pacific"]),
    ("world-asia-africa", "World: Middle East, Asia & Africa", ["middle_east", "south_asia", "east_asia", "central_asia", "southeast_asia", "africa"]),
]

IOWA_WINDS = ("MISflute.html MISaltoflute.html MISbassflute.html MISoboe.html MISEbclarinet.html MISBbclarinet.html "
              "MISbassclarinet.html MISbassoon.html MISsopranosaxophone.html MISaltosaxophone.html MISFrenchhorn.html "
              "MISBbtrumpet.html MIStenortrombone.html MISbasstrombone.html MIStuba.html")
IOWA_STRINGS = ("MISviolin.html MISviola.html MIScello.html MISdoublebass.html MISviolin2012.html MISviola2012.html "
                "MIScello2012.html MISdoublebass2012.html MISguitar.html")
IOWA_PERC = ("Mismarimba.html MISxylophone.html Misvibraphone.html MISbells.html MIScrotales.html MIScymbals.html "
             "MISgongtamtams.html MIShandpercussion.html MIStambourines.html MISpiano.html MISballoonpop.html "
             "MISfoundobjects1.html MISfoundobjects2.html")

FETCHED = [  # uid, title, catalog, argument
    ("jukebox-pd-ethnic", "National Jukebox 1900-1922: Ethnic Music", "jukebox", "Ethnic music"),
    ("jukebox-pd-instrumental", "National Jukebox 1900-1922: Instrumental", "jukebox", "Instrumental"),
    ("iowa-winds-brass", "Iowa Instruments: Woodwinds & Brass", "iowa", IOWA_WINDS),
    ("iowa-strings", "Iowa Instruments: Strings & Guitar", "iowa", IOWA_STRINGS),
    ("iowa-percussion-piano", "Iowa Instruments: Percussion & Piano", "iowa", IOWA_PERC),
    ("nasa-sounds", "NASA: Space Sounds", "nasa", "https://www.nasa.gov/historical-sounds/"),
]


def clean(v):
    return " ".join(str(v or "").replace("\t", " ").split())


def audio_url(t, base):
    if t.get("u"):
        u = t["u"]
    else:
        u = base.replace("{i}", urllib.parse.quote(t["i"], safe="")).replace("{f}", urllib.parse.quote(t["f"], safe="/"))
    return u.replace("#", "%23")


def main():
    src, out = sys.argv[1], sys.argv[2]
    idx = json.load(open(os.path.join(src, "index.json")))
    base = idx["url"]
    genres = {g["k"]: g["name"] for g in idx["genres"]}
    rmap = {}
    for m in idx["regions"]:
        for r in m["r"]:
            rmap[r] = m["k"]
    tracks = []
    for sh in idx["shards"] + idx["ext"]:   # never idx["review"]
        tracks += json.load(open(os.path.join(src, sh["f"])))["t"]
    keep = []
    for t in tracks:
        if not (t.get("s") in SAFE_SOURCES or (t.get("y") and t["y"] <= US_PD_YEAR)):
            continue
        if t.get("d") and t["d"] > MAX_SECONDS:
            continue
        keep.append(t)
    lines = [l for l in open(os.path.join(out, "collections.txt")).read().splitlines()
             if l and not l.split("\t")[0].startswith(("world-", "jukebox-pd-", "iowa-", "nasa-"))]
    for uid, title, regions in WORLD:
        sel = [t for t in keep if rmap.get(t["r"]) in regions]
        subj = []
        rec = []
        for t in sel:
            src_name = t.get("s") or "Internet Archive"
            subs = []
            for name in (genres.get(t["g"], t["g"]), src_name):
                if name not in subj:
                    subj.append(name)
                subs.append(str(subj.index(name)))
            page = t.get("w") or ("https://archive.org/details/" + t["i"])
            rec.append("I\t%s\t%s\t%s\t%s\t%s\t%s" % (clean(t["t"]) or "Untitled", t.get("y") or "", clean(t.get("a")),
                                                     ",".join(subs), page, audio_url(t, base)))
        with open(os.path.join(out, uid + ".txt"), "w") as f:
            f.write("T\t%s\nK\tnet\n" % title)
            for s in subj:
                f.write("S\t%s\n" % s)
            f.write("\n".join(rec) + "\n")
        lines.append("%s\t%s" % (uid, title))
        print("%-22s %5d recordings, %d subjects" % (uid, len(rec), len(subj)))
    for uid, title, cat, arg in FETCHED:
        with open(os.path.join(out, uid + ".txt"), "w") as f:
            f.write("T\t%s\nK\tnet\nQ\t%s\t%s\n" % (title, cat, arg))
        lines.append("%s\t%s" % (uid, title))
        print("%-22s list read on the Force (%s)" % (uid, cat))
    open(os.path.join(out, "collections.txt"), "w").write("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()

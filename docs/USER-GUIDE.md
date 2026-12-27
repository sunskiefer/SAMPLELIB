# SAMPLELIB user guide (0.2.6, Gen2 0.2.7)

SAMPLELIB puts Citizen DJ (citizen-dj.labs.loc.gov, the Library of Congress's free sample site) and 13 more free
libraries on the Akai Force and the MPC OS standalones as a plugin with its own screen: browse the sample pool, hear clips in context, and play four
samples from REMIX's sequencer, or one of them chromatically from the Force's pads. The sound goes out as a normal Force track, so you can sample it, mix it and put effects on it.

> **Tested on the Akai Force (MPC OS 3.9.1), 2026-12-13 (0.2.5; 0.2.6 is the same plugin, packed again).** The Gen2 build (0.2.7) and the MPC OS 3.10.1+ build are not yet tested on a device.
> The device needs **Wi-Fi**: the sounds stream from the archives each time (into memory only, nothing is saved, there is no
> download).

## Install

| Zip | For |
|---|---|
| `SAMPLELIB-0.2.6-mpc-armv7.zip` | The Force and the Gen1 MPCs on MPC OS 3.9.1 |
| `SAMPLELIB-0.2.7-mpc-aarch64.zip` | The Gen2 MPCs (MPC Live III, XL, One G2, Key 37 G2) |
| `SAMPLELIB-0.2.6-mpc-sdk.zip` | MPC OS 3.10.1 and later on the Force and the Gen1 MPCs. On a Gen2 MPC use the 0.2.7 aarch64 zip: copy the folder inside its `portable` folder into `VST2 Plugins` |

**armv7 or aarch64 zip:**

1. Unzip it on your computer.
2. Copy the unzipped folder to the device (for example with `scp -r` to `/tmp`).
3. On the device, as root, in that folder: `sh install.sh`. MPC stops and starts again. On an MPC Live III use
   `sh install.sh -t /nvme/Synths`.

To remove it: `sh uninstall.sh` in the same folder. `INSTALL.md` in the zip has the manual way as well.

**sdk zip (MPC OS 3.10.1 and later):** unzip it and copy the folder `L'Cronx - VST - SAMPLELIB` into the `VST2 Plugins`
folder of a drive the MPC uses, then rescan plugins or restart MPC.

## First start

Load SAMPLELIB on a track like any other plugin and open its plugin page. SAMPLELIB covers the **whole Force screen**
(MPC's own top and bottom bars included) while its page is up. Change Force pages with the Force's own buttons as usual:
SAMPLELIB's screen goes away and comes back with its page. On a Gen2 MPC, MPC's own bars stay on screen and SAMPLELIB fills
the plugin page between them.

The first library (Inventing Entertainment) is open. Tap a clip in the pool: it plays in context after a moment (the sound is
fetched from the site).

## SAMPLES page

| Tile | What it does |
|---|---|
| LIBRARY | Opens the list of the 30 libraries. Tap one and OPEN (or tap it twice). |
| FILTERS | Opens SUBJECT, MUSICAL NOTE, MINIMUM PITCH, MAXIMUM PITCH, CLEAR FILTERS. Clips that don't match go dark in the pool. The tile says FILTERS ON while any filter is set. |
| REMIX | Opens the REMIX page with the selected clip's item, at the sample nearest that clip (the site's "Remix this"). |
| Sample pool | The 64 x 64 clips of the library; brighter tiles are louder. **Hold** a clip: it plays in context (its phrase, from where the clip sits) for as long as your finger stays on it, and stops when you lift it. **Drag** to move around (the sound stops). |
| Pool heading | How many clips the pool has, how many match the filters, and for a streamed library what it is doing (READING THE LIST, CUTTING 12/216 and the recording's title, POOL FULL). |
| NOW PLAYING | The item of the clip playing, its place in the pool, and LOADING SOUND / NO INTERNET? when the site is slow or out of reach. |
| TO SAMPLE 1-4 | Puts the clip you are holding (or the one the wheel rests on) into that sample row only, and gives that sample to the pads. Each tile shows the clip's place in the pool. REMIX then opens with your four clips. |

### The libraries

| Libraries | Where the sound comes from |
|---|---|
| Citizen DJ (17) | citizen-dj.labs.loc.gov (Library of Congress). The pool is complete at once. |
| World: Latin America & Caribbean, North American Folk, Nordic, Central & Eastern Europe, British Isles / Western & Southern Europe, Hawaii & Pacific, Middle East / Asia & Africa | Old Folk Air's vetted list of folk and field recordings, kept only where the recording is clearly free to sample: Brazil's Instituto Moreira Salles (public domain in Brazil), the Library of Congress, the Finnish Literature Society and National Library of Finland, the Digital South Asia Library, or recordings from 1925 or earlier (Internet Archive). |
| National Jukebox 1900-1922: Ethnic Music, Instrumental | The Library of Congress's public-domain Jukebox data package. |
| Iowa Instruments: Woodwinds & Brass, Strings & Guitar, Percussion & Piano | The University of Iowa Musical Instrument Samples (scales played note by note). |
| NASA: Space Sounds | NASA's historical sounds page. |

The non-Citizen libraries are **streamed**: SAMPLELIB reads their recording list, then fetches one recording at a time,
cuts it into clips (where each sound starts, how long it lasts, its pitch and loudness) and adds them to the pool and to
the remix items. The pool fills while you browse; the subject filter lists each library's genres and archives. Nothing is
saved: a clip you play streams its stretch of the recording again.

## REMIX page

| Tile | What it does |
|---|---|
| < SAMPLES | Back to the pool. |
| ITEM | Opens the list of the library's items ("Choose an item to sample"). |
| PATTERNS | Factory patterns and your own: tap a row, then LOAD; SAVE NEW saves what you have now; DELETE removes one of yours. |
| ITEM DETAILS | Collection, title, contributors, date. |
| PLAY / STOP | The Force's Play starts the sequencer from step 1, in time with the song, and its Stop stops it (the tile then says FORCE). While the Force is stopped, PLAY / STOP runs the sequencer on its own at the Force's tempo. |
| BPM | The Force's tempo. |
| SHUFFLE ITEM | A random item and place. |
| PREV / NEXT PATTERN | The next or previous entry of the PATTERNS list, loaded whole (library, rhythm, samples, settings). The wheel does the same on this page. |
| Each sample row | Tap the **name** to give that sample to the pads; ▶ plays it (and gives it to the pads), the sliders button opens TRACK SETTINGS, SOLO, MUTE, and the 16 steps (tap to switch a step on or off). |

### TRACK SETTINGS

**CLIP page:** VOLUME (-16 to +10 dB), CLIP START and CLIP DUR (seconds inside the phrase), with the site's waveform
picture of the phrase and the clip lit (Citizen DJ libraries only). **ENVELOPE page:** ATTACK, DECAY, SUSTAIN and RELEASE,
with the envelope's shape. The clip is the note: attack, decay and sustain happen inside it, then the release plays on
past it into the rest of the recording, so a long release lets a sample ring. **PICK CLIP** opens the pool: every clip you
tap goes into this row (from any item); DONE goes back to REMIX.

Drag a slider, or tap a row and use the data wheel, or Q-Links 1 to 7.

Every setting is also a plain parameter for MPC's automation: VOL 1-4, START 1-4, DUR 1-4 (START and DUR in % of the
phrase), ATTACK 1-4, DECAY 1-4, SUSTAIN 1-4, RELEASE 1-4. Changes made on SAMPLELIB's screen are reported to MPC, so
recording automation catches them.

### The pads

On the REMIX page the selected sample (its name is lit, "SAMPLE n  PADS") plays chromatically across all 64 pads: the
middle pad (note 68) plays it at its own pitch, each pad above is a semitone higher, each pad below a semitone lower. Up
to 8 notes sound at once; a held pad holds the sound, letting go starts its release. How hard you hit sets the level.
On the SAMPLES page any pad plays the selected clip at its own pitch while you hold it, and stops when you let go. The bottom line of the REMIX page shows the last note in and how many semitones
it is from the middle, or says when a pad sends a note outside 36-99.

## The data wheel

Tap REMIX's **BPM display** or SAMPLES' **SAMPLE POOL heading** once: that gives the Force's data wheel to SAMPLELIB. Then
the wheel moves through the clips (SAMPLES: when the wheel rests, just that clip plays), the patterns (REMIX), the rows of any open
list, the selected filter row, or the selected TRACK SETTINGS slider.

## Q-Links

Their names and values show on MPC's Q-Link screens and change with SAMPLELIB's page.

| Page | Q-Links |
|---|---|
| SAMPLES | 1 LIBRARY, 2 POOL ROW, 3 POOL COL, 4 SUBJECT, 5 NOTE, 6 MIN PITCH, 7 MAX PITCH |
| REMIX | 1-4 VOLUME 1-4, 5-8 START 1-4, 9-12 DUR 1-4, 13 ITEM, 14 PATTERN (the PATTERNS list) |
| TRACK SETTINGS open | 1 VOLUME, 2 CLIP START, 3 CLIP DUR, 4 ATTACK, 5 DECAY, 6 SUSTAIN, 7 RELEASE of that sample |

## Moving tiles

Every tile's place is in `data/layout.txt` in SAMPLELIB's plugin folder. To use your own places, put a `layout.txt` into
`data/user/` (kept when SAMPLELIB is updated). `tools/layout-editor.html` (open it in any browser) shows the tiles on a
1280 x 800 screen: drag them, resize them by their gold corner, then SAVE layout.txt. Close and open SAMPLELIB again to see
the new places. On a Gen2 MPC the file is `layout-gen2.txt` (your own copy also goes in `data/user/`): keep every tile between
y 86 and y 714.

## Your files

`data/user/patterns/` holds the patterns you save (one `.slp` file each, no limit). `data/samplelib.log` records what
SAMPLELIB does, fresh at each start.

## Messages

| Message | Meaning |
|---|---|
| LOADING SOUND | The clip's phrase is coming from the site. |
| NO INTERNET? | The site could not be reached (Wi-Fi off, no connection). |
| SOUND NOT ON THE SITE | The site answered but doesn't have that file. |
| NO NETWORK LIBRARY | MPC OS's libcurl could not be loaded. |
| COULD NOT READ THE RECORDING LIST: NO INTERNET? | A streamed library's list (Jukebox, Iowa, NASA) could not be read. Open the library again once online. |
| SAMPLELIB IS OPEN ON ANOTHER TRACK | Only one SAMPLELIB at a time has the screen and the sound. |

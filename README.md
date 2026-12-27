# SAMPLELIB

**A massive library with samples of all sorts for your MPC. Play them chromatically, or with a simple sequencer, to make some chops!**

SAMPLELIB is a plugin for the Akai Force and the MPC OS standalones (Gen1 and Gen2, MPC OS 3.9.1 and later). It has 30 free sample libraries:
early records, folk and field recordings from around the world, interviews, films, vaudeville, orchestral instruments and
NASA mission audio. You browse them as a pool of clips on the Force's touch screen and hear any clip in context with one
touch. You can send any clip to one of four sample tracks, sequence them on 16 steps, or play the selected sample
chromatically across all 64 pads. The sound comes out as a normal Force track, so you can resample it, chop it, mix it and
put effects on it.

It is built on the ideas of [Citizen DJ](https://citizen-dj.labs.loc.gov/) by Brian Foo and LC Labs at the Library of
Congress, with its own screen made for the Force.

> **Current versions: 0.2.6 for the Force and the Gen1 MPCs, 0.2.7 for the Gen2 MPCs.** Tested on the Akai Force (MPC OS 3.9.1), 2026-12-13 (0.2.5; 0.2.6 is the same plugin, packed again). 0.2.7 has a screen made for Gen2 and is not yet tested on a device. The Force needs **Wi-Fi**: the sounds stream
> from the archives that hold them, into memory only. Nothing is downloaded or saved on the Force.

**On a Gen2 MPC (0.2.7)**, MPC's own bars stay on screen and SAMPLELIB fills the plugin page between them:

![SAMPLES page on a Gen2 MPC](docs/img/samples-gen2.png)

![REMIX page on a Gen2 MPC](docs/img/remix-gen2.png)

![SAMPLES page: the sample pool and the TO SAMPLE tiles](docs/img/samples.png)

![REMIX page: four sample tracks, 16 steps each, the pads on sample 2](docs/img/remix.png)

---

## The libraries

Every library is free to sample. SAMPLELIB only uses sources that need no account and mark their recordings as free to use,
public domain, or old enough to be public domain (recorded in 1925 or earlier).

### 1. Citizen DJ libraries (17), from the Library of Congress, USA

These come straight from Citizen DJ's sample sets. Each pool has about 4,100 clips, ready as soon as you open the library.
The sound streams from the Library of Congress in Washington, D.C.

| Library | What you'll find |
|---|---|
| **Inventing Entertainment** | Early Edison films and disc recordings: band music, accordion and banjo music, ballads, choirs, comic stories, early film soundtracks. 78 recordings. |
| **Variety Stage Sound Recordings and Motion Pictures** | Vaudeville: comedy sketches, humorous monologues and songs, ragtime, laughter, bird songs, sounds of trains, from films copyrighted between 1897 and 1920. |
| **The Joe Smith Collection** | Unedited interviews with more than 200 musicians and music industry people. Voices, talking, laughter. 191 interviews. |
| **Free Music Archive** | Rights-free music the Library archived from the Free Music Archive: hip-hop beats, ambient, electronic, chiptune, jazz, folk, rock, noise, lo-fi, experimental, soundtrack and more. 132 tracks. |
| **MusicBox Project** | Oral histories, performances and concerts by women musicians, recorded by Dyann and Rick Arthur from 2009 onwards. 89 recordings. |
| **Tony Schwartz Collection** | Radio, conversations, children, street and found sounds, sound effects and montages by the New York sound documentarian Tony Schwartz. |
| **American English Dialect Recordings** | Speech from all over North America: interviews, stories and conversations in many regional accents and dialects. |
| **The National Screening Room** | US government films: newsreels, documentaries, educational and animated films, with narration, music and sound effects. |
| **The National Jukebox: Blues** | Early blues and blues-like recordings on 78s (Victor and others). |
| **The National Jukebox: Jazz** | Jazz and its roots: ragtime, dance bands, early jazz. |
| **The National Jukebox: Folk Music** | American folk music, traditional and country songs, yodelling. |
| **The National Jukebox: Opera** | Opera arias, operettas and oratorios, sung in Italian, Czech, Polish, Norwegian and more. |
| **The National Jukebox: Musical Theater** | Songs from early stage shows, including whistling and Jewish theatre songs. |
| **The National Jukebox: Classical Music** | Orchestral, chamber and solo classical performances, with German, Polish and Swedish recordings. |
| **The National Jukebox: Popular Music** | The hits of their day, with Spanish and Mexican recordings among them. |
| **The National Jukebox: Humorous Songs** | Comic songs, comedies and "descriptive specialties" (little sound plays). |
| **The National Jukebox: Spoken Word** | Speeches, recitations, monologues and dialogues. |

### 2. World libraries (7): folk and traditional music from around the world

These come from the CC0 track list of [Old Folk Air](https://github.com/TheHowardSmith/Old-Folk). SAMPLELIB keeps only
recordings that are clearly free to sample: those from archives that mark each recording as free or public domain, and
those recorded in 1925 or earlier. Recordings with any doubt about their rights are left out.

The recordings stream from the archive that holds them. On the Force, SAMPLELIB cuts each recording into clips while you
browse (where each sound starts, how long it lasts, its pitch), so the pool fills up as you go.

| Library | Recordings | Years | What you'll find | Where the music comes from |
|---|---|---|---|---|
| **World: Latin America & Caribbean** | 4,577 | 1900-1955 | Brazilian choro, sambas, waltzes and polkas, band music, tangos, traditional songs, field recordings and work songs, calypso. | Mostly Brazil: **Instituto Moreira Salles** (Rio de Janeiro / São Paulo) and its Discografia Brasileira of 78 rpm records, public domain in Brazil. Also the **Library of Congress** (USA) field recordings and 78s on the **Internet Archive**. |
| **World: North American Folk** | 1,841 | 1901-1940 | Field recordings and work songs, old-time and hillbilly music, country blues, gospel and spirituals, carols. | Mostly the **Library of Congress** (USA) field recordings, plus early 78s on the **Internet Archive** (USA and Canada). |
| **World: Nordic** | 1,417 | 1901-1960 | Finnish, Karelian and Ingrian runo songs and laments, kantele and shepherd's instruments, children's ring songs, Norwegian 78s, dance tunes, carols. | Finland: the **Finnish Literature Society** (Helsinki) folk music archive and the **National Library of Finland**, both free to use. A few 78s on the **Internet Archive**. |
| **World: Central & Eastern Europe** | 1,090 | 1901-1955 | Traditional songs and ballads, klezmer and Jewish music, polkas and dance tunes: Hungarian, Russian balalaika, Polish, Slovak, Lithuanian and more. | 78 rpm records on the **Internet Archive** (from its Great 78 Project), and the **Library of Congress**. |
| **World: British Isles, Western & Southern Europe** | 647 | 1900-1940 | Irish and Scottish songs, airs and pipe tunes, English ballads and dance tunes, Italian song (Caruso), French and Austrian songs, carols. | 78 rpm records on the **Internet Archive** and the **Library of Congress**. |
| **World: Hawaii & Pacific** | 441 | 1904-1925 | Hawaiian songs, Hawaiian guitar duets (Ferera & Franchini) and orchestras, marches, rags and dance tunes. | 78 rpm records on the **Internet Archive**. |
| **World: Middle East, Asia & Africa** | 216 | 1901-1940 | Egyptian Arabic song, Jewish cantorial and klezmer music, Armenian, Chinese and South Asian 78s. | 78s on the **Internet Archive**, the **Digital South Asia Library** at the University of Chicago (South Asian records from 1913-1929), and the **Library of Congress**. |

### 3. National Jukebox 1900-1922 (2), from the Library of Congress, USA

Recordings from the Library of Congress's National Jukebox made before 1923, which entered the public domain in 2022.
SAMPLELIB reads the Library's public data package on the Force and cuts each recording into clips.

| Library | What you'll find |
|---|---|
| **National Jukebox 1900-1922: Ethnic Music** | The Jukebox's "Ethnic music" recordings: songs and dances recorded in the USA for immigrant communities, in many languages. |
| **National Jukebox 1900-1922: Instrumental** | The Jukebox's instrumental recordings: bands, orchestras and solo instruments, marches and dance music. |

### 4. Iowa Instruments (3), from the University of Iowa, USA

The [University of Iowa Musical Instrument Samples](https://theremin.music.uiowa.edu/MIS.html) (Electronic Music Studios, Iowa City).
Real orchestral instruments recorded note by note, most of them in an anechoic chamber, by Lawrence Fritts and the studio staff. The University says they may be used for any project without restrictions. These are clean single
notes, so they are ideal for the chromatic pads.

| Library | What you'll find |
|---|---|
| **Iowa Instruments: Woodwinds & Brass** | Flute, alto and bass flute, oboe, clarinets, bassoon, saxophones, French horn, trumpet, trombones, tuba. |
| **Iowa Instruments: Strings & Guitar** | Violin, viola, cello, double bass (two recording sets), guitar. |
| **Iowa Instruments: Percussion & Piano** | Marimba, xylophone, vibraphone, bells, crotales, cymbals, gongs and tam-tams, hand percussion, tambourines, piano, balloon pops and found objects. |

### 5. NASA: Space Sounds (1), USA

NASA's [historical sounds](https://www.nasa.gov/historical-sounds/): audio from US spaceflight missions and famous moments of
the space programme. NASA audio is not copyrighted (it may not be used to suggest that NASA endorses anything).

---

## Features

- **SAMPLES page:** library picker, FILTERS (subject, musical note, pitch range), and the 64 × 64 sample pool. Hold a
  clip to hear it in context; it stops when you lift your finger. Drag to move around. The data wheel steps through the clips.
- **TO SAMPLE 1-4:** send the clip you are holding to one of the four sample tracks.
- **REMIX page:** four sample tracks with 16 steps each, SOLO and MUTE, item picker, PATTERNS, ITEM DETAILS, SHUFFLE
  ITEM, PREV / NEXT PATTERN. The sequencer starts and stops with the Force's Play and Stop, and follows its tempo.
- **Chromatic pads:** on REMIX, the selected sample plays across all 64 pads, with the middle pad at its own pitch. Up to
  8 notes at once, velocity sensitive, and a held pad holds the sound.
- **TRACK SETTINGS:** volume, clip start, clip length, and an ADSR envelope whose release can play on past the clip.
  PICK CLIP chooses any clip from the pool.
- **Patterns:** 240 factory patterns (8 for every library), and your own patterns with no limit. Patterns remember each
  track's clip, steps, levels and envelope.
- **Automation:** volume, start, length, attack, decay, sustain and release of each track are plain parameters MPC can
  record and play back.
- **Q-Links** change with the page, and their names and values show on MPC's Q-Link screens.
- **Your own layout:** every tile can be moved with the included layout editor.
- **Large, readable text** all over the screen.

---

## Install

### What you need

- An **Akai Force** or another MPC OS standalone, with **root shell access (SSH)**. Stock MPC OS doesn't offer this, so your unit
  has to be modded.
- **Wi-Fi** on the device, because the sounds stream from the internet.

Installing plugins this way is unofficial. Back up first and use it at your own risk.

### Which zip

| Zip | For |
|---|---|
| `SAMPLELIB-0.2.6-mpc-armv7.zip` | The Force and the Gen1 MPCs (MPC Live / Live II, One, X, Key 61) on **MPC OS 3.9.1** |
| `SAMPLELIB-0.2.7-mpc-aarch64.zip` | The Gen2 MPCs (**MPC Live III**, XL, One G2, Key 37 G2) |
| `SAMPLELIB-0.2.6-mpc-sdk.zip` | **MPC OS 3.10.1 and later** on the Force and the Gen1 MPCs. On a Gen2 MPC use the 0.2.7 aarch64 zip: copy the folder inside its `portable` folder into `VST2 Plugins` |

### Install with the armv7 or aarch64 zip

1. Download the zip for your device from the [Releases](../../releases) page and unzip it on your computer.
2. Copy the unzipped folder (`SAMPLELIB-0.2.6`, or `SAMPLELIB-0.2.7` for Gen2) to the device, for example:
   ```sh
   scp -r SAMPLELIB-0.2.6 root@<device-ip>:/tmp/
   ```
3. **Save your project.** The installer stops MPC and starts it again.
4. Run the installer on the device:
   ```sh
   ssh root@<device-ip> sh /tmp/SAMPLELIB-0.2.6/install.sh
   ```
   On the Force it installs into `/sdcard/Synths`. On an MPC Live III add `-t /nvme/Synths` (the internal drive that can run
   plugins there). It backs up `MPC.settings`, adds SAMPLELIB to MPC's plugin list and restarts MPC. `-y` skips the question.
   The installer refuses a zip made for the other generation.
5. Add **SAMPLELIB** to a track from the plugin browser (Instrument plugins) and open the plugin page.

### Install with the sdk zip (MPC OS 3.10.1 and later)

Unzip it and copy the folder `L'Cronx - VST - SAMPLELIB` into the `VST2 Plugins` folder of a drive the MPC uses, then rescan
plugins in MPC or restart it. The folder holds both builds (`samplelib-arm32.so`, `samplelib-arm64.so`) and its `plugin.json`
tells MPC which one to load.

**Updating:** install the new version the same way. Your own patterns and layout (in `data/user/`) are kept.

**Removing:** `ssh root@<device-ip> sh /tmp/SAMPLELIB-0.2.6/uninstall.sh` (or delete the folder for the sdk install). Your
`data/user/` folder is kept by the uninstaller.

---

## How to use it

### Find a sound (SAMPLES page)

1. Tap **LIBRARY**, choose one of the 30 libraries, and tap **OPEN**.
2. The pool shows the library's clips; brighter tiles are louder. **Hold a clip** to hear it in its recording. Lift your
   finger and it stops. **Drag** to move around the pool.
3. Tap **FILTERS** to narrow it down by subject (genre or archive), musical note or pitch range. Clips that don't match go
   dark, and the heading shows how many match.
4. For streamed libraries (World, Jukebox 1900-1922, Iowa, NASA), the heading shows what SAMPLELIB is doing (reading
   the list, cutting recording 12 of 216...). The pool fills while you browse.
5. Any pad plays the selected clip at its normal pitch while you hold it.

### Build your four samples

1. Hold a clip in the pool (or rest the data wheel on it).
2. Tap **TO SAMPLE 1**, **2**, **3** or **4**. The clip goes into that track only, the tile shows its place in the pool
   (for example `ROW 15  05`), and the pads switch to that sample.
3. Do the same for the other tracks, then tap **REMIX**: the REMIX page opens with your four clips.
4. If you haven't picked any clips, **REMIX** opens the selected clip's recording with four of its samples in the tracks
   (Citizen DJ's "Remix this").

### Make a beat (REMIX page)

1. Press **Play** on the Force: the sequencer starts from step 1 in time with your song, and stops with Stop. With the Force
   stopped, the **PLAY** tile runs it on its own at the Force's tempo.
2. Tap steps on each track to switch them on or off. Use **SOLO** and **MUTE** per track.
3. Tap a track's **sliders button** for TRACK SETTINGS: VOLUME, CLIP START and CLIP DUR on the CLIP page, ATTACK, DECAY,
   SUSTAIN and RELEASE on the ENVELOPE page. A long release lets the sample ring past the clip. **PICK CLIP** lets you
   choose any clip from the pool for that track.
4. **PREV / NEXT PATTERN** (or the data wheel) go through the 240 factory patterns and your own. Each one loads
   completely: library, beat, samples and settings.
5. **PATTERNS → SAVE NEW** keeps what you made. There is no limit on saved patterns.
6. **SHUFFLE ITEM** jumps to a random recording for a surprise.

### Play it on the pads

On the REMIX page, tap a track's **name** to give its sample to the pads. The sample plays chromatically across all 64
pads: the middle pad (note 68) is its own pitch, pads above go up in semitones and pads below go down. Hold a pad to hold
the note, and let go to start the release. Record it into a Force track like any instrument.

### Record it

SAMPLELIB is an instrument track, so record its output with the Force's sampler or resample the track to chop it further.
Automate the track settings with MPC's automation; the screen's knob moves are recorded too.

### Q-Links and the data wheel

The Q-Links follow the page: library, pool position and filters on SAMPLES; volume, start and length of the 4 tracks,
item and pattern on REMIX; the 7 track settings when TRACK SETTINGS is open. Tap the BPM display or the pool heading once
to give the data wheel to SAMPLELIB; it then moves through clips, patterns, lists and sliders.

The full details are in the **[user guide](docs/USER-GUIDE.md)**.

---

## Building from source

The source is in this repository: `plugin/src` (the plugin), `plugin/data` (library lists, factory patterns, layout, font),
`plugin/tools` (layout editor, skin tools), `tools/` (scripts that build the library lists and factory patterns) and
`third_party/` (packaging tools). ARM only, built with Zig against the
[mpc-vst-plugins](https://github.com/sunskiefer/mpc-vst-plugins) wrapper at commit `3845bea`:

```sh
pip install ziglang
MPC_VST=/path/to/mpc-vst-plugins plugin/build.sh                 # Force / Gen1 (armv7)
ARCH=aarch64 MPC_VST=/path/to/mpc-vst-plugins plugin/build.sh    # Gen2 (aarch64)
./release.sh 0.2.6                                               # SAMPLELIB-0.2.6-mpc-armv7.zip
ARCH=aarch64 ./release.sh 0.2.7                                  # SAMPLELIB-0.2.7-mpc-aarch64.zip
./release.sh 0.2.6 sdk                                           # SAMPLELIB-0.2.6-mpc-sdk.zip
```

## Licence and credits

SAMPLELIB's own code: **PolyForm Noncommercial 1.0.0** (L'Cronx). Bundled third-party parts keep their own licences:
Citizen DJ's data (The Unlicense), Old Folk Air's track list (CC0), minimp3 (CC0), stb (MIT / public domain),
Titillium Web (OFL), curl headers (curl licence). See [THIRD-PARTY.txt](THIRD-PARTY.txt).

The recordings belong to the archives above and are used under their own terms: the Library of Congress, Instituto
Moreira Salles, the Finnish Literature Society, the National Library of Finland, the Digital South Asia Library
(University of Chicago), the Internet Archive, the University of Iowa Electronic Music Studios and NASA. Citizen DJ is by
Brian Foo and LC Labs, Library of Congress.

Made by **L'Cronx**, Croydon, UK. Support: [ko-fi.com/lcronx](https://ko-fi.com/lcronx)

# SAMPLELIB changelog

## 0.2.7 (2026-12-27), Gen2 MPCs only

For the Gen2 MPCs (aarch64: MPC Live III, XL, One G2, Key 37 G2). Checked in a simulated Gen2 screen; not yet run on a device.
The Force and the Gen1 MPCs stay on 0.2.6, which is unchanged.

- Screen: every page and pop-up now fits MPC's plugin page. On Gen2 MPC keeps its own top and bottom bars on screen, and
  0.2.6's top and bottom tiles were hidden under them. The text sizes are the same. The tiles' places are in
  `data/layout-gen2.txt` (yours in `data/user/layout-gen2.txt`).
- The page is painted into MPC's picture from the start (0.2.6 changed over after about 10 seconds).
- Only the parts that changed are painted. 0.2.6 painted the whole screen again at every step and every MPC screen update.
- MPC's pictures are let go right after each paint. 0.2.6 kept up to four of them open.
- Safer hook into MPC's display calls: it no longer touches the memory page after the one it needs.
- If MPC's picture can't be painted at all, SAMPLELIB goes back to the spare display layer, inside the plugin page.
- Touches on MPC's own bars are no longer taken as touches on SAMPLELIB.

## 0.2.6 (2026-12-15)

The same plugin as 0.2.5 (tested on the Akai Force, MPC OS 3.9.1), packed again for the catalog:

- The armv7 and aarch64 zips now carry Akai's plugin.json too, so MPC OS 3.10.1 and later lists the plugin from either zip.
- Packed with open-mpc/mpc-vst-plugins' current release tools (third_party/mpc-release-tools), with one fix so the L'Cronx
  apostrophe stays plain in the plugin path (see VENDORED.txt there).
- The source code is now public in this repository (PolyForm Noncommercial 1.0.0).

## 0.2.5 (2026-12-13)

Tested on the Akai Force (MPC OS 3.9.1), 2026-12-13. The aarch64 and sdk builds are not yet tested on a device. The same plugin as 0.2.4, packed again for the catalog:

- The zips name the source repository (sunskiefer/SAMPLELIB), which the catalog needs.
- A log file left over from a test run is no longer in the zips.
- Builds: armv7 (Force and Gen1 MPCs, MPC OS 3.9.1), aarch64 (Gen2: MPC Live III, XL, One G2, Key 37 G2) and sdk (MPC OS 3.10.1
  and later, one folder with both).

## 0.2.4 (2026-12-13)

Not yet run on a Force.

- SAMPLELIB's screen no longer covers other plugin pages: it used the same page markers as the other L'Cronx overlay plugins,
  so an effect on SAMPLELIB's own track (on the mixer) was taken for SAMPLELIB's page. SAMPLELIB now has marker colours of its
  own, and its screen shows only on its own page.

## 0.2.3 (2026-12-13)

Not yet run on a Force.

- The REMIX tile keeps your clips: once a row holds a clip you chose (TO SAMPLE, PICK CLIP or a pattern), REMIX only opens
  the REMIX page. Before, it put four pieces of one recording into all four rows, so every sample sounded the same.
- Each TO SAMPLE tile shows the clip's place in the pool (ROW 3  07), so different clips never look alike.
- TO SAMPLE n also gives that sample to the pads.
- Safer drawing and loading where a row has no clip yet.

## 0.2.2 (2026-12-13)

Not yet run on a Force.

- SAMPLES page: four tiles, TO SAMPLE 1 to TO SAMPLE 4. Hold a clip in the pool (or rest the wheel on it), then tap a tile:
  that clip goes into that sample row only. Each tile shows what its row holds.
- PREV / NEXT PATTERN now go through the PATTERNS list (factory patterns, then yours) and load each one whole: library,
  rhythm, samples, levels and envelopes. The number and name show on screen. Q-Link 14 (PATTERN) and the data wheel on the
  REMIX page step through the same list.
- The four sample rows always get four different samples; when an item has fewer than four, the spare rows take samples
  from the next items.
- Patterns keep each row's clip by recording and time, in every library, so a saved pattern brings back the same four clips.
- 104 factory patterns for the 13 streamed libraries (240 in all). Each row names a recording; SAMPLELIB uses that
  recording's strongest clip once it has been cut.
- Switching library empties the four rows' clips (rhythm, levels and envelopes stay) instead of keeping the old library's.

## 0.2.1 (2026-12-13)

Not yet run on a Force.

- Previews only sound while held: a clip in the pool plays while your finger is on it and stops (10 ms fade) when you
  lift it or start moving the pool.
- SAMPLES page pads: any pad plays the selected clip at its own pitch while held, and stops when you let go. The REMIX
  page pads are unchanged (the selected sample, chromatically).
- The data wheel plays only the clip it rests on, not the rest of the recording.

## 0.2.0 (2026-12-13)

Not yet run on a Force.

- 13 new streamed libraries (30 in all): seven World libraries (Latin America & Caribbean, North American Folk, Nordic,
  Central & Eastern Europe, British Isles / Western & Southern Europe, Hawaii & Pacific, Middle East / Asia & Africa) from
  Old Folk Air's vetted track list, kept only where the recording is clearly free to sample; National Jukebox 1900-1922
  (Ethnic Music, Instrumental); Iowa Instruments (Woodwinds & Brass, Strings & Guitar, Percussion & Piano); NASA Space
  Sounds. Their recordings stream from the archives that hold them and are cut into clips on the Force: the pool and the
  remix items fill while you browse. Nothing is saved.
- Pads: the selected sample plays chromatically across all 64 pads, the middle pad at its own pitch, up to 8 notes at once,
  held while the pad is held. Tap a sample's name (or its play button) to choose it.
- TRACK SETTINGS: ENVELOPE page (ATTACK, DECAY, SUSTAIN, RELEASE, with its shape drawn); the release plays on past the clip.
  PICK CLIP puts any clip of the pool into that row.
- Automation: VOL, START, DUR, ATTACK, DECAY, SUSTAIN, RELEASE of each sample are plain parameters; changes made on
  SAMPLELIB's screen are reported to MPC.
- The sequencer starts with the Force's Play (from step 1, in time) and stops with its Stop.
- PREV / NEXT PATTERN move a whole set of four samples.
- Subject filter: clips that don't match drop to a faint outline; the pool heading counts the matches; the subject list
  shows how many clips each subject covers.

## 0.1.1 (2026-12-13)

- Install fix: packed with the mpc-vst-plugins release tools at 3845bea. 0.1.0's installer stopped with "settings edit
  failed (entries: 0 by file, 1 by uid)": its plugin-meta.xml wrote the folder as L&#x27;Cronx while install.sh looks for
  L'Cronx. The plugin itself is unchanged.

## 0.1.0 (2026-12-13)

First build. Not yet run on a Force.

- Citizen DJ's 17 libraries bundled (the site's own data); sounds and waveform pictures played from citizen-dj.labs.loc.gov,
  into memory only.
- SAMPLES page: library picker, FILTERS (subject, musical note, minimum and maximum pitch), REMIX, the 64 x 64 sample pool
  (tap a clip: it plays in context; drag to move; the data wheel steps through clips), NOW PLAYING display.
- REMIX page: item picker, PATTERNS, ITEM DETAILS, PLAY, BPM (the Force's tempo), SHUFFLE ITEM, PREV / NEXT PATTERN, four
  sample rows (play, track settings, SOLO, MUTE, 16 steps). No drums, no downloads.
- TRACK SETTINGS: VOLUME, CLIP START, CLIP DUR and the phrase's waveform picture with the clip lit.
- The Force's 64 pads on the REMIX page: four rows of 16, one row per sample.
- 136 factory patterns; your own patterns without a limit (kept when SAMPLELIB is updated).
- Q-Links per page, with their names and values on MPC's Q-Link screens.
- Every tile's place in data/layout.txt (yours in data/user/layout.txt), and tools/layout-editor.html to arrange them.
- Look: MORI's colours, dark, soft gold light, see-through panels; Meta4MPCXXL 0.1.2 text sizes.

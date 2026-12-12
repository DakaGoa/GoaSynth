# Changelog

All notable changes to **GoaSynth**. This file is the single source of truth
for release notes: `tools/make-changelog.py` turns it into the website's
"Release notes" section and the `notes` the plugin's update-available dialog
shows, and it prints the markdown body for a GitHub release.

    python tools/make-changelog.py              # regenerate site block + feed notes
    python tools/make-changelog.py --check      # exit 1 if any generated output is stale
    python tools/make-changelog.py --release-body 1.4.0   # markdown for the GitHub release

Format — a Keep a Changelog flavour the tool can parse:

    ## [1.4.0] - 2026-10-02        a released version (site + update feed show it)
    ## [Unreleased]                work since the last release (site + feed skip it)
    ### Added | Changed | Fixed    category subsections with "- " bullets
    A plain paragraph right after a version heading becomes the lede the site
    shows under the version's heading.

Scope — the plugin only. Everything this changelog publishes (the site's
"Release notes", the feed's notes, the GitHub release body) describes changes
to the VST itself. Website, repository and CI work never appears here: it
earns no entry and never touches the feed. The plugin's version only moves
when the VST does — a website-only update ships without a version change.

To cut a release: rename `[Unreleased]` to `[X.Y.Z] - YYYY-MM-DD`, run
`tools/make-changelog.py`, package with `tools/make-release.py`, commit,
then push and tag `vX.Y.Z` — the Release workflow builds the VST, runs the
tests and publishes the GitHub release with the notes from this file.

## [Unreleased]

## [1.7.2] - 2026-12-12

### Changed
- **The arp now plays one step earlier**, on the same beat grid as the trancegate. Songs that use the arp will sound different.
- **Delay** echoes lose more treble on each repeat, as they were meant to.

### Fixed
- **UP-DOWN** arp direction now goes up and back down.
- Large audio buffers no longer drop arp notes or gate steps.
- A custom tuning (`.scl`) is now saved with the project, and scales that do not repeat at the octave play correctly.
- Loading a preset no longer keeps drawn wave frames from the previous one.
- Fewer possible clicks while drawing a wave, moving the EQ or running the arp.
- Closing the plugin while an AI or update request is running no longer risks a crash.
- **Uninstall** asks for administrator rights when needed and removes every file. A failed update keeps the old version.

## [1.7.1] - 2026-12-12

### Changed
- **Check for updates** now reads the update feed from `https://dakagoa.com/version.json`, and the About card and links point at the new site address. Builds up to 1.7.0 keep working: they read the old address, which stays up to date.
- The release package carries `LICENSE.txt` (the AGPLv3 text) instead of a separate EULA page.

## [1.7.0] - 2026-12-11

GoaSynth is free and open source now, under the AGPLv3.

### Fixed
- **Gemini keys now work.** The cloud AI engine sent its key as `*** <key>` in the request header, so Google rejected every Gemini key; it now sends the key as-is.
- **SUB WAVE = Sine now actually oscillates.** The sine branch read the sub oscillator's phase but never advanced it, so it emitted the same value on every sample; the DC blocker then removed that constant and the patch went silent, with the SUB LEVEL knob doing nothing. All three shapes now advance the shared phase once per sub-sample. RoundTripTest measures the pitch of each shape (against an OSC A control) rather than only asserting that audio is present, so a shape that falls silent or runs at the wrong rate fails.
- OTT now uses the correct 4 ms attack / 120 ms release envelope coefficients, eliminating waveform-rate gain modulation that caused crackling distortion even below full scale. Modulated delay taps stay inside their allocated range, oversized host blocks use bounded OTT scratch chunks, and the output limiter rejects non-finite samples while maintaining its existing -0.5 dB ceiling.

### Added
- The sub oscillator has its own start-phase pair — **PHASE** (degrees) and **P.RAND** — matching the OSC A/B panels. Its phase used to be rolled on every note with no way to lock it, so a patch that wanted a repeatable sub attack had no way to ask; now P.RAND off holds the PHASE knob's value note after note. P.RAND defaults on, which is what the sub always did, so existing patches are unchanged. The PHASE knobs of all three oscillators also read in degrees now instead of falling through to the 0..1 percentage readout (90 degrees used to display as "9000 %").
- The CHORUS, PHASER, DELAY, REVERB, OTT, MOVEMENT and MACRO header lights are now clickable power switches. Off modules are bypassed and their controls are grayed out; turning them back on restores the same settings. Power states support host automation, presets, project recall and undo/redo. Delay and reverb tails (including shimmer) are cleared when bypassed.

### Changed
- **GoaSynth is free and open source (AGPLv3).** The licence gate, the trial clock, serials, machine IDs and the activation screen are gone from the plugin: every build runs fully from the first launch. **MENU > About** now shows the version and the licence line instead of a licence state and machine ID.
- **QUALITY** (bottom right) is a three-way choice now — **OFF / 2X / 4X** — instead of an on/off switch, and it ships **on at 2X**: the saturating stages (DRIVE, F-DRIVE, F-FB) and wavetable playback generate their harmonics above the output Nyquist instead of folding them back, which is what the tighter leads want. 4X doubles that headroom again. Every voice renders each sub-sample through its own filter, DC-blocker, drive-feedback and vowel state, and each of those sets runs at the output rate, so the filter stays exactly where the knobs put it and a mode change mid-note hands over without a click. Noise is drawn once per output sample instead of once per sub-sample, so the NOISE knob keeps its level and colour in every mode. Projects and presets saved before this change carry the switch's raw value, so they load at 2X when they had QUALITY on and stay OFF when they had it off: an old project neither changes sound nor suddenly costs four times the oscillator CPU.

## [1.6.0] - 2026-10-04

### Fixed
- Loud passages no longer clip: the master limiter's final stage was a hard clipper at full scale, so anything hot patches pushed past it — full OTT squeeze, runaway delay feedback, MASTER at +6 — came out with squared-off, crackling peaks. The same loudness curve now ends in a true peak rider (instant attack, 80 ms release) with a soft-clip safety, holding −0.5 dB cleanly.

### Added
- The update-available dialog also shows the new version's release date and the installer's file size.

### Changed
- The update-available dialog's download link goes straight to the new version's installer (`GoaSynth-Setup-<version>.exe`, attached to its GitHub release) instead of the product site.

## [1.5.0] - 2026-10-02

The update dialog tells you what changed: release notes now travel in the
version feed the plugin already fetches, and a **View full change log** link
opens them in the browser.

### Added
- The update dialogs carry a **View full change log** link: update-available lands on the new version's own notes, up-to-date opens the release notes.
- The update-available dialog shows **What's new** — the release notes ride along in the version feed the plugin already fetches.

## [1.4.0] - 2026-10-02

A small, sharp release: the MENU gained Change Log, Check for updates always
answers, and the About card is closable.

### Added
- **MENU** gained **Change Log** — opens the release notes on the website.

### Fixed
- **Check for updates** no longer fails silently: every outcome — feed unreachable, update available, up to date — answers with a dialog over the plugin window, so no host can bury it.
- The **About** card has a close button you can actually see (✕ on the card's own corner), and clicking the darkened backdrop dismisses it.

## [1.3.0] - 2026-10-01

### Changed
- Oversampling now folds its sub-samples back to the output rate through a windowed-sinc decimation FIR instead of a plain box average. A box filter's first null sits at the *oversampled* Nyquist and it is already back at roughly 0 dB at the baseband Nyquist, so harmonics the higher internal rate rendered correctly folded back into the audible band almost intact: on ClipTest's saw alias probe 2X and 4X measured 4-11 dB *above* OFF, and more oversampling was worse than less. With the FIR in place, 2X and 4X sit 4-42 dB *below* OFF on that same probe — pooled over C5-C8 plus a wide-open C8, 2X drops the alias energy 26.7 dB and 4X 27.1 dB under OFF's. The one case 2X does not win is C7, where OFF is already on the probe's own ~-71 dB floor and 2X lands within about 1 dB of it; 4X still takes that case over 15 dB down. The per-voice cost still scales with the factor.

- The **FILTER** panel was rearranged into a 3×2 knob grid (CUTOFF / RESO / KEY over DRIVE / F-DRIVE / F-FB) with evenly normalized gaps — bigger knobs, no cramped rows.

## [1.2.0] - 2026-09-30

This update is about housekeeping you can feel: a header MENU with an About
card and an update check.

### Added
- A **MENU** dropdown in the header: **About** shows the running version, the running version and the free build, and **Check for updates** fetches a tiny version feed once — anonymous, no account, no telemetry. Offline? It says so.

## [1.1.0] - 2026-09-28

The largest update the instrument has had.

### Added
- The trancegate gained the classic step contours: **SQUARE**, **SMOOTH**, **SAW** and **TRIANGLE** shapes with ramp-smoothed step edges.
- Arp timing rebuilt on **absolute sample times**: per-step gate length, no truncated note-offs, STRUM keeps its stagger at small buffers.
- True stereo metering with peak-hold ticks; **NOISE** gained a White / Pink choice.
- Oscillator hard sync and ring mod, manual pulse width, a three-band master EQ, and filter B / vowel / OTT / pump as modulation destinations.
- Undo / A/B / randomise / lock, WAV drag-and-drop wavetable slicing, editor size and zoom remembered.
- The bank grew to **175 patches** with a rebuilt browser (favourites, search, sort, audition).
- **NEON**, **PAPER** and **OLED** themes, 100–200 % zoom, active-step glow.
- Factory bank exposed to the DAW's program list, arp MIDI-out, AU/AUv3 and LV2 builds, and licence/trial polish.

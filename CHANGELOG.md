# Changelog

## 0.9.4-beta (2026-12-31)

- **sub osc only:** the tail now fades out completely. Before, a faint low tone was cut off at the end, which could be heard as a small bump after the kick. This is also the sound of a new instance. Projects you have already saved do not change.

## 0.9.3-beta (2026-12-31)

- **Factory preset levels:** dark heavy, deep air, hat, wavy and sub osc only are slightly quieter, so the presets sound closer in volume and no longer peak well above 0 dB. Projects you have already saved do not change.

## 0.9.2-beta (2026-12-30)

The sound and features are the same as 0.9.1.

- **One installer:** the AU and VST3 now come in a single `.pkg`, signed and notarized by Apple. No Terminal commands are needed anymore.
- **New download page:** get it from [auditive.tokyo](https://auditive.tokyo/?p=dsp/boombaby).
- **Now labeled as a beta** until it has been tested in more DAWs and macOS versions.

**Upgrading:** the installer puts the plugins in `/Library/Audio/Plug-Ins/`. If you put an earlier version in `~/Library/Audio/Plug-Ins/`, delete that copy so your DAW does not load the old one.

## 0.9.1 (2026-12-27)

**New**

- **Low-end cancellation display:** parts of the waveform turn red where the low end of Sub and Direct cancel each other out (below 150 Hz). With passthrough input, it appears after the first kick has played.
- **Start controls:** set the start phase of Sub (0–360°) and the sample start of Click and Direct (0–20 ms, Sample mode) to fix the cancellation by hand.
- **New factory presets:** dark heavy, deep air, hat, wavy and wavy dist. junglist has been updated, and new instances now open with "sub osc only" (the old "default" preset is gone).
- **Runs on macOS 11 or later** (0.9.0 required macOS 15). Tested on macOS 15 only, so reports from other versions are welcome.

**Improved**

- **Passthrough triggering:** long, low kicks no longer retrigger halfway through. If a sample still triggers twice, raise Thresh or Hold.
- **Drive at 0 dB** now leaves the sound untouched, and raising Drive no longer makes it quieter than 0 dB.
- **Envelopes** follow the drawn curve more closely, especially fast pitch drops at the attack.
- **Waveform display** now matches what you hear, including filters, drive and the Sub wave shape. In passthrough, it shows the last kick from its trigger point instead of a scrolling waveform.

**Fixed**

- Switching presets with the plugin window open could cut Click and Direct samples off with a click, or end them too early.
- Switching between presets with different Click modes could overwrite the settings of the unused mode.

**Upgrading from 0.9.0**

- Projects saved with 0.9.0 may sound different because of the Drive change. Please check the Sub, Click and Direct levels.
- The minimum Hold is now 50 ms. Lower values load as 50 ms.
- The Factory preset folder is replaced the first time you open this version. Your own presets are not touched.

## 0.9.0 (2026-03-21)

First public release.

- Click samples and Direct are processed in stereo.
- The waveform length follows the decay of the Click mode in use.
- Fixed Direct going silent or crashing when switching presets.

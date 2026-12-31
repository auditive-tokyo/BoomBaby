# BoomBaby Project

**Free VST3/AU Plugin!** [Download the beta](https://auditive.tokyo/?p=dsp/boombaby)

[![Open Source](https://img.shields.io/badge/Open%20Source-Yes-22c55e)](https://github.com/auditive-tokyo/BoomBaby)
[![License](https://img.shields.io/badge/License-GPLv3%20or%20Commercial-2563eb)](LICENSE.md)
[![Platform](https://img.shields.io/badge/macOS-Apple%20Silicon-111111?logo=apple)](docs/compatibility.md)
[![Formats](https://img.shields.io/badge/Formats-AUv2%20%7C%20VST3-0ea5e9)](#supported-formats)
[![Discussions](https://img.shields.io/github/discussions/auditive-tokyo/BoomBaby)](https://github.com/auditive-tokyo/BoomBaby/discussions)
[![Issues](https://img.shields.io/github/issues/auditive-tokyo/BoomBaby)](https://github.com/auditive-tokyo/BoomBaby/issues)

## Overview

![BoomBaby plugin screenshot](docs/product_image.png)

BoomBaby is a kick enhancement and synthesis plugin. It layers three channels, each with its own fader, mute and solo:

- **Sub**: an oscillator with pitch, amp, drive and waveform mix envelopes
- **Click**: a short transient from filtered noise or your own sample
- **Direct**: the audio coming into the track, or a sample

Put it on an audio track to reinforce a kick you already have, or load a sample and play it from MIDI.

## Features

- **See the low end cancel.** Parts of the waveform turn red where the low end of Sub and Direct cancel each other out.
- **Fix it by hand.** Shift the start phase of Sub, or the start position of a sample, and watch the red change.
- **Draw your envelopes.** Shape pitch, amp, drive and mix directly on the waveform.
- **Trigger from audio.** Sub and Click follow the kicks in the incoming audio, so no MIDI is needed.
- **Filters and drive.** Click and Direct have high-pass and low-pass filters, and every channel has Soft, Hard and Tube drive.

## Getting Started

### Enhance a kick on an audio track

1. Insert BoomBaby on the track and set the Direct **mode** to `Direct`.
2. Play the track. Each detected kick triggers Sub and Click, and Direct plays the input for the length of **Decay**. Everything in between is muted.
3. If kicks are missed or trigger twice, adjust these two controls in the Direct panel:

| Control    | What it does                                       | One kick triggers twice                      | Kicks are missed |
| ---------- | -------------------------------------------------- | -------------------------------------------- | ---------------- |
| **Thresh** | Ignores anything quieter than this level           | Raise it if the extra sound is quieter       | Lower it         |
| **Hold**   | Shortest time between two triggers (50 ms or more) | Raise it if the extra sound is about as loud | Lower it         |

For very fast rolls, such as 32nd notes, use a sample and MIDI instead.

### Play a sample from MIDI

1. Set the Direct **mode** to `Sample`, then drop a file on the load button or click it to browse.
2. Send MIDI notes to the plugin, or click the on-screen keyboard.

### Reduce low-end cancellation

1. Play the kick once. Red areas show where Sub and Direct are weaker together than apart, below 150 Hz.
2. Move the Sub **phase**. If Direct is a sample, you can also move its **start**.
3. Trust your ears. A faint red area is often inaudible, and some cancellation is normal when the two sounds have different pitches.

### Draw envelopes

Click the label of a knob, such as **Amp** or **Freq**, to edit its envelope on the waveform.

- **Double-click** to add a point, or double-click a point to remove it
- **Right-click** a point to type in its value or position
- **Shift-drag** a line to bend it

A knob turns grey while its envelope has more than one point.

## Presets

Click the preset name at the top to choose from the list, or step through it with the arrows. **Save** stores your own in `~/Documents/Auditive/BoomBaby/Presets`. Samples are saved together with the preset.

| Factory preset | Uses                               |
| -------------- | ---------------------------------- |
| dark heavy     | Sub, Click and a muffled sample    |
| deep air       | Sub, Click and a dark, airy sample |
| hat            | Click only                         |
| junglist       | Sub, Click and a breakbeat kick    |
| wavy           | Sub and Click                      |
| wavy dist      | Sub and Click, with a harder tone  |
| sub osc only   | Sub only (the starting point)      |

## Supported Formats

| Format | Platform             |
| ------ | -------------------- |
| AUv2   | macOS, Apple Silicon |
| VST3   | macOS, Apple Silicon |

macOS 11 or later on Apple Silicon only (tested on macOS 15). Intel Macs and Windows/Linux are not supported at this time.

For DAW-specific test results and full compatibility details, see [Compatibility Page](docs/compatibility.md).

## Installation

**[Download BoomBaby (Beta) from auditive.tokyo](https://auditive.tokyo/?p=dsp/boombaby)**

It's free. Enter your email there and the download page opens right away.

1. Close your DAW.
2. Double-click the `.pkg` and follow the steps. It installs both the AU and the VST3. To install only one, click **Customize**.
3. Open your DAW.

The installer is signed and notarized by Apple. If you put an earlier version in `~/Library/Audio/Plug-Ins/`, delete that copy so your DAW does not load the old one.

See the [changelog](CHANGELOG.md) for what's new.

## Background

I built BoomBaby for one specific use case. I was a longtime fan of Sasquatch V1 (Boz Labs) — until I switched to an Apple M4 Pro Mac in mid-2025 and found it required Rosetta 2.

Kick Ninja (Him DSP) came up as an alternative — and honestly, it's a fantastic plugin. I especially love its envelopes; that's what gives it the freedom to shape really expressive sub movement. The only catch: it's a VST Instrument, not a VST Effect. As someone who frequently works with pre-bounced kicks in collabs and mixing sessions, routing through MIDI just to process an audio file was too much friction.

Rather than compromising, I built my own. I worked out the sound engine mostly by ear, listening to how each feature should behave, and kept only the ones that mattered for my workflow.

If you need something more versatile, both are excellent commercial options. BoomBaby is intentionally focused — but it covers almost everything I need, and I hope it does the same for you.

I'm planning a commercial version with a broader feature set and a redesigned GUI. This free version is released as open source, with the hope that it might be useful to talented beatmakers and producers around the world.

## Community and Feedback

- Compatibility reports: Reporting your DAW/OS/CPU test results in [Compatibility Reports page](https://github.com/auditive-tokyo/BoomBaby/discussions/1) is highly appreciated.
- Preset contributions: Sharing your presets in [Share Your Presets page](https://github.com/auditive-tokyo/BoomBaby/discussions/12) is highly appreciated.
- Bug reports: Please open them in [GitHub Issues](https://github.com/auditive-tokyo/BoomBaby/issues).
- Feature requests: This project is open source, but implementation scope is selective. Features that strongly improve the developer and producer workflows are more likely to be implemented.

## Contributors

Contributions of any kind are welcome — presets, platform ports, compatibility testing, bug fixes, and more. Contributors will be listed here by their developer or producer name.

| Name | Contribution |
| ---- | ------------ |

# Patch Bay Router

A free, open-source modular multi-effect plug-in by Savannah DSP: six effect modules in a wooden rack, wired together
with patch cables you drag between jacks. VST3 and Audio Unit for macOS 11 or later.

![Patch Bay Router](docs/screenshot.png)

## The modules

| Module    | Knobs               | MOD jack            |
|-----------|---------------------|---------------------|
| Filter    | Cutoff, Resonance   | opens the cutoff    |
| Saturator | Drive, Tone         | adds drive          |
| Delay     | Time, Feedback      | stretches the time  |
| Pitch     | Shift, Mix          | raises the pitch    |
| Gate      | Threshold, Release  | sidechain key       |
| Reverb    | Size, Mix           | pushes the mix      |

Every module has an IN, an OUT and a MOD jack, and a 3 x 3 grid of passive mults: the three jacks in a row are wired
together, so a row splits one signal three ways or sums several into one. A signal in a MOD jack is followed by an
envelope follower, so any audio can modulate any module.

**Normalling.** With nothing patched, the host's input runs through Filter > Saturator > Delay > Pitch > Gate > Reverb to
the output. A cable in a module's IN replaces what the chain would feed it. With **NORMALLED** down, only cables carry
sound. With **BREAK** down, a cable in a module's OUT also takes that module's output out of the chain.

The host's input always arrives at Filter IN (unless something is patched there) and the output always comes from
Reverb OUT, as on the hardware the plug-in is modelled on, which has no I/O jacks of its own.

**Feedback.** A cable may go back to an earlier module, or into the module's own input. Such a path is delayed by one
32-sample block and held below unity gain, so loops ring and self-oscillate without running away.

## Playing it

- Drag from any jack to another to patch a cable. Drag a plug out of its jack to move it; drop it off a jack to pull it.
- Alt-click or right-click a plug to pull its cable. **Pull Cables** in the header unplugs everything.
- Turn a knob by dragging around it or up and down. Shift for fine steps, double-click to reset.
- Presets store the knobs, the two switches and the cables. **Save** stores your own in
  `~/Library/Application Support/Savannah DSP/Patch Bay Router/Presets`.

## Building

You need Xcode and CMake 3.25 or later. The VST3 SDK is downloaded by CMake.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The Audio Unit needs the Xcode generator:

```bash
cmake -S . -B build-xcode -G Xcode
cmake --build build-xcode --config Release --target PatchBayRouter_AU
```

`tools/package_mac.sh` builds the universal (Apple silicon + Intel) installer. `build/bin/dsp_check` runs every factory
preset and a set of random patches through the audio engine offline; `ui_capture` opens the window off-screen,
patches a cable with mouse events and saves screenshots.

## The artwork

Every pixel of the hardware in the window is a Cycles render of a Blender model of the rack (`blender/`):
`build_patch_rack.py` builds the model, `make_ui_assets.py` renders the panel without cables, the knobs at 64 angles,
the LEDs lit, the toggles flipped and one plug of each colour, and `slice_ui_assets.py` cuts those renders into
`resource/` and writes `source/layout.h` with where every jack, knob and LED lands. The cables are drawn by the
plug-in, hanging between their plugs with the same length rule as the cables in the Blender model.

## What is reused

- The build setup, the packaging script, the knob behaviour and the header bar come from Savannah DSP's earlier
  plug-ins (Mawimbi), by the same author.
- The [VST3 SDK and VSTGUI](https://github.com/steinbergmedia/vst3sdk) (MIT and BSD-3-Clause) by Steinberg, and
  Apple's [AudioUnitSDK](https://github.com/apple/AudioUnitSDK) (Apache 2.0) for the Audio Unit.
- The DSP (filter, saturator, delay, pitch shifter, gate, reverb) and the patch engine were written for this plug-in.

VST is a trademark of Steinberg Media Technologies GmbH.

## License

MIT. See [LICENSE](LICENSE).

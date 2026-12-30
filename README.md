# SCHMERZMEISTER

![The plugin editor](docs/ui.png)

*The editor, with the firmware running and a tone at the input.*

A personal, educational project: a software model of a stereo multiband processor pedal, built by running the
manufacturer's published firmware under emulation and putting it in a plugin (VST3, AU, standalone). Free software under the
[GNU AGPL v3](LICENSE); see [License](#license). It is not affiliated with or endorsed by any hardware maker.

No firmware, image, binary or asset from the manufacturer is included or has ever been committed. You supply the firmware
image yourself, from the one the manufacturer publishes, and you are responsible for having the right to use it; the project
only reads it. The manufacturer's and product's names, logos and branding are not used in the plugin or its UI, and the panel
artwork here is drawn for this project. Program and file names are found at run time.

## Status: a working plugin, tested headlessly only

Nothing has been run in a DAW. What has been run:

- The firmware (a bare-metal Cortex-M4F image) boots from reset on a small machine model of its own on Dynarmic (`src/mcu.*`):
  interrupts, SysTick, exception entry with FPU frames, flash programming and register-level peripherals.
- `sm::Engine` (`src/engine.*`) puts it in an audio path at any host rate (it runs at 96 kHz inside), reports its latency, and
  presses the pedal's switches and turns its knobs from the host.
- The JUCE plugin (`plugin/`: stereo effect) has the volume, threshold and input gain knobs, bypass, three mutes, the three band
  knobs once per mode (eq, comp, m/side) and three sidechain amounts as host parameters. The editor is built from the
  SCHMERZPUNKT design (`Resources/ui`: a manifest, sprite sheets and the printed panel, embedded): the lamps and meters are the
  firmware's own, the buttons press the real switches, the window is the panel under the usual top bar, 75 % to 200 %, and its
  size is kept in the project. Keyboard control and accessibility labels are in.
- A sidechain input bus (off until the host connects it) feeds the pedal's expression input, which takes line level in sidechain
  mode. Sidechain mode is the pedal's own command: hold VU and press MODE. On the panel, drag from VU onto MODE, or hold Option
  over the panel and click MODE; with Option held, band knobs set their sidechain amounts.
- Headlessly checked (`tools/`): the VST3 loads in a JUCE host (`plugintest`); the firmware takes over after about 1.5 s; volume,
  bypass and mute act; state round-trips; an offline bounce is identical at block sizes 256 and 1024; every panel control works
  through the editor's mouse handlers (`uisnapshot`); the panel render matches the design's reference picture to a mean difference
  of 0.17 of 255 (`uirender`); the sidechain works through the plugin (`sctest`, `mside`); band values per mode, presets and the
  mute lamps behave as on the pedal (`mbanktest`, `mpreset`, `mmute`).
- Cost: about 0.4 to 0.5 of one core of an Apple-silicon Mac in real time, inside the host's audio callback. There is no
  look-ahead buffer (it would add latency and protect against load spikes).

Not done or not checked: a DAW; AU validation; the standalone app (built, not launched); a real pedal for comparison (the default
level and its level dependence are unexplained, and the sidechain input's level mapping is assumed); preset save and recall
through the plugin in a DAW; the volume knob's MIX function (VU held), and the bypass-type command; older firmware versions;
several instances; hosts that run plugins in a sandbox (the JIT needs executable memory).

## Build and run

    brew install cmake ninja
    scripts/fetch-deps.sh                 # pinned Dynarmic (patched for the M4F's FPSCR) and JUCE into external/
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build --target SCHMERZMEISTER_VST3     # also _AU, _Standalone, plugintest, uisnapshot, uirender, enginetest

You supply the firmware image the manufacturer publishes: a file, or a folder (its newest valid image is used), chosen with the
editor's FIRMWARE button or `SCHMERZMEISTER_FIRMWARE`; default `~/.local/share/SCHMERZMEISTER/firmware`. Images are recognised by
content. The tools in `tools/` take the image path as their first argument.

## License

SCHMERZMEISTER is licensed under the [GNU Affero General Public License v3.0](LICENSE) (SPDX: `AGPL-3.0-only`), which is also what
JUCE is used under here. Other code it builds with keeps its own licence: [Dynarmic](https://github.com/azahar-emu/dynarmic) (0BSD)
and its bundled libraries. They are fetched by `scripts/fetch-deps.sh`, not stored in this repository. The firmware you supply is
not covered by this licence and is not part of this repository. It was made for personal and educational use; what you may do with
it is set by the licence above, not by that intent. Its name, panel artwork and logo are its own.

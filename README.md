# SCHMERZMEISTER

![The plugin editor](docs/ui.png)

*The editor, with the firmware running and a tone at the input.*

A personal, educational project: a software model of a stereo multiband processor pedal, built by running the
manufacturer's published firmware under emulation. Not for sale, distribution or commercial use. The repository is private.

No firmware, extracted file, binary, decompiled code or asset from the manufacturer is included or ever committed.
Study files live outside this repository in `~/.local/share/SCHMERZMEISTER/`. The manufacturer's and product's names, logos and
branding are not used in the plugin or its UI; program and file names are found at run time.

## Status: a working plugin, tested headlessly only

Nothing has been run in a DAW. What was run, and what was found, is in the notes repo (SCHMERZPUNKT/notes, folder SCHMERZMEISTER; local `~/Code/notes/SCHMERZMEISTER/`):

- The firmware (a bare-metal Cortex-M4F image) boots from reset under our own machine on Dynarmic (`src/mcu.*`): NVIC, SysTick,
  exception entry with FPU frames, flash programming, and register-level peripherals; [boot findings](https://github.com/SCHMERZPUNKT/notes/tree/main/SCHMERZMEISTER/findings-spike-boot.md).
- `sm::Engine` (`src/engine.*`) puts it in an audio path at any host rate; [controls and lamps](https://github.com/SCHMERZPUNKT/notes/tree/main/SCHMERZMEISTER/findings-controls.md).
- The JUCE plugin (`plugin/`: VST3, AU, standalone, stereo effect) has the knobs (the three band knobs once per mode: eq, comp, m/side), bypass and three mutes as host parameters and a
  editor built from the SCHMERZPUNKT design (`Resources/ui`: a manifest, sprite sheets and the printed panel, embedded; all artwork is ours): the lamps and
  meters are the firmware's own pins, the buttons press the real switches, and the knobs, bypass and mutes are host parameters. The window is the
  panel under the usual top bar, 75 % to 200 %, and its size is kept in the project.
- Verified headlessly (`tools/plugintest`, `tools/uisnapshot`): VST3 loads in a JUCE host; the firmware takes over after about 1.5 s;
  volume, bypass and mute act; state round-trips; an offline bounce is identical at block sizes 256 and 1024 and waits for the start-up;
  every panel control works through the editor's mouse handlers, and `tools/uirender` renders the panel from the manifest and compares it with the
  design's reference picture (mean difference 0.17 of 255, text anti-aliasing only).
- Cost: about 0.4 to 0.5 of one core of an Apple-silicon Mac in real time, inside the host's audio callback. There is only this "direct" mode: no look-ahead buffer (adding one would add latency and protect against load spikes).
- Stereo in and out (the pedal is stereo); no sidechain or expression input is exposed; no MIDI (the pedal has none).

Not done or not checked: a DAW; AU validation (needs an install); the standalone app (built, not launched); a real pedal for comparison
(the default level and its level dependence are unexplained, see the notes repo, findings-controls.md); preset save and recall through the plugin's state and in a DAW (they work headless in the machine, see the notes repo, findings-controls.md); the older firmware versions' audio; several instances; hosts that run plugins in a sandbox (the JIT needs executable memory).

## Build and run

    brew install cmake ninja
    scripts/fetch-deps.sh                 # pinned Dynarmic (patched for the M4F's FPSCR) and JUCE into external/
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build --target SCHMERZMEISTER_VST3     # also _AU, _Standalone, plugintest, uisnapshot, uirender, enginetest, mtrace

You supply the firmware image the manufacturer publishes: a file, or a folder (its newest valid image is used), chosen with the editor's
FIRMWARE button or `SCHMERZMEISTER_FIRMWARE`; default `~/.local/share/SCHMERZMEISTER/firmware`. Images are recognised by content.
`build/mtrace image.bin` boots an image headlessly and lists the registers it touched.

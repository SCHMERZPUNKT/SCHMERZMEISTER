# Changelog

## Unreleased
- The three band knobs have a value per mode (eq, comp, m/side): nine host parameters. The panel's band knobs show the current mode's value, and a mode change moves
  the virtual knob so the firmware's pickup holds that bank's value. After a preset recall the parameters take on what the firmware stored.
- Parameter ids: eq bank unchanged (`low`, `mid`, `high`), new `comp_*` and `ms_*`.

## 0.1.0
- Whole-MCU emulation of the published firmware (Cortex-M4F on Dynarmic), with flash programming and a direct page table.
- Stereo effect plugin (VST3, AU, standalone): six knobs, bypass and three mutes as parameters, panel with live lamps, relay-style bypass,
  resampling to and from the firmware's 96 kHz, latency reported to the host, settings the firmware saves kept in the project state.

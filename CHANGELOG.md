# Changelog

## Unreleased
- Mute buttons show the firmware's three lamp states: fully lit = band compressor on, semi-dimmed = muted, off = compressor off (a hold over 1.5 s toggles it). A band with its
  compressor off is no longer taken for muted. Holding Option over the panel (read from the hardware key state on macOS, as the host keeps the key events) holds the firmware's VU input (the pedal's shift key), so VU is drawn pressed; a click on MODE with Option held is the VU + MODE command, and the band knobs show their sidechain amounts. Amounts set while Option is down are applied after it is released. Buttons are drawn pressed only when the firmware's switch input is (VU shows pressed while the engine holds it for the command).
- Sidechain amounts: parameters Sidechain low / mid / high band (0.5 = none, below ducks the band when the key is loud, above boosts), applied by the engine in firmware time while the
  pedal is in sidechain mode; Option-drag on a band knob sets them from the panel. The sidechain feed is |x| with silence at 0, which is what the firmware's envelope follower expects.
- Sidechain input bus (off until the host connects it; mono or stereo, mixed to one channel). It reaches the firmware's expression / sidechain input at 96 kHz, but only while
  the pedal is in sidechain mode (VU + MODE), as on the pedal.
- VU button shows its three states (off, half lit, lit). Press VU, drag onto MODE and release there: the firmware's VU + MODE command (sidechain flag); the engine times it.
- New editor from the design: sprite sheets and printed panel drawn from the manifest (Resources/ui, embedded), one component for all sprites, circular input
  areas, knob pointers drawn in code, LED glow, keyboard control and accessibility (names, values, checked state, focus ring). Size 75 % to 200 %, kept in the state.
  The firmware's own meter, mode, preset and engaged lamps are shown (the VU button is lit for the output). The old drawn panel and the separate mute lamps are gone.
- The three band knobs have a value per mode (eq, comp, m/side): nine host parameters. The panel's band knobs show the current mode's value, and a mode change moves
  the virtual knob so the firmware's pickup holds that bank's value. After a preset recall the parameters take on what the firmware stored.
- Parameter ids: eq bank unchanged (`low`, `mid`, `high`), new `comp_*` and `ms_*`.

## 0.1.0
- Whole-MCU emulation of the published firmware (Cortex-M4F on Dynarmic), with flash programming and a direct page table.
- Stereo effect plugin (VST3, AU, standalone): six knobs, bypass and three mutes as parameters, panel with live lamps, relay-style bypass,
  resampling to and from the firmware's 96 kHz, latency reported to the host, settings the firmware saves kept in the project state.

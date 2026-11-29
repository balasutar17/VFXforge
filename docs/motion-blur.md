# Motion blur (0.54)

A camera's shutter stays open for part of each frame, so anything fast is
smeared the way it moves. VFX Forge now draws that, for every effect.

- **The setting:** Effect › **Motion blur (%)**, beside Frames per second.
  50 is a film camera's half-frame (180-degree) shutter and is what every
  effect starts with, library ones included. 0 turns it off; 100 smears over
  the whole frame.
- **What smears:** every particle that moves at least two pixels while the
  shutter is open, whatever its shape, without turning it. Each is drawn as
  copies about a pixel and a half apart, centred on where it is, that add
  back up to the particle: a share of its light for an added layer, and an
  opacity that laid over itself gives back its own for a painted one. Slow
  particles cost nothing. Trails are not doubled.
- **What stays sharp:** layers held on twos (or any Hold Frames), which are
  meant to step.
- **Where it shows:** the preview, exported frames and sprite sheets, the
  Unreal flipbooks, and vfxshot (`--blur share` overrides it for a picture).
- **In Unity:** Unity's particles cannot blur. Streaks (layers aligned to
  their movement) grow by the shutter's share of their speed, and round
  particles (the soft dot, disc, orb, bubble) become streaks of the same
  length, which looks the same. Any other shape stays sharp in Unity.

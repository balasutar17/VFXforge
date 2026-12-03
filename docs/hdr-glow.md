# HDR glow: hot cores burn to white

Stacked glowing particles add up to more light than a screen can show. Clipped at full, each colour stops on its own, so a pile of orange sparks turns flat yellow. A game drawing in HDR with tonemapping lets that light roll toward white instead: a fireball's core burns white-hot while its edges stay orange. That is a large part of why effects look finished in Unity.

VFX Forge now does the same:

- **Preview:** particles are drawn into a picture of half floats, where light can pass full brightness, and shown through a tonemap (`app/shaders/tonemap.frag`). Glow (the Glow button) also spreads the light past full widely round hot cores (`hotlight.frag`), as Bloom does.
- **Exported frames and sheets:** the same tonemap (`vfx/editor/Tonemap.h`).
- **Within full brightness nothing changes.** Only light past full is affected, so colours you picked stay as they are.

## Unity

- **Particles stay bright:** VFX Forge particles keep their light past full, both with the "Exact VFX Forge Colours" renderer feature (now a half-float buffer) and without it.
- **Glow set-up:** **VFX Forge → Set Up Glow (Bloom and Tonemapping)** finishes the look in a URP project:
  - turns on HDR;
  - adds a global Volume with Bloom (threshold 1) and ACES tonemapping to the open scene;
  - turns on post-processing for the main camera.

  Run it again any time; it only adds what is missing.
- **ACES darkens a little:** ACES shades all colours slightly, not only the brightest, so Unity will look a little more contrasty than the preview. Switch the Tonemapping mode to Neutral for colours closer to what you picked; hot cores then whiten less.

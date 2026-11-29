# Distortion: heat haze and lens

A distortion layer draws no colour. It bends the picture behind it.

- **Heat haze** (`distortionStyle: haze`): ripples that drift upward over time, like air above a fire. Use soft, wide particles that fade in and out.
- **Lens** (`distortionStyle: lens`): bends at the shape's edges, like a shockwave ring passing through the air. Use a soft ring (`softring`) that grows.

Set it on any layer's **Look**: *Distortion* (0–1, 0 = off) and *Style*.

## Where it shows

| Place | How |
|---|---|
| Preview | The layer is drawn into a mask, and `distort.frag` bends the scene with it. |
| Exported frames / sheets (`vfxshot`, Export) | The same sums on the CPU (`vfx/editor/Distortion.h`). |
| Unity | The importer gives the layer the **VFX Forge/Distortion** shader. It is drawn just before the effect's other particles. |

## Unity notes

- **URP** reads the scene behind from the **Opaque Texture**. On import, VFX Forge turns it on in the URP asset in use and says so in the Console. The Opaque Texture holds only opaque objects, so a distortion layer doesn't bend other transparent things (other particles or UI).
- **Built-in** pipeline: uses a GrabPass, which sees everything drawn before it.
- The Unity lens measures edges from screen-pixel neighbours instead of a fixed step, so its bend is close to the preview's, not identical.

## In the library

- **Fire Blast**: Heat haze + Shock ripple
- **Explosion 3D**: Shock ripple + Heat haze
- **Ground Slam**: a flat shock ripple on the ground

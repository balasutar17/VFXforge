# Lit smoke

Smoke, dust and clouds look flat when every pixel is one colour. A lit layer is shaded as if it had volume: bright on the side facing the light, in shadow on the other side, with the thin edges glowing where light shines through.

## Settings (Look section of a layer)

| Setting | What it does |
|---|---|
| Lighting | How strongly the layer is lit; 0 is flat colour. |
| Light Angle | Where the light comes from, in degrees round the screen: 0 from the right, 90 from above, 180 from the left. |
| Light Color | The colour of the lit side. |
| Shadow Side | How bright the side away from the light is. Low is dramatic, high is soft. |
| Rim Light | Light through the thin edges. |
| Under Light / Under Light Color | A second light from below: fire glowing on the underside of an explosion's smoke. |

## How it works

Each particle is seen as a ball, so its edges turn away from the viewer. The lumps of its shape are laid over the ball: where the particle's coverage rises and falls, the surface leans. Because the light is measured round the screen, a spinning puff stays lit from the same side.

It works on the formula shapes, on library shapes and on painted pictures (from the picture's own see-through parts), so painted smoke sheets light too. It is strongest on soft shapes: Smoke, Puff and Soft.

## Where it shows

- **Preview:** `sprite.frag` and `image.frag`.
- **Frames and sheets:** `Picture.cpp`.
- **Unity:** the particle shader's `vfLight`; the importer sets `_Lighting` and the rest on the material.

All of them use the same sums (`vfx/editor/Lighting.h`).

## In the library

- Every non-toon effect's smoke and dust (the Smoke and Puff shapes, laid on normally) is lit from the upper left.
- Where the effect has fire, the smoke's underside also takes the fire's light.
- Toon effects keep their flat cartoon shading.
- New: **Lit Smoke Plume**, in the **Lit Smoke** category.

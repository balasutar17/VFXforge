# Toon fluid (hand-drawn 2D explosions)

A hand-drawn 2D explosion is not a cloud of dots: it is one flowing shape. Puffy lobes run into each other, it is coloured in flat bands (a hot core, the fire, dark smoke), the edges facing the blast keep a bright rim, dark burn holes open as it cools, and the smoke wears away from the inside until only arches and wisps are left. It is usually animated on twos.

Turn a layer into one with **Toon Fluid** in its sprite settings.

| Setting | What it does |
|---|---|
| Toon Fluid | Draws the layer's particles melted into one shape, coloured in flat bands |
| Fluid Wear Away | How quickly cooled fluid wears away (smoke thinning and hollowing into arches) |
| Fluid Burn Holes | How many dark holes open as it cools |
| Fluid Rim | How wide the bright rim on the edges facing the blast is |
| Fluid Wobble | How lumpy and hand-drawn the outline is |
| Fluid Core / Body / Smoke Color | The three bands, hottest to coolest |
| Fluid Rim Color | The rim's colour |

**Heat is brightness.** Each particle's brightness is its heat: give the layer a Color over Life that goes from white to dark (as the library's blasts do) and the fluid moves from core to fire to smoke. The middle of the blast stays hottest; the thin fluid at the outline is a band cooler, so each band is wrapped in the next one down.

**On twos.** Use **Hold** (12 drawings a second) for the hand-drawn timing.

## In the library

The **2D Explosions** category: Arch Blast, Fire Burst, Electric Blast (with lightning crawling round it), Energy Ring and Dust Poof. For another colour (ice, arcane, toxic), change the four Fluid colours on the Fire layer. Each has a flash behind it, streaks that fly out first, embers, a camera impact and an effect light.

## In the preview and exports

- **Preview:** drawn by the graphics card (app/shaders/fluid.frag) with the same sums as the frame renderer (vfx/editor/Fluid.h).
- **Frames and sprite sheets:** exported exactly as previewed.
- **Glow:** the fluid is drawn above the glow, so it stays flat and crisp; the flash, streaks and embers still glow.
- **Unity:** Unity's particles cannot melt into one shape, so a toon fluid layer is drawn as plain soft particles there and the exporter says so. To keep the hand-drawn look in a game, export the effect as frames (a sprite sheet) and play that.

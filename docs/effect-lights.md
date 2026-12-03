# Effect lights

An effect in a game lights what is around it: an explosion flashes the ground and walls orange for a moment, and a fire flickers on them. Without that, even a beautiful effect looks pasted on.

Give a layer an **Effect Light** (Advanced → Effect Light → Add a light).

| Setting | What it does |
|---|---|
| Play | **Flash at start**, **Flash every burst**, or **Steady** (on for as long as the layer lasts) |
| Color | The light's colour |
| Intensity | How bright at its strongest |
| Radius | How far it reaches, in units |
| Fade | How long a flash takes to fade, or steady light once the layer ends |
| Flicker | How much it flickers, as fire does |
| Height | How far in front of the emitter it sits, toward the camera |
| Delay | When it comes, after the moment it is played for |

The light sits at the layer's emitter and follows it, keyframed movement included: the Fly-by Comet's light travels with it.

## In the preview

- **Backdrop and target:** the light brightens the backdrop picture and the target symbol, fading to nothing at its radius.
- **No backdrop:** with no backdrop picture, the light falls faintly on the background, so you can see where it reaches and how it flashes. Import a backdrop to judge it properly.
- **Limit:** up to four lights at once.

## In Unity

- **A real light:** each lit layer gets a **VFXForgeLight** component, a real point light with the same flash, fade and flicker, timed by the effect's top Particle System.
- **URP:** lights need Additional Lights (Per Pixel), URP's default.

## In the library

- **Flashes:** explosions, blasts, lightning, muzzle flashes and hits.
- **Steady light:** campfires, fireballs, orbs, portals, Charge Up, the Lit Smoke Plume and the Fly-by Comet.

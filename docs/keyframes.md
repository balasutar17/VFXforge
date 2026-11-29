# Keyframes: the timeline and graph editor

Press **◆ Keys** under the preview (or **K**) to open the keyframe timeline for the selected layer.

## What a layer can animate

| Setting | What it does |
|---|---|
| Position X / Y / Z | Moves the emitter. New particles are born where it is, so a moving emitter leaves a trail. Z is 3D only. |
| Turn | Turns the emitter's shape and direction, in degrees: a spray that sweeps. |
| Emission | How much it releases, as a share of its rate and bursts. |
| Speed, Size | How fast and how big new particles start, as a share. |
| Opacity | Fades the whole layer as it is now: every particle on screen together. |
| Glow | How brightly the whole layer glows now. |

Key times count from the layer's start, so moving or delaying a layer (or its group) takes its animation along.

## Keying

- **◇ / ◆** beside a setting adds a key at the playhead with the value there, or takes the key away.
- Type a value in a setting's box: it is keyed at the playhead. The first key starts the animation.
- **‹ ›** jump the playhead to the previous or next key. **×** stops animating that setting.
- Double-click in a row (or in the graph) to add a key there.

## Dope sheet

- Each key is drawn as a diamond (straight), a circle (eased) or a square (hold).
- Click a key to select it, Shift-click to add to the selection, and drag to move. Keys snap to frames; hold Alt to move freely.
- Right-click a key (or hold it, on a touch screen) for **Linear, Easy ease, Ease in, Ease out, Smooth, Hold** and **Delete**.
- The same choices are on the bar along the top. **F9** is Easy ease, **Shift-F9** ease in, **Ctrl-Shift-F9** ease out, as in After Effects.

## Graph editor

Shows the selected setting's curve. The curve is drawn by the same sums that play it.

- Drag a key in time and value.
- Select a key to see its handles; drag a handle to shape the easing. How far a handle reaches is its *influence*, and its slope is the *speed* there, as in After Effects.
- A smooth key's two handles move together; hold Alt to break them apart.

## Where it plays

- **Preview, frames and sheets:** exactly as shown.
- **Unity:** the **VFXForgeKeyframes** component on each animated layer plays the same curves, in step with the effect's top Particle System:
  - Position and Turn drive the Shape module.
  - Emission, Speed and Size drive the multipliers.
  - Opacity and Glow drive the particle shader's `_Fade` and `_Glow`.
  - It runs in Play mode and in builds; the Scene view's particle preview, when not playing, shows the layer without its keys.

## In the library

The **Keyframed** category: **Fly-by Comet**, **Sweeping Spray** and **Charge Up**.

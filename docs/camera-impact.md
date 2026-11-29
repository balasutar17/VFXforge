# Camera impacts: shake and impact frames (0.54)

A hit that the whole picture feels. Any layer can carry a **Camera impact**
(in its controls, under the sound): the camera is thrown and settles, and
for a frame or two the screen can flash.

- **When:** when the layer starts, or at every burst of its particles (the
  same moments a sound on it plays), plus a delay.
- **Shake:** how far the camera is thrown (units), how long it takes to
  settle (strongest at once, dying away fast), how fast it shakes (low
  rumbles, high jolts), and how far it rolls. The same effect shakes the
  same way every time; each layer and each hit shakes differently.
- **Impact flash:** how strong, its colour, how many frames (strongest on
  the first, gone after the last), and where: **behind the effect** (the
  background flashes and the effect stands out against it, as in an anime
  impact frame) or **over everything**.
- **In the library:** seventeen big hits come with one already: Toon Hit and
  Toon Explosion, Fire Blast, Hit Impact, Candy Bomb, Area Blast, Colour
  Bomb, Lightning Strike, Ground Slam, Wind-up Blast, Ground Slam 3D,
  Explosion 3D, Lightning Strike 3D, Meteor Strike 3D, Impact Frames 3D
  (a black impact frame, for bright scenes), Combo Amazing and Crate Break.
- **Preview:** the backdrop, target and particles move together, as through
  a camera; the handles stay put.
- **Exported frames:** Export › Frames has **With the camera shake and
  flash**, for frames to watch. Leave it off for a sprite sheet a game plays:
  the game shakes its own camera.
- **In Unity:** the effect's top object gets **VFX Forge › Camera Impact**,
  which shakes the main camera (or the one you set) and flashes the screen
  at the same moments, with the same formulas. It moves the camera only by
  what it added the frame before, so a camera something else moves keeps
  working. **Strength** tones every hit up or down for your game.

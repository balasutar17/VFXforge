// VFX Forge: an effect light, the light an effect casts on what is around
// it. An explosion flashes the ground orange; a fire flickers on the walls.
//
// A real point light, at the layer's emitter (following it as it moves,
// keyframed movement included) and a little in front of it, toward the
// camera. Its strength over time uses the same sums as VFX Forge
// (vfx/editor/Lights.h): a flash comes up in a few hundredths of a second
// and dies away as the square of what is left; steady light lasts the
// layer's life, flickering as fire does. The effect's top Particle System
// is the clock, so a looping effect flashes again every pass.
//
// In URP the light needs Additional Lights on (Per Pixel) in the pipeline
// asset, which is URP's default.
using UnityEngine;

namespace VFXForge
{
    [AddComponentMenu("VFX Forge/Effect Light")]
    [RequireComponent(typeof(ParticleSystem))]
    public class VFXForgeLight : MonoBehaviour
    {
        [Tooltip("The effect's top Particle System: its time says where in the effect we are.")]
        public ParticleSystem timer;
        [Tooltip("Steady light for the layer's life, or flashes.")]
        public bool steady;
        [Tooltip("When each flash comes, seconds from the start of a pass.")]
        public float[] flashes = new float[0];
        [Tooltip("For steady light: on from, and off at, seconds from the start of a pass.")]
        public float on, off;
        public Color color = new Color(1f, 0.45f, 0.12f);
        [Tooltip("How bright at its strongest.")]
        public float intensity = 2f;
        [Tooltip("How far it reaches, in units.")]
        public float radius = 4f;
        [Tooltip("Seconds for a flash to fade away, or steady light once the layer ends.")]
        public float fade = 0.4f;
        [Range(0f, 1f)] public float flicker = 0.15f;
        [Tooltip("How far in front of the emitter, toward the camera.")]
        public float height = 0.5f;
        public Vector3 phase;

        ParticleSystem system;
        Light lamp;

        void Awake()
        {
            system = GetComponent<ParticleSystem>();
            var holder = new GameObject("Effect Light");
            holder.transform.SetParent(transform, false);
            lamp = holder.AddComponent<Light>();
            lamp.type = LightType.Point;
            lamp.shadows = LightShadows.None;
            lamp.intensity = 0f;
            lamp.enabled = false;
        }

        static float Envelope(float local, float fade)
        {
            const float rise = 0.03f;
            if (local < 0f) return 0f;
            if (local < rise) return local / rise;
            float left = 1f - (local - rise) / Mathf.Max(0.01f, fade);
            return left > 0f ? left * left : 0f;
        }

        float Flicker(float t)
        {
            const float tau = 6.2831853f;
            float n = 0.5f * Mathf.Sin(tau * (7.3f * t + phase.x)) + 0.3f * Mathf.Sin(tau * (13.1f * t + phase.y)) +
                      0.2f * Mathf.Sin(tau * (23.7f * t + phase.z));
            return Mathf.Max(0f, 1f + 0.5f * flicker * n);
        }

        float SteadyAt(float now)
        {
            if (now < on) return 0f;
            float up = Mathf.Min(1f, (now - on) / 0.08f);
            return now <= off ? up : Envelope(now - off + 0.03f, fade);
        }

        void LateUpdate()
        {
            if (system == null || lamp == null)
                return;
            ParticleSystem clock = timer != null ? timer : system;
            float duration = Mathf.Max(0.01f, clock.main.duration);
            bool loop = clock.main.loop;
            float inPass = clock.time;
            float total = clock.time;
            float strength = 0f;
            if (steady)
            {
                strength = SteadyAt(inPass);
                if (loop) strength = Mathf.Max(strength, SteadyAt(inPass + duration));
                strength *= Flicker(total);
            }
            else
            {
                foreach (float at in flashes)
                {
                    strength = Mathf.Max(strength, Envelope(inPass - at, fade));
                    if (loop) strength = Mathf.Max(strength, Envelope(inPass + duration - at, fade));
                }
                if (flicker > 0f) strength *= Flicker(total);
            }
            if (!clock.isPlaying && !clock.isPaused)
                strength = 0f;
            strength *= intensity;

            // At the emitter (VFXForgeKeyframes moves the shape when it is keyed),
            // in front of it toward the camera.
            lamp.transform.localPosition = system.shape.position + new Vector3(0f, 0f, -height);
            lamp.range = radius;
            lamp.color = color;
            lamp.intensity = strength;
            lamp.enabled = strength > 0.01f;
        }

        void OnDisable()
        {
            if (lamp != null)
                lamp.enabled = false;
        }
    }
}

// VFX Forge: plays a layer's keyframes, the settings animated over time in
// VFX Forge's timeline: where the emitter is (Position X, Y, Z), how it is
// turned (Turn), how much it emits (Emission), how fast and how big new
// particles start (Speed, Size), and how see-through and bright the whole
// layer is now (Opacity, Glow).
//
// The curves are read with the same sums as VFX Forge: straight, eased
// (a Bezier from each key's speed and influence, as in After Effects) or
// held. The effect's top Particle System is the clock, so every layer stays
// in step and a looping effect replays its animation each pass.
//
// It runs in Play mode and in a built game. The Scene view's own particle
// preview, when not playing, shows the layer as it is set, without its keys.
using UnityEngine;

namespace VFXForge
{
    [System.Serializable]
    public class VFXForgeKey
    {
        public float t;                 // seconds from the layer's start
        public float v;
        public int inMode;              // 0 straight, 1 eased
        public int outMode;             // 0 straight, 1 eased, 2 hold
        public float inSpeed;
        public float inInfluence = 1f / 3f;
        public float outSpeed;
        public float outInfluence = 1f / 3f;
    }

    [System.Serializable]
    public class VFXForgeTrack
    {
        public string channel;          // x, y, z, turn, emission, speed, size, opacity, glow
        public VFXForgeKey[] keys = new VFXForgeKey[0];
    }

    [AddComponentMenu("VFX Forge/Keyframes")]
    [RequireComponent(typeof(ParticleSystem))]
    public class VFXForgeKeyframes : MonoBehaviour
    {
        [Tooltip("The effect's top Particle System: its time says where in the effect we are.")]
        public ParticleSystem timer;
        [Tooltip("When the layer starts, in seconds from the effect's start. Key times count from here.")]
        public float layerStart;
        public VFXForgeTrack[] tracks = new VFXForgeTrack[0];

        ParticleSystem system;
        ParticleSystemRenderer drawer;
        MaterialPropertyBlock block;
        Vector3 basePosition, baseRotation;
        float baseRate, baseSpeed, baseSize, baseGlow = 1f;
        ParticleSystem.Burst[] baseBursts = new ParticleSystem.Burst[0];
        VFXForgeTrack x, y, z, turn, emission, speed, size, opacity, glow;

        void Awake()
        {
            system = GetComponent<ParticleSystem>();
            drawer = GetComponent<ParticleSystemRenderer>();
            block = new MaterialPropertyBlock();
            var shape = system.shape;
            basePosition = shape.position;
            baseRotation = shape.rotation;
            baseRate = system.emission.rateOverTimeMultiplier;
            baseSpeed = system.main.startSpeedMultiplier;
            baseSize = system.main.startSizeMultiplier;
            if (drawer != null && drawer.sharedMaterial != null && drawer.sharedMaterial.HasProperty("_Glow"))
                baseGlow = drawer.sharedMaterial.GetFloat("_Glow");
            baseBursts = new ParticleSystem.Burst[system.emission.burstCount];
            system.emission.GetBursts(baseBursts);
            foreach (var track in tracks)
            {
                if (track == null || track.keys == null || track.keys.Length == 0)
                    continue;
                switch (track.channel)
                {
                    case "x": x = track; break;
                    case "y": y = track; break;
                    case "z": z = track; break;
                    case "turn": turn = track; break;
                    case "emission": emission = track; break;
                    case "speed": speed = track; break;
                    case "size": size = track; break;
                    case "opacity": opacity = track; break;
                    case "glow": glow = track; break;
                }
            }
            // A burst's size is read at the burst's own moment, once.
            if (emission != null && baseBursts.Length > 0)
            {
                var scaled = new ParticleSystem.Burst[baseBursts.Length];
                for (int i = 0; i < baseBursts.Length; i++)
                {
                    scaled[i] = baseBursts[i];
                    float m = Mathf.Max(0f, Evaluate(emission, baseBursts[i].time - layerStart, 1f));
                    float count = baseBursts[i].count.constant;
                    scaled[i].count = new ParticleSystem.MinMaxCurve(Mathf.Floor(count * m + 0.5f));
                }
                system.emission.SetBursts(scaled);
            }
        }

        void OnDisable()
        {
            if (system == null)
                return;
            // Hand the layer back as it was set.
            var shape = system.shape;
            shape.position = basePosition;
            shape.rotation = baseRotation;
            var em = system.emission;
            em.rateOverTimeMultiplier = baseRate;
            var main = system.main;
            main.startSpeedMultiplier = baseSpeed;
            main.startSizeMultiplier = baseSize;
            if (drawer != null)
                drawer.SetPropertyBlock(null);
        }

        void Update()
        {
            if (system == null)
                return;
            ParticleSystem clock = timer != null ? timer : system;
            float now = clock.time - layerStart;

            if (x != null || y != null || z != null || turn != null)
            {
                var shape = system.shape;
                shape.position = basePosition + new Vector3(Evaluate(x, now, 0f), Evaluate(y, now, 0f), Evaluate(z, now, 0f));
                if (turn != null)
                    shape.rotation = (Quaternion.Euler(0f, 0f, Evaluate(turn, now, 0f)) * Quaternion.Euler(baseRotation)).eulerAngles;
            }
            if (emission != null)
            {
                var em = system.emission;
                em.rateOverTimeMultiplier = baseRate * Mathf.Max(0f, Evaluate(emission, now, 1f));
            }
            if (speed != null || size != null)
            {
                var main = system.main;
                if (speed != null)
                    main.startSpeedMultiplier = baseSpeed * Mathf.Max(0f, Evaluate(speed, now, 1f));
                if (size != null)
                    main.startSizeMultiplier = baseSize * Mathf.Max(0f, Evaluate(size, now, 1f));
            }
            if ((opacity != null || glow != null) && drawer != null)
            {
                drawer.GetPropertyBlock(block);
                if (opacity != null)
                    block.SetFloat("_Fade", Mathf.Clamp01(Evaluate(opacity, now, 1f)));
                if (glow != null)
                    block.SetFloat("_Glow", baseGlow * Mathf.Max(0f, Evaluate(glow, now, 1f)));
                drawer.SetPropertyBlock(block);
            }
        }

        static float Bezier(float p0, float p1, float p2, float p3, float s)
        {
            float r = 1f - s;
            return r * r * r * p0 + 3f * r * r * s * p1 + 3f * r * s * s * p2 + s * s * s * p3;
        }

        // The value of a track at a moment, as VFX Forge reads it
        // (vfx/Keyframes.h): held at the ends, then straight, eased or held
        // between keys.
        public static float Evaluate(VFXForgeTrack track, float time, float resting)
        {
            if (track == null || track.keys == null || track.keys.Length == 0)
                return resting;
            var keys = track.keys;
            if (!(time > keys[0].t))
                return keys[0].v;
            if (!(time < keys[keys.Length - 1].t))
                return keys[keys.Length - 1].v;
            int lo = 0, hi = keys.Length - 1;
            while (hi - lo > 1)
            {
                int mid = (lo + hi) / 2;
                if (keys[mid].t <= time) lo = mid; else hi = mid;
            }
            var a = keys[lo];
            var b = keys[hi];
            float dt = b.t - a.t;
            if (a.outMode == 2)
                return a.v;
            if (!(dt > 0f))
                return b.v;
            if (a.outMode == 0 && b.inMode == 0)
                return a.v + (b.v - a.v) * ((time - a.t) / dt);
            float slope = (b.v - a.v) / dt;
            float outSpeed = a.outMode == 1 ? a.outSpeed : slope;
            float outReach = a.outMode == 1 ? a.outInfluence : 1f / 3f;
            float inSpeed = b.inMode == 1 ? b.inSpeed : slope;
            float inReach = b.inMode == 1 ? b.inInfluence : 1f / 3f;
            float x1 = a.t + outReach * dt, y1 = a.v + outSpeed * outReach * dt;
            float x2 = b.t - inReach * dt, y2 = b.v - inSpeed * inReach * dt;
            float s0 = 0f, s1 = 1f;
            for (int i = 0; i < 30; i++)
            {
                float m = 0.5f * (s0 + s1);
                if (Bezier(a.t, x1, x2, b.t, m) < time) s0 = m; else s1 = m;
            }
            return Bezier(a.v, y1, y2, b.v, 0.5f * (s0 + s1));
        }
    }
}

// VFX Forge: camera impacts, a shake and an impact flash, in step with the effect.
//
// VFX Forge works out, when it exports, when in each pass of the effect a
// layer hits (when it starts, or at each burst) and how. This component
// watches the effect's top Particle System and, at those moments, throws
// the camera and lets it settle, and flashes the screen for a few frames,
// with the same formulas VFX Forge's preview uses. It moves the camera only
// by what it added the frame before, so a camera that something else moves
// keeps working. It runs in the game, not only in the editor.
using UnityEngine;

namespace VFXForge
{
    [AddComponentMenu("VFX Forge/Camera Impact")]
    public class VFXForgeImpact : MonoBehaviour
    {
        [Tooltip("The effect's top Particle System: its time says where in the effect we are.")]
        public ParticleSystem timer;
        [Tooltip("The camera to shake and flash. Empty: the main camera.")]
        public Camera targetCamera;
        [Tooltip("How strong the shakes and flashes are, all together. 1 is as made in VFX Forge.")]
        [Range(0f, 2f)] public float strength = 1f;
        public bool loop = true;
        public float duration = 2f;
        public float frameRate = 30f;

        [Header("Each impact")]
        [Tooltip("Seconds into each pass of the effect at which it hits.")]
        public float[] times = new float[0];
        [Tooltip("Units the camera is thrown, at most.")] public float[] shake = new float[0];
        [Tooltip("Seconds the shake takes to settle.")] public float[] shakeTime = new float[0];
        [Tooltip("Shakes a second.")] public float[] shakeSpeed = new float[0];
        [Tooltip("Degrees the camera rolls, at most.")] public float[] shakeTurn = new float[0];
        [Tooltip("How strong the flash is, 0 to 1.")] public float[] flash = new float[0];
        public Color[] flashColor = new Color[0];
        [Tooltip("Frames the flash lasts, at the effect's frame rate.")] public int[] flashFrames = new int[0];
        [Tooltip("Behind the effect (the background flashes) or over everything.")] public bool[] flashBehind = new bool[0];
        [Tooltip("Where each wave of the shakes starts: nine for each impact.")] public float[] phases = new float[0];

        Camera moved;
        Vector3 movedBy;
        Quaternion turnedBy = Quaternion.identity;
        Vector3 leftAt;
        Quaternion leftTurned;
        GameObject flashObject;
        Material flashMaterial;
        Mesh flashMesh;

        // One of the shake's motions: three waves at 1, 1.73 and 2.91 times
        // the speed, weighted 0.6, 0.3 and 0.1.
        static float Wave(float t, float speed, float[] phase, int at)
        {
            const float tau = 6.28318530718f;
            float p0 = at < phase.Length ? phase[at] : 0f;
            float p1 = at + 1 < phase.Length ? phase[at + 1] : 0f;
            float p2 = at + 2 < phase.Length ? phase[at + 2] : 0f;
            return 0.6f * Mathf.Sin(tau * (speed * t + p0)) + 0.3f * Mathf.Sin(tau * (1.73f * speed * t + p1)) +
                   0.1f * Mathf.Sin(tau * (2.91f * speed * t + p2));
        }

        static float At(float[] list, int i, float fallback) { return i < list.Length ? list[i] : fallback; }

        void LateUpdate()
        {
            Camera cam = targetCamera != null ? targetCamera : Camera.main;
            PutBack();
            if (timer == null || cam == null || !timer.isPlaying)
            {
                HideFlash();
                return;
            }

            // The impacts of this pass and, in a loop, the tail of the one before.
            float now = timer.time;
            float x = 0f, y = 0f, roll = 0f, flashStrength = 0f;
            Color color = Color.white;
            bool behind = true;
            int passes = loop ? 2 : 1;
            for (int i = 0; i < times.Length; i++)
            {
                for (int pass = 0; pass < passes; pass++)
                {
                    float local = now + pass * duration - times[i];
                    if (local < 0f)
                        continue;
                    float settle = Mathf.Max(0.01f, At(shakeTime, i, 0.35f));
                    float amount = At(shake, i, 0f);
                    if (amount > 0f && local < settle)
                    {
                        float left = 1f - local / settle;
                        float k = left * left;
                        float speed = At(shakeSpeed, i, 22f);
                        x += amount * k * Wave(local, speed, phases, i * 9);
                        y += amount * k * Wave(local, speed, phases, i * 9 + 3);
                        roll += At(shakeTurn, i, 0f) * k * Wave(local, speed, phases, i * 9 + 6);
                    }
                    float f = At(flash, i, 0f);
                    if (f > 0f)
                    {
                        int frames = Mathf.Max(1, i < flashFrames.Length ? flashFrames[i] : 2);
                        int frame = Mathf.FloorToInt(local * Mathf.Max(1f, frameRate) + 1e-4f);
                        if (frame < frames)
                        {
                            float s = f * (1f - (float)frame / frames);
                            if (s > flashStrength)
                            {
                                flashStrength = s;
                                color = i < flashColor.Length ? flashColor[i] : Color.white;
                                behind = i >= flashBehind.Length || flashBehind[i];
                            }
                        }
                    }
                }
            }

            float scale = Mathf.Abs(transform.lossyScale.x) * strength;
            if (x != 0f || y != 0f || roll != 0f)
            {
                Transform t = cam.transform;
                movedBy = t.right * (x * scale) + t.up * (y * scale);
                turnedBy = Quaternion.Euler(0f, 0f, roll * strength);
                t.position += movedBy;
                t.rotation = t.rotation * turnedBy;
                moved = cam;
                leftAt = t.position;
                leftTurned = t.rotation;
            }
            if (flashStrength * strength > 0f)
                ShowFlash(cam, color, Mathf.Clamp01(flashStrength * strength), behind);
            else
                HideFlash();
        }

        // Takes back last frame's shake, unless something else has placed the camera since.
        void PutBack()
        {
            if (moved == null)
                return;
            Transform t = moved.transform;
            if (t.position == leftAt && t.rotation == leftTurned)
            {
                t.rotation = t.rotation * Quaternion.Inverse(turnedBy);
                t.position -= movedBy;
            }
            moved = null;
            movedBy = Vector3.zero;
            turnedBy = Quaternion.identity;
        }

        void ShowFlash(Camera cam, Color color, float strength01, bool behindEffect)
        {
            if (flashObject == null)
            {
                flashObject = new GameObject("VFX Forge flash");
                flashObject.hideFlags = HideFlags.HideAndDontSave;
                flashMesh = new Mesh();
                flashMesh.vertices = new[] { new Vector3(-0.5f, -0.5f, 0f), new Vector3(0.5f, -0.5f, 0f), new Vector3(0.5f, 0.5f, 0f), new Vector3(-0.5f, 0.5f, 0f) };
                flashMesh.uv = new[] { Vector2.zero, Vector2.right, Vector2.one, Vector2.up };
                flashMesh.triangles = new[] { 0, 2, 1, 0, 3, 2 };
                flashMesh.RecalculateBounds();
                flashObject.AddComponent<MeshFilter>().sharedMesh = flashMesh;
                var renderer = flashObject.AddComponent<MeshRenderer>();
                renderer.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
                renderer.receiveShadows = false;
                flashMaterial = new Material(Shader.Find("Sprites/Default"));
                flashMaterial.hideFlags = HideFlags.HideAndDontSave;
                renderer.sharedMaterial = flashMaterial;
            }
            flashObject.SetActive(true);
            Transform c = cam.transform;
            // Behind: just behind the effect, so its particles draw over the
            // flash. Over: just in front of the camera, over everything.
            float depth = behindEffect
                ? Mathf.Max(cam.nearClipPlane + 0.05f, Vector3.Dot(transform.position - c.position, c.forward) + 0.5f * Mathf.Abs(transform.lossyScale.x))
                : cam.nearClipPlane + 0.02f;
            float high = cam.orthographic ? 2f * cam.orthographicSize : 2f * depth * Mathf.Tan(cam.fieldOfView * 0.5f * Mathf.Deg2Rad);
            flashObject.transform.SetPositionAndRotation(c.position + c.forward * depth, c.rotation);
            flashObject.transform.localScale = new Vector3(high * cam.aspect * 1.05f, high * 1.05f, 1f);
            flashMaterial.renderQueue = behindEffect ? 2999 : 4000;
            flashMaterial.color = new Color(color.r, color.g, color.b, strength01);
        }

        void HideFlash()
        {
            if (flashObject != null)
                flashObject.SetActive(false);
        }

        void OnDisable()
        {
            PutBack();
            HideFlash();
        }

        void OnDestroy()
        {
            if (flashObject != null)
                Destroy(flashObject);
            if (flashMaterial != null)
                Destroy(flashMaterial);
            if (flashMesh != null)
                Destroy(flashMesh);
        }
    }
}

// VFX Forge: distortion particles. They draw no colour of their own: they
// bend the scene behind them, as heat haze (ripples that drift with time)
// or as a lens (bending at the shape's edges, like a shockwave ring). The
// same sums as VFX Forge's preview (vfx/editor/Distortion.h); the lens
// measures the shape's edges with the screen's own slopes.
//
// In URP the scene behind comes from the Opaque Texture (VFX Forge turns it
// on in the project's URP asset); in the Built-in pipeline from a grab of
// the screen. Either way the distortion is drawn just before the other
// particles, so it bends what is behind the effect.
Shader "VFX Forge/Distortion"
{
    Properties
    {
        _MainTex ("Shape picture", 2D) = "white" {}
        _Shape ("Shape", Float) = 0
        _Columns ("Columns in the picture", Float) = 8
        _Rows ("Rows in the picture", Float) = 4
        [Toggle] _Picture ("Use the picture's own see-through parts", Float) = 0
        _Distortion ("Distortion strength", Range(0, 1)) = 0.8
        [Toggle] _Lens ("Lens (bend at the edges) instead of heat haze", Float) = 0
        _MotionAxis ("Streak direction", Float) = 0
    }

    CGINCLUDE
        #include "UnityCG.cginc"

        sampler2D _MainTex;
        float _Shape;
        float _Columns;
        float _Rows;
        float _Picture;
        float _Distortion;
        float _Lens;
        float _MotionAxis;

        struct appdata
        {
            float4 vertex : POSITION;
            float4 color : COLOR;
            float4 uv : TEXCOORD0;
        };

        struct v2f
        {
            float4 pos : SV_POSITION;
            float4 color : COLOR;
            float4 uv : TEXCOORD0;
            float4 screen : TEXCOORD1;
        };

        // How much of the particle covers this point.
        float coverAt(float2 local0)
        {
            if (_Picture > 0.5)
                return tex2D(_MainTex, local0).a;
            float2 local = local0;
            if (_MotionAxis > 0.5)
                local = float2(local.y, 1.0 - local.x);
            local = clamp(local, 0.004, 0.996);
            float s = floor(_Shape + 0.5);
            float column = fmod(s, _Columns);
            float row = floor(s / _Columns);
            float2 uv = float2((column + local.x) / _Columns, 1.0 - (row + 1.0 - local.y) / _Rows);
            return tex2D(_MainTex, uv).a;
        }

        // The bent place to look at, in screen 0..1 (y up), and how much of
        // the particle is here.
        float3 bend(v2f i)
        {
            const float hazeReach = 0.010;
            const float lensReach = 0.06;
            const float lensStep = 0.02;
            float2 suv = i.screen.xy / i.screen.w;
            float aspect = _ScreenParams.x / _ScreenParams.y;
            float g = coverAt(i.uv.xy) * i.color.a * _Distortion;
            float2 push = float2(0.0, 0.0);
            if (_Lens > 0.5)
            {
                // The lens pushes across the shape's edges, by how fast it
                // changes there: the slope, from the screen's own neighbours.
                float dgdu = ddx(g) / max(abs(ddx(suv.x)), 1e-6) * sign(ddx(suv.x) + 1e-9);
                float dgdv = ddy(g) / max(abs(ddy(suv.y)), 1e-6) * sign(ddy(suv.y) + 1e-9);
                push = lensReach * lensStep * float2(dgdu / (aspect * aspect), dgdv);
            }
            else
            {
                // Heat haze: ripples measured in screen heights, rising with time.
                float t = _Time.y;
                float x = suv.x * aspect;
                float y = 1.0 - suv.y;
                float rise = y + 0.35 * t;
                float hx = 0.6 * sin(38.0 * rise + 9.0 * t) + 0.4 * sin(51.0 * x - 7.0 * t);
                float hy = 0.6 * sin(45.0 * x + 11.0 * t) + 0.4 * sin(29.0 * rise - 6.0 * t);
                push = hazeReach * g * float2(hx / aspect, -hy);
            }
            return float3(suv - push, g);
        }

        v2f vert(appdata v)
        {
            v2f o;
            o.pos = UnityObjectToClipPos(v.vertex);
            o.color = v.color;
            o.uv = v.uv;
            o.screen = ComputeScreenPos(o.pos);
            return o;
        }
    ENDCG

    // URP: the scene behind, from the Opaque Texture.
    SubShader
    {
        Tags { "RenderPipeline" = "UniversalPipeline" "Queue" = "Transparent-1" "RenderType" = "Transparent" "IgnoreProjector" = "True" "PreviewType" = "Plane" }
        Blend SrcAlpha OneMinusSrcAlpha
        ZWrite Off
        Cull Off

        Pass
        {
            CGPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            sampler2D _CameraOpaqueTexture;
            fixed4 frag(v2f i) : SV_Target
            {
                float3 b = bend(i);
                return float4(tex2D(_CameraOpaqueTexture, b.xy).rgb, saturate(b.z * 6.0));
            }
            ENDCG
        }
    }

    // Built-in: the scene behind, grabbed from the screen.
    SubShader
    {
        Tags { "Queue" = "Transparent-1" "RenderType" = "Transparent" "IgnoreProjector" = "True" "PreviewType" = "Plane" }
        Blend SrcAlpha OneMinusSrcAlpha
        ZWrite Off
        Cull Off

        GrabPass { "_VFXForgeGrab" }

        Pass
        {
            CGPROGRAM
            #pragma vertex vertGrab
            #pragma fragment frag
            sampler2D _VFXForgeGrab;
            v2f vertGrab(appdata v)
            {
                v2f o = vert(v);
                o.screen = ComputeGrabScreenPos(o.pos);
                return o;
            }
            fixed4 frag(v2f i) : SV_Target
            {
                float3 b = bend(i);
                return float4(tex2D(_VFXForgeGrab, b.xy).rgb, saturate(b.z * 6.0));
            }
            ENDCG
        }
    }
}

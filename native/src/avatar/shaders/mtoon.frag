#version 330 core
// MToon-style toon shading (VRM 0.x and 1.0 variants), unlit, rim light, emission and outline.

in vec3 v_worldPos;
in vec3 v_normal;
in vec2 v_uv;
out vec4 fragColor;

uniform int u_shading; // 0 = MToon 0.x, 1 = MToon 1.0, 2 = unlit
uniform vec4 u_litColor;
uniform bool u_hasLitTex;
uniform sampler2D u_litTex;
uniform vec4 u_litST;
uniform vec3 u_shadeColor;
uniform bool u_hasShadeTex;
uniform sampler2D u_shadeTex;
uniform vec4 u_shadeST;
uniform float u_shadingShift;
uniform float u_shadingToony;
uniform vec3 u_emissive;
uniform bool u_hasEmissiveTex;
uniform sampler2D u_emissiveTex;
uniform vec4 u_emissiveST;
uniform vec3 u_rimColor;
uniform float u_rimPower;
uniform float u_rimLift;
uniform float u_rimLightingMix;
uniform int u_alphaMode; // 0 opaque, 1 mask, 2 blend
uniform float u_alphaCutoff;
uniform float u_indirect;

uniform vec3 u_lightDir;   // towards the light, world space
uniform vec3 u_lightColor;
uniform vec3 u_ambient;
uniform vec3 u_cameraPos;

uniform bool u_outline;
uniform vec3 u_outlineColor;
uniform float u_outlineLightingMix;

vec3 linearToSrgb(vec3 c)
{
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

void main()
{
    vec4 lit = u_litColor;
    if (u_hasLitTex)
        lit *= texture(u_litTex, v_uv * u_litST.zw + u_litST.xy);
    if (u_alphaMode == 1 && lit.a < u_alphaCutoff)
        discard;
    if (u_alphaMode != 2)
        lit.a = 1.0;

    vec3 n = normalize(v_normal);
    if (!gl_FrontFacing)
        n = -n;
    vec3 v = normalize(u_cameraPos - v_worldPos);

    vec3 colour;
    if (u_shading == 2) {
        colour = lit.rgb;
    } else {
        vec3 shade = u_shadeColor;
        if (u_hasShadeTex)
            shade *= texture(u_shadeTex, v_uv * u_shadeST.zw + u_shadeST.xy).rgb;
        float ndl = dot(n, u_lightDir);
        float s;
        if (u_shading == 0) {
            // MToon 0.x: smoothstep(shift, shift + (1 - toony), N.L)
            s = smoothstep(u_shadingShift, u_shadingShift + max(1.0 - u_shadingToony, 1e-4), ndl);
        } else {
            // MToon 1.0: linearstep(-1 + toony, 1 - toony, N.L + shift)
            float lo = -1.0 + u_shadingToony;
            float hi = 1.0 - u_shadingToony;
            s = clamp((ndl + u_shadingShift - lo) / max(hi - lo, 1e-4), 0.0, 1.0);
        }
        colour = mix(shade, lit.rgb, s) * u_lightColor;
        colour += lit.rgb * u_ambient * u_indirect;
        float rim = pow(clamp(1.0 - dot(n, v) + u_rimLift, 0.0, 1.0), max(u_rimPower, 1e-3));
        colour += u_rimColor * rim * mix(vec3(1.0), u_lightColor, u_rimLightingMix);
    }

    vec3 emissive = u_emissive;
    if (u_hasEmissiveTex)
        emissive *= texture(u_emissiveTex, v_uv * u_emissiveST.zw + u_emissiveST.xy).rgb;
    colour += emissive;

    if (u_outline)
        colour = u_outlineColor * mix(vec3(1.0), colour, u_outlineLightingMix);

    fragColor = vec4(linearToSrgb(colour), lit.a);
}

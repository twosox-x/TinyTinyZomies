#version 450
#extension GL_GOOGLE_include_directive : require
// Corpse gas voxel fog rendered at half resolution (gas_volume_half.frag: premultiplied colour + coverage) composited
// into the full-resolution MSAA scene pass (RenderSettings::gasHalfRes). The march itself never reads the scene depth
// (it stops at the sim height field: ground / walls / cars / corpse piles), so the half-res result has no edges at unit
// or corpse silhouettes and a bilinear upsample is exact there; occlusion stays at full resolution: each pixel writes
// the exact depth where its camera ray enters the nearest gas box (what the full-res path rasterises) and the hardware
// depth test (LESS_OR_EQUAL against the scene) hides it behind buildings / units in front of the fog. No halos.
#define FRAME_SET 3
#define GAS_SET 3
#include "frame.glsl"
#include "gas_volume.glsl"
layout(set = 2, binding = 0) uniform sampler2D gasTex;   // premultiplied rgb, a = coverage
layout(std140, set = 3, binding = 2) uniform GasComposite {
    mat4 invViewProj;
    vec4 cp;   // xy full-res target size, z box count
};
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 g = texture(gasTex, gl_FragCoord.xy / cp.xy);
    if (g.a < 0.002) discard;
    vec2 ndc = vec2(gl_FragCoord.x / cp.x * 2.0 - 1.0, 1.0 - gl_FragCoord.y / cp.y * 2.0);
    vec4 wp = invViewProj * vec4(ndc, 0.5, 1.0);
    vec3 ro = camPos.xyz, rd = normalize(wp.xyz / wp.w - ro);
    vec3 inv = 1.0 / (abs(rd) + 1e-6) * sign(rd + 1e-9);
    float best = 1e30;
    int n = int(cp.z);
    for (int i = 0; i < n; ++i) {
        vec3 lo = gLo[i].xyz, hi = gHi[i].xyz;
        // == gas_volume.vert: a box containing the camera / an empty box is not drawn
        if ((all(greaterThan(ro, lo - 0.3)) && all(lessThan(ro, hi + 0.3))) || any(lessThanEqual(hi - lo, vec3(1e-3)))) continue;
        vec3 ta = (lo - ro) * inv, tb = (hi - ro) * inv;
        vec3 mn = min(ta, tb), mx = max(ta, tb);
        float t0 = max(max(max(mn.x, mn.y), mn.z), 0.0), t1 = min(min(mx.x, mx.y), mx.z);
        if (t1 > t0) best = min(best, t0);
    }
    if (best >= 1e29) discard;
    vec4 clip = viewProj * vec4(ro + rd * best, 1.0);
    gl_FragDepth = clamp(clip.z / clip.w, 0.0, 1.0);
    outColor = g;
}

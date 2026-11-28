#version 450
// Baked city geometry (tiles, vehicles, street furniture). Vertex layout = FORMAT.md section 2 (12 bytes):
// SHORT4 (quantised xyz, w = vertex flags: bit 0 body paint), BYTE4 (normal * 127, w = material id).
#extension GL_GOOGLE_include_directive : require
#define FRAME_SET 1
#include "frame.glsl"
layout(location = 0) in ivec4 inPos;
layout(location = 1) in ivec4 inNrm;
layout(std140, set = 1, binding = 1) uniform CityDraw {
    vec4 origin;      // xyz: world (tiles) or model (instances) position of quantised 0
    vec4 qscale;      // x metres per unit in x / z, y in y
    uvec4 mode;       // x: 0 tile, 1 instanced model; y: first instance
    vec4 clampRect;   // deformed props (lab canopies): xz rect of a raised surface (roof footprint)
    vec4 clampH;      // x surface height inside the rect, y outside (street), w 1 = use the rect
};
struct Inst { vec4 pos; vec4 quat; vec4 paint; };   // pos.w kind (0 vehicle, 1 prop); paint.w tint / signal phase
layout(std430, set = 0, binding = 0) readonly buffer Insts { Inst inst[]; };
layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) flat out uint vMat;
layout(location = 3) flat out vec4 vPaint;   // rgb, w = 1 paint this vertex
layout(location = 4) flat out float vPhase;
layout(location = 5) flat out float vDissolve;   // deformed props: 0..1 voxel dissolve (city.frag / city_shadow.frag discard)
layout(location = 6) out vec3 vCell;             // deformed props: undeformed model position in voxel units (inside the face's voxel)
vec3 qrot(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
void main() {
    vec3 p = origin.xyz + vec3(inPos.xyz) * qscale.xyx;
    vec3 n = vec3(inNrm.xyz) * (1.0 / 127.0);
    vMat = uint(inNrm.w) & 255u;
    vPaint = vec4(0.0);
    vPhase = 0.0;
    vDissolve = 0.0;
    vCell = vec3(0.0);
    if (mode.x == 1u) {
        Inst I = inst[mode.y + uint(gl_InstanceIndex)];
        if (I.pos.w > 1.5) {   // deformed prop (parachute canopy, docs/MILITARY_ANIMS.md 2.3): xz radial / y height scale
            // dissolve (2.3.3): pos.w = 2 + 0.9 * d. Voxel id from the quantised position (half-cell units, cells centred on
            // integers): step half a cell inwards along the face normal, so every fragment of a face reads its own voxel.
            // pos.w >= 4: draw-time tint (fortification barricades), no dissolve; floor(pos.w) - 4 = palette index
            vDissolve = I.pos.w > 3.5 ? 0.0 : clamp((I.pos.w - 2.0) / 0.9, 0.0, 1.0);
            if (I.pos.w > 3.5) {
                int ti = int(I.pos.w + 0.01) - 4;
                vPaint = vec4(ti == 1 ? vec3(0.86, 0.72, 0.50) : ti == 2 ? vec3(0.62, 0.65, 0.68) : ti == 4 ? vec3(0.20, 0.15, 0.10)
                            : ti == 5 ? vec3(1.0, 0.86, 0.55) : ti == 6 ? vec3(0.17, 0.15, 0.08) : vec3(0.46, 0.47, 0.48), ti == 5 ? 3.0 : 2.0);   // 1 tan planks, 2 plate grey, 3 steel, 4 dark backing, 5 work light (w 3: emissive), 6 khaki sandbags
            }
            vCell = vec3(inPos.xyz) * 0.5 - n * 0.25 + 0.5;
            vec2 sh = unpackHalf2x16(floatBitsToUint(I.paint.z));   // shear x, z (collapse drift), proportional to height
            p = I.pos.xyz + qrot(I.quat, vec3(p.x * I.paint.x + sh.x * p.y, p.y * I.paint.y, p.z * I.paint.x + sh.y * p.y));
            float g = I.paint.w;   // soft ground clamp (paint.w = surface height, < -1000 off); roof footprint: street outside
            if (clampH.w > 0.5 && g > -1000.0)
                g = (p.x >= clampRect.x && p.x <= clampRect.z && p.z >= clampRect.y && p.z <= clampRect.w) ? clampH.x : clampH.y;
            float x = (p.y - g) / 0.08;
            if (g > -1000.0 && x < 20.0) p.y = g + 0.08 * log(1.0 + exp(x));
            p.y -= 0.06 * vDissolve;   // slight sink while it dissolves
        } else p = I.pos.xyz + qrot(I.quat, p);
        n = qrot(I.quat, n);
        if (I.pos.w > 1.5) {}
        else if (I.pos.w < 0.5) { if ((inPos.w & 1) != 0 && I.paint.w > 0.5) vPaint = vec4(I.paint.rgb, 1.0); }
        else vPhase = I.paint.w;
    }
    vWorld = p;
    vNormal = n;
    gl_Position = viewProj * vec4(p, 1.0);
}

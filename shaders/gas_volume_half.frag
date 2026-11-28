#version 450
#extension GL_GOOGLE_include_directive : require
// Corpse gas voxel fog at half resolution (offscreen RGBA16F: premultiplied colour + coverage), composited into the
// scene pass by gas_composite.frag (RenderSettings::gasHalfRes). See include/gas_volume_frag.glsl.
#define GAS_HALF
#include "gas_volume_frag.glsl"

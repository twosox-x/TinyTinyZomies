#version 450
#extension GL_GOOGLE_include_directive : require
// City surfaces that may discard: voxel dissolve (lab draws) + opened garrison window cutouts. See include/city_frag.glsl.
#define CITY_DISCARD
#include "city_frag.glsl"

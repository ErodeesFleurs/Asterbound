#version 450
// @asterbound:terrain-cache-v1
// @asterbound:bounce-compute-v1
// A patch contains only its own emitter's single bounce, never ambient light.
#ifdef STAR_BOUNCE_COMPUTE
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 0, rgba16f) uniform writeonly image2D bounceOutput;
layout(set = 0, binding = 1) uniform sampler2D materialForeground;
layout(set = 0, binding = 2) uniform sampler2D materialResponse;
layout(set = 0, binding = 3) uniform sampler2D waterEmitters;
layout(push_constant) uniform BounceDispatch {
  float surfaceWorldWidth;
  int waterEmitterCount;
  uint patches;
};
// One lane per exposed face, including a one-tile halo for the tent filter.
shared vec4 incident[100 * 4];
#else
layout(location = 0) out vec4 outColor;
#endif
#define STAR_BOUNCE_PREPASS
#include "surface_receiver.glsl"

ivec2 materialTile(ivec2 p, ivec2 size) {
  // Keep rays continuous across the seam. Only change images for a fetch
  // outside the padded snapshot, and only if the world actually wraps.
  if ((p.x < 0 || p.x >= size.x) && surfaceWorldWidth > 0.0)
    p.x -= int(surfaceWorldWidth * floor(float(p.x) / surfaceWorldWidth));
  return p;
}

vec4 foregroundAt(ivec2 p, ivec2 size) {
  p = materialTile(p, size);
  if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, size)))
    return vec4(0.0, 0.0, 0.0, -3.0);
  return texelFetch(materialForeground, p, 0);
}

bool openCell(ivec2 p, ivec2 size) {
  return foregroundOpen(foregroundAt(p, size).a);
}

// Supercover the segment, including both incident cells at a corner. At the
// twelve-tile range limit even a diagonal crosses fewer than twenty cells.
bool visible(vec2 start, vec2 delta, ivec2 size) {
  ivec2 cell = ivec2(floor(start));
  ivec2 last = ivec2(floor(start + delta));
  ivec2 stepCell = ivec2(sign(delta));
  vec2 stride = 1.0 / max(abs(delta), vec2(1e-6));
  vec2 next = mix(fract(start), 1.0 - fract(start), greaterThan(delta, vec2(0.0))) * stride;
  next = mix(next, vec2(1e6), equal(stepCell, ivec2(0)));
  for (int i = 0; i < 20; ++i) {
    if (all(equal(cell, last))) return true;
    if (abs(next.x - next.y) <= 1e-6) {
      if (!openCell(cell + ivec2(stepCell.x, 0), size) ||
          !openCell(cell + ivec2(0, stepCell.y), size)) return false;
      cell += stepCell;
      next += stride;
    } else if (next.x < next.y) {
      cell.x += stepCell.x;
      next.x += stride.x;
    } else {
      cell.y += stepCell.y;
      next.y += stride.y;
    }
    if (!openCell(cell, size)) return false;
  }
  return false;
}

vec3 directLight(ivec2 tile, ivec2 normal, vec4 material, ivec2 size, vec4 source, int i) {
  vec2 face = vec2(tile) + 0.5 + vec2(normal) * 0.501;
  vec2 delta = emitterDelta(source.xy, face);
  float front = dot(vec2(normal), delta);
  float range = min(source.z, 12.0);
  float d2 = dot(delta, delta);
  if (front <= 0.0 || d2 >= range * range) return vec3(0.0);
  float distanceToLight = sqrt(d2);
  vec4 emission = texelFetch(waterEmitters, ivec2(1, i), 0);
  vec3 beam = texelFetch(waterEmitters, ivec2(2, i), 0).xyz;
  float angular = 1.0 - (1.0 - beam.z) *
      clamp(emission.a * (1.0 + dot(delta / distanceToLight, beam.xy)), 0.0, 1.0);
  if (angular <= 0.0 || !visible(face, delta, size)) return vec3(0.0);
  vec3 diffuse = vec3(0.4);
  if (material.a >= 2.0) {
    float reflectivity = texelFetch(materialResponse, materialTile(tile, size), 0).g;
    diffuse = reflectivity * (1.0 - 0.75 * (material.a - 2.0)) *
              mix(vec3(1.0), exp(-max(material.rgb, vec3(0.0))), 0.35);
  }
  float falloff = 1.0 - distanceToLight / range;
  return emission.rgb * diffuse * (angular * falloff * falloff * front / distanceToLight);
}

const ivec2 directions[4] = ivec2[4](ivec2(1, 0), ivec2(-1, 0),
                                     ivec2(0, 1), ivec2(0, -1));

vec4 donorLight(ivec2 receiver, ivec2 direction, int firstStep, ivec2 size, vec4 source, int i) {
  // Only the first wall can donate, and only from the face we can see.
  for (int stepToWall = firstStep; stepToWall <= 3; ++stepToWall) {
    ivec2 donor = receiver + direction * stepToWall;
    vec4 material = foregroundAt(donor, size);
    if (foregroundOpen(material.a)) continue;
    if (material.a < -2.5) break;
    return vec4(directLight(donor, -direction, material, size, source, i), float(stepToWall));
  }
  return vec4(0.0);
}

// w is the signed distance to the donor (positive for air, negative for
// solids). Four is out of reach but still participates in the tent; zero
// means an unknown or buried face, across which light must never bleed.
vec4 faceLight(ivec2 receiver, int lane, ivec2 size, vec4 source, int i) {
  float geometry = foregroundAt(receiver, size).a;
  if (geometry < -2.5) return vec4(0.0);
  bool solid = !foregroundOpen(geometry);
  ivec2 direction = directions[lane];
  if (solid && !openCell(receiver + direction, size)) return vec4(0.0);
  vec4 donor = donorLight(receiver, direction, solid ? 2 : 1, size, source, i);
  if (donor.w == 0.0) donor.w = 4.0;
  if (solid) donor.w = -donor.w;
  return donor;
}

vec3 attenuate(vec4 face, float along) {
  float travel = abs(face.w) - 0.5 - along;
  if (travel >= 3.0) return vec3(0.0);
  float spread = (1.0 - smoothstep(2.0, 3.0, travel)) / (1.0 + 0.45 * travel);
  return face.rgb * spread;
}

vec4 readFace(ivec2 receiver, int lane, ivec2 size, vec4 source, int i) {
#ifdef STAR_BOUNCE_COMPUTE
  return incident[(receiver.y * 10 + receiver.x) * 4 + lane];
#else
  return faceLight(receiver, lane, size, source, i);
#endif
}

vec3 shade(ivec2 receiver, vec2 local, ivec2 size, vec4 source, int i) {
  vec3 result = vec3(0.0);
  for (int lane = 0; lane < 4; ++lane) {
    ivec2 direction = directions[lane];
    float along = dot(local, vec2(direction));
    // A solid's center and buried half receive no light from this direction.
    vec4 face = readFace(receiver, lane, size, source, i);
    if (face.w == 0.0 || (face.w < 0.0 && along <= 0.0)) continue;
    vec3 light = attenuate(face, along);
    ivec2 tangent = ivec2(-direction.y, direction.x);
    float across = dot(local, vec2(tangent));
    if (across != 0.0) {
      // At the edge the tent is exactly half of each lane. Never blend
      // across a change in occupancy or a break in the exposed surface.
      ivec2 neighbor = receiver + (across < 0.0 ? -tangent : tangent);
      vec4 other = readFace(neighbor, lane, size, source, i);
      if (other.w * face.w > 0.0)
        light = mix(light, attenuate(other, along), 0.5);
    }
    result += light;
  }
  return result * 0.35;
}

#ifdef STAR_BOUNCE_COMPUTE
void main() {
  int i = int((patches >> (2u * gl_WorkGroupID.z)) & 3u);
  vec4 source = i < waterEmitterCount ? texelFetch(waterEmitters, ivec2(0, i), 0) : vec4(0);
  ivec2 size = textureSize(materialForeground, 0);
  ivec2 groupBase = ivec2(gl_WorkGroupID.xy) * 8 - BOUNCE_TILES / 2;
  // Keep the barrier uniform. Even unreachable groups overwrite stale light
  // when an emitter shrinks, but need not trace rays or fill shared memory.
  vec2 low = vec2(groupBase) - fract(source.xy);
  if (source.z > 0.0 && bounceInRange(clamp(vec2(0.0), low, low + 8.0), source.z)) {
    ivec2 origin = ivec2(floor(source.xy)) + groupBase - 1;
    // Trace each incident ray once, not once per sample and adjacent tent.
    for (int j = int(gl_LocalInvocationIndex); j < 400; j += 64) {
      ivec2 cell = ivec2((j / 4) % 10, j / 40);
      incident[j] = faceLight(origin + cell, j % 4, size, source, i);
    }
  }
  barrier();
  ivec2 offset = groupBase + ivec2(gl_LocalInvocationID.xy);
  bool lit = source.z > 0.0 && bounceInRange(vec2(offset) + 0.5 - fract(source.xy), source.z);
  ivec2 receiver = ivec2(gl_LocalInvocationID.xy) + 1;
  ivec2 pixel = ivec2(gl_GlobalInvocationID.xy) * 3 + ivec2(0, i * BOUNCE_PATCH);
  for (int y = 0; y < 3; ++y)
    for (int x = 0; x < 3; ++x) {
      vec2 local = vec2(x - 1, y - 1) * 0.5;
      vec3 color = lit ? shade(receiver, local, size, source, i) : vec3(0.0);
      imageStore(bounceOutput, pixel + ivec2(x, y), vec4(color, 1.0));
    }
}
#else
void main() {
  outColor = vec4(0.0, 0.0, 0.0, 1.0);
  ivec2 pixel = ivec2(gl_FragCoord.xy);
  int i = pixel.y / BOUNCE_PATCH;
  if (i >= waterEmitterCount) return;
  pixel.y %= BOUNCE_PATCH;
  vec4 source = texelFetch(waterEmitters, ivec2(0, i), 0);
  ivec2 offset = pixel / 3 - BOUNCE_TILES / 2;
  if (source.z <= 0.0 || !bounceInRange(vec2(offset) + 0.5 - fract(source.xy), source.z)) return;
  ivec2 receiver = ivec2(floor(source.xy)) + offset;
  outColor.rgb = shade(receiver, vec2(pixel % 3 - 1) * 0.5, textureSize(materialForeground, 0),
                       source, i);
}
#endif

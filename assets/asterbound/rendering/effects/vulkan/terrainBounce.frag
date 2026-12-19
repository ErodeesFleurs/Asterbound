#version 450
// One patch per emitter; two by two texels per tile for the four exposed faces.
// Only the direct irradiance of a face is invariant across receiving fragments.
layout(location = 0) out vec4 outColor;
#define STAR_BOUNCE_PREPASS
#include "surface_receiver.glsl"

bool openCell(ivec2 p, ivec2 size) {
  return all(greaterThanEqual(p, ivec2(0))) && all(lessThan(p, size)) &&
         foregroundOpen(texelFetch(materialForeground, p, 0).a);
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

void main() {
  outColor = vec4(0, 0, 0, 1);
  ivec2 pixel = ivec2(gl_FragCoord.xy);
  int i = pixel.y / BOUNCE_PATCH;
  if (i >= waterEmitterCount) return;
  vec4 source = texelFetch(waterEmitters, ivec2(0, i), 0);
  ivec2 size = textureSize(materialForeground, 0);
  ivec2 origin = bounceOrigin(source.xy, size);
  ivec2 tile = origin + ivec2(pixel.x, pixel.y % BOUNCE_PATCH) / 2;
  if (any(lessThan(tile, ivec2(0))) || any(greaterThanEqual(tile, size))) return;
  vec4 material = texelFetch(materialForeground, tile, 0);
  if (foregroundOpen(material.a) || material.a < -2.5) return;
  ivec2 normal = -BOUNCE_DIRECTIONS[(pixel.x & 1) + 2 * (pixel.y & 1)];
  if (!openCell(tile + normal, size)) return;
  vec2 face = vec2(tile) + 0.5 + vec2(normal) * 0.501;
  vec2 delta = emitterDelta(source.xy, face);
  float front = dot(vec2(normal), delta);
  float range = min(source.z, 12.0);
  float d2 = dot(delta, delta);
  if (front <= 0.0 || range <= 0.0 || d2 >= range * range) return;
  float distanceToLight = sqrt(d2);
  vec4 emission = texelFetch(waterEmitters, ivec2(1, i), 0);
  vec3 beam = texelFetch(waterEmitters, ivec2(2, i), 0).xyz;
  float angular = 1.0 - (1.0 - beam.z) *
      clamp(emission.a * (1.0 + dot(delta / distanceToLight, beam.xy)), 0.0, 1.0);
  if (angular <= 0.0 || !visible(face, delta, size)) return;
  vec3 diffuse = vec3(0.4);
  if (material.a >= 2.0) {
    float reflectivity = texelFetch(materialResponse, tile, 0).g;
    diffuse = reflectivity * (1.0 - 0.75 * (material.a - 2.0)) *
              mix(vec3(1.0), exp(-max(material.rgb, vec3(0.0))), 0.35);
  }
  float falloff = 1.0 - distanceToLight / range;
  outColor.rgb = emission.rgb * diffuse * (angular * falloff * falloff * front / distanceToLight);
}

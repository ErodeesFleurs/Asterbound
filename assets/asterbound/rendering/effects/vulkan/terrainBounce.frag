#version 450
// @asterbound:terrain-cache-v1
// A patch contains only its own emitter's single bounce, never ambient light.
layout(location = 0) out vec4 outColor;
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

vec3 bounceAlong(ivec2 receiver, ivec2 direction, float along, int firstStep,
                 ivec2 size, vec4 source, int i) {
  // Only the first wall can donate, and only from the face we can see.
  for (int stepToWall = firstStep; stepToWall <= 3; ++stepToWall) {
    ivec2 donor = receiver + direction * stepToWall;
    vec4 material = foregroundAt(donor, size);
    if (foregroundOpen(material.a)) continue;
    float travel = float(stepToWall) - 0.5 - along;
    if (material.a < -2.5 || travel >= 3.0) break;
    float spread = (1.0 - smoothstep(2.0, 3.0, travel)) / (1.0 + 0.45 * travel);
    return directLight(donor, -direction, material, size, source, i) * spread;
  }
  return vec3(0.0);
}

void main() {
  outColor = vec4(0.0, 0.0, 0.0, 1.0);
  ivec2 pixel = ivec2(gl_FragCoord.xy);
  int i = pixel.y / BOUNCE_PATCH;
  if (i >= waterEmitterCount) return;
  pixel.y %= BOUNCE_PATCH;
  vec4 source = texelFetch(waterEmitters, ivec2(0, i), 0);
  ivec2 offset = pixel % BOUNCE_TILES - BOUNCE_TILES / 2;
  if (source.z <= 0.0 || !bounceInRange(vec2(offset) + 0.5 - fract(source.xy), source.z)) return;

  ivec2 size = textureSize(materialForeground, 0);
  ivec2 receiver = ivec2(floor(source.xy)) + offset;
  float geometry = foregroundAt(receiver, size).a;
  if (geometry < -2.5) return;
  bool solid = !foregroundOpen(geometry);
  int firstStep = solid ? 2 : 1;
  vec2 local = vec2(pixel / BOUNCE_TILES - 1) * 0.5;
  const ivec2 directions[4] = ivec2[4](ivec2(1, 0), ivec2(-1, 0),
                                       ivec2(0, 1), ivec2(0, -1));
  vec3 result = vec3(0.0);
  for (int lane = 0; lane < 4; ++lane) {
    ivec2 direction = directions[lane];
    float along = dot(local, vec2(direction));
    // A solid's center and buried half receive no light from this direction.
    if (solid && (along <= 0.0 || !openCell(receiver + direction, size))) continue;
    vec3 light = bounceAlong(receiver, direction, along, firstStep, size, source, i);
    ivec2 tangent = ivec2(-direction.y, direction.x);
    float across = dot(local, vec2(tangent));
    if (across != 0.0) {
      // At the edge the tent is exactly half of each lane. Never blend
      // across a change in occupancy or a break in the exposed surface.
      ivec2 neighbor = receiver + (across < 0.0 ? -tangent : tangent);
      float other = foregroundAt(neighbor, size).a;
      if (other >= -2.5 && foregroundOpen(other) != solid &&
          (!solid || openCell(neighbor + direction, size)))
        light = mix(light, bounceAlong(neighbor, direction, along, firstStep, size, source, i), 0.5);
    }
    result += light;
  }
  outColor.rgb = result * 0.35;
}

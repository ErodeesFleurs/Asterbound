// @asterbound:surface-receiver-culling-v1
// Sprite coverage is used only for daylight or active local emitters.
// Shared by the terrain and water effects. Positions, horizons and emitter
// areas are in world tiles; the caster mask is sampled in framebuffer pixels.
bool liquidRectContains(vec2 local, vec4 liquid, vec4 occlusion) {
  float drawLevel = clamp(liquid.r, 0.0, 1.0);
  if (drawLevel <= 0.0) return false;
  if (occlusion.a >= 0.5) {
    // The legacy geometry expands around the tile center in this shape mode.
    vec2 halfSize = vec2(0.5 * drawLevel);
    return all(greaterThanEqual(local, vec2(0.5) - halfSize)) &&
           all(lessThan(local, vec2(0.5) + halfSize));
  }
  return local.x >= 0.0 && local.x < 1.0 && local.y >= 0.0 && local.y < drawLevel;
}

vec2 emitterDelta(vec2 source, vec2 receiver) {
  vec2 delta = source - receiver;
  if (surfaceWorldWidth > 0.0)
    delta.x -= surfaceWorldWidth * floor(delta.x / surfaceWorldWidth + 0.5);
  return delta;
}

bool foregroundOpen(float code) { return code >= -1.0 && code < 2.0; }

// Each emitter stores a contiguous 3x3 block per receiver: the center,
// edge midpoints and corners. Samples on opposite sides of a wall remain
// distinct. The farthest donor face is 2.499 tiles along and one lane across.
const int BOUNCE_TILES = 32;
const int BOUNCE_PATCH = 3 * BOUNCE_TILES;

bool bounceInRange(vec2 centerDelta, float range) {
  float reach = min(range, 12.0) + 3.0;
  return dot(centerDelta, centerDelta) <= reach * reach;
}

int localLightMask(vec2 position, float margin) {
  int mask = 0;
  for (int i = 0; i < min(waterEmitterCount, 4); ++i) {
    vec4 source = texelFetch(waterEmitters, ivec2(0, i), 0);
    vec2 delta = emitterDelta(source.xy, position);
    float limit = min(source.z, 12.0) + margin;
    if (dot(delta, delta) <= limit * limit) mask |= 1 << i;
  }
  return mask;
}

#ifndef STAR_BOUNCE_PREPASS
// Visibility and material transmission are linear energy ratios. Legacy
// multiplies display-encoded pixels, so approximate the transfer with gamma 2.
vec3 diffuseGain(vec3 ratio) {
  return starColorState.x == 0.0 ? sqrt(ratio) : ratio;
}

bool acceptsShadowTap(sampler2D geometryMap, bool materialGeometry, ivec2 tap, ivec2 cell,
                      bool open) {
  if (all(equal(tap, cell))) return true;
  if (all(notEqual(tap, cell)) || any(lessThan(tap, ivec2(0))) ||
      any(greaterThanEqual(tap, textureSize(geometryMap, 0)))) return false;
  vec4 other = texelFetch(geometryMap, tap, 0);
  return open == (materialGeometry ? foregroundOpen(other.a) : other.r < 0.5);
}

// Reconstruct visibility only from samples on the same side of a geometry edge.
// The dry and submerged receivers use the same four taps at the shoreline.
vec3 filteredShadow(sampler2D shadowMap, sampler2D geometryMap, bool materialGeometry,
                    vec2 pixel, ivec2 cell) {
  ivec2 dims = textureSize(shadowMap, 0);
  vec2 stepSize = screenSize / vec2(dims);
  vec2 grid = pixel / stepSize - 0.5;
  ivec2 base = ivec2(floor(grid));
  vec2 f = fract(grid);
  // Compute the two candidate cells per axis once. Clamp in logical screen
  // space before mapping taps into the retained circular shadow target.
  ivec2 lo = clamp(base, ivec2(0), dims - 1);
  ivec2 hi = clamp(base + 1, ivec2(0), dims - 1);
  ivec2 first = ivec2(floor(((vec2(lo) + 0.5) * stepSize - surfaceMapOffset) / surfaceMapScale));
  ivec2 last = ivec2(floor(((vec2(hi) + 0.5) * stepSize - surfaceMapOffset) / surfaceMapScale));
#ifdef STAR_SCROLL_SHADOW
  // @asterbound:shadow-scroll-reader-v1
  lo += ivec2(shadowScroll);
  hi += ivec2(shadowScroll);
  lo -= ivec2(greaterThanEqual(lo, dims)) * dims;
  hi -= ivec2(greaterThanEqual(hi, dims)) * dims;
#endif
  // In the interior all four samples belong to this receiver. Only boundary
  // pixels need the extra geometry reads. Keep the original tap order and
  // normalization, including when clamping duplicates a logical sample.
  vec4 w = vec4(1.0 - f.x, f.x, 1.0 - f.x, f.x) *
           vec4(1.0 - f.y, 1.0 - f.y, f.y, f.y);
  if (any(notEqual(first, cell)) || any(notEqual(last, cell))) {
    vec4 geometry = texelFetch(geometryMap, cell, 0);
    bool open = materialGeometry ? foregroundOpen(geometry.a) : geometry.r < 0.5;
    if (!acceptsShadowTap(geometryMap, materialGeometry, first, cell, open)) w.x = 0.0;
    if (!acceptsShadowTap(geometryMap, materialGeometry, ivec2(last.x, first.y), cell, open)) w.y = 0.0;
    if (!acceptsShadowTap(geometryMap, materialGeometry, ivec2(first.x, last.y), cell, open)) w.z = 0.0;
    if (!acceptsShadowTap(geometryMap, materialGeometry, last, cell, open)) w.w = 0.0;
  }
  float weight = w.x + w.y + w.z + w.w;
  vec3 sum = texelFetch(shadowMap, lo, 0).rgb * w.x
           + texelFetch(shadowMap, ivec2(hi.x, lo.y), 0).rgb * w.y
           + texelFetch(shadowMap, ivec2(lo.x, hi.y), 0).rgb * w.z
           + texelFetch(shadowMap, hi, 0).rgb * w.w;
  return weight > 0.0 ? sum / weight : vec3(1.0);
}

float spriteCoverage(vec2 regionPosition) {
  vec2 pixel = regionPosition * surfaceMapScale;
#ifdef STAR_SHADOW_GRID
  // Snap nearest samples in region space before translating them. Otherwise
  // normalization at the edge of a silhouette can round differently on pan.
  vec2 phase = fract(surfaceMapOffset);
  pixel = shadowGridEnabled ? floor(pixel + phase) + (0.5 - phase) : pixel;
#endif
  pixel += surfaceMapOffset;
  vec2 maskSize = vec2(textureSize(spriteOcclusionMap, 0));
  if (any(lessThan(pixel, vec2(0))) || any(greaterThanEqual(pixel, maskSize))) return 0.0;
  return textureLod(spriteOcclusionMap, pixel / maskSize, 0.0).r;
}

// Traverse exact tile intervals so even a subpixel grazing hit varies
// continuously. A foreground fragment does not cast against its own cell.
float rayVisibility(sampler2D geometryMap, bool materialGeometry, bool skipReceiverCell,
                    vec2 start, vec2 segment, float raySpacing, bool sunlight) {
  ivec2 size = textureSize(geometryMap, 0);
  ivec2 cell = ivec2(floor(start));
  ivec2 stride = ivec2(sign(segment));
  vec2 inv = 1.0 / max(abs(segment), vec2(1e-7));
  vec2 next = mix(fract(start), 1.0 - fract(start), greaterThan(segment, vec2(0))) * inv;
  if (stride.x == 0) next.x = 2.0;
  if (stride.y == 0) next.y = 2.0;
  float entry = 0.0;
  float segmentLength = length(segment);
  float pixelWidth = 1.0 / min(surfaceMapScale.x, surfaceMapScale.y);
  float visibility = 1.0;
  bool insideReceiver = skipReceiverCell;
  for (int i = 0; i < 24; ++i) {
    if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, size))) break;
    float end = min(1.0, min(next.x, next.y));
    if (end > entry) {
      vec4 geometry = texelFetch(geometryMap, cell, 0);
      bool sampleSprite = spriteOcclusionEnabled;
#ifdef STAR_SHADOW_GRID
      // @asterbound:shadow-grid-receiver-v2
      bool solid = shadowGridEnabled ? geometry.r >= 0.5 : !foregroundOpen(geometry.a);
      sampleSprite = sampleSprite && (!shadowGridEnabled || geometry.g > 0.0);
#else
      bool solid = materialGeometry ? !foregroundOpen(geometry.a) : geometry.r >= 0.5;
#endif
      // The light map already attenuates daylight inside the bank. Starting
      // a new shadow at the next tile creates a false seam one tile down.
      // Trace sunlight from the first opening; a nearby lamp must still
      // respect a wall immediately next to its receiver.
      if (insideReceiver) {
        insideReceiver = sunlight && solid;
        solid = false;
      }
      if (solid || sampleSprite) {
        float fade = 1.0 - smoothstep(0.55, 1.0, entry);
        // Fade decreases along the ray. Even an opaque hit farther on
        // cannot darken a ray below this interval's visibility floor.
        float floorVisibility = 1.0 - fade;
        if (visibility <= floorVisibility) break;
        if (solid) {
          // The ray represents a growing slice of the emitter, not a point.
          // Integrate short corner crossings over that slice to avoid steps
          // between the five rays. Keep contact shadows one pixel wide.
          float width = max(pixelWidth, raySpacing * entry);
          float coverage = smoothstep(0.0, width, (end - entry) * segmentLength);
          visibility = min(visibility, 1.0 - coverage * fade);
          if (visibility <= floorVisibility) break;
        }
        if (sampleSprite) {
          float a = spriteCoverage(start + segment * mix(entry, end, 0.25));
          float b = spriteCoverage(start + segment * mix(entry, end, 0.75));
          visibility = min(visibility, 1.0 - max(a, b) * fade);
          if (visibility <= floorVisibility) break;
        }
      }
    }
    if (end >= 1.0) break;
    bvec2 crossAxis = lessThanEqual(next, vec2(end));
    cell += ivec2(crossAxis) * stride;
    next += vec2(crossAxis) * inv;
    entry = end;
  }
  return visibility;
}

#ifdef STAR_SHADOW_GRID
// Inclusive summed occupancy, modulo 2^16. The entire five-ray footprint
// fits inside 16x16 tiles, so a nonempty rectangle cannot wrap to zero.
int blockerPrefix(sampler2D grid, ivec2 p) {
  if (any(lessThan(p, ivec2(0)))) return 0;
  vec2 bytes = texelFetch(grid, p, 0).ba;
  return int(round(dot(bytes, vec2(255.0, 65280.0))));
}

bool emptyRayFan(sampler2D grid, vec2 start, vec2 axis, vec2 span) {
  vec2 endpoint = start + axis;
  // Include both sides of grid lines at a grazing endpoint.
  vec2 extent = abs(span) * 0.8 + 0.001;
  ivec2 lo = ivec2(floor(min(start, endpoint - extent))) - 1;
  ivec2 hi = min(ivec2(floor(max(start, endpoint + extent))), textureSize(grid, 0) - 1);
  int count = blockerPrefix(grid, hi) + blockerPrefix(grid, lo)
            - blockerPrefix(grid, ivec2(lo.x, hi.y)) - blockerPrefix(grid, ivec2(hi.x, lo.y));
  return (count & 65535) == 0;
}
#endif

float areaVisibility(sampler2D geometryMap, bool materialGeometry, bool skipReceiverCell,
                     vec2 start, vec2 direction, float reach, float radius, bool sunlight) {
  vec2 axis = direction * min(reach, 12.0);
  float extent = min(radius, 2.0);
  vec2 span = vec2(-direction.y, direction.x) * extent;
#ifdef STAR_SHADOW_GRID
  if (shadowGridEnabled && emptyRayFan(geometryMap, start, axis, span)) return 1.0;
#endif
  float total = 0.0;
  // Fixed world-space stratification: no per-frame or per-pixel jitter.
  for (int ray = -2; ray <= 2; ++ray)
    total += rayVisibility(geometryMap, materialGeometry, skipReceiverCell,
                           start, axis + span * (0.4 * float(ray)), 0.4 * extent, sunlight);
  return total * 0.2;
}

vec2 receiverDaylightDirection() {
  float lightLength = length(waterShadowDirection);
  return lightLength > 1.0e-4 ? waterShadowDirection / lightLength : vec2(0.0, 1.0);
}

float receiverDaylightVisibility(sampler2D geometryMap, bool materialGeometry,
                                 bool skipReceiverCell, vec2 coordinate, vec2 direction,
                                 float contactOcclusion) {
  float sunOcclusion = waterDaylight > 0.0
      ? waterDaylight * (1.0 - areaVisibility(geometryMap, materialGeometry, skipReceiverCell,
                                            coordinate, direction, 4.0, 1.4, true))
      : 0.0;
  return clamp(1.0 - waterShadowStrength * max(contactOcclusion, sunOcclusion), 0.0, 1.0);
}

vec3 receiverLocalVisibility(sampler2D geometryMap, bool materialGeometry, bool skipReceiverCell,
                             vec2 coordinate, float daylightVisibility, vec3 existing,
                             float multiplier) {
  vec3 incident = vec3(0.0);
  vec3 visible = vec3(0.0);
  for (int i = 0; i < min(waterEmitterCount, 4); ++i) {
    vec4 source = texelFetch(waterEmitters, ivec2(0, i), 0);
    vec2 delta = emitterDelta(source.xy, coordinate);
    float distanceSquared = dot(delta, delta);
    if (distanceSquared >= source.z * source.z) continue;
    vec4 emission = texelFetch(waterEmitters, ivec2(1, i), 0);
    float distanceToLight = sqrt(distanceSquared);
    vec2 direction = delta / max(distanceToLight, 1.0e-5);
    float falloff = 1.0 - smoothstep(0.0, source.z, distanceToLight);
    if (emission.a > 0.0 && distanceToLight > 1.0e-5) {
      vec3 beam = texelFetch(waterEmitters, ivec2(2, i), 0).xyz;
      falloff *= 1.0 - (1.0 - beam.z) *
                       clamp(emission.a * (1.0 + dot(direction, beam.xy)), 0.0, 1.0);
    }
    if (falloff <= 0.0) continue;
    vec3 contribution = emission.rgb * (falloff * multiplier);
    incident += contribution;
    float visibility = 1.0;
    if (distanceToLight > 1.0e-5)
      visibility = mix(1.0, areaVisibility(geometryMap, materialGeometry, skipReceiverCell,
                                           coordinate, direction, distanceToLight, source.w, false),
                       waterShadowStrength);
    visible += contribution * visibility;
  }
  // Replace only the share of the legacy lighting attributable to these
  // emitters. The direct diffuse contribution must never be added twice.
  vec3 share = clamp(incident / max(existing, vec3(1.0)), vec3(0.0), vec3(1.0));
  return mix(vec3(daylightVisibility), visible / max(incident, vec3(1e-5)), share);
}
#endif

#version 450
// @asterbound:surface-pass-culling-v1
// The sprite mask is needed only for direct light. Submerged receivers
// defer only inside the visible liquid geometry.
layout(location = 0) in vec2 fragmentTextureCoordinate;
layout(location = 1) flat in int fragmentTextureIndex;
layout(location = 2) in vec4 fragmentColor;
layout(location = 3) in float fragmentLightMapMultiplier;
layout(location = 4) in vec2 fragmentLightMapCoordinate;
layout(location = 5) in vec2 fragmentScreenCoordinate;
layout(location = 0) out vec4 outColor;
#ifdef STAR_WORLD_EMISSION_OUTPUT
layout(location = 6) flat in int fragmentSpriteEmission;
layout(location = 1) out vec4 outEmission;
#endif

#include "surface_receiver.glsl"

vec4 cubicWeights(float t) {
  float u = 1.0 - t;
  float shape = 1.0 + u * t;
  return vec4(u * u * u / 6.0, 1.0 / 6.0 + 0.5 * u * shape,
              1.0 / 6.0 + 0.5 * t * shape, t * t * t / 6.0);
}

vec3 lightRow(ivec4 x, int y, vec4 w) {
  return (texelFetch(lightMap, ivec2(x.x, y), 0).rgb * w.x
        + texelFetch(lightMap, ivec2(x.y, y), 0).rgb * w.y)
       + (texelFetch(lightMap, ivec2(x.z, y), 0).rgb * w.z
        + texelFetch(lightMap, ivec2(x.w, y), 0).rgb * w.w);
}

vec3 sampleLight(vec2 coord) {
  // Reconstruct the cubic B-spline from texels: folding taps into bilinear
  // samples quantizes the fractional weights in the hardware sampler.
  ivec2 last = textureSize(lightMap, 0) - 1;
  vec2 centered = clamp(coord - 0.5, vec2(-1.0), vec2(last) + 1.0);
  ivec2 base = ivec2(floor(centered));
  vec4 wx = cubicWeights(fract(centered.x));
  vec4 wy = cubicWeights(fract(centered.y));
  ivec4 taps = ivec4(-1, 0, 1, 2);
  ivec4 x = clamp(base.x + taps, 0, last.x);
  ivec4 y = clamp(base.y + taps, 0, last.y);
  vec3 rgb = (lightRow(x, y.x, wx) * wy.x + lightRow(x, y.y, wx) * wy.y)
           + (lightRow(x, y.z, wx) * wy.z + lightRow(x, y.w, wx) * wy.w);

  if (starColorState.x != 0.0) return rgb;
  // Leave the linear range unchanged and soften brighter values toward 2.
  return min(rgb, 2.0 - 1.0 / max(rgb, 1.0));
}

const int BOUNCE_RADIUS = 3;

bool inMaterialMap(ivec2 tile, ivec2 bounds) {
  return all(greaterThanEqual(tile, ivec2(0))) && all(lessThan(tile, bounds));
}

vec4 foregroundAt(ivec2 tile, ivec2 bounds) {
  // Unloaded tiles and points outside the snapshot are closed, not air.
  return inMaterialMap(tile, bounds) ? texelFetch(materialForeground, tile, 0)
                                      : vec4(0.0, 0.0, 0.0, -3.0);
}

vec3 bounceAlong(ivec2 receiver, int lane, float along, int firstStep, ivec2 bounds, int mask) {
  ivec2 direction = BOUNCE_DIRECTIONS[lane];
  // The first foreground wall terminates the ray. It can donate only from its
  // visible face, never from the side facing a lamp in an adjacent chamber.
  for (int distanceToWall = firstStep; distanceToWall <= BOUNCE_RADIUS; ++distanceToWall) {
    ivec2 donor = receiver + direction * distanceToWall;
    vec4 material = foregroundAt(donor, bounds);
    if (foregroundOpen(material.a)) continue;
    if (material.a < -2.5) break;

    vec3 irradiance = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
      if ((mask & (1 << i)) == 0) continue;
      vec2 source = texelFetch(waterEmitters, ivec2(0, i), 0).xy;
      ivec2 origin = bounceOrigin(source, bounds);
      ivec2 tile = donor - origin;
      if (surfaceWorldWidth > 0.0)
        tile.x -= int(surfaceWorldWidth * floor((float(tile.x) - BOUNCE_PATCH / 4.0) /
                                                surfaceWorldWidth + 0.5));
      if (any(lessThan(tile, ivec2(0))) || any(greaterThanEqual(tile, ivec2(BOUNCE_PATCH / 2))))
        continue;
      ivec2 address = tile * 2 + ivec2(lane & 1, (lane >> 1) + BOUNCE_PATCH * i);
      irradiance += texelFetch(bounceMap, address, 0).rgb;
    }
    float travel = float(distanceToWall) - 0.5 - along;
    float spread = (1.0 - smoothstep(2.0, float(BOUNCE_RADIUS), travel)) / (1.0 + 0.45 * travel);
    return irradiance * spread;
  }
  return vec3(0.0);
}

vec3 terrainBounce(vec2 mapCoord, ivec2 receiver, float receiverGeometry, ivec2 bounds) {
  bool solid = !foregroundOpen(receiverGeometry);
  if (receiverGeometry < -2.5 || (solid && materialLayer != 2)) return vec3(0.0);
  // Outside every emitter's range plus the three-tile donor search and
  // adjacent filter lane, no light path can reach this fragment.
  int mask = localLightMask(mapCoord, 4.5);
  if (mask == 0) return vec3(0.0);
  vec2 local = mapCoord - vec2(receiver) - vec2(0.5);
  vec3 result = vec3(0.0);
  for (int i = 0; i < 4; ++i) {
    ivec2 direction = BOUNCE_DIRECTIONS[i];
    float along = dot(local, vec2(direction));
    // Front-facing parts of an exposed solid receive the lobe; the buried
    // half cannot carry it to a different room behind a one-tile partition.
    float facing = solid ? smoothstep(0.0, 0.40, along) : 1.0;
    if (facing <= 0.0) continue;
    if (solid && !foregroundOpen(foregroundAt(receiver + direction, bounds).a)) continue;
    int firstStep = solid ? 2 : 1;
    vec3 lane = bounceAlong(receiver, i, along, firstStep, bounds, mask);
    ivec2 tangent = ivec2(-direction.y, direction.x);
    float across = dot(local, vec2(tangent));
    ivec2 neighbor = receiver + (across < 0.0 ? -tangent : tangent);
    float geometry = foregroundAt(neighbor, bounds).a;
    // World-aligned two-tap tent denoising. Do not blend a neighboring lane
    // across an occupancy edge, including holes in the retained snapshot.
    if (geometry >= -2.5 && foregroundOpen(geometry) != solid &&
        (!solid || foregroundOpen(foregroundAt(neighbor + direction, bounds).a)))
      lane = mix(lane, bounceAlong(neighbor, i, along, firstStep, bounds, mask), abs(across));
    result += facing * lane;
  }
  // Real direct lights seed the single bounce; the legacy (ambient-inclusive)
  // lightMap is never sampled as a source or propagated a second time.
  return result * 0.35;
}

// Optical metadata is a render-side approximation: absorption tints the local
// diffuse term as if the surface had a bounded thickness, it is not a CPU
// light-propagation path. Reflectivity/specularity only exist for tiles whose
// map texel carries metadata (alpha >= 0).
void applyOpticalShading(inout vec4 finalColor, in vec4 texColor, vec3 lighting, bool lit,
                         ivec2 texel, vec4 material) {
  vec4 response = texelFetch(materialResponse, texel, 0);

  // The sprite already contains its diffuse color and painted highlights.
  // Absorption affects only a small transmitted component, not the entire wall.
  vec3 transmission = exp(-max(material.rgb, vec3(0.0)));
  float chromatic = materialLayer == 1 ? response.b : response.a;
  if (chromatic > 0.5) {
    vec3 albedo = texColor.rgb * fragmentColor.rgb;
    transmission *= albedo / max(max(albedo.r, max(albedo.g, albedo.b)), 1e-4);
  }
  vec3 gain = mix(vec3(1.0), transmission, 0.15);

  // Light-map gradients describe illumination, not surface normals. A bounded
  // sheen on the lit texel preserves ink outlines even directly below a lamp.
  float reflectivity = materialLayer == 1 ? response.r : response.g;
  float illumination = dot(lighting, vec3(0.299, 0.587, 0.114));
  float specularity = materialLayer == 2 && material.a >= 2.0 ? material.a - 2.0 : material.a;
  float sheen = lit ? smoothstep(0.45, 1.0, illumination) * reflectivity * specularity : 0.0;
  finalColor.rgb *= gain + 0.08 * sheen;
}

bool terrainDefersToWater(vec2 mapCoord, ivec2 texel, bool foreground) {
  if (!surfaceWaterEnabled || foreground) return false;
  vec4 liquid = texelFetch(liquidMap, texel, 0);
  return liquid.r > 0.0 &&
         liquidRectContains(mapCoord - vec2(texel), liquid, texelFetch(occlusionMap, texel, 0));
}

void main() {
  vec4 texColor;
  if (fragmentTextureIndex == 3) texColor = texture(texture3, fragmentTextureCoordinate);
  else if (fragmentTextureIndex == 2) texColor = texture(texture2, fragmentTextureCoordinate);
  else if (fragmentTextureIndex == 1) texColor = texture(texture1, fragmentTextureCoordinate);
  else texColor = texture(texture0, fragmentTextureCoordinate);
  if (texColor.a <= 0.0) discard;
  vec4 finalColor = texColor * fragmentColor;
#ifdef STAR_WORLD_EMISSION_OUTPUT
  vec3 authoredColor = finalColor.rgb;
#endif
  float finalLightMapMultiplier = fragmentLightMapMultiplier * lightMapMultiplier;
  // UNORM8 samplers can return the adjacent float for the fullbright alpha byte.
  bool emissiveTexel = abs(texColor.a - 254.0 / 255.0) <= 5.9604644775390625e-8;
  if (emissiveTexel) {
    finalColor.a = fragmentColor.a;
  } else {
    bool lit = lightMapEnabled && finalLightMapMultiplier > 0.0;
    vec3 lighting = lit ? sampleLight(fragmentLightMapCoordinate) * finalLightMapMultiplier : vec3(1.0);
    if (enhancedLightingEnabled && materialLayer != 0) {
      vec2 mapCoord = (fragmentScreenCoordinate - surfaceMapOffset) / max(surfaceMapScale, vec2(1e-6));
      ivec2 texel = ivec2(floor(mapCoord));
      ivec2 bounds = textureSize(materialResponse, 0);
      if (inMaterialMap(texel, bounds)) {
        vec4 material = materialLayer == 1 ? texelFetch(materialBackground, texel, 0)
                                            : texelFetch(materialForeground, texel, 0);
        vec3 bounce = vec3(0.0);
        if (lit && terrainBounceEnabled && waterEmitterCount > 0) {
          float geometry = materialLayer == 2 ? material.a : foregroundAt(texel, bounds).a;
          bounce = min(terrainBounce(mapCoord, texel, geometry, bounds) * finalLightMapMultiplier,
                       vec3(0.24));
        }
        bool foreground = materialLayer == 2 && !materialMidground;
        if (lit && terrainShadowEnabled &&
            (waterDaylight > 0.0 || localLightMask(mapCoord, 3.0 / min(surfaceMapScale.x, surfaceMapScale.y)) != 0) &&
            !terrainDefersToWater(mapCoord, texel, foreground)) {
          lighting *= filteredShadow(shadowMap, materialForeground, true, fragmentScreenCoordinate, texel);
        }
        finalColor.rgb *= lighting + bounce;
        if (materialReflectionEnabled && material.a >= 0.0)
          applyOpticalShading(finalColor, texColor, lighting, lit, texel, material);
      } else {
        finalColor.rgb *= lighting;
      }
    } else {
      finalColor.rgb *= lighting;
    }
  }
  outColor = finalColor;
#ifdef STAR_WORLD_EMISSION_OUTPUT
  // Match scene coverage, including occlusion by ordinary foreground pixels.
  bool source = emissiveTexel || fragmentSpriteEmission != 0;
  outEmission = vec4(source ? authoredColor : vec3(0.0), finalColor.a);
#endif
}

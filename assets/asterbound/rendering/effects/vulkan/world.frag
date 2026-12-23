#version 450
// @asterbound:quad-instance-v1
// @asterbound:surface-pass-culling-v1
// @asterbound:optional-optics-v1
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

#define STAR_SCROLL_SHADOW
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

bool inMaterialMap(ivec2 tile, ivec2 bounds) {
  return all(greaterThanEqual(tile, ivec2(0))) && all(lessThan(tile, bounds));
}

vec3 terrainBounce(vec2 mapCoord, ivec2 receiver, float geometry) {
  if (geometry < -2.5 || (materialLayer != 2 && !foregroundOpen(geometry))) return vec3(0.0);

  // Interpolate inside this tile only. The center line separates opposing
  // lobes on solids; edge nodes already include the geometry-aware lane tent.
  vec2 center = vec2(receiver) + 0.5;
  vec2 local = (mapCoord - center) * 2.0;
  vec2 atlasScale = 1.0 / vec2(textureSize(bounceMap, 0));
  vec3 result = vec3(0.0);
  for (int i = 0; i < min(waterEmitterCount, 4); ++i) {
    vec4 source = texelFetch(waterEmitters, ivec2(0, i), 0);
    vec2 delta = emitterDelta(center, source.xy);
    if (!bounceInRange(delta, source.z)) continue;
    // The range check bounds both integer offsets to [-15, 15]. The grid
    // follows world tiles, not the fractional position of a moving light.
    ivec2 offset = ivec2(round(delta + fract(source.xy) - 0.5));
    // local is in [-1,1], so the linear sampler stays between the outer
    // texel centers of this receiver, even at a solid/air boundary.
    ivec2 p = (offset + BOUNCE_TILES / 2) * 3;
    p.y += i * BOUNCE_PATCH;
    result += textureLod(bounceMap, (vec2(p) + 1.5 + local) * atlasScale, 0.0).rgb;
  }
  return result;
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
  finalColor.rgb *= diffuseGain(gain + 0.08 * sheen);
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
    if (enhancedLightingEnabled && materialLayer != 0 &&
        (materialReflectionEnabled || (lit && (terrainBounceEnabled || terrainShadowEnabled)))) {
      vec2 mapCoord = (fragmentScreenCoordinate - surfaceMapOffset) / max(surfaceMapScale, vec2(1e-6));
      ivec2 texel = ivec2(floor(mapCoord));
      ivec2 bounds = textureSize(materialForeground, 0);
      if (inMaterialMap(texel, bounds)) {
        vec3 bounce = vec3(0.0);
        if (lit && terrainBounceEnabled && waterEmitterCount > 0) {
          float geometry = texelFetch(materialForeground, texel, 0).a;
          bounce = min(terrainBounce(mapCoord, texel, geometry) * finalLightMapMultiplier,
                       vec3(0.24));
        }
        bool foreground = materialLayer == 2 && !materialMidground;
        // The shadow pass already writes neutral visibility outside the lights.
        // Do not repeat its per-emitter distance loop on every terrain layer.
        if (lit && terrainShadowEnabled && (waterDaylight > 0.0 || waterEmitterCount > 0) &&
            !terrainDefersToWater(mapCoord, texel, foreground)) {
          vec3 visibility = filteredShadow(shadowMap, materialForeground, true, fragmentScreenCoordinate, texel);
          lighting *= diffuseGain(visibility);
        }
        finalColor.rgb *= lighting + bounce;
        if (materialReflectionEnabled) {
          vec4 material = materialLayer == 1 ? texelFetch(materialBackground, texel, 0)
                                             : texelFetch(materialForeground, texel, 0);
          if (material.a >= 0.0)
            applyOpticalShading(finalColor, texColor, lighting, lit, texel, material);
        }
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

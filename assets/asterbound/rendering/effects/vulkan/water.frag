#version 450
// Water-only post pass inserted at the legacy liquid layer. Geometry and
// optical metadata come from retained CPU maps; framebuffer inputs are already
// in the current working color domain, so this shader never applies an sRGB
// decode or encode.
layout(location = 0) out vec4 outColor;

const float PI = 3.14159265358979323846;
const float WAVE_TIME_PERIOD = 64.0;
const int REFRACTION_TAPS = 3;

float waveNumber(float width, float harmonic) { return 2.0 * PI * harmonic / width; }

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

vec3 sampleLight(vec2 coordinate) {
  if (!lightMapEnabled) return vec3(1.0);
  ivec2 last = textureSize(lightMap, 0) - 1;
  vec2 centered = clamp(coordinate - 0.5, vec2(-1.0), vec2(last) + 1.0);
  ivec2 base = ivec2(floor(centered));
  vec4 wx = cubicWeights(fract(centered.x));
  vec4 wy = cubicWeights(fract(centered.y));
  ivec4 taps = ivec4(-1, 0, 1, 2);
  ivec4 x = clamp(base.x + taps, 0, last.x);
  ivec4 y = clamp(base.y + taps, 0, last.y);
  vec3 rgb = (lightRow(x, y.x, wx) * wy.x + lightRow(x, y.y, wx) * wy.y)
           + (lightRow(x, y.z, wx) * wy.z + lightRow(x, y.w, wx) * wy.w);
  if (starColorState.x != 0.0) return rgb;
  return min(rgb, 2.0 - 1.0 / max(rgb, vec3(1.0)));
}

// Exact legacy fill geometry for a tile. occlusion.a is the CPU-packed shape
// mode: 0 bottom-anchored rect of height drawLevel (full tiles keep A=0), 1
// centered partial square of side drawLevel (RectF::expanded scales around the
// tile center). A centered square with drawLevel==1 is the full rectangle too.
bool liquidRectContains(vec2 local, vec4 liquid, vec4 occlusion) {
  float drawLevel = clamp(liquid.r, 0.0, 1.0);
  if (drawLevel <= 0.0) return false;
  if (occlusion.a >= 0.5) {
    vec2 halfSize = vec2(0.5 * drawLevel);
    vec2 center = vec2(0.5);
    return local.x >= center.x - halfSize.x && local.x < center.x + halfSize.x &&
           local.y >= center.y - halfSize.y && local.y < center.y + halfSize.y;
  }
  return local.x >= 0.0 && local.x < 1.0 && local.y >= 0.0 && local.y < drawLevel;
}

// The shore distance is a per-tile field; interpolate it manually at the
// fragment so contact shadows fade inside a tile instead of banding at tile
// boundaries. Geometry channels remain point-sampled.
float shoreDistanceAt(vec2 coordinate, ivec2 regionSize) {
  vec2 centered = coordinate - vec2(0.5);
  ivec2 base = ivec2(floor(centered));
  vec2 fraction = centered - vec2(base);
  if (base.x < 0 || base.y < 0 || base.x + 1 >= regionSize.x ||
      base.y + 1 >= regionSize.y) {
    ivec2 nearest = clamp(ivec2(floor(coordinate)), ivec2(0), regionSize - ivec2(1));
    return texelFetch(liquidMap, nearest, 0).a;
  }
  float d00 = texelFetch(liquidMap, base, 0).a;
  float d10 = texelFetch(liquidMap, base + ivec2(1, 0), 0).a;
  float d01 = texelFetch(liquidMap, base + ivec2(0, 1), 0).a;
  float d11 = texelFetch(liquidMap, base + ivec2(1, 1), 0).a;
  return mix(mix(d00, d10, fraction.x), mix(d01, d11, fraction.x), fraction.y);
}

float spriteCoverage(vec2 regionPosition) {
  vec2 pixel = surfaceMapOffset + regionPosition * surfaceMapScale;
  if (any(lessThan(pixel, vec2(0))) || any(greaterThanEqual(pixel, screenSize))) return 0.0;
  return textureLod(spriteOcclusionMap, pixel / screenSize, 0.0).r;
}

// Traverse exact tile intervals instead of quantizing the ray into sample steps.
// Both the finite horizon and sub-pixel grazing hits fade continuously.
float rayVisibility(vec2 start, vec2 segment) {
  ivec2 size = textureSize(occlusionMap, 0);
  ivec2 cell = ivec2(floor(start));
  ivec2 stride = ivec2(sign(segment));
  vec2 inv = 1.0 / max(abs(segment), vec2(1e-7));
  vec2 next = mix(fract(start), 1.0 - fract(start), greaterThan(segment, vec2(0))) * inv;
  if (stride.x == 0) next.x = 2.0;
  if (stride.y == 0) next.y = 2.0;
  float entry = 0.0;
  float lengthInPixels = length(segment * surfaceMapScale);
  float visibility = 1.0;
  for (int i = 0; i < 24; ++i) {
    if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, size))) break;
    float end = min(1.0, min(next.x, next.y));
    if (texelFetch(occlusionMap, cell, 0).r >= 0.5) {
      float coverage = clamp((end - entry) * lengthInPixels, 0.0, 1.0);
      visibility = min(visibility, 1.0 - coverage * (1.0 - smoothstep(0.55, 1.0, entry)));
      if (visibility <= 0.0) break;
    }
    if (spriteOcclusionEnabled && end > entry) {
      // Sample alpha inside each interval, not the entity's rectangle or the
      // color of the finished screen. Keep opacity independent of ray length.
      float a = spriteCoverage(start + segment * mix(entry, end, 0.25));
      float b = spriteCoverage(start + segment * mix(entry, end, 0.75));
      visibility = min(visibility, 1.0 - max(a, b) * (1.0 - smoothstep(0.55, 1.0, entry)));
    }
    if (end >= 1.0) break;
    bvec2 crossAxis = lessThanEqual(next, vec2(end));
    cell += ivec2(crossAxis) * stride;
    next += vec2(crossAxis) * inv;
    entry = end;
  }
  return visibility;
}

float areaVisibility(vec2 start, vec2 direction, float reach, float radius) {
  vec2 axis = direction * min(reach, 12.0);
  vec2 span = vec2(-direction.y, direction.x) * min(radius, 2.0);
  float total = 0.0;
  // Fixed stratification in world space, not randomized per frame or pixel.
  for (int ray = -2; ray <= 2; ++ray)
    total += rayVisibility(start, axis + span * (0.4 * float(ray)));
  return total * 0.2;
}

vec3 localDirectLight(vec2 regionCoordinate, out vec3 incident) {
  vec3 visible = vec3(0.0);
  incident = vec3(0.0);
  for (int i = 0; i < min(waterEmitterCount, 4); ++i) {
    vec4 source = texelFetch(waterEmitters, ivec2(0, i), 0);
    vec2 delta = source.xy - regionCoordinate;
    if (surfaceWorldWidth > 0.0)
      delta.x -= surfaceWorldWidth * floor(delta.x / surfaceWorldWidth + 0.5);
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
    vec3 contribution = emission.rgb * (falloff * lightMapMultiplier);
    incident += contribution;
    float visibility = 1.0;
    if (distanceToLight > 1.0e-5)
      visibility = mix(1.0, areaVisibility(regionCoordinate, direction, distanceToLight, source.w),
                       waterShadowStrength);
    visible += contribution * visibility;
  }
  return visible;
}

void main() {
  ivec2 pixel = ivec2(floor(gl_FragCoord.xy));

  vec4 original = texelFetch(sceneWithWater, pixel, 0);
  vec2 scale = max(surfaceMapScale, vec2(1.0e-4));
  vec2 regionCoordinate = (gl_FragCoord.xy - surfaceMapOffset) / scale;
  ivec2 regionSize = textureSize(liquidMap, 0);
  ivec2 tile = ivec2(floor(regionCoordinate));
  bool insideRegion =
      all(greaterThanEqual(tile, ivec2(0))) && all(lessThan(tile, regionSize));
  if (!insideRegion) {
    outColor = vec4(original.rgb, 1.0);
    return;
  }

  vec4 liquid = texelFetch(liquidMap, tile, 0);
  vec2 local = regionCoordinate - vec2(tile);
  if (liquid.r <= 0.0 ||
      !liquidRectContains(local, liquid, texelFetch(occlusionMap, tile, 0))) {
    outColor = vec4(original.rgb, 1.0);
    return;
  }

  vec4 optics = texelFetch(liquidOptics, tile, 0);
  vec4 occlusion = texelFetch(occlusionMap, tile, 0);
  float occluder = clamp(occlusion.x, 0.0, 1.0);
  float roughness = clamp(occlusion.z, 0.0, 1.0);
  float shore = shoreDistanceAt(regionCoordinate, regionSize);

  // This is a side-on orthographic view: the screen center is not an eye
  // moving above or below the waterline when the player pans the camera.
  float surfaceY = liquid.g;
  bool surfaceKnown = surfaceY >= 0.0;
  bool surfaceAbove = surfaceKnown && surfaceY >= regionCoordinate.y;
  bool surfaceOnRegion = surfaceKnown && surfaceY <= float(regionSize.y);
  bool surfaceValid = surfaceAbove && surfaceOnRegion;

  // Beer-Lambert depth. An unknown/sealed/off-region surface uses a bounded
  // thickness derived from the local shore distance instead of inventing a
  // surface outside the snapshot.
  float depthTiles;
  if (surfaceAbove && surfaceOnRegion) depthTiles = max(surfaceY - regionCoordinate.y, 0.0);
  else depthTiles = clamp(shore, 0.5, 4.0);
  vec3 absorption = max(optics.rgb, vec3(0.0));
  vec3 transmittance = exp(-absorption * depthTiles);

  // World-anchored waves: spatial frequencies are integer harmonics of the
  // wrapping geometry width, and time frequencies are integer harmonics of the
  // 64-second presentation period. Both survive wrap-around without a seam.
  float width = surfaceWorldWidth > 1.0 ? surfaceWorldWidth : 1024.0;
  float wrappedX = mod(mod(surfaceMapOrigin.x, width) + regionCoordinate.x, width);
  float baseHarmonic = max(1.0, floor(width / 6.0 + 0.5));
  float harmonic1 = baseHarmonic;
  float harmonic2 = 2.0 * baseHarmonic + 1.0;
  float harmonic3 = 3.0 * baseHarmonic + 2.0;
  float timeAngular = 2.0 * PI / WAVE_TIME_PERIOD;
  float phase1 = waveNumber(width, harmonic1) * wrappedX + timeAngular * waterTime + 0.7;
  float phase2 = waveNumber(width, harmonic2) * wrappedX - timeAngular * 2.0 * waterTime + 2.1;
  float phase3 = waveNumber(width, harmonic3) * wrappedX + timeAngular * 3.0 * waterTime + 4.3;
  float slope = 0.12 * waveNumber(width, harmonic1) * cos(phase1)
              + 0.035 * waveNumber(width, harmonic2) * cos(phase2)
              + 0.014 * waveNumber(width, harmonic3) * cos(phase3);
  slope = clamp(slope, -0.5, 0.5);
  vec2 normal = normalize(vec2(-slope, 1.0));

  // Refraction samples the pre-water scene at a bounded offset and adds only
  // the delta to the already tinted liquid, preserving the legacy liquid
  // texture and color. Every candidate must stay in the same liquid geometry.
  vec3 beforeAtSource = texelFetch(sceneBeforeWater, pixel, 0).rgb;
  float refractionStrength = clamp(occlusion.y, 0.0, 1.0) * max(waterRefractionStrength, 0.0);
  refractionStrength *= smoothstep(0.0, 1.5, shore);
  vec2 refractionTiles = vec2(normal.x, normal.y - 1.0)
                       * vec2(1.0, 0.25) * refractionStrength;
  float refractionLength = length(refractionTiles);
  if (refractionLength > 0.45) refractionTiles *= 0.45 / refractionLength;
  vec2 refractionOffset = refractionTiles * scale;

  vec3 refractedDelta = vec3(0.0);
  if (refractionLength > 1.0e-6) {
    ivec2 sceneSize = textureSize(sceneBeforeWater, 0);
    for (int attempt = 0; attempt < REFRACTION_TAPS; ++attempt) {
      vec2 candidateScreen = gl_FragCoord.xy + refractionOffset;
      ivec2 candidatePixel = ivec2(floor(candidateScreen));
      bool inViewport = all(greaterThanEqual(candidatePixel, ivec2(0))) &&
                        all(lessThan(candidatePixel, ivec2(screenSize))) &&
                        all(lessThan(candidatePixel, sceneSize));
      if (inViewport) {
        // Validate the pixel center that texelFetch will actually read, not the
        // unrounded offset. This keeps bilinear footprints from bleeding a
        // neighbouring solid or different liquid into the water.
        vec2 candidateCoordinate =
            (vec2(candidatePixel) + 0.5 - surfaceMapOffset) / scale;
        ivec2 candidateTile = ivec2(floor(candidateCoordinate));
        bool candidateInRegion = all(greaterThanEqual(candidateTile, ivec2(0))) &&
                                 all(lessThan(candidateTile, regionSize));
        if (candidateInRegion) {
          vec4 candidateLiquid = texelFetch(liquidMap, candidateTile, 0);
          vec4 candidateOcclusion = texelFetch(occlusionMap, candidateTile, 0);
          bool sameLiquid = abs(candidateLiquid.b - liquid.b) < 0.001;
          bool candidateSolid = candidateOcclusion.r >= 0.5;
          if (candidateLiquid.r > 0.0 && sameLiquid && !candidateSolid &&
              liquidRectContains(candidateCoordinate - vec2(candidateTile), candidateLiquid,
                                 candidateOcclusion)) {
            refractedDelta = texelFetch(sceneBeforeWater, candidatePixel, 0).rgb - beforeAtSource;
            break;
          }
        }
      }
      refractionOffset *= 0.5;
    }
  }

  vec3 refracted = max(vec3(0.0), original.rgb + 0.35 * refractedDelta);
  refracted *= transmittance;

  // Screen-space 2D planar reflection mirrored around this column's open
  // surface. Unknown, sealed, off-region, or occluded surfaces do
  // not sample the reflection target at all.
  float reflectionWeight = 0.0;
  vec3 reflectionColor = vec3(0.0);
  vec2 viewDirection = vec2(0.0, 1.0);
  float reflectivity = clamp(optics.a, 0.0, 1.0);
  if (waterReflectionStrength > 0.0 && reflectivity > 0.0 && surfaceValid && occluder < 0.5) {
    float shoreFade = smoothstep(0.0, 1.0, shore);
    // Preserve the underwater scene. Even a perfectly reflective liquid
    // should not paint an opaque second character all the way to the bottom.
    float weight = 0.35 * reflectivity * clamp(waterReflectionStrength, 0.0, 1.0)
                 * shoreFade * exp2(-depthTiles);
    float surfaceScreenY = surfaceMapOffset.y + surfaceY * scale.y;
    vec2 mirroredScreen = vec2(gl_FragCoord.x, 2.0 * surfaceScreenY - gl_FragCoord.y);
    mirroredScreen.x += normal.x * min(depthTiles, 2.0) * scale.x;
    bool inViewport = mirroredScreen.x >= 0.0 && mirroredScreen.y >= 0.0 &&
                      mirroredScreen.x < screenSize.x && mirroredScreen.y < screenSize.y;
    if (inViewport && weight > 0.0) {
      // Fade toward capture boundaries; a hard in/out switch would pop at the
      // edge because the mirrored scene has no data beyond the viewport.
      float edgePixels = min(min(mirroredScreen.x, screenSize.x - mirroredScreen.x),
                             min(mirroredScreen.y, screenSize.y - mirroredScreen.y));
      float edgeTiles = edgePixels / max(min(scale.x, scale.y), 1.0e-4);
      float edgeFade = smoothstep(0.0, 2.0, edgeTiles);
      if (edgeFade > 0.0) {
        reflectionColor = textureLod(reflectionScene, mirroredScreen / screenSize, 0.0).rgb;
        reflectionWeight = weight * edgeFade;
      }
    }
  }

  // Light direction is also the occluder-ray direction. Fixed bounds keep the
  // visibility search cheap and prevent reading outside the snapshot.
  vec2 lightDelta = waterShadowDirection;
  float lightLength = length(lightDelta);
  vec2 lightDirection = lightLength > 1.0e-4 ? lightDelta / lightLength : vec2(0.0, 1.0);
  float visibility = 1.0;
  if (waterShadowStrength > 0.0) {
    float shoreShadow = 1.0 - smoothstep(0.0, 2.0, shore);
    float sunOcclusion = waterDaylight > 0.0
        ? waterDaylight * (1.0 - areaVisibility(regionCoordinate, lightDirection, 4.0, 1.4))
        : 0.0;
    float shadow = max(shoreShadow * 0.30, sunOcclusion);
    visibility = clamp(1.0 - waterShadowStrength * shadow, 0.0, 1.0);
  }
  vec3 directVisibility = vec3(visibility);
  if (waterEmitterCount > 0 && waterShadowStrength > 0.0 && lightMapEnabled) {
    vec3 incident;
    vec3 visible = localDirectLight(regionCoordinate, incident);
    vec3 existing = sampleLight((gl_FragCoord.xy - lightMapOffset) /
                                max(lightMapScale, vec2(1e-4))) * lightMapMultiplier;
    // Replace only the share attributable to these emitters; never add their
    // unshadowed diffuse irradiance a second time to the captured scene.
    vec3 share = clamp(incident / max(existing, vec3(1.0)), vec3(0.0), vec3(1.0));
    directVisibility = mix(directVisibility, visible / max(incident, vec3(1e-5)), share);
  }
  refracted *= directVisibility;

  vec3 color = mix(refracted, reflectionColor, reflectionWeight);
  if (waterSpecularStrength > 0.0 && surfaceValid && occluder < 0.5) {
    vec3 lightColor = lightMapEnabled
                          ? sampleLight((gl_FragCoord.xy - lightMapOffset) /
                                        max(lightMapScale, vec2(1.0e-4))) *
                                lightMapMultiplier
                          : vec3(1.0);
    vec2 reflectedLight = reflect(-lightDirection, normal);
    float specularAngle = clamp(dot(reflectedLight, viewDirection), 0.0, 1.0);
    float shininess = exp2(mix(8.0, 2.0, roughness));
    float surfaceFade = 1.0 - smoothstep(0.0, 1.0, depthTiles);
    float specular = pow(specularAngle, shininess) * waterSpecularStrength * visibility *
                     surfaceFade;
    color += lightColor * (0.10 * specular);
  }
  outColor = vec4(color, 1.0);
}

#version 450
// @asterbound:terrain-cache-v1
// @asterbound:shadow-grid-v1
#define STAR_SHADOW_GRID
layout(location = 0) out vec4 outColor;
#include "surface_receiver.glsl"

void main() {
  // The target rounds down at odd resolutions; address the actual viewport.
  // @asterbound:shadow-scroll-writer-v1
  vec2 logical = gl_FragCoord.xy - shadowScroll;
  logical += vec2(lessThan(logical, vec2(0.0))) * screenSize;
  // Compute the pitch before scaling the coordinate: integer-aligned
  // translations must hit the same point in the material and light maps.
  vec2 pixel = logical * (surfaceScreenSize / screenSize);
  vec2 coordinate = (pixel - surfaceMapOffset) / surfaceMapScale;
  ivec2 cell = ivec2(floor(coordinate));
  ivec2 size = textureSize(materialForeground, 0);
  outColor = vec4(1.0);
  if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, size))) return;
  bool local = localLightMask(coordinate, 0.0) != 0;
  if (!local && waterDaylight <= 0.0) return;
  // The receiver never occludes itself: the first cell is either open or
  // a solid whose own contribution would be skipped.
  vec2 sun = receiverDaylightDirection();
  float daylight = receiverDaylightVisibility(materialForeground, true, true, coordinate, sun, 0.0);
  // The light map already contains diffuse skylight and terrain attenuation.
  // Only the direct share casts a second shadow, less at grazing incidence.
  float directShare = 0.30 + 0.25 * max(sun.y, 0.0);
  daylight = mix(1.0, daylight, directShare);
  outColor.rgb = vec3(daylight);
  if (local) {
    vec2 uv = (pixel - lightMapOffset) / (lightMapScale * vec2(textureSize(lightMap, 0)));
    vec3 light = textureLod(lightMap, uv, 0.0).rgb;
    if (starColorState.x == 0.0) light = min(light, 2.0 - 1.0 / max(light, vec3(1.0)));
    outColor.rgb = receiverLocalVisibility(materialForeground, true, true, coordinate,
                                          daylight, light * lightMapMultiplier, lightMapMultiplier);
  }
}

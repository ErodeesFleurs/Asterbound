#version 450
// @asterbound:terrain-cache-v1
layout(location = 0) out vec4 outColor;
#include "surface_receiver.glsl"

void main() {
  // The target rounds down at odd resolutions; address the actual viewport.
  vec2 pixel = gl_FragCoord.xy * surfaceScreenSize / screenSize;
  vec2 coordinate = (pixel - surfaceMapOffset) / surfaceMapScale;
  ivec2 cell = ivec2(floor(coordinate));
  ivec2 size = textureSize(materialForeground, 0);
  outColor = vec4(1.0);
  if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, size))) return;
  bool local = localLightMask(coordinate, 0.0) != 0;
  if (!local && waterDaylight <= 0.0) return;
  bool solid = !foregroundOpen(texelFetch(materialForeground, cell, 0).a);
  float daylight = receiverDaylightVisibility(materialForeground, true, solid, coordinate,
                                               receiverDaylightDirection(), 0.0);
  outColor.rgb = vec3(daylight);
  if (local) {
    vec2 uv = (pixel - lightMapOffset) / (lightMapScale * vec2(textureSize(lightMap, 0)));
    vec3 light = textureLod(lightMap, uv, 0.0).rgb;
    if (starColorState.x == 0.0) light = min(light, 2.0 - 1.0 / max(light, vec3(1.0)));
    outColor.rgb = receiverLocalVisibility(materialForeground, true, solid, coordinate,
                                          daylight, light * lightMapMultiplier, lightMapMultiplier);
  }
}

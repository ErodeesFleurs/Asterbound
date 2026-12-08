#version 450
layout(location = 0) in vec2 fragmentTextureCoordinate;
layout(location = 1) flat in int fragmentTextureIndex;
layout(location = 2) in vec4 fragmentColor;
layout(location = 3) in float fragmentLightMapMultiplier;
layout(location = 4) in vec2 fragmentLightMapCoordinate;
layout(location = 5) in vec2 fragmentScreenCoordinate;
layout(location = 0) out vec4 outColor;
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

// Optical metadata is a render-side approximation: absorption tints the local
// diffuse term as if the surface had a bounded thickness, it is not a CPU
// light-propagation path. Reflectivity/specularity only exist for tiles whose
// map texel carries metadata (alpha >= 0).
void applyOpticalShading(inout vec4 finalColor, in vec4 texColor, vec3 lighting, bool lit) {
  vec2 scale = max(surfaceMapScale, vec2(1e-6));
  vec2 mapCoord = (fragmentScreenCoordinate - surfaceMapOffset) / scale;
  ivec2 texel = ivec2(floor(mapCoord));
  ivec2 bounds = textureSize(materialResponse, 0);
  if (texel.x < 0 || texel.y < 0 || texel.x >= bounds.x || texel.y >= bounds.y) return;

  vec4 material = materialLayer == 1 ? texelFetch(materialBackground, texel, 0)
                                      : texelFetch(materialForeground, texel, 0);
  if (material.a < 0.0) return;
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
  float sheen = lit ? smoothstep(0.45, 1.0, illumination) * reflectivity * material.a : 0.0;
  finalColor.rgb *= gain + 0.08 * sheen;
}

void main() {
  vec4 texColor;
  if (fragmentTextureIndex == 3) texColor = texture(texture3, fragmentTextureCoordinate);
  else if (fragmentTextureIndex == 2) texColor = texture(texture2, fragmentTextureCoordinate);
  else if (fragmentTextureIndex == 1) texColor = texture(texture1, fragmentTextureCoordinate);
  else texColor = texture(texture0, fragmentTextureCoordinate);
  if (texColor.a <= 0.0) discard;
  vec4 finalColor = texColor * fragmentColor;
  float finalLightMapMultiplier = fragmentLightMapMultiplier * lightMapMultiplier;
  // UNORM8 samplers can return the adjacent float for the fullbright alpha byte.
  if (abs(texColor.a - 254.0 / 255.0) <= 5.9604644775390625e-8) {
    finalColor.a = fragmentColor.a;
  } else {
    bool lit = lightMapEnabled && finalLightMapMultiplier > 0.0;
    vec3 lighting = lit ? sampleLight(fragmentLightMapCoordinate) * finalLightMapMultiplier : vec3(1.0);
    finalColor.rgb *= lighting;
    if (enhancedLightingEnabled && materialLayer != 0)
      applyOpticalShading(finalColor, texColor, lighting, lit);
  }
  outColor = finalColor;
}

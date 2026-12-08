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

  // Absorption is always per-channel Beer-Lambert for the local transmitted
  // term. Chromatic transmission additionally filters that light through the
  // rendered albedo hue (normalized so it is a tint, not an extra albedo
  // multiply); this is still local shading, not colored global illumination.
  vec3 absorption = max(material.rgb, vec3(0.0));
  vec3 transmission = exp(-absorption);
  vec3 albedo = texColor.rgb * fragmentColor.rgb;
  vec3 transmittedLight = lighting * transmission;
  float chromatic = materialLayer == 1 ? response.b : response.a;
  if (chromatic > 0.5) {
    vec3 tint = albedo / max(dot(albedo, vec3(1.0 / 3.0)), 1e-4);
    transmittedLight *= clamp(tint, vec3(0.0), vec3(4.0));
  }
  vec3 litColor = albedo * lighting;
  vec3 shaded = albedo * transmittedLight;

  float reflectivity = clamp(materialLayer == 1 ? response.r : response.g, 0.0, 1.0);
  float specular = 0.0;
  if (lit && material.a > 0.0) {
    // Local geometric highlight from the actual light-map gradient in light
    // map texel coordinates, not from texture brightness.
    vec3 luminance = vec3(0.299, 0.587, 0.114);
    vec3 left = sampleLight(fragmentLightMapCoordinate - vec2(1.0, 0.0));
    vec3 right = sampleLight(fragmentLightMapCoordinate + vec2(1.0, 0.0));
    vec3 down = sampleLight(fragmentLightMapCoordinate - vec2(0.0, 1.0));
    vec3 up = sampleLight(fragmentLightMapCoordinate + vec2(0.0, 1.0));
    vec2 gradient = vec2(dot(right - left, luminance), dot(up - down, luminance));
    float slope = length(gradient);
    vec3 normal = normalize(vec3(-gradient * 2.0, 1.0));
    vec3 halfDir = normalize(normalize(vec3(-0.35, 0.65, 0.68)) + vec3(0.0, 0.0, 1.0));
    float shininess = mix(8.0, 64.0, clamp(material.a, 0.0, 1.0));
    specular = pow(max(dot(normal, halfDir), 0.0), shininess) *
               smoothstep(0.0, 0.02, slope) * material.a * (0.2 + 0.8 * reflectivity);
  }

  vec3 specularColor = lighting * specular;
  vec3 bounce = litColor * (reflectivity * 0.06);
  finalColor.rgb = shaded + specularColor + bounce;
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

#version 140

uniform sampler2D texture0;
uniform sampler2D texture1;
uniform sampler2D texture2;
uniform sampler2D texture3;
uniform bool lightMapEnabled;
uniform sampler2D lightMap;
uniform vec2 lightMapSize;
uniform float lightMapMultiplier;

in vec2 fragmentTextureCoordinate;
flat in int fragmentTextureIndex;
in vec4 fragmentColor;
in float fragmentLightMapMultiplier;
in vec2 fragmentLightMapCoordinate;

out vec4 outColor;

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
  ivec2 last = ivec2(lightMapSize) - 1;
  vec2 centered = clamp(coord - 0.5, vec2(-1.0), vec2(last) + 1.0);
  ivec2 base = ivec2(floor(centered));
  vec4 wx = cubicWeights(fract(centered.x));
  vec4 wy = cubicWeights(fract(centered.y));
  ivec4 taps = ivec4(-1, 0, 1, 2);
  ivec4 x = clamp(base.x + taps, 0, last.x);
  ivec4 y = clamp(base.y + taps, 0, last.y);
  vec3 rgb = (lightRow(x, y.x, wx) * wy.x + lightRow(x, y.y, wx) * wy.y)
           + (lightRow(x, y.z, wx) * wy.z + lightRow(x, y.w, wx) * wy.w);

  // Leave the linear range unchanged and soften brighter values toward 2.
  return min(rgb, 2.0 - 1.0 / max(rgb, 1.0));
}

void main() {
  vec4 texColor;
  if (fragmentTextureIndex == 3)
    texColor = texture(texture3, fragmentTextureCoordinate);
  else if (fragmentTextureIndex == 2)
    texColor = texture(texture2, fragmentTextureCoordinate);
  else if (fragmentTextureIndex == 1)
    texColor = texture(texture1, fragmentTextureCoordinate);
  else
    texColor = texture(texture0, fragmentTextureCoordinate);

  if (texColor.a <= 0.0)
    discard;

  vec4 finalColor = texColor * fragmentColor;
  float finalLightMapMultiplier = fragmentLightMapMultiplier * lightMapMultiplier;
  // UNORM8 samplers can return the adjacent float for the fullbright alpha byte.
  if (abs(texColor.a - 254.0 / 255.0) <= 5.9604644775390625e-8)
    finalColor.a = fragmentColor.a;
  else if (lightMapEnabled && finalLightMapMultiplier > 0.0)
    finalColor.rgb *= sampleLight(fragmentLightMapCoordinate) * finalLightMapMultiplier;
  outColor = finalColor;
}

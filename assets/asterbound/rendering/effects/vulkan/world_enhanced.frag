#version 450
layout(location = 0) in vec2 fragmentTextureCoordinate;
layout(location = 1) flat in int fragmentTextureIndex;
layout(location = 2) in vec4 fragmentColor;
layout(location = 3) in float fragmentLightMapMultiplier;
layout(location = 4) in vec2 fragmentLightMapCoordinate;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D texture0;
layout(set = 0, binding = 1) uniform sampler2D texture1;
layout(set = 0, binding = 2) uniform sampler2D texture2;
layout(set = 0, binding = 3) uniform sampler2D texture3;
layout(set = 0, binding = 4) uniform sampler2D lightMap;

layout(set = 1, binding = 0) uniform Parameters {
  bool lightMapEnabled;
  vec2 lightMapScale;
  vec2 lightMapOffset;
  float lightMapMultiplier;
  bool vertexRounding;
  // Enhanced lighting parameters
  bool enhancedLightingEnabled;
  float specularStrength;
  float reflectivityBoost;
} params;

layout(set = 2, binding = 0) uniform ColorState {
  vec4 starColorState;
};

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
  return min(rgb, 2.0 - 1.0 / max(rgb, 1.0));
}

// Enhanced lighting: simple specular highlight approximation
vec3 applyEnhancedLighting(vec3 baseColor, vec3 lighting, vec2 texCoord) {
  // Estimate surface normal from texture brightness gradient
  vec2 texelSize = 1.0 / vec2(textureSize(lightMap, 0));
  float dx = length(sampleLight(fragmentLightMapCoordinate + vec2(texelSize.x, 0.0)) 
                  - sampleLight(fragmentLightMapCoordinate - vec2(texelSize.x, 0.0)));
  float dy = length(sampleLight(fragmentLightMapCoordinate + vec2(0.0, texelSize.y))
                  - sampleLight(fragmentLightMapCoordinate - vec2(0.0, texelSize.y)));
  
  // Gradient magnitude as specular proxy
  float gradient = sqrt(dx * dx + dy * dy);
  float specular = pow(gradient * 2.0, 2.5) * params.specularStrength;
  
  // Boost reflectivity for bright materials (glass, crystal, metal)
  float brightness = dot(baseColor, vec3(0.299, 0.587, 0.114));
  float reflectivity = mix(1.0, 1.0 + params.reflectivityBoost, brightness);
  
  // Combine: base * light * reflectivity + specular highlight
  vec3 diffuse = baseColor * lighting * reflectivity;
  vec3 highlight = lighting * specular;
  
  return diffuse + highlight;
}

void main() {
  vec4 texColor;
  if (fragmentTextureIndex == 3) texColor = texture(texture3, fragmentTextureCoordinate);
  else if (fragmentTextureIndex == 2) texColor = texture(texture2, fragmentTextureCoordinate);
  else if (fragmentTextureIndex == 1) texColor = texture(texture1, fragmentTextureCoordinate);
  else texColor = texture(texture0, fragmentTextureCoordinate);
  
  if (texColor.a <= 0.0) discard;
  
  vec4 finalColor = texColor * fragmentColor;
  float finalLightMapMultiplier = fragmentLightMapMultiplier * params.lightMapMultiplier;
  
  // Fullbright alpha handling
  if (abs(texColor.a - 254.0 / 255.0) <= 5.9604644775390625e-8) {
    finalColor.a = fragmentColor.a;
  } 
  else if (params.lightMapEnabled && finalLightMapMultiplier > 0.0) {
    vec3 lighting = sampleLight(fragmentLightMapCoordinate);
    
    if (params.enhancedLightingEnabled) {
      finalColor.rgb *= applyEnhancedLighting(finalColor.rgb, lighting, fragmentTextureCoordinate);
    } else {
      finalColor.rgb *= lighting * finalLightMapMultiplier;
    }
  }
  
  outColor = finalColor;
}

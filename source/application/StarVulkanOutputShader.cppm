module;

namespace Star::vulkan_shaders {
// Scene output and final HDR10 encoding, also compiled by renderer regression tests.
inline constexpr char OUTPUT_FRAGMENT[] = R"GLSL(#version 450
layout(location=0) in vec2 fragmentTextureCoordinate;
layout(location=0) out vec4 outColor;

vec3 mapScene(vec3 rgb, float ceiling) {
  // Compute chroma before adding the green anchor so close channel values
  // do not disappear when the scene luma is large.
  vec2 chroma = rgb.rb - rgb.gg;
  precise float lumaOffset = fma(0.2126, chroma.x, 0.0722 * chroma.y);
  float y = rgb.g + lumaOffset;
  float knee = min(1.0, ceiling * 0.75);
  precise float mapped = y;
  float remaining = ceiling - y;
  float scale = 1.0;
  if (y > knee) {
    float headroom = ceiling - knee;
    float excess = y - knee;
    float denominator = headroom + excess;
    mapped = fma(headroom, excess / denominator, knee);
    // Keep the distance to the ceiling even when mapped rounds to the ceiling.
    remaining = headroom * (headroom / denominator);
    scale = mapped / y;
  }

  // Bring out-of-gamut highlights toward the mapped luma, measuring the
  // chroma span in scene space instead of subtracting rounded output values.
  float span = max(0.0, max(chroma.x, chroma.y)) - lumaOffset;
  if (span * scale > remaining) {
    precise vec3 desaturated = fma((vec3(chroma.x, 0.0, chroma.y) - lumaOffset) / span, vec3(remaining), vec3(mapped));
    return desaturated;
  }
  return rgb * scale;
}

vec3 encodePq(vec3 linear709, float paperWhite) {
  const mat3 to2020 = mat3(0.6274038959, 0.0690972894, 0.0163914389,
                           0.3292830384, 0.9195403951, 0.0880133079,
                           0.0433130657, 0.0113623156, 0.8955952532);
  const float m1 = 2610.0 / 16384.0;
  const float m2 = 2523.0 / 32.0;
  const float c3 = 2392.0 / 128.0;
  vec3 linear2020 = (to2020 * linear709) * (paperWhite / 10000.0);
  vec3 p = pow(clamp(linear2020, 0.0, 1.0), vec3(m1));
  // ST2084: c2 - c3 = 1 - c1 = 21/128. Express the ratio as a
  // decrement from one, rather than rounding two nearly equal terms.
  vec3 loss = ((21.0 / 128.0) * (1.0 - p)) / (1.0 + c3 * p);
  precise vec3 base = 1.0 - loss;
  precise vec3 roundedLoss = 1.0 - base;
  // Compensate the rounding of 1 - loss before the large PQ exponent.
  vec3 logBase = mix(-loss * 1.4426950408889634,
      log2(base) * (loss / max(roundedLoss, 5.9604644775390625e-8)), greaterThan(roundedLoss, vec3(0.0)));
  return exp2(m2 * logBase);
}

void main() {
  vec4 c = texture(texture0, fragmentTextureCoordinate);
  vec3 rgb = max(c.rgb, vec3(0.0));
  if (starOutput.w == 1.0) {
    rgb = mapScene(rgb * exp2(starOutput.x), starOutput.z);
    if (starOutput.y == 1.0) rgb = starLinearToSrgb(rgb);
  } else if (starOutput.w == 2.0) {
    rgb = encodePq(rgb, starOutput.y);
  }
  outColor = vec4(rgb, c.a);
}
)GLSL";
}  // namespace Star::vulkan_shaders

export module star.vulkan_output_shader;

export namespace Star::vulkan_shaders {
using ::Star::vulkan_shaders::OUTPUT_FRAGMENT;
}

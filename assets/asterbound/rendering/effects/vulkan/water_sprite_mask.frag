#version 450
// @asterbound:terrain-cache-v1
layout(location = 0) in vec2 fragmentTextureCoordinate;
layout(location = 1) flat in int fragmentTextureIndex;
layout(location = 2) in float fragmentOpacity;
layout(location = 0) out vec4 fragColor;

void main() {
  float opacity = fragmentTextureIndex == 3 ? texture(texture3, fragmentTextureCoordinate).a
                : fragmentTextureIndex == 2 ? texture(texture2, fragmentTextureCoordinate).a
                : fragmentTextureIndex == 1 ? texture(texture1, fragmentTextureCoordinate).a
                : texture(texture0, fragmentTextureCoordinate).a;
  // The target clears to black. Source-over blending unions sprite coverage in red.
  fragColor = vec4(1.0, 0.0, 0.0, opacity * fragmentOpacity);
}

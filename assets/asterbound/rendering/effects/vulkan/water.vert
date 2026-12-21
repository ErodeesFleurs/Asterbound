#version 450
// @asterbound:terrain-cache-v1
// @asterbound:surface-pass-culling-v1
// @asterbound:bounce-compute-v1
// Full-target coverage: this pass is addressed in screen pixels, so the water
// transform must not shift or shake the quad relative to gl_FragCoord.
layout(location = 0) in vec2 vertexPosition;
void main() {
  gl_Position = vec4(vertexPosition / screenSize * 2.0 - 1.0, 0.0, 1.0);
}

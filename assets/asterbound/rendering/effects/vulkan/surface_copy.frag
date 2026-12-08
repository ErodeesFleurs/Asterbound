#version 450
layout(location = 0) out vec4 outputColor;
// Scene copies happen on effect selection, before any geometry is submitted.
void main() {
  outputColor = vec4(0.0);
}

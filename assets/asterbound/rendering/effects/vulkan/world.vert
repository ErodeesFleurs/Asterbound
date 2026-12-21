#version 450
// @asterbound:surface-pass-culling-v1
// Uniforms and samplers are generated from the final effect configuration.
#ifndef STAR_QUAD_INSTANCE
layout(location = 0) in vec2 vertexPosition;
layout(location = 1) in vec2 vertexTextureCoordinate;
layout(location = 2) in vec4 vertexColor;
layout(location = 3) in int vertexData;
#endif
layout(location = 0) out vec2 fragmentTextureCoordinate;
layout(location = 1) flat out int fragmentTextureIndex;
layout(location = 2) out vec4 fragmentColor;
layout(location = 3) out float fragmentLightMapMultiplier;
layout(location = 4) out vec2 fragmentLightMapCoordinate;
layout(location = 5) out vec2 fragmentScreenCoordinate;
#ifdef STAR_WORLD_EMISSION_OUTPUT
layout(location = 6) flat out int fragmentSpriteEmission;
#endif
void main() {
  vec2 screenPosition = (vertexTransform * vec3(vertexPosition, 1.0)).xy;
  if (vertexRounding) {
    if (((vertexData >> 3) & 1) == 1) screenPosition.x = round(screenPosition.x);
    if (((vertexData >> 4) & 1) == 1) screenPosition.y = round(screenPosition.y);
  }
  fragmentScreenCoordinate = screenPosition;
  fragmentLightMapMultiplier = float((vertexData >> 2) & 1);
#ifdef STAR_WORLD_EMISSION_OUTPUT
  fragmentSpriteEmission = (vertexData >> 5) & 1;
#endif
  int index = vertexData & 3;
  fragmentLightMapCoordinate = (screenPosition - lightMapOffset) / lightMapScale;
  vec2 size = index == 3 ? textureSize3 : index == 2 ? textureSize2 : index == 1 ? textureSize1 : textureSize0;
  fragmentTextureCoordinate = vertexTextureCoordinate / size;
  fragmentTextureIndex = index;
  fragmentColor = starVertexColor(vertexColor);
  vec2 halfScreen = screenSize * 0.5;
  gl_Position = vec4((screenPosition - halfScreen) / halfScreen, 0.0, 1.0);
}

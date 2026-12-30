#version 330 core

layout (location = 0) in vec3 vertex_position;

out vec3 vs_position;
out vec4 vs_clipSpace;

uniform mat4 ModelMatrix;
uniform mat4 ViewMatrix;
uniform mat4 ProjectionMatrix;

void main()
{
    vec4 worldPos = ModelMatrix * vec4(vertex_position, 1.0);
    vs_position = worldPos.xyz;
    vs_clipSpace = ProjectionMatrix * ViewMatrix * worldPos;
    gl_Position = vs_clipSpace;
}

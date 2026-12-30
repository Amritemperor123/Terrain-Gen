#version 330 core

layout (location = 0) in vec3 vertex_position;
layout (location = 1) in vec3 vertex_color;
layout (location = 2) in vec3 vertex_normal;
layout (location = 3) in vec2 vertex_texcoord;

out vec3 vs_position;
out vec3 vs_color;
out vec3 vs_normal;
out vec2 vs_texcoord;
out vec4 vs_lightSpacePos;

uniform mat4 ModelMatrix;
uniform mat4 ViewMatrix;
uniform mat4 ProjectionMatrix;
uniform mat4 LightSpaceMatrix;
uniform vec4 ClipPlane;

void main()
{
    vec4 worldPos = ModelMatrix * vec4(vertex_position, 1.0);
    gl_ClipDistance[0] = dot(worldPos, ClipPlane);

    vs_position = worldPos.xyz;
    vs_color = vertex_color;
    vs_normal = mat3(transpose(inverse(ModelMatrix))) * vertex_normal;
    vs_texcoord = vertex_texcoord;
    vs_lightSpacePos = LightSpaceMatrix * worldPos;

    gl_Position = ProjectionMatrix * ViewMatrix * worldPos;
}

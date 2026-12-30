#version 330 core

in vec2 vTexCoord;
out vec4 fs_color;

uniform sampler2D ImageTex;
uniform int Horizontal;

const float weights[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);

void main()
{
    vec2 texOffset = 1.0 / textureSize(ImageTex, 0);
    vec3 result = texture(ImageTex, vTexCoord).rgb * weights[0];

    vec2 dir = (Horizontal != 0) ? vec2(texOffset.x, 0.0) : vec2(0.0, texOffset.y);
    for (int i = 1; i < 5; ++i)
    {
        vec2 off = dir * float(i) * 1.5;
        result += texture(ImageTex, vTexCoord + off).rgb * weights[i];
        result += texture(ImageTex, vTexCoord - off).rgb * weights[i];
    }

    fs_color = vec4(result, 1.0);
}

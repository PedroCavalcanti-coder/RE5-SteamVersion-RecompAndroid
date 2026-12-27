#version 450
layout(push_constant) uniform P { vec4 t[4]; vec2 texel; ivec2 size; float k; float lod; int mode; } p;
layout(location = 0) out vec2 uv[4];
void main()
{
    vec2 c = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);   // tira de 4 vertices; o pixel i tem o centro em i + 0,5
    vec2 px = c * vec2(p.size) - 0.5;
    for (int n = 0; n < 4; n++) uv[n] = p.t[n].xz + p.t[n].yw * px;
    gl_Position = vec4(c * 2.0 - 1.0, 0.0, 1.0);
}

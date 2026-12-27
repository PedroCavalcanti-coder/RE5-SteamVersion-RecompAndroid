#version 450
// Os dois shaders de pixel do jogo, instrucao por instrucao (referencia do teste de igualdade).
layout(location = 0) in vec2 uv; layout(location = 0) out vec4 oC0; layout(set = 0, binding = 0) uniform sampler2D s0;
layout(push_constant) uniform P { vec4 uv; ivec2 size; float lod; float scale; int mode; } p;
void main()
{
    vec4 r0, r1;
    r0 = textureLod(s0, uv, p.lod);
    if (p.mode == 0) { oC0 = r0; return; }
    r0.xyz = r0.xyw + vec3(-0.517647088, -0.509803951, -0.5);
    r0.xyz = r0.xzy + r0.xzy;
    r0.x = r0.y * r0.x;
    r0.y = r0.x * -r0.x + 1.0;
    r0.y = r0.z * -r0.z + r0.y;
    r1.xy = r0.xz * p.scale;
    r0.x = inversesqrt(abs(r0.y));
    r1.z = 1.0 / r0.x;
    r0.x = dot(r1.xyz, r1.xyz);
    r0.x = inversesqrt(abs(r0.x));
    r0.xy = r1.yx * r0.x;
    oC0.yw = r0.xy * 0.5 + 0.5;
    oC0.xz = vec2(1.0);
}

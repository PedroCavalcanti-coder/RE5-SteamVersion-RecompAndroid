#version 450
layout(push_constant) uniform P { vec4 d0, dx, dy, axis; ivec2 size; float lod, weight, step_, power; int mode; } p;
layout(location=0) out vec3 d;
void main(){ vec2 q=vec2(gl_VertexIndex&1,gl_VertexIndex>>1), s=vec2(p.size);
  // d0 e a direcao no centro do pixel 0: o canto do quad fica meio pixel antes
  d=p.d0.xyz+p.dx.xyz*(q.x*s.x-0.5)+p.dy.xyz*(q.y*s.y-0.5); gl_Position=vec4(q*2.0-1.0,0,1); }

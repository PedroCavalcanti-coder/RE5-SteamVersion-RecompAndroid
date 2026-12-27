#version 450
// PS 5E74CCE2 e 90E88E7A do jogo, instrucao por instrucao (referencia do teste de igualdade).
layout(location=0) in vec3 v0; layout(location=0) out vec4 oC0; layout(set=0,binding=0) uniform samplerCube s0; layout(set=0,binding=2) uniform samplerCube s1;
layout(push_constant) uniform P { vec4 d0, dx, dy, axis; ivec2 size; float lod, weight, step_, power; int mode; } p;
void main(){
  vec4 r0,r1,r2,r3,r4,r5,r6; vec4 c0=p.axis;
  if(p.mode==2){ r0.xyz=v0; r1=textureLod(s1,r0.xyz,p.lod); r0=textureLod(s0,r0.xyz,p.lod); r1=r1-r0; oC0=p.weight*r1+r0; return; }
  r0.xyz=v0*inversesqrt(dot(v0,v0)); r1.xyz=r0.zxy*c0.yzx; r1.xyz=r0.yzx*c0.zxy-r1.xyz; r2.xyz=r1.xyz*inversesqrt(dot(r1.xyz,r1.xyz));
  r1.xyz=r2.xyz*p.step_; r1.xyz=r1.xyz*-4.0+r0.xyz; r4=vec4(0); r5.xyz=r1.xyz; r0.w=0.0;
  for(int k=0;k<9;k++){ r6=textureLod(s0,r5.xyz,p.lod); r1.w=r6.w-0.003921568859368563; r2.w=1.0/r6.w; r1.w=r1.w>=0.0?r2.w:255.0; r3.xyz=r6.xyz*r1.w;
    r6.xyz=r5.xyz*inversesqrt(dot(r5.xyz,r5.xyz)); r1.w=dot(r6.xyz,r0.xyz); r2.w=pow(abs(r1.w),p.power); r4.xyz=r3.xyz*r2.w+r4.xyz; r0.w=r0.w+r2.w; r5.xyz=r2.xyz*p.step_+r5.xyz; }
  r0.x=1.0/r0.w; r0.xyz=r4.xyz*r0.x; r0.w=1.0; r1.xy=max(r0.xy,r0.zw); r0.w=max(r1.x,r1.y); r0.w=1.0/r0.w; oC0.xyz=r0.xyz*r0.w; oC0.w=r0.w; }

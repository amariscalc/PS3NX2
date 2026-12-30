#version 450
// SPDX-License-Identifier: MIT
// Edge adaptive upscaling, the algorithm AMD published as EASU in FidelityFX Super Resolution 1 (MIT license).
// The same arithmetic as source/upscale.c, which is its reference in the tests.
#ifndef TEXTURE
#define TEXTURE 2
#endif
layout(set=0,binding=0,std140) uniform Block { vec4 size; vec4 more; }; // source width and height, output width and height; sharpness
layout(set=0,binding=TEXTURE) uniform sampler2D source;
layout(location=0) out vec4 color;
vec3 texel(ivec2 p) { return texelFetch(source,clamp(p,ivec2(0),ivec2(size.xy)-1),0).rgb; }
float luma(vec3 c) { return c.b*.5+c.r*.5+c.g; }
void direction(inout vec3 e,float weight,float a,float b,float c,float d,float f) {
    float dc=d-c,cb=c-b,x=d-b,lx=max(abs(dc),abs(cb));
    e.x+=x*weight; lx=lx>0?clamp(abs(x)/lx,0.,1.):0.; e.z+=lx*lx*weight;
    float ec=f-c,ca=c-a,y=f-a,ly=max(abs(ec),abs(ca));
    e.y+=y*weight; ly=ly>0?clamp(abs(y)/ly,0.,1.):0.; e.z+=ly*ly*weight;
}
void main() {
    const ivec2 tap[12]=ivec2[12](ivec2(0,-1),ivec2(1,-1),ivec2(-1,1),ivec2(0,1),ivec2(0,0),ivec2(-1,0),ivec2(1,1),ivec2(2,1),ivec2(2,0),ivec2(1,0),ivec2(1,2),ivec2(0,2));
    vec2 p=gl_FragCoord.xy*(size.xy/size.zw)-.5,base=floor(p); p-=base;
    vec3 t[12]; float l[12],least=1e9,most=-1e9;
    for (int k=0;k<12;k++) { t[k]=texel(ivec2(base)+tap[k]); l[k]=luma(t[k]); least=min(least,l[k]); most=max(most,l[k]); }
    // b c i j f e k l h g o n
    if (most-least<6./255.) { color=vec4(mix(mix(t[4],t[9],p.x),mix(t[3],t[6],p.x),p.y),1); return; }
    vec3 e=vec3(0);
    direction(e,(1-p.x)*(1-p.y),l[0],l[5],l[4],l[9],l[3]);
    direction(e,p.x*(1-p.y),l[1],l[4],l[9],l[8],l[6]);
    direction(e,(1-p.x)*p.y,l[4],l[2],l[3],l[6],l[11]);
    direction(e,p.x*p.y,l[9],l[3],l[6],l[7],l[10]);
    float r=dot(e.xy,e.xy);
    if (r<1./32768.) { r=1; e.x=1; } else r=inversesqrt(r);
    e.xy*=r;
    float len=e.z*.5; len*=len;
    float stretch=dot(e.xy,e.xy)/max(abs(e.x),abs(e.y));
    float ax=1+(stretch-1)*len,ay=1-.5*len,lobe=.5+(.21-.5)*len,limit=1/lobe,total=0;
    vec3 sum=vec3(0);
    for (int k=0;k<12;k++) {
        vec2 d=vec2(tap[k])-p,v=vec2((d.x*e.x+d.y*e.y)*ax,(-d.x*e.y+d.y*e.x)*ay);
        float q=min(dot(v,v),limit),wb=.4*q-1,wa=lobe*q-1;
        wb*=wb; wa*=wa; wb=1.5625*wb-.5625;
        sum+=t[k]*(wb*wa); total+=wb*wa;
    }
    vec3 low=min(min(t[4],t[9]),min(t[3],t[6])),high=max(max(t[4],t[9]),max(t[3],t[6]));
    color=vec4(clamp(sum/total,low,high),1);
}

#version 450
// SPDX-License-Identifier: MIT
// Contrast adaptive sharpening, the algorithm AMD published as RCAS in FidelityFX Super Resolution 1 (MIT license).
#ifndef TEXTURE
#define TEXTURE 2
#endif
layout(set=0,binding=0,std140) uniform Block { vec4 size; vec4 more; };
layout(set=0,binding=TEXTURE) uniform sampler2D source;
layout(location=0) out vec4 color;
vec3 texel(ivec2 p) { return texelFetch(source,clamp(p,ivec2(0),ivec2(size.xy)-1),0).rgb; }
void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec3 b=texel(p+ivec2(0,-1)),d=texel(p+ivec2(-1,0)),e=texel(p),f=texel(p+ivec2(1,0)),h=texel(p+ivec2(0,1));
    vec3 low=min(min(b,d),min(f,h)),high=max(max(b,d),max(f,h));
    vec3 hit=max(-min(low,e)/(4*high+1e-6),(1-max(high,e))/(4*low-4-1e-6));
    float lobe=max(-(.25-1./16.),min(max(hit.r,max(hit.g,hit.b)),0.))*more.x;
    color=vec4((lobe*(b+d+f+h)+e)/(4*lobe+1),1);
}

#version 460
layout(location=0) out vec3 tint;
const vec2 pos[3] = vec2[](vec2(0,0.74),vec2(-0.49,-0.65),vec2(0.49,-0.65));
const vec3 colors[3] = vec3[](vec3(0.12,1,1),vec3(0.45,0.25,1),vec3(1,0.19,0.45));
void main() {
    gl_Position = vec4(pos[gl_VertexID],0,1);
    tint = colors[gl_VertexID];
}

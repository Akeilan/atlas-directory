#version 330 core
// The ground: one big square that follows the eye.
layout(location=0) in vec2 p; uniform mat4 vp; uniform vec3 eye; out vec3 wpos;
void main(){ wpos = vec3(p.x*2000.0 + eye.x, -0.02, p.y*2000.0 + eye.z); gl_Position = vp*vec4(wpos,1); }

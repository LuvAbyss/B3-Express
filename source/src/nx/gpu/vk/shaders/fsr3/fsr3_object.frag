/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* A moving object's motion vectors over the camera's (fsr3_mv.comp): from this pixel towards where the object's point
   was a frame ago (prevpos.c), in UV and without either frame's jitter. k: 2 / size in pixels, then this frame's
   jitter less the last one's, in NDC */
#version 450
layout(location = 15) in vec4 was;
layout(location = 0) out vec2 mv;
layout(push_constant) uniform P { layout(offset = 16) vec4 k; } p;
void main() {
    if (was.w <= 0.0) discard;
    vec2 then = was.xy / was.w, ndc = vec2(gl_FragCoord.x * p.k.x - 1.0, 1.0 - gl_FragCoord.y * p.k.y);
    mv = 0.5 * vec2(then.x - ndc.x + p.k.z, ndc.y - then.y - p.k.w);
}

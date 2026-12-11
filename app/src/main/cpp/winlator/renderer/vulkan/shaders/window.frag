#version 450
#extension GL_GOOGLE_include_directive : require
layout(binding = 0) uniform sampler2D texSampler;
layout(push_constant) uniform PC {
    float ndcX0;
    float ndcY0;
    float ndcX1;
    float ndcY1;
    int   useTexAlpha;
    int   effectId;
    float effectStrength;
} pc;
layout(location = 0) in vec2 fragTexCoord;
layout(location = 0) out vec4 outColor;
#include "postfx_common.glsl"

void main() {
    vec4 c = texture(texSampler, fragTexCoord);

    outColor = vec4(applyColorEffect(pc.effectId, c.rgb, pc.effectStrength), pc.useTexAlpha != 0 ? c.a : 1.0);
}

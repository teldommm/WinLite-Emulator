#version 450
#extension GL_GOOGLE_include_directive : require

layout(binding = 0) uniform sampler2D texSampler;

layout(push_constant) uniform PC {
    float ndcX0, ndcY0, ndcX1, ndcY1;
    int   effectId;
    float strength;
    float resW;
    float resH;
    vec2 sampleMin;
    vec2 sampleMax;
    layout(offset = 48) vec2 rotation;
} pc;

layout(location = 0) in  vec2 fragTexCoord;
layout(location = 0) out vec4 outColor;

#include "postfx_common.glsl"

vec4 sampleScene(vec2 uv) {
    vec2 centered = uv - 0.5;
    vec2 rotated = mat2(pc.rotation.x, pc.rotation.y, -pc.rotation.y, pc.rotation.x) * centered + 0.5;
    return texture(texSampler, clamp(rotated, pc.sampleMin, pc.sampleMax));
}

vec3 blurCross(vec2 uv, vec2 texel) {
    return (sampleScene(uv + vec2( 0.0,    -texel.y)).rgb
          + sampleScene(uv + vec2( 0.0,     texel.y)).rgb
          + sampleScene(uv + vec2(-texel.x,  0.0   )).rgb
          + sampleScene(uv + vec2( texel.x,  0.0   )).rgb) * 0.25;
}

vec3 adaptiveSharpen(vec2 uv, float amount) {
    vec2 texel = 1.0 / max(vec2(pc.resW, pc.resH), vec2(1.0));
    vec3 c = sampleScene(uv).rgb;
    vec3 n = sampleScene(uv + vec2(0.0, -texel.y)).rgb;
    vec3 s = sampleScene(uv + vec2(0.0,  texel.y)).rgb;
    vec3 w = sampleScene(uv + vec2(-texel.x, 0.0)).rgb;
    vec3 e = sampleScene(uv + vec2( texel.x, 0.0)).rgb;
    vec3 localMin = min(c, min(min(n, s), min(w, e)));
    vec3 localMax = max(c, max(max(n, s), max(w, e)));
    vec3 range = localMax - localMin;
    vec3 blur = (n + s + w + e) * 0.25;
    float edge = clamp(luma(range) * 2.4, 0.0, 1.0);
    float adaptive = mix(1.0, 0.38, edge);
    return clamp(c + (c - blur) * amount * adaptive, 0.0, 1.0);
}

vec3 clarity(vec2 uv, float amount) {
    vec2 texel = 1.0 / max(vec2(pc.resW, pc.resH), vec2(1.0));
    vec3 c = sampleScene(uv).rgb;
    vec3 blur = blurCross(uv, texel * 1.5);
    float y = luma(c);
    float midtoneMask = 1.0 - abs(y * 2.0 - 1.0);
    float gain = amount * mix(0.45, 1.0, midtoneMask);
    return clamp(c + (c - blur) * gain, 0.0, 1.0);
}


vec3 applyGameClarity(vec2 uv, float strength) {
    float s = clamp(strength, 0.0, 1.0);
    vec3 base = sampleScene(uv).rgb;
    vec3 local = clarity(uv, mix(0.45, 1.15, s));
    vec3 sharp = adaptiveSharpen(uv, mix(0.30, 0.95, s));
    vec3 c = mix(base, local, mix(0.58, 0.86, s));
    c = mix(c, sharp, mix(0.38, 0.68, s));
    c = adjustContrast(c, mix(1.035, 1.105, s));
    c = adjustSaturation(c, mix(1.05, 1.18, s));
    return c;
}

vec3 applyCompetitiveProfile(vec2 uv, float strength) {
    float s = clamp(strength, 0.0, 1.0);
    vec3 base = sampleScene(uv).rgb;
    vec3 lifted = pow(max(base, vec3(0.0)), vec3(mix(0.94, 0.82, s)));
    lifted = mix(lifted, acesTonemap(lifted * 1.08), 0.25 + 0.20 * s);
    vec3 sharp = adaptiveSharpen(uv, mix(0.38, 1.05, s));
    vec3 c = mix(lifted, sharp, mix(0.42, 0.70, s));
    c = adjustSaturation(c, mix(1.03, 1.13, s));
    c = adjustContrast(c, mix(1.01, 1.06, s));
    return clamp(c, 0.0, 1.0);
}

vec3 applyArcadeProfile(vec2 uv, float strength) {
    float s = clamp(strength, 0.0, 1.0);
    vec3 c = sampleScene(uv).rgb;
    c = pow(max(c, vec3(0.0)), vec3(mix(0.97, 0.88, s)));
    c = adjustContrast(c, mix(1.06, 1.18, s));
    c = adjustSaturation(c, mix(1.18, 1.42, s));
    c.r *= mix(1.01, 1.055, s);
    c.b *= mix(1.00, 0.965, s);
    vec3 sharp = adaptiveSharpen(uv, mix(0.22, 0.65, s));
    c = mix(c, sharp, mix(0.18, 0.42, s));
    return clamp(c, 0.0, 1.0);
}

// Experimental upscale-inspired profiles. These are original implementations
// and do not include Pilzprinz Upscale code.
vec3 applyAnimeEdge(vec2 uv, float strength) {
    float s = clamp(strength, 0.0, 1.0);
    vec2 texel = 1.0 / max(vec2(pc.resW, pc.resH), vec2(1.0));
    vec3 c = sampleScene(uv).rgb;
    vec3 n = sampleScene(uv + vec2(0.0, -texel.y)).rgb;
    vec3 ss = sampleScene(uv + vec2(0.0, texel.y)).rgb;
    vec3 w = sampleScene(uv + vec2(-texel.x, 0.0)).rgb;
    vec3 e = sampleScene(uv + vec2(texel.x, 0.0)).rgb;
    float edge = clamp(abs(luma(n) - luma(ss)) + abs(luma(w) - luma(e)), 0.0, 1.0);
    vec3 sharp = adaptiveSharpen(uv, mix(0.20, 0.72, s));
    c = mix(c, sharp, 0.45 + 0.35 * s);
    c *= 1.0 - edge * mix(0.04, 0.18, s);
    c = adjustSaturation(c, mix(1.02, 1.16, s));
    return clamp(c, 0.0, 1.0);
}

// Color Boost ---------------------------------------------------------------
// A spatial color-and-detail enhancement pass: local contrast, contact-like
// shadow depth, material highlights, warm-color scattering, soft color bleed,
// adaptive vibrance and recovered micro-detail.
// v2: v1 gated almost every stage behind narrow smoothstep windows and then
// clamped the result back to within ~0.03-0.06 of the raw 3x3 neighborhood,
// which erased nearly all of it - net effect was "a bit brighter". This pass
// loosens the gating, roughly doubles-to-triples every stage's intensity,
// adds a wider-radius bleed ring, and widens the final clamp so the change
// actually survives to the output - aiming for the same order of visible
// difference as applyDLS / applyArcadeProfile, not a subtle tweak.
vec3 applyColorBoost(vec2 uv, float strength) {
    float s = clamp(strength, 0.0, 1.0);
    vec2 texel = 1.0 / max(vec2(pc.resW, pc.resH), vec2(1.0));

    vec3 c  = sampleScene(uv).rgb;
    vec3 n  = sampleScene(uv + vec2(0.0, -texel.y)).rgb;
    vec3 so = sampleScene(uv + vec2(0.0,  texel.y)).rgb;
    vec3 w  = sampleScene(uv + vec2(-texel.x, 0.0)).rgb;
    vec3 e  = sampleScene(uv + vec2( texel.x, 0.0)).rgb;
    vec3 nw = sampleScene(uv + vec2(-texel.x, -texel.y)).rgb;
    vec3 ne = sampleScene(uv + vec2( texel.x, -texel.y)).rgb;
    vec3 sw = sampleScene(uv + vec2(-texel.x,  texel.y)).rgb;
    vec3 se = sampleScene(uv + vec2( texel.x,  texel.y)).rgb;

    vec3 crossAvg = (n + so + w + e) * 0.25;
    vec3 diagAvg  = (nw + ne + sw + se) * 0.25;
    vec3 localBase = c * 0.36 + crossAvg * 0.44 + diagAvg * 0.20;

    float yc = luma(c);
    float yb = luma(localBase);
    float yn = luma(n), ys = luma(so), yw = luma(w), ye = luma(e);
    float ynw = luma(nw), yne = luma(ne), ysw = luma(sw), yse = luma(se);
    float minY = min(yc, min(min(yn, ys), min(min(yw, ye), min(min(ynw, yne), min(ysw, yse)))));
    float maxY = max(yc, max(max(yn, ys), max(max(yw, ye), max(max(ynw, yne), max(ysw, yse)))));
    float localRange = maxY - minY;
    // Loosened vs v1 (0.018-0.18): engages on almost any visible edge or
    // texture instead of only strong local contrast, so most of the frame
    // is actually affected rather than a handful of high-contrast spots.
    float structure = smoothstep(0.006, 0.09, localRange);
    float midtone = smoothstep(0.04, 0.20, yc) * (1.0 - smoothstep(0.80, 1.00, yc));

    vec3 result = c;

    // Local relight - roughly 3x stronger than v1.
    float localDetail = clamp(yc - yb, -0.28, 0.28);
    result += vec3(localDetail * structure * mix(0.55, 1.35, s));

    // Deeper, wider contact shadowing.
    float darkDelta = max(yb - yc, 0.0);
    float contact = smoothstep(0.010, 0.07, darkDelta)
                  * smoothstep(0.010, 0.12, localRange);
    result *= 1.0 - contact * mix(0.10, 0.26, s);

    // Material/specular response - wider band, much stronger push.
    float hi = max(c.r, max(c.g, c.b));
    float lo = min(c.r, min(c.g, c.b));
    float chroma = hi - lo;
    float relativeChroma = chroma / max(yc, 0.08);
    float neutralHighlight = 1.0 - smoothstep(0.32, 0.80, relativeChroma);
    float brightDelta = max(yc - yb, 0.0);
    float specular = smoothstep(0.010, 0.08, brightDelta)
                   * smoothstep(0.22, 0.80, yc)
                   * neutralHighlight * structure;
    vec3 specColor = max(c - localBase, vec3(0.0));
    result += specColor * specular * mix(0.9, 2.0, s);
    result += vec3(specular * mix(0.012, 0.045, s));

    // Warm-material / subsurface-style scattering - wider band, stronger mix.
    float warmRG = smoothstep(-0.03, 0.10, c.r - c.g);
    float warmRB = smoothstep(0.010, 0.16, c.r - c.b);
    float warmMask = warmRG * warmRB * midtone * (1.0 - specular);
    vec3 warmSoft = localBase * vec3(1.045, 1.010, 0.965);
    vec3 scattered = warmSoft + (result - localBase) * 0.80;
    result = mix(result, scattered, warmMask * mix(0.06, 0.18, s));

    // Wider-radius soft light/colour bleed - new in v2. Cheap 8-tap ring a
    // few texels out, so bright/saturated neighbourhoods visibly spill
    // colour and glow onto darker areas beside them - this reads as the
    // strongest single "relit" cue in real neural-rendering comparisons.
    vec2 ringOffs[8] = vec2[](
        vec2( 1.0, -1.0), vec2(-1.0, -1.0), vec2( 1.0,  1.0), vec2(-1.0,  1.0),
        vec2( 0.0, -1.4), vec2( 0.0,  1.4), vec2(-1.4,  0.0), vec2( 1.4,  0.0)
    );
    float ringRadius = mix(3.0, 7.0, s);
    vec3 bleed = vec3(0.0);
    for (int i = 0; i < 8; i++) {
        bleed += sampleScene(uv + ringOffs[i] * ringRadius * texel).rgb;
    }
    bleed *= 0.125;
    float bleedLuma = luma(bleed);
    vec3 bleedChroma = bleed - vec3(bleedLuma);
    float sourceStrength = smoothstep(0.30, 0.80, bleedLuma);
    float receiveMask = 1.0 - smoothstep(0.60, 0.95, yc);
    float bleedAmount = mix(0.10, 0.30, s) * sourceStrength * receiveMask;
    result += bleedChroma * bleedAmount * 3.0;
    result += vec3(bleedLuma * bleedAmount * 0.5);

    // Adaptive vibrance - wider band, stronger push.
    float resultY = luma(result);
    float resultHi = max(result.r, max(result.g, result.b));
    float resultLo = min(result.r, min(result.g, result.b));
    float resultChroma = resultHi - resultLo;
    float vibrance = (1.0 - smoothstep(0.22, 0.65, resultChroma))
                   * midtone * mix(0.06, 0.16, s);
    result = mix(vec3(resultY), result, 1.0 + vibrance);

    // Filmic highlight shoulder, blended in harder than v1.
    vec3 film = acesTonemap(max(result, vec3(0.0)) * mix(1.03, 1.14, s));
    result = mix(result, film, mix(0.10, 0.30, s));

    // Global punch pass - the piece v1 was missing entirely. applyDLS and
    // applyArcadeProfile read as "obviously different" largely because of a
    // global contrast/saturation push like this on top of local work; without
    // it, local-only relighting reads as barely-there.
    result = adjustContrast(result, mix(1.02, 1.10, s));
    result = adjustSaturation(result, mix(1.05, 1.20, s));

    // Structure guard, widened: v1 clamped almost back to the raw 3x3 range
    // (allowance 0.025-0.055), which is what was erasing most of the effect.
    // Widened here, and the bleed ring above is intentionally allowed to push
    // past this local 3x3 range rather than being clipped back to it.
    vec3 localMin = min(c, min(min(n, so), min(min(w, e), min(min(nw, ne), min(sw, se)))));
    vec3 localMax = max(c, max(max(n, so), max(max(w, e), max(max(nw, ne), max(sw, se)))));
    float allowance = mix(0.06, 0.16, s);
    result = clamp(result, localMin - vec3(allowance), localMax + vec3(allowance));

    return clamp(result, 0.0, 1.0);
}

vec3 applyHDR(vec3 center, vec2 uv, vec2 texel) {
    const float r1 = 0.793, r2 = 0.870;
    vec3 b1 = vec3(0.0), b2 = vec3(0.0);
    vec2 offs[8] = vec2[](
        vec2( 1.5, -1.5), vec2(-1.5, -1.5), vec2( 1.5,  1.5), vec2(-1.5,  1.5),
        vec2( 0.0, -2.5), vec2( 0.0,  2.5), vec2(-2.5,  0.0), vec2( 2.5,  0.0)
    );
    for (int i = 0; i < 8; i++) {
        b1 += sampleScene(uv + offs[i] * r1 * texel).rgb;
        b2 += sampleScene(uv + offs[i] * r2 * texel).rgb;
    }
    b1 *= 0.005; b2 *= 0.010;
    vec3 hdr = (center + (b2 - b1)) * (r2 - r1);
    return clamp(pow(abs(hdr + center), vec3(1.30)) + hdr, 0.0, 1.0);
}

void main() {
    vec2 uv = fragTexCoord;
    vec3 source = sampleScene(uv).rgb;
    if (pc.strength <= 0.0) {
        outColor = vec4(source, 1.0);
        return;
    }
    vec2 texel = 1.0 / vec2(pc.resW, pc.resH);
    vec3 rgb;
    switch (pc.effectId) {
        case 2:  rgb = applyHDR(source, uv, texel); break;
        case 4:  rgb = applyGameClarity(uv, pc.strength); break;
        case 7:  rgb = applyCompetitiveProfile(uv, pc.strength); break;
        case 9:  rgb = applyArcadeProfile(uv, pc.strength); break;
        case 10: rgb = applyAnimeEdge(uv, pc.strength); break;
        case 15: rgb = applyColorBoost(uv, pc.strength); break;
        default: outColor = vec4(applyColorEffect(pc.effectId, source, pc.strength), 1.0); return;
    }
    outColor = vec4(mix(source, rgb, pc.strength), 1.0);
}

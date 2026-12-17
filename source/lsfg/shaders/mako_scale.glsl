#version 460 core
/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Open MAKO Spatial Scaler compute shader for ARMSX2-nx (Vulkan).
 * Ported from MAKO's engine/mako-render/src/shaders/spatial_scaling.comp
 * (GPL-3.0-or-later): 9-tap folded sharpened cubic kernel with contrast-aware
 * anti-ringing and bounded local sharpening, extended with explicit source-rect
 * crop coordinates for PS2 display framing.
 */

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D imgSrc;
layout(set = 0, binding = 1, rgba8) uniform writeonly image2D imgDst;

layout(push_constant) uniform PushConstants {
    ivec2 srcOffset;
    ivec2 srcSize;
    ivec2 dstSize;
    float sharpness;
    float pad0;
} pc;

float makoLuma(vec3 color) {
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

vec4 sharpenedCubicWeights(float fraction) {
    float f2 = fraction * fraction;
    float f3 = f2 * fraction;
    // Upstream MAKO spatial_scaling.comp uses tension 0.8 (crisper than Catmull-Rom 0.5)
    // paired with local min/max clamping and contrast-aware anti-ringing.
    const float reconstructionTension = 0.8;
    return vec4(
        reconstructionTension * (-fraction + 2.0 * f2 - f3),
        1.0 + (reconstructionTension - 3.0) * f2 + (2.0 - reconstructionTension) * f3,
        reconstructionTension * fraction + (3.0 - 2.0 * reconstructionTension) * f2 + (reconstructionTension - 2.0) * f3,
        reconstructionTension * (-f2 + f3)
    );
}

void main() {
    ivec2 dstCoord = ivec2(gl_GlobalInvocationID.xy);
    if (dstCoord.x >= pc.dstSize.x || dstCoord.y >= pc.dstSize.y)
        return;

    vec2 texSize = vec2(textureSize(imgSrc, 0));
    vec2 srcMin = vec2(pc.srcOffset);
    vec2 srcMax = vec2(pc.srcOffset + pc.srcSize - ivec2(1));
    vec2 uvMin = (srcMin + vec2(0.5)) / texSize;
    vec2 uvMax = (srcMax + vec2(0.5)) / texSize;

    vec2 dstSizeF = max(vec2(pc.dstSize), vec2(1.0));
    vec2 srcSizeF = max(vec2(pc.srcSize), vec2(1.0));
    vec2 srcPos = srcMin + ((vec2(dstCoord) + vec2(0.5)) * (srcSizeF / dstSizeF)) - vec2(0.5);
    vec2 base = floor(srcPos);
    vec2 frac = clamp(srcPos - base, vec2(0.0), vec2(1.0));

    vec4 wx = sharpenedCubicWeights(frac.x);
    vec4 wy = sharpenedCubicWeights(frac.y);

    // Fold the 4x4 cubic footprint into 9 bilinear samples (3x3).
    float xWeight[3];
    float xCoord[3];
    xWeight[0] = wx.x;
    xCoord[0] = base.x - 1.0;
    float xCenterWeight = wx.y + wx.z;
    xWeight[1] = xCenterWeight;
    xCoord[1] = base.x + (abs(xCenterWeight) > 1e-6 ? (wx.z / xCenterWeight) : 0.5);
    xWeight[2] = wx.w;
    xCoord[2] = base.x + 2.0;

    float yWeight[3];
    float yCoord[3];
    yWeight[0] = wy.x;
    yCoord[0] = base.y - 1.0;
    float yCenterWeight = wy.y + wy.z;
    yWeight[1] = yCenterWeight;
    yCoord[1] = base.y + (abs(yCenterWeight) > 1e-6 ? (wy.z / yCenterWeight) : 0.5);
    yWeight[2] = wy.w;
    yCoord[2] = base.y + 2.0;

    vec4 reconstructed = vec4(0.0);
    for (int j = 0; j < 3; ++j) {
        vec4 row = vec4(0.0);
        for (int i = 0; i < 3; ++i) {
            vec2 uv = clamp((vec2(xCoord[i], yCoord[j]) + vec2(0.5)) / texSize, uvMin, uvMax);
            row += textureLod(imgSrc, uv, 0.0) * xWeight[i];
        }
        reconstructed += row * yWeight[j];
    }

    // Center 2x2 texels for contrast-aware anti-ringing and bounded local sharpening.
    ivec2 c00 = clamp(ivec2(base), pc.srcOffset, pc.srcOffset + pc.srcSize - ivec2(1));
    ivec2 c10 = clamp(ivec2(base) + ivec2(1, 0), pc.srcOffset, pc.srcOffset + pc.srcSize - ivec2(1));
    ivec2 c01 = clamp(ivec2(base) + ivec2(0, 1), pc.srcOffset, pc.srcOffset + pc.srcSize - ivec2(1));
    ivec2 c11 = clamp(ivec2(base) + ivec2(1, 1), pc.srcOffset, pc.srcOffset + pc.srcSize - ivec2(1));

    vec4 center00 = texelFetch(imgSrc, c00, 0);
    vec4 center10 = texelFetch(imgSrc, c10, 0);
    vec4 center01 = texelFetch(imgSrc, c01, 0);
    vec4 center11 = texelFetch(imgSrc, c11, 0);

    vec4 bilinear = mix(mix(center00, center10, frac.x), mix(center01, center11, frac.x), frac.y);
    vec4 localMinimum = min(min(center00, center10), min(center01, center11));
    vec4 localMaximum = max(max(center00, center10), max(center01, center11));
    reconstructed = clamp(reconstructed, localMinimum, localMaximum);

    float l00 = makoLuma(center00.rgb);
    float l10 = makoLuma(center10.rgb);
    float l01 = makoLuma(center01.rgb);
    float l11 = makoLuma(center11.rgb);
    float minimumLuma = min(min(l00, l10), min(l01, l11));
    float maximumLuma = max(max(l00, l10), max(l01, l11));
    float contrast = maximumLuma - minimumLuma;
    float ringingRisk = smoothstep(0.06, 0.30, contrast);
    vec3 baseColor = mix(reconstructed.rgb, bilinear.rgb, ringingRisk * 0.22);

    vec3 localAverage = 0.25 * (center00.rgb + center10.rgb + center01.rgb + center11.rgb);
    float horizontalEdge = abs(l10 - l00) + abs(l11 - l01);
    float verticalEdge = abs(l01 - l00) + abs(l11 - l10);
    float edgeDirectionConfidence = abs(horizontalEdge - verticalEdge) /
        (horizontalEdge + verticalEdge + 0.0001);

    const float sharpeningBaseline = 3.0;
    float sharp = clamp(pc.sharpness, 0.0, 1.0);
    float sharpeningGain = sharpeningBaseline * sharp *
        mix(0.18, 0.32, edgeDirectionConfidence) *
        mix(1.0, 0.55, ringingRisk);
    vec3 sharpened = baseColor + (baseColor - localAverage) * sharpeningGain;

    vec3 envelope = vec3(sharpeningBaseline * (0.02 + contrast * 0.08));
    sharpened = clamp(sharpened, localMinimum.rgb - envelope, localMaximum.rgb + envelope);

    imageStore(imgDst, dstCoord, vec4(clamp(sharpened, vec3(0.0), vec3(1.0)), clamp(reconstructed.a, 0.0, 1.0)));
}

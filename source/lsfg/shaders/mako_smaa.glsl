/* SPDX-License-Identifier: MIT */
/*
 * Compute shader port of SMAA 1x (Subpixel Morphological Antialiasing),
 * HIGH preset, adapted from MAKO's engine/mako-render/src/shaders/smaa.comp
 * (ported from https://github.com/iryoku/smaa commit 71c806a8).
 *
 * Copyright (C) 2013 Jorge Jimenez (jorge@iryoku.com)
 * Copyright (C) 2013 Jose I. Echevarria (joseignacioechevarria@gmail.com)
 * Copyright (C) 2013 Belen Masia (bmasia@unizar.es)
 * Copyright (C) 2013 Fernando Navarro (fernandn@microsoft.com)
 * Copyright (C) 2013 Diego Gutierrez (diegog@unizar.es)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software. As clarification, there
 * is no requirement that the copyright notice and permission be included in
 * binary distributions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

#define SMAA_THRESHOLD 0.1
#define SMAA_MAX_SEARCH_STEPS 16
#define SMAA_MAX_SEARCH_STEPS_DIAG 8
#define SMAA_CORNER_ROUNDING 25
#define SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR 2.0

#define SMAA_AREATEX_MAX_DISTANCE 16
#define SMAA_AREATEX_MAX_DISTANCE_DIAG 20
#define SMAA_AREATEX_PIXEL_SIZE (1.0 / vec2(160.0, 80.0))
#define SMAA_SEARCHTEX_SIZE vec2(66.0, 33.0)
#define SMAA_SEARCHTEX_PACKED_SIZE vec2(64.0, 16.0)
#define SMAA_CORNER_ROUNDING_NORM (float(SMAA_CORNER_ROUNDING) / 100.0)

vec4 metrics = vec4(0.0);

void movc(bvec2 cond, inout vec2 variable, vec2 value) {
    if (cond.x) variable.x = value.x;
    if (cond.y) variable.y = value.y;
}

void movc(bvec4 cond, inout vec4 variable, vec4 value) {
    movc(cond.xy, variable.xy, value.xy);
    movc(cond.zw, variable.zw, value.zw);
}

#if defined(MAKO_SMAA_EDGES)

layout(set = 0, binding = 0) uniform sampler2D colorTex;
layout(set = 0, binding = 1, rgba8) uniform writeonly image2D edgesImage;

void main() {
    ivec2 position = ivec2(gl_GlobalInvocationID.xy);
    ivec2 size = textureSize(colorTex, 0);
    if (any(greaterThanEqual(position, size)))
        return;

    ivec2 maxCoord = size - ivec2(1);
    vec3 weights = vec3(0.2126, 0.7152, 0.0722);
    float L = dot(texelFetch(colorTex, position, 0).rgb, weights);
    float Lleft = dot(texelFetch(colorTex, clamp(position + ivec2(-1, 0), ivec2(0), maxCoord), 0).rgb, weights);
    float Ltop = dot(texelFetch(colorTex, clamp(position + ivec2(0, -1), ivec2(0), maxCoord), 0).rgb, weights);

    vec4 delta;
    delta.xy = abs(L - vec2(Lleft, Ltop));
    vec2 edges = step(vec2(SMAA_THRESHOLD), delta.xy);

    if (dot(edges, vec2(1.0)) == 0.0) {
        imageStore(edgesImage, position, vec4(0.0));
        return;
    }

    float Lright = dot(texelFetch(colorTex, clamp(position + ivec2(1, 0), ivec2(0), maxCoord), 0).rgb, weights);
    float Lbottom = dot(texelFetch(colorTex, clamp(position + ivec2(0, 1), ivec2(0), maxCoord), 0).rgb, weights);
    delta.zw = abs(L - vec2(Lright, Lbottom));

    vec2 maxDelta = max(delta.xy, delta.zw);

    float Lleftleft = dot(texelFetch(colorTex, clamp(position + ivec2(-2, 0), ivec2(0), maxCoord), 0).rgb, weights);
    float Ltoptop = dot(texelFetch(colorTex, clamp(position + ivec2(0, -2), ivec2(0), maxCoord), 0).rgb, weights);
    delta.zw = abs(vec2(Lleft, Ltop) - vec2(Lleftleft, Ltoptop));

    maxDelta = max(maxDelta.xy, delta.zw);
    float finalDelta = max(maxDelta.x, maxDelta.y);

    edges.xy *= step(finalDelta, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * delta.xy);
    imageStore(edgesImage, position, vec4(edges, 0.0, 1.0));
}

#elif defined(MAKO_SMAA_WEIGHTS)

layout(set = 0, binding = 0) uniform sampler2D edgesTex;
layout(set = 0, binding = 1) uniform sampler2D areaTex;
layout(set = 0, binding = 2) uniform sampler2D searchTex;
layout(set = 0, binding = 3, rgba8) uniform writeonly image2D weightsImage;

vec2 decodeDiagBilinearAccess(vec2 e) {
    e.r = e.r * abs(5.0 * e.r - 5.0 * 0.75);
    return roundEven(e);
}

vec4 decodeDiagBilinearAccess(vec4 e) {
    e.rb = e.rb * abs(5.0 * e.rb - 5.0 * 0.75);
    return roundEven(e);
}

vec2 searchDiag1(vec2 texcoord, vec2 direction, out vec2 e) {
    vec4 coord = vec4(texcoord, -1.0, 1.0);
    vec3 t = vec3(metrics.xy, 1.0);
    e = vec2(0.0);
    while (coord.z < float(SMAA_MAX_SEARCH_STEPS_DIAG - 1) && coord.w > 0.9) {
        coord.xyz = t * vec3(direction, 1.0) + coord.xyz;
        e = textureLod(edgesTex, coord.xy, 0.0).rg;
        coord.w = dot(e, vec2(0.5));
    }
    return coord.zw;
}

vec2 searchDiag2(vec2 texcoord, vec2 direction, out vec2 e) {
    vec4 coord = vec4(texcoord, -1.0, 1.0);
    coord.x += 0.25 * metrics.x;
    vec3 t = vec3(metrics.xy, 1.0);
    e = vec2(0.0);
    while (coord.z < float(SMAA_MAX_SEARCH_STEPS_DIAG - 1) && coord.w > 0.9) {
        coord.xyz = t * vec3(direction, 1.0) + coord.xyz;
        e = textureLod(edgesTex, coord.xy, 0.0).rg;
        e = decodeDiagBilinearAccess(e);
        coord.w = dot(e, vec2(0.5));
    }
    return coord.zw;
}

vec2 areaDiag(vec2 dist, vec2 e) {
    vec2 texcoord = vec2(SMAA_AREATEX_MAX_DISTANCE_DIAG) * e + dist;
    texcoord = SMAA_AREATEX_PIXEL_SIZE * texcoord + 0.5 * SMAA_AREATEX_PIXEL_SIZE;
    texcoord.x += 0.5;
    return textureLod(areaTex, texcoord, 0.0).rg;
}

vec2 calculateDiagWeights(vec2 texcoord, vec2 e) {
    vec2 weights = vec2(0.0);
    vec4 d;
    vec2 end;
    if (e.r > 0.0) {
        d.xz = searchDiag1(texcoord, vec2(-1.0, 1.0), end);
        d.x += float(end.y > 0.9);
    } else {
        d.xz = vec2(0.0);
    }
    d.yw = searchDiag1(texcoord, vec2(1.0, -1.0), end);

    if (d.x + d.y > 2.0) {
        vec4 coords = vec4(-d.x + 0.25, d.x, d.y, -d.y - 0.25) * metrics.xyxy + texcoord.xyxy;
        vec4 c;
        c.xy = textureLodOffset(edgesTex, coords.xy, 0.0, ivec2(-1, 0)).rg;
        c.zw = textureLodOffset(edgesTex, coords.zw, 0.0, ivec2(1, 0)).rg;
        c.yxwz = decodeDiagBilinearAccess(c.xyzw);
        vec2 cc = vec2(2.0) * c.xz + c.yw;
        movc(bvec2(step(0.9, d.zw)), cc, vec2(0.0));
        weights += areaDiag(d.xy, cc);
    }

    d.xz = searchDiag2(texcoord, vec2(-1.0, -1.0), end);
    if (textureLodOffset(edgesTex, texcoord, 0.0, ivec2(1, 0)).r > 0.0) {
        d.yw = searchDiag2(texcoord, vec2(1.0, 1.0), end);
        d.y += float(end.y > 0.9);
    } else {
        d.yw = vec2(0.0);
    }

    if (d.x + d.y > 2.0) {
        vec4 coords = vec4(-d.x, -d.x, d.y, d.y) * metrics.xyxy + texcoord.xyxy;
        vec4 c;
        c.x = textureLodOffset(edgesTex, coords.xy, 0.0, ivec2(-1, 0)).g;
        c.y = textureLodOffset(edgesTex, coords.xy, 0.0, ivec2(0, -1)).r;
        c.zw = textureLodOffset(edgesTex, coords.zw, 0.0, ivec2(1, 0)).gr;
        vec2 cc = vec2(2.0) * c.xz + c.yw;
        movc(bvec2(step(0.9, d.zw)), cc, vec2(0.0));
        weights += areaDiag(d.xy, cc).gr;
    }
    return weights;
}

float searchLength(vec2 e, float offset) {
    vec2 scale = SMAA_SEARCHTEX_SIZE * vec2(0.5, -1.0);
    vec2 bias = SMAA_SEARCHTEX_SIZE * vec2(offset, 1.0);
    scale += vec2(-1.0, 1.0);
    bias += vec2(0.5, -0.5);
    scale *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    bias *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    return textureLod(searchTex, scale * e + bias, 0.0).r;
}

float searchXLeft(vec2 texcoord, float end) {
    vec2 e = vec2(0.0, 1.0);
    while (texcoord.x > end && e.g > 0.8281 && e.r == 0.0) {
        e = textureLod(edgesTex, texcoord, 0.0).rg;
        texcoord = -vec2(2.0, 0.0) * metrics.xy + texcoord;
    }
    float offset = -(255.0 / 127.0) * searchLength(e, 0.0) + 3.25;
    return metrics.x * offset + texcoord.x;
}

float searchXRight(vec2 texcoord, float end) {
    vec2 e = vec2(0.0, 1.0);
    while (texcoord.x < end && e.g > 0.8281 && e.r == 0.0) {
        e = textureLod(edgesTex, texcoord, 0.0).rg;
        texcoord = vec2(2.0, 0.0) * metrics.xy + texcoord;
    }
    float offset = -(255.0 / 127.0) * searchLength(e, 0.5) + 3.25;
    return -metrics.x * offset + texcoord.x;
}

float searchYUp(vec2 texcoord, float end) {
    vec2 e = vec2(1.0, 0.0);
    while (texcoord.y > end && e.r > 0.8281 && e.g == 0.0) {
        e = textureLod(edgesTex, texcoord, 0.0).rg;
        texcoord = -vec2(0.0, 2.0) * metrics.xy + texcoord;
    }
    float offset = -(255.0 / 127.0) * searchLength(e.gr, 0.0) + 3.25;
    return metrics.y * offset + texcoord.y;
}

float searchYDown(vec2 texcoord, float end) {
    vec2 e = vec2(1.0, 0.0);
    while (texcoord.y < end && e.r > 0.8281 && e.g == 0.0) {
        e = textureLod(edgesTex, texcoord, 0.0).rg;
        texcoord = vec2(0.0, 2.0) * metrics.xy + texcoord;
    }
    float offset = -(255.0 / 127.0) * searchLength(e.gr, 0.5) + 3.25;
    return -metrics.y * offset + texcoord.y;
}

vec2 area(vec2 dist, float e1, float e2) {
    vec2 texcoord = vec2(SMAA_AREATEX_MAX_DISTANCE) * roundEven(4.0 * vec2(e1, e2)) + dist;
    texcoord = SMAA_AREATEX_PIXEL_SIZE * texcoord + 0.5 * SMAA_AREATEX_PIXEL_SIZE;
    return textureLod(areaTex, texcoord, 0.0).rg;
}

void detectHorizontalCornerPattern(inout vec2 weights, vec4 texcoord, vec2 d) {
    vec2 leftRight = step(d.xy, d.yx);
    vec2 rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;
    rounding /= leftRight.x + leftRight.y;
    vec2 factor = vec2(1.0);
    factor.x -= rounding.x * textureLodOffset(edgesTex, texcoord.xy, 0.0, ivec2(0, 1)).r;
    factor.x -= rounding.y * textureLodOffset(edgesTex, texcoord.zw, 0.0, ivec2(1, 1)).r;
    factor.y -= rounding.x * textureLodOffset(edgesTex, texcoord.xy, 0.0, ivec2(0, -2)).r;
    factor.y -= rounding.y * textureLodOffset(edgesTex, texcoord.zw, 0.0, ivec2(1, -2)).r;
    weights *= clamp(factor, 0.0, 1.0);
}

void detectVerticalCornerPattern(inout vec2 weights, vec4 texcoord, vec2 d) {
    vec2 leftRight = step(d.xy, d.yx);
    vec2 rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;
    rounding /= leftRight.x + leftRight.y;
    vec2 factor = vec2(1.0);
    factor.x -= rounding.x * textureLodOffset(edgesTex, texcoord.xy, 0.0, ivec2(1, 0)).g;
    factor.x -= rounding.y * textureLodOffset(edgesTex, texcoord.zw, 0.0, ivec2(1, 1)).g;
    factor.y -= rounding.x * textureLodOffset(edgesTex, texcoord.xy, 0.0, ivec2(-2, 0)).g;
    factor.y -= rounding.y * textureLodOffset(edgesTex, texcoord.zw, 0.0, ivec2(-2, 1)).g;
    weights *= clamp(factor, 0.0, 1.0);
}

vec4 blendingWeights(vec2 texcoord, vec2 pixcoord, vec4 offset[3], vec2 e) {
    vec4 weights = vec4(0.0);
    if (e.g > 0.0) {
        weights.rg = calculateDiagWeights(texcoord, e);
        if (weights.r == -weights.g) {
            vec2 d;
            vec3 coords;
            coords.x = searchXLeft(offset[0].xy, offset[2].x);
            coords.y = offset[1].y;
            d.x = coords.x;
            float e1 = textureLod(edgesTex, coords.xy, 0.0).r;
            coords.z = searchXRight(offset[0].zw, offset[2].y);
            d.y = coords.z;
            d = abs(roundEven(metrics.zz * d - pixcoord.xx));
            vec2 sqrtD = sqrt(d);
            float e2 = textureLodOffset(edgesTex, coords.zy, 0.0, ivec2(1, 0)).r;
            weights.rg = area(sqrtD, e1, e2);
            coords.y = texcoord.y;
            detectHorizontalCornerPattern(weights.rg, coords.xyzy, d);
        } else {
            e.r = 0.0;
        }
    }

    if (e.r > 0.0) {
        vec2 d;
        vec3 coords;
        coords.y = searchYUp(offset[1].xy, offset[2].z);
        coords.x = offset[0].x;
        d.x = coords.y;
        float e1 = textureLod(edgesTex, coords.xy, 0.0).g;
        coords.z = searchYDown(offset[1].zw, offset[2].w);
        d.y = coords.z;
        d = abs(roundEven(metrics.ww * d - pixcoord.yy));
        vec2 sqrtD = sqrt(d);
        float e2 = textureLodOffset(edgesTex, coords.xz, 0.0, ivec2(0, 1)).g;
        weights.ba = area(sqrtD, e1, e2);
        coords.x = texcoord.x;
        detectVerticalCornerPattern(weights.ba, coords.xyxz, d);
    }
    return weights;
}

void main() {
    ivec2 position = ivec2(gl_GlobalInvocationID.xy);
    ivec2 size = textureSize(edgesTex, 0);
    if (any(greaterThanEqual(position, size)))
        return;
    metrics = vec4(vec2(1.0) / vec2(size), vec2(size));

    vec2 e = texelFetch(edgesTex, position, 0).rg;
    if (e.r == 0.0 && e.g == 0.0) {
        imageStore(weightsImage, position, vec4(0.0));
        return;
    }

    vec2 texcoord = (vec2(position) + vec2(0.5)) * metrics.xy;
    vec2 pixcoord = texcoord * metrics.zw;
    vec4 offset[3];
    offset[0] = metrics.xyxy * vec4(-0.25, -0.125, 1.25, -0.125) + texcoord.xyxy;
    offset[1] = metrics.xyxy * vec4(-0.125, -0.25, -0.125, 1.25) + texcoord.xyxy;
    offset[2] = metrics.xxyy *
        (vec4(-2.0, 2.0, -2.0, 2.0) * float(SMAA_MAX_SEARCH_STEPS)) +
        vec4(offset[0].xz, offset[1].yw);

    imageStore(weightsImage, position, blendingWeights(texcoord, pixcoord, offset, e));
}

#elif defined(MAKO_SMAA_BLEND)

layout(set = 0, binding = 0) uniform sampler2D colorTex;
layout(set = 0, binding = 1) uniform sampler2D blendTex;
layout(set = 0, binding = 2, rgba8) uniform writeonly image2D outputImage;

void main() {
    ivec2 position = ivec2(gl_GlobalInvocationID.xy);
    ivec2 size = textureSize(colorTex, 0);
    if (any(greaterThanEqual(position, size)))
        return;
    metrics = vec4(vec2(1.0) / vec2(size), vec2(size));
    vec2 texcoord = (vec2(position) + vec2(0.5)) * metrics.xy;
    vec4 offset = metrics.xyxy * vec4(1.0, 0.0, 0.0, 1.0) + texcoord.xyxy;

    vec4 a;
    a.x = textureLod(blendTex, offset.xy, 0.0).a;
    a.y = textureLod(blendTex, offset.zw, 0.0).g;
    a.wz = textureLod(blendTex, texcoord, 0.0).xz;

    vec4 color;
    if (dot(a, vec4(1.0)) < 1e-5) {
        color = texelFetch(colorTex, position, 0);
    } else {
        bool h = max(a.x, a.z) > max(a.y, a.w);
        vec4 blendingOffset = vec4(0.0, a.y, 0.0, a.w);
        vec2 blendingWeight = a.yw;
        movc(bvec4(h), blendingOffset, vec4(a.x, 0.0, a.z, 0.0));
        movc(bvec2(h), blendingWeight, a.xz);
        blendingWeight /= dot(blendingWeight, vec2(1.0));
        vec4 blendingCoord = blendingOffset * vec4(metrics.xy, -metrics.xy) + texcoord.xyxy;
        color = blendingWeight.x * textureLod(colorTex, blendingCoord.xy, 0.0);
        color += blendingWeight.y * textureLod(colorTex, blendingCoord.zw, 0.0);
    }
    imageStore(outputImage, position, color);
}

#endif

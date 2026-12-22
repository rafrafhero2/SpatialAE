// Focus peaking and the blur map (FocusAssist.qml, docs/focus.md).
//
// A viewport aid: it colours the picture by an estimate of the blur
// (camera::estimatedBlur in core/Camera/Focus). It never blurs anything, so
// it cannot be taken for After Effects' rendered depth of field.

float viewDepth(vec2 uv)
{
    float raw = texture(DEPTH_TEXTURE, uv).r;
    if (raw >= 0.999999)
        return -1.0; // nothing drawn there
    return orthographic > 0.5 ? clipNear + raw * (clipFar - clipNear)
                              : clipNear * clipFar / (clipFar - raw * (clipFar - clipNear));
}

float luma(vec2 uv)
{
    vec4 c = texture(INPUT, uv);
    return dot(sqrt(max(c.rgb, vec3(0.0))), vec3(0.299, 0.587, 0.114));
}

// Estimated blur in comp pixels at a view depth, and the depth from the
// focused camera (the view may be another camera); x < 0: behind it.
vec2 blurAt(vec2 uv, float depth)
{
    vec2 ndc = vec2(uv.x * 2.0 - 1.0, (uv.y * 2.0 - 1.0) * upSign);
    float reach = orthographic > 0.5 ? halfHeight : halfHeight * depth;
    vec3 p = vec3(ndc.x * reach * viewAspect, ndc.y * reach, -depth);
    float d = focusOffset + dot(focusAxis, p);
    return d > 0.0 ? vec2(farBlur * abs(d - focusDistance) / d, d) : vec2(-1.0, 0.0);
}

void MAIN()
{
    vec4 color = texture(INPUT, INPUT_UV);
    vec2 px = 1.0 / INPUT_SIZE;

    if (blurMap > 0.5) {
        float depth = viewDepth(TEXTURE_UV);
        vec2 b = depth > 0.0 ? blurAt(TEXTURE_UV, depth) : vec2(-1.0, 0.0);
        if (b.x > sharpBlur) {
            float amount = (b.x - sharpBlur) / (b.x - sharpBlur + 8.0);
            vec3 tint = b.y < focusDistance ? frontColor.rgb : behindColor.rgb;
            color.rgb = mix(color.rgb, tint, 0.15 + amount * 0.5);
        }
    }
    if (peaking > 0.5) {
        // An edge belongs to the nearest surface at it.
        float depth = -1.0;
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                float d = viewDepth(TEXTURE_UV + vec2(float(x), float(y)) * px);
                if (d > 0.0 && (depth < 0.0 || d < depth))
                    depth = d;
            }
        }
        vec2 b = depth > 0.0 ? blurAt(TEXTURE_UV, depth) : vec2(-1.0, 0.0);
        if (b.x >= 0.0) {
            float gx = luma(INPUT_UV + vec2(px.x, 0.0)) - luma(INPUT_UV - vec2(px.x, 0.0));
            float gy = luma(INPUT_UV + vec2(0.0, px.y)) - luma(INPUT_UV - vec2(0.0, px.y));
            float edge = smoothstep(0.03, 0.12, length(vec2(gx, gy)));
            float sharp = 1.0 - smoothstep(sharpBlur, sharpBlur * 1.25, b.x);
            color.rgb = mix(color.rgb, peakColor.rgb, edge * sharp);
        }
    }
    FRAGCOLOR = color;
}

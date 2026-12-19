// Selection outline: "inverted hull" expanded by a constant number of screen
// pixels. Rendered with front-face culling behind the real mesh so only a
// silhouette band remains visible.
//
// Uniforms come from the CustomMaterial's QML properties:
//   outlineWidth (px), viewportSize (px), useVertexDirection (0..1)
// useVertexDirection = 1 extrudes along the vertex position (continuous hull
// for convex primitives centred on the origin); 0 uses the normal (correct for
// smooth meshes, cracks at hard edges).

void MAIN()
{
    vec3 dir = normalize(mix(NORMAL, normalize(VERTEX + vec3(0.00001)), useVertexDirection));
    vec4 clipPos = MODELVIEWPROJECTION_MATRIX * vec4(VERTEX, 1.0);
    vec4 clipDir = MODELVIEWPROJECTION_MATRIX * vec4(dir, 0.0);
    vec2 screenDir = clipDir.xy;
    float len = length(screenDir);
    if (len > 0.000001)
        clipPos.xy += (screenDir / len) * (outlineWidth * 2.0 / viewportSize) * clipPos.w;
    POSITION = clipPos;
}

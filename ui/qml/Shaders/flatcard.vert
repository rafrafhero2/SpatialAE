// A 2D layer's card. After Effects composites 2D layers by their place in the
// layer stack, not by depth: the card keeps its place on screen, and its
// depth is the far end (behind all 3D) or the near end (in front of it).
VARYING vec2 uv;
void MAIN()
{
    uv = UV0;
    POSITION = MODELVIEWPROJECTION_MATRIX * vec4(VERTEX, 1.0);
    POSITION.z = cardDepth * POSITION.w;
}

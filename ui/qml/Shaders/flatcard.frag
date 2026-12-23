VARYING vec2 uv;
void MAIN()
{
    vec4 c = texture(picture, uv);
    FRAGCOLOR = vec4(c.rgb, c.a * cardOpacity);
}

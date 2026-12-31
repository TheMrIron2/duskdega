// The 3D picture's last pass (rsx_backend.c final_pass): the samples' mean, the game's tint, and the glow on top.
// The GameCube blended the tint and then the glow over the whole screen, and the copy to the TV came after them.
//   tint.rgb: tint colour * strength, times the red of the picture;  tint.a: 1 - strength
//   glow.rgb: the glow's colour;  glow.a: how much of the picture stays under it
void main(float4 at : TEXCOORD0, float4 tint : TEXCOORD1, float4 glow : TEXCOORD2,
          uniform sampler2D screen : TEXUNIT0, uniform sampler2D bloom : TEXUNIT1, out half4 color : COLOR)
{
    half4 s = tex2D(screen, at.xy);
    half3 t = s.rgb * tint.a + s.r * tint.rgb;
    half3 b = tex2D(bloom, at.zw).rgb * glow.rgb;
#ifdef INVERSE
    b *= 1.0h - t;
#endif
    color = half4(t * glow.a + b, s.a);
}

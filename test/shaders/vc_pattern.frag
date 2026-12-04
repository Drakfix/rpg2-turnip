#version 450
// Deterministic test pattern for tu_viewcheck. Covers every 8-bit code per channel
// (including 0x00, 0x80, 0xFF), leaves the 96x96 corner to the render-pass clear and
// makes the bottom rows flat 16x16 blocks so compression gets both busy and flat tiles.
layout(push_constant) uniform PC { vec4 scale; vec4 bias; } pc;
layout(location = 0) out vec4 o;
void main()
{
   uvec2 c = uvec2(gl_FragCoord.xy);
   if (c.x < 96u && c.y < 96u)
      discard;
   if (c.y >= 160u)
      c &= ~uvec2(15u);
   float r = float((c.x * 7u + c.y * 3u) & 255u) / 255.0;
   float g = float((c.x ^ c.y) & 255u) / 255.0;
   float b = float((c.y * 5u + (c.x >> 2)) & 255u) / 255.0;
   float a = float(((c.x >> 3) * 29u + (c.y >> 3) * 13u) & 255u) / 255.0;
   o = vec4(r, g, b, a) * pc.scale + pc.bias;
}

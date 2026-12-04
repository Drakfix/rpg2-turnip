#version 450

layout(constant_id = 1) const int use_sfu_chain = 0;
layout(push_constant) uniform PC { vec4 tint; vec4 xform; float z; } pc;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color0;
layout(location = 1) out vec4 color1;

void main()
{
   precise float x = 0.3 + 0.4 * uv.x + 0.2 * uv.y + pc.tint.x;
   if (use_sfu_chain != 0) {
      x = sqrt(x) + 0.2;
      x = 1.0 / x + 0.1 * uv.y;
      x = inversesqrt(x) + 0.1;
      x = sqrt(x) + 0.2 * uv.x;
      x = 1.0 / x + 0.3;
      x = sqrt(x) + 0.1 * uv.y;
      x = inversesqrt(x) + 0.2;
      x = sqrt(x);
   }
   color0 = vec4(uv, 0.2 + 0.2 * x, 1.0);
   color1 = vec4(0.2 + 0.2 * x, uv.y, uv.x, 1.0);
}

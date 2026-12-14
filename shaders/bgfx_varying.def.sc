vec4 v_color       : COLOR0    = vec4(1.0, 1.0, 1.0, 1.0);
vec3 v_normal      : TEXCOORD0 = vec3(0.0, 0.0, 0.0);
vec3 v_position    : TEXCOORD1 = vec3(0.0, 0.0, 0.0);
vec2 v_localXY     : TEXCOORD3 = vec2(0.0, 0.0);
vec2 v_clip        : TEXCOORD2 = vec2(1.0, 0.0);

vec3 a_position    : POSITION;
vec3 a_normal      : NORMAL;
vec4 a_color0      : COLOR0;
vec2 a_texcoord0   : TEXCOORD0;

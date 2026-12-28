#version 330 core

uniform sampler2D diffuse_texture;
uniform sampler2D displacement_texture;
uniform sampler2D framebuffer_texture;
uniform mat3 fragcoord2uv;
uniform float backbuffer;
uniform float game_time;
uniform vec2 animate;
uniform vec2 displacement_animate;
uniform bool is_displacement;
uniform int blur;

in vec4 diffuse_var;
in vec2 texcoord_var;

out vec4 fragColor;

const float TAU = radians(360);

void main(void)
{
  if (backbuffer == 0.0 || !is_displacement || blur != 0.0)
  {
    vec4 color = diffuse_var * texture(diffuse_texture, texcoord_var.st + (animate * game_time));
    if (blur != 0.0)
    {
      vec2 uv = (fragcoord2uv * gl_FragCoord.xyw).xy;
      uv.y = 1.0 - uv.y;
      vec2 texel = vec2(fragcoord2uv[0].x, fragcoord2uv[1].y);
      // n-gon with same stddev as box blur from -blur to blur.
      float radius = blur * 0.816497;  // sqrt(2/3).
      texel *= radius;
      float taps = max(5, ceil(radius * TAU));
      // Form a regular taps-gon at _weird_ coordinates.
      // It's actually the standard regular n-gon rotated by 45 degrees.
      vec3 sum = vec3(0);
      for (float i = 0; i < taps; ++i)
      {
        float ang = TAU * (0.125 + i / taps);
        vec2 dir = vec2(cos(ang), sin(ang));
        sum += texture(framebuffer_texture, uv + dir * texel).rgb;
      }
      fragColor = vec4(mix(color.rgb, sum * (1.05 / taps), color.a), 1.0);
    }
    else
    {
      fragColor = color;
    }
  }
  else if (is_displacement)
  {
    vec4 pixel = texture(displacement_texture, texcoord_var.st + (displacement_animate * game_time));
    vec2 displacement = (pixel.rg - vec2(0.5, 0.5)) * 255;
    float alpha = pixel.a;

    vec2 uv = (fragcoord2uv * (gl_FragCoord.xyw + vec3(displacement.xy * alpha, 0))).xy;
    uv = vec2(uv.x, 1.0 - uv.y);
    vec4 back_color = texture(framebuffer_texture, uv);

    vec4 color =  diffuse_var * texture(diffuse_texture, texcoord_var.st + (animate * game_time));
    fragColor = vec4(mix(color.rgb, back_color.rgb, alpha), color.a);
  }
}

/* EOF */

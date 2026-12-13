#version 300 es
precision highp float;
precision highp int;

in vec2 v_texCoord;
out vec4 FragColor;

uniform sampler2D t_baseTexture;
uniform sampler2D t_blurTexture;
uniform vec2 u_filterStep;

void main()
{
	float x = u_filterStep.x;
	float y = u_filterStep.y;

	// 9-tap 3x3 tent filter (Jimenez 2014)
	vec3 a = texture(t_blurTexture, v_texCoord + vec2(-x,  y)).rgb;
	vec3 b = texture(t_blurTexture, v_texCoord + vec2( 0.0, y)).rgb;
	vec3 c = texture(t_blurTexture, v_texCoord + vec2( x,  y)).rgb;

	vec3 d = texture(t_blurTexture, v_texCoord + vec2(-x,  0.0)).rgb;
	vec3 e = texture(t_blurTexture, v_texCoord).rgb;
	vec3 f = texture(t_blurTexture, v_texCoord + vec2( x,  0.0)).rgb;

	vec3 g = texture(t_blurTexture, v_texCoord + vec2(-x, -y)).rgb;
	vec3 h = texture(t_blurTexture, v_texCoord + vec2( 0.0, -y)).rgb;
	vec3 i = texture(t_blurTexture, v_texCoord + vec2( x, -y)).rgb;

	vec3 upsample = e * 4.0;
	upsample += (b + d + f + h) * 2.0;
	upsample += (a + c + g + i);
	upsample *= (1.0 / 16.0);

	vec3 base = texture(t_baseTexture, v_texCoord).rgb;
	FragColor = vec4(max(base + upsample, vec3(0.0)), 1.0);
}

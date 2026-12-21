#version 300 es
precision highp float;
precision highp int;

in vec2 v_texCoord;
out vec4 FragColor;

uniform sampler2D t_srcTexture;
uniform vec2 u_srcTexelSize;
uniform int u_isFirstPass;
uniform float u_threshold;
uniform float u_softKnee;
uniform float u_clampMax;

vec3 prefilter(vec3 c)
{
	if (any(isnan(c)) || any(isinf(c)))
		return vec3(0.0);
	c = max(c, vec3(0.0));
	float maxComp = max(c.r, max(c.g, c.b));
	if (maxComp > u_clampMax)
		c *= u_clampMax / maxComp;

	// Gate by the brightest channel so a pixel blooms as soon as any single RGB channel
	// crosses u_threshold, without subtracting u_threshold away from the pixel's radiance.
	float maxChannel = max(c.r, max(c.g, c.b));
	float halfKnee = max(u_threshold * u_softKnee * 0.5, 1e-5);
	float weight = smoothstep(u_threshold - halfKnee, u_threshold + halfKnee, maxChannel);
	return c * weight;
}

float karisWeight(vec3 col)
{
	float l = dot(col, vec3(0.2126, 0.7152, 0.0722));
	return 1.0 / (1.0 + max(l, 0.0));
}

void main()
{
	float x = u_srcTexelSize.x;
	float y = u_srcTexelSize.y;

	if (u_isFirstPass != 0)
	{
		// Pass 0: 4-tap exact 2x2 box prefilter + Karis anti-firefly weighting.
		// Sampling at +/-0.5 texels lands on all 4 source texel centers even with GL_NEAREST.
		// Weight by alpha so transparent background pixels never emit phantom bloom.
		vec4 t0 = texture(t_srcTexture, v_texCoord + vec2(-0.5 * x,  0.5 * y));
		vec4 t1 = texture(t_srcTexture, v_texCoord + vec2( 0.5 * x,  0.5 * y));
		vec4 t2 = texture(t_srcTexture, v_texCoord + vec2(-0.5 * x, -0.5 * y));
		vec4 t3 = texture(t_srcTexture, v_texCoord + vec2( 0.5 * x, -0.5 * y));
		vec3 s0 = prefilter(t0.rgb * clamp(t0.a, 0.0, 1.0));
		vec3 s1 = prefilter(t1.rgb * clamp(t1.a, 0.0, 1.0));
		vec3 s2 = prefilter(t2.rgb * clamp(t2.a, 0.0, 1.0));
		vec3 s3 = prefilter(t3.rgb * clamp(t3.a, 0.0, 1.0));

		float w0 = karisWeight(s0);
		float w1 = karisWeight(s1);
		float w2 = karisWeight(s2);
		float w3 = karisWeight(s3);
		vec3 result = (s0 * w0 + s1 * w1 + s2 * w2 + s3 * w3) / max(w0 + w1 + w2 + w3, 1e-5);
		FragColor = vec4(max(result, vec3(0.0)), 1.0);
		return;
	}

	// Subsequent passes: Jimenez 2014 13-tap energy-preserving downsample
	vec3 a = texture(t_srcTexture, v_texCoord + vec2(-2.0 * x,  2.0 * y)).rgb;
	vec3 b = texture(t_srcTexture, v_texCoord + vec2( 0.0,      2.0 * y)).rgb;
	vec3 c = texture(t_srcTexture, v_texCoord + vec2( 2.0 * x,  2.0 * y)).rgb;

	vec3 d = texture(t_srcTexture, v_texCoord + vec2(-x,  y)).rgb;
	vec3 e = texture(t_srcTexture, v_texCoord + vec2( x,  y)).rgb;

	vec3 f = texture(t_srcTexture, v_texCoord + vec2(-2.0 * x, 0.0)).rgb;
	vec3 g = texture(t_srcTexture, v_texCoord).rgb;
	vec3 h = texture(t_srcTexture, v_texCoord + vec2( 2.0 * x, 0.0)).rgb;

	vec3 i = texture(t_srcTexture, v_texCoord + vec2(-x, -y)).rgb;
	vec3 j = texture(t_srcTexture, v_texCoord + vec2( x, -y)).rgb;

	vec3 k = texture(t_srcTexture, v_texCoord + vec2(-2.0 * x, -2.0 * y)).rgb;
	vec3 l = texture(t_srcTexture, v_texCoord + vec2( 0.0,     -2.0 * y)).rgb;
	vec3 m = texture(t_srcTexture, v_texCoord + vec2( 2.0 * x, -2.0 * y)).rgb;

	vec3 downsample = g * 0.125;
	downsample += (a + c + k + m) * 0.03125;
	downsample += (b + f + h + l) * 0.0625;
	downsample += (d + e + i + j) * 0.125;

	FragColor = vec4(max(downsample, vec3(0.0)), 1.0);
}

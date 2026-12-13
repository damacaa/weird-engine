vec3 toLinear(vec3 srgb)
{
	return pow(max(srgb, vec3(0.0)), vec3(2.2));
}

vec3 toSRGB(vec3 linear)
{
	return pow(max(linear, vec3(0.0)), vec3(1.0 / 2.2));
}

// Per-channel HDR soft-shoulder tone mapper (1:1 identity below 0.82 linear).
// Compressing each channel independently lets bright lit edges naturally bend
// toward adjacent secondary hues instead of desaturating straight to flat white.
vec3 softToneMap(vec3 x)
{
	x = max(x, vec3(0.0));
	const float start = 0.82;
	const float d = 1.0 - start;
	vec3 shoulder = start + d * (1.0 - exp(-(max(x, vec3(start)) - start) / d));
	return mix(x, shoulder, step(vec3(start), x));
}

float hash(vec2 p)
{
	return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}
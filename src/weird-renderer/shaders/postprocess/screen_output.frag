#version 300 es
precision highp float;
precision highp int;

#include "../common/utils.glsl"

out vec4 FragColor;

uniform vec2 u_resolution;
uniform vec2 u_renderResolution;
uniform sampler2D t_colorTexture;

#ifdef HDR_INPUT
uniform sampler2D t_bloomTexture;
uniform float u_bloomIntensity;
#endif

uniform float u_exposure;

#ifdef COLOR_GRADING
uniform float u_saturation;
uniform float u_contrast;
#endif

#ifdef CHROMATIC_ABERRATION
uniform float u_chromaticAberrationIntensity;
#endif

#ifdef VIGNETTE
uniform float u_vignetteIntensity;
uniform float u_vignetteSmoothness;
#endif

#ifdef DITHERING
uniform float u_ditheringSpread;
uniform int u_ditheringColorCount;

const int u_bayer4[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);

float getBayer4(int x, int y)
{
	return float(u_bayer4[(x % 4) + (y % 4) * 4]) * (1.0 / 16.0) - 0.5;
}
#endif

#ifdef SURFACE_BLUR
uniform float u_surfaceBlurRadius;
uniform float u_surfaceBlurSigmaColor;

// Bilateral filter: blurs flat regions while preserving edges.
// Spatial sigma is derived from the radius so the kernel falls off naturally.
vec3 surfaceBlur(sampler2D tex, vec2 uv, vec2 texelSize)
{
	vec3 center = texture(tex, uv).rgb;
	vec3 result = vec3(0.0);
	float totalWeight = 0.0;

	float sigmaSpace = max(u_surfaceBlurRadius * 0.5, 0.5);
	float sigmaSpace2 = 2.0 * sigmaSpace * sigmaSpace;
	float sigmaColor2 = 2.0 * u_surfaceBlurSigmaColor * u_surfaceBlurSigmaColor;

	int r = int(u_surfaceBlurRadius);
	for (int y = -r; y <= r; y++)
	{
		for (int x = -r; x <= r; x++)
		{
			vec2 offset = vec2(float(x), float(y)) * texelSize;
			vec3 s = texture(tex, uv + offset).rgb;

			float spatialDist2 = float(x * x + y * y);
			vec3 diff = s - center;
			float colorDist2 = dot(diff, diff);

			float w = exp(-spatialDist2 / sigmaSpace2 - colorDist2 / sigmaColor2);
			result += s * w;
			totalWeight += w;
		}
	}
	return result / max(totalWeight, 1e-5);
}
#endif

vec3 sampleBaseColor(vec2 uv)
{
#ifdef SURFACE_BLUR
	vec2 texelSize = 1.0 / max(u_renderResolution, vec2(1.0));
	return surfaceBlur(t_colorTexture, uv, texelSize);
#else
	return texture(t_colorTexture, uv).rgb;
#endif
}

void main()
{
	vec2 screenUV = gl_FragCoord.xy / max(u_resolution.xy, vec2(1.0));

#ifdef DEBUG_SHOW_BLOOM_MASK
	vec3 col = vec3(0.0);
#elif defined(CHROMATIC_ABERRATION)
	vec2 centered = screenUV - vec2(0.5);
	float dist2 = dot(centered, centered);
	vec2 caOffset = centered * (u_chromaticAberrationIntensity * dist2 * 4.0);
	vec3 col;
	col.r = sampleBaseColor(clamp(screenUV + caOffset, 0.0, 1.0)).r;
	col.g = sampleBaseColor(screenUV).g;
	col.b = sampleBaseColor(clamp(screenUV - caOffset, 0.0, 1.0)).b;
#else
	vec3 col = sampleBaseColor(screenUV);
#endif

#ifdef HDR_INPUT
	vec3 bloom = max(texture(t_bloomTexture, screenUV).rgb, vec3(0.0));
	col = max(col, vec3(0.0)) + bloom * u_bloomIntensity;
	col *= u_exposure;
	col = toSRGB(softToneMap(col));
#endif

#ifdef DEBUG_SHOW_BLOOM_MASK
	FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
	return;
#endif

#ifdef COLOR_GRADING
#ifndef HDR_INPUT
	if (abs(u_exposure - 1.0) > 1e-4)
	{
		col = toSRGB(softToneMap(toLinear(clamp(col, 0.0, 1.0)) * u_exposure));
	}
#endif
	float gradeLuma = dot(col, vec3(0.2126, 0.7152, 0.0722));
	col = mix(vec3(gradeLuma), col, u_saturation);
	col = (col - vec3(0.5)) * u_contrast + vec3(0.5);
	col = clamp(col, 0.0, 1.0);
#endif

#ifdef VIGNETTE
	vec2 vigPos = (screenUV - vec2(0.5)) * 2.0;
	float vigDist = length(vigPos);
	float vigSmooth = max(u_vignetteSmoothness, 0.05);
	float vigMask = smoothstep(1.42 - vigSmooth * 1.1, 1.42, vigDist);
	col *= 1.0 - vigMask * clamp(u_vignetteIntensity, 0.0, 1.0);
#endif

#ifdef DITHERING
	// Map fragment coordinates to render resolution space for consistent dithering
	vec2 renderCoord = gl_FragCoord.xy * (u_renderResolution / max(u_resolution, vec2(1.0)));
	int x = int(renderCoord.x);
	int y = int(renderCoord.y);

	col += u_ditheringSpread * getBayer4(x, y);

	vec3 levels = vec3(u_ditheringColorCount);

	col = floor(col * levels + 0.5) / levels;
#endif

	FragColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}

#version 300 es
precision highp float;
precision highp int;

#include "../common/utils.glsl"

layout(location = 0) out vec4 FragColor;

in vec2 v_texCoord;

uniform mat4 u_camMatrix;
uniform vec2 u_resolution;
uniform float u_time;

// Core geometry & material textures
uniform sampler2D t_colorTexture;			// Screen-space blended linear RGBA (albedo.rgb, opacity)
uniform sampler2D t_propsTexture;			// Screen-space blended (emission, subsurface, roughness, inside)
uniform sampler2D t_distanceSampledTexture; // Screen-space raw signed SDF (strictly determines inside/outside)
uniform sampler2D t_backgroundTexture;		// Screen-space sRGB background (or world buffer for UI)
uniform sampler2D t_rawDistanceOverscan;	// Overscan raw signed SDF (GL_LINEAR, inside/outside & raw normals)
uniform sampler2D t_floodTexture;			// Overscan unsigned JFA: (.xy = deltaUV, .z = unsignedDist, .w = valid)

uniform ivec2 u_distResolution;
uniform float u_overscan;

// AO / shadow parameters
uniform float u_ambienOcclusionRadius;
uniform float u_ambienOcclusionStrength;
uniform vec3 u_shadowTint; // sRGB shadow transmittance tint derived from background color

// Liquid SSS & Apple Liquid Glass parameters
uniform float u_refractionIntensity;
uniform float u_sssStrength;
uniform float u_sssRadius;		// Screen-height normalized SSS penetration radius
uniform float u_liquidBevelWidth; // Screen-height normalized curved dome bezel width
uniform float u_glassDispersion;  // Prismatic RGB chromatic split strength on curved glass bezels

struct Light2D
{
	int type;			// 0 = Directional, 1 = Point, 2 = Cone
	vec2 position;		// World position
	vec2 direction;		// Normalized direction (toward light for Directional; forward axis for Cone)
	vec4 color;			// sRGB color in .rgb, intensity in .a
	float radius;		// Attenuation radius (Point & Cone)
	float coneAngle;	// Cone half-angle in radians
	float conePenumbra; // Cone penumbra angle in radians
	int castShadows;	// 1 = true, 0 = false
};

uniform int u_numLights;
uniform Light2D u_lights[8];

const int MAX_SHADOW_STEPS = 96;
const float SHADOW_VALUE = 0.80;
const float SHORT_SHADOW_WORLD_DIST = 0.45;

// 8-tap golden-angle Vogel disk offsets for smooth frosted liquid glass blur
const vec2 VOGEL_8[8] = vec2[8](vec2(0.3536, 0.0000), vec2(-0.4519, 0.4132), vec2(0.0681, -0.7038),
								vec2(0.5621, 0.5698), vec2(-0.8407, -0.1592), vec2(0.6295, -0.6808),
								vec2(-0.0772, 0.9355), vec2(-0.6248, -0.7775));

// -----------------------------------------------------------------------------
// Color & coordinate helpers
// -----------------------------------------------------------------------------

float luma(vec3 c)
{
	return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

// Color-preserving HDR soft-shoulder tone mapper (exact 1:1 identity below 0.82 linear
// so palette colors stay faithful, with smooth C1 rolloff on HDR emitters & glass glints).
vec3 softToneMap(vec3 x)
{
	x = max(x, vec3(0.0));
	float peak = max(x.r, max(x.g, x.b));
	const float startCompression = 0.82;
	if (peak <= startCompression)
	{
		return x;
	}
	float d = 1.0 - startCompression;
	float newPeak = startCompression + d * (1.0 - exp(-(peak - startCompression) / d));
	float tDesat = clamp((peak - startCompression) / (peak + 2.2), 0.0, 1.0);
	float desat = tDesat * tDesat * 0.78;
	vec3 scaled = x * (newPeak / peak);
	return mix(scaled, vec3(newPeak), desat);
}

vec2 toOverscanUV(vec2 screenUV)
{
	return 0.5 + (screenUV - 0.5) / (1.0 + u_overscan);
}

vec2 toScreenUV(vec2 overscanUV)
{
	return 0.5 + (overscanUV - 0.5) * (1.0 + u_overscan);
}

bool inUnit(vec2 uv)
{
	return uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0;
}

// Converts raw distance texture value to overscan-width isotropic UV units
float rawToIso(float rawDist)
{
#ifdef UI_PIPELINE
	return (rawDist * 2.0) / (1.0 + u_overscan);
#else
	return rawDist / (1.0 + u_overscan);
#endif
}

// -----------------------------------------------------------------------------
// Signed distance & smooth JFA normal reconstruction
// -----------------------------------------------------------------------------

#ifdef JFA_NORMALS
// Exact signed Euclidean distance at an integer JFA texel (sign from raw SDF, magnitude from JFA)
float fetchSignedJfaTexel(ivec2 c, out bool valid)
{
	float r = rawToIso(texelFetch(t_rawDistanceOverscan, c, 0).x);
	vec4 f = texelFetch(t_floodTexture, c, 0);
	valid = f.w > 0.5;
	return valid ? ((r <= 0.0 ? -1.0 : 1.0) * f.z) : r;
}
#endif

// Reconstructs smooth signed distance (overscan-width isotropic UV units) using:
//   - raw signed SDF for inside/outside sign
//   - unsigned JFA Euclidean distance everywhere else (both inside and outside)
// Near the zero contour (< 1.8 texels), performs exact signed 2x2 bilinear interpolation
// (applying each corner's sign BEFORE mixing) so unsigned |d| never folds across d == 0.
// Away from the contour, requires flood.w > 0.999 so unseeded short-reach texels (1000.0)
// can never leak in through bilinear filtering.
float sampleSignedIso(vec2 overscanUV, float jfaTexelIso)
{
	float rawIso = rawToIso(texture(t_rawDistanceOverscan, overscanUV).x);
#ifdef JFA_NORMALS
	if (abs(rawIso) < 1.8 * jfaTexelIso)
	{
		vec2 res = max(vec2(u_distResolution), vec2(1.0));
		ivec2 maxC = max(u_distResolution - ivec2(1), ivec2(0));
		vec2 p = overscanUV * res - vec2(0.5);
		ivec2 c0 = ivec2(floor(p));
		vec2 f = clamp(p - vec2(c0), vec2(0.0), vec2(1.0));

		bool v00, v10, v01, v11;
		float d00 = fetchSignedJfaTexel(clamp(c0, ivec2(0), maxC), v00);
		float d10 = fetchSignedJfaTexel(clamp(c0 + ivec2(1, 0), ivec2(0), maxC), v10);
		float d01 = fetchSignedJfaTexel(clamp(c0 + ivec2(0, 1), ivec2(0), maxC), v01);
		float d11 = fetchSignedJfaTexel(clamp(c0 + ivec2(1, 1), ivec2(0), maxC), v11);

		if (v00 && v10 && v01 && v11)
		{
			return mix(mix(d00, d10, f.x), mix(d01, d11, f.x), f.y);
		}
		return rawIso;
	}

	vec4 flood = texture(t_floodTexture, overscanUV);
	if (flood.w > 0.999)
	{
		return (rawIso <= 0.0 ? -1.0 : 1.0) * flood.z;
	}
#endif
	return rawIso;
}

// 4-tap isotropic central difference of the reconstructed signed distance field
vec2 sampleSignedGradIso(vec2 overscanUV, float epsIso, float aspectRatio, float jfaTexelIso)
{
	vec2 ex = vec2(epsIso, 0.0);
	vec2 ey = vec2(0.0, epsIso * aspectRatio);
	float dR = sampleSignedIso(clamp(overscanUV + ex, 0.0, 1.0), jfaTexelIso);
	float dL = sampleSignedIso(clamp(overscanUV - ex, 0.0, 1.0), jfaTexelIso);
	float dT = sampleSignedIso(clamp(overscanUV + ey, 0.0, 1.0), jfaTexelIso);
	float dB = sampleSignedIso(clamp(overscanUV - ey, 0.0, 1.0), jfaTexelIso);
	return vec2(dR - dL, dT - dB) / max(2.0 * epsIso, 1e-6);
}

// 8-tap isotropic Sobel gradient for smooth medial-axis-aware interior normals
vec2 sampleSmoothGradIso(vec2 overscanUV, float epsIso, float aspectRatio, float jfaTexelIso)
{
	float ex = epsIso;
	float ey = epsIso * aspectRatio;
	float tl = sampleSignedIso(clamp(overscanUV + vec2(-ex, ey), 0.0, 1.0), jfaTexelIso);
	float tc = sampleSignedIso(clamp(overscanUV + vec2(0.0, ey), 0.0, 1.0), jfaTexelIso);
	float tr = sampleSignedIso(clamp(overscanUV + vec2(ex, ey), 0.0, 1.0), jfaTexelIso);
	float ml = sampleSignedIso(clamp(overscanUV + vec2(-ex, 0.0), 0.0, 1.0), jfaTexelIso);
	float mr = sampleSignedIso(clamp(overscanUV + vec2(ex, 0.0), 0.0, 1.0), jfaTexelIso);
	float bl = sampleSignedIso(clamp(overscanUV + vec2(-ex, -ey), 0.0, 1.0), jfaTexelIso);
	float bc = sampleSignedIso(clamp(overscanUV + vec2(0.0, -ey), 0.0, 1.0), jfaTexelIso);
	float br = sampleSignedIso(clamp(overscanUV + vec2(ex, -ey), 0.0, 1.0), jfaTexelIso);

	float gx = (tr + 2.0 * mr + br) - (tl + 2.0 * ml + bl);
	float gy = (tl + 2.0 * tc + tr) - (bl + 2.0 * bc + br);
	return vec2(gx, gy) / max(8.0 * epsIso, 1e-6);
}

// Smooth pure raw SDF normal sampled from GL_LINEAR t_rawDistanceOverscan (never GL_NEAREST!)
vec2 sampleRawNormalIso(vec2 overscanUV, float aspectRatio, float jfaTexelIso)
{
	float ex = max(0.85 * jfaTexelIso, 1e-4);
	float ey = ex * aspectRatio;
	float tl = texture(t_rawDistanceOverscan, clamp(overscanUV + vec2(-ex, ey), 0.0, 1.0)).x;
	float tc = texture(t_rawDistanceOverscan, clamp(overscanUV + vec2(0.0, ey), 0.0, 1.0)).x;
	float tr = texture(t_rawDistanceOverscan, clamp(overscanUV + vec2(ex, ey), 0.0, 1.0)).x;
	float ml = texture(t_rawDistanceOverscan, clamp(overscanUV + vec2(-ex, 0.0), 0.0, 1.0)).x;
	float mr = texture(t_rawDistanceOverscan, clamp(overscanUV + vec2(ex, 0.0), 0.0, 1.0)).x;
	float bl = texture(t_rawDistanceOverscan, clamp(overscanUV + vec2(-ex, -ey), 0.0, 1.0)).x;
	float bc = texture(t_rawDistanceOverscan, clamp(overscanUV + vec2(0.0, -ey), 0.0, 1.0)).x;
	float br = texture(t_rawDistanceOverscan, clamp(overscanUV + vec2(ex, -ey), 0.0, 1.0)).x;

	vec2 g = vec2((tr + 2.0 * mr + br) - (tl + 2.0 * ml + bl), (tl + 2.0 * tc + tr) - (bl + 2.0 * bc + br));
	float len2 = dot(g, g);
	return (len2 > 1e-14) ? g * inversesqrt(len2) : vec2(0.0, 1.0);
}

// Safe unsigned distance lookup for sphere tracing (ignores unseeded 1000.0 bilinear neighbors)
float sampleSafeUnsignedIso(vec2 overscanUV, float rawIso)
{
#ifdef JFA_NORMALS
	vec4 flood = texture(t_floodTexture, overscanUV);
	if (flood.w > 0.999)
	{
		return flood.z;
	}
#endif
	return abs(rawIso);
}

// -----------------------------------------------------------------------------
// Isotropic SDF soft shadows & background shading
// -----------------------------------------------------------------------------

// Returns soft-shadow visibility in [0, 1] with uniform solid occlusion across all shapes.
// When fadeWithDistance is true (short shadows), distance fade is applied per-step inside min()
// so overlapping lobes never produce discontinuous shadow notches.
float traceSoftShadowIso(vec2 startOverscanUV, vec2 unitDirIso, float maxDistIso, float k, float aspectRatio,
						 float jfaTexelIso, bool fadeWithDistance)
{
	if (maxDistIso <= 1e-5)
	{
		return 1.0;
	}

	vec2 dirUV = vec2(unitDirIso.x, unitDirIso.y * aspectRatio);
	float minStep = max(0.75 * jfaTexelIso, 1e-4);

	float startRaw = rawToIso(texture(t_rawDistanceOverscan, startOverscanUV).x);
	float startDist = sampleSafeUnsignedIso(startOverscanUV, startRaw);
	if (startRaw > 0.0 && startDist >= maxDistIso)
	{
		return 1.0;
	}

	float res = 1.0;
	float t = (startRaw > 0.0) ? max(minStep, startDist * 0.5) : minStep;

	for (int i = 0; i < MAX_SHADOW_STEPS; ++i)
	{
		if (t >= maxDistIso)
		{
			break;
		}

		vec2 uv = startOverscanUV + dirUV * t;
		if (!inUnit(uv))
		{
			break;
		}

		float stepFade = fadeWithDistance ? (1.0 - smoothstep(maxDistIso * 0.25, maxDistIso, t)) : 1.0;
		float rawIso = rawToIso(texture(t_rawDistanceOverscan, uv).x);
		if (rawIso <= 0.0)
		{
			// Since t increases monotonically, no farther hit can darken res more than this one
			return min(res, 1.0 - stepFade);
		}

		float uDist = sampleSafeUnsignedIso(uv, rawIso);
		float penumbra = clamp(k * uDist / max(t, minStep), 0.0, 1.0);
		float faded = mix(1.0, penumbra, stepFade);
		res = min(res, faded);
		if (res <= 1.0 - stepFade + 0.005 && penumbra < 0.02)
		{
			return res;
		}

		t += max(uDist * 0.95, minStep);
	}

	return clamp(res, 0.0, 1.0);
}

float evalDirectionalShadow(vec2 oUV, vec2 rd, float zoom, float aspectRatio, float overscanScale, float jfaTexelIso)
{
#ifdef LONG_SHADOWS
	return traceSoftShadowIso(oUV, rd, 1.45, 14.0, aspectRatio, jfaTexelIso, false);
#else
	float farIso = min(1.45, SHORT_SHADOW_WORLD_DIST / max(zoom * overscanScale, 1e-4));
	return traceSoftShadowIso(oUV, rd, farIso, 3.5, aspectRatio, jfaTexelIso, true);
#endif
}

// Integrates solid optical thickness (in overscan-width iso units) starting inside a shape and
// marching straight along +rd toward a light. Uses exact fractional crossing on raw SDF sign
// changes (scale-invariant on warped SDFs like sine waves) and unsigned JFA for safe steps.
// Eliminates concave-corner Voronoi fan wedges and colliding-shape blockiness.
float traceSubsurfaceDepthIso(vec2 startOverscanUV, vec2 unitDirIso, float maxOptIso, float maxAirDistIso,
							  float maxTotalDistIso, float aspectRatio, float jfaTexelIso, bool checkExternalShadows,
							  bool fadeWithDistance)
{
	if (maxOptIso <= 1e-5)
	{
		return 0.0;
	}

	vec2 dirUV = vec2(unitDirIso.x, unitDirIso.y * aspectRatio);
	float minInStep = max(0.85 * jfaTexelIso, 1e-4);
	float minAirStep = max(0.75 * jfaTexelIso, 1e-4);

	float prevRaw = rawToIso(texture(t_rawDistanceOverscan, startOverscanUV).x);
	float prevU = sampleSafeUnsignedIso(startOverscanUV, prevRaw);
	bool everInside = prevRaw <= 0.0;
	bool hasExited = false;
	float exitT = 0.0;

	float t = 0.0;
	float inDist = 0.0;

	for (int i = 0; i < 48; ++i)
	{
		if (inDist >= maxOptIso || t >= maxTotalDistIso)
		{
			break;
		}
		if (hasExited && (!checkExternalShadows || (t - exitT) >= maxAirDistIso))
		{
			break;
		}

		float dt = (prevRaw <= 0.0) ? max(prevU * 0.88, minInStep) : max(prevU * 0.95, minAirStep);
		float nextT = min(t + dt, maxTotalDistIso);
		dt = nextT - t;
		if (dt <= 1e-6)
		{
			break;
		}

		vec2 nextUV = startOverscanUV + dirUV * nextT;
		if (!inUnit(nextUV))
		{
			// If still inside solid at the overscan edge, assume solid continues off-screen
			if (prevRaw <= 0.0)
			{
				inDist = maxOptIso;
			}
			break;
		}

		float nextRaw = rawToIso(texture(t_rawDistanceOverscan, nextUV).x);
		float nextU = sampleSafeUnsignedIso(nextUV, nextRaw);

		float segIn = 0.0;
		bool exitedNow = false;
		float exitFrac = 0.0;

		if (prevRaw <= 0.0 && nextRaw <= 0.0)
		{
			segIn = dt;
			everInside = true;
		}
		else if (prevRaw <= 0.0 && nextRaw > 0.0)
		{
			exitFrac = clamp(-prevRaw / max(nextRaw - prevRaw, 1e-6), 0.0, 1.0);
			segIn = dt * exitFrac;
			everInside = true;
			exitedNow = true;
		}
		else if (prevRaw > 0.0 && nextRaw <= 0.0)
		{
			float enterFrac = clamp(-nextRaw / max(prevRaw - nextRaw, 1e-6), 0.0, 1.0);
			segIn = dt * enterFrac;
			everInside = true;
		}
		else
		{
			if (!hasExited && (everInside || nextT > 2.0 * jfaTexelIso))
			{
				// Outer AA fringe pixel heading straight away into open air
				hasExited = true;
				exitT = t;
			}
			else if (hasExited)
			{
				// Soft cone coverage when grazing past a wave crest or hole eliminates sharp 1/sqrt(dy) tangent lines
				float airMid = max(0.5 * (t + nextT) - exitT, 0.0);
				float coneR = airMid * 0.22;
				float minU = min(prevU, nextU);
				if (coneR > jfaTexelIso && minU < coneR)
				{
					float graze = smoothstep(coneR, 0.0, minU);
					segIn = dt * graze * 0.65;
				}
			}
		}

		if (segIn > 0.0)
		{
			float weight = 1.0;
			if (hasExited && fadeWithDistance)
			{
				float airT = max(t - exitT, 0.0);
				weight = 1.0 - smoothstep(maxAirDistIso * 0.25, maxAirDistIso, airT);
			}
			inDist += segIn * weight;
		}

		if (exitedNow && !hasExited)
		{
			hasExited = true;
			exitT = t + dt * exitFrac;
		}

		t = nextT;
		prevRaw = nextRaw;
		prevU = nextU;
	}

	// Conservative finish if step cap is reached while still deep inside solid
	if (prevRaw <= 0.0 && t < maxTotalDistIso && inDist < maxOptIso)
	{
		inDist += prevU;
	}

	return min(inDist, maxOptIso);
}

// Shades a linear background pixel (used directly outside shapes and behind refracting glass)
vec3 shadeBackgroundLinear(vec2 sampleScreenUV, vec3 bgLinear, float zoom, float aspectRatio, float overscanScale,
						   float jfaTexelIso, vec3 shadowTintLin, bool includeLocalLightGlow)
{
	vec2 oUV = toOverscanUV(sampleScreenUV);
	float rawIso = rawToIso(texture(t_rawDistanceOverscan, oUV).x);
	float uDistIso = sampleSafeUnsignedIso(oUV, rawIso);
	float outerDistH = max(rawIso > 0.0 ? uDistIso : 0.0, 0.0) * overscanScale * aspectRatio;

	float minShadow = 1.0;
	vec3 localGlow = vec3(0.0);

#ifdef SHADOWS_ENABLED
	if (rawIso > 0.0)
	{
		if (u_numLights == 0)
		{
			float vis = evalDirectionalShadow(oUV, vec2(0.70710678, 0.70710678), zoom, aspectRatio, overscanScale,
											  jfaTexelIso);
			minShadow = mix(SHADOW_VALUE, 1.0, vis);
		}
		else
		{
			vec2 ndc = 2.0 * sampleScreenUV - 1.0;
			ndc.x *= aspectRatio;
			vec2 worldPos = zoom * ndc - u_camMatrix[3].xy;
			float worldToIso = 1.0 / max(2.0 * zoom * aspectRatio * overscanScale, 1e-5);

			for (int i = 0; i < u_numLights && i < 8; ++i)
			{
				Light2D light = u_lights[i];
				if (light.type == 0) // Directional
				{
					if (light.castShadows != 0)
					{
						float vis = evalDirectionalShadow(oUV, normalize(light.direction), zoom, aspectRatio,
														  overscanScale, jfaTexelIso);
						minShadow = min(minShadow, mix(SHADOW_VALUE, 1.0, vis));
					}
				}
				else // Point (1) or Cone (2)
				{
					vec2 toLight = light.position - worldPos;
					float distWorld = length(toLight);
					if (distWorld >= light.radius || light.radius <= 1e-5)
					{
						continue;
					}
					float att = clamp(1.0 - distWorld / light.radius, 0.0, 1.0);
					att *= att;

					vec2 rd = (distWorld > 1e-5) ? (toLight / distWorld) : vec2(0.0, 1.0);
					float factor = att;
					if (light.type == 2)
					{
						vec2 coneDir = normalize(light.direction);
						float cosAngle = dot(-rd, coneDir);
						float innerCos = cos(light.coneAngle - light.conePenumbra);
						float outerCos = cos(light.coneAngle);
						float coneFactor = clamp((cosAngle - outerCos) / max(innerCos - outerCos, 1e-4), 0.0, 1.0);
						factor *= smoothstep(0.0, 1.0, coneFactor);
					}
					if (factor <= 1e-4)
					{
						continue;
					}

					float vis = 1.0;
					if (light.castShadows != 0)
					{
						vis = traceSoftShadowIso(oUV, rd, distWorld * worldToIso, 10.0, aspectRatio, jfaTexelIso, false);
						minShadow = min(minShadow, mix(1.0, mix(SHADOW_VALUE, 1.0, vis), factor));
					}
					if (includeLocalLightGlow)
					{
						localGlow += toLinear(light.color.rgb) * (light.color.a * factor * vis);
					}
				}
			}
		}
	}
#endif

	// Soft tinted contact AO around exterior boundaries (gentle around low-alpha crystal glass)
	float maxAoH = u_ambienOcclusionRadius * 0.001;
	float contactAO = 1.0;
	if (rawIso > 0.0 && maxAoH > 1e-6 && outerDistH < maxAoH)
	{
		float nearAlpha = 1.0;
#ifdef JFA_NORMALS
		ivec2 jMax = max(u_distResolution - ivec2(1), ivec2(0));
		ivec2 jCoord = clamp(ivec2(floor(oUV * vec2(u_distResolution))), ivec2(0), jMax);
		vec4 fNear = texelFetch(t_floodTexture, jCoord, 0);
		if (fNear.w > 0.5)
		{
			vec2 jCenter = (vec2(jCoord) + vec2(0.5)) / max(vec2(u_distResolution), vec2(1.0));
			vec2 surfScreenUV = toScreenUV(clamp(jCenter + fNear.xy, 0.0, 1.0));
			if (inUnit(surfScreenUV))
			{
				nearAlpha = clamp(texture(t_colorTexture, surfScreenUV).a, 0.0, 1.0);
			}
		}
#endif
		float glassAoScale = mix(0.22, 1.0, smoothstep(0.0, 0.75, nearAlpha));
		float rawContact = smoothstep(0.0, maxAoH, outerDistH);
		contactAO = mix(1.0, rawContact, clamp(u_ambienOcclusionStrength * 1.15 * glassAoScale, 0.0, 0.85));
	}

	float litFactor = clamp((minShadow - SHADOW_VALUE) / (1.0 - SHADOW_VALUE), 0.0, 1.0);
	vec3 shadowTrans = mix(shadowTintLin, vec3(1.0), litFactor);
	vec3 contactTrans = mix(mix(shadowTintLin * 0.75, vec3(1.0), 0.25), vec3(1.0), contactAO);
	vec3 shadedBg = bgLinear * shadowTrans * contactTrans;

	if (includeLocalLightGlow)
	{
		shadedBg += localGlow * (bgLinear * 0.65 + vec3(0.12));
	}
	return shadedBg;
}

// -----------------------------------------------------------------------------
// Main
// -----------------------------------------------------------------------------

void main()
{
	vec2 screenUV = v_texCoord;
	float aspectRatio = u_resolution.x / max(u_resolution.y, 1.0);
	float invAspect = 1.0 / max(aspectRatio, 1e-5);
	float overscanScale = 1.0 + u_overscan;
	float zoom = max(-u_camMatrix[3].z, 1e-4);

	float jfaTexelIso = 1.0 / max(float(u_distResolution.x), 1.0);
	vec2 overscanUV = toOverscanUV(screenUV);

	// 1. Raw signed distance strictly determines inside/outside and antialiased silhouette
	float rawDist = texture(t_distanceSampledTexture, screenUV).x;
	float rawIso = rawToIso(rawDist);
	bool isInside = rawDist <= 0.0;

#ifdef ANTIALIASING
	float maxSmoothing = 2.0 * overscanScale / max(u_resolution.y, 1.0);
	float smoothing = min(fwidth(rawDist), maxSmoothing);
	float shapeFactor = 1.0 - smoothstep(-smoothing, smoothing, rawDist);
#else
	float shapeFactor = isInside ? 1.0 : 0.0;
#endif

	// 2. Blended linear material color & properties
	vec4 colorSample = texture(t_colorTexture, screenUV);
	vec4 propsSample = texture(t_propsTexture, screenUV);
	vec3 albedoLinear = clamp(colorSample.rgb, vec3(0.0), vec3(1.0));
	float alpha = clamp(colorSample.a, 0.0, 1.0);
	float emission = max(propsSample.x, 0.0);
	float matSSS = clamp(propsSample.y, 0.0, 2.0);
	float roughness = clamp(propsSample.z, 0.0, 1.0);

#ifdef DEBUG_SHOW_COLORS
	FragColor = vec4(toSRGB(albedoLinear), 1.0);
	return;
#endif

	// 3. Corrected Euclidean distance from unsigned JFA (sign from raw SDF)
#ifdef JFA_NORMALS
	ivec2 jfaMax = max(u_distResolution - ivec2(1), ivec2(0));
	ivec2 jfaCoord = clamp(ivec2(floor(overscanUV * vec2(u_distResolution))), ivec2(0), jfaMax);
	vec4 floodNearest = texelFetch(t_floodTexture, jfaCoord, 0);
	bool jfaValid = floodNearest.w > 0.5;
	float blendedSignedIso = sampleSignedIso(overscanUV, jfaTexelIso);
	float uDistIso = jfaValid ? abs(blendedSignedIso) : abs(rawIso);
#else
	vec4 floodNearest = vec4(0.0, 0.0, abs(rawIso), 0.0);
	bool jfaValid = false;
	float blendedSignedIso = rawIso;
	float uDistIso = abs(rawIso);
#endif

	float isoToScreenH = overscanScale * aspectRatio;
	float innerDepthH = max(-blendedSignedIso, 0.0) * isoToScreenH;

#if defined(DEBUG_SHOW_DISTANCE) || defined(DEBUG_SHOW_LIGHTING_DISTANCE)
	float jfaScreenW = blendedSignedIso * overscanScale;
#if defined(DEBUG_SHOW_DISTANCE) && defined(DEBUG_SHOW_LIGHTING_DISTANCE)
	float debugSource = (mod(u_time, 2.0) < 1.0) ? rawDist : jfaScreenW;
#elif defined(DEBUG_SHOW_DISTANCE)
	float debugSource = rawDist;
#else
	float debugSource = jfaScreenW;
#endif
	float dd = 0.5 * debugSource;
	float rings = 0.5 * (cos(500.0 * dd) + 1.0);
	vec3 debugCol = dd > 0.0 ? mix(vec3(1.0), vec3(0.2), rings)
							 : clamp(dd + 1.0, 0.2, 1.0) * mix(vec3(1.0, 0.2, 0.2), vec3(0.95, 0.55, 0.55), rings);
	FragColor = vec4(debugCol, 1.0);
	return;
#endif

	// 4. Lossless passthrough for UI pipeline outside UI shapes (avoids double tone-mapping world buffer)
	vec3 rawBgSRGB = texture(t_backgroundTexture, screenUV).rgb;
#ifdef UI_PIPELINE
	if (shapeFactor <= 1e-4)
	{
		float outerDistH = max(blendedSignedIso, 0.0) * isoToScreenH;
		float maxAoH = u_ambienOcclusionRadius * 0.001;
		if (u_ambienOcclusionStrength <= 1e-4 || outerDistH >= maxAoH)
		{
			FragColor = vec4(rawBgSRGB, 1.0);
			return;
		}
	}
#endif

	vec3 bgLinear = toLinear(rawBgSRGB);
	vec3 shadowTintLin = toLinear(u_shadowTint);

	// 5. Shaded unrefracted background (early-out outside shapes — skips all normal & bevel math!)
	vec3 shadedBg = bgLinear;
	if (shapeFactor < 0.999)
	{
		shadedBg =
			shadeBackgroundLinear(screenUV, bgLinear, zoom, aspectRatio, overscanScale, jfaTexelIso, shadowTintLin, true);
	}

	if (shapeFactor <= 1e-4)
	{
#ifdef UI_PIPELINE
		FragColor = vec4(toSRGB(clamp(shadedBg, 0.0, 1.0)), 1.0);
#else
		FragColor = vec4(toSRGB(softToneMap(shadedBg)), 1.0);
#endif
		return;
	}

	// 6. Smooth medial-axis-aware 2D & 2.5D normals from unsigned JFA
	vec2 rawN = sampleRawNormalIso(overscanUV, aspectRatio, jfaTexelIso);
	vec2 normalSharp = rawN;
	vec2 normalSmooth = rawN;
	float medialFade = 1.0;

	float bevelH = max(u_liquidBevelWidth, 0.002);
	float bevelIso = bevelH / max(isoToScreenH, 1e-5);
	float sssRadH = max(u_sssRadius * (0.65 + 0.55 * matSSS), 0.002);

#ifdef JFA_NORMALS
	if (jfaValid)
	{
		vec2 gSharp = sampleSignedGradIso(overscanUV, max(1.0 * jfaTexelIso, 1e-4), aspectRatio, jfaTexelIso);
		float gsLen2 = dot(gSharp, gSharp);
		vec2 jfaSharpN = (gsLen2 > 1e-8) ? gSharp * inversesqrt(gsLen2) : rawN;
		vec2 blendedSharp = mix(rawN, jfaSharpN, smoothstep(0.5 * jfaTexelIso, 2.0 * jfaTexelIso, uDistIso));
		float bsLen2 = dot(blendedSharp, blendedSharp);
		normalSharp = (bsLen2 > 1e-8) ? blendedSharp * inversesqrt(bsLen2) : rawN;

		// Depth-adaptive Sobel radius: crisp edges near perimeter, rounded off across medial axes
		float smoothRadius = clamp(max(1.8 * jfaTexelIso, uDistIso * 0.55), 1.8 * jfaTexelIso,
								   max(6.5 * jfaTexelIso, bevelIso * 0.42));
		vec2 gSmooth = sampleSmoothGradIso(overscanUV, smoothRadius, aspectRatio, jfaTexelIso);
		float gMag = length(gSmooth);
		if (gMag > 1e-4)
		{
			normalSmooth = mix(rawN, gSmooth / gMag, smoothstep(0.25 * jfaTexelIso, 1.75 * jfaTexelIso, uDistIso));
			float nsLen2 = dot(normalSmooth, normalSmooth);
			normalSmooth = (nsLen2 > 1e-8) ? normalSmooth * inversesqrt(nsLen2) : normalSharp;
		}
		else
		{
			normalSmooth = normalSharp;
		}
		float ridgeWeight = smoothstep(0.12, 0.94, gMag);
		medialFade = mix(1.0, ridgeWeight, smoothstep(0.8 * jfaTexelIso, 3.0 * jfaTexelIso, uDistIso));
	}
#endif

	// 2.5D curved dome normal (used for Liquid Glass refraction/highlights & debug normal view)
	float glassness = 1.0 - alpha;
	float depthT = clamp(innerDepthH / bevelH, 0.0, 1.0);
	float invT = 1.0 - depthT;
	float bevelExp = mix(1.55, 2.05, glassness);
	float maxTilt = mix(0.86, 0.94, glassness);
	vec2 nXY = normalSmooth * (pow(invT, bevelExp) * maxTilt * medialFade);
	vec3 normal3D = normalize(vec3(nXY, sqrt(max(1.0 - dot(nXY, nXY), 0.04))));

	vec2 snXY = normalSharp * (pow(invT, 3.2) * 0.95 * mix(1.0, medialFade, smoothstep(0.0, 0.25, depthT)));
	vec3 normal3DSharp = normalize(vec3(snXY, sqrt(max(1.0 - dot(snXY, snXY), 0.04))));

#ifdef DEBUG_SHOW_NORMALS
	vec3 dbgN = normal3D * 0.5 + 0.5;
#ifdef UI_PIPELINE
	vec3 dbgBg = toSRGB(clamp(shadedBg, 0.0, 1.0));
#else
	vec3 dbgBg = toSRGB(softToneMap(shadedBg));
#endif
	FragColor = vec4(mix(dbgBg, dbgN, shapeFactor), 1.0);
	return;
#endif

	// 7. World position & smooth continuous silhouette point (used only on thin glass/non-SSS rims)
	vec2 ndc = 2.0 * screenUV - 1.0;
	ndc.x *= aspectRatio;
	vec2 worldPos = zoom * ndc - u_camMatrix[3].xy;
	float worldToIso = 1.0 / max(2.0 * zoom * aspectRatio * overscanScale, 1e-5);
	vec2 contSurfUV =
		clamp(overscanUV + vec2(normalSharp.x, normalSharp.y * aspectRatio) * max(-blendedSignedIso, 0.0), 0.0, 1.0);

	// 8. Direct lighting: physical optical-depth SSS along +rd + continuous glass bezel highlights
	bool isGlass = alpha < 0.995;
	float sssGain = u_sssStrength * matSSS;
	float pxH = 1.0 / max(u_resolution.y, 1.0);
	float edgePxH = clamp(sssRadH * 0.12, 2.0 * pxH, 5.0 * pxH);
	float softDecayH = max(sssRadH * 0.65, 0.002);
	float maxOptH = softDecayH * 4.2;
	float maxOptIso = maxOptH / max(isoToScreenH, 1e-5);
	float rimOffsetIso = max(2.2 * jfaTexelIso, 1e-3);
	float rimSmoothW = smoothstep(0.0, edgePxH * 1.6, innerDepthH);
	vec2 rimNormRaw = mix(normalSharp, normalSmooth, rimSmoothW);
	float rnLen2 = dot(rimNormRaw, rimNormRaw);
	vec2 rimNormal = (rnLen2 > 1e-8) ? (rimNormRaw * inversesqrt(rnLen2)) : normalSmooth;
	float rimMedial = mix(1.0, medialFade, rimSmoothW);

#ifdef SUBSURFACE_SCATTERING
	bool needSss = (sssGain > 1e-4) && (innerDepthH < maxOptH);
	bool needFallbackRim = false;
#else
	bool needSss = false;
	bool needFallbackRim = innerDepthH < max(4.0 / max(u_resolution.y, 1.0), 0.005);
#endif
	bool needGlassRim = isGlass && (innerDepthH < bevelH * 1.15);

#ifdef LONG_SHADOWS
	float dirMaxAirIso = 1.45;
	bool dirFadeShadow = false;
#else
	float dirMaxAirIso = min(1.45, SHORT_SHADOW_WORLD_DIST / max(zoom * overscanScale, 1e-4));
	bool dirFadeShadow = true;
#endif

	vec3 sssShallowAccum = vec3(0.0);
	vec3 sssSoftAccum = vec3(0.0);
	vec3 directFrontRim = vec3(0.0);
	vec3 directOppRim = vec3(0.0);
	vec3 glassSpecular = vec3(0.0);
	vec3 directDiffuseColor = vec3(0.0);

	float specExp = mix(110.0, 14.0, roughness * roughness);
	float specNorm = mix(0.95, 0.22, roughness);
	float rimSpecExp = mix(42.0, 8.0, roughness);
	float bevelSpecMask = smoothstep(0.0, 0.35, invT) * smoothstep(0.0, 0.72, medialFade);
	float rimSpecMask = smoothstep(0.0, 0.55, invT) * smoothstep(0.0, 0.78, medialFade);
	const vec3 V = vec3(0.0, 0.0, 1.0);

	if (u_numLights == 0)
	{
		vec2 rd = vec2(0.70710678, 0.70710678);
		vec3 sunCol = vec3(1.0);
		float ndlSharp = max(dot(normalSharp, rd), 0.0);
		directDiffuseColor = vec3(1.0);

		if (needSss)
		{
#ifdef SHADOWS_ENABLED
			bool extSh = true;
#else
			bool extSh = false;
#endif
			float inIso = traceSubsurfaceDepthIso(overscanUV, rd, maxOptIso, dirMaxAirIso, maxOptIso + dirMaxAirIso,
												  aspectRatio, jfaTexelIso, extSh, dirFadeShadow);
			float inH = inIso * isoToScreenH;
			float envFade = smoothstep(maxOptH, maxOptH * 0.72, inH);
			float ndlSssRim = max(dot(rimNormal, rd), 0.0) * rimMedial;
			sssShallowAccum = sunCol * (exp(-inH / edgePxH) * envFade * ndlSssRim);
			sssSoftAccum = sunCol * (exp(-inH / softDecayH) * envFade);
		}

		if (needGlassRim || needFallbackRim)
		{
			float vis = 1.0;
#ifdef SHADOWS_ENABLED
			vec2 rimOrigin = clamp(contSurfUV + vec2(rd.x, rd.y * aspectRatio) * rimOffsetIso, 0.0, 1.0);
			vis = evalDirectionalShadow(rimOrigin, rd, zoom, aspectRatio, overscanScale, jfaTexelIso);
#endif
			directFrontRim = sunCol * (ndlSharp * vis);
			if (needGlassRim)
			{
				float oppVis = mix(vis, 1.0, glassness * 0.65);
				directOppRim = sunCol * (max(dot(-normalSharp, rd), 0.0) * oppVis);
				vec3 H = normalize(normalize(vec3(rd, 0.62)) + V);
				float spec = pow(max(dot(normal3D, H), 0.0), specExp) * specNorm * bevelSpecMask;
				float specRim = pow(max(dot(normal3DSharp, H), 0.0), rimSpecExp) * 0.6 * rimSpecMask;
				glassSpecular = sunCol * ((spec + specRim) * vis);
			}
		}
	}
	else
	{
		for (int i = 0; i < u_numLights && i < 8; ++i)
		{
			Light2D light = u_lights[i];
			vec3 lightLin = toLinear(light.color.rgb) * light.color.a;

			if (light.type == 0) // Directional
			{
				vec2 rd = normalize(light.direction);
				float ndlSharp = max(dot(normalSharp, rd), 0.0);
				directDiffuseColor += lightLin;

				if (needSss)
				{
#ifdef SHADOWS_ENABLED
					bool extSh = (light.castShadows != 0);
#else
					bool extSh = false;
#endif
					float inIso =
						traceSubsurfaceDepthIso(overscanUV, rd, maxOptIso, dirMaxAirIso, maxOptIso + dirMaxAirIso,
												aspectRatio, jfaTexelIso, extSh, dirFadeShadow);
					float inH = inIso * isoToScreenH;
					float envFade = smoothstep(maxOptH, maxOptH * 0.72, inH);
					float ndlSssRim = max(dot(rimNormal, rd), 0.0) * rimMedial;
					sssShallowAccum += lightLin * (exp(-inH / edgePxH) * envFade * ndlSssRim);
					sssSoftAccum += lightLin * (exp(-inH / softDecayH) * envFade);
				}

				if (needGlassRim || needFallbackRim)
				{
					float vis = 1.0;
#ifdef SHADOWS_ENABLED
					if (light.castShadows != 0)
					{
						vec2 rimOrigin = clamp(contSurfUV + vec2(rd.x, rd.y * aspectRatio) * rimOffsetIso, 0.0, 1.0);
						vis = evalDirectionalShadow(rimOrigin, rd, zoom, aspectRatio, overscanScale, jfaTexelIso);
					}
#endif
					directFrontRim += lightLin * (ndlSharp * vis);
					if (needGlassRim)
					{
						float oppVis = mix(vis, 1.0, glassness * 0.65);
						directOppRim += lightLin * (max(dot(-normalSharp, rd), 0.0) * oppVis);
						vec3 H = normalize(normalize(vec3(rd, 0.62)) + V);
						float spec = pow(max(dot(normal3D, H), 0.0), specExp) * specNorm * bevelSpecMask;
						float specRim = pow(max(dot(normal3DSharp, H), 0.0), rimSpecExp) * 0.6 * rimSpecMask;
						glassSpecular += lightLin * ((spec + specRim) * vis);
					}
				}
			}
			else // Point (1) or Cone (2)
			{
				vec2 toLight = light.position - worldPos;
				float distWorld = length(toLight);
				if (distWorld >= light.radius || light.radius <= 1e-5)
				{
					continue;
				}
				float att = clamp(1.0 - distWorld / light.radius, 0.0, 1.0);
				att *= att;

				vec2 rd = (distWorld > 1e-5) ? (toLight / distWorld) : vec2(0.0, 1.0);
				float factor = att;
				if (light.type == 2)
				{
					vec2 coneDir = normalize(light.direction);
					float cosAngle = dot(-rd, coneDir);
					float innerCos = cos(light.coneAngle - light.conePenumbra);
					float outerCos = cos(light.coneAngle);
					float coneFactor = clamp((cosAngle - outerCos) / max(innerCos - outerCos, 1e-4), 0.0, 1.0);
					factor *= smoothstep(0.0, 1.0, coneFactor);
				}
				if (factor <= 1e-4)
				{
					continue;
				}

				float distIso = distWorld * worldToIso;
				float ndlSharp = max(dot(normalSharp, rd), 0.0);
				vec3 lightAtt = lightLin * factor;
				directDiffuseColor += lightAtt;

				if (needSss)
				{
#ifdef SHADOWS_ENABLED
					bool extSh = (light.castShadows != 0);
#else
					bool extSh = false;
#endif
					float inIso = traceSubsurfaceDepthIso(overscanUV, rd, maxOptIso, distIso, distIso, aspectRatio,
														  jfaTexelIso, extSh, false);
					float inH = inIso * isoToScreenH;
					float envFade = smoothstep(maxOptH, maxOptH * 0.72, inH);
					float ndlSssRim = max(dot(rimNormal, rd), 0.0) * rimMedial;
					sssShallowAccum += lightAtt * (exp(-inH / edgePxH) * envFade * ndlSssRim);
					sssSoftAccum += lightAtt * (exp(-inH / softDecayH) * envFade);
				}

				if (needGlassRim || needFallbackRim)
				{
					float vis = 1.0;
#ifdef SHADOWS_ENABLED
					if (light.castShadows != 0)
					{
						vec2 rimOrigin = clamp(contSurfUV + vec2(rd.x, rd.y * aspectRatio) * rimOffsetIso, 0.0, 1.0);
						vis = traceSoftShadowIso(rimOrigin, rd, distIso, 10.0, aspectRatio, jfaTexelIso, false);
					}
#endif
					vec3 contrib = lightAtt * vis;
					directFrontRim += contrib * ndlSharp;
					if (needGlassRim)
					{
						float oppVis = mix(vis, 1.0, glassness * 0.65);
						directOppRim += lightAtt * (oppVis * max(dot(-normalSharp, rd), 0.0));
						vec3 H = normalize(normalize(vec3(rd, 0.55)) + V);
						float spec = pow(max(dot(normal3D, H), 0.0), specExp) * specNorm * bevelSpecMask;
						float specRim = pow(max(dot(normal3DSharp, H), 0.0), rimSpecExp) * 0.55 * rimSpecMask;
						glassSpecular += contrib * (spec + specRim);
					}
				}
			}
		}
	}

	// 9. Opaque liquid body: clean, vibrant, non-plastic flat core + Beer-Lambert SSS glow
	vec3 bodyMul = (u_numLights > 0) ? clamp(directDiffuseColor, vec3(0.18), vec3(2.0)) : vec3(1.0);
	vec3 liquidBody = albedoLinear * bodyMul;

#ifdef SUBSURFACE_SCATTERING
	if (needSss)
	{
		// Chromatic subsurface tint (preserves rich material color without chalky white plastic sheen;
		// shadowTint floor ensures dark liquids like obsidian still show a clean subtle lit rim).
		vec3 satScatter = pow(max(albedoLinear, vec3(0.015)), vec3(0.55));
		vec3 rimTint = mix(max(satScatter, shadowTintLin * 0.35), vec3(1.0), 0.14);
		vec3 scatterTint = mix(albedoLinear, satScatter, 0.65);

		liquidBody += (rimTint * sssShallowAccum * 0.48 + scatterTint * sssSoftAccum * 0.28) * sssGain;
	}
#else
	if (needFallbackRim)
	{
		float rimPx = max(2.0 / max(u_resolution.y, 1.0), 0.0025);
		float borderMask = 1.0 - smoothstep(0.0, rimPx, innerDepthH);
		vec3 rimTint = mix(albedoLinear, shadowTintLin, 0.35);
		liquidBody += rimTint * directFrontRim * (0.5 * borderMask);
	}
#endif

	// 10. Transparent Liquid Glass refraction & rim optics (active only when alpha < 1.0)
	vec3 finalShapeLinear = liquidBody;
	if (isGlass)
	{
		vec3 refrLitBg;
#ifdef REFRACTION
		// 2.5D Snell's law curved bezel lensing (strong edge warp, crystal-clear center)
		float ior = mix(1.42, 1.56, glassness);
		vec3 refrRay = refract(vec3(0.0, 0.0, -1.0), normal3D, 1.0 / ior);
		float rimCurve = clamp(1.0 - normal3D.z, 0.0, 1.0);
		float bezelWarp = 0.092 * u_refractionIntensity * (0.28 + 0.72 * pow(invT, 0.72)) * (0.35 + 0.65 * glassness);
		vec2 refrOffset = refrRay.xy * bezelWarp;
		refrOffset.x *= invAspect;

		// Subtle prismatic RGB chromatic dispersion on the curved bezel
		float disp = u_glassDispersion * (0.06 + 0.42 * rimCurve) * glassness;
		vec2 uvG = clamp(screenUV + refrOffset, vec2(0.001), vec2(0.999));
		vec2 uvR = clamp(screenUV + refrOffset * (1.0 - disp), vec2(0.001), vec2(0.999));
		vec2 uvB = clamp(screenUV + refrOffset * (1.0 + disp), vec2(0.001), vec2(0.999));

		// Roughness-driven frosted backdrop blur (9-tap Vogel disk in linear light space)
		float blurRadH = (0.0008 + roughness * roughness * 0.015) * (0.3 + 0.7 * glassness);
#ifdef UI_PIPELINE
		blurRadH *= 0.55;
#endif
		vec2 blurRadUV = vec2(blurRadH * invAspect, blurRadH);

		vec3 bgAcc = vec3(0.0);
		bgAcc.r += toLinear(texture(t_backgroundTexture, uvR).rgb).r * 0.20;
		bgAcc.g += toLinear(texture(t_backgroundTexture, uvG).rgb).g * 0.20;
		bgAcc.b += toLinear(texture(t_backgroundTexture, uvB).rgb).b * 0.20;

		if (blurRadH > 0.0009)
		{
			vec2 dispVec = refrOffset * disp;
			for (int tIdx = 0; tIdx < 8; ++tIdx)
			{
				vec2 tapOff = VOGEL_8[tIdx] * blurRadUV;
				vec3 tapG = toLinear(texture(t_backgroundTexture, clamp(uvG + tapOff, 0.001, 0.999)).rgb);
				if (disp > 0.012 && (tIdx & 1) == 0)
				{
					float tapR = toLinear(texture(t_backgroundTexture, clamp(uvG + tapOff - dispVec, 0.001, 0.999)).rgb).r;
					float tapB = toLinear(texture(t_backgroundTexture, clamp(uvG + tapOff + dispVec, 0.001, 0.999)).rgb).b;
					bgAcc += vec3(tapR, tapG.g, tapB) * 0.10;
				}
				else
				{
					bgAcc += tapG * 0.10;
				}
			}
		}
		else
		{
			vec2 texel = 1.0 / max(u_resolution, vec2(1.0));
			vec3 sSum = vec3(0.0);
			sSum.r = toLinear(texture(t_backgroundTexture, uvR + vec2(-0.25, -0.35) * texel).rgb).r +
					 toLinear(texture(t_backgroundTexture, uvR + vec2(0.35, -0.25) * texel).rgb).r +
					 toLinear(texture(t_backgroundTexture, uvR + vec2(0.25, 0.35) * texel).rgb).r +
					 toLinear(texture(t_backgroundTexture, uvR + vec2(-0.35, 0.25) * texel).rgb).r;
			sSum.g = toLinear(texture(t_backgroundTexture, uvG + vec2(-0.25, -0.35) * texel).rgb).g +
					 toLinear(texture(t_backgroundTexture, uvG + vec2(0.35, -0.25) * texel).rgb).g +
					 toLinear(texture(t_backgroundTexture, uvG + vec2(0.25, 0.35) * texel).rgb).g +
					 toLinear(texture(t_backgroundTexture, uvG + vec2(-0.35, 0.25) * texel).rgb).g;
			sSum.b = toLinear(texture(t_backgroundTexture, uvB + vec2(-0.25, -0.35) * texel).rgb).b +
					 toLinear(texture(t_backgroundTexture, uvB + vec2(0.35, -0.25) * texel).rgb).b +
					 toLinear(texture(t_backgroundTexture, uvB + vec2(0.25, 0.35) * texel).rgb).b +
					 toLinear(texture(t_backgroundTexture, uvB + vec2(-0.35, 0.25) * texel).rgb).b;
			bgAcc += sSum * 0.20;
		}

		// Apply background shadows at refracted coord without darkening bright backdrops under clear glass
		vec3 refrMod = shadeBackgroundLinear(uvG, bgAcc, zoom, aspectRatio, overscanScale, jfaTexelIso, shadowTintLin,
											 false);
		vec3 clearLit = mix(refrMod, max(bgAcc, refrMod), 0.78);
		refrLitBg = mix(clearLit, refrMod, clamp(alpha * 1.25, 0.0, 1.0));
#else
		refrLitBg = shadeBackgroundLinear(screenUV, bgLinear, zoom, aspectRatio, overscanScale, jfaTexelIso,
										  shadowTintLin, false);
#endif

		// Beer-Lambert spectral tinting across thickness + subtle luminous lift
		float thickNorm = smoothstep(0.0, max(bevelH * 2.2, 0.01), innerDepthH);
		vec3 beerTint = exp(-(vec3(1.0) - albedoLinear) * (0.22 + 1.05 * thickNorm) * (0.18 + 1.45 * alpha));
		vec3 liftedBg = refrLitBg * (1.0 + 0.09 * glassness);
		float bgLum = luma(liftedBg);
		liftedBg = max(mix(vec3(bgLum), liftedBg, 1.0 + 0.16 * glassness), vec3(0.0));
		vec3 transmitted = liftedBg * beerTint + albedoLinear * (0.045 * glassness * (0.4 + 0.6 * thickNorm));

		float bodyBlend = smoothstep(0.0, 1.0, pow(alpha, 1.12));
		vec3 glassMix = mix(transmitted, liquidBody, bodyBlend);

		// Curved glass bezel Fresnel, primary catchlight, opposite internal-reflection caustic & hairline meniscus
		float fresnelGlass = mix(0.03, 1.0, pow(1.0 - clamp(normal3D.z, 0.0, 1.0), 2.5));
		float rimBand = 1.0 - smoothstep(0.0, max(bevelH * 0.26, 2.0 / max(u_resolution.y, 1.0)), innerDepthH);
		float thinHairline = 1.0 - smoothstep(0.0, max(bevelH * 0.09, 1.4 / max(u_resolution.y, 1.0)), innerDepthH);
		float innerBand = smoothstep(0.0, max(bevelH * 0.10, 1.0 / max(u_resolution.y, 1.0)), innerDepthH) *
						  (1.0 - smoothstep(bevelH * 0.10, bevelH * 0.52, innerDepthH));

		float darkMeniscus = thinHairline * 0.08 * glassness * (1.0 - clamp(luma(directFrontRim), 0.0, 1.0) * 0.75);
		glassMix *= (1.0 - darkMeniscus);

		vec3 crystalTint = mix(vec3(1.0), pow(max(albedoLinear, vec3(0.04)), vec3(0.35)), 0.22 + 0.30 * alpha);
		vec3 causticTint = mix(pow(max(albedoLinear, vec3(0.04)), vec3(0.45)), vec3(1.0), 0.38);
		float glossMod = 1.0 - roughness * 0.52;

		glassMix += crystalTint * (directFrontRim * 0.85) * ((0.78 * rimBand + 0.44 * fresnelGlass) * glassness * glossMod);
		glassMix += causticTint * (directOppRim * 0.58) * ((0.54 * innerBand + 0.36 * rimBand) * glassness * glossMod);
		glassMix += mix(vec3(1.0), albedoLinear, 0.18) * vec3(0.28) *
					((0.68 * thinHairline + 0.32 * fresnelGlass) * glassness * glossMod);
		glassMix += mix(vec3(1.0), albedoLinear, 0.10) * glassSpecular * (0.62 * glassness * glossMod);

		finalShapeLinear = glassMix;
	}

	// 11. Emissive material self-illumination
	if (emission > 1e-4)
	{
		float coreHot = mix(0.88, 1.20, smoothstep(0.0, max(bevelH * 0.85, 0.004), innerDepthH));
		float emitAlphaScale = mix(0.75 + 0.35 * (1.0 - normal3D.z), 1.0, alpha);
		finalShapeLinear += albedoLinear * (emission * coreHot * emitAlphaScale);
	}

	// 12. Antialiased composite & HDR soft-shoulder tone mapping
	vec3 finalLinear = mix(shadedBg, finalShapeLinear, shapeFactor);
	vec3 finalSRGB = toSRGB(softToneMap(finalLinear));

#ifdef UI_PIPELINE
	finalSRGB = mix(toSRGB(clamp(shadedBg, 0.0, 1.0)), finalSRGB, shapeFactor);
#endif

	FragColor = vec4(clamp(finalSRGB, vec3(0.0), vec3(1.0)), 1.0);
}

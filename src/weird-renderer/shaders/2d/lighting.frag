#version 300 es
precision highp float;
precision highp int;

#include "../common/utils.glsl"

layout(location = 0) out vec4 FragColor;

in vec2 v_texCoord;

uniform mat4 u_camMatrix;
uniform vec2 u_resolution;
uniform float u_time;

uniform sampler2D t_colorTexture;			// Screen-space blended linear RGBA (albedo.rgb, opacity)
uniform sampler2D t_propsTexture;			// Screen-space blended (emission, subsurface, roughness, inside)
uniform sampler2D t_distanceSampledTexture; // Screen-space raw signed SDF (strictly determines inside/outside)
uniform sampler2D t_backgroundTexture;		// Screen-space sRGB background (or world buffer for UI)
uniform sampler2D t_rawDistanceOverscan;	// Overscan raw signed SDF (GL_LINEAR, inside/outside & raw normals)
uniform sampler2D t_floodTexture;			// Overscan unsigned JFA: (.xy = deltaUV, .z = unsignedDist, .w = valid)

uniform ivec2 u_distResolution;
uniform float u_overscan;

uniform float u_ambienOcclusionRadius;
uniform float u_ambienOcclusionStrength;
uniform vec3 u_shadowTint;	 // sRGB shadow transmittance tint (auto from background or manual)
uniform vec3 u_ambientLight; // Linear ambient irradiance floor (used when u_numLights > 0)

uniform float u_refractionIntensity;
uniform float u_sssStrength;
uniform float u_sssRadius;		 // Screen-height normalized SSS penetration radius
uniform float u_edgeNormalWidth; // Screen-height normalized edge normal transition width
uniform float u_glassDispersion; // Prismatic RGB chromatic split strength on curved glass bezels

struct Light2D
{
	int type;			// 0 = Directional, 1 = Point, 2 = Cone
	vec2 position;		// World position
	vec2 direction;		// Normalized direction (toward light for Directional; forward axis for Cone)
	vec4 color;			// sRGB color in .rgb, intensity in .a
	float radius;		// Attenuation radius (Point & Cone)
	float coneAngle;	// Cone half-angle in radians
	float conePenumbra; // Cone penumbra angle in radians
	float coneTilt;		// Cone z-tilt angle in radians (0 = flat 2D)
	int castShadows;	// 1 = true, 0 = false
};

uniform int u_numLights;
uniform Light2D u_lights[8];
#ifdef TRANSPARENT_SHADOWS
uniform vec4 u_materialShadow[16]; // Precomputed (.rgb = Beer-Lambert absorption per screen-H, .a = opacity)
#endif

const int MAX_SHADOW_STEPS = 96;
const float SHADOW_VALUE = 0.80;
const float SHORT_SHADOW_WORLD_DIST = 0.45;
#ifdef TRANSPARENT_SHADOWS
const float OPAQUE_ALPHA_THRESHOLD = 0.995;
#endif

const vec2 VOGEL_8[8] =
	vec2[8](vec2(0.3536, 0.0000), vec2(-0.4519, 0.4132), vec2(0.0681, -0.7038), vec2(0.5621, 0.5698),
			vec2(-0.8407, -0.1592), vec2(0.6295, -0.6808), vec2(-0.0772, 0.9355), vec2(-0.6248, -0.7775));

const vec2 RGSS_4[4] = vec2[4](vec2(-0.25, -0.35), vec2(0.35, -0.25), vec2(0.25, 0.35), vec2(-0.35, 0.25));

// --- Color & coordinate helpers ---------------------------------------------

float luma(vec3 c)
{
	return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

vec2 safeNorm2(vec2 v, vec2 fallback, float eps2)
{
	float len2 = dot(v, v);
	return (len2 > eps2) ? (v * inversesqrt(len2)) : fallback;
}

// Decode background texture sample into linear radiance.
vec3 decodeBackground(vec3 bgSample)
{
#ifdef LINEAR_BACKGROUND
	return max(bgSample, vec3(0.0));
#else
	return toLinear(bgSample);
#endif
}

// Chroma-preserving hue shift for directly lit SSS surfaces: lifts the mid-channel
// toward the nearest secondary hue without polluting the minimum channel, with a
// smooth branchless tie-breaker for near-pure primaries (R->orange, G->lime, B->cyan).
vec3 directLitHueTint(vec3 albedoLinear)
{
	float cMax = max(albedoLinear.r, max(albedoLinear.g, albedoLinear.b));
	float cMin = min(albedoLinear.r, min(albedoLinear.g, albedoLinear.b));
	float span = cMax - cMin;
	if (span <= 1e-5)
		return albedoLinear;

	vec3 t = clamp((albedoLinear - vec3(cMin)) / span, 0.0, 1.0);
	vec3 tb = mix(vec3(0.0), pow(max(t, vec3(1e-5)), vec3(0.62)), step(vec3(1e-5), t));

	float tMid = (t.r + t.g + t.b) - 1.0;
	float sat = span / max(cMax, 1e-5);
	float primaryW = (1.0 - smoothstep(0.02, 0.30, tMid)) * smoothstep(0.20, 0.65, sat);
	float nudge = 0.14 * primaryW;

	float rDom = smoothstep(0.75, 1.0, t.r) * smoothstep(-0.08, 0.02, t.g - t.b);
	float gDom = smoothstep(0.75, 1.0, t.g) * smoothstep(-0.08, 0.02, t.r - t.b);
	float bDom = smoothstep(0.75, 1.0, t.b) * smoothstep(-0.08, 0.02, t.g - t.r);

	tb.g = min(1.0, tb.g + nudge * (rDom + bDom));
	tb.r = min(1.0, tb.r + nudge * gDom);

	return vec3(cMin) + span * tb;
}

vec3 bgToSRGB(vec3 linearBg)
{
#ifdef UI_PIPELINE
	return toSRGB(clamp(linearBg, 0.0, 1.0));
#else
	return toSRGB(softToneMap(linearBg));
#endif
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

// Linear fade from 1.0 inside the visible screen to 0.0 at the outer edge of the overscan region
float overscanFade(vec2 oUV)
{
	if (u_overscan <= 1e-5)
		return 1.0;
	float invMargin = 2.0 * (1.0 + u_overscan) / u_overscan;
	vec2 edgeDist = min(oUV, 1.0 - oUV);
	return clamp(min(edgeDist.x, edgeDist.y) * invMargin, 0.0, 1.0);
}

vec2 screenToWorld(vec2 screenUV, float zoom, float aspectRatio)
{
	vec2 ndc = 2.0 * screenUV - 1.0;
	ndc.x *= aspectRatio;
	return zoom * ndc - u_camMatrix[3].xy;
}

float rawToIso(float rawDist)
{
#ifdef UI_PIPELINE
	return (rawDist * 2.0) / (1.0 + u_overscan);
#else
	return rawDist / (1.0 + u_overscan);
#endif
}

// --- Signed distance & JFA normal reconstruction ----------------------------

#ifdef JFA_NORMALS
float fetchSignedJfaTexel(ivec2 c, out bool valid)
{
	float r = rawToIso(texelFetch(t_rawDistanceOverscan, c, 0).x);
	vec4 f = texelFetch(t_floodTexture, c, 0);
	valid = f.w > 0.5;
	return valid ? ((r <= 0.0 ? -1.0 : 1.0) * f.z) : r;
}
#endif

// Reconstructs smooth signed distance (overscan-width iso units) from raw sign + unsigned JFA.
// Uses exact signed 2x2 bilinear interpolation within 1.8 texels of d == 0 so unsigned |d| never
// folds across zero crossings, and requires flood.w > 0.999 elsewhere to block unseeded 1000.0 bleed.
float sampleSignedIso(vec2 oUV, float jfaTexelIso)
{
	float rawIso = rawToIso(texture(t_rawDistanceOverscan, oUV).x);
#ifdef JFA_NORMALS
	if (abs(rawIso) < 1.8 * jfaTexelIso)
	{
		vec2 res = max(vec2(u_distResolution), vec2(1.0));
		ivec2 maxC = max(u_distResolution - ivec2(1), ivec2(0));
		vec2 p = oUV * res - vec2(0.5);
		ivec2 c0 = ivec2(floor(p));
		vec2 f = clamp(p - vec2(c0), 0.0, 1.0);

		bool v00, v10, v01, v11;
		float d00 = fetchSignedJfaTexel(clamp(c0, ivec2(0), maxC), v00);
		float d10 = fetchSignedJfaTexel(clamp(c0 + ivec2(1, 0), ivec2(0), maxC), v10);
		float d01 = fetchSignedJfaTexel(clamp(c0 + ivec2(0, 1), ivec2(0), maxC), v01);
		float d11 = fetchSignedJfaTexel(clamp(c0 + ivec2(1, 1), ivec2(0), maxC), v11);
		return (v00 && v10 && v01 && v11) ? mix(mix(d00, d10, f.x), mix(d01, d11, f.x), f.y) : rawIso;
	}
	vec4 flood = texture(t_floodTexture, oUV);
	if (flood.w > 0.999)
		return (rawIso <= 0.0 ? -1.0 : 1.0) * flood.z;
#endif
	return rawIso;
}

float sampleFieldTap(vec2 oUV, bool useJfa, float jfaTexelIso)
{
	vec2 uv = clamp(oUV, 0.0, 1.0);
	return useJfa ? sampleSignedIso(uv, jfaTexelIso) : texture(t_rawDistanceOverscan, uv).x;
}

vec2 sampleSobelGrad(vec2 oUV, float epsIso, float aspectRatio, bool useJfa, float jfaTexelIso)
{
	float ex = epsIso;
	float ey = epsIso * aspectRatio;
	float tl = sampleFieldTap(oUV + vec2(-ex, ey), useJfa, jfaTexelIso);
	float tc = sampleFieldTap(oUV + vec2(0.0, ey), useJfa, jfaTexelIso);
	float tr = sampleFieldTap(oUV + vec2(ex, ey), useJfa, jfaTexelIso);
	float ml = sampleFieldTap(oUV + vec2(-ex, 0.0), useJfa, jfaTexelIso);
	float mr = sampleFieldTap(oUV + vec2(ex, 0.0), useJfa, jfaTexelIso);
	float bl = sampleFieldTap(oUV + vec2(-ex, -ey), useJfa, jfaTexelIso);
	float bc = sampleFieldTap(oUV + vec2(0.0, -ey), useJfa, jfaTexelIso);
	float br = sampleFieldTap(oUV + vec2(ex, -ey), useJfa, jfaTexelIso);
	return vec2((tr + 2.0 * mr + br) - (tl + 2.0 * ml + bl), (tl + 2.0 * tc + tr) - (bl + 2.0 * bc + br)) /
		   max(8.0 * epsIso, 1e-6);
}

float sampleUnsignedAndOverscanFade(vec2 oUV, float rawIso, bool fadeOverscan, out float occFade)
{
	occFade = 1.0;
#ifdef JFA_NORMALS
	vec4 flood = texture(t_floodTexture, oUV);
	if (flood.w > 0.999)
	{
		if (fadeOverscan)
			occFade = overscanFade(oUV + flood.xy);
		return flood.z;
	}
	if (fadeOverscan)
		occFade = 0.0;
	return abs(rawIso);
#else
	if (fadeOverscan)
		occFade = overscanFade(oUV);
	return abs(rawIso);
#endif
}

float sampleSafeUnsignedIso(vec2 oUV, float rawIso)
{
	float unusedFade;
	return sampleUnsignedAndOverscanFade(oUV, rawIso, false, unusedFade);
}

#ifdef TRANSPARENT_SHADOWS
int sampleMaterialIdAtOverscanUV(vec2 oUV)
{
	ivec2 maxC = max(u_distResolution - ivec2(1), ivec2(0));
	ivec2 c = clamp(ivec2(floor(oUV * vec2(u_distResolution))), ivec2(0), maxC);
	return clamp(int(texelFetch(t_rawDistanceOverscan, c, 0).y + 0.5), 0, 15);
}

float sampleSurfaceAlphaAtOverscanUV(vec2 oUV)
{
	vec2 sUV = toScreenUV(oUV);
	return inUnit(sUV) ? clamp(texture(t_colorTexture, sUV).a, 0.0, 1.0)
					   : u_materialShadow[sampleMaterialIdAtOverscanUV(oUV)].a;
}

// Samples smoothly blended interior material absorption (.rgb) and opacity (.a) from t_colorTexture
// inside screen bounds (eliminating hard seams between merged materials of different alphas),
// falling back to precomputed u_materialShadow in the overscan margin.
vec4 sampleInteriorShadowAtOverscanUV(vec2 oUV)
{
	vec2 sUV = toScreenUV(oUV);
	if (inUnit(sUV))
	{
		vec4 c = clamp(texture(t_colorTexture, sUV), 0.0, 1.0);
		float a = c.a;
		float a2 = a * a;
		float a4 = a2 * a2;
		vec3 chromaAbs = (vec3(1.0) - c.rgb) * (1.8 + 14.0 * a);
		float opaqueAbs = a2 * a * 10.0 + a4 * a4 * 48.0;
		return vec4(chromaAbs + vec3(opaqueAbs), a);
	}
	return u_materialShadow[sampleMaterialIdAtOverscanUV(oUV)];
}
#endif

// --- Local light attenuation, soft shadows & optical-depth SSS --------------

float evalLocalLight(Light2D light, vec2 worldPos, out vec2 rd, out float distWorld)
{
	vec2 toLight = light.position - worldPos;
	distWorld = length(toLight);
	if (distWorld >= light.radius || light.radius <= 1e-5)
		return 0.0;

	float att = clamp(1.0 - distWorld / light.radius, 0.0, 1.0);
	float factor = att * att;
	vec2 coneDir = safeNorm2(light.direction, vec2(0.0, -1.0), 1e-8);
	rd = (distWorld > 1e-5) ? (toLight / distWorld) : ((light.type == 2) ? -coneDir : vec2(0.0, 1.0));

	if (light.type == 2)
	{
		float outerAngle = clamp(light.coneAngle, 0.0087, 3.14159265);
		float penumbra = clamp(light.conePenumbra, 0.0, outerAngle);

		// Model the cone as originating slightly in front of z = 0 (+z) and tilted into the plane
		// so its base is smoothly rounded and softly faded instead of pinching to a sharp 2D tip,
		// while preserving the far-field 2D cone angle and relaxing to 2D as outerAngle -> 180 deg.
		float coneWeight = 1.0 - smoothstep(1.5707963, 3.14159265, outerAngle);
		float tiltRad = clamp(light.coneTilt, 0.0, 0.78539816) * coneWeight;
		float tiltStrength = clamp(2.0 * sin(tiltRad), 0.0, 1.5);
		float angleScale = 0.55 + 0.45 * smoothstep(0.1396263, 0.6981317, outerAngle);
		float apexDist = 0.12 * light.radius * angleScale * tiltStrength;
		float cosTilt = cos(tiltRad);

		float forward = -dot(toLight, coneDir);
		float fwdProj = forward * cosTilt;
		float wLen = sqrt(max(distWorld * distWorld + 2.0 * apexDist * fwdProj + apexDist * apexDist, 0.0));
		float cosAngle = (wLen > 1e-5) ? ((fwdProj + apexDist) / wLen) : 1.0;

		float innerCos = cosTilt * cos(outerAngle - penumbra);
		float outerCos = cosTilt * cos(outerAngle);
		float cone = clamp((cosAngle - outerCos) / max(innerCos - outerCos, 1e-4), 0.0, 1.0);
		factor *= smoothstep(0.0, 1.0, cone);

		float uRamp = (apexDist > 1e-5) ? smoothstep(-0.75 * apexDist, 1.75 * apexDist, forward) : 1.0;
		float fadeWeight = (1.0 - smoothstep(1.3089969, 2.0943951, outerAngle)) * smoothstep(0.0, 0.35, tiltStrength);
		factor *= mix(1.0, uRamp, fadeWeight);
	}
	return factor;
}

// Solid + Beer-Lambert transparent SDF soft shadow (returns linear RGB transmittance in [0, 1]).
// Supports continuous per-step distance fade for short shadows, linear overscan hit-position fade
// for full shadows, and endpoint-tapered penumbra for finite local lights.
vec3 traceSoftShadowIso(vec2 startUV, vec2 unitDirIso, float maxDistIso, float k, float zoom, float aspectRatio,
						float overscanScale, float jfaTexelIso, bool fadeWithDistance, bool finiteLight)
{
	if (maxDistIso <= 1e-5)
		return vec3(1.0);

	vec2 dirUV = vec2(unitDirIso.x, unitDirIso.y * aspectRatio);
	bool fadeOverscan = !fadeWithDistance && (u_overscan > 1e-5);
#ifdef TRANSPARENT_SHADOWS
	bool endInsideTransparent = false;
#endif
	if (finiteLight)
	{
		vec2 endUV = startUV + dirUV * maxDistIso;
		if (inUnit(endUV) && rawToIso(texture(t_rawDistanceOverscan, endUV).x) <= 0.0)
		{
#ifdef TRANSPARENT_SHADOWS
			if (sampleInteriorShadowAtOverscanUV(endUV).a >= OPAQUE_ALPHA_THRESHOLD)
				return vec3(fadeOverscan ? (1.0 - overscanFade(endUV)) : 0.0);
			endInsideTransparent = true;
#else
			return vec3(fadeOverscan ? (1.0 - overscanFade(endUV)) : 0.0);
#endif
		}
	}

	float minStep = max(0.75 * jfaTexelIso, 1e-4);
	float startRaw = rawToIso(texture(t_rawDistanceOverscan, startUV).x);
	float startDist = sampleSafeUnsignedIso(startUV, startRaw);
	if (startRaw > 0.0 && startDist >= maxDistIso)
		return vec3(1.0);

	float penumbraMin = 1.0;
	float prevT = 0.0;
	float t = (startRaw > 0.0) ? max(minStep, startDist * 0.5) : minStep;
#ifdef TRANSPARENT_SHADOWS
	float minTransStep = max(1.25 * jfaTexelIso, 0.0012);
#ifdef UI_PIPELINE
	float depthScale = overscanScale * aspectRatio;
#else
	// Keep Beer-Lambert optical depth world-space invariant across camera zoom changes (matches screen-H at zoom=20)
	float depthScale = overscanScale * aspectRatio * (zoom * 0.05);
#endif
	if (startRaw <= 0.0 && sampleInteriorShadowAtOverscanUV(startUV).a < OPAQUE_ALPHA_THRESHOLD)
		t = clamp(-startRaw * 0.85, minTransStep, 0.045);
	vec3 optDepth = vec3(0.0);
#endif
	vec2 prevUV = startUV;
	float prevRaw = startRaw;

	for (int i = 0; i < MAX_SHADOW_STEPS && prevT < maxDistIso; ++i)
	{
		float tEval = min(t, maxDistIso);
		float dt = tEval - prevT;
		if (dt <= 1e-6)
			break;

		vec2 uv = startUV + dirUV * tEval;
		if (!inUnit(uv))
			break;

		float distFade = fadeWithDistance ? (1.0 - smoothstep(maxDistIso * 0.25, maxDistIso, tEval)) : 1.0;
		float rawIso = rawToIso(texture(t_rawDistanceOverscan, uv).x);
		if (rawIso <= 0.0)
		{
			float hitFade = distFade;
			if (fadeOverscan)
			{
				float hitFrac = (prevRaw > 0.0) ? clamp(prevRaw / max(prevRaw - rawIso, 1e-6), 0.0, 1.0) : 0.5;
				hitFade *= overscanFade(mix(prevUV, uv, hitFrac));
			}

#ifdef TRANSPARENT_SHADOWS
			vec4 matShadow = sampleInteriorShadowAtOverscanUV(uv);
			if (matShadow.a >= OPAQUE_ALPHA_THRESHOLD)
			{
				penumbraMin = min(penumbraMin, 1.0 - hitFade);
				break;
			}

			float segDt = (prevRaw <= 0.0) ? dt : dt * clamp(-rawIso / max(prevRaw - rawIso, 1e-6), 0.0, 1.0);
			optDepth += matShadow.rgb * (segDt * depthScale * hitFade);
			if (min(optDepth.r, min(optDepth.g, optDepth.b)) >= 5.3)
				return vec3(0.0);

			prevUV = uv;
			prevRaw = rawIso;
			prevT = tEval;
			t = tEval + clamp(-rawIso * 0.85, minTransStep, 0.045);
			continue;
#else
			return vec3(min(penumbraMin, 1.0 - hitFade));
#endif
		}

#ifdef TRANSPARENT_SHADOWS
		// Exiting a transparent shape into open air: integrate the interior portion of this step
		if (prevRaw <= 0.0)
		{
			vec4 prevShadow = sampleInteriorShadowAtOverscanUV(prevUV);
			if (prevShadow.a < OPAQUE_ALPHA_THRESHOLD)
			{
				float exitFrac = clamp(-prevRaw / max(rawIso - prevRaw, 1e-6), 0.0, 1.0);
				float exitFade = distFade * (fadeOverscan ? overscanFade(mix(prevUV, uv, exitFrac)) : 1.0);
				optDepth += prevShadow.rgb * (dt * exitFrac * depthScale * exitFade);
				if (min(optDepth.r, min(optDepth.g, optDepth.b)) >= 5.3)
					return vec3(0.0);
			}
		}
#endif

		float occFade;
		float uDist = sampleUnsignedAndOverscanFade(uv, rawIso, fadeOverscan, occFade);
		float stepFade = distFade * occFade;
		if (!finiteLight || tEval < maxDistIso - 1e-5)
		{
			float penumbraDist =
				finiteLight ? min(max(tEval, minStep), max(maxDistIso - tEval, 1e-5)) : max(tEval, minStep);
			float penumbra = clamp(k * uDist / penumbraDist, 0.0, 1.0);
			float candPen = mix(1.0, penumbra, stepFade);
			if (candPen < penumbraMin)
			{
				float penWeight = 1.0;
#ifdef TRANSPARENT_SHADOWS
				float grazing = 1.0;
#ifdef JFA_NORMALS
				ivec2 jMax = max(u_distResolution - ivec2(1), ivec2(0));
				ivec2 jCoord = clamp(ivec2(floor(uv * vec2(u_distResolution))), ivec2(0), jMax);
				vec4 fNear = texelFetch(t_floodTexture, jCoord, 0);
				vec2 surfOUV = uv;
				if (fNear.w > 0.5)
				{
					vec2 surfBase =
						clamp((vec2(jCoord) + 0.5) / max(vec2(u_distResolution), vec2(1.0)) + fNear.xy, 0.0, 1.0);
					vec2 toSeedUV = surfBase - uv;
					vec2 toSeedIso = vec2(toSeedUV.x, toSeedUV.y / max(aspectRatio, 1e-5));
					float seedDist = length(toSeedIso);
					if (seedDist > 1e-5)
					{
						surfOUV = clamp(surfBase + (toSeedUV / seedDist) * (0.4 * jfaTexelIso), 0.0, 1.0);
						float align = abs(dot(toSeedIso, unitDirIso) / seedDist);
						float maxAlign = min(1.0 / max(k, 1.0) + 0.12, 0.45);
						grazing = 1.0 - smoothstep(maxAlign, maxAlign + 0.30, align);
					}
					else
					{
						surfOUV = surfBase;
					}
				}
				float nearAlpha = sampleSurfaceAlphaAtOverscanUV(surfOUV);
#else
				float nearAlpha = sampleSurfaceAlphaAtOverscanUV(uv);
#endif
				penWeight = endInsideTransparent
								? step(OPAQUE_ALPHA_THRESHOLD, nearAlpha)
								: ((nearAlpha >= OPAQUE_ALPHA_THRESHOLD)
									   ? 1.0
									   : smoothstep(0.85, OPAQUE_ALPHA_THRESHOLD, nearAlpha) * grazing);
				candPen = mix(1.0, penumbra, stepFade * penWeight);
#endif
				penumbraMin = min(penumbraMin, candPen);
				if (penWeight > 0.95 && penumbraMin <= 1.0 - distFade + 0.005 && penumbra < 0.02)
					break;
			}
		}

		prevUV = uv;
		prevRaw = rawIso;
		prevT = tEval;
		t = tEval + max(uDist * 0.95, minStep);
	}
#ifdef TRANSPARENT_SHADOWS
	vec3 trans = (max(optDepth.r, max(optDepth.g, optDepth.b)) > 1e-5) ? exp(-optDepth) : vec3(1.0);
	return clamp(trans * penumbraMin, 0.0, 1.0);
#else
	return vec3(clamp(penumbraMin, 0.0, 1.0));
#endif
}

vec3 evalDirectionalShadow(vec2 oUV, vec2 rd, float zoom, float aspectRatio, float overscanScale, float jfaTexelIso)
{
#ifdef FULL_SHADOWS
	return traceSoftShadowIso(oUV, rd, 1.45, 14.0, zoom, aspectRatio, overscanScale, jfaTexelIso, false, false);
#else
	float farIso = min(1.45, SHORT_SHADOW_WORLD_DIST / max(zoom * overscanScale, 1e-4));
	return traceSoftShadowIso(oUV, rd, farIso, 3.5, zoom, aspectRatio, overscanScale, jfaTexelIso, true, false);
#endif
}

vec3 evalExteriorShadowIso(vec2 originUV, vec2 rd, bool isDir, float maxDistIso, float zoom, float aspectRatio,
						   float overscanScale, float jfaTexelIso)
{
#ifdef SHADOWS_ENABLED
	return isDir ? evalDirectionalShadow(originUV, rd, zoom, aspectRatio, overscanScale, jfaTexelIso)
				 : traceSoftShadowIso(originUV, rd, maxDistIso, 10.0, zoom, aspectRatio, overscanScale, jfaTexelIso,
									  false, true);
#else
	return vec3(1.0);
#endif
}

// Integrates solid optical thickness (overscan-width iso units) marching from an interior pixel
// straight along +rd until exiting the shape (or reaching maxOptIso).
float traceSubsurfaceSelfDepthIso(vec2 startUV, vec2 unitDirIso, float maxOptIso, float maxMarchIso, float aspectRatio,
								  float jfaTexelIso, out float exitT, out bool exited)
{
	exitT = 0.0;
	exited = false;
	if (maxOptIso <= 1e-5)
		return 0.0;

	vec2 dirUV = vec2(unitDirIso.x, unitDirIso.y * aspectRatio);
	float minInStep = max(0.85 * jfaTexelIso, 1e-4);
	float minAirStep = max(0.75 * jfaTexelIso, 1e-4);
	float limitT = min(maxOptIso + 2.5 * jfaTexelIso, maxMarchIso);

	float prevRaw = rawToIso(texture(t_rawDistanceOverscan, startUV).x);
	float prevU = sampleSafeUnsignedIso(startUV, prevRaw);
	bool everInside = prevRaw <= 0.0;
	float t = 0.0;
	float inDist = 0.0;

	for (int i = 0; i < 48 && inDist < maxOptIso && t < limitT; ++i)
	{
		float rawDt = (prevRaw <= 0.0) ? max(prevU * 0.88, minInStep) : max(prevU * 0.95, minAirStep);
		float nextT = min(t + rawDt, limitT);
		float dt = nextT - t;
		if (dt <= 1e-6)
			break;

		vec2 nextUV = startUV + dirUV * nextT;
		if (!inUnit(nextUV))
		{
			if (prevRaw <= 0.0)
				inDist = maxOptIso;
			break;
		}

		float nextRaw = rawToIso(texture(t_rawDistanceOverscan, nextUV).x);

		if (prevRaw <= 0.0 && nextRaw <= 0.0)
		{
			inDist += dt;
			everInside = true;
		}
		else if (prevRaw <= 0.0 && nextRaw > 0.0)
		{
			float exitFrac = clamp(-prevRaw / max(nextRaw - prevRaw, 1e-6), 0.0, 1.0);
			inDist += dt * exitFrac;
			exitT = t + dt * exitFrac;
			exited = true;
			return min(inDist, maxOptIso);
		}
		else if (prevRaw > 0.0 && nextRaw <= 0.0)
		{
			inDist += dt * clamp(-nextRaw / max(prevRaw - nextRaw, 1e-6), 0.0, 1.0);
			everInside = true;
		}
		else if (everInside || nextT > 2.0 * jfaTexelIso)
		{
			exitT = everInside ? t : 0.0;
			exited = true;
			return min(inDist, maxOptIso);
		}

		t = nextT;
		prevRaw = nextRaw;
		prevU = sampleSafeUnsignedIso(nextUV, nextRaw);
	}

	if (prevRaw <= 0.0 && t < limitT && inDist < maxOptIso)
		inDist += prevU;
	else if (!everInside && prevRaw > 0.0)
		exited = true;
	return min(inDist, maxOptIso);
}

// --- Background shading & per-light shape accumulation ----------------------

vec3 shadeBackgroundLinear(vec2 sampleScreenUV, vec3 bgLinear, float zoom, float aspectRatio, float overscanScale,
						   float jfaTexelIso, vec3 shadowTintLin, bool includeLocalLightGlow, bool shadeInteriorEdge)
{
	vec2 oUV = toOverscanUV(sampleScreenUV);
	float rawIso = rawToIso(texture(t_rawDistanceOverscan, oUV).x);
	float uDistIso = sampleSafeUnsignedIso(oUV, rawIso);
	float outerDistH = max(rawIso > 0.0 ? uDistIso : 0.0, 0.0) * overscanScale * aspectRatio;

	vec2 shadowOUV = oUV;
	vec2 shadowScreenUV = sampleScreenUV;
	bool evalShadow = rawIso > 0.0;
#ifdef TRANSPARENT_SHADOWS
	if (!evalShadow && !shadeInteriorEdge)
		evalShadow = u_materialShadow[sampleMaterialIdAtOverscanUV(oUV)].a < OPAQUE_ALPHA_THRESHOLD;
#endif
	if (shadeInteriorEdge && rawIso <= 0.0)
	{
		vec2 edgeN = safeNorm2(sampleSobelGrad(oUV, max(0.85 * jfaTexelIso, 1e-4), aspectRatio, false, jfaTexelIso),
							   vec2(0.0, 1.0), 1e-14);
		float pxIso = 1.0 / max(u_resolution.x * overscanScale, 1.0);
		float pushIso = (-rawIso) + max(0.5 * pxIso, 0.25 * jfaTexelIso);
		shadowOUV = clamp(oUV + vec2(edgeN.x, edgeN.y * aspectRatio) * pushIso, 0.0, 1.0);
		shadowScreenUV = toScreenUV(shadowOUV);
		evalShadow = true;
	}

	// Soft tinted contact AO around exterior boundaries (gentle around low-alpha crystal glass)
	float maxAoH = u_ambienOcclusionRadius * 0.001;
	float contactAO = 1.0;
	if ((shadeInteriorEdge || rawIso > 0.0) && maxAoH > 1e-6 && outerDistH < maxAoH)
	{
		float nearAlpha = 1.0;
#ifdef JFA_NORMALS
		ivec2 jMax = max(u_distResolution - ivec2(1), ivec2(0));
		ivec2 jCoord = clamp(ivec2(floor(oUV * vec2(u_distResolution))), ivec2(0), jMax);
		vec4 fNear = texelFetch(t_floodTexture, jCoord, 0);
		if (fNear.w > 0.5)
		{
			vec2 surfUV =
				toScreenUV(clamp((vec2(jCoord) + 0.5) / max(vec2(u_distResolution), vec2(1.0)) + fNear.xy, 0.0, 1.0));
			if (inUnit(surfUV))
				nearAlpha = clamp(texture(t_colorTexture, surfUV).a, 0.0, 1.0);
		}
#endif
		float glassAoScale = mix(0.22, 1.0, smoothstep(0.0, 0.75, nearAlpha));
		contactAO = mix(1.0, smoothstep(0.0, maxAoH, outerDistH),
						clamp(u_ambienOcclusionStrength * 1.15 * glassAoScale, 0.0, 0.85));
	}
	vec3 contactTrans = mix(mix(shadowTintLin * 0.75, vec3(1.0), 0.25), vec3(1.0), contactAO);

	if (u_numLights == 0)
	{
		vec3 vis = evalShadow ? evalExteriorShadowIso(shadowOUV, vec2(0.70710678, 0.70710678), true, 0.0, zoom,
													  aspectRatio, overscanScale, jfaTexelIso)
							  : vec3(1.0);
		vec3 shadowTrans = mix(shadowTintLin, vec3(1.0), vis);
		return bgLinear * shadowTrans * contactTrans;
	}

	vec3 ambientBase = u_ambientLight * shadowTintLin;
	vec3 directScale = max(vec3(1.0) - ambientBase, vec3(0.0));
	vec3 dirSum = vec3(0.0);
	vec3 localSum = vec3(0.0);
	vec2 worldPos = screenToWorld(shadowScreenUV, zoom, aspectRatio);
	float worldToIso = 1.0 / max(2.0 * zoom * aspectRatio * overscanScale, 1e-5);

	for (int i = 0; i < u_numLights && i < 8; ++i)
	{
		Light2D light = u_lights[i];
		if (light.color.a <= 1e-4)
			continue;

		vec3 lightLin = toLinear(light.color.rgb) * light.color.a;
		if (light.type == 0)
		{
			vec2 dir = safeNorm2(light.direction, vec2(0.70710678, 0.70710678), 1e-8);
			vec3 vis =
				(evalShadow && light.castShadows != 0)
					? evalExteriorShadowIso(shadowOUV, dir, true, 0.0, zoom, aspectRatio, overscanScale, jfaTexelIso)
					: vec3(1.0);
			dirSum += lightLin * vis;
			continue;
		}

		vec2 rd;
		float distWorld;
		float factor = evalLocalLight(light, worldPos, rd, distWorld);
		if (factor <= 1e-4)
			continue;

		vec3 vis = (evalShadow && light.castShadows != 0)
					   ? evalExteriorShadowIso(shadowOUV, rd, false, distWorld * worldToIso, zoom, aspectRatio,
											   overscanScale, jfaTexelIso)
					   : vec3(1.0);
		localSum += lightLin * (factor * vis);
	}

	vec3 bgIrradiance = ambientBase + dirSum * directScale + localSum;
	vec3 shadedBg = bgLinear * bgIrradiance * contactTrans;
	return includeLocalLightGlow ? (shadedBg + localSum * 0.08) : shadedBg;
}

struct ShapeLightCtx
{
	vec2 overscanUV, contSurfUV, normalSharp, rimNormal;
	vec3 normal3D, normal3DSharp;
	float aspectRatio, overscanScale, zoom, jfaTexelIso, isoToScreenH;
	float edgePxH, softDecayH, maxOptH, maxOptIso, rimOffsetIso, rimMedial;
	float glassness, specExp, specNorm, rimSpecExp, bevelSpecMask, rimSpecMask;
	bool needSss, needGlassRim, needFallbackRim;
};

struct ShapeLightAccum
{
	vec3 sssShallow, sssSoft, frontRim, oppRim, glassSpec, dirDiffuse, localDiffuse;
};

void accumulateLight(ShapeLightCtx ctx, vec2 rd, vec3 lightRad, bool castShadow, bool isDir, float localDistIso,
					 float lightZ, float rimSpecScale, inout ShapeLightAccum acc)
{
	float ndlSharp = max(dot(ctx.normalSharp, rd), 0.0);
	if (isDir)
		acc.dirDiffuse += lightRad;
	else
		acc.localDiffuse += lightRad;

	if (ctx.needSss)
	{
		float maxMarchIso = isDir ? (ctx.maxOptIso + 2.5 * ctx.jfaTexelIso) : localDistIso;
		float exitT;
		bool exited;
		float inIso = traceSubsurfaceSelfDepthIso(ctx.overscanUV, rd, ctx.maxOptIso, maxMarchIso, ctx.aspectRatio,
												  ctx.jfaTexelIso, exitT, exited);
		if (inIso < ctx.maxOptIso)
		{
			vec3 extVis = vec3(1.0);
#ifdef SHADOWS_ENABLED
			if (castShadow && exited)
			{
				float shadowOffset = max(1.25 * ctx.jfaTexelIso, 1e-3);
				vec2 shadowOrigin = ctx.overscanUV + vec2(rd.x, rd.y * ctx.aspectRatio) * (exitT + shadowOffset);
				if (inUnit(shadowOrigin))
				{
					extVis =
						evalExteriorShadowIso(shadowOrigin, rd, isDir, max(localDistIso - exitT - shadowOffset, 0.0),
											  ctx.zoom, ctx.aspectRatio, ctx.overscanScale, ctx.jfaTexelIso);
				}
			}
#endif
			if (max(extVis.r, max(extVis.g, extVis.b)) > 1e-4)
			{
				float inH = inIso * ctx.isoToScreenH;
				float envFade = smoothstep(ctx.maxOptH, ctx.maxOptH * 0.72, inH);
				float ndlSssRim = max(dot(ctx.rimNormal, rd), 0.0) * ctx.rimMedial;
				vec3 sssRad = lightRad * extVis;
				acc.sssShallow += sssRad * (exp(-inH / ctx.edgePxH) * envFade * ndlSssRim);
				acc.sssSoft += sssRad * (exp(-inH / ctx.softDecayH) * envFade);
			}
		}
	}

	if (ctx.needGlassRim || ctx.needFallbackRim)
	{
		vec3 vis = vec3(1.0);
#ifdef SHADOWS_ENABLED
		if (castShadow)
		{
			vec2 dirUV = vec2(rd.x, rd.y * ctx.aspectRatio);
			vec2 rimOrigin = clamp(ctx.contSurfUV + dirUV * ctx.rimOffsetIso, 0.0, 1.0);
			if (isDir)
			{
				vis = evalExteriorShadowIso(rimOrigin, rd, true, 0.0, ctx.zoom, ctx.aspectRatio, ctx.overscanScale,
											ctx.jfaTexelIso);
			}
			else
			{
				vec2 lightUV = ctx.overscanUV + dirUV * localDistIso;
				vec2 rimToLightIso =
					vec2(lightUV.x - rimOrigin.x, (lightUV.y - rimOrigin.y) / max(ctx.aspectRatio, 1e-5));
				if (dot(rimToLightIso, rd) > 0.0)
				{
					float rimDistIso = length(rimToLightIso);
					vec2 rimRd = (rimDistIso > 1e-5) ? (rimToLightIso / rimDistIso) : rd;
					vis = evalExteriorShadowIso(rimOrigin, rimRd, false, rimDistIso, ctx.zoom, ctx.aspectRatio,
												ctx.overscanScale, ctx.jfaTexelIso);
				}
			}
		}
#endif
		vec3 contrib = lightRad * vis;
		acc.frontRim += contrib * ndlSharp;
		if (ctx.needGlassRim)
		{
			vec3 oppVis = mix(vis, vec3(1.0), ctx.glassness * 0.65);
			acc.oppRim += lightRad * (oppVis * max(dot(-ctx.normalSharp, rd), 0.0));
			vec3 H = normalize(normalize(vec3(rd, lightZ)) + vec3(0.0, 0.0, 1.0));
			float spec = pow(max(dot(ctx.normal3D, H), 0.0), ctx.specExp) * ctx.specNorm * ctx.bevelSpecMask;
			float specRim = pow(max(dot(ctx.normal3DSharp, H), 0.0), ctx.rimSpecExp) * rimSpecScale * ctx.rimSpecMask;
			acc.glassSpec += contrib * (spec + specRim);
		}
	}
}

// --- Main -------------------------------------------------------------------

void main()
{
	vec2 screenUV = v_texCoord;
	float aspectRatio = u_resolution.x / max(u_resolution.y, 1.0);
	float invAspect = 1.0 / max(aspectRatio, 1e-5);
	float overscanScale = 1.0 + u_overscan;
	float zoom = max(-u_camMatrix[3].z, 1e-4);
	float jfaTexelIso = 1.0 / max(float(u_distResolution.x), 1.0);
	vec2 overscanUV = toOverscanUV(screenUV);

	// 1. Raw signed distance determines inside/outside and antialiased silhouette
	float rawDist = texture(t_distanceSampledTexture, screenUV).x;
	float rawIso = rawToIso(rawDist);
#ifdef ANTIALIASING
	float smoothing = min(fwidth(rawDist), 2.0 * overscanScale / max(u_resolution.y, 1.0));
	float shapeFactor = 1.0 - smoothstep(-smoothing, smoothing, rawDist);
#else
	float shapeFactor = (rawDist <= 0.0) ? 1.0 : 0.0;
#endif

	// 2. Blended linear material color & properties
	vec4 colorSample = texture(t_colorTexture, screenUV);
	vec4 propsSample = texture(t_propsTexture, screenUV);
	vec3 albedoLinear = clamp(colorSample.rgb, 0.0, 1.0);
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
	ivec2 jfaCoord =
		clamp(ivec2(floor(overscanUV * vec2(u_distResolution))), ivec2(0), max(u_distResolution - ivec2(1), ivec2(0)));
	bool jfaValid = texelFetch(t_floodTexture, jfaCoord, 0).w > 0.5;
	float blendedSignedIso = sampleSignedIso(overscanUV, jfaTexelIso);
	float uDistIso = jfaValid ? abs(blendedSignedIso) : abs(rawIso);
#else
	bool jfaValid = false;
	float blendedSignedIso = rawIso;
	float uDistIso = abs(rawIso);
#endif
	float isoToScreenH = overscanScale * aspectRatio;
	float innerDepthH = max(-blendedSignedIso, 0.0) * isoToScreenH;

#if defined(DEBUG_SHOW_DISTANCE) || defined(DEBUG_SHOW_LIGHTING_DISTANCE)
	float jfaScreenW = blendedSignedIso * overscanScale;
#if defined(DEBUG_SHOW_DISTANCE) && defined(DEBUG_SHOW_LIGHTING_DISTANCE)
	float dd = 0.5 * ((mod(u_time, 2.0) < 1.0) ? rawDist : jfaScreenW);
#elif defined(DEBUG_SHOW_DISTANCE)
	float dd = 0.5 * rawDist;
#else
	float dd = 0.5 * jfaScreenW;
#endif
	float rings = 0.5 * (cos(500.0 * dd) + 1.0);
	vec3 debugCol = dd > 0.0 ? mix(vec3(1.0), vec3(0.2), rings)
							 : clamp(dd + 1.0, 0.2, 1.0) * mix(vec3(1.0, 0.2, 0.2), vec3(0.95, 0.55, 0.55), rings);
	FragColor = vec4(debugCol, 1.0);
	return;
#endif

	// 4. Lossless passthrough for UI pipeline outside UI shapes (avoids double tone-mapping)
	vec4 rawBgTex = texture(t_backgroundTexture, screenUV);
	vec3 rawBgSample = rawBgTex.rgb;
#ifdef TRANSPARENT_BACKGROUND
	float bgAlpha = clamp(rawBgTex.a, 0.0, 1.0);
#else
	float bgAlpha = 1.0;
#endif
#ifdef UI_PIPELINE
	if (shapeFactor <= 1e-4 && (u_ambienOcclusionStrength <= 1e-4 ||
								max(blendedSignedIso, 0.0) * isoToScreenH >= u_ambienOcclusionRadius * 0.001))
	{
#ifdef HDR_OUTPUT
		FragColor = vec4(decodeBackground(rawBgSample), bgAlpha);
#else
		FragColor = vec4(rawBgSample, bgAlpha);
#endif
		return;
	}
#endif

	vec3 bgLinear = decodeBackground(rawBgSample);
	vec3 shadowTintLin = toLinear(u_shadowTint);

	// 5. Shaded unrefracted background (early-out outside shapes — skips all normal & bevel math)
	vec3 shadedBg = (shapeFactor < 0.999) ? shadeBackgroundLinear(screenUV, bgLinear, zoom, aspectRatio, overscanScale,
																  jfaTexelIso, shadowTintLin, true, true)
										  : bgLinear;
	if (shapeFactor <= 1e-4)
	{
#ifdef HDR_OUTPUT
		FragColor = vec4(max(shadedBg, vec3(0.0)), bgAlpha);
#else
		FragColor = vec4(bgToSRGB(shadedBg), bgAlpha);
#endif
		return;
	}

	// 6. Smooth medial-axis-aware 2D & 2.5D normals from unsigned JFA
	vec2 rawN = safeNorm2(sampleSobelGrad(overscanUV, max(0.85 * jfaTexelIso, 1e-4), aspectRatio, false, jfaTexelIso),
						  vec2(0.0, 1.0), 1e-14);
	vec2 normalSharp = rawN;
	vec2 normalSmooth = rawN;
	float medialFade = 1.0;

	float bevelH = max(u_edgeNormalWidth, 0.002);
	float bevelIso = bevelH / max(isoToScreenH, 1e-5);
	float sssRadH = max(u_sssRadius * (0.65 + 0.55 * matSSS), 0.0005);

#ifdef JFA_NORMALS
	if (jfaValid)
	{
		float epsSharp = max(jfaTexelIso, 1e-4);
		vec2 ex = vec2(epsSharp, 0.0);
		vec2 ey = vec2(0.0, epsSharp * aspectRatio);
		vec2 gSharp = vec2(sampleSignedIso(clamp(overscanUV + ex, 0.0, 1.0), jfaTexelIso) -
							   sampleSignedIso(clamp(overscanUV - ex, 0.0, 1.0), jfaTexelIso),
						   sampleSignedIso(clamp(overscanUV + ey, 0.0, 1.0), jfaTexelIso) -
							   sampleSignedIso(clamp(overscanUV - ey, 0.0, 1.0), jfaTexelIso)) /
					  max(2.0 * epsSharp, 1e-6);
		vec2 jfaSharpN = safeNorm2(gSharp, rawN, 1e-8);
		normalSharp =
			safeNorm2(mix(rawN, jfaSharpN, smoothstep(0.5 * jfaTexelIso, 2.0 * jfaTexelIso, uDistIso)), rawN, 1e-8);

		float smoothRadius =
			clamp(max(1.8 * jfaTexelIso, uDistIso * 0.55), 1.8 * jfaTexelIso, max(6.5 * jfaTexelIso, bevelIso * 0.42));
		vec2 gSmooth = sampleSobelGrad(overscanUV, smoothRadius, aspectRatio, true, jfaTexelIso);
		float gMag = length(gSmooth);
		normalSmooth =
			(gMag > 1e-4)
				? safeNorm2(mix(rawN, gSmooth / gMag, smoothstep(0.25 * jfaTexelIso, 1.75 * jfaTexelIso, uDistIso)),
							normalSharp, 1e-8)
				: normalSharp;
		medialFade = mix(1.0, smoothstep(0.12, 0.94, gMag), smoothstep(0.8 * jfaTexelIso, 3.0 * jfaTexelIso, uDistIso));
	}
#endif

	float glassness = 1.0 - alpha;
	float depthT = clamp(innerDepthH / bevelH, 0.0, 1.0);
	float invT = 1.0 - depthT;
	vec2 nXY = normalSmooth * (pow(invT, mix(1.55, 2.05, glassness)) * mix(0.86, 0.94, glassness) * medialFade);
	vec3 normal3D = normalize(vec3(nXY, sqrt(max(1.0 - dot(nXY, nXY), 0.04))));
	vec2 snXY = normalSharp * (pow(invT, 3.2) * 0.95 * mix(1.0, medialFade, smoothstep(0.0, 0.25, depthT)));
	vec3 normal3DSharp = normalize(vec3(snXY, sqrt(max(1.0 - dot(snXY, snXY), 0.04))));

#ifdef DEBUG_SHOW_NORMALS
	FragColor = vec4(mix(bgToSRGB(shadedBg), normal3D * 0.5 + 0.5, shapeFactor), 1.0);
	return;
#endif

	// 7. Direct lighting: optical-depth SSS along +rd + continuous glass bezel highlights
	bool isGlass = alpha < 0.995;
	float sssGain = u_sssStrength * matSSS;
	float pxH = 1.0 / max(u_resolution.y, 1.0);
	float edgePxH = clamp(sssRadH * 0.12, 2.0 * pxH, 5.0 * pxH);
	float softDecayH = max(sssRadH * 0.65, 0.0005);
	float maxOptH = softDecayH * 4.2;
	float rimSmoothW = smoothstep(0.0, edgePxH * 1.6, innerDepthH);

	ShapeLightCtx lctx;
	lctx.overscanUV = overscanUV;
	lctx.contSurfUV =
		clamp(overscanUV + vec2(normalSharp.x, normalSharp.y * aspectRatio) * max(-blendedSignedIso, 0.0), 0.0, 1.0);
	lctx.normalSharp = normalSharp;
	lctx.rimNormal = safeNorm2(mix(normalSharp, normalSmooth, rimSmoothW), normalSmooth, 1e-8);
	lctx.normal3D = normal3D;
	lctx.normal3DSharp = normal3DSharp;
	lctx.aspectRatio = aspectRatio;
	lctx.overscanScale = overscanScale;
	lctx.zoom = zoom;
	lctx.jfaTexelIso = jfaTexelIso;
	lctx.isoToScreenH = isoToScreenH;
	lctx.edgePxH = edgePxH;
	lctx.softDecayH = softDecayH;
	lctx.maxOptH = maxOptH;
	lctx.maxOptIso = maxOptH / max(isoToScreenH, 1e-5);
	lctx.rimOffsetIso = max(2.2 * jfaTexelIso, 1e-3);
	lctx.rimMedial = mix(1.0, medialFade, rimSmoothW);
	lctx.glassness = glassness;
	lctx.specExp = mix(110.0, 14.0, roughness * roughness);
	lctx.specNorm = mix(0.95, 0.22, roughness);
	lctx.rimSpecExp = mix(42.0, 8.0, roughness);
	lctx.bevelSpecMask = smoothstep(0.0, 0.35, invT) * smoothstep(0.0, 0.72, medialFade);
	lctx.rimSpecMask = smoothstep(0.0, 0.55, invT) * smoothstep(0.0, 0.78, medialFade);
#ifdef SUBSURFACE_SCATTERING
	lctx.needSss = (sssGain > 1e-4) && (innerDepthH < maxOptH);
	lctx.needFallbackRim = false;
#else
	lctx.needSss = false;
	lctx.needFallbackRim = innerDepthH < max(4.0 * pxH, 0.005);
#endif
	lctx.needGlassRim = isGlass && (innerDepthH < bevelH * 1.15);

	ShapeLightAccum acc = ShapeLightAccum(vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0));
	if (u_numLights == 0)
	{
		accumulateLight(lctx, vec2(0.70710678, 0.70710678), vec3(1.0), true, true, 0.0, 0.62, 0.6, acc);
	}
	else
	{
		vec2 worldPos = screenToWorld(screenUV, zoom, aspectRatio);
		float worldToIso = 1.0 / max(2.0 * zoom * aspectRatio * overscanScale, 1e-5);
		for (int i = 0; i < u_numLights && i < 8; ++i)
		{
			Light2D light = u_lights[i];
			if (light.color.a <= 1e-4)
				continue;

			vec3 lightLin = toLinear(light.color.rgb) * light.color.a;
			if (light.type == 0)
			{
				vec2 dir = safeNorm2(light.direction, vec2(0.70710678, 0.70710678), 1e-8);
				accumulateLight(lctx, dir, lightLin, light.castShadows != 0, true, 0.0, 0.62, 0.6, acc);
			}
			else
			{
				vec2 rd;
				float distWorld;
				float factor = evalLocalLight(light, worldPos, rd, distWorld);
				if (factor > 1e-4)
				{
					float distIso = distWorld * worldToIso;
					accumulateLight(lctx, rd, lightLin * factor, light.castShadows != 0, false, distIso, 0.55, 0.55,
									acc);
				}
			}
		}
	}

	// 8. Opaque liquid body: flat non-plastic core matched to background ambient + hue-shifted SSS glow
	vec3 ambientBase = u_ambientLight * shadowTintLin;
	vec3 directScale = max(vec3(1.0) - ambientBase, vec3(0.0));
	vec3 bodyMul =
		(u_numLights > 0) ? max(ambientBase + acc.dirDiffuse * directScale + acc.localDiffuse, vec3(0.0)) : vec3(1.0);
	vec3 liquidBody = albedoLinear * bodyMul;
#ifdef SUBSURFACE_SCATTERING
	if (lctx.needSss)
	{
		vec3 rimTint = directLitHueTint(albedoLinear);
		vec3 scatterTint = mix(albedoLinear, rimTint, 0.30);
		float albedoPeak = max(albedoLinear.r, max(albedoLinear.g, albedoLinear.b));
		float darkMask = 1.0 - smoothstep(0.0, 0.14, albedoPeak);
		vec3 darkFloor = max(shadowTintLin, vec3(0.18)) * (0.30 * darkMask);
		liquidBody +=
			((rimTint * 1.15 + darkFloor) * acc.sssShallow + (scatterTint * 0.65 + darkFloor * 0.25) * acc.sssSoft) *
			sssGain;
	}
#else
	if (lctx.needFallbackRim)
	{
		float borderMask = 1.0 - smoothstep(0.0, max(2.0 * pxH, 0.0025), innerDepthH);
		liquidBody += mix(albedoLinear, shadowTintLin, 0.35) * acc.frontRim * (0.5 * borderMask);
	}
#endif

	// 9. Transparent refraction & rim optics (alpha < 1.0 only)
	vec3 finalShapeLinear = liquidBody;
	float shapeAlpha = 1.0;
	if (isGlass)
	{
		vec3 refrLitBg;
#ifdef TRANSPARENT_BACKGROUND
		float refrBgAlpha = bgAlpha;
#endif
#ifdef REFRACTION
		float ior = mix(1.42, 1.56, glassness);
		vec3 refrRay = refract(vec3(0.0, 0.0, -1.0), normal3D, 1.0 / ior);
		float bezelWarp = 0.092 * u_refractionIntensity * (0.28 + 0.72 * pow(invT, 0.72)) * (0.35 + 0.65 * glassness);
		vec2 refrOffset = vec2(refrRay.x * invAspect, refrRay.y) * bezelWarp;

		float disp = u_glassDispersion * (0.06 + 0.42 * clamp(1.0 - normal3D.z, 0.0, 1.0)) * glassness;
		vec2 uvG = clamp(screenUV + refrOffset, 0.001, 0.999);
		vec2 uvR = clamp(screenUV + refrOffset * (1.0 - disp), 0.001, 0.999);
		vec2 uvB = clamp(screenUV + refrOffset * (1.0 + disp), 0.001, 0.999);
#ifdef TRANSPARENT_BACKGROUND
		refrBgAlpha = clamp(texture(t_backgroundTexture, uvG).a, 0.0, 1.0);
#endif

		float blurRadH = (0.0008 + roughness * roughness * 0.015) * (0.3 + 0.7 * glassness);
#ifdef UI_PIPELINE
		blurRadH *= 0.55;
#endif
		vec3 bgAcc = vec3(decodeBackground(texture(t_backgroundTexture, uvR).rgb).r,
						  decodeBackground(texture(t_backgroundTexture, uvG).rgb).g,
						  decodeBackground(texture(t_backgroundTexture, uvB).rgb).b) *
					 0.20;

		if (blurRadH > 0.0009)
		{
			vec2 blurRadUV = vec2(blurRadH * invAspect, blurRadH);
			vec2 dispVec = refrOffset * disp;
			for (int tIdx = 0; tIdx < 8; ++tIdx)
			{
				vec2 tapUV = uvG + VOGEL_8[tIdx] * blurRadUV;
				vec3 tapG = decodeBackground(texture(t_backgroundTexture, clamp(tapUV, 0.001, 0.999)).rgb);
				if (disp > 0.012 && (tIdx & 1) == 0)
				{
					tapG.r = decodeBackground(texture(t_backgroundTexture, clamp(tapUV - dispVec, 0.001, 0.999)).rgb).r;
					tapG.b = decodeBackground(texture(t_backgroundTexture, clamp(tapUV + dispVec, 0.001, 0.999)).rgb).b;
				}
				bgAcc += tapG * 0.10;
			}
		}
		else
		{
			vec2 texel = 1.0 / max(u_resolution, vec2(1.0));
			vec3 sSum = vec3(0.0);
			for (int sIdx = 0; sIdx < 4; ++sIdx)
			{
				vec2 o = RGSS_4[sIdx] * texel;
				sSum.r += decodeBackground(texture(t_backgroundTexture, uvR + o).rgb).r;
				sSum.g += decodeBackground(texture(t_backgroundTexture, uvG + o).rgb).g;
				sSum.b += decodeBackground(texture(t_backgroundTexture, uvB + o).rgb).b;
			}
			bgAcc += sSum * 0.20;
		}

		vec3 refrMod = shadeBackgroundLinear(uvG, bgAcc, zoom, aspectRatio, overscanScale, jfaTexelIso, shadowTintLin,
											 false, false);
		refrLitBg = mix(mix(refrMod, max(bgAcc, refrMod), 0.78), refrMod, clamp(alpha * 1.25, 0.0, 1.0));
#else
		refrLitBg = shadeBackgroundLinear(screenUV, bgLinear, zoom, aspectRatio, overscanScale, jfaTexelIso,
										  shadowTintLin, false, false);
#endif

		// Keep material tint consistent out to the edge (only subtle extra depth in the core)
		float thickNorm = smoothstep(0.0, max(bevelH * 2.2, 0.01), innerDepthH);
		vec3 beerTint = exp(-(vec3(1.0) - albedoLinear) * (0.88 + 0.28 * thickNorm) * (0.18 + 1.45 * alpha));
		vec3 liftedBg = refrLitBg * (1.0 + 0.08 * glassness);
		liftedBg = max(mix(vec3(luma(liftedBg)), liftedBg, 1.0 + 0.14 * glassness), vec3(0.0));
		vec3 glassTint = albedoLinear * (0.045 * glassness * (0.85 + 0.15 * thickNorm));

		float fresnelGlass = mix(0.02, 1.0, pow(1.0 - clamp(normal3D.z, 0.0, 1.0), 2.8));
		float rimBand = 1.0 - smoothstep(0.0, max(bevelH * 0.2, 2.0 * pxH), innerDepthH);
		float thinHairline = 1.0 - smoothstep(0.0, max(bevelH * 0.08, 1.4 * pxH), innerDepthH);
		float innerBand = smoothstep(0.0, max(bevelH * 0.10, pxH), innerDepthH) *
						  (1.0 - smoothstep(bevelH * 0.10, bevelH * 0.48, innerDepthH));

		// Keep the directly lit bevel edge at full opacity (Fresnel-like solid lit rim)
		float frontLit = clamp(max(acc.frontRim.r, max(acc.frontRim.g, acc.frontRim.b)), 0.0, 1.0);
		float baseAlpha = smoothstep(0.0, 1.0, pow(alpha, 1.12));
		float rimOpaque = mix(baseAlpha, 1.0, rimBand * frontLit);
		float hairlineDim = 1.0 - thinHairline * 0.06 * glassness * (1.0 - clamp(luma(acc.frontRim), 0.0, 1.0) * 0.75);

		vec3 satMat = mix(albedoLinear, pow(max(albedoLinear, vec3(0.02)), vec3(0.60)), 0.45);
		float glossMod = (1.0 - roughness * 0.52) * glassness;

		// Crisp specular catchlights and subtle Fresnel accents
		const float BORDER_VALUE = 0.5;
		vec3 glassHighlights = vec3(0.0);
		glassHighlights += BORDER_VALUE * (acc.frontRim * 0.78) * (rimBand * glossMod);
		glassHighlights += satMat * (acc.frontRim * 0.42) * (fresnelGlass * glossMod);
		glassHighlights +=
			(BORDER_VALUE * 0.75) * satMat * (acc.oppRim * 0.55) * ((0.52 * innerBand + 0.34 * rimBand) * glossMod);
		glassHighlights +=
			mix(satMat, vec3(1.0), 0.32) * 0.18 * ((0.78 * thinHairline + 0.08 * fresnelGlass) * glossMod);

		vec3 transmitted = liftedBg * beerTint
#ifdef TRANSPARENT_BACKGROUND
							   * refrBgAlpha
#endif
						   + glassTint;
		vec3 glassPremul = mix(transmitted, liquidBody, rimOpaque) * hairlineDim + glassHighlights;
#ifdef TRANSPARENT_BACKGROUND
		float highlightAlpha = clamp(max(glassHighlights.r, max(glassHighlights.g, glassHighlights.b)), 0.0, 1.0);
		float ownGlassAlpha = clamp(rimOpaque + 0.045 * glassness + highlightAlpha, 0.0, 1.0);
		shapeAlpha = ownGlassAlpha + refrBgAlpha * (1.0 - ownGlassAlpha);
		finalShapeLinear = (shapeAlpha > 1e-5) ? (glassPremul / shapeAlpha) : vec3(0.0);
#else
		finalShapeLinear = glassPremul;
#endif
	}

	// 10. Emissive material self-illumination
	if (emission > 1e-4)
	{
		float coreHot = mix(0.88, 1.20, smoothstep(0.0, max(bevelH * 0.85, 0.004), innerDepthH));
		float glassBoost = mix(1.55 + 0.55 * (1.0 - normal3D.z), 1.0, alpha);
		vec3 emissiveAdd = albedoLinear * (emission * coreHot * glassBoost);
#ifdef TRANSPARENT_BACKGROUND
		if (shapeAlpha < 0.999)
		{
			float emA = clamp(max(emissiveAdd.r, max(emissiveAdd.g, emissiveAdd.b)), 0.0, 1.0);
			float newAlpha = clamp(shapeAlpha + emA * (1.0 - shapeAlpha), 0.0, 1.0);
			vec3 premul = finalShapeLinear * shapeAlpha + emissiveAdd;
			shapeAlpha = newAlpha;
			finalShapeLinear = (shapeAlpha > 1e-5) ? (premul / shapeAlpha) : vec3(0.0);
		}
		else
#endif
		{
			finalShapeLinear += emissiveAdd;
		}
	}

	// 11. Antialiased composite & HDR soft-shoulder tone mapping
#ifdef TRANSPARENT_BACKGROUND
	float outAlpha = mix(bgAlpha, shapeAlpha, shapeFactor);
	vec3 composedPremul = mix(shadedBg * bgAlpha, finalShapeLinear * shapeAlpha, shapeFactor);
	vec3 composedLinear = (outAlpha > 1e-5) ? max(composedPremul / outAlpha, vec3(0.0)) : vec3(0.0);
#else
	float outAlpha = 1.0;
	vec3 composedLinear = max(mix(shadedBg, finalShapeLinear, shapeFactor), vec3(0.0));
#endif
#ifdef HDR_OUTPUT
	FragColor = vec4(composedLinear, outAlpha);
#else
#ifdef UI_PIPELINE
	vec3 bgSRGB = toSRGB(clamp(shadedBg, 0.0, 1.0));
	vec3 shapeSRGB = toSRGB(softToneMap(max(finalShapeLinear, vec3(0.0))));
#ifdef TRANSPARENT_BACKGROUND
	vec3 finalSRGB =
		(outAlpha > 1e-5) ? (mix(bgSRGB * bgAlpha, shapeSRGB * shapeAlpha, shapeFactor) / outAlpha) : vec3(0.0);
#else
	vec3 finalSRGB = mix(bgSRGB, shapeSRGB, shapeFactor);
#endif
#else
	vec3 finalSRGB = toSRGB(softToneMap(composedLinear));
#endif
	FragColor = vec4(clamp(finalSRGB, 0.0, 1.0), outAlpha);
#endif
}

#version 300 es
precision highp float;
precision highp int;

// Intermediate passes (u_finalPass == 0, RGBA16F):
//   .xy = exact biased integer seed texel coordinate (seedCoord - 2048.0).
//         Every integer in [0, 4096] is represented bit-for-bit exactly in IEEE FP16,
//         completely preventing accumulated FP16 relay rounding errors across large jump steps!
//   .z  = unsigned Euclidean distance in overscan-width isotropic UV units
//   .w  = valid seed flag (1.0 = valid, 0.0 = unseeded)
//
// Final pass (u_finalPass != 0, RGBA16F):
//   .xy = relative UV offset (seedUV - texelCenterUV) to the nearest zero-contour surface point
//   .z  = unsigned Euclidean distance in overscan-width isotropic UV units
//   .w  = valid seed flag (1.0 = valid, 0.0 = unseeded)
layout(location = 0) out vec4 FragColor;

in vec2 v_texCoord;

uniform sampler2D t_prevSeeds;
uniform sampler2D t_initSeeds; // Untouched jump_flood_init output (.xy = sub-pixel offset in texels)
uniform int u_jump;			   // Jump distance in texels
uniform int u_firstPass;	   // 1 when t_prevSeeds is t_initSeeds
uniform int u_finalPass;	   // 1 on the last JFA+1 pass to emit UV delta for downstream consumers
uniform float u_aspectScale;   // height / width
uniform ivec2 u_resolution;	   // texture resolution in texels

const float SEED_BIAS = 2048.0;

const ivec2 OFFSETS[8] = ivec2[8](ivec2(-1, 0), ivec2(1, 0), ivec2(0, -1), ivec2(0, 1), ivec2(-1, -1), ivec2(-1, 1),
								  ivec2(1, -1), ivec2(1, 1));

void main()
{
	ivec2 maxCoord = max(u_resolution - ivec2(1), ivec2(0));
	ivec2 coord = clamp(ivec2(gl_FragCoord.xy), ivec2(0), maxCoord);
	vec2 invRes = 1.0 / max(vec2(u_resolution), vec2(1.0));

	vec4 current = texelFetch(t_prevSeeds, coord, 0);
	ivec2 bestSeedCoord = coord;
	vec2 bestFullDeltaTex = vec2(0.0);
	float bestValid = 0.0;
	float bestDistSq = 1e12;

	if (current.w > 0.5)
	{
		bestSeedCoord =
			(u_firstPass != 0) ? coord : clamp(ivec2(floor(current.xy + SEED_BIAS + 0.5)), ivec2(0), maxCoord);
		vec2 curSub = (u_firstPass != 0) ? current.xy : texelFetch(t_initSeeds, bestSeedCoord, 0).xy;
		bestFullDeltaTex = vec2(bestSeedCoord - coord) + curSub;
		vec2 curIso = vec2(bestFullDeltaTex.x * invRes.x, bestFullDeltaTex.y * invRes.y * u_aspectScale);
		bestDistSq = dot(curIso, curIso);
		bestValid = 1.0;
	}

	for (mediump int i = 0; i < 8; i++)
	{
		ivec2 off = OFFSETS[i] * u_jump;
		ivec2 sampleCoord = coord + off;

		if (sampleCoord.x < 0 || sampleCoord.y < 0 || sampleCoord.x >= u_resolution.x ||
			sampleCoord.y >= u_resolution.y)
		{
			continue;
		}

		vec4 nData = texelFetch(t_prevSeeds, sampleCoord, 0);
		if (nData.w < 0.5)
		{
			continue;
		}

		ivec2 candSeedCoord =
			(u_firstPass != 0) ? sampleCoord : clamp(ivec2(floor(nData.xy + SEED_BIAS + 0.5)), ivec2(0), maxCoord);
		vec2 candSub = (u_firstPass != 0) ? nData.xy : texelFetch(t_initSeeds, candSeedCoord, 0).xy;
		vec2 candFullDeltaTex = vec2(candSeedCoord - coord) + candSub;
		vec2 iso = vec2(candFullDeltaTex.x * invRes.x, candFullDeltaTex.y * invRes.y * u_aspectScale);
		float dSq = dot(iso, iso);

		if (dSq < bestDistSq)
		{
			bestDistSq = dSq;
			bestSeedCoord = candSeedCoord;
			bestFullDeltaTex = candFullDeltaTex;
			bestValid = 1.0;
		}
	}

	if (bestValid < 0.5)
	{
		FragColor = vec4(0.0, 0.0, 1000.0, 0.0);
		return;
	}

	float finalDist = sqrt(bestDistSq);
	if (u_finalPass != 0)
	{
		FragColor = vec4(bestFullDeltaTex * invRes, finalDist, 1.0);
	}
	else
	{
		FragColor = vec4(vec2(bestSeedCoord) - SEED_BIAS, finalDist, 1.0);
	}
}

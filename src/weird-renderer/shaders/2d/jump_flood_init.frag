#version 300 es
precision highp float;
precision highp int;

// Output layout (RGBA16F):
//   .xy = sub-pixel offset in TEXELS (seedCoordFloat - texelCenterCoord, in [-1, 1])
//         Kept in texel units (not UV) to avoid FP16 flush-to-zero subnormal loss near |d| -> 0.
//   .z  = unsigned Euclidean distance in overscan-width isotropic UV units (>= 0.0, 1000.0 if unseeded)
//   .w  = valid seed flag (1.0 = valid, 0.0 = unseeded)
//
// Only zero-contour boundary texels are seeded so JFA propagates exact unsigned distances
// both outward (for raymarching/GI/shadows) and inward (for corrected interior normals, SSS,
// and curved liquid-glass bevels). Inside vs. outside sign comes from the raw distance texture.
layout(location = 0) out vec4 FragColor;

in vec2 v_texCoord;

uniform sampler2D t_distanceTexture;
uniform ivec2 u_resolution;
uniform float u_aspectScale; // height / width

void main()
{
	ivec2 maxCoord = u_resolution - ivec2(1);
	ivec2 coord = clamp(ivec2(gl_FragCoord.xy), ivec2(0), maxCoord);

	float d = texelFetch(t_distanceTexture, coord, 0).x;

	float dL = texelFetch(t_distanceTexture, clamp(coord + ivec2(-1, 0), ivec2(0), maxCoord), 0).x;
	float dR = texelFetch(t_distanceTexture, clamp(coord + ivec2(1, 0), ivec2(0), maxCoord), 0).x;
	float dB = texelFetch(t_distanceTexture, clamp(coord + ivec2(0, -1), ivec2(0), maxCoord), 0).x;
	float dT = texelFetch(t_distanceTexture, clamp(coord + ivec2(0, 1), ivec2(0), maxCoord), 0).x;

	bool inside = d <= 0.0;
	bool crossL = (coord.x > 0) && (inside ? (dL > 0.0) : (dL <= 0.0));
	bool crossR = (coord.x < maxCoord.x) && (inside ? (dR > 0.0) : (dR <= 0.0));
	bool crossB = (coord.y > 0) && (inside ? (dB > 0.0) : (dB <= 0.0));
	bool crossT = (coord.y < maxCoord.y) && (inside ? (dT > 0.0) : (dT <= 0.0));

	bool isExactZero = (d == 0.0);
	bool isBoundary = isExactZero || crossL || crossR || crossB || crossT;

	if (!isBoundary)
	{
		// Keep unseeded distance finite well within GL_RGBA16F range (max 65504.0)
		FragColor = vec4(0.0, 0.0, 1000.0, 0.0);
		return;
	}

	// Recover subnormal distance safely when GL_RGBA16F flushes |d| < 6.1035e-5 to 0.0
	float dEval = d;
	if (isExactZero && (crossL || crossR || crossB || crossT))
	{
		dEval = clamp(0.25 * (dL + dR + dB + dT), -6.1035156e-5, 6.1035156e-5);
	}

	vec2 deltaTexels = vec2(0.0);

	if (abs(dEval) > 1e-12)
	{
		// 1. Closest linear zero-crossing across cardinal boundary edges (robust on 1px outlines & CSG corners)
		float bestEdgeDistSq = 1e9;
		vec2 bestEdgeOffset = vec2(0.0);

		if (crossL)
		{
			float denom = dEval - dL;
			float t = (abs(denom) > 1e-12) ? clamp(dEval / denom, 0.0, 1.0) : 0.5;
			if (t * t < bestEdgeDistSq)
			{
				bestEdgeDistSq = t * t;
				bestEdgeOffset = vec2(-t, 0.0);
			}
		}
		if (crossR)
		{
			float denom = dEval - dR;
			float t = (abs(denom) > 1e-12) ? clamp(dEval / denom, 0.0, 1.0) : 0.5;
			if (t * t < bestEdgeDistSq)
			{
				bestEdgeDistSq = t * t;
				bestEdgeOffset = vec2(t, 0.0);
			}
		}
		if (crossB)
		{
			float denom = dEval - dB;
			float t = (abs(denom) > 1e-12) ? clamp(dEval / denom, 0.0, 1.0) : 0.5;
			if (t * t < bestEdgeDistSq)
			{
				bestEdgeDistSq = t * t;
				bestEdgeOffset = vec2(0.0, -t);
			}
		}
		if (crossT)
		{
			float denom = dEval - dT;
			float t = (abs(denom) > 1e-12) ? clamp(dEval / denom, 0.0, 1.0) : 0.5;
			if (t * t < bestEdgeDistSq)
			{
				bestEdgeDistSq = t * t;
				bestEdgeOffset = vec2(0.0, t);
			}
		}

		deltaTexels = bestEdgeOffset;

		// 2. Scale-invariant sub-pixel Newton-Raphson projection onto the continuous zero contour
		vec2 grad = vec2(dR - dL, dT - dB) * 0.5;
		float gradSq = dot(grad, grad);
		if (gradSq > 1e-12)
		{
			vec2 nr = -dEval * grad / gradSq;
			float nrSq = dot(nr, nr);
			if (nrSq <= bestEdgeDistSq * 1.15 + 0.02 && abs(nr.x) <= 1.0 && abs(nr.y) <= 1.0)
			{
				deltaTexels = nr;
			}
		}
	}

	vec2 invRes = 1.0 / vec2(u_resolution);
	vec2 deltaUV = deltaTexels * invRes;
	vec2 iso = vec2(deltaUV.x, deltaUV.y * u_aspectScale);
	float unsignedDist = length(iso);

	FragColor = vec4(deltaTexels, unsignedDist, 1.0);
}

#version 300 es
precision highp float;
precision highp int;

layout(location = 0) out vec4 FragColor;		 // Blended linear RGBA
layout(location = 1) out vec4 FragMaterialProps; // Blended (emission, subsurface, roughness, insideFlag)

in vec2 v_texCoord;

uniform sampler2D t_colorTexture;
uniform sampler2D t_propsTexture;
uniform sampler2D t_distanceSampledTexture;

uniform bool u_horizontal;
uniform float u_overscan;

const float kWeights[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);

void main()
{
	vec2 texSize = vec2(textureSize(t_colorTexture, 0));
	vec2 texOffset = 1.0 / texSize;

	vec4 centerColor = texture(t_colorTexture, v_texCoord);
	vec4 centerProps = texture(t_propsTexture, v_texCoord);
	float centerDist = texture(t_distanceSampledTexture, v_texCoord).x;
	bool centerInside = centerDist <= 0.0;

	// Allow slight margin across the contour for smooth AA edge colors, while blocking color/emission
	// bleed between distinct shapes separated by empty air.
	float edgeMargin = 1.5 * (1.0 + u_overscan) / max(texSize.x, 1.0);

	vec4 accumColor = centerColor * kWeights[0];
	vec4 accumProps = centerProps * kWeights[0];
	float totalWeight = kWeights[0];

	vec2 stepDir = u_horizontal ? vec2(texOffset.x, 0.0) : vec2(0.0, texOffset.y);

	// Track whether we crossed empty air in + and - directions so merging blobs stay miscible
	// while separate shapes never leak emission across narrow gaps.
	float openPos = 1.0;
	float openNeg = 1.0;

	for (int i = 1; i < 5; ++i)
	{
		vec2 off = stepDir * float(i);

		vec2 uvPos = clamp(v_texCoord + off, vec2(0.0), vec2(1.0));
		float dPos = texture(t_distanceSampledTexture, uvPos).x;
		if (centerInside && dPos > edgeMargin)
		{
			openPos = 0.0;
		}
		float wPos = kWeights[i] * (centerInside ? openPos : (dPos <= edgeMargin ? 0.35 : 1.0));
		accumColor += texture(t_colorTexture, uvPos) * wPos;
		accumProps += texture(t_propsTexture, uvPos) * wPos;
		totalWeight += wPos;

		vec2 uvNeg = clamp(v_texCoord - off, vec2(0.0), vec2(1.0));
		float dNeg = texture(t_distanceSampledTexture, uvNeg).x;
		if (centerInside && dNeg > edgeMargin)
		{
			openNeg = 0.0;
		}
		float wNeg = kWeights[i] * (centerInside ? openNeg : (dNeg <= edgeMargin ? 0.35 : 1.0));
		accumColor += texture(t_colorTexture, uvNeg) * wNeg;
		accumProps += texture(t_propsTexture, uvNeg) * wNeg;
		totalWeight += wNeg;
	}

	float invWeight = 1.0 / max(totalWeight, 1e-6);
	FragColor = accumColor * invWeight;
	FragMaterialProps = vec4(accumProps.xyz * invWeight, centerInside ? 1.0 : 0.0);
}

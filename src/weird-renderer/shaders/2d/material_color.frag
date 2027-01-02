#version 300 es
precision highp float;
precision highp int;

#include "../common/utils.glsl"

layout(location = 0) out vec4 FragColor;		 // Linear RGBA (albedo.rgb, opacity)
layout(location = 1) out vec4 FragMaterialProps; // (emission, subsurface, roughness, 0.0)

// Inputs from vertex shader
in vec2 v_texCoord;

uniform mat4 u_camMatrix;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_deltaTime;
uniform float u_materialBlendSpeed;
uniform float u_overscan;
uniform int u_hasMaterialHistory;

uniform mat4 u_oldCamMatrix;
uniform sampler2D t_materialDataTexture;
uniform sampler2D t_currentColorTexture;
uniform sampler2D t_currentPropsTexture;
uniform sampler2D t_floodTexture;
uniform vec3 u_camPositionChange;

struct Material2D
{
	vec4 color;
	vec4 secondaryColor;
	int pattern;
	float patternScale;
	float emission;
	float subsurface;
	float roughness;
};

uniform Material2D u_materials[16];

// INJECTION POINT (slot 1 — keep #include order unchanged)
#include "custom_patterns_injection"

#ifndef HAS_CUSTOM_PATTERNS
vec4 evaluateCustomPattern(int materialId, Material2D mat, vec2 worldPos, float dist, vec2 normal)
{
	return mat.color;
}
#endif

float sampleSignedDist(vec2 screenUV)
{
	float rawD = texture(t_materialDataTexture, screenUV).x;
#ifdef JFA_NORMALS
	float overscanScale = 1.0 + u_overscan;
	vec2 overscanUV = 0.5 + (screenUV - 0.5) / overscanScale;
	vec4 flood = texture(t_floodTexture, overscanUV);
	if (flood.w > 0.999)
	{
		float jfaSigned = (rawD <= 0.0 ? -1.0 : 1.0) * flood.z * overscanScale;
		float jfaTexel = overscanScale / max(float(textureSize(t_floodTexture, 0).x), 1.0);
		float blend = smoothstep(0.5 * jfaTexel, 2.0 * jfaTexel, abs(rawD));
		return mix(rawD, jfaSigned, blend);
	}
#endif
	return rawD;
}

vec2 computeNormal2D(vec2 screenUV)
{
	vec2 eps = vec2(2.0) / u_resolution;
	float dx = sampleSignedDist(screenUV + vec2(eps.x, 0.0)) - sampleSignedDist(screenUV - vec2(eps.x, 0.0));
	float dy = sampleSignedDist(screenUV + vec2(0.0, eps.y)) - sampleSignedDist(screenUV - vec2(0.0, eps.y));
	vec2 grad = vec2(dx, dy);
	float len2 = dot(grad, grad);
	return (len2 > 1e-10) ? grad * inversesqrt(len2) : vec2(0.0, 1.0);
}

vec4 evaluatePattern(int materialId, Material2D mat, vec2 worldPos, vec2 screenUV, float worldDist)
{
	vec4 baseColor = mat.color;

	if (mat.pattern == 1) // Checkers
	{
		vec2 p = floor(worldPos * mat.patternScale);
		float check = mod(p.x + p.y, 2.0);
		baseColor = mix(mat.color, mat.secondaryColor, check);
	}
	else if (mat.pattern == 2) // Perlin / procedural noise
	{
		vec2 p = worldPos * mat.patternScale * 0.2;
		vec2 i = floor(p);
		vec2 f = fract(p);
		f = f * f * (3.0 - 2.0 * f);
		float n00 = hash(i);
		float n10 = hash(i + vec2(1.0, 0.0));
		float n01 = hash(i + vec2(0.0, 1.0));
		float n11 = hash(i + vec2(1.0, 1.0));
		float n = mix(mix(n00, n10, f.x), mix(n01, n11, f.x), f.y);
		baseColor = mix(mat.color, mat.secondaryColor, n);
	}
	else if (mat.pattern == 3) // Waves
	{
		float w =
			sin(worldPos.y * mat.patternScale + sin(worldPos.x * mat.patternScale * 0.5) + u_time * 2.0) * 0.5 + 0.5;
		baseColor = mix(mat.color, mat.secondaryColor, w);
	}
	else if (mat.pattern == 4) // Gradient
	{
		float g = clamp(0.5 + (worldPos.y * mat.patternScale * 0.1), 0.0, 1.0);
		baseColor = mix(mat.secondaryColor, mat.color, g);
	}
	else if (mat.pattern == 5) // TopEdge
	{
		vec2 normal = computeNormal2D(screenUV);
		float top = smoothstep(0.35, 0.65, normal.y);
		float edge = 1.0 - smoothstep(mat.patternScale * 0.75, mat.patternScale, -worldDist);
		baseColor = mix(mat.color, mat.secondaryColor, top * edge);
	}
	else if (mat.pattern == 6) // Custom
	{
		vec2 normal = computeNormal2D(screenUV);
		baseColor = evaluateCustomPattern(materialId, mat, worldPos, worldDist, normal);
	}

	return baseColor;
}

void main()
{
	vec2 screenUV = v_texCoord;
	vec4 data = texture(t_materialDataTexture, screenUV);
	float rawDistance = data.x;
	int materialId = int(data.y);
	float mask = data.z;

	float aspectRatio = u_resolution.x / u_resolution.y;
	float zoom = max(-u_camMatrix[3].z, 0.001);
	vec2 uv = (2.0 * screenUV) - 1.0;
	uv.x *= aspectRatio;
	vec2 worldPos = (zoom * uv) - u_camMatrix[3].xy;
	float signedDist = sampleSignedDist(screenUV);
	float worldDist = signedDist * (2.0 * zoom * aspectRatio);

	// New material color and physical properties
	vec4 c = vec4(1.0, 1.0, 1.0, 0.0);
	vec4 props = vec4(0.0, 1.0, 0.12, 0.0);
	if (materialId >= 0 && materialId < 16)
	{
		Material2D mat = u_materials[materialId];
		c = evaluatePattern(materialId, mat, worldPos, screenUV, worldDist);
		props = vec4(max(mat.emission, 0.0), clamp(mat.subsurface, 0.0, 2.0), clamp(mat.roughness, 0.0, 1.0), 0.0);
	}
	c = vec4(toLinear(c.rgb), clamp(c.a, 0.0, 1.0));

#ifdef MATERIAL_BLENDING
	if (u_hasMaterialHistory != 0)
	{
		// Reproject into previous frame's accumulated material textures
		float oldZoom = max(-u_oldCamMatrix[3].z, 0.001);
		float zoomRatio = zoom / oldZoom;
		vec2 camPosChange = u_oldCamMatrix[3].xy - u_camMatrix[3].xy;
		vec2 prevTexCoord;
		prevTexCoord.x = zoomRatio * (screenUV.x - 0.5) + 0.5 + 0.5 * camPosChange.x / (oldZoom * aspectRatio);
		prevTexCoord.y = zoomRatio * (screenUV.y - 0.5) + 0.5 + 0.5 * camPosChange.y / oldZoom;

		bool validHistory =
			prevTexCoord.x >= 0.0 && prevTexCoord.x <= 1.0 && prevTexCoord.y >= 0.0 && prevTexCoord.y <= 1.0;
		if (validHistory)
		{
			float alphaBlend = clamp(u_deltaTime * u_materialBlendSpeed, 0.0, 1.0);
			float instantMask = clamp(mask, 0.0, 1.0);

			vec4 currentColor = clamp(texture(t_currentColorTexture, prevTexCoord), 0.0, 1.0);
			// Ensure temporal blending always advances past FP16 ULP (~0.0005 near 1.0) at high FPS
			// so opaque materials never stall permanently below 0.995 in RGBA16F history.
			vec4 colorDiff = c - currentColor;
			vec4 blendedColor =
				currentColor + sign(colorDiff) * min(abs(colorDiff), max(abs(colorDiff) * alphaBlend, vec4(0.002)));
			c = mix(blendedColor, c, instantMask);

			// Preserve HDR emission range during temporal liquid mixing
			vec4 currentProps =
				clamp(texture(t_currentPropsTexture, prevTexCoord), vec4(0.0), vec4(64.0, 2.0, 1.0, 1.0));
			vec4 blendedProps = mix(currentProps, props, alphaBlend);
			props = mix(blendedProps, props, instantMask);
		}
	}
#endif

	// Keep unused variable warning silent if needed
	FragColor = c;
	FragMaterialProps = vec4(props.xyz, rawDistance <= 0.0 ? 1.0 : 0.0);
}

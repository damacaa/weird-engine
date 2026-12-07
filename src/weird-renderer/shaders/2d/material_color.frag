#version 300 es
precision highp float;
precision highp int;

#include "../common/utils.glsl"

layout(location = 0) out vec4 FragColor;

// Inputs from vertex shader
in vec3 v_worldPos;
in vec3 v_normal;
in vec3 v_color;
in vec2 v_texCoord;

uniform mat4 u_camMatrix;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_deltaTime;
uniform float u_materialBlendSpeed;

uniform mat4 u_oldCamMatrix;
uniform sampler2D t_materialDataTexture;
uniform sampler2D t_currentColorTexture;
uniform vec3 u_camPositionChange;

struct Material2D
{
	vec4 color;
	vec4 secondaryColor;
	int pattern;
	float patternScale;
};

uniform Material2D u_materials[16];

// INJECTION POINT
#include "custom_patterns_injection"

#ifndef HAS_CUSTOM_PATTERNS
vec4 evaluateCustomPattern(int materialId, Material2D mat, vec2 worldPos, float dist, vec2 normal)
{
	return mat.color;
}
#endif

vec2 computeNormal2D(vec2 screenUV)
{
	vec2 eps = vec2(2.0) / u_resolution;
	float dx = texture(t_materialDataTexture, screenUV + vec2(eps.x, 0.0)).x -
			   texture(t_materialDataTexture, screenUV - vec2(eps.x, 0.0)).x;
	float dy = texture(t_materialDataTexture, screenUV + vec2(0.0, eps.y)).x -
			   texture(t_materialDataTexture, screenUV - vec2(0.0, eps.y)).x;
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
	vec4 color = texture(t_materialDataTexture, screenUV);
	float distance = color.x;
	int materialId = int(color.y);
	float mask = color.z;

	float aspectRatio = u_resolution.x / u_resolution.y;
	float zoom = max(-u_camMatrix[3].z, 0.001);
	vec2 uv = (2.0 * screenUV) - 1.0;
	uv.x *= aspectRatio;
	vec2 worldPos = (zoom * uv) - u_camMatrix[3].xy;
	float worldDist = distance * (2.0 * zoom * aspectRatio);

	// New material color
	vec4 c = vec4(1.0, 1.0, 1.0, 0.0);
	if (materialId >= 0 && materialId < 16)
	{
		c = evaluatePattern(materialId, u_materials[materialId], worldPos, screenUV, worldDist);
	}
	c = vec4(toLinear(c.rgb), c.a);

#ifdef MATERIAL_BLENDING
	// Reproject into previous frame's accumulated material texture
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
		vec4 currentColor = texture(t_currentColorTexture, prevTexCoord);
		currentColor = clamp(currentColor, 0.0, 1.0);

		vec4 diff = clamp((c - currentColor), -1.0, 1.0);
		vec4 blendedColor = currentColor + (min(u_deltaTime * u_materialBlendSpeed, 1.0) * diff);

		// Use the mask to force the centers of the dots to get the instantaneous color every frame
		c = mix(blendedColor, c, clamp(mask, 0.0, 1.0));
	}
#endif

	FragColor = c;
}

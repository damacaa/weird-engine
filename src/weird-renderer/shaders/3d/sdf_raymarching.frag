#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;
precision highp isampler2D;

// SDF Operations
float fOpUnionSoft(float a, float b, float r)
{
	float h = max(r - abs(a - b), 0.0);
	return min(a, b) - h * h * 0.25 / r;
}

vec2 fOpUnionSoft_blend(float a, float b, float r)
{
	float h = max(r - abs(a - b), 0.0);
	float blend = h / r;
	return vec2(min(a, b) - h * h * 0.25 / r, blend);
}

float fOpSubSoft(float a, float b, float r)
{
	return -fOpUnionSoft(b, -a, r);
}

float sdSegment(in vec2 p, in vec2 a, in vec2 b)
{
	vec2 pa = p - a, ba = b - a;
	float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0);
	return length(pa - ba * h);
}

float sdTriangle(in vec2 p, float w, float h)
{
	vec2 a = vec2(-w * 0.5, -h / 3.0);
	vec2 b = vec2(w * 0.5, -h / 3.0);
	vec2 c2 = vec2(0.0, 2.0 * h / 3.0);

	float d = min(min(sdSegment(p, a, b), sdSegment(p, b, c2)), sdSegment(p, c2, a));

	float cross0 = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
	float cross1 = (c2.x - b.x) * (p.y - b.y) - (c2.y - b.y) * (p.x - b.x);
	float cross2 = (a.x - c2.x) * (p.y - c2.y) - (a.y - c2.y) * (p.x - c2.x);
	bool inside =
		(cross0 >= 0.0 && cross1 >= 0.0 && cross2 >= 0.0) || (cross0 <= 0.0 && cross1 <= 0.0 && cross2 <= 0.0);

	return inside ? -d : d;
}

float sdBox(in vec2 p, in vec2 b)
{
	vec2 d = abs(p) - b;
	return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0);
}

float shape_sine(vec2 p, float time)
{
	return p.y - sin(p.x * 5.0 + time) * 0.2;
}

float shape_box2d(vec2 p, vec2 b)
{
	vec2 d = abs(p) - b;
	return min(max(d.x, d.y), 0.0) + length(max(d, 0.0));
}

float shape_line(vec2 p, vec2 a, vec2 b)
{
	vec2 dir = b - a;
	return abs(dot(normalize(vec2(dir.y, -dir.x)), a - p));
}

float shape_segment(vec2 p, vec2 a, vec2 b)
{
	float d = shape_line(p, a, b);
	float d0 = dot(p - b, b - a);
	float d1 = dot(p - a, b - a);
	return d1 < 0.0 ? length(a - p) : d0 > 0.0 ? length(b - p) : d;
}

float dot2(vec3 v)
{
	return dot(v, v);
}

float udTriangle(vec3 p, vec3 a, vec3 b, vec3 c)
{
	vec3 ba = b - a;
	vec3 pa = p - a;
	vec3 cb = c - b;
	vec3 pb = p - b;
	vec3 ac = a - c;
	vec3 pc = p - c;
	vec3 nor = cross(ba, ac);

	return sqrt((sign(dot(cross(ba, nor), pa)) + sign(dot(cross(cb, nor), pb)) + sign(dot(cross(ac, nor), pc)) < 2.0)
					? min(min(dot2(ba * clamp(dot(ba, pa) / dot2(ba), 0.0, 1.0) - pa),
							  dot2(cb * clamp(dot(cb, pb) / dot2(cb), 0.0, 1.0) - pb)),
						  dot2(ac * clamp(dot(ac, pc) / dot2(ac), 0.0, 1.0) - pc))
					: dot(nor, pa) * dot(nor, pa) / dot2(nor));
}

float sdCapsule(vec3 p, vec3 a, vec3 b, float r)
{
	vec3 pa = p - a, ba = b - a;
	float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0);
	return length(pa - ba * h) - r;
}

// #define PATH_TRACING
// #define FISH_EYE
// #define ANTIALIASING
// #define COMBINE_2D_AND_3D_SDFS

vec2 fOpUnionSoft2(float a, float b, float k)
{
	float h = max(k - abs(a - b), 0.0) / k;
	float m = h * h * h * 0.5;
	float s = m * k * (1.0 / 3.0);
	return (a < b) ? vec2(a - s, m) : vec2(b - s, 1.0 - m);
}

float fOpSmoochUnion(float d1, float d2, float k)
{
	float h = max(k - abs(d1 - d2), 0.0);
	return min(d1, d2) + h * h * 0.35 / k;
}

// Shapes
float fSphere(vec3 p, float r)
{
	return length(p) - r;
}

float vmax(vec3 v)
{
	return max(max(v.x, v.y), v.z);
}

float fBox(vec3 p, vec3 b)
{
	vec3 d = abs(p) - b;
	return length(max(d, vec3(0.0))) + vmax(min(d, vec3(0.0)));
}

float fPlane(vec3 p, vec3 n, float distanceFromOrigin)
{
	return dot(p, n) + distanceFromOrigin;
}

float fCylinder(vec3 p, float r, float height)
{
	float d = length(p.xz) - r;
	d = max(d, abs(p.y) - height);
	return d;
}

// Outputs colors in RGBA
layout(location = 0) out vec4 FragColor;

in vec2 v_texCoord;

uniform sampler2D t_previousColor;
uniform sampler2D t_depthTexture; // GBuffer depth (mesh geometry)
uniform highp sampler2D t_shapeBuffer;
// Deferred GBuffer
uniform sampler2D t_gbufferAlbedo;	  // RGB = mesh diffuse, A = specular
uniform sampler2D t_gbufferWorldPos;  // RGB = world-space position, A = 1 if valid
uniform sampler2D t_gbufferNormal;	  // RGB = world-space normal
uniform isampler2D t_gbufferMaterial; // R = material ID
uniform sampler2D t_gbufferBackDepth; // Back-face depth

uniform int u_loadedObjects;
uniform int u_shapeCount;
uniform int u_frameCounter;
uniform int u_rayBounces;
#ifdef TRANSPARENT_BACKGROUND
uniform float u_backgroundAlpha;
#endif

uniform mat4 u_camMatrix;
uniform mat4 u_viewProjection;
uniform float u_fov;
uniform vec2 u_resolution;
struct MaterialData
{
	vec4 color;
	float metallic;
	float roughness;
	int pattern;
	float patternScale;
	vec4 secondaryColor;
	float emission;
};
uniform MaterialData u_materials[16];

struct Light
{
	vec3 position;
	vec3 direction;
	vec4 color;
	int type;
};
#define MAX_LIGHTS 8
uniform int u_numLights;
uniform Light u_lights[MAX_LIGHTS];

uniform float u_time;
uniform float u_audioVolume;

const int MAX_STEPS = 256;
const float RAYMARCH_EPSILON = 0.001;
const float NORMAL_EPSILON = 0.0001;
uniform float u_near;
uniform float u_far;

const float DOT_BLEND_K = 0.2;

// Hash
float hash(vec2 p)
{
	return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

// Interpolation
float fade(float t)
{
	return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

// Gradient noise
float grad(vec2 p, vec2 ip)
{
	vec2 g = vec2(hash(ip), hash(ip + 1.0));
	g = normalize(g * 2.0 - 1.0);
	return dot(p - ip, g);
}

// Perlin Noise 2D
float perlin(vec2 p)
{
	vec2 ip = floor(p);
	vec2 fp = fract(p);

	float a = grad(p, ip);
	float b = grad(p, ip + vec2(1.0, 0.0));
	float c = grad(p, ip + vec2(0.0, 1.0));
	float d = grad(p, ip + vec2(1.0, 1.0));

	vec2 f = vec2(fade(fp.x), fade(fp.y));

	float ab = mix(a, b, f.x);
	float cd = mix(c, d, f.x);
	return mix(ab, cd, f.y);
}

// Hash 3D
vec3 hash3D(vec3 p)
{
	p = vec3(dot(p, vec3(127.1, 311.7, 74.7)), dot(p, vec3(269.5, 183.3, 246.1)), dot(p, vec3(113.5, 271.9, 124.6)));
	return normalize(fract(sin(p) * 43758.5453123) * 2.0 - 1.0);
}

// Gradient noise 3D
float grad3D(vec3 p, vec3 ip)
{
	return dot(p - ip, hash3D(ip));
}

// Perlin Noise 3D
float perlin3D(vec3 p)
{
	vec3 ip = floor(p);
	vec3 fp = fract(p);

	float a000 = grad3D(p, ip + vec3(0.0, 0.0, 0.0));
	float a100 = grad3D(p, ip + vec3(1.0, 0.0, 0.0));
	float a010 = grad3D(p, ip + vec3(0.0, 1.0, 0.0));
	float a110 = grad3D(p, ip + vec3(1.0, 1.0, 0.0));
	float a001 = grad3D(p, ip + vec3(0.0, 0.0, 1.0));
	float a101 = grad3D(p, ip + vec3(1.0, 0.0, 1.0));
	float a011 = grad3D(p, ip + vec3(0.0, 1.0, 1.0));
	float a111 = grad3D(p, ip + vec3(1.0, 1.0, 1.0));

	vec3 f = vec3(fade(fp.x), fade(fp.y), fade(fp.z));

	float mix00 = mix(a000, a100, f.x);
	float mix01 = mix(a010, a110, f.x);
	float mix10 = mix(a001, a101, f.x);
	float mix11 = mix(a011, a111, f.x);

	float mix0 = mix(mix00, mix01, f.y);
	float mix1 = mix(mix10, mix11, f.y);

	return mix(mix0, mix1, f.z);
}

// Shape variables. In 3D these are evaluated on the XZ plane,
// producing vertically extruded SDFs from the existing 2D math expressions.
#define var8 u_time
#define var9 p.x
#define var10 p.y
#define var11 p.z

#define var0 parameters0.x
#define var1 parameters0.y
#define var2 parameters0.z
#define var3 parameters0.w
#define var4 parameters1.x
#define var5 parameters1.y
#define var6 parameters1.z
#define var7 parameters1.w

// Slot 0: Injected dynamically by SDFShaderGenerationSystem.
// Contains deduplicated shape helpers and evaluate_sdf_<id>() functions.
#include "helper_functions"

void fetchShapeParams(int idx, out vec4 p0, out vec4 p1)
{
	p0 = texelFetch(t_shapeBuffer, ivec2(idx % 16384, idx / 16384), 0);
	p1 = texelFetch(t_shapeBuffer, ivec2((idx + 1) % 16384, (idx + 1) / 16384), 0);
}

void applyShapeAddition(float dist, int material, inout float currentMinDist, inout float currentBlend,
						inout int layerColor)
{
	if (dist <= currentMinDist)
	{
		currentBlend = 0.0;
		layerColor = material;
	}
	currentMinDist = min(currentMinDist, dist);
}

void applyShapeSubtraction(float dist, inout float currentMinDist)
{
	currentMinDist = max(currentMinDist, -dist);
}

void applyShapeIntersection(float dist, inout float currentMinDist)
{
	currentMinDist = max(currentMinDist, dist);
}

void applyShapeSmoothAddition(float dist, int material, float smoothFactor, inout float currentMinDist,
							  inout float currentBlend, inout int layerColor)
{
	vec2 res = fOpUnionSoft_blend(currentMinDist, dist, smoothFactor);
	if (res.y > 0.0)
	{
		currentBlend = max(currentBlend, res.y);
	}
	else if (dist < currentMinDist)
	{
		currentBlend = 0.0;
	}
	if (dist <= res.x)
	{
		layerColor = material;
	}
	currentMinDist = res.x;
}

void applyShapeSmoothSubtraction(float dist, float smoothFactor, inout float currentMinDist)
{
	currentMinDist = fOpSubSoft(currentMinDist, dist, smoothFactor);
}

void flushShapeLayer(float layerDist, float layerBlend, int layerColor, inout float minDist, inout float globalBlend,
					 inout int finalMaterialId)
{
	if (layerDist <= max(minDist, 0.0))
	{
		finalMaterialId = layerColor;
	}
	if (layerDist <= minDist)
	{
		globalBlend = layerBlend;
	}
	if (minDist > layerDist)
	{
		minDist = layerDist;
	}
}

// ==========================================
// STYLIZED DITHERING TRANSPARENCY
// ==========================================
const int bayer4x4[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);

float GetBayerThreshold(vec2 coord)
{
	int x = int(coord.x) % 4;
	int y = int(coord.y) % 4;
	float bayerValue = float(bayer4x4[y * 4 + x]) + 0.5;
	return bayerValue / 16.0;
}

// Generates a consistent 2D offset based on an object ID to prevent Dither Correlation
vec2 HashID(float id)
{
	return vec2(fract(sin(id * 12.9898) * 43758.5453) * 100.0, fract(sin(id * 78.233) * 43758.5453) * 100.0);
}

// The reusable Transparency Dither Function
float modifyDistanceBasedOnMaterial(float dist, int materialId, int objectId)
{
	float alpha = materialId < 16 ? u_materials[materialId].color.a : 1.0;

	if (alpha < 1.0)
	{
		vec2 offset = HashID(float(objectId)); // +1 to avoid zero ID correlation

#if defined(PATH_TRACING) || defined(ANTIALIASING)
		// Step through all 16 states of the 4x4 Bayer matrix using the frame counter.
		// Since we have Temporal Accumulation (TAA), this perfectly averages out the dither noise
		// into smooth glass-like transparency over 16 frames!
		offset += vec2(float(u_frameCounter % 4), float((u_frameCounter / 4) % 4));
#endif

		// Note: Change 1.0 to 2.0 or 4.0 here if you want chunkier retro dither pixels
		float bayer = GetBayerThreshold((gl_FragCoord.xy + offset) / 1.0);

		if (alpha <= bayer)
		{
			return u_far + 100.0; // Skip surface by pushing distance past the FAR plane
		}
	}
	return dist;
}
// ==========================================

// Projects a world-space point into GBuffer UV coordinates.
// Returns the UV in [0,1] range.  Sets `valid` to false if the point
// projects outside the screen or behind the camera.
vec2 worldToGBufferUV(vec3 worldPos, out bool valid)
{
	vec4 clipPos = u_viewProjection * vec4(worldPos, 1.0);

	// Behind the camera
	if (clipPos.w <= 0.0)
	{
		valid = false;
		return vec2(0.0);
	}

	vec3 ndc = clipPos.xyz / clipPos.w; // [-1, 1]

	// Out-of-screen check with a small margin to avoid edge artifacts
	const float MARGIN = 0.02;
	if (abs(ndc.x) > 1.0 - MARGIN || abs(ndc.y) > 1.0 - MARGIN || ndc.z > 1.0 || ndc.z < -1.0)
	{
		valid = false;
		return vec2(0.0);
	}

	valid = true;
	return ndc.xy * 0.5 + 0.5; // [0, 1] UV
}

// Forward declaration
float linearizeGBufferDepth(float d);

// Approximate signed distance to the rasterized mesh surface.
// Returns a large positive value if no mesh is visible at this projection.
float meshSDF(vec3 p)
{
	bool valid;
	vec2 uv = worldToGBufferUV(p, valid);

	if (!valid)
		return u_far; // No mesh data here — don't occlude

	float frontDepthRaw = texture(t_depthTexture, uv).r;
	if (frontDepthRaw > 1.0 - 0.0001)
		return u_far; // Sky pixel — no mesh

	float backDepthRaw = texture(t_gbufferBackDepth, uv).r;

	float frontDepthLinear = linearizeGBufferDepth(frontDepthRaw);
	float backDepthLinear = linearizeGBufferDepth(backDepthRaw);

	vec4 clipPos = u_viewProjection * vec4(p, 1.0);
	float sampleDepthRaw = clipPos.z / clipPos.w * 0.5 + 0.5;
	float sampleDepthLinear = linearizeGBufferDepth(sampleDepthRaw);

	// We are inside the mesh if our depth is between front and back faces
	bool insideSlab = (sampleDepthLinear > frontDepthLinear) && (sampleDepthLinear < backDepthLinear);

	// Shrink the mesh slightly to prevent self-shadowing acne
	const float SHADOW_BIAS = 0.05;

	if (insideSlab)
	{
		// Distance from sample to front face
		vec3 meshWorldPos = texture(t_gbufferWorldPos, uv).rgb;
		float distToFront = length(p - meshWorldPos);

		// Acne zone for front face
		if (distToFront < SHADOW_BIAS)
		{
			return SHADOW_BIAS - distToFront;
		}

		// Acne zone for back face (using Z depth difference as approximation)
		float zDistToBack = backDepthLinear - sampleDepthLinear;
		if (zDistToBack < SHADOW_BIAS)
		{
			return SHADOW_BIAS - zDistToBack;
		}

		// Deep inside the mesh: return 0.0 to immediately register a hit!
		// DO NOT return a negative value, otherwise the raymarcher will step backwards and rattle.
		return 0.0;
	}
	else
	{
		if (sampleDepthLinear <= frontDepthLinear)
		{
			// In front of the mesh. Return Euclidean distance + bias so it overshoots
			// slightly into the mesh, landing exactly at the 0.0 boundary.
			vec3 meshWorldPos = texture(t_gbufferWorldPos, uv).rgb;
			float distToFront = length(p - meshWorldPos);
			return min(distToFront + SHADOW_BIAS, 2.0);
		}
		else
		{
			// Behind the back face. Return safe distance + bias.
			float zDistToBack = sampleDepthLinear - backDepthLinear;
			return min(zDistToBack * 0.5 + SHADOW_BIAS, 2.0);
		}
	}
}

vec3 sceneSdf(vec3 p)
{
	float minDist = u_far;
	int finalMaterialId = 16;
	float globalBlend = 0.0;

	// Runtime-generated shape SDF code is injected at this include point.
	// SDFShaderGenerationSystem walks the ECS shape components when they are marked dirty,
	// sorts them by group, fetches each shape's math-expression tree from the SDF registry, and
	// turns that tree into GLSL by calling IMathExpression::print(). The generated block also emits
	// parameter loads from t_shapeBuffer, expands any array literals the expression needs, applies
	// the shape's boolean/smooth combination operator, and updates minDist/finalMaterialId for the
	// current group. Shader::setFragmentIncludeCode(1, replacement) then replaces this include with
	// the final GLSL string, so every shape becomes part of sceneSdf() without a static branch
	// per shape type in this source file.
	// Shapes
#include "shapes"

#ifdef COMBINE_2D_AND_3D_SDFS
	{
		float boxDist = fBox(p - vec3(0.0, 0.0, 100.5), vec3(1000.0, 1000.0, 100.0));
		minDist = -fOpUnionSoft(boxDist, -minDist, 0.5);
		// minDist = max(minDist, -boxDist);
	}

	return vec3(minDist, max(float(finalMaterialId), 0.0), globalBlend);
#endif

	// These are just spheres
	for (int i = 0; i < u_loadedObjects - (2 * u_shapeCount); i++)
	{
		vec4 positionSizeMaterial = texelFetch(t_shapeBuffer, ivec2(i, 0), 0);
		int materialId = int(positionSizeMaterial.w);
		float objectDist = fSphere(p - positionSizeMaterial.xyz, 0.5);

		// Apply the dither function!
		objectDist = modifyDistanceBasedOnMaterial(objectDist, materialId, i);

		finalMaterialId = objectDist <= minDist ? materialId : finalMaterialId;

		vec2 res = fOpUnionSoft_blend(minDist, objectDist, DOT_BLEND_K);
		if (res.y > 0.0)
		{
			globalBlend = max(globalBlend, res.y);
		}
		else if (objectDist < minDist)
		{
			globalBlend = 0.0;
		}
		minDist = res.x;
	}

#ifdef MESH_SHADOW_SDF
	{
		float mDist = meshSDF(p);
		if (mDist < minDist)
		{
			minDist = mDist;
			finalMaterialId = 15; // Use a designated "mesh shadow" material slot
		}
	}
#endif

	return vec3(minDist, max(float(finalMaterialId), 0.0), globalBlend);
}

// INJECTION POINT
#include "custom_patterns_injection"

#ifndef HAS_CUSTOM_PATTERNS
vec3 evaluateCustomPattern(int id, MaterialData mat, vec3 worldPos, vec3 normal)
{
	return mat.color.xyz;
}
#endif

vec3 getMaterial(vec3 p, int id, vec3 N, vec3 dpdx, vec3 dpdy)
{
	vec3 color = id < 16 ? u_materials[id].color.xyz : (0.83 * vec3(1.0));
	vec3 secondaryColor = id < 16 ? u_materials[id].secondaryColor.xyz : vec3(0.0);
	int pattern = id < 16 ? u_materials[id].pattern : 0;
	float patternScale = id < 16 ? u_materials[id].patternScale : 1.0;

	if (pattern == 4 && id >= 0 && id < 16) // Custom
	{
		return evaluateCustomPattern(id, u_materials[id], p, N);
	}

	if (pattern > 0)
	{
		float patternShape = 0.0;
		vec3 sp = p * patternScale;

		if (pattern == 1)
		{
			// Triplanar 2D coordinates: project onto the surface tangent plane using dominant normal axis.
			// This avoids 3D voxel boundary numerical artifacts and step-count concentric rings on planes.
			vec2 uv;
			vec2 d_uv_x;
			vec2 d_uv_y;

			vec3 absN = abs(N);
			if (absN.y >= absN.x && absN.y >= absN.z)
			{
				uv = sp.xz;
				d_uv_x = dpdx.xz * patternScale;
				d_uv_y = dpdy.xz * patternScale;
			}
			else if (absN.x >= absN.z)
			{
				uv = sp.yz;
				d_uv_x = dpdx.yz * patternScale;
				d_uv_y = dpdy.yz * patternScale;
			}
			else
			{
				uv = sp.xy;
				d_uv_x = dpdx.xy * patternScale;
				d_uv_y = dpdy.xy * patternScale;
			}

			vec2 w = max(abs(d_uv_x) + abs(d_uv_y), 0.001);
			vec2 i = 2.0 * (abs(fract((uv - 0.5 * w) * 0.5) - 0.5) - abs(fract((uv + 0.5 * w) * 0.5) - 0.5)) / w;

			// Window out periodic box-filter sidelobes to guarantee smooth monotonic fade without ringing
			i *= clamp(1.0 - smoothstep(0.6, 1.0, w), 0.0, 1.0);

			patternShape = 0.5 - 0.5 * i.x * i.y;
		}
		else if (pattern == 2) // Perlin Noise
		{
			patternShape = perlin3D(sp.xyz * 10.0);
		}
		else if (pattern == 3) // Waves
		{
			patternShape = (sin(10.0 * perlin3D(sp.xyz * 10.0)) + 1.0) * 0.5;
			patternShape = smoothstep(0.3, 0.7, patternShape);
		}

		return mix(color, secondaryColor, patternShape);
	}

	return color;
}

vec3 getMaterial(vec3 p, int id, vec3 dpdx, vec3 dpdy)
{
	return getMaterial(p, id, vec3(0.0, 1.0, 0.0), dpdx, dpdy);
}

vec3 getMaterial(vec3 p, int id)
{
	return getMaterial(p, id, vec3(0.0, 1.0, 0.0), dFdx(p), dFdy(p));
}

vec3 getColor(vec3 p)
{
	vec3 scene = sceneSdf(p);
	return getMaterial(p, int(scene.y));
}

struct RayHit
{
	float dist;
	bool hit;
};

RayHit rayMarch(vec3 ro, vec3 rd)
{
	float hit = 1.0;
	float traveled = u_near;
	bool hasHit = false;

	for (int i = 0; i < MAX_STEPS; i++)
	{
		vec3 p = ro + (traveled * rd);

		hit = sceneSdf(p).x;

		// Distance-adaptive precision: scale threshold with distance
		float precis = max(RAYMARCH_EPSILON, traveled * 0.0005);

		if (abs(hit) < precis)
		{
			hasHit = true;
			break;
		}

		if (traveled > u_far)
			break;

		traveled += hit;
	}

	// Also treat rays that reached near the surface before running out of steps as hits
	if (!hasHit && traveled <= u_far)
	{
		float fallbackPrecis = max(RAYMARCH_EPSILON, traveled * 0.002);
		if (abs(hit) < fallbackPrecis)
		{
			hasHit = true;
		}
	}

	return RayHit(traveled, hasHit && (traveled <= u_far));
}

vec3 getNormal(vec3 p)
{
	vec2 e = vec2(NORMAL_EPSILON, 0.0);
	vec3 n = vec3(sceneSdf(p).x) - vec3(sceneSdf(p - e.xyy).x, sceneSdf(p - e.yxy).x, sceneSdf(p - e.yyx).x);
	float nLen = length(n);
	return nLen > 1e-5 ? n / nLen : vec3(0.0, 1.0, 0.0);
}

// Random functions for path tracing
// Based on PCG integer hash
uint pcg(inout uint state)
{
	state = state * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float randomFloat(inout uint state)
{
	return float(pcg(state)) * (1.0 / 4294967296.0); // 2^-32
}

vec2 hash2(inout uint state)
{
	return vec2(randomFloat(state), randomFloat(state));
}

vec3 hash3(inout uint state)
{
	return vec3(randomFloat(state), randomFloat(state), randomFloat(state));
}

vec3 cosineSampleHemisphere(vec3 N, inout uint state)
{
	vec2 xi = hash2(state);
	float phi = 2.0 * 3.14159265359 * xi.x;
	float cosTheta = sqrt(xi.y);
	float sinTheta = sqrt(max(1.0 - xi.y, 0.0));

	vec3 H;
	H.x = cos(phi) * sinTheta;
	H.y = sin(phi) * sinTheta;
	H.z = cosTheta;

	vec3 up = abs(N.z) < 0.999 ? vec3(0, 0, 1) : vec3(1, 0, 0);
	vec3 tVec = cross(up, N);
	float tLen = length(tVec);
	vec3 tangent = tLen > 1e-4 ? tVec / tLen : vec3(1, 0, 0);
	vec3 bitangent = cross(N, tangent);

	return tangent * H.x + bitangent * H.y + N * H.z;
}

vec3 getSkyColor(vec3 dir)
{
	// Atmospheric fade from horizon to zenith based on the direction's Y coordinate
	float t = max(dir.y, 0.0);
	vec3 zenithColor = vec3(0.05, 0.25, 0.7);
	vec3 horizonColor = vec3(0.5, 0.6, 0.7);
	vec3 groundColor = vec3(0.1, 0.1, 0.12);

	vec3 sky = mix(horizonColor, zenithColor, pow(t, 0.85));
	if (dir.y < 0.0)
	{
		// Fake ground bounce color below horizon
		sky = mix(horizonColor, groundColor, pow(-dir.y, 0.85));
	}

	// Procedural pseudo-Sun using the first directional light
	if (u_numLights > 0 && u_lights[0].type == 0)
	{
		float sun = max(dot(dir, normalize(u_lights[0].direction)), 0.0);
		sky += vec3(1.0, 0.85, 0.6) * pow(sun, 4000.0) * 2.0; // Sun core (much smaller, tight exponent)
		sky += vec3(1.0, 0.6, 0.2) * pow(sun, 200.0) * 0.4;	  // Sun outer glow (restrained exponent)

		sky *= u_lights[0].color.w > 0.0 ? 1.0 : 0.0; // Modulate by sun color and intensity
	}

	return sky;
}

vec3 getFogColor(vec3 dir)
{
	// Atmosphere fog color matches the horizon sky color in that azimuthal direction
	vec2 horiz = dir.xz;
	float len = length(horiz);
	vec3 horizonDir = (len > 0.0001) ? vec3(horiz.x / len, 0.0, horiz.y / len) : vec3(0.0, 0.0, 1.0);
	return getSkyColor(horizonDir);
}

// === Unified BRDF parameters (shared by realtime & path tracer) =============
// Both render modes compile from the same integrator below, so every
// parameter that affects the look lives here exactly once. Tune these to
// change BOTH modes at the same time.

// Fresnel exponent: dielectrics get a tight retro rim, metals broaden out.
const float FRESNEL_POWER_DIELECTRIC = 50.0;
const float FRESNEL_POWER_METALLIC = 1.0;

// specMultiplier: intensity/scaling of the direct specular lobe.
// Retro just blows it out for that classic '90s CG highlight.
const vec3 SPEC_MULTIPLIER = vec3(5.0);

// Sky ambient weights. The path tracer converges to these stochastically;
// the realtime path applies them analytically, so ambient matches in both.
const float SKY_AMBIENT_DIFFUSE_WEIGHT = 0.5;
const float SKY_AMBIENT_FILL = 0.15;

// Realtime only: where SDF occlusion detects nearby geometry, that geometry
// bounces a bit of light back instead of going black. Approximates the
// multi-bounce interreflection the path tracer resolves naturally.
const float SKY_BOUNCE_APPROX = 0.3;

// Realtime only: ambient floor so indoor / black-sky scenes never crush to
// pure black. The path tracer resolves this via interreflection bounces.
const float LIGHT_BOUNCE_AMBIENT = 0.01; // scales Σ light color × intensity
const float AMBIENT_FLOOR = 0.05;		 // tiny constant neutral floor

// One mapping from material roughness to Blinn-Phong exponent, used by BOTH
// realtime and path-traced direct lighting so highlight sizes always match.
float specExponentFromRoughness(float roughness)
{
	return exp2(mix(11.0, 5.0, sqrt(clamp(roughness, 0.0, 1.0))));
}

// Unified Schlick fresnel
float computeFresnel(float f0, float cosTheta)
{
	float fresnelPower = mix(FRESNEL_POWER_DIELECTRIC, FRESNEL_POWER_METALLIC, f0);
	return f0 + (1.0 - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), fresnelPower);
}

// Stable screen-space ordered dither in [-1,1]^3, decorrelated by `salt`.
// Realtime mode uses this instead of RNG: it mimics the path tracer's
// converged soft look without needing temporal accumulation.
vec3 dither3(float salt)
{
	vec2 coord = gl_FragCoord.xy + HashID(salt);
	return vec3(GetBayerThreshold(coord), GetBayerThreshold(coord + vec2(37.0, 17.0)),
				GetBayerThreshold(coord + vec2(17.0, 37.0))) *
			   2.0 -
		   1.0;
}

// Light-direction jitter for soft shadows.
// Path tracing: stochastic sample per pixel/frame — temporal accumulation
// averages it into soft shadows.
// Realtime: zero — exact light directions; shadow softness comes from the
// SDF penumbra estimate in softShadow() instead.
vec3 shadowJitter(float scale, inout uint state)
{
#ifdef PATH_TRACING
	return (hash3(state) * 2.0 - 1.0) * scale;
#else
	return vec3(0.0);
#endif
}

// Smooth SDF soft shadows (realtime only): classic penumbra estimate. While
// marching toward the light, the ratio of closest-approach distance to
// travel distance gives a smooth shadow factor in [0,1]. k controls the
// penumbra angle (larger k = harder shadows).
float softShadow(vec3 ro, vec3 rd, float lightDist, float k)
{
	float res = 1.0;
	float t = 0.05; // start bias to avoid self-shadow acne
	for (int i = 0; i < MAX_STEPS; i++)
	{
		float h = sceneSdf(ro + rd * t).x;
		res = min(res, k * h / t);
		if (res < RAYMARCH_EPSILON || t > lightDist)
			break;
		t += max(h, 0.02); // full SDF step: fast in open space, dense near occluders
	}
	return clamp(res, 0.0, 1.0);
}

// Shared per-light direct lighting: same attenuation and same BRDF terms in
// both modes. Only the shadow technique differs: the path tracer jitters the
// light direction stochastically (accumulates into soft shadows), realtime
// uses exact directions with an analytic SDF penumbra.
vec3 evalDirectLighting(vec3 p, vec3 N, vec3 rd, vec3 albedo, float roughness, float fresnel, inout uint state)
{
	vec3 V = -rd;
	vec3 directLighting = vec3(0.0);

	for (int i = 0; i < u_numLights; i++)
	{
		Light light = u_lights[i];

		vec3 L;
		float lightDist;
		float attenuation = 1.0;
		// Angular softness of this light. The path tracer jitters L by this
		// amount; realtime feeds 1/softness as the penumbra hardness below,
		// so both modes produce matching penumbra sizes.
		float softness;

		if (light.type == 0)
		{
			// Directional
			L = light.direction;
			lightDist = u_far * 0.5;
			softness = 0.05;
		}
		else if (light.type == 1)
		{
			// Point
			vec3 lightVec = light.position - p;
			lightDist = length(lightVec);
			L = lightVec;

			float a = 3.0;
			float b = 0.7;
			attenuation = 10.0 / (a * lightDist * lightDist + b * lightDist + 1.0);

			softness = 0.25;
		}
		else
		{
			// Cone
			vec3 lightVec = light.position - p;
			lightDist = length(lightVec);
			L = lightVec;

			float a = 3.0;
			float b = 0.7;
			attenuation = 10.0 / (a * lightDist * lightDist + b * lightDist + 1.0);

			// Cone falloff (spot effect)
			vec3 surfaceToLight = normalize(light.position - p);
			float spotEffect = dot(surfaceToLight, normalize(light.direction));

			float innerCone = 0.95;
			float outerCone = 0.80;

			attenuation *= smoothstep(outerCone, innerCone, spotEffect);

			softness = 0.15;
		}

		// Stochastic jitter in the path tracer only (see shadowJitter)
		L = normalize(L + shadowJitter(softness, state));

		// Shadowing
#ifdef PATH_TRACING
		RayHit shadowHit = rayMarch(p + N * 0.01, L);
		bool hitObstacle = shadowHit.hit && (shadowHit.dist < lightDist);
		float shadow = hitObstacle ? 0.0 : 1.0;
#else
		float shadow = softShadow(p + N * 0.01, L, lightDist, 1.0 / softness);
#endif
		if (shadow > 0.0)
		{
			vec3 diffuse = albedo * max(dot(N, L), 0.0) * (1.0 - fresnel);

			vec3 hVec = L + V;
			float hLen = length(hVec);
			vec3 H = hLen > 1e-4 ? hVec / hLen : N;
			float specPow = pow(max(dot(N, H), 0.0), specExponentFromRoughness(roughness));
			vec3 specular = SPEC_MULTIPLIER * specPow * fresnel;

			directLighting += (diffuse + specular) * shadow * attenuation * light.color.xyz * light.color.w;
		}
	}

	return directLighting;
}

// Cheap SDF ambient occlusion (realtime only): samples the SDF a few times
// along the surface normal; nearby geometry blocks the sky ambient. Stands in
// for the contact darkening the path tracer resolves through light bounces.
float sdfAmbientOcclusion(vec3 p, vec3 N)
{
	float occlusion = 0.0;
	float weight = 1.0;
	for (int i = 1; i <= 4; i++)
	{
		float h = 0.02 + 0.12 * float(i);
		float d = sceneSdf(p + N * h).x;
		occlusion += (h - d) * weight;
		weight *= 0.9;
	}
	return clamp(1.0 - 1.2 * occlusion, 0.0, 1.0);
}

// ─────────────────────────────────────────────────────────────────────────────
// Unified shading integrator shared by SDF and mesh surfaces.
//
//   PATH_TRACING defined:   offline Monte-Carlo path tracer (stochastic
//                           sampling + temporal accumulation, multi-bounce GI).
//   PATH_TRACING undefined: realtime — the same integrator evaluated with a
//                           single deterministic ray per pixel. Monte-Carlo
//                           randomness is replaced by stable ordered dither,
//                           and multi-bounce GI is approximated with analytic
//                           sky ambient + cheap SDF occlusion.
//
// firstN  – surface normal at the primary hit point.
//   • SDF  surfaces: pass getNormal(p) before calling.
//   • Mesh surfaces: pass the GBuffer normal directly.
// All secondary-bounce normals are always derived from the SDF analytically.
// ─────────────────────────────────────────────────────────────────────────────
vec3 integrate(vec3 p, vec3 rd, vec3 initialColor, int materialId, vec3 firstN, inout uint state)
{
	int currentMatId = clamp(materialId, 0, 15);

	// Energy Conservation: Base color > 1.0 acts as light emission, plus explicit material emission
	vec3 finalColor = max(initialColor - vec3(1.0), vec3(0.0)) + (u_materials[currentMatId].emission * initialColor);
	vec3 currentAlbedo = min(initialColor, vec3(1.0)); // Albedo reflects 100% light max

	// The material palette drives the unified BRDF in both modes
	float roughness = u_materials[currentMatId].roughness;
	float f0 = u_materials[currentMatId].metallic;

#ifdef PATH_TRACING
	// ── Offline: stochastic Monte-Carlo path tracing ───────────────────────
	vec3 currentRd = rd;
	vec3 throughput = vec3(1.0);

	for (int bounce = 0; bounce <= u_rayBounces; bounce++)
	{
		float currentF0 = f0;
		// Stylization hack: roughness grows with each bounce to prevent infinite
		// mirror-like reflections (aesthetic choice, not physical correctness).
		float currentRoughness =
			u_rayBounces == 1 ? max(roughness, 0.2) : min(roughness + (float(bounce) * 0.1 / float(u_rayBounces)), 1.0);

		// On the first bounce use the injected normal (supports both SDF and mesh
		// primary hits). Subsequent bounces always use the SDF analytical gradient.
		vec3 N = (bounce == 0) ? firstN : getNormal(p);

		float fresnel = computeFresnel(currentF0, dot(-currentRd, N));

		if (bounce == u_rayBounces && bounce > 0)
		{
			fresnel = 0.0;
		}

		// Choose ray type probability based on Fresnel
		float randVal = randomFloat(state);
		bool isSpecular = randVal < fresnel;

		// 1. Direct lighting from all active lights (stochastic soft shadows)
		finalColor += throughput * evalDirectLighting(p, N, currentRd, currentAlbedo, currentRoughness, fresnel, state);

		if (bounce == u_rayBounces)
		{
			// If this final hit is in a shadow, it will still evaluate to black.
			// Add a little bit of sky ambient so deep shadows always have some color.
			if (bounce > 0)
			{
				finalColor += throughput * currentAlbedo * getSkyColor(N) * SKY_AMBIENT_FILL;
			}
			break;
		}

		// 2. Indirect bounce (Calculated once per bounce path)
		vec3 diffuseDir = cosineSampleHemisphere(N, state);

		vec3 reflectDir = reflect(currentRd, N);
		vec3 jVec = hash3(state) * 2.0 - 1.0;
		float jLen = length(jVec);
		vec3 jitter = jLen > 1e-4 ? jVec / jLen : vec3(0.0);
		vec3 sVec = reflectDir + jitter * currentRoughness;
		float sLen = length(sVec);
		vec3 specularDir = sLen > 1e-4 ? sVec / sLen : reflectDir;
		if (dot(specularDir, N) < 0.0)
			specularDir = reflectDir; // prevent pointing inside

		vec3 bounceDir = isSpecular ? specularDir : diffuseDir;
		currentRd = bounceDir;

		RayHit bounceHit = rayMarch(p + N * 0.01, bounceDir);
		float d = bounceHit.dist;

		// modulate throughput based on branch
		if (isSpecular)
			throughput *= mix(vec3(1.0), currentAlbedo, currentF0); // metallic tint
		else
			throughput *= currentAlbedo;

		bool bounceHitObstacle = bounceHit.hit && (d < u_far);

		// Distance fog along the bounce ray
		float bounceFogStart = u_far * 0.50;
		float bounceFogEnd = u_far * 0.95;
		float bounceFog = smoothstep(bounceFogStart, bounceFogEnd, d);
		vec3 bounceFogColor = getFogColor(bounceDir);
		float bounceFactor = isSpecular ? 1.0 : 0.5;

		if (!bounceHitObstacle)
		{
			// Hit sky (ambient bounding) or ran out of steps grazing a surface
			// Path Tracing natively evaluates the bounceDir hemisphere into the procedural sky dome!

			// Keep sky at full brightness for reflections, but dim it for diffuse ambient lighting
			float skyIntensity = isSpecular ? 1.0 : SKY_AMBIENT_DIFFUSE_WEIGHT;
			vec3 skyCol = (bounceDir.y < 0.0) ? bounceFogColor : getSkyColor(bounceDir);
			finalColor += throughput * skyCol * skyIntensity;
			break;
		}
		else
		{
			// Apply atmospheric distance fog to the reflection
			finalColor += throughput * bounceFogColor * bounceFog * bounceFactor;
			throughput *= (1.0 - bounceFog);

			if (bounceFog >= 1.0)
			{
				break;
			}

			p = p + N * 0.01 + d * bounceDir;
			// Jitter the material sampling point on bounces too, so
			// smooth-union color blending works for indirect lighting.
			vec3 preBounceScene = sceneSdf(p);
			float bounceBlend = preBounceScene.z;
			float bounceJitterMask = smoothstep(0.0, 0.5, bounceBlend);

			vec3 bounceMaterialPos = p + (hash3(state) - 0.5) * 0.04 * max(d, 1.0) * bounceJitterMask;
			vec3 bounceScene = sceneSdf(bounceMaterialPos);
			int bounceMatId = clamp(int(bounceScene.y), 0, 15);
			vec3 bounceMaterial = getMaterial(bounceMaterialPos, bounceMatId);

			// Update material properties for the next bounce
			roughness = u_materials[bounceMatId].roughness;
			f0 = u_materials[bounceMatId].metallic;

			vec3 emission = max(bounceMaterial - vec3(1.0), vec3(0.0)) + (u_materials[bounceMatId].emission * bounceMaterial);
			currentAlbedo = min(bounceMaterial, vec3(1.0));

			finalColor += throughput * emission; // Emit light from the glowing object!
		}
	}

	return finalColor;
#else
	// ── Realtime: deterministic single-ray evaluation of the same integrator ─
	vec3 N = firstN;
	float fresnel = computeFresnel(f0, dot(-rd, N));

	// 1. Direct lighting (dithered soft shadows)
	finalColor += evalDirectLighting(p, N, rd, currentAlbedo, roughness, fresnel, state);

	// 2. Sky reflection, dither-blurred by roughness. Matches the path tracer's
	//    expected specular-branch value: fresnel * metallicTint * sky(mirrorDir).
	vec3 R = reflect(rd, N);
	vec3 specularDir = normalize(R + dither3(100.0) * roughness);
	if (dot(specularDir, N) < 0.0)
		specularDir = R; // prevent pointing inside
	vec3 reflectionColor = (specularDir.y < 0.0) ? getFogColor(specularDir) : getSkyColor(specularDir);
	finalColor += fresnel * mix(vec3(1.0), currentAlbedo, f0) * reflectionColor;

	// 3. Ambient. The path tracer lights shadowed areas via multi-bounce
	//    interreflection; realtime approximates that with these terms:
	//      - sky dome ambient (occluded by cheap SDF AO)
	//      - fake bounce: occluded sky fraction becomes interreflection
	//      - a small unoccluded sky fill
	//      - an interreflection floor driven by the scene lights themselves
	//        (light-colored, works even when the sky is fully black)
	//      - a tiny constant neutral floor so nothing reaches pure black
	float ao = sdfAmbientOcclusion(p, N);
	vec3 skyAmbient = getSkyColor(N);
	vec3 ambient = skyAmbient * ao * SKY_AMBIENT_DIFFUSE_WEIGHT * (1.0 - fresnel);
	ambient += skyAmbient * (1.0 - ao) * SKY_BOUNCE_APPROX; // fake interreflection
	ambient += skyAmbient * SKY_AMBIENT_FILL;				// unoccluded fill

	vec3 lightBounce = vec3(0.0);
	for (int i = 0; i < u_numLights; i++)
	{
		lightBounce += u_lights[i].color.xyz * u_lights[i].color.w;
	}
	ambient += lightBounce * LIGHT_BOUNCE_AMBIENT + vec3(AMBIENT_FLOOR);

	finalColor += currentAlbedo * ambient;

	return finalColor;
#endif
}

// Returns the linearised (eye-space) depth from a [0,1] depth-buffer value.
float linearizeGBufferDepth(float d)
{
	float z_n = d * 2.0 - 1.0;
	return (2.0 * u_near * u_far) / (u_far + u_near - z_n * (u_far - u_near));
}

vec4 render(in vec2 uv, ivec2 pixelCoord, inout uint state, out bool outHitSurface)
{
	// Ray origin
	vec3 ro = -u_camMatrix[3].xyz;
	// Apply camera rotation
	ro = vec3(dot(u_camMatrix[0].xyz, ro), dot(u_camMatrix[1].xyz, ro), dot(u_camMatrix[2].xyz, ro));

	// Ray direction
	vec3 rd = (vec4(normalize(vec3(uv, -u_fov)), 0.0) * u_camMatrix).xyz;

	// Fish eye
#ifdef FISH_EYE
	float z = pow(1.0 - (uv.x * uv.x) - (uv.y * uv.y), 0.5);
	rd = vec3(uv, -z);
	rd = (vec4(rd, 0) * u_camMatrix).xyz;
#endif

	// Use integer texelFetch for primary GBuffer lookups so subpixel AA jitter
	// never bilinearly blends mesh silhouettes with empty sky pixels.
	float meshDepthSample = texelFetch(t_depthTexture, pixelCoord, 0).r; // [0,1], 1.0 = no mesh
	float meshDepthLinear = linearizeGBufferDepth(meshDepthSample);		 // eye-space metres

	// Ray march SDF
	RayHit sdfHit = rayMarch(ro, rd);
	float object = sdfHit.dist;

	// --- THE FIX ---
	// Convert Euclidean ray distance to Planar View-Z distance!
	vec3 rdCam = normalize(vec3(uv, -u_fov));
	float absCosAngle = max(abs(rdCam.z), 0.0001);
	float planarDepth = object * absCosAngle;

	// Use planar depth to properly compare against the G-Buffer
	float minDepth = planarDepth;

	// Compute the SDF hit depth in the same NDC [0,1] space so gl_FragDepth is consistent
	float z_e = max(planarDepth, u_near);
	float z_n = (u_far + u_near - (2.0 * u_near * u_far) / z_e) / (u_far - u_near);
	float sdfDepthNDC = (z_n + 1.0) * 0.5;

	// Determine whether a valid mesh or SDF hit occurred
	bool meshValid = (meshDepthSample < 1.0 - 0.0001);
	bool sdfValid = sdfHit.hit && (object < u_far);
	bool meshInFront = meshValid && (!sdfValid || meshDepthLinear < minDepth);

	// Atmospheric distance fog: keep foreground and midground clear, fade smoothly into horizon in the distance
	float fogStart = u_far * 0.50;
	float fogEnd = u_far * 0.95;

	// Distant atmospheric horizon fog color
	vec3 fogColor = getFogColor(rd);

	// Output color for sky / infinite distance:
	// If looking below horizon into empty distance, fade into horizon fog rather than fake dark ground bounce
	vec3 fallbackSky = (rd.y < 0.0) ? fogColor : getSkyColor(rd);
	vec3 col = fallbackSky;
	vec3 hitAlbedo = vec3(1.0);
	bool hitSurface = false;
	float finalDepth = 1.0;

	if (meshInFront)
	{
		// --- Mesh surface is in front: apply SDF-aware deferred lighting ---
		vec3 meshAlbedo = texelFetch(t_gbufferAlbedo, pixelCoord, 0).rgb;
		vec3 meshWorldPos = texelFetch(t_gbufferWorldPos, pixelCoord, 0).rgb;
		vec3 rawNorm = texelFetch(t_gbufferNormal, pixelCoord, 0).rgb;
		vec3 meshNormal = length(rawNorm) > 0.001 ? normalize(rawNorm) : vec3(0.0, 1.0, 0.0);

		int materialId = texelFetch(t_gbufferMaterial, pixelCoord, 0).r;
		meshAlbedo *= getMaterial(meshWorldPos, materialId, meshNormal, dFdx(meshWorldPos),
								  dFdy(meshWorldPos)); // Apply material palette color to mesh albedo

		col = integrate(meshWorldPos, rd, meshAlbedo, materialId, meshNormal, state);
		hitAlbedo = meshAlbedo;
		hitSurface = true;

		// Fog at mesh depth (Euclidean distance along ray)
		float meshEuclideanDist = meshDepthLinear / absCosAngle;
		float fog = smoothstep(fogStart, fogEnd, meshEuclideanDist);
		col = mix(col, fogColor, fog);

		finalDepth = meshDepthSample;
	}
	else if (sdfValid)
	{
		// --- SDF hit is in front ---
		vec3 p = ro + object * rd;

#if defined(PATH_TRACING) || defined(ANTIALIASING)
		// Jitter the material sampling point with high-frequency 3D noise.
		// Temporal accumulation will blend material colors at smooth-union
		// boundaries into smooth gradients.
		// Scale jitter by distance so blending stays visible at any range
		vec3 preScene = sceneSdf(p);
		float blendFactor = preScene.z;
		float jitterMask = smoothstep(0.0, 0.5, blendFactor);

		vec3 materialSamplePos = p + (hash3(state) - 0.5) * 0.01 * max(object, 5.0) * jitterMask;
#else
		vec3 materialSamplePos = p;
#endif

		vec3 sceneResult = sceneSdf(materialSamplePos);
		int materialId = int(sceneResult.y);
		vec3 N = getNormal(p);

		vec3 d_rd_x = dFdx(rd);
		vec3 d_rd_y = dFdy(rd);
		float NdotRD = dot(N, rd);
		float denom = -max(abs(NdotRD), 0.05);
		vec3 dpdx = object * (d_rd_x - rd * (dot(N, d_rd_x) / denom));
		vec3 dpdy = object * (d_rd_y - rd * (dot(N, d_rd_y) / denom));

		vec3 baseColor = getMaterial(materialSamplePos, materialId, N, dpdx, dpdy);

		col = integrate(p, rd, baseColor, materialId, N, state);
		hitAlbedo = baseColor;
		hitSurface = true;

		// Fog at SDF depth (Euclidean distance along ray)
		float fog = smoothstep(fogStart, fogEnd, object);
		col = mix(col, fogColor, fog);

		finalDepth = sdfDepthNDC;
	}
	else
	{
		// Sky
		finalDepth = 1.0;
	}

	if (isnan(col.r) || isnan(col.g) || isnan(col.b) || isinf(col.r) || isinf(col.g) || isinf(col.b))
	{
		col = hitSurface ? hitAlbedo * 0.15 : fallbackSky;
	}

	outHitSurface = hitSurface;
	return vec4(col, finalDepth);
}

void main()
{
	vec2 uv = (2.0 * v_texCoord) - 1.0;
	float aspectRatio = u_resolution.x / u_resolution.y; // TODO: uniform

	// Integer PCG state seeded from pixel coordinate, frame counter, and time so
	// subpixel AA jitter and path samples remain uncorrelated even when u_time is frozen.
	ivec2 pixelCoord = ivec2(gl_FragCoord.xy);
	uvec2 pixelCoordU = uvec2(pixelCoord);
	uint timeBits = floatBitsToUint(u_time);
	uint h = (pixelCoordU.x * 374761393u) ^ (pixelCoordU.y * 668265263u) ^ (uint(u_frameCounter) * 3266489917u) ^
			 (timeBits * 1274126177u);
	h = (h ^ (h >> 13u)) * 1274126177u;
	h = h ^ (h >> 16u);
	uint state = h * 747796405u + 2891336453u;

#ifdef PATH_TRACING
#ifdef ANTIALIASING
	vec2 jitter = hash2(state) - 0.5;
	uv += jitter * 2.0 / u_resolution;
#endif
#endif

	uv.x *= aspectRatio;
	bool hitSurface = false;
	vec4 data = render(uv, pixelCoord, state, hitSurface);
	vec3 col = data.xyz;
	gl_FragDepth = data.w;

	// Firefly suppression: clamp per-sample luminance before accumulation.
	// Fireflies are caused by rare specular paths hitting a bright light,
	// producing extreme values that take hundreds of frames to average out.
	// Clamping the max component kills them at the source with minimal bias.
	float maxComp = max(col.r, max(col.g, col.b));
	if (maxComp > 3.0)
	{
		col *= 3.0 / maxComp;
	}

#ifdef TRANSPARENT_BACKGROUND
	float outAlpha = hitSurface ? 1.0 : clamp(u_backgroundAlpha, 0.0, 1.0);
#else
	float outAlpha = 1.0;
#endif
#ifdef PATH_TRACING
	if (u_frameCounter > 0)
	{
		vec4 prevColor = texelFetch(t_previousColor, pixelCoord, 0);
		float weight = 1.0 / float(u_frameCounter + 1);
#ifdef TRANSPARENT_BACKGROUND
		float accumAlpha = mix(prevColor.a, outAlpha, weight);
		vec3 accumPremul = mix(prevColor.rgb * prevColor.a, col * outAlpha, weight);
		outAlpha = accumAlpha;
		col = (accumAlpha > 1e-5) ? (accumPremul / accumAlpha) : vec3(0.0);
#else
		col = mix(prevColor.xyz, col, weight);
#endif
	}
#endif

	FragColor = vec4(col, outAlpha); // output linear radiance for accumulation
}

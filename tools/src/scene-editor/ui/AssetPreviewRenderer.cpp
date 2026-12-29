#include "scene-editor/ui/AssetPreviewRenderer.h"

#include "ToolsSession.h"
#include "weird-engine.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/shapes/NodeGraph.h"
#include "weird-engine/shapes/NodeGraphCompiler.h"
#include "weird-engine/shapes/NodeGraphSerializer.h"
#include "weird-engine/systems/Shape2DPacking.h"
#include "weird-renderer/core/WeirdFBDevEGL.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <glad/glad.h>
#include <imgui.h>
#include <json/json.h>
#include <limits>
#include <SDL3/SDL.h>
#include <unordered_map>

namespace WeirdEngine::Tools::SceneEd
{
	namespace
	{
		float smoothMin(float a, float b, float k)
		{
			if (k <= 1e-5f)
			{
				return (std::min)(a, b);
			}
			const float h = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
			return b + (a - b) * h - k * h * (1.0f - h);
		}

		float smoothMax(float a, float b, float k)
		{
			return -smoothMin(-a, -b, k);
		}

		float smoothBlendFactor(float a, float b, float k)
		{
			if (k <= 1e-5f)
			{
				return (b < a) ? 1.0f : 0.0f;
			}
			return std::clamp(0.5f + 0.5f * (a - b) / k, 0.0f, 1.0f);
		}

		void probeSdfBounds(const IMathExpression& expr, float evalParams[12], glm::vec2& outMin, glm::vec2& outMax,
							bool& outValid)
		{
			float minX = std::numeric_limits<float>::max();
			float minY = std::numeric_limits<float>::max();
			float maxX = -std::numeric_limits<float>::max();
			float maxY = -std::numeric_limits<float>::max();
			bool hit = false;

			auto evalAt = [&](float px, float py) -> float
			{
				evalParams[SystemParams::POINT_X] = px;
				evalParams[SystemParams::POINT_Y] = py;
				return expr.getValue(evalParams);
			};

			const float d0 = evalAt(0.0f, 0.0f);
			if (std::isfinite(d0) && d0 < 0.0f)
			{
				const float r0 = -d0;
				minX = (std::min)(minX, -r0);
				minY = (std::min)(minY, -r0);
				maxX = (std::max)(maxX, r0);
				maxY = (std::max)(maxY, r0);
				hit = true;
			}

			constexpr float kRadii[] = {0.25f, 0.5f,  1.0f,	 2.0f,	 4.0f,	 8.0f,
										16.0f, 32.0f, 64.0f, 128.0f, 256.0f, 512.0f};
			constexpr int kAngleSteps = 16;
			constexpr float kTwoPi = 6.28318530718f;
			for (float r : kRadii)
			{
				for (int a = 0; a < kAngleSteps; ++a)
				{
					const float theta = kTwoPi * (static_cast<float>(a) / static_cast<float>(kAngleSteps));
					const float px = std::cos(theta) * r;
					const float py = std::sin(theta) * r;
					const float d = evalAt(px, py);
					if (std::isfinite(d) && d <= 0.0f)
					{
						minX = (std::min)(minX, px);
						minY = (std::min)(minY, py);
						maxX = (std::max)(maxX, px);
						maxY = (std::max)(maxY, py);
						hit = true;
					}
				}
			}

			if (hit && maxX > minX - 1e-3f && maxY > minY - 1e-3f)
			{
				const float pad = (std::max)(0.25f, 0.12f * (std::max)(maxX - minX, maxY - minY));
				outMin = glm::vec2(minX - pad, minY - pad);
				outMax = glm::vec2(maxX + pad, maxY + pad);
				outValid = true;
			}
			else
			{
				outValid = false;
			}
		}

		bool resolveExprBounds(const Expr& expr, float evalParams[12], glm::vec2& outMin, glm::vec2& outMax)
		{
			if (expr.bounds && !expr.bounds->isUnbounded)
			{
				expr.bounds->evaluate(evalParams, outMin, outMax);
				if (std::isfinite(outMin.x) && std::isfinite(outMin.y) && std::isfinite(outMax.x) &&
					std::isfinite(outMax.y) && outMax.x > outMin.x && outMax.y > outMin.y &&
					(outMax.x - outMin.x) < 1e5f && (outMax.y - outMin.y) < 1e5f)
				{
					return true;
				}
			}
			if (expr.node)
			{
				bool valid = false;
				probeSdfBounds(*expr.node, evalParams, outMin, outMax, valid);
				return valid;
			}
			return false;
		}
	} // namespace

	AssetPreviewRenderer::~AssetPreviewRenderer()
	{
		release();
	}

	void AssetPreviewRenderer::release()
	{
		if (m_textureId != 0 && glDeleteTextures != nullptr &&
			(SDL_GL_GetCurrentContext() != nullptr || WeirdRenderer::IsFBDevEGLActive()))
		{
			GLuint tex = static_cast<GLuint>(m_textureId);
			glDeleteTextures(1, &tex);
		}
		m_textureId = 0;
		m_hasPreview = false;
		m_compiledShapeExpr = Expr{};
	}

	uint64_t AssetPreviewRenderer::computeMaterialsHash(EditorContext& ctx)
	{
		if (ctx.services == nullptr)
		{
			return 0;
		}
		uint64_t hash = 14695981039346656037ULL;
		auto mixBytes = [&](const void* data, size_t len)
		{
			const auto* bytes = static_cast<const uint8_t*>(data);
			for (size_t i = 0; i < len; ++i)
			{
				hash ^= static_cast<uint64_t>(bytes[i]);
				hash *= 1099511628211ULL;
			}
		};
		for (uint16_t i = 0; i < 16; ++i)
		{
			const auto& mat = ctx.services->materials2D().get(i);
			mixBytes(&mat.color[0], sizeof(float) * 4);
		}
		return hash;
	}

	void AssetPreviewRenderer::uploadTexture(const std::vector<uint8_t>& rgba)
	{
		if (glGenTextures == nullptr)
		{
			return;
		}
		GLuint tex = static_cast<GLuint>(m_textureId);
		glActiveTexture(GL_TEXTURE0);
		if (tex == 0)
		{
			glGenTextures(1, &tex);
			glBindTexture(GL_TEXTURE_2D, tex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kPreviewRes, kPreviewRes, 0, GL_RGBA, GL_UNSIGNED_BYTE,
						 rgba.data());
			m_textureId = static_cast<uint32_t>(tex);
		}
		else
		{
			glBindTexture(GL_TEXTURE_2D, tex);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kPreviewRes, kPreviewRes, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
		}
		glBindTexture(GL_TEXTURE_2D, 0);
	}

	void AssetPreviewRenderer::ensurePreview(const std::filesystem::path& assetPath, AssetInfo::Type type,
											 EditorContext& ctx)
	{
		const std::string normPath = ToolsSession::normalizePath(assetPath.string());
		std::error_code ec;
		const auto writeTime = std::filesystem::last_write_time(assetPath, ec);
		const uint64_t paletteHash = (type == AssetInfo::Type::Cluster) ? computeMaterialsHash(ctx) : 0;

		if (m_hasPreview && m_cachedNormPath == normPath && m_cachedType == type && !ec &&
			m_cachedWriteTime == writeTime && m_cachedPaletteHash == paletteHash)
		{
			return;
		}

		m_cachedNormPath = normPath;
		m_cachedType = type;
		m_cachedWriteTime = ec ? std::filesystem::file_time_type{} : writeTime;
		m_cachedPaletteHash = paletteHash;
		m_errorMessage.clear();
		m_hasBounds = false;
		m_boundsSize = glm::vec2(0.0f);
		m_nodeCount = 0;
		m_compiledShapeExpr = Expr{};
		m_defaultParams.fill(0.0f);
		for (auto& name : m_paramNames)
		{
			name.clear();
		}
		m_dotCount = 0;
		m_fixedDotCount = 0;
		m_shapeCount = 0;
		m_springCount = 0;
		m_constraintCount = 0;
		m_overlayLinks.clear();
		m_overlayDots.clear();

		bool ok = false;
		if (type == AssetInfo::Type::CustomShape)
		{
			ok = buildCustomShapePreview(assetPath, ctx);
		}
		else if (type == AssetInfo::Type::Cluster)
		{
			ok = buildClusterPreview(assetPath, ctx);
		}

		m_hasPreview = ok;
	}

	bool AssetPreviewRenderer::buildCustomShapePreview(const std::filesystem::path& assetPath, EditorContext&)
	{
		std::ifstream inFile(assetPath);
		if (!inFile.is_open())
		{
			m_errorMessage = "Could not open shape file.";
			return false;
		}
		nlohmann::json j;
		try
		{
			inFile >> j;
		}
		catch (const std::exception& ex)
		{
			m_errorMessage = std::string("Invalid shape JSON: ") + ex.what();
			return false;
		}

		NodeGraph graph;
		if (!NodeGraphSerializer::deserialize(graph, j))
		{
			m_errorMessage = "Failed to deserialize shape node graph.";
			return false;
		}

		m_nodeCount = graph.getNodes().size();
		m_defaultParams = graph.getParameters();
		for (int i = 0; i < 8; ++i)
		{
			m_paramNames[i] = graph.getParameterName(i);
		}

		const Expr expr = NodeGraphCompiler::evaluate(graph);
		if (!expr.node)
		{
			m_errorMessage = "Shape graph produced no SDF expression.";
			return false;
		}
		m_compiledShapeExpr = expr;

		float evalParams[12]{};
		std::copy_n(m_defaultParams.data(), 8, evalParams);
		evalParams[SystemParams::TIME] = 0.0f;
		evalParams[SystemParams::AUDIO_VOLUME] = 0.0f;

		glm::vec2 bMin(0.0f);
		glm::vec2 bMax(0.0f);
		if (resolveExprBounds(expr, evalParams, bMin, bMax))
		{
			m_hasBounds = true;
			m_boundsSize = bMax - bMin;
			m_viewCenter = glm::vec2(0.0f, 0.0f);
			const float maxAbsX = (std::max)(std::abs(bMin.x), std::abs(bMax.x));
			const float maxAbsY = (std::max)(std::abs(bMin.y), std::abs(bMax.y));
			m_viewHalfExtent = (std::max)(0.25f, (std::max)(maxAbsX, maxAbsY) * 1.25f);
		}
		else
		{
			m_hasBounds = false;
			m_viewCenter = glm::vec2(0.0f);
			m_viewHalfExtent = 10.0f;
		}

		std::vector<uint8_t> rgba(static_cast<size_t>(kPreviewRes) * static_cast<size_t>(kPreviewRes) * 4u, 255u);
		const float worldPerPx = (2.0f * m_viewHalfExtent) / static_cast<float>(kPreviewRes);
		const float aaWidth = (std::max)(worldPerPx * 1.1f, 1e-4f);

		const glm::vec3 bgCol(24.0f / 255.0f, 27.0f / 255.0f, 33.0f / 255.0f);
		const glm::vec3 axisCol(46.0f / 255.0f, 52.0f / 255.0f, 62.0f / 255.0f);
		const glm::vec3 fillCol(95.0f / 255.0f, 225.0f / 255.0f, 145.0f / 255.0f);
		const glm::vec3 edgeCol(190.0f / 255.0f, 255.0f / 255.0f, 215.0f / 255.0f);

		for (int iy = 0; iy < kPreviewRes; ++iy)
		{
			const float wy = m_viewCenter.y + m_viewHalfExtent - (static_cast<float>(iy) + 0.5f) * worldPerPx;
			const bool onXAxis = (std::abs(wy) < worldPerPx * 0.6f);
			for (int ix = 0; ix < kPreviewRes; ++ix)
			{
				const float wx = m_viewCenter.x - m_viewHalfExtent + (static_cast<float>(ix) + 0.5f) * worldPerPx;
				const bool onYAxis = (std::abs(wx) < worldPerPx * 0.6f);

				glm::vec3 col = (onXAxis || onYAxis) ? axisCol : bgCol;

				evalParams[SystemParams::POINT_X] = wx;
				evalParams[SystemParams::POINT_Y] = wy;
				const float d = expr.node->getValue(evalParams);
				if (std::isfinite(d))
				{
					const float cov = std::clamp(0.5f - d / aaWidth, 0.0f, 1.0f);
					if (cov > 0.0f)
					{
						const float edgeFactor =
							std::clamp(1.0f - std::abs(d) / (worldPerPx * 1.6f), 0.0f, 1.0f) * 0.45f;
						const glm::vec3 shapeCol = glm::mix(fillCol, edgeCol, edgeFactor);
						col = glm::mix(col, shapeCol, cov);
					}
				}

				const size_t idx =
					(static_cast<size_t>(iy) * static_cast<size_t>(kPreviewRes) + static_cast<size_t>(ix)) * 4u;
				rgba[idx + 0] = static_cast<uint8_t>(std::clamp(col.r, 0.0f, 1.0f) * 255.0f);
				rgba[idx + 1] = static_cast<uint8_t>(std::clamp(col.g, 0.0f, 1.0f) * 255.0f);
				rgba[idx + 2] = static_cast<uint8_t>(std::clamp(col.b, 0.0f, 1.0f) * 255.0f);
				rgba[idx + 3] = 255u;
			}
		}

		uploadTexture(rgba);
		return true;
	}

	bool AssetPreviewRenderer::buildClusterPreview(const std::filesystem::path& assetPath, EditorContext& ctx)
	{
		std::ifstream inFile(assetPath);
		if (!inFile.is_open())
		{
			m_errorMessage = "Could not open cluster file.";
			return false;
		}
		nlohmann::json j;
		try
		{
			inFile >> j;
		}
		catch (const std::exception& ex)
		{
			m_errorMessage = std::string("Invalid cluster JSON: ") + ex.what();
			return false;
		}

		struct ParsedDot
		{
			glm::vec2 pos{0.0f};
			bool hasRenderer = false;
			uint16_t materialId = 0;
			bool isFixed = false;
		};

		struct ParsedShape
		{
			std::shared_ptr<IMathExpression> expr;
			std::shared_ptr<Bounds2DExpr> bounds;
			bool isBuiltin = false;
			ShapeId builtinId = 0;
			CombinationType combination = CombinationType::Addition;
			float params[8]{};
			uint16_t layer = 0;
			int32_t order = 0;
			uint16_t material = 0;
			float smoothFactor = 0.0f;
		};

		std::unordered_map<uint32_t, glm::vec2> entityPositions;
		std::vector<ParsedDot> dots;
		std::vector<ParsedShape> shapes;
		std::unordered_map<std::string, Expr> customExprCache;

		const auto* builtinSdfs = (ctx.services != nullptr) ? &ctx.services->shapes().getSDFs() : nullptr;
		const auto* builtinBounds = (ctx.services != nullptr) ? ctx.services->shapes().getSDFBounds() : nullptr;

		auto compileCustomAsset = [&](const std::string& rawAssetPath) -> Expr
		{
			const std::string resolved =
				(ctx.services != nullptr) ? ctx.services->resources().resolveAssetPath(rawAssetPath, assetPath.string())
										  : rawAssetPath;
			const std::string key = ToolsSession::normalizePath(resolved);
			auto it = customExprCache.find(key);
			if (it != customExprCache.end())
			{
				return it->second;
			}
			Expr compiled;
			std::ifstream sf(resolved);
			if (sf.is_open())
			{
				try
				{
					nlohmann::json sj;
					sf >> sj;
					NodeGraph ng;
					if (NodeGraphSerializer::deserialize(ng, sj))
					{
						compiled = NodeGraphCompiler::evaluate(ng);
					}
				}
				catch (const std::exception&)
				{
				}
			}
			customExprCache.emplace(key, compiled);
			return compiled;
		};

		float boundsMinX = std::numeric_limits<float>::max();
		float boundsMinY = std::numeric_limits<float>::max();
		float boundsMaxX = -std::numeric_limits<float>::max();
		float boundsMaxY = -std::numeric_limits<float>::max();
		bool anyBounds = false;

		auto expandBounds = [&](const glm::vec2& mn, const glm::vec2& mx)
		{
			if (!std::isfinite(mn.x) || !std::isfinite(mn.y) || !std::isfinite(mx.x) || !std::isfinite(mx.y))
			{
				return;
			}
			if ((mx.x - mn.x) > 1e5f || (mx.y - mn.y) > 1e5f)
			{
				return;
			}
			boundsMinX = (std::min)(boundsMinX, mn.x);
			boundsMinY = (std::min)(boundsMinY, mn.y);
			boundsMaxX = (std::max)(boundsMaxX, mx.x);
			boundsMaxY = (std::max)(boundsMaxY, mx.y);
			anyBounds = true;
		};

		if (j.contains("entities") && j["entities"].is_array())
		{
			for (const auto& ej : j["entities"])
			{
				if (!ej.is_object())
				{
					continue;
				}
				const uint32_t eid = ej.value("id", 0u);
				glm::vec2 pos(0.0f);
				bool hasTransform = false;
				if (ej.contains("transform") && ej["transform"].is_object() && ej["transform"].contains("position") &&
					ej["transform"]["position"].is_array() && ej["transform"]["position"].size() >= 2)
				{
					pos.x = ej["transform"]["position"][0].get<float>();
					pos.y = ej["transform"]["position"][1].get<float>();
					hasTransform = true;
					entityPositions[eid] = pos;
				}

				const bool hasDot = ej.contains("dot") && ej["dot"].is_object();
				const bool hasRb = ej.contains("rigidBody2D") && ej["rigidBody2D"].is_object();
				if (hasDot || hasRb)
				{
					ParsedDot d;
					d.pos = pos;
					d.hasRenderer = hasDot;
					if (hasDot)
					{
						d.materialId = static_cast<uint16_t>(ej["dot"].value("materialId", 0u));
					}
					if (hasRb)
					{
						const auto& rbj = ej["rigidBody2D"];
						if (rbj.contains("bodyType"))
						{
							d.isFixed = (rbj["bodyType"].get<int>() == static_cast<int>(BodyType::Fixed));
						}
						else if (rbj.contains("type"))
						{
							d.isFixed = (rbj["type"].get<int>() == static_cast<int>(BodyType::Fixed));
						}
						else if (rbj.contains("isFixed"))
						{
							d.isFixed = rbj.value("isFixed", false);
						}
						if (d.isFixed)
						{
							++m_fixedDotCount;
						}
					}
					dots.push_back(d);
					++m_dotCount;
					m_overlayDots.push_back({d.pos, d.isFixed, !d.hasRenderer});
					if (hasTransform)
					{
						expandBounds(d.pos - glm::vec2(0.5f), d.pos + glm::vec2(0.5f));
					}
				}

				if (ej.contains("shape") && ej["shape"].is_object())
				{
					const auto& sj = ej["shape"];
					ParsedShape ps;
					ps.combination = static_cast<CombinationType>(sj.value("combination", 0));
					ps.layer = static_cast<uint16_t>(sj.value("layer", 0));
					ps.order = sj.value("order", 0);
					ps.material = static_cast<uint16_t>(sj.value("material", 0));
					ps.smoothFactor = sj.value("smoothFactor", 0.0f);
					if (sj.contains("parameters") && sj["parameters"].is_array())
					{
						for (int pi = 0; pi < 8 && pi < static_cast<int>(sj["parameters"].size()); ++pi)
						{
							if (sj["parameters"][pi].is_number())
							{
								ps.params[pi] = sj["parameters"][pi].get<float>();
							}
						}
					}

					if (sj.contains("assetPath") && sj["assetPath"].is_string())
					{
						const Expr compiled = compileCustomAsset(sj["assetPath"].get<std::string>());
						ps.expr = compiled.node;
						ps.bounds = compiled.bounds;
					}
					else if (sj.contains("type") && sj["type"].is_string())
					{
						ShapeId builtinId = 0;
						if (BuiltinShapes::fromName(sj["type"].get<std::string>(), builtinId) && builtinSdfs &&
							builtinId < builtinSdfs->size())
						{
							ps.isBuiltin = true;
							ps.builtinId = builtinId;
							ps.expr = (*builtinSdfs)[builtinId];
							if (builtinBounds && builtinId < builtinBounds->size())
							{
								ps.bounds = (*builtinBounds)[builtinId];
							}
						}
					}

					if (ps.expr)
					{
						if (ps.combination != CombinationType::Subtraction &&
							ps.combination != CombinationType::SmoothSubtraction &&
							ps.combination != CombinationType::Intersection)
						{
							if (ps.isBuiltin)
							{
								WeirdEngine::vec4 meta(0.0f), p0(0.0f), p1(0.0f);
								Shape2D::packInstance(ps.builtinId, ps.combination, ps.layer, ps.material,
													  ps.smoothFactor, ps.params, meta, p0, p1);
								const uint32_t packed0 = static_cast<uint32_t>(meta.x + 0.5f);
								const uint16_t gpuShapeId = static_cast<uint16_t>(packed0 & 0xFFFFu);
								const uint32_t flags = packed0 >> 19u;
								WeirdEngine::vec2 sMin(0.0f), sMax(0.0f);
								Shape2D::computeBuiltinBounds(gpuShapeId, flags, meta.w, p0, p1, sMin, sMax);
								expandBounds(glm::vec2(sMin.x, sMin.y), glm::vec2(sMax.x, sMax.y));
							}
							else
							{
								float evalParams[12]{};
								packSdfParameterPrefix(evalParams, ps.params, 0.0f);
								Expr tmp{ps.expr, ps.bounds};
								glm::vec2 sMin(0.0f), sMax(0.0f);
								if (resolveExprBounds(tmp, evalParams, sMin, sMax))
								{
									expandBounds(sMin, sMax);
								}
							}
						}
						shapes.push_back(std::move(ps));
					}
					++m_shapeCount;
				}
			}
		}

		std::stable_sort(shapes.begin(), shapes.end(),
						 [](const ParsedShape& a, const ParsedShape& b)
						 {
							 if (a.layer != b.layer)
								 return a.layer < b.layer;
							 return a.order < b.order;
						 });

		if (j.contains("physics") && j["physics"].is_object())
		{
			const auto& phys = j["physics"];
			if (phys.contains("distanceConstraints") && phys["distanceConstraints"].is_array())
			{
				for (const auto& dc : phys["distanceConstraints"])
				{
					++m_constraintCount;
					const uint32_t a = dc.value("entityA", 0u);
					const uint32_t b = dc.value("entityB", 0u);
					auto itA = entityPositions.find(a);
					auto itB = entityPositions.find(b);
					if (itA != entityPositions.end() && itB != entityPositions.end())
					{
						m_overlayLinks.push_back({itA->second, itB->second, false});
					}
				}
			}
			if (phys.contains("springs") && phys["springs"].is_array())
			{
				for (const auto& sp : phys["springs"])
				{
					++m_springCount;
					const uint32_t a = sp.value("entityA", 0u);
					const uint32_t b = sp.value("entityB", 0u);
					auto itA = entityPositions.find(a);
					auto itB = entityPositions.find(b);
					if (itA != entityPositions.end() && itB != entityPositions.end())
					{
						m_overlayLinks.push_back({itA->second, itB->second, true});
					}
				}
			}
		}

		if (anyBounds && boundsMaxX > boundsMinX - 1e-3f && boundsMaxY > boundsMinY - 1e-3f)
		{
			m_hasBounds = true;
			m_boundsSize = glm::vec2(boundsMaxX - boundsMinX, boundsMaxY - boundsMinY);
			m_viewCenter = glm::vec2(0.0f, 0.0f);
			const float maxAbsX = (std::max)(std::abs(boundsMinX), std::abs(boundsMaxX));
			const float maxAbsY = (std::max)(std::abs(boundsMinY), std::abs(boundsMaxY));
			m_viewHalfExtent = (std::max)(1.0f, (std::max)(maxAbsX, maxAbsY) * 1.28f);
		}
		else
		{
			m_hasBounds = false;
			m_viewCenter = glm::vec2(0.0f);
			m_viewHalfExtent = 5.0f;
		}

		std::array<glm::vec4, 16> palette{};
		for (uint16_t i = 0; i < 16; ++i)
		{
			if (ctx.services != nullptr)
			{
				palette[i] = ctx.services->materials2D().get(i).color;
			}
			else if (i < ColorPalette::Default.size())
			{
				palette[i] = glm::vec4(ColorPalette::Default[i], 1.0f);
			}
			else
			{
				palette[i] = glm::vec4(1.0f);
			}
		}

		std::vector<uint8_t> rgba(static_cast<size_t>(kPreviewRes) * static_cast<size_t>(kPreviewRes) * 4u, 255u);
		const float worldPerPx = (2.0f * m_viewHalfExtent) / static_cast<float>(kPreviewRes);
		const float aaWidth = (std::max)(worldPerPx * 1.1f, 1e-4f);
		const glm::vec3 bgCol(24.0f / 255.0f, 27.0f / 255.0f, 33.0f / 255.0f);
		const glm::vec3 axisCol(46.0f / 255.0f, 52.0f / 255.0f, 62.0f / 255.0f);

		constexpr float kDotRadius = 0.5f;
		constexpr float kDotSmoothK = 0.05f;
		float evalParams[12]{};

		for (int iy = 0; iy < kPreviewRes; ++iy)
		{
			const float wy = m_viewCenter.y + m_viewHalfExtent - (static_cast<float>(iy) + 0.5f) * worldPerPx;
			const bool onXAxis = (std::abs(wy) < worldPerPx * 0.6f);
			for (int ix = 0; ix < kPreviewRes; ++ix)
			{
				const float wx = m_viewCenter.x - m_viewHalfExtent + (static_cast<float>(ix) + 0.5f) * worldPerPx;
				const bool onYAxis = (std::abs(wx) < worldPerPx * 0.6f);

				glm::vec3 col = (onXAxis || onYAxis) ? axisCol : bgCol;

				float d = 1e6f;
				glm::vec4 matCol(0.8f, 0.8f, 0.8f, 1.0f);

				// Evaluate shapes in (layer, order) order
				for (const auto& ps : shapes)
				{
					packSdfParameterPrefix(evalParams, ps.params, 0.0f);
					evalParams[SystemParams::POINT_X] = wx;
					evalParams[SystemParams::POINT_Y] = wy;
					const float sd = ps.expr->getValue(evalParams);
					if (!std::isfinite(sd))
					{
						continue;
					}
					const glm::vec4 sc = palette[ps.material & 15u];
					switch (ps.combination)
					{
						case CombinationType::Addition:
							if (sd < d)
							{
								d = sd;
								matCol = sc;
							}
							break;
						case CombinationType::SmoothAddition:
						{
							const float k = (std::max)(0.0f, ps.smoothFactor);
							const float t = smoothBlendFactor(d, sd, k);
							d = smoothMin(d, sd, k);
							matCol = glm::mix(matCol, sc, t);
							break;
						}
						case CombinationType::Subtraction:
							d = (std::max)(d, -sd);
							break;
						case CombinationType::SmoothSubtraction:
							d = smoothMax(d, -sd, (std::max)(0.0f, ps.smoothFactor));
							break;
						case CombinationType::Intersection:
							d = (std::max)(d, sd);
							break;
					}
				}

				// Evaluate visible cluster dots (radius 0.5)
				for (const auto& dot : dots)
				{
					if (!dot.hasRenderer)
					{
						continue;
					}
					const float sd = std::hypot(wx - dot.pos.x, wy - dot.pos.y) - kDotRadius;
					const glm::vec4 dc = palette[dot.materialId & 15u];
					const float t = smoothBlendFactor(d, sd, kDotSmoothK);
					d = smoothMin(d, sd, kDotSmoothK);
					matCol = glm::mix(matCol, dc, t);
				}

				if (d < 1e5f)
				{
					const float cov = std::clamp(0.5f - d / aaWidth, 0.0f, 1.0f) * matCol.a;
					if (cov > 0.0f)
					{
						col = glm::mix(col, glm::vec3(matCol.r, matCol.g, matCol.b), cov);
					}
				}

				const size_t idx =
					(static_cast<size_t>(iy) * static_cast<size_t>(kPreviewRes) + static_cast<size_t>(ix)) * 4u;
				rgba[idx + 0] = static_cast<uint8_t>(std::clamp(col.r, 0.0f, 1.0f) * 255.0f);
				rgba[idx + 1] = static_cast<uint8_t>(std::clamp(col.g, 0.0f, 1.0f) * 255.0f);
				rgba[idx + 2] = static_cast<uint8_t>(std::clamp(col.b, 0.0f, 1.0f) * 255.0f);
				rgba[idx + 3] = 255u;
			}
		}

		uploadTexture(rgba);
		return true;
	}

	void AssetPreviewRenderer::drawPreviewWidget(float displaySize, bool showClusterOverlay) const
	{
		if (!m_hasPreview || m_textureId == 0)
		{
			return;
		}

		const float availW = ImGui::GetContentRegionAvail().x;
		if (availW > displaySize + 2.0f)
		{
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (availW - displaySize) * 0.5f);
		}

		ImGui::Image(ImTextureRef(static_cast<ImTextureID>(m_textureId)), ImVec2(displaySize, displaySize),
					 ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));

		const ImVec2 rMin = ImGui::GetItemRectMin();
		const ImVec2 rMax = ImGui::GetItemRectMax();
		ImDrawList* dl = ImGui::GetWindowDrawList();

		if (m_cachedType == AssetInfo::Type::Cluster && showClusterOverlay)
		{
			dl->PushClipRect(rMin, rMax, true);
			auto worldToPx = [&](const glm::vec2& w) -> ImVec2
			{
				const float u = (w.x - (m_viewCenter.x - m_viewHalfExtent)) / (2.0f * m_viewHalfExtent);
				const float v = ((m_viewCenter.y + m_viewHalfExtent) - w.y) / (2.0f * m_viewHalfExtent);
				return ImVec2(rMin.x + u * displaySize, rMin.y + v * displaySize);
			};

			for (const auto& link : m_overlayLinks)
			{
				const ImU32 col = link.isSpring ? IM_COL32(255, 195, 90, 175) : IM_COL32(90, 215, 255, 190);
				dl->AddLine(worldToPx(link.a), worldToPx(link.b), col, 1.25f);
			}

			for (const auto& dot : m_overlayDots)
			{
				const ImVec2 p = worldToPx(dot.pos);
				if (dot.isHidden)
				{
					dl->AddCircle(p, 3.0f, IM_COL32(180, 190, 205, 150), 12, 1.0f);
				}
				if (dot.isFixed)
				{
					dl->AddCircle(p, 4.5f, IM_COL32(255, 120, 75, 230), 12, 1.6f);
				}
			}
			dl->PopClipRect();
		}

		dl->AddRect(rMin, rMax, IM_COL32(70, 76, 86, 255), 2.0f, 0, 1.0f);
	}
} // namespace WeirdEngine::Tools::SceneEd

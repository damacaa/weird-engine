#include "scene-editor/services/SceneOperations.h"
#include "shared/ShapeEditorUtils.h"

#include "ToolsSession.h"
#include "weird-engine.h"
#include "weird-engine/components/FlyMovement.h"
#include "weird-engine/components/FlyMovement2D.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/SceneSerializer.h"
#include "weird-engine/systems/PhysicsSystem2D.h"
#include "weird-engine/systems/Shape2DPacking.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-physics/components/DistanceConstraint.h"
#include "weird-physics/components/RigidBody.h"
#include "weird-physics/components/Spring.h"
#include "weird-renderer/components/Button.h"
#include "weird-renderer/components/Camera.h"
#include "weird-renderer/components/Light2DComponent.h"
#include "weird-renderer/components/SDFRenderer.h"
#include "weird-renderer/components/Shape.h"
#include "weird-renderer/components/TextRenderer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <imgui.h>
#include <json/json.h>
#include <limits>
#include <unordered_set>

namespace WeirdEngine::Tools::SceneEd
{
	namespace
	{
		bool isFiniteVec2(vec2 v)
		{
			return std::isfinite(v.x) && std::isfinite(v.y);
		}

		float pointToBoxDistSq(vec2 p, vec2 boxMin, vec2 boxMax)
		{
			vec2 clamped = glm::clamp(p, boxMin, boxMax);
			vec2 diff = p - clamped;
			return diff.x * diff.x + diff.y * diff.y;
		}

		float pointToSegmentDistSq(vec2 p, vec2 a, vec2 b)
		{
			vec2 ab = b - a;
			float lenSq = ab.x * ab.x + ab.y * ab.y;
			if (lenSq <= 1e-12f)
			{
				vec2 d = p - a;
				return d.x * d.x + d.y * d.y;
			}
			float t = std::clamp(glm::dot(p - a, ab) / lenSq, 0.0f, 1.0f);
			vec2 proj = a + ab * t;
			vec2 d = p - proj;
			return d.x * d.x + d.y * d.y;
		}

		bool segmentIntersectsAABB(vec2 a, vec2 b, vec2 boxMin, vec2 boxMax)
		{
			vec2 dir = b - a;
			float tMin = 0.0f;
			float tMax = 1.0f;

			auto clipAxis = [&](float start, float delta, float mn, float mx) -> bool
			{
				if (std::abs(delta) <= 1e-8f)
				{
					return start >= mn && start <= mx;
				}
				float invD = 1.0f / delta;
				float t0 = (mn - start) * invD;
				float t1 = (mx - start) * invD;
				if (t0 > t1)
				{
					std::swap(t0, t1);
				}
				tMin = (std::max)(tMin, t0);
				tMax = (std::min)(tMax, t1);
				return tMin <= tMax;
			};

			return clipAxis(a.x, dir.x, boxMin.x, boxMax.x) && clipAxis(a.y, dir.y, boxMin.y, boxMax.y);
		}

		bool segmentIntersectsExpandedBox(vec2 a, vec2 b, vec2 boxMin, vec2 boxMax, float radius)
		{
			if (segmentIntersectsAABB(a, b, boxMin, boxMax))
			{
				return true;
			}
			const float rSq = (std::max)(0.0f, radius) * (std::max)(0.0f, radius);
			if (pointToBoxDistSq(a, boxMin, boxMax) <= rSq || pointToBoxDistSq(b, boxMin, boxMax) <= rSq)
			{
				return true;
			}
			const vec2 corners[4] = {
				vec2(boxMin.x, boxMin.y),
				vec2(boxMax.x, boxMin.y),
				vec2(boxMax.x, boxMax.y),
				vec2(boxMin.x, boxMax.y),
			};
			for (const vec2& corner : corners)
			{
				if (pointToSegmentDistSq(corner, a, b) <= rSq)
				{
					return true;
				}
			}
			return false;
		}

		bool isPointInAABB(vec2 p, vec2 boxMin, vec2 boxMax)
		{
			return p.x >= boxMin.x && p.x <= boxMax.x && p.y >= boxMin.y && p.y <= boxMax.y;
		}

		bool computeTextWorldBounds(const TextRenderer& tr, const Transform& t, vec2& outMin, vec2& outMax)
		{
			float hOff = 0.0f;
			switch (tr.horizontalAlignment)
			{
				case TextRenderer::HorizontalAlignment::Left:
					hOff = 0.0f;
					break;
				case TextRenderer::HorizontalAlignment::Center:
					hOff = -tr.width * 0.5f;
					break;
				case TextRenderer::HorizontalAlignment::Right:
					hOff = -tr.width;
					break;
			}

			float vOff = 0.0f;
			switch (tr.verticalAlignment)
			{
				case TextRenderer::VerticalAlignment::Bottom:
					vOff = 0.0f;
					break;
				case TextRenderer::VerticalAlignment::Center:
					vOff = -tr.height * 0.5f;
					break;
				case TextRenderer::VerticalAlignment::Top:
					vOff = -tr.height;
					break;
			}

			const float w = (std::max)(tr.width, 0.5f);
			const float h = (std::max)(tr.height, 0.5f);
			outMin = vec2(t.position.x + hOff, t.position.y + vOff);
			outMax = vec2(outMin.x + w, outMin.y + h);
			return isFiniteVec2(outMin) && isFiniteVec2(outMax);
		}

	} // namespace

	bool SceneOperations::getEntityWorldBounds(Entity e, vec2& outMin, vec2& outMax) const
	{
		if (e == INVALID_ENTITY || m_ctx.registry == nullptr || m_ctx.services == nullptr ||
			m_ctx.registry->isEntityDestroyed(e))
		{
			return false;
		}

		if (m_ctx.registry->hasComponent<Shape>(e))
		{
			const auto& s = m_ctx.registry->getComponent<Shape>(e);
			if (s.distanceFieldId == DefaultShapes::SineWave)
			{
				return false;
			}
			if (s.distanceFieldId < DefaultShapes::COUNT_2D)
			{
				WeirdEngine::vec4 meta, p0, p1;
				Shape2D::packInstance(s.distanceFieldId, s.combination, s.layer, s.material, s.smoothFactor,
									  s.parameters, meta, p0, p1);
				const uint32_t packed0 = static_cast<uint32_t>(meta.x + 0.5f);
				const uint16_t gpuShapeId = static_cast<uint16_t>(packed0 & 0xFFFFu);
				const uint32_t flags = packed0 >> 19u;
				Shape2D::computeBuiltinBounds(gpuShapeId, flags, meta.w, p0, p1, outMin, outMax);
				return isFiniteVec2(outMin) && isFiniteVec2(outMax);
			}
			const auto* sdfBounds = m_ctx.services->shapes().getSDFBounds();
			if (sdfBounds && s.distanceFieldId < sdfBounds->size() && (*sdfBounds)[s.distanceFieldId])
			{
				float evalParams[12] = {0.0f};
				std::copy_n(s.parameters, 8, evalParams);
				evalParams[SystemParams::TIME] = m_ctx.services->time().time();
				evalParams[SystemParams::AUDIO_VOLUME] = 0.0f;
				const auto& boundsExpr = (*sdfBounds)[s.distanceFieldId];
				boundsExpr->evaluate(evalParams, outMin, outMax);
				if (isFiniteVec2(outMin) && isFiniteVec2(outMax))
				{
					return true;
				}
			}
			return false;
		}

		if (m_ctx.registry->hasComponent<TextRenderer>(e) && m_ctx.registry->hasComponent<Transform>(e))
		{
			return computeTextWorldBounds(m_ctx.registry->getComponent<TextRenderer>(e),
										  m_ctx.registry->getComponent<Transform>(e), outMin, outMax);
		}

		if (m_ctx.registry->hasComponent<Transform>(e))
		{
			vec2 pos(m_ctx.registry->getComponent<Transform>(e).position);
			outMin = pos - vec2(0.35f);
			outMax = pos + vec2(0.35f);
			return isFiniteVec2(outMin) && isFiniteVec2(outMax);
		}

		return false;
	}

	bool SceneOperations::doesEntityOverlapWorldBox(Entity e, vec2 boxMin, vec2 boxMax) const
	{
		if (e == INVALID_ENTITY || m_ctx.registry == nullptr || m_ctx.services == nullptr ||
			m_ctx.registry->isEntityDestroyed(e) || e == m_ctx.services->render().getCameraEntity())
		{
			return false;
		}

		const vec2 normMin = glm::min(boxMin, boxMax);
		const vec2 normMax = glm::max(boxMin, boxMax);

		if (m_ctx.registry->hasComponent<Shape>(e))
		{
			const auto& s = m_ctx.registry->getComponent<Shape>(e);
			const float timeNow = m_ctx.services->time().time();

			if (s.distanceFieldId == DefaultShapes::SineWave)
			{
				const float amp = std::abs(s.parameters[DefaultShapes::SineWave::Amplitude]);
				const float offset = s.parameters[DefaultShapes::SineWave::Offset];
				return normMax.y >= (offset - amp - 0.05f) && normMin.y <= (offset + amp + 0.05f);
			}

			if (s.distanceFieldId == DefaultShapes::Line && s.parameters[DefaultShapes::Line::OutlineThickness] <= 0.0f)
			{
				const vec2 a(s.parameters[DefaultShapes::Line::StartX], s.parameters[DefaultShapes::Line::StartY]);
				const vec2 b(s.parameters[DefaultShapes::Line::EndX], s.parameters[DefaultShapes::Line::EndY]);
				const float radius = (std::max)(0.0f, s.parameters[DefaultShapes::Line::Width]);
				return segmentIntersectsExpandedBox(a, b, normMin, normMax, radius);
			}

			if (s.distanceFieldId == DefaultShapes::Circle)
			{
				const vec2 center(s.parameters[DefaultShapes::Circle::PosX], s.parameters[DefaultShapes::Circle::PosY]);
				const float radius = (std::max)(0.0f, s.parameters[DefaultShapes::Circle::Radius]);
				const float thick = s.parameters[DefaultShapes::Circle::OutlineThickness];
				if (thick > 0.0f)
				{
					const float dMin = std::sqrt(pointToBoxDistSq(center, normMin, normMax));
					const vec2 farOffset = glm::max(glm::abs(normMin - center), glm::abs(normMax - center));
					const float dMax = glm::length(farOffset);
					return dMin <= (radius + thick) && dMax >= (std::max)(0.0f, radius - thick);
				}
				return pointToBoxDistSq(center, normMin, normMax) <= radius * radius;
			}

			if (s.distanceFieldId == DefaultShapes::Box && s.parameters[DefaultShapes::Box::Angle] == 0.0f &&
				s.parameters[DefaultShapes::Box::Radius] <= 0.0f &&
				s.parameters[DefaultShapes::Box::OutlineThickness] <= 0.0f)
			{
				vec2 entMin, entMax;
				if (getEntityWorldBounds(e, entMin, entMax))
				{
					return entMax.x >= normMin.x && entMin.x <= normMax.x && entMax.y >= normMin.y &&
						   entMin.y <= normMax.y;
				}
			}

			vec2 entMin, entMax;
			const bool hasFiniteBounds = getEntityWorldBounds(e, entMin, entMax);
			if (hasFiniteBounds)
			{
				if (entMax.x < normMin.x || entMin.x > normMax.x || entMax.y < normMin.y || entMin.y > normMax.y)
				{
					return false;
				}
				if (entMin.x >= normMin.x && entMax.x <= normMax.x && entMin.y >= normMin.y && entMax.y <= normMax.y)
				{
					return true;
				}
			}

			// Exact vertex/edge check for rotated boxes so diagonal thin bars never miss between samples
			if (s.distanceFieldId == DefaultShapes::Box && s.parameters[DefaultShapes::Box::Angle] != 0.0f)
			{
				const float cx = s.parameters[DefaultShapes::Box::PosX];
				const float cy = s.parameters[DefaultShapes::Box::PosY];
				const float sx = std::abs(s.parameters[DefaultShapes::Box::SizeX]);
				const float sy = std::abs(s.parameters[DefaultShapes::Box::SizeY]);
				const float angle = s.parameters[DefaultShapes::Box::Angle];
				const float extra = (std::max)(0.0f, s.parameters[DefaultShapes::Box::OutlineThickness]);
				const float c = std::cos(angle);
				const float sn = std::sin(angle);
				// Note rotated SDF uses R(angle)*(p - c), so inverse maps local corners via R(-angle)
				const vec2 local[4] = {{-sx - extra, -sy - extra},
									   {sx + extra, -sy - extra},
									   {sx + extra, sy + extra},
									   {-sx - extra, sy + extra}};
				vec2 corners[4];
				for (int k = 0; k < 4; ++k)
				{
					corners[k] = vec2(cx + c * local[k].x + sn * local[k].y, cy - sn * local[k].x + c * local[k].y);
					if (isPointInAABB(corners[k], normMin, normMax))
					{
						return true;
					}
				}
				for (int k = 0; k < 4; ++k)
				{
					if (segmentIntersectsAABB(corners[k], corners[(k + 1) & 3], normMin, normMax))
					{
						return true;
					}
				}
			}

			const auto& sdfs = m_ctx.services->shapes().getSDFs();
			if (s.distanceFieldId < DefaultShapes::COUNT_2D ||
				(s.distanceFieldId < sdfs.size() && sdfs[s.distanceFieldId]))
			{
				auto evalAt = [&](vec2 p) -> float
				{ return m_ctx.services->shapes().evaluateShape2D(s, p, timeNow, 0.0f); };

				const vec2 searchMin = hasFiniteBounds ? glm::max(entMin, normMin) : normMin;
				const vec2 searchMax = hasFiniteBounds ? glm::min(entMax, normMax) : normMax;
				if (searchMax.x >= searchMin.x && searchMax.y >= searchMin.y)
				{
					const vec2 boxCenter = (searchMin + searchMax) * 0.5f;
					const vec2 clampedEntityPos = glm::clamp(getShapePosition(s, e), searchMin, searchMax);
					vec2 bestPt = boxCenter;
					float bestDist = evalAt(bestPt);
					if (bestDist <= 0.0f)
					{
						return true;
					}

					const float dClamped = evalAt(clampedEntityPos);
					if (dClamped <= 0.0f)
					{
						return true;
					}
					if (dClamped < bestDist)
					{
						bestDist = dClamped;
						bestPt = clampedEntityPos;
					}

					constexpr int kSamples = 5;
					for (int iy = 0; iy < kSamples; ++iy)
					{
						const float ty = static_cast<float>(iy) / static_cast<float>(kSamples - 1);
						const float y = searchMin.y + (searchMax.y - searchMin.y) * ty;
						for (int ix = 0; ix < kSamples; ++ix)
						{
							const float tx = static_cast<float>(ix) / static_cast<float>(kSamples - 1);
							const vec2 p(searchMin.x + (searchMax.x - searchMin.x) * tx, y);
							const float d = evalAt(p);
							if (d <= 0.0f)
							{
								return true;
							}
							if (d < bestDist)
							{
								bestDist = d;
								bestPt = p;
							}
						}
					}

					// Projected SDF descent inside overlap domain to catch thin grazing intersections
					const vec2 span = searchMax - searchMin;
					const float eps = std::clamp((std::max)(span.x, span.y) * 0.01f, 1e-4f, 0.02f);
					vec2 p = bestPt;
					for (int stepIdx = 0; stepIdx < 4; ++stepIdx)
					{
						const float d = evalAt(p);
						if (d <= 0.0f)
						{
							return true;
						}
						const float gx = (evalAt(vec2(p.x + eps, p.y)) - evalAt(vec2(p.x - eps, p.y))) / (2.0f * eps);
						const float gy = (evalAt(vec2(p.x, p.y + eps)) - evalAt(vec2(p.x, p.y - eps))) / (2.0f * eps);
						const vec2 grad(gx, gy);
						const float gradLen = glm::length(grad);
						if (gradLen <= 1e-5f)
						{
							break;
						}
						vec2 nextP = glm::clamp(p - (d / gradLen) * (grad / gradLen), searchMin, searchMax);
						if (glm::distance(nextP, p) <= 1e-5f)
						{
							break;
						}
						p = nextP;
					}
					if (evalAt(p) <= 0.0f)
					{
						return true;
					}
				}
			}

			return false;
		}

		if (m_ctx.registry->hasComponent<TextRenderer>(e) && m_ctx.registry->hasComponent<Transform>(e))
		{
			vec2 tMin, tMax;
			if (computeTextWorldBounds(m_ctx.registry->getComponent<TextRenderer>(e),
									   m_ctx.registry->getComponent<Transform>(e), tMin, tMax))
			{
				return tMax.x >= normMin.x && tMin.x <= normMax.x && tMax.y >= normMin.y && tMin.y <= normMax.y;
			}
		}

		if (m_ctx.registry->hasComponent<Transform>(e))
		{
			const vec2 pos(m_ctx.registry->getComponent<Transform>(e).position);
			const float pad = 0.25f;
			return pos.x + pad >= normMin.x && pos.x - pad <= normMax.x && pos.y + pad >= normMin.y &&
				   pos.y - pad <= normMax.y;
		}

		return false;
	}

	void SceneOperations::selectInWorldBox(vec2 boxMin, vec2 boxMax, const std::unordered_set<Entity>& baseEntities,
										   const std::unordered_set<uint32_t>& baseClusterIds)
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return;
		}

		const vec2 normMin = glm::min(boxMin, boxMax);
		const vec2 normMax = glm::max(boxMin, boxMax);

		std::unordered_set<Entity> newEntities = baseEntities;
		std::unordered_set<uint32_t> newClusterIds = baseClusterIds;

		if (!m_ctx.selectIndividualClusterEntities)
		{
			for (const auto& cluster : m_ctx.services->clusters().getAll())
			{
				for (Entity member : cluster.entities)
				{
					if (doesEntityOverlapWorldBox(member, normMin, normMax))
					{
						newClusterIds.insert(cluster.id);
						break;
					}
				}
			}
		}

		const Entity camEntity = m_ctx.services->render().getCameraEntity();
		for (Entity e = 0; e < m_ctx.registry->getEntityCount(); ++e)
		{
			if (e == camEntity || m_ctx.registry->isEntityDestroyed(e))
			{
				continue;
			}
			if (!m_ctx.selectIndividualClusterEntities && m_ctx.services->clusters().getClusterForEntity(e) != nullptr)
			{
				continue;
			}
			const bool hasVisual = m_ctx.registry->hasComponent<Shape>(e) ||
								   m_ctx.registry->hasComponent<TextRenderer>(e) ||
								   m_ctx.registry->hasComponent<Transform>(e);
			if (!hasVisual)
			{
				continue;
			}
			if (doesEntityOverlapWorldBox(e, normMin, normMax))
			{
				newEntities.insert(e);
			}
		}

		// Ensure no entity owned by a selected cluster is duplicated in selectedEntities
		for (uint32_t cId : newClusterIds)
		{
			if (const auto* cluster = m_ctx.services->clusters().getById(cId))
			{
				for (Entity member : cluster->entities)
				{
					newEntities.erase(member);
				}
			}
		}

		m_ctx.selectedGroupId = 0;
		m_ctx.selectedEntities = std::move(newEntities);
		m_ctx.selectedClusterIds = std::move(newClusterIds);
		m_ctx.selectedEntity = m_ctx.selectedEntities.empty() ? INVALID_ENTITY : *m_ctx.selectedEntities.begin();
		m_ctx.selectedClusterId = m_ctx.selectedClusterIds.empty() ? 0 : *m_ctx.selectedClusterIds.begin();

		if (m_ctx.selectedClusterId != 0)
		{
			m_ctx.shiftAnchorItem = {HierarchyItemType::Cluster, m_ctx.selectedClusterId};
			m_ctx.hasShiftAnchor = true;
		}
		else if (m_ctx.selectedEntity != INVALID_ENTITY)
		{
			m_ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(m_ctx.selectedEntity)};
			m_ctx.hasShiftAnchor = true;
		}
		else
		{
			m_ctx.hasShiftAnchor = false;
		}
	}

	WorldPickResult SceneOperations::hitTestAtWorld(vec2 worldPos, float worldPerPixel) const
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return {};
		}

		if (worldPerPixel <= 0.0f)
		{
			Entity camEntity = m_ctx.services->render().getCameraEntity();
			if (m_ctx.registry->hasComponent<Transform>(camEntity))
			{
				const auto& cam = m_ctx.registry->getComponent<Transform>(camEntity);
				const float halfH = (std::max)(1.0f, static_cast<float>(WeirdRenderer::Display::height) * 0.5f);
				worldPerPixel = std::abs(cam.position.z) / halfH;
			}
		}

		const float edgeTol = (worldPerPixel > 0.0f) ? std::clamp(worldPerPixel * 4.0f, 0.03f, 0.18f) : 0.1f;
		const float markerTol = (worldPerPixel > 0.0f) ? (std::max)(0.35f, worldPerPixel * 10.0f) : 0.35f;
		const float lightTol = (worldPerPixel > 0.0f) ? (std::max)(0.40f, worldPerPixel * 12.0f) : 0.45f;
		const bool pickIndividual = m_ctx.selectIndividualClusterEntities || ImGui::GetIO().KeyAlt;
		const Entity camEntity = m_ctx.services->render().getCameraEntity();

		auto makeHitForEntity = [&](Entity e, bool directInside) -> WorldPickResult
		{
			WorldPickResult res;
			const auto* parentCluster = m_ctx.services->clusters().getClusterForEntity(e);
			if (parentCluster && !pickIndividual)
			{
				res.kind = WorldPickResult::Kind::Cluster;
				res.clusterId = parentCluster->id;
			}
			else
			{
				res.kind = WorldPickResult::Kind::Entity;
				res.entity = e;
			}
			res.isDirectInside = directInside;
			return res;
		};

		// Light icons sit visually on top of shapes so users can always select and drag them.
		if (auto lightArray = m_ctx.registry->getComponentArray<Light2DComponent>())
		{
			WorldPickResult bestLightHit;
			float bestLightDist = lightTol;
			for (size_t i = 0; i < lightArray->getSize(); ++i)
			{
				Entity e = lightArray->getEntityAtIdx(i);
				if (e == camEntity || m_ctx.registry->isEntityDestroyed(e) ||
					!m_ctx.registry->hasComponent<Transform>(e))
				{
					continue;
				}
				const vec2 pos(m_ctx.registry->getComponent<Transform>(e).position);
				const float dist = glm::distance(worldPos, pos);
				if (dist < bestLightDist)
				{
					bestLightDist = dist;
					bestLightHit = makeHitForEntity(e, false);
				}
			}
			if (bestLightHit.kind != WorldPickResult::Kind::None)
			{
				return bestLightHit;
			}
		}

		WorldPickResult bestInsideHit;
		WorldPickResult bestEdgeHit;
		float bestEdgeDist = edgeTol;
		WorldPickResult bestUnboundedHit;

		if (auto shapeArray = m_ctx.registry->getComponentArray<Shape>())
		{
			const float timeNow = m_ctx.services->time().time();
			const Shared::Shape2DPickResult shapePick = Shared::pickShape2DAtWorld(
				[&](auto&& visit)
				{
					for (size_t i = 0; i < shapeArray->getSize(); ++i)
					{
						Entity e = shapeArray->getEntityAtIdx(i);
						if (e == camEntity || m_ctx.registry->isEntityDestroyed(e))
						{
							continue;
						}
						visit(e, shapeArray->getDataAtIdx(i), i);
					}
				},
				m_ctx.services->shapes(), worldPos, timeNow, edgeTol);

			if (shapePick.insideEntity != INVALID_ENTITY)
			{
				bestInsideHit = makeHitForEntity(shapePick.insideEntity, true);
			}
			if (shapePick.edgeEntity != INVALID_ENTITY)
			{
				bestEdgeHit = makeHitForEntity(shapePick.edgeEntity, false);
				bestEdgeDist = shapePick.edgeDistance;
			}
			if (shapePick.unboundedEntity != INVALID_ENTITY)
			{
				bestUnboundedHit = makeHitForEntity(shapePick.unboundedEntity, true);
			}
		}

		if (bestInsideHit.kind != WorldPickResult::Kind::None)
		{
			return bestInsideHit;
		}

		if (auto textArray = m_ctx.registry->getComponentArray<TextRenderer>())
		{
			for (int i = static_cast<int>(textArray->getSize()) - 1; i >= 0; --i)
			{
				Entity e = textArray->getEntityAtIdx(i);
				if (e == camEntity || !m_ctx.registry->hasComponent<Transform>(e))
				{
					continue;
				}
				vec2 tMin, tMax;
				if (computeTextWorldBounds(textArray->getDataAtIdx(i), m_ctx.registry->getComponent<Transform>(e), tMin,
										   tMax) &&
					isPointInAABB(worldPos, tMin, tMax))
				{
					return makeHitForEntity(e, true);
				}
			}
		}

		WorldPickResult bestMarkerHit;
		float bestMarkerDist = markerTol;
		if (auto transformArray = m_ctx.registry->getComponentArray<Transform>())
		{
			for (size_t i = 0; i < transformArray->getSize(); ++i)
			{
				Entity e = transformArray->getEntityAtIdx(i);
				if (e == camEntity || m_ctx.registry->isEntityDestroyed(e) || m_ctx.registry->hasComponent<Shape>(e) ||
					m_ctx.registry->hasComponent<Light2DComponent>(e))
				{
					continue;
				}
				const vec2 pos(transformArray->getDataAtIdx(i).position);
				const float dist = glm::distance(worldPos, pos);
				if (dist < bestMarkerDist)
				{
					bestMarkerDist = dist;
					bestMarkerHit = makeHitForEntity(e, false);
				}
			}
		}

		if (bestEdgeHit.kind != WorldPickResult::Kind::None &&
			(bestMarkerHit.kind == WorldPickResult::Kind::None || bestEdgeDist <= bestMarkerDist))
		{
			return bestEdgeHit;
		}
		if (bestMarkerHit.kind != WorldPickResult::Kind::None)
		{
			return bestMarkerHit;
		}
		if (bestUnboundedHit.kind != WorldPickResult::Kind::None)
		{
			return bestUnboundedHit;
		}

		return {};
	}

	Entity SceneOperations::pickTransformEntityAtWorld(vec2 worldPos, float worldPerPixel) const
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return INVALID_ENTITY;
		}

		const Entity camEntity = m_ctx.services->render().getCameraEntity();
		if (worldPerPixel <= 0.0f && m_ctx.registry->hasComponent<Transform>(camEntity))
		{
			const auto& cam = m_ctx.registry->getComponent<Transform>(camEntity);
			const float halfH = (std::max)(1.0f, static_cast<float>(WeirdRenderer::Display::height) * 0.5f);
			worldPerPixel = std::abs(cam.position.z) / halfH;
		}

		const float pointTol = (worldPerPixel > 0.0f) ? (std::max)(0.45f, worldPerPixel * 14.0f) : 0.45f;
		Entity bestEntity = INVALID_ENTITY;
		float bestDist = pointTol;

		if (auto transformArray = m_ctx.registry->getComponentArray<Transform>())
		{
			for (size_t i = 0; i < transformArray->getSize(); ++i)
			{
				Entity e = transformArray->getEntityAtIdx(i);
				if (e == camEntity || m_ctx.registry->isEntityDestroyed(e) ||
					m_ctx.services->serialization().isBlacklisted(e))
				{
					continue;
				}
				const vec2 pos(transformArray->getDataAtIdx(i).position);
				const float dist = glm::distance(worldPos, pos);
				if (dist <= bestDist)
				{
					bestDist = dist;
					bestEntity = e;
				}
			}
		}

		if (bestEntity != INVALID_ENTITY)
		{
			return bestEntity;
		}

		if (auto textArray = m_ctx.registry->getComponentArray<TextRenderer>())
		{
			for (int i = static_cast<int>(textArray->getSize()) - 1; i >= 0; --i)
			{
				Entity e = textArray->getEntityAtIdx(i);
				if (e == camEntity || m_ctx.registry->isEntityDestroyed(e) ||
					!m_ctx.registry->hasComponent<Transform>(e) || m_ctx.services->serialization().isBlacklisted(e))
				{
					continue;
				}
				vec2 tMin, tMax;
				if (computeTextWorldBounds(textArray->getDataAtIdx(i), m_ctx.registry->getComponent<Transform>(e), tMin,
										   tMax) &&
					isPointInAABB(worldPos, tMin, tMax))
				{
					return e;
				}
			}
		}

		if (auto shapeArray = m_ctx.registry->getComponentArray<Shape>())
		{
			const float edgeTol = (worldPerPixel > 0.0f) ? std::clamp(worldPerPixel * 4.0f, 0.03f, 0.18f) : 0.1f;
			const float timeNow = m_ctx.services->time().time();
			const Shared::Shape2DPickResult shapePick = Shared::pickShape2DAtWorld(
				[&](auto&& visit)
				{
					for (size_t i = 0; i < shapeArray->getSize(); ++i)
					{
						Entity e = shapeArray->getEntityAtIdx(i);
						if (e == camEntity || m_ctx.registry->isEntityDestroyed(e) ||
							!m_ctx.registry->hasComponent<Transform>(e) ||
							m_ctx.services->serialization().isBlacklisted(e))
						{
							continue;
						}
						visit(e, shapeArray->getDataAtIdx(i), i);
					}
				},
				m_ctx.services->shapes(), worldPos, timeNow, edgeTol);

			if (shapePick.insideEntity != INVALID_ENTITY)
			{
				return shapePick.insideEntity;
			}
			if (shapePick.edgeEntity != INVALID_ENTITY)
			{
				return shapePick.edgeEntity;
			}
			if (shapePick.unboundedEntity != INVALID_ENTITY)
			{
				return shapePick.unboundedEntity;
			}
		}

		return INVALID_ENTITY;
	}

	Entity SceneOperations::pickShapeEntityAtWorld(vec2 worldPos, float worldPerPixel, Entity preferExclude) const
	{
		if (m_ctx.registry == nullptr || m_ctx.services == nullptr)
		{
			return INVALID_ENTITY;
		}

		auto shapeArray = m_ctx.registry->getComponentArray<Shape>();
		if (!shapeArray || shapeArray->getSize() == 0)
		{
			return INVALID_ENTITY;
		}

		const Entity camEntity = m_ctx.services->render().getCameraEntity();
		if (worldPerPixel <= 0.0f && m_ctx.registry->hasComponent<Transform>(camEntity))
		{
			const auto& cam = m_ctx.registry->getComponent<Transform>(camEntity);
			const float halfH = (std::max)(1.0f, static_cast<float>(WeirdRenderer::Display::height) * 0.5f);
			worldPerPixel = std::abs(cam.position.z) / halfH;
		}

		const float edgeTol = (worldPerPixel > 0.0f) ? std::clamp(worldPerPixel * 4.0f, 0.03f, 0.18f) : 0.1f;
		const float timeNow = m_ctx.services->time().time();

		auto runPick = [&](bool excludePreferred) -> Entity
		{
			const Shared::Shape2DPickResult shapePick = Shared::pickShape2DAtWorld(
				[&](auto&& visit)
				{
					for (size_t i = 0; i < shapeArray->getSize(); ++i)
					{
						Entity e = shapeArray->getEntityAtIdx(i);
						if (e == camEntity || m_ctx.registry->isEntityDestroyed(e) ||
							m_ctx.services->serialization().isBlacklisted(e))
						{
							continue;
						}
						if (excludePreferred && e == preferExclude)
						{
							continue;
						}
						visit(e, shapeArray->getDataAtIdx(i), i);
					}
				},
				m_ctx.services->shapes(), worldPos, timeNow, edgeTol);

			if (shapePick.insideEntity != INVALID_ENTITY)
			{
				return shapePick.insideEntity;
			}
			if (shapePick.edgeEntity != INVALID_ENTITY)
			{
				return shapePick.edgeEntity;
			}
			return shapePick.unboundedEntity;
		};

		if (preferExclude != INVALID_ENTITY)
		{
			const Entity other = runPick(true);
			if (other != INVALID_ENTITY)
			{
				return other;
			}
		}
		return runPick(false);
	}

	void SceneOperations::pickAtWorld(vec2 worldPos)
	{
		const bool isCtrl = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
		const WorldPickResult hit = hitTestAtWorld(worldPos);

		if (hit.kind == WorldPickResult::Kind::Cluster)
		{
			if (!isCtrl && m_ctx.isClusterSelected(hit.clusterId))
			{
				m_ctx.shiftAnchorItem = {HierarchyItemType::Cluster, hit.clusterId};
				m_ctx.hasShiftAnchor = true;
				return;
			}
			selectCluster(hit.clusterId, isCtrl);
			m_ctx.shiftAnchorItem = {HierarchyItemType::Cluster, hit.clusterId};
			m_ctx.hasShiftAnchor = true;
			return;
		}

		if (hit.kind == WorldPickResult::Kind::Entity)
		{
			if (!isCtrl && m_ctx.isEntitySelected(hit.entity))
			{
				m_ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(hit.entity)};
				m_ctx.hasShiftAnchor = true;
				return;
			}
			selectEntity(hit.entity, isCtrl);
			m_ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(hit.entity)};
			m_ctx.hasShiftAnchor = true;
			return;
		}

		if (!isCtrl)
		{
			deselectAll();
		}
	}

	void SceneOperations::selectEntity(Entity e, bool multiSelect)
	{
		if (e == INVALID_ENTITY)
		{
			if (!multiSelect)
			{
				deselectAll();
			}
			return;
		}

		if (multiSelect)
		{
			m_ctx.clearSelectedAsset();
			if (m_ctx.selectedGroupId != 0)
			{
				if (const auto* g = m_ctx.findGroup(m_ctx.selectedGroupId))
				{
					for (Entity ge : g->entities)
					{
						m_ctx.selectedEntities.insert(ge);
					}
					for (uint32_t gc : g->clusterIds)
					{
						m_ctx.selectedClusterIds.insert(gc);
					}
				}
				m_ctx.selectedGroupId = 0;
			}
			if (m_ctx.selectedEntities.count(e))
			{
				m_ctx.selectedEntities.erase(e);
				if (m_ctx.selectedEntity == e)
				{
					m_ctx.selectedEntity =
						m_ctx.selectedEntities.empty() ? INVALID_ENTITY : *m_ctx.selectedEntities.begin();
				}
			}
			else
			{
				m_ctx.selectedEntities.insert(e);
				m_ctx.selectedEntity = e;
			}
		}
		else
		{
			m_ctx.clearSelectedAsset();
			m_ctx.selectedClusterIds.clear();
			m_ctx.selectedClusterId = 0;
			m_ctx.selectedGroupId = 0;
			m_ctx.selectedEntities.clear();
			m_ctx.selectedEntities.insert(e);
			m_ctx.selectedEntity = e;
		}
	}

	void SceneOperations::selectCluster(uint32_t cId, bool multiSelect)
	{
		if (cId == 0)
		{
			if (!multiSelect)
			{
				deselectAll();
			}
			return;
		}

		if (multiSelect)
		{
			m_ctx.clearSelectedAsset();
			if (m_ctx.selectedGroupId != 0)
			{
				if (const auto* g = m_ctx.findGroup(m_ctx.selectedGroupId))
				{
					for (Entity ge : g->entities)
					{
						m_ctx.selectedEntities.insert(ge);
					}
					for (uint32_t gc : g->clusterIds)
					{
						m_ctx.selectedClusterIds.insert(gc);
					}
				}
				m_ctx.selectedGroupId = 0;
			}
			if (m_ctx.selectedClusterIds.count(cId))
			{
				m_ctx.selectedClusterIds.erase(cId);
				if (m_ctx.selectedClusterId == cId)
				{
					m_ctx.selectedClusterId = m_ctx.selectedClusterIds.empty() ? 0 : *m_ctx.selectedClusterIds.begin();
				}
			}
			else
			{
				m_ctx.selectedClusterIds.insert(cId);
				m_ctx.selectedClusterId = cId;
				auto* c = m_ctx.services->clusters().getById(cId);
				if (c)
				{
					for (Entity member : c->entities)
					{
						m_ctx.selectedEntities.erase(member);
					}
					if (m_ctx.selectedEntity != INVALID_ENTITY && !m_ctx.selectedEntities.count(m_ctx.selectedEntity))
					{
						m_ctx.selectedEntity =
							m_ctx.selectedEntities.empty() ? INVALID_ENTITY : *m_ctx.selectedEntities.begin();
					}
				}
			}
		}
		else
		{
			m_ctx.clearSelectedAsset();
			m_ctx.selectedEntities.clear();
			m_ctx.selectedEntity = INVALID_ENTITY;
			m_ctx.selectedGroupId = 0;
			m_ctx.selectedClusterIds.clear();
			m_ctx.selectedClusterIds.insert(cId);
			m_ctx.selectedClusterId = cId;
		}
	}

	void SceneOperations::selectGroup(uint32_t gId)
	{
		deselectAll();
		m_ctx.selectedGroupId = gId;
	}

	void SceneOperations::selectItem(const HierarchyItem& item, bool multiSelect)
	{
		if (item.type == HierarchyItemType::Entity)
		{
			selectEntity(static_cast<Entity>(item.id), multiSelect);
		}
		else if (item.type == HierarchyItemType::Cluster)
		{
			selectCluster(item.id, multiSelect);
		}
		else if (item.type == HierarchyItemType::Group)
		{
			selectGroup(item.id);
		}
	}

	void SceneOperations::handleHierarchyItemClick(const HierarchyItem& item)
	{
		bool isShift = ImGui::GetIO().KeyShift;
		bool isCtrl = ImGui::GetIO().KeyCtrl;

		if (isShift && m_ctx.hasShiftAnchor)
		{
			// Shift-click range selection!
			m_ctx.pendingShiftTarget = item;
			m_ctx.pendingShiftIsCtrl = isCtrl;
			m_ctx.hasPendingShift = true;
		}
		else if (isCtrl)
		{
			selectItem(item, true);
			m_ctx.shiftAnchorItem = item;
			m_ctx.hasShiftAnchor = true;
		}
		else
		{
			selectItem(item, false);
			m_ctx.shiftAnchorItem = item;
			m_ctx.hasShiftAnchor = true;
		}
	}

	void SceneOperations::applyRangeSelection(const HierarchyItem& fromItem, const HierarchyItem& toItem,
											  bool keepExistingSelection)
	{
		int idxA = -1;
		int idxB = -1;

		for (int i = 0; i < static_cast<int>(m_ctx.visibleHierarchyItems.size()); ++i)
		{
			if (m_ctx.visibleHierarchyItems[i] == fromItem)
				idxA = i;
			if (m_ctx.visibleHierarchyItems[i] == toItem)
				idxB = i;
		}

		if (idxA == -1 || idxB == -1)
		{
			selectItem(toItem, keepExistingSelection);
			m_ctx.shiftAnchorItem = toItem;
			m_ctx.hasShiftAnchor = true;
			return;
		}

		if (!keepExistingSelection)
		{
			deselectAll();
		}

		int startIdx = std::min(idxA, idxB);
		int endIdx = std::max(idxA, idxB);

		// Pre-gather any clusters in range to avoid double-selecting their member entities
		std::unordered_set<uint32_t> clustersInRange;
		for (int i = startIdx; i <= endIdx; ++i)
		{
			if (m_ctx.visibleHierarchyItems[i].type == HierarchyItemType::Cluster)
			{
				clustersInRange.insert(m_ctx.visibleHierarchyItems[i].id);
			}
		}

		for (int i = startIdx; i <= endIdx; ++i)
		{
			const auto& item = m_ctx.visibleHierarchyItems[i];
			if (item.type == HierarchyItemType::Entity)
			{
				Entity e = static_cast<Entity>(item.id);
				auto* c = m_ctx.services->clusters().getClusterForEntity(e);
				if (c && clustersInRange.count(c->id))
				{
					continue; // Parent cluster is already selected in range
				}
				m_ctx.selectedEntities.insert(e);
				m_ctx.selectedEntity = e;
			}
			else if (item.type == HierarchyItemType::Cluster)
			{
				m_ctx.selectedClusterIds.insert(item.id);
				m_ctx.selectedClusterId = item.id;
				auto* c = m_ctx.services->clusters().getById(item.id);
				if (c)
				{
					for (Entity member : c->entities)
					{
						m_ctx.selectedEntities.erase(member);
					}
				}
			}
			else if (item.type == HierarchyItemType::Group)
			{
				auto* g = findGroup(item.id);
				if (g)
				{
					for (Entity e : g->entities)
						m_ctx.selectedEntities.insert(e);
					for (uint32_t cId : g->clusterIds)
						m_ctx.selectedClusterIds.insert(cId);
				}
			}
		}

		// Keep shiftAnchorItem unchanged so subsequent Shift-clicks adjust the range!
		m_ctx.hasShiftAnchor = true;
	}

	void SceneOperations::deselectAll()
	{
		m_ctx.deselectAll();
	}

} // namespace WeirdEngine::Tools::SceneEd

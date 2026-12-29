#pragma once

#include <cmath>

#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/vec.h"
#include "weird-renderer/components/Shape.h"

namespace WeirdEngine::ShapeBindingSystem
{
	inline void update(Registry& registry)
	{
		auto bindingArray = registry.getComponentArray<ShapeParamBindings>();
		if (!bindingArray || bindingArray->getSize() == 0)
		{
			return;
		}

		bool hasShapeParamBindings = false;

		// Pass 1: Evaluate all Transform-sourced bindings first so shape-to-shape bindings see up-to-date values.
		registry.forEach<Shape, ShapeParamBindings>(
			[&](Entity entity, Shape& shape, const ShapeParamBindings& bindings)
			{
				if (!registry.isEntityAlive(entity))
				{
					return;
				}
				bool changed = false;

				for (size_t i = 0; i < ShapeParamBindings::MAX_SLOTS; ++i)
				{
					const ShapeParamBinding& b = bindings.slots[i];
					if (b.source == ShapeParamBindingSource::None)
					{
						continue;
					}
					if (bindingUsesShapeParam(b.source))
					{
						hasShapeParamBindings = true;
						continue;
					}

					const Entity entA = (b.entityA == INVALID_ENTITY) ? entity : b.entityA;
					if (!registry.isEntityAlive(entA) || !registry.hasComponent<Transform>(entA))
					{
						continue;
					}
					const auto& tA = registry.getComponent<Transform>(entA);

					float value = 0.0f;
					bool valid = false;

					if (bindingUsesEntityB(b.source))
					{
						const Entity entB = (b.entityB == INVALID_ENTITY) ? entity : b.entityB;
						if (!registry.isEntityAlive(entB) || !registry.hasComponent<Transform>(entB))
						{
							continue;
						}
						const auto& tB = registry.getComponent<Transform>(entB);
						const vec2 a(tA.position.x, tA.position.y);
						const vec2 bb(tB.position.x, tB.position.y);
						const vec2 d = bb - a;
						const float lenSq = d.x * d.x + d.y * d.y;

						switch (b.source)
						{
							case ShapeParamBindingSource::MidPosX:
								value = (a.x + d.x * b.scale) + b.offset;
								valid = true;
								break;
							case ShapeParamBindingSource::MidPosY:
								value = (a.y + d.y * b.scale) + b.offset;
								valid = true;
								break;
							case ShapeParamBindingSource::Distance:
								value = std::sqrt(lenSq) * b.scale + b.offset;
								valid = true;
								break;
							case ShapeParamBindingSource::LocalPosX:
							case ShapeParamBindingSource::LocalPosY:
							case ShapeParamBindingSource::AngleFromRight:
							case ShapeParamBindingSource::AngleFromUp:
							{
								if (lenSq <= 1e-10f)
								{
									continue;
								}
								const float invLen = 1.0f / std::sqrt(lenSq);
								const vec2 right = d * invLen;
								const vec2 up(-right.y, right.x);
								if (b.source == ShapeParamBindingSource::LocalPosX)
								{
									value = a.x + right.x * b.offset + up.x * b.offsetY;
								}
								else if (b.source == ShapeParamBindingSource::LocalPosY)
								{
									value = a.y + right.y * b.offset + up.y * b.offsetY;
								}
								else if (b.source == ShapeParamBindingSource::AngleFromRight)
								{
									// SDF rotate(p, angle) rotates sample point CCW, so the rendered shape rotates CW.
									value = -std::atan2(d.y, d.x) * b.scale + b.offset;
								}
								else
								{
									// Aligns local +Y along (A -> B): -atan2(d.y, d.x) + pi/2 == atan2(d.x, d.y).
									value = std::atan2(d.x, d.y) * b.scale + b.offset;
								}
								valid = true;
								break;
							}
							default:
								break;
						}
					}
					else
					{
						switch (b.source)
						{
							case ShapeParamBindingSource::PosX:
								value = tA.position.x * b.scale + b.offset;
								valid = true;
								break;
							case ShapeParamBindingSource::PosY:
								value = tA.position.y * b.scale + b.offset;
								valid = true;
								break;
							case ShapeParamBindingSource::PosZ:
								value = tA.position.z * b.scale + b.offset;
								valid = true;
								break;
							case ShapeParamBindingSource::RotZ:
								value = tA.rotation.z * b.scale + b.offset;
								valid = true;
								break;
							default:
								break;
						}
					}

					if (!valid || !std::isfinite(value))
					{
						continue;
					}

					if (std::abs(shape.parameters[i] - value) > 1e-6f)
					{
						shape.parameters[i] = value;
						changed = true;
					}
				}

				// Visual-only shapes pack directly from Shape::parameters each render frame, so we only
				// dirty collidable shapes to avoid unnecessary Simulation2D::updateShape() lock traffic.
				if (changed && shape.hasCollisions)
				{
					registry.setComponentDirty(shape);
				}
			});

		if (!hasShapeParamBindings)
		{
			return;
		}

		// Pass 2: Evaluate ShapeParam bindings with a bounded fixed-point loop so chained bindings
		// (Transform -> Shape A -> Shape B -> Shape C) settle in the same frame regardless of entity order,
		// while cycles are detected and skipped cleanly without drift or dirty-flooding.
		constexpr int MAX_SHAPE_PARAM_PASSES = 8;
		constexpr int MAX_CYCLE_HOPS = 16;
		for (int pass = 0; pass < MAX_SHAPE_PARAM_PASSES; ++pass)
		{
			bool anyPassChanged = false;

			registry.forEach<Shape, ShapeParamBindings>(
				[&](Entity entity, Shape& shape, const ShapeParamBindings& bindings)
				{
					if (!registry.isEntityAlive(entity))
					{
						return;
					}
					bool changed = false;

					for (size_t i = 0; i < ShapeParamBindings::MAX_SLOTS; ++i)
					{
						const ShapeParamBinding& b = bindings.slots[i];
						if (!bindingUsesShapeParam(b.source) || b.sourceParam >= ShapeParamBindings::MAX_SLOTS)
						{
							continue;
						}

						const Entity entA = (b.entityA == INVALID_ENTITY) ? entity : b.entityA;
						if (!registry.isEntityAlive(entA) || !registry.hasComponent<Shape>(entA))
						{
							continue;
						}

						// Walk the single-parent ShapeParam chain to reject 1-slot, multi-slot, and multi-entity
						// cycles without heap allocation.
						Entity curEnt = entA;
						uint8_t curSlot = b.sourceParam;
						bool inCycle = false;
						for (int hop = 0; hop < MAX_CYCLE_HOPS; ++hop)
						{
							if (curEnt == entity && curSlot == i)
							{
								inCycle = true;
								break;
							}
							if (!registry.isEntityAlive(curEnt) || !registry.hasComponent<ShapeParamBindings>(curEnt))
							{
								break;
							}
							const auto& curBind = registry.getComponent<ShapeParamBindings>(curEnt);
							const auto& next = curBind.slots[curSlot];
							if (!bindingUsesShapeParam(next.source) ||
								next.sourceParam >= ShapeParamBindings::MAX_SLOTS)
							{
								break;
							}
							curEnt = (next.entityA == INVALID_ENTITY) ? curEnt : next.entityA;
							curSlot = next.sourceParam;
						}
						if (inCycle)
						{
							continue;
						}

						const auto& srcShape = registry.getComponent<Shape>(entA);
						const float value = srcShape.parameters[b.sourceParam] * b.scale + b.offset;
						if (!std::isfinite(value))
						{
							continue;
						}

						if (std::abs(shape.parameters[i] - value) > 1e-6f)
						{
							shape.parameters[i] = value;
							changed = true;
							anyPassChanged = true;
						}
					}

					if (changed && shape.hasCollisions)
					{
						registry.setComponentDirty(shape);
					}
				});

			if (!anyPassChanged)
			{
				break;
			}
		}
	}

	inline void clearReferencesToEntity(Registry& registry, Entity target)
	{
		if (target == INVALID_ENTITY)
		{
			return;
		}
		auto bindingArray = registry.getComponentArray<ShapeParamBindings>();
		if (!bindingArray)
		{
			return;
		}
		for (size_t i = 0; i < bindingArray->getSize(); ++i)
		{
			auto& bindings = bindingArray->getDataAtIdx(i);
			if (bindings.clearReferencesTo(target))
			{
				bindingArray->setDirty(i, true);
			}
		}
	}
} // namespace WeirdEngine::ShapeBindingSystem

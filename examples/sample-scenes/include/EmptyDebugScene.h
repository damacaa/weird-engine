#pragma once

#include <random>

#include "GlobalSystems.h"
#include <weird-engine.h>

class EmptyDebugScene : public WeirdEngine::Scene2D
{
public:
	EmptyDebugScene()
	{
		addStartSystem(GlobalSystems::enableDebugOptionsSystem);
		addStartSystem(spawnStressTestSystem);
		addUpdateSystem(GlobalSystems::sceneControlSystem);
	}

private:
	static void spawnStressTestSystem(WeirdEngine::Registry& registry, WeirdEngine::ServiceProvider& services)
	{
		using namespace WeirdEngine;

		constexpr int kCols = 100;
		constexpr int kRows = 90; // 9,000 shapes
		constexpr int kDotCount = 900;
		constexpr float kHalfSize = 1.5f; // ~3x3 nominal size
		constexpr float kSpacing = 1.0f;
		constexpr float kPitch = kHalfSize * 2.0f + kSpacing;
		// Off by default: Simulation2D::internalUpdateShape() calls sortShapes() per insert
		// and Simulation2D::map() linearly scans all collidable shapes per dot.
		constexpr bool kEnableShapeCollisions = false;

		std::mt19937 rng(42);
		std::uniform_real_distribution<float> jitterDist(-0.6f, 0.6f);
		std::uniform_real_distribution<float> sizeDist(1.0f, 2.1f);
		std::uniform_real_distribution<float> angleDist(0.0f, 6.2831853f);
		std::uniform_real_distribution<float> smoothDist(0.6f, 2.0f);
		std::uniform_real_distribution<float> velDist(-5.0f, 5.0f);
		std::uniform_real_distribution<float> starSpeedDist(-3.0f, 3.0f);
		std::uniform_int_distribution<int> shapeTypeDist(0, 4);
		std::uniform_int_distribution<int> comboDist(0, 9);
		std::uniform_int_distribution<int> layerDist(0, 3);
		std::uniform_int_distribution<int> pointsDist(4, 9);

		const struct
		{
			const char* name;
			vec4 color;
			Pattern2D pattern;
			float scale;
		} kPalette[] = {
			{"stress_0", {0.25f, 0.72f, 0.90f, 1.0f}, Pattern2D::Checkers, 0.8f},
			{"stress_1", {0.95f, 0.58f, 0.25f, 1.0f}, Pattern2D::PerlinNoise, 0.6f},
			{"stress_2", {0.55f, 0.88f, 0.35f, 1.0f}, Pattern2D::Waves, 1.0f},
			{"stress_3", {0.85f, 0.32f, 0.58f, 1.0f}, Pattern2D::Gradient, 0.5f},
			{"stress_4", {0.65f, 0.45f, 0.95f, 1.0f}, Pattern2D::TopEdge, 1.0f},
			{"stress_5", {0.98f, 0.86f, 0.30f, 1.0f}, Pattern2D::None, 1.0f},
			{"stress_6", {0.20f, 0.90f, 0.72f, 1.0f}, Pattern2D::Checkers, 1.5f},
			{"stress_7", {0.92f, 0.35f, 0.30f, 1.0f}, Pattern2D::PerlinNoise, 1.2f},
		};
		constexpr size_t kMatCount = sizeof(kPalette) / sizeof(kPalette[0]);
		uint16_t matIds[kMatCount]{};
		for (size_t i = 0; i < kMatCount; ++i)
		{
			Material2D& mat = services.materials2D().createMaterial(kPalette[i].name);
			mat.color = kPalette[i].color;
			mat.pattern = kPalette[i].pattern;
			mat.patternScale = kPalette[i].scale;
			matIds[i] = mat.id;
		}

		const float halfSpanX = static_cast<float>(kCols - 1) * 0.5f * kPitch;
		const float halfSpanY = static_cast<float>(kRows - 1) * 0.5f * kPitch;

		int32_t order = 0;
		for (int row = 0; row < kRows; ++row)
		{
			const float baseY = static_cast<float>(row) * kPitch - halfSpanY;
			for (int col = 0; col < kCols; ++col)
			{
				const float baseX = static_cast<float>(col) * kPitch - halfSpanX;
				const float x = baseX + jitterDist(rng);
				const float y = baseY + jitterDist(rng);

				Entity entity = registry.createEntity();
				if (entity == INVALID_ENTITY)
				{
					return;
				}

				Shape& shape = registry.addComponent<Shape>(entity);
				shape.hasCollisions = kEnableShapeCollisions;
				shape.layer = static_cast<uint16_t>(layerDist(rng));
				shape.order = order++;
				shape.material = matIds[(row * 7 + col * 3) % kMatCount];

				const int comboRoll = comboDist(rng);
				if (row == 0 && col < 16)
				{
					shape.combination = CombinationType::Addition;
					shape.smoothFactor = 0.0f;
				}
				else if (comboRoll < 6)
				{
					shape.combination = CombinationType::SmoothAddition;
					shape.smoothFactor = smoothDist(rng);
				}
				else if (comboRoll < 8)
				{
					shape.combination = CombinationType::SmoothSubtraction;
					shape.smoothFactor = smoothDist(rng);
				}
				else
				{
					shape.combination = CombinationType::Addition;
					shape.smoothFactor = 0.0f;
				}

				const float w = sizeDist(rng);
				const float h = sizeDist(rng);
				const float angle = angleDist(rng);

				switch (shapeTypeDist(rng))
				{
					case 0: // Rounded rotated Box
						shape.distanceFieldId = DefaultShapes::Box;
						shape.parameters[DefaultShapes::Box::PosX] = x;
						shape.parameters[DefaultShapes::Box::PosY] = y;
						shape.parameters[DefaultShapes::Box::SizeX] = w;
						shape.parameters[DefaultShapes::Box::SizeY] = h;
						shape.parameters[DefaultShapes::Box::Radius] = 0.35f;
						shape.parameters[DefaultShapes::Box::Angle] = angle;
						break;
					case 1: // Rounded rotated Triangle
						shape.distanceFieldId = DefaultShapes::Triangle;
						shape.parameters[DefaultShapes::Triangle::PosX] = x;
						shape.parameters[DefaultShapes::Triangle::PosY] = y;
						shape.parameters[DefaultShapes::Triangle::Width] = w * 1.8f;
						shape.parameters[DefaultShapes::Triangle::Height] = h * 1.8f;
						shape.parameters[DefaultShapes::Triangle::Radius] = 0.25f;
						shape.parameters[DefaultShapes::Triangle::Angle] = angle;
						break;
					case 2: // Rotated Ramp
						shape.distanceFieldId = DefaultShapes::Ramp;
						shape.parameters[DefaultShapes::Ramp::PosX] = x;
						shape.parameters[DefaultShapes::Ramp::PosY] = y;
						shape.parameters[DefaultShapes::Ramp::Width] = w;
						shape.parameters[DefaultShapes::Ramp::Height] = h;
						shape.parameters[DefaultShapes::Ramp::Skew] = jitterDist(rng);
						shape.parameters[DefaultShapes::Ramp::Angle] = angle;
						break;
					case 3: // Animated Star
						shape.distanceFieldId = DefaultShapes::Star;
						shape.parameters[DefaultShapes::Star::PosX] = x;
						shape.parameters[DefaultShapes::Star::PosY] = y;
						shape.parameters[DefaultShapes::Star::Radius] = w;
						shape.parameters[DefaultShapes::Star::Displacement] = 0.35f;
						shape.parameters[DefaultShapes::Star::Points] = static_cast<float>(pointsDist(rng));
						shape.parameters[DefaultShapes::Star::Speed] = starSpeedDist(rng);
						break;
					default: // Circle
						shape.distanceFieldId = DefaultShapes::Circle;
						shape.parameters[DefaultShapes::Circle::PosX] = x;
						shape.parameters[DefaultShapes::Circle::PosY] = y;
						shape.parameters[DefaultShapes::Circle::Radius] = w;
						break;
				}
			}
		}

		std::uniform_real_distribution<float> dotPosX(-halfSpanX, halfSpanX);
		std::uniform_real_distribution<float> dotPosY(-halfSpanY, halfSpanY);
		for (int i = 0; i < kDotCount; ++i)
		{
			Entity entity = registry.createEntity();
			if (entity == INVALID_ENTITY)
			{
				return;
			}

			Transform& t = registry.addComponent<Transform>(entity);
			t.position = vec3(dotPosX(rng), dotPosY(rng), 0.0f);
			registry.setComponentDirty(t);

			Dot& dot = registry.addComponent<Dot>(entity);
			dot.isStatic = false;
			dot.materialId = matIds[i % kMatCount];

			RigidBody2D& rb = registry.addComponent<RigidBody2D>(entity);
			rb.type = BodyType::Dynamic;
			rb.velocity = vec2(velDist(rng), velDist(rng));
			rb.enableCollision = true;
			rb.enableShapeCollision = true;
		}
	}
};

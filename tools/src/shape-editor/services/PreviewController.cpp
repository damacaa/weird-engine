#include "shape-editor/services/PreviewController.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "weird-renderer/core/Display.h"
#include <imgui.h>
#include <imgui_internal.h>

namespace WeirdEngine::Tools::ShapeEd
{
	void PreviewController::initMaterials(ServiceProvider& services)
	{
		// Set neutral dark gray background for the 2D scene
		auto& bg = services.render().getBackground();
		bg.type = BackgroundType::Solid;
		bg.primaryColor = glm::vec4(0.08f, 0.08f, 0.08f, 1.0f);

		// Define material 0 with default light blue accent color (UI Shape / Audio preview)
		auto& mat0 = services.materials2D().get(0);
		mat0.name = "sdf_preview";
		mat0.color = glm::vec4(0.15f, 0.85f, 0.95f, 1.0f);

		// Define material 1 with distinct warm amber accent color (World Shape preview)
		auto& mat1 = services.materials2D().getOrCreate("world_preview");
		mat1.color = glm::vec4(1.0f, 0.58f, 0.16f, 1.0f);

		// Define material 2 for spawned physics dots (bright warm yellow/white)
		auto& matDot = services.materials2D().getOrCreate("preview_dot");
		matDot.color = glm::vec4(1.0f, 0.92f, 0.35f, 1.0f);
		m_dotMaterialId = matDot.id;
	}

	void PreviewController::initCamera(Registry& registry, ServiceProvider& services)
	{
		Entity mainCam = services.names().getEntityByName("mainCamera");
		if (mainCam < MAX_ENTITIES && registry.hasComponent<Transform>(mainCam))
		{
			auto& t = registry.getComponent<Transform>(mainCam);
			t.position.z = m_cameraZoom;
			if (registry.hasComponent<FlyMovement2D>(mainCam))
			{
				auto& fly = registry.getComponent<FlyMovement2D>(mainCam);
				fly.targetPosition = t.position;
			}
		}
	}

	void PreviewController::updateCameraPosition(ServiceProvider& services, int winW, int winH, glm::vec2 targetCenter)
	{
		float uvCenterX = ((2.0f * targetCenter.x / static_cast<float>(winW)) - 1.0f) *
						  (static_cast<float>(winW) / static_cast<float>(winH));
		float uvCenterY = (2.0f * targetCenter.y / static_cast<float>(winH)) - 1.0f;

		Entity mainCam = services.names().getEntityByName("mainCamera");
		if (mainCam < MAX_ENTITIES && services.registry().hasComponent<Transform>(mainCam))
		{
			auto& t = services.registry().getComponent<Transform>(mainCam);
			float zoom = m_cameraZoom > 0.0f ? m_cameraZoom : kDefaultCameraDistance;
			glm::vec3 desiredPos(-zoom * uvCenterX, -zoom * uvCenterY, zoom);

			if (m_previewMode == PreviewMode::UIShape)
			{
				desiredPos.x += 100000.0f;
				desiredPos.y += 100000.0f;
			}

			if (glm::distance(t.position, desiredPos) > 0.001f)
			{
				t.position = desiredPos;
				services.registry().setComponentDirty(t);
			}
			if (services.registry().hasComponent<FlyMovement2D>(mainCam))
			{
				auto& fly = services.registry().getComponent<FlyMovement2D>(mainCam);
				fly.targetPosition = desiredPos;
			}
		}
	}

	void PreviewController::syncPreviewShape(Registry& registry, ServiceProvider& services, const Expr& expr,
											 const std::array<float, 8>& params)
	{
		int winW = WeirdRenderer::Display::width > 0 ? WeirdRenderer::Display::width : 1280;
		int winH = WeirdRenderer::Display::height > 0 ? WeirdRenderer::Display::height : 800;
		float menuH = 24.0f;
		float contentH = static_cast<float>(winH) - menuH;
		float inspectorWidth = 360.0f;
		float previewHeight = std::min(360.0f, std::max(240.0f, contentH * 0.40f));
		glm::vec2 targetCenter(static_cast<float>(winW) - inspectorWidth * 0.5f, previewHeight * 0.5f);
		m_lastPreviewTargetCenter = targetCenter;

		updateCameraPosition(services, winW, winH, targetCenter);

		// 1. World Shape (Shape component on separate entity with Material 1)
		std::shared_ptr<IMathExpression> worldExpr = expr.node;

		if (m_worldEntity != INVALID_ENTITY && registry.hasComponent<Shape>(m_worldEntity))
		{
			registry.destroyEntity(m_worldEntity);
			m_worldEntity = INVALID_ENTITY;
		}

		ShapeId worldShapeId = services.shapes().registerSDF(worldExpr ? worldExpr : Expr(0.0f).node);
		auto& mat1 = services.materials2D().getOrCreate("world_preview");
		ShapeConfig worldConfig;
		worldConfig.shapeId = worldShapeId;
		worldConfig.material = mat1;
		worldConfig.combination = CombinationType::Addition;
		worldConfig.hasCollision = true;
		worldConfig.layer = 0;
		std::copy_n(params.data(), 8, worldConfig.variables.data);

		m_worldEntity = services.shapes().addShape(worldConfig);
		if (m_worldEntity != INVALID_ENTITY && registry.hasComponent<Shape>(m_worldEntity))
		{
			auto& cs = registry.getComponent<Shape>(m_worldEntity);
			cs.smoothFactor = 0.0f;
			cs.material = mat1.id;
			std::copy_n(params.data(), 8, cs.parameters);
			registry.setComponentDirty(cs);
		}

		services.render().forceShaderRefresh();
		services.audio().resampleShape();
	}

	void PreviewController::syncParameters(ServiceProvider& services, const std::array<float, 8>& params)
	{
		// 1. Update World Shape parameters
		if (m_worldEntity != INVALID_ENTITY && services.registry().hasComponent<Shape>(m_worldEntity))
		{
			auto& cs = services.registry().getComponent<Shape>(m_worldEntity);
			std::copy_n(params.data(), 8, cs.parameters);
			services.registry().setComponentDirty(cs);
		}

		// 2. Update UI Shape parameters
		if (m_previewEntity != INVALID_ENTITY && services.registry().hasComponent<UIShape>(m_previewEntity))
		{
			auto& uiShape = services.registry().getComponent<UIShape>(m_previewEntity);
			std::copy_n(params.data(), 8, uiShape.parameters);
			services.registry().setComponentDirty(uiShape);
		}

		services.audio().resampleShape();
	}

	void PreviewController::update(Registry& registry, ServiceProvider& services)
	{
		if (m_previewMode != PreviewMode::WorldShape)
			return;

		int winW = WeirdRenderer::Display::width > 0 ? WeirdRenderer::Display::width : 1280;
		int winH = WeirdRenderer::Display::height > 0 ? WeirdRenderer::Display::height : 800;
		float menuH = 24.0f;
		float contentH = static_cast<float>(winH) - menuH;
		float inspectorWidth = 360.0f;
		float canvasWidth = static_cast<float>(winW) - inspectorWidth;
		float previewHeight = std::min(360.0f, std::max(240.0f, contentH * 0.40f));
		float inspectorHeight = contentH - previewHeight;

		float gapMinX = canvasWidth;
		float gapMaxX = static_cast<float>(winW);
		float gapMinY = menuH + inspectorHeight;
		float gapMaxY = static_cast<float>(winH);

		Entity mainCam = services.names().getEntityByName("mainCamera");
		if (mainCam == INVALID_ENTITY || !registry.hasComponent<Transform>(mainCam))
			return;

		auto& camTransform = registry.getComponent<Transform>(mainCam);

		// 1. Mouse wheel zoom
		float mouseScreenX = services.input().getMouseX();
		float mouseCameraY = services.input().getMouseY(); // Display::height - rawSDL_Y
		float mouseTopLeftY = static_cast<float>(winH) - mouseCameraY;

		bool isInPreviewGap = (mouseScreenX >= gapMinX && mouseScreenX <= gapMaxX && mouseTopLeftY >= gapMinY &&
							   mouseTopLeftY <= gapMaxY);

		// Only exclude the selector window's actual rectangle. The root window has a hit-test hole
		// over the whole gap, so ImGui does not report the gap as hovered; but clicks on the
		// selector itself must not spawn shapes.
		bool isInPreviewSelector = false;
		if (const ImGuiWindow* selectorWindow = ImGui::FindWindowByName("##PreviewModeSelector"))
		{
			const ImVec2 selectorMin = selectorWindow->Pos;
			const ImVec2 selectorMax(selectorWindow->Pos.x + selectorWindow->Size.x,
									 selectorWindow->Pos.y + selectorWindow->Size.y);
			isInPreviewSelector = mouseScreenX >= selectorMin.x && mouseScreenX <= selectorMax.x &&
								  mouseTopLeftY >= selectorMin.y && mouseTopLeftY <= selectorMax.y;
		}
		bool isHoveredInGap = isInPreviewGap && !isInPreviewSelector;

		if (isHoveredInGap)
		{
			float wheelDelta = 0.0f;
			if (services.input().getMouseButtonDown(Input::WheelUp))
				wheelDelta += 1.0f;
			if (services.input().getMouseButtonDown(Input::WheelDown))
				wheelDelta -= 1.0f;

			const ImGuiIO& io = ImGui::GetIO();
			if (wheelDelta == 0.0f && std::abs(io.MouseWheel) > 0.01f)
			{
				wheelDelta = io.MouseWheel;
			}

			if (wheelDelta != 0.0f)
			{
				float zoomFactor = (wheelDelta > 0.0f) ? 0.90f : 1.10f;
				m_cameraZoom = std::clamp(m_cameraZoom * zoomFactor, kMinCameraDistance, kMaxCameraDistance);
				glm::vec2 targetCenter(static_cast<float>(winW) - inspectorWidth * 0.5f, previewHeight * 0.5f);
				updateCameraPosition(services, winW, winH, targetCenter);
			}
		}

		// 2. Mouse spawning: check left click
		bool isLeftDown =
			services.input().getMouseButton(Input::LeftClick) || ImGui::IsMouseDown(ImGuiMouseButton_Left);

		if (isLeftDown && isHoveredInGap)
		{
			float spawnInterval = 0.05f;
			spawnInterval = std::clamp(spawnInterval, 0.03f, 0.5f);

			if (services.time().time() - m_lastSpawnTime >= spawnInterval)
			{
				m_lastSpawnTime = services.time().time();

				glm::vec2 mousePosForCam(mouseScreenX + std::sin(services.time().time()) * 10.0f,
										 static_cast<float>(winH) - gapMinY);
				glm::vec2 worldPos = ECS::Camera::screenPositionToWorldPosition2D(camTransform, mousePosForCam);

				int numDotsToSpawn = 10;
				for (size_t i = 0; i < numDotsToSpawn; i++)
				{
					if (m_spawnedDots.size() >= 3000)
					{
						break;
					}

					Entity dotEntity = registry.createEntity();
					auto& t = registry.addComponent<Transform>(dotEntity);

					t.position = glm::vec3(worldPos.x + i - (0.5f * numDotsToSpawn), worldPos.y, 0.0f);

					auto& dot = registry.addComponent<Dot>(dotEntity);
					dot.materialId = m_dotMaterialId;

					auto& rb = registry.addComponent<RigidBody2D>(dotEntity);
					rb.velocity = glm::vec2(0.0f, -30.0f);

					m_spawnedDots.push_back(dotEntity);
				}
			}
		}

		// 3. Destroy dots that leave the preview window
		float margin = 20.0f;
		for (size_t i = 0; i < m_spawnedDots.size();)
		{
			Entity e = m_spawnedDots[i];
			if (!registry.hasComponent<Transform>(e))
			{
				m_spawnedDots[i] = m_spawnedDots.back();
				m_spawnedDots.pop_back();
				continue;
			}

			auto& t = registry.getComponent<Transform>(e);
			glm::vec2 screenPos =
				ECS::Camera::worldPosition2DToScreenPosition(camTransform, glm::vec2(t.position.x, t.position.y));
			float screenTopLeftY = static_cast<float>(winH) - screenPos.y;

			bool outOfBounds = (screenPos.x < (gapMinX - margin)) || (screenPos.x > (gapMaxX + margin)) ||
							   (screenTopLeftY < (gapMinY - margin)) || (screenTopLeftY > (gapMaxY + margin));

			if (outOfBounds)
			{
				registry.destroyEntity(e);
				m_spawnedDots[i] = m_spawnedDots.back();
				m_spawnedDots.pop_back();
			}
			else
			{
				++i;
			}
		}
	}

	void PreviewController::clearSpawnedDots(Registry& registry)
	{
		for (Entity e : m_spawnedDots)
		{
			if (e != INVALID_ENTITY && registry.hasComponent<Transform>(e))
			{
				registry.destroyEntity(e);
			}
		}
		m_spawnedDots.clear();
	}

	void PreviewController::destroyEntities(Registry& registry)
	{
		clearSpawnedDots(registry);
		if (m_worldEntity != INVALID_ENTITY && registry.hasComponent<Shape>(m_worldEntity))
		{
			registry.destroyEntity(m_worldEntity);
			m_worldEntity = INVALID_ENTITY;
		}
	}

	PreviewMode PreviewController::getPreviewMode() const
	{
		return m_previewMode;
	}

	void PreviewController::setPreviewMode(Registry& registry, ServiceProvider& services, PreviewMode mode,
										   const Expr& expr, const std::array<float, 8>& params)
	{
		m_previewMode = mode;
		syncPreviewShape(registry, services, expr, params);
	}

	void PreviewController::setInitialPreviewState(PreviewMode mode, float zoom)
	{
		m_previewMode = mode;
		setCameraZoom(zoom);
	}

	float PreviewController::getCameraZoom() const
	{
		return m_cameraZoom;
	}

	void PreviewController::setCameraZoom(float zoom)
	{
		m_cameraZoom = std::clamp(zoom, kMinCameraDistance, kMaxCameraDistance);
	}

	void PreviewController::fitZoomToShape(const Expr& expr, const std::array<float, 8>& params)
	{
		const int winW = WeirdRenderer::Display::width > 0 ? WeirdRenderer::Display::width : 1280;
		const int winH = WeirdRenderer::Display::height > 0 ? WeirdRenderer::Display::height : 800;
		constexpr float menuH = 24.0f;
		const float contentH = static_cast<float>(winH) - menuH;
		constexpr float inspectorWidth = 360.0f;
		const float previewHeight = std::min(360.0f, std::max(240.0f, contentH * 0.40f));

		float evalParams[12]{};
		std::copy_n(params.data(), 8, evalParams);
		evalParams[SystemParams::TIME] = 0.0f;
		evalParams[SystemParams::AUDIO_VOLUME] = 0.0f;

		float halfW = 0.0f;
		float halfH = 0.0f;
		bool hasBounds = false;

		// 1. Try analytical Bounds2DExpr first
		if (expr.bounds && !expr.bounds->isUnbounded)
		{
			glm::vec2 bMin(0.0f);
			glm::vec2 bMax(0.0f);
			expr.bounds->evaluate(evalParams, bMin, bMax);
			if (std::isfinite(bMin.x) && std::isfinite(bMin.y) && std::isfinite(bMax.x) && std::isfinite(bMax.y) &&
				bMax.x > bMin.x && bMax.y > bMin.y && (bMax.x - bMin.x) < 1e5f && (bMax.y - bMin.y) < 1e5f)
			{
				halfW = (std::max)(std::abs(bMin.x), std::abs(bMax.x));
				halfH = (std::max)(std::abs(bMin.y), std::abs(bMax.y));
				hasBounds = (halfW > 1e-3f || halfH > 1e-3f);
			}
		}

		// 2. Fallback: lightweight CPU SDF radial probe (12 radii x 16 angles)
		if (!hasBounds && expr.node != nullptr)
		{
			auto evalAt = [&](float px, float py) -> float
			{
				evalParams[SystemParams::POINT_X] = px;
				evalParams[SystemParams::POINT_Y] = py;
				return expr.node->getValue(evalParams);
			};

			float maxAbsX = 0.0f;
			float maxAbsY = 0.0f;
			bool hitInside = false;

			const float d0 = evalAt(0.0f, 0.0f);
			if (std::isfinite(d0) && d0 < 0.0f)
			{
				const float r0 = -d0;
				maxAbsX = (std::max)(maxAbsX, r0);
				maxAbsY = (std::max)(maxAbsY, r0);
				hitInside = true;
			}

			constexpr float kRadii[] = {0.25f, 0.5f,  1.0f,	 2.0f,	 4.0f,	 8.0f,
										16.0f, 32.0f, 64.0f, 128.0f, 256.0f, 512.0f};
			constexpr int kAngleSteps = 16;
			constexpr float kTwoPi = 6.28318530718f;
			for (float radius : kRadii)
			{
				for (int a = 0; a < kAngleSteps; ++a)
				{
					const float theta = kTwoPi * (static_cast<float>(a) / static_cast<float>(kAngleSteps));
					const float px = std::cos(theta) * radius;
					const float py = std::sin(theta) * radius;
					const float d = evalAt(px, py);
					if (std::isfinite(d) && d <= 0.0f)
					{
						maxAbsX = (std::max)(maxAbsX, std::abs(px));
						maxAbsY = (std::max)(maxAbsY, std::abs(py));
						hitInside = true;
					}
				}
			}

			if (hitInside && (maxAbsX > 1e-3f || maxAbsY > 1e-3f))
			{
				halfW = maxAbsX * 1.15f;
				halfH = maxAbsY * 1.15f;
				hasBounds = true;
			}
		}

		if (hasBounds)
		{
			constexpr float kFillRatio = 0.65f;
			const float zoomX = (halfW / kFillRatio) * (static_cast<float>(winH) / inspectorWidth);
			const float zoomY = (halfH / kFillRatio) * (static_cast<float>(winH) / previewHeight);
			setCameraZoom((std::max)(zoomX, zoomY));
		}
		else
		{
			setCameraZoom(kDefaultCameraDistance);
		}
	}
} // namespace WeirdEngine::Tools::ShapeEd

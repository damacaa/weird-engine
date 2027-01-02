#pragma once

#include <algorithm>
#include <cmath>
#include <imgui.h>

#include "weird-engine/components/Transform.h"
#include "weird-engine/ecs/Registry.h"
#include "weird-engine/services/ServiceProvider.h"
#include "weird-engine/vec.h"

namespace WeirdEngine::Tools::Shared
{
	inline constexpr float kWasdCameraMaxDelta = 0.05f;
	inline constexpr float kWasdViewportSpeedScale = 1.25f;
	inline constexpr float kWasdNodeGraphSpeedPx = 600.0f;

	inline vec2 computeWasdMoveDirection(bool up, bool down, bool left, bool right)
	{
		vec2 dir(0.0f, 0.0f);
		if (up)
		{
			dir.y += 1.0f;
		}
		if (down)
		{
			dir.y -= 1.0f;
		}
		if (left)
		{
			dir.x -= 1.0f;
		}
		if (right)
		{
			dir.x += 1.0f;
		}

		const float lenSq = dir.x * dir.x + dir.y * dir.y;
		if (lenSq > 1.0f)
		{
			const float invLen = 1.0f / std::sqrt(lenSq);
			dir.x *= invLen;
			dir.y *= invLen;
		}
		return dir;
	}

	inline bool isEditorWasdBlockedByImGui(const ImGuiIO& io)
	{
		return io.WantCaptureKeyboard || io.WantTextInput || ImGui::IsAnyItemActive() || io.KeyCtrl || io.KeyAlt ||
			   io.KeySuper;
	}

	inline bool applyWasdCameraMovement2D(Registry& registry, ServiceProvider& services,
										  float speedScale = kWasdViewportSpeedScale)
	{
		const ImGuiIO& io = ImGui::GetIO();
		const auto& input = services.input();
		if (isEditorWasdBlockedByImGui(io) || input.getKey(Input::LeftCtrl) || input.getKey(Input::LeftAlt))
		{
			return false;
		}

		const Entity camEntity = services.render().getCameraEntity();
		if (camEntity == INVALID_ENTITY || !registry.hasComponent<Transform>(camEntity))
		{
			return false;
		}

		const vec2 dir = computeWasdMoveDirection(input.getKey(Input::W), input.getKey(Input::S),
												  input.getKey(Input::A), input.getKey(Input::D));
		if (dir.x == 0.0f && dir.y == 0.0f)
		{
			return false;
		}

		const float dt = (std::clamp)(services.time().deltaTime(), 0.0f, kWasdCameraMaxDelta);
		if (dt <= 0.0f)
		{
			return false;
		}

		auto& cam = registry.getComponent<Transform>(camEntity);
		const float step = std::abs(cam.position.z) * speedScale * dt;
		if (step <= 0.0f)
		{
			return false;
		}

		cam.position.x += dir.x * step;
		cam.position.y += dir.y * step;
		registry.setComponentDirty(cam);
		return true;
	}

	inline ImVec2 computeWasdCanvasPanDelta(float speedPxPerSec = kWasdNodeGraphSpeedPx)
	{
		const ImGuiIO& io = ImGui::GetIO();
		if (isEditorWasdBlockedByImGui(io))
		{
			return ImVec2(0.0f, 0.0f);
		}

		const vec2 dir = computeWasdMoveDirection(ImGui::IsKeyDown(ImGuiKey_W), ImGui::IsKeyDown(ImGuiKey_S),
												  ImGui::IsKeyDown(ImGuiKey_A), ImGui::IsKeyDown(ImGuiKey_D));
		if (dir.x == 0.0f && dir.y == 0.0f)
		{
			return ImVec2(0.0f, 0.0f);
		}

		const float dt = (std::clamp)(io.DeltaTime, 0.0f, kWasdCameraMaxDelta);
		if (dt <= 0.0f)
		{
			return ImVec2(0.0f, 0.0f);
		}

		return ImVec2(-dir.x * speedPxPerSec * dt, dir.y * speedPxPerSec * dt);
	}
} // namespace WeirdEngine::Tools::Shared

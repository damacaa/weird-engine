#include "scene-editor/ui/LightingEditorView.h"
#include "scene-editor/services/SceneOperations.h"

#include "weird-engine/components/Transform.h"
#include "weird-engine/systems/RenderSystem.h"
#include "weird-renderer/scene/Light.h"

#include <algorithm>
#include <imgui.h>

namespace WeirdEngine::Tools::SceneEd
{
	const char* LightingEditorView::getLightTypeLabel(Light2DType type)
	{
		switch (type)
		{
			case Light2DType::Directional:
				return "Directional";
			case Light2DType::Point:
				return "Point";
			case Light2DType::Cone:
				return "Cone";
			default:
				return "Light";
		}
	}

	const char* LightingEditorView::getLightTypeBadge(Light2DType type)
	{
		switch (type)
		{
			case Light2DType::Directional:
				return "[Dir Light]";
			case Light2DType::Point:
				return "[Point Light]";
			case Light2DType::Cone:
				return "[Cone Light]";
			default:
				return "[Light]";
		}
	}

	std::vector<Light2DSlotInfo> LightingEditorView::collectLight2DSlots(Registry& registry)
	{
		std::vector<Light2DSlotInfo> entries;
		auto lightArray = registry.getComponentArray<Light2DComponent>();
		if (!lightArray)
		{
			return entries;
		}

		entries.reserve(lightArray->getSize());
		for (size_t i = 0; i < lightArray->getSize(); ++i)
		{
			const Entity e = lightArray->getEntityAtIdx(i);
			if (registry.isEntityDestroyed(e))
			{
				continue;
			}
			const auto& lc = lightArray->getDataAtIdx(i);
			Light2DSlotInfo info;
			info.entity = e;
			info.hasTransform = registry.hasComponent<Transform>(e);
			info.active = info.hasTransform && RenderSystem::isLight2DActive(lc);
			entries.push_back(info);
		}

		// Match RenderSystem::update ordering: active Directional first, then local lights, then entity ID.
		std::sort(entries.begin(), entries.end(),
				  [&](const Light2DSlotInfo& a, const Light2DSlotInfo& b)
				  {
					  const auto& la = registry.getComponent<Light2DComponent>(a.entity);
					  const auto& lb = registry.getComponent<Light2DComponent>(b.entity);
					  const int pa = a.active ? (la.type == Light2DType::Directional ? 0 : 1) : 2;
					  const int pb = b.active ? (lb.type == Light2DType::Directional ? 0 : 1) : 2;
					  if (pa != pb)
					  {
						  return pa < pb;
					  }
					  return a.entity.id < b.entity.id;
				  });

		int slot = 0;
		for (auto& info : entries)
		{
			if (info.active)
			{
				info.slotIndex = slot++;
			}
		}

		return entries;
	}

	bool LightingEditorView::findLight2DSlot(Registry& registry, Entity entity, Light2DSlotInfo& outInfo,
											 size_t& outActiveCount)
	{
		const auto slots = collectLight2DSlots(registry);
		outActiveCount = 0;
		bool found = false;
		for (const auto& s : slots)
		{
			if (s.active)
			{
				++outActiveCount;
			}
			if (s.entity == entity)
			{
				outInfo = s;
				found = true;
			}
		}
		return found;
	}

	void LightingEditorView::renderLight2DCreationMenuItems(const vec2& spawnPos, SceneOperations& sceneOps)
	{
		if (ImGui::MenuItem("Directional Light"))
		{
			sceneOps.spawnLight2D(Light2DType::Directional, spawnPos);
		}
		if (ImGui::MenuItem("Point Light"))
		{
			sceneOps.spawnLight2D(Light2DType::Point, spawnPos);
		}
		if (ImGui::MenuItem("Cone Light"))
		{
			sceneOps.spawnLight2D(Light2DType::Cone, spawnPos);
		}
	}

	void LightingEditorView::renderLightingTab(EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (ctx.registry == nullptr || ctx.services == nullptr)
		{
			return;
		}

		auto& lighting = ctx.services->render().getLighting2D();
		const auto slots = collectLight2DSlots(*ctx.registry);
		size_t activeCount = 0;
		for (const auto& s : slots)
		{
			if (s.active)
			{
				++activeCount;
			}
		}

		ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "Scene Lighting 2D");
		ImGui::Separator();

		if (ImGui::ColorEdit3("Ambient Color", &lighting.ambientColor[0]))
		{
			ctx.isSceneDirty = true;
		}
		if (ImGui::DragFloat("Ambient Intensity", &lighting.ambientIntensity, 0.02f, 0.0f, 5.0f, "%.2f"))
		{
			lighting.ambientIntensity = std::max(lighting.ambientIntensity, 0.0f);
			ctx.isSceneDirty = true;
		}

		ImGui::Spacing();
		if (ImGui::Checkbox("Enable Shadows", &lighting.enableShadows))
		{
			ctx.isSceneDirty = true;
		}
		if (!lighting.enableShadows)
		{
			ImGui::BeginDisabled();
		}
		if (ImGui::Checkbox("Full Shadows", &lighting.enableFullShadows))
		{
			ctx.isSceneDirty = true;
		}
		if (!lighting.enableShadows)
		{
			ImGui::EndDisabled();
		}
		if (ImGui::Checkbox("Auto Shadow Tint", &lighting.autoShadowTint))
		{
			ctx.isSceneDirty = true;
		}
		if (!lighting.autoShadowTint)
		{
			if (ImGui::ColorEdit3("Shadow Tint", &lighting.shadowTint[0]))
			{
				ctx.isSceneDirty = true;
			}
		}

		ImGui::Spacing();
		ImGui::Separator();

		const int maxLights = static_cast<int>(WeirdRenderer::MAX_LIGHTS_2D);
		if (activeCount > WeirdRenderer::MAX_LIGHTS_2D)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f), "Active Lights: %zu / %d (overflow!)", activeCount,
							   maxLights);
		}
		else
		{
			ImGui::Text("Active Lights: %zu / %d", activeCount, maxLights);
		}

		const float avail = ImGui::GetContentRegionAvail().x;
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float btnW = (std::max)(40.0f, (avail - spacing * 2.0f) / 3.0f);
		const vec2 spawnCenter = sceneOps.getCameraCenterWorld();
		if (ImGui::Button("+ Dir", ImVec2(btnW, 22.0f)))
		{
			sceneOps.spawnLight2D(Light2DType::Directional, spawnCenter);
		}
		ImGui::SameLine();
		if (ImGui::Button("+ Point", ImVec2(btnW, 22.0f)))
		{
			sceneOps.spawnLight2D(Light2DType::Point, spawnCenter);
		}
		ImGui::SameLine();
		if (ImGui::Button("+ Cone", ImVec2(btnW, 22.0f)))
		{
			sceneOps.spawnLight2D(Light2DType::Cone, spawnCenter);
		}

		ImGui::Spacing();
		if (slots.empty())
		{
			ImGui::TextWrapped("No 2D lights in scene. Using default sunlit directional light.");
			return;
		}

		for (const auto& info : slots)
		{
			auto& lc = ctx.registry->getComponent<Light2DComponent>(info.entity);
			ImGui::PushID(static_cast<int>(info.entity.id));

			const bool isOverflow = info.active && info.slotIndex >= maxLights;
			const bool isSelected = ctx.isEntitySelected(info.entity);

			ImGui::ColorButton("##light_swatch", ImVec4(lc.color.r, lc.color.g, lc.color.b, 1.0f),
							   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(14.0f, 14.0f));
			ImGui::SameLine();

			std::string label = std::string(getLightTypeBadge(lc.type)) + " " + sceneOps.formatEntityLabel(info.entity);
			if (!info.hasTransform)
			{
				label += " [No Transform]";
			}
			else if (!info.active)
			{
				label += " [Off]";
			}
			else if (isOverflow)
			{
				label += " [>8]";
			}

			if (isOverflow)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.35f, 1.0f));
			}
			else if (!info.active)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.55f, 0.58f, 1.0f));
			}

			const float toggleW = 24.0f;
			const float selW = (std::max)(60.0f, ImGui::GetContentRegionAvail().x - toggleW - spacing);
			if (ImGui::Selectable(label.c_str(), isSelected, 0, ImVec2(selW, 0.0f)))
			{
				sceneOps.selectEntity(info.entity, false);
				ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(info.entity)};
				ctx.hasShiftAnchor = true;
			}

			if (isOverflow || !info.active)
			{
				ImGui::PopStyleColor();
			}

			ImGui::SameLine();
			if (ImGui::SmallButton(lc.castShadows ? "S" : "-"))
			{
				lc.castShadows = !lc.castShadows;
				ctx.registry->setComponentDirty(lc);
				ctx.isSceneDirty = true;
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(lc.castShadows ? "Cast Shadows: On (click to disable)"
												 : "Cast Shadows: Off (click to enable)");
			}

			ImGui::PopID();
		}
	}
} // namespace WeirdEngine::Tools::SceneEd

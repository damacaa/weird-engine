#include "scene-editor/ui/MaterialEditorView.h"
#include "shared/ShapeEditorUtils.h"

#include "weird-engine.h"
#include "weird-renderer/components/SDFRenderer.h"
#include "weird-renderer/components/Shape.h"
#include "weird-renderer/components/TextRenderer.h"

#include <algorithm>
#include <cstdio>
#include <imgui.h>

namespace WeirdEngine::Tools::SceneEd
{
	std::string MaterialEditorView::getMaterialName(uint16_t id, const EditorContext& ctx)
	{
		return Shared::getMaterialName(id, ctx.services->materials2D());
	}

	bool MaterialEditorView::renderMaterialSelector(const char* label, uint16_t& currentMat, const EditorContext& ctx)
	{
		return Shared::renderMaterialSelector(label, currentMat, ctx.services->materials2D());
	}

	bool MaterialEditorView::renderMaterialSelector(const char* label, unsigned int& currentMat,
													const EditorContext& ctx)
	{
		return Shared::renderMaterialSelector(label, currentMat, ctx.services->materials2D());
	}

	ClusterEntityMaterialDefaults MaterialEditorView::resolveClusterEntitySourceMaterials(
		const ClusterInstance& cluster, const ClusterRestData& restData, Entity entity, size_t entityIndex,
		Registry& registry)
	{
		const ClusterEntityMaterialDefaults* found = nullptr;
		if (Entity srcId = cluster.getSourceEntityId(entity); srcId != INVALID_ENTITY)
		{
			auto it = restData.sourceMaterialsBySourceId.find(srcId);
			if (it != restData.sourceMaterialsBySourceId.end())
			{
				found = &it->second;
			}
		}
		if (!found && entityIndex < restData.sourceMaterialsByIndex.size())
		{
			found = &restData.sourceMaterialsByIndex[entityIndex];
		}

		ClusterEntityMaterialDefaults result{};
		if (registry.hasComponent<Shape>(entity))
		{
			result.hasShape = true;
			result.shapeMaterial =
				(found && found->hasShape) ? found->shapeMaterial : registry.getComponent<Shape>(entity).material;
		}
		if (registry.hasComponent<Dot>(entity))
		{
			result.hasDot = true;
			result.dotMaterial = (found && found->hasDot)
									 ? found->dotMaterial
									 : static_cast<uint16_t>(registry.getComponent<Dot>(entity).materialId);
		}
		if (registry.hasComponent<TextRenderer>(entity))
		{
			result.hasText = true;
			result.textMaterial =
				(found && found->hasText) ? found->textMaterial : registry.getComponent<TextRenderer>(entity).material;
		}
		return result;
	}

	void MaterialEditorView::reassignClusterMaterial(ClusterInstance& cluster, const ClusterRestData& restData,
													 uint16_t sourceMat, uint16_t targetMat, EditorContext& ctx)
	{
		bool changed = false;
		for (size_t i = 0; i < cluster.entities.size(); ++i)
		{
			Entity e = cluster.entities[i];
			const auto srcDef = resolveClusterEntitySourceMaterials(cluster, restData, e, i, *ctx.registry);
			if (srcDef.hasShape && srcDef.shapeMaterial == sourceMat)
			{
				auto& s = ctx.registry->getComponent<Shape>(e);
				if (s.material != targetMat)
				{
					s.material = targetMat;
					ctx.registry->setComponentDirty(s);
					if (restData.hasAssetMaterialDefaults && targetMat == sourceMat)
					{
						cluster.clearOverride(e, ClusterOverrideFlag::ShapeMaterial);
					}
					else
					{
						cluster.markOverride(e, ClusterOverrideFlag::ShapeMaterial);
					}
					changed = true;
				}
				else if (restData.hasAssetMaterialDefaults && targetMat == sourceMat &&
						 (cluster.getOverrides(e) & ClusterOverrideFlag::ShapeMaterial) != 0)
				{
					cluster.clearOverride(e, ClusterOverrideFlag::ShapeMaterial);
					changed = true;
				}
			}
			if (srcDef.hasDot && srcDef.dotMaterial == sourceMat)
			{
				auto& dot = ctx.registry->getComponent<Dot>(e);
				if (dot.materialId != targetMat)
				{
					dot.materialId = static_cast<unsigned int>(targetMat);
					ctx.registry->setComponentDirty(dot);
					if (restData.hasAssetMaterialDefaults && targetMat == sourceMat)
					{
						cluster.clearOverride(e, ClusterOverrideFlag::DotMaterial);
					}
					else
					{
						cluster.markOverride(e, ClusterOverrideFlag::DotMaterial);
					}
					changed = true;
				}
				else if (restData.hasAssetMaterialDefaults && targetMat == sourceMat &&
						 (cluster.getOverrides(e) & ClusterOverrideFlag::DotMaterial) != 0)
				{
					cluster.clearOverride(e, ClusterOverrideFlag::DotMaterial);
					changed = true;
				}
			}
			if (srcDef.hasText && srcDef.textMaterial == sourceMat)
			{
				auto& tr = ctx.registry->getComponent<TextRenderer>(e);
				if (tr.material != targetMat)
				{
					tr.material = targetMat;
					ctx.registry->setComponentDirty(tr);
					if (restData.hasAssetMaterialDefaults && targetMat == sourceMat)
					{
						cluster.clearOverride(e, ClusterOverrideFlag::TextMaterial);
					}
					else
					{
						cluster.markOverride(e, ClusterOverrideFlag::TextMaterial);
					}
					changed = true;
				}
				else if (restData.hasAssetMaterialDefaults && targetMat == sourceMat &&
						 (cluster.getOverrides(e) & ClusterOverrideFlag::TextMaterial) != 0)
				{
					cluster.clearOverride(e, ClusterOverrideFlag::TextMaterial);
					changed = true;
				}
			}
		}
		if (changed)
		{
			ctx.isSceneDirty = true;
			ctx.worldRenderContext->shapesNeedUpdate = true;
		}
	}

	void MaterialEditorView::resetClusterMaterials(ClusterInstance& cluster, const ClusterRestData& restData,
												   EditorContext& ctx)
	{
		bool changed = false;
		for (size_t i = 0; i < cluster.entities.size(); ++i)
		{
			Entity e = cluster.entities[i];
			const auto srcDef = resolveClusterEntitySourceMaterials(cluster, restData, e, i, *ctx.registry);
			if (srcDef.hasShape)
			{
				auto& s = ctx.registry->getComponent<Shape>(e);
				if (s.material != srcDef.shapeMaterial)
				{
					s.material = srcDef.shapeMaterial;
					ctx.registry->setComponentDirty(s);
					changed = true;
				}
				if (restData.hasAssetMaterialDefaults &&
					(cluster.getOverrides(e) & ClusterOverrideFlag::ShapeMaterial) != 0)
				{
					cluster.clearOverride(e, ClusterOverrideFlag::ShapeMaterial);
					changed = true;
				}
			}
			if (srcDef.hasDot)
			{
				auto& dot = ctx.registry->getComponent<Dot>(e);
				if (dot.materialId != srcDef.dotMaterial)
				{
					dot.materialId = static_cast<unsigned int>(srcDef.dotMaterial);
					ctx.registry->setComponentDirty(dot);
					changed = true;
				}
				if (restData.hasAssetMaterialDefaults &&
					(cluster.getOverrides(e) & ClusterOverrideFlag::DotMaterial) != 0)
				{
					cluster.clearOverride(e, ClusterOverrideFlag::DotMaterial);
					changed = true;
				}
			}
			if (srcDef.hasText)
			{
				auto& tr = ctx.registry->getComponent<TextRenderer>(e);
				if (tr.material != srcDef.textMaterial)
				{
					tr.material = srcDef.textMaterial;
					ctx.registry->setComponentDirty(tr);
					changed = true;
				}
				if (restData.hasAssetMaterialDefaults &&
					(cluster.getOverrides(e) & ClusterOverrideFlag::TextMaterial) != 0)
				{
					cluster.clearOverride(e, ClusterOverrideFlag::TextMaterial);
					changed = true;
				}
			}
		}
		if (changed)
		{
			ctx.isSceneDirty = true;
			ctx.worldRenderContext->shapesNeedUpdate = true;
		}
	}

	void MaterialEditorView::setClusterAllMaterials(ClusterInstance& cluster, uint16_t targetMat, EditorContext& ctx)
	{
		bool changed = false;
		for (Entity e : cluster.entities)
		{
			if (ctx.registry->hasComponent<Shape>(e))
			{
				auto& s = ctx.registry->getComponent<Shape>(e);
				if (s.material != targetMat)
				{
					s.material = targetMat;
					ctx.registry->setComponentDirty(s);
					cluster.markOverride(e, ClusterOverrideFlag::ShapeMaterial);
					changed = true;
				}
			}
			if (ctx.registry->hasComponent<Dot>(e))
			{
				auto& dot = ctx.registry->getComponent<Dot>(e);
				if (dot.materialId != targetMat)
				{
					dot.materialId = static_cast<unsigned int>(targetMat);
					ctx.registry->setComponentDirty(dot);
					cluster.markOverride(e, ClusterOverrideFlag::DotMaterial);
					changed = true;
				}
			}
			if (ctx.registry->hasComponent<TextRenderer>(e))
			{
				auto& tr = ctx.registry->getComponent<TextRenderer>(e);
				if (tr.material != targetMat)
				{
					tr.material = targetMat;
					ctx.registry->setComponentDirty(tr);
					cluster.markOverride(e, ClusterOverrideFlag::TextMaterial);
					changed = true;
				}
			}
		}
		if (changed)
		{
			ctx.isSceneDirty = true;
			ctx.worldRenderContext->shapesNeedUpdate = true;
		}
	}

	void MaterialEditorView::renderMaterialsTab(EditorContext& ctx)
	{
		ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Scene Materials (16 Slots)");
		ImGui::TextDisabled("Customize 2D materials used in the scene.");
		ImGui::Separator();

		// Swatches grid (2 rows of 8)
		const float swatchSize = 28.0f;
		const float spacing = 4.0f;
		for (int i = 0; i < 16; ++i)
		{
			if (i > 0 && i % 8 != 0)
			{
				ImGui::SameLine(0.0f, spacing);
			}

			ImGui::PushID(i);
			const bool selected = (ctx.selectedMaterialSlot == i);
			const auto& mat = ctx.services->materials2D().get(static_cast<uint16_t>(i));

			if (selected)
			{
				ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.0f);
				ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
			}

			if (ImGui::ColorButton("##mat_palette_swatch", ImVec4(mat.color.r, mat.color.g, mat.color.b, mat.color.a),
								   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
								   ImVec2(swatchSize, swatchSize)))
			{
				ctx.selectedMaterialSlot = i;
			}

			if (selected)
			{
				ImGui::PopStyleColor();
				ImGui::PopStyleVar();
			}

			if (ImGui::IsItemHovered())
			{
				if (!mat.name.empty())
				{
					ImGui::SetTooltip("[%d] %s%s", i, mat.name.c_str(), selected ? " (selected)" : "");
				}
				else
				{
					ImGui::SetTooltip("Material %d%s", i, selected ? " (selected)" : "");
				}
			}

			ImGui::PopID();
		}

		ImGui::Spacing();
		ImGui::Separator();

		// Selected Material Properties
		if (ctx.selectedMaterialSlot < 0 || ctx.selectedMaterialSlot >= 16)
		{
			ctx.selectedMaterialSlot = 0;
		}

		auto& mat = ctx.services->materials2D().get(static_cast<uint16_t>(ctx.selectedMaterialSlot));

		ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Slot [%d] Properties", ctx.selectedMaterialSlot);

		// Name
		char nameBuf[64];
		std::snprintf(nameBuf, sizeof(nameBuf), "%s", mat.name.c_str());
		if (ImGui::InputText("Name##SlotName", nameBuf, sizeof(nameBuf)))
		{
			mat.name = nameBuf;
			ctx.isSceneDirty = true;
		}

		// Color
		if (ImGui::ColorEdit4("Color##SlotColor", &mat.color[0], ImGuiColorEditFlags_AlphaBar))
		{
			ctx.isSceneDirty = true;
			ctx.worldRenderContext->shapesNeedUpdate = true;
		}

		// Copy / Paste color
		if (ImGui::SmallButton("Copy Color"))
		{
			ctx.copiedMaterialColor = mat.color;
			ctx.hasCopiedMaterialColor = true;
		}
		if (ctx.hasCopiedMaterialColor)
		{
			ImGui::SameLine();
			if (ImGui::SmallButton("Paste Color"))
			{
				mat.color = ctx.copiedMaterialColor;
				ctx.isSceneDirty = true;
				ctx.worldRenderContext->shapesNeedUpdate = true;
			}
		}

		// Pattern
		static constexpr const char* patternNames[] = {"None",	   "Checkers", "Perlin Noise", "Waves",
													   "Gradient", "Top Edge", "Custom"};
		constexpr int patternCount = static_cast<int>(std::size(patternNames));
		int currentPattern = static_cast<int>(mat.pattern);
		if (currentPattern < 0 || currentPattern >= patternCount)
		{
			currentPattern = 0;
		}

		if (ImGui::Combo("Pattern##SlotPattern", &currentPattern, patternNames, patternCount))
		{
			mat.pattern = static_cast<Pattern2D>(currentPattern);
			ctx.isSceneDirty = true;
			ctx.worldRenderContext->shapesNeedUpdate = true;
		}

		if (mat.pattern != Pattern2D::None)
		{
			if (ImGui::ColorEdit4("Secondary Color##SlotSecColor", &mat.secondaryColor[0],
								  ImGuiColorEditFlags_AlphaBar))
			{
				ctx.isSceneDirty = true;
				ctx.worldRenderContext->shapesNeedUpdate = true;
			}
			if (ImGui::DragFloat("Pattern Scale##SlotScale", &mat.patternScale, 0.05f, 0.01f, 100.0f))
			{
				ctx.isSceneDirty = true;
				ctx.worldRenderContext->shapesNeedUpdate = true;
			}
		}

		if (mat.pattern == Pattern2D::Custom)
		{
			static int lastEditedSlot = -1;
			static std::string lastSyncedCode;
			static char codeBuf[4096] = {};

			if (lastEditedSlot != ctx.selectedMaterialSlot || lastSyncedCode != mat.customPatternCode)
			{
				lastEditedSlot = ctx.selectedMaterialSlot;
				lastSyncedCode = mat.customPatternCode;
				std::snprintf(codeBuf, sizeof(codeBuf), "%s", mat.customPatternCode.c_str());
			}

			ImGui::TextDisabled("GLSL body (returns vec4): mat, worldPos, dist, normal, u_time");
			ImGui::InputTextMultiline("##CustomPatternGLSL", codeBuf, sizeof(codeBuf), ImVec2(-1.0f, 110.0f),
									  ImGuiInputTextFlags_AllowTabInput);

			const bool hasUnapplied = (mat.customPatternCode != codeBuf);
			if (ImGui::Button(hasUnapplied ? "Apply Custom Pattern*" : "Apply Custom Pattern", ImVec2(-1.0f, 22.0f)))
			{
				mat.customPatternCode = codeBuf;
				lastSyncedCode = mat.customPatternCode;
				ctx.isSceneDirty = true;
				ctx.worldRenderContext->shapesNeedUpdate = true;
			}
		}

		ImGui::Spacing();
		if (ImGui::DragFloat("Emission##SlotEmission", &mat.emission, 0.05f, 0.0f, 20.0f))
		{
			mat.emission = std::max(0.0f, mat.emission);
			ctx.isSceneDirty = true;
		}
		if (ImGui::SliderFloat("Subsurface##SlotSubsurface", &mat.subsurface, 0.0f, 2.0f))
		{
			ctx.isSceneDirty = true;
		}
		if (ImGui::SliderFloat("Roughness##SlotRoughness", &mat.roughness, 0.0f, 1.0f))
		{
			ctx.isSceneDirty = true;
		}

		ImGui::Spacing();
		if (ImGui::Button("Reset Slot to Default", ImVec2(-1.0f, 22.0f)))
		{
			if (static_cast<size_t>(ctx.selectedMaterialSlot) < ColorPalette::Default.size())
			{
				mat.color = vec4(ColorPalette::Default[ctx.selectedMaterialSlot], 1.0f);
			}
			else
			{
				mat.color = vec4(1.0f);
			}
			mat.secondaryColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);
			mat.pattern = Pattern2D::None;
			mat.patternScale = 1.0f;
			mat.emission = 0.0f;
			mat.subsurface = 0.5f;
			mat.roughness = 0.12f;
			mat.customPatternCode.clear();
			ctx.isSceneDirty = true;
			ctx.worldRenderContext->shapesNeedUpdate = true;
		}

		ImGui::Spacing();
		ImGui::Separator();

		// All slots summary list
		ImGui::Text("All Slots:");
		ImGui::BeginChild("##MaterialSlotsList", ImVec2(0.0f, 0.0f), true);
		for (int i = 0; i < 16; ++i)
		{
			ImGui::PushID(i);
			const auto& slotMat = ctx.services->materials2D().get(static_cast<uint16_t>(i));
			bool isSelected = (ctx.selectedMaterialSlot == i);

			ImGui::ColorButton("##row_swatch",
							   ImVec4(slotMat.color.r, slotMat.color.g, slotMat.color.b, slotMat.color.a),
							   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(16.0f, 16.0f));
			ImGui::SameLine();

			std::string rowLabel = "[" + std::to_string(i) + "] ";
			if (!slotMat.name.empty())
			{
				rowLabel += slotMat.name;
			}
			else
			{
				rowLabel += "(unnamed)";
			}
			if (slotMat.pattern != Pattern2D::None)
			{
				rowLabel += " [Pattern]";
			}

			if (ImGui::Selectable(rowLabel.c_str(), isSelected))
			{
				ctx.selectedMaterialSlot = i;
			}

			ImGui::PopID();
		}
		ImGui::EndChild();
	}
} // namespace WeirdEngine::Tools::SceneEd

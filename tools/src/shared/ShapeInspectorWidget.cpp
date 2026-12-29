#include "shared/ShapeInspectorWidget.h"
#include "shared/ShapeEditorUtils.h"

#include <algorithm>
#include <imgui.h>
#include <string>

#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/math/Default3DSDFs.h"
#include "weird-engine/services/ClusterService.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-renderer/components/Shape.h"

namespace WeirdEngine::Tools::Shared
{
	void renderShapeInspector(Entity e, Registry& registry, ServiceProvider& services,
							  SDFRenderSystemContext& worldRenderContext, ShapeInspectorState& state,
							  const ShapeInspectorCallbacks& cb)
	{
		if (!registry.isEntityAlive(e) || !registry.hasComponent<Shape>(e))
		{
			return;
		}

		if (!ImGui::CollapsingHeader("Shape", ImGuiTreeNodeFlags_DefaultOpen))
		{
			return;
		}

		auto& s = registry.getComponent<Shape>(e);
		const ShapeParamBindings* bindings =
			registry.hasComponent<ShapeParamBindings>(e) ? &registry.getComponent<ShapeParamBindings>(e) : nullptr;
		const Entity camEntity = services.render().getCameraEntity();

		// Shape Type / Custom Asset
		if (const auto* customShapeInfo = services.shapes().getCustomShapeData(s.distanceFieldId))
		{
			std::string relPath = services.resources().makePortableAssetPath(customShapeInfo->filePath);
			ImGui::TextWrapped("Custom Asset: %s", relPath.c_str());
		}
		else if (s.distanceFieldId < DefaultShapes::COUNT_2D)
		{
			static const char* builtin2DNames[] = {
#define WEIRD_INSPECTOR_SHAPE_NAME(Name, params, expr) #Name,
				WEIRD_BUILTIN_SHAPES_2D(WEIRD_INSPECTOR_SHAPE_NAME)
#undef WEIRD_INSPECTOR_SHAPE_NAME
			};
			int shapeIdx = static_cast<int>(s.distanceFieldId);
			if (ImGui::Combo("Shape Type", &shapeIdx, builtin2DNames, IM_ARRAYSIZE(builtin2DNames)))
			{
				if (cb.onBeforeEdit)
					cb.onBeforeEdit();
				s.distanceFieldId = static_cast<uint16_t>(shapeIdx);
				registry.setComponentDirty(s);
				worldRenderContext.shapesNeedUpdate = true;
				if (cb.onModified)
					cb.onModified(0);
			}
		}
		else if (const char* builtinName = BuiltinShapes::toName(s.distanceFieldId))
		{
			ImGui::Text("Built-in Shape: %s", builtinName);
		}

		// CSG Combination
		const char* combos[] = {"Addition", "Subtraction", "Intersection", "SmoothAddition", "SmoothSubtraction"};
		int combIdx = static_cast<int>(s.combination);
		if (ImGui::Combo("CSG Mode", &combIdx, combos, IM_ARRAYSIZE(combos)))
		{
			if (cb.onBeforeEdit)
				cb.onBeforeEdit();
			s.combination = static_cast<CombinationType>(combIdx);
			registry.setComponentDirty(s);
			worldRenderContext.shapesNeedUpdate = true;
			if (cb.onModified)
				cb.onModified(ClusterOverrideFlag::ShapeCombination);
		}

		if (combIdx >= 3)
		{
			const float prevSmooth = s.smoothFactor;
			const bool changed = ImGui::SliderFloat("Smooth Factor", &s.smoothFactor, 0.01f, 10.0f);
			if (ImGui::IsItemActivated() && cb.onBeforeEdit)
			{
				const float cur = s.smoothFactor;
				s.smoothFactor = prevSmooth;
				cb.onBeforeEdit();
				s.smoothFactor = cur;
			}
			if (changed)
			{
				s.smoothFactor = std::max(0.01f, s.smoothFactor);
				registry.setComponentDirty(s);
				worldRenderContext.shapesNeedUpdate = true;
				if (cb.onModified)
					cb.onModified(ClusterOverrideFlag::ShapeSmoothFactor);
			}
		}

		// Material ID
		uint16_t chosenMat = s.material;
		if (renderMaterialSelector("Material Slot", chosenMat, services.materials2D()))
		{
			if (cb.onBeforeEdit)
				cb.onBeforeEdit();
			s.material = chosenMat;
			registry.setComponentDirty(s);
			worldRenderContext.shapesNeedUpdate = true;
			if (cb.onModified)
				cb.onModified(ClusterOverrideFlag::ShapeMaterial);
		}

		// Layer & CSG Evaluation Order
		{
			bool isGlobal = (s.layer == Shape::GLOBAL_LAYER);
			if (ImGui::Checkbox("Global Layer", &isGlobal))
			{
				const uint16_t targetLayer = isGlobal ? Shape::GLOBAL_LAYER : 0;
				if (cb.onSetLayer)
				{
					cb.onSetLayer(e, targetLayer);
				}
				else
				{
					if (cb.onBeforeEdit)
						cb.onBeforeEdit();
					if (setShapeLayer(registry, e, targetLayer, camEntity, &services.serialization()))
					{
						worldRenderContext.shapesNeedUpdate = true;
						if (cb.onModified)
							cb.onModified(ClusterOverrideFlag::ShapeLayer | ClusterOverrideFlag::ShapeOrder);
					}
				}
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Applies across all layers after regular layers are composited.");
			}

			if (!isGlobal)
			{
				if (state.layerEditEntity != e)
				{
					state.layerEditEntity = e;
					state.layerEditValue = static_cast<int>(s.layer);
				}

				const bool layerChanged = ImGui::InputInt("Layer", &state.layerEditValue, 1, 1);
				const bool layerActive = ImGui::IsItemActive();
				if (ImGui::IsItemDeactivatedAfterEdit() || (layerChanged && !layerActive))
				{
					state.layerEditValue =
						std::clamp(state.layerEditValue, 0, static_cast<int>(Shape::GLOBAL_LAYER) - 1);
					const uint16_t targetLayer = static_cast<uint16_t>(state.layerEditValue);
					if (cb.onSetLayer)
					{
						cb.onSetLayer(e, targetLayer);
					}
					else
					{
						if (cb.onBeforeEdit)
							cb.onBeforeEdit();
						if (setShapeLayer(registry, e, targetLayer, camEntity, &services.serialization()))
						{
							worldRenderContext.shapesNeedUpdate = true;
							if (cb.onModified)
								cb.onModified(ClusterOverrideFlag::ShapeLayer | ClusterOverrideFlag::ShapeOrder);
						}
					}
				}
				else if (!layerActive)
				{
					state.layerEditValue = static_cast<int>(s.layer);
				}

				if (ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("Shapes on the same layer combine via CSG. Higher layers draw on top of "
									  "lower layers.");
				}
			}

			auto layerShapes = getShapesInLayer(registry, s.layer, camEntity, &services.serialization());
			auto posIt = std::find(layerShapes.begin(), layerShapes.end(), e);
			const size_t pos = (posIt != layerShapes.end()) ? static_cast<size_t>(posIt - layerShapes.begin()) : 0;
			const size_t total = layerShapes.size();
			const bool canMoveUp = (pos > 0);
			const bool canMoveDown = (total > 0 && pos + 1 < total);

			ImGui::Text("Order in Layer: %zu / %zu", total > 0 ? (pos + 1) : 0, total);
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("CSG evaluation order within this layer (earlier shapes evaluate first).");
			}

			float avail = ImGui::GetContentRegionAvail().x;
			float btnW = (avail - 12.0f) * 0.25f;

			if (!canMoveUp)
				ImGui::BeginDisabled();
			if (ImGui::Button("First##OrderFirst", ImVec2(btnW, 22.0f)))
			{
				if (cb.onMoveToEdge)
				{
					cb.onMoveToEdge(e, false);
				}
				else
				{
					if (cb.onBeforeEdit)
						cb.onBeforeEdit();
					if (moveShapeToLayerEdge(registry, e, false, camEntity, &services.serialization()))
					{
						worldRenderContext.shapesNeedUpdate = true;
						if (cb.onModified)
							cb.onModified(ClusterOverrideFlag::ShapeOrder);
					}
				}
			}
			ImGui::SameLine(0.0f, 4.0f);
			if (ImGui::Button("Up##OrderUp", ImVec2(btnW, 22.0f)))
			{
				if (cb.onMoveOrder)
				{
					cb.onMoveOrder(e, -1);
				}
				else
				{
					if (cb.onBeforeEdit)
						cb.onBeforeEdit();
					if (moveShapeOrderInLayer(registry, e, -1, camEntity, &services.serialization()))
					{
						worldRenderContext.shapesNeedUpdate = true;
						if (cb.onModified)
							cb.onModified(ClusterOverrideFlag::ShapeOrder);
					}
				}
			}
			if (!canMoveUp)
				ImGui::EndDisabled();

			ImGui::SameLine(0.0f, 4.0f);
			if (!canMoveDown)
				ImGui::BeginDisabled();
			if (ImGui::Button("Down##OrderDown", ImVec2(btnW, 22.0f)))
			{
				if (cb.onMoveOrder)
				{
					cb.onMoveOrder(e, +1);
				}
				else
				{
					if (cb.onBeforeEdit)
						cb.onBeforeEdit();
					if (moveShapeOrderInLayer(registry, e, +1, camEntity, &services.serialization()))
					{
						worldRenderContext.shapesNeedUpdate = true;
						if (cb.onModified)
							cb.onModified(ClusterOverrideFlag::ShapeOrder);
					}
				}
			}
			ImGui::SameLine(0.0f, 4.0f);
			if (ImGui::Button("Last##OrderLast", ImVec2(btnW, 22.0f)))
			{
				if (cb.onMoveToEdge)
				{
					cb.onMoveToEdge(e, true);
				}
				else
				{
					if (cb.onBeforeEdit)
						cb.onBeforeEdit();
					if (moveShapeToLayerEdge(registry, e, true, camEntity, &services.serialization()))
					{
						worldRenderContext.shapesNeedUpdate = true;
						if (cb.onModified)
							cb.onModified(ClusterOverrideFlag::ShapeOrder);
					}
				}
			}
			if (!canMoveDown)
				ImGui::EndDisabled();
		}

		// Collision
		bool collisions = s.hasCollisions;
		if (ImGui::Checkbox("Collisions Enabled", &collisions))
		{
			if (cb.onBeforeEdit)
				cb.onBeforeEdit();
			s.hasCollisions = collisions;
			registry.setComponentDirty(s);
			if (cb.onModified)
				cb.onModified(ClusterOverrideFlag::ShapeHasCollisions);
		}

		// Parameters 0..7
		ImGui::Text("Parameters:");
		const auto* customData = services.shapes().getCustomShapeData(s.distanceFieldId);
		if (customData)
		{
			ImGui::SameLine();
			if (ImGui::SmallButton("Reset Defaults"))
			{
				if (cb.onBeforeEdit)
					cb.onBeforeEdit();
				std::copy(customData->defaultParameters.begin(), customData->defaultParameters.end(), s.parameters);
				registry.setComponentDirty(s);
				ShapeBindingSystem::update(registry);
				worldRenderContext.shapesNeedUpdate = true;
				if (cb.onModified)
					cb.onModified(ClusterOverrideFlag::ShapeParameters);
			}
			if (!customData->filePath.empty())
			{
				float avail = ImGui::GetContentRegionAvail().x;
				if (cb.onEditCustomShape)
				{
					if (ImGui::Button("Edit in Shape Editor", ImVec2(avail * 0.65f - 4.0f, 22.0f)))
					{
						cb.onEditCustomShape(customData->filePath);
					}
					if (cb.onReloadCustomShape)
					{
						ImGui::SameLine();
					}
				}
				if (cb.onReloadCustomShape)
				{
					if (ImGui::Button("Reload Shape", ImVec2(-1.0f, 22.0f)))
					{
						cb.onReloadCustomShape(customData->filePath);
					}
				}
			}
		}

		for (int p = 0; p < 8; ++p)
		{
			const bool isBound = bindings && bindings->isSlotBound(static_cast<size_t>(p));
			std::string paramLabel = getShapeParamLabel(s, services.shapes(), p);
			if (isBound)
			{
				paramLabel += " [Bound]";
			}

			ImGui::PushID(p);
			if (isBound)
			{
				ImGui::BeginDisabled();
			}

			const float oldVal = s.parameters[p];
			const bool changed = ImGui::DragFloat(paramLabel.c_str(), &s.parameters[p], 0.05f);
			if (!isBound && ImGui::IsItemActivated() && cb.onBeforeEdit)
			{
				const float cur = s.parameters[p];
				s.parameters[p] = oldVal;
				cb.onBeforeEdit();
				s.parameters[p] = cur;
			}
			if (!isBound && changed)
			{
				const float delta = s.parameters[p] - oldVal;
				if (cb.syncTransformOnPosDrag && registry.hasComponent<Transform>(e))
				{
					auto& t = registry.getComponent<Transform>(e);
					if (p == 0 && s.distanceFieldId != DefaultShapes::Line)
					{
						t.position.x += delta;
						registry.setComponentDirty(t);
					}
					else if (p == 1 && s.distanceFieldId != DefaultShapes::Line)
					{
						t.position.y += delta;
						registry.setComponentDirty(t);
					}
				}
				registry.setComponentDirty(s);
				ShapeBindingSystem::update(registry);
				if (cb.onModified)
					cb.onModified(ClusterOverrideFlag::ShapeParameters);
			}

			if (isBound)
			{
				ImGui::EndDisabled();
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				{
					ImGui::SetTooltip("Driven by Shape Parameter Bindings.");
				}
			}
			ImGui::PopID();
		}

		if (cb.onRemoveShape)
		{
			if (ImGui::Button("Remove Shape", ImVec2(-1.0f, 22.0f)))
			{
				cb.onRemoveShape(e);
			}
		}
	}
} // namespace WeirdEngine::Tools::Shared

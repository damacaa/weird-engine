#include "shared/ShapeBindingInspectorWidget.h"
#include "shared/ShapeEditorUtils.h"

#include <cmath>
#include <imgui.h>
#include <string>

#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-renderer/components/Shape.h"

namespace WeirdEngine::Tools::Shared
{
	namespace
	{
		constexpr ShapeParamBindingSource kBindingSources[] = {
			ShapeParamBindingSource::None,		  ShapeParamBindingSource::PosX,
			ShapeParamBindingSource::PosY,		  ShapeParamBindingSource::PosZ,
			ShapeParamBindingSource::RotZ,		  ShapeParamBindingSource::MidPosX,
			ShapeParamBindingSource::MidPosY,	  ShapeParamBindingSource::LocalPosX,
			ShapeParamBindingSource::LocalPosY,	  ShapeParamBindingSource::AngleFromRight,
			ShapeParamBindingSource::AngleFromUp, ShapeParamBindingSource::Distance,
			ShapeParamBindingSource::ShapeParam,
		};

		const char* getBindingSourceLabel(ShapeParamBindingSource src)
		{
			switch (src)
			{
				case ShapeParamBindingSource::None:
					return "None";
				case ShapeParamBindingSource::PosX:
					return "Pos X (A)";
				case ShapeParamBindingSource::PosY:
					return "Pos Y (A)";
				case ShapeParamBindingSource::PosZ:
					return "Pos Z (A)";
				case ShapeParamBindingSource::RotZ:
					return "Rot Z (A)";
				case ShapeParamBindingSource::MidPosX:
					return "Mid Pos X (A,B)";
				case ShapeParamBindingSource::MidPosY:
					return "Mid Pos Y (A,B)";
				case ShapeParamBindingSource::LocalPosX:
					return "Local Pos X (A->B)";
				case ShapeParamBindingSource::LocalPosY:
					return "Local Pos Y (A->B)";
				case ShapeParamBindingSource::AngleFromRight:
					return "Angle Right (A->B)";
				case ShapeParamBindingSource::AngleFromUp:
					return "Angle Up (A->B)";
				case ShapeParamBindingSource::Distance:
					return "Distance (A,B)";
				case ShapeParamBindingSource::ShapeParam:
					return "Shape Param";
				default:
					return "None";
			}
		}

		int findBindingSourceIndex(ShapeParamBindingSource src)
		{
			for (int i = 0; i < IM_ARRAYSIZE(kBindingSources); ++i)
			{
				if (kBindingSources[i] == src)
				{
					return i;
				}
			}
			return 0;
		}

		vec2 getShapeCurrentPos(Registry& reg, Entity shapeEntity, const Shape& s, ShapeService* shapeSvc)
		{
			if (s.distanceFieldId == DefaultShapes::Line)
			{
				return vec2(
					(s.parameters[DefaultShapes::Line::StartX] + s.parameters[DefaultShapes::Line::EndX]) * 0.5f,
					(s.parameters[DefaultShapes::Line::StartY] + s.parameters[DefaultShapes::Line::EndY]) * 0.5f);
			}
			if (s.distanceFieldId < DefaultShapes::COUNT_2D && s.distanceFieldId != DefaultShapes::SineWave)
			{
				return vec2(s.parameters[0], s.parameters[1]);
			}
			if (shapeSvc != nullptr)
			{
				if (const auto* customData = shapeSvc->getCustomShapeData(s.distanceFieldId))
				{
					int posXIdx = -1;
					int posYIdx = -1;
					bool hasNamed = false;
					findCustomShapePositionIndices(*customData, posXIdx, posYIdx, hasNamed);
					if (posXIdx != -1 && posYIdx != -1)
					{
						return vec2(s.parameters[posXIdx], s.parameters[posYIdx]);
					}
					if (hasNamed && reg.hasComponent<Transform>(shapeEntity))
					{
						const auto& t = reg.getComponent<Transform>(shapeEntity);
						return vec2(t.position.x, t.position.y);
					}
				}
			}
			if (reg.hasComponent<Transform>(shapeEntity))
			{
				const auto& t = reg.getComponent<Transform>(shapeEntity);
				return vec2(t.position.x, t.position.y);
			}
			return vec2(s.parameters[0], s.parameters[1]);
		}

		void resolvePresetSlotIndices(const Shape& s, ShapeService* shapeSvc, int& outPosXIdx, int& outPosYIdx,
									  int& outAngleIdx)
		{
			outPosXIdx = 0;
			outPosYIdx = 1;
			outAngleIdx = -1;

			if (s.distanceFieldId == DefaultShapes::Box || s.distanceFieldId == DefaultShapes::Triangle ||
				s.distanceFieldId == DefaultShapes::Ramp)
			{
				outAngleIdx = 5;
				return;
			}

			if (shapeSvc == nullptr)
			{
				return;
			}

			if (const auto* customData = shapeSvc->getCustomShapeData(s.distanceFieldId))
			{
				int posXIdx = -1;
				int posYIdx = -1;
				bool hasNamed = false;
				findCustomShapePositionIndices(*customData, posXIdx, posYIdx, hasNamed);
				if (posXIdx != -1 && posYIdx != -1)
				{
					outPosXIdx = posXIdx;
					outPosYIdx = posYIdx;
				}
				else if (hasNamed)
				{
					outPosXIdx = -1;
					outPosYIdx = -1;
				}
				outAngleIdx = findCustomShapeAngleIndex(*customData);
			}
		}

		std::string findCandidateLabel(const std::vector<ShapeBindingCandidate>& candidates, Entity e)
		{
			if (e == INVALID_ENTITY)
			{
				return "<Self>";
			}
			for (const auto& c : candidates)
			{
				if (c.entity == e)
				{
					return c.label;
				}
			}
			return "<Entity #" + std::to_string(e.id) + ">";
		}

		bool renderEntityDropdown(const char* label, Entity& target,
								  const std::vector<ShapeBindingCandidate>& candidates, bool showPickButton,
								  bool isPickingThis, const std::function<void()>& onBeforeEdit,
								  const std::function<void()>& onPickClicked)
		{
			bool changed = false;
			ImGui::PushID(label);

			std::string preview = findCandidateLabel(candidates, target);
			if (ImGui::BeginCombo(label, preview.c_str()))
			{
				const bool selfSelected = (target == INVALID_ENTITY);
				if (ImGui::Selectable("<Self>", selfSelected))
				{
					if (onBeforeEdit)
						onBeforeEdit();
					target = INVALID_ENTITY;
					changed = true;
				}
				if (selfSelected)
				{
					ImGui::SetItemDefaultFocus();
				}

				for (const auto& cand : candidates)
				{
					ImGui::PushID(static_cast<int>(cand.entity.id));
					const bool selected = (target == cand.entity);
					if (ImGui::Selectable(cand.label.c_str(), selected))
					{
						if (onBeforeEdit)
							onBeforeEdit();
						target = cand.entity;
						changed = true;
					}
					if (selected)
					{
						ImGui::SetItemDefaultFocus();
					}
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}

			if (showPickButton)
			{
				ImGui::Indent(12.0f);
				if (isPickingThis)
				{
					ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.55f, 0.65f, 1.0f));
				}
				if (ImGui::Button("Pick", ImVec2(52.0f, 0.0f)))
				{
					if (onPickClicked)
						onPickClicked();
				}
				if (isPickingThis)
				{
					ImGui::PopStyleColor();
				}
				ImGui::Unindent(12.0f);
			}

			ImGui::PopID();
			return changed;
		}
	} // namespace

	void applyShapeBindingPreset(Registry& reg, Entity shapeEntity, ShapeBindingPreset preset, Entity entA, Entity entB,
								 bool keepOffset, ShapeService* shapeSvc)
	{
		if (!reg.isEntityAlive(shapeEntity) || !reg.hasComponent<Shape>(shapeEntity) || entA == INVALID_ENTITY)
		{
			return;
		}

		const auto& s = reg.getComponent<Shape>(shapeEntity);
		auto& bindings = reg.hasComponent<ShapeParamBindings>(shapeEntity)
							 ? reg.getComponent<ShapeParamBindings>(shapeEntity)
							 : reg.addComponent<ShapeParamBindings>(shapeEntity);

		const vec2 shapePos = getShapeCurrentPos(reg, shapeEntity, s, shapeSvc);
		int posXIdx = 0;
		int posYIdx = 1;
		int angleIdx = -1;
		resolvePresetSlotIndices(s, shapeSvc, posXIdx, posYIdx, angleIdx);

		vec2 posA(0.0f);
		if (reg.isEntityAlive(entA) && reg.hasComponent<Transform>(entA))
		{
			posA = vec2(reg.getComponent<Transform>(entA).position);
		}
		vec2 posB = posA;
		if (entB != INVALID_ENTITY && reg.isEntityAlive(entB) && reg.hasComponent<Transform>(entB))
		{
			posB = vec2(reg.getComponent<Transform>(entB).position);
		}

		switch (preset)
		{
			case ShapeBindingPreset::LineAB:
			{
				if (entB == INVALID_ENTITY)
					return;
				bindings.slots[0] = {entA, INVALID_ENTITY, ShapeParamBindingSource::PosX, 0, 0, 0.0f, 0.0f, 1.0f};
				bindings.slots[1] = {entA, INVALID_ENTITY, ShapeParamBindingSource::PosY, 0, 0, 0.0f, 0.0f, 1.0f};
				bindings.slots[2] = {entB, INVALID_ENTITY, ShapeParamBindingSource::PosX, 0, 0, 0.0f, 0.0f, 1.0f};
				bindings.slots[3] = {entB, INVALID_ENTITY, ShapeParamBindingSource::PosY, 0, 0, 0.0f, 0.0f, 1.0f};
				break;
			}
			case ShapeBindingPreset::AttachDot:
			{
				if (posXIdx == -1 || posYIdx == -1)
					return;
				const vec2 off = keepOffset ? (shapePos - posA) : vec2(0.0f);
				bindings.slots[static_cast<size_t>(posXIdx)] = {
					entA, INVALID_ENTITY, ShapeParamBindingSource::PosX, 0, 0, off.x, 0.0f, 1.0f};
				bindings.slots[static_cast<size_t>(posYIdx)] = {
					entA, INVALID_ENTITY, ShapeParamBindingSource::PosY, 0, 0, off.y, 0.0f, 1.0f};
				break;
			}
			case ShapeBindingPreset::BoneRight:
			case ShapeBindingPreset::BoneUp:
			{
				if (entB == INVALID_ENTITY)
					return;
				if (posXIdx == -1 && posYIdx == -1 && angleIdx == -1)
					return;
				if (posXIdx != -1 && posYIdx != -1)
				{
					const vec2 d = posB - posA;
					const float len = glm::length(d);
					if (keepOffset && len > 1e-5f)
					{
						const vec2 right = d / len;
						const vec2 up(-right.y, right.x);
						const vec2 rel = shapePos - posA;
						const float localX = glm::dot(rel, right);
						const float localY = glm::dot(rel, up);
						bindings.slots[static_cast<size_t>(posXIdx)] = {
							entA, entB, ShapeParamBindingSource::LocalPosX, 0, 0, localX, localY, 1.0f};
						bindings.slots[static_cast<size_t>(posYIdx)] = {
							entA, entB, ShapeParamBindingSource::LocalPosY, 0, 0, localX, localY, 1.0f};
					}
					else
					{
						bindings.slots[static_cast<size_t>(posXIdx)] = {
							entA, entB, ShapeParamBindingSource::MidPosX, 0, 0, 0.0f, 0.0f, 0.5f};
						bindings.slots[static_cast<size_t>(posYIdx)] = {
							entA, entB, ShapeParamBindingSource::MidPosY, 0, 0, 0.0f, 0.0f, 0.5f};
					}
				}

				if (angleIdx != -1)
				{
					const ShapeParamBindingSource angleSrc = (preset == ShapeBindingPreset::BoneRight)
																 ? ShapeParamBindingSource::AngleFromRight
																 : ShapeParamBindingSource::AngleFromUp;
					bindings.slots[static_cast<size_t>(angleIdx)] = {entA, entB, angleSrc, 0, 0, 0.0f, 0.0f, 1.0f};
				}
				break;
			}
			case ShapeBindingPreset::StretchWidth:
			{
				if (entB == INVALID_ENTITY || s.distanceFieldId != DefaultShapes::Box)
					return;
				bindings.slots[2] = {entA, entB, ShapeParamBindingSource::Distance, 0, 0, 0.0f, 0.0f, 0.5f};
				break;
			}
			default:
				return;
		}

		reg.setComponentDirty(bindings);
		ShapeBindingSystem::update(reg);
	}

	void renderShapeBindingInspector(Entity e, Registry& registry, ServiceProvider& services,
									 const ShapeBindingPickRequest* activePick,
									 const ShapeBindingInspectorCallbacks& cb)
	{
		if (!registry.isEntityAlive(e) || !registry.hasComponent<Shape>(e))
		{
			return;
		}

		if (!ImGui::CollapsingHeader("Shape Parameter Bindings", ImGuiTreeNodeFlags_DefaultOpen))
		{
			return;
		}

		const auto& s = registry.getComponent<Shape>(e);
		const std::vector<ShapeBindingCandidate> candidates =
			cb.getCandidates ? cb.getCandidates() : std::vector<ShapeBindingCandidate>{};
		std::vector<ShapeBindingCandidate> shapeCandidates;
		if (cb.getShapeCandidates)
		{
			shapeCandidates = cb.getShapeCandidates();
		}
		else if (auto shapeArr = registry.getComponentArray<Shape>())
		{
			for (size_t i = 0; i < shapeArr->getSize(); ++i)
			{
				const Entity cand = shapeArr->getEntityAtIdx(i);
				if (cand == e || !registry.isEntityAlive(cand))
				{
					continue;
				}
				const auto& cs = shapeArr->getDataAtIdx(i);
				shapeCandidates.push_back(
					{cand, getShapeDisplayName(cs, services.shapes()) + " (#" + std::to_string(cand.id) + ")"});
			}
		}

		static bool s_keepOffset = true;
		static Entity s_presetEntA = INVALID_ENTITY;
		static Entity s_presetEntB = INVALID_ENTITY;

		if (s_presetEntA != INVALID_ENTITY && !registry.isEntityAlive(s_presetEntA))
		{
			s_presetEntA = INVALID_ENTITY;
		}
		if (s_presetEntB != INVALID_ENTITY && !registry.isEntityAlive(s_presetEntB))
		{
			s_presetEntB = INVALID_ENTITY;
		}

		// Quick presets section
		ImGui::TextDisabled("Quick Presets:");
		ImGui::Checkbox("Keep Offset", &s_keepOffset);

		const bool hasViewportPick = static_cast<bool>(cb.onStartViewportPick);
		auto triggerPreset = [&](ShapeBindingPreset preset)
		{
			if (hasViewportPick)
			{
				ShapeBindingPickRequest req;
				req.active = true;
				req.shapeEntity = e;
				req.slotIndex = -1;
				req.targetSlotAB = 0;
				req.preset = preset;
				req.presetEntityA = INVALID_ENTITY;
				req.keepOffset = s_keepOffset;
				cb.onStartViewportPick(req);
			}
			else if (s_presetEntA != INVALID_ENTITY)
			{
				if (preset != ShapeBindingPreset::AttachDot && s_presetEntB == INVALID_ENTITY)
				{
					return;
				}
				if (cb.onBeforeEdit)
					cb.onBeforeEdit();
				applyShapeBindingPreset(registry, e, preset, s_presetEntA, s_presetEntB, s_keepOffset,
										&services.shapes());
				if (cb.onModified)
					cb.onModified();
			}
		};

		if (!hasViewportPick)
		{
			renderEntityDropdown("Dot A##PresetA", s_presetEntA, candidates, false, false, nullptr, nullptr);
			renderEntityDropdown("Dot B##PresetB", s_presetEntB, candidates, false, false, nullptr, nullptr);
		}

		const float avail = ImGui::GetContentRegionAvail().x;
		const float spacing = ImGui::GetStyle().ItemSpacing.x;
		const float halfW = (avail - spacing) * 0.5f;

		if (s.distanceFieldId == DefaultShapes::Line)
		{
			const bool picking = activePick && activePick->active && activePick->shapeEntity == e &&
								 activePick->slotIndex == -1 && activePick->preset == ShapeBindingPreset::LineAB;
			if (picking)
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.55f, 0.65f, 1.0f));
			if (ImGui::Button("Bind Line (A -> B)", ImVec2(-1.0f, 22.0f)))
			{
				triggerPreset(ShapeBindingPreset::LineAB);
			}
			if (picking)
				ImGui::PopStyleColor();
		}
		else
		{
			if (ImGui::Button("Attach Dot (A)", ImVec2(halfW, 22.0f)))
			{
				triggerPreset(ShapeBindingPreset::AttachDot);
			}
			ImGui::SameLine();
			if (ImGui::Button("Bone Right (A->B)", ImVec2(halfW, 22.0f)))
			{
				triggerPreset(ShapeBindingPreset::BoneRight);
			}
			if (ImGui::Button("Bone Up (A->B)", ImVec2(halfW, 22.0f)))
			{
				triggerPreset(ShapeBindingPreset::BoneUp);
			}
			if (s.distanceFieldId == DefaultShapes::Box)
			{
				ImGui::SameLine();
				if (ImGui::Button("Stretch Width", ImVec2(halfW, 22.0f)))
				{
					triggerPreset(ShapeBindingPreset::StretchWidth);
				}
			}
		}

		if (activePick && activePick->active && activePick->shapeEntity == e)
		{
			if (activePick->slotIndex == -1)
			{
				ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f), activePick->presetEntityA == INVALID_ENTITY
																		? "Click Dot A in viewport (Esc/RMB cancel)"
																		: "Click Dot B in viewport (Esc/RMB cancel)");
			}
			else if (activePick->pickShape)
			{
				ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f), "Click Shape for slot %d (Esc/RMB cancel)",
								   activePick->slotIndex);
			}
			else
			{
				ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f), "Click Dot %s for slot %d (Esc/RMB cancel)",
								   activePick->targetSlotAB == 0 ? "A" : "B", activePick->slotIndex);
			}
		}

		ImGui::Separator();

		const bool hasBindingsComp = registry.hasComponent<ShapeParamBindings>(e);
		ShapeParamBindings* bindings = hasBindingsComp ? &registry.getComponent<ShapeParamBindings>(e) : nullptr;
		bool anyModified = false;

		for (int p = 0; p < static_cast<int>(ShapeParamBindings::MAX_SLOTS); ++p)
		{
			const ShapeParamBinding current = bindings ? bindings->slots[static_cast<size_t>(p)] : ShapeParamBinding{};
			const bool isBound = (current.source != ShapeParamBindingSource::None);
			std::string paramLabel = getShapeParamLabel(s, services.shapes(), p);

			ImGui::PushID(p);
			std::string header;
			if (!isBound)
			{
				header = paramLabel + " (unbound)";
			}
			else if (bindingUsesShapeParam(current.source))
			{
				const Entity srcEnt = (current.entityA == INVALID_ENTITY) ? e : current.entityA;
				std::string srcParamName = "Param " + std::to_string(current.sourceParam);
				if (registry.isEntityAlive(srcEnt) && registry.hasComponent<Shape>(srcEnt))
				{
					srcParamName = getShapeParamLabel(registry.getComponent<Shape>(srcEnt), services.shapes(),
													  static_cast<int>(current.sourceParam));
				}
				header = paramLabel + " : Shape Param (" + srcParamName + ")";
			}
			else
			{
				header = paramLabel + " : " + getBindingSourceLabel(current.source);
			}

			ImGuiTreeNodeFlags nodeFlags = ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth;
			if (isBound)
			{
				nodeFlags |= ImGuiTreeNodeFlags_DefaultOpen;
			}
			if (ImGui::TreeNodeEx("##slot", nodeFlags, "%s", header.c_str()))
			{
				int srcIdx = findBindingSourceIndex(current.source);
				static const char* sourceNames[] = {
					"None",
					"Pos X (A)",
					"Pos Y (A)",
					"Pos Z (A)",
					"Rot Z (A)",
					"Mid Pos X (A,B)",
					"Mid Pos Y (A,B)",
					"Local Pos X (A->B)",
					"Local Pos Y (A->B)",
					"Angle Right (A->B)",
					"Angle Up (A->B)",
					"Distance (A,B)",
					"Shape Param",
				};
				if (ImGui::Combo("Source", &srcIdx, sourceNames, IM_ARRAYSIZE(sourceNames)))
				{
					if (cb.onBeforeEdit)
						cb.onBeforeEdit();
					if (!bindings)
					{
						bindings = &registry.addComponent<ShapeParamBindings>(e);
					}
					auto& slot = bindings->slots[static_cast<size_t>(p)];
					const ShapeParamBindingSource newSrc = kBindingSources[srcIdx];
					if (newSrc == ShapeParamBindingSource::None)
					{
						slot = ShapeParamBinding{};
					}
					else
					{
						const ShapeParamBindingSource oldSrc = slot.source;
						slot.source = newSrc;
						if (bindingUsesShapeParam(newSrc))
						{
							if (!bindingUsesShapeParam(oldSrc))
							{
								slot.sourceParam = static_cast<uint8_t>(p);
							}
							slot.entityB = INVALID_ENTITY;
							if (slot.entityA != INVALID_ENTITY &&
								(!registry.isEntityAlive(slot.entityA) || !registry.hasComponent<Shape>(slot.entityA)))
							{
								slot.entityA = INVALID_ENTITY;
							}
						}
						else if (bindingUsesShapeParam(oldSrc))
						{
							slot.sourceParam = 0;
							if (slot.entityA != INVALID_ENTITY && (!registry.isEntityAlive(slot.entityA) ||
																   !registry.hasComponent<Transform>(slot.entityA)))
							{
								slot.entityA = INVALID_ENTITY;
							}
						}
						if (oldSrc == ShapeParamBindingSource::None)
						{
							slot.scale = (newSrc == ShapeParamBindingSource::MidPosX ||
										  newSrc == ShapeParamBindingSource::MidPosY)
											 ? 0.5f
											 : 1.0f;
						}
						else if ((newSrc == ShapeParamBindingSource::MidPosX ||
								  newSrc == ShapeParamBindingSource::MidPosY) &&
								 (oldSrc != ShapeParamBindingSource::MidPosX &&
								  oldSrc != ShapeParamBindingSource::MidPosY))
						{
							slot.scale = 0.5f;
						}
					}
					registry.setComponentDirty(*bindings);
					anyModified = true;
				}

				if (bindings && bindings->slots[static_cast<size_t>(p)].source != ShapeParamBindingSource::None)
				{
					auto& slot = bindings->slots[static_cast<size_t>(p)];
					const bool pickingA = activePick && activePick->active && activePick->shapeEntity == e &&
										  activePick->slotIndex == p && activePick->targetSlotAB == 0;
					if (bindingUsesShapeParam(slot.source))
					{
						if (renderEntityDropdown("Source Shape", slot.entityA, shapeCandidates, hasViewportPick,
												 pickingA && activePick->pickShape, cb.onBeforeEdit,
												 [&]()
												 {
													 ShapeBindingPickRequest req;
													 req.active = true;
													 req.shapeEntity = e;
													 req.slotIndex = p;
													 req.targetSlotAB = 0;
													 req.preset = ShapeBindingPreset::None;
													 req.pickShape = true;
													 cb.onStartViewportPick(req);
												 }))
						{
							registry.setComponentDirty(*bindings);
							anyModified = true;
						}

						const Entity srcEnt = (slot.entityA == INVALID_ENTITY) ? e : slot.entityA;
						const Shape* srcShapePtr =
							(registry.isEntityAlive(srcEnt) && registry.hasComponent<Shape>(srcEnt))
								? &registry.getComponent<Shape>(srcEnt)
								: nullptr;
						auto formatSrcParam = [&](int idx) -> std::string
						{
							std::string lbl = srcShapePtr ? getShapeParamLabel(*srcShapePtr, services.shapes(), idx)
														  : ("Param " + std::to_string(idx));
							if (srcEnt == e && idx == p)
							{
								lbl += " (self - ignored)";
							}
							return lbl;
						};

						const std::string srcParamPreview = formatSrcParam(static_cast<int>(slot.sourceParam));
						if (ImGui::BeginCombo("Source Param", srcParamPreview.c_str()))
						{
							for (int sp = 0; sp < static_cast<int>(ShapeParamBindings::MAX_SLOTS); ++sp)
							{
								const bool isSameSelfSlot = (srcEnt == e && sp == p);
								const bool selected = (static_cast<int>(slot.sourceParam) == sp);
								ImGui::PushID(sp);
								if (isSameSelfSlot)
								{
									ImGui::BeginDisabled();
								}
								if (ImGui::Selectable(formatSrcParam(sp).c_str(), selected))
								{
									if (cb.onBeforeEdit)
										cb.onBeforeEdit();
									slot.sourceParam = static_cast<uint8_t>(sp);
									registry.setComponentDirty(*bindings);
									anyModified = true;
								}
								if (selected)
								{
									ImGui::SetItemDefaultFocus();
								}
								if (isSameSelfSlot)
								{
									ImGui::EndDisabled();
								}
								ImGui::PopID();
							}
							ImGui::EndCombo();
						}
					}
					else
					{
						if (renderEntityDropdown("Entity A", slot.entityA, candidates, hasViewportPick,
												 pickingA && !activePick->pickShape, cb.onBeforeEdit,
												 [&]()
												 {
													 ShapeBindingPickRequest req;
													 req.active = true;
													 req.shapeEntity = e;
													 req.slotIndex = p;
													 req.targetSlotAB = 0;
													 req.preset = ShapeBindingPreset::None;
													 req.pickShape = false;
													 cb.onStartViewportPick(req);
												 }))
						{
							registry.setComponentDirty(*bindings);
							anyModified = true;
						}

						if (bindingUsesEntityB(slot.source))
						{
							const bool pickingB = activePick && activePick->active && activePick->shapeEntity == e &&
												  activePick->slotIndex == p && activePick->targetSlotAB == 1;
							if (renderEntityDropdown("Entity B", slot.entityB, candidates, hasViewportPick, pickingB,
													 cb.onBeforeEdit,
													 [&]()
													 {
														 ShapeBindingPickRequest req;
														 req.active = true;
														 req.shapeEntity = e;
														 req.slotIndex = p;
														 req.targetSlotAB = 1;
														 req.preset = ShapeBindingPreset::None;
														 req.pickShape = false;
														 cb.onStartViewportPick(req);
													 }))
							{
								registry.setComponentDirty(*bindings);
								anyModified = true;
							}
						}
					}

					if (slot.source == ShapeParamBindingSource::LocalPosX ||
						slot.source == ShapeParamBindingSource::LocalPosY)
					{
						const float prevX = slot.offset;
						const float prevY = slot.offsetY;
						const bool cx = ImGui::DragFloat("Local X", &slot.offset, 0.05f);
						if (ImGui::IsItemActivated() && cb.onBeforeEdit)
						{
							const float curX = slot.offset;
							slot.offset = prevX;
							cb.onBeforeEdit();
							slot.offset = curX;
						}
						const bool cy = ImGui::DragFloat("Local Y", &slot.offsetY, 0.05f);
						if (ImGui::IsItemActivated() && cb.onBeforeEdit)
						{
							const float curY = slot.offsetY;
							slot.offsetY = prevY;
							cb.onBeforeEdit();
							slot.offsetY = curY;
						}
						if (cx || cy)
						{
							registry.setComponentDirty(*bindings);
							anyModified = true;
						}

						if (ImGui::SmallButton("Capture Offset"))
						{
							const Entity entA = (slot.entityA == INVALID_ENTITY) ? e : slot.entityA;
							const Entity entB = (slot.entityB == INVALID_ENTITY) ? e : slot.entityB;
							if (registry.isEntityAlive(entA) && registry.hasComponent<Transform>(entA) &&
								registry.isEntityAlive(entB) && registry.hasComponent<Transform>(entB))
							{
								const vec2 pA(registry.getComponent<Transform>(entA).position);
								const vec2 pB(registry.getComponent<Transform>(entB).position);
								const vec2 d = pB - pA;
								const float len = glm::length(d);
								if (len > 1e-5f)
								{
									if (cb.onBeforeEdit)
										cb.onBeforeEdit();
									const vec2 right = d / len;
									const vec2 up(-right.y, right.x);
									const vec2 rel = getShapeCurrentPos(registry, e, s, &services.shapes()) - pA;
									slot.offset = glm::dot(rel, right);
									slot.offsetY = glm::dot(rel, up);
									registry.setComponentDirty(*bindings);
									anyModified = true;
								}
							}
						}
					}
					else
					{
						const float prevOff = slot.offset;
						const bool cOff = ImGui::DragFloat("Offset", &slot.offset, 0.05f);
						if (ImGui::IsItemActivated() && cb.onBeforeEdit)
						{
							const float curOff = slot.offset;
							slot.offset = prevOff;
							cb.onBeforeEdit();
							slot.offset = curOff;
						}
						if (cOff)
						{
							registry.setComponentDirty(*bindings);
							anyModified = true;
						}

						const char* scaleLabel = (slot.source == ShapeParamBindingSource::MidPosX ||
												  slot.source == ShapeParamBindingSource::MidPosY)
													 ? "Weight (t)"
													 : "Scale";
						const float prevScale = slot.scale;
						const bool cScale = ImGui::DragFloat(scaleLabel, &slot.scale, 0.02f);
						if (ImGui::IsItemActivated() && cb.onBeforeEdit)
						{
							const float curScale = slot.scale;
							slot.scale = prevScale;
							cb.onBeforeEdit();
							slot.scale = curScale;
						}
						if (cScale)
						{
							registry.setComponentDirty(*bindings);
							anyModified = true;
						}
					}
				}

				ImGui::TreePop();
			}
			ImGui::PopID();
		}

		if (bindings && bindings->hasAnyBinding())
		{
			if (ImGui::Button("Clear All Bindings", ImVec2(-1.0f, 22.0f)))
			{
				if (cb.onBeforeEdit)
					cb.onBeforeEdit();
				registry.getComponentManager<ShapeParamBindings>()->removeData(e);
				registry.freeRemovedComponents();
				bindings = nullptr;
				anyModified = true;
			}
		}

		if (anyModified)
		{
			ShapeBindingSystem::update(registry);
			if (cb.onModified)
			{
				cb.onModified();
			}
		}
	}
} // namespace WeirdEngine::Tools::Shared

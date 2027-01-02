#include "scene-editor/ui/ViewportInteraction.h"
#include "scene-editor/services/SceneOperations.h"
#include "scene-editor/ui/LightingEditorView.h"
#include "shared/EditorCameraInput.h"
#include "shared/ShapeBindingInspectorWidget.h"
#include "shared/ShapeEditorUtils.h"
#include "ToolsSession.h"
#include "UndoHistory.h"
#include "weird-renderer/components/Light2DComponent.h"
#include "weird-renderer/scene/Light.h"

#include "weird-engine.h"
#include "weird-engine/components/ShapeParamBindings.h"
#include "weird-engine/components/Transform.h"
#include "weird-engine/math/Default2DSDFs.h"
#include "weird-engine/systems/ShapeBindingSystem.h"
#include "weird-renderer/components/Camera.h"
#include "weird-renderer/components/Shape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <imgui.h>
#include <limits>
#include <unordered_set>

namespace WeirdEngine::Tools::SceneEd
{
	namespace
	{
		constexpr float kGizmoAxisLengthPx = 40.0f;
		constexpr float kGizmoHandleHitRadiusPx = 9.5f;
		constexpr float kGizmoCenterHitRadiusPx = 8.5f;
		constexpr float kGizmoHandleDrawRadiusPx = 5.5f;
		constexpr float kGizmoHandleHoverRadiusPx = 7.5f;
		constexpr float kLightDirHandlePx = 68.0f;
		constexpr float kTwoPi = 6.28318530718f;
		constexpr float kArrowNudgeStep = 0.1f;
		constexpr float kArrowNudgeRepeatDelay = 0.30f;
		constexpr float kArrowNudgeRepeatRate = 0.05f;

		vec2 rotateVec2(vec2 v, float angleRad)
		{
			const float c = std::cos(angleRad);
			const float s = std::sin(angleRad);
			return vec2(v.x * c - v.y * s, v.x * s + v.y * c);
		}

		struct GizmoLayout
		{
			bool visible = false;
			bool isLine = false;
			bool isVerticalOnly = false;
			bool isLight = false;
			Light2DType lightType = Light2DType::Directional;
			vec2 lightDir{0.70710678f, 0.70710678f};
			float lightRadius = 10.0f;
			float lightConeAngleDeg = 45.0f;
			Entity targetEntity = INVALID_ENTITY;
			vec2 centerWorld{0.0f, 0.0f};
			vec2 lineStartWorld{0.0f, 0.0f};
			vec2 lineEndWorld{0.0f, 0.0f};
		};

		struct LightHandlesPx
		{
			bool hasDir = false;
			bool hasRadius = false;
			bool hasCone = false;
			ImVec2 dirPx{0.0f, 0.0f};
			ImVec2 radiusPx{0.0f, 0.0f};
			ImVec2 conePx{0.0f, 0.0f};
		};

		LightHandlesPx computeLightHandlesPx(const GizmoLayout& layout, const Transform& cam, float winH)
		{
			LightHandlesPx h;
			if (!layout.isLight || cam.position.z == 0.0f)
			{
				return h;
			}

			const ImVec2 centerPx = Shared::worldToImGuiScreen(cam, winH, layout.centerWorld);
			const float worldPerPixel = (std::max)(1e-5f, std::abs(cam.position.z) / (std::max)(1.0f, winH * 0.5f));
			const vec2 fallbackDir =
				(layout.lightType == Light2DType::Cone) ? vec2(0.0f, -1.0f) : vec2(0.70710678f, 0.70710678f);
			const vec2 dir = WeirdRenderer::normalizeLightDirection2D(layout.lightDir, fallbackDir);

			if (layout.lightType == Light2DType::Directional || layout.lightType == Light2DType::Cone)
			{
				h.hasDir = true;
				h.dirPx = ImVec2(centerPx.x + dir.x * kLightDirHandlePx, centerPx.y - dir.y * kLightDirHandlePx);
			}
			if (layout.lightType == Light2DType::Point)
			{
				h.hasRadius = true;
				const vec2 diag(0.70710678f, 0.70710678f);
				h.radiusPx = Shared::worldToImGuiScreen(cam, winH, layout.centerWorld + diag * layout.lightRadius);
			}
			else if (layout.lightType == Light2DType::Cone)
			{
				const float halfRad = glm::radians(std::clamp(layout.lightConeAngleDeg, 0.5f, 180.0f));
				h.hasRadius = true;
				const vec2 negEdge = rotateVec2(dir, -halfRad);
				h.radiusPx = Shared::worldToImGuiScreen(cam, winH, layout.centerWorld + negEdge * layout.lightRadius);

				h.hasCone = true;
				const vec2 posEdge = rotateVec2(dir, halfRad);
				const float coneLenWorld =
					std::clamp(layout.lightRadius, worldPerPixel * 48.0f, worldPerPixel * 105.0f);
				h.conePx = Shared::worldToImGuiScreen(cam, winH, layout.centerWorld + posEdge * coneLenWorld);
			}
			return h;
		}

		ImU32 toLightImColor(const glm::vec4& color, float alphaScale)
		{
			const int r = static_cast<int>(std::clamp(color.r, 0.0f, 1.0f) * 255.0f);
			const int g = static_cast<int>(std::clamp(color.g, 0.0f, 1.0f) * 255.0f);
			const int b = static_cast<int>(std::clamp(color.b, 0.0f, 1.0f) * 255.0f);
			const int a = static_cast<int>(std::clamp(alphaScale, 0.0f, 1.0f) * 255.0f);
			return IM_COL32(r, g, b, a);
		}

		void drawLight2DGizmo(ImDrawList* dl, const Light2DComponent& light, const Transform& t, const Transform& cam,
							  float winH, bool selected, bool active, bool overflowed)
		{
			const vec2 centerWorld(t.position.x, t.position.y);
			const ImVec2 c = Shared::worldToImGuiScreen(cam, winH, centerWorld);
			const float worldPerPixel = (std::max)(1e-5f, std::abs(cam.position.z) / (std::max)(1.0f, winH * 0.5f));
			const float alphaBase = active ? (selected ? 0.95f : 0.65f) : (selected ? 0.55f : 0.30f);
			const ImU32 tintCol = overflowed ? IM_COL32(255, 115, 80, static_cast<int>(alphaBase * 255.0f))
											 : toLightImColor(light.color, alphaBase);
			const ImU32 rangeCol = overflowed
									   ? IM_COL32(255, 115, 80, selected ? 180 : 65)
									   : toLightImColor(light.color, selected ? 0.65f : (active ? 0.22f : 0.10f));
			const ImU32 darkFill = IM_COL32(18, 22, 30, 210);
			const vec2 fallbackDir =
				(light.type == Light2DType::Cone) ? vec2(0.0f, -1.0f) : vec2(0.70710678f, 0.70710678f);
			const vec2 dir = WeirdRenderer::normalizeLightDirection2D(light.direction, fallbackDir);

			if (light.type == Light2DType::Directional)
			{
				const ImVec2 tip(c.x + dir.x * (selected ? kLightDirHandlePx : 36.0f),
								 c.y - dir.y * (selected ? kLightDirHandlePx : 36.0f));
				dl->AddLine(c, tip, tintCol, selected ? 2.2f : 1.6f);
				const vec2 perp(-dir.y, dir.x);
				const ImVec2 headA(tip.x - dir.x * 8.0f + perp.x * 4.5f, tip.y + dir.y * 8.0f - perp.y * 4.5f);
				const ImVec2 headB(tip.x - dir.x * 8.0f - perp.x * 4.5f, tip.y + dir.y * 8.0f + perp.y * 4.5f);
				dl->AddTriangleFilled(tip, headA, headB, tintCol);

				dl->AddCircleFilled(c, 7.5f, darkFill);
				dl->AddCircleFilled(c, 4.5f, tintCol);
				for (int i = 0; i < 8; ++i)
				{
					const float a = kTwoPi * (static_cast<float>(i) / 8.0f);
					const float ca = std::cos(a);
					const float sa = std::sin(a);
					dl->AddLine(ImVec2(c.x + ca * 8.5f, c.y + sa * 8.5f), ImVec2(c.x + ca * 12.5f, c.y + sa * 12.5f),
								tintCol, 1.5f);
				}
			}
			else if (light.type == Light2DType::Point)
			{
				const float radiusPx = std::max(0.0f, light.radius) / worldPerPixel;
				if (radiusPx > 4.0f)
				{
					constexpr int kSegs = 48;
					ImVec2 pts[kSegs];
					for (int i = 0; i < kSegs; ++i)
					{
						const float a = kTwoPi * (static_cast<float>(i) / static_cast<float>(kSegs));
						pts[i] = ImVec2(c.x + std::cos(a) * radiusPx, c.y + std::sin(a) * radiusPx);
					}
					if (selected)
					{
						Shared::drawDottedPolyline(dl, pts, kSegs, true, rangeCol, 1.6f);
					}
					else
					{
						dl->AddCircle(c, radiusPx, rangeCol, kSegs, 1.0f);
					}
				}
				dl->AddCircleFilled(c, 8.5f, darkFill);
				dl->AddCircle(c, 8.5f, tintCol, 0, selected ? 2.2f : 1.5f);
				dl->AddCircleFilled(c, 4.2f, tintCol);
			}
			else // Cone
			{
				const float radius = std::max(0.0f, light.radius);
				const float halfRad = glm::radians(std::clamp(light.coneAngle, 0.5f, 180.0f));
				const float innerRad =
					glm::radians(std::max(0.0f, std::clamp(light.coneAngle, 0.5f, 180.0f) - light.conePenumbra));
				const float radiusPx = radius / worldPerPixel;

				if (radiusPx > 4.0f)
				{
					const vec2 sideA = rotateVec2(dir, halfRad);
					const vec2 sideB = rotateVec2(dir, -halfRad);
					const ImVec2 endA(c.x + sideA.x * radiusPx, c.y - sideA.y * radiusPx);
					const ImVec2 endB(c.x + sideB.x * radiusPx, c.y - sideB.y * radiusPx);
					dl->AddLine(c, endA, rangeCol, selected ? 1.8f : 1.1f);
					dl->AddLine(c, endB, rangeCol, selected ? 1.8f : 1.1f);

					constexpr int kArcSegs = 28;
					ImVec2 arcPts[kArcSegs + 1];
					for (int i = 0; i <= kArcSegs; ++i)
					{
						const float tNorm = static_cast<float>(i) / static_cast<float>(kArcSegs);
						const float a = -halfRad + (2.0f * halfRad) * tNorm;
						const vec2 p = rotateVec2(dir, a);
						arcPts[i] = ImVec2(c.x + p.x * radiusPx, c.y - p.y * radiusPx);
					}
					if (selected)
					{
						Shared::drawDottedPolyline(dl, arcPts, kArcSegs + 1, false, rangeCol, 1.5f);
						if (innerRad > 0.01f && innerRad < halfRad - 0.01f)
						{
							const ImU32 penCol = toLightImColor(light.color, 0.30f);
							const vec2 inA = rotateVec2(dir, innerRad);
							const vec2 inB = rotateVec2(dir, -innerRad);
							dl->AddLine(c, ImVec2(c.x + inA.x * radiusPx, c.y - inA.y * radiusPx), penCol, 1.0f);
							dl->AddLine(c, ImVec2(c.x + inB.x * radiusPx, c.y - inB.y * radiusPx), penCol, 1.0f);
						}
					}
					else
					{
						dl->AddPolyline(arcPts, kArcSegs + 1, rangeCol, 0, 1.0f);
					}
				}

				if (selected)
				{
					dl->AddLine(c, ImVec2(c.x + dir.x * kLightDirHandlePx, c.y - dir.y * kLightDirHandlePx), tintCol,
								2.0f);
				}

				const vec2 perp(-dir.y, dir.x);
				const ImVec2 nose(c.x + dir.x * 10.0f, c.y - dir.y * 10.0f);
				const ImVec2 backA(c.x - dir.x * 6.0f + perp.x * 6.5f, c.y + dir.y * 6.0f - perp.y * 6.5f);
				const ImVec2 backB(c.x - dir.x * 6.0f - perp.x * 6.5f, c.y + dir.y * 6.0f + perp.y * 6.5f);
				dl->AddTriangleFilled(nose, backA, backB, darkFill);
				dl->AddTriangle(nose, backA, backB, tintCol, selected ? 2.0f : 1.5f);
				dl->AddCircleFilled(c, 3.0f, tintCol);
			}
		}

		ImVec2 worldToImGuiScreen(const Transform& cam, float winH, vec2 worldPos)
		{
			return Shared::worldToImGuiScreen(cam, winH, worldPos);
		}

		float distPx(ImVec2 a, ImVec2 b)
		{
			return std::hypot(a.x - b.x, a.y - b.y);
		}

		void gatherEffectiveSelection(const EditorContext& ctx, std::unordered_set<Entity>& outEntities,
									  std::unordered_set<uint32_t>& outClusters)
		{
			outClusters = ctx.selectedClusterIds;
			if (ctx.selectedClusterId != 0)
			{
				outClusters.insert(ctx.selectedClusterId);
			}
			outEntities = ctx.selectedEntities;
			if (ctx.selectedEntity != INVALID_ENTITY)
			{
				outEntities.insert(ctx.selectedEntity);
			}
			if (ctx.selectedGroupId != 0)
			{
				if (const auto* g = ctx.findGroup(ctx.selectedGroupId))
				{
					for (Entity ge : g->entities)
					{
						outEntities.insert(ge);
					}
					for (uint32_t gc : g->clusterIds)
					{
						outClusters.insert(gc);
					}
				}
			}

			const Entity camEntity = ctx.services ? ctx.services->render().getCameraEntity() : INVALID_ENTITY;
			for (uint32_t cId : outClusters)
			{
				if (const auto* c = ctx.services->clusters().getById(cId))
				{
					for (Entity member : c->entities)
					{
						outEntities.erase(member);
					}
				}
			}
			for (auto it = outEntities.begin(); it != outEntities.end();)
			{
				Entity e = *it;
				if (e == INVALID_ENTITY || e == camEntity || ctx.registry == nullptr ||
					ctx.registry->isEntityDestroyed(e))
				{
					it = outEntities.erase(it);
				}
				else
				{
					++it;
				}
			}
			for (auto it = outClusters.begin(); it != outClusters.end();)
			{
				if (ctx.services == nullptr || ctx.services->clusters().getById(*it) == nullptr)
				{
					it = outClusters.erase(it);
				}
				else
				{
					++it;
				}
			}
		}

		GizmoLayout computeActiveGizmoLayout(const EditorContext& ctx, const SceneOperations& sceneOps,
											 const Transform& cam)
		{
			GizmoLayout layout;
			if (ctx.registry == nullptr || ctx.services == nullptr)
			{
				return layout;
			}

			std::unordered_set<Entity> entities;
			std::unordered_set<uint32_t> clusters;
			gatherEffectiveSelection(ctx, entities, clusters);
			if (entities.empty() && clusters.empty())
			{
				return layout;
			}

			layout.visible = true;
			if (entities.size() == 1 && clusters.empty())
			{
				Entity e = *entities.begin();
				layout.targetEntity = e;
				if (ctx.registry->hasComponent<Shape>(e))
				{
					const auto& s = ctx.registry->getComponent<Shape>(e);
					if (s.distanceFieldId == DefaultShapes::Line)
					{
						layout.isLine = true;
						layout.lineStartWorld = sceneOps.getLineEndpoint(e, 0);
						layout.lineEndWorld = sceneOps.getLineEndpoint(e, 1);
						layout.centerWorld = (layout.lineStartWorld + layout.lineEndWorld) * 0.5f;
						return layout;
					}
					if (s.distanceFieldId == DefaultShapes::SineWave)
					{
						const bool hasTrans = ctx.registry->hasComponent<Transform>(e);
						layout.isVerticalOnly = !hasTrans;
						layout.centerWorld = hasTrans
												 ? sceneOps.getEntityPosition(e)
												 : vec2(cam.position.x, s.parameters[DefaultShapes::SineWave::Offset]);
						return layout;
					}
				}
				if (ctx.registry->hasComponent<Light2DComponent>(e) && ctx.registry->hasComponent<Transform>(e))
				{
					const auto& lc = ctx.registry->getComponent<Light2DComponent>(e);
					layout.isLight = true;
					layout.lightType = lc.type;
					layout.lightDir = lc.direction;
					layout.lightRadius = lc.radius;
					layout.lightConeAngleDeg = lc.coneAngle;
					layout.centerWorld = vec2(ctx.registry->getComponent<Transform>(e).position);
					return layout;
				}
				layout.centerWorld = sceneOps.getEntityPosition(e);
				return layout;
			}

			if (clusters.size() == 1 && entities.empty())
			{
				if (const auto* c = ctx.services->clusters().getById(*clusters.begin()))
				{
					layout.centerWorld = c->position;
					return layout;
				}
			}

			vec2 accum(0.0f);
			size_t count = 0;
			for (Entity e : entities)
			{
				accum += sceneOps.getEntityPosition(e);
				++count;
			}
			for (uint32_t cId : clusters)
			{
				if (const auto* c = ctx.services->clusters().getById(cId))
				{
					accum += c->position;
					++count;
				}
			}
			if (count > 0)
			{
				layout.centerWorld = accum / static_cast<float>(count);
			}
			return layout;
		}

		ViewportGizmoHandle hitTestGizmoHandle(const GizmoLayout& layout, const Transform& cam, float winH,
											   vec2 worldPos)
		{
			if (!layout.visible || cam.position.z == 0.0f)
			{
				return ViewportGizmoHandle::None;
			}

			const ImVec2 mousePx = worldToImGuiScreen(cam, winH, worldPos);
			if (layout.isLine)
			{
				const ImVec2 startPx = worldToImGuiScreen(cam, winH, layout.lineStartWorld);
				const ImVec2 endPx = worldToImGuiScreen(cam, winH, layout.lineEndWorld);
				const float lineLenPx = distPx(startPx, endPx);
				const float hitRadius =
					(lineLenPx < 22.0f) ? (std::max)(5.0f, lineLenPx * 0.30f) : kGizmoHandleHitRadiusPx;

				if (distPx(mousePx, endPx) <= hitRadius)
				{
					return ViewportGizmoHandle::LineEnd;
				}
				if (distPx(mousePx, startPx) <= hitRadius)
				{
					return ViewportGizmoHandle::LineStart;
				}
				return ViewportGizmoHandle::None;
			}

			const ImVec2 centerPx = worldToImGuiScreen(cam, winH, layout.centerWorld);
			if (distPx(mousePx, centerPx) <= kGizmoCenterHitRadiusPx)
			{
				return ViewportGizmoHandle::MoveFree;
			}

			if (layout.isLight)
			{
				const LightHandlesPx lh = computeLightHandlesPx(layout, cam, winH);
				if (lh.hasDir && distPx(mousePx, lh.dirPx) <= kGizmoHandleHitRadiusPx)
				{
					return ViewportGizmoHandle::LightDirection;
				}
				if (lh.hasRadius && distPx(mousePx, lh.radiusPx) <= kGizmoHandleHitRadiusPx)
				{
					return ViewportGizmoHandle::LightRadius;
				}
				if (lh.hasCone && distPx(mousePx, lh.conePx) <= kGizmoHandleHitRadiusPx)
				{
					return ViewportGizmoHandle::LightConeAngle;
				}
			}

			if (!layout.isVerticalOnly)
			{
				const ImVec2 xTipPx(centerPx.x + kGizmoAxisLengthPx, centerPx.y);
				const bool nearXTip = distPx(mousePx, xTipPx) <= kGizmoHandleHitRadiusPx;
				const bool onXStem = (mousePx.x >= centerPx.x + 10.0f && mousePx.x <= xTipPx.x &&
									  std::abs(mousePx.y - centerPx.y) <= 5.5f);
				if (nearXTip || onXStem)
				{
					return ViewportGizmoHandle::MoveX;
				}
			}

			const ImVec2 yTipPx(centerPx.x, centerPx.y - kGizmoAxisLengthPx);
			const bool nearYTip = distPx(mousePx, yTipPx) <= kGizmoHandleHitRadiusPx;
			const bool onYStem =
				(mousePx.y <= centerPx.y - 10.0f && mousePx.y >= yTipPx.y && std::abs(mousePx.x - centerPx.x) <= 5.5f);
			if (nearYTip || onYStem)
			{
				return ViewportGizmoHandle::MoveY;
			}

			return ViewportGizmoHandle::None;
		}

		void drawHandleCircle(ImDrawList* dl, ImVec2 centerPx, float radiusPx, ImU32 ringCol, ImU32 fillCol)
		{
			dl->AddCircleFilled(centerPx, radiusPx, fillCol);
			dl->AddCircle(centerPx, radiusPx, ringCol, 0, 2.0f);
		}

		void drawTextPill(ImDrawList* dl, ImVec2 pos, ImU32 bgCol, ImU32 borderCol, ImU32 textCol, const char* text)
		{
			const ImVec2 sz = ImGui::CalcTextSize(text);
			const ImVec2 pad(6.0f, 3.0f);
			const ImVec2 maxP(pos.x + sz.x + pad.x * 2.0f, pos.y + sz.y + pad.y * 2.0f);
			dl->AddRectFilled(pos, maxP, bgCol, 4.0f);
			dl->AddRect(pos, maxP, borderCol, 4.0f, 0, 1.0f);
			dl->AddText(ImVec2(pos.x + pad.x, pos.y + pad.y), textCol, text);
		}
	} // namespace
	void ViewportInteraction::handleHotkeys(EditorContext& ctx, SceneOperations& sceneOps)
	{
		ImGuiIO& io = ImGui::GetIO();
		if (io.WantCaptureKeyboard || io.WantTextInput || ctx.unsavedPrompt.isOpenOrPending() ||
			ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
		{
			return;
		}

		const bool ctrlHeld = io.KeyCtrl || ctx.services->input().getKey(Input::LeftCtrl);
		const bool altHeld = io.KeyAlt;

		if (ctx.services->input().getKeyDown(Input::Esc))
		{
			if (ctx.bindingPick.active)
			{
				ctx.clearBindingPickState();
			}
			else if (ctx.isBoxSelecting)
			{
				ctx.selectedGroupId = 0;
				ctx.selectedEntities = ctx.boxSelectBaseEntities;
				ctx.selectedClusterIds = ctx.boxSelectBaseClusterIds;
				ctx.selectedEntity = ctx.selectedEntities.empty() ? INVALID_ENTITY : *ctx.selectedEntities.begin();
				ctx.selectedClusterId = ctx.selectedClusterIds.empty() ? 0 : *ctx.selectedClusterIds.begin();
				ctx.clearBoxSelectState();
			}
			else
			{
				sceneOps.deselectAll();
			}
		}

		if (ctrlHeld || altHeld)
		{
			return;
		}

		if (ctx.services->input().getKeyDown(Input::Space))
		{
			sceneOps.toggleSimulation();
		}
		if (!ctx.isSimulating && !ctx.isDragging && !ctx.isBoxSelecting && ctx.services->input().getKeyDown(Input::X))
		{
			sceneOps.deleteSelected();
		}
		if (ctx.services->input().getKeyDown(Input::F))
		{
			resetCamera(ctx);
		}
		if (ctx.services->input().getKeyDown(Input::C))
		{
			ctx.selectIndividualClusterEntities = !ctx.selectIndividualClusterEntities;
		}
	}

	void ViewportInteraction::handleCustomUIShortcuts(EditorContext& ctx, SceneOperations& sceneOps)
	{
		const bool modalBlocking =
			ctx.unsavedPrompt.isOpenOrPending() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
		if (modalBlocking)
		{
			return;
		}

		const bool allowUndo = !ctx.isSimulating && !ctx.isDragging && !ctx.isBoxSelecting && !ctx.isArrowNudging &&
							   !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
		switch (Tools::pollUndoShortcut(allowUndo))
		{
			case Tools::UndoShortcutAction::Undo:
				sceneOps.undo();
				return;
			case Tools::UndoShortcutAction::Redo:
				sceneOps.redo();
				return;
			case Tools::UndoShortcutAction::None:
				break;
		}

		const ImGuiIO& io = ImGui::GetIO();
		if (io.WantTextInput || ImGui::IsAnyItemActive())
		{
			return;
		}

		if (!io.KeyCtrl && !io.KeyAlt && !io.KeyShift)
		{
			if (!ctx.isSimulating && !ctx.isDragging && !ctx.isBoxSelecting &&
				(ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)))
			{
				sceneOps.deleteSelected();
			}
			return;
		}

		if (!io.KeyCtrl || io.KeyAlt)
		{
			return;
		}

		if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_N, false))
		{
			sceneOps.requestNewScene();
		}
		else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_O, false))
		{
			sceneOps.requestOpenLoadSceneDialog();
		}
		else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false))
		{
			sceneOps.saveScenePrompt();
		}
		else if (!ctx.isSimulating && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_G, false))
		{
			sceneOps.ungroupSelected();
		}
		else if (!ctx.isSimulating && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_G, false))
		{
			sceneOps.groupSelected();
		}
		else if (!ctx.isSimulating && !io.KeyShift && !ctx.isDragging && !ctx.isBoxSelecting &&
				 ImGui::IsKeyPressed(ImGuiKey_D, false))
		{
			sceneOps.duplicateSelected();
		}
		else if (!ctx.isSimulating && !io.KeyShift && !ctx.isDragging && !ctx.isBoxSelecting &&
				 ImGui::IsKeyPressed(ImGuiKey_C, false))
		{
			sceneOps.copySelected();
		}
		else if (!ctx.isSimulating && !io.KeyShift && !ctx.isDragging && !ctx.isBoxSelecting &&
				 ImGui::IsKeyPressed(ImGuiKey_X, false))
		{
			sceneOps.cutSelected();
		}
		else if (!ctx.isSimulating && !io.KeyShift && !ctx.isDragging && !ctx.isBoxSelecting &&
				 ImGui::IsKeyPressed(ImGuiKey_V, false))
		{
			sceneOps.pasteClipboard(nullptr);
		}
	}

	void ViewportInteraction::handleCameraInput(EditorContext& ctx)
	{
		if (ctx.registry == nullptr || ctx.services == nullptr)
		{
			return;
		}

		ImGuiIO& io = ImGui::GetIO();
		if (!io.WantCaptureMouse)
		{
			// Zoom with scroll wheel
			float wheel = 0.0f;
			if (ctx.services->input().getMouseButtonDown(Input::WheelUp))
			{
				wheel += 1.0f;
			}
			if (ctx.services->input().getMouseButtonDown(Input::WheelDown))
			{
				wheel -= 1.0f;
			}
			if (wheel != 0.0f)
			{
				zoomCamera(ctx, wheel);
			}

			// Middle-mouse drag pan
			bool middleDown = ctx.services->input().getMouseButton(Input::MiddleClick);
			if (middleDown && ctx.middleWasDown)
			{
				panCamera(ctx,
						  vec2(ctx.services->input().getMouseDeltaXRaw(), -ctx.services->input().getMouseDeltaYRaw()));
			}
			ctx.middleWasDown = middleDown;
		}

		// WASD camera movement
		const bool modalBlocking = !ctx.project.isOpen() || ctx.unsavedPrompt.isOpenOrPending() ||
								   ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
		if (!modalBlocking)
		{
			Shared::applyWasdCameraMovement2D(*ctx.registry, *ctx.services);
		}
	}

	void ViewportInteraction::handleArrowKeyNudge(EditorContext& ctx, SceneOperations& sceneOps)
	{
		auto resetNudge = [&]()
		{
			ctx.isArrowNudging = false;
			ctx.arrowNudgeRepeatTimer = 0.0f;
		};

		if (ctx.registry == nullptr || ctx.services == nullptr)
		{
			resetNudge();
			return;
		}

		const ImGuiIO& io = ImGui::GetIO();
		const auto& input = ctx.services->input();
		const bool modalBlocking = !ctx.project.isOpen() || ctx.unsavedPrompt.isOpenOrPending() ||
								   ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
		const bool modifierBlocked =
			io.KeyCtrl || io.KeyAlt || io.KeySuper || input.getKey(Input::LeftCtrl) || input.getKey(Input::LeftAlt);
		if (modalBlocking || io.WantCaptureKeyboard || io.WantTextInput || ImGui::IsAnyItemActive() ||
			modifierBlocked || ctx.isDragging || ctx.isBoxSelecting || ctx.bindingPick.active)
		{
			resetNudge();
			return;
		}

		const Entity camEntity = ctx.services->render().getCameraEntity();
		if (camEntity == INVALID_ENTITY || !ctx.registry->hasComponent<Transform>(camEntity))
		{
			resetNudge();
			return;
		}

		const auto& cam = ctx.registry->getComponent<Transform>(camEntity);
		const GizmoLayout layout = computeActiveGizmoLayout(ctx, sceneOps, cam);
		if (!layout.visible)
		{
			resetNudge();
			return;
		}

		const bool upDown = input.getKeyDown(Input::Up);
		const bool downDown = input.getKeyDown(Input::Down);
		const bool leftDown = input.getKeyDown(Input::Left);
		const bool rightDown = input.getKeyDown(Input::Right);

		const bool upHeld = input.getKey(Input::Up);
		const bool downHeld = input.getKey(Input::Down);
		const bool leftHeld = input.getKey(Input::Left);
		const bool rightHeld = input.getKey(Input::Right);

		const bool anyDown = upDown || downDown || leftDown || rightDown;
		const bool anyHeld = upHeld || downHeld || leftHeld || rightHeld;
		if (!anyHeld)
		{
			resetNudge();
			return;
		}

		vec2 dir(0.0f, 0.0f);
		if (anyDown)
		{
			if (rightDown)
			{
				dir.x += 1.0f;
			}
			if (leftDown)
			{
				dir.x -= 1.0f;
			}
			if (upDown)
			{
				dir.y += 1.0f;
			}
			if (downDown)
			{
				dir.y -= 1.0f;
			}
			ctx.arrowNudgeRepeatTimer = kArrowNudgeRepeatDelay;
		}
		else if (ctx.isArrowNudging)
		{
			const float dt = (std::clamp)(ctx.services->time().deltaTime(), 0.0f, Shared::kWasdCameraMaxDelta);
			ctx.arrowNudgeRepeatTimer -= dt;
			if (ctx.arrowNudgeRepeatTimer <= 0.0f)
			{
				if (rightHeld)
				{
					dir.x += 1.0f;
				}
				if (leftHeld)
				{
					dir.x -= 1.0f;
				}
				if (upHeld)
				{
					dir.y += 1.0f;
				}
				if (downHeld)
				{
					dir.y -= 1.0f;
				}
				ctx.arrowNudgeRepeatTimer = kArrowNudgeRepeatRate;
			}
		}

		if (layout.isVerticalOnly)
		{
			dir.x = 0.0f;
		}
		if (dir.x == 0.0f && dir.y == 0.0f)
		{
			return;
		}

		const float step = (ctx.gridSnap && ctx.gridSize > 0.001f) ? ctx.gridSize : kArrowNudgeStep;
		const vec2 delta = dir * step;

		std::unordered_set<Entity> entities;
		std::unordered_set<uint32_t> clusters;
		gatherEffectiveSelection(ctx, entities, clusters);
		if (entities.empty() && clusters.empty())
		{
			resetNudge();
			return;
		}

		for (Entity e : entities)
		{
			sceneOps.setEntityPosition(e, sceneOps.getEntityPosition(e) + delta);
		}
		for (uint32_t cId : clusters)
		{
			if (auto* c = ctx.services->clusters().getById(cId))
			{
				sceneOps.setClusterPosition(cId, c->position + delta);
			}
		}

		ctx.isArrowNudging = true;
		if (!ctx.isSimulating)
		{
			ctx.isSceneDirty = true;
		}
	}

	void ViewportInteraction::zoomCamera(EditorContext& ctx, float steps)
	{
		auto& cam = ctx.registry->getComponent<Transform>(ctx.services->render().getCameraEntity());
		const float oldDist = cam.position.z;
		const float newDist = std::clamp(oldDist * std::pow(0.85f, steps), 5.0f, 250.0f);
		if (std::abs(newDist - oldDist) < 0.001f)
		{
			return;
		}

		const vec2 mouse(ctx.services->input().getMouseX(), ctx.services->input().getMouseY());
		const vec2 world = ECS::Camera::screenPositionToWorldPosition2D(cam, mouse);
		const float halfHeight = (std::max)(1.0f, ImGui::GetIO().DisplaySize.y * 0.5f);
		const float scale = newDist / halfHeight;

		cam.position.z = newDist;
		cam.position.x = world.x - (mouse.x - ImGui::GetIO().DisplaySize.x * 0.5f) * scale;
		cam.position.y = world.y - (mouse.y - halfHeight) * scale;
		ctx.registry->setComponentDirty(cam);
	}

	void ViewportInteraction::panCamera(EditorContext& ctx, vec2 screenDelta)
	{
		auto& cam = ctx.registry->getComponent<Transform>(ctx.services->render().getCameraEntity());
		const float halfHeight = (std::max)(1.0f, ImGui::GetIO().DisplaySize.y * 0.5f);
		const float scale = cam.position.z / halfHeight;

		cam.position.x -= screenDelta.x * scale;
		cam.position.y -= screenDelta.y * scale;
		ctx.registry->setComponentDirty(cam);
	}

	void ViewportInteraction::resetCamera(EditorContext& ctx)
	{
		auto& cam = ctx.registry->getComponent<Transform>(ctx.services->render().getCameraEntity());
		cam.position = vec3(0.0f, 0.0f, 35.0f);
		cam.rotation = vec3(0.0f, 0.0f, -1.0f);
		ctx.registry->setComponentDirty(cam);
	}

	vec2 ViewportInteraction::getMouseWorld(EditorContext& ctx)
	{
		auto& cam = ctx.registry->getComponent<Transform>(ctx.services->render().getCameraEntity());
		return ECS::Camera::screenPositionToWorldPosition2D(
			cam, vec2(ctx.services->input().getMouseX(), ctx.services->input().getMouseY()));
	}

	void ViewportInteraction::handleViewportMouseInput(EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (ctx.registry == nullptr || ctx.services == nullptr)
		{
			return;
		}

		ImGuiIO& io = ImGui::GetIO();
		const bool modalBlocking = !ctx.project.isOpen() || ctx.unsavedPrompt.isOpenOrPending() ||
								   ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
		if (!ctx.isDragging && !ctx.isBoxSelecting && (io.WantCaptureMouse || modalBlocking))
		{
			ctx.hoveredGizmoHandle = ViewportGizmoHandle::None;
			return;
		}

		const Entity camEntity = ctx.services->render().getCameraEntity();
		if (!ctx.registry->hasComponent<Transform>(camEntity))
		{
			return;
		}

		const vec2 mouseWorld = getMouseWorld(ctx);
		const auto& cam = ctx.registry->getComponent<Transform>(camEntity);
		const float winH = static_cast<float>((std::max)(1, WeirdRenderer::Display::height));
		const float halfResY = (std::max)(1.0f, winH * 0.5f);
		const float worldPerPixel = (std::max)(1e-5f, std::abs(cam.position.z) / halfResY);

		if (ctx.bindingPick.active)
		{
			if (ctx.isSimulating || ctx.bindingPick.shapeEntity != ctx.selectedEntity ||
				!ctx.registry->isEntityAlive(ctx.bindingPick.shapeEntity) ||
				!ctx.registry->hasComponent<Shape>(ctx.bindingPick.shapeEntity))
			{
				ctx.clearBindingPickState();
			}
		}

		if (ctx.bindingPick.active)
		{
			ctx.hoveredGizmoHandle = ViewportGizmoHandle::None;
			if (!io.WantCaptureMouse && !modalBlocking)
			{
				if (ctx.services->input().getMouseButtonDown(Input::RightClick))
				{
					ctx.clearBindingPickState();
					return;
				}
				if (ctx.services->input().getMouseButtonDown(Input::LeftClick))
				{
					const Entity shapeEnt = ctx.bindingPick.shapeEntity;
					if (ctx.bindingPick.pickShape)
					{
						const Entity hitShape = sceneOps.pickShapeEntityAtWorld(mouseWorld, worldPerPixel, shapeEnt);
						if (hitShape != INVALID_ENTITY && ctx.bindingPick.slotIndex >= 0 &&
							ctx.bindingPick.slotIndex < static_cast<int>(ShapeParamBindings::MAX_SLOTS))
						{
							auto& bindings = ctx.registry->hasComponent<ShapeParamBindings>(shapeEnt)
												 ? ctx.registry->getComponent<ShapeParamBindings>(shapeEnt)
												 : ctx.registry->addComponent<ShapeParamBindings>(shapeEnt);
							auto& slot = bindings.slots[static_cast<size_t>(ctx.bindingPick.slotIndex)];
							slot.entityA = (hitShape == shapeEnt) ? INVALID_ENTITY : hitShape;
							ctx.registry->setComponentDirty(bindings);
							ShapeBindingSystem::update(*ctx.registry);
							ctx.services->clusters().markEntityOverride(shapeEnt,
																		ClusterOverrideFlag::ShapeParamBindings);
							ctx.isSceneDirty = true;
							ctx.clearBindingPickState();
						}
						return;
					}

					const Entity hit = sceneOps.pickTransformEntityAtWorld(mouseWorld, worldPerPixel);
					if (hit != INVALID_ENTITY)
					{
						if (ctx.bindingPick.slotIndex >= 0 &&
							ctx.bindingPick.slotIndex < static_cast<int>(ShapeParamBindings::MAX_SLOTS))
						{
							auto& bindings = ctx.registry->hasComponent<ShapeParamBindings>(shapeEnt)
												 ? ctx.registry->getComponent<ShapeParamBindings>(shapeEnt)
												 : ctx.registry->addComponent<ShapeParamBindings>(shapeEnt);
							auto& slot = bindings.slots[static_cast<size_t>(ctx.bindingPick.slotIndex)];
							const Entity resolvedTarget = (hit == shapeEnt) ? INVALID_ENTITY : hit;
							if (ctx.bindingPick.targetSlotAB == 0)
							{
								slot.entityA = resolvedTarget;
							}
							else
							{
								slot.entityB = resolvedTarget;
							}
							ctx.registry->setComponentDirty(bindings);
							ShapeBindingSystem::update(*ctx.registry);
							ctx.services->clusters().markEntityOverride(shapeEnt,
																		ClusterOverrideFlag::ShapeParamBindings);
							ctx.isSceneDirty = true;
							ctx.clearBindingPickState();
						}
						else if (ctx.bindingPick.preset == Shared::ShapeBindingPreset::AttachDot)
						{
							Shared::applyShapeBindingPreset(*ctx.registry, shapeEnt, ctx.bindingPick.preset, hit,
															INVALID_ENTITY, ctx.bindingPick.keepOffset,
															&ctx.services->shapes());
							ctx.services->clusters().markEntityOverride(shapeEnt,
																		ClusterOverrideFlag::ShapeParamBindings);
							ctx.isSceneDirty = true;
							ctx.clearBindingPickState();
						}
						else if (ctx.bindingPick.presetEntityA == INVALID_ENTITY)
						{
							ctx.bindingPick.presetEntityA = hit;
						}
						else if (hit != ctx.bindingPick.presetEntityA)
						{
							Shared::applyShapeBindingPreset(*ctx.registry, shapeEnt, ctx.bindingPick.preset,
															ctx.bindingPick.presetEntityA, hit,
															ctx.bindingPick.keepOffset, &ctx.services->shapes());
							ctx.services->clusters().markEntityOverride(shapeEnt,
																		ClusterOverrideFlag::ShapeParamBindings);
							ctx.isSceneDirty = true;
							ctx.clearBindingPickState();
						}
					}
					return;
				}
			}
			return;
		}

		if (!ctx.isDragging && !ctx.isBoxSelecting && !io.WantCaptureMouse && !modalBlocking)
		{
			const GizmoLayout hoverLayout = computeActiveGizmoLayout(ctx, sceneOps, cam);
			ctx.hoveredGizmoHandle = hitTestGizmoHandle(hoverLayout, cam, winH, mouseWorld);
		}
		else if (!ctx.isDragging)
		{
			ctx.hoveredGizmoHandle = ViewportGizmoHandle::None;
		}

		auto isHitInActiveSelection = [&](const WorldPickResult& hit) -> bool
		{
			if (hit.kind == WorldPickResult::Kind::Cluster)
			{
				if (ctx.isClusterSelected(hit.clusterId))
				{
					return true;
				}
				if (ctx.selectedGroupId != 0)
				{
					if (const auto* g = ctx.findGroup(ctx.selectedGroupId))
					{
						return std::find(g->clusterIds.begin(), g->clusterIds.end(), hit.clusterId) !=
							   g->clusterIds.end();
					}
				}
				return false;
			}
			if (hit.kind == WorldPickResult::Kind::Entity)
			{
				if (ctx.isEntitySelected(hit.entity))
				{
					return true;
				}
				if (ctx.selectedGroupId != 0)
				{
					if (const auto* g = ctx.findGroup(ctx.selectedGroupId))
					{
						if (std::find(g->entities.begin(), g->entities.end(), hit.entity) != g->entities.end())
						{
							return true;
						}
						if (const auto* owner = ctx.services->clusters().getClusterForEntity(hit.entity))
						{
							return std::find(g->clusterIds.begin(), g->clusterIds.end(), owner->id) !=
								   g->clusterIds.end();
						}
					}
				}
			}
			return false;
		};

		auto beginSelectionDrag = [&](ViewportGizmoHandle handleKind)
		{
			std::unordered_set<Entity> dragEntities;
			std::unordered_set<uint32_t> dragClusters;
			gatherEffectiveSelection(ctx, dragEntities, dragClusters);

			for (uint32_t cId : dragClusters)
			{
				if (auto* c = ctx.services->clusters().getById(cId))
				{
					ctx.dragClusterStartPositions[cId] = c->position;
					ctx.dragClusterOffsets[cId] = c->position - mouseWorld;
				}
			}

			for (Entity e : dragEntities)
			{
				const vec2 startPos = sceneOps.getEntityPosition(e);
				ctx.dragEntityStartPositions[e] = startPos;
				ctx.dragEntityOffsets[e] = startPos - mouseWorld;
			}

			if (!ctx.dragEntityStartPositions.empty() || !ctx.dragClusterStartPositions.empty())
			{
				ctx.activeGizmoHandle = handleKind;
				ctx.gizmoTargetEntity = INVALID_ENTITY;
				ctx.isDragging = true;
				ctx.dragHasMoved = false;
				ctx.dragStartMouseWorld = mouseWorld;
				ctx.dragStartPos = sceneOps.getSelectedPosition();
			}
		};

		// Left click down: prioritize active gizmo handles, otherwise pick/toggle selection or box select
		if (!io.WantCaptureMouse && !modalBlocking && ctx.services->input().getMouseButtonDown(Input::LeftClick))
		{
			ctx.clearDragState();
			ctx.clearBoxSelectState();

			const bool ctrlOrShift = io.KeyCtrl || io.KeyShift || ctx.services->input().getKey(Input::LeftCtrl);
			ViewportGizmoHandle handleHit = ViewportGizmoHandle::None;
			GizmoLayout layout;
			if (!ctrlOrShift)
			{
				layout = computeActiveGizmoLayout(ctx, sceneOps, cam);
				handleHit = hitTestGizmoHandle(layout, cam, winH, mouseWorld);
			}

			if (handleHit == ViewportGizmoHandle::LineStart || handleHit == ViewportGizmoHandle::LineEnd)
			{
				ctx.activeGizmoHandle = handleHit;
				ctx.gizmoTargetEntity = layout.targetEntity;
				ctx.dragHandleStartPos =
					(handleHit == ViewportGizmoHandle::LineStart) ? layout.lineStartWorld : layout.lineEndWorld;
				ctx.dragHandleOffset = ctx.dragHandleStartPos - mouseWorld;
				ctx.dragStartMouseWorld = mouseWorld;
				ctx.isDragging = true;
				ctx.dragHasMoved = false;
			}
			else if (handleHit == ViewportGizmoHandle::LightDirection ||
					 handleHit == ViewportGizmoHandle::LightRadius || handleHit == ViewportGizmoHandle::LightConeAngle)
			{
				ctx.activeGizmoHandle = handleHit;
				ctx.gizmoTargetEntity = layout.targetEntity;
				ctx.dragStartPos = layout.centerWorld;
				ctx.dragStartMouseWorld = mouseWorld;
				ctx.isDragging = true;
				ctx.dragHasMoved = false;
			}
			else if (handleHit != ViewportGizmoHandle::None)
			{
				beginSelectionDrag(handleHit);
			}
			else
			{
				const WorldPickResult hit = sceneOps.hitTestAtWorld(mouseWorld, worldPerPixel);

				if (hit.kind == WorldPickResult::Kind::None)
				{
					ctx.isBoxSelecting = true;
					ctx.boxSelectStartWorld = mouseWorld;
					ctx.boxSelectCurrentWorld = mouseWorld;
					ctx.boxSelectBaseEntities.clear();
					ctx.boxSelectBaseClusterIds.clear();

					if (ctrlOrShift)
					{
						ctx.boxSelectBaseEntities = ctx.selectedEntities;
						if (ctx.selectedEntity != INVALID_ENTITY)
						{
							ctx.boxSelectBaseEntities.insert(ctx.selectedEntity);
						}
						ctx.boxSelectBaseClusterIds = ctx.selectedClusterIds;
						if (ctx.selectedClusterId != 0)
						{
							ctx.boxSelectBaseClusterIds.insert(ctx.selectedClusterId);
						}
						if (ctx.selectedGroupId != 0)
						{
							if (const auto* g = ctx.findGroup(ctx.selectedGroupId))
							{
								for (Entity ge : g->entities)
								{
									ctx.boxSelectBaseEntities.insert(ge);
								}
								for (uint32_t gc : g->clusterIds)
								{
									ctx.boxSelectBaseClusterIds.insert(gc);
								}
							}
						}
					}
					else
					{
						sceneOps.deselectAll();
					}
				}
				else if (ctrlOrShift)
				{
					if (hit.kind == WorldPickResult::Kind::Cluster)
					{
						sceneOps.selectCluster(hit.clusterId, true);
						ctx.shiftAnchorItem = {HierarchyItemType::Cluster, hit.clusterId};
						ctx.hasShiftAnchor = true;
					}
					else
					{
						sceneOps.selectEntity(hit.entity, true);
						ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(hit.entity)};
						ctx.hasShiftAnchor = true;
					}
				}
				else
				{
					if (!isHitInActiveSelection(hit))
					{
						if (hit.kind == WorldPickResult::Kind::Cluster)
						{
							sceneOps.selectCluster(hit.clusterId, false);
						}
						else
						{
							sceneOps.selectEntity(hit.entity, false);
						}
					}

					if (hit.kind == WorldPickResult::Kind::Cluster)
					{
						ctx.shiftAnchorItem = {HierarchyItemType::Cluster, hit.clusterId};
					}
					else
					{
						ctx.shiftAnchorItem = {HierarchyItemType::Entity, static_cast<uint32_t>(hit.entity)};
					}
					ctx.hasShiftAnchor = true;
				}
			}
		}

		// Left drag box select
		if (ctx.isBoxSelecting)
		{
			const bool leftHeld = ctx.services->input().getMouseButton(Input::LeftClick);
			ctx.boxSelectCurrentWorld = mouseWorld;
			const float dragDistWorld = glm::distance(ctx.boxSelectStartWorld, ctx.boxSelectCurrentWorld);
			const bool passedThreshold = dragDistWorld >= worldPerPixel * 4.0f;

			if (passedThreshold)
			{
				sceneOps.selectInWorldBox(glm::min(ctx.boxSelectStartWorld, ctx.boxSelectCurrentWorld),
										  glm::max(ctx.boxSelectStartWorld, ctx.boxSelectCurrentWorld),
										  ctx.boxSelectBaseEntities, ctx.boxSelectBaseClusterIds);
			}

			if (!leftHeld)
			{
				ctx.clearBoxSelectState();
			}
		}

		// Left drag: either individual line endpoint tweak or multi-item offset move (free or X/Y constrained)
		if (ctx.isDragging && ctx.services->input().getMouseButton(Input::LeftClick))
		{
			const vec2 rawDelta = mouseWorld - ctx.dragStartMouseWorld;
			if (ctx.activeGizmoHandle == ViewportGizmoHandle::LineStart ||
				ctx.activeGizmoHandle == ViewportGizmoHandle::LineEnd)
			{
				const float dragDistWorld = glm::length(rawDelta);
				if (!ctx.dragHasMoved && dragDistWorld >= worldPerPixel * 1.5f)
				{
					ctx.dragHasMoved = true;
				}
				if (ctx.dragHasMoved)
				{
					vec2 targetPos = mouseWorld + ctx.dragHandleOffset;
					if (ctx.gridSnap && ctx.gridSize > 0.001f)
					{
						targetPos.x = std::round(targetPos.x / ctx.gridSize) * ctx.gridSize;
						targetPos.y = std::round(targetPos.y / ctx.gridSize) * ctx.gridSize;
					}
					const int endpointIdx = (ctx.activeGizmoHandle == ViewportGizmoHandle::LineStart) ? 0 : 1;
					sceneOps.setLineEndpoint(ctx.gizmoTargetEntity, endpointIdx, targetPos);
					ctx.isSceneDirty = true;
				}
			}
			else if (ctx.activeGizmoHandle == ViewportGizmoHandle::LightDirection ||
					 ctx.activeGizmoHandle == ViewportGizmoHandle::LightRadius ||
					 ctx.activeGizmoHandle == ViewportGizmoHandle::LightConeAngle)
			{
				if (ctx.gizmoTargetEntity != INVALID_ENTITY &&
					ctx.registry->hasComponent<Light2DComponent>(ctx.gizmoTargetEntity) &&
					ctx.registry->hasComponent<Transform>(ctx.gizmoTargetEntity))
				{
					auto& light = ctx.registry->getComponent<Light2DComponent>(ctx.gizmoTargetEntity);
					const vec2 origin(ctx.registry->getComponent<Transform>(ctx.gizmoTargetEntity).position);
					const vec2 toMouse = mouseWorld - origin;
					if (ctx.activeGizmoHandle == ViewportGizmoHandle::LightDirection)
					{
						if (glm::dot(toMouse, toMouse) > 1e-6f)
						{
							float angle = std::atan2(toMouse.y, toMouse.x);
							if (io.KeyShift)
							{
								const float step = glm::radians(15.0f);
								angle = std::round(angle / step) * step;
							}
							light.direction = vec2(std::cos(angle), std::sin(angle));
						}
					}
					else if (ctx.activeGizmoHandle == ViewportGizmoHandle::LightRadius)
					{
						float newRadius = glm::length(toMouse);
						if (ctx.gridSnap && ctx.gridSize > 0.001f)
						{
							newRadius = std::round(newRadius / ctx.gridSize) * ctx.gridSize;
						}
						light.radius = std::max(0.1f, newRadius);
					}
					else
					{
						const vec2 dir = WeirdRenderer::normalizeLightDirection2D(light.direction, vec2(0.0f, -1.0f));
						if (glm::dot(toMouse, toMouse) > 1e-6f)
						{
							const vec2 mDir = glm::normalize(toMouse);
							const float dotVal = std::clamp(glm::dot(dir, mDir), -1.0f, 1.0f);
							float deg = glm::degrees(std::acos(dotVal));
							if (io.KeyShift)
							{
								deg = std::round(deg / 5.0f) * 5.0f;
							}
							light.coneAngle = std::clamp(deg, 0.5f, 180.0f);
							light.conePenumbra = std::min(light.conePenumbra, light.coneAngle);
						}
					}
					ctx.registry->setComponentDirty(light);
					ctx.dragHasMoved = true;
					ctx.isSceneDirty = true;
				}
			}
			else
			{
				vec2 constrainedDelta = rawDelta;
				if (ctx.activeGizmoHandle == ViewportGizmoHandle::MoveX)
				{
					constrainedDelta.y = 0.0f;
				}
				else if (ctx.activeGizmoHandle == ViewportGizmoHandle::MoveY)
				{
					constrainedDelta.x = 0.0f;
				}

				const float dragDistWorld = glm::length(constrainedDelta);
				if (!ctx.dragHasMoved && dragDistWorld >= worldPerPixel * 2.0f)
				{
					for (auto& [cId, startPos] : ctx.dragClusterStartPositions)
					{
						if (auto* c = ctx.services->clusters().getById(cId))
						{
							sceneOps.resetClusterShapeAtCurrentCentroid(*c);
							startPos = c->position;
							ctx.dragClusterOffsets[cId] = c->position - ctx.dragStartMouseWorld;
						}
					}
					if (ctx.dragClusterStartPositions.empty() && ctx.selectedClusterId != 0)
					{
						if (auto* c = ctx.services->clusters().getById(ctx.selectedClusterId))
						{
							sceneOps.resetClusterShapeAtCurrentCentroid(*c);
							ctx.dragStartPos = c->position;
						}
					}
					ctx.dragHasMoved = true;
				}

				if (ctx.dragHasMoved)
				{
					if (ctx.gridSnap && ctx.gridSize > 0.001f)
					{
						if (ctx.activeGizmoHandle != ViewportGizmoHandle::MoveY)
						{
							constrainedDelta.x = std::round(constrainedDelta.x / ctx.gridSize) * ctx.gridSize;
						}
						if (ctx.activeGizmoHandle != ViewportGizmoHandle::MoveX)
						{
							constrainedDelta.y = std::round(constrainedDelta.y / ctx.gridSize) * ctx.gridSize;
						}
					}

					const vec2 effectiveMouseWorld = ctx.dragStartMouseWorld + constrainedDelta;
					for (const auto& [e, offset] : ctx.dragEntityOffsets)
					{
						if (e != INVALID_ENTITY && !ctx.registry->isEntityDestroyed(e))
						{
							sceneOps.setEntityPosition(e, effectiveMouseWorld + offset);
						}
					}
					for (const auto& [cId, offset] : ctx.dragClusterOffsets)
					{
						sceneOps.setClusterPosition(cId, effectiveMouseWorld + offset);
					}
					ctx.isSceneDirty = true;
				}
			}
		}

		if (ctx.isDragging && !ctx.services->input().getMouseButton(Input::LeftClick))
		{
			ctx.clearDragState();
		}

		// Right-click in viewport: open creation/edit context menu at clicked world position
		if (!io.WantCaptureMouse && !modalBlocking && ctx.services->input().getMouseButtonDown(Input::RightClick))
		{
			ctx.contextMenuWorldPos = mouseWorld;
			ctx.openViewportContextMenu = true;
		}
	}

	void ViewportInteraction::renderViewportOverlays(EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (ctx.registry == nullptr || ctx.services == nullptr)
		{
			return;
		}

		const Entity camEntity = ctx.services->render().getCameraEntity();
		if (!ctx.registry->hasComponent<Transform>(camEntity))
		{
			return;
		}
		const auto& cam = ctx.registry->getComponent<Transform>(camEntity);
		if (cam.position.z == 0.0f)
		{
			return;
		}

		const ImVec2 dispSize = ImGui::GetIO().DisplaySize;
		const float winH = static_cast<float>((std::max)(1, WeirdRenderer::Display::height));
		const float clipMinX = EditorContext::LEFT_PANEL_WIDTH;
		const float clipMinY = ctx.menuBarHeight;
		const float clipMaxX = (std::max)(clipMinX + 1.0f, dispSize.x - EditorContext::RIGHT_PANEL_WIDTH);
		const float clipMaxY = (std::max)(clipMinY + 1.0f, dispSize.y - EditorContext::BOTTOM_BAR_HEIGHT);

		auto toImGui = [&](vec2 worldPos) -> ImVec2 { return worldToImGuiScreen(cam, winH, worldPos); };

		ImDrawList* dl = ImGui::GetBackgroundDrawList();
		dl->PushClipRect(ImVec2(clipMinX, clipMinY), ImVec2(clipMaxX, clipMaxY), true);

		std::unordered_set<Entity> drawEntities;
		std::unordered_set<uint32_t> drawClusters;
		gatherEffectiveSelection(ctx, drawEntities, drawClusters);

		const GizmoLayout layout = computeActiveGizmoLayout(ctx, sceneOps, cam);
		const ImU32 entityOutlineCol = IM_COL32(95, 200, 255, 225);
		const ImU32 clusterOutlineCol = IM_COL32(255, 190, 70, 235);
		const float timeNow = ctx.services->time().time();

		if (!ctx.isSimulating)
		{
			if (auto shapeArray = ctx.registry->getComponentArray<Shape>())
			{
				for (size_t i = 0; i < shapeArray->getSize(); ++i)
				{
					Entity e = shapeArray->getEntityAtIdx(i);
					if (ctx.registry->isEntityDestroyed(e) || drawEntities.count(e) > 0)
					{
						continue;
					}
					const auto& s = shapeArray->getDataAtIdx(i);
					ImU32 csgCol = 0;
					if (s.combination == CombinationType::Subtraction ||
						s.combination == CombinationType::SmoothSubtraction)
					{
						csgCol = IM_COL32(245, 95, 95, 175);
					}
					else if (s.combination == CombinationType::Intersection)
					{
						csgCol = IM_COL32(195, 120, 255, 185);
					}
					if (csgCol != 0)
					{
						if (!Shared::drawShape2DOutline(dl, s, cam, winH, clipMinX, clipMaxX, timeNow, csgCol, 1.5f,
														false, true))
						{
							vec2 bMin(0.0f);
							vec2 bMax(0.0f);
							if (sceneOps.getEntityWorldBounds(e, bMin, bMax))
							{
								const ImVec2 pA = toImGui(bMin);
								const ImVec2 pB = toImGui(bMax);
								const ImVec2 rMin((std::min)(pA.x, pB.x) - 2.0f, (std::min)(pA.y, pB.y) - 2.0f);
								const ImVec2 rMax((std::max)(pA.x, pB.x) + 2.0f, (std::max)(pA.y, pB.y) + 2.0f);
								const ImVec2 rectPts[4] = {
									ImVec2(rMin.x, rMin.y),
									ImVec2(rMax.x, rMin.y),
									ImVec2(rMax.x, rMax.y),
									ImVec2(rMin.x, rMax.y),
								};
								Shared::drawDottedPolyline(dl, rectPts, 4, true, csgCol, 1.5f);
							}
						}
					}
				}
			}
			if (auto transformArray = ctx.registry->getComponentArray<Transform>())
			{
				const ImU32 emptyGizmoCol = IM_COL32(215, 225, 240, 185);
				for (size_t i = 0; i < transformArray->getSize(); ++i)
				{
					Entity e = transformArray->getEntityAtIdx(i);
					if (e == camEntity || ctx.registry->isEntityDestroyed(e) || drawEntities.count(e) > 0 ||
						ctx.services->serialization().isBlacklisted(e))
					{
						continue;
					}
					if (ctx.registry->hasComponent<Shape>(e) || ctx.registry->hasComponent<Dot>(e) ||
						ctx.registry->hasComponent<UIDot>(e) || ctx.registry->hasComponent<UIShape>(e) ||
						ctx.registry->hasComponent<TextRenderer>(e) || ctx.registry->hasComponent<Light2DComponent>(e))
					{
						continue;
					}
					if (const auto* cluster = ctx.services->clusters().getClusterForEntity(e))
					{
						if (drawClusters.count(cluster->id) == 0)
						{
							continue;
						}
					}
					const vec2 pos(transformArray->getDataAtIdx(i).position);
					const ImVec2 c = toImGui(pos);
					const ImVec2 pA = toImGui(pos - vec2(0.35f));
					const ImVec2 pB = toImGui(pos + vec2(0.35f));
					const float halfW = (std::max)(7.0f, std::abs(pB.x - pA.x) * 0.5f);
					const float halfH = (std::max)(7.0f, std::abs(pB.y - pA.y) * 0.5f);
					dl->AddRect(ImVec2(c.x - halfW, c.y - halfH), ImVec2(c.x + halfW, c.y + halfH), emptyGizmoCol, 0.0f,
								0, 1.5f);
					dl->AddLine(ImVec2(c.x - halfW * 2.0f, c.y), ImVec2(c.x + halfW * 2.0f, c.y), emptyGizmoCol, 1.5f);
					dl->AddLine(ImVec2(c.x, c.y - halfH * 2.0f), ImVec2(c.x, c.y + halfH * 2.0f), emptyGizmoCol, 1.5f);
				}
			}

			// Draw 2D light gizmos (unselected and selected)
			const auto lightSlots = LightingEditorView::collectLight2DSlots(*ctx.registry);
			for (const auto& info : lightSlots)
			{
				if (!info.hasTransform || ctx.registry->isEntityDestroyed(info.entity))
				{
					continue;
				}
				const auto& light = ctx.registry->getComponent<Light2DComponent>(info.entity);
				const auto& t = ctx.registry->getComponent<Transform>(info.entity);
				const bool isSel = drawEntities.count(info.entity) > 0;
				const bool isOverflow = info.active && info.slotIndex >= static_cast<int>(WeirdRenderer::MAX_LIGHTS_2D);
				drawLight2DGizmo(dl, light, t, cam, winH, isSel, info.active, isOverflow);
			}
		}

		for (Entity e : drawEntities)
		{
			if (ctx.registry->hasComponent<Light2DComponent>(e) && ctx.registry->hasComponent<Transform>(e))
			{
				continue;
			}
			if (ctx.registry->hasComponent<Shape>(e))
			{
				const auto& s = ctx.registry->getComponent<Shape>(e);
				if (Shared::drawShape2DOutline(dl, s, cam, winH, clipMinX, clipMaxX, timeNow, entityOutlineCol, 1.5f,
											   !layout.isLine))
				{
					continue;
				}
			}

			vec2 bMin(0.0f);
			vec2 bMax(0.0f);
			if (sceneOps.getEntityWorldBounds(e, bMin, bMax))
			{
				const ImVec2 pA = toImGui(bMin);
				const ImVec2 pB = toImGui(bMax);
				const ImVec2 rMin((std::min)(pA.x, pB.x) - 2.0f, (std::min)(pA.y, pB.y) - 2.0f);
				const ImVec2 rMax((std::max)(pA.x, pB.x) + 2.0f, (std::max)(pA.y, pB.y) + 2.0f);
				dl->AddRect(rMin, rMax, entityOutlineCol, 0.0f, 0, 1.5f);
			}
			else
			{
				const ImVec2 pt = toImGui(sceneOps.getEntityPosition(e));
				dl->AddRect(ImVec2(pt.x - 6.0f, pt.y - 6.0f), ImVec2(pt.x + 6.0f, pt.y + 6.0f), entityOutlineCol, 0.0f,
							0, 1.5f);
			}
		}

		for (uint32_t cId : drawClusters)
		{
			const auto* cluster = ctx.services->clusters().getById(cId);
			if (!cluster)
			{
				continue;
			}
			vec2 uMin(std::numeric_limits<float>::max());
			vec2 uMax(-std::numeric_limits<float>::max());
			bool hasBounds = false;
			for (Entity member : cluster->entities)
			{
				vec2 mMin(0.0f);
				vec2 mMax(0.0f);
				if (sceneOps.getEntityWorldBounds(member, mMin, mMax))
				{
					uMin = glm::min(uMin, mMin);
					uMax = glm::max(uMax, mMax);
					hasBounds = true;
				}
			}
			if (hasBounds)
			{
				const ImVec2 pA = toImGui(uMin);
				const ImVec2 pB = toImGui(uMax);
				const ImVec2 rMin((std::min)(pA.x, pB.x) - 4.0f, (std::min)(pA.y, pB.y) - 4.0f);
				const ImVec2 rMax((std::max)(pA.x, pB.x) + 4.0f, (std::max)(pA.y, pB.y) + 4.0f);
				dl->AddRect(rMin, rMax, clusterOutlineCol, 2.0f, 0, 1.75f);
			}
		}

		// Render interactive position gizmo handles on active selection
		if (layout.visible && !ctx.isBoxSelecting && !ctx.bindingPick.active)
		{
			const ViewportGizmoHandle highlight = ctx.isDragging ? ctx.activeGizmoHandle : ctx.hoveredGizmoHandle;
			const ImU32 darkFill = IM_COL32(20, 26, 34, 225);
			const ImU32 hotRing = IM_COL32(255, 235, 110, 255);

			if (layout.isLine)
			{
				const ImVec2 startPx = toImGui(layout.lineStartWorld);
				const ImVec2 endPx = toImGui(layout.lineEndWorld);
				const bool startHot = (highlight == ViewportGizmoHandle::LineStart);
				const bool endHot = (highlight == ViewportGizmoHandle::LineEnd);

				drawHandleCircle(dl, startPx, startHot ? kGizmoHandleHoverRadiusPx : kGizmoHandleDrawRadiusPx,
								 startHot ? hotRing : IM_COL32(95, 215, 255, 245), darkFill);
				drawHandleCircle(dl, endPx, endHot ? kGizmoHandleHoverRadiusPx : kGizmoHandleDrawRadiusPx,
								 endHot ? hotRing : IM_COL32(95, 215, 255, 245), darkFill);
			}
			else
			{
				const ImVec2 centerPx = toImGui(layout.centerWorld);
				const bool freeHot = (highlight == ViewportGizmoHandle::MoveFree);
				const bool xHot = (highlight == ViewportGizmoHandle::MoveX);
				const bool yHot = (highlight == ViewportGizmoHandle::MoveY);

				if (ctx.isDragging && ctx.activeGizmoHandle == ViewportGizmoHandle::MoveX)
				{
					dl->AddLine(ImVec2(clipMinX, centerPx.y), ImVec2(clipMaxX, centerPx.y), IM_COL32(235, 90, 90, 95),
								1.0f);
				}
				if (ctx.isDragging && ctx.activeGizmoHandle == ViewportGizmoHandle::MoveY)
				{
					dl->AddLine(ImVec2(centerPx.x, clipMinY), ImVec2(centerPx.x, clipMaxY), IM_COL32(95, 225, 120, 95),
								1.0f);
				}

				if (!layout.isVerticalOnly)
				{
					const ImVec2 xTipPx(centerPx.x + kGizmoAxisLengthPx, centerPx.y);
					const ImU32 xCol = xHot ? IM_COL32(255, 145, 130, 255) : IM_COL32(235, 85, 85, 235);
					dl->AddLine(centerPx, xTipPx, xCol, xHot ? 3.0f : 2.0f);
					drawHandleCircle(dl, xTipPx, xHot ? kGizmoHandleHoverRadiusPx : kGizmoHandleDrawRadiusPx,
									 xHot ? hotRing : xCol, darkFill);
				}

				const ImVec2 yTipPx(centerPx.x, centerPx.y - kGizmoAxisLengthPx);
				const ImU32 yCol = yHot ? IM_COL32(150, 255, 165, 255) : IM_COL32(95, 220, 115, 235);
				dl->AddLine(centerPx, yTipPx, yCol, yHot ? 3.0f : 2.0f);
				drawHandleCircle(dl, yTipPx, yHot ? kGizmoHandleHoverRadiusPx : kGizmoHandleDrawRadiusPx,
								 yHot ? hotRing : yCol, darkFill);

				const ImU32 centerCol =
					freeHot ? hotRing
							: (!drawClusters.empty() && drawEntities.empty() ? clusterOutlineCol
																			 : IM_COL32(240, 248, 255, 245));
				drawHandleCircle(dl, centerPx, freeHot ? kGizmoHandleHoverRadiusPx : kGizmoHandleDrawRadiusPx,
								 centerCol, darkFill);

				if (layout.isLight)
				{
					const LightHandlesPx lh = computeLightHandlesPx(layout, cam, winH);
					if (lh.hasDir)
					{
						const bool dirHot = (highlight == ViewportGizmoHandle::LightDirection);
						drawHandleCircle(dl, lh.dirPx, dirHot ? kGizmoHandleHoverRadiusPx : kGizmoHandleDrawRadiusPx,
										 dirHot ? hotRing : IM_COL32(255, 215, 95, 250), darkFill);
					}
					if (lh.hasRadius)
					{
						const bool radHot = (highlight == ViewportGizmoHandle::LightRadius);
						drawHandleCircle(dl, lh.radiusPx, radHot ? kGizmoHandleHoverRadiusPx : kGizmoHandleDrawRadiusPx,
										 radHot ? hotRing : IM_COL32(130, 225, 255, 245), darkFill);
					}
					if (lh.hasCone)
					{
						const bool coneHot = (highlight == ViewportGizmoHandle::LightConeAngle);
						drawHandleCircle(dl, lh.conePx, coneHot ? kGizmoHandleHoverRadiusPx : kGizmoHandleDrawRadiusPx,
										 coneHot ? hotRing : IM_COL32(255, 165, 95, 245), darkFill);
					}
				}
			}
		}

		if (ctx.isBoxSelecting)
		{
			const ImVec2 p0 = toImGui(ctx.boxSelectStartWorld);
			const ImVec2 p1 = toImGui(ctx.boxSelectCurrentWorld);
			if (std::hypot(p1.x - p0.x, p1.y - p0.y) >= 4.0f)
			{
				const ImVec2 rMin((std::min)(p0.x, p1.x), (std::min)(p0.y, p1.y));
				const ImVec2 rMax((std::max)(p0.x, p1.x), (std::max)(p0.y, p1.y));
				dl->AddRectFilled(rMin, rMax, IM_COL32(80, 165, 255, 42));
				dl->AddRect(rMin, rMax, IM_COL32(105, 190, 255, 230), 0.0f, 0, 1.5f);
			}
		}

		// Shape parameter binding reference overlay for a single selected shape
		if (drawEntities.size() == 1 && drawClusters.empty())
		{
			const Entity selShape = *drawEntities.begin();
			if (ctx.registry->isEntityAlive(selShape) && ctx.registry->hasComponent<ShapeParamBindings>(selShape))
			{
				const auto& bindings = ctx.registry->getComponent<ShapeParamBindings>(selShape);
				std::unordered_set<Entity> markedA;
				std::unordered_set<Entity> markedB;
				std::unordered_set<Entity> markedSourceShapes;
				for (const auto& slot : bindings.slots)
				{
					if (slot.source == ShapeParamBindingSource::None)
					{
						continue;
					}
					const Entity eA = (slot.entityA == INVALID_ENTITY) ? selShape : slot.entityA;
					if (bindingUsesShapeParam(slot.source))
					{
						if (eA != selShape && ctx.registry->isEntityAlive(eA) &&
							ctx.registry->hasComponent<Shape>(eA) && markedSourceShapes.insert(eA).second)
						{
							const auto& srcS = ctx.registry->getComponent<Shape>(eA);
							if (!Shared::drawShape2DOutline(dl, srcS, cam, winH, clipMinX, clipMaxX, timeNow,
															IM_COL32(90, 220, 255, 220), 2.0f, true, true))
							{
								vec2 bMin(0.0f);
								vec2 bMax(0.0f);
								if (sceneOps.getEntityWorldBounds(eA, bMin, bMax))
								{
									const ImVec2 pA = toImGui(bMin);
									const ImVec2 pB = toImGui(bMax);
									const ImVec2 rMin((std::min)(pA.x, pB.x) - 2.0f, (std::min)(pA.y, pB.y) - 2.0f);
									const ImVec2 rMax((std::max)(pA.x, pB.x) + 2.0f, (std::max)(pA.y, pB.y) + 2.0f);
									const ImVec2 rectPts[4] = {ImVec2(rMin.x, rMin.y), ImVec2(rMax.x, rMin.y),
															   ImVec2(rMax.x, rMax.y), ImVec2(rMin.x, rMax.y)};
									Shared::drawDottedPolyline(dl, rectPts, 4, true, IM_COL32(90, 220, 255, 220), 2.0f);
								}
							}
						}
						continue;
					}

					const bool usesB = bindingUsesEntityB(slot.source);
					const Entity eB =
						usesB ? ((slot.entityB == INVALID_ENTITY) ? selShape : slot.entityB) : INVALID_ENTITY;
					if (ctx.registry->isEntityAlive(eA) && ctx.registry->hasComponent<Transform>(eA))
					{
						const ImVec2 sA = toImGui(vec2(ctx.registry->getComponent<Transform>(eA).position));
						if (markedA.insert(eA).second)
						{
							dl->AddCircle(sA, 13.0f, IM_COL32(90, 220, 255, 220), 0, 2.0f);
							drawTextPill(dl, ImVec2(sA.x + 10.0f, sA.y - 22.0f), IM_COL32(14, 30, 40, 220),
										 IM_COL32(90, 220, 255, 220), IM_COL32(220, 248, 255, 255), "A");
						}
						if (usesB && ctx.registry->isEntityAlive(eB) && ctx.registry->hasComponent<Transform>(eB))
						{
							const ImVec2 sB = toImGui(vec2(ctx.registry->getComponent<Transform>(eB).position));
							dl->AddLine(sA, sB, IM_COL32(255, 200, 90, 175), 1.5f);
							if (markedB.insert(eB).second)
							{
								dl->AddCircle(sB, 16.0f, IM_COL32(255, 195, 75, 220), 0, 2.0f);
								drawTextPill(dl, ImVec2(sB.x + 10.0f, sB.y + 4.0f), IM_COL32(42, 30, 12, 220),
											 IM_COL32(255, 195, 75, 220), IM_COL32(255, 240, 200, 255), "B");
							}
						}
					}
				}
			}
		}

		// Active binding viewport pick prompt and hover highlight
		if (ctx.bindingPick.active)
		{
			const bool pickingB =
				(ctx.bindingPick.slotIndex == -1 && ctx.bindingPick.presetEntityA != INVALID_ENTITY) ||
				(ctx.bindingPick.slotIndex >= 0 && ctx.bindingPick.targetSlotAB == 1);
			const char* pickPrompt = ctx.bindingPick.pickShape
										 ? "Pick Shape for binding (Esc/RMB cancel)"
										 : (pickingB ? "Pick Transform / Dot B for binding (Esc/RMB cancel)"
													 : "Pick Transform / Dot A for binding (Esc/RMB cancel)");
			drawTextPill(dl, ImVec2(clipMinX + 14.0f, clipMinY + 10.0f), IM_COL32(18, 34, 44, 235),
						 IM_COL32(85, 200, 240, 240), IM_COL32(220, 245, 255, 255), pickPrompt);

			if (ctx.bindingPick.presetEntityA != INVALID_ENTITY &&
				ctx.registry->isEntityAlive(ctx.bindingPick.presetEntityA) &&
				ctx.registry->hasComponent<Transform>(ctx.bindingPick.presetEntityA))
			{
				const ImVec2 sA =
					toImGui(vec2(ctx.registry->getComponent<Transform>(ctx.bindingPick.presetEntityA).position));
				dl->AddCircle(sA, 15.0f, IM_COL32(90, 220, 255, 255), 0, 2.5f);
			}

			if (!ImGui::GetIO().WantCaptureMouse)
			{
				const vec2 mouseWorld = getMouseWorld(ctx);
				const float halfResY = (std::max)(1.0f, winH * 0.5f);
				const float worldPerPixel = (std::max)(1e-5f, std::abs(cam.position.z) / halfResY);
				if (ctx.bindingPick.pickShape)
				{
					const Entity hoverShape =
						sceneOps.pickShapeEntityAtWorld(mouseWorld, worldPerPixel, ctx.bindingPick.shapeEntity);
					if (hoverShape != INVALID_ENTITY && ctx.registry->hasComponent<Shape>(hoverShape))
					{
						const auto& hs = ctx.registry->getComponent<Shape>(hoverShape);
						if (!Shared::drawShape2DOutline(dl, hs, cam, winH, clipMinX, clipMaxX, timeNow,
														IM_COL32(90, 220, 255, 255), 2.5f))
						{
							vec2 bMin(0.0f);
							vec2 bMax(0.0f);
							if (sceneOps.getEntityWorldBounds(hoverShape, bMin, bMax))
							{
								const ImVec2 pA = toImGui(bMin);
								const ImVec2 pB = toImGui(bMax);
								dl->AddRect(ImVec2((std::min)(pA.x, pB.x) - 2.0f, (std::min)(pA.y, pB.y) - 2.0f),
											ImVec2((std::max)(pA.x, pB.x) + 2.0f, (std::max)(pA.y, pB.y) + 2.0f),
											IM_COL32(90, 220, 255, 255), 0.0f, 0, 2.5f);
							}
						}
					}
				}
				else
				{
					const Entity hover = sceneOps.pickTransformEntityAtWorld(mouseWorld, worldPerPixel);
					if (hover != INVALID_ENTITY && ctx.registry->hasComponent<Transform>(hover))
					{
						const ImVec2 sH = toImGui(vec2(ctx.registry->getComponent<Transform>(hover).position));
						const ImU32 col = pickingB ? IM_COL32(255, 195, 75, 255) : IM_COL32(90, 220, 255, 255);
						dl->AddCircle(sH, 16.0f, col, 0, 2.5f);
					}
				}
			}
		}

		dl->PopClipRect();
	}

	void ViewportInteraction::renderBottomToolbar(EditorContext& ctx, SceneOperations& sceneOps)
	{
		const float winW = ImGui::GetIO().DisplaySize.x;
		const float winH = ImGui::GetIO().DisplaySize.y;
		const float bottomW =
			(std::max)(1.0f, winW - EditorContext::LEFT_PANEL_WIDTH - EditorContext::RIGHT_PANEL_WIDTH);

		// Positioned flush between left panel and right panel at the very bottom
		ImGui::SetNextWindowPos(ImVec2(EditorContext::LEFT_PANEL_WIDTH, winH - EditorContext::BOTTOM_BAR_HEIGHT),
								ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(bottomW, EditorContext::BOTTOM_BAR_HEIGHT), ImGuiCond_Always);

		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
									   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
									   ImGuiWindowFlags_NoCollapse;

		ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.14f, 0.14f, 0.15f, 1.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));

		if (ImGui::Begin("##BottomToolbar", nullptr, flags))
		{
			// Cluster selection / move mode toggle
			if (ctx.selectIndividualClusterEntities)
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.5f, 0.1f, 1.0f));
				if (ImGui::Button("Move: Rigidbody (C)", ImVec2(190.0f, 26.0f)))
				{
					ctx.selectIndividualClusterEntities = false;
				}
				ImGui::PopStyleColor();
			}
			else
			{
				if (ImGui::Button("Move: Entire Cluster (C)", ImVec2(190.0f, 26.0f)))
				{
					ctx.selectIndividualClusterEntities = true;
				}
			}
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("Toggle whether clicking a cluster moves the whole cluster or selects/moves an "
								  "individual rigidbody.\nShortcut: Press 'C' or hold 'Alt' while clicking.");
			}

			// Physics simulation preview toggle
			ImGui::SameLine((std::max)(210.0f, bottomW - 165.0f));
			if (ctx.isSimulating)
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.3f, 0.2f, 1.0f));
				if (ImGui::Button("Stop Sim (Space)", ImVec2(145.0f, 26.0f)))
				{
					sceneOps.toggleSimulation();
				}
				ImGui::PopStyleColor();
			}
			else
			{
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.72f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.58f, 0.84f, 1.0f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.40f, 0.62f, 1.0f));
				if (ImGui::Button("Simulate (Space)", ImVec2(145.0f, 26.0f)))
				{
					sceneOps.toggleSimulation();
				}
				ImGui::PopStyleColor(3);
			}
			if (ImGui::IsItemHovered())
			{
				if (ctx.isSimulating)
				{
					ImGui::SetTooltip("Stop physics preview and rewind to pre-simulation state (Space).");
				}
				else
				{
					ImGui::SetTooltip("Preview physics in the editor (enables gravity & damping, rewinds on stop).\n"
									  "Does not run game code — use Run in the top bar for that.");
				}
			}
		}
		ImGui::End();
		ImGui::PopStyleVar(3);
		ImGui::PopStyleColor();
	}

	void ViewportInteraction::renderViewportDropTarget(EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (!ctx.project.isOpen() || ctx.isSimulating || ctx.registry == nullptr || ctx.services == nullptr ||
			ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
		{
			return;
		}

		const ImGuiPayload* activePayload = ImGui::GetDragDropPayload();
		if (!activePayload || !activePayload->IsDataType("ASSET_FILE_MOVE") || activePayload->Data == nullptr)
		{
			return;
		}

		const char* activeCStr = static_cast<const char*>(activePayload->Data);
		if (!activeCStr || activeCStr[0] == '\0')
		{
			return;
		}

		std::string ext = std::filesystem::path(activeCStr).extension().string();
		std::transform(ext.begin(), ext.end(), ext.begin(),
					   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		const bool isCluster = (ext == ".weirdcluster");
		const bool isShape = (ext == ".weirdshape");
		if (!isCluster && !isShape)
		{
			return;
		}

		const ImVec2 dispSize = ImGui::GetIO().DisplaySize;
		const ImVec2 vpPos(EditorContext::LEFT_PANEL_WIDTH, ctx.menuBarHeight);
		const ImVec2 vpSize(
			(std::max)(1.0f, dispSize.x - EditorContext::LEFT_PANEL_WIDTH - EditorContext::RIGHT_PANEL_WIDTH),
			(std::max)(1.0f, dispSize.y - ctx.menuBarHeight - EditorContext::BOTTOM_BAR_HEIGHT));

		ImGui::SetNextWindowPos(vpPos, ImGuiCond_Always);
		ImGui::SetNextWindowSize(vpSize, ImGuiCond_Always);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
									   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
									   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
									   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground |
									   ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;

		if (ImGui::Begin("##ViewportAssetDropWindow", nullptr, flags))
		{
			ImGui::InvisibleButton("##ViewportAssetDropTarget", vpSize);

			auto getSnappedSpawnPos = [&]() -> vec2
			{
				vec2 pos = getMouseWorld(ctx);
				if (ctx.gridSnap && ctx.gridSize > 0.001f)
				{
					pos.x = std::round(pos.x / ctx.gridSize) * ctx.gridSize;
					pos.y = std::round(pos.y / ctx.gridSize) * ctx.gridSize;
				}
				return pos;
			};

			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
			{
				const Entity camEntity = ctx.services->render().getCameraEntity();
				ImDrawList* dl = ImGui::GetForegroundDrawList();
				const ImVec2 vpMax(vpPos.x + vpSize.x, vpPos.y + vpSize.y);
				dl->PushClipRect(vpPos, vpMax, true);
				const ImU32 accentCol = isCluster ? IM_COL32(255, 185, 80, 220) : IM_COL32(115, 230, 140, 220);
				dl->AddRect(ImVec2(vpPos.x + 1.0f, vpPos.y + 1.0f), ImVec2(vpMax.x - 1.0f, vpMax.y - 1.0f), accentCol,
							0.0f, 0, 2.0f);
				if (ctx.registry->hasComponent<Transform>(camEntity))
				{
					const auto& cam = ctx.registry->getComponent<Transform>(camEntity);
					const float winH = static_cast<float>((std::max)(1, WeirdRenderer::Display::height));
					const ImVec2 p = worldToImGuiScreen(cam, winH, getSnappedSpawnPos());
					dl->AddLine(ImVec2(p.x - 10.0f, p.y), ImVec2(p.x + 10.0f, p.y), accentCol, 2.0f);
					dl->AddLine(ImVec2(p.x, p.y - 10.0f), ImVec2(p.x, p.y + 10.0f), accentCol, 2.0f);
					dl->AddCircle(p, 6.0f, accentCol, 0, 1.5f);
				}
				dl->PopClipRect();
			}

			if (ImGui::BeginDragDropTarget())
			{
				if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload("ASSET_FILE_MOVE"))
				{
					const char* droppedCStr = static_cast<const char*>(dropped->Data);
					if (droppedCStr && droppedCStr[0] != '\0')
					{
						const std::string droppedPath(droppedCStr);
						const vec2 spawnPos = getSnappedSpawnPos();
						if (isCluster)
						{
							sceneOps.spawnCluster(droppedPath, spawnPos);
						}
						else if (isShape)
						{
							sceneOps.spawnCustomShape(droppedPath, spawnPos);
						}
					}
				}
				ImGui::EndDragDropTarget();
			}
		}
		ImGui::End();
		ImGui::PopStyleVar(2);
	}

	void ViewportInteraction::renderViewportContextMenu(EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (ctx.openViewportContextMenu)
		{
			ImGui::OpenPopup("ViewportCreationContextMenu");
			ctx.openViewportContextMenu = false;
		}

		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 4.0f));
		if (ImGui::BeginPopup("ViewportCreationContextMenu"))
		{
			vec2 spawnPos = ctx.contextMenuWorldPos;
			if (ctx.gridSnap && ctx.gridSize > 0.001f)
			{
				spawnPos.x = std::round(spawnPos.x / ctx.gridSize) * ctx.gridSize;
				spawnPos.y = std::round(spawnPos.y / ctx.gridSize) * ctx.gridSize;
			}

			if (!ctx.isSimulating && (ctx.hasSelection() || sceneOps.canPaste()))
			{
				if (ImGui::MenuItem("Cut", "Ctrl+X", false, ctx.hasSelection()))
				{
					sceneOps.cutSelected();
				}
				if (ImGui::MenuItem("Copy", "Ctrl+C", false, ctx.hasSelection()))
				{
					sceneOps.copySelected();
				}
				if (ImGui::MenuItem("Paste Here", "Ctrl+V", false, sceneOps.canPaste()))
				{
					sceneOps.pasteClipboard(&spawnPos);
				}
				if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, ctx.hasSelection()))
				{
					sceneOps.duplicateSelected();
				}
				if (ImGui::MenuItem("Delete", "Del / X", false, ctx.hasSelection()))
				{
					sceneOps.deleteSelected();
				}
				ImGui::Separator();
			}

			std::vector<Shared::CustomShapeMenuEntry> customShapeEntries;
			const auto& shapeAssets = ctx.project.getCustomShapes();
			customShapeEntries.reserve(shapeAssets.size());
			for (const auto& sa : shapeAssets)
			{
				customShapeEntries.push_back(
					{!sa.relativePath.empty() ? sa.relativePath : sa.fileName, sa.fullPath.string()});
			}

			Shared::renderShapeCreationMenuItems(
				spawnPos, customShapeEntries, [&](ShapeId shapeId) { sceneOps.spawnDefaultShape(shapeId, spawnPos); },
				[&](const std::string& fullPath) { sceneOps.spawnCustomShape(fullPath, spawnPos); }, nullptr,
				[&]()
				{
					if (ImGui::MenuItem("Empty Entity"))
					{
						sceneOps.spawnEmptyEntity(spawnPos);
					}
					if (ImGui::BeginMenu("Light 2D"))
					{
						LightingEditorView::renderLight2DCreationMenuItems(spawnPos, sceneOps);
						ImGui::EndMenu();
					}
					const auto& clusterAssets = ctx.project.getClusters();
					if (ImGui::BeginMenu("Clusters"))
					{
						std::vector<Shared::CustomShapeMenuEntry> clusterEntries;
						clusterEntries.reserve(clusterAssets.size());
						for (const auto& ca : clusterAssets)
						{
							clusterEntries.push_back(
								{!ca.relativePath.empty() ? ca.relativePath : ca.fileName, ca.fullPath.string()});
						}
						Shared::renderHierarchicalAssetMenuItems(
							clusterEntries, [&](const std::string& fullPath)
							{ sceneOps.spawnCluster(fullPath, spawnPos); }, "No cluster assets in project");
						ImGui::EndMenu();
					}
				});

			ImGui::EndPopup();
		}
		ImGui::PopStyleVar(2);
	}

	void ViewportInteraction::renderProjectModal(EditorContext& ctx, SceneOperations& sceneOps)
	{
		if (ctx.project.isOpen())
		{
			return;
		}

		const float winW = ImGui::GetIO().DisplaySize.x;
		const float winH = ImGui::GetIO().DisplaySize.y;

		ImGui::SetNextWindowSize(ImVec2(450.0f, 325.0f), ImGuiCond_Always);
		ImGui::SetNextWindowPos(ImVec2(winW * 0.5f - 225.0f, winH * 0.5f - 162.5f), ImGuiCond_Always);

		if (ImGui::Begin("Welcome to Scene Editor", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse))
		{
			ImGui::TextWrapped("Select a project folder containing an 'assets/' directory to begin editing.");
			ImGui::Spacing();

			if (ImGui::Button("Open Project Folder...", ImVec2(-1.0f, 32.0f)))
			{
				ctx.project.openFolderDialog();
			}

			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Text("Recent Projects:");

			const auto recentProjects = ctx.project.getRecentProjects();
			if (recentProjects.empty())
			{
				ImGui::TextDisabled("No recent projects found.");
			}
			else if (ImGui::BeginChild("##RecentProjectsModalList", ImVec2(0.0f, 96.0f), ImGuiChildFlags_Borders))
			{
				for (size_t i = 0; i < recentProjects.size(); ++i)
				{
					const std::string& p = recentProjects[i];
					std::string name = std::filesystem::path(p).filename().string();
					if (name.empty())
					{
						name = p;
					}
					std::string label = name + "##ModalProj" + std::to_string(i);
					if (ImGui::Selectable(label.c_str()))
					{
						if (ctx.project.open(p))
						{
							if (ctx.services)
							{
								ctx.services->resources().setAssetsBasePath(
									ctx.project.getAssetsPath().generic_string() + "/");
							}
							sceneOps.loadLastSceneForProject();
						}
					}
					if (ImGui::IsItemHovered() && ImGui::BeginTooltip())
					{
						ImGui::TextUnformatted(p.c_str());
						ImGui::EndTooltip();
					}
				}
				ImGui::EndChild();
			}

			if (ctx.services != nullptr)
			{
				ImGui::Spacing();
				ImGui::Separator();
				ImGui::Spacing();
				if (ImGui::Button("Back to Main Menu", ImVec2(-1.0f, 0.0f)))
				{
					sceneOps.confirmIfDirty([&ctx]()
											{ ToolsSession::getInstance().navigateToMainMenu(*ctx.services); });
				}
			}

			ImGui::End();
		}
	}
} // namespace WeirdEngine::Tools::SceneEd

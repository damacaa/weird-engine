#include "cluster-editor/ClusterEditor.h"

namespace WeirdEngine::Tools
{
	void ClusterEditor::drawDashedLine(ImDrawList* drawList, ImVec2 a, ImVec2 b, ImU32 color, float thickness,
									   float dashLen, float gapLen)
	{
		const float dx = b.x - a.x;
		const float dy = b.y - a.y;
		const float totalLen = std::sqrt(dx * dx + dy * dy);
		if (totalLen < 1.0f)
		{
			return;
		}
		const float ux = dx / totalLen;
		const float uy = dy / totalLen;
		const float period = dashLen + gapLen;
		for (float d = 0.0f; d < totalLen; d += period)
		{
			const float dEnd = (std::min)(d + dashLen, totalLen);
			drawList->AddLine(ImVec2(a.x + ux * d, a.y + uy * d), ImVec2(a.x + ux * dEnd, a.y + uy * dEnd), color,
							  thickness);
		}
	}

	void ClusterEditor::renderSceneOverlay()
	{
		ImDrawList* drawList = ImGui::GetBackgroundDrawList();
		drawList->PushClipRect(ImVec2(viewportLeft(), viewportTop()), ImVec2(viewportRight(), viewportBottom()), true);
		renderGridOverlay(drawList);
		if (m_showGizmos)
		{
			renderLinksOverlay(drawList);
			renderHiddenDotsOverlay(drawList);
		}
		renderSelectionOverlay(drawList);
		if (m_showGizmos)
		{
			renderFixedPinsOverlay(drawList);
		}
		renderPendingConstraintOverlay(drawList);
		renderToolHoverOverlay(drawList);
		renderBindingOverlay(drawList);
		if (m_showGizmos)
		{
			renderBallDragOverlay(drawList);
			renderRotatePivotOverlay(drawList);
			renderStiffnessLegendOverlay(drawList);
		}
		renderSimulationBannerOverlay(drawList);
		drawList->PopClipRect();
	}

	void ClusterEditor::drawShapeOutlineOverlay(ImDrawList* drawList, const Transform& cam, Entity e, ImU32 color,
												float thickness, bool dashed) const
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr || !m_tempRegistry->isEntityAlive(e) ||
			!m_tempRegistry->hasComponent<Shape>(e))
		{
			return;
		}

		const auto& s = m_tempRegistry->getComponent<Shape>(e);
		const float winH = static_cast<float>((std::max)(1, Display::height));
		const float timeNow = m_tempSvc->time().time();
		if (Shared::drawShape2DOutline(drawList, s, cam, winH, viewportLeft(), viewportRight(), timeNow, color,
									   thickness, true, dashed))
		{
			return;
		}

		auto toPx = [&](vec2 w) -> ImVec2 { return worldToImGuiScreen(cam, w); };
		vec2 pos(s.parameters[0], s.parameters[1]);
		if (const auto* customData = m_tempSvc->shapes().getCustomShapeData(s.distanceFieldId))
		{
			int px = -1;
			int py = -1;
			bool hasNamed = false;
			Shared::findCustomShapePositionIndices(*customData, px, py, hasNamed);
			if (px != -1 && py != -1)
			{
				pos = vec2(s.parameters[px], s.parameters[py]);
			}
		}
		const ImVec2 cp = toPx(pos);
		if (dashed)
		{
			Shared::drawDottedCircle(drawList, cp, 10.0f, color, thickness);
			const ImVec2 hLine[2] = {ImVec2(cp.x - 14.0f, cp.y), ImVec2(cp.x + 14.0f, cp.y)};
			const ImVec2 vLine[2] = {ImVec2(cp.x, cp.y - 14.0f), ImVec2(cp.x, cp.y + 14.0f)};
			Shared::drawDottedPolyline(drawList, hLine, 2, false, color, thickness);
			Shared::drawDottedPolyline(drawList, vLine, 2, false, color, thickness);
		}
		else
		{
			drawList->AddCircle(cp, 10.0f, color, 0, thickness);
			drawList->AddLine(ImVec2(cp.x - 14.0f, cp.y), ImVec2(cp.x + 14.0f, cp.y), color, thickness);
			drawList->AddLine(ImVec2(cp.x, cp.y - 14.0f), ImVec2(cp.x, cp.y + 14.0f), color, thickness);
		}
	}

	void ClusterEditor::renderSelectionOverlay(ImDrawList* drawList)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}
		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const float ballPx = (std::max)(4.0f, BALL_WORLD_RADIUS / worldPerPixel());

		if (m_showGizmos)
		{
			// Selected dots
			for (Entity e : m_selectedBalls)
			{
				if (!isValidEntityId(e) || !hasTransform(e))
				{
					continue;
				}
				const auto& t = m_tempRegistry->getComponent<Transform>(e);
				const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
				drawList->AddCircle(c, ballPx + 4.5f, IM_COL32(12, 16, 22, 200), 0, 4.0f);
				drawList->AddCircle(c, ballPx + 4.5f, IM_COL32(95, 205, 255, 245), 0, 2.2f);
			}

			// Always-visible subtle outlines for CSG Subtraction / Intersection shapes when not simulating
			if (!m_isSimulating)
			{
				for (Entity e : m_shapes)
				{
					if (!isValidEntityId(e) || e == m_selectedShape || e == m_uiHoveredShape ||
						!m_tempRegistry->isEntityAlive(e) || !m_tempRegistry->hasComponent<Shape>(e))
					{
						continue;
					}
					const auto& s = m_tempRegistry->getComponent<Shape>(e);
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
						drawShapeOutlineOverlay(drawList, cam, e, csgCol, 1.5f, true);
					}
				}
			}

			// Hovered shape outline (UI list hover or viewport hover in Select mode)
			Entity hoverShape = m_uiHoveredShape;
			if (!isValidEntityId(hoverShape) && m_toolMode == ToolMode::Select && m_editTarget == EditTarget::Shapes &&
				m_leftAction == LeftAction::None && !m_bindingPick.active && isMouseInViewport())
			{
				Entity hb = INVALID_ENTITY;
				int hl = -1;
				Entity hs = INVALID_ENTITY;
				pickViewportTarget(hb, hl, hs);
				hoverShape = hs;
			}
			if (isValidEntityId(hoverShape) && hoverShape != m_selectedShape)
			{
				drawShapeOutlineOverlay(drawList, cam, hoverShape, IM_COL32(255, 230, 110, 195), 1.6f);
			}

			// Selected shape outline
			if (isValidEntityId(m_selectedShape))
			{
				drawShapeOutlineOverlay(drawList, cam, m_selectedShape, IM_COL32(95, 205, 255, 235), 2.0f);
			}
		}

		// Box-select marquee
		if (m_leftAction == LeftAction::BoxSelect)
		{
			const ImVec2 p0 = worldToImGuiScreen(cam, m_boxSelect.startWorld);
			const ImVec2 p1 = worldToImGuiScreen(cam, m_boxSelect.currentWorld);
			if (std::hypot(p1.x - p0.x, p1.y - p0.y) >= 4.0f)
			{
				const ImVec2 rMin((std::min)(p0.x, p1.x), (std::min)(p0.y, p1.y));
				const ImVec2 rMax((std::max)(p0.x, p1.x), (std::max)(p0.y, p1.y));
				drawList->AddRectFilled(rMin, rMax, IM_COL32(80, 165, 255, 42));
				drawList->AddRect(rMin, rMax, IM_COL32(105, 190, 255, 230), 0.0f, 0, 1.5f);
			}
		}
	}

	void ClusterEditor::renderBallDragOverlay(ImDrawList* drawList) const
	{
		if (m_leftAction == LeftAction::DragBalls && m_ballDrag.hasMoved && isCtrlHeld())
		{
			const float rightEdge = viewportRight() - 155.0f;
			drawTextPill(drawList, ImVec2((std::max)(viewportLeft() + 12.0f, rightEdge), viewportTop() + 10.0f),
						 IM_COL32(18, 34, 44, 220), IM_COL32(85, 200, 240, 220), IM_COL32(210, 242, 255, 255),
						 "Resize Links (Ctrl)");
		}
		else if (m_leftAction == LeftAction::DragShape && m_shapeDrag.boundHint)
		{
			const ImVec2 mp = ImGui::GetIO().MousePos;
			drawTextPill(drawList, ImVec2(mp.x + 14.0f, mp.y - 24.0f), IM_COL32(42, 30, 14, 230),
						 IM_COL32(240, 185, 70, 230), IM_COL32(255, 235, 185, 255), "Driven by bindings");
		}
	}

	void ClusterEditor::renderRotatePivotOverlay(ImDrawList* drawList) const
	{
		if (!m_rotate.dragging || m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}
		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const ImVec2 p = worldToImGuiScreen(cam, m_rotate.startCenter);
		const ImU32 pivotCol = IM_COL32(255, 225, 95, 235);
		drawList->AddCircle(p, 7.0f, pivotCol, 0, 2.0f);
		drawList->AddLine(ImVec2(p.x - 10.0f, p.y), ImVec2(p.x + 10.0f, p.y), pivotCol, 1.5f);
		drawList->AddLine(ImVec2(p.x, p.y - 10.0f), ImVec2(p.x, p.y + 10.0f), pivotCol, 1.5f);

		char angleBuf[32]{};
		std::snprintf(angleBuf, sizeof(angleBuf), "%.1f deg", m_rotate.dragAngleDeg);
		drawTextPill(drawList, ImVec2(p.x + 12.0f, p.y - 12.0f), IM_COL32(18, 20, 24, 225), pivotCol,
					 IM_COL32(245, 245, 250, 255), angleBuf);
	}

	void ClusterEditor::renderGridOverlay(ImDrawList* drawList)
	{
		if (!gridEnabled())
		{
			return;
		}

		auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const float winW = static_cast<float>((std::max)(1, Display::width));
		const float winH = static_cast<float>((std::max)(1, Display::height));
		const float worldPerPixel = cam.position.z / (winH * 0.5f);
		if (GRID_CELL / worldPerPixel < 5.0f)
		{
			return; // too dense to be legible
		}

		const vec2 cornerA = ECS::Camera::screenPositionToWorldPosition2D(cam, vec2(0.0f, 0.0f));
		const vec2 cornerB = ECS::Camera::screenPositionToWorldPosition2D(cam, vec2(winW, winH));
		const float margin = GRID_CELL * 2.0f;
		const float minX = (std::min)(cornerA.x, cornerB.x) - margin;
		const float maxX = (std::max)(cornerA.x, cornerB.x) + margin;
		const float minY = (std::min)(cornerA.y, cornerB.y) - margin;
		const float maxY = (std::max)(cornerA.y, cornerB.y) + margin;

		const ImU32 color = IM_COL32(115, 135, 170, 60);

		auto toScreen = [&](vec2 world) -> ImVec2
		{
			const vec2 screen = ECS::Camera::worldPosition2DToScreenPosition(cam, world);
			return ImVec2(screen.x, winH - screen.y);
		};

		if (m_grid == GridMode::Square)
		{
			for (int x = static_cast<int>(std::floor(minX / GRID_CELL));
				 x <= static_cast<int>(std::ceil(maxX / GRID_CELL)); ++x)
			{
				const float wx = x * GRID_CELL;
				drawList->AddLine(toScreen(vec2(wx, minY)), toScreen(vec2(wx, maxY)), color);
			}
			for (int y = static_cast<int>(std::floor(minY / GRID_CELL));
				 y <= static_cast<int>(std::ceil(maxY / GRID_CELL)); ++y)
			{
				const float wy = y * GRID_CELL;
				drawList->AddLine(toScreen(vec2(minX, wy)), toScreen(vec2(maxX, wy)), color);
			}
			return;
		}

		// Hex grid: the centers form a triangular lattice. Draw its three
		// families of parallel lines so the hex arrangement is visible.
		const float h = HEX_ROW_HEIGHT;
		const float s3 = 0.86602540378f;
		const float diagonal = glm::length(vec2(maxX - minX, maxY - minY));
		const vec2 dirB(0.5f, s3);
		const vec2 dirC(0.5f, -s3);
		const vec2 normalB(-s3, 0.5f);
		const vec2 normalC(s3, 0.5f);

		// Family A: horizontal lines.
		for (int k = static_cast<int>(std::floor(minY / h)); k <= static_cast<int>(std::ceil(maxY / h)); ++k)
		{
			const float wy = k * h;
			drawList->AddLine(toScreen(vec2(minX, wy)), toScreen(vec2(maxX, wy)), color);
		}

		auto drawDiagonalFamily = [&](const vec2& normal, const vec2& direction)
		{
			const float c0 =
				(std::min)((std::min)(normal.x * minX + normal.y * minY, normal.x * maxX + normal.y * minY),
						   (std::min)(normal.x * minX + normal.y * maxY, normal.x * maxX + normal.y * maxY));
			const float c1 =
				(std::max)((std::max)(normal.x * minX + normal.y * minY, normal.x * maxX + normal.y * minY),
						   (std::max)(normal.x * minX + normal.y * maxY, normal.x * maxX + normal.y * maxY));
			for (int k = static_cast<int>(std::floor(c0 / h)); k <= static_cast<int>(std::ceil(c1 / h)); ++k)
			{
				const vec2 center = normal * (k * h);
				drawList->AddLine(toScreen(center - direction * diagonal), toScreen(center + direction * diagonal),
								  color);
			}
		};

		drawDiagonalFamily(normalB, dirB);
		drawDiagonalFamily(normalC, dirC);
	}

	ImVec2 ClusterEditor::worldToImGuiScreen(const Transform& cam, vec2 world) const
	{
		const float winH = static_cast<float>((std::max)(1, Display::height));
		return Shared::worldToImGuiScreen(cam, winH, world);
	}

	void ClusterEditor::drawTextPill(ImDrawList* drawList, ImVec2 pos, ImU32 bgCol, ImU32 borderCol, ImU32 textCol,
									 const char* text)
	{
		const ImVec2 size = ImGui::CalcTextSize(text);
		const ImVec2 pad(6.0f, 3.0f);
		const ImVec2 pMin(pos.x, pos.y);
		const ImVec2 pMax(pos.x + size.x + pad.x * 2.0f, pos.y + size.y + pad.y * 2.0f);
		drawList->AddRectFilled(pMin, pMax, bgCol, 4.0f);
		drawList->AddRect(pMin, pMax, borderCol, 4.0f);
		drawList->AddText(ImVec2(pMin.x + pad.x, pMin.y + pad.y), textCol, text);
	}

	void ClusterEditor::renderHiddenDotsOverlay(ImDrawList* drawList) const
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}

		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const float r = (std::max)(4.5f, BALL_WORLD_RADIUS / worldPerPixel());
		constexpr int kDashCount = 12;
		constexpr float kTwoPi = 6.28318530718f;
		constexpr float kStepAngle = kTwoPi / static_cast<float>(kDashCount);
		constexpr float kArcLen = kStepAngle * 0.58f;
		const ImU32 fillCol = IM_COL32(25, 32, 42, 75);
		const ImU32 ringCol = IM_COL32(175, 200, 225, 190);
		const ImU32 crossCol = IM_COL32(175, 200, 225, 160);

		for (const auto& b : m_balls)
		{
			if (!isValidEntityId(b.entity) || !hasTransform(b.entity) || m_tempRegistry->hasComponent<Dot>(b.entity))
			{
				continue;
			}
			const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
			const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
			drawList->AddCircleFilled(c, r, fillCol);
			for (int i = 0; i < kDashCount; ++i)
			{
				const float a0 = static_cast<float>(i) * kStepAngle;
				const float a1 = a0 + kArcLen;
				drawList->PathArcTo(c, r, a0, a1, 3);
				drawList->PathStroke(ringCol, 0, 1.5f);
			}
			const float cr = r * 0.35f;
			drawList->AddLine(ImVec2(c.x - cr, c.y), ImVec2(c.x + cr, c.y), crossCol, 1.2f);
			drawList->AddLine(ImVec2(c.x, c.y - cr), ImVec2(c.x, c.y + cr), crossCol, 1.2f);
		}
	}

	void ClusterEditor::renderFixedPinsOverlay(ImDrawList* drawList)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}

		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const float r = (std::clamp)(BALL_WORLD_RADIUS / worldPerPixel() * 0.55f, 4.5f, 12.0f);

		for (const auto& b : m_balls)
		{
			if (!hasTransform(b.entity) || !m_tempRegistry->hasComponent<RigidBody2D>(b.entity))
			{
				continue;
			}

			bool isPinned = m_tempRegistry->getComponent<RigidBody2D>(b.entity).isFixed;
			if (m_leftAction == LeftAction::DragBalls)
			{
				for (const auto& entry : m_ballDrag.balls)
				{
					if (entry.entity == b.entity)
					{
						isPinned = entry.keepFixed;
						break;
					}
				}
			}
			if (!isPinned)
			{
				continue;
			}

			const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
			const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
			const ImVec2 pts[4] = {ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r),
								   ImVec2(c.x - r, c.y)};
			drawList->AddPolyline(pts, 4, IM_COL32(255, 220, 60, 235), ImDrawFlags_Closed, 2.0f);
			drawList->AddCircleFilled(c, 2.2f, IM_COL32(255, 220, 60, 240));
		}
	}

	void ClusterEditor::drawLinkRestExtentTicks(ImDrawList* drawList, ImVec2 sa, ImVec2 sb, float restDist,
												float worldPerPx, ImU32 color) const
	{
		const float dx = sb.x - sa.x;
		const float dy = sb.y - sa.y;
		const float lenPx = std::sqrt(dx * dx + dy * dy);
		if (lenPx < 2.0f || worldPerPx <= 1e-6f)
		{
			return;
		}

		const float restPx = restDist / worldPerPx;
		if (std::abs(restPx - lenPx) < 3.0f)
		{
			return;
		}

		const float ux = dx / lenPx;
		const float uy = dy / lenPx;
		const float nx = -uy;
		const float ny = ux;
		const ImVec2 mid((sa.x + sb.x) * 0.5f, (sa.y + sb.y) * 0.5f);
		const float halfSpan = restPx * 0.5f;
		const ImVec2 tickA(mid.x - ux * halfSpan, mid.y - uy * halfSpan);
		const ImVec2 tickB(mid.x + ux * halfSpan, mid.y + uy * halfSpan);
		const float tickHalf = 5.5f;

		drawList->AddLine(ImVec2(tickA.x - nx * tickHalf, tickA.y - ny * tickHalf),
						  ImVec2(tickA.x + nx * tickHalf, tickA.y + ny * tickHalf), color, 1.8f);
		drawList->AddLine(ImVec2(tickB.x - nx * tickHalf, tickB.y - ny * tickHalf),
						  ImVec2(tickB.x + nx * tickHalf, tickB.y + ny * tickHalf), color, 1.8f);
	}

	void ClusterEditor::drawLinkSegment(ImDrawList* drawList, const Transform& cam,
										const ClusterEditor::DistanceLink& link, float worldPerPx, bool isModifyMode,
										bool isSelected, bool isHovered, bool dimUnselected) const
	{
		if (!hasTransform(link.a) || !hasTransform(link.b))
		{
			return;
		}

		const auto& ta = m_tempRegistry->getComponent<Transform>(link.a);
		const auto& tb = m_tempRegistry->getComponent<Transform>(link.b);
		const ImVec2 sa = worldToImGuiScreen(cam, vec2(ta.position.x, ta.position.y));
		const ImVec2 sb = worldToImGuiScreen(cam, vec2(tb.position.x, tb.position.y));

		const bool isDist = (link.type == LinkType::Distance);
		const float k = isDist ? 1.0f : getLinkStiffness(link);
		float thickness = isDist ? 2.2f : (1.8f + 2.0f * stiffnessToNormalizedLog(k));
		if (isModifyMode)
		{
			thickness += 0.6f;
		}
		if (isSelected)
		{
			thickness += 1.0f;
		}
		if (isHovered)
		{
			thickness += 1.2f;
		}

		const bool dimmed = dimUnselected && !isSelected && !isHovered;
		const uint8_t coreAlpha = dimmed ? 105 : ((isSelected || isHovered) ? 255 : 225);
		const uint8_t casingAlpha = dimmed ? 65 : ((isSelected || isHovered) ? 215 : 145);

		if (isHovered)
		{
			drawList->AddLine(sa, sb, IM_COL32(255, 235, 85, 215), thickness + 7.5f);
		}
		else if (isSelected)
		{
			drawList->AddLine(sa, sb, IM_COL32(240, 248, 255, 165), thickness + 5.5f);
		}

		const ImU32 casingColor = IM_COL32(12, 14, 18, casingAlpha);
		const ImU32 coreColor = isDist ? IM_COL32(190, 232, 255, coreAlpha) : stiffnessToColor(k, coreAlpha);

		if (isDist)
		{
			drawDashedLine(drawList, sa, sb, casingColor, thickness + 1.8f, 9.0f, 5.0f);
			drawDashedLine(drawList, sa, sb, coreColor, thickness, 9.0f, 5.0f);
		}
		else
		{
			drawList->AddLine(sa, sb, casingColor, thickness + 1.8f);
			drawList->AddLine(sa, sb, coreColor, thickness);
		}

		if (isSelected || isHovered)
		{
			const ImU32 capCol = isHovered ? IM_COL32(255, 235, 90, 240) : IM_COL32(245, 250, 255, 235);
			drawList->AddCircleFilled(sa, 3.0f, IM_COL32(12, 14, 18, 220));
			drawList->AddCircleFilled(sb, 3.0f, IM_COL32(12, 14, 18, 220));
			drawList->AddCircleFilled(sa, 2.0f, capCol);
			drawList->AddCircleFilled(sb, 2.0f, capCol);
			drawLinkRestExtentTicks(drawList, sa, sb, link.restDistance, worldPerPx, capCol);
		}
	}

	void ClusterEditor::renderLinksOverlay(ImDrawList* drawList)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr || m_links.empty() ||
			m_editTarget != EditTarget::Constraints)
		{
			return;
		}

		Entity hoverConstraint = static_cast<Entity>(-1);
		if (m_leftAction == LeftAction::DragLink && m_linkModify.dragActive &&
			isValidEntityId(m_linkModify.draggedConstraint))
		{
			hoverConstraint = m_linkModify.draggedConstraint;
		}
		else if (m_toolMode == ToolMode::Select && m_editTarget == EditTarget::Constraints &&
				 m_leftAction == LeftAction::None && !m_bindingPick.active && isMouseInViewport())
		{
			Entity hb = INVALID_ENTITY;
			int hl = -1;
			Entity hs = INVALID_ENTITY;
			pickViewportTarget(hb, hl, hs);
			if (hl >= 0 && hl < static_cast<int>(m_links.size()))
			{
				hoverConstraint = m_links[static_cast<size_t>(hl)].constraintEntity;
			}
		}

		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const float worldPerPx = worldPerPixel();
		const bool isSelectMode = (m_toolMode == ToolMode::Select && m_editTarget == EditTarget::Constraints);
		const bool hasSelection = !m_selectedLinkConstraints.empty();

		std::vector<size_t> selectedIndices;
		std::vector<size_t> hoveredIndices;

		for (size_t i = 0; i < m_links.size(); ++i)
		{
			const DistanceLink& link = m_links[i];
			const bool isHovered =
				(link.constraintEntity == m_uiHoveredLink) || (link.constraintEntity == hoverConstraint);
			const bool isSelected = isLinkSelected(link.constraintEntity);

			if (isHovered)
			{
				hoveredIndices.push_back(i);
			}
			else if (isSelected)
			{
				selectedIndices.push_back(i);
			}
			else
			{
				drawLinkSegment(drawList, cam, link, worldPerPx, isSelectMode, false, false, hasSelection);
			}
		}

		for (size_t idx : selectedIndices)
		{
			drawLinkSegment(drawList, cam, m_links[idx], worldPerPx, isSelectMode, true, false, hasSelection);
		}
		for (size_t idx : hoveredIndices)
		{
			const DistanceLink& link = m_links[idx];
			drawLinkSegment(drawList, cam, link, worldPerPx, isSelectMode, isLinkSelected(link.constraintEntity), true,
							hasSelection);
		}
	}

	void ClusterEditor::renderStiffnessLegendOverlay(ImDrawList* drawList) const
	{
		if (m_links.empty() || m_editTarget != EditTarget::Constraints)
		{
			return;
		}

		const float viewBottom = viewportBottom();
		const float viewW = viewportWidth();
		if (viewBottom - viewportTop() < 80.0f || viewW < 280.0f)
		{
			return;
		}

		const float x0 = viewportLeft() + 12.0f;
		const float y0 = viewBottom - 36.0f;
		const float w = 260.0f;
		const float h = 26.0f;

		drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(16, 18, 22, 205), 4.0f);
		drawList->AddRect(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(75, 82, 95, 190), 4.0f);

		drawList->AddText(ImVec2(x0 + 7.0f, y0 + 6.0f), IM_COL32(200, 208, 220, 235), "k .001");

		const float barX0 = x0 + 50.0f;
		const float barY0 = y0 + 9.0f;
		const float barW = 104.0f;
		const float barH = 8.0f;
		const float segPos[5] = {0.0f, 0.30f, 0.55f, 0.78f, 1.0f};
		const ImU32 segCols[5] = {IM_COL32(80, 145, 255, 255), IM_COL32(45, 220, 210, 255),
								  IM_COL32(115, 235, 105, 255), IM_COL32(255, 200, 55, 255),
								  IM_COL32(255, 85, 60, 255)};

		for (int i = 0; i < 4; ++i)
		{
			const float sx0 = barX0 + barW * segPos[i];
			const float sx1 = barX0 + barW * segPos[i + 1];
			drawList->AddRectFilledMultiColor(ImVec2(sx0, barY0), ImVec2(sx1, barY0 + barH), segCols[i], segCols[i + 1],
											  segCols[i + 1], segCols[i]);
		}
		drawList->AddRect(ImVec2(barX0, barY0), ImVec2(barX0 + barW, barY0 + barH), IM_COL32(30, 34, 40, 220));
		drawList->AddText(ImVec2(barX0 + barW + 5.0f, y0 + 6.0f), IM_COL32(200, 208, 220, 235), "1.0");

		const float dashX0 = barX0 + barW + 34.0f;
		drawDashedLine(drawList, ImVec2(dashX0, y0 + 13.0f), ImVec2(dashX0 + 22.0f, y0 + 13.0f),
					   IM_COL32(190, 232, 255, 245), 2.2f, 5.0f, 3.0f);
		drawList->AddText(ImVec2(dashX0 + 26.0f, y0 + 6.0f), IM_COL32(190, 232, 255, 235), "Dist");
	}

	void ClusterEditor::renderPendingConstraintOverlay(ImDrawList* drawList)
	{
		if (!isValidEntityId(m_constraintStartBall) || !hasTransform(m_constraintStartBall))
		{
			return;
		}

		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const auto& t = m_tempRegistry->getComponent<Transform>(m_constraintStartBall);
		const vec2 startWorld(t.position.x, t.position.y);
		const ImVec2 center = worldToImGuiScreen(cam, startWorld);
		const ImU32 color =
			(m_toolMode == ToolMode::Distance) ? IM_COL32(85, 215, 255, 225) : IM_COL32(255, 175, 65, 225);
		const float ringRadius = (std::max)(8.0f, BALL_WORLD_RADIUS / worldPerPixel() + 5.0f);

		vec2 endWorld = getMouseWorldPosition();
		ImVec2 endScreen = ImGui::GetIO().MousePos;
		const Entity hoveredTarget = isMouseInViewport() ? pickBallAtMouse() : static_cast<Entity>(-1);
		if (isValidEntityId(hoveredTarget) && hoveredTarget != m_constraintStartBall && hasTransform(hoveredTarget))
		{
			const auto& tb = m_tempRegistry->getComponent<Transform>(hoveredTarget);
			endWorld = vec2(tb.position.x, tb.position.y);
			endScreen = worldToImGuiScreen(cam, endWorld);
		}

		drawList->AddCircle(center, ringRadius, color, 0, 2.5f);
		drawList->AddLine(center, endScreen, color, 2.5f);

		char distBuf[32]{};
		std::snprintf(distBuf, sizeof(distBuf), "d = %.2f", glm::length(endWorld - startWorld));
		const ImVec2 mid((center.x + endScreen.x) * 0.5f + 10.0f, (center.y + endScreen.y) * 0.5f - 12.0f);
		drawTextPill(drawList, mid, IM_COL32(20, 22, 26, 215), color, IM_COL32(240, 240, 245, 255), distBuf);
	}

	void ClusterEditor::renderToolHoverOverlay(ImDrawList* drawList)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr || m_bindingPick.active)
		{
			return;
		}

		const bool draggingLink = (m_leftAction == LeftAction::DragLink && m_linkModify.dragActive);
		if (!draggingLink && (m_leftAction != LeftAction::None || !isMouseInViewport()))
		{
			return;
		}

		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const float ballPx = (std::max)(4.0f, BALL_WORLD_RADIUS / worldPerPixel());
		const ImVec2 mouseScreen = ImGui::GetIO().MousePos;

		switch (m_toolMode)
		{
			case ToolMode::Select:
			{
				if (!m_showGizmos)
				{
					break;
				}
				DistanceLink* target = draggingLink ? findLinkByConstraint(m_linkModify.draggedConstraint) : nullptr;
				Entity hoverBall = INVALID_ENTITY;
				if (target == nullptr && isMouseInViewport())
				{
					Entity hb = INVALID_ENTITY;
					int hl = -1;
					Entity hs = INVALID_ENTITY;
					pickViewportTarget(hb, hl, hs);
					hoverBall = hb;
					if (hl >= 0 && hl < static_cast<int>(m_links.size()))
					{
						target = &m_links[static_cast<size_t>(hl)];
					}
				}

				if (isValidEntityId(hoverBall) && !isBallSelected(hoverBall) && hasTransform(hoverBall))
				{
					const auto& t = m_tempRegistry->getComponent<Transform>(hoverBall);
					const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
					drawList->AddCircle(c, ballPx + 4.0f, IM_COL32(255, 230, 110, 220), 0, 2.0f);
				}
				else if (target != nullptr && hasTransform(target->a) && hasTransform(target->b))
				{
					const float k = getLinkStiffness(*target);
					const float curLen = getLinkCurrentDistance(*target);
					const ImU32 col =
						(target->type == LinkType::Distance) ? IM_COL32(190, 232, 255, 245) : stiffnessToColor(k, 255);
					char kBuf[24]{};
					formatFloatCompact(kBuf, sizeof(kBuf), k, 5);
					char label[96]{};
					if (target->type == LinkType::Distance)
					{
						if (std::abs(curLen - target->restDistance) > 0.01f)
						{
							std::snprintf(label, sizeof(label), "Distance  d=%.3f  (cur %.3f)", target->restDistance,
										  curLen);
						}
						else
						{
							std::snprintf(label, sizeof(label), "Distance  d=%.3f", target->restDistance);
						}
					}
					else
					{
						if (std::abs(curLen - target->restDistance) > 0.01f)
						{
							std::snprintf(label, sizeof(label), "Spring  d=%.3f  (cur %.3f)  k=%s",
										  target->restDistance, curLen, kBuf);
						}
						else
						{
							std::snprintf(label, sizeof(label), "Spring  d=%.3f  k=%s", target->restDistance, kBuf);
						}
					}
					drawTextPill(drawList, ImVec2(mouseScreen.x + 14.0f, mouseScreen.y - 24.0f),
								 IM_COL32(18, 20, 24, 232), col, IM_COL32(245, 245, 250, 255), label);
				}
				break;
			}
			case ToolMode::Add:
			{
				const vec2 rawPos = getMouseWorldPosition();
				const vec2 pos = computeNonOverlappingPlacement(rawPos, rawPos, static_cast<Entity>(-1));
				const ImVec2 p = worldToImGuiScreen(cam, pos);
				drawList->AddCircleFilled(p, ballPx, materialToImColor(static_cast<uint16_t>(m_selectedMaterial), 75));
				drawList->AddCircle(p, ballPx, materialToImColor(static_cast<uint16_t>(m_selectedMaterial), 220), 0,
									2.0f);
				break;
			}
			case ToolMode::AddShape:
			{
				vec2 spawnPos = getMouseWorldPosition();
				if (gridEnabled())
				{
					spawnPos = (m_grid == GridMode::Hex) ? nearestHexCellCenter(spawnPos)
														 : vec2(std::round(spawnPos.x / GRID_CELL) * GRID_CELL,
																std::round(spawnPos.y / GRID_CELL) * GRID_CELL);
				}
				const ImU32 previewCol = IM_COL32(190, 140, 255, 195);
				if (!m_addShapeIsCustom)
				{
					Shape preview{};
					preview.distanceFieldId = m_selectedAddShapeId;
					Shared::initDefaultShapeParameters(preview, m_selectedAddShapeId, spawnPos);
					const float winH = static_cast<float>((std::max)(1, Display::height));
					const float timeNow = m_tempSvc->time().time();
					if (!Shared::drawShape2DOutline(drawList, preview, cam, winH, viewportLeft(), viewportRight(),
													timeNow, previewCol, 1.8f, true, true))
					{
						const ImVec2 cp = worldToImGuiScreen(cam, spawnPos);
						Shared::drawDottedCircle(drawList, cp, 12.0f, previewCol, 1.8f);
					}
				}
				else
				{
					const ImVec2 cp = worldToImGuiScreen(cam, spawnPos);
					Shared::drawDottedCircle(drawList, cp, 12.0f, previewCol, 1.8f);
					const ImVec2 hLine[2] = {ImVec2(cp.x - 16.0f, cp.y), ImVec2(cp.x + 16.0f, cp.y)};
					const ImVec2 vLine[2] = {ImVec2(cp.x, cp.y - 16.0f), ImVec2(cp.x, cp.y + 16.0f)};
					Shared::drawDottedPolyline(drawList, hLine, 2, false, previewCol, 1.6f);
					Shared::drawDottedPolyline(drawList, vLine, 2, false, previewCol, 1.6f);
				}
				break;
			}
			case ToolMode::Spring:
			case ToolMode::Distance:
			{
				const Entity hoverBall = pickBallAtMouse();
				if (isValidEntityId(hoverBall) && hoverBall != m_constraintStartBall && hasTransform(hoverBall))
				{
					const auto& t = m_tempRegistry->getComponent<Transform>(hoverBall);
					const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
					const ImU32 col =
						(m_toolMode == ToolMode::Distance) ? IM_COL32(85, 215, 255, 225) : IM_COL32(255, 175, 65, 225);
					drawList->AddCircle(c, ballPx + 4.0f, col, 0, 2.5f);
				}
				break;
			}
			case ToolMode::Paint:
			{
				const Entity hoverBall = pickBallAtMouse();
				if (isValidEntityId(hoverBall) && hasTransform(hoverBall))
				{
					const auto& t = m_tempRegistry->getComponent<Transform>(hoverBall);
					const ImVec2 c = worldToImGuiScreen(cam, vec2(t.position.x, t.position.y));
					drawList->AddCircle(c, ballPx + 4.0f,
										materialToImColor(static_cast<uint16_t>(m_selectedMaterial), 235), 0, 2.6f);
				}
				break;
			}
		}
	}

	void ClusterEditor::renderSimulationBannerOverlay(ImDrawList* drawList)
	{
		if (!m_isSimulating)
		{
			return;
		}
		const char* text = "SIMULATING (Preview)  |  Space: Stop & Rewind";
		drawTextPill(drawList, ImVec2(viewportLeft() + 12.0f, viewportTop() + 10.0f), IM_COL32(45, 26, 14, 225),
					 IM_COL32(235, 130, 50, 235), IM_COL32(255, 230, 200, 255), text);
	}

	void ClusterEditor::renderBindingOverlay(ImDrawList* drawList)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}
		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());

		// Subtle A/B reference visualization for the currently selected shape
		if (m_showGizmos && isValidEntityId(m_selectedShape) && m_tempRegistry->isEntityAlive(m_selectedShape) &&
			m_tempRegistry->hasComponent<ShapeParamBindings>(m_selectedShape))
		{
			const auto& bindings = m_tempRegistry->getComponent<ShapeParamBindings>(m_selectedShape);
			std::unordered_set<Entity> markedA;
			std::unordered_set<Entity> markedB;
			std::unordered_set<Entity> markedSourceShapes;
			for (const auto& slot : bindings.slots)
			{
				if (slot.source == ShapeParamBindingSource::None)
					continue;
				const Entity eA = (slot.entityA == INVALID_ENTITY) ? m_selectedShape : slot.entityA;
				if (bindingUsesShapeParam(slot.source))
				{
					if (eA != m_selectedShape && m_tempRegistry->isEntityAlive(eA) &&
						m_tempRegistry->hasComponent<Shape>(eA) && markedSourceShapes.insert(eA).second)
					{
						drawShapeOutlineOverlay(drawList, cam, eA, IM_COL32(90, 220, 255, 220), 2.0f, true);
					}
					continue;
				}
				const bool usesB = bindingUsesEntityB(slot.source);
				const Entity eB =
					usesB ? ((slot.entityB == INVALID_ENTITY) ? m_selectedShape : slot.entityB) : INVALID_ENTITY;

				if (m_tempRegistry->isEntityAlive(eA) && hasTransform(eA))
				{
					const vec2 wA(m_tempRegistry->getComponent<Transform>(eA).position);
					const ImVec2 sA = worldToImGuiScreen(cam, wA);
					if (markedA.insert(eA).second)
					{
						drawList->AddCircle(sA, 13.0f, IM_COL32(90, 220, 255, 220), 0, 2.0f);
						drawTextPill(drawList, ImVec2(sA.x + 10.0f, sA.y - 22.0f), IM_COL32(14, 30, 40, 220),
									 IM_COL32(90, 220, 255, 220), IM_COL32(220, 248, 255, 255), "A");
					}
					if (usesB && m_tempRegistry->isEntityAlive(eB) && hasTransform(eB))
					{
						const vec2 wB(m_tempRegistry->getComponent<Transform>(eB).position);
						const ImVec2 sB = worldToImGuiScreen(cam, wB);
						drawList->AddLine(sA, sB, IM_COL32(255, 200, 90, 175), 1.5f);
						if (markedB.insert(eB).second)
						{
							drawList->AddCircle(sB, 16.0f, IM_COL32(255, 195, 75, 220), 0, 2.0f);
							drawTextPill(drawList, ImVec2(sB.x + 10.0f, sB.y + 4.0f), IM_COL32(42, 30, 12, 220),
										 IM_COL32(255, 195, 75, 220), IM_COL32(255, 240, 200, 255), "B");
						}
					}
				}
			}
		}

		if (!m_bindingPick.active)
		{
			return;
		}

		const bool pickingB = (m_bindingPick.slotIndex == -1 && m_bindingPick.presetEntityA != INVALID_ENTITY) ||
							  (m_bindingPick.slotIndex >= 0 && m_bindingPick.targetSlotAB == 1);
		const char* pickPrompt = m_bindingPick.pickShape ? "Pick Shape for binding (Esc/RMB cancel)"
														 : (pickingB ? "Pick Dot B for binding (Esc/RMB cancel)"
																	 : "Pick Dot A for binding (Esc/RMB cancel)");
		drawTextPill(drawList, ImVec2(viewportLeft() + 14.0f, viewportTop() + 10.0f), IM_COL32(18, 34, 44, 235),
					 IM_COL32(85, 200, 240, 240), IM_COL32(220, 245, 255, 255), pickPrompt);

		if (m_bindingPick.presetEntityA != INVALID_ENTITY && hasTransform(m_bindingPick.presetEntityA))
		{
			const vec2 wA(m_tempRegistry->getComponent<Transform>(m_bindingPick.presetEntityA).position);
			const ImVec2 sA = worldToImGuiScreen(cam, wA);
			drawList->AddCircle(sA, 15.0f, IM_COL32(90, 220, 255, 255), 0, 2.5f);
		}

		if (isMouseInViewport())
		{
			if (m_bindingPick.pickShape)
			{
				const Entity hoverShape = pickShapeAtMouse();
				if (isValidEntityId(hoverShape))
				{
					drawShapeOutlineOverlay(drawList, cam, hoverShape, IM_COL32(90, 220, 255, 255), 2.5f);
				}
			}
			else
			{
				const Entity hover = pickBallAtMouse();
				if (isValidEntityId(hover) && hasTransform(hover))
				{
					const vec2 wH(m_tempRegistry->getComponent<Transform>(hover).position);
					const ImVec2 sH = worldToImGuiScreen(cam, wH);
					drawList->AddCircle(sH, 16.0f, pickingB ? IM_COL32(255, 195, 75, 255) : IM_COL32(90, 220, 255, 255),
										0, 2.5f);
				}
			}
		}
	}

} // namespace WeirdEngine::Tools

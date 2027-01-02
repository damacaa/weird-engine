#include "cluster-editor/ClusterEditor.h"
#include "shared/EditorCameraInput.h"

namespace WeirdEngine::Tools
{
	void ClusterEditor::handleImGuiShortcuts()
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}

		const bool modalBlocking =
			m_unsavedPrompt.isOpenOrPending() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
		if (modalBlocking)
		{
			return;
		}

		const bool allowUndo = !m_isSimulating && !m_rotate.dragging && m_leftAction == LeftAction::None;
		switch (pollUndoShortcut(allowUndo))
		{
			case UndoShortcutAction::Undo:
				undo();
				return;
			case UndoShortcutAction::Redo:
				redo();
				return;
			case UndoShortcutAction::None:
				break;
		}

		const ImGuiIO& io = ImGui::GetIO();
		if (!io.KeyCtrl || io.KeyAlt || io.WantTextInput)
		{
			return;
		}

		if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false))
		{
			saveCluster();
		}
		else if (!io.KeyShift && (ImGui::IsKeyPressed(ImGuiKey_O, false) || ImGui::IsKeyPressed(ImGuiKey_L, false)))
		{
			requestOpenLoadFileDialog();
		}
		else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_N, false))
		{
			requestNewCluster();
		}
		else if (!io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_A, false) && !ImGui::IsAnyItemActive())
		{
			if (m_editTarget == EditTarget::Dots)
			{
				selectAllBalls();
				requestSideTab(SideTab::Inspector);
			}
			else if (m_editTarget == EditTarget::Constraints)
			{
				selectLinksByFilter(LinkFilterMode::All);
				requestSideTab(SideTab::Inspector);
			}
		}
	}

	bool ClusterEditor::isCtrlHeld() const
	{
		return (m_tempSvc != nullptr && m_tempSvc->input().getKey(Input::LeftCtrl)) || ImGui::GetIO().KeyCtrl;
	}

	bool ClusterEditor::isShiftHeld() const
	{
		return (m_tempSvc != nullptr && m_tempSvc->input().getKey(Input::LeftShift)) || ImGui::GetIO().KeyShift;
	}

	vec2 ClusterEditor::getMouseWorldPosition()
	{
		auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		return ECS::Camera::screenPositionToWorldPosition2D(
			cam, vec2(m_tempSvc->input().getMouseX(), m_tempSvc->input().getMouseY()));
	}

	bool ClusterEditor::gridEnabled() const
	{
		return m_grid != GridMode::Off;
	}

	vec2 ClusterEditor::snapToGrid(vec2 pos, Entity exclude)
	{
		if (m_grid == GridMode::Hex)
		{
			return snapToHexGrid(pos, exclude);
		}
		return snapToSquareGrid(pos, exclude);
	}

	vec2 ClusterEditor::snapToSquareGrid(vec2 pos, Entity exclude)
	{
		vec2 nearest(std::round(pos.x / GRID_CELL) * GRID_CELL, std::round(pos.y / GRID_CELL) * GRID_CELL);

		if (!isCellOccupied(nearest, exclude))
			return nearest;

		// Spiral outward to find the closest free cell.
		for (int radius = 1; radius <= 50; ++radius)
		{
			float bestDist = (std::numeric_limits<float>::max)();
			vec2 bestCell = nearest;
			bool found = false;

			for (int dx = -radius; dx <= radius; ++dx)
			{
				for (int dy = -radius; dy <= radius; ++dy)
				{
					if (std::abs(dx) != radius && std::abs(dy) != radius)
						continue; // only check the outer ring

					vec2 candidate(nearest.x + dx * GRID_CELL, nearest.y + dy * GRID_CELL);

					if (isCellOccupied(candidate, exclude))
						continue;

					float d = glm::length(candidate - pos);
					if (d < bestDist)
					{
						bestDist = d;
						bestCell = candidate;
						found = true;
					}
				}
			}

			if (found)
				return bestCell;
		}

		return nearest; // fallback
	}

	vec2 ClusterEditor::hexCellCenter(int col, int row) const
	{
		const float offset = ((row & 1) != 0) ? GRID_CELL * 0.5f : 0.0f;
		return vec2(col * GRID_CELL + offset, row * HEX_ROW_HEIGHT);
	}

	vec2 ClusterEditor::nearestHexCellCenter(vec2 pos) const
	{
		const int baseRow = static_cast<int>(std::round(pos.y / HEX_ROW_HEIGHT));
		vec2 best = hexCellCenter(0, 0);
		float bestDist = (std::numeric_limits<float>::max)();

		for (int row = baseRow - 1; row <= baseRow + 1; ++row)
		{
			const float offset = ((row & 1) != 0) ? GRID_CELL * 0.5f : 0.0f;
			const int col = static_cast<int>(std::round((pos.x - offset) / GRID_CELL));
			const vec2 center = hexCellCenter(col, row);
			const float d = glm::length2(center - pos);
			if (d < bestDist)
			{
				bestDist = d;
				best = center;
			}
		}

		return best;
	}

	vec2 ClusterEditor::snapToHexGrid(vec2 pos, Entity exclude)
	{
		const vec2 nearest = nearestHexCellCenter(pos);
		if (!isCellOccupied(nearest, exclude))
			return nearest;

		// Spiral through hex rings in axial coordinates to find the closest free cell.
		const int centerRow = static_cast<int>(std::round(nearest.y / HEX_ROW_HEIGHT));
		const int centerCol = static_cast<int>(std::round(nearest.x / GRID_CELL));
		const int centerQ = centerCol - (centerRow - (centerRow & 1)) / 2;
		const int centerR = centerRow;

		for (int radius = 1; radius <= 50; ++radius)
		{
			float bestDist = (std::numeric_limits<float>::max)();
			vec2 bestCell = nearest;
			bool found = false;

			for (int q = centerQ - radius; q <= centerQ + radius; ++q)
			{
				for (int r = centerR - radius; r <= centerR + radius; ++r)
				{
					const int dq = q - centerQ;
					const int dr = r - centerR;
					if ((std::max)({std::abs(dq), std::abs(dr), std::abs(dq + dr)}) != radius)
						continue; // only check the outer ring

					const int col = q + (r - (r & 1)) / 2;
					const vec2 candidate = hexCellCenter(col, r);

					if (isCellOccupied(candidate, exclude))
						continue;

					const float d = glm::length(candidate - pos);
					if (d < bestDist)
					{
						bestDist = d;
						bestCell = candidate;
						found = true;
					}
				}
			}

			if (found)
				return bestCell;
		}

		return nearest; // fallback
	}

	bool ClusterEditor::isCellOccupied(vec2 cell, Entity exclude) const
	{
		constexpr float MIN_SEP_SQ = (BALL_DIAMETER - 0.02f) * (BALL_DIAMETER - 0.02f);
		for (const auto& b : m_balls)
		{
			if (b.entity == exclude || !hasTransform(b.entity))
			{
				continue;
			}
			const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
			const vec2 p(t.position.x, t.position.y);
			if (glm::length2(p - cell) < MIN_SEP_SQ)
			{
				return true;
			}
		}
		return false;
	}

	float ClusterEditor::minBallDistanceSqToOthers(vec2 pos, Entity excludeBall) const
	{
		float minSq = (std::numeric_limits<float>::max)();
		for (const auto& b : m_balls)
		{
			if (b.entity == excludeBall || !hasTransform(b.entity))
			{
				continue;
			}
			const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
			const vec2 other(t.position.x, t.position.y);
			minSq = (std::min)(minSq, glm::length2(pos - other));
		}
		return minSq;
	}

	vec2 ClusterEditor::projectOutOfBalls(vec2 pos, vec2 fallbackFrom, Entity excludeBall, int sweeps) const
	{
		constexpr float MIN_DIST_SQ = BALL_DIAMETER * BALL_DIAMETER;
		for (int s = 0; s < sweeps; ++s)
		{
			bool anyPushed = false;
			for (size_t i = 0; i < m_balls.size(); ++i)
			{
				const Entity otherEnt = m_balls[i].entity;
				if (otherEnt == excludeBall || !hasTransform(otherEnt))
				{
					continue;
				}
				const auto& t = m_tempRegistry->getComponent<Transform>(otherEnt);
				const vec2 other(t.position.x, t.position.y);
				const vec2 diff = pos - other;
				const float distSq = glm::length2(diff);
				if (distSq >= MIN_DIST_SQ - 1e-6f)
				{
					continue;
				}
				anyPushed = true;

				vec2 dir(1.0f, 0.0f);
				if (distSq >= 1e-8f)
				{
					dir = diff / std::sqrt(distSq);
				}
				else
				{
					const vec2 fbDiff = fallbackFrom - other;
					const float fbLenSq = glm::length2(fbDiff);
					if (fbLenSq >= 1e-8f)
					{
						dir = fbDiff / std::sqrt(fbLenSq);
					}
					else
					{
						const float angle = static_cast<float>(i) * 2.3999632f;
						dir = vec2(std::cos(angle), std::sin(angle));
					}
				}
				pos = other + dir * BALL_DIAMETER;
			}
			if (!anyPushed)
			{
				break;
			}
		}
		return pos;
	}

	vec2 ClusterEditor::resolveBallDragNonOverlap(vec2 candidate, vec2 fallbackFrom, Entity excludeBall) const
	{
		constexpr float VALID_DIST_SQ = (BALL_DIAMETER - 2e-3f) * (BALL_DIAMETER - 2e-3f);
		if (m_balls.empty())
		{
			return candidate;
		}

		const vec2 projected = projectOutOfBalls(candidate, fallbackFrom, excludeBall);
		if (minBallDistanceSqToOthers(projected, excludeBall) >= VALID_DIST_SQ)
		{
			return projected;
		}

		// Candidate landed inside a tight pocket; bisect along the move segment so surface sliding stops cleanly.
		if (minBallDistanceSqToOthers(fallbackFrom, excludeBall) >= VALID_DIST_SQ)
		{
			vec2 best = fallbackFrom;
			float lo = 0.0f;
			float hi = 1.0f;
			for (int step = 0; step < 5; ++step)
			{
				const float mid = 0.5f * (lo + hi);
				const vec2 midProj = projectOutOfBalls(glm::mix(fallbackFrom, candidate, mid), best, excludeBall);
				if (minBallDistanceSqToOthers(midProj, excludeBall) >= VALID_DIST_SQ)
				{
					best = midProj;
					lo = mid;
				}
				else
				{
					hi = mid;
				}
			}
			return best;
		}

		// Previously overlapped ball: keep whichever projection creates more clearance.
		const vec2 fallbackProj = projectOutOfBalls(fallbackFrom, fallbackFrom, excludeBall);
		return (minBallDistanceSqToOthers(projected, excludeBall) >=
				minBallDistanceSqToOthers(fallbackProj, excludeBall))
				   ? projected
				   : fallbackProj;
	}

	vec2 ClusterEditor::computeNonOverlappingPlacement(vec2 worldPos, vec2 fallbackFrom, Entity excludeBall)
	{
		if (gridEnabled())
		{
			const vec2 snapped = snapToGrid(worldPos, excludeBall);
			if (!isCellOccupied(snapped, excludeBall))
			{
				return snapped;
			}
			return resolveBallDragNonOverlap(snapped, fallbackFrom, excludeBall);
		}
		return resolveBallDragNonOverlap(worldPos, fallbackFrom, excludeBall);
	}

	bool ClusterEditor::isMouseInViewport() const
	{
		if (m_tempSvc == nullptr || ImGui::GetIO().WantCaptureMouse)
		{
			return false;
		}

		const float winH = static_cast<float>((std::max)(1, Display::height));
		const float mx = m_tempSvc->input().getMouseX();
		const float myTopLeft = winH - m_tempSvc->input().getMouseY();
		return mx >= viewportLeft() && mx < viewportRight() && myTopLeft >= viewportTop() &&
			   myTopLeft < viewportBottom();
	}

	void ClusterEditor::togglePinSelectedOrHovered()
	{
		if (m_tempRegistry == nullptr)
		{
			return;
		}

		if (m_leftAction == LeftAction::DragBalls && !m_ballDrag.balls.empty())
		{
			bool allPinned = true;
			for (const auto& entry : m_ballDrag.balls)
			{
				if (!entry.keepFixed)
				{
					allPinned = false;
					break;
				}
			}
			const bool nextPin = !allPinned;
			for (auto& entry : m_ballDrag.balls)
			{
				entry.keepFixed = nextPin;
			}
			return;
		}

		if (!m_selectedBalls.empty())
		{
			bool allPinned = true;
			for (Entity e : m_selectedBalls)
			{
				if (m_tempRegistry->hasComponent<RigidBody2D>(e) &&
					!m_tempRegistry->getComponent<RigidBody2D>(e).isFixed)
				{
					allPinned = false;
					break;
				}
			}
			const bool nextPin = !allPinned;
			pushUndoState();
			for (Entity e : m_selectedBalls)
			{
				if (m_tempRegistry->hasComponent<RigidBody2D>(e))
				{
					auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
					rb.isFixed = nextPin;
					rb.type = nextPin ? BodyType::Fixed : BodyType::Dynamic;
					m_tempRegistry->setComponentDirty(rb);
				}
			}
			return;
		}

		Entity target =
			(m_editTarget == EditTarget::Dots && isMouseInViewport()) ? pickBallAtMouse() : static_cast<Entity>(-1);
		if (!isValidEntityId(target) || !m_tempRegistry->hasComponent<RigidBody2D>(target))
		{
			return;
		}
		pushUndoState();
		auto& rb = m_tempRegistry->getComponent<RigidBody2D>(target);
		rb.isFixed = !rb.isFixed;
		rb.type = rb.isFixed ? BodyType::Fixed : BodyType::Dynamic;
		m_tempRegistry->setComponentDirty(rb);
	}

	void ClusterEditor::handleCameraInput()
	{
		const bool inViewport = isMouseInViewport();
		if (inViewport)
		{
			float wheel = 0.0f;
			if (m_tempSvc->input().getMouseButtonDown(Input::WheelUp))
				wheel += 1.0f;
			if (m_tempSvc->input().getMouseButtonDown(Input::WheelDown))
				wheel -= 1.0f;
			if (wheel != 0.0f)
				zoomCamera(wheel);
		}

		const bool middleDown = m_tempSvc->input().getMouseButton(Input::MiddleClick);
		if (middleDown && m_middleWasDown)
		{
			panCamera(vec2(m_tempSvc->input().getMouseDeltaXRaw(), -m_tempSvc->input().getMouseDeltaYRaw()));
		}
		m_middleWasDown = middleDown && (m_middleWasDown || inViewport);

		if (Shared::applyWasdCameraMovement2D(*m_tempRegistry, *m_tempSvc))
		{
			m_cameraPosition = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity()).position;
		}
	}

	void ClusterEditor::zoomCamera(float steps)
	{
		auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());

		const float oldDistance = cam.position.z;
		const float newDistance = (std::clamp)(oldDistance * std::pow(1.0f - CAMERA_ZOOM_STEP, steps),
											   CAMERA_MIN_DISTANCE, CAMERA_MAX_DISTANCE);
		if (std::abs(newDistance - oldDistance) < 0.0001f)
			return;

		const vec2 mouse(m_tempSvc->input().getMouseX(), m_tempSvc->input().getMouseY());
		const vec2 world = ECS::Camera::screenPositionToWorldPosition2D(cam, mouse);
		const float halfWidth = (std::max)(1.0f, static_cast<float>(Display::width) * 0.5f);
		const float halfHeight = (std::max)(1.0f, static_cast<float>(Display::height) * 0.5f);
		const float scale = newDistance / halfHeight;

		cam.position.z = newDistance;
		cam.position.x = world.x - (mouse.x - halfWidth) * scale;
		cam.position.y = world.y - (mouse.y - halfHeight) * scale;
		m_tempRegistry->setComponentDirty(cam);
		m_cameraPosition = cam.position;
	}

	void ClusterEditor::panCamera(vec2 screenDelta)
	{
		auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const float halfHeight = (std::max)(1.0f, static_cast<float>(Display::height) * 0.5f);
		const float scale = cam.position.z / halfHeight;

		cam.position.x -= screenDelta.x * scale;
		cam.position.y -= screenDelta.y * scale;
		m_tempRegistry->setComponentDirty(cam);
		m_cameraPosition = cam.position;
	}

	void ClusterEditor::handleRightMouseInput()
	{
		const bool rightDown = m_tempSvc->input().getMouseButton(Input::RightClick);
		const vec2 mousePx(m_tempSvc->input().getMouseX(), m_tempSvc->input().getMouseY());

		if (rightDown && !m_rightPan.wasDown)
		{
			if (isMouseInViewport())
			{
				m_rightPan.wasDown = true;
				m_rightPan.didDrag = false;
				m_rightPan.pressMousePx = mousePx;
				m_rightPan.pressWorldPos = getMouseWorldPosition();
			}
			return;
		}

		if (rightDown && m_rightPan.wasDown)
		{
			if (glm::length(mousePx - m_rightPan.pressMousePx) > 3.5f)
			{
				m_rightPan.didDrag = true;
			}
			if (!m_middleWasDown)
			{
				panCamera(vec2(m_tempSvc->input().getMouseDeltaXRaw(), -m_tempSvc->input().getMouseDeltaYRaw()));
			}
			return;
		}

		if (!rightDown && m_rightPan.wasDown)
		{
			if (!m_rightPan.didDrag)
			{
				if (m_bindingPick.active)
				{
					m_bindingPick = {};
				}
				else if (isValidEntityId(m_constraintStartBall))
				{
					m_constraintStartBall = static_cast<Entity>(-1);
				}
			}
			m_rightPan.wasDown = false;
			m_rightPan.didDrag = false;
		}
	}

	void ClusterEditor::handleLeftMouseInput()
	{
		const bool freshClick = m_tempSvc->input().getMouseButtonDown(Input::LeftClick) &&
								!m_tempSvc->input().isUIClick() && isMouseInViewport();
		const bool leftHeld = m_tempSvc->input().getMouseButton(Input::LeftClick);
		const bool leftReleased = m_tempSvc->input().getMouseButtonUp(Input::LeftClick);
		const vec2 mouseWorld = getMouseWorldPosition();

		if (freshClick && m_bindingPick.active)
		{
			handleBindingPickClick();
			return;
		}

		if (m_toolMode == ToolMode::Add)
		{
			if (freshClick)
			{
				spawnBallAtMouse();
			}
			return;
		}

		if (m_toolMode == ToolMode::AddShape)
		{
			if (freshClick)
			{
				handleAddShapePress(mouseWorld);
			}
			else if (m_leftAction == LeftAction::DragShape)
			{
				handleShapeDragInput(leftHeld, mouseWorld);
			}
			return;
		}

		if (m_toolMode == ToolMode::Spring || m_toolMode == ToolMode::Distance)
		{
			if (freshClick)
			{
				const bool hadStartBall = isValidEntityId(m_constraintStartBall);
				handleConstraintClick();
				m_constraintDragActive = !hadStartBall;
				m_constraintDragChained = false;
			}
			else if (leftHeld && m_constraintDragActive && !m_tempSvc->input().isUIClick() && isMouseInViewport())
			{
				const Entity hit = pickBallAtMouse();
				if (isValidEntityId(hit))
				{
					if (!isValidEntityId(m_constraintStartBall))
					{
						m_constraintStartBall = hit;
					}
					else if (hit != m_constraintStartBall)
					{
						const LinkType type =
							(m_toolMode == ToolMode::Distance) ? LinkType::Distance : LinkType::Spring;
						addConstraintLink(m_constraintStartBall, hit, type);
						m_constraintStartBall = hit;
						m_constraintDragChained = true;
					}
				}
			}
			else if (leftReleased || !leftHeld)
			{
				if (m_constraintDragActive && m_constraintDragChained)
				{
					m_constraintStartBall = static_cast<Entity>(-1);
				}
				m_constraintDragActive = false;
				m_constraintDragChained = false;
			}
			return;
		}

		if (m_toolMode == ToolMode::Paint)
		{
			handlePaintToolInput(freshClick, leftHeld);
			return;
		}

		if (freshClick)
		{
			handleSelectModePress(mouseWorld);
			return;
		}

		switch (m_leftAction)
		{
			case LeftAction::DragBalls:
				handleBallDragInput(leftHeld, mouseWorld);
				break;
			case LeftAction::DragLink:
				handleLinkDragInput(leftHeld);
				break;
			case LeftAction::DragShape:
				handleShapeDragInput(leftHeld, mouseWorld);
				break;
			case LeftAction::BoxSelect:
				handleBoxSelectInput(leftHeld, mouseWorld);
				break;
			case LeftAction::None:
			case LeftAction::PaintStroke:
				break;
		}
	}

	void ClusterEditor::handlePaintToolInput(bool freshClick, bool leftHeld)
	{
		if (freshClick)
		{
			m_leftAction = LeftAction::PaintStroke;
			m_paint.pendingUndo = captureUndoState();
			m_paint.changedAny = false;
			paintBallAtMouseNoUndo();
		}
		else if (m_leftAction == LeftAction::PaintStroke && leftHeld)
		{
			if (isMouseInViewport())
			{
				paintBallAtMouseNoUndo();
			}
		}
		else if (m_leftAction == LeftAction::PaintStroke && !leftHeld)
		{
			if (m_paint.changedAny)
			{
				commitUndoState(m_paint.pendingUndo);
			}
			m_paint.reset();
			m_leftAction = LeftAction::None;
		}
	}

	void ClusterEditor::handleAddShapePress(vec2 mouseWorld)
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return;
		}

		vec2 spawnPos = mouseWorld;
		if (gridEnabled())
		{
			spawnPos = (m_grid == GridMode::Hex) ? nearestHexCellCenter(spawnPos)
												 : vec2(std::round(spawnPos.x / GRID_CELL) * GRID_CELL,
														std::round(spawnPos.y / GRID_CELL) * GRID_CELL);
		}

		const ClusterUndoState undoBefore = captureUndoState();
		Entity created = INVALID_ENTITY;
		if (m_addShapeIsCustom && !m_selectedAddCustomShapePath.empty())
		{
			created = addCustomShape(m_selectedAddCustomShapePath, &spawnPos, false);
		}
		else
		{
			created = addBuiltinShape(m_selectedAddShapeId, &spawnPos, false);
		}

		if (!isValidEntityId(created) || !m_tempRegistry->hasComponent<Shape>(created))
		{
			m_shapeDrag.reset();
			return;
		}

		if (m_activeSideTab != SideTab::Inspector && m_activeSideTab != SideTab::Shapes)
		{
			requestSideTab(SideTab::Inspector);
		}

		m_leftAction = LeftAction::DragShape;
		m_shapeDrag.shape = created;
		m_shapeDrag.startMouseWorld = mouseWorld;
		m_shapeDrag.hasMoved = false;
		m_shapeDrag.boundHint = false;
		m_shapeDrag.createdOnPress = true;
		m_shapeDrag.pendingUndo = undoBefore;
		m_shapeDrag.hasPendingUndo = true;
		const auto& s = m_tempRegistry->getComponent<Shape>(created);
		std::copy(std::begin(s.parameters), std::end(s.parameters), std::begin(m_shapeDrag.startParams));
	}

	void ClusterEditor::handleSelectModePress(vec2 mouseWorld)
	{
		Entity hitBall = INVALID_ENTITY;
		int hitLinkIdx = -1;
		Entity hitShape = INVALID_ENTITY;
		pickViewportTarget(hitBall, hitLinkIdx, hitShape);

		if (isValidEntityId(hitBall))
		{
			if (isShiftHeld())
			{
				toggleBallSelection(hitBall);
			}
			else
			{
				if (!isBallSelected(hitBall))
				{
					selectSingleBall(hitBall);
				}
				m_leftAction = LeftAction::DragBalls;
				m_ballDrag.hasMoved = false;
				m_ballDrag.resizedLinks = false;
				m_ballDrag.startMouseWorld = mouseWorld;
				m_ballDrag.pendingUndo = captureUndoState();
				m_ballDrag.hasPendingUndo = true;
				m_ballDrag.balls.clear();
				m_ballDrag.balls.reserve(m_selectedBalls.size());
				for (Entity e : m_selectedBalls)
				{
					if (!hasTransform(e) || !m_tempRegistry->hasComponent<RigidBody2D>(e))
					{
						continue;
					}
					const auto& t = m_tempRegistry->getComponent<Transform>(e);
					const auto& rb = m_tempRegistry->getComponent<RigidBody2D>(e);
					m_ballDrag.balls.push_back({e, vec2(t.position.x, t.position.y), rb.isFixed, rb.isFixed});
				}
				m_ballDrag.primaryOffset =
					(m_ballDrag.balls.size() == 1) ? (m_ballDrag.balls[0].startPos - mouseWorld) : vec2(0.0f);
			}
			if (m_activeSideTab != SideTab::Inspector)
			{
				requestSideTab(SideTab::Inspector);
			}
		}
		else if (hitLinkIdx >= 0 && hitLinkIdx < static_cast<int>(m_links.size()))
		{
			DistanceLink& picked = m_links[static_cast<size_t>(hitLinkIdx)];
			m_leftAction = LeftAction::DragLink;
			m_linkModify.pressPending = true;
			m_linkModify.dragActive = false;
			m_linkModify.pressMouseX = m_tempSvc->input().getMouseX();
			m_linkModify.pressMouseY = m_tempSvc->input().getMouseY();
			m_linkModify.pendingUndo = captureUndoState();
			m_linkModify.hasPendingUndo = true;
			m_linkModify.pressedLink = picked.constraintEntity;
			m_linkModify.dragStartX = m_linkModify.pressMouseX;
			m_linkModify.dragStartDist = picked.restDistance;
		}
		else if (isValidEntityId(hitShape))
		{
			selectShape(hitShape);
			if (m_activeSideTab != SideTab::Inspector && m_activeSideTab != SideTab::Shapes)
			{
				requestSideTab(SideTab::Inspector);
			}
			const bool posBound = m_tempRegistry->hasComponent<Shape>(hitShape) &&
								  m_tempRegistry->hasComponent<ShapeParamBindings>(hitShape) &&
								  Shared::areShapePositionParamsBound(
									  m_tempRegistry->getComponent<Shape>(hitShape),
									  m_tempRegistry->getComponent<ShapeParamBindings>(hitShape), m_tempSvc->shapes());
			m_leftAction = LeftAction::DragShape;
			m_shapeDrag.shape = hitShape;
			m_shapeDrag.startMouseWorld = mouseWorld;
			m_shapeDrag.hasMoved = false;
			m_shapeDrag.boundHint = posBound;
			m_shapeDrag.hasPendingUndo = false;
			if (!posBound && m_tempRegistry->hasComponent<Shape>(hitShape))
			{
				const auto& s = m_tempRegistry->getComponent<Shape>(hitShape);
				std::copy(std::begin(s.parameters), std::end(s.parameters), std::begin(m_shapeDrag.startParams));
				m_shapeDrag.pendingUndo = captureUndoState();
				m_shapeDrag.hasPendingUndo = true;
			}
		}
		else if (m_editTarget == EditTarget::Dots)
		{
			m_leftAction = LeftAction::BoxSelect;
			m_boxSelect.startWorld = mouseWorld;
			m_boxSelect.currentWorld = mouseWorld;
			if (isShiftHeld())
			{
				m_boxSelect.baseBalls = m_selectedBalls;
			}
			else
			{
				m_boxSelect.baseBalls.clear();
				clearAllSelection();
			}
		}
		else if (!isShiftHeld())
		{
			clearAllSelection();
		}
	}

	void ClusterEditor::handleBallDragInput(bool leftHeld, vec2 mouseWorld)
	{
		if (leftHeld)
		{
			const float moveDist = glm::length(mouseWorld - m_ballDrag.startMouseWorld);
			if (!m_ballDrag.hasMoved && moveDist >= worldPerPixel() * 2.0f)
			{
				m_ballDrag.hasMoved = true;
				if (m_relax.active)
				{
					m_relax.stop();
				}
				for (const auto& entry : m_ballDrag.balls)
				{
					if (m_tempRegistry->hasComponent<RigidBody2D>(entry.entity))
					{
						auto& rb = m_tempRegistry->getComponent<RigidBody2D>(entry.entity);
						rb.isFixed = true;
						m_tempRegistry->setComponentDirty(rb);
					}
				}
			}

			if (m_ballDrag.hasMoved && !m_ballDrag.balls.empty())
			{
				if (m_ballDrag.balls.size() == 1)
				{
					const Entity ent = m_ballDrag.balls[0].entity;
					if (hasTransform(ent))
					{
						auto& t = m_tempRegistry->getComponent<Transform>(ent);
						const vec2 prev(t.position.x, t.position.y);
						const vec2 next =
							computeNonOverlappingPlacement(mouseWorld + m_ballDrag.primaryOffset, prev, ent);
						t.position = vec3(next.x, next.y, 0.0f);
						m_tempRegistry->setComponentDirty(t);
						if (isCtrlHeld() || (gridEnabled() && glm::length2(next - prev) > 0.0f))
						{
							resizeLinksForBall(ent);
						}
					}
				}
				else
				{
					vec2 delta = mouseWorld - m_ballDrag.startMouseWorld;
					if (gridEnabled())
					{
						const vec2 anchor = m_ballDrag.balls[0].startPos + delta;
						if (m_grid == GridMode::Hex)
						{
							delta = nearestHexCellCenter(anchor) - m_ballDrag.balls[0].startPos;
						}
						else
						{
							const vec2 snapped(std::round(anchor.x / GRID_CELL) * GRID_CELL,
											   std::round(anchor.y / GRID_CELL) * GRID_CELL);
							delta = snapped - m_ballDrag.balls[0].startPos;
						}
					}
					std::unordered_set<Entity> draggedSet;
					if (isCtrlHeld() || gridEnabled())
					{
						draggedSet.reserve(m_ballDrag.balls.size());
						for (const auto& entry : m_ballDrag.balls)
						{
							draggedSet.insert(entry.entity);
						}
					}
					for (const auto& entry : m_ballDrag.balls)
					{
						if (hasTransform(entry.entity))
						{
							auto& t = m_tempRegistry->getComponent<Transform>(entry.entity);
							t.position = vec3(entry.startPos.x + delta.x, entry.startPos.y + delta.y, 0.0f);
							m_tempRegistry->setComponentDirty(t);
						}
						if (m_tempRegistry->hasComponent<RigidBody2D>(entry.entity))
						{
							auto& rb = m_tempRegistry->getComponent<RigidBody2D>(entry.entity);
							rb.velocity = vec2(0.0f);
							m_tempRegistry->setComponentDirty(rb);
						}
					}
					if (!draggedSet.empty())
					{
						for (const auto& entry : m_ballDrag.balls)
						{
							resizeLinksForBall(entry.entity, &draggedSet);
						}
					}
				}
				ShapeBindingSystem::update(*m_tempRegistry);
			}
			return;
		}

		bool anyMoved = false;
		bool anyPinChanged = false;
		for (const auto& entry : m_ballDrag.balls)
		{
			if (m_tempRegistry->hasComponent<RigidBody2D>(entry.entity))
			{
				auto& rb = m_tempRegistry->getComponent<RigidBody2D>(entry.entity);
				rb.isFixed = entry.keepFixed;
				m_tempRegistry->setComponentDirty(rb);
			}
			if (entry.keepFixed != entry.wasFixed)
			{
				anyPinChanged = true;
			}
			if (hasTransform(entry.entity))
			{
				const auto& t = m_tempRegistry->getComponent<Transform>(entry.entity);
				if (glm::length2(vec2(t.position.x, t.position.y) - entry.startPos) > 1e-6f)
				{
					anyMoved = true;
				}
			}
		}
		if (m_ballDrag.hasPendingUndo && (anyMoved || anyPinChanged || m_ballDrag.resizedLinks))
		{
			commitUndoState(m_ballDrag.pendingUndo);
		}
		m_ballDrag.reset();
		m_leftAction = LeftAction::None;
	}

	void ClusterEditor::handleLinkDragInput(bool leftHeld)
	{
		if (!leftHeld)
		{
			if (m_linkModify.dragActive)
			{
				DistanceLink* released = findLinkByConstraint(m_linkModify.draggedConstraint);
				if (released != nullptr && std::abs(released->restDistance - m_linkModify.dragStartDist) > 1e-4f)
				{
					commitUndoState(m_linkModify.pendingUndo);
				}
			}
			else if (m_linkModify.pressPending && isValidEntityId(m_linkModify.pressedLink))
			{
				if (isShiftHeld())
				{
					toggleLinkSelection(m_linkModify.pressedLink);
				}
				else
				{
					selectSingleLink(m_linkModify.pressedLink);
				}
				if (m_activeSideTab != SideTab::Inspector && m_activeSideTab != SideTab::Links)
				{
					requestSideTab(SideTab::Inspector);
				}
			}
			m_linkModify.reset();
			m_leftAction = LeftAction::None;
			return;
		}

		if (!m_linkModify.pressPending || !isValidEntityId(m_linkModify.pressedLink))
		{
			m_leftAction = LeftAction::None;
			return;
		}

		const float mouseX = m_tempSvc->input().getMouseX();
		const float mouseY = m_tempSvc->input().getMouseY();
		if (!m_linkModify.dragActive)
		{
			const float moveSq = (mouseX - m_linkModify.pressMouseX) * (mouseX - m_linkModify.pressMouseX) +
								 (mouseY - m_linkModify.pressMouseY) * (mouseY - m_linkModify.pressMouseY);
			if (moveSq <= MODIFY_DRAG_THRESHOLD_PX * MODIFY_DRAG_THRESHOLD_PX)
			{
				return;
			}
			m_linkModify.dragActive = true;
			m_linkModify.draggedConstraint = m_linkModify.pressedLink;
			if (!isLinkSelected(m_linkModify.draggedConstraint))
			{
				selectSingleLink(m_linkModify.draggedConstraint);
			}
		}

		DistanceLink* dragged = findLinkByConstraint(m_linkModify.draggedConstraint);
		if (dragged == nullptr)
		{
			m_linkModify.reset();
			m_leftAction = LeftAction::None;
			return;
		}

		const bool fineMode = isShiftHeld();
		const float scale = fineMode ? 0.008f : 0.03f;
		const float snapDiv = fineMode ? 100.0f : 20.0f;
		const float dx = (mouseX - m_linkModify.dragStartX) * scale;
		float newDist = std::round((m_linkModify.dragStartDist + dx) * snapDiv) / snapDiv;
		newDist = (std::clamp)(newDist, minAllowedLinkDistance(dragged->type), MAX_LINK_DISTANCE);
		dragged->restDistance = newDist;
		applyLinkDistance(*dragged);
	}

	void ClusterEditor::handleShapeDragInput(bool leftHeld, vec2 mouseWorld)
	{
		if (leftHeld)
		{
			const float moveDist = glm::length(mouseWorld - m_shapeDrag.startMouseWorld);
			if (moveDist >= worldPerPixel() * 2.0f)
			{
				m_shapeDrag.hasMoved = true;
				if (!m_shapeDrag.boundHint && isValidEntityId(m_shapeDrag.shape) &&
					m_tempRegistry->isEntityAlive(m_shapeDrag.shape) &&
					m_tempRegistry->hasComponent<Shape>(m_shapeDrag.shape))
				{
					vec2 delta = mouseWorld - m_shapeDrag.startMouseWorld;
					if (gridEnabled())
					{
						delta.x = std::round(delta.x / GRID_CELL) * GRID_CELL;
						delta.y = std::round(delta.y / GRID_CELL) * GRID_CELL;
					}
					auto& s = m_tempRegistry->getComponent<Shape>(m_shapeDrag.shape);
					std::copy(std::begin(m_shapeDrag.startParams), std::end(m_shapeDrag.startParams),
							  std::begin(s.parameters));
					Shared::offsetShapeParameters(s, m_tempSvc->shapes(), delta);
					m_tempRegistry->setComponentDirty(s);
					ShapeBindingSystem::update(*m_tempRegistry);
				}
			}
			return;
		}

		if (m_shapeDrag.hasPendingUndo &&
			(m_shapeDrag.createdOnPress || (m_shapeDrag.hasMoved && !m_shapeDrag.boundHint)))
		{
			commitUndoState(m_shapeDrag.pendingUndo);
		}
		m_shapeDrag.reset();
		m_leftAction = LeftAction::None;
	}

	void ClusterEditor::handleBoxSelectInput(bool leftHeld, vec2 mouseWorld)
	{
		m_boxSelect.currentWorld = mouseWorld;
		const float dragDistWorld = glm::distance(m_boxSelect.startWorld, m_boxSelect.currentWorld);
		if (dragDistWorld >= worldPerPixel() * 4.0f)
		{
			const vec2 rMin = glm::min(m_boxSelect.startWorld, m_boxSelect.currentWorld);
			const vec2 rMax = glm::max(m_boxSelect.startWorld, m_boxSelect.currentWorld);
			clearLinkSelection();
			clearShapeSelection();
			m_selectedBalls = m_boxSelect.baseBalls;
			for (const auto& b : m_balls)
			{
				if (!hasTransform(b.entity))
				{
					continue;
				}
				const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
				if (t.position.x >= rMin.x && t.position.x <= rMax.x && t.position.y >= rMin.y &&
					t.position.y <= rMax.y)
				{
					if (!isBallSelected(b.entity))
					{
						m_selectedBalls.push_back(b.entity);
					}
				}
			}
		}
		if (!leftHeld)
		{
			if (!m_selectedBalls.empty() && m_activeSideTab != SideTab::Inspector)
			{
				requestSideTab(SideTab::Inspector);
			}
			m_boxSelect.reset();
			m_leftAction = LeftAction::None;
		}
	}

	void ClusterEditor::handleDeleteKey()
	{
		pruneSelections();
		if (!m_selectedBalls.empty())
		{
			deleteSelectedBalls();
			return;
		}
		if (!m_selectedLinkConstraints.empty())
		{
			deleteSelectedLinks();
			return;
		}
		if (isValidEntityId(m_selectedShape))
		{
			pushUndoState();
			removeShapeEntity(m_selectedShape);
		}
	}

	void ClusterEditor::handleConstraintClick()
	{
		const Entity hit = pickBallAtMouse();

		if (m_constraintStartBall == static_cast<Entity>(-1))
		{
			if (hit != static_cast<Entity>(-1))
			{
				m_constraintStartBall = hit;
			}
			return;
		}

		if (hit != static_cast<Entity>(-1) && hit != m_constraintStartBall)
		{
			const LinkType type = (m_toolMode == ToolMode::Distance) ? LinkType::Distance : LinkType::Spring;
			addConstraintLink(m_constraintStartBall, hit, type);
		}

		m_constraintStartBall = static_cast<Entity>(-1);
	}

	Entity ClusterEditor::pickBallAtMouse(float* outDistance)
	{
		const vec2 world = getMouseWorldPosition();
		float best = ballPickRadiusWorld();
		Entity bestEntity = static_cast<Entity>(-1);

		for (const auto& b : m_balls)
		{
			if (!hasTransform(b.entity))
				continue;

			const auto& t = m_tempRegistry->getComponent<Transform>(b.entity);
			const vec2 p(t.position.x, t.position.y);
			const float d = length(world - p);
			if (d < best)
			{
				best = d;
				bestEntity = b.entity;
			}
		}

		if (outDistance != nullptr)
		{
			*outDistance = best;
		}
		return bestEntity;
	}

	Entity ClusterEditor::pickShapeAtMouse()
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr || m_shapes.empty())
		{
			return INVALID_ENTITY;
		}

		const vec2 worldPos = getMouseWorldPosition();
		const float wpp = worldPerPixel();
		const float edgeTol = (wpp > 0.0f) ? (std::clamp)(wpp * 4.0f, 0.03f, 0.18f) : 0.1f;
		const float timeNow = m_tempSvc->time().time();

		const Shared::Shape2DPickResult result = Shared::pickShape2DAtWorld(
			[&](auto&& visit)
			{
				for (size_t i = 0; i < m_shapes.size(); ++i)
				{
					const Entity e = m_shapes[i];
					if (!m_tempRegistry->isEntityAlive(e) || !m_tempRegistry->hasComponent<Shape>(e))
					{
						continue;
					}
					visit(e, m_tempRegistry->getComponent<Shape>(e), i);
				}
			},
			m_tempSvc->shapes(), worldPos, timeNow, edgeTol);

		if (result.insideEntity != INVALID_ENTITY)
		{
			return result.insideEntity;
		}
		if (result.edgeEntity != INVALID_ENTITY)
		{
			return result.edgeEntity;
		}
		return result.unboundedEntity;
	}

	void ClusterEditor::pickViewportTarget(Entity& outBall, int& outLinkIdx, Entity& outShape)
	{
		outBall = INVALID_ENTITY;
		outLinkIdx = -1;
		outShape = INVALID_ENTITY;

		if (m_tempSvc == nullptr || m_tempRegistry == nullptr)
		{
			return;
		}

		switch (m_editTarget)
		{
			case EditTarget::Dots:
				outBall = pickBallAtMouse();
				break;
			case EditTarget::Shapes:
				outShape = pickShapeAtMouse();
				break;
			case EditTarget::Constraints:
				outLinkIdx = pickLinkAtMouse();
				break;
		}
	}

	int ClusterEditor::pickLinkAtMouse(float* outDistance, bool* outInsideSpan)
	{
		const vec2 mouse = getMouseWorldPosition();
		float best = linkPickRadiusWorld();
		int bestIndex = -1;
		bool bestInside = false;

		for (size_t i = 0; i < m_links.size(); ++i)
		{
			const DistanceLink& link = m_links[i];
			if (!hasTransform(link.a) || !hasTransform(link.b))
			{
				continue;
			}

			const auto& ta = m_tempRegistry->getComponent<Transform>(link.a);
			const auto& tb = m_tempRegistry->getComponent<Transform>(link.b);
			bool inside = false;
			const float d = distanceToSegment(mouse, vec2(ta.position.x, ta.position.y),
											  vec2(tb.position.x, tb.position.y), inside);
			if (d < best)
			{
				best = d;
				bestIndex = static_cast<int>(i);
				bestInside = inside;
			}
		}

		if (outDistance != nullptr)
		{
			*outDistance = best;
		}
		if (outInsideSpan != nullptr)
		{
			*outInsideSpan = bestInside;
		}
		return bestIndex;
	}

	float ClusterEditor::worldPerPixel() const
	{
		if (m_tempRegistry == nullptr || m_tempSvc == nullptr)
		{
			return 0.05f;
		}
		const auto& cam = m_tempRegistry->getComponent<Transform>(m_tempSvc->render().getCameraEntity());
		const float halfHeight = (std::max)(1.0f, static_cast<float>(Display::height) * 0.5f);
		return cam.position.z / halfHeight;
	}

	float ClusterEditor::ballPickRadiusWorld() const
	{
		return (std::max)(BALL_HIT_RADIUS, BALL_PICK_MIN_PIXELS * worldPerPixel());
	}

	float ClusterEditor::linkPickRadiusWorld() const
	{
		return (std::min)(LINK_PICK_MAX_WORLD, (std::max)(0.16f, LINK_PICK_PIXELS * worldPerPixel()));
	}

	float ClusterEditor::distanceToSegment(vec2 p, vec2 a, vec2 b, bool& outInsideSpan)
	{
		const vec2 ab = b - a;
		const float lengthSq = glm::length2(ab);
		if (lengthSq <= 0.0001f)
		{
			outInsideSpan = false;
			return glm::length(p - a);
		}

		const float proj = glm::dot(p - a, ab) / lengthSq;
		outInsideSpan = (proj > 0.0f && proj < 1.0f);
		const float t = (std::clamp)(proj, 0.0f, 1.0f);
		return glm::length(p - (a + ab * t));
	}

	void ClusterEditor::paintBallAtMouseNoUndo()
	{
		Entity hit = pickBallAtMouse();
		if (!isValidEntityId(hit) || !m_tempRegistry->hasComponent<Dot>(hit))
		{
			return;
		}

		auto& dot = m_tempRegistry->getComponent<Dot>(hit);
		const unsigned int nextMaterial = static_cast<unsigned int>(m_selectedMaterial);
		if (dot.materialId == nextMaterial)
		{
			return;
		}

		dot.materialId = nextMaterial;
		m_paint.changedAny = true;
	}

	void ClusterEditor::handleBindingPickClick()
	{
		if (m_tempRegistry == nullptr)
		{
			return;
		}
		if (!m_tempRegistry->isEntityAlive(m_bindingPick.shapeEntity) ||
			!m_tempRegistry->hasComponent<Shape>(m_bindingPick.shapeEntity))
		{
			m_bindingPick = {};
			return;
		}

		if (m_bindingPick.pickShape)
		{
			const Entity hitShape = pickShapeAtMouse();
			if (!isValidEntityId(hitShape))
			{
				return;
			}
			if (m_bindingPick.slotIndex >= 0 &&
				m_bindingPick.slotIndex < static_cast<int>(ShapeParamBindings::MAX_SLOTS))
			{
				pushUndoState();
				auto& bindings = m_tempRegistry->hasComponent<ShapeParamBindings>(m_bindingPick.shapeEntity)
									 ? m_tempRegistry->getComponent<ShapeParamBindings>(m_bindingPick.shapeEntity)
									 : m_tempRegistry->addComponent<ShapeParamBindings>(m_bindingPick.shapeEntity);
				auto& slot = bindings.slots[static_cast<size_t>(m_bindingPick.slotIndex)];
				slot.entityA = (hitShape == m_bindingPick.shapeEntity) ? INVALID_ENTITY : hitShape;
				m_tempRegistry->setComponentDirty(bindings);
				ShapeBindingSystem::update(*m_tempRegistry);
				m_bindingPick = {};
			}
			return;
		}

		const Entity hit = pickBallAtMouse();
		if (!isValidEntityId(hit))
		{
			return;
		}

		if (m_bindingPick.slotIndex >= 0 && m_bindingPick.slotIndex < static_cast<int>(ShapeParamBindings::MAX_SLOTS))
		{
			pushUndoState();
			auto& bindings = m_tempRegistry->hasComponent<ShapeParamBindings>(m_bindingPick.shapeEntity)
								 ? m_tempRegistry->getComponent<ShapeParamBindings>(m_bindingPick.shapeEntity)
								 : m_tempRegistry->addComponent<ShapeParamBindings>(m_bindingPick.shapeEntity);
			auto& slot = bindings.slots[static_cast<size_t>(m_bindingPick.slotIndex)];
			if (m_bindingPick.targetSlotAB == 0)
			{
				slot.entityA = hit;
			}
			else
			{
				slot.entityB = hit;
			}
			m_tempRegistry->setComponentDirty(bindings);
			ShapeBindingSystem::update(*m_tempRegistry);
			m_bindingPick = {};
			return;
		}

		if (m_bindingPick.preset == Shared::ShapeBindingPreset::AttachDot)
		{
			pushUndoState();
			Shared::applyShapeBindingPreset(*m_tempRegistry, m_bindingPick.shapeEntity, m_bindingPick.preset, hit,
											INVALID_ENTITY, m_bindingPick.keepOffset, &m_tempSvc->shapes());
			m_bindingPick = {};
			return;
		}

		if (m_bindingPick.presetEntityA == INVALID_ENTITY)
		{
			m_bindingPick.presetEntityA = hit;
			return;
		}

		if (hit != m_bindingPick.presetEntityA)
		{
			pushUndoState();
			Shared::applyShapeBindingPreset(*m_tempRegistry, m_bindingPick.shapeEntity, m_bindingPick.preset,
											m_bindingPick.presetEntityA, hit, m_bindingPick.keepOffset,
											&m_tempSvc->shapes());
			m_bindingPick = {};
		}
	}

} // namespace WeirdEngine::Tools
